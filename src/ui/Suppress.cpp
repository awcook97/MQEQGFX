#include "Suppress.h"
#include "MissingBuffs.h"
#include "Actions.h"
#include "ChatLog.h"
#include "ClassProfile.h"
#include "Controls.h"
#include "HotButtons.h"
#include "Layouts.h"
#include "NativeUi.h"
#include "../Detours.h"
#include "../PerfOptions.h"
#include "../PerfStats.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace eqgfx::ui {

struct KnownWindow
{
	const char* name;
	Skin        skin;
};

static constexpr KnownWindow kKnownWindows[] = {
	{ "PlayerWindow", Skin::Hide },
	{ "TargetWindow", Skin::Hide },
	{ "TargetOfTargetWindow", Skin::Hide },
	{ "GroupWindow", Skin::Hide },
	{ "PetInfoWindow", Skin::Hide },
	{ "ExtendedTargetWnd", Skin::Hide },
	{ "RaidWindow", Skin::Hide },
	{ "CastingWindow", Skin::Hide },
	{ "BuffWindow", Skin::Hide },
	{ "ShortDurationBuffWindow", Skin::Hide },
	{ "CastSpellWnd", Skin::Gems },
	{ "SelectorWnd", Skin::Generic },
	{ "ActionsWindow", Skin::Actions },
	{ "CombatAbilityWnd", Skin::CombatAbilities },
	{ "CompassWindow", Skin::Generic },
	{ "SpellBookWnd", Skin::SpellBook },
	{ "InventoryWindow", Skin::Inventory },
	{ kChatName, Skin::Chat },
	{ "AAWindow", Skin::AltAbilities },
	{ "BandolierWnd", Skin::Bandolier },
	{ "KeyRingWnd", Skin::KeyRing },
	{ "MMGW_ManageWnd", Skin::Mercenary },
	{ kBagsName, Skin::Bags },
};

static constexpr size_t kMaxSkinned = 128;
static constexpr size_t kMaxWindowName = 200;

static std::vector<SkinnedWindow> s_windows;
static UiDebug s_debug;

static constexpr size_t kMaxHidden = 64;
static std::array<const CXWnd*, kMaxHidden> s_hidden = {};
static size_t s_hiddenCount = 0;

static bool s_mirror = false;
static std::unordered_set<const CXWnd*> s_mirrored;
struct MirrorCheck
{
	const void* vtable = nullptr;
	uint32_t    at = 0;
	bool        covered = false;
};
static std::unordered_map<const CXWnd*, MirrorCheck> s_mirrorChecks;

static bool s_hookInstalled = false;
static bool s_hookTried = false;
static std::vector<CXWnd*> s_chatTops;
static std::vector<CXWnd*> s_bagWnds;
static std::unordered_set<CXWnd*> s_flagged;
static bool s_hotButtonHookInstalled = false;
static bool s_hotButtonHookTried = false;

static bool IsHidden(const CXWnd* wnd)
{
	for (size_t i = 0; i < s_hiddenCount; ++i)
		if (s_hidden[i] == wnd)
			return true;
	return false;
}

static void RefreshClipRects(CXWnd* wnd)
{
	if (!wnd->IsVisible())
		return;
	if (wnd->IsScreenClipRectDirty())
		wnd->GetScreenClipRect();
	if (wnd->IsMinimized())
		return;
	for (CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
		RefreshClipRects(child);
}

class CXWndDrawHook
{
public:
	DETOUR_TRAMPOLINE_DEF_MEMBER(CXWndDrawHook, int, DoAllDrawing_Trampoline, ())
	int DoAllDrawing_Detour()
	{
		CXWnd* self = reinterpret_cast<CXWnd*>(this);
		if (!self->GetParentWindow())
		{
			const bool skip = (s_hiddenCount && IsHidden(self))
				|| (!s_mirrored.empty() && !s_debug.keepNative && s_mirrored.count(self));
			if (skip)
			{
				RefreshClipRects(self);
				return 0;
			}
		}
		return DoAllDrawing_Trampoline();
	}
};

static bool RunOurHotButton(const CHotButtonWnd* wnd, int slot)
{
	if (s_debug.keepNative || ProfileClass().empty() || slot < 0 || slot >= kHotSlots)
		return false;
	for (const SkinnedWindow& w : s_windows)
	{
		if (w.skin != Skin::Hotbar || !w.wnd || w.wnd != wnd)
			continue;
		const HotButton& b = ButtonAt(w.bar, HotBarPage(w.bar), slot);
		if (!b.Empty())
			RunButton(b);
		return true;
	}
	return false;
}

class HotButtonHook
{
public:
	DETOUR_TRAMPOLINE_DEF_MEMBER(HotButtonHook, void, DoHotButton_Trampoline, (int, BOOL, const KeyCombo*))
	void DoHotButton_Detour(int slot, BOOL mouseClick, const KeyCombo* combo)
	{
		if (!RunOurHotButton(reinterpret_cast<const CHotButtonWnd*>(this), slot))
			DoHotButton_Trampoline(slot, mouseClick, combo);
	}
};

static void InstallHotButtonHook()
{
	if (s_hotButtonHookInstalled || s_hotButtonHookTried || !CHotButtonWnd__DoHotButton)
		return;
	s_hotButtonHookTried = true;
	s_hotButtonHookInstalled = EzDetour(CHotButtonWnd__DoHotButton, &HotButtonHook::DoHotButton_Detour,
		&HotButtonHook::DoHotButton_Trampoline);
	if (!s_hotButtonHookInstalled)
		WriteChatf("\ag[MQEQGFX]\ax native ui: could not hook the hot button keys");
}

static void InstallDrawHook()
{
	if (s_hookInstalled || s_hookTried || !CXWnd__DoAllDrawing)
		return;
	s_hookTried = true;
	s_hookInstalled = EzDetour(CXWnd__DoAllDrawing, &CXWndDrawHook::DoAllDrawing_Detour,
		&CXWndDrawHook::DoAllDrawing_Trampoline);
	if (!s_hookInstalled)
		WriteChatf("\ag[MQEQGFX]\ax native ui: could not hook window drawing, replaced windows stay as they are");
}

static void RemoveDrawHook()
{
	s_hiddenCount = 0;
	s_hookTried = false;
	s_hotButtonHookTried = false;
	if (s_hotButtonHookInstalled)
	{
		RemoveDetour(CHotButtonWnd__DoHotButton);
		s_hotButtonHookInstalled = false;
	}
	if (!s_hookInstalled)
		return;
	RemoveDetour(CXWnd__DoAllDrawing);
	s_hookInstalled = false;
}

static bool IsLiveTopWindow(const CXWnd* wnd)
{
	if (!wnd || !pWndMgr)
		return false;
	for (const CXWnd* top : pWndMgr->pWindows)
		if (top == wnd)
			return true;
	return false;
}

static bool Flag(CXWnd* wnd)
{
	if (!(wnd->WindowStyle & CWS_NOHITTEST))
	{
		wnd->WindowStyle |= CWS_NOHITTEST;
		s_flagged.insert(wnd);
	}
	return s_flagged.count(wnd) != 0;
}

static void DropClickThrough(SkinnedWindow& w)
{
	w.clickThrough = nullptr;
}

static void SetClickThrough(SkinnedWindow& w, CXWnd* want)
{
	w.clickThrough = want && Flag(want) ? want : nullptr;
}

static void ReconcileFlags(bool keepWanted)
{
	std::unordered_set<CXWnd*> wanted;
	if (keepWanted)
	{
		for (const SkinnedWindow& w : s_windows)
			if (w.clickThrough)
				wanted.insert(w.clickThrough);
		wanted.insert(s_chatTops.begin(), s_chatTops.end());
		wanted.insert(s_bagWnds.begin(), s_bagWnds.end());
	}
	for (auto it = s_flagged.begin(); it != s_flagged.end();)
	{
		CXWnd* wnd = *it;
		if (wanted.count(wnd))
		{
			++it;
			continue;
		}
		if (IsLiveTopWindow(wnd))
			wnd->WindowStyle &= ~CWS_NOHITTEST;
		it = s_flagged.erase(it);
	}
}

static int ReleaseAllClickThrough()
{
	int cleared = 0;
	if (pWndMgr)
	{
		for (CXWnd* top : pWndMgr->pWindows)
		{
			if (!top || top->GetParentWindow() || !(top->WindowStyle & CWS_NOHITTEST))
				continue;
			bool ours = s_flagged.count(top) != 0
				|| std::find(s_chatTops.begin(), s_chatTops.end(), top) != s_chatTops.end()
				|| std::find(s_bagWnds.begin(), s_bagWnds.end(), top) != s_bagWnds.end();
			if (!ours)
			{
				const CXStr* name = top->GetWindowName();
				for (const SkinnedWindow& w : s_windows)
					ours |= w.clickThrough == top || (name && ci_equals(w.name, name->c_str()));
			}
			if (!ours)
				continue;
			top->WindowStyle &= ~CWS_NOHITTEST;
			++cleared;
		}
	}
	for (SkinnedWindow& w : s_windows)
		w.clickThrough = nullptr;
	s_chatTops.clear();
	s_bagWnds.clear();
	s_flagged.clear();
	return cleared;
}

static void ChatTops(std::vector<CXWnd*>& out)
{
	out.clear();
	CChatWindowManager* cm = pChatManager.get();
	if (!cm)
		return;
	for (CChatWindow* chat : cm->ChatWindows)
	{
		if (!chat)
			continue;
		CXWnd* top = chat;
		while (top->GetParentWindow())
			top = top->GetParentWindow();
		if (std::find(out.begin(), out.end(), top) == out.end())
			out.push_back(top);
	}
}

static void PulseChat(SkinnedWindow& w)
{
	std::vector<CXWnd*> tops;
	ChatTops(tops);
	const bool ours = w.replace && !tops.empty() && !s_debug.keepNative && s_hookInstalled;

	s_chatTops.clear();
	w.wnd = w.replace && !tops.empty() ? tops.front() : nullptr;
	if (!ours)
		return;
	for (CXWnd* t : tops)
	{
		if (Flag(t))
			s_chatTops.push_back(t);
		if (s_hiddenCount < kMaxHidden)
			s_hidden[s_hiddenCount++] = t;
	}
}

static void OpenBags(std::vector<CXWnd*>& out)
{
	out.clear();
	CContainerMgr* mgr = pContainerMgr.get();
	if (!mgr)
		return;
	for (CContainerWnd* wnd : mgr->pContainerWnds)
		if (wnd && wnd->IsVisible() && wnd->Container
			&& wnd->Location.GetLocation() == eItemContainerPossessions)
			out.push_back(wnd);
}

static void PulseBags(SkinnedWindow& w)
{
	std::vector<CXWnd*> bags;
	OpenBags(bags);
	const bool ours = w.replace && !s_debug.keepNative && s_hookInstalled;

	s_bagWnds.clear();
	w.wnd = w.replace && !bags.empty() ? bags.front() : nullptr;
	if (!ours)
		return;
	for (CXWnd* b : bags)
	{
		if (Flag(b))
			s_bagWnds.push_back(b);
		if (s_hiddenCount < kMaxHidden)
			s_hidden[s_hiddenCount++] = b;
	}
}

static void ForgetWindows()
{
	s_bagWnds.clear();
	s_chatTops.clear();
	s_flagged.clear();
	s_hiddenCount = 0;
	s_mirrored.clear();
	s_mirrorChecks.clear();
	for (SkinnedWindow& w : s_windows)
	{
		w.wnd = nullptr;
		w.clickThrough = nullptr;
	}
	ForgetControlCache();
	ForgetIconSheets();
}

static bool SetReplace(SkinnedWindow& w, bool on)
{
	if (w.replace == on)
		return false;
	w.replace = on;
	MarkUiSettingsDirty();
	return true;
}

static void ListWindows()
{
	WriteChatf("\ag[MQEQGFX]\ax native ui: draw hook %s, %d hidden", s_hookInstalled ? "\agon\ax" : "\aroff\ax", HiddenCount());
	for (const SkinnedWindow& w : s_windows)
		WriteChatf("\ag[MQEQGFX]\ax   %s %s%s", w.replace ? "\ag[ours]\ax  " : "\a-w[stock]\ax ", w.name.c_str(),
			w.wnd ? "" : " \a-w(not loaded)\ax");
}

static void PulseMirror()
{
	if (!s_mirror || !s_hookInstalled || !pWndMgr)
		return;
	const uint32_t now = static_cast<uint32_t>(EQGetTime());
	const bool menus = perf::Get().mirrorMenus;
	for (CXWnd* top : pWndMgr->ParentAndContextMenuWindows)
	{
		if (!top || top->GetParentWindow() || !top->IsVisible() || IsHidden(top))
			continue;
		if (!menus && (top == pContextMenuManager || HasOpenDropdown(top)))
			continue;
		if (const CXStr* name = top->GetWindowName(); name && !name->empty() && perf::KeepStock(name->c_str()))
			continue;
		MirrorCheck& check = s_mirrorChecks[top];
		const void* vtable = top->GetVFTable();
		if (check.vtable != vtable || now - check.at >= 1000)
		{
			check.vtable = vtable;
			check.at = now;
			check.covered = FirstUncovered(top) == nullptr;
		}
		if (check.covered)
			s_mirrored.insert(top);
	}
}

static void ListMirror()
{
	WriteChatf("\ag[MQEQGFX]\ax mirror ui: %s, %d drawn", s_mirror ? "\agon\ax" : "\aroff\ax", MirroredCount());
	WriteChatf("\ag[MQEQGFX]\ax %s", MapStatus().c_str());
	for (const MirrorRow& row : MirrorReport())
		WriteChatf("\ag[MQEQGFX]\ax   %s %s%s%s", row.ours ? "\ag[native]\ax" : row.mirrored ? "\ag[mirror]\ax" : "\a-w[stock]\ax ",
			row.name.c_str(), row.reason.empty() ? "" : " \a-w", row.reason.c_str());
}

std::vector<SkinnedWindow>& SkinnedWindows() { return s_windows; }
UiDebug& Debug()                              { return s_debug; }
bool DrawHookInstalled()                      { return s_hookInstalled; }
int  HiddenCount()                            { return static_cast<int>(s_hiddenCount); }
bool MirrorEnabled()                          { return s_mirror; }
bool IsMirrored(const CXWnd* wnd)             { return s_mirrored.count(wnd) != 0; }
bool HiddenByUs(const CXWnd* wnd)             { return IsHidden(wnd); }
int  MirroredCount()                          { return static_cast<int>(s_mirrored.size()); }

void SetMirror(bool on)
{
	if (s_mirror == on)
		return;
	s_mirror = on;
	if (!on)
	{
		s_mirrored.clear();
		s_mirrorChecks.clear();
	}
	MarkUiSettingsDirty();
}

std::vector<MirrorRow> MirrorReport()
{
	std::vector<MirrorRow> rows;
	if (!pWndMgr || GetGameState() != GAMESTATE_INGAME)
		return rows;
	for (CXWnd* top : pWndMgr->ParentAndContextMenuWindows)
	{
		if (!top || top->GetParentWindow() || !top->IsVisible())
			continue;
		MirrorRow row;
		const CXStr* name = top->GetWindowName();
		row.name = name ? name->c_str() : "(unnamed)";
		row.ours = IsHidden(top) && !IsMirrored(top);
		row.mirrored = IsMirrored(top);
		if (!row.ours && !row.mirrored)
		{
			if (name && !name->empty() && perf::KeepStock(name->c_str()))
				row.reason = "kept stock";
			else if (!perf::Get().mirrorMenus && top == pContextMenuManager)
				row.reason = "menus kept stock";
			else if (const char* uncovered = FirstUncovered(top))
				row.reason = uncovered;
			else if (!s_mirror)
				row.reason = "mirror off";

		}
		rows.push_back(std::move(row));
	}
	return rows;
}

SkinnedWindow* FindSkinned(std::string_view name)
{
	for (SkinnedWindow& w : s_windows)
		if (ci_equals(w.name, name))
			return &w;
	return nullptr;
}

SkinnedWindow& AddSkinned(std::string_view name, Skin skin)
{
	if (SkinnedWindow* w = FindSkinned(name))
		return *w;
	SkinnedWindow w;
	w.name = std::string(name);
	w.skin = skin;
	s_windows.push_back(std::move(w));
	return s_windows.back();
}

SkinnedWindow* TryAddSkinned(std::string_view name)
{
	if (SkinnedWindow* w = FindSkinned(name))
		return w;
	if (s_windows.size() >= kMaxSkinned || name.empty() || name.size() > kMaxWindowName)
		return nullptr;
	return &AddSkinned(name);
}

void InitNativeUi()
{
	s_windows.clear();
	s_windows.reserve(kMaxSkinned);
	for (const KnownWindow& known : kKnownWindows)
		AddSkinned(known.name, known.skin);
	for (int bar = 0; bar < kHotBars; ++bar)
	{
		char name[32];
		if (bar == 0)
			strcpy_s(name, "HotButtonWnd");
		else
			sprintf_s(name, "HotButtonWnd%d", bar + 1);
		AddSkinned(name, Skin::Hotbar).bar = bar;
	}
	InitControls();
	LoadUiSettings();
}

void ShutdownNativeUi()
{
	for (SkinnedWindow& w : s_windows)
	{
		SetClickThrough(w, nullptr);
		if (w.skin == Skin::Chat || w.skin == Skin::Bags)
		{
			SkinnedWindow restore = w;
			restore.replace = false;
			if (w.skin == Skin::Chat)
				PulseChat(restore);
			else
				PulseBags(restore);
		}
	}
	ReconcileFlags(false);
	ReleaseAllClickThrough();
	RemoveDrawHook();
	ShutdownControls();
	FlushUiSettings();
	FlushProfile();
	ForgetWindows();
}

void NativeUiCleanUI()  { ForgetWindows(); }
void NativeUiReloadUI() { ForgetWindows(); }

void PulseNativeUi()
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::NativeUiPulse);
	PulseUiSettings();

	s_hiddenCount = 0;
	s_mirrored.clear();
	if (GetGameState() != GAMESTATE_INGAME)
	{
		for (SkinnedWindow& w : s_windows)
		{
			SetClickThrough(w, nullptr);
			w.wnd = nullptr;
		}
		s_chatTops.clear();
		s_bagWnds.clear();
		ReconcileFlags(false);
		return;
	}

	RunQueuedActions();
	RunChatLinks();

	bool any = false;
	bool hotbars = false;
	for (SkinnedWindow& w : s_windows)
	{
		if (w.skin == Skin::Chat)
		{
			PulseChat(w);
			any |= w.wnd != nullptr;
			continue;
		}
		if (w.skin == Skin::Bags)
		{
			PulseBags(w);
			any |= w.wnd != nullptr;
			continue;
		}
		CXWnd* found = FindMQ2Window(w.name.c_str());
		if (w.clickThrough != found)
			DropClickThrough(w);
		CXWnd* live = w.replace ? found : nullptr;
		w.wnd = live;

		const bool ours = live && !s_debug.keepNative;
		SetClickThrough(w, ours && s_hookInstalled && w.skin != Skin::Generic ? live : nullptr);
		if (!live)
			continue;
		any = true;
		hotbars |= w.skin == Skin::Hotbar;
		if (ours && s_hiddenCount < kMaxHidden)
			s_hidden[s_hiddenCount++] = live;
	}

	if (any || s_mirror)
		InstallDrawHook();
	if (hotbars)
		InstallHotButtonHook();

	ReconcileFlags(true);
	PulseMirror();
	PulseSideEffectGauges();
}

void NativeUiIncomingChat(const char* line, unsigned long color) { AddEqChat(line, static_cast<uint32_t>(color)); }
void NativeUiWriteChat(const char* line, int color)               { AddMqChat(line, color); }

std::string ReplaceList()
{
	std::string list;
	for (const SkinnedWindow& w : s_windows)
		if (w.replace)
			list += (list.empty() ? "" : ",") + w.name;
	return list;
}

void ApplyReplaceList(std::string_view list)
{
	std::vector<std::string> names;
	for (const std::string& name : split(std::string(list), ','))
		if (!name.empty())
			names.push_back(name);
	for (const std::string& name : names)
		TryAddSkinned(name);
	for (SkinnedWindow& w : s_windows)
		SetReplace(w, std::find_if(names.begin(), names.end(),
			[&](const std::string& n) { return ci_equals(n, w.name); }) != names.end());
}

bool NativeUiCommand(const char* szLine)
{
	char szArg[MAX_STRING] = { 0 };
	GetArg(szArg, szLine, 2);
	char szState[MAX_STRING] = { 0 };
	GetArg(szState, szLine, 3);

	if (!szArg[0] || ci_equals(szArg, "list"))
	{
		ListWindows();
		return true;
	}

	if (ci_equals(szArg, "layout") || ci_equals(szArg, "theme"))
		return LayoutCommand(szLine);

	if (ci_equals(szArg, "missing"))
		return MissingBuffsCommand(GetNextArg(szLine, 2));

	if (ci_equals(szArg, "mirror"))
	{
		if (ci_equals(szState, "list"))
		{
			ListMirror();
			return true;
		}
		SetMirror(ci_equals(szState, "on") ? true : ci_equals(szState, "off") ? false : !s_mirror);
		WriteChatf("\ag[MQEQGFX]\ax mirror ui: %s", s_mirror ? "\agon\ax" : "\aroff\ax");
		return true;
	}

	if (ci_equals(szArg, "hits"))
	{
		const bool clear = ci_equals(szState, "clear");
		int stuck = 0, fixed = 0;
		if (pWndMgr)
		{
			for (CXWnd* top : pWndMgr->pWindows)
			{
				if (!top || top->GetParentWindow() || !(top->WindowStyle & CWS_NOHITTEST))
					continue;
				const CXStr* name = top->GetWindowName();
				const bool owned = s_flagged.count(top) != 0;
				bool wanted = false;
				for (const SkinnedWindow& w : s_windows)
					wanted |= w.clickThrough == top;
				wanted |= std::find(s_chatTops.begin(), s_chatTops.end(), top) != s_chatTops.end();
				wanted |= std::find(s_bagWnds.begin(), s_bagWnds.end(), top) != s_bagWnds.end();
				bool known = false;
				for (const SkinnedWindow& w : s_windows)
					known |= name && ci_equals(w.name, name->c_str());
				if (!wanted)
					++stuck;
				WriteChatf("\ag[MQEQGFX]\ax   %s %s%s", wanted ? "\ag[ours, wanted]\ax" : owned ? "\ay[ours, stale]\ax" : "\a-w[not ours]\ax",
					name ? name->c_str() : "(unnamed)", known ? "" : " \a-w(not a listed window)\ax");
				if (clear && !wanted && (owned || known))
				{
					top->WindowStyle &= ~CWS_NOHITTEST;
					s_flagged.erase(top);
					++fixed;
				}
			}
		}
		WriteChatf("\ag[MQEQGFX]\ax click-through: %d owned, %d top windows flagged but not wanted%s",
			static_cast<int>(s_flagged.size()), stuck, clear ? "" : " (use: /eqgfx ui hits clear)");
		if (clear)
			WriteChatf("\ag[MQEQGFX]\ax click-through: cleared %d", fixed);
		return true;
	}

	if (ci_equals(szArg, "mapdebug"))
	{
		SetMapDebug(ci_equals(szState, "on") ? true : ci_equals(szState, "off") ? false : !MapDebug());
		WriteChatf("\ag[MQEQGFX]\ax mirror map debug: %s", MapDebug() ? "\agon\ax" : "\aroff\ax");
		WriteChatf("\ag[MQEQGFX]\ax %s", MapStatus().c_str());
		return true;
	}

	if (ci_equals(szArg, "native"))
	{
		s_debug.keepNative = ci_equals(szState, "on") ? true : ci_equals(szState, "off") ? false : !s_debug.keepNative;
		WriteChatf("\ag[MQEQGFX]\ax native ui: EQ %s drawing replaced windows", s_debug.keepNative ? "keeps" : "stops");
		return true;
	}

	const bool on = !ci_equals(szState, "off");
	if (ci_equals(szArg, "all"))
	{
		for (SkinnedWindow& w : s_windows)
			SetReplace(w, on);
		WriteChatf("\ag[MQEQGFX]\ax native ui: every listed window %s", on ? "\agours\ax" : "\aystock\ax");
		if (!on)
			WriteChatf("\ag[MQEQGFX]\ax click-through: cleared %d", ReleaseAllClickThrough());
		return true;
	}

	SkinnedWindow* w = FindSkinned(szArg);
	if (!w)
	{
		if (!on)
		{
			WriteChatf("\ag[MQEQGFX]\ax native ui: %s is not replaced", szArg);
			return true;
		}
		if (std::strlen(szArg) > kMaxWindowName || !FindMQ2Window(szArg))
		{
			WriteChatf("\ag[MQEQGFX]\ax native ui: no window named %s", szArg);
			return true;
		}
		w = TryAddSkinned(szArg);
		if (!w)
		{
			WriteChatf("\ag[MQEQGFX]\ax native ui: too many windows listed");
			return true;
		}
	}
	const bool state = szState[0] ? on : !w->replace;
	SetReplace(*w, state);
	WriteChatf("\ag[MQEQGFX]\ax native ui: %s %s", w->name.c_str(), state ? "\agours\ax" : "\aystock\ax");
	return true;
}

} // namespace eqgfx::ui
