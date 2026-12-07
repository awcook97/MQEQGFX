#pragma once

#include "MeshFX.h"
#include "../model/dds.h"
#include "../model/eqg.h"
#include "../model/wld.h"

#include <initializer_list>
#include <string>
#include <vector>

namespace eqgfx::gpu {

struct Rig
{
	std::string                 code;
	eqg::Model                  model;
	std::vector<dds::Image>     textures;
	std::vector<wld::Animation> anims;
	std::vector<int>            order;
	float                       footZ = 0.0f;
	float                       height = 6.0f;

	const wld::Animation* Find(std::initializer_list<const char*> codes) const;
	const wld::Animation* Find(const std::string& code) const;
	int  Bone(std::initializer_list<const char*> suffixes) const;
	bool Valid() const { return !model.skeleton.empty() && !model.vertices.empty(); }
};

bool LoadRig(const std::string& archive, const std::string& wldName, const std::string& code, Rig& out, std::string& err);

struct RigPose
{
	std::vector<float> R;
	std::vector<float> T;
};

struct RigPlacement
{
	float x = 0, y = 0, z = 0;
	float yaw = 0;
	float pitch = 0;
	float scale = 1.0f;
};

void PoseRig(const Rig& rig, const wld::Animation* an, float frame, const wld::Animation* blendAn, float blendFrame,
	float blend, RigPose& pose);
void SkinRig(const Rig& rig, const RigPose& pose, const RigPlacement& at, std::vector<MeshVertex>& out);
bool RigBoneWorld(const Rig& rig, const RigPose& pose, const RigPlacement& at, int bone, float out[3]);
float AnimFrames(const wld::Animation* an);

} // namespace eqgfx::gpu
