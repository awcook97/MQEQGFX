#pragma once

#include "../LineFX.h"

#include <cstdint>
#include <vector>

namespace eqgfx::gpu {

bool IsBardSong(int spellId);
void MusicNoteCast(int spellId, int casterId, uint32_t castMs);
void MusicNoteInterrupt(int casterId);
void MusicNoteLanded(int casterId, int targetId, int spellId);
void PulseMusic(std::vector<FxInstance>& out);
void ForgetMusic();

} // namespace eqgfx::gpu
