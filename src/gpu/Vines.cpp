#include "Vines.h"

#include "Bones.h"

#include "../MQEQGFX.h"
#include "../PerfOptions.h"

#include "eqlib/graphics/CameraInterface.h"
#include "TexGen.h"
#include "FxCamera.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace eqgfx::gpu {

static constexpr float kPi = 3.14159265f;
static constexpr float kTwoPi = 6.28318531f;

static constexpr int kSlots = 5;
static constexpr int kStrandsPerChain = 3;
static constexpr int kStrands = kSlots * kStrandsPerChain;
static constexpr int kRings = 32;
static constexpr int kSides = 8;
static constexpr int kRingVerts = kSides + 1;
static constexpr int kTubeVertsPerStrand = kRings * kRingVerts;
static constexpr int kThornsPerStrand = 12;
static constexpr int kThornSides = 5;
static constexpr int kThornVerts = kThornSides * 2 + 1;
static constexpr int kLeavesPerStrand = 5;
static constexpr int kLeafVerts = 4;
static constexpr int kFlowersPerStrand = 2;
static constexpr int kFlowerVerts = 8;

static constexpr uint32_t kThornBase = static_cast<uint32_t>(kStrands * kTubeVertsPerStrand);
static constexpr uint32_t kLeafBase = kThornBase + static_cast<uint32_t>(kStrands * kThornsPerStrand * kThornVerts);
static constexpr uint32_t kFlowerBase = kLeafBase + static_cast<uint32_t>(kStrands * kLeavesPerStrand * kLeafVerts);
static constexpr uint32_t kTotalVerts = kFlowerBase + static_cast<uint32_t>(kStrands * kFlowersPerStrand * kFlowerVerts);
static_assert(kTotalVerts <= 10000, "vine vertex budget");

static constexpr int   kPathSamples = 48;
static constexpr float kCullDistance = 600.0f;

static dds::Image MakeBark(int style)
{
	const uint32_t w = 128;
	const uint32_t h = 256;
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 brown = style == 2 ? glm::vec3{ 0.25f, 0.17f, 0.10f } : glm::vec3{ 0.27f, 0.19f, 0.11f };
	const glm::vec3 moss = style == 2 ? glm::vec3{ 0.20f, 0.26f, 0.10f } : glm::vec3{ 0.17f, 0.25f, 0.09f };
	const glm::vec3 crack = { 0.055f, 0.04f, 0.028f };
	const glm::vec3 char0 = { 0.055f, 0.045f, 0.04f };
	const glm::vec3 ash = { 0.24f, 0.22f, 0.21f };
	const glm::vec3 ember = { 1.0f, 0.42f, 0.08f };
	const glm::vec3 dirt = { 0.21f, 0.16f, 0.11f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float ridgeN = FractalNoise(u, v, 10, 3, 11u, 4);
			const float ridge = 1.0f - std::fabs(2.0f * ridgeN - 1.0f);
			const float furrow = SmoothStepRange(0.78f, 0.96f, ridge);
			const float mossAmt = SmoothStepRange(0.52f, 0.72f, FractalNoise(u, v, 4, 2, 23u, 3));
			const float fine = FractalNoise(u, v, 32, 16, 37u, 2);
			const float band = 0.5f + 0.5f * std::sin(v * kTwoPi * 6.0f + ridgeN * 4.0f);
			glm::vec3 col;
			if (style == 1)
			{
				col = Lerp(char0, ash, SmoothStepRange(0.45f, 0.85f, ridge) * (0.5f + 0.5f * fine));
				const float glowAmt = furrow * (0.6f + 0.4f * FractalNoise(u, v, 8, 4, 59u, 2));
				col = Lerp(col, ember, glowAmt);
			}
			else
			{
				col = Lerp(brown, moss, mossAmt * (style == 2 ? 1.3f : 1.0f)) * ((0.78f + 0.44f * fine) * (0.94f + 0.12f * band) * (0.86f + 0.28f * ridgeN));
				if (style == 2)
				{
					const float knot = SmoothStepRange(0.8f, 0.9f, FractalNoise(u, v, 3, 6, 61u, 3));
					col = Lerp(col, crack * 1.6f, knot * 0.7f);
					col = Lerp(col, dirt * (0.8f + 0.4f * fine), SmoothStepRange(0.55f, 0.75f, FractalNoise(u, v, 5, 3, 67u, 3)) * 0.6f);
				}
				col = Lerp(col, crack, furrow * 0.85f);
			}
			PutPixel(img, x, y, col, 1.0f);
		}
	}
	return img;
}

static dds::Image MakeThorn(int style)
{
	const uint32_t w = 32;
	const uint32_t h = 64;
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 pale = style == 1 ? glm::vec3{ 0.16f, 0.05f, 0.02f } : glm::vec3{ 0.82f, 0.74f, 0.56f };
	const glm::vec3 tip = style == 1 ? glm::vec3{ 1.0f, 0.78f, 0.32f } : glm::vec3{ 0.17f, 0.085f, 0.055f };
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			glm::vec3 col = Lerp(pale, tip, SmoothStepRange(0.3f, 1.0f, v));
			const float mid = std::sin(kPi * v);
			col = col + glm::vec3{ 0.06f, -0.02f, -0.03f } * mid;
			col = col * (0.86f + 0.26f * FractalNoise(u, v, 6, 2, 51u, 2));
			PutPixel(img, x, y, col, 1.0f);
		}
	}
	return img;
}

static dds::Image MakeLeafAtlas()
{
	const uint32_t w = 256;
	const uint32_t h = 128;
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 leafDeep = { 0.15f, 0.34f, 0.08f };
	const glm::vec3 leafEdge = { 0.30f, 0.50f, 0.15f };
	const glm::vec3 rib = { 0.42f, 0.56f, 0.22f };
	const glm::vec3 petalIn = { 0.84f, 0.28f, 0.50f };
	const glm::vec3 petalOut = { 0.99f, 0.88f, 0.94f };
	const glm::vec3 pollen = { 0.96f, 0.80f, 0.22f };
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
				glm::vec3 col = Lerp(leafDeep, leafEdge, rel * rel);
				col = col * (0.82f + 0.36f * FractalNoise(lx, ly, 8, 8, 71u, 3));
				const float vein = (ly * 10.0f - dx * 7.0f) - std::floor(ly * 10.0f - dx * 7.0f);
				if (vein < 0.08f && dx > 0.012f)
					col = col * 1.22f;
				if (dx < 0.012f || stem)
					col = rib;
				if (rel > 0.9f)
					col = col * 0.8f;
				PutPixel(img, x, y, col, (inside || stem) ? 1.0f : 0.0f);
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
				glm::vec3 col;
				if (r < 0.09f)
					col = pollen * (0.75f + 0.5f * FractalNoise(cx + 0.5f, ly, 16, 16, 91u, 2));
				else
					col = Lerp(petalIn, petalOut, SmoothStepRange(0.1f, 0.9f, rr)) * (0.92f + 0.08f * std::cos(th * 30.0f));
				PutPixel(img, x, y, col, inside ? 1.0f : 0.0f);
			}
		}
	}
	return img;
}

static void BuildModel(eqg::Model& m)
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
	glm::vec3    p[kPathSamples];
	glm::vec3    t[kPathSamples];
	glm::vec3    n[kPathSamples];
	float r[kPathSamples];
};

struct PathSample
{
	glm::vec3    p, t, n, b;
	float r;
};

static bool BuildPath(const std::vector<glm::vec3>& pts, const std::vector<float>& rad, const glm::vec3& ref, float avgR, ChainPath& out)
{
	out.valid = false;
	const size_t n = pts.size();
	if (n < 2 || rad.size() != n)
		return false;
	std::vector<float> cum(n, 0.0f);
	for (size_t i = 1; i < n; ++i)
		cum[i] = cum[i - 1] + glm::length(pts[i] - pts[i - 1]);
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
		glm::vec3 prev = out.p[0];
		for (int i = 1; i + 1 < kPathSamples; ++i)
		{
			const glm::vec3 cur = out.p[i];
			out.p[i] = prev * 0.25f + cur * 0.5f + out.p[i + 1] * 0.25f;
			prev = cur;
		}
	}

	glm::vec3 lastT = { 0.0f, 0.0f, 1.0f };
	for (int i = 0; i < kPathSamples; ++i)
	{
		const glm::vec3 a = out.p[i > 0 ? i - 1 : 0];
		const glm::vec3 b = out.p[i + 1 < kPathSamples ? i + 1 : kPathSamples - 1];
		out.t[i] = Normalize(b - a, lastT);
		lastT = out.t[i];
	}

	glm::vec3 n0 = ref - out.t[0] * glm::dot(ref, out.t[0]);
	if (glm::length(n0) <= 0.3f)
	{
		const glm::vec3 up = std::fabs(out.t[0].z) < 0.85f ? glm::vec3{ 0.0f, 0.0f, 1.0f } : glm::vec3{ 1.0f, 0.0f, 0.0f };
		n0 = up - out.t[0] * glm::dot(up, out.t[0]);
	}
	out.n[0] = Normalize(n0, AnyPerpendicular(out.t[0]));
	for (int i = 1; i < kPathSamples; ++i)
	{
		const glm::vec3& prev = out.n[i - 1];
		out.n[i] = Normalize(prev - out.t[i] * glm::dot(prev, out.t[i]), AnyPerpendicular(out.t[i]));
	}

	out.length = L;
	out.avgR = avgR;
	out.valid = true;
	return true;
}

static PathSample Sample(const ChainPath& path, float s)
{
	const float f = Clamp01(s / path.length) * static_cast<float>(kPathSamples - 1);
	const int i = std::min(static_cast<int>(f), kPathSamples - 2);
	const float a = f - static_cast<float>(i);
	PathSample o;
	o.p = Lerp(path.p[i], path.p[i + 1], a);
	o.t = Normalize(Lerp(path.t[i], path.t[i + 1], a), path.t[i]);
	const glm::vec3 nn = Lerp(path.n[i], path.n[i + 1], a);
	o.n = Normalize(nn - o.t * glm::dot(nn, o.t), AnyPerpendicular(o.t));
	o.b = glm::cross(o.t, o.n);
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
	glm::vec3    spread = { 0.0f, 0.0f, 0.0f };
	float spreadLen = 0.0f;
};

struct StrandPoint
{
	glm::vec3    pos;
	glm::vec3    radial;
	glm::vec3    axis;
	float tube;
};

static float TubeRadius(const Strand& st, float s)
{
	if (st.gl <= 1e-4f || st.lmax <= 1e-4f)
		return 0.0f;
	const float body = 1.0f - (st.root ? 0.72f : 0.45f) * Clamp01(s / st.lmax);
	const float startLen = std::max(0.02f, std::min(0.3f, st.lmax * 0.2f));
	const float start = st.root ? 1.0f : 0.35f + 0.65f * SmoothStep01(s / startLen);
	const float tipLen = std::min(0.6f, std::max(0.05f, st.gl * 0.5f));
	const float tip = std::pow(Clamp01((st.gl - s) / tipLen), 0.7f);
	return st.vr * body * start * tip;
}

static StrandPoint StrandAt(const Strand& st, float s)
{
	const PathSample ps = Sample(*st.path, s);
	const float th = st.phase + st.dir * kTwoPi * s / st.pitch + 0.25f * std::sin(s * 2.3f + st.w3);
	const glm::vec3 off = ps.n * (std::cos(th) * st.depth) + ps.b * std::sin(th);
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

static glm::vec3 StrandTangent(const Strand& st, float s, const glm::vec3& fallback)
{
	const float e = 0.03f;
	const StrandPoint a = StrandAt(st, std::max(0.0f, s - e));
	const StrandPoint b = StrandAt(st, std::min(st.path->length, s + e));
	return Normalize(b.pos - a.pos, fallback);
}

static void TubeFrame(const glm::vec3& t, const glm::vec3& radial, glm::vec3& n, glm::vec3& b)
{
	n = Normalize(radial - t * glm::dot(radial, t), AnyPerpendicular(t));
	b = glm::cross(t, n);
}

static MeshVertex* StrandTube(std::vector<MeshVertex>& verts, int strand)
{
	return verts.data() + static_cast<size_t>(strand) * kTubeVertsPerStrand;
}

static MeshVertex* StrandThorn(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kThornBase + static_cast<size_t>(strand * kThornsPerStrand + k) * kThornVerts;
}

static MeshVertex* StrandLeaf(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kLeafBase + static_cast<size_t>(strand * kLeavesPerStrand + k) * kLeafVerts;
}

static MeshVertex* StrandFlower(std::vector<MeshVertex>& verts, int strand, int k)
{
	return verts.data() + kFlowerBase + static_cast<size_t>(strand * kFlowersPerStrand + k) * kFlowerVerts;
}

static void CollapseStrand(std::vector<MeshVertex>& verts, int strand, const glm::vec3& p)
{
	CollapseVertices(StrandTube(verts, strand), kTubeVertsPerStrand, p);
	for (int k = 0; k < kThornsPerStrand; ++k)
		CollapseVertices(StrandThorn(verts, strand, k), kThornVerts, p);
	for (int k = 0; k < kLeavesPerStrand; ++k)
		CollapseVertices(StrandLeaf(verts, strand, k), kLeafVerts, p);
	for (int k = 0; k < kFlowersPerStrand; ++k)
		CollapseVertices(StrandFlower(verts, strand, k), kFlowerVerts, p);
}

static void WriteTube(const Strand& st, std::vector<MeshVertex>& verts, int strand)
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
		const glm::vec3 a = pts[i > 0 ? i - 1 : 0].pos;
		const glm::vec3 b = pts[i + 1 < kRings ? i + 1 : kRings - 1].pos;
		const glm::vec3 t = Normalize(b - a, pts[i].axis);
		glm::vec3 n, bn;
		TubeFrame(t, pts[i].radial, n, bn);
		const float v = ss[i] * st.stretch / (2.0f * circ);
		for (int k = 0; k <= kSides; ++k)
		{
			const float phi = kTwoPi * static_cast<float>(k) / static_cast<float>(kSides);
			const glm::vec3 d = n * std::cos(phi) + bn * std::sin(phi);
			SetMeshVertex(out[i * kRingVerts + k], pts[i].pos + d * pts[i].tube, d, static_cast<float>(k) / static_cast<float>(kSides), v);
		}
	}
}

static void WriteThorns(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled,
	const glm::vec3& collapse)
{
	for (int k = 0; k < kThornsPerStrand; ++k)
	{
		MeshVertex* out = StrandThorn(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = SeededRandom(seed, key, 1, 7);
		const float h2 = SeededRandom(seed, key, 2, 7);
		const float h3 = SeededRandom(seed, key, 3, 7);
		const float sk = st.lmax * (0.05f + 0.92f * (static_cast<float>(k) + 0.2f + 0.6f * h1) / static_cast<float>(kThornsPerStrand));
		const float grow = enabled ? Clamp01((st.gl - sk) / 0.35f) : 0.0f;
		if (grow <= 0.001f)
		{
			CollapseVertices(out, kThornVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sk);
		const glm::vec3 t = StrandTangent(st, sk, sp.axis);
		glm::vec3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f) * 1.7f;
		const glm::vec3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const glm::vec3 base = sp.pos + dir0 * (sp.tube * 0.8f);
		const float len = st.vr * (2.4f + 1.6f * h3) * grow;
		const float br = std::min(st.vr * 0.55f, sp.tube * 0.9f + 0.005f) * grow;
		const glm::vec3 a1 = Normalize(dir0 - t * 0.35f, dir0);
		const glm::vec3 a2 = Normalize(dir0 * 0.55f - t * 0.85f, a1);
		const glm::vec3 am = Normalize(a1 + a2, a1);
		const glm::vec3 mid = base + a1 * (len * 0.55f);
		const glm::vec3 tip = mid + a2 * (len * 0.45f);
		const glm::vec3 e1 = Normalize(glm::cross(a1, t), AnyPerpendicular(a1));
		const glm::vec3 e2 = glm::cross(a1, e1);
		const glm::vec3 f1 = Normalize(glm::cross(am, t), AnyPerpendicular(am));
		const glm::vec3 f2 = glm::cross(am, f1);
		const float slope = len > 1e-5f ? br / len : 0.0f;
		for (int q = 0; q < kThornSides; ++q)
		{
			const float phi = kTwoPi * static_cast<float>(q) / static_cast<float>(kThornSides);
			const float c = std::cos(phi);
			const float s = std::sin(phi);
			const glm::vec3 d0 = e1 * c + e2 * s;
			const glm::vec3 d1 = f1 * c + f2 * s;
			const float u = static_cast<float>(q) / static_cast<float>(kThornSides);
			SetMeshVertex(out[q], base + d0 * br, Normalize(d0 + a1 * slope, d0), u, 0.0f);
			SetMeshVertex(out[kThornSides + q], mid + d1 * (br * 0.42f), Normalize(d1 + am * slope, d1), u, 0.55f);
		}
		SetMeshVertex(out[kThornSides * 2], tip, a2, 0.5f, 1.0f);
	}
}

static void WriteLeaves(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled, const glm::vec3& collapse)
{
	for (int k = 0; k < kLeavesPerStrand; ++k)
	{
		MeshVertex* out = StrandLeaf(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = SeededRandom(seed, key, 1, 11);
		const float h2 = SeededRandom(seed, key, 2, 11);
		const float h3 = SeededRandom(seed, key, 3, 11);
		const float h4 = SeededRandom(seed, key, 4, 11);
		const float sl = st.lmax * (0.12f + 0.82f * (static_cast<float>(k) + 0.5f * h1) / static_cast<float>(kLeavesPerStrand));
		const float grow = enabled ? Clamp01((st.gl - sl) / 0.45f) : 0.0f;
		if (grow <= 0.001f)
		{
			CollapseVertices(out, kLeafVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sl);
		const glm::vec3 t = StrandTangent(st, sl, sp.axis);
		glm::vec3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f) * 1.2f;
		const glm::vec3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const glm::vec3 base = sp.pos + dir0 * (sp.tube * 0.9f);
		const float along = h4 < 0.5f ? 0.8f : -0.8f;
		const glm::vec3 axis = Normalize(t * along + dir0 * 0.45f, dir0);
		const glm::vec3 w = Normalize(glm::cross(dir0, t), b);
		const float len = st.vr * (4.5f + 2.0f * h3) * grow;
		const float half = len * 0.3f;
		const glm::vec3 tipOff = axis * len + dir0 * (len * 0.15f);
		const glm::vec3 nrm = Normalize(glm::cross(w, Normalize(tipOff, axis)), dir0);
		SetMeshVertex(out[0], base - w * half, nrm, 0.0f, 0.0f);
		SetMeshVertex(out[1], base + w * half, nrm, 0.5f, 0.0f);
		SetMeshVertex(out[2], base + tipOff - w * half, nrm, 0.0f, 1.0f);
		SetMeshVertex(out[3], base + tipOff + w * half, nrm, 0.5f, 1.0f);
	}
}

static void WriteFlowers(const Strand& st, std::vector<MeshVertex>& verts, int strand, uint32_t seed, bool enabled,
	const glm::vec3& collapse)
{
	for (int k = 0; k < kFlowersPerStrand; ++k)
	{
		MeshVertex* out = StrandFlower(verts, strand, k);
		const uint32_t key = static_cast<uint32_t>(strand * 64 + k);
		const float h1 = SeededRandom(seed, key, 1, 13);
		const float h2 = SeededRandom(seed, key, 2, 13);
		const float h3 = SeededRandom(seed, key, 3, 13);
		const float sf = st.lmax * (0.3f + 0.45f * static_cast<float>(k) + 0.15f * h1);
		const float grow = enabled ? Clamp01((st.gl - sf - 0.3f) / 0.5f) : 0.0f;
		if (grow <= 0.001f)
		{
			CollapseVertices(out, kFlowerVerts, collapse);
			continue;
		}
		const StrandPoint sp = StrandAt(st, sf);
		const glm::vec3 t = StrandTangent(st, sf, sp.axis);
		glm::vec3 n, b;
		TubeFrame(t, sp.radial, n, b);
		const float alpha = (h2 * 2.0f - 1.0f);
		const glm::vec3 dir0 = n * std::cos(alpha) + b * std::sin(alpha);
		const glm::vec3 center = sp.pos + dir0 * (sp.tube + st.vr * 0.3f);
		const glm::vec3 e1 = Normalize(glm::cross(dir0, t), b);
		const glm::vec3 e2 = glm::cross(e1, dir0);
		const float size = st.vr * (3.2f + 1.2f * h3) * grow;
		const float rc = std::cos(0.6283f);
		const float rs = std::sin(0.6283f);
		const glm::vec3 g1 = e1 * rc + e2 * rs;
		const glm::vec3 g2 = e2 * rc - e1 * rs;
		const glm::vec3 c2 = center + dir0 * (st.vr * 0.15f);
		const float s2 = size * 0.72f;
		SetMeshVertex(out[0], center - e1 * size - e2 * size, dir0, 0.5f, 0.0f);
		SetMeshVertex(out[1], center + e1 * size - e2 * size, dir0, 1.0f, 0.0f);
		SetMeshVertex(out[2], center + e1 * size + e2 * size, dir0, 1.0f, 1.0f);
		SetMeshVertex(out[3], center - e1 * size + e2 * size, dir0, 0.5f, 1.0f);
		SetMeshVertex(out[4], c2 - g1 * s2 - g2 * s2, dir0, 0.5f, 0.0f);
		SetMeshVertex(out[5], c2 + g1 * s2 - g2 * s2, dir0, 1.0f, 0.0f);
		SetMeshVertex(out[6], c2 + g1 * s2 + g2 * s2, dir0, 1.0f, 1.0f);
		SetMeshVertex(out[7], c2 - g1 * s2 + g2 * s2, dir0, 0.5f, 1.0f);
	}
}

static bool FloorZ(PlayerClient* sp, const std::vector<BoneChain>& chains, float& out)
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

static void ChainWindow(int slot, float& g0, float& g1)
{
	switch (slot)
	{
	case 0: g0 = 0.30f; g1 = 0.72f; break;
	case 1:
	case 2: g0 = 0.55f; g1 = 1.00f; break;
	default: g0 = 0.00f; g1 = 0.45f; break;
	}
}

static glm::vec3 BodyForward(PlayerClient* sp, const std::vector<BoneChain>& chains)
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
	const glm::vec3 up = { 0.0f, 0.0f, 1.0f };
	const float h = sp->Heading * (kTwoPi / 512.0f);
	const glm::vec3 heading = { std::sin(h), std::cos(h), 0.0f };
	glm::vec3 side = { 0.0f, 0.0f, 0.0f };
	if (l[0] && l[1])
		side = l[0]->pts.front() - l[1]->pts.front();
	else if (a[0] && a[1])
		side = a[0]->pts.front() - a[1]->pts.front();
	side.z = 0.0f;
	if (glm::length(side) < 1e-3f)
		return heading;
	return Normalize(glm::cross(Normalize(side, heading), up), heading);
}

static bool Generate(const VineDesc& d, PlayerClient* sp, const std::vector<BoneChain>& chains, std::vector<MeshVertex>& verts,
	MeshDraw& draw)
{
	const bool full = eqgfx::perf::Get().meshDetail == eqgfx::perf::MeshDetail_Full;
	float floor = 0.0f;
	const bool haveFloor = FloorZ(sp, chains, floor);
	const glm::vec3 fwd = BodyForward(sp, chains);

	ChainPath paths[kSlots];
	std::vector<glm::vec3> pts;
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
			pts.push_back(c.pts[src]);
			rad.push_back(std::max(0.02f, useRadii ? c.radii[src] : c.radius));
		}
		if (leg)
		{
			glm::vec3 anchor = pts.front();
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

	glm::vec3 collapse = { sp->X, sp->Y, haveFloor ? floor : sp->Z };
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
			st.vr = std::clamp(path.avgR * 0.2f, 0.03f, 0.35f) * (0.8f + 0.35f * SeededRandom(d.seed, key, 1, 3));
			st.root = d.roots;
			if (d.roots)
				st.vr = std::min(st.vr * 1.9f, 0.6f);
			const float wrapAvg = std::max(path.avgR * 1.15f, path.avgR + st.vr * 0.9f);
			st.phase = kTwoPi * static_cast<float>(j) / static_cast<float>(kStrandsPerChain) + (SeededRandom(d.seed, key, 2, 3) - 0.5f) * 0.8f;
			st.dir = j == 1 ? -1.0f : 1.0f;
			st.pitch = std::clamp(kTwoPi * wrapAvg * (d.roots ? 0.95f : 0.6f), 0.35f, 12.0f);
			st.depth = slot == 0 ? 0.72f : 1.0f;
			st.lmax = path.length * endFrac[j] * capFrac;
			if (d.roots && slot != 0 && path.length > 0.1f)
			{
				const float ang = st.phase + (SeededRandom(d.seed, key, 6, 3) - 0.5f) * 0.9f;
				const float dist = path.avgR * (2.2f + 2.0f * SeededRandom(d.seed, key, 7, 3));
				glm::vec3 nn = path.n[0];
				const glm::vec3 bb = glm::cross(path.t[0], nn);
				glm::vec3 dir = nn * std::cos(ang) + bb * std::sin(ang);
				dir.z = 0.0f;
				st.spread = Normalize(dir, glm::vec3{ 1.0f, 0.0f, 0.0f }) * dist;
				st.spreadLen = std::min(path.length * 0.35f, std::max(0.6f, path.avgR * 4.0f));
			}
			st.w1 = SeededRandom(d.seed, key, 3, 3) * kTwoPi;
			st.w2 = SeededRandom(d.seed, key, 4, 3) * kTwoPi;
			st.w3 = SeededRandom(d.seed, key, 5, 3) * kTwoPi;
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
			const glm::vec3 start = StrandAt(st, 0.0f).pos;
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

void Vines::Build(const std::vector<VineDesc>& descs)
{
	glm::vec3 cam = { 0.0f, 0.0f, 0.0f };
	const bool haveCam = CameraPosition(cam);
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
