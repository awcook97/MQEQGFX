#pragma once

#include "../LineFX.h"
#include "../MeshFX.h"

#include <vector>

namespace eqgfx::gpu {

void PulseDemon(std::vector<FxInstance>& out);
void RenderDemon(MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3], float timeSec);
void ForgetDemon();
void ReleaseDemonDevice();
void ShutdownDemon();
bool DemonCommand(const char* args);
void SetDemonEnabled(bool on);
void DrawDemonOptions();
const char* DemonStatus();

} // namespace eqgfx::gpu
