#pragma once

#include <cstdint>
#include <string_view>

namespace eqgfx::perf {

enum UiRate : int { UiRate_EveryFrame, UiRate_60, UiRate_30, UiRate_15, UiRate_Count };
enum EffectRate : int { EffectRate_EveryPulse, EffectRate_30, EffectRate_15, EffectRate_Count };
enum Background : int { Background_EqTexture, Background_Flat, Background_Count };
enum MeshDetail : int { MeshDetail_Full, MeshDetail_Reduced, MeshDetail_Count };

struct Options
{
	Background background = Background_EqTexture;
	bool       followEqWindow = true;
	bool       stockControlTextures = true;
	bool       mirrorMenus = true;

	UiRate     uiRate = UiRate_EveryFrame;
	bool       antiAlias = true;
	bool       squareCorners = false;
	bool       fastText = false;
	bool       drawOver = false;
	bool       animateTextures = true;

	int        maxParticles = 8192;
	bool       wings = true;
	bool       vines = true;
	bool       shells = true;
	bool       volumes = true;
	bool       shimmer = true;
	bool       particles = true;
	EffectRate effectRate = EffectRate_EveryPulse;
	MeshDetail meshDetail = MeshDetail_Full;
};

const Options& Get();
void           Set(const Options& o);
uint32_t       Generation();

bool KeepStock(std::string_view windowName);
void SetKeepStock(std::string_view windowName, bool keep);

double UiRateSeconds();
double EffectRateSeconds();

void Load();

enum Preset : int
{
	Preset_MaxPerformance,
	Preset_MaxUi,
	Preset_Best,
	Preset_High,
	Preset_Medium,
	Preset_Low,
	Preset_EqStock,
	Preset_Count
};

const char* PresetName(int preset);
const char* PresetBlurb(int preset);
void        ApplyPreset(int preset);

void DrawPerformanceOptions();

} // namespace eqgfx::perf
