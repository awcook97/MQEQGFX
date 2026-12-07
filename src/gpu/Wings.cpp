#include "Wings.h"

#include "Bones.h"

#include "../MQEQGFX.h"
#include "../PerfOptions.h"

#include "eqlib/graphics/CameraInterface.h"
#include "TexGen.h"
#include "FxCamera.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace eqgfx::gpu {

static constexpr float kPi = 3.14159265f;
static constexpr float kTwoPi = 6.28318531f;

static constexpr int kPrim = 10;
static constexpr int kSec = 12;
static constexpr int kFlight = kPrim + kSec;
static constexpr int kCovRows = 3;
static constexpr int kCovCount[kCovRows] = { 12, 10, 8 };
static constexpr int kCoverts = 12 + 10 + 8;
static constexpr int kFeathers = kFlight + kCoverts;
static constexpr int kSegs = 4;
static constexpr int kFRows = kSegs + 1;
static constexpr int kFCols = 3;
static constexpr int kFeatherVerts = kFRows * kFCols;
static constexpr int kFeatherWingVerts = kFeathers * kFeatherVerts;
static constexpr uint32_t kFeatherTotal = static_cast<uint32_t>(kFeatherWingVerts * 2);
static_assert(kFeatherTotal <= 8000, "feather wing vertex budget");

static constexpr int kBones = 6;
static constexpr int kBoneRings = 5;
static constexpr int kBoneSides = 5;
static constexpr int kBoneCols = kBoneSides + 1;
static constexpr int kBoneVerts = kBoneRings * kBoneCols;
static constexpr int kFingers = 4;
static constexpr int kPanels = 4;
static constexpr int kPanelRows = 8;
static constexpr int kPanelCols = 7;
static constexpr int kPanelVerts = kPanelRows * kPanelCols;
static constexpr int kPanelBase = kBones * kBoneVerts;
static constexpr int kDemonWingVerts = kPanelBase + kPanels * kPanelVerts;
static constexpr uint32_t kDemonTotal = static_cast<uint32_t>(kDemonWingVerts * 2);
static_assert(kDemonTotal <= 8000, "demonic wing vertex budget");

static constexpr float kRachisFlight = 0.34f;
static constexpr float kRachisCovert = 0.46f;
static constexpr float kCullDistance = 600.0f;

static dds::Image MakeFeather(uint32_t w, uint32_t h, float uR, float baseStart, float fullAt, float roundStart, float fluff,
	uint32_t seed)
{
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 vane = { 0.95f, 0.94f, 0.91f };
	const glm::vec3 shaft = { 0.99f, 0.97f, 0.90f };
	for (uint32_t y = 0; y < h; ++y)
	{
		const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float dx = u - uR;
			const float ext = dx < 0.0f ? uR : 1.0f - uR;
			const float frac = std::fabs(dx) / ext;
			const float widen = SmoothStepRange(baseStart, fullAt, v);
			const float rs = dx < 0.0f ? roundStart * 0.92f : roundStart;
			const float tt = v > rs ? Clamp01((v - rs) / (1.0f - rs)) : 0.0f;
			const float tip = std::sqrt(std::max(0.0f, 1.0f - tt * tt));
			const float vaneW = widen * tip * (dx < 0.0f ? 0.92f : 1.0f);
			const float noise = FractalNoise(u, v, 6, 24, seed, 2) - 0.5f;
			const bool inVane = vaneW > 0.001f && (frac + noise * fluff * frac) < vaneW;
			const float rw = 0.02f * (1.0f - 0.55f * v);
			const bool isShaft = std::fabs(dx) < rw && v < 0.975f;
			if (!inVane && !isShaft)
			{
				PutPixel(img, x, y, vane, 0.0f);
				continue;
			}
			const float barb = 0.5f + 0.5f * std::sin(kTwoPi * (v * 38.0f - frac * 3.2f));
			float shade = (0.72f + 0.28f * SmoothStepRange(0.0f, 0.45f, v)) * (0.93f + 0.07f * barb);
			shade *= 1.0f - 0.12f * frac * frac;
			shade *= 0.94f + 0.12f * FractalNoise(u, v, 8, 16, seed + 77u, 2);
			glm::vec3 col = vane * shade;
			if (isShaft)
				col = shaft * (0.9f + 0.1f * shade);
			PutPixel(img, x, y, col, 1.0f);
		}
	}
	return img;
}

static dds::Image MakeMembrane()
{
	const uint32_t w = 128;
	const uint32_t h = 128;
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 dark = { 0.24f, 0.06f, 0.08f };
	const glm::vec3 light = { 0.46f, 0.14f, 0.13f };
	const glm::vec3 veinCol = { 0.10f, 0.02f, 0.03f };
	const glm::vec3 webCol = { 0.13f, 0.03f, 0.04f };
	for (uint32_t y = 0; y < h; ++y)
	{
		const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float warp = FractalNoise(u, v, 4, 4, 5u, 3) - 0.5f;
			const float uu = u + warp * 0.06f;
			const float mott = FractalNoise(u, v, 6, 6, 17u, 4);
			glm::vec3 col = Lerp(dark, light, mott);
			const float thin = SmoothStepRange(0.4f, 1.0f, v);
			col = col * (0.85f + 0.35f * thin) + glm::vec3{ 0.18f, 0.05f, 0.03f } * (0.5f * SmoothStepRange(0.6f, 1.0f, v));
			const float vf = uu * 5.0f;
			const float d = std::fabs(vf - std::floor(vf + 0.5f));
			const float vein = 1.0f - SmoothStepRange(0.02f, 0.07f + 0.04f * (1.0f - v), d);
			const float n2 = FractalNoise(u, v, 14, 14, 29u, 2);
			const float web = 1.0f - SmoothStepRange(0.0f, 0.04f, std::fabs(n2 - 0.5f));
			col = Lerp(col, veinCol, vein * 0.8f);
			col = Lerp(col, webCol, web * 0.35f);
			PutPixel(img, x, y, col, 1.0f);
		}
	}
	return img;
}

static dds::Image MakeBone()
{
	const uint32_t w = 32;
	const uint32_t h = 64;
	dds::Image img = MakeRgbaImage(w, h);
	const glm::vec3 bone = { 0.60f, 0.52f, 0.42f };
	for (uint32_t y = 0; y < h; ++y)
	{
		const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float n = FractalNoise(u, v, 4, 8, 41u, 3);
			const float ring = 0.5f + 0.5f * std::sin(v * kTwoPi * 6.0f);
			const float streak = std::fabs(std::sin(u * kTwoPi * 3.0f + n * 3.0f));
			glm::vec3 col = bone * ((0.75f + 0.35f * n) * (0.9f + 0.1f * ring) * (0.88f + 0.12f * streak));
			PutPixel(img, x, y, col, 1.0f);
		}
	}
	return img;
}

static void AddGrid(std::vector<uint32_t>& idx, uint32_t base, int rows, int cols)
{
	for (int r = 0; r + 1 < rows; ++r)
	{
		for (int c = 0; c + 1 < cols; ++c)
		{
			const uint32_t a = base + static_cast<uint32_t>(r * cols + c);
			const uint32_t b = a + 1;
			const uint32_t d = a + static_cast<uint32_t>(cols);
			const uint32_t e = d + 1;
			idx.insert(idx.end(), { a, d, b, b, d, e });
		}
	}
}

static void BuildFeatherModel(eqg::Model& m)
{
	m = eqg::Model{};
	m.vertices.assign(kFeatherTotal, eqg::Vertex{});
	m.indices.reserve(static_cast<size_t>(kFeathers) * 2 * (kSegs * (kFCols - 1)) * 6);

	for (int w = 0; w < 2; ++w)
		for (int f = 0; f < kFlight; ++f)
			AddGrid(m.indices, static_cast<uint32_t>(w * kFeatherWingVerts + f * kFeatherVerts), kFRows, kFCols);
	const uint32_t flightCount = static_cast<uint32_t>(m.indices.size());

	for (int w = 0; w < 2; ++w)
		for (int f = kFlight; f < kFeathers; ++f)
			AddGrid(m.indices, static_cast<uint32_t>(w * kFeatherWingVerts + f * kFeatherVerts), kFRows, kFCols);
	const uint32_t covertCount = static_cast<uint32_t>(m.indices.size()) - flightCount;

	m.materials.resize(2);
	m.materials[0].name = "wing_flight";
	m.materials[0].masked = true;
	m.materials[1].name = "wing_covert";
	m.materials[1].masked = true;

	m.submeshes.resize(2);
	m.submeshes[0].name = "flight";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = flightCount;
	m.submeshes[0].materialIndex = 0;
	m.submeshes[1].name = "covert";
	m.submeshes[1].firstIndex = flightCount;
	m.submeshes[1].indexCount = covertCount;
	m.submeshes[1].materialIndex = 1;
}

static void BuildDemonModel(eqg::Model& m)
{
	m = eqg::Model{};
	m.vertices.assign(kDemonTotal, eqg::Vertex{});
	m.indices.reserve(8000);

	for (int w = 0; w < 2; ++w)
		for (int p = 0; p < kPanels; ++p)
			AddGrid(m.indices, static_cast<uint32_t>(w * kDemonWingVerts + kPanelBase + p * kPanelVerts), kPanelRows, kPanelCols);
	const uint32_t membraneCount = static_cast<uint32_t>(m.indices.size());

	for (int w = 0; w < 2; ++w)
		for (int b = 0; b < kBones; ++b)
			AddGrid(m.indices, static_cast<uint32_t>(w * kDemonWingVerts + b * kBoneVerts), kBoneRings, kBoneCols);
	const uint32_t boneCount = static_cast<uint32_t>(m.indices.size()) - membraneCount;

	m.materials.resize(2);
	m.materials[0].name = "wing_membrane";
	m.materials[1].name = "wing_bone";

	m.submeshes.resize(2);
	m.submeshes[0].name = "membrane";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = membraneCount;
	m.submeshes[0].materialIndex = 0;
	m.submeshes[1].name = "bone";
	m.submeshes[1].firstIndex = membraneCount;
	m.submeshes[1].indexCount = boneCount;
	m.submeshes[1].materialIndex = 1;
}

static const BoneChain* FindChain(const std::vector<BoneChain>& chains, BoneChainKind kind, size_t minPts)
{
	for (const BoneChain& c : chains)
		if (c.kind == kind && c.pts.size() >= minPts)
			return &c;
	return nullptr;
}

namespace {
struct Pose
{
	glm::vec3    side, fwd, up, back, anchor;
	float H = 6.0f;
};
}

static void SpineAt(const BoneChain& c, float z, float H, glm::vec3& p, float& r)
{
	const size_t n = c.pts.size();
	const bool useR = c.radii.size() == n;
	auto rad = [&](size_t i) { return useR ? c.radii[i] : (c.radius > 0.0f ? c.radius : 0.1f * H); };
	for (size_t i = 0; i + 1 < n; ++i)
	{
		const glm::vec3 a = c.pts[i];
		const glm::vec3 b = (c.pts[i + 1]);
		const float lo = std::min(a.z, b.z);
		const float hi = std::max(a.z, b.z);
		if (z >= lo && z <= hi && hi - lo > 1e-4f)
		{
			const float t = (z - a.z) / (b.z - a.z);
			p = Lerp(a, b, t);
			r = Lerp(rad(i), rad(i + 1), t);
			return;
		}
	}
	const glm::vec3 f = c.pts.front();
	const glm::vec3 l = c.pts.back();
	if (std::fabs(z - f.z) < std::fabs(z - l.z))
	{
		p = f;
		r = rad(0);
	}
	else
	{
		p = l;
		r = rad(n - 1);
	}
}

static bool MakeFrame(PlayerClient* sp, const std::vector<BoneChain>& chains, Pose& o, float headingOverride, float heightOverride)
{
	const BoneChain* spine = FindChain(chains, BoneChainKind::Spine, 2);
	if (!spine)
		return false;
	const BoneChain* l[2] = { FindChain(chains, BoneChainKind::LegLeft, 1), FindChain(chains, BoneChainKind::LegRight, 1) };
	const BoneChain* a[2] = { FindChain(chains, BoneChainKind::ArmLeft, 1), FindChain(chains, BoneChainKind::ArmRight, 1) };

	const glm::vec3 up = { 0.0f, 0.0f, 1.0f };
	const float h = (headingOverride >= 0.0f ? headingOverride : sp->Heading) * (kTwoPi / 512.0f);
	const glm::vec3 heading = { std::sin(h), std::cos(h), 0.0f };
	glm::vec3 side = { 0.0f, 0.0f, 0.0f };
	if (l[0] && l[1])
		side = l[0]->pts.front() - l[1]->pts.front();
	else if (a[0] && a[1])
		side = a[0]->pts.front() - a[1]->pts.front();
	side.z = 0.0f;
	glm::vec3 fwd = heading;
	if (glm::length(side) > 1e-3f)
	{
		fwd = glm::cross(Normalize(side, heading), up);
		if (glm::dot(fwd, heading) < 0.0f)
			fwd = fwd * -1.0f;
		fwd = Normalize(fwd, heading);
	}
	o.fwd = fwd;
	o.up = up;
	o.back = fwd * -1.0f;
	o.side = Normalize(glm::cross(fwd, up), glm::vec3{ 1.0f, 0.0f, 0.0f });

	float toe = 1.0e9f;
	for (int k = 0; k < 2; ++k)
		if (l[k])
			toe = std::min(toe, l[k]->pts.back()[2]);
	const float top = spine->pts.back()[2];
	float H = SpawnHeight(sp);
	if (toe < 1.0e8f && top - toe > 0.5f)
		H = top - toe;
	if (heightOverride > 0.0f)
		H = heightOverride;
	o.H = std::clamp(H, 0.5f, 400.0f);

	float zs = Lerp(spine->pts.front()[2], top, 0.78f);
	if (a[0] && a[1])
		zs = 0.5f * (a[0]->pts.front()[2] + a[1]->pts.front()[2]);
	zs -= 0.035f * o.H;

	glm::vec3 sp3 = spine->pts.front();
	float r = 0.1f * o.H;
	SpineAt(*spine, zs, o.H, sp3, r);
	o.anchor = sp3 + o.back * (r * 0.75f);
	return std::isfinite(o.anchor.x) && std::isfinite(o.anchor.y) && std::isfinite(o.anchor.z);
}

struct Env
{
	float    gA = 0.0f;
	float    gB = 0.0f;
	float    gF = 0.0f;
	float    amp = 0.0f;
	float    phase = 0.0f;
	float    t = 0.0f;
	float    U = 1.0f;
	uint32_t seed = 0;
};

static float Flap(const Env& e, float lag)
{
	return e.amp * std::sin(kTwoPi * 0.3f * (e.t - lag) + e.phase)
		+ e.amp * 0.25f * std::sin(kTwoPi * 0.1f * e.t + e.phase * 1.7f);
}

static glm::vec3 RotSU(const glm::vec3& v, float a)
{
	const float c = std::cos(a);
	const float s = std::sin(a);
	return { v.x * c - v.y * s, v.x * s + v.y * c, v.z };
}

static glm::vec3 ToWorld(const Pose& p, float sg, const glm::vec3& l)
{
	return p.side * (sg * l.x) + p.up * l.y + p.back * l.z;
}

struct Skel
{
	glm::vec3 j0, p1, p2, p3, bd;
};

static constexpr glm::vec3 kOpenSeg[2][3] = {
	{ { 0.13f, 0.12f, 0.08f }, { 0.17f, 0.19f, 0.03f }, { 0.12f, 0.04f, 0.02f } },
	{ { 0.12f, 0.14f, 0.07f }, { 0.18f, 0.22f, 0.02f }, { 0.0f, 0.0f, 0.0f } },
};

static constexpr glm::vec3 kFoldSeg[2][3] = {
	{ { 0.06f, -0.03f, 0.09f }, { 0.015f, 0.17f, 0.03f }, { 0.0f, 0.05f, 0.01f } },
	{ { 0.05f, -0.02f, 0.08f }, { 0.01f, 0.17f, 0.04f }, { 0.0f, 0.0f, 0.0f } },
};

static Skel BuildSkel(const Pose& p, float sg, const Env& e, bool demonic)
{
	const int v = demonic ? 1 : 0;
	Skel k;
	k.j0 = p.anchor + p.side * (sg * 0.045f * p.H) + p.back * (0.012f * p.H);
	k.bd = p.anchor + p.side * (sg * 0.05f * p.H) + p.up * (-0.36f * p.H) + p.back * (0.01f * p.H);
	const glm::vec3 s1 = Lerp(kFoldSeg[v][0], kOpenSeg[v][0], e.gA);
	const glm::vec3 s2 = Lerp(kFoldSeg[v][1], kOpenSeg[v][1], e.gB);
	const glm::vec3 s3 = Lerp(kFoldSeg[v][2], kOpenSeg[v][2], e.gB);
	k.p1 = k.j0 + ToWorld(p, sg, RotSU(s1, Flap(e, 0.0f)) * e.U);
	k.p2 = k.p1 + ToWorld(p, sg, RotSU(s2, Flap(e, 0.07f)) * e.U);
	k.p3 = k.p2 + ToWorld(p, sg, RotSU(s3, Flap(e, 0.14f)) * e.U);
	return k;
}

struct Spec
{
	glm::vec3    bp;
	float th = 0.0f;
	float len = 0.0f;
	float half = 0.0f;
	float layer = 0.0f;
	float uR = kRachisFlight;
	float sweep = 0.0f;
};

static void WriteFeather(MeshVertex* out, const Pose& pose, float sg, const Spec& s)
{
	const glm::vec3 e1 = pose.side * sg;
	const glm::vec3 e2 = pose.up * -1.0f;
	const float ct = std::cos(s.th);
	const float st = std::sin(s.th);
	const glm::vec3 fd = Normalize(e1 * ct + e2 * st + pose.back * s.sweep, e1);
	glm::vec3 w = e1 * -st + e2 * ct;
	w = Normalize(w - fd * glm::dot(w, fd), pose.up);
	const glm::vec3 curl = pose.back * (0.10f * s.len) + pose.up * (-0.09f * s.len);
	const glm::vec3 root = s.bp + pose.back * s.layer;
	const float wl = -s.uR * 2.0f * s.half;
	const float wr = (1.0f - s.uR) * 2.0f * s.half;
	for (int i = 0; i < kFRows; ++i)
	{
		const float t = static_cast<float>(i) / static_cast<float>(kSegs);
		const glm::vec3 c = root + fd * (s.len * t) + curl * (t * t);
		const glm::vec3 tg = Normalize(fd * s.len + curl * (2.0f * t), fd);
		const glm::vec3 wi = Normalize(w - tg * glm::dot(w, tg), w);
		glm::vec3 ni = Normalize(glm::cross(wi, tg), pose.back);
		if (glm::dot(ni, pose.back) < 0.0f)
			ni = ni * -1.0f;
		MeshVertex* row = out + i * kFCols;
		SetMeshVertex(row[0], c + wi * wl, Normalize(ni - wi * 0.35f, ni), 0.0f, t);
		SetMeshVertex(row[1], c + ni * (0.15f * s.half), ni, s.uR, t);
		SetMeshVertex(row[2], c + wi * wr, Normalize(ni + wi * 0.35f, ni), 1.0f, t);
	}
}

static void WriteFeatherWing(std::vector<MeshVertex>& verts, int w, const Pose& pose, float sg, const Skel& k, const Env& e)
{
	MeshVertex* base = verts.data() + static_cast<size_t>(w) * kFeatherWingVerts;
	const float U = e.U;
	const float lenScale = 0.7f + 0.3f * e.gF;
	const float sweep = Lerp(0.05f, 0.22f, e.gF);

	Spec flight[kFlight];
	for (int i = 0; i < kFlight; ++i)
	{
		glm::vec3 bp;
		float thOpen, thFold, len;
		if (i < kPrim)
		{
			const float q = static_cast<float>(i) / static_cast<float>(kPrim - 1);
			bp = Lerp(k.p3, k.p2, q);
			thOpen = Lerp(0.26f, 1.05f, q);
			thFold = Lerp(1.45f, 1.65f, q);
			len = 0.42f * (1.0f - 0.045f * std::fabs(static_cast<float>(i) - 2.0f));
		}
		else
		{
			const int s = i - kPrim;
			const float q = (static_cast<float>(s) + 0.5f) / static_cast<float>(kSec);
			const float r = static_cast<float>(s) / static_cast<float>(kSec - 1);
			bp = q < 0.6f ? Lerp(k.p2, k.p1, q / 0.6f) : Lerp(k.p1, k.j0, (q - 0.6f) / 0.4f);
			thOpen = Lerp(1.08f, 1.75f, r);
			thFold = Lerp(1.6f, 1.8f, r);
			len = 0.30f * (1.0f - 0.1f * r);
		}
		const uint32_t key = static_cast<uint32_t>(w * 64 + i);
		const float lag = 0.04f + 0.18f * (1.0f - static_cast<float>(i) / static_cast<float>(kFlight - 1));
		Spec& sp = flight[i];
		sp.bp = bp;
		sp.th = Lerp(thFold, thOpen, e.gF) - 0.55f * Flap(e, lag) + (SeededRandom(e.seed, key, 1, 5) - 0.5f) * 0.07f
			+ 0.03f * e.gF * std::sin(kTwoPi * 0.9f * e.t + static_cast<float>(i) * 0.7f + e.phase);
		sp.len = len * U * lenScale * (0.94f + 0.12f * SeededRandom(e.seed, key, 2, 5));
		sp.half = 0.078f * sp.len;
		sp.layer = U * 0.0007f * static_cast<float>(kFlight - i);
		sp.uR = kRachisFlight;
		sp.sweep = sweep;
		WriteFeather(base + i * kFeatherVerts, pose, sg, sp);
	}

	const float rowScale[kCovRows] = { 0.46f, 0.34f, 0.24f };
	const float rowStart[kCovRows] = { -1.0f, 0.15f, 0.4f };
	const bool reduced = eqgfx::perf::Get().meshDetail == eqgfx::perf::MeshDetail_Reduced;
	int f = kFlight;
	for (int r = 0; r < kCovRows; ++r)
	{
		const float vis = SmoothStepRange(rowStart[r], rowStart[r] + 0.3f, e.gF);
		for (int m = 0; m < kCovCount[r]; ++m, ++f)
		{
			MeshVertex* out = base + f * kFeatherVerts;
			if (vis < 0.02f || (reduced && r > 0))
			{
				CollapseVertices(out, kFeatherVerts, k.j0);
				continue;
			}
			const float q = (static_cast<float>(m) + 0.5f) / static_cast<float>(kCovCount[r]);
			const float x = q * static_cast<float>(kFlight - 1);
			const int i0 = std::min(static_cast<int>(x), kFlight - 2);
			const float a = x - static_cast<float>(i0);
			const Spec& s0 = flight[i0];
			const Spec& s1 = flight[i0 + 1];
			const uint32_t key = static_cast<uint32_t>(w * 64 + f);
			Spec sp;
			sp.bp = Lerp(s0.bp, s1.bp, a);
			sp.th = Lerp(s0.th, s1.th, a) + (SeededRandom(e.seed, key, 3, 5) - 0.5f) * 0.05f;
			sp.len = Lerp(s0.len, s1.len, a) * rowScale[r] * (0.5f + 0.5f * vis) * (0.92f + 0.16f * SeededRandom(e.seed, key, 4, 5));
			sp.half = 0.16f * sp.len;
			sp.layer = U * 0.0035f * static_cast<float>(r + 1);
			sp.uR = kRachisCovert;
			sp.sweep = sweep;
			WriteFeather(out, pose, sg, sp);
		}
	}
}

struct Finger
{
	glm::vec3    dir, curl;
	float len = 0.0f;
};

static constexpr float kFingerOpen[kFingers] = { -0.55f, -0.05f, 0.50f, 0.95f };
static constexpr float kFingerFold[kFingers] = { 1.40f, 1.52f, 1.64f, 1.76f };
static constexpr float kFingerLen[kFingers] = { 0.50f, 0.54f, 0.46f, 0.34f };

static void WriteTube(MeshVertex* out, const glm::vec3* pts, const float* rad, const glm::vec3& ref)
{
	float len = 0.0f;
	for (int i = 1; i < kBoneRings; ++i)
		len += glm::length(pts[i] - pts[i - 1]);
	const float vScale = std::max(1.0f, len / std::max(0.01f, kTwoPi * rad[0] * 2.0f));
	for (int i = 0; i < kBoneRings; ++i)
	{
		const glm::vec3 a = pts[i > 0 ? i - 1 : 0];
		const glm::vec3 b = pts[i + 1 < kBoneRings ? i + 1 : kBoneRings - 1];
		const glm::vec3 t = Normalize(b - a, glm::vec3{ 0.0f, 0.0f, 1.0f });
		const glm::vec3 n = Normalize(ref - t * glm::dot(ref, t), AnyPerpendicular(t));
		const glm::vec3 bn = glm::cross(t, n);
		const float v = static_cast<float>(i) / static_cast<float>(kBoneRings - 1) * vScale;
		for (int k = 0; k < kBoneCols; ++k)
		{
			const float phi = kTwoPi * static_cast<float>(k) / static_cast<float>(kBoneSides);
			const glm::vec3 d = n * std::cos(phi) + bn * std::sin(phi);
			SetMeshVertex(out[i * kBoneCols + k], pts[i] + d * rad[i], d, static_cast<float>(k) / static_cast<float>(kBoneSides), v);
		}
	}
}

static void WriteDemonWing(std::vector<MeshVertex>& verts, int w, const Pose& pose, float sg, const Skel& k, const Env& e)
{
	MeshVertex* base = verts.data() + static_cast<size_t>(w) * kDemonWingVerts;
	const float U = e.U;
	const glm::vec3 e1 = pose.side * sg;
	const glm::vec3 e2 = pose.up * -1.0f;
	const float lenScale = 0.62f + 0.38f * e.gF;
	const float sweep = Lerp(0.05f, 0.22f, e.gF);

	Finger fg[kFingers];
	for (int i = 0; i < kFingers; ++i)
	{
		const uint32_t key = static_cast<uint32_t>(w * 64 + i);
		const float th = Lerp(kFingerFold[i], kFingerOpen[i], e.gF) - 0.8f * Flap(e, 0.18f - 0.03f * static_cast<float>(i))
			+ (SeededRandom(e.seed, key, 1, 9) - 0.5f) * 0.06f;
		fg[i].dir = Normalize(e1 * std::cos(th) + e2 * std::sin(th) + pose.back * sweep, e1);
		fg[i].len = kFingerLen[i] * U * lenScale * (0.95f + 0.1f * SeededRandom(e.seed, key, 2, 9));
		fg[i].curl = pose.back * (0.07f * fg[i].len) + pose.up * (-0.10f * fg[i].len);
	}
	auto fingerAt = [&](int i, float s) {
		return k.p2 + fg[i].dir * (fg[i].len * s) + fg[i].curl * (fg[i].len * s * s);
	};

	glm::vec3 pts[kBoneRings];
	float rad[kBoneRings];
	for (int i = 0; i < kBoneRings; ++i)
	{
		const float t = static_cast<float>(i) / static_cast<float>(kBoneRings - 1);
		pts[i] = Lerp(k.j0, k.p1, t);
		rad[i] = U * Lerp(0.018f, 0.015f, t);
	}
	WriteTube(base, pts, rad, pose.back);
	for (int i = 0; i < kBoneRings; ++i)
	{
		const float t = static_cast<float>(i) / static_cast<float>(kBoneRings - 1);
		pts[i] = Lerp(k.p1, k.p2, t);
		rad[i] = U * Lerp(0.015f, 0.012f, t);
	}
	WriteTube(base + kBoneVerts, pts, rad, pose.back);
	for (int f = 0; f < kFingers; ++f)
	{
		for (int i = 0; i < kBoneRings; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(kBoneRings - 1);
			pts[i] = fingerAt(f, t);
			rad[i] = U * 0.010f * (1.0f - 0.75f * t);
		}
		WriteTube(base + (2 + f) * kBoneVerts, pts, rad, pose.back);
	}

	glm::vec3 grid[kPanelRows][kPanelCols];
	for (int p = 0; p < kPanels; ++p)
	{
		for (int r = 0; r < kPanelRows; ++r)
		{
			const float s = static_cast<float>(r) / static_cast<float>(kPanelRows - 1);
			for (int c = 0; c < kPanelCols; ++c)
			{
				const float t = static_cast<float>(c) / static_cast<float>(kPanelCols - 1);
				const float sa = s * (1.0f - 0.14f * std::sin(kPi * t));
				const glm::vec3 pa = fingerAt(p, sa);
				const glm::vec3 pb = p + 1 < kFingers ? fingerAt(p + 1, sa) : Lerp(k.p1, k.bd, sa);
				grid[r][c] = Lerp(pa, pb, t) + pose.back * (0.035f * U * std::sin(kPi * t) * s);
			}
		}
		MeshVertex* out = base + kPanelBase + p * kPanelVerts;
		for (int r = 0; r < kPanelRows; ++r)
		{
			for (int c = 0; c < kPanelCols; ++c)
			{
				const glm::vec3 dr = grid[std::min(r + 1, kPanelRows - 1)][c] - grid[std::max(r - 1, 0)][c];
				const glm::vec3 dc = grid[r][std::min(c + 1, kPanelCols - 1)] - grid[r][std::max(c - 1, 0)];
				glm::vec3 n = Normalize(glm::cross(dc, dr), pose.back);
				if (glm::dot(n, pose.back) < 0.0f)
					n = n * -1.0f;
				SetMeshVertex(out[r * kPanelCols + c], grid[r][c], n, static_cast<float>(c) / static_cast<float>(kPanelCols - 1), static_cast<float>(r) / static_cast<float>(kPanelRows - 1));
			}
		}
	}
}

static double NowSeconds()
{
	using Clock = std::chrono::steady_clock;
	static const Clock::time_point t0 = Clock::now();
	return std::chrono::duration<double>(Clock::now() - t0).count();
}

static bool Generate(const WingDesc& d, PlayerClient* sp, const std::vector<BoneChain>& chains, float t,
	std::vector<MeshVertex>& verts, MeshDraw& draw)
{
	Pose pose;
	if (!MakeFrame(sp, chains, pose, d.heading, d.height))
		return false;

	const uint32_t total = d.demonic ? kDemonTotal : kFeatherTotal;
	const float growth = Clamp01(d.growth);
	Env e;
	e.gA = SmoothStepRange(0.0f, 0.65f, growth);
	e.gB = SmoothStepRange(0.1f, 0.8f, growth);
	e.gF = SmoothStepRange(0.25f, 1.0f, growth);
	e.amp = 0.025f + 0.15f * e.gA;
	e.seed = d.seed ^ (static_cast<uint32_t>(d.spawnId) * 2654435761u);
	e.phase = SeededRandom(e.seed, 1, 2, 3) * kTwoPi;
	e.t = t;
	e.U = pose.H * std::clamp(d.span, 0.2f, 4.0f);

	verts.resize(total);
	for (int w = 0; w < 2; ++w)
	{
		const float sg = w == 0 ? 1.0f : -1.0f;
		const Skel k = BuildSkel(pose, sg, e, d.demonic);
		if (d.demonic)
			WriteDemonWing(verts, w, pose, sg, k, e);
		else
			WriteFeatherWing(verts, w, pose, sg, k, e);
	}

	draw = MeshDraw{};
	draw.vertCount = total;
	draw.alpha = 1.0f;
	draw.dissolve = Clamp01(d.fade);
	for (int i = 0; i < 4; ++i)
	{
		draw.tint[i] = d.tint[i];
		draw.glow[i] = d.glow[i];
	}
	SetMeshOrigin(draw, verts);
	return true;
}

void Wings::Build(const std::vector<WingDesc>& descs)
{
	glm::vec3 cam = { 0.0f, 0.0f, 0.0f };
	const bool haveCam = CameraPosition(cam);
	const float t = static_cast<float>(std::fmod(NowSeconds(), 100.0));
	std::vector<BoneChain> chains;
	int chainSpawn = -1;
	bool chainOk = false;
	size_t n = 0;
	for (const WingDesc& d : descs)
	{
		if (n >= kMaxWingDraws)
			break;
		if (d.fade >= 1.0f)
			continue;
		PlayerClient* sp = d.chains ? pLocalPlayer.get() : GetSpawnByID(static_cast<uint32_t>(d.spawnId));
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
		if (!d.chains && chainSpawn != d.spawnId)
		{
			chainSpawn = d.spawnId;
			chainOk = SpawnBoneChains(sp, chains) || SpawnCapsuleChains(sp, chains);
		}
		if (!d.chains && !chainOk)
			continue;
		if (m_build.size() <= n)
			m_build.resize(n + 1);
		Draw& dr = m_build[n];
		if (!Generate(d, sp, d.chains ? *d.chains : chains, t, dr.verts, dr.draw))
			continue;
		dr.demonic = d.demonic;
		++n;
	}
	m_buildCount = n;

	std::scoped_lock lock(m_mutex);
	std::swap(m_build, m_ready);
	std::swap(m_buildCount, m_readyCount);
	m_fresh = true;
}

void Wings::Clear()
{
	std::scoped_lock lock(m_mutex);
	m_readyCount = 0;
	m_fresh = true;
}

bool Wings::EnsureAsset(MeshFX& mesh, int variant)
{
	if (m_owner != &mesh)
	{
		m_asset[0] = -1;
		m_asset[1] = -1;
		m_owner = &mesh;
	}
	if (m_asset[variant] >= 0 && mesh.HasAsset(m_asset[variant]))
		return true;
	if (!m_modelReady[variant])
	{
		m_textures[variant].clear();
		if (variant == 0)
		{
			BuildFeatherModel(m_model[0]);
			m_textures[0].push_back(MakeFeather(64, 256, kRachisFlight, 0.04f, 0.30f, 0.72f, 0.10f, 101u));
			m_textures[0].push_back(MakeFeather(64, 128, kRachisCovert, 0.02f, 0.22f, 0.50f, 0.22f, 211u));
		}
		else
		{
			BuildDemonModel(m_model[1]);
			m_textures[1].push_back(MakeMembrane());
			m_textures[1].push_back(MakeBone());
		}
		m_modelReady[variant] = true;
	}
	m_asset[variant] = mesh.AddAsset(m_model[variant], m_textures[variant]);
	return m_asset[variant] >= 0;
}

void Wings::Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec)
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

	MeshDraw draws[kMaxWingDraws];
	size_t n = 0;
	for (size_t i = 0; i < m_renderCount && i < m_render.size() && n < kMaxWingDraws; ++i)
	{
		const Draw& d = m_render[i];
		const int variant = d.demonic ? 1 : 0;
		const size_t expect = d.demonic ? kDemonTotal : kFeatherTotal;
		if (d.verts.size() != expect)
			continue;
		if (!EnsureAsset(mesh, variant))
			continue;
		draws[n] = d.draw;
		draws[n].asset = m_asset[variant];
		draws[n].verts = d.verts.data();
		draws[n].vertCount = static_cast<uint32_t>(expect);
		++n;
	}
	if (n > 0)
		mesh.Render(draws, n, viewProj, camPos, static_cast<double>(timeSec));
}

} // namespace eqgfx::gpu
