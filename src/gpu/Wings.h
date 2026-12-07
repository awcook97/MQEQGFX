#pragma once

#include "Bones.h"
#include "MeshFX.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace eqgfx::gpu {

struct WingDesc
{
	int      spawnId = 0;
	float    span = 1.0f;
	float    growth = 1.0f;
	float    fade = 0.0f;
	float    tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float    glow[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	bool     demonic = false;
	uint32_t seed = 0;
	const std::vector<BoneChain>* chains = nullptr;
	float    heading = -1.0f;
	float    height = 0.0f;
};

inline constexpr size_t kMaxWingDraws = 6;

class Wings
{
public:
	void Build(const std::vector<WingDesc>& descs);
	void Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec);
	void Clear();

private:
	struct Draw
	{
		MeshDraw                draw;
		std::vector<MeshVertex> verts;
		bool                    demonic = false;
	};

	bool EnsureAsset(MeshFX& mesh, int variant);

	std::mutex              m_mutex;
	std::vector<Draw>       m_build;
	std::vector<Draw>       m_ready;
	std::vector<Draw>       m_render;
	size_t                  m_buildCount = 0;
	size_t                  m_readyCount = 0;
	size_t                  m_renderCount = 0;
	bool                    m_fresh = false;

	const MeshFX*           m_owner = nullptr;
	int                     m_asset[2] = { -1, -1 };
	bool                    m_modelReady[2] = { false, false };
	eqg::Model              m_model[2];
	std::vector<dds::Image> m_textures[2];
};

} // namespace eqgfx::gpu
