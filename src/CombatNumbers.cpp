#include "gpu/effects/Blood.h"
#include "MQEQGFX.h"

#include "PatternScan.h"
#include "Detours.h"
#include "Signatures.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace eqgfx {

std::mutex               s_dmgMutex;
std::vector<DamageEvent> s_dmgEvents;
std::atomic<bool>        s_dmgDebug{ false };
bool                     s_dmgTapInstalled = false;
bool                     s_tokenTapInstalled = false;

const DamageFlagName kHitFlagNames[] = {
	{ SuccessfulHitFlag_WildRampage,   "wild_rampage" },
	{ SuccessfulHitFlag_Rampage,       "rampage" },
	{ SuccessfulHitFlag_OverTime,      "overtime" },
	{ SuccessfulHitFlag_DoubleBowShot, "double_bow_shot" },
	{ SuccessfulHitFlag_ForceSpellMsg, "force_spell_msg" },
	{ SuccessfulHitFlag_Flurry,        "flurry" },
	{ SuccessfulHitFlag_Riposte,       "riposte" },
	{ SuccessfulHitFlag_Critical,      "crit" },
	{ SuccessfulHitFlag_Lucky,         "lucky" },
	{ SuccessfulHitFlag_FinishingBlow, "finishing_blow" },
	{ SuccessfulHitFlag_CripplingBlow, "crippling_blow" },
	{ SuccessfulHitFlag_Assassinate,   "assassinate" },
	{ SuccessfulHitFlag_DeadlyStrike,  "deadly_strike" },
	{ SuccessfulHitFlag_SlayUndead,    "slay_undead" },
	{ SuccessfulHitFlag_Headshot,      "headshot" },
	{ SuccessfulHitFlag_Strikethrough, "strikethrough" },
	{ SuccessfulHitFlag_LuckyRiposte,  "lucky_riposte" },
	{ SuccessfulHitFlag_Twincast,      "twincast" },
	{ SuccessfulHitFlag_ShieldBlock,   "shield_block" },
	{ SuccessfulHitFlag_StaffBlock,    "staff_block" },
	{ SuccessfulHitFlag_Locked,        "locked" },
};
const size_t kHitFlagNameCount = std::size(kHitFlagNames);

const DamageFlagName kHealFlagNames[] = {
	{ SuccessfulHealFlag_OverTime,        "overtime" },
	{ SuccessfulHealFlag_OverTimeChannel, "overtime_channel" },
	{ SuccessfulHealFlag_Critical,        "crit" },
	{ SuccessfulHealFlag_Lucky,           "lucky" },
	{ SuccessfulHealFlag_Twincast,        "twincast" },
	{ SuccessfulHealFlag_NoLandMessageA,  "no_land_message_a" },
	{ SuccessfulHealFlag_NoLandMessageB,  "no_land_message_b" },
};
const size_t kHealFlagNameCount = std::size(kHealFlagNames);

static void PushDamageEvent(const DamageEvent& ev)
{
	std::scoped_lock lock(s_dmgMutex);
	if (s_dmgEvents.size() >= kMaxDamageEvents)
		s_dmgEvents.erase(s_dmgEvents.begin());
	s_dmgEvents.push_back(ev);
}

static void AppendFlagTags(char* out, size_t outSize, uint32_t flags, const DamageFlagName* names, size_t count)
{
	for (size_t i = 0; i < count; ++i)
	{
		if (flags & names[i].bit)
		{
			strcat_s(out, outSize, " ");
			strcat_s(out, outSize, names[i].name);
		}
	}
}

static uint32_t NowMs()
{
	CDisplay* display = pDisplay.get();
	return display ? display->TimeStamp : 0;
}

struct SpellBinding
{
	int      spellId;
	int      casterId;
	int      targetId;
	char     targetName[64];
	char     targetKey[64];
	char     targetInternalKey[64];
	char     spellName[64];
	char     spellKey[64];
	uint32_t anchorMs;
};

static constexpr size_t   kMaxBindings = 256;
static constexpr uint32_t kBindingMaxAgeMs = 20 * 60 * 1000;
static constexpr uint32_t kDotTickMs = 6000;

static std::vector<SpellBinding> s_bindings;
static std::atomic<size_t>       s_bindingCount{ 0 };

static void MobNameKey(const char* name, char* out, size_t outSize)
{
	size_t n = 0;
	for (const char* c = name ? name : ""; *c && n + 1 < outSize; ++c)
	{
		char ch = *c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
		if (n == 0 && (ch == '#' || ch == '!' || ch == '~' || ch == ' '))
			continue;
		out[n++] = ch;
	}
	while (n > 0 && (std::isdigit(static_cast<unsigned char>(out[n - 1])) || out[n - 1] == ' '))
		--n;
	out[n] = 0;
}

static void SpellKey(const char* name, char* out, size_t outSize)
{
	char stripped[64];
	strncpy_s(stripped, sizeof(stripped), name ? name : "", _TRUNCATE);
	if (char* rk = strstr(stripped, " Rk. "))
		*rk = 0;

	size_t n = 0;
	for (const char* c = stripped; *c && n + 1 < outSize; ++c)
	{
		const unsigned char ch = static_cast<unsigned char>(*c);
		if (std::isalnum(ch))
			out[n++] = static_cast<char>(std::tolower(ch));
	}
	out[n] = 0;
}

static void BindSpellLanding(int casterId, int targetId, int spellId)
{
	if (spellId <= 0 || targetId <= 0) return;

	PlayerClient* target = GetSpawnByID(targetId);
	EQ_Spell* spell = GetSpellByID(spellId);
	if (!target || !spell) return;

	const uint32_t now = NowMs();
	std::scoped_lock lock(s_dmgMutex);

	s_bindings.erase(std::remove_if(s_bindings.begin(), s_bindings.end(),
		[now](const SpellBinding& b) { return now - b.anchorMs > kBindingMaxAgeMs; }), s_bindings.end());

	for (SpellBinding& b : s_bindings)
	{
		if (b.spellId == spellId && b.casterId == casterId && b.targetId == targetId)
		{
			b.anchorMs = now;
			return;
		}
	}

	if (s_bindings.size() >= kMaxBindings)
		s_bindings.erase(s_bindings.begin());

	SpellBinding binding{ spellId, casterId, targetId, {}, {}, {}, {}, {}, now };
	strncpy_s(binding.targetName, sizeof(binding.targetName), target->DisplayedName, _TRUNCATE);
	MobNameKey(target->DisplayedName, binding.targetKey, sizeof(binding.targetKey));
	MobNameKey(target->Name, binding.targetInternalKey, sizeof(binding.targetInternalKey));
	strncpy_s(binding.spellName, sizeof(binding.spellName), spell->Name, _TRUNCATE);
	SpellKey(spell->Name, binding.spellKey, sizeof(binding.spellKey));
	s_bindings.push_back(binding);
	s_bindingCount.store(s_bindings.size(), std::memory_order_relaxed);

	if (s_dmgDebug.load(std::memory_order_relaxed))
	{
		WriteChatf("\ag[MQEQGFX]\ax \atBIND\ax caster=%d target=%d(%s) spell=%d(%s)",
			casterId, targetId, binding.targetName, spellId, binding.spellName);
	}
}

static void RecordHitEvent(const EQSuccessfulHit& hit)
{
	if (s_dmgDebug.load(std::memory_order_relaxed))
	{
		char tags[512] = "";
		AppendFlagTags(tags, sizeof(tags), hit.Flags, kHitFlagNames, kHitFlagNameCount);
		const char* skillName = GetSkillName(hit.Skill);
		WriteChatf("\ag[MQEQGFX]\ax \atHIT\ax atk=%d tgt=%d dmg=%lld spell=%d skill=%d(%s) flags=0x%X%s t=%u sec=%d",
			hit.AttackerID, hit.DamagedID, static_cast<long long>(hit.DamageCaused),
			hit.SpellID, hit.Skill, skillName ? skillName : "spell/other", hit.Flags, tags, NowMs(),
			hit.bSecondary ? 1 : 0);
	}

	PushDamageEvent({ hit.AttackerID, hit.DamagedID, static_cast<int>(hit.DamageCaused),
		hit.SpellID, hit.Skill, false, 0, hit.Flags, NowMs() });
	if (hit.SpellID > 0 && hit.DamageCaused > 0)
		SpellFxNoteLanded(hit.AttackerID, hit.DamagedID, hit.SpellID, false);
	if (hit.SpellID <= 0)
		AttackFxNoteHit(hit.AttackerID, hit.DamagedID, static_cast<int>(hit.DamageCaused), hit.Flags);
	if (hit.DamageCaused > 0)
		eqgfx::gpu::BloodNoteHit(hit.AttackerID, hit.DamagedID, static_cast<int64_t>(hit.DamageCaused), hit.SpellID,
			(hit.Flags & SuccessfulHitFlag_Critical) != 0);
}

static void RecordHealEvent(const EQSuccessfulHeal& heal)
{
	if (s_dmgDebug.load(std::memory_order_relaxed))
	{
		char tags[256] = "";
		AppendFlagTags(tags, sizeof(tags), heal.EffectBitmask, kHealFlagNames, kHealFlagNameCount);
		WriteChatf("\ag[MQEQGFX]\ax \atHEAL\ax healed=%d healer=%d actual=%lld total=%lld spell=%d flags=0x%X%s t=%u",
			heal.HealedID, heal.HealerID, static_cast<long long>(heal.ActualHeal),
			static_cast<long long>(heal.TotalHeal), heal.SpellID, heal.EffectBitmask, tags, NowMs());
	}

	PushDamageEvent({ heal.HealerID, heal.HealedID, static_cast<int>(heal.ActualHeal),
		heal.SpellID, 0, true, static_cast<int>(heal.TotalHeal), heal.EffectBitmask, NowMs() });
	if (heal.SpellID > 0)
		SpellFxNoteLanded(heal.HealerID, heal.HealedID, heal.SpellID, true);
}

static void DumpRawReport(const char* tag, const uint8_t* p, size_t n)
{
	if (!s_dmgDebug.load(std::memory_order_relaxed) || !p) return;
	char hex[3 * 0x30 + 1] = { 0 };
	size_t o = 0;
	for (size_t i = 0; i < n && o + 3 < sizeof(hex); ++i)
		o += static_cast<size_t>(std::snprintf(hex + o, sizeof(hex) - o, "%02X ", p[i]));
	WriteChatf("\ag[MQEQGFX]\ax \ay%s raw\ax: %s", tag, hex);
}

static constexpr int kTokenDamageIds[] = { 12956, 12954, 9072, 13327 };
static int s_tokenCallbackIds[std::size(kTokenDamageIds)] = {};

static int TokenAmount(const std::string& token)
{
	long long value = 0;
	for (const char* c = token.c_str(); *c; ++c)
		if (*c >= '0' && *c <= '9')
			value = value * 10 + (*c - '0');
	return static_cast<int>(value);
}

struct TickMatch
{
	int targetId;
	int casterId;
	int spellId;
};

static bool ResolveTickTarget(const char* name, int spellId, const char* spellName, int casterId, TickMatch& out)
{
	if (!name || !*name || !spellName || !*spellName) return false;

	char key[64];
	MobNameKey(name, key, sizeof(key));
	char spellKey[64];
	SpellKey(spellName, spellKey, sizeof(spellKey));

	const uint32_t now = NowMs();
	std::scoped_lock lock(s_dmgMutex);

	for (;;)
	{
		SpellBinding* best = nullptr;
		uint32_t      bestError = 0;
		for (SpellBinding& b : s_bindings)
		{
			if ((casterId != 0 && b.casterId != casterId)
				|| (strcmp(b.targetKey, key) != 0 && strcmp(b.targetInternalKey, key) != 0)
				|| !((spellId > 0 && b.spellId == spellId) || strcmp(b.spellKey, spellKey) == 0))
				continue;

			const uint32_t phase = (now - b.anchorMs) % kDotTickMs;
			const uint32_t error = std::min(phase, kDotTickMs - phase);
			if (!best || error < bestError)
			{
				best = &b;
				bestError = error;
			}
		}

		if (!best)
		{
			if (s_dmgDebug.load(std::memory_order_relaxed))
			{
				int keyHits = 0, spellHits = 0, casterHits = 0;
				for (const SpellBinding& b : s_bindings)
				{
					keyHits += strcmp(b.targetKey, key) == 0 || strcmp(b.targetInternalKey, key) == 0;
					spellHits += (spellId > 0 && b.spellId == spellId) || strcmp(b.spellKey, spellKey) == 0;
					casterHits += casterId == 0 || b.casterId == casterId;
				}
				WriteChatf("\ag[MQEQGFX]\ax \atNOMATCH\ax key='%s' spell=%d spellKey='%s' bindings=%d keyHits=%d spellHits=%d casterHits=%d",
					key, spellId, spellKey, static_cast<int>(s_bindings.size()), keyHits, spellHits, casterHits);
			}
			return false;
		}

		PlayerClient* spawn = GetSpawnByID(best->targetId);
		if (!spawn && s_dmgDebug.load(std::memory_order_relaxed))
			WriteChatf("\ag[MQEQGFX]\ax \atSTALE\ax binding target=%d is gone", best->targetId);
		if (spawn)
		{
			best->anchorMs = now;
			out = { best->targetId, best->casterId, best->spellId };
			return true;
		}

		const int stale = best->targetId;
		s_bindings.erase(std::remove_if(s_bindings.begin(), s_bindings.end(),
			[stale](const SpellBinding& b) { return b.targetId == stale; }), s_bindings.end());
		s_bindingCount.store(s_bindings.size(), std::memory_order_relaxed);
	}
}

static void OnTokenDamage(const mq::TokenTextParam& param)
{
	int targetIdx = -1;
	int damageIdx = 0;
	int spellIdx = 1;
	int casterIdx = -1;
	bool fromMe = false;

	switch (param.StringID)
	{
	case 12956: break;
	case 12954: casterIdx = 2; break;
	case 9072:  targetIdx = 0; damageIdx = 1; spellIdx = 2; fromMe = true; break;
	case 13327: targetIdx = 0; damageIdx = 1; spellIdx = 2; casterIdx = 3; break;
	default: return;
	}

	const int needed = std::max({ targetIdx, damageIdx, spellIdx, casterIdx }) + 1;
	if (static_cast<int>(param.Tokens.size()) < needed) return;

	const int me = pLocalPlayer ? static_cast<int>(pLocalPlayer->SpawnID) : 0;
	const int damage = TokenAmount(param.Tokens[damageIdx]);
	std::string spellText;
	int spellId = ParseSpellToken(param.Tokens[spellIdx].c_str(), spellText);
	const char* spellName = spellText.c_str();

	int attackerId = fromMe ? me : 0;
	int targetId = me;
	if (targetIdx >= 0)
	{
		const char* targetName = param.Tokens[targetIdx].c_str();
		TickMatch match{};
		if (ResolveTickTarget(targetName, spellId, spellName, attackerId, match))
		{
			targetId = match.targetId;
			attackerId = match.casterId;
			if (spellId <= 0)
				spellId = match.spellId;
		}
		else
		{
			if (s_dmgDebug.load(std::memory_order_relaxed))
			{
				WriteChatf("\ag[MQEQGFX]\ax \atUNBOUND\ax target='%s'(len %d) spell='%s' caster=%d bindings=%d",
					targetName, static_cast<int>(strlen(targetName)), spellName, attackerId,
					static_cast<int>(s_bindingCount.load(std::memory_order_relaxed)));
			}

			if (pSpawnManager)
			{
				PlayerClient* spawn = pSpawnManager->GetSpawnByName(targetName);
				targetId = spawn ? static_cast<int>(spawn->SpawnID) : 0;
				if (casterIdx >= 0)
				{
					PlayerClient* caster = pSpawnManager->GetSpawnByName(param.Tokens[casterIdx].c_str());
					attackerId = caster ? static_cast<int>(caster->SpawnID) : 0;
				}
				BindSpellLanding(attackerId, targetId, spellId);
			}
		}
	}
	else if (casterIdx >= 0 && pSpawnManager)
	{
		PlayerClient* caster = pSpawnManager->GetSpawnByName(param.Tokens[casterIdx].c_str());
		attackerId = caster ? static_cast<int>(caster->SpawnID) : 0;
	}

	DamageEvent ev{ attackerId, targetId, damage, spellId, 0, false, 0, SuccessfulHitFlag_OverTime, NowMs(),
		kDamageSourceToken };
	strncpy_s(ev.spellName, sizeof(ev.spellName), spellName, _TRUNCATE);

	if (s_dmgDebug.load(std::memory_order_relaxed))
	{
		WriteChatf("\ag[MQEQGFX]\ax \atDOT\ax id=%d atk=%d tgt=%d dmg=%d spell=%d(%s) bindings=%d t=%u",
			param.StringID, attackerId, targetId, damage, spellId, spellName,
			static_cast<int>(s_bindingCount.load(std::memory_order_relaxed)), ev.timestampMs);
	}

	PushDamageEvent(ev);
}

int ParseSpellToken(const char* token, std::string& name)
{
	int spellId = 0;
	name = token;
	if (!name.empty() && name[0] == ITEM_TAG_CHAR)
	{
		SpellLinkInfo link{};
		if (ParseSpellLink(name, link))
		{
			spellId = link.spellID;
			name = link.spellName;
		}
	}
	if (spellId <= 0)
	{
		EQ_Spell* spell = GetSpellByName(name.c_str());
		spellId = spell ? spell->ID : 0;
	}
	return spellId;
}

class PlayerHitHook
{
public:
	DETOUR_TRAMPOLINE_DEF_MEMBER(PlayerHitHook, bool, IWasHit_Trampoline, (void*, void*, void*, int, int))
	bool IWasHit_Detour(void* hitInfo, void* outFlag, void* launchData, int extra0, int extra1)
	{
		if (hitInfo)
		{
			const uint8_t* p = static_cast<const uint8_t*>(hitInfo);
			if (p[0x38] == 0xE7)
			{
				BindSpellLanding(*reinterpret_cast<const uint16_t*>(p + 2),
					*reinterpret_cast<const uint16_t*>(p), *reinterpret_cast<const int32_t*>(p + 4));
			}
		}
		return IWasHit_Trampoline(hitInfo, outFlag, launchData, extra0, extra1);
	}
};

static uintptr_t s_hitDetourAddr = 0;
static bool      s_hitScanned = false;

void InstallTokenDamageTap()
{
	if (s_tokenTapInstalled) return;
	if (!s_hitScanned && eqlib::EQGameBaseAddress)
	{
		s_hitScanned = true;
		const uintptr_t hit = eqgfx::scan::Find(eqgfx::scan::Game(), eqgfx::sig::PlayerZoneClient__IWasHit);
		if (hit && EzDetour(hit, &PlayerHitHook::IWasHit_Detour, &PlayerHitHook::IWasHit_Trampoline))
			s_hitDetourAddr = hit;
		WriteChatf("\ag[MQEQGFX]\ax spell landing hook %s", s_hitDetourAddr ? "installed" : "NOT found (DoT targets use name lookup)");
	}
	for (size_t i = 0; i < std::size(kTokenDamageIds); ++i)
		s_tokenCallbackIds[i] = AddTokenMessageCmd(kTokenDamageIds[i], OnTokenDamage);
	s_tokenTapInstalled = true;
}

void RemoveTokenDamageTap()
{
	if (!s_tokenTapInstalled) return;
	if (s_hitDetourAddr)
	{
		RemoveDetour(s_hitDetourAddr);
		s_hitDetourAddr = 0;
	}
	s_hitScanned = false;
	{
		std::scoped_lock lock(s_dmgMutex);
		s_bindings.clear();
	}
	for (size_t i = 0; i < std::size(kTokenDamageIds); ++i)
	{
		RemoveTokenMessageCmd(kTokenDamageIds[i], s_tokenCallbackIds[i]);
		s_tokenCallbackIds[i] = 0;
	}
	s_tokenTapInstalled = false;
}

#if defined(CEverQuest__ReportSuccessfulHit_x) && defined(CEverQuest__ReportSuccessfulHeal_x)

class CEverQuestDmgHook
{
public:
	DETOUR_TRAMPOLINE_DEF_MEMBER(CEverQuestDmgHook, bool, ReportHit_Trampoline, (EQSuccessfulHit*, bool, int))
	bool ReportHit_Detour(EQSuccessfulHit* hit, bool showText, int p3)
	{
		if (hit)
		{
			DumpRawReport("HIT", reinterpret_cast<const uint8_t*>(hit), sizeof(EQSuccessfulHit));
			RecordHitEvent(*hit);
		}
		return ReportHit_Trampoline(hit, showText, p3);
	}

	DETOUR_TRAMPOLINE_DEF_MEMBER(CEverQuestDmgHook, int, ReportHeal_Trampoline, (EQSuccessfulHeal*))
	int ReportHeal_Detour(EQSuccessfulHeal* heal)
	{
		if (heal)
		{
			DumpRawReport("HEAL", reinterpret_cast<const uint8_t*>(heal), sizeof(EQSuccessfulHeal));
			RecordHealEvent(*heal);
		}
		return ReportHeal_Trampoline(heal);
	}
};

static uintptr_t s_dmgHitAddr = 0;
static uintptr_t s_dmgHealAddr = 0;
static bool      s_dmgTapFailed = false;

void InstallDamageTap()
{
	if (s_dmgTapInstalled || s_dmgTapFailed) return;
	if (!CEverQuest__ReportSuccessfulHit || !CEverQuest__ReportSuccessfulHeal) return;
	s_dmgHitAddr = CEverQuest__ReportSuccessfulHit;
	if (!EzDetour(s_dmgHitAddr,
		&CEverQuestDmgHook::ReportHit_Detour, &CEverQuestDmgHook::ReportHit_Trampoline))
	{
		s_dmgHitAddr = 0;
		s_dmgTapFailed = true;
		return;
	}
	s_dmgHealAddr = CEverQuest__ReportSuccessfulHeal;
	if (!EzDetour(s_dmgHealAddr,
		&CEverQuestDmgHook::ReportHeal_Detour, &CEverQuestDmgHook::ReportHeal_Trampoline))
	{
		s_dmgHealAddr = 0;
		RemoveDetour(s_dmgHitAddr);
		s_dmgHitAddr = 0;
		s_dmgTapFailed = true;
		return;
	}
	s_dmgTapInstalled = true;
}

void RemoveDamageTap()
{
	if (!s_dmgTapInstalled) return;
	if (s_dmgHitAddr)  { RemoveDetour(s_dmgHitAddr);  s_dmgHitAddr = 0; }
	if (s_dmgHealAddr) { RemoveDetour(s_dmgHealAddr); s_dmgHealAddr = 0; }
	s_dmgTapInstalled = false;
}
#else
void InstallDamageTap() {}
void RemoveDamageTap() {}
#endif

} // namespace eqgfx
