#pragma once

#include "MeshFX.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace eqgfx::gpu {

enum ShellKind : uint32_t
{
	Shell_Dome = 0,
	Shell_Crystals
};

struct ShellDesc
{
	uint32_t kind = Shell_Dome;
	float    pos[3] = { 0.0f, 0.0f, 0.0f };
	float    radius = 4.0f;
	float    height = 6.0f;
	float    growth = 1.0f;
	float    shatter = 0.0f;
	float    tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float    glow[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float    spin = 0.0f;
	uint32_t seed = 0;
};

inline constexpr size_t kMaxShellDraws = 8;

class Shells
{
public:
	void Build(const std::vector<ShellDesc>& descs);
	void Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec);
	void Clear();

private:
	struct Draw
	{
		uint32_t                kind = Shell_Dome;
		uint32_t                seed = 0;
		float                   edgeAlpha = 0.0f;
		MeshDraw                draw;
		std::vector<MeshVertex> verts;
	};

	bool EnsureAssets(MeshFX& mesh);

	std::mutex              m_mutex;
	std::vector<Draw>       m_build;
	std::vector<Draw>       m_ready;
	std::vector<Draw>       m_render;
	size_t                  m_buildCount = 0;
	size_t                  m_readyCount = 0;
	size_t                  m_renderCount = 0;
	bool                    m_fresh = false;

	const MeshFX*           m_owner = nullptr;
	int                     m_domeAsset = -1;
	int                     m_latticeAsset = -1;
	int                     m_crystalAsset = -1;
	bool                    m_modelsReady = false;
	eqg::Model              m_domeModel;
	eqg::Model              m_crystalModel;
	std::vector<dds::Image> m_domeTextures;
	std::vector<dds::Image> m_latticeTextures;
	std::vector<dds::Image> m_crystalTextures;
};

} // namespace eqgfx::gpu
