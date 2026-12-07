#pragma once

#include <glm/vec3.hpp>

#include <string>
#include <vector>

namespace eqlib {
class PlayerClient;
}

namespace eqgfx::gpu {

enum class BoneChainKind : int
{
	Spine,
	ArmLeft,
	ArmRight,
	LegLeft,
	LegRight,
	Tail,
	Digit,
	Extra,
};

struct BoneChain
{
	std::vector<glm::vec3> pts;
	float                  radius = 0.0f;
	BoneChainKind          kind = BoneChainKind::Spine;
	std::vector<float>     radii;
};

bool SpawnBoneChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out);

bool SpawnCapsuleChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out);

void DescribeSpawnBones(eqlib::PlayerClient* sp, std::vector<std::string>& lines);

/**
 * @brief Height of a spawn's model for sizing bone effects.
 *
 * @param spawn The spawn; it must not be null
 *
 * @return float AvatarHeight when it is between 0.5 and 200, otherwise 6
 */
float SpawnHeight(eqlib::PlayerClient* spawn);

/**
 * @brief Height of a spawn's body for placing effects above or around it.
 *
 * @param spawn The spawn, or null
 *
 * @return float AvatarHeight when it is above 0.5, otherwise 6
 */
float BodyHeight(const eqlib::PlayerClient* spawn);

} // namespace eqgfx::gpu
