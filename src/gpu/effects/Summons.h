#pragma once

#include "../LineFX.h"
#include "../Particles.h"

#include <cstdint>
#include <vector>

struct ID3D11Device;

namespace eqgfx::gpu {

void SummonsNoteCast(int spellId, int casterId, uint32_t castMs, int count);
void SummonsNoteInterrupt(int casterId);
void SummonsDemo(int count);

void PulseSummons(std::vector<FxInstance>& out);
void RenderSummons(ID3D11Device* device, const float viewProj[16], const float camPos[3], const float camRight[3],
	const float camUp[3], float viewportW, float viewportH);
void ReleaseSummonsDevice();
void ForgetSummons();
void ShutdownSummons();
void OnSummonsSpawnRemoved(int spawnId);

const char* SummonsStatus();
void SummonsSpawnParticles(const std::vector<Particle>& ps);
void SummonsCullPersistent(const float center[3], float radius);

} // namespace eqgfx::gpu
