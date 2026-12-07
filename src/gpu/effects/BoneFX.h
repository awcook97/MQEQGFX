#pragma once

#include "../LineFX.h"
#include "../MeshFX.h"

#include <initializer_list>
#include <string>
#include <vector>

namespace eqlib { class EQ_Spell; }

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

/**
 * @brief Checks whether a string contains any of several substrings.
 *
 * @param text The string to search
 * @param fragments The substrings to look for
 *
 * @return bool True when text contains at least one of fragments
 */
bool ContainsAny(const std::string& text, std::initializer_list<const char*> fragments);

/**
 * @brief Checks whether a class can cast a spell.
 *
 * @param spell The spell; it must not be null
 * @param classId The class id, 0 to MAX_CLASSES
 *
 * @return bool True when the spell has a castable level for that class
 */
bool CastableByClass(const eqlib::EQ_Spell* spell, int classId);

} // namespace eqgfx::gpu
