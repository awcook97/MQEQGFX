#include "Vines.h"

#include "Bones.h"

#include "../MQEQGFX.h"
#include "../PerfOptions.h"

#include "eqlib/graphics/CameraInterface.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace eqgfx::gpu {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318531f;

constexpr int kSlots = 5;
constexpr int kStrandsPerChain = 3;
constexpr int kStrands = kSlots * kStrandsPerChain;
constexpr int kRings = 32;
constexpr int kSides = 8;
constexpr int kRingVerts = kSides + 1;
constexpr int kTubeVertsPerStrand = kRings * kRingVerts;
constexpr int kThornsPerStrand = 12;
constexpr int kThornSides = 5;
constexpr int kThornVerts = kThornSides * 2 + 1;
constexpr int kLeavesPerStrand = 5;
constexpr int kLeafVerts = 4;
constexpr int kFlowersPerStrand = 2;
constexpr int kFlowerVerts = 8;

constexpr uint32_t kThornBase = static_cast<uint32_t>(kStrands * kTubeVertsPerStrand);
constexpr uint32_t kLeafBase = kThornBase + static_cast<uint32_t>(kStrands * kThornsPerStrand * kThornVerts);
constexpr uint32_t kFlowerBase = kLeafBase + static_cast<uint32_t>(kStrands * kLeavesPerStrand * kLeafVerts);
constexpr uint32_t kTotalVerts = kFlowerBase + static_cast<uint32_t>(kStrands * kFlowersPerStrand * kFlowerVerts);
static_assert(kTotalVerts <= 10000, "vine vertex budget");

constexpr int   kPathSamples = 48;
constexpr float kCullDistance = 600.0f;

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

float Rand(uint32_t seed, uint32_t a, uint32_t b, uint32_t c)
{
	return Hash01(seed ^ Hash(a * 0x9E3779B9u ^ Hash(b * 0x85EBCA6Bu ^ Hash(c + 0x27D4EB2Fu))));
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
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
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

void Put(dds::Image& img, uint32_t x, uint32_t y, const V3& c, float a)
{
	uint8_t* p = img.pixels.data() + static_cast<size_t>(y) * img.rowPitch + static_cast<size_t>(x) * 4;
	p[0] = static_cast<uint8_t>(Clamp01(c.x) * 255.0f + 0.5f);
	p[1] = static_cast<uint8_t>(Clamp01(c.y) * 255.0f + 0.5f);
	p[2] = static_cast<uint8_t>(Clamp01(c.z) * 255.0f + 0.5f);
	p[3] = static_cast<uint8_t>(Clamp01(a) * 255.0f + 0.5f);
}

dds::Image MakeBark(int style)
{
	const uint32_t w = 128;
	const uint32_t h = 256;
	dds::Image img = MakeImage(w, h);
	const V3 brown = style == 2 ? V3{ 0.25f, 0.17f, 0.10f } : V3{ 0.27f, 0.19f, 0.11f };
	const V3 moss = style == 2 ? V3{ 0.20f, 0.26f, 0.10f } : V3{ 0.17f, 0.25f, 0.09f };
	const V3 crack = { 0.055f, 0.04f, 0.028f };
	const V3 char0 = { 0.055f, 0.045f, 0.04f };
	const V3 ash = { 0.24f, 0.22f, 0.21f };
	const V3 ember = { 1.0f, 0.42f, 0.08f };
	const V3 dirt = { 0.21f, 0.16f, 0.11f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float ridgeN = Fbm(u, v, 10, 3, 11u, 4);
			const float ridge = 1.0f - std::fabs(2.0f * ridgeN - 1.0f);
			const float furrow = SmoothRange(0.78f, 0.96f, ridge);
			const float mossAmt = SmoothRange(0.52f, 0.72f, Fbm(u, v, 4, 2, 23u, 3));
			const float fine = Fbm(u, v, 32, 16, 37u, 2);
			const float band = 0.5f + 0.5f * std::sin(v * kTwoPi * 6.0f + ridgeN * 4.0f);
			V3 col;
			if (style == 1)
			{
				col = Lerp(char0, ash, SmoothRange(0.45f, 0.85f, ridge) * (0.5f + 0.5f * fine));
				const float glowAmt = furrow * (0.6f + 0.4f * Fbm(u, v, 8, 4, 59u, 2));
				col = Lerp(col, ember, glowAmt);
			}
			else
			{
				col = Lerp(brown, moss, mossAmt * (style == 2 ? 1.3f : 1.0f)) * ((0.78f + 0.44f * fine) * (0.94f + 0.12f * band) * (0.86f + 0.28f * ridgeN));
				if (style == 2)
				{
					const float knot = SmoothRange(0.8f, 0.9f, Fbm(u, v, 3, 6, 61u, 3));
					col = Lerp(col, crack * 1.6f, knot * 0.7f);
					col = Lerp(col, dirt * (0.8f + 0.4f * fine), SmoothRange(0.55f, 0.75f, Fbm(u, v, 5, 3, 67u, 3)) * 0.6f);
				}
				col = Lerp(col, crack, furrow * 0.85f);
			}
			Put(img, x, y, col, 1.0f);
		}
	}
	return img;
}

dds::Image MakeThorn(int style)
{
	const uint32_t w = 32;
	const uint32_t h = 64;
	dds::Image img = MakeImage(w, h);
	const V3 pale = style == 1 ? V3{ 0.16f, 0.05f, 0.02f } : V3{ 0.82f, 0.74f, 0.56f };
	const V3 tip = style == 1 ? V3{ 1.0f, 0.78f, 0.32f } : V3{ 0.17f, 0.085f, 0.055f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			V3 col = Lerp(pale, tip, SmoothRange(0.3f, 1.0f, v));
			const float mid = std::sin(kPi * v);
			col = col + V3{ 0.06f, -0.02f, -0.03f } * mid;
			col = col * (0.86f + 0.26f * Fbm(u, v, 6, 2, 51u, 2));
			Put(img, x, y, col, 1.0f);
		}
	}
	return img;
}

dds::Image MakeLeafAtlas()
{
	const uint32_t w = 256;
	const uint32_t h = 128;
	dds::Image img = MakeImage(w, h);
	const V3 leafDeep = { 0.15f, 0.34f, 0.08f };
	const V3 leafEdge = { 0.30f, 0.50f, 0.15f };
	const V3 rib = { 0.42f, 0.56f, 0.22f };
	const V3 petalIn = { 0.84f, 0.28f, 0.50f };
	const V3 petalOut = { 0.99f, 0.88f, 0.94f };
	const V3 pollen = { 0.96f, 0.80f, 0.22f };
	for (uint32_t y = 0; y < h; ++y)
	{
		const float ly = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
		for (uint32_t x = 0; x < w; ++x)
		{
			if (x < w / 2)
			{
				const float lx = (static_cast<float>(x) + 0.5f) / static_cast<float>(w / 2);
				const float dx = std::fabs(lx - 0.5f);
				float halfW = 0.40f * std::pow(std::sin(kPi * Clamp01(ly * 0.92f + 0.04f)), 0.8f) * (1.0f - 0.3f * ly);
				halfW *= 1.0f - 0.07f * std::fabs(std::sin(ly * kPi * 16.0f));
				const bool stem = ly < 0.12f && dx < 0.018f;
				const bool inside = dx < halfW && ly > 0.06f && ly < 0.97f;
				const float rel = halfW > 1e-4f ? Clamp01(dx / halfW) : 1.0f;
				V3 col = Lerp(leafDeep, leafEdge, rel * rel);
				col = col * (0.82f + 0.36f * Fbm(lx, ly, 8, 8, 71u, 3));
				const float vein = (ly * 10.0f - dx * 7.0f) - std::floor(ly * 10.0f - dx * 7.0f);
				if (vein < 0.08f && dx > 0.012f)
					col = col * 1.22f;
				if (dx < 0.012f || stem)
					col = rib;
				if (rel > 0.9f)
					col = col * 0.8f;
				Put(img, x, y, col, (inside || stem) ? 1.0f : 0.0f);
			}
			else
			{
				const float cx = (static_cast<float>(x - w / 2) + 0.5f) / static_cast<float>(w / 2) - 0.5f;
				const float cy = ly - 0.5f;
				const float r = std::sqrt(cx * cx + cy * cy);
				const float th = std::atan2(cy, cx);
				const float R = 0.46f * (0.55f + 0.45f * std::pow(std::fabs(std::cos(2.5f * th)), 0.7f));
				const bool inside = r < R;
				const float rr = R > 1e-4f ? Clamp01(r / R) : 1.0f;
				V3 col;
				if (r < 0.09f)
					col = pollen * (0.75f + 0.5f * Fbm(cx + 0.5f, ly, 16, 16, 91u, 2));
				else
					col = Lerp(petalIn, petalOut, SmoothRange(0.1f, 0.9f, rr)) * (0.92f + 0.08f * std::cos(th * 30.0f));
				Put(img, x, y, col, inside ? 1.0f : 0.0f);
			}
		}
	}
	return img;
}

void BuildModel(eqg::Model& m)
{
	m = eqg::Model{};
	m.vertices.assign(kTotalVerts, eqg::Vertex{});
	m.indices.reserve(32000);

	for (int s = 0; s < kStrands; ++s)
	{
		const uint32_t base = static_cast<uint32_t>(s * kTubeVertsPerStrand);
		for (int i = 0; i + 1 < kRings; ++i)
		{
			for (int k = 0; k < kSides; ++k)
			{
				const uint32_t a = base + static_cast<uint32_t>(i * kRingVerts + k);
				const uint32_t b = a + 1;
				const uint32_t c = a + kRingVerts;
				const uint32_t d = c + 1;
				m.indices.insert(m.indices.end(), { a, c, b, b, c, d });
			}
		}
	}
	const uint32_t tubeCount = static_cast<uint32_t>(m.indices.size());

	for (int t = 0; t < kStrands * kThornsPerStrand; ++t)
	{
		const uint32_t base = kThornBase + static_cast<uint32_t>(t * kThornVerts);
		const uint32_t tip = base + kThornSides * 2;
		for (int q = 0; q < kThornSides; ++q)
		{
			const uint32_t b0 = base + static_cast<uint32_t>(q);
			const uint32_t b1 = base + static_cast<uint32_t>((q + 1) % kThornSides);
			const uint32_t m0 = b0 + kThornSides;
			const uint32_t m1 = b1 + kThornSides;
			m.indices.insert(m.indices.end(), { b0, b1, m1, b0, m1, m0, m0, m1, tip });
		}
	}
	const uint32_t thornCount = static_cast<uint32_t>(m.indices.size()) - tubeCount;

	for (int l = 0; l < kStrands * kLeavesPerStrand; ++l)
	{
		const uint32_t b = kLeafBase + static_cast<uint32_t>(l * kLeafVerts);
		m.indices.insert(m.indices.end(), { b, b + 1, b + 3, b, b + 3, b + 2 });
	}
	for (int f = 0; f < kStrands * kFlowersPerStrand; ++f)
	{
		const uint32_t b = kFlowerBase + static_cast<uint32_t>(f * kFlowerVerts);
		m.indices.insert(m.indices.end(), { b, b + 1, b + 2, b, b + 2, b + 3, b + 4, b + 5, b + 6, b + 4, b + 6, b + 7 });
	}
	const uint32_t cardCount = static_cast<uint32_t>(m.indices.size()) - tubeCount - thornCount;

	m.materials.resize(3);
	m.materials[0].name = "vine_bark";
	m.materials[1].name = "vine_thorn";
	m.materials[2].name = "vine_leaf";
	m.materials[2].masked = true;

	m.submeshes.resize(3);
	m.submeshes[0].name = "bark";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = tubeCount;
	m.submeshes[0].materialIndex = 0;
	m.submeshes[1].name = "thorn";
	m.submeshes[1].firstIndex = tubeCount;
	m.submeshes[1].indexCount = thornCount;
	m.submeshes[1].materialIndex = 1;
	m.submeshes[2].name = "leaf";
	m.submeshes[2].firstIndex = tubeCount + thornCount;
	m.submeshes[2].indexCount = cardCount;
	m.submeshes[2].materialIndex = 2;
}

struct ChainPath
{
	bool  valid = false;
	float length = 0.0f;
	float avgR = 0.0f;
	V3    p[kPathSamples];
	V3    t[kPathSamples];
	V3    n[kPathSamples];
	float r[kPathSamples];
};

struct PathSample
{
	V3    p, t, n, b;
	float r;
};

bool BuildPath(const std::vector<V3>& pts, const std::vector<float>& rad, const V3& ref, float avgR, ChainPath& out)
{
	out.valid = false;
	const size_t n = pts.size();
	if (n < 2 || rad.size() != n)
		return false;
	std::vector<float> cum(n, 0.0f);
	for (size_t i = 1; i < n; ++i)
		cum[i] = cum[i - 1] + Length(pts[i] - pts[i - 1]);
	const float L = cum.back();
	if (!(L > 0.05f) || !std::isfinite(L))
		return false;

	size_t seg = 0;
	for (int i = 0; i < kPathSamples; ++i)
	{
		const float s = L * static_cast<float>(i) / static_cast<float>(kPathSamples - 1);
		while (seg + 2 < n && cum[seg + 1] < s)
			++seg;
		const float segLen = cum[seg + 1] - cum[seg];
		const float a = segLen > 1e-6f ? Clamp01((s - cum[seg]) / segLen) : 0.0f;
		out.p[i] = Lerp(pts[seg], pts[seg + 1], a);
		out.r[i] = rad[seg] + (rad[seg + 1] - rad[seg]) * a;
	}
	for (int pass = 0; pass < 2; ++pass)
	{
		V3 prev = out.p[0];
		for (int i = 1; i + 1 < kPathSamples; ++i)
		{
			const V3 cur = out.p[i];
			out.p[i] = prev * 0.25f + cur * 0.5f + out.p[i + 1] * 0.25f;
			prev = cur;
		}
	}

	V3 lastT = { 0.0f, 0.0f, 1.0f };
	for (int i = 0; i < kPathSamples; ++i)
	{
		const V3 a = out.p[i > 0 ? i - 1 : 0];
		const V3 b = out.p[i + 1 < kPathSamples ? i + 1 : kPathSamples - 1];
		out.t[i] = Normalize(b - a, lastT);
		lastT = out.t[i];
	}

	V3 n0 = ref - out.t[0] * Dot(ref, out.t[0]);
	if (Length(n0) <= 0.3f)
	{
		const V3 up = std::fabs(out.t[0].z) < 0.85f ? V3{ 0.0f, 0.0f, 1.0f } : V3{ 1.0f, 0.0f, 0.0f };
		n0 = up - out.t[0] * Dot(up, out.t[0]);
	}
	out.n[0] = Normalize(n0, AnyPerp(out.t[0]));
	for (int i = 1; i < kPathSamples; ++i)
	{
		const V3& prev = out.n[i - 1];
		out.n[i] = Normalize(prev - out.t[i] * Dot(prev, out.t[i]), AnyPerp(out.t[i]));
	}

	out.length = L;
	out.avgR = avgR;
	out.valid = true;
	return true;
}

PathSample Sample(const ChainPath& path, float s)
{
	const float f = Clamp01(s / path.length) * static_cast<float>(kPathSamples - 1);
	const int i = std::min(static_cast<int>(f), kPathSamples - 2);
	const float a = f - static_cast<float>(i);
	PathSample o;
	o.p = Lerp(path.p[i], path.p[i + 1], a);
	o.t = Normalize(Lerp(path.t[i], path.t[i + 1], a), path.t[i]);
	const V3 nn = Lerp(path.n[i], path.n[i + 1], a);
	o.n = Normalize(nn - o.t * Dot(nn, o.t), AnyPerp(o.t));
	o.b = Cross(o.t, o.n);
	o.r = path.r[i] + (path.r[i + 1] - path.r[i]) * a;
	return o;
}

struct Strand
{
	const ChainPath* path = nullptr;
	float phase = 0.0f;
	float dir = 1.0f;
	float pitch = 1.0f;
	float lmax = 0.0f;
	float vr = 0.05f;
	float depth = 1.0f;
	float w1 = 0.0f, w2 = 0.0f, w3 = 0.0f;
	float gl = 0.0f;
	float stretch = 1.0f;
	bool  root = false;
	V3    spread = { 0.0f, 0.0f, 0.0f };
	float spreadLen = 0.0f;
};

struct StrandPoint
{
	V3    pos;
	V3    radial;
	V3    axis;
	float tube;
};

float TubeRadius(const Strand& st, float s)
{
	if (st.gl <= 1e-4f || st.lmax <= 1e-4f)
		return 0.0f;
	const float body = 1.0f - (st.root ? 0.72f : 0.45f) * Clamp01(s / st.lmax);
	const float startLen = std::max(0.02f, std::min(0.3f, st.lmax * 0.2f));
	const float start = st.root ? 1.0f : 0.35f + 0.65f * Smooth(s / startLen);
	const float tipLen = std::min(0.6f, std::max(0.05f, st.gl * 0.5f));
	const float tip = std::pow(Clamp01((st.gl - s) / tipLen), 0.7f);
	return st.vr * body * start * tip;
}

StrandPoint StrandAt(const Strand& st, float s)
{
	const PathSample ps = Sample(*st.path, s);
	const float th = st.phase + st.dir * kTwoPi * s / st.pitch + 0.25f * std::sin(s * 2.3f + st.w3);
	const V3 off = ps.n * (std::cos(th) * st.depth) + ps.b * std::sin(th);
	const float lift = std::pow(1.0f - Clamp01((st.gl - s) / 0.5f), 2.0f) * st.vr * (st.root ? 1.2f : 2.5f);
	const float gnarl = st.root ? 2.0f : 1.0f;
	const float wrap = std::max(ps.r * 1.15f, ps.r + st.vr * 0.9f)
		* (1.0f + 0.08f * gnarl * std::sin(s * 3.1f + st.w1) + 0.05f * gnarl * std::sin(s * 7.3f + st.w2));
	StrandPoint o;
	o.radial = Normalize(off, ps.n);
	o.pos = ps.p + off * wrap + o.radial * lift;
	if (st.spreadLen > 1e-4f)
	{
		const float k = 1.0f - Clamp01(s / st.spreadLen);
		o.pos = o.pos + st.spread * (k * k * (3.0f - 2.0f * k));
	}
	o.axis = ps.t;
	o.tube = TubeRadius(st, s);
	return o;
}

V3 StrandTangent(const Strand& st, float s, const V3& fallback)
{
	const float e = 0.03f;
	const StrandPoint a = StrandAt(st, std::max(0.0f, s - e));
	const StrandPoint b = StrandAt(st, std::min(st.path->length, s + e));
	return Normalize(b.pos - a.pos, fallback);
}

void TubeFrame(const V3& t, const V3& radial, V3& n, V3& b)
{
	n = Normalize(radial - t * Dot(radial, t), AnyPerp(t));
	b = Cross(t, n);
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
		SetV(v[i], p, V3{ 0.0f, 0.0f, 1.0f }, 0.0f, 0.0f);
}

MeshVertex* StrandTube(std::vector<MeshVertex>& verts, int strand)
{
	return verts.data() + static_cast<size_t>(strand) * kTubeVertsPerStrand;
}

MeshVertex* StrandThorn(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kThornBase + static_cast<size_t>(strand * kThornsPerStrand + k) * kThornVerts;
}

MeshVertex* StrandLeaf(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kLeafBase + static_cast<size_t>(strand * kLeavesPerStrand + k) * kLeafVerts;
}

MeshVertex* StrandFlower(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kFlowerBase + static_cast<size_t>(strand * kFlowersPerStrand + k) * kFlowerVerts;
}

void CollapseStrand(std::vector<MeshVertex>& verts, int strand, const V3& p)
{
	Collapse(StrandTube(verts, strand), kTubeVertsPerStrand, p);
	for (int k = 0; k < kThornsPerStrand; ++k)
		Collapse(StrandThorn(verts, strand, k), kThornVerts, p);
	for (int k = 0; k < kLeavesPerStrand; ++k)
		Collapse(StrandLeaf(verts, strand, k), kLeafVerts, p);
	for (int k = 0; k < kFlowersPerStrand; ++k)
		Collapse(StrandFlower(verts, strand, k), kFlowerVerts, p);
}

void WriteTube(const Strand& st, std::vector<MeshVertex>& verts, int strand)
{
	MeshVertex* out = StrandTube(verts, strand);
	StrandPoint pts[kRings];
	float ss[kRings];
	for (int i = 0; i < kRings; ++i)
	{
		ss[i] = st.gl * static_cast<float>(i) / static_cast<float>(kRings - 1);
		pts[i] = StrandAt(st, ss[i]);
		if (i == 0)
			pts[i].tube = 0.0f;
	}
	const float circ = std::max(0.05f, kTwoPi * st.vr);
	for (int i = 0; i < kRings; ++i)
	{
		const V3 a = pts[i > 0 ? i - 1 : 0].pos;
		const V3 b = pts[i + 1 < kRings ? i + 1 : kRings - 1].pos;
		const V3 t = Normalize(b - a, pts[i].axis);
		V3 n, bn;
		TubeFrame(t, pts[i].radial, n, bn);
		const float v = ss[i] * st.stretch / (2.0f * circ);
		for (int k = 0; k <= kSides; ++k)
		{
			const float phi = kTwoPi * static_cast<float>(k) / static_cast<float>(kSides);
			const V3 d = n * std::cos(phi) + bn * std::sin(phi);
			SetV(out[i * kRingVerts + k], pts[i].pos + d * pts[i].tube, d,
				static_cast<float>(k) / static_cast<float>(kSides), v);
		}
	}
}

void WriteThorns(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled,
	const V3& collapse)
{
	for (int k = 0; k < kThornsPerStrand; ++k)
	{
		MeshVertex* out = StrandThorn(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = Rand(seed, key, 1, 7);
		const float h2 = Rand(seed, key, 2, 7);
		const float h3 = Rand(seed, key, 3, 7);
		const float sk = st.lmax * (0.05f + 0.92f * (static_cast<float>(k) + 0.2f + 0.6f * h1) / static_cast<float>(kThornsPerStrand));
		const float grow = enabled ? Clamp01((st.gl - sk) / 0.35f) : 0.0f;
		if (grow <= 0.001f)
		{
			Collapse(out, kThornVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sk);
		const V3 t = StrandTangent(st, sk, sp.axis);
		V3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f) * 1.7f;
		const V3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const V3 base = sp.pos + dir0 * (sp.tube * 0.8f);
		const float len = st.vr * (2.4f + 1.6f * h3) * grow;
		const float br = std::min(st.vr * 0.55f, sp.tube * 0.9f + 0.005f) * grow;
		const V3 a1 = Normalize(dir0 - t * 0.35f, dir0);
		const V3 a2 = Normalize(dir0 * 0.55f - t * 0.85f, a1);
		const V3 am = Normalize(a1 + a2, a1);
		const V3 mid = base + a1 * (len * 0.55f);
		const V3 tip = mid + a2 * (len * 0.45f);
		const V3 e1 = Normalize(Cross(a1, t), AnyPerp(a1));
		const V3 e2 = Cross(a1, e1);
		const V3 f1 = Normalize(Cross(am, t), AnyPerp(am));
		const V3 f2 = Cross(am, f1);
		const float slope = len > 1e-5f ? br / len : 0.0f;
		for (int q = 0; q < kThornSides; ++q)
		{
			const float phi = kTwoPi * static_cast<float>(q) / static_cast<float>(kThornSides);
			const float c = std::cos(phi);
			const float s = std::sin(phi);
			const V3 d0 = e1 * c + e2 * s;
			const V3 d1 = f1 * c + f2 * s;
			const float u = static_cast<float>(q) / static_cast<float>(kThornSides);
			SetV(out[q], base + d0 * br, Normalize(d0 + a1 * slope, d0), u, 0.0f);
			SetV(out[kThornSides + q], mid + d1 * (br * 0.42f), Normalize(d1 + am * slope, d1), u, 0.55f);
		}
		SetV(out[kThornSides * 2], tip, a2, 0.5f, 1.0f);
	}
}

void WriteLeaves(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled, const V3& collapse)
{
	for (int k = 0; k < kLeavesPerStrand; ++k)
	{
		MeshVertex* out = StrandLeaf(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = Rand(seed, key, 1, 11);
		const float h2 = Rand(seed, key, 2, 11);
		const float h3 = Rand(seed, key, 3, 11);
		const float h4 = Rand(seed, key, 4, 11);
		const float sl = st.lmax * (0.12f + 0.82f * (static_cast<float>(k) + 0.5f * h1) / static_cast<float>(kLeavesPerStrand));
		const float grow = enabled ? Clamp01((st.gl - sl) / 0.45f) : 0.0f;
		if (grow <= 0.001f)
		{
			Collapse(out, kLeafVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sl);
		const V3 t = StrandTangent(st, sl, sp.axis);
		V3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f) * 1.2f;
		const V3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const V3 base = sp.pos + dir0 * (sp.tube * 0.9f);
		const float along = h4 < 0.5f ? 0.8f : -0.8f;
		const V3 axis = Normalize(t * along + dir0 * 0.45f, dir0);
		const V3 w = Normalize(Cross(dir0, t), b);
		const float len = st.vr * (4.5f + 2.0f * h3) * grow;
		const float half = len * 0.3f;
		const V3 tipOff = axis * len + dir0 * (len * 0.15f);
		const V3 nrm = Normalize(Cross(w, Normalize(tipOff, axis)), dir0);
		SetV(out[0], base - w * half, nrm, 0.0f, 0.0f);
		SetV(out[1], base + w * half, nrm, 0.5f, 0.0f);
		SetV(out[2], base + tipOff - w * half, nrm, 0.0f, 1.0f);
		SetV(out[3], base + tipOff + w * half, nrm, 0.5f, 1.0f);
	}
}

void WriteFlowers(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled,
	const V3& collapse)
{
	for (int k = 0; k < kFlowersPerStrand; ++k)
	{
		MeshVertex* out = StrandFlower(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = Rand(seed, key, 1, 13);
		const float h2 = Rand(seed, key, 2, 13);
		const float h3 = Rand(seed, key, 3, 13);
		const float sf = st.lmax * (0.3f + 0.45f * static_cast<float>(k) + 0.15f * h1);
		const float grow = enabled ? Clamp01((st.gl - sf - 0.3f) / 0.5f) : 0.0f;
		if (grow <= 0.001f)
		{
			Collapse(out, kFlowerVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sf);
		const V3 t = StrandTangent(st, sf, sp.axis);
		V3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f);
		const V3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const V3 center = sp.pos + dir0 * (sp.tube + st.vr * 0.3f);
		const V3 e1 = Normalize(Cross(dir0, t), b);
		const V3 e2 = Cross(e1, dir0);
		const float size = st.vr * (3.2f + 1.2f * h3) * grow;
		const float rc = std::cos(0.6283f);
		const float rs = std::sin(0.6283f);
		const V3 g1 = e1 * rc + e2 * rs;
		const V3 g2 = e2 * rc - e1 * rs;
		const V3 c2 = center + dir0 * (st.vr * 0.15f);
		const float s2 = size * 0.72f;
		SetV(out[0], center - e1 * size - e2 * size, dir0, 0.5f, 0.0f);
		SetV(out[1], center + e1 * size - e2 * size, dir0, 1.0f, 0.0f);
		SetV(out[2], center + e1 * size + e2 * size, dir0, 1.0f, 1.0f);
		SetV(out[3], center - e1 * size + e2 * size, dir0, 0.5f, 1.0f);
		SetV(out[4], c2 - g1 * s2 - g2 * s2, dir0, 0.5f, 0.0f);
		SetV(out[5], c2 + g1 * s2 - g2 * s2, dir0, 1.0f, 0.0f);
		SetV(out[6], c2 + g1 * s2 + g2 * s2, dir0, 1.0f, 1.0f);
		SetV(out[7], c2 - g1 * s2 + g2 * s2, dir0, 0.5f, 1.0f);
	}
}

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

bool FloorZ(PlayerClient* sp, const std::vector<BoneChain>& chains, float& out)
{
	float toe = 1.0e9f;
	for (const BoneChain& c : chains)
		if ((c.kind == BoneChainKind::LegLeft || c.kind == BoneChainKind::LegRight) && !c.pts.empty())
			toe = std::min(toe, c.pts.back()[2]);
	const float h = SpawnHeight(sp);
	if (CDisplay* display = pDisplay.get())
	{
		const float f = display->GetFloorHeight(sp->Y, sp->X, sp->Z + 0.5f, 0.0f);
		if (f > -32000.0f && f <= sp->Z + 0.5f && sp->Z - f <= std::max(h, 6.0f) * 2.0f && (toe > 1.0e8f || f <= toe + 0.5f))
		{
			out = f;
			return true;
		}
	}
	if (toe < 1.0e8f)
	{
		out = toe - 0.05f;
		return true;
	}
	return false;
}

void ChainWindow(int slot, float& g0, float& g1)
{
	switch (slot)
	{
	case 0: g0 = 0.30f; g1 = 0.72f; break;
	case 1:
	case 2: g0 = 0.55f; g1 = 1.00f; break;
	default: g0 = 0.00f; g1 = 0.45f; break;
	}
}

V3 ToV3(const std::array<float, 3>& a) { return { a[0], a[1], a[2] }; }

V3 BodyForward(PlayerClient* sp, const std::vector<BoneChain>& chains)
{
	const BoneChain* l[2] = { nullptr, nullptr };
	const BoneChain* a[2] = { nullptr, nullptr };
	for (const BoneChain& c : chains)
	{
		if (c.pts.empty())
			continue;
		if (c.kind == BoneChainKind::LegLeft) l[0] = &c;
		if (c.kind == BoneChainKind::LegRight) l[1] = &c;
		if (c.kind == BoneChainKind::ArmLeft) a[0] = &c;
		if (c.kind == BoneChainKind::ArmRight) a[1] = &c;
	}
	const V3 up = { 0.0f, 0.0f, 1.0f };
	const float h = sp->Heading * (kTwoPi / 512.0f);
	const V3 heading = { std::sin(h), std::cos(h), 0.0f };
	V3 side = { 0.0f, 0.0f, 0.0f };
	if (l[0] && l[1])
		side = ToV3(l[0]->pts.front()) - ToV3(l[1]->pts.front());
	else if (a[0] && a[1])
		side = ToV3(a[0]->pts.front()) - ToV3(a[1]->pts.front());
	side.z = 0.0f;
	if (Length(side) < 1e-3f)
		return heading;
	return Normalize(Cross(Normalize(side, heading), up), heading);
}

bool Generate(const VineDesc& d, PlayerClient* sp, const std::vector<BoneChain>& chains, std::vector<MeshVertex>& verts,
	MeshDraw& draw)
{
	const bool full = eqgfx::perf::Get().meshDetail == eqgfx::perf::MeshDetail_Full;
	float floor = 0.0f;
	const bool haveFloor = FloorZ(sp, chains, floor);
	const V3 fwd = BodyForward(sp, chains);

	ChainPath paths[kSlots];
	std::vector<V3> pts;
	std::vector<float> rad;
	for (const BoneChain& c : chains)
	{
		const int slot = static_cast<int>(c.kind);
		if (slot < 0 || slot >= kSlots || paths[slot].valid || c.pts.size() < 2)
			continue;
		if (d.roots && (slot == 1 || slot == 2 || (slot == 0 && d.reach <= 1.0f)))
			continue;
		pts.clear();
		rad.clear();
		const bool useRadii = c.radii.size() == c.pts.size();
		const bool leg = c.kind == BoneChainKind::LegLeft || c.kind == BoneChainKind::LegRight;
		for (size_t i = 0; i < c.pts.size(); ++i)
		{
			const size_t src = leg ? c.pts.size() - 1 - i : i;
			pts.push_back(ToV3(c.pts[src]));
			rad.push_back(std::max(0.02f, useRadii ? c.radii[src] : c.radius));
		}
		if (leg)
		{
			V3 anchor = pts.front();
			const float r0 = rad.front();
			float z = anchor.z - r0 * 0.5f;
			if (haveFloor)
				z = std::min(z, floor - (d.roots ? 0.3f : 0.12f));
			anchor.z = std::max(z, pts.front().z - (d.roots ? 1.5f : 1.0f));
			pts.insert(pts.begin(), anchor);
			rad.insert(rad.begin(), r0);
		}
		BuildPath(pts, rad, fwd, std::max(0.02f, c.radius), paths[slot]);
	}

	V3 collapse = { sp->X, sp->Y, haveFloor ? floor : sp->Z };
	bool any = false;
	for (int s = 0; s < kSlots && !any; ++s)
		if (paths[s].valid)
		{
			collapse = paths[s].p[0];
			any = true;
		}
	if (!any)
		return false;

	verts.resize(kTotalVerts);
	const float growth = Clamp01(d.growth);
	const float endFrac[kStrandsPerChain] = { 1.0f, 0.9f, 0.78f };
	for (int slot = 0; slot < kSlots; ++slot)
	{
		const ChainPath& path = paths[slot];
		float g0, g1;
		ChainWindow(slot, g0, g1);
		if (d.roots)
		{
			g0 = slot == 0 ? 0.5f : 0.0f;
			g1 = slot == 0 ? 1.0f : 0.6f;
		}
		const float capFrac = !d.roots ? 1.0f
			: (slot == 0 ? std::clamp(d.reach - 1.0f, 0.05f, 0.5f) : std::clamp(d.reach, 0.2f, 0.95f));
		const float gChain = Clamp01((growth - g0) / (g1 - g0));
		for (int j = 0; j < kStrandsPerChain; ++j)
		{
			const int strand = slot * kStrandsPerChain + j;
			if (!path.valid)
			{
				CollapseStrand(verts, strand, collapse);
				continue;
			}
			const uint32_t key = static_cast<uint32_t>(strand);
			Strand st;
			st.path = &path;
			st.vr = std::clamp(path.avgR * 0.2f, 0.03f, 0.35f) * (0.8f + 0.35f * Rand(d.seed, key, 1, 3));
			st.root = d.roots;
			if (d.roots)
				st.vr = std::min(st.vr * 1.9f, 0.6f);
			const float wrapAvg = std::max(path.avgR * 1.15f, path.avgR + st.vr * 0.9f);
			st.phase = kTwoPi * static_cast<float>(j) / static_cast<float>(kStrandsPerChain) + (Rand(d.seed, key, 2, 3) - 0.5f) * 0.8f;
			st.dir = j == 1 ? -1.0f : 1.0f;
			st.pitch = std::clamp(kTwoPi * wrapAvg * (d.roots ? 0.95f : 0.6f), 0.35f, 12.0f);
			st.depth = slot == 0 ? 0.72f : 1.0f;
			st.lmax = path.length * endFrac[j] * capFrac;
			if (d.roots && slot != 0 && path.length > 0.1f)
			{
				const float ang = st.phase + (Rand(d.seed, key, 6, 3) - 0.5f) * 0.9f;
				const float dist = path.avgR * (2.2f + 2.0f * Rand(d.seed, key, 7, 3));
				V3 nn = path.n[0];
				const V3 bb = Cross(path.t[0], nn);
				V3 dir = nn * std::cos(ang) + bb * std::sin(ang);
				dir.z = 0.0f;
				st.spread = Normalize(dir, V3{ 1.0f, 0.0f, 0.0f }) * dist;
				st.spreadLen = std::min(path.length * 0.35f, std::max(0.6f, path.avgR * 4.0f));
			}
			st.w1 = Rand(d.seed, key, 3, 3) * kTwoPi;
			st.w2 = Rand(d.seed, key, 4, 3) * kTwoPi;
			st.w3 = Rand(d.seed, key, 5, 3) * kTwoPi;
			const float ratio = kTwoPi * wrapAvg / st.pitch;
			st.stretch = std::sqrt(1.0f + ratio * ratio);
			const float delay = 0.12f * static_cast<float>(j);
			const float gl = Clamp01((gChain - delay) / (1.0f - delay));
			st.gl = st.lmax * gl * (2.0f - gl);
			if (st.gl <= 1e-3f)
			{
				CollapseStrand(verts, strand, path.p[0]);
				continue;
			}
			const V3 start = StrandAt(st, 0.0f).pos;
			WriteTube(st, verts, strand);
			WriteThorns(st, verts, strand, d.seed, full && d.thorns && !d.roots, start);
			WriteLeaves(st, verts, strand, d.seed, full && !d.roots && !d.charred, start);
			WriteFlowers(st, verts, strand, d.seed, full && d.flowers && !d.roots && !d.charred, start);
		}
	}

	draw = MeshDraw{};
	draw.vertCount = kTotalVerts;
	draw.alpha = 1.0f;
	draw.dissolve = Clamp01(d.wither);
	for (int k = 0; k < 4; ++k)
	{
		draw.tint[k] = d.tint[k];
		draw.glow[k] = d.glow[k];
	}
	if (haveFloor)
	{
		draw.clipZ = floor - 0.02f;
		draw.soilBand = std::clamp(SpawnHeight(sp) * (d.roots ? 0.1f : 0.06f), 0.15f, d.roots ? 0.9f : 0.6f);
	}
	SetMeshOrigin(draw, verts);
	return true;
}

} // namespace

void Vines::Build(const std::vector<VineDesc>& descs)
{
	V3 cam = { 0.0f, 0.0f, 0.0f };
	const bool haveCam = CameraPos(cam);
	std::vector<BoneChain> chains;
	int chainSpawn = -1;
	bool chainOk = false;
	size_t n = 0;
	for (const VineDesc& d : descs)
	{
		if (n >= kMaxVineDraws)
			break;
		if (d.growth <= 0.0f || d.wither >= 1.0f)
			continue;
		PlayerClient* sp = GetSpawnByID(static_cast<uint32_t>(d.spawnId));
		if (!sp)
			continue;
		if (haveCam)
		{
			const float dx = sp->X - cam.x;
			const float dy = sp->Y - cam.y;
			const float dz = sp->Z - cam.z;
			if (dx * dx + dy * dy + dz * dz > kCullDistance * kCullDistance)
				continue;
		}
		if (chainSpawn != d.spawnId)
		{
			chainSpawn = d.spawnId;
			chainOk = SpawnBoneChains(sp, chains) || SpawnCapsuleChains(sp, chains);
		}
		if (!chainOk)
			continue;
		if (m_build.size() <= n)
			m_build.resize(n + 1);
		Draw& dr = m_build[n];
		if (!Generate(d, sp, chains, dr.verts, dr.draw))
			continue;
		dr.style = d.roots ? 2 : (d.charred ? 1 : 0);
		++n;
	}
	m_buildCount = n;

	std::scoped_lock lock(m_mutex);
	std::swap(m_build, m_ready);
	std::swap(m_buildCount, m_readyCount);
	m_fresh = true;
}

void Vines::Clear()
{
	std::scoped_lock lock(m_mutex);
	m_readyCount = 0;
	m_fresh = true;
}

bool Vines::EnsureAsset(MeshFX& mesh, int style)
{
	if (style < 0 || style >= kVineStyles)
		style = 0;
	if (m_owner != &mesh)
	{
		for (int& a : m_asset)
			a = -1;
		m_owner = &mesh;
	}
	if (m_asset[style] >= 0 && mesh.HasAsset(m_asset[style]))
		return true;
	if (!m_modelReady)
	{
		BuildModel(m_model);
		m_modelReady = true;
	}
	if (m_textures[style].empty())
	{
		m_textures[style].push_back(MakeBark(style));
		m_textures[style].push_back(MakeThorn(style));
		m_textures[style].push_back(MakeLeafAtlas());
	}
	m_asset[style] = mesh.AddAsset(m_model, m_textures[style]);
	return m_asset[style] >= 0;
}

void Vines::Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec)
{
	{
		std::scoped_lock lock(m_mutex);
		if (m_fresh)
		{
			std::swap(m_ready, m_render);
			std::swap(m_readyCount, m_renderCount);
			m_fresh = false;
		}
	}
	if (m_renderCount == 0)
		return;

	MeshDraw draws[kMaxVineDraws];
	size_t n = 0;
	for (size_t i = 0; i < m_renderCount && i < m_render.size() && n < kMaxVineDraws; ++i)
	{
		const Draw& d = m_render[i];
		if (d.verts.size() != kTotalVerts)
			continue;
		const int style = d.style >= 0 && d.style < kVineStyles ? d.style : 0;
		if (!EnsureAsset(mesh, style))
			continue;
		draws[n] = d.draw;
		draws[n].asset = m_asset[style];
		draws[n].verts = d.verts.data();
		draws[n].vertCount = kTotalVerts;
		++n;
	}
	if (n > 0)
		mesh.Render(draws, n, viewProj, camPos, static_cast<double>(timeSec));
}

} // namespace eqgfx::gpu
