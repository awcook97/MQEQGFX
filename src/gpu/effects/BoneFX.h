#pragma once

#include "../LineFX.h"
#include "../MeshFX.h"

#include <vector>

namespace eqgfx::gpu {

void BoneFxNoteLanded(int casterId, int targetId, int spellId);
void BoneFxNoteSelfBuffs();
void PulseBoneFx(std::vector<FxInstance>& out);
void RenderBoneFx(MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3], float timeSec);
void OnBoneFxSpawnRemoved(int spawnId);
void ForgetBoneFx();
void ReleaseBoneFxDevice();
void ShutdownBoneFx();
const char* BoneFxStatus();

} // namespace eqgfx::gpu
