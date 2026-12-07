#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11Buffer;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D11BlendState;
struct ID3D11DepthStencilState;
struct ID3D11RasterizerState;
struct ID3D11Texture2D;

namespace eqgfx::gpu {

enum ParticleKind : uint32_t
{
	Particle_Dust = 0,
	Particle_Dirt,
	Particle_Pebble,
	Particle_Smoke,
	Particle_Ember,
	Particle_Spark,
	Particle_Shard,
	Particle_Wisp,
	Particle_BloodDrop,
	Particle_BloodSplat,
	Particle_BloodSmear,
	Particle_BloodMist,
	Particle_Note,
	Particle_NotePair,
	Particle_Clef,
	Particle_SoundRing,
	Particle_Count
};

enum ParticleFlag : uint32_t
{
	ParticleFlag_Additive   = 1u << 0,
	ParticleFlag_Flat       = 1u << 1,
	ParticleFlag_Streak     = 1u << 2,
	ParticleFlag_Bounce     = 1u << 3,
	ParticleFlag_NoDepth    = 1u << 4,
	ParticleFlag_Persistent = 1u << 5,
};

struct Particle
{
	float    pos[3] = { 0, 0, 0 };
	float    vel[3] = { 0, 0, 0 };
	float    size = 0.3f;
	float    sizeEnd = 0.3f;
	float    rot = 0.0f;
	float    rotVel = 0.0f;
	float    rgba[4] = { 1, 1, 1, 1 };
	float    rgbaEnd[4] = { 1, 1, 1, 0 };
	float    birth = 0.0f;
	float    life = 1.0f;
	float    gravity = 0.0f;
	float    drag = 0.0f;
	float    bounce = 0.35f;
	float    groundZ = -1.0e9f;
	uint32_t kind = Particle_Dust;
	uint32_t flags = 0;
};

inline constexpr size_t kMaxParticles = 8192;
inline constexpr size_t kMaxPersistentParticles = 1500;

class ParticleFX
{
public:
	~ParticleFX();

	bool EnsureInit(ID3D11Device* device);
	void ReleaseAll();
	void ReleaseDeviceObjects();

	void Spawn(const Particle& p);
	void Spawn(const std::vector<Particle>& ps);
	void Clear();
	void CullPersistent(const float center[3], float radius);

	void Render(const float viewProj[16], const float camPos[3], const float camRight[3], const float camUp[3],
		float now, float viewportW, float viewportH);

	size_t      Live() const { return m_live.size(); }
	bool        Ready() const { return m_ready; }
	const char* LastError() const { return m_error.c_str(); }

private:
	bool CreateShaders();
	bool CreateBuffers();
	bool CreateStates();
	bool CreateAtlas();
	void Simulate(float now);
	void Fail(const char* tag, const std::string& msg);

	ID3D11Device*             m_device = nullptr;
	ID3D11Device*             m_failedDevice = nullptr;
	ID3D11DeviceContext*      m_ctx = nullptr;
	ID3D11VertexShader*       m_vs = nullptr;
	ID3D11PixelShader*        m_ps = nullptr;
	ID3D11Buffer*             m_cb = nullptr;
	ID3D11Buffer*             m_buffer = nullptr;
	ID3D11ShaderResourceView* m_bufferSrv = nullptr;
	ID3D11Texture2D*          m_atlasTex = nullptr;
	ID3D11ShaderResourceView* m_atlas = nullptr;
	ID3D11SamplerState*       m_sampler = nullptr;
	ID3D11BlendState*         m_blendAlpha = nullptr;
	ID3D11BlendState*         m_blendAdd = nullptr;
	ID3D11DepthStencilState*  m_dssTest = nullptr;
	ID3D11DepthStencilState*  m_dssNone = nullptr;
	ID3D11RasterizerState*    m_raster = nullptr;

	std::mutex            m_pendingMutex;
	std::vector<Particle> m_pending;
	std::vector<Particle> m_live;
	std::vector<uint64_t> m_order;
	std::atomic<bool>     m_clearRequested{ false };
	bool                  m_cullPending = false;
	float                 m_cullCenter[3] = { 0, 0, 0 };
	float                 m_cullRadius = 0.0f;
	bool                  m_cullApply = false;
	float                 m_cullApplyCenter[3] = { 0, 0, 0 };
	float                 m_cullApplyRadius = 0.0f;
	float                 m_lastSim = -1.0f;
	std::string           m_error;
	bool                  m_ready = false;
	bool                  m_reported = false;
};

} // namespace eqgfx::gpu
