#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11Buffer;
struct ID3D11Texture3D;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D11BlendState;
struct ID3D11DepthStencilState;
struct ID3D11RasterizerState;

namespace eqgfx::gpu {

enum VolumeKind : uint32_t
{
	Volume_Fire = 0,
	Volume_Smoke,
	Volume_Plasma,
	Volume_Count
};

struct VolumeDesc
{
	float    pos[3] = { 0, 0, 0 };
	float    radius = 1.0f;
	float    height = 4.0f;
	float    intensity = 1.0f;
	float    rgbaHot[4] = { 0, 0, 0, 0 };
	float    rgbaCool[4] = { 0, 0, 0, 0 };
	float    seed = 0.0f;
	float    wind[2] = { 0, 0 };
	uint32_t kind = Volume_Fire;
};

inline constexpr size_t kMaxVolumes = 32;

class VolumeFX
{
public:
	~VolumeFX();

	bool EnsureInit(ID3D11Device* device);

	void ReleaseAll();
	void ReleaseDeviceObjects();

	void Render(const VolumeDesc* v, size_t count, const float viewProj[16], const float camPos[3],
		const float camRight[3], const float camUp[3], float timeSec, float viewportW, float viewportH);

	bool        Ready() const { return m_ready; }
	const char* LastError() const { return m_error.c_str(); }

private:
	bool CreateShaders();
	bool CreateResources();
	bool CreateStates();
	void Fail(const char* tag, const std::string& msg);

	ID3D11Device*             m_device = nullptr;
	ID3D11DeviceContext*      m_ctx = nullptr;
	ID3D11VertexShader*       m_vs = nullptr;
	ID3D11PixelShader*        m_psFar = nullptr;
	ID3D11PixelShader*        m_psNear = nullptr;
	ID3D11Buffer*             m_cbFrame = nullptr;
	ID3D11Buffer*             m_cbVolumes = nullptr;
	ID3D11Texture3D*          m_noiseTex = nullptr;
	ID3D11ShaderResourceView* m_noiseSrv = nullptr;
	ID3D11SamplerState*       m_sampler = nullptr;
	ID3D11BlendState*         m_blend = nullptr;
	ID3D11DepthStencilState*  m_dss = nullptr;
	ID3D11RasterizerState*    m_raster = nullptr;

	ID3D11Device*        m_failedDevice = nullptr;
	bool                 m_reported = false;
	bool                 m_ready = false;
	std::string          m_error;
	std::vector<uint8_t> m_noise;
};

} // namespace eqgfx::gpu
