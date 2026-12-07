#include "MQEQGFX.h"

#include "PatternScan.h"
#include "PerfStats.h"
#include "Signatures.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>

namespace eqgfx {

std::mutex             s_castMutex;
std::vector<CastEvent> s_castEvents;

static void OnCastStart(int spellId, int spawnId, uint32_t castTimeMs)
{
	spawnId = static_cast<uint16_t>(spawnId);
	CDisplay* display = pDisplay.get();
	uint32_t timestamp = display ? display->TimeStamp : 0;

	UnitsNoteCastStart(spellId, spawnId, castTimeMs);
	SpellFxNoteCastStart(spellId, spawnId, castTimeMs);
	WatchCastStart(spellId, spawnId, castTimeMs);

	std::scoped_lock lock(s_castMutex);
	if (s_castEvents.size() >= kMaxCastEvents)
		s_castEvents.erase(s_castEvents.begin());
	s_castEvents.push_back({ spellId, spawnId, castTimeMs, timestamp });
}

bool s_castTapInstalled  = false;
bool s_castTapFailed     = false;
bool s_castTrackerOwned  = false;

using fEqgfxCastCallback          = void (*)(int spellId, int spawnId, uint32_t castTimeMs);
using fAddStartCastingCallback    = int  (*)(fEqgfxCastCallback);
using fRemoveStartCastingCallback = void (*)(int);
static fRemoveStartCastingCallback s_fnRemoveCastCallback = nullptr;

static int       s_castCallbackId    = -1;
static uintptr_t s_castDetourAddr    = 0;
static bool      s_castScanned       = false;

DETOUR_TRAMPOLINE_DEF(void, StartCasting_Trampoline, (void*, void*))
static void StartCasting_Detour(void* pThis, void* param2)
{
	if (param2)
	{
		int spellId = *static_cast<const int*>(param2);
		int spawnId = static_cast<uint16_t>(static_cast<const int*>(param2)[1]);
		uint32_t castTimeMs = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(param2) + 6);

		OnCastStart(spellId, spawnId, castTimeMs);

		if (pDisplay && spellId > 0 && spawnId > 0 && castTimeMs > 100)
		{
			PlayerClient* pSpawn = GetSpawnByID(spawnId);
			if (pSpawn && pSpawn != pLocalPlayer && pSpawn->CastingData.SpellID == -1)
			{
				pSpawn->CastingData.SpellID  = spellId;
				pSpawn->CastingData.SpellETA = static_cast<uint32_t>(pDisplay->TimeStamp + castTimeMs);
			}
		}
	}

	StartCasting_Trampoline(pThis, param2);
}

static void SweepExpiredCastingData(bool all = false)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::CastSweep);
	if (!pDisplay || !pSpawnList)
		return;

	uint32_t now = pDisplay->TimeStamp;
	for (PlayerClient* pSpawn = pSpawnList; pSpawn; pSpawn = pSpawn->pNext)
	{
		if (pSpawn == pLocalPlayer)
			continue;

		auto& cd = pSpawn->CastingData;
		if (cd.SpellID != -1 && cd.SpellETA != 0 && (all || now >= cd.SpellETA))
		{
			cd.SpellID  = -1;
			cd.SpellETA = 0;
		}
	}
}

class SpawnCastExtType : public MQ2Type
{
public:
	enum class Members { CastTimeLeft = 1 };

	SpawnCastExtType() : MQ2Type("EQGFXSpawnCast")
	{
		ScopedTypeMember(Members, CastTimeLeft);
	}

	bool GetMember(MQVarPtr VarPtr, const char* Member, char*, MQTypeVar& Dest) override
	{
		MQTypeMember* pMember = FindMember(Member);
		if (!pMember)
			return false;

		PlayerClient* pSpawn = mq::datatypes::MQ2SpawnType::GetSpawnPtr(VarPtr);
		if (!pSpawn || !pDisplay)
			return false;

		switch (static_cast<Members>(pMember->ID))
		{
		case Members::CastTimeLeft:
			Dest.Int64 = 0;
			Dest.Type = mq::datatypes::pTimeStampType;
			if (pSpawn->CastingData.SpellETA)
			{
				int64_t delta = static_cast<int64_t>(pSpawn->CastingData.SpellETA) - static_cast<int64_t>(pDisplay->TimeStamp);
				if (delta > 0)
					Dest.Int64 = delta;
			}
			return true;
		}
		return false;
	}
};

static SpawnCastExtType* s_castExtType = nullptr;
static constexpr const char* kCastExtTypeNames[] = { "spawn", "target" };

void InstallCastTap()
{
	if (s_castTapInstalled || s_castTapFailed)
		return;

	if (HMODULE hMain = GetModuleHandleA("MQ2Main.dll"))
	{
		auto add = reinterpret_cast<fAddStartCastingCallback>(
			GetProcAddress(hMain, "AddStartCastingCallback"));
		auto remove = reinterpret_cast<fRemoveStartCastingCallback>(
			GetProcAddress(hMain, "RemoveStartCastingCallback"));
		if (add && remove)
		{
			s_fnRemoveCastCallback = remove;
			s_castCallbackId = add(OnCastStart);
			s_castTapInstalled = true;
			return;
		}
	}

	if (s_castScanned || !eqlib::EQGameBaseAddress)
		return;
	s_castScanned = true;

	const uintptr_t startCasting = eqgfx::scan::Find(eqgfx::scan::Game(), eqgfx::sig::CEverQuest__StartCasting);
	if (!startCasting || !EzDetour(startCasting, StartCasting_Detour, StartCasting_Trampoline))
	{
		s_castTapFailed = true;
		return;
	}
	s_castDetourAddr = startCasting;

	MQ2Type* spawnType = FindMQ2DataType("spawn");
	if (spawnType && !spawnType->FindMember("CastTimeLeft"))
	{
		s_castExtType = new SpawnCastExtType();
		for (const char* name : kCastExtTypeNames)
			AddMQ2TypeExtension(name, s_castExtType);
	}

	s_castTrackerOwned = true;
	s_castTapInstalled = true;
}

void RemoveCastTap()
{
	if (s_castCallbackId != -1 && s_fnRemoveCastCallback)
	{
		s_fnRemoveCastCallback(s_castCallbackId);
		s_castCallbackId = -1;
	}

	if (s_castDetourAddr)
	{
		RemoveDetour(s_castDetourAddr);
		s_castDetourAddr = 0;
	}

	if (s_castTrackerOwned && GetGameState() == GAMESTATE_INGAME)
		SweepExpiredCastingData(true);

	if (s_castExtType)
	{
		for (const char* name : kCastExtTypeNames)
			RemoveMQ2TypeExtension(name, s_castExtType);
		delete s_castExtType;
		s_castExtType = nullptr;
	}

	s_castTrackerOwned = false;
	s_castTapInstalled = false;
}

void PulseCastTap()
{
	if (!s_castTapInstalled)
		InstallCastTap();
	if (s_castTrackerOwned)
		SweepExpiredCastingData();
}

std::mutex                  s_interruptMutex;
std::vector<InterruptEvent> s_interruptEvents;

static uint32_t NowMs()
{
	CDisplay* display = pDisplay.get();
	return display ? display->TimeStamp : 0;
}

static std::unordered_map<int, int> s_interruptSerials;

static void PushInterruptEvent(const InterruptEvent& ev)
{
	{
		std::scoped_lock lock(s_interruptMutex);
		if (!s_interruptEvents.empty())
		{
			const InterruptEvent& last = s_interruptEvents.back();
			if (last.spawnId == ev.spawnId && last.spellId == ev.spellId && ev.timestampMs - last.timestampMs < 500)
				return;
		}
		if (s_interruptEvents.size() >= kMaxInterruptEvents)
			s_interruptEvents.erase(s_interruptEvents.begin());
		s_interruptEvents.push_back(ev);
		++s_interruptSerials[ev.spawnId];
	}

	if (ev.spawnId > 0)
	{
		UnitsNoteCastInterrupt(ev.spawnId);
		SpellFxNoteCastInterrupt(ev.spawnId);
	}
}

static void ReportInterrupt(uint8_t kind, const std::string& name, const char* spellToken)
{
	InterruptEvent ev{};
	ev.kind = kind;
	ev.timestampMs = NowMs();

	std::string spellName;
	if (spellToken && *spellToken)
		ev.spellId = ParseSpellToken(spellToken, spellName);
	strncpy_s(ev.spellName, sizeof(ev.spellName), spellName.c_str(), _TRUNCATE);

	if (!name.empty())
	{
		PlayerClient* spawn = pSpawnManager ? pSpawnManager->GetSpawnByName(name.c_str()) : nullptr;
		ev.spawnId = spawn ? static_cast<int>(spawn->SpawnID) : 0;
	}
	else
	{
		ev.spawnId = pLocalPlayer ? static_cast<int>(pLocalPlayer->SpawnID) : 0;
	}

	if (s_dmgDebug.load(std::memory_order_relaxed))
	{
		WriteChatf("\ag[MQEQGFX]\ax \atINTERRUPT\ax kind=%d name='%s' spawn=%d spell=%d(%s)",
			ev.kind, name.c_str(), ev.spawnId, ev.spellId, ev.spellName);
	}

	PushInterruptEvent(ev);
}

static bool EndsWith(const std::string& text, const char* suffix)
{
	const size_t n = strlen(suffix);
	return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

struct CastWatch
{
	int      spawnId;
	int      spellId;
	uint32_t eta;
	bool     seen;
};

static std::vector<CastWatch> s_castWatches;

static constexpr uint32_t kInterruptSlackMs = 250;

static void ReportCastInterrupt(int spawnId, int spellId, uint32_t eta, uint32_t now)
{
	if (s_dmgDebug.load(std::memory_order_relaxed))
		WriteChatf("\ag[MQEQGFX]\ax \atCASTEND\ax spawn=%d spell=%d eta=%u now=%u early", spawnId, spellId, eta, now);

	InterruptEvent ev{};
	ev.spellId = spellId;
	ev.spawnId = spawnId;
	ev.kind = kInterruptSpell;
	ev.timestampMs = NowMs();
	if (EQ_Spell* sp = GetSpellByID(spellId))
		strncpy_s(ev.spellName, sizeof(ev.spellName), sp->Name, _TRUNCATE);
	PushInterruptEvent(ev);
}

void WatchCastStart(int spellId, int spawnId, uint32_t castTimeMs)
{
	if (castTimeMs <= 100 || !pDisplay)
		return;

	const uint32_t now = pDisplay->TimeStamp;
	auto it = std::find_if(s_castWatches.begin(), s_castWatches.end(),
		[spawnId](const CastWatch& w) { return w.spawnId == spawnId; });
	if (it != s_castWatches.end())
	{
		if (it->seen && now + kInterruptSlackMs < it->eta)
			ReportCastInterrupt(spawnId, it->spellId, it->eta, now);
		s_castWatches.erase(it);
	}
	s_castWatches.push_back({ spawnId, spellId, now + castTimeMs, false });
}

void PulseCastInterrupts()
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::CastSweep);
	if (s_castWatches.empty() || !pDisplay)
		return;

	const uint32_t now = pDisplay->TimeStamp;
	for (auto it = s_castWatches.begin(); it != s_castWatches.end();)
	{
		PlayerClient* spawn = GetSpawnByID(it->spawnId);
		const bool live = spawn && spawn->CastingData.SpellID == it->spellId;

		if (live)
			it->seen = true;

		if (!spawn || now >= it->eta + kInterruptSlackMs || (!live && !it->seen && now >= it->eta))
		{
			it = s_castWatches.erase(it);
			continue;
		}

		if (!live && it->seen)
		{
			if (now + kInterruptSlackMs < it->eta)
				ReportCastInterrupt(it->spawnId, it->spellId, it->eta, now);
			it = s_castWatches.erase(it);
			continue;
		}
		++it;
	}
}

void NoteInterruptLine(const char* line)
{
	if (!line) return;
	std::string text(line);

	uint8_t kind = kInterruptSpell;
	bool hasSpell = true;
	if (EndsWith(text, " spell is interrupted."))
		text.resize(text.size() - strlen(" spell is interrupted."));
	else if (EndsWith(text, " spell fizzles!"))
	{
		kind = kInterruptFizzle;
		text.resize(text.size() - strlen(" spell fizzles!"));
	}
	else if (EndsWith(text, " casting is interrupted."))
	{
		hasSpell = false;
		text.resize(text.size() - strlen(" casting is interrupted."));
	}
	else if (EndsWith(text, " casting has been interrupted."))
	{
		hasSpell = false;
		text.resize(text.size() - strlen(" casting has been interrupted."));
	}
	else
	{
		return;
	}

	std::string name;
	std::string spellPart;
	if (text == "Your")
	{
	}
	else if (text.compare(0, 5, "Your ") == 0 && hasSpell)
	{
		spellPart = text.substr(5);
	}
	else if (hasSpell)
	{
		const size_t possessive = text.find("'s ");
		if (possessive == std::string::npos)
			return;
		name = text.substr(0, possessive);
		spellPart = text.substr(possessive + 3);
	}
	else if (EndsWith(text, "'s"))
	{
		name = text.substr(0, text.size() - 2);
	}
	else
	{
		return;
	}

	ReportInterrupt(kind, name, spellPart.c_str());
}

int InterruptSerial(int spawnId)
{
	std::scoped_lock lock(s_interruptMutex);
	auto it = s_interruptSerials.find(spawnId);
	return it == s_interruptSerials.end() ? 0 : it->second;
}

} // namespace eqgfx
