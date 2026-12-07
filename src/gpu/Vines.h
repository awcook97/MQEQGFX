#pragma once

#include "MeshFX.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace eqgfx::gpu {

struct VineDesc
{
	int      spawnId = 0;
	float    growth = 1.0f;
	float    wither = 0.0f;
	float    tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float    glow[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	bool     thorns = true;
	bool     flowers = false;
	bool     roots = false;
	bool     charred = false;
	float    reach = 1.0f;
	uint32_t seed = 0;
};

inline constexpr size_t kMaxVineDraws = 8;
inline constexpr int    kVineStyles = 3;

class Vines
{
public:
	void Build(const std::vector<VineDesc>& descs);
	void Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec);
	void Clear();

private:
	struct Draw
	{
		MeshDraw                draw;
		std::vector<MeshVertex> verts;
		int                     style = 0;
	};

	bool EnsureAsset(MeshFX& mesh, int style);

	std::mutex              m_mutex;
	std::vector<Draw>       m_build;
	std::vector<Draw>       m_ready;
	std::vector<Draw>       m_render;
	size_t                  m_buildCount = 0;
	size_t                  m_readyCount = 0;
	size_t                  m_renderCount = 0;
	bool                    m_fresh = false;

	const MeshFX*           m_owner = nullptr;
	int                     m_asset[kVineStyles] = { -1, -1, -1 };
	bool                    m_modelReady = false;
	eqg::Model              m_model;
	std::vector<dds::Image> m_textures[kVineStyles];
};

} // namespace eqgfx::gpu
