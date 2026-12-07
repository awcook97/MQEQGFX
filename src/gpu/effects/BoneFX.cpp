#include "BoneFX.h"

#include "RealForms.h"
#include "Summons.h"
#include "../Bones.h"
#include "../Glyphs.h"
#include "../Particles.h"
#include "../VolumeFX.h"
#include "../../MQEQGFX.h"
#include "../../PerfStats.h"

#include "eqlib/graphics/CameraInterface.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace eqgfx::gpu {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318531f;

constexpr float  kCullDistance = 600.0f;
constexpr float  kDetrimentalCap = 30.0f;
constexpr float  kMaintainHold = 2.6f;
constexpr float  kFadeTime = 1.0f;
constexpr size_t kMaxEntries = 48;
constexpr size_t kMaxSpawnPerPulse = 450;
constexpr size_t kInstanceBudget = 600;
constexpr int    kVolumeBudget = 8;

struct V3
{
	float x, y, z;
};

V3 operator+(const V3& a, const V3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator-(const V3& a, const V3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator*(const V3& a, float s) { return { a.x * s, a.y * s, a.z * s }; }
float Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(const V3& a, const V3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
float Length(const V3& a) { return std::sqrt(Dot(a, a)); }
V3 Lerp(const V3& a, const V3& b, float t) { return a + (b - a) * t; }

V3 Normalize(const V3& a, const V3& fallback)
{
	const float l = Length(a);
	if (!(l > 1e-6f))
		return fallback;
	return a * (1.0f / l);
}

V3 AnyPerp(const V3& t)
{
	const V3 ref = std::fabs(t.z) < 0.9f ? V3{ 0.0f, 0.0f, 1.0f } : V3{ 1.0f, 0.0f, 0.0f };
	return Normalize(Cross(t, ref), V3{ 1.0f, 0.0f, 0.0f });
}

V3 Flat(const V3& a) { return { a.x, a.y, 0.0f }; }
V3 ToV3(const std::array<float, 3>& a) { return { a[0], a[1], a[2] }; }

constexpr V3 kUp = { 0.0f, 0.0f, 1.0f };

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
float Smooth(float v) { v = Clamp01(v); return v * v * (3.0f - 2.0f * v); }

float SmoothRange(float a, float b, float v)
{
	if (b <= a)
		return v >= b ? 1.0f : 0.0f;
	return Smooth((v - a) / (b - a));
}

uint32_t Hash(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float Hash01(uint32_t x) { return static_cast<float>(Hash(x) & 0xFFFFFFu) / 16777216.0f; }

float Rand(uint32_t seed, uint32_t a, uint32_t b)
{
	return Hash01(seed ^ Hash(a * 0x9E3779B9u ^ Hash(b * 0x85EBCA6Bu + 0x27D4EB2Fu)));
}

uint32_t s_rng = 0x6C8E9CF5u;

float Rnd()
{
	s_rng ^= s_rng << 13;
	s_rng ^= s_rng >> 17;
	s_rng ^= s_rng << 5;
	return static_cast<float>(s_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
}

float Range(float lo, float hi) { return lo + (hi - lo) * Rnd(); }

V3 RandDir()
{
	const float z = Range(-1.0f, 1.0f);
	const float a = Range(0.0f, kTwoPi);
	const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
	return { std::cos(a) * r, std::sin(a) * r, z };
}

float Density()
{
	switch (FxQuality())
	{
	case FxQuality_Low:    return 0.0f;
	case FxQuality_Medium: return 0.5f;
	case FxQuality_Ultra:  return 1.6f;
	default:               return 1.0f;
	}
}

size_t MaxSpawns()
{
	const size_t base = FxQuality() <= FxQuality_Medium ? 4 : 8;
	return SpellFxAllModels() ? base * 2 : base;
}

float Lattice(int x, int y, int px, int py, uint32_t seed)
{
	x = ((x % px) + px) % px;
	y = ((y % py) + py) % py;
	return Hash01(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ Hash(seed));
}

float ValueNoise(float x, float y, int px, int py, uint32_t seed)
{
	const float fx = std::floor(x);
	const float fy = std::floor(y);
	const int ix = static_cast<int>(fx);
	const int iy = static_cast<int>(fy);
	float tx = x - fx;
	float ty = y - fy;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	const float a = Lattice(ix, iy, px, py, seed);
	const float b = Lattice(ix + 1, iy, px, py, seed);
	const float c = Lattice(ix, iy + 1, px, py, seed);
	const float d = Lattice(ix + 1, iy + 1, px, py, seed);
	const float top = a + (b - a) * tx;
	const float bottom = c + (d - c) * tx;
	return top + (bottom - top) * ty;
}

float Fbm(float u, float v, int px, int py, uint32_t seed, int octaves)
{
	float sum = 0.0f;
	float amp = 0.5f;
	float norm = 0.0f;
	for (int o = 0; o < octaves; ++o)
	{
		const int sx = px << o;
		const int sy = py << o;
		sum += amp * ValueNoise(u * static_cast<float>(sx), v * static_cast<float>(sy), sx, sy, seed + static_cast<uint32_t>(o) * 1013u);
		norm += amp;
		amp *= 0.5f;
	}
	return norm > 0.0f ? sum / norm : 0.0f;
}

dds::Image MakeImage(uint32_t w, uint32_t h)
{
	dds::Image img;
	img.width = w;
	img.height = h;
	img.format = dds::Image::RGBA8;
	img.rowPitch = w * 4;
	img.pixels.assign(static_cast<size_t>(w) * h * 4, 0);
	return img;
}

void Put(dds::Image& img, uint32_t x, uint32_t y, const V3& c)
{
	uint8_t* p = img.pixels.data() + static_cast<size_t>(y) * img.rowPitch + static_cast<size_t>(x) * 4;
	p[0] = static_cast<uint8_t>(Clamp01(c.x) * 255.0f + 0.5f);
	p[1] = static_cast<uint8_t>(Clamp01(c.y) * 255.0f + 0.5f);
	p[2] = static_cast<uint8_t>(Clamp01(c.z) * 255.0f + 0.5f);
	p[3] = 255;
}

dds::Image MakeHammerHead()
{
	const uint32_t w = 128;
	const uint32_t h = 128;
	dds::Image img = MakeImage(w, h);
	const V3 steel = { 0.46f, 0.48f, 0.52f };
	const V3 dark = { 0.16f, 0.17f, 0.2f };
	const V3 rune = { 1.0f, 1.0f, 0.97f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float dents = Fbm(u, v, 8, 8, 501u, 3);
			const float scratch = SmoothRange(0.75f, 0.9f, Fbm(u, v, 32, 4, 503u, 2));
			V3 col = Lerp(dark, steel, 0.45f + 0.55f * dents) * (0.9f + 0.2f * scratch);
			const bool band = (v > 0.30f && v < 0.40f) || (v > 0.60f && v < 0.70f);
			const bool edge = std::fabs(v - 0.30f) < 0.012f || std::fabs(v - 0.40f) < 0.012f
				|| std::fabs(v - 0.60f) < 0.012f || std::fabs(v - 0.70f) < 0.012f;
			if (edge)
				col = col * 0.45f;
			else if (band)
			{
				const float lv = v < 0.5f ? (v - 0.30f) / 0.10f : (v - 0.60f) / 0.10f;
				const int cell = static_cast<int>(u * 16.0f);
				const float cu = u * 16.0f - static_cast<float>(cell);
				const uint32_t g = Hash(static_cast<uint32_t>(cell) * 7919u + (v < 0.5f ? 13u : 71u));
				const bool stem = std::fabs(cu - 0.5f) < 0.09f && lv > 0.18f && lv < 0.82f;
				const bool top = (g & 1u) && lv > 0.7f && lv < 0.82f && cu > 0.2f && cu < 0.8f;
				const bool low = (g & 2u) && lv > 0.18f && lv < 0.3f && cu > 0.2f && cu < 0.8f;
				const bool slash = (g & 4u) && std::fabs((cu - 0.5f) - (lv - 0.5f) * 0.6f) < 0.07f && lv > 0.2f && lv < 0.8f;
				col = col * 0.55f;
				if (stem || top || low || slash)
					col = rune;
			}
			Put(img, x, y, col);
		}
	}
	return img;
}

dds::Image MakeHammerHaft()
{
	const uint32_t w = 64;
	const uint32_t h = 128;
	dds::Image img = MakeImage(w, h);
	const V3 leather = { 0.30f, 0.20f, 0.13f };
	const V3 metal = { 0.42f, 0.43f, 0.47f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float grain = Fbm(u, v, 8, 16, 601u, 3);
			const float wrap = u + v * 12.0f;
			const float seam = std::fabs(wrap - std::floor(wrap) - 0.5f);
			V3 col = leather * (0.7f + 0.5f * grain) * (seam > 0.44f ? 0.5f : 1.0f);
			if (v < 0.12f || v > 0.8f)
				col = metal * (0.75f + 0.4f * grain);
			Put(img, x, y, col);
		}
	}
	return img;
}

dds::Image MakeIce()
{
	const uint32_t w = 128;
	const uint32_t h = 128;
	dds::Image img = MakeImage(w, h);
	const V3 deep = { 0.42f, 0.66f, 0.86f };
	const V3 pale = { 0.80f, 0.92f, 0.99f };
	const V3 rime = { 0.97f, 0.99f, 1.00f };
	const V3 crack = { 0.22f, 0.42f, 0.68f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float cloud = Fbm(u, v, 4, 4, 301u, 4);
			const float ridgeN = Fbm(u, v, 6, 6, 307u, 4);
			const float ridge = 1.0f - std::fabs(2.0f * ridgeN - 1.0f);
			const float fracture = SmoothRange(0.9f, 0.985f, ridge);
			const float speck = SmoothRange(0.86f, 0.93f, Fbm(u, v, 32, 32, 311u, 1));
			V3 col = Lerp(deep, pale, Clamp01(0.25f + 0.75f * cloud + 0.35f * v));
			col = Lerp(col, rime, SmoothRange(0.7f, 1.0f, v) * 0.7f);
			col = Lerp(col, crack, fracture * 0.75f);
			col = Lerp(col, rime, speck * 0.8f);
			Put(img, x, y, col);
		}
	}
	return img;
}

dds::Image MakeBone()
{
	const uint32_t w = 64;
	const uint32_t h = 128;
	dds::Image img = MakeImage(w, h);
	const V3 ivory = { 0.90f, 0.86f, 0.74f };
	const V3 old = { 0.66f, 0.56f, 0.38f };
	const V3 pore = { 0.38f, 0.32f, 0.24f };
	const V3 tipCol = { 0.97f, 0.95f, 0.88f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float stain = Fbm(u, v, 3, 6, 401u, 4);
			const float pores = SmoothRange(0.68f, 0.8f, Fbm(u, v, 16, 32, 409u, 2));
			const float ridges = 0.5f + 0.5f * std::sin(v * kTwoPi * 18.0f + stain * 5.0f);
			V3 col = Lerp(ivory, old, Clamp01((1.0f - v) * 0.75f * (0.5f + stain)));
			col = col * (0.9f + 0.1f * ridges);
			col = Lerp(col, tipCol, SmoothRange(0.75f, 1.0f, v) * 0.6f);
			col = Lerp(col, pore, pores * 0.6f);
			Put(img, x, y, col);
		}
	}
	return img;
}

constexpr int kHamSides = 8;
constexpr int kHamRingVerts = kHamSides + 1;
constexpr int kHaftRings = 8;
constexpr int kHeadRings = 8;
constexpr uint32_t kHeadBase = static_cast<uint32_t>(kHaftRings * kHamRingVerts);
constexpr uint32_t kHammerVerts = kHeadBase + static_cast<uint32_t>(kHeadRings * kHamRingVerts);

constexpr int kShardSides = 5;
constexpr int kShardVerts = kShardSides * 7;
constexpr int kLegShards = 12;
constexpr int kArmShards = 7;
constexpr int kSpineShards = 8;
constexpr int kGroundShards = 10;
constexpr int kShards = kLegShards * 2 + kArmShards * 2 + kSpineShards + kGroundShards;
constexpr uint32_t kFrostVerts = static_cast<uint32_t>(kShards * kShardVerts);

constexpr int kSpikeSides = 6;
constexpr int kSpikeRings = 5;
constexpr int kSpikeRingVerts = kSpikeSides + 1;
constexpr int kSpikeVerts = kSpikeRings * kSpikeRingVerts;
constexpr int kBackSpikes = 7;
constexpr int kShoulderSpikes = 3;
constexpr int kSpikes = kBackSpikes + kShoulderSpikes * 2 + 2;
constexpr int kRibs = 6;
constexpr int kRibRings = 8;
constexpr int kRibSides = 5;
constexpr int kRibRingVerts = kRibSides + 1;
constexpr int kRibVerts = kRibRings * kRibRingVerts;
constexpr uint32_t kRibBase = static_cast<uint32_t>(kSpikes * kSpikeVerts);
constexpr uint32_t kBoneVerts = kRibBase + static_cast<uint32_t>(kRibs * kRibVerts);

static_assert(kHammerVerts <= 6000 && kFrostVerts <= 6000 && kBoneVerts <= 6000, "bone fx vertex budget");

enum MeshSlot : int
{
	Mesh_Hammer = 0,
	Mesh_Frost,
	Mesh_Bone,
	Mesh_Count
};

constexpr uint32_t kSlotVerts[Mesh_Count] = { kHammerVerts, kFrostVerts, kBoneVerts };

void Grid(std::vector<uint32_t>& idx, uint32_t base, int cols, int rows)
{
	const uint32_t stride = static_cast<uint32_t>(cols + 1);
	for (int i = 0; i < rows; ++i)
		for (int k = 0; k < cols; ++k)
		{
			const uint32_t a = base + static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(k);
			const uint32_t b = a + 1;
			const uint32_t c = a + stride;
			const uint32_t d = c + 1;
			idx.insert(idx.end(), { a, c, b, b, c, d });
		}
}

void FinishModel(eqg::Model& m, uint32_t verts, const char* name)
{
	m.vertices.assign(verts, eqg::Vertex{});
	m.materials.resize(1);
	m.materials[0].name = name;
	m.submeshes.resize(1);
	m.submeshes[0].name = name;
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = static_cast<uint32_t>(m.indices.size());
	m.submeshes[0].materialIndex = 0;
}

void BuildHammerModel(eqg::Model& m)
{
	m = eqg::Model{};
	Grid(m.indices, 0, kHamSides, kHaftRings - 1);
	const uint32_t haftCount = static_cast<uint32_t>(m.indices.size());
	Grid(m.indices, kHeadBase, kHamSides, kHeadRings - 1);
	m.vertices.assign(kHammerVerts, eqg::Vertex{});
	m.materials.resize(2);
	m.materials[0].name = "bonefx_haft";
	m.materials[1].name = "bonefx_hammer";
	m.submeshes.resize(2);
	m.submeshes[0].name = "haft";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = haftCount;
	m.submeshes[0].materialIndex = 0;
	m.submeshes[1].name = "head";
	m.submeshes[1].firstIndex = haftCount;
	m.submeshes[1].indexCount = static_cast<uint32_t>(m.indices.size()) - haftCount;
	m.submeshes[1].materialIndex = 1;
}

void BuildFrostModel(eqg::Model& m)
{
	m = eqg::Model{};
	for (int s = 0; s < kShards; ++s)
		for (int q = 0; q < kShardSides; ++q)
		{
			const uint32_t b = static_cast<uint32_t>(s * kShardVerts + q * 7);
			m.indices.insert(m.indices.end(), { b, b + 1, b + 3, b, b + 3, b + 2, b + 4, b + 5, b + 6 });
		}
	FinishModel(m, kFrostVerts, "bonefx_ice");
}

void BuildBoneModel(eqg::Model& m)
{
	m = eqg::Model{};
	for (int s = 0; s < kSpikes; ++s)
		Grid(m.indices, static_cast<uint32_t>(s * kSpikeVerts), kSpikeSides, kSpikeRings - 1);
	for (int r = 0; r < kRibs; ++r)
		Grid(m.indices, kRibBase + static_cast<uint32_t>(r * kRibVerts), kRibSides, kRibRings - 1);
	FinishModel(m, kBoneVerts, "bonefx_bone");
}

void SetV(MeshVertex& v, const V3& p, const V3& n, float u, float t)
{
	v.px = p.x;
	v.py = p.y;
	v.pz = p.z;
	v.nx = n.x;
	v.ny = n.y;
	v.nz = n.z;
	v.u = u;
	v.v = t;
}

void Collapse(MeshVertex* v, int count, const V3& p)
{
	for (int i = 0; i < count; ++i)
		SetV(v[i], p, kUp, 0.0f, 0.0f);
}

enum Kind : int
{
	K_Fire = 0,
	K_Arcs,
	K_Frost,
	K_Roots,
	K_Shadow,
	K_Runes,
	K_Toxic,
	K_Siphon,
	K_Bone,
	K_Thorns,
	K_Smite,
	K_Sleep,
	K_Briar,
	K_Count
};

constexpr uint32_t Bit(int k) { return 1u << static_cast<uint32_t>(k); }

const char* const kKindNames[K_Count] = {
	"fire", "arcs", "frost", "roots", "shadow", "runes", "toxic", "siphon", "bone", "thorns", "smite", "sleep", "briar",
};

struct Tone
{
	float hot[3] = { 1.0f, 1.0f, 1.0f };
	float cool[3] = { 0.6f, 0.6f, 0.6f };
};

Tone MakeTone(float r0, float g0, float b0, float r1, float g1, float b1)
{
	Tone t;
	t.hot[0] = r0; t.hot[1] = g0; t.hot[2] = b0;
	t.cool[0] = r1; t.cool[1] = g1; t.cool[2] = b1;
	return t;
}

const Tone kToneFire = MakeTone(1.00f, 0.85f, 0.35f, 1.00f, 0.22f, 0.04f);
const Tone kToneCold = MakeTone(0.92f, 0.98f, 1.00f, 0.35f, 0.75f, 1.00f);
const Tone kToneMagic = MakeTone(0.88f, 0.72f, 1.00f, 0.45f, 0.30f, 1.00f);
const Tone kToneShock = MakeTone(1.00f, 1.00f, 1.00f, 0.45f, 0.70f, 1.00f);
const Tone kTonePoison = MakeTone(0.65f, 1.00f, 0.30f, 0.15f, 0.60f, 0.10f);
const Tone kToneDisease = MakeTone(0.78f, 0.82f, 0.30f, 0.35f, 0.40f, 0.10f);
const Tone kToneCorrupt = MakeTone(0.70f, 0.25f, 0.85f, 0.20f, 0.03f, 0.28f);
const Tone kToneHoly = MakeTone(1.00f, 1.00f, 0.92f, 1.00f, 0.84f, 0.40f);
const Tone kToneArcane = MakeTone(0.72f, 0.92f, 1.00f, 0.20f, 0.50f, 1.00f);
const Tone kToneIllusion = MakeTone(1.00f, 0.62f, 1.00f, 0.50f, 0.30f, 1.00f);
const Tone kToneNecro = MakeTone(0.60f, 1.00f, 0.60f, 0.10f, 0.30f, 0.10f);
const Tone kToneShadow = MakeTone(0.45f, 0.15f, 0.55f, 0.06f, 0.00f, 0.10f);
const Tone kToneBlood = MakeTone(1.00f, 0.25f, 0.22f, 0.45f, 0.00f, 0.04f);
const Tone kToneSlow = MakeTone(0.75f, 0.85f, 1.00f, 0.20f, 0.30f, 0.85f);
const Tone kToneTash = MakeTone(0.95f, 0.60f, 1.00f, 0.45f, 0.10f, 0.70f);
const Tone kToneMalo = MakeTone(0.75f, 1.00f, 0.45f, 0.25f, 0.55f, 0.08f);

Tone ToneForResist(int resist)
{
	switch (resist)
	{
	case ResistType_Fire:       return kToneFire;
	case ResistType_Cold:       return kToneCold;
	case ResistType_Poison:     return kTonePoison;
	case ResistType_Disease:    return kToneDisease;
	case ResistType_Corruption: return kToneCorrupt;
	default:                    return kToneMagic;
	}
}

bool LooksLikeFire(const float c[3])
{
	return c[0] > 0.55f && c[0] >= c[1] && c[0] > c[2] * 1.4f;
}

struct Rule
{
	uint32_t kinds = 0;
	float    seconds = 0.0f;
	float    stunSeconds = 0.0f;
	float    frostReach = 1.0f;
	bool     beneficial = false;
	bool     dot = false;
	bool     snareOnly = false;
	bool     damageShield = false;
	Tone     tone[K_Count];
};

std::string Lower(const char* s)
{
	std::string out = s ? s : "";
	for (char& c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

bool Has(const std::string& hay, std::initializer_list<const char*> needles)
{
	for (const char* n : needles)
		if (hay.find(n) != std::string::npos)
			return true;
	return false;
}

bool CastBy(const EQ_Spell* sp, int cls)
{
	return cls >= 0 && cls <= MAX_CLASSES && sp->ClassLevel[cls] > 0 && sp->ClassLevel[cls] < 255;
}

int KindCount(uint32_t kinds)
{
	int n = 0;
	for (int k = 0; k < K_Count; ++k)
		if (kinds & Bit(k))
			++n;
	return n;
}

Rule MapSpell(EQ_Spell* sp)
{
	Rule r;
	if (!sp)
		return r;

	const std::string name = Lower(sp->Name);
	const int resist = sp->Resist;
	const int tt = sp->TargetType;
	r.beneficial = sp->IsBeneficialSpell();

	std::map<int, int64_t> fx;
	for (int i = 0; i < sp->GetNumEffects(); ++i)
	{
		const int attrib = sp->GetEffectAttrib(i);
		if (attrib < 0 || attrib == SPA_NOSPELL)
			continue;
		fx.try_emplace(attrib, sp->GetEffectBase(i));
	}
	auto has = [&](int spa) { return fx.count(spa) != 0; };
	auto base = [&](int spa) -> int64_t { auto it = fx.find(spa); return it == fx.end() ? 0 : it->second; };

	const bool duration = sp->DurationCap > 0 || sp->DurationType > 0;
	r.seconds = sp->DurationCap > 0 ? static_cast<float>(sp->DurationCap) * 6.0f : (duration ? kDetrimentalCap : 0.0f);
	const bool necro = CastBy(sp, Necromancer) || CastBy(sp, Shadowknight);
	const bool hasHp = has(SPA_HP) || has(SPA_INSTANT_HP);
	const int64_t hp = has(SPA_INSTANT_HP) ? base(SPA_INSTANT_HP) : base(SPA_HP);
	const bool shadowName = Has(name, { "shadow", "dark", "umbra", "night", "shroud", "dread", "terror", "gloom", "void", "fear" });
	const bool fireName = Has(name, { "fire", "flame", "blaze", "inferno", "burn", "ember", "magma", "pyre", "scorch", "immolat" });
	const bool shockName = Has(name, { "lightning", "shock", "thunder", "storm", "spark", "jolt", "voltaic", "static",
		"electr", "tempest" });
	const Tone resTone = ToneForResist(resist);

	auto add = [&](int k, const Tone& tone) {
		if ((r.kinds & Bit(k)) || KindCount(r.kinds) >= 2)
			return;
		r.kinds |= Bit(k);
		r.tone[k] = tone;
	};

	if (!r.beneficial)
	{
		if (has(SPA_ROOT))
			add(K_Roots, resTone);
		if (has(SPA_MOVEMENT_RATE) && base(SPA_MOVEMENT_RATE) < 0)
		{
			if (resist == ResistType_Cold)
			{
				add(K_Frost, kToneCold);
				r.frostReach = 0.45f;
			}
			else
			{
				r.snareOnly = !has(SPA_ROOT);
				add(K_Roots, resTone);
			}
		}
		if (has(SPA_ENTHRALL))
			add(K_Sleep, kToneIllusion);
		if (has(SPA_STUN) || has(SPA_SPIN_STUN))
		{
			r.stunSeconds = has(SPA_STUN) ? static_cast<float>(base(SPA_STUN)) / 1000.0f : 3.0f;
			add(K_Smite, resist == ResistType_Magic || resist == ResistType_None ? kToneHoly : resTone);
		}
		if (has(SPA_FEAR) || has(SPA_FEARSTUN) || has(SPA_BLINDNESS))
			add(K_Shadow, kToneShadow);
		if (has(SPA_HASTE) && base(SPA_HASTE) < 100)
			add(K_Shadow, kToneSlow);
		if (sp->Subcategory == SPELLCAT_RESIST_DEBUFFS)
			add(K_Runes, CastBy(sp, Enchanter) ? kToneTash : kToneMalo);
		if (sp->Subcategory == SPELLCAT_DISEMPOWERING)
			add(K_Shadow, kToneDisease);

		if (hasHp && hp < 0)
		{
			r.dot = duration && !has(SPA_INSTANT_HP) && !has(SPA_STUN);
			const bool tapName = Has(name, { " tap", "drain", "siphon", "leech", "vampir", "bond of", "blood" });
			if (tt == TargetType_TargetDrain || (necro && tapName))
				add(K_Siphon, kToneBlood);
			if (r.dot)
			{
				switch (resist)
				{
				case ResistType_Cold:       add(K_Frost, kToneCold); r.frostReach = std::min(r.frostReach, 0.75f); break;
				case ResistType_Poison:     add(K_Toxic, kTonePoison); break;
				case ResistType_Disease:    add(K_Toxic, kToneDisease); break;
				case ResistType_Corruption: add(K_Shadow, kToneCorrupt); break;
				default: break;
				}
			}
			else if (shockName && resist == ResistType_Magic && !has(SPA_STUN))
				add(K_Arcs, kToneShock);
		}

		if (duration && (resist == ResistType_Corruption || shadowName))
			add(K_Shadow, resist == ResistType_Corruption ? kToneCorrupt : kToneShadow);
		return r;
	}

	if (has(SPA_DAMAGE_SHIELD))
	{
		r.damageShield = true;
		const bool nature = CastBy(sp, Druid) || CastBy(sp, Ranger);
		if (nature && !fireName)
			add(K_Briar, MakeTone(0.80f, 1.00f, 0.45f, 0.20f, 0.55f, 0.12f));
		else
		{
			const bool fiery = resist == ResistType_Fire || resist == ResistType_Magic || resist == ResistType_None || fireName;
			add(K_Thorns, fiery ? kToneFire : resTone);
		}
	}
	else if (fireName && (resist == ResistType_Fire || duration))
		add(K_Fire, kToneFire);

	if (necro && tt == TargetType_Self)
	{
		add(K_Bone, kToneNecro);
		if (shadowName)
			add(K_Shadow, kToneShadow);
	}

	const bool absorb = has(SPA_STONESKIN) || has(SPA_ABSORB_HIT) || has(SPA_SPELL_GUARD) || has(SPA_MELEE_GUARD)
		|| has(SPA_INVULNERABILITY);
	const bool holy = CastBy(sp, Cleric) || CastBy(sp, Paladin);
	const bool arcane = CastBy(sp, Enchanter) || CastBy(sp, Wizard) || CastBy(sp, Magician);
	const bool empower = (has(SPA_AC) && base(SPA_AC) > 0) || (has(SPA_MAX_HP) && base(SPA_MAX_HP) > 0) || has(SPA_HASTE)
		|| (has(SPA_MANA) && base(SPA_MANA) > 0) || has(SPA_INT) || has(SPA_WIS) || has(SPA_RESIST_MAGIC) || has(SPA_RESIST_ALL);
	if (absorb || (duration && (holy || arcane) && empower))
	{
		const Tone t = holy ? kToneHoly : (CastBy(sp, Enchanter) ? kToneIllusion : (arcane ? kToneArcane : kToneMagic));
		add(K_Runes, t);
	}
	return r;
}

std::unordered_map<int, Rule> s_rules;

const Rule& RuleFor(int spellId)
{
	auto it = s_rules.find(spellId);
	if (it != s_rules.end())
		return it->second;
	if (s_rules.size() > 4096)
		s_rules.clear();
	return s_rules.emplace(spellId, MapSpell(GetSpellByID(spellId))).first->second;
}

float HoldFor(const Rule& r, int kind)
{
	float secs = r.seconds;
	if (kind == K_Smite)
		secs = std::max(r.stunSeconds > 0.0f ? std::clamp(r.stunSeconds, 1.5f, 8.0f) : 3.0f, 1.6f);
	else if (kind == K_Arcs)
		secs = r.stunSeconds > 0.0f ? std::clamp(r.stunSeconds, 1.5f, 8.0f) : (secs > 0.0f ? std::min(secs, 8.0f) : 3.0f);
	else if (kind == K_Siphon)
		secs = r.dot && secs > 0.0f ? secs : 2.6f;
	else if (secs <= 0.0f)
		secs = r.beneficial ? 12.0f : 6.0f;
	return std::clamp(secs, 1.5f, kDetrimentalCap);
}

struct Entry
{
	int      spawnId = 0;
	int      casterId = 0;
	int      spellId = 0;
	int      kind = 0;
	float    start = 0.0f;
	float    firstLand = 0.0f;
	float    until = 0.0f;
	float    spellSecs = 0.0f;
	float    frostReach = 1.0f;
	bool     maintained = false;
	bool     snareOnly = false;
	bool     burst = false;
	Tone     tone;
	uint32_t seed = 0;
	float    acc[6] = {};
};

std::vector<Entry> s_entries;

Entry* FindEntry(int spawnId, int kind)
{
	for (Entry& e : s_entries)
		if (e.spawnId == spawnId && e.kind == kind)
			return &e;
	return nullptr;
}

float DistanceToMe(int spawnId)
{
	PlayerClient* me = pLocalPlayer.get();
	PlayerClient* sp = GetSpawnByID(static_cast<uint32_t>(spawnId));
	if (!me || !sp)
		return 1.0e9f;
	const float dx = sp->X - me->X;
	const float dy = sp->Y - me->Y;
	const float dz = sp->Z - me->Z;
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool Favoured(int spawnId)
{
	PlayerClient* me = pLocalPlayer.get();
	PlayerClient* tg = pTarget.get();
	return (me && static_cast<int>(me->SpawnID) == spawnId) || (tg && static_cast<int>(tg->SpawnID) == spawnId);
}

bool Admit(int spawnId)
{
	std::vector<int> spawns;
	for (const Entry& e : s_entries)
	{
		if (e.spawnId == spawnId)
			return true;
		if (std::find(spawns.begin(), spawns.end(), e.spawnId) == spawns.end())
			spawns.push_back(e.spawnId);
	}
	if (spawns.size() < MaxSpawns())
		return true;
	int victim = 0;
	float victimDist = -1.0f;
	for (int id : spawns)
	{
		if (Favoured(id))
			continue;
		const float d = DistanceToMe(id);
		if (d > victimDist)
		{
			victimDist = d;
			victim = id;
		}
	}
	if (victim == 0)
		return false;
	if (!Favoured(spawnId) && DistanceToMe(spawnId) >= victimDist)
		return false;
	std::erase_if(s_entries, [victim](const Entry& e) { return e.spawnId == victim; });
	return true;
}

void Land(int spawnId, int casterId, int spellId, const Rule& r, int kind, float now, bool maintain)
{
	const float hold = maintain ? kMaintainHold : HoldFor(r, kind);
	if (Entry* e = FindEntry(spawnId, kind))
	{
		if (now >= e->until)
		{
			e->start = now;
			e->burst = false;
		}
		if (e->spellId != spellId || !r.dot || now > e->firstLand + e->spellSecs)
			e->firstLand = now;
		e->spellId = spellId;
		if (casterId > 0)
			e->casterId = casterId;
		e->spellSecs = r.seconds;
		e->tone = r.tone[kind];
		e->snareOnly = r.snareOnly;
		e->frostReach = r.frostReach;
		e->until = std::max(e->until, now + hold);
		if (!maintain && !e->maintained && r.dot)
			e->until = std::min(e->until, e->firstLand + std::max(r.seconds, hold) + 1.0f);
		if (maintain)
			e->maintained = true;
		return;
	}
	if (s_entries.size() >= kMaxEntries || !Admit(spawnId))
		return;
	Entry n;
	n.spawnId = spawnId;
	n.casterId = casterId;
	n.spellId = spellId;
	n.kind = kind;
	n.start = now;
	n.firstLand = now;
	n.until = now + hold;
	n.spellSecs = r.seconds;
	n.frostReach = r.frostReach;
	n.maintained = maintain;
	n.snareOnly = r.snareOnly;
	n.tone = r.tone[kind];
	n.seed = Hash(static_cast<uint32_t>(spawnId) * 2654435761u ^ static_cast<uint32_t>(kind) * 40503u
		^ static_cast<uint32_t>(spellId));
	s_entries.push_back(n);
}

struct ChainPt
{
	V3    p;
	V3    t;
	float r;
};

ChainPt ChainAt(const BoneChain& c, float f)
{
	ChainPt o{ { 0.0f, 0.0f, 0.0f }, kUp, std::max(c.radius, 0.02f) };
	const size_t n = c.pts.size();
	if (n == 0)
		return o;
	const bool useRadii = c.radii.size() == n;
	if (n == 1)
	{
		o.p = ToV3(c.pts[0]);
		o.r = std::max(useRadii ? c.radii[0] : c.radius, 0.02f);
		return o;
	}
	float total = 0.0f;
	for (size_t i = 1; i < n; ++i)
		total += Length(ToV3(c.pts[i]) - ToV3(c.pts[i - 1]));
	const float want = Clamp01(f) * total;
	float acc = 0.0f;
	for (size_t i = 1; i < n; ++i)
	{
		const V3 a = ToV3(c.pts[i - 1]);
		const V3 b = ToV3(c.pts[i]);
		const float len = Length(b - a);
		if (acc + len >= want || i + 1 == n)
		{
			const float s = len > 1e-6f ? Clamp01((want - acc) / len) : 0.0f;
			o.p = Lerp(a, b, s);
			o.t = Normalize(b - a, kUp);
			const float ra = useRadii ? c.radii[i - 1] : c.radius;
			const float rb = useRadii ? c.radii[i] : c.radius;
			o.r = std::max(ra + (rb - ra) * s, 0.02f);
			return o;
		}
		acc += len;
	}
	return o;
}

struct Body
{
	PlayerClient*          sp = nullptr;
	int                    id = 0;
	float                  H = 6.0f;
	float                  s = 1.0f;
	float                  floor = 0.0f;
	float                  camDist = 0.0f;
	V3                     fwd = { 0.0f, 1.0f, 0.0f };
	std::vector<BoneChain> chains;
	const BoneChain*       spine = nullptr;
	const BoneChain*       arm[2] = { nullptr, nullptr };
	const BoneChain*       leg[2] = { nullptr, nullptr };
	V3                     pelvis = {}, chest = {}, neck = {}, head = {}, chin = {}, center = {};
	V3                     shoulder[2] = {}, elbow[2] = {}, hand[2] = {}, fist[2] = {}, tip[2] = {}, outward[2] = {};
	V3                     hip[2] = {}, knee[2] = {}, foot[2] = {}, toe[2] = {};
	float                  armR[2] = { 0.2f, 0.2f };
	float                  legR[2] = { 0.3f, 0.3f };
	float                  spineR = 0.6f;
};

bool CameraPos(V3& out)
{
	CDisplay* display = pDisplay.get();
	if (!display || !display->pCamera)
		return false;
	eqlib::CCamera* cam = display->pCamera->AsCamera();
	if (!cam)
		return false;
	out = { cam->position.y, cam->position.x, cam->position.z };
	return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

float SpawnHeight(PlayerClient* sp)
{
	return sp->AvatarHeight > 0.5f && sp->AvatarHeight < 200.0f ? sp->AvatarHeight : 6.0f;
}

struct FloorCache
{
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float floor = 0.0f;
	float when = -100.0f;
};

std::unordered_map<int, FloorCache> s_floors;

float FloorFor(PlayerClient* sp, int id, const std::vector<BoneChain>& chains, float now)
{
	FloorCache& fc = s_floors[id];
	if (now - fc.when < 0.5f && now >= fc.when && std::fabs(sp->X - fc.x) < 0.25f && std::fabs(sp->Y - fc.y) < 0.25f
		&& std::fabs(sp->Z - fc.z) < 0.25f)
		return fc.floor;
	float toe = 1.0e9f;
	for (const BoneChain& c : chains)
		if ((c.kind == BoneChainKind::LegLeft || c.kind == BoneChainKind::LegRight) && !c.pts.empty())
			toe = std::min(toe, c.pts.back()[2]);
	const float h = SpawnHeight(sp);
	float out = toe < 1.0e8f ? toe - 0.05f : sp->Z;
	if (CDisplay* display = pDisplay.get())
	{
		const float f = display->GetFloorHeight(sp->Y, sp->X, sp->Z + 0.5f, 0.0f);
		if (f > -32000.0f && f <= sp->Z + 0.5f && sp->Z - f <= std::max(h, 6.0f) * 2.0f && (toe > 1.0e8f || f <= toe + 0.5f))
			out = f;
	}
	fc.x = sp->X;
	fc.y = sp->Y;
	fc.z = sp->Z;
	fc.floor = out;
	fc.when = now;
	return out;
}

bool MakeBody(PlayerClient* sp, float now, Body& b)
{
	b.sp = sp;
	b.id = static_cast<int>(sp->SpawnID);
	b.chains.clear();
	if (!SpawnBoneChains(sp, b.chains) && !SpawnCapsuleChains(sp, b.chains))
		return false;
	for (const BoneChain& c : b.chains)
	{
		if (c.pts.size() < 2)
			continue;
		switch (c.kind)
		{
		case BoneChainKind::Spine:    if (!b.spine) b.spine = &c; break;
		case BoneChainKind::ArmLeft:  if (!b.arm[0]) b.arm[0] = &c; break;
		case BoneChainKind::ArmRight: if (!b.arm[1]) b.arm[1] = &c; break;
		case BoneChainKind::LegLeft:  if (!b.leg[0]) b.leg[0] = &c; break;
		case BoneChainKind::LegRight: if (!b.leg[1]) b.leg[1] = &c; break;
		default: break;
		}
	}
	if (!b.spine && !b.leg[0] && !b.leg[1])
		return false;

	b.floor = FloorFor(sp, b.id, b.chains, now);
	float top = sp->Z;
	for (const BoneChain& c : b.chains)
		for (const auto& p : c.pts)
			top = std::max(top, p[2]);
	b.H = std::clamp(std::max(top - b.floor, SpawnHeight(sp) * 0.5f), 1.0f, 200.0f);
	b.s = std::clamp(b.H / 6.0f, 0.3f, 6.0f);
	const float hd = sp->Heading * (kTwoPi / 512.0f);
	b.fwd = { std::sin(hd), std::cos(hd), 0.0f };

	const V3 base = { sp->X, sp->Y, b.floor };
	if (b.spine)
	{
		const size_t n = b.spine->pts.size();
		b.pelvis = ToV3(b.spine->pts.front());
		b.head = ToV3(b.spine->pts[n >= 3 ? n - 2 : n - 1]);
		const ChainPt c = ChainAt(*b.spine, 0.35f);
		b.chest = c.p;
		b.neck = ChainAt(*b.spine, 0.66f).p;
		b.spineR = ChainAt(*b.spine, 0.2f).r;
	}
	else
	{
		b.pelvis = base + kUp * (0.52f * b.H);
		b.chest = base + kUp * (0.7f * b.H);
		b.neck = base + kUp * (0.84f * b.H);
		b.head = base + kUp * (0.9f * b.H);
		b.spineR = 0.1f * b.H;
	}
	b.chin = b.head + b.fwd * (0.04f * b.H) - kUp * (0.05f * b.H);
	b.center = Lerp(b.pelvis, b.chest, 0.5f);

	for (int k = 0; k < 2; ++k)
	{
		const float sg = k == 0 ? 1.0f : -1.0f;
		const V3 sideGuess = Cross(b.fwd, kUp) * (-sg);
		if (const BoneChain* a = b.arm[k])
		{
			b.shoulder[k] = ChainAt(*a, 0.1f).p;
			b.elbow[k] = ChainAt(*a, 0.5f).p;
			const ChainPt h = ChainAt(*a, 0.86f);
			b.hand[k] = h.p;
			b.armR[k] = h.r;
			b.tip[k] = ToV3(a->pts.back());
			b.fist[k] = Lerp(b.hand[k], b.tip[k], 0.45f);
		}
		else
		{
			b.shoulder[k] = b.chest + sideGuess * (0.19f * b.H) + kUp * (0.1f * b.H);
			b.elbow[k] = b.shoulder[k] - kUp * (0.17f * b.H);
			b.hand[k] = b.elbow[k] - kUp * (0.16f * b.H);
			b.tip[k] = b.hand[k] - kUp * (0.06f * b.H);
			b.fist[k] = Lerp(b.hand[k], b.tip[k], 0.45f);
			b.armR[k] = 0.03f * b.H;
		}
		b.outward[k] = Normalize(Flat(b.shoulder[k] - b.chest), sideGuess);
		if (const BoneChain* l = b.leg[k])
		{
			b.hip[k] = ToV3(l->pts.front());
			b.knee[k] = ChainAt(*l, 0.44f).p;
			const ChainPt f = ChainAt(*l, 0.85f);
			b.foot[k] = f.p;
			b.legR[k] = ChainAt(*l, 0.6f).r;
			b.toe[k] = ToV3(l->pts.back());
		}
		else
		{
			b.hip[k] = b.pelvis + sideGuess * (0.08f * b.H);
			b.knee[k] = Lerp(b.hip[k], V3{ b.hip[k].x, b.hip[k].y, b.floor }, 0.5f);
			b.foot[k] = { b.hip[k].x, b.hip[k].y, b.floor + 0.04f * b.H };
			b.toe[k] = b.foot[k] + b.fwd * (0.08f * b.H);
			b.legR[k] = 0.05f * b.H;
		}
	}
	return true;
}

void Frame(const V3& t, const V3& ref, V3& n, V3& bn)
{
	V3 r = ref;
	const V3 rn = Normalize(ref, kUp);
	if (std::fabs(Dot(rn, t)) > 0.85f)
		r = std::fabs(t.z) < 0.85f ? kUp : V3{ 1.0f, 0.0f, 0.0f };
	n = Normalize(r - t * Dot(r, t), AnyPerp(t));
	bn = Cross(t, n);
}

std::vector<Particle> s_spawn;
size_t                s_instUsed = 0;
int                   s_volumesUsed = 0;

void Push(const Particle& p)
{
	if (s_spawn.size() < kMaxSpawnPerPulse)
		s_spawn.push_back(p);
}

float Tick(float& acc, float rate, float dt)
{
	acc += std::max(rate, 0.0f) * dt;
	const float n = std::floor(acc);
	acc -= n;
	return std::min(n, 32.0f);
}

void SetPos(Particle& p, const V3& v)
{
	p.pos[0] = v.x;
	p.pos[1] = v.y;
	p.pos[2] = v.z;
}

void SetVel(Particle& p, const V3& v)
{
	p.vel[0] = v.x;
	p.vel[1] = v.y;
	p.vel[2] = v.z;
}

void SetCol(Particle& p, const float c0[3], float a0, const float c1[3], float a1)
{
	for (int c = 0; c < 3; ++c)
	{
		p.rgba[c] = c0[c];
		p.rgbaEnd[c] = c1[c];
	}
	p.rgba[3] = a0;
	p.rgbaEnd[3] = a1;
}

void SetCol(Particle& p, float r, float g, float b, float a0, float a1)
{
	const float c[3] = { r, g, b };
	SetCol(p, c, a0, c, a1);
}

bool Room(const std::vector<FxInstance>& out, size_t n)
{
	return out.size() + n <= kMaxInstances && s_instUsed + n <= kInstanceBudget;
}

void BoltPath(const V3& a, const V3& b, int levels, float rough, uint32_t& rng, std::vector<V3>& pts)
{
	auto next = [&rng]() {
		rng = Hash(rng + 0x9E3779B9u);
		return static_cast<float>(rng & 0xFFFFFF) / static_cast<float>(0x1000000) * 2.0f - 1.0f;
	};
	pts.clear();
	pts.push_back(a);
	pts.push_back(b);
	float amp = Length(b - a) * rough;
	std::vector<V3> grown;
	for (int l = 0; l < levels; ++l)
	{
		grown.clear();
		grown.reserve(pts.size() * 2);
		for (size_t i = 0; i + 1 < pts.size(); ++i)
		{
			grown.push_back(pts[i]);
			const V3 m = Lerp(pts[i], pts[i + 1], 0.5f);
			const float jx = next();
			const float jy = next();
			const float jz = next();
			grown.push_back(m + V3{ jx, jy, jz } * amp);
		}
		grown.push_back(pts.back());
		pts.swap(grown);
		amp *= 0.52f;
	}
}

void BoltStrip(const std::vector<V3>& pts, const float core[3], const float glow[3], float alpha, float coreW, float glowW,
	std::vector<FxInstance>& out)
{
	if (pts.size() < 2)
		return;
	const size_t need = (pts.size() - 1) * 2;
	if (!Room(out, need))
		return;
	for (int layer = 0; layer < 2; ++layer)
		for (size_t i = 0; i + 1 < pts.size(); ++i)
		{
			FxInstance s = {};
			s.form = FxForm_Segment;
			s.segments = 1;
			s.speed = 1.0f;
			s.flags = FxFlag_Additive;
			s.pos[0] = pts[i].x; s.pos[1] = pts[i].y; s.pos[2] = pts[i].z;
			s.pos2[0] = pts[i + 1].x; s.pos2[1] = pts[i + 1].y; s.pos2[2] = pts[i + 1].z;
			if (layer == 0)
			{
				s.width = glowW;
				std::copy(glow, glow + 3, s.rgba);
				s.rgba[3] = 0.3f * alpha;
			}
			else
			{
				s.width = coreW;
				for (int c = 0; c < 3; ++c)
					s.rgba[c] = 0.6f + 0.4f * core[c];
				s.rgba[3] = alpha;
			}
			out.push_back(s);
		}
	s_instUsed += need;
}

float GrowOf(const Entry& e, float now, float span)
{
	return span > 0.0f ? Clamp01((now - e.start) / span) : 1.0f;
}

float FadeOf(const Entry& e, float now)
{
	return Clamp01((e.until - now) / kFadeTime);
}

void EmitFire(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const bool fireTone = LooksLikeFire(e.tone.hot) || LooksLikeFire(e.tone.cool);
	for (int k = 0; k < 2; ++k)
	{
		const V3 fist = b.fist[k];
		bool volume = false;
		if (s_volumesUsed < kVolumeBudget && RealFormsFireAvailable())
		{
			VolumeDesc d;
			const V3 at = fist - kUp * (0.035f * b.H);
			d.pos[0] = at.x; d.pos[1] = at.y; d.pos[2] = at.z;
			d.radius = std::clamp(0.045f * b.H, 0.12f, 1.4f);
			d.height = std::clamp(0.13f * b.H, 0.35f, 3.5f);
			d.intensity = a * (0.85f + 0.15f * std::sin(now * 9.0f + static_cast<float>(k) * 2.1f));
			std::copy(e.tone.hot, e.tone.hot + 3, d.rgbaHot);
			d.rgbaHot[3] = 1.0f;
			std::copy(e.tone.cool, e.tone.cool + 3, d.rgbaCool);
			d.rgbaCool[3] = 1.0f;
			d.seed = static_cast<float>(e.seed % 997u) * 0.37f + static_cast<float>(k) * 13.1f;
			d.kind = fireTone ? Volume_Fire : Volume_Plasma;
			if (SubmitVolume(d))
			{
				volume = true;
				++s_volumesUsed;
			}
		}

		for (float n = Tick(e.acc[k], (volume ? 14.0f : 22.0f) * density * a, dt); n > 0.0f; n -= 1.0f)
		{
			Particle p;
			SetPos(p, fist + RandDir() * (0.04f * b.H));
			SetVel(p, V3{ Range(-0.5f, 0.5f), Range(-0.5f, 0.5f), Range(1.6f, 3.6f) } * b.s);
			p.gravity = -1.0f * b.s;
			p.drag = 0.8f;
			p.size = Range(0.03f, 0.07f) * b.s;
			p.sizeEnd = p.size * 0.3f;
			p.life = Range(0.5f, 1.1f);
			p.birth = now;
			SetCol(p, e.tone.hot, 1.0f, e.tone.cool, 0.0f);
			p.kind = Particle_Ember;
			p.flags = ParticleFlag_Additive | ParticleFlag_Streak;
			Push(p);
		}
		if (!volume)
		{
			for (float n = Tick(e.acc[2 + k], 26.0f * density * a, dt); n > 0.0f; n -= 1.0f)
			{
				Particle p;
				SetPos(p, fist + RandDir() * (0.03f * b.H));
				SetVel(p, V3{ Range(-0.25f, 0.25f), Range(-0.25f, 0.25f), Range(1.8f, 3.2f) } * b.s);
				p.drag = 1.5f;
				p.size = Range(0.16f, 0.26f) * b.s;
				p.sizeEnd = p.size * 0.25f;
				p.rot = Range(0.0f, kTwoPi);
				p.rotVel = Range(-3.0f, 3.0f);
				p.life = Range(0.3f, 0.55f);
				p.birth = now;
				SetCol(p, e.tone.hot, 0.85f * a, e.tone.cool, 0.0f);
				p.kind = Particle_Ember;
				p.flags = ParticleFlag_Additive;
				Push(p);
			}
		}
		for (float n = Tick(e.acc[4], 2.5f * density * a, dt); n > 0.0f; n -= 1.0f)
		{
			Particle p;
			SetPos(p, fist + kUp * (0.14f * b.H) + RandDir() * (0.03f * b.H));
			SetVel(p, V3{ Range(-0.2f, 0.2f), Range(-0.2f, 0.2f), Range(0.8f, 1.5f) } * b.s);
			p.gravity = -0.2f;
			p.drag = 0.5f;
			p.size = 0.15f * b.s;
			p.sizeEnd = Range(0.5f, 0.8f) * b.s;
			p.rot = Range(0.0f, kTwoPi);
			p.rotVel = Range(-0.5f, 0.5f);
			p.life = Range(1.2f, 2.0f);
			p.birth = now;
			SetCol(p, 0.12f, 0.11f, 0.1f, 0.25f * a, 0.0f);
			p.kind = Particle_Smoke;
			Push(p);
		}
	}
}

void EmitArcs(Entry& e, const Body& b, float a, float dt, float now, float density, std::vector<FxInstance>& out)
{
	V3 pairs[12][2];
	int np = 0;
	for (int k = 0; k < 2; ++k)
	{
		pairs[np][0] = b.shoulder[k]; pairs[np][1] = b.elbow[k]; ++np;
		pairs[np][0] = b.elbow[k]; pairs[np][1] = b.hand[k]; ++np;
		pairs[np][0] = b.hip[k]; pairs[np][1] = b.knee[k]; ++np;
		pairs[np][0] = b.knee[k]; pairs[np][1] = b.foot[k]; ++np;
	}
	pairs[np][0] = b.shoulder[0]; pairs[np][1] = b.shoulder[1]; ++np;
	pairs[np][0] = b.pelvis; pairs[np][1] = b.neck; ++np;
	pairs[np][0] = b.hand[0]; pairs[np][1] = b.chest; ++np;
	pairs[np][0] = b.hand[1]; pairs[np][1] = b.chest; ++np;

	const uint32_t tick = static_cast<uint32_t>(now * 12.0f);
	uint32_t rng = Hash(e.seed ^ (tick * 0x27d4eb2du));
	auto next = [&rng]() {
		rng = Hash(rng + 0x632BE5ABu);
		return static_cast<float>(rng & 0xFFFFFF) / static_cast<float>(0x1000000);
	};
	const bool high = FxQuality() >= FxQuality_High;
	const int levels = high ? 4 : 3;
	const int arcs = (high ? 3 : 2) + static_cast<int>(next() * 2.99f);
	const float coreW = std::clamp(0.006f * b.H, 0.015f, 0.3f);
	const float glowW = std::clamp(0.04f * b.H, 0.08f, 1.5f);
	std::vector<V3> pts;
	std::vector<V3> twig;
	for (int i = 0; i < arcs; ++i)
	{
		const int pick = static_cast<int>(next() * static_cast<float>(np)) % np;
		const V3 p0 = pairs[pick][0];
		const V3 p1 = pairs[pick][1];
		if (Length(p1 - p0) < 0.01f)
			continue;
		const float flick = next() < 0.2f ? 0.3f : 0.75f + 0.25f * next();
		uint32_t pr = rng;
		BoltPath(p0, p1, levels, 0.17f, pr, pts);
		BoltStrip(pts, e.tone.hot, e.tone.cool, a * flick, coreW, glowW, out);
		if (pts.size() > 4 && next() < 0.55f)
		{
			const size_t at = 1 + static_cast<size_t>(next() * static_cast<float>(pts.size() - 3));
			const float reach = Length(p1 - p0) * (0.3f + 0.3f * next());
			const V3 dir = Normalize(RandDir() + Normalize(p1 - p0, kUp) * 0.5f, kUp);
			BoltPath(pts[at], pts[at] + dir * reach, levels - 1, 0.2f, pr, twig);
			BoltStrip(twig, e.tone.hot, e.tone.cool, a * flick * 0.55f, coreW * 0.6f, glowW * 0.55f, out);
		}
		rng ^= pr;
	}

	for (float n = Tick(e.acc[0], 36.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const int pick = static_cast<int>(Rnd() * static_cast<float>(np)) % np;
		Particle p;
		SetPos(p, Lerp(pairs[pick][0], pairs[pick][1], Rnd()) + RandDir() * (0.02f * b.H));
		SetVel(p, RandDir() * (Range(2.0f, 6.0f) * b.s));
		p.gravity = 10.0f * b.s;
		p.drag = 1.4f;
		p.size = Range(0.025f, 0.05f) * b.s;
		p.sizeEnd = p.size * 0.4f;
		p.life = Range(0.25f, 0.5f);
		p.birth = now;
		p.groundZ = b.floor;
		const float white[3] = { std::min(1.0f, e.tone.hot[0] + 0.3f), std::min(1.0f, e.tone.hot[1] + 0.3f),
			std::min(1.0f, e.tone.hot[2] + 0.3f) };
		SetCol(p, white, 1.0f, e.tone.cool, 0.0f);
		p.kind = Particle_Spark;
		p.flags = ParticleFlag_Streak | ParticleFlag_Additive;
		Push(p);
	}
}

float ChainLength(const BoneChain& c)
{
	float len = 0.0f;
	for (size_t i = 1; i < c.pts.size(); ++i)
		len += Length(ToV3(c.pts[i]) - ToV3(c.pts[i - 1]));
	return len;
}

const BoneChain* RandomLimb(const Body& b, V3& p, V3& t, float& r)
{
	float total = 0.0f;
	for (const BoneChain& c : b.chains)
		if (c.pts.size() >= 2)
			total += std::max(ChainLength(c), 0.05f * b.H);
	if (total <= 0.0f)
		return nullptr;
	float pick = Rnd() * total;
	const BoneChain* chosen = nullptr;
	for (const BoneChain& c : b.chains)
	{
		if (c.pts.size() < 2)
			continue;
		chosen = &c;
		pick -= std::max(ChainLength(c), 0.05f * b.H);
		if (pick <= 0.0f)
			break;
	}
	if (!chosen)
		return nullptr;
	const ChainPt cp = ChainAt(*chosen, Rnd());
	p = cp.p;
	t = cp.t;
	r = cp.r;
	return chosen;
}

float FrostLevel(const Entry& e, float now)
{
	return e.frostReach * Smooth(GrowOf(e, now, 3.0f));
}

void EmitFrost(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const float level = FrostLevel(e, now);
	for (float n = Tick(e.acc[0], 10.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		if ((p.z - b.floor) / b.H > level)
			continue;
		Particle q;
		SetPos(q, p + RandDir() * (r * 1.3f));
		SetVel(q, V3{ Range(-0.1f, 0.1f), Range(-0.1f, 0.1f), Range(0.0f, 0.2f) });
		q.drag = 1.0f;
		q.size = Range(0.04f, 0.08f) * b.s;
		q.sizeEnd = 0.0f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-3.0f, 3.0f);
		q.life = Range(0.3f, 0.7f);
		q.birth = now;
		SetCol(q, 0.9f, 0.97f, 1.0f, 1.0f, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
	for (float n = Tick(e.acc[1], 5.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const int k = Rnd() < 0.5f ? 0 : 1;
		const float ang = Range(0.0f, kTwoPi);
		const V3 dir = { std::cos(ang), std::sin(ang), 0.0f };
		Particle q;
		SetPos(q, V3{ b.foot[k].x, b.foot[k].y, b.floor + 0.05f * b.s } + dir * (Range(0.0f, 0.15f) * b.H));
		SetVel(q, dir * (0.3f * b.s) + kUp * (0.05f * b.s));
		q.gravity = 0.02f;
		q.drag = 0.4f;
		q.groundZ = b.floor;
		q.size = 0.3f * b.s;
		q.sizeEnd = Range(1.1f, 1.5f) * b.s;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-0.3f, 0.3f);
		q.life = Range(2.0f, 3.2f);
		q.birth = now;
		SetCol(q, 0.76f, 0.88f, 1.0f, 0.22f * a * std::max(level, 0.3f), 0.0f);
		q.kind = Particle_Smoke;
		Push(q);
	}
}

void EmitShadow(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	for (float n = Tick(e.acc[0], 40.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		V3 nn, bn;
		Frame(t, b.fwd, nn, bn);
		const float th = Range(0.0f, kTwoPi) + now * 2.5f;
		const V3 radial = nn * std::cos(th) + bn * std::sin(th);
		const V3 curl = bn * std::cos(th) - nn * std::sin(th);
		Particle q;
		SetPos(q, p + radial * (r * 1.25f));
		SetVel(q, curl * (1.5f * b.s) + t * (0.6f * b.s) + kUp * (0.3f * b.s));
		q.drag = 1.0f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-2.0f, 2.0f);
		q.life = Range(0.7f, 1.3f);
		q.birth = now;
		if (Rnd() < 0.2f)
		{
			q.size = 0.15f * b.s;
			q.sizeEnd = 0.05f * b.s;
			SetCol(q, e.tone.hot, 0.35f * a, e.tone.cool, 0.0f);
			q.kind = Particle_Wisp;
			q.flags = ParticleFlag_Additive;
		}
		else
		{
			q.size = 0.12f * b.s;
			q.sizeEnd = 0.45f * b.s;
			SetCol(q, 0.05f, 0.02f, 0.07f, 0.55f * a, 0.0f);
			q.kind = Particle_Smoke;
		}
		Push(q);
	}
	const V3 mid = { b.center.x, b.center.y, b.floor };
	for (float n = Tick(e.acc[1], 3.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const float ang = Range(0.0f, kTwoPi);
		Particle q;
		SetPos(q, mid + V3{ std::cos(ang), std::sin(ang), 0.0f } * (Range(0.0f, 0.18f) * b.H) + kUp * 0.02f);
		q.groundZ = b.floor;
		q.size = 0.35f * b.H;
		q.sizeEnd = 0.55f * b.H;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-0.3f, 0.3f);
		q.life = 2.2f;
		q.birth = now;
		SetCol(q, 0.02f, 0.01f, 0.03f, 0.7f * a, 0.0f);
		q.kind = Particle_Smoke;
		q.flags = ParticleFlag_Flat;
		Push(q);
	}
	for (float n = Tick(e.acc[2], 6.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const float ang = Range(0.0f, kTwoPi);
		Particle q;
		SetPos(q, mid + V3{ std::cos(ang), std::sin(ang), 0.0f } * (Range(0.05f, 0.25f) * b.H) + kUp * 0.05f);
		SetVel(q, V3{ 0.0f, 0.0f, Range(0.4f, 0.9f) * b.s });
		q.drag = 0.6f;
		q.size = 0.2f * b.s;
		q.sizeEnd = 0.7f * b.s;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-1.0f, 1.0f);
		q.life = Range(1.2f, 2.0f);
		q.birth = now;
		SetCol(q, 0.04f, 0.02f, 0.06f, 0.4f * a, 0.0f);
		q.kind = Particle_Smoke;
		Push(q);
	}
}

void RuneAt(const V3& at, float radius, float width, const Entry& e, float a, int sides, bool flat, float spin,
	std::vector<FxInstance>& out)
{
	FxInstance r = {};
	r.form = FxForm_Rune;
	r.pos[0] = at.x;
	r.pos[1] = at.y;
	r.pos[2] = flat ? at.z - 0.12f : at.z;
	r.radius = radius;
	r.speed = spin;
	r.width = width;
	r.flags = FxFlag_Additive;
	r.p0 = static_cast<float>(sides);
	r.p1 = 2.0f;
	r.p2 = 12.0f;
	r.p3 = flat ? 0.0f : 1.0f;
	r.segments = 52u + static_cast<uint32_t>(sides) + 12u;
	std::copy(e.tone.hot, e.tone.hot + 3, r.rgba);
	r.rgba[3] = 0.85f * a;
	std::copy(e.tone.cool, e.tone.cool + 3, r.rgba2);
	r.rgba2[3] = 0.6f * a;
	out.push_back(r);
	++s_instUsed;
}

void RingAt(const V3& at, float radius, float width, float tilt, float spin, const Entry& e, float a,
	std::vector<FxInstance>& out)
{
	FxInstance r = {};
	r.form = FxForm_Ring;
	r.pos[0] = at.x;
	r.pos[1] = at.y;
	r.pos[2] = at.z;
	r.radius = radius;
	r.tilt = tilt;
	r.speed = 1.0f;
	r.p1 = spin;
	r.width = width;
	r.segments = 40;
	r.flags = FxFlag_Additive;
	std::copy(e.tone.cool, e.tone.cool + 3, r.rgba);
	r.rgba[3] = 0.7f * a;
	std::copy(e.tone.hot, e.tone.hot + 3, r.rgba2);
	r.rgba2[3] = 0.5f * a;
	out.push_back(r);
	++s_instUsed;
}

void EmitRunes(Entry& e, const Body& b, float a, float dt, float now, float density, std::vector<FxInstance>& out)
{
	const float grow = Smooth(GrowOf(e, now, 0.6f));
	const float w = std::clamp(0.004f * b.H, 0.012f, 0.15f);
	if (Room(out, 9))
	{
		for (int k = 0; k < 2; ++k)
		{
			const float sg = k == 0 ? 1.0f : -1.0f;
			RuneAt(b.elbow[k], std::max(b.armR[k] * 2.4f, 0.04f * b.H) * grow, w, e, a, 5, true, sg, out);
			RuneAt(b.knee[k], std::max(b.legR[k] * 2.2f, 0.05f * b.H) * grow, w, e, a, 6, true, -sg, out);
			RingAt(b.shoulder[k], std::max(b.armR[k] * 2.0f, 0.045f * b.H) * grow, w, 0.45f * sg, 1.3f * sg, e, a, out);
			RingAt(b.hand[k], std::max(b.armR[k] * 1.6f, 0.03f * b.H) * grow, w * 0.8f, -0.35f * sg, -1.8f * sg, e, a, out);
		}
		RuneAt(b.pelvis, std::max(b.spineR * 1.7f, 0.1f * b.H) * grow, w * 1.2f, e, a, 7, true, 0.6f, out);
	}

	const V3 joints[7] = { b.elbow[0], b.elbow[1], b.knee[0], b.knee[1], b.shoulder[0], b.shoulder[1], b.pelvis };
	for (float n = Tick(e.acc[0], 14.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const V3 at = joints[static_cast<int>(Rnd() * 7.0f) % 7];
		Particle q;
		SetPos(q, at + RandDir() * (0.02f * b.H));
		SetVel(q, V3{ 0.0f, 0.0f, Range(0.05f, 0.25f) * b.s });
		q.drag = 1.0f;
		q.size = Range(0.25f, 0.35f) * b.s;
		q.sizeEnd = q.size * 1.4f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-1.0f, 1.0f);
		q.life = Range(0.5f, 0.8f);
		q.birth = now;
		SetCol(q, e.tone.cool, 0.3f * a, e.tone.hot, 0.0f);
		q.kind = Particle_Wisp;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
	for (float n = Tick(e.acc[1], 6.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		const V3 at = joints[static_cast<int>(Rnd() * 7.0f) % 7];
		Particle q;
		SetPos(q, at + RandDir() * (0.05f * b.H));
		SetVel(q, V3{ Range(-0.1f, 0.1f), Range(-0.1f, 0.1f), Range(0.4f, 0.9f) } * b.s);
		q.drag = 0.8f;
		q.size = Range(0.04f, 0.07f) * b.s;
		q.sizeEnd = 0.0f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-2.0f, 2.0f);
		q.life = Range(0.6f, 1.0f);
		q.birth = now;
		SetCol(q, e.tone.hot, 1.0f * a, e.tone.cool, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
}

void EmitToxic(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const V3 sites[3] = { b.tip[0], b.tip[1], b.chin };
	const float g = 32.0f * b.s;
	for (int i = 0; i < 3; ++i)
	{
		for (float n = Tick(e.acc[i], 1.4f * std::max(density, 0.5f) * a, dt); n > 0.0f; n -= 1.0f)
		{
			const V3 at = sites[i] + V3{ Range(-0.01f, 0.01f), Range(-0.01f, 0.01f), -0.01f } * b.H;
			const float form = 0.5f;
			Particle d;
			SetPos(d, at);
			d.size = 0.01f * b.s;
			d.sizeEnd = 0.05f * b.s;
			d.life = form;
			d.birth = now;
			SetCol(d, e.tone.hot, 0.9f, e.tone.hot, 0.95f);
			d.kind = Particle_Ember;
			Push(d);

			const float h = std::max(at.z - b.floor, 0.05f);
			const float v0 = 0.5f * b.s;
			const float fall = (-v0 + std::sqrt(v0 * v0 + 2.0f * g * h)) / g;
			Particle f;
			SetPos(f, at);
			SetVel(f, V3{ 0.0f, 0.0f, -v0 });
			f.gravity = g;
			f.drag = 0.0f;
			f.groundZ = b.floor;
			f.size = 0.045f * b.s;
			f.sizeEnd = 0.04f * b.s;
			f.life = fall + 0.03f;
			f.birth = now + form;
			SetCol(f, e.tone.hot, 0.95f, e.tone.cool, 0.9f);
			f.kind = Particle_Spark;
			f.flags = ParticleFlag_Streak;
			Push(f);

			const float landAt = now + form + fall;
			Particle s;
			SetPos(s, V3{ at.x, at.y, b.floor + 0.01f });
			s.groundZ = b.floor;
			s.size = 0.04f * b.s;
			s.sizeEnd = Range(0.3f, 0.45f) * b.s;
			s.rot = Range(0.0f, kTwoPi);
			s.life = 1.4f;
			s.birth = landAt;
			SetCol(s, e.tone.cool, 0.8f, e.tone.cool, 0.0f);
			s.kind = Particle_Dust;
			s.flags = ParticleFlag_Flat;
			Push(s);

			for (int j = 0; j < 3; ++j)
			{
				const float ang = Range(0.0f, kTwoPi);
				Particle sp;
				SetPos(sp, V3{ at.x, at.y, b.floor + 0.02f });
				SetVel(sp, V3{ std::cos(ang) * 1.2f, std::sin(ang) * 1.2f, Range(1.2f, 2.2f) } * b.s);
				sp.gravity = 20.0f * b.s;
				sp.groundZ = b.floor;
				sp.size = 0.02f * b.s;
				sp.sizeEnd = 0.015f * b.s;
				sp.life = 0.35f;
				sp.birth = landAt;
				SetCol(sp, e.tone.hot, 0.9f, e.tone.cool, 0.0f);
				sp.kind = Particle_Spark;
				Push(sp);
			}
		}
	}
	for (float n = Tick(e.acc[3], 4.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		Particle m;
		SetPos(m, Lerp(b.pelvis, b.head, Rnd()) + RandDir() * (b.spineR * 1.4f));
		SetVel(m, V3{ Range(-0.15f, 0.15f), Range(-0.15f, 0.15f), Range(0.2f, 0.45f) } * b.s);
		m.drag = 0.4f;
		m.size = 0.3f * b.s;
		m.sizeEnd = Range(1.0f, 1.3f) * b.s;
		m.rot = Range(0.0f, kTwoPi);
		m.rotVel = Range(-0.4f, 0.4f);
		m.life = Range(2.0f, 3.0f);
		m.birth = now;
		const float c[3] = { e.tone.cool[0] * 0.8f + 0.15f, e.tone.cool[1] * 0.8f + 0.15f, e.tone.cool[2] * 0.8f + 0.1f };
		SetCol(m, c, 0.18f * a, c, 0.0f);
		m.kind = Particle_Smoke;
		Push(m);
	}
}

V3 CasterHand(PlayerClient* caster, std::vector<BoneChain>& scratch)
{
	if (SpawnBoneChains(caster, scratch) || SpawnCapsuleChains(caster, scratch))
	{
		for (const BoneChain& c : scratch)
			if (c.kind == BoneChainKind::ArmRight && c.pts.size() >= 2)
				return ChainAt(c, 0.9f).p;
		for (const BoneChain& c : scratch)
			if (c.kind == BoneChainKind::ArmLeft && c.pts.size() >= 2)
				return ChainAt(c, 0.9f).p;
	}
	return { caster->X, caster->Y, caster->Z + SpawnHeight(caster) * 0.1f };
}

void EmitSiphon(Entry& e, const Body& b, float a, float dt, float now, float density, std::vector<BoneChain>& scratch)
{
	PlayerClient* caster = e.casterId > 0 && e.casterId != e.spawnId ? GetSpawnByID(static_cast<uint32_t>(e.casterId)) : nullptr;
	const V3 src = b.chest + b.fwd * (b.spineR * 0.8f);
	bool linked = false;
	V3 dst = src + kUp * (0.4f * b.H);
	if (caster)
	{
		dst = CasterHand(caster, scratch);
		linked = Length(dst - src) < 250.0f;
		if (!linked)
			dst = src + kUp * (0.4f * b.H);
	}
	const float span = Length(dst - src);
	for (float n = Tick(e.acc[0], 40.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		Particle q;
		const V3 from = src + RandDir() * (b.spineR * 0.5f);
		SetPos(q, from);
		q.life = linked ? std::clamp(span / (12.0f * b.s), 0.45f, 1.4f) * Range(0.85f, 1.15f) : Range(0.6f, 1.0f);
		const float g = Range(-6.0f, 6.0f) * b.s;
		q.gravity = g;
		q.drag = 0.0f;
		const V3 v = (dst - from) * (1.0f / q.life) + kUp * (0.5f * g * q.life);
		SetVel(q, linked ? v : V3{ Range(-0.3f, 0.3f), Range(-0.3f, 0.3f), Range(0.6f, 1.2f) } * b.s);
		if (!linked)
			q.gravity = -0.3f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-3.0f, 3.0f);
		q.birth = now;
		if (Rnd() < 0.3f)
		{
			q.size = 0.05f * b.s;
			q.sizeEnd = 0.035f * b.s;
			SetCol(q, 0.45f, 0.02f, 0.03f, 0.9f * a, 0.6f * a);
			q.kind = Particle_Ember;
			q.flags = ParticleFlag_Streak;
		}
		else
		{
			q.size = Range(0.15f, 0.22f) * b.s;
			q.sizeEnd = 0.07f * b.s;
			SetCol(q, e.tone.hot, 0.75f * a, e.tone.cool, 0.0f);
			q.kind = Particle_Wisp;
			q.flags = ParticleFlag_Additive;
		}
		Push(q);
	}
	for (float n = Tick(e.acc[1], 4.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		Particle q;
		SetPos(q, src + RandDir() * (b.spineR * 0.4f));
		SetVel(q, b.fwd * (0.4f * b.s) + RandDir() * (0.2f * b.s));
		q.drag = 0.8f;
		q.size = 0.2f * b.s;
		q.sizeEnd = 0.6f * b.s;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-0.6f, 0.6f);
		q.life = Range(0.9f, 1.4f);
		q.birth = now;
		SetCol(q, 0.35f, 0.02f, 0.03f, 0.3f * a, 0.0f);
		q.kind = Particle_Smoke;
		Push(q);
	}
	if (linked)
		for (float n = Tick(e.acc[2], 7.0f * density * a, dt); n > 0.0f; n -= 1.0f)
		{
			Particle q;
			SetPos(q, dst + RandDir() * (0.02f * b.H));
			q.size = 0.35f * b.s;
			q.sizeEnd = 0.15f * b.s;
			q.rot = Range(0.0f, kTwoPi);
			q.rotVel = Range(-2.0f, 2.0f);
			q.life = 0.4f;
			q.birth = now;
			SetCol(q, e.tone.hot, 0.45f * a, e.tone.cool, 0.0f);
			q.kind = Particle_Wisp;
			q.flags = ParticleFlag_Additive;
			Push(q);
		}
}


void HammerRing(MeshVertex* out, const V3& c, const V3& axis, const V3& e1, float r, float v, bool cap, const V3& capN)
{
	const V3 e2 = Cross(axis, e1);
	for (int k = 0; k < kHamRingVerts; ++k)
	{
		const float ang = kTwoPi * static_cast<float>(k) / static_cast<float>(kHamSides);
		const V3 d = e1 * std::cos(ang) + e2 * std::sin(ang);
		SetV(out[k], c + d * r, cap ? capN : d, static_cast<float>(k) / static_cast<float>(kHamSides), v);
	}
}

void WriteHammer(std::vector<MeshVertex>& verts, const V3& pivot, const V3& d, const V3& a, float L)
{
	const float hz[kHaftRings] = { -0.1f, -0.09f, -0.03f, 0.0f, 0.5f, 0.9f, 0.97f, 1.0f };
	const float hr[kHaftRings] = { 0.0f, 0.06f, 0.06f, 0.032f, 0.032f, 0.036f, 0.05f, 0.05f };
	for (int i = 0; i < kHaftRings; ++i)
		HammerRing(verts.data() + static_cast<size_t>(i) * kHamRingVerts, pivot + d * (hz[i] * L), d, a, hr[i] * L,
			(hz[i] + 0.1f) / 1.1f, i == 0, d * -1.0f);
	const V3 headC = pivot + d * L;
	const float hx[kHeadRings] = { -0.3f, -0.3f, -0.27f, -0.12f, 0.12f, 0.27f, 0.3f, 0.3f };
	const float hrr[kHeadRings] = { 0.0f, 0.15f, 0.17f, 0.155f, 0.155f, 0.17f, 0.15f, 0.0f };
	for (int i = 0; i < kHeadRings; ++i)
	{
		const bool cap = i == 0 || i == kHeadRings - 1;
		HammerRing(verts.data() + kHeadBase + static_cast<size_t>(i) * kHamRingVerts, headC + a * (hx[i] * L), a, d,
			hrr[i] * L, (hx[i] + 0.3f) / 0.6f, cap, i == 0 ? a * -1.0f : a);
	}
}

V3 HeadTop(const Body& b)
{
	return b.spine ? ToV3(b.spine->pts.back()) : b.head + kUp * (0.08f * b.H);
}

V3 SwingDir(const Body& b, const V3& at)
{
	V3 cam;
	if (!CameraPos(cam))
		return b.fwd;
	const V3 view = Flat(at - cam);
	return Normalize(Cross(Normalize(view, b.fwd), kUp), b.fwd);
}

constexpr float kSmiteImpact = 0.5f;

bool BuildHammer(Entry& e, const Body& b, float now, std::vector<MeshVertex>& verts, MeshDraw& draw)
{
	const float t = now - e.start;
	if (t > 1.1f || t < 0.0f)
		return false;
	verts.resize(kHammerVerts);
	const float L = std::clamp(0.5f * b.H, 1.5f, 30.0f);
	const V3 top = HeadTop(b);
	const V3 sw = SwingDir(b, top);
	const float cocked = -0.7f;
	float th = cocked;
	float dissolve = 0.0f;
	float rise = 0.0f;
	if (t < 0.25f)
		dissolve = 1.0f - t / 0.25f;
	else if (t < kSmiteImpact)
	{
		const float x = (t - 0.25f) / 0.25f;
		th = cocked + (kPi * 0.5f - cocked) * x * x;
	}
	else
	{
		const float k = Clamp01((t - kSmiteImpact) / 0.2f);
		th = kPi * 0.5f - 0.12f * std::sin(kPi * k);
		if (t > 0.7f)
		{
			dissolve = Clamp01((t - 0.7f) / 0.4f);
			rise = (t - 0.7f) * 0.3f * b.H;
		}
	}
	const V3 d = kUp * std::cos(th) + sw * std::sin(th);
	const V3 a = sw * std::cos(th) - kUp * std::sin(th);
	const V3 pivot = top + kUp * (0.3f * L + rise) - sw * L;
	WriteHammer(verts, pivot, d, a, L);

	draw = MeshDraw{};
	draw.vertCount = kHammerVerts;
	draw.alpha = 1.0f;
	draw.dissolve = dissolve;
	for (int c = 0; c < 3; ++c)
	{
		draw.tint[c] = 0.6f + 0.4f * e.tone.hot[c];
		draw.glow[c] = e.tone.hot[c];
	}
	draw.tint[3] = 1.0f;
	const float flash = t >= kSmiteImpact ? 1.0f - Clamp01((t - kSmiteImpact) / 0.25f) : 0.0f;
	draw.glow[3] = 0.55f + 1.2f * flash;
	return true;
}

void RootBurst(const V3& at, const Body& b, float birth, float density)
{
	for (int i = 0; i < static_cast<int>(10.0f * density) + 2; ++i)
	{
		const float ang = Range(0.0f, kTwoPi);
		Particle p;
		SetPos(p, at + V3{ std::cos(ang), std::sin(ang), 0.0f } * (0.03f * b.H) + kUp * 0.05f);
		SetVel(p, V3{ std::cos(ang) * Range(0.8f, 2.5f), std::sin(ang) * Range(0.8f, 2.5f), Range(2.5f, 6.0f) } * b.s);
		p.gravity = 28.0f * b.s;
		p.drag = 0.4f;
		p.bounce = 0.3f;
		p.groundZ = b.floor;
		p.size = Range(0.06f, 0.16f) * b.s;
		p.sizeEnd = p.size * 0.9f;
		p.rot = Range(0.0f, kTwoPi);
		p.rotVel = Range(-7.0f, 7.0f);
		p.life = Range(1.2f, 2.0f);
		p.birth = birth;
		const float shade = Range(0.75f, 1.1f);
		SetCol(p, 0.42f * shade, 0.31f * shade, 0.2f * shade, 1.0f, 0.0f);
		p.kind = i % 3 == 0 ? Particle_Pebble : Particle_Dirt;
		p.flags = ParticleFlag_Bounce;
		Push(p);
	}
	for (int i = 0; i < static_cast<int>(4.0f * density) + 1; ++i)
	{
		Particle p;
		SetPos(p, at + RandDir() * (0.04f * b.H) + kUp * 0.1f);
		SetVel(p, V3{ Range(-0.4f, 0.4f), Range(-0.4f, 0.4f), Range(0.4f, 1.0f) } * b.s);
		p.gravity = -0.15f;
		p.drag = 0.8f;
		p.size = 0.3f * b.s;
		p.sizeEnd = Range(1.0f, 1.6f) * b.s;
		p.rot = Range(0.0f, kTwoPi);
		p.rotVel = Range(-0.6f, 0.6f);
		p.life = Range(1.4f, 2.2f);
		p.birth = birth;
		SetCol(p, 0.5f, 0.42f, 0.33f, 0.35f, 0.0f);
		p.kind = Particle_Dust;
		Push(p);
	}
}

void Stroke(const V3& p0, const V3& p1, const float rgb[3], float alpha, float width, std::vector<FxInstance>& out)
{
	FxInstance s = {};
	s.form = FxForm_Segment;
	s.segments = 1;
	s.speed = 1.0f;
	s.flags = FxFlag_Additive;
	s.pos[0] = p0.x; s.pos[1] = p0.y; s.pos[2] = p0.z;
	s.pos2[0] = p1.x; s.pos2[1] = p1.y; s.pos2[2] = p1.z;
	s.width = width;
	std::copy(rgb, rgb + 3, s.rgba);
	s.rgba[3] = alpha;
	out.push_back(s);
	++s_instUsed;
}

void GlyphAt(const V3& at, uint32_t glyph, float size, float width, const float c0[3], const float c1[3], float alpha,
	std::vector<FxInstance>& out)
{
	FxInstance g = {};
	g.form = FxForm_Glyph;
	g.pos[0] = at.x; g.pos[1] = at.y; g.pos[2] = at.z;
	g.speed = 1.0f;
	g.width = width;
	g.flags = FxFlag_Additive;
	g.p0 = static_cast<float>(glyph);
	g.p1 = 0.0f;
	g.p2 = 1.0f;
	g.p3 = 0.0f;
	g.p4 = size;
	g.p5 = 0.0f;
	g.segments = std::max(GlyphSegments(glyph), 1u);
	std::copy(c0, c0 + 3, g.rgba);
	g.rgba[3] = alpha;
	std::copy(c1, c1 + 3, g.rgba2);
	g.rgba2[3] = alpha * 0.8f;
	out.push_back(g);
	++s_instUsed;
}

uint32_t VineSeed(int spawnId, uint32_t salt)
{
	return Hash(static_cast<uint32_t>(spawnId) * 2246822519u ^ salt);
}

void EmitBriar(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const float grow = Clamp01((now - e.start) / 1.6f);
	VineDesc v;
	v.spawnId = e.spawnId;
	v.growth = std::max(grow, 0.02f);
	v.wither = 1.0f - FadeOf(e, now);
	v.tint[0] = 1.0f;
	v.tint[1] = 1.0f;
	v.tint[2] = 1.0f;
	v.tint[3] = 1.0f;
	std::copy(e.tone.cool, e.tone.cool + 3, v.glow);
	v.glow[3] = 0.12f * a;
	v.thorns = true;
	v.flowers = true;
	v.charred = false;
	v.roots = false;
	v.seed = VineSeed(e.spawnId, 0x3B21A9C7u);
	SubmitVine(v);

	for (float n = Tick(e.acc[0], 7.0f * density * a * grow, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		Particle q;
		SetPos(q, p + RandDir() * (r * 1.3f));
		SetVel(q, V3{ Range(-0.5f, 0.5f), Range(-0.5f, 0.5f), Range(-0.2f, 0.3f) } * b.s);
		q.gravity = 0.9f * b.s;
		q.drag = 2.2f;
		q.size = Range(0.04f, 0.07f) * b.s;
		q.sizeEnd = q.size;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-4.0f, 4.0f);
		q.life = Range(1.8f, 3.0f);
		q.birth = now;
		q.groundZ = b.floor;
		const bool petal = Rand(e.seed, 77u, static_cast<uint32_t>(now * 1000.0f)) < 0.3f;
		if (petal)
			SetCol(q, 1.00f, 0.78f, 0.86f, a, 0.0f);
		else
			SetCol(q, 0.34f, 0.62f, 0.18f, a, 0.0f);
		q.kind = Particle_Shard;
		q.flags = ParticleFlag_Bounce;
		Push(q);
	}
	for (float n = Tick(e.acc[1], 10.0f * density * a * grow, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		Particle q;
		SetPos(q, p + RandDir() * (r * 1.6f));
		SetVel(q, V3{ Range(-0.15f, 0.15f), Range(-0.15f, 0.15f), Range(0.15f, 0.5f) } * b.s);
		q.drag = 0.8f;
		q.size = Range(0.015f, 0.03f) * b.s;
		q.sizeEnd = q.size * 0.5f;
		q.life = Range(1.2f, 2.2f);
		q.birth = now;
		SetCol(q, 0.95f, 1.00f, 0.55f, 0.7f * a, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
}

void EmitThorns(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const float grow = Clamp01((now - e.start) / 1.2f);
	VineDesc v;
	v.spawnId = e.spawnId;
	v.growth = std::max(grow, 0.02f);
	v.wither = 1.0f - FadeOf(e, now);
	v.tint[0] = 0.62f;
	v.tint[1] = 0.56f;
	v.tint[2] = 0.52f;
	v.tint[3] = 1.0f;
	std::copy(e.tone.cool, e.tone.cool + 3, v.glow);
	v.glow[3] = 0.55f * a;
	v.thorns = true;
	v.flowers = false;
	v.charred = true;
	v.roots = false;
	v.seed = VineSeed(e.spawnId, 0x7A0F11E5u);
	SubmitVine(v);

	for (float n = Tick(e.acc[0], 28.0f * density * a * grow, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		Particle q;
		SetPos(q, p + RandDir() * (r * 1.25f));
		SetVel(q, V3{ Range(-0.4f, 0.4f), Range(-0.4f, 0.4f), Range(1.2f, 3.0f) } * b.s);
		q.gravity = -0.8f * b.s;
		q.drag = 0.9f;
		q.size = Range(0.025f, 0.055f) * b.s;
		q.sizeEnd = q.size * 0.3f;
		q.life = Range(0.5f, 1.1f);
		q.birth = now;
		SetCol(q, e.tone.hot, 1.0f, e.tone.cool, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive | ParticleFlag_Streak;
		Push(q);
	}
	for (float n = Tick(e.acc[1], 16.0f * density * a * grow, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		Particle q;
		SetPos(q, p + RandDir() * (r * 1.2f));
		SetVel(q, V3{ Range(-0.2f, 0.2f), Range(-0.2f, 0.2f), Range(1.0f, 2.0f) } * b.s);
		q.drag = 1.5f;
		q.size = Range(0.09f, 0.15f) * b.s;
		q.sizeEnd = q.size * 0.2f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-3.0f, 3.0f);
		q.life = Range(0.3f, 0.5f);
		q.birth = now;
		SetCol(q, e.tone.hot, 0.8f * a, e.tone.cool, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
	for (float n = Tick(e.acc[2], 3.0f * density * a * grow, dt); n > 0.0f; n -= 1.0f)
	{
		V3 p, t;
		float r;
		if (!RandomLimb(b, p, t, r))
			break;
		Particle q;
		SetPos(q, p + kUp * (r * 1.5f));
		SetVel(q, V3{ Range(-0.2f, 0.2f), Range(-0.2f, 0.2f), Range(0.6f, 1.2f) } * b.s);
		q.gravity = -0.2f;
		q.drag = 0.5f;
		q.size = 0.15f * b.s;
		q.sizeEnd = 0.6f * b.s;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-0.5f, 0.5f);
		q.life = Range(1.2f, 2.0f);
		q.birth = now;
		SetCol(q, 0.1f, 0.09f, 0.08f, 0.22f * a, 0.0f);
		q.kind = Particle_Smoke;
		Push(q);
	}

	if (grow < 0.4f || !RealFormsFireAvailable())
		return;
	const bool fireTone = LooksLikeFire(e.tone.hot) || LooksLikeFire(e.tone.cool);
	const int side = static_cast<int>(e.seed & 1u);
	const BoneChain* sites[2] = { b.arm[side], b.leg[1 - side] };
	for (int i = 0; i < 2 && s_volumesUsed < kVolumeBudget; ++i)
	{
		if (!sites[i])
			continue;
		const ChainPt cp = ChainAt(*sites[i], 0.55f);
		V3 n, bn;
		Frame(cp.t, b.fwd, n, bn);
		const float ang = Rand(e.seed, 41u, static_cast<uint32_t>(i)) * kTwoPi;
		const V3 at = cp.p + (n * std::cos(ang) + bn * std::sin(ang)) * (cp.r * 1.25f) - kUp * (0.01f * b.H);
		VolumeDesc d;
		d.pos[0] = at.x; d.pos[1] = at.y; d.pos[2] = at.z;
		d.radius = std::clamp(0.022f * b.H, 0.08f, 0.7f);
		d.height = std::clamp(0.06f * b.H, 0.2f, 1.8f);
		d.intensity = 0.75f * a * Smooth((grow - 0.4f) / 0.3f);
		std::copy(e.tone.hot, e.tone.hot + 3, d.rgbaHot);
		d.rgbaHot[3] = 1.0f;
		std::copy(e.tone.cool, e.tone.cool + 3, d.rgbaCool);
		d.rgbaCool[3] = 1.0f;
		d.seed = static_cast<float>(e.seed % 991u) * 0.53f + static_cast<float>(i) * 7.7f;
		d.kind = fireTone ? Volume_Fire : Volume_Plasma;
		if (SubmitVolume(d))
			++s_volumesUsed;
	}
}

void EmitRoots(Entry& e, const Body& b, float a, float dt, float now, float density)
{
	const float grow = Clamp01((now - e.start) / 1.8f);
	VineDesc v;
	v.spawnId = e.spawnId;
	v.growth = std::max(grow, 0.02f);
	v.wither = 1.0f - FadeOf(e, now);
	v.tint[0] = 0.95f;
	v.tint[1] = 0.9f;
	v.tint[2] = 0.85f;
	v.tint[3] = 1.0f;
	std::copy(e.tone.cool, e.tone.cool + 3, v.glow);
	v.glow[3] = 0.05f * a;
	v.thorns = false;
	v.flowers = false;
	v.charred = false;
	v.roots = true;
	v.reach = e.snareOnly ? 0.55f : 1.3f;
	v.seed = VineSeed(e.spawnId, 0x2007C0DEu);
	SubmitVine(v);

	if (!e.burst)
	{
		e.burst = true;
		for (int k = 0; k < 2; ++k)
			for (int j = 0; j < 3; ++j)
			{
				const uint32_t key = static_cast<uint32_t>(k * 8 + j);
				const float ang = Rand(e.seed, key, 3u) * kTwoPi;
				const float dist = (0.1f + 0.12f * Rand(e.seed, key, 4u)) * b.H;
				const V3 at = { b.foot[k].x + std::cos(ang) * dist, b.foot[k].y + std::sin(ang) * dist, b.floor };
				RootBurst(at, b, now + 0.15f * static_cast<float>(j) + 0.1f * static_cast<float>(k), density);
			}
	}
	if (grow < 1.0f)
		for (float n = Tick(e.acc[0], 4.0f * density * a, dt); n > 0.0f; n -= 1.0f)
		{
			const int k = Rnd() < 0.5f ? 0 : 1;
			const float ang = Range(0.0f, kTwoPi);
			Particle p;
			SetPos(p, V3{ b.foot[k].x, b.foot[k].y, b.floor + 0.05f } + V3{ std::cos(ang), std::sin(ang), 0.0f } * (Range(0.05f, 0.2f) * b.H));
			SetVel(p, V3{ Range(-0.3f, 0.3f), Range(-0.3f, 0.3f), Range(0.3f, 0.8f) } * b.s);
			p.drag = 0.8f;
			p.size = 0.25f * b.s;
			p.sizeEnd = 0.9f * b.s;
			p.rot = Range(0.0f, kTwoPi);
			p.rotVel = Range(-0.6f, 0.6f);
			p.life = Range(1.2f, 1.8f);
			p.birth = now;
			SetCol(p, 0.45f, 0.38f, 0.3f, 0.3f * a, 0.0f);
			p.kind = Particle_Dust;
			Push(p);
		}
}

void EmitSmite(Entry& e, const Body& b, float a, float dt, float now, float density, std::vector<FxInstance>& out)
{
	const float t = now - e.start;
	const V3 top = HeadTop(b);
	const float white[3] = { std::min(1.0f, 0.6f + 0.4f * e.tone.hot[0]), std::min(1.0f, 0.6f + 0.4f * e.tone.hot[1]),
		std::min(1.0f, 0.6f + 0.4f * e.tone.hot[2]) };

	if (t >= kSmiteImpact && !e.burst)
	{
		e.burst = true;
		for (int i = 0; i < 3; ++i)
		{
			Particle q;
			SetPos(q, top + RandDir() * (0.02f * b.H));
			q.size = 0.3f * b.H;
			q.sizeEnd = 0.55f * b.H;
			q.rot = Range(0.0f, kTwoPi);
			q.life = 0.25f;
			q.birth = now;
			SetCol(q, white, 0.9f, e.tone.hot, 0.0f);
			q.kind = Particle_Wisp;
			q.flags = ParticleFlag_Additive;
			Push(q);
		}
		for (int i = 0; i < static_cast<int>(40.0f * density) + 8; ++i)
		{
			const float ang = Range(0.0f, kTwoPi);
			Particle q;
			SetPos(q, top);
			SetVel(q, V3{ std::cos(ang) * Range(3.0f, 9.0f), std::sin(ang) * Range(3.0f, 9.0f), Range(1.0f, 7.0f) } * b.s);
			q.gravity = 14.0f * b.s;
			q.drag = 1.2f;
			q.groundZ = b.floor;
			q.size = Range(0.03f, 0.06f) * b.s;
			q.sizeEnd = q.size * 0.4f;
			q.life = Range(0.35f, 0.7f);
			q.birth = now;
			SetCol(q, white, 1.0f, e.tone.cool, 0.0f);
			q.kind = Particle_Spark;
			q.flags = ParticleFlag_Streak | ParticleFlag_Additive;
			Push(q);
		}
	}

	if (t >= kSmiteImpact && t < kSmiteImpact + 0.55f && Room(out, 2))
	{
		const float k = (t - kSmiteImpact) / 0.55f;
		const float ease = 1.0f - (1.0f - k) * (1.0f - k);
		const float fade = (1.0f - k) * (1.0f - k) * a;
		for (int i = 0; i < 2; ++i)
		{
			FxInstance r = {};
			r.form = FxForm_Ring;
			const float z = i == 0 ? top.z - 0.02f * b.H : b.floor + 0.05f;
			r.pos[0] = top.x; r.pos[1] = top.y; r.pos[2] = z;
			r.radius = i == 0 ? (0.05f + 0.5f * ease) * b.H : (0.1f + 0.9f * ease) * b.H;
			r.speed = 1.0f;
			r.width = std::clamp(0.012f * b.H * (1.0f - k) + 0.004f * b.H, 0.02f, 0.4f);
			r.segments = 48;
			r.flags = FxFlag_Additive;
			std::copy(white, white + 3, r.rgba);
			r.rgba[3] = fade * (i == 0 ? 1.0f : 0.6f);
			std::copy(e.tone.cool, e.tone.cool + 3, r.rgba2);
			r.rgba2[3] = fade * 0.7f;
			out.push_back(r);
			++s_instUsed;
		}
	}

	const float column = Smooth((t - 0.3f) / 0.2f) * (1.0f - Smooth((t - 0.6f) / 0.6f));
	if (column > 0.01f)
	{
		const std::vector<V3> beam = { top, top + kUp * 40.0f };
		BoltStrip(beam, e.tone.hot, e.tone.cool, column * a, std::clamp(0.04f * b.H, 0.06f, 1.2f),
			std::clamp(0.4f * b.H, 0.5f, 10.0f), out);
		for (float n = Tick(e.acc[0], 20.0f * density * column, dt); n > 0.0f; n -= 1.0f)
		{
			const float ang = Range(0.0f, kTwoPi);
			Particle q;
			SetPos(q, top + V3{ std::cos(ang), std::sin(ang), 0.0f } * (Range(0.0f, 0.15f) * b.H) + kUp * Range(0.5f, 12.0f));
			SetVel(q, V3{ 0.0f, 0.0f, -Range(4.0f, 8.0f) * b.s });
			q.drag = 0.2f;
			q.size = Range(0.04f, 0.08f) * b.s;
			q.sizeEnd = 0.0f;
			q.life = Range(0.4f, 0.7f);
			q.birth = now;
			SetCol(q, white, 0.9f * a, e.tone.hot, 0.0f);
			q.kind = Particle_Ember;
			q.flags = ParticleFlag_Additive | ParticleFlag_Streak;
			Push(q);
		}
	}

	if (t > kSmiteImpact + 0.1f)
	{
		const float yellow[3] = { 1.0f, 0.95f, 0.5f };
		const float amber[3] = { 1.0f, 0.8f, 0.2f };
		const float size = std::clamp(0.035f * b.H, 0.08f, 1.2f);
		const float width = std::clamp(0.003f * b.H, 0.01f, 0.1f);
		for (int i = 0; i < 3 && Room(out, 1); ++i)
		{
			const float ang = now * 2.6f + kTwoPi * static_cast<float>(i) / 3.0f;
			const V3 at = top + kUp * (0.07f * b.H + 0.015f * b.H * std::sin(now * 3.0f + static_cast<float>(i)))
				+ V3{ std::cos(ang), std::sin(ang), 0.0f } * (0.13f * b.H);
			GlyphAt(at, Glyph_Star, size, width, yellow, amber, a * (0.7f + 0.3f * std::sin(now * 9.0f + static_cast<float>(i))), out);
		}
		for (float n = Tick(e.acc[1], 6.0f * density * a, dt); n > 0.0f; n -= 1.0f)
		{
			const float ang = Range(0.0f, kTwoPi);
			Particle q;
			SetPos(q, top + kUp * (0.07f * b.H) + V3{ std::cos(ang), std::sin(ang), 0.0f } * (0.13f * b.H));
			q.size = Range(0.04f, 0.07f) * b.s;
			q.sizeEnd = 0.0f;
			q.rot = Range(0.0f, kTwoPi);
			q.rotVel = Range(-4.0f, 4.0f);
			q.life = Range(0.3f, 0.6f);
			q.birth = now;
			SetCol(q, yellow, 1.0f * a, amber, 0.0f);
			q.kind = Particle_Ember;
			q.flags = ParticleFlag_Additive;
			Push(q);
		}
	}
}

void EmitSleep(Entry& e, const Body& b, float a, float dt, float now, float density, std::vector<FxInstance>& out)
{
	const V3 top = HeadTop(b);
	V3 cam;
	const V3 view = CameraPos(cam) ? Normalize(top - cam, b.fwd) : b.fwd;
	const V3 R = Normalize(Cross(view, kUp), AnyPerp(view));
	const V3 U = Normalize(Cross(R, view), kUp);
	const float core[3] = { 0.88f, 0.88f, 1.0f };
	const float glow[3] = { 0.55f, 0.45f, 1.0f };
	const float period = 0.9f;
	const float life = 2.8f;
	const float t = now - e.start;
	const int last = static_cast<int>(std::floor(t / period));
	for (int i = std::max(0, last - 3); i <= last; ++i)
	{
		const float age = t - static_cast<float>(i) * period;
		if (age < 0.0f || age > life || !Room(out, 6))
			continue;
		const float k = age / life;
		const float sz = (0.035f + 0.05f * k) * b.H;
		const float sway = 0.06f * b.H * std::sin(age * 1.6f + static_cast<float>(i) * 1.3f) + (i % 2 == 0 ? 0.04f : -0.02f) * b.H;
		const V3 c = top + kUp * (0.08f * b.H + k * 0.35f * b.H) + R * sway;
		const float alpha = Smooth(age / 0.35f) * std::pow(1.0f - k, 1.5f) * a;
		const float tilt = 0.25f * std::sin(static_cast<float>(i) * 2.1f + age);
		const V3 Rr = R * std::cos(tilt) + U * std::sin(tilt);
		const V3 Ur = U * std::cos(tilt) - R * std::sin(tilt);
		const V3 TL = c - Rr * sz + Ur * sz;
		const V3 TR = c + Rr * sz + Ur * sz;
		const V3 BL = c - Rr * sz - Ur * sz;
		const V3 BR = c + Rr * sz - Ur * sz;
		const V3 strokes[3][2] = { { TL, TR }, { TR, BL }, { BL, BR } };
		for (const auto& st : strokes)
		{
			Stroke(st[0], st[1], glow, 0.35f * alpha, 0.3f * sz, out);
			Stroke(st[0], st[1], core, alpha, 0.07f * sz, out);
		}
	}

	const float phase = Rand(e.seed, 51u, 0u) * kTwoPi;
	const float ang = now * 0.6f + phase;
	const float width = std::clamp(0.004f * b.H, 0.012f, 0.12f);
	if (Room(out, 3))
	{
		const float moonA[3] = { 1.0f, 0.95f, 0.7f };
		const float moonB[3] = { 0.7f, 0.6f, 1.0f };
		const V3 moon = top + kUp * (0.18f * b.H) + V3{ std::cos(ang), std::sin(ang), 0.0f } * (0.22f * b.H);
		GlyphAt(moon, Glyph_Moon, std::clamp(0.055f * b.H, 0.12f, 2.0f), width, moonA, moonB, 0.85f * a, out);
		const float starA[3] = { 1.0f, 1.0f, 0.9f };
		for (int j = 0; j < 2; ++j)
		{
			const float sa = ang + kPi * (0.5f + static_cast<float>(j) * 0.8f);
			const V3 at = top + kUp * (0.12f * b.H + 0.05f * b.H * static_cast<float>(j)) + V3{ std::cos(sa), std::sin(sa), 0.0f } * (0.26f * b.H);
			GlyphAt(at, Glyph_Star, std::clamp(0.02f * b.H, 0.05f, 0.8f), width, starA, moonB,
				0.8f * a * (0.5f + 0.5f * std::sin(now * 5.0f + static_cast<float>(j) * 2.0f)), out);
		}
	}

	for (float n = Tick(e.acc[0], 6.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		Particle q;
		SetPos(q, top + kUp * (0.1f * b.H) + RandDir() * (0.3f * b.H));
		q.size = Range(0.03f, 0.06f) * b.s;
		q.sizeEnd = 0.0f;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-3.0f, 3.0f);
		q.life = Range(0.4f, 0.8f);
		q.birth = now;
		SetCol(q, 0.95f, 0.95f, 1.0f, 1.0f * a, 0.0f);
		q.kind = Particle_Ember;
		q.flags = ParticleFlag_Additive;
		Push(q);
	}
	for (float n = Tick(e.acc[1], 4.0f * density * a, dt); n > 0.0f; n -= 1.0f)
	{
		Particle q;
		SetPos(q, top + RandDir() * (0.15f * b.H));
		SetVel(q, V3{ Range(-0.15f, 0.15f), Range(-0.15f, 0.15f), Range(0.05f, 0.25f) } * b.s);
		q.drag = 0.5f;
		q.size = 0.3f * b.s;
		q.sizeEnd = 1.1f * b.s;
		q.rot = Range(0.0f, kTwoPi);
		q.rotVel = Range(-0.3f, 0.3f);
		q.life = Range(2.5f, 3.5f);
		q.birth = now;
		SetCol(q, 0.75f, 0.7f, 0.95f, 0.14f * a, 0.0f);
		q.kind = Particle_Smoke;
		Push(q);
	}
}

void WriteShard(MeshVertex* out, const V3& base, const V3& dir, float len, float br, float twist)
{
	const V3 e1 = AnyPerp(dir);
	const V3 e2 = Cross(dir, e1);
	const V3 mid = base + dir * (len * 0.68f);
	const V3 tip = base + dir * len;
	for (int q = 0; q < kShardSides; ++q)
	{
		const float a0 = twist + kTwoPi * static_cast<float>(q) / static_cast<float>(kShardSides);
		const float a1 = twist + kTwoPi * static_cast<float>(q + 1) / static_cast<float>(kShardSides);
		const V3 d0 = e1 * std::cos(a0) + e2 * std::sin(a0);
		const V3 d1 = e1 * std::cos(a1) + e2 * std::sin(a1);
		const V3 b0 = base + d0 * br;
		const V3 b1 = base + d1 * br;
		const V3 s0 = mid + d0 * (br * 0.82f);
		const V3 s1 = mid + d1 * (br * 0.82f);
		const V3 faceN = Normalize(Cross(b1 - b0, s0 - b0), d0);
		const V3 tipN = Normalize(Cross(s1 - s0, tip - s0), d0);
		const float u0 = static_cast<float>(q) / static_cast<float>(kShardSides);
		const float u1 = static_cast<float>(q + 1) / static_cast<float>(kShardSides);
		MeshVertex* f = out + q * 7;
		SetV(f[0], b0, faceN, u0, 0.0f);
		SetV(f[1], b1, faceN, u1, 0.0f);
		SetV(f[2], s0, faceN, u0, 0.68f);
		SetV(f[3], s1, faceN, u1, 0.68f);
		SetV(f[4], s0, tipN, u0, 0.68f);
		SetV(f[5], s1, tipN, u1, 0.68f);
		SetV(f[6], tip, tipN, 0.5f * (u0 + u1), 1.0f);
	}
}

bool BuildFrost(Entry& e, const Body& b, float now, std::vector<MeshVertex>& verts, MeshDraw& draw)
{
	verts.resize(kFrostVerts);
	const float level = FrostLevel(e, now);
	const V3 collapse = b.pelvis;
	int shard = 0;
	auto put = [&](const V3& base, const V3& dir, float len, float br, float twist, float grow) {
		MeshVertex* out = verts.data() + static_cast<size_t>(shard) * kShardVerts;
		++shard;
		if (grow <= 0.001f || !(len * grow > 1e-3f))
		{
			Collapse(out, kShardVerts, collapse);
			return;
		}
		const float g = Smooth(grow);
		WriteShard(out, base, dir, len * g, br * (0.4f + 0.6f * g), twist);
	};
	auto limb = [&](const BoneChain* c, int count, float f0, float f1, float scale) {
		for (int i = 0; i < count; ++i)
		{
			if (!c)
			{
				put(collapse, kUp, 0.0f, 0.0f, 0.0f, 0.0f);
				continue;
			}
			const uint32_t key = static_cast<uint32_t>(shard);
			const float f = f0 + (f1 - f0) * (static_cast<float>(i) + Rand(e.seed, key, 1u)) / static_cast<float>(count);
			const ChainPt cp = ChainAt(*c, f);
			V3 n, bn;
			Frame(cp.t, b.fwd, n, bn);
			const float th = Rand(e.seed, key, 2u) * kTwoPi;
			const V3 rad = n * std::cos(th) + bn * std::sin(th);
			const V3 dir = Normalize(rad * 0.85f + cp.t * ((Rand(e.seed, key, 3u) - 0.5f) * 0.9f) + kUp * 0.3f, rad);
			const V3 base = cp.p + rad * (cp.r * 0.75f);
			const float len = std::clamp(cp.r * (1.1f + 1.4f * Rand(e.seed, key, 4u)) * scale, 0.012f * b.H, 0.12f * b.H);
			const float h = (base.z - b.floor) / b.H;
			put(base, dir, len, len * 0.2f, Rand(e.seed, key, 5u) * kTwoPi, Clamp01((level - h) / 0.12f));
		}
	};
	for (int k = 0; k < 2; ++k)
		limb(b.leg[k], kLegShards, 0.25f, 1.0f, 1.0f);
	for (int k = 0; k < 2; ++k)
		limb(b.arm[k], kArmShards, 0.3f, 1.0f, 0.9f);
	limb(b.spine, kSpineShards, 0.0f, 0.45f, 0.7f);
	for (int i = 0; i < kGroundShards; ++i)
	{
		const int k = i % 2;
		const uint32_t key = static_cast<uint32_t>(shard);
		const float ang = Rand(e.seed, key, 6u) * kTwoPi;
		const V3 dirH = { std::cos(ang), std::sin(ang), 0.0f };
		const V3 base = V3{ b.foot[k].x, b.foot[k].y, b.floor - 0.01f } + dirH * ((0.04f + 0.09f * Rand(e.seed, key, 7u)) * b.H);
		const V3 dir = Normalize(dirH * 0.55f + kUp * (0.7f + 0.3f * Rand(e.seed, key, 8u)), kUp);
		const float len = (0.05f + 0.07f * Rand(e.seed, key, 9u)) * b.H;
		put(base, dir, len, len * 0.22f, ang, Clamp01(level / 0.1f - 0.5f * Rand(e.seed, key, 10u)));
	}

	draw = MeshDraw{};
	draw.vertCount = kFrostVerts;
	draw.alpha = 1.0f;
	draw.dissolve = 1.0f - FadeOf(e, now);
	for (int c = 0; c < 3; ++c)
		draw.tint[c] = 0.82f + 0.18f * e.tone.hot[c];
	draw.tint[3] = 1.0f;
	draw.glow[0] = 0.55f * 0.6f + 0.4f * e.tone.cool[0];
	draw.glow[1] = 0.80f * 0.6f + 0.4f * e.tone.cool[1];
	draw.glow[2] = 1.00f * 0.6f + 0.4f * e.tone.cool[2];
	draw.glow[3] = 0.32f;
	draw.clipZ = b.floor - 0.03f;
	draw.soilBand = 0.0f;
	return level > 0.0f;
}

void WriteSpike(MeshVertex* out, const V3& base, const V3& dir, const V3& bend, float len, float br)
{
	for (int i = 0; i < kSpikeRings; ++i)
	{
		const float s = static_cast<float>(i) / static_cast<float>(kSpikeRings - 1);
		const V3 c = base + dir * (len * s) + bend * (len * 0.25f * s * s);
		const V3 t = Normalize(dir + bend * (0.5f * s), dir);
		V3 n, bn;
		Frame(t, bend, n, bn);
		const float rr = br * std::pow(std::max(1.0f - s, 0.0f), 0.85f);
		for (int k = 0; k < kSpikeRingVerts; ++k)
		{
			const float ang = kTwoPi * static_cast<float>(k) / static_cast<float>(kSpikeSides);
			const V3 d = n * std::cos(ang) + bn * std::sin(ang);
			SetV(out[i * kSpikeRingVerts + k], c + d * rr, Normalize(d + t * 0.25f, d),
				static_cast<float>(k) / static_cast<float>(kSpikeSides), s);
		}
	}
}

void WriteRib(MeshVertex* out, const V3& C, const V3& fwd, const V3& side, float R, float rtube, float sgn, float sweep,
	float drop)
{
	for (int i = 0; i < kRibRings; ++i)
	{
		const float a = static_cast<float>(i) / static_cast<float>(kRibRings - 1);
		const float th = kPi - sgn * a * sweep;
		const V3 radial = fwd * std::cos(th) + side * std::sin(th);
		const V3 center = C + radial * R - kUp * (drop * a);
		const V3 dth = (fwd * (-std::sin(th)) + side * std::cos(th)) * (-sgn * sweep * R);
		const V3 t = Normalize(dth - kUp * drop, radial);
		const V3 n = Normalize(radial - t * Dot(radial, t), radial);
		const V3 bn = Cross(t, n);
		const float r = rtube * (1.0f - 0.55f * a);
		for (int k = 0; k < kRibRingVerts; ++k)
		{
			const float ang = kTwoPi * static_cast<float>(k) / static_cast<float>(kRibSides);
			const V3 d = n * std::cos(ang) + bn * std::sin(ang);
			SetV(out[i * kRibRingVerts + k], center + d * r, d, static_cast<float>(k) / static_cast<float>(kRibSides), a);
		}
	}
}

void BoneBurst(const Body& b, float now, float density)
{
	for (int i = 0; i < static_cast<int>(24.0f * density); ++i)
	{
		Particle p;
		const V3 at = Lerp(b.pelvis, b.neck, Rnd()) - b.fwd * (b.spineR * 0.9f);
		SetPos(p, at);
		SetVel(p, (RandDir() - b.fwd * 1.2f + kUp * 0.8f) * (Range(1.5f, 3.5f) * b.s));
		p.gravity = 14.0f * b.s;
		p.drag = 0.6f;
		p.bounce = 0.25f;
		p.groundZ = b.floor;
		p.size = Range(0.04f, 0.1f) * b.s;
		p.sizeEnd = p.size * 0.7f;
		p.rot = Range(0.0f, kTwoPi);
		p.rotVel = Range(-8.0f, 8.0f);
		p.life = Range(0.9f, 1.6f);
		p.birth = now;
		SetCol(p, 0.92f, 0.88f, 0.78f, 1.0f, 0.0f);
		p.kind = Particle_Shard;
		p.flags = ParticleFlag_Bounce;
		Push(p);
	}
	for (int i = 0; i < static_cast<int>(8.0f * density); ++i)
	{
		Particle p;
		SetPos(p, Lerp(b.pelvis, b.neck, Rnd()) - b.fwd * b.spineR);
		SetVel(p, (RandDir() * 0.3f - b.fwd * 0.4f + kUp * 0.4f) * b.s);
		p.drag = 0.7f;
		p.size = 0.25f * b.s;
		p.sizeEnd = 0.9f * b.s;
		p.rot = Range(0.0f, kTwoPi);
		p.rotVel = Range(-0.6f, 0.6f);
		p.life = Range(1.2f, 1.8f);
		p.birth = now;
		SetCol(p, 0.7f, 0.68f, 0.6f, 0.3f, 0.0f);
		p.kind = Particle_Dust;
		Push(p);
	}
}

bool BuildBone(Entry& e, const Body& b, float now, float density, std::vector<MeshVertex>& verts, MeshDraw& draw)
{
	verts.resize(kBoneVerts);
	const float age = now - e.start;
	const V3 collapse = b.pelvis;
	const V3 back = b.fwd * -1.0f;
	const V3 side = Normalize(Cross(kUp, b.fwd), AnyPerp(b.fwd));
	int spike = 0;
	auto put = [&](const V3& base, const V3& dir, const V3& bend, float len, float br, float delay) {
		MeshVertex* out = verts.data() + static_cast<size_t>(spike) * kSpikeVerts;
		++spike;
		const float grow = Smooth(Clamp01((age - delay) / 0.35f));
		if (grow <= 0.001f || !(len > 1e-4f))
		{
			Collapse(out, kSpikeVerts, collapse);
			return;
		}
		const float over = grow * (1.0f + 0.12f * std::sin(kPi * grow));
		WriteSpike(out, base, dir, bend, len * over, br * (0.5f + 0.5f * grow));
	};

	for (int i = 0; i < kBackSpikes; ++i)
	{
		if (!b.spine)
		{
			put(collapse, kUp, kUp, 0.0f, 0.0f, 0.0f);
			continue;
		}
		const float u = static_cast<float>(i) / static_cast<float>(kBackSpikes - 1);
		const ChainPt cp = ChainAt(*b.spine, 0.12f + 0.55f * u);
		const float len = 0.085f * b.H * (0.6f + 0.4f * std::sin(kPi * u));
		put(cp.p + back * (cp.r * 0.8f), Normalize(back * 0.75f + kUp * 0.65f, kUp), Normalize(kUp - b.fwd * 0.2f, kUp),
			len, len * 0.17f, 0.05f * static_cast<float>(i));
	}
	for (int k = 0; k < 2; ++k)
		for (int j = 0; j < kShoulderSpikes; ++j)
		{
			const float off = static_cast<float>(j - 1);
			const V3 base = b.shoulder[k] + kUp * (0.025f * b.H) + b.fwd * (off * 0.03f * b.H);
			const V3 dir = Normalize(kUp * 0.85f + b.outward[k] * 0.55f + b.fwd * (off * 0.3f), kUp);
			const float len = 0.065f * b.H * (j == 1 ? 1.2f : 0.8f);
			put(base, dir, b.outward[k], len, len * 0.18f, 0.25f + 0.05f * static_cast<float>(j));
		}
	for (int k = 0; k < 2; ++k)
	{
		const V3 dir = Normalize(Normalize(b.elbow[k] - b.hand[k], back) + back * 0.4f, back);
		const float len = 0.05f * b.H;
		put(b.elbow[k], dir, back, len, len * 0.2f, 0.4f);
	}

	for (int r = 0; r < kRibs; ++r)
	{
		MeshVertex* out = verts.data() + kRibBase + static_cast<size_t>(r) * kRibVerts;
		const int pair = r / 2;
		const float grow = Smooth(Clamp01((age - 0.15f - 0.06f * static_cast<float>(pair)) / 0.4f));
		if (!b.spine || grow <= 0.001f)
		{
			Collapse(out, kRibVerts, collapse);
			continue;
		}
		const ChainPt cp = ChainAt(*b.spine, 0.28f + 0.1f * static_cast<float>(pair));
		const float sgn = r % 2 == 0 ? 1.0f : -1.0f;
		WriteRib(out, cp.p, b.fwd, side, cp.r * 1.12f + 0.01f * b.H, 0.012f * b.H, sgn, 0.82f * kPi * grow, 0.04f * b.H);
	}

	if (!e.burst)
	{
		e.burst = true;
		BoneBurst(b, now, density);
	}

	draw = MeshDraw{};
	draw.vertCount = kBoneVerts;
	draw.alpha = 1.0f;
	draw.dissolve = 1.0f - FadeOf(e, now);
	draw.tint[0] = 0.95f;
	draw.tint[1] = 0.92f;
	draw.tint[2] = 0.85f;
	draw.tint[3] = 1.0f;
	std::copy(e.tone.cool, e.tone.cool + 3, draw.glow);
	draw.glow[3] = 0.15f + 0.6f * (1.0f - Smooth(Clamp01(age / 0.8f)));
	draw.clipZ = b.floor - 0.02f;
	draw.soilBand = 0.0f;
	return true;
}

struct MeshJob
{
	int                     slot = -1;
	MeshDraw                draw;
	std::vector<MeshVertex> verts;
};

std::mutex           s_meshMutex;
std::vector<MeshJob> s_build;
std::vector<MeshJob> s_ready;
std::vector<MeshJob> s_render;
size_t               s_buildCount = 0;
size_t               s_readyCount = 0;
size_t               s_renderCount = 0;
bool                 s_fresh = false;

const MeshFX*           s_owner = nullptr;
int                     s_asset[Mesh_Count] = { -1, -1, -1 };
bool                    s_modelsReady = false;
eqg::Model              s_models[Mesh_Count];
std::vector<dds::Image> s_textures[Mesh_Count];

float  s_lastPulse = -1.0f;
float  s_lastScan = -100.0f;
size_t s_statSpawns = 0;
size_t s_statDraws = 0;
size_t s_statInstances = 0;
size_t s_statParticles = 0;
int    s_statVolumes = 0;

MeshJob& NextJob(int slot)
{
	if (s_build.size() <= s_buildCount)
		s_build.resize(s_buildCount + 1);
	MeshJob& j = s_build[s_buildCount];
	j.slot = slot;
	return j;
}

void Publish()
{
	std::scoped_lock lock(s_meshMutex);
	std::swap(s_build, s_ready);
	std::swap(s_buildCount, s_readyCount);
	s_fresh = true;
}

bool EnsureAssets(MeshFX& mesh)
{
	if (s_owner != &mesh)
	{
		for (int& a : s_asset)
			a = -1;
		s_owner = &mesh;
	}
	if (!s_modelsReady)
	{
		BuildHammerModel(s_models[Mesh_Hammer]);
		BuildFrostModel(s_models[Mesh_Frost]);
		BuildBoneModel(s_models[Mesh_Bone]);
		s_textures[Mesh_Hammer].clear();
		s_textures[Mesh_Hammer].push_back(MakeHammerHaft());
		s_textures[Mesh_Hammer].push_back(MakeHammerHead());
		s_textures[Mesh_Frost].assign(1, MakeIce());
		s_textures[Mesh_Bone].assign(1, MakeBone());
		s_modelsReady = true;
	}
	bool any = false;
	for (int slot = 0; slot < Mesh_Count; ++slot)
	{
		if (s_asset[slot] < 0 || !mesh.HasAsset(s_asset[slot]))
			s_asset[slot] = mesh.AddAsset(s_models[slot], s_textures[slot]);
		any = any || s_asset[slot] >= 0;
	}
	return any;
}

void Unmaintain(int spawnId, uint32_t alive, float now)
{
	for (Entry& e : s_entries)
		if (e.spawnId == spawnId && e.maintained && !(alive & Bit(e.kind)))
		{
			e.maintained = false;
			e.until = std::min(e.until, now + kFadeTime);
		}
}

uint32_t MaintainSpell(int spawnId, int spellId, float now)
{
	const Rule& r = RuleFor(spellId);
	uint32_t alive = 0;
	for (int k = 0; k < K_Count; ++k)
	{
		if (!(r.kinds & Bit(k)) || k == K_Siphon)
			continue;
		Land(spawnId, 0, spellId, r, k, now, true);
		alive |= Bit(k);
	}
	return alive;
}

std::vector<std::pair<int, int>> s_seenPrev;
std::vector<std::pair<int, int>> s_seenNow;

void NoteNewDebuff(int spawnId, int spellId, float now)
{
	const std::pair<int, int> key{ spawnId, spellId };
	s_seenNow.push_back(key);
	if (std::find(s_seenPrev.begin(), s_seenPrev.end(), key) != s_seenPrev.end())
		return;
	const Rule& r = RuleFor(spellId);
	for (int k = 0; k < K_Count; ++k)
	{
		if (!(r.kinds & Bit(k)) || k == K_Siphon)
			continue;
		Land(spawnId, 0, spellId, r, k, now, false);
	}
}

void MaintainDebuffs(PlayerClient* sp, const std::vector<CachedBuff>& buffs, float now)
{
	const int sid = static_cast<int>(sp->SpawnID);
	const bool npc = sp->Type == SPAWN_NPC;
	uint32_t alive = 0;
	for (const CachedBuff& b : buffs)
	{
		if (RuleFor(b.spellId).beneficial)
			continue;
		NoteNewDebuff(sid, b.spellId, now);
		if (npc)
			alive |= MaintainSpell(sid, b.spellId, now);
	}
	if (npc)
		Unmaintain(sid, alive, now);
}

} // namespace

void BoneFxNoteLanded(int casterId, int targetId, int spellId)
{
	if (spellId <= 0 || targetId <= 0 || Density() <= 0.0f || !SpellFxEnabled())
		return;
	const Rule& r = RuleFor(spellId);
	if (r.kinds == 0)
		return;
	if (!r.beneficial && casterId > 0 && casterId == targetId)
		return;
	const float now = FxClockNow();
	for (int k = 0; k < K_Count; ++k)
	{
		if (!(r.kinds & Bit(k)))
			continue;
		int spawn = targetId;
		if ((k == K_Thorns || k == K_Briar) && r.damageShield && casterId > 0)
			spawn = casterId;
		if (k == K_Siphon && (casterId <= 0 || casterId == targetId))
			continue;
		Land(spawn, casterId, spellId, r, k, now, false);
	}
}

void BoneFxNoteSelfBuffs()
{
	if (Density() <= 0.0f)
		return;
	const float now = FxClockNow();
	PlayerClient* me = pLocalPlayer.get();
	PcClient* pc = pLocalPC.get();
	if (me && pc)
	{
		const int meId = static_cast<int>(me->SpawnID);
		uint32_t alive = 0;
		const int n = pc->GetMaxEffects();
		for (int i = 0; i < n; ++i)
		{
			const int id = pc->GetEffect(i).SpellID;
			if (id <= 0)
				continue;
			if (RuleFor(id).beneficial)
				alive |= MaintainSpell(meId, id, now);
			else
				NoteNewDebuff(meId, id, now);
		}
		Unmaintain(meId, alive, now);
	}
	PlayerClient* tg = pTarget.get();
	if (tg && tg != me)
	{
		const int tid = static_cast<int>(tg->SpawnID);
		const std::vector<CachedBuff> buffs = FilterCachedBuffs(tg, [](const CachedBuff& b) {
			return b.spellId > 0 && b.Duration() > 0;
		});
		MaintainDebuffs(tg, buffs, now);
	}
	if (me)
	{
		int scanned = 0;
		for (PlayerClient* sp = pSpawnList; sp && scanned < 48; sp = sp->pNext)
		{
			if (sp == me || sp == tg)
				continue;
			const float dx = sp->X - me->X, dy = sp->Y - me->Y;
			if (dx * dx + dy * dy > 150.0f * 150.0f)
				continue;
			++scanned;
			const int sid = static_cast<int>(sp->SpawnID);
			const std::vector<CachedBuff> buffs = FilterCachedBuffs(sp, [](const CachedBuff& b) {
				return b.spellId > 0 && b.Duration() > 0;
			});
			MaintainDebuffs(sp, buffs, now);
		}
	}
	s_seenPrev.swap(s_seenNow);
	s_seenNow.clear();
}

void PulseBoneFx(std::vector<FxInstance>& out)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::BoneFx);
	const float now = FxClockNow();
	const float dt = s_lastPulse < 0.0f ? 0.0f : std::clamp(now - s_lastPulse, 0.0f, 0.1f);
	s_lastPulse = now;
	s_instUsed = 0;
	s_volumesUsed = 0;
	s_buildCount = 0;
	s_spawn.clear();
	const float density = Density();

	if (density <= 0.0f || !SpellFxEnabled())
	{
		s_entries.clear();
		s_statSpawns = s_statDraws = s_statInstances = s_statParticles = 0;
		s_statVolumes = 0;
		Publish();
		return;
	}

	if (now - s_lastScan >= 1.0f || now < s_lastScan)
	{
		s_lastScan = now;
		BoneFxNoteSelfBuffs();
	}

	std::erase_if(s_entries, [now](const Entry& e) {
		return now > e.until || !GetSpawnByID(static_cast<uint32_t>(e.spawnId));
	});

	V3 cam = { 0.0f, 0.0f, 0.0f };
	const bool haveCam = CameraPos(cam);
	struct Item
	{
		int           id;
		float         dist;
		PlayerClient* sp;
	};
	static std::vector<Item> items;
	static std::unordered_set<int> seenIds;
	items.clear();
	seenIds.clear();
	for (const Entry& e : s_entries)
	{
		if (!seenIds.insert(e.spawnId).second)
			continue;
		PlayerClient* sp = GetSpawnByID(static_cast<uint32_t>(e.spawnId));
		if (!sp)
			continue;
		float d = 0.0f;
		if (haveCam)
			d = Length(V3{ sp->X, sp->Y, sp->Z } - cam);
		if (d > kCullDistance)
			continue;
		items.push_back({ e.spawnId, d, sp });
	}
	std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.dist < b.dist; });

	const bool meshOk = RealFormsMeshAvailable();
	static Body body;
	static std::vector<BoneChain> scratch;
	size_t spawns = 0;
	for (const Item& it : items)
	{
		PlayerClient* sp = it.sp;
		body = Body{};
		if (!MakeBody(sp, now, body))
			continue;
		body.camDist = it.dist;
		++spawns;
		for (Entry& e : s_entries)
		{
			if (e.spawnId != it.id)
				continue;
			const float a = FadeOf(e, now) * Smooth(GrowOf(e, now, 0.4f));
			switch (e.kind)
			{
			case K_Fire:   EmitFire(e, body, a, dt, now, density); break;
			case K_Arcs:   EmitArcs(e, body, a, dt, now, density, out); break;
			case K_Frost:  EmitFrost(e, body, a, dt, now, density); break;
			case K_Shadow: EmitShadow(e, body, a, dt, now, density); break;
			case K_Runes:  EmitRunes(e, body, a, dt, now, density, out); break;
			case K_Toxic:  EmitToxic(e, body, a, dt, now, density); break;
			case K_Siphon: EmitSiphon(e, body, a, dt, now, density, scratch); break;
			case K_Thorns: if (meshOk) EmitThorns(e, body, a, dt, now, density); break;
			case K_Briar: if (meshOk) EmitBriar(e, body, a, dt, now, density); break;
			case K_Roots:  if (meshOk) EmitRoots(e, body, a, dt, now, density); break;
			case K_Smite:  EmitSmite(e, body, a, dt, now, density, out); break;
			case K_Sleep:  EmitSleep(e, body, a, dt, now, density, out); break;
			default: break;
			}
			if (!meshOk || s_buildCount >= kMaxMeshDraws)
				continue;
			int slot = -1;
			if (e.kind == K_Smite)
				slot = Mesh_Hammer;
			else if (e.kind == K_Frost)
				slot = Mesh_Frost;
			else if (e.kind == K_Bone)
				slot = Mesh_Bone;
			if (slot < 0)
				continue;
			MeshJob& job = NextJob(slot);
			bool ok = false;
			if (slot == Mesh_Hammer)
				ok = BuildHammer(e, body, now, job.verts, job.draw);
			else if (slot == Mesh_Frost)
				ok = BuildFrost(e, body, now, job.verts, job.draw);
			else
				ok = BuildBone(e, body, now, density, job.verts, job.draw);
			if (ok)
				++s_buildCount;
		}
	}

	s_statSpawns = spawns;
	s_statDraws = s_buildCount;
	s_statInstances = s_instUsed;
	s_statParticles = s_spawn.size();
	s_statVolumes = s_volumesUsed;
	if (!s_spawn.empty())
	{
		SummonsSpawnParticles(s_spawn);
		s_spawn.clear();
	}
	Publish();
}

void RenderBoneFx(MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3], float timeSec)
{
	{
		std::scoped_lock lock(s_meshMutex);
		if (s_fresh)
		{
			std::swap(s_ready, s_render);
			std::swap(s_readyCount, s_renderCount);
			s_fresh = false;
		}
	}
	if (!meshReady || s_renderCount == 0 || !viewProj || !camPos)
		return;
	if (!EnsureAssets(mesh))
		return;

	MeshDraw draws[kMaxMeshDraws];
	size_t n = 0;
	for (size_t i = 0; i < s_renderCount && i < s_render.size() && n < kMaxMeshDraws; ++i)
	{
		const MeshJob& j = s_render[i];
		if (j.slot < 0 || j.slot >= Mesh_Count || s_asset[j.slot] < 0 || j.verts.size() != kSlotVerts[j.slot])
			continue;
		draws[n] = j.draw;
		draws[n].asset = s_asset[j.slot];
		draws[n].verts = j.verts.data();
		draws[n].vertCount = kSlotVerts[j.slot];
		++n;
	}
	if (n > 0)
		mesh.Render(draws, n, viewProj, camPos, static_cast<double>(timeSec));
}

void OnBoneFxSpawnRemoved(int spawnId)
{
	std::erase_if(s_entries, [spawnId](const Entry& e) { return e.spawnId == spawnId; });
	for (Entry& e : s_entries)
		if (e.casterId == spawnId)
			e.casterId = 0;
	s_floors.erase(spawnId);
}

void ForgetBoneFx()
{
	s_entries.clear();
	s_spawn.clear();
	s_floors.clear();
	s_rules.clear();
	s_seenPrev.clear();
	s_seenNow.clear();
	s_buildCount = 0;
	s_lastPulse = -1.0f;
	s_lastScan = -100.0f;
	std::scoped_lock lock(s_meshMutex);
	s_readyCount = 0;
	s_fresh = true;
}

void ReleaseBoneFxDevice()
{
}

void ShutdownBoneFx()
{
	ForgetBoneFx();
	{
		std::scoped_lock lock(s_meshMutex);
		s_build.clear();
		s_ready.clear();
	}
	s_owner = nullptr;
	for (int& a : s_asset)
		a = -1;
	s_modelsReady = false;
	for (int slot = 0; slot < Mesh_Count; ++slot)
	{
		s_models[slot] = eqg::Model{};
		s_textures[slot].clear();
	}
}

const char* BoneFxStatus()
{
	static std::string text;
	int counts[K_Count] = {};
	for (const Entry& e : s_entries)
		if (e.kind >= 0 && e.kind < K_Count)
			++counts[e.kind];
	std::string kinds;
	for (int k = 0; k < K_Count; ++k)
		if (counts[k] > 0)
		{
			if (!kinds.empty())
				kinds += ' ';
			kinds += kKindNames[k];
			kinds += '=';
			kinds += std::to_string(counts[k]);
		}
	char buf[256];
	std::snprintf(buf, sizeof(buf), "bonefx: %zu attachments on %zu spawns, %zu mesh draws, %zu instances, %zu particles, %d volumes",
		s_entries.size(), s_statSpawns, s_statDraws, s_statInstances, s_statParticles, s_statVolumes);
	text = buf;
	if (!kinds.empty())
		text += " [" + kinds + "]";
	return text.c_str();
}

} // namespace eqgfx::gpu
