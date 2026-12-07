#include "Particles.h"
#include "../PerfOptions.h"
#include "../PerfStats.h"
#include "FxMath.h"
#include "StateGuard.h"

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

static constexpr int kAtlas = 2048;
static constexpr int kCell = 512;
static constexpr int kMips = 10;
static constexpr float kPi = 3.14159265359f;

struct GpuParticle
{
	float    pos[3];
	float    size;
	float    vel[3];
	float    rot;
	float    col[4];
	uint32_t kind;
	uint32_t flags;
	float    seed;
	float    pad;
};
static_assert(sizeof(GpuParticle) == 64, "GpuParticle must match the HLSL GP struct");

namespace {
struct CB
{
	float    viewProj[16];
	float    camPos[4];
	float    camRight[4];
	float    camUp[4];
	float    viewportW;
	float    viewportH;
	uint32_t baseParticle;
	float    pad;
};
}
static_assert(sizeof(CB) == 128, "CB must match the HLSL cbuffer");

static const char* kShader = R"HLSL(
cbuffer CB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gCamPos;
    float4 gCamRight;
    float4 gCamUp;
    float  gViewW;
    float  gViewH;
    uint   gBase;
    float  gPad0;
};

struct GP
{
    float3 pos;  float size;
    float3 vel;  float rot;
    float4 col;
    uint   kind; uint flags; float seed; float pad;
};
StructuredBuffer<GP> gParts : register(t0);
Texture2D gAtlas : register(t1);
SamplerState gSamp : register(s0);

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

static const float2 kCorner[6] =
{
    float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(1.0f, 1.0f),
    float2(-1.0f, -1.0f), float2(1.0f, 1.0f), float2(-1.0f, 1.0f)
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    o.pos = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.uv  = float2(0.0f, 0.0f);
    o.col = float4(0.0f, 0.0f, 0.0f, 0.0f);

    GP p = gParts[gBase + vid / 6u];
    float2 c = kCorner[vid % 6u];
    uint kind = min(p.kind, 15u);
    bool isAdd = (p.flags & 1u) != 0u;
    bool isFlat = (p.flags & 2u) != 0u;
    bool isStreak = (p.flags & 4u) != 0u;

    float hs = p.size * 0.5f;
    float hx = hs;
    float hy = hs;
    float cs = cos(p.rot);
    float sn = sin(p.rot);
    float3 ax = gCamRight.xyz * cs + gCamUp.xyz * sn;
    float3 ay = gCamUp.xyz * cs - gCamRight.xyz * sn;

    if (isFlat)
    {
        ax = float3(cs, sn, 0.0f);
        ay = float3(-sn, cs, 0.0f);
    }
    else if (isStreak)
    {
        float4 a4 = mul(float4(p.pos, 1.0f), gViewProj);
        float4 b4 = mul(float4(p.pos + p.vel * 0.05f, 1.0f), gViewProj);
        float2 sd = float2(cs, sn);
        if (a4.w > 0.01f && b4.w > 0.01f)
        {
            float2 dd = (b4.xy / b4.w - a4.xy / a4.w) * float2(gViewW, gViewH);
            float dl = length(dd);
            if (dl > 0.01f)
                sd = dd / dl;
        }
        ax = gCamRight.xyz * sd.x + gCamUp.xyz * sd.y;
        ay = gCamUp.xyz * sd.x - gCamRight.xyz * sd.y;
        hx = hs + min(length(p.vel) * 0.035f, p.size * 3.0f);
        hy = hs * 0.45f;
    }

    float dcam = length(gCamPos.xyz - p.pos);
    float3 world = p.pos + ax * (c.x * hx) + ay * (c.y * hy);
    if (isFlat)
        world.z += 0.04f + min(dcam * 0.0008f, 0.3f);

    bool useLight = (kind <= 3u || kind == 6u) && !isAdd;
    float shade = 1.0f;
    if (useLight)
    {
        float2 ld = float2(ax.z, ay.z);
        shade = lerp(0.55f, 1.0f, saturate(0.5f + 0.45f * dot(c, ld)));
    }

    float fade = 1.0f;
    if (kind == 0u || kind == 3u || kind == 11u)
        fade = smoothstep(0.6f, 2.0f, dcam);
    else
        fade = smoothstep(0.1f, 0.5f, dcam);

    float2 cell = float2((float)(kind & 3u), (float)(kind >> 2u));
    float2 luv = float2(c.x * 0.5f + 0.5f, 0.5f - c.y * 0.5f);
    if (p.seed > 0.5f)
    {
        if (kind == 9u || kind == 10u)
            luv.y = 1.0f - luv.y;
        else if (kind != 8u && kind < 12u)
            luv.x = 1.0f - luv.x;
    }

    o.pos = mul(float4(world, 1.0f), gViewProj);
    o.uv  = (cell + luv) * 0.25f;
    o.col = float4(p.col.rgb * shade, p.col.a * fade);
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET
{
    float4 t = gAtlas.Sample(gSamp, i.uv);
    float a = t.a * i.col.a;
    clip(a - 0.002f);
    return float4(t.rgb * i.col.rgb * i.col.a, a);
}
)HLSL";

static bool Compile(const char* src, const char* entry, const char* target, std::string& code, std::string& error)
{
	ID3DBlob* blob = nullptr;
	ID3DBlob* err = nullptr;
	const bool ok = SUCCEEDED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0,
		&blob, &err));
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
		error = std::string(entry) + ": " + msg;
	}
	SafeRelease(blob);
	SafeRelease(err);
	return ok;
}

struct Px
{
	float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
	float a = 0.0f;
};

static float Sstep(float e0, float e1, float x)
{
	const float t = Clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}

static float Ctr(float n, float k) { return Clamp01((n - 0.5f) * k + 0.5f); }

static uint32_t HashU(int32_t x, int32_t y, uint32_t seed)
{
	uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return h;
}

static float Hash01(int32_t x, int32_t y, uint32_t seed)
{
	return static_cast<float>(HashU(x, y, seed) & 0xFFFFFFu) / 16777216.0f;
}

static float VNoise(float x, float y, uint32_t seed)
{
	const float fx = std::floor(x);
	const float fy = std::floor(y);
	const int32_t ix = static_cast<int32_t>(fx);
	const int32_t iy = static_cast<int32_t>(fy);
	float tx = x - fx;
	float ty = y - fy;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	const float a = Hash01(ix, iy, seed);
	const float b = Hash01(ix + 1, iy, seed);
	const float c = Hash01(ix, iy + 1, seed);
	const float d = Hash01(ix + 1, iy + 1, seed);
	return Lerp(Lerp(a, b, tx), Lerp(c, d, tx), ty);
}

static float Fbm(float x, float y, int octaves, uint32_t seed)
{
	float sum = 0.0f;
	float amp = 0.5f;
	float norm = 0.0f;
	for (int i = 0; i < octaves; ++i)
	{
		sum += amp * VNoise(x, y, seed + static_cast<uint32_t>(i) * 131u);
		norm += amp;
		x = x * 2.03f + 17.1f;
		y = y * 2.03f + 9.7f;
		amp *= 0.5f;
	}
	return sum / norm;
}

static Px CellDust(float x, float y)
{
	const float r = std::sqrt(x * x + y * y);
	if (r >= 1.0f)
		return {};
	const float qx = Fbm(x * 1.8f + 1.7f, y * 1.8f + 9.2f, 3, 31);
	const float qy = Fbm(x * 1.8f + 8.3f, y * 1.8f + 2.8f, 3, 32);
	const float n = Fbm(x * 3.2f + qx * 1.6f, y * 3.2f + qy * 1.6f, 5, 33);
	const float edge = r + (n - 0.5f) * 0.75f;
	const float body = 1.0f - Sstep(0.18f, 0.80f, edge);
	const float a = Clamp01(body * (0.35f + 0.9f * n));
	const float lum = 0.70f + 0.30f * Ctr(n, 2.2f);
	return { lum, lum, lum * 0.97f, a };
}

static Px CellDirt(float x, float y)
{
	const float r = std::sqrt(x * x + y * y);
	if (r >= 0.98f)
		return {};
	const float ang = std::atan2(y, x);
	const float rad = 0.60f + 0.32f * (Fbm(std::cos(ang) * 1.3f + 3.0f, std::sin(ang) * 1.3f + 3.0f, 3, 11) - 0.5f);
	const float crumble = (Fbm(x * 10.0f, y * 10.0f, 3, 12) - 0.5f) * 0.10f;
	const float d = r - rad + crumble;
	const float a = 1.0f - Sstep(-0.012f, 0.012f, d);
	if (a <= 0.0f)
		return {};

	auto height = [&](float hx, float hy) {
		const float rr = std::sqrt(hx * hx + hy * hy) / rad;
		const float dome = std::sqrt(Clamp01(1.0f - rr * rr));
		return dome * 0.9f + (Fbm(hx * 6.0f, hy * 6.0f, 3, 13) - 0.5f) * 0.55f;
	};
	const float e = 0.012f;
	const float nx = -(height(x + e, y) - height(x - e, y)) / (2.0f * e) * 0.35f;
	const float ny = -(height(x, y + e) - height(x, y - e)) / (2.0f * e) * 0.35f;
	const float nl = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
	const float lx = -0.45f, ly = 0.55f, lz = 0.70f;
	const float ll = 1.0f / std::sqrt(lx * lx + ly * ly + lz * lz);
	const float diff = std::max(0.0f, (nx * lx + ny * ly + lz) * nl * ll);
	const float shade = 0.50f + 0.75f * diff;

	const float var = Fbm(x * 5.0f, y * 5.0f, 4, 14);
	float cr = 0.34f * (0.7f + 0.6f * var);
	float cg = 0.23f * (0.7f + 0.6f * var);
	float cb = 0.14f * (0.7f + 0.6f * var);
	if (VNoise(x * 45.0f, y * 45.0f, 15) > 0.80f)
	{
		cr *= 0.55f; cg *= 0.55f; cb *= 0.55f;
	}
	if (VNoise(x * 38.0f, y * 38.0f, 16) > 0.86f)
	{
		cr = Lerp(cr, 0.50f, 0.6f); cg = Lerp(cg, 0.42f, 0.6f); cb = Lerp(cb, 0.33f, 0.6f);
	}
	const float ao = 0.65f + 0.35f * Sstep(0.0f, 0.35f, -d);
	const float k = shade * ao;
	return { Clamp01(cr * k), Clamp01(cg * k), Clamp01(cb * k), a };
}

static Px CellPebble(float x, float y)
{
	const float rc = std::cos(0.4f);
	const float rs = std::sin(0.4f);
	const float xr = x * rc + y * rs;
	const float yr = -x * rs + y * rc;
	const float u = xr / 0.58f;
	const float v = yr / 0.44f;
	const float e = std::sqrt(u * u + v * v) + (Fbm(x * 5.0f, y * 5.0f, 3, 21) - 0.5f) * 0.10f;
	const float a = 1.0f - Sstep(0.99f, 1.01f, e);
	if (a <= 0.0f)
		return {};

	const float hz = std::sqrt(Clamp01(1.0f - e * e));
	float nx = (u * rc - v * rs) * 0.9f + (Fbm(x * 18.0f, y * 18.0f, 2, 22) - 0.5f) * 0.35f;
	float ny = (u * rs + v * rc) * 0.9f + (Fbm(x * 18.0f + 5.0f, y * 18.0f + 5.0f, 2, 23) - 0.5f) * 0.35f;
	float nz = hz + 0.15f;
	const float nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
	nx *= nl; ny *= nl; nz *= nl;
	const float lx = -0.45f, ly = 0.55f, lz = 0.70f;
	const float ll = 1.0f / std::sqrt(lx * lx + ly * ly + lz * lz);
	const float diff = std::max(0.0f, (nx * lx + ny * ly + nz * lz) * ll);
	float hxv = lx * ll, hyv = ly * ll, hzv = lz * ll + 1.0f;
	const float hl = 1.0f / std::sqrt(hxv * hxv + hyv * hyv + hzv * hzv);
	const float spec = std::pow(std::max(0.0f, (nx * hxv + ny * hyv + nz * hzv) * hl), 36.0f) * 0.55f;

	const float grain = 0.8f + 0.4f * Fbm(x * 14.0f, y * 14.0f, 3, 24);
	const float shade = 0.35f + 0.85f * diff;
	const float edge = 1.0f - 0.35f * Sstep(0.7f, 1.0f, e);
	const float k = grain * shade * edge;
	return { Clamp01(0.46f * k + spec), Clamp01(0.42f * k + spec), Clamp01(0.37f * k + spec), a };
}

static Px CellSmoke(float x, float y)
{
	const float r = std::sqrt(x * x + y * y);
	if (r >= 1.0f)
		return {};
	const float q1 = Fbm(x * 1.4f + 2.3f, y * 1.4f + 6.1f, 3, 41);
	const float q2 = Fbm(x * 1.4f + 7.9f, y * 1.4f + 1.3f, 3, 42);
	const float n = Fbm(x * 2.0f + q1 * 3.0f, y * 2.0f + q2 * 3.0f, 6, 43);
	const float edge = r + (q1 - 0.5f) * 0.55f;
	const float mask = 1.0f - Sstep(0.25f, 0.95f, edge);
	const float dens = Ctr(n, 3.2f);
	const float a = Clamp01(mask * (0.15f + 0.85f * dens) * 0.85f);
	const float lum = 0.55f + 0.45f * Ctr(n, 2.0f);
	return { lum, lum, lum, a };
}

static Px CellEmber(float x, float y)
{
	const float r = std::sqrt(x * x + y * y);
	if (r >= 1.0f)
		return {};
	const float rr = r * (1.0f + 0.36f * (Fbm(x * 3.0f + 1.0f, y * 3.0f + 4.0f, 3, 51) - 0.5f));
	const float core = std::exp(-rr * rr * 38.0f);
	const float glow = std::exp(-rr * 4.2f);
	const float a = Clamp01(core + glow * 0.75f) * (1.0f - Sstep(0.55f, 0.98f, r));
	const float lum = 0.55f + 0.45f * Clamp01(core * 1.5f);
	return { lum, lum, lum, a };
}

static Px CellSpark(float x, float y)
{
	const float ax = std::fabs(x);
	const float ay = std::fabs(y);
	if (ax >= 1.0f)
		return {};
	const float w = 0.035f + 0.10f * std::pow(1.0f - ax, 1.5f);
	const float q = ay / w;
	const float core = std::exp(-q * q * 1.6f);
	const float halo = std::exp(-ay * 7.0f) * 0.15f * (1.0f - ax);
	const float lenF = 1.0f - Sstep(0.35f, 1.0f, ax);
	const float a = Clamp01((core + halo) * lenF);
	const float lum = 0.6f + 0.4f * std::exp(-ax * ax * 12.0f);
	return { lum, lum, lum, a };
}

struct ShardPoly
{
	float ang[7];
	float rad[7];
	float px[7];
	float py[7];
};

static const ShardPoly& Shard()
{
	static const ShardPoly s = []() {
		ShardPoly p = {};
		for (int i = 0; i < 7; ++i)
		{
			p.ang[i] = -kPi + 2.0f * kPi * (static_cast<float>(i) + 0.7f * (Hash01(i, 3, 91) - 0.5f)) / 7.0f;
			p.rad[i] = 0.30f + 0.42f * Hash01(i, 5, 92);
			p.px[i] = std::cos(p.ang[i]) * p.rad[i];
			p.py[i] = std::sin(p.ang[i]) * p.rad[i];
		}
		return p;
	}();
	return s;
}

static Px CellShard(float x, float y)
{
	const ShardPoly& s = Shard();
	const float rc = std::cos(0.5f);
	const float rs = std::sin(0.5f);
	const float u = x * rc + y * rs;
	const float v = (-x * rs + y * rc) * 0.8f;
	const float r = std::sqrt(u * u + v * v);
	float a = std::atan2(v, u);
	if (a < s.ang[0])
		a += 2.0f * kPi;
	int sector = 6;
	for (int i = 0; i < 6; ++i)
		if (a < s.ang[i + 1])
		{
			sector = i;
			break;
		}
	const int j = (sector + 1) % 7;
	const float ex = s.px[j] - s.px[sector];
	const float ey = s.py[j] - s.py[sector];
	const float dx = std::cos(a);
	const float dy = std::sin(a);
	const float den = dx * ey - dy * ex;
	float t = s.rad[sector];
	if (std::fabs(den) > 1.0e-5f)
		t = (s.px[sector] * ey - s.py[sector] * ex) / den;
	const float sd = r - t;
	const float alpha = 1.0f - Sstep(-0.006f, 0.006f, sd);
	if (alpha <= 0.0f)
		return {};

	float mx = (s.px[sector] + s.px[j]) * 0.5f;
	float my = (s.py[sector] + s.py[j]) * 0.5f;
	const float ml = std::max(std::sqrt(mx * mx + my * my), 1.0e-4f);
	mx /= ml; my /= ml;
	const float ix = mx * rc - my * rs;
	const float iy = mx * rs + my * rc;
	const float depth = Clamp01(r / std::max(t, 1.0e-4f));
	float nx = ix * 0.75f * depth;
	float ny = iy * 0.75f * depth;
	float nz = 0.65f;
	const float nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
	nx *= nl; ny *= nl; nz *= nl;
	const float lx = -0.45f, ly = 0.55f, lz = 0.70f;
	const float ll = 1.0f / std::sqrt(lx * lx + ly * ly + lz * lz);
	const float diff = std::max(0.0f, (nx * lx + ny * ly + nz * lz) * ll);
	float lum = 0.38f + 0.75f * diff + 0.24f * (Hash01(sector, 7, 93) - 0.5f);
	const float ridge = std::fabs(Fbm(x * 3.5f, y * 3.5f, 3, 94) - 0.5f);
	lum *= 1.0f - 0.45f * (1.0f - Sstep(0.0f, 0.02f, ridge));
	const float bevel = 1.0f - Sstep(0.0f, 0.07f, -sd);
	lum += 0.18f * bevel * std::max(0.0f, ix * -0.6f + iy * 0.8f);
	lum = Clamp01(lum);
	return { Clamp01(lum * 0.97f), Clamp01(lum * 0.93f), Clamp01(lum * 0.84f), alpha };
}

static Px CellWisp(float x, float y)
{
	const float cx = 0.18f;
	const float cy = 0.30f;
	const float wob = (Fbm(x * 2.0f + 4.1f, y * 2.0f + 7.7f, 3, 71) - 0.5f) * 0.22f;
	float a = 0.0f;
	if (y < cy)
	{
		const float t = Clamp01((y + 1.0f) / (cy + 1.0f));
		const float xc = cx + 0.30f * std::sin((y - cy) * 3.4f) + wob * t;
		const float w = 0.015f + 0.055f * t;
		const float d = (x - xc) / w;
		a = std::exp(-d * d * 1.8f) * Sstep(-1.0f, -0.75f, y);
	}
	const float dx = x - cx;
	const float dy = y - cy;
	const float r = std::sqrt(dx * dx + dy * dy);
	const float ang = std::atan2(dy, dx);
	for (int k = 0; k < 2; ++k)
	{
		const float th = ang + kPi + static_cast<float>(k) * 2.0f * kPi;
		const float f = th / (4.0f * kPi);
		const float rs = 0.035f + 0.036f * th;
		const float w = 0.04f * (1.0f - f * 0.8f) + 0.008f;
		const float d = (r - rs) / w;
		const float v = std::exp(-d * d * 1.8f) * std::pow(Clamp01(1.0f - f), 0.7f);
		a = std::max(a, v);
	}
	const float n = Fbm(x * 5.0f, y * 5.0f, 4, 72);
	a = Clamp01(a * (0.55f + 0.9f * n));
	const float lum = 0.75f + 0.25f * n;
	return { lum, lum, lum, a };
}

static Px CellBloodDrop(float x, float y)
{
	const float u = x / 0.62f;
	const float v = y / 0.56f;
	const float e = std::sqrt(u * u + v * v);
	const float a = 1.0f - Sstep(0.94f, 1.0f, e);
	if (a <= 0.0f)
		return {};

	const float nz = std::sqrt(Clamp01(1.0f - e * e)) + 0.05f;
	const float nl = 1.0f / std::sqrt(u * u + v * v + nz * nz);
	const float nx = u * nl;
	const float ny = v * nl;
	const float nzn = nz * nl;
	const float lx = -0.45f, ly = 0.55f, lz = 0.70f;
	const float ll = 1.0f / std::sqrt(lx * lx + ly * ly + lz * lz);
	const float diff = std::max(0.0f, (nx * lx + ny * ly + nzn * lz) * ll);
	const float hxv = lx * ll, hyv = ly * ll, hzv = lz * ll + 1.0f;
	const float hl = 1.0f / std::sqrt(hxv * hxv + hyv * hyv + hzv * hzv);
	const float ndh = std::max(0.0f, (nx * hxv + ny * hyv + nzn * hzv) * hl);
	const float spec = std::pow(ndh, 90.0f) * 1.1f + std::pow(ndh, 14.0f) * 0.12f;
	const float fres = std::pow(Clamp01(1.0f - nzn), 3.0f) * 0.18f;
	const float glowX = x - 0.20f, glowY = y + 0.22f;
	const float sss = std::exp(-(glowX * glowX + glowY * glowY) * 7.0f) * 0.32f;

	const float shade = 0.30f + 0.55f * diff;
	const float cr = 0.50f * shade + sss + spec + fres;
	const float cg = 0.025f * shade + sss * 0.06f + spec * 0.92f + fres * 0.6f;
	const float cb = 0.035f * shade + sss * 0.05f + spec * 0.88f + fres * 0.6f;
	return { Clamp01(cr), Clamp01(cg), Clamp01(cb), a };
}

struct SplatShape
{
	static constexpr int kSpikes = 16;
	static constexpr int kDots = 26;
	float spikeAng[kSpikes];
	float spikeLen[kSpikes];
	float spikeW[kSpikes];
	float spikeBulb[kSpikes];
	float dotX[kDots];
	float dotY[kDots];
	float dotR[kDots];
	float dotStretch[kDots];
	float dotAng[kDots];
};

static const SplatShape& Splat()
{
	static const SplatShape s = []() {
		SplatShape p = {};
		for (int i = 0; i < SplatShape::kSpikes; ++i)
		{
			p.spikeAng[i] = 2.0f * kPi * (static_cast<float>(i) + 0.8f * (Hash01(i, 1, 201) - 0.5f))
				/ static_cast<float>(SplatShape::kSpikes);
			p.spikeLen[i] = 0.12f + 0.42f * Hash01(i, 2, 202) * Hash01(i, 3, 203);
			p.spikeW[i] = 0.035f + 0.045f * Hash01(i, 4, 204);
			p.spikeBulb[i] = Hash01(i, 5, 205) > 0.45f ? 0.022f + 0.03f * Hash01(i, 6, 206) : 0.0f;
		}
		for (int i = 0; i < SplatShape::kDots; ++i)
		{
			const float ang = 2.0f * kPi * Hash01(i, 7, 207);
			const float rad = 0.50f + 0.40f * Hash01(i, 8, 208);
			p.dotX[i] = std::cos(ang) * rad;
			p.dotY[i] = std::sin(ang) * rad;
			p.dotR[i] = 0.010f + 0.034f * Hash01(i, 9, 209) * Hash01(i, 10, 210);
			p.dotStretch[i] = 1.0f + 1.6f * Hash01(i, 11, 211);
			p.dotAng[i] = ang;
		}
		return p;
	}();
	return s;
}

static float WrapAngle(float a)
{
	while (a > kPi)
		a -= 2.0f * kPi;
	while (a < -kPi)
		a += 2.0f * kPi;
	return a;
}

static Px BloodTone(float field, float thick, float x, float y, uint32_t seed)
{
	const float a = Sstep(-0.006f, 0.006f, field);
	if (a <= 0.0f)
		return {};
	const float mott = Fbm(x * 9.0f, y * 9.0f, 4, seed);
	const float clot = Fbm(x * 26.0f, y * 26.0f, 2, seed + 7u);
	const float rim = 1.0f - Sstep(0.0f, 0.028f, field);
	const float inner = Sstep(0.0f, 0.18f, thick);
	float cr = Lerp(0.46f, 0.30f, inner) * (0.82f + 0.36f * mott);
	float cg = 0.022f + 0.018f * mott;
	float cb = 0.026f + 0.012f * mott;
	if (clot > 0.72f)
	{
		cr *= 0.62f; cg *= 0.7f; cb *= 0.7f;
	}
	cr = Lerp(cr, 0.17f, rim * 0.8f);
	cg = Lerp(cg, 0.035f, rim * 0.8f);
	cb = Lerp(cb, 0.025f, rim * 0.8f);
	const float gloss = std::pow(Clamp01(1.0f - std::fabs(thick - 0.06f) / 0.04f), 2.0f) * 0.10f * (1.0f - rim);
	const float alpha = a * (0.86f + 0.14f * inner);
	return { Clamp01(cr + gloss), Clamp01(cg + gloss * 0.7f), Clamp01(cb + gloss * 0.7f), alpha };
}

static Px CellBloodSplat(float x, float y)
{
	const SplatShape& s = Splat();
	const float r = std::sqrt(x * x + y * y);
	const float ang = std::atan2(y, x);
	const float base = 0.30f + 0.09f * (Fbm(std::cos(ang) * 1.6f + 5.0f, std::sin(ang) * 1.6f + 5.0f, 3, 221) - 0.5f)
		+ 0.025f * (Fbm(std::cos(ang) * 6.0f + 2.0f, std::sin(ang) * 6.0f + 2.0f, 2, 222) - 0.5f);
	float field = base - r;
	float thick = field;

	for (int i = 0; i < SplatShape::kSpikes; ++i)
	{
		const float d = WrapAngle(ang - s.spikeAng[i]);
		if (std::fabs(d) > 1.2f)
			continue;
		const float along = r * std::cos(d);
		const float across = std::fabs(r * std::sin(d));
		const float tip = base + s.spikeLen[i];
		const float t = Clamp01((along - base * 0.6f) / std::max(tip - base * 0.6f, 1.0e-3f));
		const float w = s.spikeW[i] * (1.0f - t) + 0.004f;
		const float sd = std::min(w - across, tip - along);
		field = std::max(field, sd);
		if (s.spikeBulb[i] > 0.0f)
		{
			const float bx = std::cos(s.spikeAng[i]) * (tip + s.spikeBulb[i] * 0.6f);
			const float by = std::sin(s.spikeAng[i]) * (tip + s.spikeBulb[i] * 0.6f);
			const float db = std::sqrt((x - bx) * (x - bx) + (y - by) * (y - by));
			field = std::max(field, s.spikeBulb[i] - db);
		}
	}

	for (int i = 0; i < SplatShape::kDots; ++i)
	{
		const float dx = x - s.dotX[i];
		const float dy = y - s.dotY[i];
		const float ca = std::cos(s.dotAng[i]);
		const float sa = std::sin(s.dotAng[i]);
		const float lu = (dx * ca + dy * sa) / s.dotStretch[i];
		const float lv = -dx * sa + dy * ca;
		field = std::max(field, s.dotR[i] - std::sqrt(lu * lu + lv * lv));
	}

	field += (Fbm(x * 30.0f, y * 30.0f, 2, 223) - 0.5f) * 0.006f;
	return BloodTone(field, std::max(thick, 0.0f) + std::max(field, 0.0f) * 0.4f, x, y, 224);
}

static Px CellBloodSmear(float x, float y)
{
	const float x0 = -0.66f;
	const float x1 = 0.92f;
	const float t = Clamp01((x - x0) / (x1 - x0));
	const float yc = 0.05f * std::sin(x * 2.6f + 0.7f) + (Fbm(x * 1.5f + 3.0f, 2.0f, 3, 231) - 0.5f) * 0.10f;
	const float w = 0.19f * std::pow(1.0f - t, 0.75f) + 0.012f;
	const float across = std::fabs(y - yc);

	float field = -1.0f;
	if (x >= x0 && x <= x1)
	{
		const float lane = (y - yc) / w;
		const float fingers = 0.5f + 0.5f * std::cos(lane * kPi * 2.2f + (Fbm(x * 3.0f, 1.0f, 2, 232) - 0.5f) * 4.0f);
		const float cut = Sstep(0.25f, 0.85f, t) * 0.75f;
		const float wl = w * (1.0f - cut * (1.0f - fingers));
		field = std::min(wl - across, std::min(x - x0, x1 - x) * 0.5f);
		field += (Fbm(x * 14.0f, y * 14.0f, 3, 233) - 0.5f) * 0.03f * (0.4f + t);
	}

	const float hx = x - (x0 + 0.08f);
	const float hy = y - yc;
	const float hr = std::max(std::sqrt(hx * hx + hy * hy), 1.0e-4f);
	const float head = 0.21f + 0.04f * (Fbm(hx / hr * 1.3f + 4.0f, hy / hr * 1.3f + 4.0f, 2, 234) - 0.5f)
		- std::sqrt(hx * hx * 1.15f + hy * hy);
	field = std::max(field, head);

	for (int i = 0; i < 10; ++i)
	{
		const float dxp = 0.35f + 0.6f * Hash01(i, 1, 235);
		const float dyp = (Hash01(i, 2, 236) - 0.5f) * 0.38f * dxp;
		const float dr = 0.008f + 0.022f * Hash01(i, 3, 237) * (1.0f - dxp * 0.5f);
		const float lu = (x - dxp) / 1.8f;
		const float lv = y - dyp;
		field = std::max(field, dr - std::sqrt(lu * lu + lv * lv));
	}

	const float thick = std::max(field, 0.0f) * (1.4f - t * 0.9f);
	Px p = BloodTone(field, thick, x, y, 238);
	p.a *= 1.0f - 0.35f * t;
	return p;
}

static Px CellBloodMist(float x, float y)
{
	const float r2 = x * x + y * y;
	if (r2 >= 1.0f)
		return {};
	const float n = Fbm(x * 3.0f + 1.3f, y * 3.0f + 8.1f, 4, 241);
	const float haze = std::exp(-r2 * 3.2f) * (0.18f + 0.30f * n) * (1.0f - Sstep(0.6f, 1.0f, std::sqrt(r2)));

	const float grid = 22.0f;
	const float gx = (x + 1.0f) * grid;
	const float gy = (y + 1.0f) * grid;
	const int32_t ix = static_cast<int32_t>(std::floor(gx));
	const int32_t iy = static_cast<int32_t>(std::floor(gy));
	const float cx = (static_cast<float>(ix) + 0.3f + 0.4f * Hash01(ix, iy, 242)) / grid - 1.0f;
	const float cy = (static_cast<float>(iy) + 0.3f + 0.4f * Hash01(ix, iy, 243)) / grid - 1.0f;
	const float cr2 = cx * cx + cy * cy;
	float dot = 0.0f;
	if (Hash01(ix, iy, 244) < std::exp(-cr2 * 2.6f) * 0.75f)
	{
		const float rad = (0.003f + 0.008f * Hash01(ix, iy, 245)) * (1.2f - 0.5f * std::sqrt(cr2));
		const float dd = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
		dot = 1.0f - Sstep(rad * 0.6f, rad, dd);
	}

	const float a = Clamp01(std::max(haze, dot * 0.95f));
	const float k = dot > haze ? 1.0f : 0.0f;
	return { Lerp(0.62f, 0.46f, k), Lerp(0.07f, 0.025f, k), Lerp(0.08f, 0.03f, k), a };
}

static float SegDist(float x, float y, float ax, float ay, float bx, float by)
{
	const float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
	const float h = Clamp01((px * dx + py * dy) / std::max(dx * dx + dy * dy, 1e-6f));
	const float qx = px - dx * h, qy = py - dy * h;
	return std::sqrt(qx * qx + qy * qy);
}

static float EllipseDist(float x, float y, float cx, float cy, float rx, float ry, float ang)
{
	const float c = std::cos(ang), s = std::sin(ang);
	const float lx = (x - cx) * c + (y - cy) * s;
	const float ly = -(x - cx) * s + (y - cy) * c;
	const float k = std::sqrt((lx / rx) * (lx / rx) + (ly / ry) * (ly / ry));
	return (k - 1.0f) * std::min(rx, ry);
}

static float PathDist(float x, float y, const float* pts, int n, int samples)
{
	float best = 1e9f;
	float prevX = pts[0], prevY = pts[1];
	for (int i = 0; i + 1 < n; ++i)
	{
		const float* p0 = &pts[std::max(i - 1, 0) * 2];
		const float* p1 = &pts[i * 2];
		const float* p2 = &pts[(i + 1) * 2];
		const float* p3 = &pts[std::min(i + 2, n - 1) * 2];
		for (int s = 1; s <= samples; ++s)
		{
			const float t = static_cast<float>(s) / static_cast<float>(samples);
			const float t2 = t * t, t3 = t2 * t;
			const float cx = 0.5f * ((2.0f * p1[0]) + (-p0[0] + p2[0]) * t + (2.0f * p0[0] - 5.0f * p1[0] + 4.0f * p2[0] - p3[0]) * t2
				+ (-p0[0] + 3.0f * p1[0] - 3.0f * p2[0] + p3[0]) * t3);
			const float cy = 0.5f * ((2.0f * p1[1]) + (-p0[1] + p2[1]) * t + (2.0f * p0[1] - 5.0f * p1[1] + 4.0f * p2[1] - p3[1]) * t2
				+ (-p0[1] + 3.0f * p1[1] - 3.0f * p2[1] + p3[1]) * t3);
			best = std::min(best, SegDist(x, y, prevX, prevY, cx, cy));
			prevX = cx;
			prevY = cy;
		}
	}
	return best;
}

static Px GlyphPx(float d, float aa)
{
	const float core = 1.0f - Sstep(-aa, aa, d);
	const float halo = std::exp(-std::max(d, 0.0f) * 14.0f) * 0.45f;
	const float a = Clamp01(std::max(core, halo));
	const float lum = Lerp(0.75f, 1.0f, core);
	return { lum, lum, lum, a };
}

static Px CellNote(float x, float y)
{
	float d = EllipseDist(x, y, -0.22f, -0.50f, 0.27f, 0.18f, 0.42f);
	d = std::min(d, SegDist(x, y, 0.02f, -0.45f, 0.02f, 0.70f) - 0.045f);
	const float flag[] = { 0.02f, 0.70f, 0.20f, 0.52f, 0.36f, 0.30f, 0.30f, 0.05f };
	d = std::min(d, PathDist(x, y, flag, 4, 8) - 0.05f);
	return GlyphPx(d, 0.02f);
}

static Px CellNotePair(float x, float y)
{
	float d = EllipseDist(x, y, -0.52f, -0.52f, 0.22f, 0.15f, 0.42f);
	d = std::min(d, EllipseDist(x, y, 0.28f, -0.38f, 0.22f, 0.15f, 0.42f));
	d = std::min(d, SegDist(x, y, -0.32f, -0.48f, -0.32f, 0.55f) - 0.04f);
	d = std::min(d, SegDist(x, y, 0.48f, -0.34f, 0.48f, 0.69f) - 0.04f);
	d = std::min(d, SegDist(x, y, -0.32f, 0.55f, 0.48f, 0.69f) - 0.075f);
	d = std::min(d, SegDist(x, y, -0.32f, 0.33f, 0.48f, 0.47f) - 0.06f);
	return GlyphPx(d, 0.02f);
}

static Px CellClef(float x, float y)
{
	const float path[] = {
		-0.10f, -0.78f, 0.04f, -0.88f, 0.14f, -0.74f, 0.08f, -0.40f, 0.04f, 0.10f, 0.03f, 0.55f, 0.12f, 0.84f,
		0.24f, 0.70f, 0.18f, 0.44f, -0.10f, 0.20f, -0.32f, -0.06f, -0.33f, -0.32f, -0.14f, -0.50f, 0.13f, -0.47f,
		0.30f, -0.30f, 0.27f, -0.10f, 0.07f, 0.00f, -0.10f, -0.12f, -0.07f, -0.28f, 0.06f, -0.29f,
	};
	float d = PathDist(x, y, path, 20, 10) - 0.045f;
	const float dx = x + 0.12f, dy = y + 0.80f;
	d = std::min(d, std::sqrt(dx * dx + dy * dy) - 0.085f);
	return GlyphPx(d, 0.02f);
}

static Px CellSoundRing(float x, float y)
{
	const float r = std::sqrt(x * x + y * y);
	const float outer = std::exp(-((r - 0.80f) / 0.045f) * ((r - 0.80f) / 0.045f));
	const float inner = 0.45f * std::exp(-((r - 0.56f) / 0.035f) * ((r - 0.56f) / 0.035f));
	const float haze = 0.15f * std::exp(-((r - 0.70f) / 0.18f) * ((r - 0.70f) / 0.18f));
	const float a = Clamp01(outer + inner + haze);
	return { 1.0f, 1.0f, 1.0f, a };
}

static uint8_t ToU8(float v)
{
	return static_cast<uint8_t>(Clamp01(v) * 255.0f + 0.5f);
}

using CellFn = Px (*)(float, float);

static void FillCell(std::vector<uint8_t>& img, int cellX, int cellY, CellFn fn)
{
	const float half = static_cast<float>(kCell) * 0.5f;
	for (int py = 0; py < kCell; ++py)
	{
		for (int px = 0; px < kCell; ++px)
		{
			const float x = (static_cast<float>(px) + 0.5f) / half - 1.0f;
			const float y = 1.0f - (static_cast<float>(py) + 0.5f) / half;
			const Px v = fn(x, y);
			const float box = std::max(std::fabs(x), std::fabs(y));
			const float a = Clamp01(v.a) * (1.0f - Sstep(0.90f, 0.99f, box));
			uint8_t* d = &img[(static_cast<size_t>(cellY * kCell + py) * kAtlas + static_cast<size_t>(cellX * kCell + px)) * 4];
			d[0] = ToU8(Clamp01(v.r) * a);
			d[1] = ToU8(Clamp01(v.g) * a);
			d[2] = ToU8(Clamp01(v.b) * a);
			d[3] = ToU8(a);
		}
	}
}

static float Hash1(float a, float b, float c, float d)
{
	const float s = std::sin(a * 12.9898f + b * 78.233f + c * 37.719f + d * 4.581f) * 43758.5453f;
	return s - std::floor(s);
}

ParticleFX::~ParticleFX() { ReleaseAll(); }

void ParticleFX::ReleaseAll()
{
	ReleaseDeviceObjects();
	m_failedDevice = nullptr;
	{
		std::lock_guard<std::mutex> lock(m_pendingMutex);
		m_pending.clear();
	}
	m_live.clear();
	m_lastSim = -1.0f;
}

void ParticleFX::ReleaseDeviceObjects()
{
	SafeRelease(m_vs); SafeRelease(m_ps); SafeRelease(m_cb);
	SafeRelease(m_bufferSrv); SafeRelease(m_buffer);
	SafeRelease(m_atlas); SafeRelease(m_atlasTex); SafeRelease(m_sampler);
	SafeRelease(m_blendAlpha); SafeRelease(m_blendAdd);
	SafeRelease(m_dssTest); SafeRelease(m_dssNone); SafeRelease(m_raster);
	SafeRelease(m_ctx);
	m_device = nullptr;
	m_ready = false;
}

void ParticleFX::Fail(const char* tag, const std::string& msg)
{
	m_error = msg;
	if (!m_reported)
	{
		m_reported = true;
		WriteChatf("\ag[MQEQGFX]\ax %s: %s", tag, m_error.c_str());
	}
}

bool ParticleFX::CreateShaders()
{
	std::string vsCode, psCode, error;
	if (!Compile(kShader, "VSMain", "vs_5_0", vsCode, error) || !Compile(kShader, "PSMain", "ps_5_0", psCode, error))
	{
		Fail("particle shader", error);
		return false;
	}
	if (FAILED(m_device->CreateVertexShader(vsCode.data(), vsCode.size(), nullptr, &m_vs))
		|| FAILED(m_device->CreatePixelShader(psCode.data(), psCode.size(), nullptr, &m_ps)))
	{
		SafeRelease(m_vs);
		SafeRelease(m_ps);
		Fail("particle shader", "shader object creation failed");
		return false;
	}
	return true;
}

bool ParticleFX::CreateBuffers()
{
	D3D11_BUFFER_DESC cbd = {};
	cbd.ByteWidth = sizeof(CB);
	cbd.Usage = D3D11_USAGE_DYNAMIC;
	cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&cbd, nullptr, &m_cb)))
	{
		Fail("particle init", "constant buffer creation failed");
		return false;
	}

	D3D11_BUFFER_DESC pbd = {};
	pbd.ByteWidth = static_cast<UINT>(sizeof(GpuParticle) * kMaxParticles);
	pbd.Usage = D3D11_USAGE_DYNAMIC;
	pbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	pbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	pbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	pbd.StructureByteStride = sizeof(GpuParticle);
	if (FAILED(m_device->CreateBuffer(&pbd, nullptr, &m_buffer)))
	{
		Fail("particle init", "particle buffer creation failed");
		return false;
	}

	D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
	srv.Format = DXGI_FORMAT_UNKNOWN;
	srv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	srv.Buffer.FirstElement = 0;
	srv.Buffer.NumElements = static_cast<UINT>(kMaxParticles);
	if (FAILED(m_device->CreateShaderResourceView(m_buffer, &srv, &m_bufferSrv)))
	{
		Fail("particle init", "particle SRV creation failed");
		return false;
	}
	return true;
}

bool ParticleFX::CreateStates()
{
	D3D11_BLEND_DESC bd = {};
	bd.RenderTarget[0].BlendEnable = TRUE;
	bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	if (FAILED(m_device->CreateBlendState(&bd, &m_blendAlpha)))
	{
		Fail("particle init", "blend state creation failed");
		return false;
	}
	bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	if (FAILED(m_device->CreateBlendState(&bd, &m_blendAdd)))
	{
		Fail("particle init", "additive blend state creation failed");
		return false;
	}

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthEnable = TRUE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dssTest)))
	{
		Fail("particle init", "depth state creation failed");
		return false;
	}
	dd.DepthEnable = FALSE;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dssNone)))
	{
		Fail("particle init", "no-depth state creation failed");
		return false;
	}

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(m_device->CreateRasterizerState(&rd, &m_raster)))
	{
		Fail("particle init", "rasterizer state creation failed");
		return false;
	}
	return true;
}

bool ParticleFX::CreateAtlas()
{
	static const CellFn kFns[Particle_Count] = {
		CellDust, CellDirt, CellPebble, CellSmoke, CellEmber, CellSpark, CellShard, CellWisp,
		CellBloodDrop, CellBloodSplat, CellBloodSmear, CellBloodMist,
		CellNote, CellNotePair, CellClef, CellSoundRing
	};
	static_assert(Particle_Count == 16, "HLSL clamps kind to 15u");
	static_assert(Particle_Count <= (kAtlas / kCell) * (kAtlas / kCell), "atlas has 4x4 cells");

	std::vector<std::vector<uint8_t>> levels(kMips);
	levels[0].assign(static_cast<size_t>(kAtlas) * kAtlas * 4, 0);
	for (int k = 0; k < static_cast<int>(Particle_Count); ++k)
		FillCell(levels[0], k & 3, k >> 2, kFns[k]);

	for (int l = 1; l < kMips; ++l)
	{
		const int w = kAtlas >> l;
		const int sw = w * 2;
		levels[l].assign(static_cast<size_t>(w) * w * 4, 0);
		const std::vector<uint8_t>& src = levels[l - 1];
		std::vector<uint8_t>& dst = levels[l];
		for (int y = 0; y < w; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				const size_t s00 = (static_cast<size_t>(y * 2) * sw + static_cast<size_t>(x * 2)) * 4;
				const size_t s10 = s00 + 4;
				const size_t s01 = s00 + static_cast<size_t>(sw) * 4;
				const size_t s11 = s01 + 4;
				for (int c = 0; c < 4; ++c)
					dst[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>(
						(static_cast<uint32_t>(src[s00 + c]) + src[s10 + c] + src[s01 + c] + src[s11 + c] + 2u) >> 2);
			}
		}
	}

	D3D11_SUBRESOURCE_DATA init[kMips] = {};
	for (int l = 0; l < kMips; ++l)
	{
		init[l].pSysMem = levels[l].data();
		init[l].SysMemPitch = static_cast<UINT>((kAtlas >> l) * 4);
	}

	D3D11_TEXTURE2D_DESC td = {};
	td.Width = kAtlas;
	td.Height = kAtlas;
	td.MipLevels = kMips;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(m_device->CreateTexture2D(&td, init, &m_atlasTex)))
	{
		Fail("particle init", "atlas texture creation failed");
		return false;
	}

	D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
	srv.Format = td.Format;
	srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	srv.Texture2D.MostDetailedMip = 0;
	srv.Texture2D.MipLevels = kMips;
	if (FAILED(m_device->CreateShaderResourceView(m_atlasTex, &srv, &m_atlas)))
	{
		Fail("particle init", "atlas SRV creation failed");
		return false;
	}

	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_ANISOTROPIC;
	sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.MaxAnisotropy = 4;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MinLOD = 0.0f;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(m_device->CreateSamplerState(&sd, &m_sampler)))
	{
		Fail("particle init", "sampler creation failed");
		return false;
	}
	return true;
}

bool ParticleFX::EnsureInit(ID3D11Device* device)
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
		Fail("particle init", "device feature level below 11_0");
		m_failedDevice = device;
		ReleaseDeviceObjects();
		return false;
	}

	if (!CreateShaders() || !CreateBuffers() || !CreateStates() || !CreateAtlas())
	{
		m_failedDevice = device;
		ReleaseDeviceObjects();
		return false;
	}

	m_error.clear();
	m_ready = true;
	return true;
}

void ParticleFX::Spawn(const Particle& p)
{
	if (!eqgfx::perf::Get().particles)
		return;
	std::lock_guard<std::mutex> lock(m_pendingMutex);
	m_pending.push_back(p);
}

void ParticleFX::Spawn(const std::vector<Particle>& ps)
{
	if (!eqgfx::perf::Get().particles)
		return;
	std::lock_guard<std::mutex> lock(m_pendingMutex);
	m_pending.insert(m_pending.end(), ps.begin(), ps.end());
}

void ParticleFX::Clear()
{
	{
		std::lock_guard<std::mutex> lock(m_pendingMutex);
		m_pending.clear();
	}
	m_clearRequested.store(true);
}

void ParticleFX::CullPersistent(const float center[3], float radius)
{
	std::lock_guard<std::mutex> lock(m_pendingMutex);
	m_cullPending = true;
	m_cullCenter[0] = center[0];
	m_cullCenter[1] = center[1];
	m_cullCenter[2] = center[2];
	m_cullRadius = radius;
}

void ParticleFX::Simulate(float now)
{
	const float dt = m_lastSim < 0.0f ? 0.0f : std::clamp(now - m_lastSim, 0.0f, 0.1f);
	m_lastSim = now;

	const bool cull = m_cullApply;
	const float cullR2 = m_cullApplyRadius > 0.0f ? m_cullApplyRadius * m_cullApplyRadius : -1.0f;
	m_cullApply = false;

	size_t w = 0;
	for (size_t r = 0; r < m_live.size(); ++r)
	{
		Particle p = m_live[r];
		if (p.flags & ParticleFlag_Persistent)
		{
			if (cull)
			{
				const float dx = p.pos[0] - m_cullApplyCenter[0];
				const float dy = p.pos[1] - m_cullApplyCenter[1];
				const float dz = p.pos[2] - m_cullApplyCenter[2];
				if (cullR2 < 0.0f || dx * dx + dy * dy + dz * dz > cullR2)
					continue;
			}
		}
		else if (now > p.birth + p.life)
			continue;
		if (now >= p.birth && dt > 0.0f)
		{
			p.vel[2] -= p.gravity * dt;
			const float k = std::clamp(1.0f - p.drag * dt, 0.0f, 1.0f);
			p.vel[0] *= k; p.vel[1] *= k; p.vel[2] *= k;
			p.pos[0] += p.vel[0] * dt;
			p.pos[1] += p.vel[1] * dt;
			p.pos[2] += p.vel[2] * dt;
			p.rot += p.rotVel * dt;
			if (p.pos[2] < p.groundZ)
			{
				p.pos[2] = p.groundZ;
				if (p.flags & ParticleFlag_Bounce)
				{
					p.vel[2] = std::fabs(p.vel[2]) * p.bounce;
					p.vel[0] *= 0.6f;
					p.vel[1] *= 0.6f;
					const float sp = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
					if (sp < 0.6f)
					{
						p.vel[0] = p.vel[1] = p.vel[2] = 0.0f;
						p.rotVel = 0.0f;
						p.gravity = 0.0f;
						p.drag = 0.0f;
					}
				}
				else if (p.vel[2] < 0.0f)
					p.vel[2] = 0.0f;
			}
		}
		m_live[w++] = p;
	}
	m_live.resize(w);
}

void ParticleFX::Render(const float viewProj[16], const float camPos[3], const float camRight[3], const float camUp[3],
	float now, float viewportW, float viewportH)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::Particles);
	if (m_clearRequested.exchange(false))
		m_live.clear();
	{
		std::lock_guard<std::mutex> lock(m_pendingMutex);
		if (!m_pending.empty())
		{
			m_live.insert(m_live.end(), m_pending.begin(), m_pending.end());
			m_pending.clear();
		}
		if (m_cullPending)
		{
			m_cullPending = false;
			m_cullApply = true;
			m_cullApplyCenter[0] = m_cullCenter[0];
			m_cullApplyCenter[1] = m_cullCenter[1];
			m_cullApplyCenter[2] = m_cullCenter[2];
			m_cullApplyRadius = m_cullRadius;
		}
	}

	size_t persistent = 0;
	for (const Particle& p : m_live)
		if (p.flags & ParticleFlag_Persistent)
			++persistent;
	size_t dropPersistent = persistent > kMaxPersistentParticles ? persistent - kMaxPersistentParticles : 0;
	const size_t total = m_live.size() - dropPersistent;
	const size_t cap = std::min(kMaxParticles, static_cast<size_t>(std::max(0, eqgfx::perf::Get().maxParticles)));
	size_t dropTransient = total > cap ? total - cap : 0;
	if (dropPersistent || dropTransient)
	{
		size_t w = 0;
		for (size_t r = 0; r < m_live.size(); ++r)
		{
			const bool isPersistent = (m_live[r].flags & ParticleFlag_Persistent) != 0;
			if (isPersistent && dropPersistent)
			{
				--dropPersistent;
				continue;
			}
			if (!isPersistent && dropTransient)
			{
				--dropTransient;
				continue;
			}
			if (w != r)
				m_live[w] = m_live[r];
			++w;
		}
		m_live.resize(w);
	}

	Simulate(now);

	if (!m_ready || !m_ctx || m_live.empty())
		return;

	m_order.clear();
	for (size_t i = 0; i < m_live.size(); ++i)
	{
		const Particle& p = m_live[i];
		if (now < p.birth)
			continue;
		const float dx = p.pos[0] - camPos[0];
		const float dy = p.pos[1] - camPos[1];
		const float dz = p.pos[2] - camPos[2];
		const float d2 = dx * dx + dy * dy + dz * dz;
		uint32_t bits = 0;
		std::memcpy(&bits, &d2, sizeof(bits));
		const uint64_t bucket = ((p.flags & ParticleFlag_Additive) ? 2u : 0u) | ((p.flags & ParticleFlag_NoDepth) ? 1u : 0u);
		const uint64_t late = (p.flags & ParticleFlag_Flat) ? 0u : 1u;
		m_order.push_back((bucket << 49) | (late << 48) | (static_cast<uint64_t>(0xFFFFFFFFu - bits) << 16)
			| static_cast<uint64_t>(i));
	}
	if (m_order.empty())
		return;
	std::sort(m_order.begin(), m_order.end());

	D3D11_MAPPED_SUBRESOURCE map = {};
	if (FAILED(m_ctx->Map(m_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
		return;
	GpuParticle* dst = static_cast<GpuParticle*>(map.pData);
	UINT bucketCount[4] = {};
	for (size_t k = 0; k < m_order.size(); ++k)
	{
		const uint64_t key = m_order[k];
		const Particle& p = m_live[static_cast<size_t>(key & 0xFFFFu)];
		++bucketCount[(key >> 49) & 3u];

		const float t = p.life > 0.0f ? Clamp01((now - p.birth) / p.life) : 1.0f;
		const float e = 1.0f - (1.0f - t) * (1.0f - t);
		GpuParticle& g = dst[k];
		g.pos[0] = p.pos[0]; g.pos[1] = p.pos[1]; g.pos[2] = p.pos[2];
		g.size = p.size + (p.sizeEnd - p.size) * e;
		g.vel[0] = p.vel[0]; g.vel[1] = p.vel[1]; g.vel[2] = p.vel[2];
		g.rot = p.rot;
		for (int c = 0; c < 4; ++c)
			g.col[c] = p.rgba[c] + (p.rgbaEnd[c] - p.rgba[c]) * t;
		g.kind = std::min<uint32_t>(p.kind, Particle_Count - 1);
		g.flags = p.flags;
		g.seed = Hash1(p.birth, p.size, p.life, p.rotVel);
		g.pad = 0.0f;
	}
	m_ctx->Unmap(m_buffer, 0);

	D3D11_VIEWPORT vp = {};
	UINT vpCount = 1;
	m_ctx->RSGetViewports(&vpCount, &vp);
	const bool vpValid = vpCount && vp.Width > 0.0f && vp.Height > 0.0f;

	CB cb = {};
	std::memcpy(cb.viewProj, viewProj, sizeof(cb.viewProj));
	cb.camPos[0] = camPos[0];     cb.camPos[1] = camPos[1];     cb.camPos[2] = camPos[2];
	cb.camRight[0] = camRight[0]; cb.camRight[1] = camRight[1]; cb.camRight[2] = camRight[2];
	cb.camUp[0] = camUp[0];       cb.camUp[1] = camUp[1];       cb.camUp[2] = camUp[2];
	cb.viewportW = vpValid ? vp.Width : viewportW;
	cb.viewportH = vpValid ? vp.Height : viewportH;

	ID3D11RenderTargetView* rtv = nullptr;
	ID3D11DepthStencilView* dsv = nullptr;
	m_ctx->OMGetRenderTargets(1, &rtv, &dsv);
	if (!rtv)
	{
		SafeRelease(dsv);
		return;
	}
	m_ctx->OMSetRenderTargets(1, &rtv, dsv);

	ID3D11BlendState* prevBlend = nullptr;
	float prevBlendFactor[4] = {};
	UINT prevSampleMask = 0xFFFFFFFFu;
	m_ctx->OMGetBlendState(&prevBlend, prevBlendFactor, &prevSampleMask);
	ID3D11DepthStencilState* prevDss = nullptr;
	UINT prevStencilRef = 0;
	m_ctx->OMGetDepthStencilState(&prevDss, &prevStencilRef);
	ID3D11RasterizerState* prevRaster = nullptr;
	m_ctx->RSGetState(&prevRaster);
	ID3D11InputLayout* prevLayout = nullptr;
	m_ctx->IAGetInputLayout(&prevLayout);
	D3D11_PRIMITIVE_TOPOLOGY prevTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	m_ctx->IAGetPrimitiveTopology(&prevTopology);
	ID3D11VertexShader* prevVs = nullptr;
	m_ctx->VSGetShader(&prevVs, nullptr, nullptr);
	ID3D11PixelShader* prevPs = nullptr;
	m_ctx->PSGetShader(&prevPs, nullptr, nullptr);
	ID3D11GeometryShader* prevGs = nullptr;
	m_ctx->GSGetShader(&prevGs, nullptr, nullptr);
	ID3D11Buffer* prevVsCb = nullptr;
	m_ctx->VSGetConstantBuffers(0, 1, &prevVsCb);
	ID3D11ShaderResourceView* prevVsSrv = nullptr;
	m_ctx->VSGetShaderResources(0, 1, &prevVsSrv);
	ID3D11ShaderResourceView* prevPsSrv = nullptr;
	m_ctx->PSGetShaderResources(1, 1, &prevPsSrv);
	ID3D11SamplerState* prevPsSampler = nullptr;
	m_ctx->PSGetSamplers(0, 1, &prevPsSampler);

	const float blendFactor[4] = { 0, 0, 0, 0 };
	m_ctx->IASetInputLayout(nullptr);
	m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_ctx->VSSetShader(m_vs, nullptr, 0);
	m_ctx->PSSetShader(m_ps, nullptr, 0);
	m_ctx->GSSetShader(nullptr, nullptr, 0);
	m_ctx->VSSetConstantBuffers(0, 1, &m_cb);
	m_ctx->VSSetShaderResources(0, 1, &m_bufferSrv);
	m_ctx->PSSetShaderResources(1, 1, &m_atlas);
	m_ctx->PSSetSamplers(0, 1, &m_sampler);
	m_ctx->RSSetState(m_raster);

	UINT start = 0;
	for (int b = 0; b < 4; ++b)
	{
		const UINT n = bucketCount[b];
		if (n == 0)
			continue;
		m_ctx->OMSetBlendState((b & 2) ? m_blendAdd : m_blendAlpha, blendFactor, 0xFFFFFFFFu);
		m_ctx->OMSetDepthStencilState((b & 1) ? m_dssNone : m_dssTest, 0);
		cb.baseParticle = start;
		if (FAILED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
			break;
		std::memcpy(map.pData, &cb, sizeof(cb));
		m_ctx->Unmap(m_cb, 0);
		m_ctx->Draw(n * 6u, 0);
		start += n;
	}

	m_ctx->PSSetSamplers(0, 1, &prevPsSampler);
	m_ctx->PSSetShaderResources(1, 1, &prevPsSrv);
	m_ctx->VSSetShaderResources(0, 1, &prevVsSrv);
	m_ctx->VSSetConstantBuffers(0, 1, &prevVsCb);
	m_ctx->GSSetShader(prevGs, nullptr, 0);
	m_ctx->PSSetShader(prevPs, nullptr, 0);
	m_ctx->VSSetShader(prevVs, nullptr, 0);
	m_ctx->IASetPrimitiveTopology(prevTopology);
	m_ctx->IASetInputLayout(prevLayout);
	m_ctx->RSSetState(prevRaster);
	m_ctx->OMSetDepthStencilState(prevDss, prevStencilRef);
	m_ctx->OMSetBlendState(prevBlend, prevBlendFactor, prevSampleMask);

	SafeRelease(prevPsSampler);
	SafeRelease(prevPsSrv);
	SafeRelease(prevVsSrv);
	SafeRelease(prevVsCb);
	SafeRelease(prevGs);
	SafeRelease(prevPs);
	SafeRelease(prevVs);
	SafeRelease(prevLayout);
	SafeRelease(prevRaster);
	SafeRelease(prevDss);
	SafeRelease(prevBlend);
	SafeRelease(rtv);
	SafeRelease(dsv);
}

} // namespace eqgfx::gpu
