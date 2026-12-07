#include "MissingBuffs.h"
#include "NativeUi.h"
#include "Suppress.h"
#include "Widgets.h"

#include "../SettingsFile.h"
#include "../MQEQGFX.h"
#include "../PerfOptions.h"

#include "../unitframes/UnitWindow.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace eqgfx::ui {

static constexpr const char* kSection = "UI";
static constexpr const char* kColorSection = "Colors";

static bool     s_loaded = false;
static bool     s_dirty = false;
static uint32_t s_changedAt = 0;
static int      s_colorTheme = 0;
static float    s_textScale = 1.0f;
static char     s_colorFilter[64] = {};

static std::string HexOf(ImU32 color)
{
	char text[16];
	std::snprintf(text, sizeof(text), "%08X", ToARGB(color));
	return text;
}

static bool ReadHex(const std::string& text, ImU32& out)
{
	if (text.empty())
		return false;
	char* end = nullptr;
	const unsigned long value = std::strtoul(text.c_str(), &end, 16);
	if (end == text.c_str())
		return false;
	out = FromARGB(static_cast<uint32_t>(value));
	return true;
}

static void WriteColors()
{
	settings::Section section;
	Palette& p = MutableColors();
	for (const PaletteField& f : PaletteFields(p))
		section.Put(f.key, HexOf(*f.color));
	section.PutFloat("Rounding", p.rounding);
	section.PutInt("Theme", s_colorTheme);
	settings::Global().SetSection(kColorSection, std::move(section));
}

static void Write()
{
	std::string list;
	for (const SkinnedWindow& w : SkinnedWindows())
	{
		if (!w.replace)
			continue;
		if (!list.empty())
			list += ',';
		list += w.name;
	}
	settings::Global().Set(kSection, "Replace", list);
	settings::Global().Set(kSection, "Mirror", MirrorEnabled());
	settings::Global().Set(kSection, "TextScale", s_textScale);
	WriteColors();
}

static ImVec4 Shade(ImU32 color, float alpha)
{
	ImVec4 v = ImGui::ColorConvertU32ToFloat4(color);
	v.w = std::clamp(alpha, 0.0f, 1.0f);
	return v;
}

static ImVec4 Deepen(ImU32 color, float k, float alpha)
{
	ImVec4 v = ImGui::ColorConvertU32ToFloat4(color);
	return ImVec4(v.x * k, v.y * k, v.z * k, std::clamp(alpha, 0.0f, 1.0f));
}

static unitframes::FrameColors FramesFromSeed(const ColorSeed& s)
{
	unitframes::FrameColors c;
	c.bg = Shade(s.panel, 0.85f);
	c.hpHigh = Shade(s.good, 0.90f);
	c.hpMid = Shade(s.warn, 0.90f);
	c.hpLow = Shade(s.bad, 0.90f);
	c.hpFixed = Shade(s.good, 0.90f);
	c.mana = Shade(s.mana, 0.90f);
	c.endurance = Shade(s.endur, 0.90f);
	c.petHp = Shade(s.good, 0.90f);
	c.auxBack = Shade(s.back, 0.55f);
	c.name = Shade(s.text, 0.95f);
	c.nameShadow = Deepen(s.back, 0.4f, 0.90f);
	c.hpTextColor = Shade(s.text, 0.90f);
	c.castFill = Shade(s.accent, 0.95f);
	c.castBack = Shade(s.back, 0.60f);
	c.castText = Shade(s.text, 0.90f);
	c.hoverBorder = Shade(s.text, 0.95f);
	c.targetBorder = Shade(s.highlight, 0.90f);
	c.focusBorder = Shade(s.accent, 0.95f);
	c.idleBorder = Shade(s.edge, 0.60f);
	c.flash = Shade(s.text, 0.65f);
	c.lowHp = Shade(s.bad, 0.90f);
	c.dead = Deepen(s.bad, 0.35f, 0.85f);
	c.aggroHigh = Shade(s.bad, 1.00f);
	c.aggroMid = Shade(s.warn, 1.00f);
	c.aggroLow = Shade(s.textDim, 0.90f);
	c.buffBorderBen = Shade(s.good, 0.90f);
	c.buffBorderDet = Shade(s.bad, 0.90f);
	c.buffBorderMine = Shade(s.highlight, 1.00f);
	c.tag = Shade(s.accent, 1.00f);
	c.healFlash = Shade(s.good, 0.65f);
	c.buffDim = Shade(s.back, 0.45f);
	c.missingText = Shade(s.bad, 1.00f);
	c.needsText = Shade(s.warn, 1.00f);
	c.windowBg = Shade(s.panel, 0.94f);
	c.windowBorder = Shade(s.edge, 0.60f);
	c.titleBg = Deepen(s.panel, 0.7f, 1.00f);
	return c;
}

static void DrawColorEditor()
{
	Palette& p = MutableColors();
	ImGui::SetNextItemWidth(130.0f);
	if (ImGui::BeginCombo("colour theme", ColorThemeName(s_colorTheme)))
	{
		for (int i = 0; i < ColorThemeCount(); ++i)
			if (ImGui::Selectable(ColorThemeName(i), i == s_colorTheme))
				s_colorTheme = i;
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	if (ImGui::Button("apply to everything"))
		ApplyColorTheme(s_colorTheme);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("recolours the windows we draw for EQ and every unit frame at once");
	ImGui::SameLine();
	if (ImGui::Button("mirrored windows only"))
	{
		BuildPalette(ColorThemeSeed(s_colorTheme), p);
		MarkUiSettingsDirty();
	}

	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::SliderFloat("corner rounding", &p.rounding, 0.0f, 12.0f, "%.1f"))
		MarkUiSettingsDirty();
	ImGui::SetNextItemWidth(160.0f);
	ImGui::InputTextWithHint("##colorfilter", "find a colour", s_colorFilter, sizeof(s_colorFilter));

	for (const PaletteField& f : PaletteFields(p))
	{
		if (s_colorFilter[0] && ci_find_substr(f.label, s_colorFilter) == -1)
			continue;
		ImVec4 value = ImGui::ColorConvertU32ToFloat4(*f.color);
		ImGui::PushID(f.key);
		if (ImGui::ColorEdit4(f.label, &value.x, ImGuiColorEditFlags_AlphaBar
			| ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoInputs))
		{
			*f.color = ImGui::ColorConvertFloat4ToU32(value);
			MarkUiSettingsDirty();
		}
		ImGui::PopID();
	}
}

static const char* SkinName(Skin skin)
{
	switch (skin)
	{
	case Skin::Hide:    return "unit frames";
	case Skin::Generic: return "redrawn";
	case Skin::Gems:    return "gem bar";
	case Skin::Hotbar:  return "hot bar";
	case Skin::SpellBook: return "spell book";
	case Skin::Actions: return "actions";
	case Skin::CombatAbilities: return "combat abilities";
	case Skin::Inventory: return "inventory";
	case Skin::Chat: return "chat";
	case Skin::AltAbilities: return "alternate abilities";
	case Skin::Bandolier: return "bandolier";
	case Skin::KeyRing: return "key rings";
	case Skin::Mercenary: return "mercenary";
	case Skin::Bags: return "bags";
	}
	return "";
}

static void DrawWindowRows(bool debug)
{
	const int columns = debug ? 5 : 2;
	if (!ImGui::BeginTable("##nativeui", columns, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
		return;

	if (debug)
	{
		ImGui::TableSetupColumn("window");
		ImGui::TableSetupColumn("ours");
		ImGui::TableSetupColumn("state");
		ImGui::TableSetupColumn("controls");
		ImGui::TableSetupColumn("us");
		ImGui::TableHeadersRow();
	}

	int i = 0;
	for (SkinnedWindow& w : SkinnedWindows())
	{
		ImGui::PushID(i++);
		ImGui::TableNextRow();

		if (debug)
		{
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(w.name.c_str());
			ImGui::TableNextColumn();
			if (ImGui::Checkbox("##replace", &w.replace))
				MarkUiSettingsDirty();
			ImGui::TableNextColumn();
			if (!w.replace)
				ImGui::TextDisabled("stock");
			else if (!w.wnd)
				ImGui::TextDisabled("not loaded");
			else if (!w.wnd->IsVisible())
				ImGui::TextDisabled("closed");
			else
				ImGui::TextUnformatted("drawn");
			ImGui::TableNextColumn();
			ImGui::Text("%d", w.wnd ? w.controls : 0);
			ImGui::TableNextColumn();
			ImGui::Text("%.1f", w.wnd ? w.drawUs : 0.0f);
		}
		else
		{
			ImGui::TableNextColumn();
			if (ImGui::Checkbox(w.name.c_str(), &w.replace))
				MarkUiSettingsDirty();
			ImGui::TableNextColumn();
			if (w.replace && !w.wnd)
				ImGui::TextDisabled("not loaded");
			else
				ImGui::TextDisabled("%s", SkinName(w.skin));
		}

		ImGui::PopID();
	}
	ImGui::EndTable();
}

static void DrawMirrorOptions()
{
	perf::Options o = perf::Get();
	bool changed = false;

	static const char* const kBackgrounds[] = { "EQ texture", "flat" };
	int background = o.background;
	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::Combo("background", &background, kBackgrounds, perf::Background_Count))
	{
		o.background = static_cast<perf::Background>(background);
		changed = true;
	}
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("EQ texture: the window's own tinted background, closest to stock\n"
			"flat: one filled panel, the cheapest");
	changed |= ImGui::Checkbox("follow EQ window settings", &o.followEqWindow);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("use each window's tint, alpha and fade from EQ's window menu; off uses the theme's colours");
	changed |= ImGui::Checkbox("stock textures in controls", &o.stockControlTextures);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("EQ's tree arrows and selected/hover cell textures; off draws the theme's own");
	changed |= ImGui::Checkbox("mirror menus and dropdowns", &o.mirrorMenus);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("off: context menus stay stock, and a window with an open dropdown goes stock until it closes");
	if (changed)
		perf::Set(o);

	if (ImGui::TreeNode("keep stock"))
	{
		ImGui::TextDisabled("checked windows are never mirrored");
		if (ImGui::BeginTable("##keepstock", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
		{
			for (const MirrorRow& row : MirrorReport())
			{
				if (row.ours || row.name == "(unnamed)")
					continue;
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				bool keep = perf::KeepStock(row.name);
				if (ImGui::Checkbox(("##keep" + row.name).c_str(), &keep))
					perf::SetKeepStock(row.name, keep);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.name.c_str());
				ImGui::TableNextColumn();
				ImGui::TextDisabled("%s", row.mirrored ? "mirror" : row.reason.c_str());
			}
			ImGui::EndTable();
		}
		ImGui::TreePop();
	}
}

static void SetAll(bool on)
{
	for (SkinnedWindow& w : SkinnedWindows())
		w.replace = on;
	MarkUiSettingsDirty();
}

void LoadUiSettings()
{
	const std::string list = settings::Global().GetString(kSection, "Replace", "");
	for (const std::string& name : split(list, ','))
		if (SkinnedWindow* w = TryAddSkinned(name))
			w->replace = true;
	SetMirror(settings::Global().GetBool(kSection, "Mirror", false));
	s_textScale = std::clamp(settings::Global().GetFloat(kSection, "TextScale", 1.0f), 0.5f, 3.0f);

	Palette& p = MutableColors();
	s_colorTheme = std::clamp(settings::Global().GetInt(kColorSection, "Theme", 0), 0, ColorThemeCount() - 1);
	for (const PaletteField& f : PaletteFields(p))
		ReadHex(settings::Global().GetString(kColorSection, f.key, ""), *f.color);
	p.rounding = std::clamp(settings::Global().GetFloat(kColorSection, "Rounding", p.rounding), 0.0f, 12.0f);

	s_loaded = true;
	s_dirty = false;
}

float SkinTextScale()
{
	return s_textScale;
}

void SetSkinTextScale(float scale)
{
	s_textScale = std::clamp(scale, 0.5f, 3.0f);
	MarkUiSettingsDirty();
}

void ApplyColorTheme(int index)
{
	const ColorSeed& seed = ColorThemeSeed(index);
	s_colorTheme = std::clamp(index, 0, ColorThemeCount() - 1);
	BuildPalette(seed, MutableColors());

	const unitframes::FrameColors colors = FramesFromSeed(seed);
	for (int i = 0; i < unitframes::kWindowCount; ++i)
		unitframes::SettingsFor(static_cast<unitframes::Window>(i)).colors = colors;
	unitframes::MarkSettingsDirty();
	unitframes::SaveSettings();
	MarkUiSettingsDirty();
}

void DrawColorOptions()
{
	ImGui::PushID("colours");
	ImGui::TextWrapped("One palette paints every window we redraw for EQ; applying a theme also writes the unit "
		"frames' own colours. Every colour here can be set on its own.");
	DrawColorEditor();
	ImGui::PopID();
}

void MarkUiSettingsDirty()
{
	s_dirty = true;
	s_changedAt = static_cast<uint32_t>(EQGetTime());
}

void PulseUiSettings()
{
	if (s_loaded && s_dirty && static_cast<uint32_t>(EQGetTime()) - s_changedAt >= 1500)
	{
		s_dirty = false;
		Write();
	}
}

void FlushUiSettings()
{
	if (s_loaded && s_dirty)
		Write();
	s_dirty = false;
}

void DrawNativeUiOptions()
{
	bool mirror = MirrorEnabled();
	if (ImGui::Checkbox("Mirror UI", &mirror))
		SetMirror(mirror);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("redraw every other stock window in place; a window with a control we cannot draw yet stays stock");
	if (mirror)
	{
		ImGui::Indent();
		DrawMirrorOptions();
		ImGui::Unindent();
	}
	ImGui::TextWrapped("Checked windows are hidden. The unit frames stand in for the player, target, group, "
		"pet, raid, buff and casting windows; spell gems, hot bars and the spell book get windows of our own "
		"that act directly, laid out and stored per class; anything else is redrawn in place and still "
		"clicks through to the game.");
	float text = s_textScale;
	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::SliderFloat("text size", &text, 0.5f, 3.0f, "%.2fx"))
		SetSkinTextScale(text);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("font size inside the windows we draw for EQ; a theme sets it from its own scale");
	if (ImGui::Button("draw every window"))
		SetAll(true);
	ImGui::SameLine();
	if (ImGui::Button("restore every stock window"))
		SetAll(false);
	DrawWindowRows(false);
}

void DrawNativeUiDebug()
{
	UiDebug& d = Debug();
	ImGui::Checkbox("EQ keeps drawing", &d.keepNative);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("both draw: check that ours lines up with the stock window");
	ImGui::SameLine();
	ImGui::Checkbox("control outlines", &d.outlines);

	float total = 0.0f;
	for (const SkinnedWindow& w : SkinnedWindows())
		if (w.wnd)
			total += w.drawUs;
	ImGui::Text("draw hook %s, %d windows hidden, %.1f us to draw ours, client draws last pulse: %u",
		DrawHookInstalled() ? "on" : "off", HiddenCount(), total, EqDrawsLastPulse());

	DrawWindowRows(true);

	if (ImGui::CollapsingHeader("mirror ui coverage"))
	{
		ImGui::Text("%d windows mirrored", MirroredCount());
		if (ImGui::BeginTable("##mirror", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
		{
			ImGui::TableSetupColumn("window");
			ImGui::TableSetupColumn("state");
			ImGui::TableSetupColumn("first control we cannot draw");
			ImGui::TableHeadersRow();
			for (const MirrorRow& row : MirrorReport())
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.name.c_str());
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.ours ? "native" : row.mirrored ? "mirror" : "stock");
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.reason.c_str());
			}
			ImGui::EndTable();
		}
	}
}

} // namespace eqgfx::ui
