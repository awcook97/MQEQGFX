#pragma once

#include <mq/Plugin.h>

#include <imgui.h>

#include <vector>

namespace eqgfx::ui {

struct Palette
{
	ImU32 panel       = IM_COL32(18, 20, 26, 225);
	ImU32 panelBorder = IM_COL32(70, 76, 92, 255);
	ImU32 title       = IM_COL32(32, 36, 46, 240);
	ImU32 titleText   = IM_COL32(220, 224, 232, 255);
	ImU32 text        = IM_COL32(230, 230, 230, 255);
	ImU32 textDim     = IM_COL32(150, 150, 160, 255);
	ImU32 button      = IM_COL32(44, 50, 64, 235);
	ImU32 buttonHover = IM_COL32(62, 70, 90, 245);
	ImU32 buttonDown  = IM_COL32(88, 98, 124, 255);
	ImU32 buttonOn    = IM_COL32(60, 96, 150, 250);
	ImU32 buttonEdge  = IM_COL32(90, 98, 118, 255);
	ImU32 disabled    = IM_COL32(30, 32, 38, 200);
	ImU32 barBack     = IM_COL32(10, 10, 14, 220);
	ImU32 cooldown    = IM_COL32(0, 0, 0, 150);
	ImU32 recovery    = IM_COL32(40, 90, 190, 150);
	ImU32 outline     = IM_COL32(255, 0, 255, 200);
	ImU32 textShadow  = IM_COL32(0, 0, 0, 220);
	ImU32 labelBack   = IM_COL32(0, 0, 0, 150);
	ImU32 iconText    = IM_COL32(255, 255, 255, 255);
	ImU32 good        = IM_COL32(140, 230, 140, 255);
	ImU32 bad         = IM_COL32(242, 128, 115, 255);
	ImU32 accentText  = IM_COL32(255, 209, 89, 255);
	ImU32 link        = IM_COL32(120, 180, 255, 255);
	ImU32 highlight   = IM_COL32(255, 210, 90, 255);
	ImU32 expBar      = IM_COL32(60, 150, 220, 255);
	ImU32 aaBar       = IM_COL32(220, 150, 0, 255);
	ImU32 vitalityBar = IM_COL32(25, 200, 25, 255);
	ImU32 selected        = IM_COL32(255, 255, 0, 255);
	ImU32 findSelected    = IM_COL32(64, 192, 192, 255);
	ImU32 gaugeSpecial[3] = { IM_COL32(128, 0, 0, 255), IM_COL32(128, 0, 128, 255), IM_COL32(192, 128, 128, 255) };
	ImU32 playerLinkHover = IM_COL32(138, 163, 255, 255);
	ImU32 spamLinkHover   = IM_COL32(0, 255, 0, 255);
	ImU32 spamLink        = IM_COL32(128, 128, 0, 255);
	ImU32 autoAttack      = IM_COL32(255, 0, 0, 255);
	ImU32 autoRange       = IM_COL32(0, 0, 255, 255);
	float rounding    = 3.0f;
};

struct ColorSeed
{
	const char* name;
	ImU32       panel;
	ImU32       edge;
	ImU32       accent;
	ImU32       text;
	ImU32       textDim;
	ImU32       back;
	ImU32       good;
	ImU32       warn;
	ImU32       bad;
	ImU32       mana;
	ImU32       endur;
	ImU32       highlight;
};

struct PaletteField
{
	const char* key;
	const char* label;
	ImU32*      color;
};

class ChromeScope
{
public:
	ChromeScope(ImU32 panel, ImU32 border, ImU32 title, ImU32 text, ImU32 textDim, float rounding,
		float fontScale = 1.0f);
	~ChromeScope();

	ChromeScope(const ChromeScope&) = delete;
	ChromeScope& operator=(const ChromeScope&) = delete;

private:
	int m_colors = 0;
	int m_vars = 0;
	int m_fonts = 0;
};

const Palette& Colors();
Palette& MutableColors();
std::vector<PaletteField> PaletteFields(Palette& p);

int ColorThemeCount();
const char* ColorThemeName(int index);
const ColorSeed& ColorThemeSeed(int index);
void BuildPalette(const ColorSeed& seed, Palette& out);

struct Mapping
{
	float scale = 1.0f;

	ImVec2 Point(int x, int y) const { return {x * scale, y * scale}; }
	ImVec2 Min(const eqlib::CXRect& r) const { return Point(r.left, r.top); }
	ImVec2 Max(const eqlib::CXRect& r) const { return Point(r.right, r.bottom); }
};

inline ImU32 WithAlpha(ImU32 c, uint8_t a)
{
	const uint32_t ca = (c >> IM_COL32_A_SHIFT) & 0xff;
	return (c & ~IM_COL32_A_MASK) | (((ca * a) / 255) << IM_COL32_A_SHIFT);
}

inline ImU32 FromARGB(uint32_t argb)
{
	return IM_COL32((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, argb >> 24);
}

inline uint32_t ToARGB(ImU32 c)
{
	return (((c >> IM_COL32_A_SHIFT) & 0xff) << 24) | (((c >> IM_COL32_R_SHIFT) & 0xff) << 16)
		| (((c >> IM_COL32_G_SHIFT) & 0xff) << 8) | ((c >> IM_COL32_B_SHIFT) & 0xff);
}

void Bar(ImDrawList* dl, ImVec2 min, ImVec2 max, float frac, ImU32 fill, ImU32 back, float rounding);

void CooldownSweep(ImDrawList* dl, ImVec2 min, ImVec2 max, float remaining, ImU32 color);

eqlib::CTextureAnimation* SpellIconSheet();
eqlib::CTextureAnimation* ItemIconSheet();
void ForgetIconSheets();

void Icon(ImDrawList* dl, eqlib::CTextureAnimation* sheet, int cell, ImVec2 min, ImVec2 max, uint8_t alpha = 255);

void Text(ImDrawList* dl, const Mapping& m, int fontStyle, const char* text, const eqlib::CXRect& rect,
	ImU32 color, uint16_t flags);

} // namespace eqgfx::ui
