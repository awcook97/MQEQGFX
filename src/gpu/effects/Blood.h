#pragma once

#include <cstdint>

namespace eqgfx::gpu {

void BloodNoteHit(int attackerId, int targetId, int64_t damage, int spellId, bool crit);
void PulseBlood();
void ForgetBlood();
bool BloodEnabled();
void SetBloodEnabled(bool on);
bool BloodCommand(const char* args);
void DrawBloodOptions();
void LoadBloodSettings();
void FlushBloodSettings();

} // namespace eqgfx::gpu
