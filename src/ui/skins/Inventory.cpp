#include "../Actions.h"
#include "../ClassProfile.h"
#include "../Controls.h"
#include "../Skins.h"
#include "../Widgets.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace eqgfx::ui {

static constexpr const char* kInventory = "Inventory";

static void Command(const char* fmt, const char* a, const char* b = "")
{
	char line[MAX_STRING];
	std::snprintf(line, sizeof(line), fmt, a, b);
	DoCommand(line);
}

static void Notify(const char* control, const char* action)
{
	char line[MAX_STRING];
	std::snprintf(line, sizeof(line), "/notify InventoryWindow %s %s", control, action);
	DoCommand(line);
}

static CXWnd* Stock(CXWnd* stock, const char* id)
{
	return stock ? stock->GetChildItem(id) : nullptr;
}

static bool StockButton(CXWnd* stock, const char* label, const char* id, const char* tip = nullptr)
{
	const bool present = Stock(stock, id) != nullptr;
	ImGui::BeginDisabled(!present);
	const bool pressed = ImGui::Button(label);
	ImGui::EndDisabled();
	if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("%s", tip);
	if (pressed)
		Notify(id, "leftmouseup");
	return pressed;
}

static bool StockCheck(CXWnd* stock, const char* label, const char* id)
{
	CXWnd* control = Stock(stock, id);
	bool on = control && static_cast<CButtonWnd*>(control)->IsChecked();
	ImGui::BeginDisabled(!control);
	const bool changed = ImGui::Checkbox(label, &on);
	ImGui::EndDisabled();
	if (changed)
		Notify(id, "leftmouseup");
	return on;
}

static void ProgressBar(const char* text, float frac, ImU32 fill)
{
	const Palette& p = Colors();
	const float width = ImGui::GetContentRegionAvail().x;
	const float height = ImGui::GetTextLineHeight() + 4.0f;
	const ImVec2 mn = ImGui::GetCursorScreenPos();
	const ImVec2 mx(mn.x + width, mn.y + height);
	ImGui::Dummy(ImVec2(width, height));
	ImDrawList* dl = ImGui::GetWindowDrawList();
	Bar(dl, mn, mx, std::clamp(frac, 0.0f, 1.0f), fill, p.barBack, p.rounding);
	const ImVec2 ts = ImGui::CalcTextSize(text);
	dl->AddText(ImVec2(mn.x + (width - ts.x) * 0.5f, mn.y + (height - ts.y) * 0.5f), p.text, text);
}

static void ItemCell(const ItemPtr& item, float size, const char* empty, ImVec2& mn, ImVec2& mx, bool& hovered,
	bool& tap, Press& right, bool inspect = true)
{
	const Palette& p = Colors();
	mn = ImGui::GetCursorScreenPos();
	mx = ImVec2(mn.x + size, mn.y + size);
	ImGui::InvisibleButton("##slot", ImVec2(size, size), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	hovered = ImGui::IsItemHovered();
	tap = LeftTap();
	right = RightPress();

	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->AddRectFilled(mn, mx, hovered ? p.buttonHover : p.button, p.rounding);
	if (item)
	{
		Icon(dl, ItemIconSheet(), item->GetIconID() - 500, ImVec2(mn.x + 2.0f, mn.y + 2.0f), ImVec2(mx.x - 2.0f, mx.y - 2.0f));
		if (item->GetItemCount() > 1)
		{
			char count[16];
			std::snprintf(count, sizeof(count), "%d", item->GetItemCount());
			const ImVec2 ts = ImGui::CalcTextSize(count);
			IconText(dl, ImVec2(mx.x - ts.x * 0.5f - 2.0f, mx.y - ts.y * 0.5f - 1.0f), count, p.text);
		}
		if (hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
			ImGui::SetTooltip("%s\nright-click and hold to inspect", item->GetName());
	}
	else if (empty)
	{
		dl->PushClipRect(mn, mx, true);
		IconText(dl, ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), empty, p.textDim);
		dl->PopClipRect();
	}
	dl->AddRect(mn, mx, p.buttonEdge, p.rounding);
}

static void SlotCell(int slot, float size)
{
	ImGui::PushID(slot);
	ItemPtr item = pLocalPC->GetInventorySlot(slot);
	ImVec2 mn, mx;
	bool hovered, tap;
	Press right;
	ItemCell(item, size, szItemSlot[slot], mn, mx, hovered, tap, right);
	if (tap)
		Command("/itemnotify %s leftmouseup", szItemSlot[slot]);
	if (right == Press::Tap)
		Command("/itemnotify %s rightmouseup", szItemSlot[slot]);
	else if (right == Press::Long && item)
		InspectItem(slot);
	ImGui::PopID();
}

static void SlotRange(int first, int last, float size, int perRow)
{
	int column = 0;
	for (int slot = first; slot <= last; ++slot)
	{
		SlotCell(slot, size);
		if (++column < perRow && slot < last)
			ImGui::SameLine();
		else
			column = 0;
	}
}

static void StockSlot(CXWnd* stock, const char* id, const char* empty, float size)
{
	ImGui::PushID(id);
	ItemPtr item;
	if (CXWnd* control = Stock(stock, id))
	{
		CInvSlotWnd* slotWnd = static_cast<CInvSlotWnd*>(control);
		if (slotWnd->pInvSlot)
			item = slotWnd->pInvSlot->GetItem();
	}
	ImVec2 mn, mx;
	bool hovered, tap;
	Press right;
	ItemCell(item, size, empty, mn, mx, hovered, tap, right, false);
	if (tap)
		Notify(id, "leftmouseup");
	if (right == Press::Tap)
		Notify(id, "rightmouseup");
	ImGui::PopID();
}

static void StockSlots(CXWnd* stock, const char* pattern, int first, int last, float size, int perRow, bool named)
{
	int column = 0;
	for (int index = first; index <= last; ++index)
	{
		char id[48];
		std::snprintf(id, sizeof(id), pattern, index);
		StockSlot(stock, id, named ? szItemSlot[index] : nullptr, size);
		if (++column < perRow && index < last)
			ImGui::SameLine();
		else
			column = 0;
	}
}

static void AutoInventory(float size)
{
	ImGui::PushID("auto");
	ItemPtr held = pLocalPC->GetInventorySlot(InvSlot_Cursor);
	ImVec2 mn, mx;
	bool hovered, tap;
	Press right;
	ItemCell(held, size, "auto", mn, mx, hovered, tap, right);
	if (tap && held)
		DoCommand("/autoinventory");
	if (hovered && !held)
		ImGui::SetTooltip("drop an item here to put it away");
	ImGui::PopID();
}

static void Coins()
{
	struct Coin
	{
		const char* name;
		int64_t     amount;
		const char* button;
	};
	const Coin coins[] = {
		{ "pp", pLocalPC->GetPlatinum(), "IW_Money0" },
		{ "gp", pLocalPC->GetGold(), "IW_Money1" },
		{ "sp", pLocalPC->GetSilver(), "IW_Money2" },
		{ "cp", pLocalPC->GetCopper(), "IW_Money3" },
	};
	for (const Coin& c : coins)
	{
		char label[40];
		std::snprintf(label, sizeof(label), "%lld %s", static_cast<long long>(c.amount), c.name);
		if (ImGui::SmallButton(label) && c.amount > 0)
			Command("/notify InventoryWindow %s leftmouseup", c.button);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("take %s out", c.name);
		ImGui::SameLine();
	}
	ImGui::NewLine();
}

static void ItemsTab(CXWnd* stock)
{
	float size = ClassValue(kInventory, "Size", 40.0f, 24.0f, 72.0f);
	int columns = ClassInt(kInventory, "Columns", 6, 2, 12);

	ImGui::SeparatorText("worn");
	SlotRange(InvSlot_FirstWornItem, InvSlot_LastWornItem, size, columns);
	ImGui::SeparatorText("bags");
	SlotRange(InvSlot_FirstBagSlot, InvSlot_LastBonusBagSlot, size, columns);
	ImGui::SameLine();
	AutoInventory(size);
	if (CXWnd* krono = Stock(stock, "InvSlotKrono"))
	{
		if (krono->IsVisible())
		{
			ImGui::SameLine();
			StockSlot(stock, "InvSlotKrono", "krono", size);
		}
	}
	ImGui::SeparatorText("coin");
	Coins();
	for (const char* crystal : { "IW_GoodPoints", "IW_EvilPoints" })
	{
		CXWnd* control = Stock(stock, crystal);
		if (!control || !control->IsVisible())
			continue;
		ImGui::TextDisabled("%s", std::strcmp(crystal, "IW_GoodPoints") == 0 ? "radiant crystals" : "ebon crystals");
		ImGui::SameLine();
		ImGui::TextUnformatted(control->GetWindowText().c_str());
	}
	ImGui::SeparatorText("actions");
	StockButton(stock, "Plot items", "IW_PlotItems");
	ImGui::SameLine();
	StockButton(stock, "Skills", "IW_Skills");
	ImGui::SameLine();
	StockButton(stock, "Alt. adv.", "IW_AltAdvBtn");
	StockButton(stock, "Achievements", "IW_Achievements");
	ImGui::SameLine();
	StockButton(stock, "Key rings", "IW_KeyRings");
	ImGui::SameLine();
	StockButton(stock, "Find item", "IW_FindItemButton");
	StockButton(stock, "Face", "IW_FacePick");
	ImGui::SameLine();
	StockButton(stock, "Dye", "IW_Tinting");
	ImGui::SameLine();
	StockButton(stock, "Destroy", "IW_Destroy");
	ImGui::SameLine();
	StockButton(stock, "Done", "DoneButton");
	if (Stock(stock, "IW_ConsumeKrono"))
		StockButton(stock, "Consume krono", "IW_ConsumeKrono");
	if (Stock(stock, "IW_UpgradeCharacter"))
	{
		ImGui::SameLine();
		StockButton(stock, "Upgrade character", "IW_UpgradeCharacter", "Upgrade current character to a fully equipped Heroic Character.");
	}
	if (Stock(stock, "IW_ReclaimButton"))
		StockButton(stock, "Reclaim crystals", "IW_ReclaimButton", "Reclaim Dragons of Norrath Crystal Currencies");

	if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		ImGui::OpenPopup("##invoptions");
	if (ImGui::BeginPopup("##invoptions"))
	{
		ImGui::SetNextItemWidth(140.0f);
		if (ImGui::SliderFloat("slot size", &size, 24.0f, 72.0f, "%.0f px"))
			SetClassValue(kInventory, "Size", size);
		ImGui::SetNextItemWidth(140.0f);
		if (ImGui::SliderInt("columns", &columns, 2, 12))
			SetClassValue(kInventory, "Columns", static_cast<float>(columns));
		ImGui::EndPopup();
	}
}

struct Stat
{
	const char* name;
	int         current;
	int         max;
	int         heroic;
};

static constexpr Stat kVitals[] = {
	{ "Hit points", 17, 18, 0 }, { "Mana", 124, 125, 0 }, { "Endurance", 126, 127, 0 },
	{ "Mitigation", 22, 0, 0 }, { "Evasion", 403, 0, 0 }, { "Offense", 23, 0, 0 },
	{ "Accuracy", 402, 0, 0 }, { "Haste", 211, 0, 0 }, { "Movement", 401, 0, 0 },
	{ "HP regen", 212, 0, 0 }, { "Mana regen", 213, 0, 0 }, { "End regen", 214, 0, 0 },
	{ "Weight", 24, 25, 0 },
};

static constexpr Stat kAttributes[] = {
	{ "Strength", 238, 264, 251 }, { "Stamina", 239, 265, 252 }, { "Agility", 241, 267, 254 },
	{ "Dexterity", 240, 266, 253 }, { "Wisdom", 242, 268, 255 }, { "Intelligence", 243, 269, 256 },
	{ "Charisma", 244, 270, 257 },
};

static constexpr Stat kResists[] = {
	{ "Magic", 249, 275, 0 }, { "Fire", 247, 273, 0 }, { "Cold", 248, 274, 0 },
	{ "Disease", 246, 272, 0 }, { "Poison", 245, 271, 0 }, { "Corruption", 250, 276, 0 },
};

static constexpr Stat kBonuses[] = {
	{ "Combat effects", 216, 278, 0 }, { "Spell shielding", 215, 277, 0 }, { "Shielding", 217, 279, 0 },
	{ "Damage shielding", 218, 280, 0 }, { "DoT shielding", 219, 281, 0 },
	{ "DS mitigation", 220, 282, 0 }, { "Avoidance", 221, 283, 0 }, { "Accuracy", 222, 284, 0 },
	{ "Stun resist", 223, 285, 0 }, { "Strikethrough", 224, 286, 0 }, { "Heal amount", 225, 0, 0 },
	{ "Spell damage", 226, 0, 0 }, { "Clairvoyance", 227, 0, 0 }, { "Luck", 416, 0, 0 },
};

static constexpr Stat kSkillMods[] = {
	{ "Bash", 228, 287, 0 }, { "Backstab", 229, 288, 0 }, { "Dragon punch", 230, 289, 0 },
	{ "Eagle strike", 231, 290, 0 }, { "Flying kick", 232, 291, 0 }, { "Kick", 233, 292, 0 },
	{ "Round kick", 234, 293, 0 }, { "Tiger claw", 235, 294, 0 }, { "Frenzy", 236, 295, 0 },
};

static constexpr Stat kMercVitals[] = {
	{ "Hit points", 338, 339, 0 }, { "Mana", 340, 341, 0 }, { "Endurance", 342, 343, 0 },
	{ "Armor class", 344, 404, 0 }, { "Attack", 405, 345, 0 }, { "Haste", 346, 0, 0 },
	{ "Combat HP regen", 354, 0, 0 }, { "Combat mana regen", 355, 0, 0 }, { "Combat end regen", 356, 0, 0 },
};

static constexpr Stat kMercAttributes[] = {
	{ "Strength", 347, 0, 406 }, { "Stamina", 348, 0, 407 }, { "Intelligence", 349, 0, 411 },
	{ "Wisdom", 350, 0, 410 }, { "Agility", 351, 0, 409 }, { "Dexterity", 352, 0, 408 },
	{ "Charisma", 353, 0, 412 },
};

static constexpr Stat kMercMods[] = {
	{ "Heal amount", 357, 0, 0 }, { "Spell damage", 358, 0, 0 },
};

static void StatTable(const char* id, const Stat* stats, size_t count)
{
	if (!ImGui::BeginTable(id, 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
		return;
	for (size_t i = 0; i < count; ++i)
	{
		const Stat& s = stats[i];
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(s.name);
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(LabelText(s.current).c_str());
		ImGui::TableNextColumn();
		if (s.max)
			ImGui::TextDisabled("/ %s", LabelText(s.max).c_str());
		ImGui::TableNextColumn();
		if (s.heroic)
			ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Colors().accentText), "+%s", LabelText(s.heroic).c_str());
	}
	ImGui::EndTable();
}

static void StatsTab()
{
	ImGui::Text("%s  %s  %s", LabelText(1).c_str(), LabelText(2).c_str(), LabelText(3).c_str());
	ImGui::TextDisabled("%s", LabelText(4).c_str());
	ImGui::SeparatorText("vitals");
	StatTable("##vitals", kVitals, std::size(kVitals));
	ImGui::SeparatorText("attributes");
	StatTable("##attributes", kAttributes, std::size(kAttributes));
	ImGui::SeparatorText("resists");
	StatTable("##resists", kResists, std::size(kResists));
	ImGui::SeparatorText("item bonuses");
	StatTable("##bonuses", kBonuses, std::size(kBonuses));
	ImGui::SeparatorText("skill damage mod");
	StatTable("##skillmods", kSkillMods, std::size(kSkillMods));
}

static void CurrencyRow(int id, const char* filter, bool missing, CListWnd* list, const std::string& selected)
{
	const char* name = pDBStr ? pDBStr->GetString(id, eAltCurrencyName) : nullptr;
	if (!name || !*name)
		return;
	const int amount = pPlayerPointManager ? pPlayerPointManager->GetAltCurrency(id) : 0;
	if ((amount <= 0 && !missing) || (filter[0] && ci_find_substr(name, filter) == -1))
		return;
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	if (ImGui::Selectable(name, selected == name, ImGuiSelectableFlags_SpanAllColumns) && list)
	{
		for (int i = 0; i < list->GetItemCount(); ++i)
		{
			if (std::strcmp(list->GetItemText(i, 0).c_str(), name) == 0)
			{
				char action[32];
				std::snprintf(action, sizeof(action), "listselect %d", i + 1);
				Notify("AltCurr_PointList", action);
				break;
			}
		}
	}
	ImGui::TableNextColumn();
	ImGui::Text("%d", amount);
}

static void CurrencyTab(CXWnd* stock)
{
	static char s_filter[64] = {};
	ImGui::SetNextItemWidth(-1.0f);
	ImGui::InputTextWithHint("##filter", "search", s_filter, sizeof(s_filter));
	const bool missing = StockCheck(stock, "show currencies you don't have", "AltCurr_DisplayMissingButton");
	CListWnd* list = static_cast<CListWnd*>(Stock(stock, "AltCurr_PointList"));
	std::string selected;
	if (list)
	{
		const int current = list->GetCurSel();
		if (current >= 0 && current < list->GetItemCount())
			selected = list->GetItemText(current, 0).c_str();
	}
	if (ImGui::BeginTable("##currency", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
	{
		for (int id = ALTCURRENCY_FIRST; id <= ALTCURRENCY_LAST; ++id)
			CurrencyRow(id, s_filter, missing, list, selected);
		CurrencyRow(ALTCURRENCY_CROWNS, s_filter, missing, list, selected);
		ImGui::EndTable();
	}
	StockButton(stock, "Create", "AltCurr_CreateItemButton");
	ImGui::SameLine();
	StockButton(stock, "Reclaim", "AltCurr_ReclaimButton");
	ImGui::SameLine();
	StockButton(stock, "Reclaim all", "AltCurr_ReclaimAllButton");
}

static void PersonaTab(CXWnd* stock)
{
	const float size = ClassValue(kInventory, "Size", 40.0f, 24.0f, 72.0f);
	const int columns = ClassInt(kInventory, "Columns", 6, 2, 12);

	StockSlots(stock, "PersonaInvSlot%d", 0, InvSlot_LastWornItem, size, columns, true);
	ImGui::Spacing();
	StockButton(stock, "Save set", "IWP_SaveEquip");
	ImGui::SameLine();
	StockButton(stock, "Load set", "IWP_LoadEquip");
	StockCheck(stock, "auto load saved equipment set", "IWP_AutoLoadSaved");
	StockCheck(stock, "auto save current equipment set", "IWP_AutoSave");
	StockCheck(stock, "use equipment in locked slots", "IWP_UseLockedSlots");

	ImGui::SeparatorText("personas");
	CListWnd* list = static_cast<CListWnd*>(Stock(stock, "IWP_PersonaList"));
	const bool listed = ImGui::BeginChild("##personas", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 5.0f), ImGuiChildFlags_Borders);
	if (listed && list)
	{
		const int current = list->GetCurSel();
		for (int i = 0; i < list->GetItemCount(); ++i)
		{
			ImGui::PushID(i);
			if (ImGui::Selectable(list->GetItemText(i, 0).c_str(), i == current))
			{
				char action[32];
				std::snprintf(action, sizeof(action), "listselect %d", i + 1);
				Notify("IWP_PersonaList", action);
			}
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	StockButton(stock, "Create class", "IWP_CreateClass", "Create or swap to an Alternate Persona.");
	ImGui::SameLine();
	StockButton(stock, "Purchase alt-slot", "IWP_AltSlotPurchase", "Purchase an additional Alternate Persona slot.");
}

static void MercTab(CXWnd* stock)
{
	const float size = ClassValue(kInventory, "Size", 40.0f, 24.0f, 72.0f);

	StockSlots(stock, "MercInvSlot%02d", 0, 3, size, 4, false);
	ImGui::SeparatorText("vitals");
	StatTable("##mercvitals", kMercVitals, std::size(kMercVitals));
	ImGui::SeparatorText("attributes");
	StatTable("##mercattributes", kMercAttributes, std::size(kMercAttributes));
	ImGui::SeparatorText("spell mods");
	StatTable("##mercmods", kMercMods, std::size(kMercMods));
	if (pLocalPC && (pLocalPC->GetMercAAPoints() > 0 || pLocalPC->GetMercAAPointsSpent() > 0 || pLocalPC->GetMercAAExp() > 0))
	{
		ImGui::SeparatorText("merc alt. adv.");
		char text[96];
		std::snprintf(text, sizeof(text), "%.2f%%  %d unspent  %d spent", pLocalPC->GetMercAAExpPct(),
			pLocalPC->GetMercAAPoints(), pLocalPC->GetMercAAPointsSpent());
		ProgressBar(text, pLocalPC->GetMercAAExpPct() / 100.0f, Colors().aaBar);
	}
}

static void Progress()
{
	char text[128];
	const std::string expText = LabelText(26);
	std::snprintf(text, sizeof(text), "next level  %s%%", expText.c_str());
	ProgressBar(text, static_cast<float>(pLocalPC->Exp) / (EXP_TO_PCT_RATIO * 100.0f), Colors().expBar);

	const std::string aaText = LabelText(27);
	int unspent = 0;
	int spent = 0;
	if (PcProfile* profile = GetPcProfile())
	{
		unspent = profile->AAPoints;
		spent = profile->AAPointsSpent;
	}
	std::snprintf(text, sizeof(text), "alt. adv.  %s%%   %d unspent  %d spent  %d%% to AA", aaText.c_str(), unspent, spent,
		static_cast<int>(pLocalPC->PercentEXPtoAA));
	ProgressBar(text, static_cast<float>(pLocalPC->AAExp) / (EXP_TO_PCT_RATIO * 100.0f), Colors().aaBar);

	if (pInventoryWnd)
	{
		const int64_t vitalityCap = pInventoryWnd->VitalityCap;
		if (vitalityCap > 0)
		{
			const int64_t vitality = std::min<int64_t>(pLocalPC->Vitality, vitalityCap);
			std::snprintf(text, sizeof(text), "vitality  %.0f%%", static_cast<float>(vitality) * 100.0f / static_cast<float>(vitalityCap));
			ProgressBar(text, static_cast<float>(vitality) / static_cast<float>(vitalityCap), Colors().vitalityBar);
		}
		const int aaVitalityCap = pInventoryWnd->AAVitalityCap;
		if (aaVitalityCap > 0)
		{
			const int64_t aaVitality = std::min<int64_t>(pLocalPC->AAVitality, aaVitalityCap);
			std::snprintf(text, sizeof(text), "AA vitality  %.0f%%", static_cast<float>(aaVitality) * 100.0f / static_cast<float>(aaVitalityCap));
			ProgressBar(text, static_cast<float>(aaVitality) / static_cast<float>(aaVitalityCap), Colors().vitalityBar);
		}
	}
}

void DrawInventory(SkinnedWindow& w)
{
	if (!w.wnd->IsVisible() || !pLocalPC || ProfileClass().empty())
		return;

	constexpr const char* kId = "Inventory##eqgfx";
	const CXRect r = w.wnd->GetScreenRect();
	ImGui::SetNextWindowPos(ImVec2(static_cast<float>(r.left), static_cast<float>(r.top)), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(360.0f, 560.0f), ImGuiCond_FirstUseEver);
	PlaceWindow(kId, true);

	bool open = true;
	if (ImGui::Begin(kId, &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
	{
		NoteWindow(kId);
		CXWnd* stock = w.wnd;
		Progress();
		if (ImGui::BeginTabBar("##inventory"))
		{
			if (ImGui::BeginTabItem("Items"))
			{
				ItemsTab(stock);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Stats"))
			{
				StatsTab();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Persona"))
			{
				PersonaTab(stock);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Currency"))
			{
				CurrencyTab(stock);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Merc"))
			{
				MercTab(stock);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
	}
	ImGui::End();

	if (!open)
		w.wnd->Show(false);
}

} // namespace eqgfx::ui
