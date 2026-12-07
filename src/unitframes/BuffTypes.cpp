#include "BuffTypes.h"

#include "../ui/MissingBuffs.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>
#include <string>

namespace eqgfx::unitframes {

static constexpr uint32_t Bit(int cls)
{
	return 1u << static_cast<uint32_t>(cls);
}

static constexpr uint32_t kManaUsers = Bit(Cleric) | Bit(Paladin) | Bit(Ranger) | Bit(Shadowknight) | Bit(Druid)
	| Bit(Shaman) | Bit(Necromancer) | Bit(Wizard) | Bit(Mage) | Bit(Enchanter) | Bit(Beastlord);
static constexpr uint32_t kMelee = Bit(Warrior) | Bit(Paladin) | Bit(Ranger) | Bit(Shadowknight) | Bit(Monk)
	| Bit(Rogue) | Bit(Beastlord) | Bit(Berserker);
static constexpr uint32_t kTanks = Bit(Warrior) | Bit(Paladin) | Bit(Shadowknight);
static constexpr uint32_t kAll = 0xFFFFFFFFu;
static constexpr uint32_t kSnarers = Bit(Druid) | Bit(Ranger) | Bit(Necromancer) | Bit(Shadowknight) | Bit(Bard);

enum Need
{
	N_None = 0,
	N_Tank = 1,
	N_Engaged = 2,
	N_Fleeing = 4,
};

enum Immunity
{
	I_None = -1,
	I_Slow = 0,
	I_Snare = 1,
	I_Count
};

using Match = bool (*)(EQ_Spell*);

struct Choice
{
	int         cls;
	const char* label;
};

struct TypeDef
{
	Choice   labels[3];
	uint32_t recipients;
	bool     debuff;
	int      need;
	int      immunity;
	Match    match;
};

static bool Effect(EQ_Spell* sp, int spa, int64_t& base)
{
	const int n = sp->GetNumEffects();
	for (int i = 0; i < n; ++i)
		if (sp->GetEffectAttrib(i) == spa)
		{
			base = sp->GetEffectBase(i);
			return true;
		}
	return false;
}

static bool Lowers(EQ_Spell* sp, int spa)
{
	int64_t b = 0;
	return Effect(sp, spa, b) && b < 0;
}

static bool Raises(EQ_Spell* sp, int spa)
{
	int64_t b = 0;
	return Effect(sp, spa, b) && b > 0;
}

static bool Has(EQ_Spell* sp, int spa)
{
	int64_t b = 0;
	return Effect(sp, spa, b);
}

static bool HpSlot(EQ_Spell* sp, int sub)
{
	return GetSpellCategory(sp) == SPELLCAT_HP_BUFFS && GetSpellSubcategory(sp) == sub;
}

static bool Lasting(EQ_Spell* sp)
{
	return sp->DurationCap > 0 || sp->DurationType > 0;
}

static bool CastBy(EQ_Spell* sp, uint32_t mask)
{
	return IsSpellUsableForClass(sp, mask);
}

static constexpr TypeDef kTypes[] = {
	{ { { Cleric, "Aegolism" } }, kAll, false, N_None, I_None, [](EQ_Spell* sp) {
		return HpSlot(sp, SPELLCAT_AEGOLISM) || HpSlot(sp, SPELLCAT_SYMBOL); } },
	{ { { Druid, "Skin" }, { Ranger, "Ranger HP" } }, kAll, false, N_None, I_None, [](EQ_Spell* sp) {
		return HpSlot(sp, SPELLCAT_HP_TYPE_ONE); } },
	{ { { Paladin, "Brell's" }, { Ranger, "Ranger Strength" } }, kAll, false, N_None, I_None, [](EQ_Spell* sp) {
		return HpSlot(sp, SPELLCAT_HP_TYPE_TWO); } },
	{ { { Shaman, "Focus" } }, kAll, false, N_None, I_None, [](EQ_Spell* sp) {
		return HpSlot(sp, SPELLCAT_SHIELDING); } },
	{ { { Druid, "Regen" }, { Shaman, "Regen" } }, kAll, false, N_None, I_None, [](EQ_Spell* sp) {
		return sp->IsBeneficialSpell() && Lasting(sp) && (Raises(sp, SPA_HP) || GetSpellCategory(sp) == SPELLCAT_REGEN
			|| GetSpellSubcategory(sp) == SPELLCAT_HEALTH); } },
	{ { { Enchanter, "Haste" }, { Shaman, "Haste" } }, kMelee, false, N_None, I_None, [](EQ_Spell* sp) {
		return HasSPA(sp, SPA_HASTE, true); } },
	{ { { Enchanter, "Clarity" }, { Beastlord, "Spiritual Vigor" } }, kManaUsers, false, N_None, I_None, [](EQ_Spell* sp) {
		return sp->IsBeneficialSpell() && Lasting(sp) && (Raises(sp, SPA_MANA) || GetSpellSubcategory(sp) == SPELLCAT_MANA
			|| GetSpellSubcategory(sp) == SPELLCAT_HEALTH_MANA); } },
	{ { { Ranger, "Predator" } }, kMelee, false, N_None, I_None, [](EQ_Spell* sp) {
		return GetSpellCategory(sp) == SPELLCAT_STATISTIC_BUFFS && GetSpellSubcategory(sp) == SPELLCAT_ATTACK; } },
	{ { { Druid, "Damage Shield" }, { Mage, "Damage Shield" }, { Ranger, "Damage Shield" } }, kTanks, false, N_Tank, I_None,
		[](EQ_Spell* sp) { return HasSPA(sp, SPA_DAMAGE_SHIELD, true); } },

	{ { { Shaman, "Slow" }, { Enchanter, "Slow" }, { Beastlord, "Slow" } }, kAll, true, N_Engaged, I_Slow, [](EQ_Spell* sp) {
		return HasSPA(sp, SPA_HASTE, false) || GetSpellSubcategory(sp) == SPELLCAT_SLOW; } },
	{ { { Enchanter, "Tash" } }, kAll, true, N_Engaged, I_None, [](EQ_Spell* sp) {
		return (GetSpellSubcategory(sp) == SPELLCAT_RESIST_DEBUFFS || Lowers(sp, SPA_RESIST_MAGIC)) && CastBy(sp, Bit(Enchanter)); } },
	{ { { Shaman, "Malo" }, { Mage, "Malo" } }, kAll, true, N_Engaged, I_None, [](EQ_Spell* sp) {
		return (GetSpellSubcategory(sp) == SPELLCAT_RESIST_DEBUFFS || Lowers(sp, SPA_RESIST_MAGIC))
			&& CastBy(sp, Bit(Shaman) | Bit(Mage)); } },
	{ { { Shaman, "Cripple" }, { Enchanter, "Cripple" } }, kAll, true, N_Engaged, I_None, [](EQ_Spell* sp) {
		return GetSpellSubcategory(sp) == SPELLCAT_DISEMPOWERING || GetSpellCategory(sp) == SPELLCAT_DISEMPOWERING
			|| (!sp->IsBeneficialSpell() && (Lowers(sp, SPA_STR) || Lowers(sp, SPA_DEX) || Lowers(sp, SPA_ATTACK_POWER))); } },
	{ { { Druid, "Snare" }, { Ranger, "Snare" }, { Necromancer, "Snare" } }, kAll, true, N_Fleeing, I_Snare,
		[](EQ_Spell* sp) {
			return HasSPA(sp, SPA_MOVEMENT_RATE, false) || Has(sp, SPA_ROOT) || Has(sp, SPA_ENTHRALL)
				|| GetSpellSubcategory(sp) == SPELLCAT_SNARE; } },
};

static constexpr size_t kTypeCount = sizeof(kTypes) / sizeof(kTypes[0]);

static int s_icons[kTypeCount];
static bool s_iconsInit = false;

static std::mutex            s_immuneMutex;
static std::set<std::string> s_immune[I_Count];

static uint32_t ClassBit(PlayerClient* sp)
{
	const int cls = sp ? sp->GetClass() : 0;
	return cls >= Warrior && cls <= Berserker ? Bit(cls) : 0u;
}

static const char* LabelFor(const TypeDef& def, uint32_t group)
{
	if (def.immunity == I_Snare)
		return (group & kSnarers) ? "Snare" : nullptr;
	for (const Choice& c : def.labels)
		if (c.label && (group & Bit(c.cls)))
			return c.label;
	return nullptr;
}

static bool IsGroupTank(PlayerClient* sp)
{
	if (pLocalPC && pLocalPC->Group)
	{
		auto* group = pLocalPC->Group;
		const int n = static_cast<int>(group->GetMaxGroupSize());
		bool anyTankRole = false;
		for (int i = 0; i < n; ++i)
			if (CGroupMember* m = group->GetGroupMember(i); m && m->GetRole(GroupRoleTank))
			{
				anyTankRole = true;
				if (m->GetPlayer() == sp)
					return true;
			}
		if (anyTankRole)
			return false;
	}
	return (ClassBit(sp) & kTanks) != 0;
}

static bool OwnedByPlayer(PlayerClient* sp)
{
	if (!sp->MasterID)
		return false;
	PlayerClient* master = GetSpawnByID(sp->MasterID);
	return master && master->Type == SPAWN_PLAYER;
}

static bool Immune(PlayerClient* sp, int kind)
{
	if (kind < 0)
		return false;
	std::lock_guard<std::mutex> lock(s_immuneMutex);
	return s_immune[kind].count(sp->DisplayedName) != 0;
}

uint32_t GroupClassMask()
{
	uint32_t mask = ClassBit(pLocalPlayer.get());
	if (pLocalPC && pLocalPC->Group)
	{
		auto* group = pLocalPC->Group;
		const uint32_t n = group->GetMaxGroupSize();
		for (uint32_t i = 0; i < n; ++i)
			if (CGroupMember* m = group->GetGroupMember(static_cast<int>(i)))
				mask |= ClassBit(m->GetPlayer());
	}
	return mask;
}

void BuffTypesChat(const char* line)
{
	if (!line || !pTarget)
		return;
	int kind = I_None;
	if (std::strstr(line, "immune to changes in its attack speed"))
		kind = I_Slow;
	else if (std::strstr(line, "immune to changes in its run speed") || std::strstr(line, "immune to snare"))
		kind = I_Snare;
	if (kind == I_None)
		return;
	std::lock_guard<std::mutex> lock(s_immuneMutex);
	if (s_immune[kind].size() < 4096)
		s_immune[kind].insert(pTarget->DisplayedName);
}

void MissingFor(PlayerClient* sp, const std::vector<int>& spellIds, std::vector<MissingLine>& out)
{
	out.clear();
	if (!sp)
		return;
	if (!s_iconsInit)
	{
		std::fill(std::begin(s_icons), std::end(s_icons), -1);
		s_iconsInit = true;
	}
	const bool npc = sp->Type == SPAWN_NPC;
	if (npc)
	{
		if (OwnedByPlayer(sp))
			return;
		const int con = ConColor(sp);
		if (con == CONCOLOR_GREY || con == CONCOLOR_GREEN)
			return;
	}
	const uint32_t group = GroupClassMask();
	const uint32_t who = ClassBit(sp);
	const float hp = sp->HPMax > 0 ? 100.0f * static_cast<float>(sp->HPCurrent) / static_cast<float>(sp->HPMax) : 100.0f;

	bool present[kTypeCount] = {};
	for (int id : spellIds)
	{
		EQ_Spell* spell = id > 0 ? GetSpellByID(id) : nullptr;
		if (!spell)
			continue;
		for (size_t t = 0; t < kTypeCount; ++t)
			if (!present[t] && kTypes[t].debuff == npc && kTypes[t].match(spell))
			{
				present[t] = true;
				if (s_icons[t] < 0 && spell->SpellIcon > 0)
					s_icons[t] = spell->SpellIcon;
			}
	}

	for (size_t t = 0; t < kTypeCount; ++t)
	{
		const TypeDef& def = kTypes[t];
		if (def.debuff != npc || present[t])
			continue;
		const char* label = LabelFor(def, group);
		if (!label)
			continue;
		if (!npc && who && !(def.recipients & who))
			continue;
		if ((def.need & N_Tank) && !IsGroupTank(sp))
			continue;
		if ((def.need & N_Engaged) && hp >= 99.5f)
			continue;
		if ((def.need & N_Fleeing) && hp > 30.0f)
			continue;
		if (Immune(sp, def.immunity))
			continue;
		out.push_back({ label, s_icons[t], def.debuff });
	}

	if (!npc && pLocalPlayer && sp->SpawnID == pLocalPlayer->SpawnID)
		for (const auto& [label, icon] : ui::MissingCustomLines())
			out.push_back({ label, icon, false });
}

} // namespace eqgfx::unitframes
