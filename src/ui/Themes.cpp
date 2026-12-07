#include "Themes.h"

#include "ClassProfile.h"
#include "HotButtons.h"
#include "Layouts.h"
#include "MissingBuffs.h"
#include "NativeUi.h"
#include "Suppress.h"

#include "../unitframes/UnitWindow.h"

#include <mq/Plugin.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>

namespace eqgfx::ui {

using settings::json;

static constexpr float kMargin = 4.0f;
static constexpr float kGap = 4.0f;
static constexpr float kBarGap = 2.0f;
static constexpr float kBarPad = 4.0f;
static constexpr float kGroupWidth = 190.0f;
static constexpr float kBuffSpacing = 2.0f;
static constexpr int   kMaxDiscPages = 10;
static constexpr const char* kCombat = "CombatAbilities";
static constexpr const char* kDiscSet = "Discs";
static std::string BeforeThemeName()
{
	const std::time_t now = std::time(nullptr);
	std::tm local = {};
	localtime_s(&local, &now);
	char name[64];
	std::strftime(name, sizeof(name), "before theme %Y-%m-%d %H-%M-%S", &local);
	return name;
}

static constexpr const char* kThemeNames[] = { "big", "small", "optimal" };
static constexpr const char* kThemeSizeNames[] = { "small", "medium", "large" };
static constexpr const char* kSideNames[] = { "left", "right", "bottom", "top", "surround" };

struct Chrome
{
	ImVec2 pad{ 8.0f, 8.0f };
	ImVec2 spacing{ 8.0f, 4.0f };
	float  font = 16.0f;
	float  title = 21.0f;
	float  frame = 19.0f;
	float  line = 23.0f;
	float  scroll = 14.0f;
};

static Chrome ChromeFor(float textScale)
{
	Chrome c;
	if (!ImGui::GetCurrentContext())
		return c;

	const ImGuiStyle& s = ImGui::GetStyle();
	c.pad = s.WindowPadding;
	c.spacing = s.ItemSpacing;
	c.scroll = s.ScrollbarSize;

	const float base = s.FontSizeBase > 0.0f ? s.FontSizeBase : ImGui::GetFontSize();
	const float global = std::max(s.FontScaleMain, 0.01f) * std::max(s.FontScaleDpi, 0.01f);
	c.font = std::round(std::max(base, 6.0f) * global * std::clamp(textScale, 0.5f, 4.0f));
	c.frame = c.font + s.FramePadding.y * 2.0f;
	c.title = c.frame;
	c.line = c.frame + c.spacing.y;
	return c;
}

static ImVec2 WithChrome(ImVec2 body, const Chrome& c)
{
	return ImVec2(std::floor(body.x + c.pad.x * 2.0f), std::floor(body.y + c.pad.y * 2.0f + c.title));
}

struct Style
{
	float  cell;
	float  gemCell;
	ImVec2 chat;
	float  unitWidth;
	float  panel;
	float  discSize;
	int    discRows;
	float  rowShare;
	bool   centerHud;
	float  unitScale;
	float  textScale;
	Chrome chrome;
};

static float ThemeSizeMul(ThemeSize size)
{
	switch (size)
	{
	case ThemeSize::Small: return 0.8f;
	case ThemeSize::Large: return 1.25f;
	default:               return 1.0f;
	}
}

static float PieceScale(float base, float piece)
{
	return std::clamp(base * std::clamp(piece, 0.25f, 4.0f), 0.3f, 4.0f);
}

static Style StyleFor(Theme theme, float screenH, ThemeSize size, const ThemeScale& sc)
{
	const float base = std::clamp(screenH / 1080.0f, 0.6f, 3.0f) * ThemeSizeMul(size)
		* std::clamp(sc.master, 0.25f, 4.0f);
	const float ub = PieceScale(base, sc.bars);
	const float ug = PieceScale(base, sc.gems);
	const float uc = PieceScale(base, sc.chat);
	const float up = PieceScale(base, sc.panels);
	const float uu = PieceScale(base, sc.units);
	auto px = [](float v, float u) { return std::floor(v * u); };
	Style st;
	switch (theme)
	{
	case Theme::Big:
		st = { px(48.0f, ub), px(52.0f, ug), ImVec2(px(560.0f, uc), px(300.0f, uc)), 1.2f * uu, 1.15f * up,
			px(48.0f, ub), 3, 0.66f, false, uu, base * 1.05f, Chrome{} };
		break;
	case Theme::Small:
		st = { px(32.0f, ub), px(34.0f, ug), ImVec2(px(420.0f, uc), px(200.0f, uc)), 0.85f * uu, 0.85f * up,
			px(32.0f, ub), 2, 0.5f, false, uu, base * 0.92f, Chrome{} };
		break;
	default:
		st = { px(40.0f, ub), px(44.0f, ug), ImVec2(px(500.0f, uc), px(240.0f, uc)), 1.0f * uu, 1.0f * up,
			px(40.0f, ub), 3, 0.6f, true, uu, base, Chrome{} };
		break;
	}
	st.chrome = ChromeFor(st.textScale);
	return st;
}

struct Box
{
	ImVec2 min;
	ImVec2 max;

	float W() const { return max.x - min.x; }
	float H() const { return max.y - min.y; }
};

static bool Overlaps(const Box& a, const Box& b, float gap)
{
	return a.min.x < b.max.x + gap && b.min.x < a.max.x + gap && a.min.y < b.max.y + gap && b.min.y < a.max.y + gap;
}

namespace {
enum class Kind { Window, Bar, Unit };
}

struct Item
{
	std::string        id;
	Kind               kind = Kind::Window;
	ImVec2             base;
	ImVec2             size;
	Box                box;
	ImVec2             target;
	ImVec2             pivot;
	bool               placed = false;
	int                tier = 0;
	float              minScale = 0.6f;
	int                count = 0;
	int                columns = 1;
	float              cell = 0.0f;
	float              baseCell = 0.0f;
	float              content = 0.0f;
	unitframes::Window unit = unitframes::Window::Player;
};

struct Plan
{
	Box               zone;
	std::vector<Item> items;
};

static int StableColumns(int n, int want)
{
	n = std::max(n, 1);
	want = std::clamp(want, 1, n);
	const int rows = (n + want - 1) / want;
	return std::max(1, (n + rows - 1) / rows);
}

static ImVec2 BarSize(int n, int cols, float cell)
{
	const int rows = (std::max(n, 1) + cols - 1) / cols;
	return ImVec2(kBarPad * 2.0f + cols * cell, kBarPad * 2.0f + rows * cell);
}

static void Resize(Item& it, float scale)
{
	switch (it.kind)
	{
	case Kind::Bar:
		it.cell = std::clamp(std::floor(it.baseCell * scale), 16.0f, 192.0f);
		it.size = BarSize(it.count, it.columns, it.cell);
		break;
	case Kind::Unit:
		it.size = ImVec2(std::max(std::floor(it.base.x * scale), 60.0f), it.base.y);
		break;
	default:
		it.size = ImVec2(std::floor(it.base.x * scale), std::floor(it.base.y * scale));
		break;
	}
}

static float GapBetween(const Item& a, const Item& b)
{
	return a.kind == Kind::Bar && b.kind == Kind::Bar ? kBarGap : kGap;
}

static bool Fits(const Plan& plan, size_t idx, const Box& b)
{
	const Box& z = plan.zone;
	if (b.min.x < z.min.x || b.min.y < z.min.y || b.max.x > z.max.x || b.max.y > z.max.y)
		return false;
	for (size_t j = 0; j < plan.items.size(); ++j)
		if (j != idx && plan.items[j].placed && Overlaps(b, plan.items[j].box, GapBetween(plan.items[idx], plan.items[j])))
			return false;
	return true;
}

static bool FindSpot(const Plan& plan, size_t idx, ImVec2 target, ImVec2 pivot, Box& out)
{
	const Item& it = plan.items[idx];
	const float w = it.size.x;
	const float h = it.size.y;
	std::vector<float> xs{ plan.zone.min.x, plan.zone.max.x - w, target.x - pivot.x * w };
	std::vector<float> ys{ plan.zone.min.y, plan.zone.max.y - h, target.y - pivot.y * h };
	for (size_t j = 0; j < plan.items.size(); ++j)
	{
		const Item& o = plan.items[j];
		if (j == idx || !o.placed)
			continue;
		const float g = GapBetween(it, o);
		xs.insert(xs.end(), { o.box.max.x + g, o.box.min.x - g - w, o.box.min.x, o.box.max.x - w });
		ys.insert(ys.end(), { o.box.max.y + g, o.box.min.y - g - h, o.box.min.y, o.box.max.y - h });
	}

	bool found = false;
	float best = 0.0f;
	for (float fx : xs)
		for (float fy : ys)
		{
			const float x = std::floor(fx);
			const float y = std::floor(fy);
			const Box b{ ImVec2(x, y), ImVec2(x + w, y + h) };
			if (!Fits(plan, idx, b))
				continue;
			const float dx = x + pivot.x * w - target.x;
			const float dy = y + pivot.y * h - target.y;
			const float d = dx * dx + dy * dy;
			if (!found || d < best)
			{
				found = true;
				best = d;
				out = b;
			}
		}
	return found;
}

static bool Place(Plan& plan, int idx, ImVec2 target, ImVec2 pivot)
{
	if (idx < 0)
		return false;
	Item& it = plan.items[idx];
	it.target = target;
	it.pivot = pivot;
	it.placed = false;
	for (float scale = 1.0f; scale >= it.minScale - 0.001f; scale *= 0.9f)
	{
		Resize(it, scale);
		Box b;
		if (FindSpot(plan, static_cast<size_t>(idx), target, pivot, b))
		{
			it.box = b;
			it.placed = true;
			return true;
		}
	}
	Resize(it, 1.0f);
	return false;
}

static bool PlaceExact(Plan& plan, int idx, ImVec2 corner, ImVec2 pivot)
{
	if (idx < 0)
		return false;
	Item& it = plan.items[idx];
	it.target = corner;
	it.pivot = pivot;
	it.placed = false;
	for (float scale = 1.0f; scale >= it.minScale - 0.001f; scale *= 0.9f)
	{
		Resize(it, scale);
		const float x = std::floor(corner.x - pivot.x * it.size.x);
		const float y = std::floor(corner.y - pivot.y * it.size.y);
		const Box b{ ImVec2(x, y), ImVec2(x + it.size.x, y + it.size.y) };
		if (Fits(plan, static_cast<size_t>(idx), b))
		{
			it.box = b;
			it.placed = true;
			return true;
		}
	}
	Resize(it, 1.0f);
	return false;
}

static int Verify(Plan& plan)
{
	const size_t n = plan.items.size();
	for (int pass = 0; pass < 4; ++pass)
	{
		bool clean = true;
		for (size_t i = 0; i < n; ++i)
			for (size_t j = i + 1; j < n; ++j)
			{
				Item& a = plan.items[i];
				Item& b = plan.items[j];
				if (!a.placed || !b.placed || !Overlaps(a.box, b.box, 0.0f))
					continue;
				clean = false;
				b.placed = false;
				const ImVec2 target = b.target;
				const ImVec2 pivot = b.pivot;
				Place(plan, static_cast<int>(j), target, pivot);
			}
		if (clean)
			return 0;
	}
	int overlaps = 0;
	for (size_t i = 0; i < n; ++i)
		for (size_t j = i + 1; j < n; ++j)
			if (plan.items[i].placed && plan.items[j].placed && Overlaps(plan.items[i].box, plan.items[j].box, 0.0f))
			{
				plan.items[j].placed = false;
				++overlaps;
			}
	return overlaps;
}

static Box ScreenZone()
{
	float x0 = 0.0f, y0 = 0.0f, x1 = 1920.0f, y1 = 1080.0f;
	const ImGuiViewport* vp = ImGui::GetCurrentContext() ? ImGui::GetMainViewport() : nullptr;
	if (vp && vp->Size.x > 0.0f && vp->Size.y > 0.0f)
	{
		x0 = vp->Pos.x;
		y0 = vp->Pos.y;
		x1 = vp->Pos.x + vp->Size.x;
		y1 = vp->Pos.y + vp->Size.y;
	}
	else if (pScreenXMax && pScreenYMax && ScreenXMax > 0 && ScreenYMax > 0)
	{
		x1 = static_cast<float>(ScreenXMax);
		y1 = static_cast<float>(ScreenYMax);
	}
	return { ImVec2(std::ceil(x0 + kMargin), std::ceil(y0 + kMargin)),
		ImVec2(std::floor(x1 - kMargin), std::floor(y1 - kMargin)) };
}

static std::string VisibleName(const std::string& id)
{
	return id.substr(0, id.find("##"));
}

struct Present
{
	std::unordered_set<std::string> names;
	std::unordered_set<int>         ids;
};

static void NoteAltCommand(Present& p, const std::string& cmd)
{
	size_t start = 0;
	while (start < cmd.size())
	{
		size_t end = cmd.find('\n', start);
		if (end == std::string::npos)
			end = cmd.size();
		std::string line = mq::to_lower_copy(cmd.substr(start, end - start));
		start = end + 1;
		const size_t first = line.find_first_not_of(" \t");
		if (first == std::string::npos || line.compare(first, 5, "/alt ") != 0)
			continue;
		size_t at = line.find_first_not_of(' ', first + 5);
		if (at == std::string::npos)
			continue;
		const size_t wordEnd = line.find(' ', at);
		const std::string word = line.substr(at, wordEnd == std::string::npos ? std::string::npos : wordEnd - at);
		if ((word != "act" && word != "activate") || wordEnd == std::string::npos)
			continue;
		const char* digits = line.c_str() + wordEnd;
		char* stop = nullptr;
		const long id = std::strtol(digits, &stop, 10);
		if (stop != digits)
			p.ids.insert(static_cast<int>(id));
	}
}

static void NoteButton(Present& p, const HotButton& b)
{
	if (b.Empty())
		return;
	if (b.timer == ButtonTimer::AA && !b.timerKey.empty())
		p.names.insert(mq::to_lower_copy(b.timerKey));
	if (!b.label.empty() && (b.timer == ButtonTimer::AA || b.timer == ButtonTimer::None))
		p.names.insert(mq::to_lower_copy(b.label));
	NoteAltCommand(p, b.cmd);
}

struct OwnedAA
{
	CAltAbilityData* ability;
	std::string      name;
};

static int TypeRank(int type)
{
	switch (type)
	{
	case 3:  return 0;
	case 2:  return 1;
	case 1:  return 2;
	default: return 3;
	}
}

static std::vector<OwnedAA> ActivatableAAs()
{
	std::vector<OwnedAA> out;
	if (!pAltAdvManager || !pLocalPC || !pLocalPlayer || !pDBStr)
		return out;
	const int level = pLocalPlayer->Level;
	std::unordered_set<int> groups;

	auto add = [&](CAltAbilityData* ab) {
		if (!ab || !groups.insert(ab->GroupID).second)
			return;
		if (ab->SpellID <= 0 && ab->ReuseTimer <= 0)
			return;
		const char* name = pDBStr->GetString(ab->nName, eAltAbilityName);
		if (!name || !*name)
			return;
		out.push_back({ ab, name });
	};

	for (int n = 0; n < AA_CHAR_MAX_REAL; ++n)
	{
		const int id = pLocalPC->GetAlternateAbilityId(n);
		if (id < 0)
			continue;
		CAltAbilityData* owned = GetAAById(id, level);
		if (!owned)
			owned = GetAAById(id);
		if (owned && pLocalPC->HasAlternateAbility(owned->Index))
			add(owned);
	}

	if (pAltAdvManager->abilities)
	{
		const int cls = pLocalPlayer->GetClass();
		std::unordered_set<int> walked;
		for (CAltAbilityData** it = pAltAdvManager->abilities->WalkFirst(); it; it = pAltAdvManager->abilities->WalkNext(it))
		{
			CAltAbilityData* ab = *it;
			if (!ab || !(ab->Classes & (1 << cls)) || groups.count(ab->GroupID) || !walked.insert(ab->GroupID).second)
				continue;
			add(pAltAdvManager->GetOwnedAbilityFromGroupID(pLocalPC, ab->GroupID));
		}
	}

	std::sort(out.begin(), out.end(), [](const OwnedAA& a, const OwnedAA& b) {
		const int ra = TypeRank(a.ability->Type);
		const int rb = TypeRank(b.ability->Type);
		return ra != rb ? ra < rb : ci_less()(a.name, b.name);
	});
	return out;
}

static HotButton AAButton(const OwnedAA& a)
{
	HotButton b;
	b.label = a.name;
	b.cmd = "/alt act " + std::to_string(a.ability->GroupID);
	b.timer = ButtonTimer::AA;
	b.timerKey = a.name;
	if (const EQ_Spell* spell = a.ability->SpellID > 0 ? GetSpellByID(a.ability->SpellID) : nullptr)
	{
		b.iconType = ButtonIcon::Spell;
		b.icon = spell->SpellIcon;
	}
	return b;
}

struct BarRef
{
	int              bar;
	CHotButtonWnd*   wnd;
	std::vector<int> slots;
};

static std::vector<int> VisibleSlots(CHotButtonWnd* wnd)
{
	std::vector<int> slots;
	for (int b = 0; b < kHotSlots; ++b)
		if (CHotButton* hb = wnd->Buttons[b]; hb && hb->IsVisible())
			slots.push_back(b);
	return slots;
}

struct AAResult
{
	int added = 0;
	int left = 0;
};

static AAResult FillAAs()
{
	AAResult result;
	std::vector<BarRef> shown, hidden;
	for (const SkinnedWindow& w : SkinnedWindows())
	{
		if (w.skin != Skin::Hotbar || !w.replace || !w.wnd || w.bar < 0 || w.bar >= kHotBars)
			continue;
		CHotButtonWnd* wnd = static_cast<CHotButtonWnd*>(w.wnd);
		BarRef ref{ w.bar, wnd, VisibleSlots(wnd) };
		if (ref.slots.empty())
			continue;
		(wnd->IsVisible() ? shown : hidden).push_back(std::move(ref));
	}
	auto byBar = [](const BarRef& a, const BarRef& b) { return a.bar < b.bar; };
	std::sort(shown.begin(), shown.end(), byBar);
	std::sort(hidden.begin(), hidden.end(), byBar);

	Present present;
	for (int bar = 0; bar < kHotBars; ++bar)
		for (int page = 0; page < kHotPages; ++page)
			for (int slot = 0; slot < kHotSlots; ++slot)
				NoteButton(present, ButtonAt(bar, page, slot));

	std::vector<OwnedAA> missing;
	for (OwnedAA& aa : ActivatableAAs())
		if (!present.names.count(mq::to_lower_copy(aa.name)) && !present.ids.count(aa.ability->GroupID))
			missing.push_back(std::move(aa));
	if (missing.empty())
		return result;

	size_t next = 0;
	auto fill = [&](BarRef& ref, int page) {
		bool touched = false;
		for (int slot : ref.slots)
		{
			if (next >= missing.size())
				break;
			HotButton& b = ButtonAt(ref.bar, page, slot);
			if (!b.Empty())
				continue;
			b = AAButton(missing[next++]);
			touched = true;
		}
		if (touched)
		{
			ButtonChanged(ref.bar, page);
			if (!ref.wnd->IsVisible())
				ref.wnd->Show(true);
		}
	};
	auto otherPages = [&](std::vector<BarRef>& refs) {
		for (BarRef& ref : refs)
		{
			const int current = HotBarPage(ref.bar);
			for (int k = 1; k < kHotPages && next < missing.size(); ++k)
				fill(ref, (current + k) % kHotPages);
		}
	};

	for (BarRef& ref : shown)
		fill(ref, HotBarPage(ref.bar));
	for (BarRef& ref : hidden)
		fill(ref, HotBarPage(ref.bar));
	otherPages(shown);
	otherPages(hidden);

	result.added = static_cast<int>(next);
	result.left = static_cast<int>(missing.size() - next);
	return result;
}

static HotButton DiscButton(const EQ_Spell* spell)
{
	HotButton b;
	b.label = spell->Name;
	b.cmd = std::string("/disc ") + spell->Name;
	b.iconType = ButtonIcon::Spell;
	b.icon = spell->SpellIcon;
	b.timer = ButtonTimer::Disc;
	b.timerKey = spell->Name;
	return b;
}

static bool DiscPresent(const std::vector<HotButton>& set, const EQ_Spell* spell)
{
	const std::string cmd = std::string("/disc ") + spell->Name;
	for (const HotButton& b : set)
		if (!b.Empty() && (ci_equals(b.timerKey, spell->Name) || ci_equals(b.label, spell->Name) || ci_equals(b.cmd, cmd)))
			return true;
	return false;
}

static int FillDiscs(int rowCap)
{
	if (!pLocalPC)
		return 0;
	const int cls = pLocalPlayer ? pLocalPlayer->GetClass() : 0;
	auto levelOf = [cls](const EQ_Spell* spell) {
		return cls > 0 && cls <= MAX_CLASSES ? static_cast<int>(spell->ClassLevel[cls]) : 0;
	};

	std::vector<EQ_Spell*> discs;
	for (int i = 0; i < NUM_COMBAT_ABILITIES; ++i)
	{
		if (pCombatSkillsSelectWnd && !pCombatSkillsSelectWnd->ShouldDisplayThisSkill(i))
			continue;
		if (EQ_Spell* spell = GetSpellByID(pLocalPC->GetCombatAbility(i)))
			discs.push_back(spell);
	}
	std::stable_sort(discs.begin(), discs.end(), [&](const EQ_Spell* a, const EQ_Spell* b) {
		if (a->ReuseTimerIndex != b->ReuseTimerIndex)
			return a->ReuseTimerIndex < b->ReuseTimerIndex;
		return levelOf(a) > levelOf(b);
	});

	std::vector<HotButton>& set = ButtonSet(kDiscSet);
	std::vector<const EQ_Spell*> missing;
	for (const EQ_Spell* spell : discs)
		if (!DiscPresent(set, spell))
			missing.push_back(spell);
	if (missing.empty())
		return 0;

	int rows = ClassInt(kCombat, "Rows", 2, 1, 12);
	const int cols = ClassInt(kCombat, "Cols", 4, 1, 12);
	int pages = ClassInt(kCombat, "Pages", 1, 1, kMaxDiscPages);
	const int startRows = rows;
	const int startPages = pages;

	auto emptyWithin = [&](size_t capacity) {
		size_t empty = 0;
		for (size_t i = 0; i < capacity; ++i)
			if (i >= set.size() || set[i].Empty())
				++empty;
		return empty;
	};
	while (emptyWithin(static_cast<size_t>(rows * cols * pages)) < missing.size())
	{
		if (pages == 1 && rows < rowCap)
			++rows;
		else if (pages < kMaxDiscPages)
			++pages;
		else
			break;
	}
	if (rows != startRows)
		SetClassValue(kCombat, "Rows", static_cast<float>(rows));
	if (pages != startPages)
		SetClassValue(kCombat, "Pages", static_cast<float>(pages));

	const size_t capacity = static_cast<size_t>(rows * cols * pages);
	if (set.size() < capacity)
		set.resize(capacity);
	size_t next = 0;
	for (size_t i = 0; i < capacity && next < missing.size(); ++i)
		if (set[i].Empty())
			set[i] = DiscButton(missing[next++]);
	while (next < missing.size())
		set.push_back(DiscButton(missing[next++]));
	SaveButtonSet(kDiscSet);
	return static_cast<int>(missing.size());
}

static ImVec2 CombatSize(const Style& st)
{
	const int rows = ClassInt(kCombat, "Rows", 2, 1, 12);
	const int cols = ClassInt(kCombat, "Cols", 4, 1, 12);
	const int pages = ClassInt(kCombat, "Pages", 1, 1, kMaxDiscPages);
	const float size = ClassValue(kCombat, "Size", 40.0f, 20.0f, 128.0f);
	const bool list = ClassBool(kCombat, "List", true);

	const ImVec2 spacing = st.chrome.spacing;
	const ImVec2 padding = st.chrome.pad;
	const float line = st.chrome.line;
	const float frame = st.chrome.title;
	const float scrollbar = st.chrome.scroll;

	const float w = cols * size + (cols - 1) * spacing.x + padding.x * 2.0f + scrollbar;
	float h = padding.y * 2.0f + frame + line + spacing.y * 2.0f + rows * (size + spacing.y);
	if (pages > 1)
		h += line;
	if (list)
		h += spacing.y * 2.0f + line * 7.0f;
	return ImVec2(std::floor(std::max(w, 320.0f * st.panel)), std::floor(std::max(h, 240.0f * st.panel)));
}

static ImVec2 UnitDefault(unitframes::Window w)
{
	using unitframes::Window;
	switch (w)
	{
	case Window::Player:  return ImVec2(280.0f, 64.0f);
	case Window::Target:  return ImVec2(280.0f, 78.0f);
	case Window::Focus:   return ImVec2(280.0f, 78.0f);
	case Window::Group:   return ImVec2(320.0f, 220.0f);
	case Window::Raid:    return ImVec2(320.0f, 420.0f);
	case Window::Pet:     return ImVec2(260.0f, 86.0f);
	case Window::XTarget: return ImVec2(320.0f, 360.0f);
	default:              return ImVec2(280.0f, 80.0f);
	}
}

static int AddWindow(Plan& plan, const std::string& id, ImVec2 base, float minScale, int tier = 0)
{
	Item it;
	it.id = id;
	it.kind = Kind::Window;
	it.base = ImVec2(std::floor(base.x), std::floor(base.y));
	it.minScale = minScale;
	it.tier = tier;
	Resize(it, 1.0f);
	plan.items.push_back(std::move(it));
	return static_cast<int>(plan.items.size()) - 1;
}

static int AddBar(Plan& plan, const std::string& id, int count, float cell)
{
	Item it;
	it.id = id;
	it.kind = Kind::Bar;
	it.count = std::max(count, 1);
	it.columns = it.count;
	it.baseCell = std::clamp(std::floor(cell), 16.0f, 192.0f);
	it.minScale = 16.0f / it.baseCell;
	Resize(it, 1.0f);
	plan.items.push_back(std::move(it));
	return static_cast<int>(plan.items.size()) - 1;
}

static void SetBarColumns(Item& it, int want)
{
	it.columns = StableColumns(it.count, want);
	Resize(it, 1.0f);
}

static void ColumnsForWidth(Item& it, float width)
{
	const int maxCols = std::max(1, static_cast<int>((width - kBarPad * 2.0f) / it.baseCell));
	SetBarColumns(it, std::min(it.count, maxCols));
}

static void ColumnsForHeight(Item& it, float height)
{
	const int maxRows = std::max(1, static_cast<int>((height - kBarPad * 2.0f) / it.baseCell));
	const int rows = std::min(it.count, maxRows);
	SetBarColumns(it, (it.count + rows - 1) / rows);
}

struct Strip
{
	float thickness = 0.0f;
	float firstRow = 0.0f;
};

static Strip HorizontalStrip(Plan& plan, const std::vector<int>& bars, bool bottom, float share, float avoidLeft)
{
	Strip strip;
	if (bars.empty())
		return strip;
	const Box& z = plan.zone;
	const float avail = std::max(z.max.x - std::max(avoidLeft, z.min.x), 1.0f);
	const float rowMax = std::max(std::min(z.W() * share, avail), 1.0f);

	std::vector<std::vector<int>> rows;
	float rowW = 0.0f;
	for (int idx : bars)
	{
		Item& it = plan.items[idx];
		ColumnsForWidth(it, avail);
		const float w = it.size.x;
		if (!rows.empty() && rowW + kBarGap + w <= rowMax)
		{
			rows.back().push_back(idx);
			rowW += kBarGap + w;
		}
		else
		{
			rows.push_back({ idx });
			rowW = w;
		}
	}

	float offset = 0.0f;
	for (const std::vector<int>& row : rows)
	{
		float width = 0.0f;
		float height = 0.0f;
		for (int idx : row)
		{
			width += plan.items[idx].size.x + (width > 0.0f ? kBarGap : 0.0f);
			height = std::max(height, plan.items[idx].size.y);
		}
		if (strip.firstRow <= 0.0f)
			strip.firstRow = width;
		float x = z.min.x + std::floor((z.W() - width) * 0.5f);
		if (avoidLeft > z.min.x && x < avoidLeft)
			x = avoidLeft;
		const float edge = bottom ? z.max.y - offset : z.min.y + offset;
		for (int idx : row)
		{
			Place(plan, idx, ImVec2(x, edge), ImVec2(0.0f, bottom ? 1.0f : 0.0f));
			x += plan.items[idx].size.x + kBarGap;
		}
		offset += height + kBarGap;
	}
	strip.thickness = offset;
	return strip;
}

static float VerticalStrip(Plan& plan, const std::vector<int>& bars, bool left, float y0, float y1, float inset)
{
	if (bars.empty())
		return 0.0f;
	const Box& z = plan.zone;
	const float band = std::max(y1 - y0, 1.0f);

	std::vector<std::vector<int>> cols;
	float colH = 0.0f;
	for (int idx : bars)
	{
		Item& it = plan.items[idx];
		ColumnsForHeight(it, band);
		const float h = it.size.y;
		if (!cols.empty() && colH + kBarGap + h <= band)
		{
			cols.back().push_back(idx);
			colH += kBarGap + h;
		}
		else
		{
			cols.push_back({ idx });
			colH = h;
		}
	}

	float offset = inset;
	for (const std::vector<int>& col : cols)
	{
		float width = 0.0f;
		float height = 0.0f;
		for (int idx : col)
		{
			height += plan.items[idx].size.y + (height > 0.0f ? kBarGap : 0.0f);
			width = std::max(width, plan.items[idx].size.x);
		}
		float y = y0 + std::floor((band - height) * 0.5f);
		const float edge = left ? z.min.x + offset : z.max.x - offset;
		for (int idx : col)
		{
			Place(plan, idx, ImVec2(edge, y), ImVec2(left ? 0.0f : 1.0f, 0.0f));
			y += plan.items[idx].size.y + kBarGap;
		}
		offset += width + kBarGap;
	}
	return offset - inset;
}

struct Slots
{
	int gems = -1;
	int chat = -1;
	int actions = -1;
	int combat = -1;
	int spellBook = -1;
	int inventory = -1;
	int altAbilities = -1;
	int bandolier = -1;
	int keyRing = -1;
	int mercenary = -1;
	int missing = -1;
	int unit[unitframes::kWindowCount];
};

static const Box* Placed(const Plan& plan, int idx)
{
	return idx >= 0 && plan.items[idx].placed ? &plan.items[idx].box : nullptr;
}

static float TopOf(const Plan& plan, int idx, float fallback)
{
	const Box* b = Placed(plan, idx);
	return b ? b->min.y - kGap : fallback;
}

static float BottomOf(const Plan& plan, int idx, float fallback)
{
	const Box* b = Placed(plan, idx);
	return b ? b->max.y + kGap : fallback;
}

static float LeftOf(const Plan& plan, int idx, float fallback)
{
	const Box* b = Placed(plan, idx);
	return b ? b->min.x - kGap : fallback;
}

static float RightOf(const Plan& plan, int idx, float fallback)
{
	const Box* b = Placed(plan, idx);
	return b ? b->max.x + kGap : fallback;
}

static void ArrangeCenter(Plan& plan, const Slots& s, const Box& in)
{
	using unitframes::Window;
	const float cx = std::floor((in.min.x + in.max.x) * 0.5f);
	const int player = s.unit[static_cast<int>(Window::Player)];
	const int target = s.unit[static_cast<int>(Window::Target)];
	const int focus = s.unit[static_cast<int>(Window::Focus)];
	const int pet = s.unit[static_cast<int>(Window::Pet)];
	const int group = s.unit[static_cast<int>(Window::Group)];
	const int raid = s.unit[static_cast<int>(Window::Raid)];
	const int xtarget = s.unit[static_cast<int>(Window::XTarget)];

	Place(plan, s.gems, ImVec2(cx, in.max.y), ImVec2(0.5f, 1.0f));
	const float base = TopOf(plan, s.gems, in.max.y);
	Place(plan, player, ImVec2(cx - kGap * 0.5f, base), ImVec2(1.0f, 1.0f));
	Place(plan, target, ImVec2(cx + kGap * 0.5f, base), ImVec2(0.0f, 1.0f));
	Place(plan, pet, ImVec2(LeftOf(plan, player, cx), base), ImVec2(1.0f, 1.0f));
	if (!Placed(plan, s.chat))
		Place(plan, s.chat, ImVec2(in.min.x, in.max.y), ImVec2(0.0f, 1.0f));
	Place(plan, group, ImVec2(plan.zone.min.x, TopOf(plan, s.chat, in.max.y)), ImVec2(0.0f, 1.0f));
	Place(plan, s.combat, ImVec2(in.max.x, in.max.y), ImVec2(1.0f, 1.0f));
	Place(plan, xtarget, ImVec2(in.max.x, in.min.y), ImVec2(1.0f, 0.0f));
	Place(plan, focus, ImVec2(RightOf(plan, target, cx), base), ImVec2(0.0f, 1.0f));
	if (!Placed(plan, s.actions))
		Place(plan, s.actions, ImVec2(in.max.x, TopOf(plan, s.combat, in.max.y)), ImVec2(1.0f, 1.0f));
	Place(plan, raid, ImVec2(in.min.x, in.min.y), ImVec2(0.0f, 0.0f));
}

static void ArrangeClassic(Plan& plan, const Slots& s, const Box& in)
{
	using unitframes::Window;
	const float cx = std::floor((in.min.x + in.max.x) * 0.5f);
	const float cy = std::floor((in.min.y + in.max.y) * 0.5f);
	const int player = s.unit[static_cast<int>(Window::Player)];
	const int target = s.unit[static_cast<int>(Window::Target)];
	const int focus = s.unit[static_cast<int>(Window::Focus)];
	const int pet = s.unit[static_cast<int>(Window::Pet)];
	const int group = s.unit[static_cast<int>(Window::Group)];
	const int raid = s.unit[static_cast<int>(Window::Raid)];
	const int xtarget = s.unit[static_cast<int>(Window::XTarget)];

	Place(plan, player, ImVec2(in.min.x, in.min.y), ImVec2(0.0f, 0.0f));
	Place(plan, pet, ImVec2(in.min.x, BottomOf(plan, player, in.min.y)), ImVec2(0.0f, 0.0f));
	Place(plan, s.gems, ImVec2(in.min.x, cy), ImVec2(0.0f, 0.5f));
	Place(plan, target, ImVec2(cx, in.min.y), ImVec2(0.5f, 0.0f));
	Place(plan, xtarget, ImVec2(in.max.x, in.min.y), ImVec2(1.0f, 0.0f));
	Place(plan, group, ImVec2(in.max.x, BottomOf(plan, xtarget, in.min.y)), ImVec2(1.0f, 0.0f));
	if (!Placed(plan, s.chat))
		Place(plan, s.chat, ImVec2(in.min.x, in.max.y), ImVec2(0.0f, 1.0f));
	Place(plan, s.combat, ImVec2(in.max.x, in.max.y), ImVec2(1.0f, 1.0f));
	Place(plan, focus, ImVec2(RightOf(plan, target, cx), in.min.y), ImVec2(0.0f, 0.0f));
	Place(plan, raid, ImVec2(in.max.x, BottomOf(plan, group, in.min.y)), ImVec2(1.0f, 0.0f));
	if (!Placed(plan, s.actions))
		Place(plan, s.actions, ImVec2(LeftOf(plan, s.combat, in.max.x), in.max.y), ImVec2(1.0f, 1.0f));
}

static void ArrangePanels(Plan& plan, const Slots& s, const Box& in)
{
	const float cx = std::floor((in.min.x + in.max.x) * 0.5f);
	const float cy = std::floor((in.min.y + in.max.y) * 0.5f);
	Place(plan, s.altAbilities, ImVec2(cx, in.min.y), ImVec2(0.5f, 0.0f));
	Place(plan, s.inventory, ImVec2(cx + kGap, cy), ImVec2(0.0f, 0.5f));
	Place(plan, s.spellBook, ImVec2(cx - kGap, cy), ImVec2(1.0f, 0.5f));
	Place(plan, s.bandolier, ImVec2(cx, cy), ImVec2(0.5f, 0.5f));
	Place(plan, s.keyRing, ImVec2(cx, cy), ImVec2(0.5f, 0.5f));

	const int group = s.unit[static_cast<int>(unitframes::Window::Group)];
	if (const Box* box = Placed(plan, group))
		Place(plan, s.mercenary, ImVec2(box->max.x + kGap, box->min.y), ImVec2(0.0f, 0.0f));
	else
		Place(plan, s.mercenary, ImVec2(cx, cy), ImVec2(0.5f, 0.5f));
}

struct PanelDef
{
	Skin        skin;
	const char* id;
	ImVec2      size;
};

static constexpr PanelDef kPanels[] = {
	{ Skin::SpellBook, "Spell Book##eqgfx", ImVec2(360.0f, 480.0f) },
	{ Skin::Inventory, "Inventory##eqgfx", ImVec2(360.0f, 560.0f) },
	{ Skin::AltAbilities, "Alternate Abilities##eqgfx", ImVec2(460.0f, 480.0f) },
	{ Skin::Bandolier, "Bandolier##eqgfx", ImVec2(360.0f, 300.0f) },
	{ Skin::KeyRing, "Key Rings##eqgfx", ImVec2(320.0f, 380.0f) },
	{ Skin::Mercenary, "Mercenary##eqgfx", ImVec2(300.0f, 260.0f) },
};

static int* PanelSlot(Slots& s, Skin skin)
{
	switch (skin)
	{
	case Skin::SpellBook:    return &s.spellBook;
	case Skin::Inventory:    return &s.inventory;
	case Skin::AltAbilities: return &s.altAbilities;
	case Skin::Bandolier:    return &s.bandolier;
	case Skin::KeyRing:      return &s.keyRing;
	case Skin::Mercenary:    return &s.mercenary;
	default:                 return nullptr;
	}
}

static json& ObjectAt(json& parent, const char* key)
{
	json& node = parent[key];
	if (!node.is_object())
		node = json::object();
	return node;
}

static void WriteWindow(const Item& it)
{
	ObjectAt(ProfileRoot(), "Windows")[it.id] = json::array({ static_cast<int>(it.box.min.x),
		static_cast<int>(it.box.min.y), static_cast<int>(it.box.W()), static_cast<int>(it.box.H()) });
}

static void WriteBar(const Item& it)
{
	json& l = ObjectAt(ObjectAt(ProfileRoot(), "Layout"), it.id.c_str());
	l["size"] = it.cell;
	l["spacing"] = 0.0f;
	l["columns"] = it.columns;
}

struct Outcome
{
	int windows = 0;
	int bars = 0;
	std::vector<std::string> unplaced;
};

static float UnitContentWidth(unitframes::Window w, const Style& st)
{
	if (w == unitframes::Window::Group)
		return kGroupWidth * st.unitScale;
	return UnitDefault(w).x * st.unitWidth;
}

struct BuffPlan
{
	bool  show = false;
	float iconSize = 18.0f;
	float spacing = kBuffSpacing;
	int   maxIcons = 20;
	int   cap = 0;
	int   rows = 0;
	float step = 0.0f;
	float reserve = 0.0f;
};

static BuffPlan BuffsFor(unitframes::Window w, const Style& st)
{
	using unitframes::Window;
	BuffPlan b;
	b.iconSize = std::floor(18.0f * st.unitScale);
	int members = 1;
	switch (w)
	{
	case Window::Player:
		b.show = true;
		b.iconSize = std::floor(20.0f * st.unitScale);
		b.rows = 4;
		b.cap = MAX_TOTAL_BUFFS;
		break;
	case Window::Target:
	case Window::Focus:
		b.show = true;
		b.iconSize = std::floor(22.0f * st.unitScale);
		b.rows = 3;
		b.cap = MAX_BUFF_ICONS;
		break;
	case Window::Pet:
		b.show = true;
		b.rows = 1;
		break;
	default:
		break;
	}
	b.iconSize = std::max(b.iconSize, 8.0f);
	b.step = std::max(b.iconSize + st.chrome.spacing.y, 4.0f);
	if (b.cap > 0)
		b.maxIcons = b.cap;
	b.reserve = b.show ? static_cast<float>(b.rows * members) * b.step : 0.0f;
	return b;
}

static int UnitAuxBars(unitframes::Window w)
{
	using unitframes::Window;
	switch (w)
	{
	case Window::Player:
	case Window::Group:
	case Window::XTarget: return 3;
	case Window::Raid:    return 2;
	case Window::Target:
	case Window::Focus:   return 1;
	default:              return 0;
	}
}

static int UnitTier(unitframes::Window w)
{
	using unitframes::Window;
	return (w == Window::Focus || w == Window::Raid) ? 1 : 0;
}

static int UnitMembers(unitframes::Window w)
{
	return w == unitframes::Window::Group ? 6 : 1;
}

static float UnitBarHeight(unitframes::Window w, const Style& st)
{
	return std::max(std::floor((w == unitframes::Window::Group ? 16.0f : 18.0f) * st.unitScale), 6.0f);
}

static float UnitRowHeight(unitframes::Window w, const Style& st, const unitframes::WindowSettings& cfg)
{
	const float aux = std::max(2.0f, std::floor(4.0f * st.unitScale)) + 1.0f;
	float row = UnitBarHeight(w, st) + static_cast<float>(UnitAuxBars(w)) * aux;
	if (cfg.cast.show && !cfg.cast.overlay)
		row += cfg.cast.height + 1.0f;
	return row;
}

static ImVec2 UnitPlanSize(unitframes::Window w, const Style& st, const BuffPlan& b,
	const unitframes::WindowSettings& cfg)
{
	using unitframes::Window;
	const Chrome c = ChromeFor(st.unitScale);
	const float content = UnitContentWidth(w, st);
	const float rowSpacing = 2.0f;
	const float row = UnitRowHeight(w, st, cfg);

	float body = 0.0f;
	if (w == Window::Raid || w == Window::XTarget)
	{
		body = std::floor(UnitDefault(w).y * st.unitScale) + b.reserve;
	}
	else
	{
		float per = row + rowSpacing + c.spacing.y * 2.0f;
		if (b.show)
			per += static_cast<float>(b.rows) * b.step;
		body = static_cast<float>(UnitMembers(w)) * per;
		switch (w)
		{
		case Window::Target:
			body += 12.0f + rowSpacing + c.spacing.y * 2.0f;
			break;
		case Window::Focus:
			body += c.font + c.spacing.y;
			break;
		case Window::Group:
			body += 14.0f + rowSpacing + c.spacing.y * 2.0f;
			break;
		case Window::Pet:
			body += 12.0f + 2.0f * 20.0f + c.spacing.y * 3.0f;
			break;
		default:
			break;
		}
		body = std::max(body - c.spacing.y, row);
	}

	ImVec2 size = WithChrome(ImVec2(content, body), c);
	size.y -= c.title;
	return size;
}

static void ApplyBuffDefaults(unitframes::Window w, unitframes::WindowSettings& cfg, const Style& st, float content)
{
	const BuffPlan b = BuffsFor(w, st);
	cfg.buffs.iconSize = b.iconSize;
	cfg.buffs.show = b.show;
	if (!b.show)
		return;
	cfg.buffs.mode = unitframes::BuffMode::Icons;
	cfg.buffs.filter = unitframes::BuffFilter::All;
	cfg.buffs.mineOnly = w == unitframes::Window::Pet;
	cfg.buffs.dimOthers = false;
	cfg.buffs.spacing = b.spacing;
	cfg.buffs.maxIcons = b.maxIcons;
	const float width = std::max(content, b.iconSize);
	cfg.buffs.perRow = std::clamp(static_cast<int>((width + b.spacing) / (b.iconSize + b.spacing)), 4, 32);
}

static Plan PlanLayout(const Style& st, BarSide side, float barScale, Slots& s)
{
	Plan plan;
	plan.zone = ScreenZone();
	plan.items.reserve(64);
	const float u = st.unitScale;
	s = Slots{};
	std::fill(std::begin(s.unit), std::end(s.unit), -1);

	std::vector<int> bars;
	for (const SkinnedWindow& w : SkinnedWindows())
	{
		if (!w.replace || !w.wnd)
			continue;
		if (w.skin == Skin::Hotbar && w.bar >= 0 && w.bar < kHotBars && w.wnd->IsVisible())
		{
			const int n = static_cast<int>(VisibleSlots(static_cast<CHotButtonWnd*>(w.wnd)).size());
			if (n > 0)
			{
				char id[32];
				std::snprintf(id, sizeof(id), "Hotbar %d##eqgfx", w.bar + 1);
				bars.push_back(AddBar(plan, id, n, st.cell * barScale));
			}
		}
		else if (w.skin == Skin::Gems && s.gems < 0)
		{
			CCastSpellWnd* cast = static_cast<CCastSpellWnd*>(w.wnd);
			int n = 0;
			for (int i = 0; i < NUM_SPELL_GEMS; ++i)
				if (CSpellGemWnd* gem = cast->SpellSlots[i]; gem && gem->IsVisible())
					++n;
			if (n > 0)
				s.gems = AddBar(plan, "Spell Gems##eqgfx", n, st.gemCell * std::max(barScale, 0.8f));
		}
		else if (w.skin == Skin::Chat && s.chat < 0)
			s.chat = AddWindow(plan, "Chat##eqgfx", WithChrome(st.chat, st.chrome), 0.6f);
		else if (w.skin == Skin::Actions && s.actions < 0)
			s.actions = AddWindow(plan, "Actions##eqgfx",
				WithChrome(ImVec2(300.0f * st.panel, 200.0f * st.panel), st.chrome), 0.7f, 1);
		else if (w.skin == Skin::CombatAbilities && s.combat < 0)
			s.combat = AddWindow(plan, "Combat Abilities##eqgfx", CombatSize(st), 0.85f);
		else if (int* slot = PanelSlot(s, w.skin); slot && *slot < 0)
		{
			for (const PanelDef& p : kPanels)
				if (p.skin == w.skin)
					*slot = AddWindow(plan, p.id,
						WithChrome(ImVec2(p.size.x * st.panel, (p.size.y - 40.0f) * st.panel), st.chrome), 0.6f, 2);
		}
	}
	std::sort(bars.begin(), bars.end(), [&](int a, int b) { return plan.items[a].id < plan.items[b].id; });
	std::stable_sort(bars.begin(), bars.end(), [&](int a, int b) { return plan.items[a].id.size() < plan.items[b].id.size(); });

	for (int i = 0; i < unitframes::kWindowCount; ++i)
	{
		const unitframes::Window w = static_cast<unitframes::Window>(i);
		unitframes::UnitWindow& win = unitframes::WindowFor(w);
		if (!win.Shown())
			continue;
		Item it;
		it.id = win.Title();
		it.kind = Kind::Unit;
		it.unit = w;
		it.base = UnitPlanSize(w, st, BuffsFor(w, st), win.Config());
		it.content = std::floor(UnitContentWidth(w, st));
		if (w == unitframes::Window::Group)
			it.base.x += std::floor(kGroupWidth * u * 0.62f);
		if (w == unitframes::Window::Raid || w == unitframes::Window::XTarget)
			it.base.y = std::max(std::min(it.base.y, std::floor(plan.zone.H() * 0.45f)), 120.0f);
		it.minScale = 1.0f;
		it.tier = UnitTier(w);
		Resize(it, 1.0f);
		plan.items.push_back(std::move(it));
		s.unit[i] = static_cast<int>(plan.items.size()) - 1;
	}

	std::vector<int> onBottom, onTop, onLeft, onRight;
	for (size_t k = 0; k < bars.size(); ++k)
	{
		BarSide to = side;
		if (side == BarSide::Surround)
		{
			constexpr BarSide kRound[] = { BarSide::Bottom, BarSide::Left, BarSide::Right, BarSide::Top };
			to = kRound[k % 4];
		}
		switch (to)
		{
		case BarSide::Left:  onLeft.push_back(bars[k]); break;
		case BarSide::Right: onRight.push_back(bars[k]); break;
		case BarSide::Top:   onTop.push_back(bars[k]); break;
		default:             onBottom.push_back(bars[k]); break;
		}
	}

	float avoidLeft = 0.0f;
	if (s.chat >= 0)
	{
		Place(plan, s.chat, ImVec2(plan.zone.min.x, plan.zone.max.y), ImVec2(0.0f, 1.0f));
		if (const Box* chat = Placed(plan, s.chat); chat && !onBottom.empty())
			avoidLeft = chat->max.x + kGap;
	}
	const Strip bottom = HorizontalStrip(plan, onBottom, true, st.rowShare, avoidLeft);
	const Strip top = HorizontalStrip(plan, onTop, false, st.rowShare, 0.0f);
	const float y0 = plan.zone.min.y + top.thickness;
	const float y1 = plan.zone.max.y - bottom.thickness;
	const float left = VerticalStrip(plan, onLeft, true, y0, y1, 0.0f);
	const float right = VerticalStrip(plan, onRight, false, y0, y1, 0.0f);

	if (!onBottom.empty())
		PlaceExact(plan, s.actions, plan.zone.max, ImVec2(1.0f, 1.0f));

	Box inner = plan.zone;
	inner.min.x += left;
	inner.max.x -= right;
	inner.min.y += top.thickness;
	inner.max.y -= bottom.thickness;
	if (inner.W() < 200.0f || inner.H() < 200.0f)
		inner = plan.zone;

	if (s.gems >= 0)
	{
		Item& gems = plan.items[s.gems];
		if (st.centerHud)
			ColumnsForWidth(gems, inner.W());
		else
			ColumnsForHeight(gems, inner.H());
	}

	if (st.centerHud)
		ArrangeCenter(plan, s, inner);
	else
		ArrangeClassic(plan, s, inner);
	ArrangePanels(plan, s, inner);

	return plan;
}

static int Unplaced(const Plan& plan, int tier)
{
	int n = 0;
	for (const Item& it : plan.items)
		if (!it.placed && it.tier <= tier)
			++n;
	return n;
}

static float OverlapArea(const Plan& plan, size_t idx, const Box& b, int tier)
{
	float area = 0.0f;
	for (size_t j = 0; j < plan.items.size(); ++j)
	{
		if (j == idx || !plan.items[j].placed || plan.items[j].tier > tier)
			continue;
		const Box& o = plan.items[j].box;
		const float w = std::min(b.max.x, o.max.x) - std::max(b.min.x, o.min.x);
		const float h = std::min(b.max.y, o.max.y) - std::max(b.min.y, o.min.y);
		if (w > 0.0f && h > 0.0f)
			area += w * h;
	}
	return area;
}

static void PlaceAnyway(Plan& plan, size_t idx)
{
	Item& it = plan.items[idx];
	if (it.placed)
		return;

	Resize(it, it.minScale);
	const Box& z = plan.zone;
	const bool grid = it.kind == Kind::Bar;
	const float w = grid ? it.size.x : std::min(it.size.x, z.W());
	const float h = grid ? it.size.y : std::min(it.size.y, z.H());

	std::vector<float> xs{ z.min.x, z.max.x - w, std::floor((z.min.x + z.max.x - w) * 0.5f) };
	std::vector<float> ys{ z.min.y, z.max.y - h, std::floor((z.min.y + z.max.y - h) * 0.5f) };
	for (const Item& o : plan.items)
	{
		if (!o.placed)
			continue;
		xs.insert(xs.end(), { o.box.max.x + kGap, o.box.min.x - kGap - w });
		ys.insert(ys.end(), { o.box.max.y + kGap, o.box.min.y - kGap - h });
	}

	Box best{ ImVec2(z.min.x, z.min.y), ImVec2(z.min.x + w, z.min.y + h) };
	float bestArea = -1.0f;
	for (float fx : xs)
		for (float fy : ys)
		{
			const float x = std::clamp(std::floor(fx), z.min.x, std::max(z.max.x - w, z.min.x));
			const float y = std::clamp(std::floor(fy), z.min.y, std::max(z.max.y - h, z.min.y));
			const Box b{ ImVec2(x, y), ImVec2(x + w, y + h) };
			const float area = OverlapArea(plan, idx, b, it.tier);
			if (bestArea < 0.0f || area < bestArea)
			{
				bestArea = area;
				best = b;
			}
			if (bestArea == 0.0f)
				break;
		}

	if (!grid)
		it.size = ImVec2(w, h);
	it.box = best;
	it.placed = true;
}

static Outcome LayOut(const Style& st, BarSide side)
{
	Slots s;
	Plan plan;
	int fewest = -1;
	for (float barScale = 1.0f; barScale >= 0.45f; barScale -= 0.1f)
	{
		Plan next = PlanLayout(st, side, barScale, s);
		Verify(next);
		const int left = Unplaced(next, 0);
		if (fewest < 0 || left < fewest)
		{
			fewest = left;
			plan = std::move(next);
		}
		if (fewest == 0)
			break;
	}

	Outcome out;
	for (int tier = 0; tier <= 2; ++tier)
		for (size_t i = 0; i < plan.items.size(); ++i)
		{
			if (plan.items[i].placed || plan.items[i].tier != tier)
				continue;
			if (tier == 0)
				out.unplaced.push_back(VisibleName(plan.items[i].id));
			PlaceAnyway(plan, i);
		}

	bool units = false;
	for (const Item& it : plan.items)
	{
		if (!it.placed)
			continue;
		WriteWindow(it);
		if (it.kind == Kind::Bar)
		{
			WriteBar(it);
			++out.bars;
		}
		else
		{
			if (it.kind == Kind::Unit)
			{
				unitframes::WindowSettings& cfg = unitframes::SettingsFor(it.unit);
				const float u = st.unitScale;
				const bool list = it.unit == unitframes::Window::Raid
					|| it.unit == unitframes::Window::XTarget;
				cfg.autoResize = !list;
				float content = it.content;
				if (list)
				{
					cfg.width = std::max(it.size.x, 60.0f);
					cfg.height = std::max(it.size.y, 60.0f);
					cfg.scrollbar = true;
					content = std::max(cfg.width - st.chrome.pad.x * 2.0f - st.chrome.scroll, 60.0f);
				}
				else
				{
					cfg.width = std::max(it.content, 60.0f);
				}
				cfg.bar.height = UnitBarHeight(it.unit, st);
				cfg.bar.auxHeight = std::max(2.0f, std::floor(4.0f * u));
				cfg.bar.auxGap = 1.0f;
				cfg.bar.rowSpacing = 2.0f;
				cfg.text.scale = u;
				cfg.noTitleBar = true;
				cfg.hideWhenEmpty = true;
				ApplyBuffDefaults(it.unit, cfg, st, content);
				unitframes::WindowFor(it.unit).ApplyThemeDefaults();
				units = true;
			}
			++out.windows;
		}
	}
	if (units)
	{
		unitframes::MarkSettingsDirty();
		unitframes::SaveSettings();
	}
	return out;
}

static bool PetClass()
{
	const PlayerClient* me = pLocalPlayer.get();
	if (!me)
		return false;
	switch (me->GetClass())
	{
	case eqlib::Shaman:
	case eqlib::Beastlord:
	case eqlib::Mage:
	case eqlib::Necromancer:
	case eqlib::Shadowknight:
		return true;
	default:
		return false;
	}
}

static void ShowPetWindowForClass()
{
	if (!PetClass())
		return;
	unitframes::UnitWindow& pet = unitframes::WindowFor(unitframes::Window::Pet);
	pet.Show(true);
	pet.ApplyThemeDefaults();
}

static void Usage()
{
	WriteChatf("\ag[MQEQGFX]\ax usage: /eqgfx ui theme <big|small|optimal> [left|right|bottom|top|surround] "
		"[size=small|medium|large] [scale=1.0] [bars=1.0] [gems=1.0] [chat=1.0] [panels=1.0] [units=1.0] [nobuttons]");
}

static const char* TokenValue(const char* arg, const char* name)
{
	const size_t n = std::strlen(name);
	if (!ci_starts_with(arg, name) || arg[n] != '=' || !arg[n + 1])
		return nullptr;
	return arg + n + 1;
}

static bool ReadScaleToken(const char* arg, ThemeScale& sc)
{
	struct Field
	{
		const char* name;
		float*      value;
	};
	const Field fields[] = {
		{ "scale", &sc.master }, { "bars", &sc.bars }, { "gems", &sc.gems },
		{ "chat", &sc.chat }, { "panels", &sc.panels }, { "units", &sc.units },
	};
	for (const Field& f : fields)
		if (const char* text = TokenValue(arg, f.name))
		{
			*f.value = std::clamp(static_cast<float>(std::atof(text)), 0.25f, 4.0f);
			return true;
		}
	return false;
}

const char* ThemeName(Theme theme)
{
	const int i = static_cast<int>(theme);
	return i >= 0 && i < static_cast<int>(std::size(kThemeNames)) ? kThemeNames[i] : "optimal";
}

const char* ThemeSizeName(ThemeSize size)
{
	const int i = static_cast<int>(size);
	return i >= 0 && i < static_cast<int>(std::size(kThemeSizeNames)) ? kThemeSizeNames[i] : "medium";
}

bool ParseThemeSize(const char* text, ThemeSize& out)
{
	for (int i = 0; i < static_cast<int>(std::size(kThemeSizeNames)); ++i)
		if (ci_equals(text, kThemeSizeNames[i]))
		{
			out = static_cast<ThemeSize>(i);
			return true;
		}
	return false;
}

const char* BarSideName(BarSide side)
{
	const int i = static_cast<int>(side);
	return i >= 0 && i < static_cast<int>(std::size(kSideNames)) ? kSideNames[i] : "bottom";
}

bool ParseTheme(const char* text, Theme& out)
{
	for (int i = 0; i < static_cast<int>(std::size(kThemeNames)); ++i)
		if (ci_equals(text, kThemeNames[i]))
		{
			out = static_cast<Theme>(i);
			return true;
		}
	return false;
}

bool ParseBarSide(const char* text, BarSide& out)
{
	for (int i = 0; i < static_cast<int>(std::size(kSideNames)); ++i)
		if (ci_equals(text, kSideNames[i]))
		{
			out = static_cast<BarSide>(i);
			return true;
		}
	return false;
}

bool ApplyTheme(Theme theme, BarSide side, bool addButtons, ThemeSize size, const ThemeScale& scale)
{
	if (ProfileClass().empty())
	{
		WriteChatf("\ag[MQEQGFX]\ax themes apply in game only");
		return false;
	}
	const std::string before = BeforeThemeName();
	if (!SaveLayout(before, true))
	{
		WriteChatf("\ag[MQEQGFX]\ax could not save \ay%s\ax, theme not applied", before.c_str());
		return false;
	}

	const Box zone = ScreenZone();
	const Style st = StyleFor(theme, zone.H() + kMargin * 2.0f, size, scale);
	SetClassValue(kCombat, "Size", std::clamp(st.discSize, 20.0f, 128.0f));
	SetSkinTextScale(st.textScale);

	AAResult aas;
	int discs = 0;
	if (addButtons)
	{
		UpdateHotButtons();
		aas = FillAAs();
		discs = FillDiscs(st.discRows);
	}

	ShowPetWindowForClass();
	const Outcome out = LayOut(st, side);
	ReloadProfile();

	WriteChatf("\ag[MQEQGFX]\ax theme \ay%s\ax %s at \ay%.2fx\ax, hot bars \ay%s\ax: %d windows and %d bars placed "
		"(%dx%d screen)", ThemeName(theme), ThemeSizeName(size), std::clamp(scale.master, 0.25f, 4.0f),
		BarSideName(side), out.windows, out.bars, static_cast<int>(zone.W() + kMargin * 2.0f),
		static_cast<int>(zone.H() + kMargin * 2.0f));
	if (addButtons)
		WriteChatf("\ag[MQEQGFX]\ax added %d AA buttons%s, %d disciplines", aas.added,
			aas.left ? (" (" + std::to_string(aas.left) + " found no empty hot bar slot)").c_str() : "", discs);
	if (!out.unplaced.empty())
	{
		std::string names;
		for (const std::string& n : out.unplaced)
			names += (names.empty() ? "" : ", ") + n;
		WriteChatf("\ag[MQEQGFX]\ax the screen ran out of room for: \ar%s\ax (fitted as close as possible, "
			"try a smaller size or scale)", names.c_str());
	}
	WriteChatf("\ag[MQEQGFX]\ax the previous layout is saved as \ay%s\ax", before.c_str());
	return true;
}

bool ThemeCommand(const char* szLine)
{
	Theme theme = Theme::Optimal;
	ThemeSize size = ThemeSize::Medium;
	ThemeScale scale;
	BarSide side = BarSide::Bottom;
	bool buttons = true;
	bool named = false;
	for (int i = 3; i <= 12; ++i)
	{
		char arg[MAX_STRING] = { 0 };
		GetArg(arg, szLine, i);
		if (!arg[0])
			break;
		if (ParseTheme(arg, theme))
			named = true;
		else if (ParseBarSide(arg, side))
			continue;
		else if (const char* text = TokenValue(arg, "size"); text && ParseThemeSize(text, size))
			continue;
		else if (ReadScaleToken(arg, scale))
			continue;
		else if (ci_equals(arg, "nobuttons"))
			buttons = false;
		else
		{
			Usage();
			return true;
		}
	}
	if (!named)
	{
		Usage();
		return true;
	}
	ApplyTheme(theme, side, buttons, size, scale);
	return true;
}

} // namespace eqgfx::ui
