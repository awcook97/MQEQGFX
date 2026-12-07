#include "PerfOptions.h"

#include "MQEQGFX.h"
#include "SettingsFile.h"
#include "gpu/Particles.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace eqgfx::perf {

namespace {

constexpr const char* kSection = "Perf";

Options                  s_options;
uint32_t                 s_generation = 1;
std::vector<std::string> s_keepStock;
bool                     s_ambientSaved = false;
bool                     s_savedClassFx = false;
bool                     s_savedWorldHover = false;

std::string Lower(std::string_view s)
{
	std::string out(s);
	for (char& c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

void Write()
{
	settings::File& file = settings::Global();
	if (!file.IsOpen())
		return;
	const Options& o = s_options;
	settings::Section sec;
	sec.PutInt("Background", o.background);
	sec.PutBool("FollowEqWindow", o.followEqWindow);
	sec.PutBool("StockControlTextures", o.stockControlTextures);
	sec.PutBool("MirrorMenus", o.mirrorMenus);
	sec.PutInt("UiRate", o.uiRate);
	sec.PutBool("AntiAlias", o.antiAlias);
	sec.PutBool("SquareCorners", o.squareCorners);
	sec.PutBool("FastText", o.fastText);
	sec.PutBool("DrawOver", o.drawOver);
	sec.PutBool("AnimateTextures", o.animateTextures);
	sec.PutInt("MaxParticles", o.maxParticles);
	sec.PutBool("Wings", o.wings);
	sec.PutBool("Vines", o.vines);
	sec.PutBool("Shells", o.shells);
	sec.PutBool("Volumes", o.volumes);
	sec.PutBool("Shimmer", o.shimmer);
	sec.PutBool("Particles", o.particles);
	sec.PutInt("EffectRate", o.effectRate);
	sec.PutInt("MeshDetail", o.meshDetail);
	std::string keep;
	for (const std::string& name : s_keepStock)
	{
		if (!keep.empty())
			keep += ',';
		keep += name;
	}
	sec.Put("KeepStock", keep);
	sec.PutBool("AmbientSaved", s_ambientSaved);
	sec.PutBool("SavedClassFx", s_savedClassFx);
	sec.PutBool("SavedWorldHover", s_savedWorldHover);
	file.SetSection(kSection, std::move(sec));
	file.MarkDirty();
}

Options Clamped(Options o)
{
	o.background = static_cast<Background>(std::clamp<int>(o.background, 0, Background_Count - 1));
	o.uiRate = static_cast<UiRate>(std::clamp<int>(o.uiRate, 0, UiRate_Count - 1));
	o.effectRate = static_cast<EffectRate>(std::clamp<int>(o.effectRate, 0, EffectRate_Count - 1));
	o.meshDetail = static_cast<MeshDetail>(std::clamp<int>(o.meshDetail, 0, MeshDetail_Count - 1));
	o.maxParticles = std::clamp(o.maxParticles, 256, static_cast<int>(gpu::kMaxParticles));
	return o;
}

struct UiPart
{
	Background background;
	bool       stockControlTextures;
	UiRate     uiRate;
	bool       antiAlias;
	bool       squareCorners;
	bool       fastText;
	bool       drawOver;
	bool       animateTextures;
	bool       uiTextBatching;
};

struct FxPart
{
	int        maxParticles;
	bool       wings, vines, shells, volumes, shimmer, particles;
	EffectRate effectRate;
	MeshDetail meshDetail;
	int        quality;
	bool       nametagBatching;
	bool       particleGpu;
	bool       animLod;
	float      animLodDistance;
	bool       renderInBackground;
	bool       ambientOff;
};

constexpr UiPart kUiFastest = { Background_Flat, false, UiRate_15, false, true, true, true, false, true };
constexpr UiPart kUiLossless = { Background_EqTexture, true, UiRate_60, true, false, false, false, true, true };
constexpr UiPart kUiStock = { Background_EqTexture, true, UiRate_EveryFrame, true, false, false, false, true, false };

constexpr FxPart kFxFastest = { 1024, false, false, false, false, false, false, EffectRate_15, MeshDetail_Reduced,
	gpu::FxQuality_Low, true, true, true, 10.0f, false, true };
constexpr FxPart kFxBest = { 8192, true, true, true, true, true, true, EffectRate_EveryPulse, MeshDetail_Full,
	gpu::FxQuality_Ultra, true, true, false, 10.0f, false, false };
constexpr FxPart kFxHigh = { 6144, true, true, true, true, true, true, EffectRate_EveryPulse, MeshDetail_Full,
	gpu::FxQuality_High, true, true, true, 150.0f, false, false };
constexpr FxPart kFxMedium = { 4096, true, true, true, true, false, true, EffectRate_EveryPulse, MeshDetail_Reduced,
	gpu::FxQuality_Medium, true, true, true, 60.0f, false, false };
constexpr FxPart kFxLow = { 2048, true, true, true, false, false, true, EffectRate_EveryPulse, MeshDetail_Reduced,
	gpu::FxQuality_Low, true, true, true, 20.0f, false, false };
constexpr FxPart kFxStock = { 8192, true, true, true, true, true, true, EffectRate_EveryPulse, MeshDetail_Full,
	-1, false, false, false, 10.0f, true, false };

struct PresetDef
{
	const char*   name;
	const char*   blurb;
	const UiPart* ui;
	const FxPart* fx;
};

constexpr PresetDef kPresets[Preset_Count] = {
	{ "Max Performance", "every MQEQGFX speed setting at its fastest: flat cached UI, low effects, no shimmer, volumes, "
		"meshes or spell particles; class animations and world hover off until another effects preset", &kUiFastest,
		&kFxFastest },
	{ "Max UI Performance", "only the mirrored UI: flat backgrounds, square corners, no anti-aliasing, fast text, "
		"15 Hz redraw, draw over stock windows; effects are left alone", &kUiFastest, nullptr },
	{ "Best Quality + Performance", "ultra effects, everything on, plus every speed-up that changes nothing you can see",
		&kUiLossless, &kFxBest },
	{ "High Quality + Performance", "high effects, everything on, plus every speed-up that changes nothing you can see",
		&kUiLossless, &kFxHigh },
	{ "Medium Quality + Performance", "medium effects, no shimmer, lighter meshes, plus every speed-up that changes "
		"nothing you can see", &kUiLossless, &kFxMedium },
	{ "Low Quality + Performance", "low effects, no shimmer or volumes, lighter meshes, plus every speed-up that "
		"changes nothing you can see", &kUiLossless, &kFxLow },
	{ "EQ Stock", "no MQEQGFX speed-ups: every frame redrawn, EQ draws its own particles, no batching, no animation "
		"lod; effect quality is left as it is", &kUiStock, &kFxStock },
};

void ApplyUi(const UiPart& u, Options& o)
{
	o.background = u.background;
	o.stockControlTextures = u.stockControlTextures;
	o.uiRate = u.uiRate;
	o.antiAlias = u.antiAlias;
	o.squareCorners = u.squareCorners;
	o.fastText = u.fastText;
	o.drawOver = u.drawOver;
	o.animateTextures = u.animateTextures;
	SetUiTextBatchEnabled(u.uiTextBatching);
}

void ApplyFx(const FxPart& f, Options& o)
{
	o.maxParticles = f.maxParticles;
	o.wings = f.wings;
	o.vines = f.vines;
	o.shells = f.shells;
	o.volumes = f.volumes;
	o.shimmer = f.shimmer;
	o.particles = f.particles;
	o.effectRate = f.effectRate;
	o.meshDetail = f.meshDetail;

	SetNametagBatchEnabled(f.nametagBatching);
	SetParticleGpuEnabled(f.particleGpu);

	AnimationLodOptions lod = GetAnimationLodOptions();
	lod.enabled = f.animLod;
	lod.distance = f.animLodDistance;
	SetAnimationLodOptions(lod);

	GfxOptions g = GetGfxOptions();
	UnitOptions u = GetUnitOptions();
	g.renderInBackground = f.renderInBackground;
	if (f.ambientOff)
	{
		if (!s_ambientSaved)
		{
			s_savedClassFx = g.classFx;
			s_savedWorldHover = u.worldHover;
			s_ambientSaved = true;
		}
		g.classFx = false;
		u.worldHover = false;
	}
	else if (s_ambientSaved)
	{
		g.classFx = s_savedClassFx;
		u.worldHover = s_savedWorldHover;
		s_ambientSaved = false;
	}
	SetGfxOptions(g);
	SetUnitOptions(u);

	if (f.quality >= 0)
	{
		settings::Global().Set("SpellFx", "Quality", f.quality);
		LoadSpellFxSettings();
	}
}

bool RateCombo(const char* label, int& value, const char* const* names, int count)
{
	ImGui::SetNextItemWidth(160.0f);
	return ImGui::Combo(label, &value, names, count);
}

} // namespace

const Options& Get()
{
	return s_options;
}

void Set(const Options& o)
{
	s_options = Clamped(o);
	++s_generation;
	Write();
}

uint32_t Generation()
{
	return s_generation;
}

bool KeepStock(std::string_view windowName)
{
	if (s_keepStock.empty())
		return false;
	const std::string key = Lower(windowName);
	return std::find(s_keepStock.begin(), s_keepStock.end(), key) != s_keepStock.end();
}

void SetKeepStock(std::string_view windowName, bool keep)
{
	const std::string key = Lower(windowName);
	const auto it = std::find(s_keepStock.begin(), s_keepStock.end(), key);
	if (keep && it == s_keepStock.end())
		s_keepStock.push_back(key);
	else if (!keep && it != s_keepStock.end())
		s_keepStock.erase(it);
	else
		return;
	++s_generation;
	Write();
}

double UiRateSeconds()
{
	switch (s_options.uiRate)
	{
	case UiRate_60: return 1.0 / 60.0;
	case UiRate_30: return 1.0 / 30.0;
	case UiRate_15: return 1.0 / 15.0;
	default:        return 0.0;
	}
}

double EffectRateSeconds()
{
	switch (s_options.effectRate)
	{
	case EffectRate_30: return 1.0 / 30.0;
	case EffectRate_15: return 1.0 / 15.0;
	default:            return 0.0;
	}
}

void Load()
{
	const settings::File& file = settings::Global();
	const Options d;
	Options o;
	o.background = static_cast<Background>(file.GetInt(kSection, "Background", d.background));
	o.followEqWindow = file.GetBool(kSection, "FollowEqWindow", d.followEqWindow);
	o.stockControlTextures = file.GetBool(kSection, "StockControlTextures", d.stockControlTextures);
	o.mirrorMenus = file.GetBool(kSection, "MirrorMenus", d.mirrorMenus);
	o.uiRate = static_cast<UiRate>(file.GetInt(kSection, "UiRate", d.uiRate));
	o.antiAlias = file.GetBool(kSection, "AntiAlias", d.antiAlias);
	o.squareCorners = file.GetBool(kSection, "SquareCorners", d.squareCorners);
	o.fastText = file.GetBool(kSection, "FastText", d.fastText);
	o.drawOver = file.GetBool(kSection, "DrawOver", d.drawOver);
	o.animateTextures = file.GetBool(kSection, "AnimateTextures", d.animateTextures);
	o.maxParticles = file.GetInt(kSection, "MaxParticles", d.maxParticles);
	o.wings = file.GetBool(kSection, "Wings", d.wings);
	o.vines = file.GetBool(kSection, "Vines", d.vines);
	o.shells = file.GetBool(kSection, "Shells", d.shells);
	o.volumes = file.GetBool(kSection, "Volumes", d.volumes);
	o.shimmer = file.GetBool(kSection, "Shimmer", d.shimmer);
	o.particles = file.GetBool(kSection, "Particles", d.particles);
	o.effectRate = static_cast<EffectRate>(file.GetInt(kSection, "EffectRate", d.effectRate));
	o.meshDetail = static_cast<MeshDetail>(file.GetInt(kSection, "MeshDetail", d.meshDetail));
	s_options = Clamped(o);
	s_ambientSaved = file.GetBool(kSection, "AmbientSaved", false);
	s_savedClassFx = file.GetBool(kSection, "SavedClassFx", false);
	s_savedWorldHover = file.GetBool(kSection, "SavedWorldHover", false);

	s_keepStock.clear();
	const std::string keep = file.GetString(kSection, "KeepStock", "");
	size_t start = 0;
	while (start <= keep.size())
	{
		size_t end = keep.find(',', start);
		if (end == std::string::npos)
			end = keep.size();
		if (end > start)
			s_keepStock.push_back(Lower(std::string_view(keep).substr(start, end - start)));
		start = end + 1;
	}
	++s_generation;
}

const char* PresetName(int preset)
{
	return kPresets[std::clamp(preset, 0, Preset_Count - 1)].name;
}

const char* PresetBlurb(int preset)
{
	return kPresets[std::clamp(preset, 0, Preset_Count - 1)].blurb;
}

void ApplyPreset(int preset)
{
	const PresetDef& p = kPresets[std::clamp(preset, 0, Preset_Count - 1)];
	Options o = s_options;
	if (p.ui)
		ApplyUi(*p.ui, o);
	if (p.fx)
		ApplyFx(*p.fx, o);
	Set(o);
	WriteChatf("\ag[MQEQGFX]\ax performance set to \ay%s\ax", p.name);
}

void DrawPerformanceOptions()
{
	static int s_preset = Preset_High;
	ImGui::SetNextItemWidth(240.0f);
	if (ImGui::BeginCombo("##perfpreset", PresetName(s_preset)))
	{
		for (int i = 0; i < Preset_Count; ++i)
		{
			const bool chosen = i == s_preset;
			if (ImGui::Selectable(PresetName(i), chosen))
				s_preset = i;
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", PresetBlurb(i));
			if (chosen)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	if (ImGui::Button("apply##perfpreset"))
		ApplyPreset(s_preset);
	ImGui::TextWrapped("%s", PresetBlurb(s_preset));
	ImGui::TextDisabled("presets change MQEQGFX settings only, never EverQuest's");

	Options o = s_options;
	bool changed = false;

	ImGui::SeparatorText("mirrored UI");
	{
		static const char* const kRates[] = { "every frame", "60 Hz", "30 Hz", "15 Hz" };
		int rate = o.uiRate;
		if (RateCombo("redraw rate", rate, kRates, UiRate_Count))
		{
			o.uiRate = static_cast<UiRate>(rate);
			changed = true;
		}
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("windows that are not changing reuse what they drew last time; the window under the mouse "
				"and anything with gauges, timers, gems, maps or edit boxes still redraws every frame");
	}
	changed |= ImGui::Checkbox("anti-aliasing", &o.antiAlias);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("soft edges on our shapes; off roughly halves the vertices, EQ itself never anti-aliases");
	ImGui::SameLine();
	changed |= ImGui::Checkbox("square corners", &o.squareCorners);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("4 vertices per panel instead of a rounded fan");
	changed |= ImGui::Checkbox("fast text", &o.fastText);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("long text is clipped at the edge instead of being measured and cut with an ellipsis");
	ImGui::SameLine();
	changed |= ImGui::Checkbox("draw over stock windows", &o.drawOver);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("draw each window in one pass, like EQ does, instead of cutting it around stock windows on top");
	changed |= ImGui::Checkbox("animated textures", &o.animateTextures);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("off: animated EQ textures show their first frame");

	ImGui::SeparatorText("effects");
	{
		ImGui::SetNextItemWidth(160.0f);
		changed |= ImGui::SliderInt("max particles", &o.maxParticles, 256, static_cast<int>(gpu::kMaxParticles), "%d",
			ImGuiSliderFlags_Logarithmic);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("spell and summon particles alive at once; the oldest go first");
	}
	changed |= ImGui::Checkbox("wings", &o.wings);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("vines", &o.vines);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("shells", &o.shells);
	changed |= ImGui::Checkbox("volumes", &o.volumes);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("ray-marched fire and smoke");
	ImGui::SameLine();
	changed |= ImGui::Checkbox("shimmer", &o.shimmer);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("heat haze; copies the whole screen, the most pixel-heavy effect");
	ImGui::SameLine();
	changed |= ImGui::Checkbox("spell particles", &o.particles);
	{
		static const char* const kRates[] = { "every pulse", "30 Hz", "15 Hz" };
		int rate = o.effectRate;
		if (RateCombo("effect update rate", rate, kRates, EffectRate_Count))
		{
			o.effectRate = static_cast<EffectRate>(rate);
			changed = true;
		}
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("how often class, spell, bone and summon effects are rebuilt from the world; between "
				"rebuilds they animate in place, so effects on moving spawns step. The target ring and unit markers "
				"always update every pulse");
	}
	{
		static const char* const kDetail[] = { "full", "reduced" };
		int detail = o.meshDetail;
		if (RateCombo("mesh detail", detail, kDetail, MeshDetail_Count))
		{
			o.meshDetail = static_cast<MeshDetail>(detail);
			changed = true;
		}
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("reduced: wings drop their inner covert rows, vines their thorns, leaves and flowers, "
				"shells at most 8 crystals");
	}

	if (changed)
		Set(o);
}

} // namespace eqgfx::perf
