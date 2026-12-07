#pragma once

#include "../../model/dds.h"
#include "../../model/eqg.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace eqgfx::gpu {

inline constexpr int kDemonBones = 30;
inline constexpr int kDemonLooks = 17;

enum DemonBoneId : int
{
	DemonBone_Root = 0,
	DemonBone_Spine,
	DemonBone_Chest,
	DemonBone_Neck,
	DemonBone_Head,
	DemonBone_Jaw,
	DemonBone_Arms
};

enum DemonArmPart : int { DemonArm_Clav = 0, DemonArm_Upper, DemonArm_Fore, DemonArm_Hand, DemonArm_Claws };

enum DemonMaterial : int { DemonMat_Skin = 0, DemonMat_Horn, DemonMat_Claw, DemonMat_Tatter, DemonMat_Count };

enum DemonStyle : int { DemonStyle_Embers = 0, DemonStyle_Wisps, DemonStyle_Frost, DemonStyle_Shadow, DemonStyle_Sparks };

constexpr int DemonArmBone(int side, int part)
{
	return DemonBone_Arms + side * 12 + part;
}

constexpr int DemonClawBone(int side, int claw, int seg)
{
	return DemonBone_Arms + side * 12 + DemonArm_Claws + claw * 2 + seg;
}

struct DemonBoneDef
{
	int   parent = -1;
	float head[3] = { 0, 0, 0 };
	float tail[3] = { 0, 0, 0 };
	float radius = 0.05f;
	float curlAxis[3] = { 1, 0, 0 };
};

struct DemonLook
{
	const char* name;
	float       skin[3];
	float       skinHi[3];
	float       vein[3];
	float       veinHot[3];
	float       horn[3];
	float       hornTip[3];
	float       claw[3];
	float       clawTip[3];
	float       smoke[3];
	int         hornStyle;
	int         spikes;
	int         browHorns;
	int         shoulderSpikes;
	bool        fire;
	int         style;
	uint32_t    seed;
	bool        divine = false;
};

struct DemonBody
{
	eqg::Model              model;
	std::vector<dds::Image> textures;
	std::vector<uint8_t>    boneIdx;
	std::vector<float>      boneW;
	std::vector<uint32_t>   emitVerts;
	DemonBoneDef            bones[kDemonBones];
	float                   eye[2][3] = {};
	float                   chestCrack[3] = {};
	float                   mouth[3] = {};
	float                   cell = 0.0f;
	int                     triangles = 0;
	int                     passes = 0;
	float                   buildMs = 0.0f;
	std::string             error;
};

const DemonLook& DemonLookFor(int lookIndex);
void BuildDemonSkeleton(DemonBoneDef bones[kDemonBones]);
bool BuildDemonBody(int lookIndex, DemonBody& out, const std::atomic<bool>& cancel);

} // namespace eqgfx::gpu
