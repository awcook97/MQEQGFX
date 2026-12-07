#include "DemonBody.h"
#include "../FxMath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace eqgfx::gpu {

static constexpr float kPi = 3.14159265f;
static constexpr float kTatterTop = 0.10f;
static constexpr float kTatterBottom = -0.42f;
static constexpr float kSkinRepeat = 3.0f;

static constexpr DemonLook kLooks[kDemonLooks] = {
	{ "inner demon",
	  { 0.10f, 0.08f, 0.08f }, { 0.30f, 0.24f, 0.22f }, { 1.00f, 0.32f, 0.05f }, { 1.00f, 0.85f, 0.45f },
	  { 0.16f, 0.12f, 0.10f }, { 0.04f, 0.03f, 0.03f }, { 0.20f, 0.17f, 0.15f }, { 0.04f, 0.03f, 0.03f },
	  { 0.10f, 0.08f, 0.07f }, 0, 6, 0, 1, true, DemonStyle_Embers, 0x1A2B3C4Du },
	{ "iron warlord",
	  { 0.13f, 0.12f, 0.12f }, { 0.36f, 0.34f, 0.33f }, { 0.95f, 0.20f, 0.04f }, { 1.00f, 0.75f, 0.35f },
	  { 0.22f, 0.20f, 0.19f }, { 0.05f, 0.05f, 0.05f }, { 0.26f, 0.24f, 0.23f }, { 0.05f, 0.04f, 0.04f },
	  { 0.12f, 0.11f, 0.11f }, 0, 7, 0, 2, true, DemonStyle_Embers, 0x0BADF00Du },
	{ "radiant avenger",
	  { 0.50f, 0.45f, 0.34f }, { 0.85f, 0.80f, 0.62f }, { 1.00f, 0.80f, 0.32f }, { 1.00f, 1.00f, 0.88f },
	  { 0.80f, 0.70f, 0.42f }, { 0.42f, 0.30f, 0.10f }, { 0.85f, 0.80f, 0.66f }, { 0.50f, 0.40f, 0.18f },
	  { 0.80f, 0.74f, 0.58f }, 3, 5, 1, 0, false, DemonStyle_Sparks, 0x5EEDC1E5u, true },
	{ "holy avenger",
	  { 0.56f, 0.54f, 0.48f }, { 0.90f, 0.88f, 0.80f }, { 1.00f, 0.86f, 0.46f }, { 1.00f, 1.00f, 0.92f },
	  { 0.82f, 0.76f, 0.55f }, { 0.48f, 0.38f, 0.16f }, { 0.88f, 0.86f, 0.78f }, { 0.52f, 0.46f, 0.30f },
	  { 0.86f, 0.82f, 0.70f }, 3, 6, 0, 2, false, DemonStyle_Sparks, 0x9A11AD17u, true },
	{ "wild hunter",
	  { 0.09f, 0.11f, 0.07f }, { 0.26f, 0.30f, 0.20f }, { 0.45f, 0.95f, 0.22f }, { 0.85f, 1.00f, 0.60f },
	  { 0.34f, 0.26f, 0.17f }, { 0.10f, 0.08f, 0.05f }, { 0.30f, 0.26f, 0.20f }, { 0.07f, 0.06f, 0.04f },
	  { 0.12f, 0.14f, 0.09f }, 1, 5, 2, 0, false, DemonStyle_Wisps, 0x4A9E7B21u },
	{ "blood fiend",
	  { 0.08f, 0.04f, 0.05f }, { 0.30f, 0.14f, 0.16f }, { 0.85f, 0.03f, 0.07f }, { 1.00f, 0.42f, 0.38f },
	  { 0.12f, 0.06f, 0.07f }, { 0.03f, 0.01f, 0.02f }, { 0.16f, 0.08f, 0.09f }, { 0.03f, 0.01f, 0.01f },
	  { 0.10f, 0.04f, 0.05f }, 1, 8, 1, 2, false, DemonStyle_Shadow, 0x0DEAD5EDu },
	{ "grove beast",
	  { 0.12f, 0.10f, 0.06f }, { 0.32f, 0.28f, 0.18f }, { 0.52f, 1.00f, 0.30f }, { 0.88f, 1.00f, 0.70f },
	  { 0.36f, 0.28f, 0.16f }, { 0.12f, 0.09f, 0.05f }, { 0.32f, 0.27f, 0.18f }, { 0.08f, 0.07f, 0.04f },
	  { 0.14f, 0.16f, 0.10f }, 2, 5, 2, 0, false, DemonStyle_Wisps, 0x6E0F0E57u },
	{ "spirit ascetic",
	  { 0.07f, 0.10f, 0.11f }, { 0.22f, 0.30f, 0.32f }, { 0.28f, 0.95f, 0.85f }, { 0.85f, 1.00f, 1.00f },
	  { 0.20f, 0.24f, 0.26f }, { 0.05f, 0.07f, 0.08f }, { 0.24f, 0.28f, 0.30f }, { 0.05f, 0.06f, 0.07f },
	  { 0.12f, 0.16f, 0.17f }, 3, 6, 0, 0, false, DemonStyle_Wisps, 0x3D1CE7A5u },
	{ "golden howler",
	  { 0.14f, 0.11f, 0.06f }, { 0.40f, 0.32f, 0.18f }, { 1.00f, 0.72f, 0.16f }, { 1.00f, 0.96f, 0.62f },
	  { 0.40f, 0.30f, 0.12f }, { 0.12f, 0.08f, 0.03f }, { 0.36f, 0.30f, 0.18f }, { 0.10f, 0.07f, 0.03f },
	  { 0.16f, 0.13f, 0.08f }, 2, 6, 1, 1, false, DemonStyle_Sparks, 0x60D7E11Eu },
	{ "shade stalker",
	  { 0.06f, 0.05f, 0.08f }, { 0.20f, 0.17f, 0.26f }, { 0.55f, 0.18f, 0.90f }, { 0.86f, 0.66f, 1.00f },
	  { 0.10f, 0.08f, 0.13f }, { 0.02f, 0.02f, 0.03f }, { 0.12f, 0.10f, 0.15f }, { 0.02f, 0.01f, 0.03f },
	  { 0.08f, 0.06f, 0.10f }, 1, 8, 0, 1, false, DemonStyle_Shadow, 0x5AADE5ADu },
	{ "spirit ghoul",
	  { 0.08f, 0.10f, 0.09f }, { 0.24f, 0.30f, 0.27f }, { 0.32f, 0.90f, 0.66f }, { 0.80f, 1.00f, 0.90f },
	  { 0.22f, 0.24f, 0.20f }, { 0.06f, 0.07f, 0.05f }, { 0.24f, 0.27f, 0.24f }, { 0.05f, 0.06f, 0.05f },
	  { 0.12f, 0.15f, 0.13f }, 2, 6, 1, 0, false, DemonStyle_Wisps, 0x7A15EA11u },
	{ "lich colossus",
	  { 0.09f, 0.10f, 0.07f }, { 0.28f, 0.30f, 0.20f }, { 0.45f, 0.95f, 0.12f }, { 0.86f, 1.00f, 0.55f },
	  { 0.42f, 0.42f, 0.32f }, { 0.10f, 0.12f, 0.06f }, { 0.46f, 0.46f, 0.38f }, { 0.10f, 0.12f, 0.07f },
	  { 0.10f, 0.12f, 0.08f }, 1, 8, 1, 2, false, DemonStyle_Shadow, 0x11C4C011u },
	{ "arcane colossus",
	  { 0.06f, 0.07f, 0.12f }, { 0.20f, 0.24f, 0.38f }, { 0.25f, 0.50f, 1.00f }, { 0.82f, 0.92f, 1.00f },
	  { 0.14f, 0.16f, 0.26f }, { 0.03f, 0.04f, 0.08f }, { 0.18f, 0.20f, 0.30f }, { 0.03f, 0.04f, 0.07f },
	  { 0.09f, 0.10f, 0.16f }, 3, 6, 2, 0, false, DemonStyle_Frost, 0x3A1CA5E5u },
	{ "molten brute",
	  { 0.12f, 0.08f, 0.06f }, { 0.36f, 0.24f, 0.16f }, { 1.00f, 0.45f, 0.05f }, { 1.00f, 0.92f, 0.50f },
	  { 0.18f, 0.12f, 0.08f }, { 0.04f, 0.02f, 0.02f }, { 0.22f, 0.15f, 0.10f }, { 0.05f, 0.03f, 0.02f },
	  { 0.12f, 0.08f, 0.06f }, 0, 7, 0, 2, true, DemonStyle_Embers, 0x40173E11u },
	{ "violet mesmer",
	  { 0.08f, 0.06f, 0.11f }, { 0.26f, 0.20f, 0.34f }, { 0.75f, 0.32f, 1.00f }, { 0.95f, 0.80f, 1.00f },
	  { 0.20f, 0.14f, 0.26f }, { 0.05f, 0.03f, 0.07f }, { 0.22f, 0.17f, 0.28f }, { 0.04f, 0.03f, 0.06f },
	  { 0.11f, 0.08f, 0.14f }, 2, 5, 2, 0, false, DemonStyle_Sparks, 0x7E5E3E11u },
	{ "feral alpha",
	  { 0.13f, 0.10f, 0.08f }, { 0.36f, 0.28f, 0.20f }, { 1.00f, 0.55f, 0.12f }, { 1.00f, 0.90f, 0.60f },
	  { 0.30f, 0.24f, 0.16f }, { 0.08f, 0.06f, 0.04f }, { 0.30f, 0.26f, 0.20f }, { 0.06f, 0.05f, 0.04f },
	  { 0.14f, 0.12f, 0.09f }, 2, 8, 0, 1, false, DemonStyle_Embers, 0x0BEA5711u },
	{ "rage colossus",
	  { 0.12f, 0.08f, 0.08f }, { 0.34f, 0.24f, 0.22f }, { 1.00f, 0.13f, 0.03f }, { 1.00f, 0.60f, 0.30f },
	  { 0.18f, 0.12f, 0.11f }, { 0.04f, 0.02f, 0.02f }, { 0.22f, 0.16f, 0.15f }, { 0.04f, 0.02f, 0.02f },
	  { 0.12f, 0.08f, 0.08f }, 0, 8, 1, 2, true, DemonStyle_Embers, 0x2A6E2A6Eu },
};

static void SetBone(DemonBoneDef* bones, int id, int parent, glm::vec3 head, glm::vec3 tail, float radius)
{
	DemonBoneDef& b = bones[id];
	b.parent = parent;
	CopyToArray(head, b.head);
	CopyToArray(tail, b.tail);
	b.radius = radius;
	b.curlAxis[0] = 1.0f;
	b.curlAxis[1] = 0.0f;
	b.curlAxis[2] = 0.0f;
}

enum PrimKind : int { Prim_Cone = 0, Prim_Ellipsoid };

struct Prim
{
	int   kind = Prim_Cone;
	glm::vec3    a;
	glm::vec3    b;
	float ra = 0.0f;
	float rb = 0.0f;
	glm::vec3    ax[3] = { glm::vec3{ 1.0f, 0.0f, 0.0f }, glm::vec3{ 0.0f, 1.0f, 0.0f }, glm::vec3{ 0.0f, 0.0f, 1.0f } };
	glm::vec3    rad;
	float k = 0.04f;
	int   bone = 0;
	int   mat = DemonMat_Skin;
	bool  rigid = false;
	float t0 = 0.0f;
	float t1 = 1.0f;
	glm::vec3    bc;
	float br = 0.0f;
};

struct Field
{
	std::vector<Prim> prims;
	std::vector<Prim> carves;
};

static float Hash3(int x, int y, int z)
{
	uint32_t h = static_cast<uint32_t>(x) * 0x8DA6B343u ^ static_cast<uint32_t>(y) * 0xD8163841u
		^ static_cast<uint32_t>(z) * 0xCB1AB31Fu;
	h ^= h >> 13;
	h *= 0x5BD1E995u;
	h ^= h >> 15;
	return static_cast<float>(h & 0xFFFFFF) / 16777216.0f;
}

static float Noise3(glm::vec3 p)
{
	const float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
	const int ix = static_cast<int>(fx), iy = static_cast<int>(fy), iz = static_cast<int>(fz);
	float tx = p.x - fx, ty = p.y - fy, tz = p.z - fz;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	tz = tz * tz * (3.0f - 2.0f * tz);
	auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
	const float x00 = lerp(Hash3(ix, iy, iz), Hash3(ix + 1, iy, iz), tx);
	const float x10 = lerp(Hash3(ix, iy + 1, iz), Hash3(ix + 1, iy + 1, iz), tx);
	const float x01 = lerp(Hash3(ix, iy, iz + 1), Hash3(ix + 1, iy, iz + 1), tx);
	const float x11 = lerp(Hash3(ix, iy + 1, iz + 1), Hash3(ix + 1, iy + 1, iz + 1), tx);
	return lerp(lerp(x00, x10, ty), lerp(x01, x11, ty), tz);
}

static inline float SMin(float a, float b, float k)
{
	const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
	return std::min(a, b) - h * h * k * 0.25f;
}

static inline float SMax(float a, float b, float k)
{
	return -SMin(-a, -b, k);
}

static float ConeDist(const Prim& p, glm::vec3 q, float& h)
{
	const glm::vec3 ba = p.b - p.a;
	const glm::vec3 pa = q - p.a;
	const float l2 = std::max(glm::dot(ba, ba), 1.0e-12f);
	h = std::clamp(glm::dot(pa, ba) / l2, 0.0f, 1.0f);
	return glm::length(pa - ba * h) - (p.ra + (p.rb - p.ra) * h);
}

static float EllDist(const Prim& p, glm::vec3 q)
{
	const glm::vec3 d = q - p.a;
	const glm::vec3 l = glm::vec3(glm::dot(d, p.ax[0]), glm::dot(d, p.ax[1]), glm::dot(d, p.ax[2]));
	const float k0 = glm::length(glm::vec3(l.x / p.rad.x, l.y / p.rad.y, l.z / p.rad.z));
	const float k1 = glm::length(glm::vec3(l.x / (p.rad.x * p.rad.x), l.y / (p.rad.y * p.rad.y), l.z / (p.rad.z * p.rad.z)));
	if (k1 < 1.0e-8f)
		return -std::min(p.rad.x, std::min(p.rad.y, p.rad.z));
	return k0 * (k0 - 1.0f) / k1;
}

static float Eval(const Field& f, glm::vec3 q, int* owner = nullptr, float* param = nullptr)
{
	float d = 1.0e9f;
	float best = 1.0e9f;
	int bestPrim = -1;
	float bestT = 0.0f;
	const bool track = owner || param;
	for (size_t i = 0; i < f.prims.size(); ++i)
	{
		const Prim& p = f.prims[i];
		const float lb = glm::length(q - p.bc) - p.br;
		if (lb > d + p.k && (!track || lb > best))
			continue;
		float h = 0.0f;
		const float pd = p.kind == Prim_Cone ? ConeDist(p, q, h) : EllDist(p, q);
		if (pd < best)
		{
			best = pd;
			bestPrim = static_cast<int>(i);
			bestT = p.t0 + (p.t1 - p.t0) * h;
		}
		d = SMin(d, pd, p.k);
	}
	for (const Prim& p : f.carves)
	{
		float h = 0.0f;
		const float cd = p.kind == Prim_Cone ? ConeDist(p, q, h) : EllDist(p, q);
		d = SMax(d, -cd, p.k);
	}
	if (q.z < kTatterTop + 0.04f)
	{
		const float amt = glm::smoothstep(kTatterTop + 0.04f, kTatterBottom + 0.1f, q.z);
		d += amt * 0.035f * (Noise3(glm::vec3(q.x * 16.0f, q.y * 16.0f, q.z * 5.0f)) - 0.35f);
	}
	if (owner)
		*owner = bestPrim;
	if (param)
		*param = bestT;
	return d;
}

static glm::vec3 Gradient(const Field& f, glm::vec3 q, float e)
{
	const float dx = Eval(f, q + glm::vec3(e, 0.0f, 0.0f)) - Eval(f, q - glm::vec3(e, 0.0f, 0.0f));
	const float dy = Eval(f, q + glm::vec3(0.0f, e, 0.0f)) - Eval(f, q - glm::vec3(0.0f, e, 0.0f));
	const float dz = Eval(f, q + glm::vec3(0.0f, 0.0f, e)) - Eval(f, q - glm::vec3(0.0f, 0.0f, e));
	return glm::vec3(dx, dy, dz) * (0.5f / e);
}

static void AddCone(Field& f, glm::vec3 a, glm::vec3 b, float ra, float rb, float k, int bone, int mat = DemonMat_Skin, bool rigid = false,
	float t0 = 0.0f, float t1 = 1.0f)
{
	Prim p;
	p.kind = Prim_Cone;
	p.a = a;
	p.b = b;
	p.ra = ra;
	p.rb = rb;
	p.k = std::max(k, 0.004f);
	p.bone = bone;
	p.mat = mat;
	p.rigid = rigid;
	p.t0 = t0;
	p.t1 = t1;
	p.bc = (a + b) * 0.5f;
	p.br = glm::length(b - a) * 0.5f + std::max(ra, rb);
	f.prims.push_back(p);
}

static void AddEll(Field& f, glm::vec3 c, glm::vec3 r, float k, int bone, glm::vec3 ax = glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3 ay = glm::vec3(0.0f, 1.0f, 0.0f),
	glm::vec3 az = glm::vec3(0.0f, 0.0f, 1.0f))
{
	Prim p;
	p.kind = Prim_Ellipsoid;
	p.a = c;
	p.b = c;
	p.rad = r;
	p.ax[0] = ax;
	p.ax[1] = ay;
	p.ax[2] = az;
	p.k = std::max(k, 0.004f);
	p.bone = bone;
	p.bc = c;
	p.br = std::max(r.x, std::max(r.y, r.z));
	f.prims.push_back(p);
}

static void AddEllMat(Field& f, glm::vec3 c, glm::vec3 r, float k, int bone, int mat, glm::vec3 ax = glm::vec3(1.0f, 0.0f, 0.0f),
	glm::vec3 ay = glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3 az = glm::vec3(0.0f, 0.0f, 1.0f))
{
	AddEll(f, c, r, k, bone, ax, ay, az);
	f.prims.back().mat = mat;
	f.prims.back().rigid = true;
}

static void AddCarve(Field& f, glm::vec3 a, glm::vec3 b, float r, float k)
{
	Prim p;
	p.kind = Prim_Cone;
	p.a = a;
	p.b = b;
	p.ra = r;
	p.rb = r;
	p.k = std::max(k, 0.004f);
	p.bc = (a + b) * 0.5f;
	p.br = glm::length(b - a) * 0.5f + r;
	f.carves.push_back(p);
}

static void AddCarveEll(Field& f, glm::vec3 c, glm::vec3 r, float k)
{
	Prim p;
	p.kind = Prim_Ellipsoid;
	p.a = c;
	p.b = c;
	p.rad = r;
	p.k = std::max(k, 0.004f);
	p.bc = c;
	p.br = std::max(r.x, std::max(r.y, r.z));
	f.carves.push_back(p);
}

static glm::vec3 Bezier(const glm::vec3 P[4], float s)
{
	const float u = 1.0f - s;
	return P[0] * (u * u * u) + P[1] * (3.0f * u * u * s) + P[2] * (3.0f * u * s * s) + P[3] * (s * s * s);
}

static void AddSweep(Field& f, const glm::vec3 P[4], float r0, float r1, int n, float k, int bone, int mat)
{
	auto rad = [r0, r1](float s) { return r1 + (r0 - r1) * std::pow(1.0f - s, 1.3f); };
	glm::vec3 prev = Bezier(P, 0.0f);
	for (int i = 0; i < n; ++i)
	{
		const float s0 = static_cast<float>(i) / static_cast<float>(n);
		const float s1 = static_cast<float>(i + 1) / static_cast<float>(n);
		const glm::vec3 next = Bezier(P, s1);
		AddCone(f, prev, next, rad(s0), rad(s1), i == 0 ? k : 0.01f, bone, mat, true, s0, s1);
		prev = next;
	}
}

static float FindBack(const Field& f, float z)
{
	for (float y = 0.0f; y > -0.5f; y -= 0.004f)
		if (Eval(f, glm::vec3(0.0f, y, z)) > 0.0f)
			return y;
	return -0.2f;
}

static void BuildField(const DemonLook& lk, const DemonBoneDef* bn, Field& f, DemonBody& out)
{
	XorShiftRng rng;
	rng.state = lk.seed | 1u;
	const glm::vec3 up = glm::vec3(0.0f, 0.0f, 1.0f);

	AddEll(f, glm::vec3(0.0f, 0.0f, 0.58f), glm::vec3(0.25f, 0.19f, 0.24f), 0.08f, DemonBone_Chest);
	AddEll(f, glm::vec3(0.0f, -0.03f, 0.30f), glm::vec3(0.17f, 0.13f, 0.18f), 0.08f, DemonBone_Spine);
	AddEll(f, glm::vec3(0.0f, 0.04f, 0.70f), glm::vec3(0.22f, 0.15f, 0.12f), 0.06f, DemonBone_Chest);
	AddEll(f, glm::vec3(0.0f, -0.08f, 0.73f), glm::vec3(0.20f, 0.14f, 0.14f), 0.07f, DemonBone_Chest);
	AddEll(f, glm::vec3(0.0f, -0.02f, 0.10f), glm::vec3(0.17f, 0.14f, 0.20f), 0.06f, DemonBone_Root);
	for (int i = 0; i < 7; ++i)
	{
		const float u = static_cast<float>(i) / 6.0f * 2.0f - 1.0f;
		const glm::vec3 a = glm::vec3(u * 0.12f, rng.Range(-0.08f, 0.05f), 0.04f);
		const glm::vec3 b = glm::vec3(u * 0.06f + rng.Range(-0.03f, 0.03f), 0.10f + rng.Range(-0.04f, 0.04f), kTatterBottom + rng.Range(0.0f, 0.06f));
		AddCone(f, a, b, 0.06f, 0.016f, 0.05f, DemonBone_Root);
	}

	for (int r = 0; r < 4; ++r)
	{
		const float z0 = 0.44f + 0.065f * static_cast<float>(r);
		for (int side = 0; side < 2; ++side)
		{
			const float sg = side == 0 ? -1.0f : 1.0f;
			glm::vec3 prev;
			for (int s = 0; s <= 4; ++s)
			{
				const float u = static_cast<float>(s) / 4.0f;
				const float phi = (-80.0f + 155.0f * u) * (kPi / 180.0f);
				const float z = z0 - 0.07f * u;
				const float e = (z - 0.58f) / 0.24f;
				const float cs = std::sqrt(std::max(0.05f, 1.0f - e * e));
				const glm::vec3 pnt = glm::vec3(sg * 0.25f * cs * std::cos(phi), 0.19f * cs * std::sin(phi), z);
				if (s > 0)
					AddCone(f, prev, pnt, 0.018f, 0.015f, 0.025f, DemonBone_Chest);
				prev = pnt;
			}
		}
	}

	const int spikes = lk.divine ? 0 : std::clamp(lk.spikes, 0, 10);
	for (int i = 0; i < spikes; ++i)
	{
		const float u = spikes > 1 ? static_cast<float>(i) / static_cast<float>(spikes - 1) : 0.5f;
		const float z = 0.28f + 0.58f * u;
		const float yb = FindBack(f, z);
		const glm::vec3 base = glm::vec3(0.0f, yb + 0.02f, z);
		const glm::vec3 dir = Normalize(glm::vec3(rng.Range(-0.08f, 0.08f), -1.0f, 0.45f + 0.5f * u), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		const float len = 0.06f + 0.08f * std::sin(kPi * (0.2f + 0.7f * u)) + rng.Range(0.0f, 0.025f);
		AddCone(f, base, base + dir * len, 0.032f, 0.009f, 0.02f, z < 0.5f ? DemonBone_Spine : DemonBone_Chest,
			DemonMat_Horn, true);
	}

	AddCone(f, glm::vec3(0.0f, -0.01f, 0.72f), glm::vec3(0.0f, 0.15f, 0.90f), 0.12f, 0.075f, 0.06f, DemonBone_Neck);
	AddEll(f, glm::vec3(0.0f, 0.20f, 0.99f), glm::vec3(0.085f, 0.10f, 0.085f), 0.04f, DemonBone_Head);
	AddEll(f, glm::vec3(0.0f, 0.29f, 0.95f), glm::vec3(0.06f, 0.07f, 0.045f), 0.04f, DemonBone_Head);
	AddCone(f, glm::vec3(-0.075f, 0.27f, 1.005f), glm::vec3(0.075f, 0.27f, 1.005f), 0.026f, 0.026f, 0.02f, DemonBone_Head);
	AddEll(f, glm::vec3(0.0f, 0.325f, 0.862f), glm::vec3(0.035f, 0.03f, 0.024f), 0.012f, DemonBone_Jaw);

	static const float kHorns[4][4][3] = {
		{ { 0.06f, 0.19f, 1.03f }, { 0.21f, 0.15f, 1.07f }, { 0.36f, 0.10f, 1.20f }, { 0.31f, 0.22f, 1.36f } },
		{ { 0.05f, 0.17f, 1.05f }, { 0.11f, 0.07f, 1.17f }, { 0.16f, -0.09f, 1.25f }, { 0.17f, -0.25f, 1.18f } },
		{ { 0.07f, 0.16f, 1.03f }, { 0.26f, 0.02f, 1.13f }, { 0.32f, 0.30f, 1.04f }, { 0.21f, 0.29f, 0.89f } },
		{ { 0.05f, 0.19f, 1.06f }, { 0.09f, 0.17f, 1.22f }, { 0.15f, 0.09f, 1.36f }, { 0.12f, 0.18f, 1.50f } },
	};
	const int style = std::clamp(lk.hornStyle, 0, 3);

	for (int side = 0; side < 2; ++side)
	{
		const float sg = side == 0 ? -1.0f : 1.0f;
		const int clav = DemonArmBone(side, DemonArm_Clav);
		const int upper = DemonArmBone(side, DemonArm_Upper);
		const int fore = DemonArmBone(side, DemonArm_Fore);
		const int hand = DemonArmBone(side, DemonArm_Hand);

		AddEll(f, glm::vec3(sg * 0.16f, -0.04f, 0.80f), glm::vec3(0.14f, 0.11f, 0.085f), 0.07f, clav);
		AddEll(f, glm::vec3(sg * 0.30f, 0.0f, 0.78f), glm::vec3(0.11f, 0.11f, 0.10f), 0.05f, clav);
		if (lk.divine)
		{
			AddEllMat(f, glm::vec3(sg * 0.31f, -0.02f, 0.86f), glm::vec3(0.16f, 0.15f, 0.095f), 0.03f, clav, DemonMat_Horn);
			AddEllMat(f, glm::vec3(sg * 0.36f, -0.01f, 0.80f), glm::vec3(0.12f, 0.13f, 0.08f), 0.02f, clav, DemonMat_Horn);
		}
		for (int i = 0; i < (lk.divine ? 0 : std::clamp(lk.shoulderSpikes, 0, 3)); ++i)
		{
			const float fi = static_cast<float>(i);
			const glm::vec3 base = glm::vec3(sg * (0.27f + 0.05f * fi), -0.03f - 0.03f * fi, 0.85f - 0.02f * fi);
			const glm::vec3 dir = Normalize(glm::vec3(sg * 0.55f, -0.35f, 1.0f), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
			AddCone(f, base, base + dir * (0.13f - 0.025f * fi), 0.034f, 0.009f, 0.02f, clav, DemonMat_Horn, true);
		}

		AddCone(f, glm::vec3(sg * 0.06f, 0.0f, 0.74f), glm::vec3(sg * 0.035f, 0.16f, 0.92f), 0.026f, 0.02f, 0.03f, DemonBone_Neck);
		AddCone(f, glm::vec3(sg * 0.075f, 0.23f, 0.96f), glm::vec3(sg * 0.06f, 0.30f, 0.95f), 0.02f, 0.018f, 0.02f, DemonBone_Head);
		AddCone(f, glm::vec3(sg * 0.065f, 0.19f, 0.925f), glm::vec3(sg * 0.022f, 0.33f, 0.862f), 0.028f, 0.022f, 0.012f,
			DemonBone_Jaw);
		if (!lk.divine)
		{
			AddCone(f, glm::vec3(sg * 0.03f, 0.335f, 0.915f), glm::vec3(sg * 0.03f, 0.345f, 0.862f), 0.013f, 0.006f, 0.008f,
				DemonBone_Head, DemonMat_Claw, true);
			AddCone(f, glm::vec3(sg * 0.048f, 0.315f, 0.872f), glm::vec3(sg * 0.05f, 0.322f, 0.918f), 0.011f, 0.005f, 0.008f,
				DemonBone_Jaw, DemonMat_Claw, true);

			glm::vec3 P[4];
			for (int i = 0; i < 4; ++i)
				P[i] = glm::vec3(sg * kHorns[style][i][0], kHorns[style][i][1], kHorns[style][i][2]);
			for (int i = 1; i < 4; ++i)
				P[i] = P[0] + (P[i] - P[0]) * 1.25f;
			AddSweep(f, P, 0.052f, 0.010f, 12, 0.035f, DemonBone_Head, DemonMat_Horn);
		}
		for (int i = 0; i < (lk.divine ? 0 : std::clamp(lk.browHorns, 0, 2)); ++i)
		{
			const float fi = static_cast<float>(i);
			const glm::vec3 base = glm::vec3(sg * (0.05f + 0.035f * fi), 0.255f - 0.02f * fi, 1.02f - 0.01f * fi);
			AddCone(f, base, base + Normalize(glm::vec3(sg * 0.4f, 0.45f, 0.8f), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f) * (0.08f - 0.015f * fi), 0.02f, 0.007f, 0.015f,
				DemonBone_Head, DemonMat_Horn, true);
		}

		const glm::vec3 sh = glm::make_vec3(bn[upper].head);
		const glm::vec3 el = glm::make_vec3(bn[upper].tail);
		const glm::vec3 wr = glm::make_vec3(bn[fore].tail);
		const glm::vec3 kn = glm::make_vec3(bn[hand].tail);
		AddCone(f, sh, el, 0.085f, 0.062f, 0.05f, upper);
		AddCone(f, sh + (el - sh) * 0.25f + glm::vec3(0.0f, 0.03f, 0.01f), sh + (el - sh) * 0.7f + glm::vec3(0.0f, 0.035f, 0.0f),
			0.07f, 0.058f, 0.05f, upper);
		AddCone(f, el, wr, 0.066f, 0.048f, 0.04f, fore);
		const glm::vec3 fd = Normalize(wr - el, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		glm::vec3 o1 = Normalize(glm::cross(fd, up), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		if (glm::dot(o1, glm::vec3(sg, 0.0f, 0.0f)) < 0.0f)
			o1 = o1 * -1.0f;
		const glm::vec3 o2 = Normalize(glm::cross(fd, o1), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		for (int t = -1; t <= 1; t += 2)
		{
			const float ft = static_cast<float>(t);
			AddCone(f, el + fd * 0.05f + o2 * (ft * 0.035f) + o1 * 0.02f, wr - fd * 0.02f + o2 * (ft * 0.025f), 0.02f,
				0.016f, 0.02f, fore);
		}
		if (lk.divine)
		{
			AddCone(f, el + fd * 0.06f, wr - fd * 0.01f, 0.078f, 0.06f, 0.015f, fore, DemonMat_Horn, true);
			AddEllMat(f, el, glm::vec3(0.07f, 0.07f, 0.07f), 0.015f, fore, DemonMat_Horn);
		}
		else
		{
			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 base = el + fd * (0.08f + 0.085f * static_cast<float>(i)) + o1 * 0.045f;
				AddCone(f, base, base + Normalize(o1 - fd * 0.6f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f) * 0.06f, 0.022f, 0.008f, 0.015f, fore, DemonMat_Horn, true);
			}
			const glm::vec3 back = Normalize((Normalize(sh - el, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f) + Normalize(wr - el, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f)) * -1.0f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
			AddCone(f, el, el + back * 0.12f + Normalize(sh - el, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f) * 0.03f, 0.036f, 0.009f, 0.02f, fore, DemonMat_Horn, true);
		}

		const glm::vec3 hd = Normalize(kn - wr, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		const glm::vec3 lat = Normalize(glm::cross(hd, up), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		const glm::vec3 palm = Normalize(glm::cross(hd, lat), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		AddEll(f, (wr + kn) * 0.5f, glm::vec3(0.095f, 0.075f, 0.04f), 0.04f, hand, hd, lat, palm);
		if (lk.divine && side == 1)
		{
			const glm::vec3 grip = (wr + kn) * 0.5f + palm * 0.045f;
			const glm::vec3 haftDir = Normalize(lat * -1.0f + hd * 0.15f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
			const glm::vec3 haftLo = grip - haftDir * 0.20f;
			const glm::vec3 haftHi = grip + haftDir * 0.62f;
			AddCone(f, haftLo, haftHi, 0.024f, 0.022f, 0.004f, hand, DemonMat_Claw, true);
			AddEllMat(f, haftLo, glm::vec3(0.035f, 0.035f, 0.035f), 0.004f, hand, DemonMat_Horn);
			const glm::vec3 headAxis = Normalize(glm::cross(haftDir, palm), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
			AddEllMat(f, haftHi, glm::vec3(0.16f, 0.085f, 0.095f), 0.006f, hand, DemonMat_Horn, headAxis, haftDir,
				Normalize(glm::cross(headAxis, haftDir), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f));
			AddCone(f, haftHi + headAxis * 0.14f, haftHi + headAxis * 0.22f, 0.07f, 0.075f, 0.004f, hand, DemonMat_Horn, true);
			AddCone(f, haftHi - headAxis * 0.14f, haftHi - headAxis * 0.22f, 0.07f, 0.075f, 0.004f, hand, DemonMat_Horn, true);
			AddCone(f, haftHi + haftDir * 0.08f, haftHi + haftDir * 0.2f, 0.03f, 0.006f, 0.004f, hand, DemonMat_Horn, true);
		}
		for (int c = 0; c < 4; ++c)
		{
			const int b0 = DemonClawBone(side, c, 0);
			const int b1 = DemonClawBone(side, c, 1);
			AddCone(f, glm::make_vec3(bn[b0].head), glm::make_vec3(bn[b0].tail), 0.027f, 0.022f, 0.025f, b0);
			AddCone(f, glm::make_vec3(bn[b1].head), glm::make_vec3(bn[b1].tail), 0.022f, 0.008f, 0.012f, b1, DemonMat_Claw, true);
		}

		AddCarveEll(f, glm::vec3(sg * 0.045f, 0.305f, 0.982f), glm::vec3(0.026f, 0.026f, 0.026f), 0.015f);
		out.eye[side][0] = sg * 0.045f;
		out.eye[side][1] = 0.295f;
		out.eye[side][2] = 0.982f;
	}

	if (lk.divine)
	{
		AddEllMat(f, glm::vec3(0.0f, 0.035f, 0.61f), glm::vec3(0.275f, 0.215f, 0.25f), 0.015f, DemonBone_Chest, DemonMat_Horn);
		const glm::vec3 crown = glm::vec3(0.0f, 0.20f, 1.055f);
		glm::vec3 prevBase;
		for (int i = 0; i <= 9; ++i)
		{
			const float a = static_cast<float>(i) / 9.0f * (2.0f * kPi);
			const glm::vec3 base = crown + glm::vec3(std::cos(a) * 0.092f, std::sin(a) * 0.105f, 0.0f);
			if (i > 0)
				AddCone(f, prevBase, base, 0.016f, 0.016f, 0.004f, DemonBone_Head, DemonMat_Horn, true);
			if (i < 9)
			{
				const float tall = (i % 2 == 0) ? 0.085f : 0.05f;
				AddCone(f, base, base + glm::vec3(std::cos(a) * 0.012f, std::sin(a) * 0.012f, tall), 0.017f, 0.004f, 0.004f,
					DemonBone_Head, DemonMat_Horn, true);
			}
			prevBase = base;
		}
	}
	AddCarve(f, glm::vec3(0.0f, 0.19f, 0.50f), glm::vec3(0.0f, 0.20f, 0.66f), 0.028f, 0.02f);
	AddCarveEll(f, glm::vec3(0.0f, 0.31f, 0.895f), glm::vec3(0.05f, 0.06f, 0.008f), 0.006f);
	CopyToArray(glm::vec3(0.0f, 0.17f, 0.58f), out.chestCrack);
	CopyToArray(glm::vec3(0.0f, 0.32f, 0.893f), out.mouth);
}

struct NetMesh
{
	std::vector<glm::vec3>       pos;
	std::vector<glm::vec3>       nrm;
	std::vector<int>      prim;
	std::vector<float>    param;
	std::vector<uint32_t> tris;
};

static bool SurfaceNet(const Field& f, float cell, const std::atomic<bool>& cancel, NetMesh& m)
{
	if (f.prims.empty() || !(cell > 0.0f))
		return false;
	glm::vec3 lo = glm::vec3(1.0e9f, 1.0e9f, 1.0e9f);
	glm::vec3 hi = glm::vec3(-1.0e9f, -1.0e9f, -1.0e9f);
	for (const Prim& p : f.prims)
	{
		const glm::vec3 r = glm::vec3(p.br, p.br, p.br);
		lo = glm::min(lo, p.bc - r);
		hi = glm::max(hi, p.bc + r);
	}
	const float margin = cell * 3.0f + 0.05f;
	lo = lo - glm::vec3(margin, margin, margin);
	hi = hi + glm::vec3(margin, margin, margin);
	const int nx = static_cast<int>(std::ceil((hi.x - lo.x) / cell)) + 1;
	const int ny = static_cast<int>(std::ceil((hi.y - lo.y) / cell)) + 1;
	const int nz = static_cast<int>(std::ceil((hi.z - lo.z) / cell)) + 1;
	if (nx < 4 || ny < 4 || nz < 4)
		return false;
	const size_t total = static_cast<size_t>(nx) * static_cast<size_t>(ny) * static_cast<size_t>(nz);
	if (total > 16000000)
		return false;
	auto at = [nx, ny](int i, int j, int k) {
		return (static_cast<size_t>(k) * static_cast<size_t>(ny) + static_cast<size_t>(j)) * static_cast<size_t>(nx)
			+ static_cast<size_t>(i);
	};

	constexpr int kBlock = 4;
	const int bx = (nx + kBlock - 1) / kBlock;
	const int by = (ny + kBlock - 1) / kBlock;
	const int bz = (nz + kBlock - 1) / kBlock;
	std::vector<float> blockVal(static_cast<size_t>(bx) * static_cast<size_t>(by) * static_cast<size_t>(bz));
	const float half = static_cast<float>(kBlock) * cell * 0.8660254f;
	const float keep = half * 1.7f + cell * 2.0f + 0.04f;
	for (int k = 0; k < bz; ++k)
	{
		if (cancel.load(std::memory_order_relaxed))
			return false;
		for (int j = 0; j < by; ++j)
			for (int i = 0; i < bx; ++i)
			{
				const glm::vec3 c = glm::vec3(lo.x + (static_cast<float>(i * kBlock) + kBlock * 0.5f) * cell, lo.y + (static_cast<float>(j * kBlock) + kBlock * 0.5f) * cell, lo.z + (static_cast<float>(k * kBlock) + kBlock * 0.5f) * cell);
				blockVal[(static_cast<size_t>(k) * by + j) * bx + i] = Eval(f, c);
			}
	}

	std::vector<float> val(total);
	for (int k = 0; k < nz; ++k)
	{
		if (cancel.load(std::memory_order_relaxed))
			return false;
		for (int j = 0; j < ny; ++j)
			for (int i = 0; i < nx; ++i)
			{
				const float bv = blockVal[(static_cast<size_t>(k / kBlock) * by + j / kBlock) * bx + i / kBlock];
				val[at(i, j, k)] = std::fabs(bv) > keep ? bv
					: Eval(f, glm::vec3(lo.x + static_cast<float>(i) * cell, lo.y + static_cast<float>(j) * cell, lo.z + static_cast<float>(k) * cell));
			}
	}

	const int cx = nx - 1;
	const int cy = ny - 1;
	const int cz = nz - 1;
	auto cid = [cx, cy](int i, int j, int k) {
		return (static_cast<size_t>(k) * static_cast<size_t>(cy) + static_cast<size_t>(j)) * static_cast<size_t>(cx)
			+ static_cast<size_t>(i);
	};
	std::vector<int> cellVert(static_cast<size_t>(cx) * static_cast<size_t>(cy) * static_cast<size_t>(cz), -1);
	for (int k = 0; k < cz; ++k)
	{
		if (cancel.load(std::memory_order_relaxed))
			return false;
		for (int j = 0; j < cy; ++j)
			for (int i = 0; i < cx; ++i)
			{
				float v[8];
				int mask = 0;
				for (int c = 0; c < 8; ++c)
				{
					v[c] = val[at(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1))];
					if (v[c] < 0.0f)
						mask |= 1 << c;
				}
				if (mask == 0 || mask == 255)
					continue;
				glm::vec3 sum;
				int n = 0;
				for (int a = 0; a < 8; ++a)
					for (int bit = 1; bit < 8; bit <<= 1)
					{
						if (a & bit)
							continue;
						const int b = a | bit;
						if (((mask >> a) & 1) == ((mask >> b) & 1))
							continue;
						const float t = v[a] / (v[a] - v[b]);
						const glm::vec3 pa = glm::vec3(static_cast<float>(a & 1), static_cast<float>((a >> 1) & 1), static_cast<float>((a >> 2) & 1));
						const glm::vec3 pb = glm::vec3(static_cast<float>(b & 1), static_cast<float>((b >> 1) & 1), static_cast<float>((b >> 2) & 1));
						sum = sum + Lerp(pa, pb, t);
						++n;
					}
				if (n == 0)
					continue;
				const glm::vec3 s = sum * (1.0f / static_cast<float>(n));
				cellVert[cid(i, j, k)] = static_cast<int>(m.pos.size());
				m.pos.push_back(glm::vec3(lo.x + (static_cast<float>(i) + s.x) * cell, lo.y + (static_cast<float>(j) + s.y) * cell, lo.z + (static_cast<float>(k) + s.z) * cell));
			}
	}

	const size_t nv = m.pos.size();
	m.nrm.resize(nv);
	m.prim.resize(nv);
	m.param.resize(nv);
	for (size_t v = 0; v < nv; ++v)
	{
		if ((v & 1023) == 0 && cancel.load(std::memory_order_relaxed))
			return false;
		const glm::vec3 p0 = m.pos[v];
		glm::vec3 p = p0;
		for (int it = 0; it < 2; ++it)
		{
			const float d = Eval(f, p);
			const glm::vec3 g = Gradient(f, p, cell * 0.25f);
			const float g2 = glm::dot(g, g);
			if (g2 < 1.0e-8f)
				break;
			p = p - g * (d / g2);
		}
		const glm::vec3 off = p - p0;
		const float ol = glm::length(off);
		if (ol > cell * 0.75f)
			p = p0 + off * (cell * 0.75f / ol);
		m.pos[v] = p;
		m.nrm[v] = Normalize(Gradient(f, p, cell * 0.35f), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		Eval(f, p, &m.prim[v], &m.param[v]);
	}

	auto quad = [&m](int a, int b, int c, int d) {
		if (a < 0 || b < 0 || c < 0 || d < 0)
			return;
		const uint32_t ua = static_cast<uint32_t>(a), ub = static_cast<uint32_t>(b);
		const uint32_t uc = static_cast<uint32_t>(c), ud = static_cast<uint32_t>(d);
		if (glm::length(m.pos[ua] - m.pos[uc]) <= glm::length(m.pos[ub] - m.pos[ud]))
			m.tris.insert(m.tris.end(), { ua, ub, uc, ua, uc, ud });
		else
			m.tris.insert(m.tris.end(), { ua, ub, ud, ub, uc, ud });
	};
	for (int k = 0; k < nz; ++k)
		for (int j = 0; j < ny; ++j)
			for (int i = 0; i < nx; ++i)
			{
				const bool s0 = val[at(i, j, k)] < 0.0f;
				if (i + 1 < nx && j >= 1 && k >= 1 && j < cy && k < cz && s0 != (val[at(i + 1, j, k)] < 0.0f))
					quad(cellVert[cid(i, j - 1, k - 1)], cellVert[cid(i, j, k - 1)], cellVert[cid(i, j, k)],
						cellVert[cid(i, j - 1, k)]);
				if (j + 1 < ny && i >= 1 && k >= 1 && i < cx && k < cz && s0 != (val[at(i, j + 1, k)] < 0.0f))
					quad(cellVert[cid(i - 1, j, k - 1)], cellVert[cid(i, j, k - 1)], cellVert[cid(i, j, k)],
						cellVert[cid(i - 1, j, k)]);
				if (k + 1 < nz && i >= 1 && j >= 1 && i < cx && j < cy && s0 != (val[at(i, j, k + 1)] < 0.0f))
					quad(cellVert[cid(i - 1, j - 1, k)], cellVert[cid(i, j - 1, k)], cellVert[cid(i, j, k)],
						cellVert[cid(i - 1, j, k)]);
			}
	return true;
}

static float SegDist(glm::vec3 p, glm::vec3 a, glm::vec3 b)
{
	const glm::vec3 ba = b - a;
	const float l2 = std::max(glm::dot(ba, ba), 1.0e-12f);
	const float h = std::clamp(glm::dot(p - a, ba) / l2, 0.0f, 1.0f);
	return glm::length(p - a - ba * h);
}

static void Weigh(const Field& f, const DemonBoneDef* bn, glm::vec3 p, int prim, uint8_t* idx, float* w)
{
	int owner = DemonBone_Chest;
	bool rigid = false;
	if (prim >= 0 && static_cast<size_t>(prim) < f.prims.size())
	{
		owner = std::clamp(f.prims[static_cast<size_t>(prim)].bone, 0, kDemonBones - 1);
		rigid = f.prims[static_cast<size_t>(prim)].rigid;
	}
	for (int i = 0; i < 4; ++i)
	{
		idx[i] = static_cast<uint8_t>(owner);
		w[i] = 0.0f;
	}
	w[0] = 1.0f;
	if (rigid)
		return;
	int cand[kDemonBones];
	float score[kDemonBones];
	int n = 0;
	cand[n++] = owner;
	if (bn[owner].parent >= 0)
		cand[n++] = bn[owner].parent;
	for (int b = 0; b < kDemonBones && n < kDemonBones; ++b)
		if (bn[b].parent == owner)
			cand[n++] = b;
	int order[kDemonBones];
	for (int i = 0; i < n; ++i)
	{
		const DemonBoneDef& b = bn[cand[i]];
		const float d = std::max(SegDist(p, glm::make_vec3(b.head), glm::make_vec3(b.tail)) - b.radius, 0.0f) + 0.03f;
		const float d2 = d * d;
		score[i] = (cand[i] == owner ? 2.5f : 1.0f) / (d2 * d2);
		order[i] = i;
	}
	std::sort(order, order + n, [&score](int a, int b) { return score[a] > score[b]; });
	const int m = std::min(n, 4);
	float sum = 0.0f;
	for (int i = 0; i < m; ++i)
		sum += score[order[i]];
	if (!(sum > 0.0f))
		return;
	float kept = 0.0f;
	for (int i = 0; i < m; ++i)
	{
		const float wi = score[order[i]] / sum;
		idx[i] = static_cast<uint8_t>(cand[order[i]]);
		w[i] = wi < 0.02f ? 0.0f : wi;
		kept += w[i];
	}
	if (kept > 0.0f)
		for (int i = 0; i < m; ++i)
			w[i] /= kept;
}

static void Finalize(const Field& f, const NetMesh& net, DemonBody& out)
{
	static const char* const kNames[DemonMat_Count] = { "demon_skin", "demon_horn", "demon_claw", "demon_tatter" };
	const size_t triCount = net.tris.size() / 3;
	std::vector<uint32_t> lists[DemonMat_Count];
	std::unordered_map<uint64_t, uint32_t> remap;
	remap.reserve(net.pos.size() * 2);
	std::vector<eqg::Vertex>& verts = out.model.vertices;
	verts.clear();
	verts.reserve(net.pos.size() + net.pos.size() / 3);
	std::vector<uint32_t> source;
	std::vector<uint8_t> vmat;
	for (size_t t = 0; t < triCount; ++t)
	{
		const uint32_t tri[3] = { net.tris[t * 3], net.tris[t * 3 + 1], net.tris[t * 3 + 2] };
		const glm::vec3 a = net.pos[tri[0]];
		const glm::vec3 b = net.pos[tri[1]];
		const glm::vec3 c = net.pos[tri[2]];
		const glm::vec3 cen = (a + b + c) * (1.0f / 3.0f);
		int prim = -1;
		float param = 0.0f;
		Eval(f, cen, &prim, &param);
		int mat = prim >= 0 ? std::clamp(f.prims[static_cast<size_t>(prim)].mat, 0, DemonMat_Count - 1) : DemonMat_Skin;
		if (mat == DemonMat_Skin && cen.z < kTatterTop)
			mat = DemonMat_Tatter;
		const glm::vec3 fn = glm::cross(b - a, c - a);
		const float ax = std::fabs(fn.x), ay = std::fabs(fn.y), az = std::fabs(fn.z);
		int axis = 0;
		if (mat == DemonMat_Skin)
			axis = (ax >= ay && ax >= az) ? 0 : (ay >= az ? 1 : 2);
		else if (mat == DemonMat_Tatter)
			axis = ax >= ay ? 0 : 1;
		for (int k = 0; k < 3; ++k)
		{
			const uint64_t key = (static_cast<uint64_t>(tri[k]) << 4) | (static_cast<uint64_t>(mat) << 2)
				| static_cast<uint64_t>(axis);
			uint32_t idx;
			const auto it = remap.find(key);
			if (it != remap.end())
				idx = it->second;
			else
			{
				idx = static_cast<uint32_t>(verts.size());
				remap.emplace(key, idx);
				const glm::vec3 p = net.pos[tri[k]];
				const glm::vec3 n = net.nrm[tri[k]];
				eqg::Vertex v{};
				v.px = p.x;
				v.py = p.y;
				v.pz = p.z;
				v.nx = n.x;
				v.ny = n.y;
				v.nz = n.z;
				if (mat == DemonMat_Skin)
				{
					v.u = (axis == 0 ? p.y : p.x) * kSkinRepeat;
					v.v = (axis == 2 ? p.y : p.z) * kSkinRepeat;
				}
				else if (mat == DemonMat_Tatter)
				{
					v.u = (axis == 0 ? p.y : p.x) * kSkinRepeat;
					v.v = std::clamp((kTatterTop - p.z) / (kTatterTop - kTatterBottom), 0.0f, 0.94f);
				}
				else
				{
					const int vp = net.prim[tri[k]];
					const bool same = vp >= 0 && f.prims[static_cast<size_t>(vp)].mat == mat;
					v.u = (p.x + p.y + p.z) * 1.5f;
					v.v = same ? std::clamp(net.param[tri[k]], 0.0f, 0.98f) : 0.02f;
				}
				verts.push_back(v);
				source.push_back(tri[k]);
				vmat.push_back(static_cast<uint8_t>(mat));
			}
			lists[mat].push_back(idx);
		}
	}

	out.model.indices.clear();
	out.model.submeshes.clear();
	out.model.materials.clear();
	for (int mtl = 0; mtl < DemonMat_Count; ++mtl)
	{
		eqg::Material em;
		em.name = kNames[mtl];
		em.diffuseTexture = kNames[mtl];
		em.tint = 0xFFFFFFFFu;
		out.model.materials.push_back(em);
		if (lists[mtl].empty())
			continue;
		eqg::SubMesh sm;
		sm.name = kNames[mtl];
		sm.firstIndex = static_cast<uint32_t>(out.model.indices.size());
		sm.indexCount = static_cast<uint32_t>(lists[mtl].size());
		sm.materialIndex = mtl;
		out.model.indices.insert(out.model.indices.end(), lists[mtl].begin(), lists[mtl].end());
		out.model.submeshes.push_back(sm);
	}
	out.triangles = static_cast<int>(out.model.indices.size() / 3);
	out.model.boneCount = kDemonBones;

	glm::vec3 lo = glm::vec3(1.0e9f, 1.0e9f, 1.0e9f);
	glm::vec3 hi = glm::vec3(-1.0e9f, -1.0e9f, -1.0e9f);
	const size_t nv = verts.size();
	out.boneIdx.assign(nv * 4, 0);
	out.boneW.assign(nv * 4, 0.0f);
	out.emitVerts.clear();
	std::vector<int> baseDone(net.pos.size(), -1);
	for (size_t v = 0; v < nv; ++v)
	{
		const glm::vec3 p = glm::vec3(verts[v].px, verts[v].py, verts[v].pz);
		lo = glm::min(lo, p);
		hi = glm::max(hi, p);
		const uint32_t src = source[v];
		if (baseDone[src] >= 0)
		{
			const size_t from = static_cast<size_t>(baseDone[src]) * 4;
			std::copy(out.boneIdx.begin() + from, out.boneIdx.begin() + from + 4, out.boneIdx.begin() + v * 4);
			std::copy(out.boneW.begin() + from, out.boneW.begin() + from + 4, out.boneW.begin() + v * 4);
		}
		else
		{
			Weigh(f, out.bones, net.pos[src], net.prim[src], out.boneIdx.data() + v * 4, out.boneW.data() + v * 4);
			baseDone[src] = static_cast<int>(v);
		}
		if (vmat[v] == DemonMat_Skin && p.z > 0.2f && (v % 5) == 0)
			out.emitVerts.push_back(static_cast<uint32_t>(v));
	}
	CopyToArray(lo, out.model.minB);
	CopyToArray(hi, out.model.maxB);
}

static uint32_t HashI(int x, int y, uint32_t seed)
{
	uint32_t h = static_cast<uint32_t>(x) * 0x8DA6B343u ^ static_cast<uint32_t>(y) * 0xD8163841u ^ seed * 0xCB1AB31Fu;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return h;
}

static float Hash01(int x, int y, uint32_t seed)
{
	return static_cast<float>(HashI(x, y, seed) & 0xFFFFFF) / 16777216.0f;
}

static int Wrap(int a, int n)
{
	a %= n;
	return a < 0 ? a + n : a;
}

static float TileNoise(float x, float y, int px, int py, uint32_t seed)
{
	const float fx = std::floor(x), fy = std::floor(y);
	const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
	float tx = x - fx, ty = y - fy;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	const float a = Hash01(Wrap(ix, px), Wrap(iy, py), seed);
	const float b = Hash01(Wrap(ix + 1, px), Wrap(iy, py), seed);
	const float c = Hash01(Wrap(ix, px), Wrap(iy + 1, py), seed);
	const float d = Hash01(Wrap(ix + 1, px), Wrap(iy + 1, py), seed);
	const float top = a + (b - a) * tx;
	const float bot = c + (d - c) * tx;
	return top + (bot - top) * ty;
}

static float TileFbm(float u, float v, int bx, int by, int octaves, uint32_t seed)
{
	float sum = 0.0f, amp = 0.5f, norm = 0.0f;
	int px = bx, py = by;
	for (int o = 0; o < octaves; ++o)
	{
		sum += amp * TileNoise(u * static_cast<float>(px), v * static_cast<float>(py), px, py,
			seed + static_cast<uint32_t>(o) * 1013u);
		norm += amp;
		amp *= 0.5f;
		px *= 2;
		py *= 2;
	}
	return norm > 0.0f ? sum / norm : 0.0f;
}

struct VCell
{
	float    f1 = 1.0e9f;
	float    f2 = 1.0e9f;
	uint32_t id = 0;
};

static VCell TileVoronoi(float u, float v, int n, uint32_t seed)
{
	const float x = u * static_cast<float>(n), y = v * static_cast<float>(n);
	const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
	VCell r;
	for (int dy = -1; dy <= 1; ++dy)
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int gx = cx + dx, gy = cy + dy;
			const int wx = Wrap(gx, n), wy = Wrap(gy, n);
			const float px = static_cast<float>(gx) + 0.1f + 0.8f * Hash01(wx, wy, seed);
			const float py = static_cast<float>(gy) + 0.1f + 0.8f * Hash01(wx, wy, seed ^ 0x9E3779B9u);
			const float d = std::sqrt((px - x) * (px - x) + (py - y) * (py - y));
			if (d < r.f1)
			{
				r.f2 = r.f1;
				r.f1 = d;
				r.id = HashI(wx, wy, seed + 7u);
			}
			else if (d < r.f2)
				r.f2 = d;
		}
	return r;
}

static float Wrap01(float a)
{
	return a - std::floor(a);
}

static dds::Image NewImage(uint32_t w, uint32_t h)
{
	dds::Image img;
	img.width = w;
	img.height = h;
	img.format = dds::Image::RGBA8;
	img.rowPitch = w * 4;
	img.pixels.assign(static_cast<size_t>(w) * h * 4, 255);
	return img;
}

static void Put(dds::Image& img, uint32_t x, uint32_t y, glm::vec3 c, uint8_t a)
{
	uint8_t* p = img.pixels.data() + static_cast<size_t>(y) * img.rowPitch + static_cast<size_t>(x) * 4;
	p[0] = static_cast<uint8_t>(std::clamp(c.x, 0.0f, 1.0f) * 255.0f + 0.5f);
	p[1] = static_cast<uint8_t>(std::clamp(c.y, 0.0f, 1.0f) * 255.0f + 0.5f);
	p[2] = static_cast<uint8_t>(std::clamp(c.z, 0.0f, 1.0f) * 255.0f + 0.5f);
	p[3] = a;
}

static dds::Image MakeSkin(const DemonLook& lk)
{
	constexpr uint32_t n = 512;
	dds::Image img = NewImage(n, n);
	const glm::vec3 skin = glm::make_vec3(lk.skin), hi = glm::make_vec3(lk.skinHi), vein = glm::make_vec3(lk.vein), hot = glm::make_vec3(lk.veinHot);
	const uint32_t seed = lk.seed;
	for (uint32_t y = 0; y < n; ++y)
		for (uint32_t x = 0; x < n; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(n);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(n);
			const float warp = TileFbm(u, v, 6, 6, 3, seed + 5u);
			const float warp2 = TileFbm(u, v, 6, 6, 3, seed + 6u);
			const VCell big = TileVoronoi(Wrap01(u + (warp - 0.5f) * 0.05f), Wrap01(v + (warp2 - 0.5f) * 0.05f), 6, seed);
			const VCell small = TileVoronoi(u, v, 24, seed + 31u);
			const float e = big.f2 - big.f1;
			const float w = 0.05f + 0.07f * TileFbm(u, v, 12, 12, 2, seed + 11u);
			const float core = 1.0f - glm::smoothstep(0.0f, w * 0.4f, e);
			const float veinAmt = 1.0f - glm::smoothstep(w * 0.35f, w, e);
			const float halo = 1.0f - glm::smoothstep(w, w * 4.0f, e);
			const float bevel = glm::smoothstep(w, w * 1.8f, e) * (1.0f - glm::smoothstep(w * 1.8f, w * 4.0f, e));
			const float scale = glm::smoothstep(0.0f, 0.15f, small.f2 - small.f1);
			const float grain = TileFbm(u, v, 24, 24, 3, seed + 17u);
			const float plate = 0.75f + 0.5f * static_cast<float>(big.id & 0xFF) / 255.0f;
			glm::vec3 col = skin * (plate * (0.6f + 0.8f * grain) * (0.55f + 0.45f * scale)) + hi * (bevel * 0.4f);
			col = col + vein * (halo * (1.0f - veinAmt) * 0.22f);
			const float fleck = (Hash01(static_cast<int>(x), static_cast<int>(y), seed + 99u) > 0.996f && halo > 0.3f)
				? 1.0f : 0.0f;
			col = Lerp(col, hot, fleck * 0.8f);
			col = Lerp(col, Lerp(vein, hot, core), veinAmt);
			Put(img, x, y, col, 255);
		}
	return img;
}

static dds::Image MakeHorn(const DemonLook& lk, glm::vec3 baseCol, glm::vec3 tipCol, int rings, uint32_t w, uint32_t h, uint32_t seed,
	bool skinBase)
{
	dds::Image img = NewImage(w, h);
	const glm::vec3 vein = glm::make_vec3(lk.vein), skin = glm::make_vec3(lk.skin);
	for (uint32_t y = 0; y < h; ++y)
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float streak = TileFbm(u, v, 8, 4, 3, seed + 41u);
			float ridge = 0.5f + 0.5f * std::sin(v * kPi * 2.0f * static_cast<float>(rings) + streak * 4.0f);
			ridge = ridge * ridge * ridge;
			const float tip = glm::smoothstep(0.35f, 1.0f, v);
			glm::vec3 col = Lerp(baseCol, tipCol, tip) * ((0.7f + 0.5f * streak) * (1.0f - 0.4f * ridge));
			if (skinBase)
				col = Lerp(skin, col, glm::smoothstep(0.0f, 0.15f, v));
			const float seep = (1.0f - glm::smoothstep(0.0f, 0.2f, v)) * glm::smoothstep(0.55f, 0.75f, streak);
			col = Lerp(col, vein, seep * 0.85f);
			Put(img, x, y, col, 255);
		}
	return img;
}

static dds::Image MakeTatter(const DemonLook& lk)
{
	constexpr uint32_t n = 128;
	dds::Image img = NewImage(n, n);
	const glm::vec3 skin = glm::make_vec3(lk.skin), smoke = glm::make_vec3(lk.smoke), vein = glm::make_vec3(lk.vein);
	const uint32_t seed = lk.seed;
	for (uint32_t y = 0; y < n; ++y)
		for (uint32_t x = 0; x < n; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(n);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(n);
			const float strands = TileFbm(u, v, 16, 2, 3, seed + 77u);
			const float th = glm::smoothstep(0.03f, 0.92f, v);
			const bool solid = v < 0.04f || (v < 0.9f && strands > 0.22f + 0.62f * th);
			const float g = TileFbm(u, v, 8, 8, 3, seed + 79u);
			glm::vec3 col = Lerp(skin, smoke, th) * (0.6f + 0.7f * g);
			const float ember = glm::smoothstep(0.72f, 0.85f, TileFbm(u, v, 16, 16, 2, seed + 83u)) * (1.0f - th);
			col = Lerp(col, vein, ember * 0.7f);
			Put(img, x, y, col, solid ? 255 : 0);
		}
	return img;
}

const DemonLook& DemonLookFor(int lookIndex)
{
	return kLooks[(lookIndex >= 0 && lookIndex < kDemonLooks) ? lookIndex : 0];
}

void BuildDemonSkeleton(DemonBoneDef bones[kDemonBones])
{
	SetBone(bones, DemonBone_Root, -1, glm::vec3(0.0f, -0.02f, 0.0f), glm::vec3(0.0f, -0.03f, 0.26f), 0.15f);
	SetBone(bones, DemonBone_Spine, DemonBone_Root, glm::vec3(0.0f, -0.03f, 0.26f), glm::vec3(0.0f, -0.02f, 0.50f), 0.16f);
	SetBone(bones, DemonBone_Chest, DemonBone_Spine, glm::vec3(0.0f, -0.02f, 0.50f), glm::vec3(0.0f, 0.03f, 0.76f), 0.20f);
	SetBone(bones, DemonBone_Neck, DemonBone_Chest, glm::vec3(0.0f, 0.03f, 0.76f), glm::vec3(0.0f, 0.15f, 0.90f), 0.09f);
	SetBone(bones, DemonBone_Head, DemonBone_Neck, glm::vec3(0.0f, 0.15f, 0.90f), glm::vec3(0.0f, 0.26f, 1.00f), 0.08f);
	SetBone(bones, DemonBone_Jaw, DemonBone_Head, glm::vec3(0.0f, 0.17f, 0.92f), glm::vec3(0.0f, 0.31f, 0.865f), 0.03f);
	bones[DemonBone_Jaw].curlAxis[0] = -1.0f;
	const glm::vec3 up = glm::vec3(0.0f, 0.0f, 1.0f);
	for (int side = 0; side < 2; ++side)
	{
		const float sg = side == 0 ? -1.0f : 1.0f;
		const int clav = DemonArmBone(side, DemonArm_Clav);
		const int upper = DemonArmBone(side, DemonArm_Upper);
		const int fore = DemonArmBone(side, DemonArm_Fore);
		const int hand = DemonArmBone(side, DemonArm_Hand);
		const glm::vec3 base = glm::vec3(sg * 0.05f, 0.0f, 0.74f);
		const glm::vec3 shoulder = glm::vec3(sg * 0.29f, -0.01f, 0.80f);
		const glm::vec3 elbow = glm::vec3(sg * 0.50f, 0.10f, 0.50f);
		const glm::vec3 wrist = glm::vec3(sg * 0.62f, 0.36f, 0.32f);
		const glm::vec3 knuckle = glm::vec3(sg * 0.67f, 0.50f, 0.25f);
		SetBone(bones, clav, DemonBone_Chest, base, shoulder, 0.08f);
		SetBone(bones, upper, clav, shoulder, elbow, 0.075f);
		SetBone(bones, fore, upper, elbow, wrist, 0.058f);
		SetBone(bones, hand, fore, wrist, knuckle, 0.045f);
		const glm::vec3 hd = Normalize(knuckle - wrist, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		const glm::vec3 lat = Normalize(glm::cross(hd, up), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		const glm::vec3 palm = Normalize(glm::cross(hd, lat), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
		CopyToArray(Normalize(glm::cross(hd, palm), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f), bones[hand].curlAxis);
		const glm::vec3 inner = glm::dot(lat, glm::vec3(sg, 0.0f, 0.0f)) < 0.0f ? lat : lat * -1.0f;
		const glm::vec3 outer = inner * -1.0f;
		for (int c = 0; c < 4; ++c)
		{
			glm::vec3 root, dir0, dir1;
			float len0, len1;
			if (c == 0)
			{
				root = wrist + hd * 0.07f + inner * 0.055f + palm * 0.015f;
				dir0 = Normalize(hd * 0.55f + inner * 0.75f + palm * 0.35f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
				len0 = 0.07f;
				dir1 = Normalize(dir0 + palm * 0.5f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
				len1 = 0.10f;
			}
			else
			{
				const float o = static_cast<float>(c - 2);
				root = knuckle + outer * (o * 0.045f) + palm * 0.012f;
				dir0 = Normalize(hd + outer * (o * 0.22f) + palm * 0.2f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
				len0 = 0.085f;
				dir1 = Normalize(dir0 + palm * 0.55f, glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f);
				len1 = 0.13f;
			}
			const int b0 = DemonClawBone(side, c, 0);
			const int b1 = DemonClawBone(side, c, 1);
			const glm::vec3 joint = root + dir0 * len0;
			SetBone(bones, b0, hand, root, joint, 0.022f);
			SetBone(bones, b1, b0, joint, joint + dir1 * len1, 0.015f);
			CopyToArray(Normalize(glm::cross(dir0, palm), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f), bones[b0].curlAxis);
			CopyToArray(Normalize(glm::cross(dir1, palm), glm::vec3{ 0.0f, 0.0f, 1.0f }, 1.0e-8f), bones[b1].curlAxis);
		}
	}
}

bool BuildDemonBody(int lookIndex, DemonBody& out, const std::atomic<bool>& cancel)
{
	const auto start = std::chrono::steady_clock::now();
	const DemonLook& lk = DemonLookFor(lookIndex);
	out = DemonBody{};
	BuildDemonSkeleton(out.bones);
	Field f;
	BuildField(lk, out.bones, f, out);
	NetMesh net;
	float cell = 0.016f;
	for (int pass = 0; pass < 3; ++pass)
	{
		net = NetMesh{};
		if (!SurfaceNet(f, cell, cancel, net))
		{
			out.error = cancel.load() ? "cancelled" : "surface extraction failed";
			return false;
		}
		out.passes = pass + 1;
		out.cell = cell;
		const float tris = static_cast<float>(net.tris.size() / 3);
		if ((tris >= 15000.0f && tris <= 30000.0f) || pass == 2)
			break;
		cell *= std::clamp(std::sqrt(std::max(tris, 1.0f) / 22000.0f), 0.55f, 1.8f);
	}
	if (net.tris.empty())
	{
		out.error = "empty surface";
		return false;
	}
	if (cancel.load())
	{
		out.error = "cancelled";
		return false;
	}
	Finalize(f, net, out);
	if (out.model.vertices.empty() || out.model.indices.empty())
	{
		out.error = "no geometry";
		return false;
	}
	out.textures.clear();
	out.textures.push_back(MakeSkin(lk));
	out.textures.push_back(MakeHorn(lk, glm::make_vec3(lk.horn), glm::make_vec3(lk.hornTip), 16, 64, 256, lk.seed + 3u, false));
	out.textures.push_back(MakeHorn(lk, glm::make_vec3(lk.claw), glm::make_vec3(lk.clawTip), 6, 32, 128, lk.seed + 9u, true));
	out.textures.push_back(MakeTatter(lk));
	out.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
	return true;
}

} // namespace eqgfx::gpu
