#pragma once

#include <array>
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
	std::vector<std::array<float, 3>> pts;
	float                             radius = 0.0f;
	BoneChainKind                     kind = BoneChainKind::Spine;
	std::vector<float>                radii;
};

bool SpawnBoneChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out);

bool SpawnCapsuleChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out);

void DescribeSpawnBones(eqlib::PlayerClient* sp, std::vector<std::string>& lines);

} // namespace eqgfx::gpu
