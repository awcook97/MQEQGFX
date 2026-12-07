#pragma once

#include "../model/dds.h"
#include "../model/eqg.h"

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11InputLayout;
struct ID3D11Buffer;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D11BlendState;
struct ID3D11DepthStencilState;
struct ID3D11RasterizerState;

namespace eqgfx::gpu {

struct MeshVertex
{
	float px, py, pz;
	float nx, ny, nz;
	float u, v;
};

/**
 * @brief Fills in every field of a mesh vertex.
 *
 * @param vertex The vertex to write
 * @param position The world position
 * @param normal The surface normal
 * @param texU The horizontal texture coordinate
 * @param texV The vertical texture coordinate
 */
inline void SetMeshVertex(MeshVertex& vertex, const glm::vec3& position, const glm::vec3& normal, float texU, float texV)
{
	vertex.px = position.x;
	vertex.py = position.y;
	vertex.pz = position.z;
	vertex.nx = normal.x;
	vertex.ny = normal.y;
	vertex.nz = normal.z;
	vertex.u = texU;
	vertex.v = texV;
}

/**
 * @brief Moves a run of vertices onto one point so the triangles they form draw nothing.
 *
 * @param vertices The first vertex of the run
 * @param count The number of vertices in the run
 * @param position The point to collapse them onto
 */
inline void CollapseVertices(MeshVertex* vertices, int count, const glm::vec3& position)
{
	for (int index = 0; index < count; ++index)
		SetMeshVertex(vertices[index], position, glm::vec3{ 0.0f, 0.0f, 1.0f }, 0.0f, 0.0f);
}

struct MeshDraw
{
	int               asset = -1;
	const MeshVertex* verts = nullptr;
	uint32_t          vertCount = 0;
	float             clipZ = -1.0e9f;
	float             soilBand = 0.0f;
	float             alpha = 1.0f;
	float             dissolve = 0.0f;
	float             tint[4] = { 1, 1, 1, 1 };
	float             glow[4] = { 0, 0, 0, 0 };
	float             origin[3] = { 0, 0, 0 };
	bool              hasOrigin = false;
};

inline void SetMeshOrigin(MeshDraw& draw, const std::vector<MeshVertex>& verts)
{
	if (draw.vertCount == 0 || verts.size() < draw.vertCount)
		return;
	double sum[3] = { 0.0, 0.0, 0.0 };
	for (uint32_t v = 0; v < draw.vertCount; ++v)
	{
		sum[0] += verts[v].px;
		sum[1] += verts[v].py;
		sum[2] += verts[v].pz;
	}
	for (int k = 0; k < 3; ++k)
		draw.origin[k] = static_cast<float>(sum[k] / static_cast<double>(draw.vertCount));
	draw.hasOrigin = true;
}

inline constexpr size_t kMaxMeshDraws = 24;

class MeshFX
{
public:
	~MeshFX();

	bool EnsureInit(ID3D11Device* device);
	void ReleaseAll();
	void ReleaseDeviceObjects();

	int  AddAsset(const eqg::Model& model, const std::vector<dds::Image>& textures);
	bool HasAsset(int asset) const;

	void Render(const MeshDraw* draws, size_t count, const float viewProj[16], const float camPos[3], double timeSec);

	bool        Ready() const { return m_ready; }
	const char* LastError() const { return m_error.c_str(); }

private:
	struct Part
	{
		uint32_t firstIndex = 0;
		uint32_t indexCount = 0;
		int      texture = -1;
		uint32_t tint = 0xFFFFFFFF;
	};

	struct Asset
	{
		ID3D11Buffer*                          ib = nullptr;
		ID3D11Buffer*                          vb = nullptr;
		uint32_t                               vertCount = 0;
		std::vector<Part>                      parts;
		std::vector<ID3D11ShaderResourceView*> textures;
		eqg::Model                             model;
		std::vector<dds::Image>                images;
		bool                                   uploaded = false;
	};

	bool CreateShaders();
	bool CreateStates();
	bool Upload(Asset& a);
	void ReleaseAsset(Asset& a);
	void ReleaseObjects();
	void Fail(const std::string& msg);

	ID3D11Device*             m_device = nullptr;
	ID3D11DeviceContext*      m_ctx = nullptr;
	ID3D11VertexShader*       m_vs = nullptr;
	ID3D11PixelShader*        m_ps = nullptr;
	ID3D11InputLayout*        m_layout = nullptr;
	ID3D11Buffer*             m_cb = nullptr;
	ID3D11SamplerState*       m_sampler = nullptr;
	ID3D11BlendState*         m_blend = nullptr;
	ID3D11DepthStencilState*  m_dss = nullptr;
	ID3D11DepthStencilState*  m_dssNoWrite = nullptr;
	ID3D11RasterizerState*    m_raster = nullptr;
	ID3D11ShaderResourceView* m_white = nullptr;
	std::vector<Asset>        m_assets;
	std::string               m_vsCode;
	std::string               m_psCode;
	std::string               m_error;
	bool                      m_ready = false;
	bool                      m_failed = false;
	bool                      m_reported = false;
};

} // namespace eqgfx::gpu
