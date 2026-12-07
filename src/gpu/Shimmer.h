#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11Buffer;
struct ID3D11Texture2D;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D11BlendState;
struct ID3D11DepthStencilState;
struct ID3D11RasterizerState;

namespace eqgfx::gpu {

struct ShimmerZone
{
	float pos[3] = { 0, 0, 0 };
	float radius = 1.0f;
	float height = 4.0f;
	float strength = 1.0f;
};

inline constexpr size_t kMaxShimmerZones = 16;

class Shimmer
{
public:
	~Shimmer();

	bool EnsureInit(ID3D11Device* device);
	void ReleaseAll();
	void ReleaseDeviceObjects();

	void Render(const ShimmerZone* zones, size_t count, const float viewProj[16], float timeSec);

	bool        Ready() const { return m_ready; }
	const char* LastError() const { return m_error.c_str(); }

private:
	bool CreateObjects();
	bool EnsureCopy(uint32_t width, uint32_t height, uint32_t format);
	void Fail(const std::string& msg);

	ID3D11Device*             m_device = nullptr;
	ID3D11Device*             m_failedDevice = nullptr;
	ID3D11DeviceContext*      m_ctx = nullptr;
	ID3D11VertexShader*       m_vs = nullptr;
	ID3D11PixelShader*        m_ps = nullptr;
	ID3D11Buffer*             m_cb = nullptr;
	ID3D11Texture2D*          m_copy = nullptr;
	ID3D11ShaderResourceView* m_copySrv = nullptr;
	uint32_t                  m_copyW = 0;
	uint32_t                  m_copyH = 0;
	uint32_t                  m_copyFormat = 0;
	ID3D11SamplerState*       m_sampler = nullptr;
	ID3D11BlendState*         m_blend = nullptr;
	ID3D11DepthStencilState*  m_dss = nullptr;
	ID3D11RasterizerState*    m_raster = nullptr;
	std::string               m_error;
	bool                      m_ready = false;
	bool                      m_reported = false;
};

} // namespace eqgfx::gpu
