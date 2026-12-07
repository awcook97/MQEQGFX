#pragma once

#include "../LineFX.h"
#include "../MeshFX.h"
#include "../Vines.h"
#include "../Wings.h"
#include "../VolumeFX.h"

#include <cstddef>
#include <vector>

struct ID3D11Device;

namespace eqgfx::gpu {

bool RealFormEmit(const FxInstance& ix, int spawnId, float now, std::vector<FxInstance>& out);
void ApplyRealForms(std::vector<FxInstance>& out, size_t from, float now);
bool SubmitVolume(const VolumeDesc& d);
bool SubmitVine(const VineDesc& v);
bool SubmitWings(const WingDesc& w);
bool RealFormsFireAvailable();
bool RealFormsMeshAvailable();
void CommitRealForms(float now);
void RenderRealForms(ID3D11Device* device, MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3],
	const float camRight[3], const float camUp[3], double timeSec, float viewportW, float viewportH);
void ReleaseRealFormsDevice();
void ForgetRealForms();
void ShutdownRealForms();

/**
 * @brief Spawn-rate multiplier for particle effects at the current effects quality.
 *
 * @return float 0 at Low, 0.5 at Medium, 1.6 at Ultra, otherwise 1
 */
float EffectDensity();

} // namespace eqgfx::gpu
