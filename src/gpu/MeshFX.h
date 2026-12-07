#pragma once

#include "../model/dds.h"
#include "../model/eqg.h"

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
};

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
