#include "VolumeFX.h"
#include "LineFX.h"
#include "../PerfStats.h"
#include "StateGuard.h"
#include "FxMath.h"

#include <mq/Plugin.h>

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace eqgfx::gpu {

static constexpr int   kNoiseSize = 64;
static constexpr float kTimeWrap = 3600.0f;
static constexpr UINT  kMaxClassInstances = 256;

struct FrameCB
{
	float    viewProj[16];
	float    eye[4];
	float    depthRow[4];
	float    params[4];
	uint32_t base[4];
};
static_assert(sizeof(FrameCB) == 128, "FrameCB must match the HLSL cbuffer");

struct GpuVolume
{
	float posR[4];
	float shape[4];
	float hot[4];
	float cool[4];
	float boxMin[4];
	float boxMax[4];
	float misc[4];
};
static_assert(sizeof(GpuVolume) == 112, "GpuVolume must match the HLSL struct");
static_assert(sizeof(GpuVolume) % 16 == 0, "GpuVolume must be 16-byte packed");

struct VolumeCB
{
	GpuVolume v[kMaxVolumes];
};
static_assert(sizeof(VolumeCB) == 112 * kMaxVolumes, "VolumeCB must match the HLSL cbuffer");
static_assert(kMaxVolumes == 32, "HLSL gVol array is sized 32");

static const char* kShader = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gEye;
    float4 gDepthRow;
    float4 gParams;
    uint4  gBase;
};

struct VolData
{
    float4 posR;
    float4 shape;
    float4 hot;
    float4 cool;
    float4 boxMin;
    float4 boxMax;
    float4 misc;
};

cbuffer VolCB : register(b1)
{
    VolData gVol[32];
};

Texture3D<float4> gNoise : register(t0);
SamplerState gSamp : register(s0);

static const uint kCube[36] =
{
    0, 2, 6, 0, 6, 4,
    1, 5, 7, 1, 7, 3,
    0, 4, 5, 0, 5, 1,
    2, 3, 7, 2, 7, 6,
    0, 1, 3, 0, 3, 2,
    4, 6, 7, 4, 7, 5
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float3 world : TEXCOORD0;
    nointerpolation uint vi : TEXCOORD1;
};

VSOut VSMain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    VSOut o;
    uint vi = min(iid + gBase.x, 31u);
    uint c = kCube[vid % 36u];
    float3 f = float3(float(c & 1u), float((c >> 1) & 1u), float((c >> 2) & 1u));
    float3 w = lerp(gVol[vi].boxMin.xyz, gVol[vi].boxMax.xyz, f);
    o.pos = mul(float4(w, 1.0f), gViewProj);
    o.world = w;
    o.vi = vi;
    return o;
}

struct Smp
{
    float  dens;
    float3 emit;
    float  sigma;
    float3 scat;
};

float4 nz(float3 u)
{
    return gNoise.SampleLevel(gSamp, u, 0.0f);
}

float ign(float2 px)
{
    return frac(52.9829189f * frac(dot(px, float2(0.06711056f, 0.00583715f))));
}

float3 warpAt(float3 u)
{
    float4 w = nz(u);
    return float3(w.r, w.a, w.g) * 2.0f - 1.0f;
}

float fbmAt(float3 u, float oct, float tm)
{
    float4 a = nz(u);
    float n = a.b * 0.5f + a.r * 0.3f + a.g * 0.2f;
    if (oct > 1.5f)
    {
        float4 b = nz(u * 2.71f + float3(0.37f, 0.11f, 0.53f - tm * 0.21f));
        n = n * 0.72f + (b.b * 0.6f + b.a * 0.4f) * 0.28f;
    }
    if (oct > 2.5f)
    {
        float4 c = nz(u * 6.3f + float3(0.71f + tm * 0.05f, 0.29f, 0.17f - tm * 0.6f));
        n = n * 0.86f + (c.r * 0.5f + c.g * 0.5f) * 0.14f;
    }
    return clamp((n - 0.5f) * 5.5f, -1.0f, 1.0f);
}

float3 fireRamp(float T, float3 hot, float3 cool)
{
    float3 ember = cool * cool * 0.55f;
    float3 c = lerp(ember * 0.25f, ember, smoothstep(0.0f, 0.3f, T));
    c = lerp(c, cool, smoothstep(0.25f, 0.55f, T));
    c = lerp(c, hot, smoothstep(0.5f, 0.85f, T));
    c = lerp(c, hot + (1.0f - hot) * 0.65f, smoothstep(0.82f, 1.0f, T));
    return c * (0.12f + 2.4f * T * T);
}

float3 plasmaRamp(float T, float3 hot, float3 cool)
{
    float3 c = lerp(cool * 0.3f, cool, smoothstep(0.0f, 0.45f, T));
    c = lerp(c, hot, smoothstep(0.4f, 0.8f, T));
    c = lerp(c, hot + (1.0f - hot) * 0.7f, smoothstep(0.8f, 1.0f, T));
    return c * (0.25f + 2.4f * T * T);
}

Smp fireSmp(VolData v, float3 p, float tm, float oct, float flick, bool plasma)
{
    Smp o = (Smp)0;
    float r = v.posR.w;
    float h = v.shape.x;
    float seed = v.shape.z;
    float s = (p.z - v.posR.z) / h;
    if (s < -0.04f || s > 1.45f)
        return o;
    float ss = saturate(s);
    float2 q = (p.xy - v.posR.xy) / r;
    q -= v.misc.xy * (h / r) * (ss * ss);
    float sway = sin(tm * 1.7f + seed * 5.1f) * 0.6f + sin(tm * 2.9f + seed * 2.3f) * 0.4f;
    float sway2 = sin(tm * 1.3f + seed * 3.7f);
    q -= float2(sway, sway2) * (0.08f * ss * ss);
    float rad = length(q);
    float capR = v.misc.z;
    if (rad > capR)
        return o;

    float prof;
    if (plasma)
        prof = lerp(0.7f, 1.0f, smoothstep(0.0f, 0.3f, s)) * pow(saturate(1.1f - 0.85f * s), 0.6f);
    else
        prof = lerp(0.82f, 1.0f, smoothstep(0.0f, 0.22f, s)) * pow(saturate(1.12f - 0.88f * s), 0.85f);
    float d = rad / max(prof, 0.08f);
    float topFade = smoothstep(0.5f, 1.3f, s);
    float turb = lerp(0.35f, 1.1f, ss);
    float shrink = (1.0f - saturate(v.shape.y)) * 0.6f;
    float base = 1.0f - d - 0.6f * topFade - shrink;
    if (base + turb <= 0.0f)
        return o;

    if (plasma)
    {
        float ang = s * 2.6f - tm * 1.4f + seed;
        float ca = cos(ang);
        float sa = sin(ang);
        q = float2(q.x * ca - q.y * sa, q.x * sa + q.y * ca);
    }

    float rise = plasma ? 0.45f : 0.62f;
    float3 u = float3(q * 0.26f, s * 0.5f) + float3(seed * 0.173f, seed * 0.319f, 0.0f);
    float3 uw = u * 0.55f + float3(0.5f, 0.21f, -tm * rise * 0.45f);
    float3 wv = warpAt(uw);
    u.xy += wv.xy * (0.05f + 0.07f * ss);
    u.z += wv.z * 0.04f - tm * rise;

    float ns = fbmAt(u, oct, tm);
    float fld = base + ns * turb;
    if (fld <= 0.0f)
        return o;

    o.dens = saturate(fld * 3.0f) * smoothstep(-0.04f, 0.05f, s) * saturate((capR - rad) * 4.0f);

    float T;
    float3 col;
    if (plasma)
    {
        float4 fc = nz(u * 1.9f + float3(0.13f, 0.77f, -tm * 0.3f));
        float rn = (fc.r - 0.5f) * 5.5f;
        float fil = pow(saturate(1.0f - abs(rn)), 10.0f);
        T = saturate((saturate(fld * 1.1f) * 0.55f + fil * saturate(fld * 2.0f + 0.5f) * 0.9f) * flick);
        col = plasmaRamp(T, v.hot.rgb, v.cool.rgb);
        o.sigma = o.dens * 0.45f / r;
    }
    else
    {
        T = saturate(fld * 1.5f) * (1.0f - 0.5f * ss) + 0.3f * saturate(1.0f - d) * (1.0f - ss);
        T = saturate(T * flick);
        col = fireRamp(T, v.hot.rgb, v.cool.rgb);
        o.sigma = o.dens * 0.6f / r;
    }
    o.emit = col * (o.dens * 1.8f / r);
    return o;
}

Smp smokeSmp(VolData v, float3 p, float tm, float oct, bool selfShade)
{
    Smp o = (Smp)0;
    float r = v.posR.w;
    float h = v.shape.x;
    float seed = v.shape.z;
    float s = (p.z - v.posR.z) / h;
    if (s < 0.0f || s > 1.02f)
        return o;
    float ss = saturate(s);
    float2 q = (p.xy - v.posR.xy) / r;
    q -= v.misc.xy * (h / r) * ss;
    float rad = length(q);
    float capR = v.misc.z;
    if (rad > capR)
        return o;

    float prof = lerp(0.45f, 1.7f, pow(ss, 0.8f));
    float d = rad / prof;
    float topFade = smoothstep(0.5f, 1.0f, s);
    float turb = 0.9f;
    float shrink = (1.0f - saturate(v.shape.y)) * 0.5f;
    float base = 1.0f - d - 0.9f * topFade - shrink;
    if (base + turb <= 0.0f)
        return o;

    float3 u = float3(q * 0.17f, s * 0.42f) + float3(seed * 0.173f, seed * 0.319f, 0.0f);
    float3 uw = u * 0.6f + float3(0.31f, 0.67f, -tm * 0.1f);
    float3 wv = warpAt(uw);
    u += wv * 0.09f;
    u.z -= tm * 0.16f;

    float ns = fbmAt(u, oct, tm);
    float fld = base + ns * turb;
    if (fld <= 0.0f)
        return o;

    o.dens = saturate(fld * 1.8f) * smoothstep(0.0f, 0.1f, s) * saturate((capR - rad) * 3.0f);

    float shade = (0.55f + 0.45f * saturate(ns * 0.8f + 0.5f)) * lerp(0.75f, 1.1f, ss);
    if (selfShade)
    {
        float ns2 = fbmAt(u + float3(0.0f, 0.0f, 0.035f), oct, tm);
        shade *= saturate(0.75f + (ns - ns2) * 2.0f);
    }
    o.scat = lerp(v.hot.rgb, v.cool.rgb, smoothstep(0.0f, 0.35f, s)) * shade;
    o.sigma = o.dens * 2.6f / r;
    return o;
}

#ifdef VOL_NEAR
#define VOL_DEPTH SV_Depth
#else
#define VOL_DEPTH SV_Depth
#endif

float4 PSMain(VSOut i, out float oDepth : VOL_DEPTH) : SV_TARGET
{
    oDepth = i.pos.z;
    VolData v = gVol[i.vi];
    float3 ro = gEye.xyz;
    float3 dv = i.world - ro;
    float fragT = length(dv);
    float3 rd = dv / max(fragT, 1e-5f);
    float3 sgn = float3(rd.x >= 0.0f ? 1.0f : -1.0f, rd.y >= 0.0f ? 1.0f : -1.0f, rd.z >= 0.0f ? 1.0f : -1.0f);
    float3 sd = sgn * max(abs(rd), 1e-6f);
    float3 inv = 1.0f / sd;
    float3 t0 = (v.boxMin.xyz - ro) * inv;
    float3 t1 = (v.boxMax.xyz - ro) * inv;
    float3 tlo = min(t0, t1);
    float3 thi = max(t0, t1);
    float tn = max(max(tlo.x, tlo.y), tlo.z);
    float tf = min(min(thi.x, thi.y), thi.z);
    if (tf <= tn)
        discard;

    float kw = dot(rd, gDepthRow.xyz);
    float tNear = kw > 1e-6f ? gParams.z * 1.002f / kw : 0.0f;
    bool frontOk = tn > tNear;
    float mid = 0.5f * (tn + tf);
    bool keep = frontOk ? (fragT < mid) : (fragT >= mid);
    if (!keep)
        discard;

    float ta = max(tn, tNear);
    float tb = tf;
    if (tb <= ta)
        discard;

    uint kind = (uint)(v.shape.w + 0.5f);
    float N = gParams.x;
    float oct = gParams.w;
    float tm = gEye.w;
    bool selfShade = gParams.y > 2.5f;
    float chord = tb - ta;
    float dt = max(chord / N, v.misc.w);
    float jit = ign(i.pos.xy + v.shape.z * 17.0f);
    float flick = 1.0f + 0.6f * (nz(float3(v.shape.z * 0.37f, 0.53f, tm * 0.45f)).b - 0.5f);
    int n = (int)min(ceil(chord / dt), N + 1.0f);

    float t = ta + dt * jit;
    float Tr = 1.0f;
    float3 E = float3(0.0f, 0.0f, 0.0f);
    float3 S = float3(0.0f, 0.0f, 0.0f);
    float hitT = -1.0f;

    [loop]
    for (int k = 0; k < n; ++k)
    {
        if (t >= tb)
            break;
        float3 p = ro + rd * t;
        Smp sm;
        if (kind == 1u)
            sm = smokeSmp(v, p, tm, oct, selfShade);
        else
            sm = fireSmp(v, p, tm, oct, flick, kind == 2u);
        if (sm.dens > 0.001f)
        {
            if (hitT < 0.0f)
                hitT = t;
            float a = 1.0f - exp(-sm.sigma * dt);
            E += Tr * sm.emit * dt;
            S += Tr * sm.scat * a;
            Tr *= 1.0f - a;
            if (Tr < 0.01f)
                break;
        }
        t += dt;
    }

    if (hitT < 0.0f)
        discard;

    float op = max(v.shape.y, 0.0f);
    float aMul = kind == 1u ? 1.0f : (kind == 2u ? 0.15f : 0.35f);
    float3 rgb = (1.0f - exp(-E * (op * flick))) + S * saturate(op);
    float alpha = (1.0f - Tr) * aMul * saturate(op);
    if (max(max(rgb.r, rgb.g), max(rgb.b, alpha)) < 0.002f)
        discard;

    float4 hc = mul(float4(ro + rd * hitT, 1.0f), gViewProj);
    float z = saturate(hc.z / max(hc.w, 1e-5f));
#ifdef VOL_NEAR
    oDepth = z;
#else
    oDepth = max(z, i.pos.z);
#endif
    return float4(rgb, alpha);
}
)HLSL";

static bool Compile(const char* entry, const char* target, bool nearVariant, std::string& code, std::string& error)
{
	const D3D_SHADER_MACRO nearMacros[] = { { "VOL_NEAR", "1" }, { nullptr, nullptr } };
	ID3DBlob* blob = nullptr;
	ID3DBlob* err = nullptr;
	const bool ok = SUCCEEDED(D3DCompile(kShader, std::strlen(kShader), nullptr, nearVariant ? nearMacros : nullptr,
		nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err));
	if (ok)
		code.assign(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize());
	else
	{
		std::string msg = "compile failed";
		if (err && err->GetBufferPointer())
			msg.assign(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
		msg = msg.substr(0, 300);
		for (char& ch : msg)
			if (ch == '\n' || ch == '\r' || ch == '\0')
				ch = ' ';
		error = std::string(entry) + (nearVariant ? " (near): " : ": ") + msg;
	}
	SafeRelease(blob);
	SafeRelease(err);
	return ok;
}

static float Fade(float t)
{
	return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

static uint32_t HashLattice(int x, int y, int z, uint32_t seed)
{
	uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u;
	h ^= static_cast<uint32_t>(y) * 0xd8163841u;
	h ^= static_cast<uint32_t>(z) * 0xcb1ab31fu;
	h ^= seed * 0x9e3779b9u;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

static float GradDot(uint32_t h, float x, float y, float z)
{
	switch (h % 12u)
	{
	case 0:  return x + y;
	case 1:  return -x + y;
	case 2:  return x - y;
	case 3:  return -x - y;
	case 4:  return x + z;
	case 5:  return -x + z;
	case 6:  return x - z;
	case 7:  return -x - z;
	case 8:  return y + z;
	case 9:  return -y + z;
	case 10: return y - z;
	default: return -y - z;
	}
}

static float TilingPerlin(float x, float y, float z, int period, uint32_t seed)
{
	const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
	const int xi = static_cast<int>(fx), yi = static_cast<int>(fy), zi = static_cast<int>(fz);
	const float xf = x - fx, yf = y - fy, zf = z - fz;
	auto wrap = [period](int i) { return ((i % period) + period) % period; };
	const int x0 = wrap(xi), x1 = wrap(xi + 1);
	const int y0 = wrap(yi), y1 = wrap(yi + 1);
	const int z0 = wrap(zi), z1 = wrap(zi + 1);
	const float u = Fade(xf), v = Fade(yf), w = Fade(zf);

	const float n000 = GradDot(HashLattice(x0, y0, z0, seed), xf, yf, zf);
	const float n100 = GradDot(HashLattice(x1, y0, z0, seed), xf - 1.0f, yf, zf);
	const float n010 = GradDot(HashLattice(x0, y1, z0, seed), xf, yf - 1.0f, zf);
	const float n110 = GradDot(HashLattice(x1, y1, z0, seed), xf - 1.0f, yf - 1.0f, zf);
	const float n001 = GradDot(HashLattice(x0, y0, z1, seed), xf, yf, zf - 1.0f);
	const float n101 = GradDot(HashLattice(x1, y0, z1, seed), xf - 1.0f, yf, zf - 1.0f);
	const float n011 = GradDot(HashLattice(x0, y1, z1, seed), xf, yf - 1.0f, zf - 1.0f);
	const float n111 = GradDot(HashLattice(x1, y1, z1, seed), xf - 1.0f, yf - 1.0f, zf - 1.0f);

	const float nx00 = Lerp(n000, n100, u);
	const float nx10 = Lerp(n010, n110, u);
	const float nx01 = Lerp(n001, n101, u);
	const float nx11 = Lerp(n011, n111, u);
	const float nxy0 = Lerp(nx00, nx10, v);
	const float nxy1 = Lerp(nx01, nx11, v);
	return Lerp(nxy0, nxy1, w);
}

static std::vector<uint8_t> BuildNoise()
{
	constexpr int n = kNoiseSize;
	constexpr size_t texels = static_cast<size_t>(n) * n * n;
	static constexpr int      kPeriods[4] = { 8, 16, 4, 8 };
	static constexpr uint32_t kSeeds[4] = { 0x1234u, 0xbeefu, 0x51f1u, 0x77a3u };

	std::vector<float> field(texels * 4);
	for (int c = 0; c < 4; ++c)
	{
		const int period = kPeriods[c];
		const float scale = static_cast<float>(period) / static_cast<float>(n);
		for (int z = 0; z < n; ++z)
			for (int y = 0; y < n; ++y)
				for (int x = 0; x < n; ++x)
				{
					const size_t idx = (static_cast<size_t>(z) * n + y) * n + x;
					field[idx * 4 + c] = TilingPerlin((x + 0.5f) * scale, (y + 0.5f) * scale, (z + 0.5f) * scale,
						period, kSeeds[c]);
				}
	}

	float lo[4] = { 1e30f, 1e30f, 1e30f, 1e30f };
	float hi[4] = { -1e30f, -1e30f, -1e30f, -1e30f };
	for (size_t i = 0; i < texels; ++i)
		for (int c = 0; c < 4; ++c)
		{
			lo[c] = std::min(lo[c], field[i * 4 + c]);
			hi[c] = std::max(hi[c], field[i * 4 + c]);
		}

	std::vector<uint8_t> bytes(texels * 4);
	for (size_t i = 0; i < texels; ++i)
		for (int c = 0; c < 4; ++c)
		{
			const float range = hi[c] - lo[c];
			const float f = range > 1e-6f ? (field[i * 4 + c] - lo[c]) / range : 0.5f;
			bytes[i * 4 + c] = static_cast<uint8_t>(std::clamp(f * 255.0f + 0.5f, 0.0f, 255.0f));
		}
	return bytes;
}

struct SavedState
{
	ID3D11InputLayout*       layout = nullptr;
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

	ID3D11VertexShader*   vs = nullptr;
	ID3D11HullShader*     hs = nullptr;
	ID3D11DomainShader*   ds = nullptr;
	ID3D11GeometryShader* gs = nullptr;
	ID3D11PixelShader*    ps = nullptr;
	ID3D11ClassInstance*  vsInst[kMaxClassInstances] = {};
	ID3D11ClassInstance*  hsInst[kMaxClassInstances] = {};
	ID3D11ClassInstance*  dsInst[kMaxClassInstances] = {};
	ID3D11ClassInstance*  gsInst[kMaxClassInstances] = {};
	ID3D11ClassInstance*  psInst[kMaxClassInstances] = {};
	UINT vsInstCount = kMaxClassInstances;
	UINT hsInstCount = kMaxClassInstances;
	UINT dsInstCount = kMaxClassInstances;
	UINT gsInstCount = kMaxClassInstances;
	UINT psInstCount = kMaxClassInstances;

	ID3D11Buffer*             vsCb[2] = {};
	ID3D11Buffer*             psCb[2] = {};
	ID3D11ShaderResourceView* psSrv = nullptr;
	ID3D11SamplerState*       psSampler = nullptr;

	ID3D11BlendState*        blend = nullptr;
	float                    blendFactor[4] = {};
	UINT                     sampleMask = 0xFFFFFFFF;
	ID3D11DepthStencilState* dss = nullptr;
	UINT                     stencilRef = 0;
	ID3D11RasterizerState*   raster = nullptr;
};

static void Capture(ID3D11DeviceContext* c, SavedState& s)
{
	c->IAGetInputLayout(&s.layout);
	c->IAGetPrimitiveTopology(&s.topology);
	c->VSGetShader(&s.vs, s.vsInst, &s.vsInstCount);
	c->HSGetShader(&s.hs, s.hsInst, &s.hsInstCount);
	c->DSGetShader(&s.ds, s.dsInst, &s.dsInstCount);
	c->GSGetShader(&s.gs, s.gsInst, &s.gsInstCount);
	c->PSGetShader(&s.ps, s.psInst, &s.psInstCount);
	s.vsInstCount = std::min(s.vsInstCount, kMaxClassInstances);
	s.hsInstCount = std::min(s.hsInstCount, kMaxClassInstances);
	s.dsInstCount = std::min(s.dsInstCount, kMaxClassInstances);
	s.gsInstCount = std::min(s.gsInstCount, kMaxClassInstances);
	s.psInstCount = std::min(s.psInstCount, kMaxClassInstances);
	c->VSGetConstantBuffers(0, 2, s.vsCb);
	c->PSGetConstantBuffers(0, 2, s.psCb);
	c->PSGetShaderResources(0, 1, &s.psSrv);
	c->PSGetSamplers(0, 1, &s.psSampler);
	c->OMGetBlendState(&s.blend, s.blendFactor, &s.sampleMask);
	c->OMGetDepthStencilState(&s.dss, &s.stencilRef);
	c->RSGetState(&s.raster);
}

static void Restore(ID3D11DeviceContext* c, SavedState& s)
{
	c->IASetInputLayout(s.layout);
	c->IASetPrimitiveTopology(s.topology);
	c->VSSetShader(s.vs, s.vsInst, s.vsInstCount);
	c->HSSetShader(s.hs, s.hsInst, s.hsInstCount);
	c->DSSetShader(s.ds, s.dsInst, s.dsInstCount);
	c->GSSetShader(s.gs, s.gsInst, s.gsInstCount);
	c->PSSetShader(s.ps, s.psInst, s.psInstCount);
	c->VSSetConstantBuffers(0, 2, s.vsCb);
	c->PSSetConstantBuffers(0, 2, s.psCb);
	c->PSSetShaderResources(0, 1, &s.psSrv);
	c->PSSetSamplers(0, 1, &s.psSampler);
	c->OMSetBlendState(s.blend, s.blendFactor, s.sampleMask);
	c->OMSetDepthStencilState(s.dss, s.stencilRef);
	c->RSSetState(s.raster);

	SafeRelease(s.layout);
	SafeRelease(s.vs); SafeRelease(s.hs); SafeRelease(s.ds); SafeRelease(s.gs); SafeRelease(s.ps);
	for (UINT i = 0; i < s.vsInstCount; ++i) SafeRelease(s.vsInst[i]);
	for (UINT i = 0; i < s.hsInstCount; ++i) SafeRelease(s.hsInst[i]);
	for (UINT i = 0; i < s.dsInstCount; ++i) SafeRelease(s.dsInst[i]);
	for (UINT i = 0; i < s.gsInstCount; ++i) SafeRelease(s.gsInst[i]);
	for (UINT i = 0; i < s.psInstCount; ++i) SafeRelease(s.psInst[i]);
	SafeRelease(s.vsCb[0]); SafeRelease(s.vsCb[1]);
	SafeRelease(s.psCb[0]); SafeRelease(s.psCb[1]);
	SafeRelease(s.psSrv);
	SafeRelease(s.psSampler);
	SafeRelease(s.blend);
	SafeRelease(s.dss);
	SafeRelease(s.raster);
}

static bool SolveEye(const float m[16], float out[3])
{
	const float a00 = m[0], a01 = m[4], a02 = m[8];
	const float a10 = m[1], a11 = m[5], a12 = m[9];
	const float a20 = m[3], a21 = m[7], a22 = m[11];
	const float b0 = -m[12], b1 = -m[13], b2 = -m[15];
	const float det = a00 * (a11 * a22 - a12 * a21) - a01 * (a10 * a22 - a12 * a20) + a02 * (a10 * a21 - a11 * a20);
	if (!std::isfinite(det) || std::fabs(det) < 1e-12f)
		return false;
	const float inv = 1.0f / det;
	out[0] = (b0 * (a11 * a22 - a12 * a21) - a01 * (b1 * a22 - a12 * b2) + a02 * (b1 * a21 - a11 * b2)) * inv;
	out[1] = (a00 * (b1 * a22 - a12 * b2) - b0 * (a10 * a22 - a12 * a20) + a02 * (a10 * b2 - b1 * a20)) * inv;
	out[2] = (a00 * (a11 * b2 - b1 * a21) - a01 * (a10 * b2 - b1 * a20) + b0 * (a10 * a21 - a11 * a20)) * inv;
	return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

static float NearDepth(const float m[16])
{
	const float ww = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
	if (!(ww > 1e-12f))
		return 0.1f;
	const float A = (m[2] * m[3] + m[6] * m[7] + m[10] * m[11]) / ww;
	const float B = A * m[15] - m[14];
	if (!(A > 1e-6f) || !(B > 0.0f))
		return 0.1f;
	const float nearW = B / A;
	return std::isfinite(nearW) ? nearW : 0.1f;
}

static void DefaultColors(uint32_t kind, float hot[4], float cool[4])
{
	if (kind == Volume_Smoke)
	{
		const float h[4] = { 0.34f, 0.24f, 0.17f, 1.0f };
		const float c[4] = { 0.15f, 0.145f, 0.14f, 1.0f };
		std::memcpy(hot, h, sizeof(h));
		std::memcpy(cool, c, sizeof(c));
	}
	else if (kind == Volume_Plasma)
	{
		const float h[4] = { 0.75f, 0.85f, 1.0f, 1.0f };
		const float c[4] = { 0.35f, 0.2f, 1.0f, 1.0f };
		std::memcpy(hot, h, sizeof(h));
		std::memcpy(cool, c, sizeof(c));
	}
	else
	{
		const float h[4] = { 1.0f, 0.84f, 0.5f, 1.0f };
		const float c[4] = { 1.0f, 0.36f, 0.06f, 1.0f };
		std::memcpy(hot, h, sizeof(h));
		std::memcpy(cool, c, sizeof(c));
	}
}

struct Prepared
{
	GpuVolume gpu;
	float     key;
	bool      nearCam;
};

VolumeFX::~VolumeFX() { ReleaseAll(); }

void VolumeFX::ReleaseAll()
{
	ReleaseDeviceObjects();
	m_failedDevice = nullptr;
	m_reported = false;
}

void VolumeFX::ReleaseDeviceObjects()
{
	SafeRelease(m_vs); SafeRelease(m_psFar); SafeRelease(m_psNear);
	SafeRelease(m_cbFrame); SafeRelease(m_cbVolumes);
	SafeRelease(m_noiseSrv); SafeRelease(m_noiseTex); SafeRelease(m_sampler);
	SafeRelease(m_blend); SafeRelease(m_dss); SafeRelease(m_raster);
	SafeRelease(m_ctx);
	m_device = nullptr;
	m_ready = false;
}

void VolumeFX::Fail(const char* tag, const std::string& msg)
{
	m_error = msg;
	if (!m_reported)
	{
		m_reported = true;
		WriteChatf("\ag[MQEQGFX]\ax %s: %s", tag, m_error.c_str());
	}
}

bool VolumeFX::CreateShaders()
{
	std::string vsCode, psFarCode, psNearCode, error;
	if (!Compile("VSMain", "vs_5_0", false, vsCode, error)
		|| !Compile("PSMain", "ps_5_0", false, psFarCode, error)
		|| !Compile("PSMain", "ps_5_0", true, psNearCode, error))
	{
		Fail("fire shader", error);
		return false;
	}
	if (FAILED(m_device->CreateVertexShader(vsCode.data(), vsCode.size(), nullptr, &m_vs))
		|| FAILED(m_device->CreatePixelShader(psFarCode.data(), psFarCode.size(), nullptr, &m_psFar))
		|| FAILED(m_device->CreatePixelShader(psNearCode.data(), psNearCode.size(), nullptr, &m_psNear)))
	{
		SafeRelease(m_vs);
		SafeRelease(m_psFar);
		SafeRelease(m_psNear);
		Fail("fire shader", "shader object creation failed");
		return false;
	}
	return true;
}

bool VolumeFX::CreateResources()
{
	D3D11_BUFFER_DESC bd = {};
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	bd.ByteWidth = sizeof(FrameCB);
	if (FAILED(m_device->CreateBuffer(&bd, nullptr, &m_cbFrame)))
	{
		Fail("fire init", "frame constant buffer creation failed");
		return false;
	}
	bd.ByteWidth = sizeof(VolumeCB);
	if (FAILED(m_device->CreateBuffer(&bd, nullptr, &m_cbVolumes)))
	{
		Fail("fire init", "volume constant buffer creation failed");
		return false;
	}

	if (m_noise.empty())
		m_noise = BuildNoise();

	D3D11_TEXTURE3D_DESC td = {};
	td.Width = kNoiseSize;
	td.Height = kNoiseSize;
	td.Depth = kNoiseSize;
	td.MipLevels = 1;
	td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA init = {};
	init.pSysMem = m_noise.data();
	init.SysMemPitch = kNoiseSize * 4;
	init.SysMemSlicePitch = kNoiseSize * kNoiseSize * 4;
	if (FAILED(m_device->CreateTexture3D(&td, &init, &m_noiseTex)))
	{
		Fail("fire init", "noise texture creation failed");
		return false;
	}
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = td.Format;
	sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
	sd.Texture3D.MostDetailedMip = 0;
	sd.Texture3D.MipLevels = 1;
	if (FAILED(m_device->CreateShaderResourceView(m_noiseTex, &sd, &m_noiseSrv)))
	{
		Fail("fire init", "noise SRV creation failed");
		return false;
	}

	D3D11_SAMPLER_DESC smp = {};
	smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	smp.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	smp.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	smp.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	smp.ComparisonFunc = D3D11_COMPARISON_NEVER;
	smp.MinLOD = 0.0f;
	smp.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(m_device->CreateSamplerState(&smp, &m_sampler)))
	{
		Fail("fire init", "sampler creation failed");
		return false;
	}
	return true;
}

bool VolumeFX::CreateStates()
{
	D3D11_BLEND_DESC bd = {};
	bd.RenderTarget[0].BlendEnable = TRUE;
	bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	if (FAILED(m_device->CreateBlendState(&bd, &m_blend)))
	{
		Fail("fire init", "blend state creation failed");
		return false;
	}

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthEnable = TRUE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	dd.StencilEnable = FALSE;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dss)))
	{
		Fail("fire init", "depth state creation failed");
		return false;
	}

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(m_device->CreateRasterizerState(&rd, &m_raster)))
	{
		Fail("fire init", "rasterizer state creation failed");
		return false;
	}
	return true;
}

bool VolumeFX::EnsureInit(ID3D11Device* device)
{
	if (m_ready && m_device == device)
		return true;
	if (!device)
	{
		m_error = "no d3d11 device";
		return false;
	}
	if (device == m_failedDevice)
		return false;
	if (m_device && m_device != device)
		ReleaseDeviceObjects();

	m_device = device;
	if (!m_ctx)
		m_device->GetImmediateContext(&m_ctx);
	if (!m_ctx)
	{
		m_error = "no immediate context";
		m_failedDevice = device;
		ReleaseDeviceObjects();
		return false;
	}

	if (m_device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0)
	{
		Fail("fire init", "device feature level below 11_0");
		m_failedDevice = device;
		ReleaseDeviceObjects();
		return false;
	}

	if (!CreateShaders() || !CreateResources() || !CreateStates())
	{
		m_failedDevice = device;
		ReleaseDeviceObjects();
		return false;
	}

	m_error.clear();
	m_ready = true;
	return true;
}

void VolumeFX::Render(const VolumeDesc* v, size_t count, const float viewProj[16], const float camPos[3],
	const float[3], const float[3], float timeSec, float, float)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::Volumes);
	if (!m_ready || !m_ctx || !v || count == 0 || !viewProj)
		return;
	const int quality = FxQuality();
	if (quality <= FxQuality_Low)
		return;
	if (count > kMaxVolumes)
		count = kMaxVolumes;

	static constexpr float kSteps[FxQuality_Count] = { 0.0f, 16.0f, 32.0f, 56.0f };
	static constexpr float kOctaves[FxQuality_Count] = { 0.0f, 1.0f, 2.0f, 3.0f };
	const int q = std::clamp(quality, 0, FxQuality_Count - 1);
	const float steps = kSteps[q];

	const float* m = viewProj;
	float eye[3];
	if (!SolveEye(m, eye))
	{
		eye[0] = camPos[0];
		eye[1] = camPos[1];
		eye[2] = camPos[2];
	}
	const float nearW = NearDepth(m);

	Prepared prepared[kMaxVolumes];
	size_t visible = 0;
	for (size_t i = 0; i < count; ++i)
	{
		const VolumeDesc& d = v[i];
		if (!(d.intensity > 0.003f) || !std::isfinite(d.intensity))
			continue;
		if (!std::isfinite(d.pos[0]) || !std::isfinite(d.pos[1]) || !std::isfinite(d.pos[2]))
			continue;
		if (!std::isfinite(d.radius) || !std::isfinite(d.height) || !std::isfinite(d.seed))
			continue;
		const uint32_t kind = d.kind < Volume_Count ? d.kind : static_cast<uint32_t>(Volume_Fire);
		const float r = std::max(d.radius, 0.05f);
		const float h = std::max(d.height, 0.1f);
		const float wx = std::isfinite(d.wind[0]) ? std::clamp(d.wind[0], -2.0f, 2.0f) : 0.0f;
		const float wy = std::isfinite(d.wind[1]) ? std::clamp(d.wind[1], -2.0f, 2.0f) : 0.0f;

		float hot[4], cool[4];
		const bool unset = d.rgbaHot[0] <= 0.0f && d.rgbaHot[1] <= 0.0f && d.rgbaHot[2] <= 0.0f
			&& d.rgbaCool[0] <= 0.0f && d.rgbaCool[1] <= 0.0f && d.rgbaCool[2] <= 0.0f;
		if (unset)
			DefaultColors(kind, hot, cool);
		else
		{
			for (int c = 0; c < 4; ++c)
			{
				hot[c] = std::isfinite(d.rgbaHot[c]) ? std::clamp(d.rgbaHot[c], 0.0f, 1.0f) : 0.0f;
				cool[c] = std::isfinite(d.rgbaCool[c]) ? std::clamp(d.rgbaCool[c], 0.0f, 1.0f) : 0.0f;
			}
		}
		float alphaMul = std::max(hot[3], cool[3]);
		if (!(alphaMul > 0.0f))
			alphaMul = 1.0f;

		const float capR = kind == Volume_Smoke ? 2.9f : 1.45f;
		const float half = (capR + 0.15f) * r;
		const float leanX = wx * h, leanY = wy * h;
		float bmin[3], bmax[3];
		bmin[0] = d.pos[0] + std::min(0.0f, leanX) - half;
		bmax[0] = d.pos[0] + std::max(0.0f, leanX) + half;
		bmin[1] = d.pos[1] + std::min(0.0f, leanY) - half;
		bmax[1] = d.pos[1] + std::max(0.0f, leanY) + half;
		if (kind == Volume_Smoke)
		{
			bmin[2] = d.pos[2] - 0.01f * h;
			bmax[2] = d.pos[2] + 1.03f * h;
		}
		else
		{
			bmin[2] = d.pos[2] - 0.05f * h;
			bmax[2] = d.pos[2] + 1.46f * h;
		}

		float wMin = 1e30f, wMax = -1e30f;
		int outL = 0, outR = 0, outB = 0, outT = 0, outF = 0;
		for (int c = 0; c < 8; ++c)
		{
			const float px = (c & 1) ? bmax[0] : bmin[0];
			const float py = (c & 2) ? bmax[1] : bmin[1];
			const float pz = (c & 4) ? bmax[2] : bmin[2];
			const float cx = px * m[0] + py * m[4] + pz * m[8] + m[12];
			const float cy = px * m[1] + py * m[5] + pz * m[9] + m[13];
			const float cz = px * m[2] + py * m[6] + pz * m[10] + m[14];
			const float cw = px * m[3] + py * m[7] + pz * m[11] + m[15];
			wMin = std::min(wMin, cw);
			wMax = std::max(wMax, cw);
			outL += cx < -cw ? 1 : 0;
			outR += cx > cw ? 1 : 0;
			outB += cy < -cw ? 1 : 0;
			outT += cy > cw ? 1 : 0;
			outF += cz > cw ? 1 : 0;
		}
		if (outL == 8 || outR == 8 || outB == 8 || outT == 8 || outF == 8)
			continue;
		if (!(wMax > nearW))
			continue;

		Prepared& p = prepared[visible++];
		GpuVolume& g = p.gpu;
		g.posR[0] = d.pos[0]; g.posR[1] = d.pos[1]; g.posR[2] = d.pos[2]; g.posR[3] = r;
		g.shape[0] = h;
		g.shape[1] = d.intensity * alphaMul;
		g.shape[2] = std::fmod(d.seed, 1000.0f);
		g.shape[3] = static_cast<float>(kind);
		std::memcpy(g.hot, hot, sizeof(g.hot));
		std::memcpy(g.cool, cool, sizeof(g.cool));
		g.boxMin[0] = bmin[0]; g.boxMin[1] = bmin[1]; g.boxMin[2] = bmin[2]; g.boxMin[3] = 0.0f;
		g.boxMax[0] = bmax[0]; g.boxMax[1] = bmax[1]; g.boxMax[2] = bmax[2]; g.boxMax[3] = 0.0f;
		g.misc[0] = wx;
		g.misc[1] = wy;
		g.misc[2] = capR;
		g.misc[3] = std::min(2.0f * half, bmax[2] - bmin[2]) / steps * 0.5f;
		p.key = 0.5f * (wMin + wMax);
		p.nearCam = wMin < nearW * 1.5f + 1e-3f;
	}
	if (visible == 0)
		return;

	std::stable_sort(prepared, prepared + visible, [](const Prepared& a, const Prepared& b)
	{
		if (a.nearCam != b.nearCam)
			return !a.nearCam;
		return a.key > b.key;
	});
	UINT farCount = 0;
	while (farCount < visible && !prepared[farCount].nearCam)
		++farCount;
	const UINT nearCount = static_cast<UINT>(visible) - farCount;

	ID3D11RenderTargetView* rtv = nullptr;
	ID3D11DepthStencilView* dsv = nullptr;
	m_ctx->OMGetRenderTargets(1, &rtv, &dsv);
	const bool haveTarget = rtv != nullptr;
	SafeRelease(rtv);
	SafeRelease(dsv);
	if (!haveTarget)
		return;

	D3D11_MAPPED_SUBRESOURCE map = {};
	if (FAILED(m_ctx->Map(m_cbVolumes, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
		return;
	VolumeCB* vcb = static_cast<VolumeCB*>(map.pData);
	std::memset(vcb, 0, sizeof(VolumeCB));
	for (size_t i = 0; i < visible; ++i)
		vcb->v[i] = prepared[i].gpu;
	m_ctx->Unmap(m_cbVolumes, 0);

	FrameCB fcb = {};
	std::memcpy(fcb.viewProj, viewProj, sizeof(fcb.viewProj));
	fcb.eye[0] = eye[0];
	fcb.eye[1] = eye[1];
	fcb.eye[2] = eye[2];
	fcb.eye[3] = std::isfinite(timeSec) ? std::fmod(std::fabs(timeSec), kTimeWrap) : 0.0f;
	fcb.depthRow[0] = m[3];
	fcb.depthRow[1] = m[7];
	fcb.depthRow[2] = m[11];
	fcb.depthRow[3] = m[15];
	fcb.params[0] = steps;
	fcb.params[1] = static_cast<float>(q);
	fcb.params[2] = nearW;
	fcb.params[3] = kOctaves[q];

	SavedState saved;
	Capture(m_ctx, saved);

	ID3D11Buffer* cbs[2] = { m_cbFrame, m_cbVolumes };
	const float blendFactor[4] = { 0, 0, 0, 0 };
	m_ctx->IASetInputLayout(nullptr);
	m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_ctx->VSSetShader(m_vs, nullptr, 0);
	m_ctx->HSSetShader(nullptr, nullptr, 0);
	m_ctx->DSSetShader(nullptr, nullptr, 0);
	m_ctx->GSSetShader(nullptr, nullptr, 0);
	m_ctx->VSSetConstantBuffers(0, 2, cbs);
	m_ctx->PSSetConstantBuffers(0, 2, cbs);
	m_ctx->PSSetShaderResources(0, 1, &m_noiseSrv);
	m_ctx->PSSetSamplers(0, 1, &m_sampler);
	m_ctx->OMSetBlendState(m_blend, blendFactor, 0xFFFFFFFF);
	m_ctx->OMSetDepthStencilState(m_dss, 0);
	m_ctx->RSSetState(m_raster);

	auto drawBatch = [&](ID3D11PixelShader* ps, UINT base, UINT n)
	{
		if (n == 0)
			return;
		fcb.base[0] = base;
		D3D11_MAPPED_SUBRESOURCE fm = {};
		if (FAILED(m_ctx->Map(m_cbFrame, 0, D3D11_MAP_WRITE_DISCARD, 0, &fm)))
			return;
		std::memcpy(fm.pData, &fcb, sizeof(fcb));
		m_ctx->Unmap(m_cbFrame, 0);
		m_ctx->PSSetShader(ps, nullptr, 0);
		m_ctx->DrawInstanced(36, n, 0, 0);
	};
	drawBatch(m_psFar, 0, farCount);
	drawBatch(m_psNear, farCount, nearCount);

	Restore(m_ctx, saved);
}

} // namespace eqgfx::gpu
