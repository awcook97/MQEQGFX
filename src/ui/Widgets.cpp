#include "Widgets.h"

#include <mq/imgui/Widgets.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <memory>
#include <cmath>

namespace eqgfx::ui {

Palette& MutableColors()
{
	static Palette palette;
	return palette;
}

const Palette& Colors()
{
	return MutableColors();
}

static constexpr float kPi = 3.14159265f;

static ImU32 Lighten(ImU32 c, float k)
{
	ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
	v.x += (1.0f - v.x) * k;
	v.y += (1.0f - v.y) * k;
	v.z += (1.0f - v.z) * k;
	return ImGui::ColorConvertFloat4ToU32(v);
}

static ImU32 Darken(ImU32 c, float k)
{
	ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
	v.x *= k;
	v.y *= k;
	v.z *= k;
	return ImGui::ColorConvertFloat4ToU32(v);
}

static ImU32 Opacity(ImU32 c, float a)
{
	ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
	v.w = std::clamp(a, 0.0f, 1.0f);
	return ImGui::ColorConvertFloat4ToU32(v);
}

static ImU32 Mix(ImU32 a, ImU32 b, float k)
{
	const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a);
	const ImVec4 y = ImGui::ColorConvertU32ToFloat4(b);
	return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * k, x.y + (y.y - x.y) * k,
		x.z + (y.z - x.z) * k, x.w + (y.w - x.w) * k));
}

static constexpr ColorSeed kSeeds[] = {
	{ "midnight", IM_COL32(18, 20, 26, 255), IM_COL32(70, 76, 92, 255), IM_COL32(95, 150, 230, 255),
		IM_COL32(230, 230, 230, 255), IM_COL32(150, 150, 160, 255), IM_COL32(10, 10, 14, 255),
		IM_COL32(40, 215, 40, 255), IM_COL32(242, 216, 40, 255), IM_COL32(216, 40, 40, 255),
		IM_COL32(64, 115, 242, 255), IM_COL32(230, 191, 51, 255), IM_COL32(255, 216, 64, 255) },
	{ "slate", IM_COL32(32, 36, 42, 255), IM_COL32(92, 100, 112, 255), IM_COL32(120, 170, 215, 255),
		IM_COL32(225, 229, 234, 255), IM_COL32(158, 165, 175, 255), IM_COL32(18, 20, 24, 255),
		IM_COL32(96, 200, 120, 255), IM_COL32(230, 200, 90, 255), IM_COL32(215, 90, 85, 255),
		IM_COL32(90, 140, 220, 255), IM_COL32(215, 180, 90, 255), IM_COL32(235, 205, 110, 255) },
	{ "obsidian", IM_COL32(8, 8, 10, 255), IM_COL32(60, 60, 66, 255), IM_COL32(170, 170, 180, 255),
		IM_COL32(240, 240, 242, 255), IM_COL32(140, 140, 146, 255), IM_COL32(0, 0, 0, 255),
		IM_COL32(70, 210, 90, 255), IM_COL32(235, 205, 60, 255), IM_COL32(225, 60, 60, 255),
		IM_COL32(80, 120, 235, 255), IM_COL32(220, 185, 60, 255), IM_COL32(250, 220, 80, 255) },
	{ "steel", IM_COL32(26, 34, 48, 255), IM_COL32(78, 98, 128, 255), IM_COL32(110, 180, 240, 255),
		IM_COL32(226, 234, 244, 255), IM_COL32(146, 160, 180, 255), IM_COL32(12, 16, 24, 255),
		IM_COL32(70, 200, 160, 255), IM_COL32(225, 195, 95, 255), IM_COL32(220, 95, 100, 255),
		IM_COL32(80, 150, 240, 255), IM_COL32(205, 180, 100, 255), IM_COL32(150, 215, 255, 255) },
	{ "forest", IM_COL32(20, 32, 24, 255), IM_COL32(72, 104, 76, 255), IM_COL32(150, 205, 110, 255),
		IM_COL32(228, 236, 224, 255), IM_COL32(150, 170, 150, 255), IM_COL32(10, 16, 12, 255),
		IM_COL32(110, 215, 110, 255), IM_COL32(225, 205, 100, 255), IM_COL32(210, 95, 80, 255),
		IM_COL32(95, 155, 205, 255), IM_COL32(205, 180, 95, 255), IM_COL32(215, 230, 120, 255) },
	{ "plum", IM_COL32(32, 24, 40, 255), IM_COL32(96, 76, 116, 255), IM_COL32(190, 140, 240, 255),
		IM_COL32(234, 228, 240, 255), IM_COL32(164, 152, 176, 255), IM_COL32(16, 12, 20, 255),
		IM_COL32(110, 205, 140, 255), IM_COL32(235, 200, 110, 255), IM_COL32(225, 95, 120, 255),
		IM_COL32(135, 130, 245, 255), IM_COL32(215, 175, 105, 255), IM_COL32(230, 170, 255, 255) },
	{ "crimson", IM_COL32(36, 20, 22, 255), IM_COL32(112, 68, 70, 255), IM_COL32(235, 110, 95, 255),
		IM_COL32(240, 228, 226, 255), IM_COL32(176, 152, 150, 255), IM_COL32(18, 10, 11, 255),
		IM_COL32(100, 200, 110, 255), IM_COL32(235, 200, 95, 255), IM_COL32(235, 80, 70, 255),
		IM_COL32(110, 140, 230, 255), IM_COL32(220, 175, 90, 255), IM_COL32(250, 170, 110, 255) },
	{ "parchment", IM_COL32(232, 226, 210, 255), IM_COL32(150, 140, 118, 255), IM_COL32(120, 90, 40, 255),
		IM_COL32(40, 36, 30, 255), IM_COL32(104, 98, 88, 255), IM_COL32(206, 198, 180, 255),
		IM_COL32(50, 150, 60, 255), IM_COL32(200, 150, 30, 255), IM_COL32(180, 50, 45, 255),
		IM_COL32(50, 95, 190, 255), IM_COL32(170, 130, 35, 255), IM_COL32(190, 140, 40, 255) },
	{ "contrast", IM_COL32(0, 0, 0, 255), IM_COL32(255, 255, 255, 255), IM_COL32(255, 230, 0, 255),
		IM_COL32(255, 255, 255, 255), IM_COL32(200, 200, 200, 255), IM_COL32(0, 0, 0, 255),
		IM_COL32(0, 255, 0, 255), IM_COL32(255, 230, 0, 255), IM_COL32(255, 40, 40, 255),
		IM_COL32(60, 120, 255, 255), IM_COL32(255, 180, 0, 255), IM_COL32(255, 255, 0, 255) },
};

int ColorThemeCount()
{
	return static_cast<int>(std::size(kSeeds));
}

const char* ColorThemeName(int index)
{
	return index >= 0 && index < ColorThemeCount() ? kSeeds[index].name : kSeeds[0].name;
}

const ColorSeed& ColorThemeSeed(int index)
{
	return kSeeds[index >= 0 && index < ColorThemeCount() ? index : 0];
}

void BuildPalette(const ColorSeed& seed, Palette& out)
{
	const float keepRounding = out.rounding;
	out = Palette{};
	out.rounding = keepRounding;
	out.panel = Opacity(seed.panel, 0.88f);
	out.panelBorder = seed.edge;
	out.title = Opacity(Lighten(seed.panel, 0.08f), 0.94f);
	out.titleText = seed.text;
	out.text = seed.text;
	out.textDim = seed.textDim;
	out.button = Opacity(Lighten(seed.panel, 0.12f), 0.92f);
	out.buttonHover = Opacity(Lighten(seed.panel, 0.22f), 0.96f);
	out.buttonDown = Lighten(seed.panel, 0.34f);
	out.buttonOn = Opacity(Mix(seed.panel, seed.accent, 0.65f), 0.98f);
	out.buttonEdge = Lighten(seed.edge, 0.1f);
	out.disabled = Opacity(Darken(seed.panel, 0.7f), 0.78f);
	out.barBack = Opacity(seed.back, 0.86f);
	out.cooldown = Opacity(seed.back, 0.59f);
	out.recovery = Opacity(seed.mana, 0.59f);
	out.textShadow = Opacity(seed.back, 0.86f);
	out.labelBack = Opacity(seed.back, 0.59f);
	out.iconText = seed.text;
	out.good = seed.good;
	out.bad = seed.bad;
	out.accentText = seed.highlight;
	out.link = Mix(seed.accent, seed.text, 0.25f);
	out.highlight = seed.highlight;
	out.expBar = seed.mana;
	out.aaBar = seed.endur;
	out.vitalityBar = seed.good;
	out.selected = seed.highlight;
	out.findSelected = Mix(seed.accent, seed.good, 0.5f);
	out.gaugeSpecial[0] = Darken(seed.bad, 0.6f);
	out.gaugeSpecial[1] = Mix(Darken(seed.bad, 0.6f), seed.accent, 0.5f);
	out.gaugeSpecial[2] = Lighten(seed.bad, 0.25f);
	out.playerLinkHover = Lighten(seed.accent, 0.25f);
	out.spamLinkHover = seed.good;
	out.spamLink = Darken(seed.warn, 0.6f);
	out.autoAttack = seed.bad;
	out.autoRange = seed.mana;
}

ChromeScope::ChromeScope(ImU32 panel, ImU32 border, ImU32 title, ImU32 text, ImU32 textDim, float rounding,
	float fontScale)
{
	const ImU32 frame = Lighten(panel, 0.12f);
	const ImU32 frameHover = Lighten(panel, 0.22f);
	const ImU32 framePress = Lighten(panel, 0.32f);
	auto push = [this](ImGuiCol idx, ImU32 c) {
		ImGui::PushStyleColor(idx, c);
		++m_colors;
	};
	push(ImGuiCol_WindowBg, panel);
	push(ImGuiCol_PopupBg, panel);
	push(ImGuiCol_Border, border);
	push(ImGuiCol_TitleBg, title);
	push(ImGuiCol_TitleBgActive, Lighten(title, 0.14f));
	push(ImGuiCol_TitleBgCollapsed, title);
	push(ImGuiCol_Text, text);
	push(ImGuiCol_TextDisabled, textDim);
	push(ImGuiCol_FrameBg, frame);
	push(ImGuiCol_FrameBgHovered, frameHover);
	push(ImGuiCol_FrameBgActive, framePress);
	push(ImGuiCol_Button, frame);
	push(ImGuiCol_ButtonHovered, frameHover);
	push(ImGuiCol_ButtonActive, framePress);
	push(ImGuiCol_Header, frame);
	push(ImGuiCol_HeaderHovered, frameHover);
	push(ImGuiCol_HeaderActive, framePress);
	push(ImGuiCol_Separator, border);
	push(ImGuiCol_SeparatorHovered, Lighten(border, 0.2f));
	push(ImGuiCol_ResizeGrip, Opacity(border, 0.35f));
	push(ImGuiCol_ResizeGripHovered, Opacity(border, 0.7f));
	push(ImGuiCol_ScrollbarBg, Opacity(panel, 0.4f));
	push(ImGuiCol_ScrollbarGrab, frame);
	push(ImGuiCol_ScrollbarGrabHovered, frameHover);
	push(ImGuiCol_ScrollbarGrabActive, framePress);
	push(ImGuiCol_CheckMark, text);
	push(ImGuiCol_SliderGrab, frameHover);
	push(ImGuiCol_SliderGrabActive, framePress);
	push(ImGuiCol_Tab, frame);
	push(ImGuiCol_TabHovered, frameHover);
	push(ImGuiCol_TableHeaderBg, frame);
	push(ImGuiCol_TableBorderLight, Opacity(border, 0.5f));
	push(ImGuiCol_TableBorderStrong, border);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
	++m_vars;
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
	++m_vars;
	ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, rounding);
	++m_vars;

	if (fontScale > 0.1f && std::fabs(fontScale - 1.0f) > 0.01f)
	{
		ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * std::clamp(fontScale, 0.5f, 4.0f));
		m_fonts = 1;
	}
}

ChromeScope::~ChromeScope()
{
	if (m_fonts > 0)
		ImGui::PopFont();
	if (m_colors > 0)
		ImGui::PopStyleColor(m_colors);
	if (m_vars > 0)
		ImGui::PopStyleVar(m_vars);
}

std::vector<PaletteField> PaletteFields(Palette& p)
{
	return {
		{ "Panel", "panel", &p.panel },
		{ "PanelBorder", "panel border", &p.panelBorder },
		{ "Title", "title bar", &p.title },
		{ "TitleText", "title text", &p.titleText },
		{ "Text", "text", &p.text },
		{ "TextDim", "dim text", &p.textDim },
		{ "Button", "button", &p.button },
		{ "ButtonHover", "button hovered", &p.buttonHover },
		{ "ButtonDown", "button pressed", &p.buttonDown },
		{ "ButtonOn", "button active", &p.buttonOn },
		{ "ButtonEdge", "button edge", &p.buttonEdge },
		{ "Disabled", "disabled", &p.disabled },
		{ "BarBack", "gauge backing", &p.barBack },
		{ "Cooldown", "cooldown sweep", &p.cooldown },
		{ "Recovery", "recovery sweep", &p.recovery },
		{ "TextShadow", "text shadow", &p.textShadow },
		{ "LabelBack", "label backing", &p.labelBack },
		{ "IconText", "icon text", &p.iconText },
		{ "Good", "good", &p.good },
		{ "Bad", "bad", &p.bad },
		{ "AccentText", "accent text", &p.accentText },
		{ "Link", "link", &p.link },
		{ "Highlight", "highlight", &p.highlight },
		{ "ExpBar", "experience bar", &p.expBar },
		{ "AaBar", "alternate experience bar", &p.aaBar },
		{ "VitalityBar", "vitality bar", &p.vitalityBar },
		{ "Selected", "selected", &p.selected },
		{ "FindSelected", "find selected", &p.findSelected },
		{ "GaugeSpecial1", "gauge special 1", &p.gaugeSpecial[0] },
		{ "GaugeSpecial2", "gauge special 2", &p.gaugeSpecial[1] },
		{ "GaugeSpecial3", "gauge special 3", &p.gaugeSpecial[2] },
		{ "PlayerLinkHover", "player link hovered", &p.playerLinkHover },
		{ "SpamLinkHover", "spam link hovered", &p.spamLinkHover },
		{ "SpamLink", "spam link", &p.spamLink },
		{ "AutoAttack", "auto attack ring", &p.autoAttack },
		{ "AutoRange", "auto range ring", &p.autoRange },
		{ "Outline", "debug outline", &p.outline },
	};
}

void Bar(ImDrawList* dl, ImVec2 min, ImVec2 max, float frac, ImU32 fill, ImU32 back, float rounding)
{
	dl->AddRectFilled(min, max, back, rounding);
	frac = std::clamp(frac, 0.0f, 1.0f);
	if (frac <= 0.0f)
		return;
	const ImVec2 end(min.x + (max.x - min.x) * frac, max.y);
	const ImU32 top = Lighten(fill, 0.25f);
	dl->AddRectFilledMultiColor(min, end, top, top, fill, fill);
}

void CooldownSweep(ImDrawList* dl, ImVec2 min, ImVec2 max, float remaining, ImU32 color)
{
	remaining = std::clamp(remaining, 0.0f, 1.0f);
	if (remaining <= 0.0f)
		return;

	const ImVec2 c((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
	const float r = std::sqrt((max.x - c.x) * (max.x - c.x) + (max.y - c.y) * (max.y - c.y));
	constexpr float kTop = -kPi * 0.5f;
	const float from = kTop + (1.0f - remaining) * 2.0f * kPi;

	dl->PushClipRect(min, max, true);
	const float to = kTop + 2.0f * kPi;
	for (float a = from; a < to; a += kPi)
	{
		const float b = std::min(a + kPi, to);
		dl->PathLineTo(c);
		dl->PathArcTo(c, r, a, b, std::max(2, static_cast<int>(12.0f * (b - a) / kPi)));
		dl->PathFillConvex(color);
	}
	dl->PopClipRect();
}

static std::unique_ptr<CTextureAnimation> s_spellSheet;
static std::unique_ptr<CTextureAnimation> s_itemSheet;
static std::atomic<bool>                  s_sheetsStale{ false };

static CTextureAnimation* Sheet(std::unique_ptr<CTextureAnimation>& sheet, const char* name)
{
	if (s_sheetsStale.exchange(false))
	{
		s_spellSheet.reset();
		s_itemSheet.reset();
	}
	if (!sheet && pSidlMgr)
		if (CTextureAnimation* src = pSidlMgr->FindAnimation(name))
			sheet = std::make_unique<CTextureAnimation>(*src);
	return sheet.get();
}

CTextureAnimation* SpellIconSheet() { return Sheet(s_spellSheet, "A_SpellIcons"); }
CTextureAnimation* ItemIconSheet()  { return Sheet(s_itemSheet, "A_DragItem"); }
void ForgetIconSheets()             { s_sheetsStale = true; }

void Icon(ImDrawList* dl, CTextureAnimation* sheet, int cell, ImVec2 min, ImVec2 max, uint8_t alpha)
{
	if (!sheet || cell < 0)
		return;
	sheet->SetCurCell(cell);
	mq::imgui::DrawTextureAnimation(dl, sheet,
		CXPoint(static_cast<int>(min.x), static_cast<int>(min.y)),
		CXSize(static_cast<int>(max.x - min.x), static_cast<int>(max.y - min.y)),
		mq::MQColor(255, 255, 255, alpha));
}

void Text(ImDrawList* dl, const Mapping& m, int fontStyle, const char* text, const eqlib::CXRect& rect,
	ImU32 color, uint16_t flags)
{
	if (!text || !*text)
		return;
	const eqlib::CXRect r(static_cast<int>(rect.left * m.scale), static_cast<int>(rect.top * m.scale),
		static_cast<int>(rect.right * m.scale), static_cast<int>(rect.bottom * m.scale));
	const ImVec4 v = ImGui::ColorConvertU32ToFloat4(color);
	mq::imgui::DrawEQText(dl, fontStyle, text, r,
		mq::MQColor(static_cast<uint8_t>(v.x * 255), static_cast<uint8_t>(v.y * 255),
			static_cast<uint8_t>(v.z * 255), static_cast<uint8_t>(v.w * 255)), flags);
}

} // namespace eqgfx::ui
