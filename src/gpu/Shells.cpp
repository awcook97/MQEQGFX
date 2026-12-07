#include "Shells.h"
#include "../PerfOptions.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace eqgfx::gpu {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318531f;

constexpr int kDomeFreq = 9;

constexpr int kCrystals = 18;
constexpr int kMinCrystals = 12;
constexpr int kHexSides = 6;
constexpr int kLowerSideBase = 0;
constexpr int kUpperSideBase = kLowerSideBase + kHexSides * 4;
constexpr int kTipBase = kUpperSideBase + kHexSides * 4;
constexpr int kBaseCapBase = kTipBase + kHexSides * 3;
constexpr int kMidCapLowBase = kBaseCapBase + kHexSides + 1;
constexpr int kMidCapHighBase = kMidCapLowBase + kHexSides + 1;
constexpr int kCrystalVerts = kMidCapHighBase + kHexSides + 1;
constexpr uint32_t kCrystalTotalVerts = static_cast<uint32_t>(kCrystals * kCrystalVerts);
static_assert(kCrystalVerts == 87, "crystal vertex layout");

constexpr float kTileSide = 0.92f;
constexpr float kTileUV[3][2] = {
	{ 0.04f, 0.06f },
	{ 0.96f, 0.06f },
	{ 0.5f, 0.06f + kTileSide * 0.8660254f },
};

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

V3 Rotate(const V3& v, const V3& k, float c, float s)
{
	return v * c + Cross(k, v) * s + k * (Dot(k, v) * (1.0f - c));
}

V3 RotZ(const V3& v, float c, float s)
{
	return { v.x * c - v.y * s, v.x * s + v.y * c, v.z };
}

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
float Smooth(float v) { v = Clamp01(v); return v * v * (3.0f - 2.0f * v); }

float SmoothRange(float a, float b, float v)
{
	if (b <= a)
		return v >= b ? 1.0f : 0.0f;
	return Smooth((v - a) / (b - a));
}

float EaseOutBack(float x)
{
	x = Clamp01(x) - 1.0f;
	return 1.0f + 2.2f * x * x * x + 1.2f * x * x;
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

float CellEdge(float u, float v)
{
	float d2[3];
	for (int i = 0; i < 3; ++i)
	{
		const float dx = u - kTileUV[i][0];
		const float dy = v - kTileUV[i][1];
		d2[i] = dx * dx + dy * dy;
	}
	int nearest = 0;
	for (int i = 1; i < 3; ++i)
		if (d2[i] < d2[nearest])
			nearest = i;
	float second = 1.0e9f;
	for (int i = 0; i < 3; ++i)
		if (i != nearest)
			second = std::min(second, d2[i]);
	const float b = (second - d2[nearest]) / (2.0f * kTileSide);
	return Clamp01(b / (0.5f * kTileSide));
}

dds::Image MakeDomeCells()
{
	const uint32_t w = 256;
	const uint32_t h = 256;
	dds::Image img = MakeImage(w, h);
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float e = CellEdge(u, v);
			const float core = 1.0f - SmoothRange(0.0f, 0.075f, e);
			const float halo = std::exp(-e * 7.0f);
			const float ringD = (e - 0.52f) / 0.03f;
			const float ring = 0.28f * std::exp(-ringD * ringD);
			const float nodeD = (1.0f - e) / 0.07f;
			const float node = 0.30f * std::exp(-nodeD * nodeD);
			const float val = 0.30f + 0.70f * core + 0.32f * halo + ring + node;
			Put(img, x, y, V3{ val, val, val }, 1.0f);
		}
	}
	return img;
}

dds::Image MakeDomeLattice()
{
	const uint32_t w = 256;
	const uint32_t h = 256;
	const float lineW = 0.13f;
	dds::Image img = MakeImage(w, h);
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float e = CellEdge(u, v);
			const bool line = e < lineW;
			const float val = line ? 0.70f + 0.30f * (1.0f - e / lineW) : 0.70f;
			Put(img, x, y, V3{ val, val, val }, line ? 1.0f : 0.0f);
		}
	}
	return img;
}

dds::Image MakeCrystal()
{
	const uint32_t w = 128;
	const uint32_t h = 256;
	dds::Image img = MakeImage(w, h);
	for (uint32_t y = 0; y < h; ++y)
	{
		for (uint32_t x = 0; x < w; ++x)
		{
			const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
			const float streak = Fbm(u, v, 8, 1, 101u, 4);
			const float cloud = Fbm(u, v, 3, 6, 113u, 4);
			const float ridgeA = 1.0f - std::fabs(2.0f * Fbm(u, v, 4, 8, 127u, 4) - 1.0f);
			const float ridgeB = 1.0f - std::fabs(2.0f * Fbm(u, v, 6, 4, 131u, 3) - 1.0f);
			const float crack = std::max(SmoothRange(0.90f, 0.985f, ridgeA), 0.6f * SmoothRange(0.93f, 0.99f, ridgeB));
			const float edge = std::min(u, 1.0f - u);
			const float frost = 1.0f - SmoothRange(0.0f, 0.16f, edge);
			const float grain = Fbm(u, v, 32, 64, 137u, 2);
			float val = 0.40f + 0.22f * cloud + 0.14f * streak;
			val += 0.45f * crack;
			val = val + ((0.88f + 0.12f * grain) - val) * (frost * 0.85f);
			Put(img, x, y, V3{ val * 0.93f, val * 0.97f, val }, 1.0f);
		}
	}
	return img;
}

struct DomeGeo
{
	std::vector<V3>    pos;
	std::vector<float> uv;
};

DomeGeo MakeDomeGeo()
{
	V3 ico[12];
	ico[0] = { 0.0f, 0.0f, 1.0f };
	ico[11] = { 0.0f, 0.0f, -1.0f };
	const float rz = 1.0f / std::sqrt(5.0f);
	const float rr = 2.0f / std::sqrt(5.0f);
	for (int k = 0; k < 5; ++k)
	{
		const float a0 = kTwoPi * static_cast<float>(k) / 5.0f;
		const float a1 = a0 + kPi / 5.0f;
		ico[1 + k] = { rr * std::cos(a0), rr * std::sin(a0), rz };
		ico[6 + k] = { rr * std::cos(a1), rr * std::sin(a1), -rz };
	}
	int faces[20][3];
	for (int k = 0; k < 5; ++k)
	{
		const int u0 = 1 + k;
		const int u1 = 1 + (k + 1) % 5;
		const int l0 = 6 + k;
		const int l1 = 6 + (k + 1) % 5;
		faces[k][0] = 0; faces[k][1] = u0; faces[k][2] = u1;
		faces[5 + k][0] = u0; faces[5 + k][1] = l0; faces[5 + k][2] = u1;
		faces[10 + k][0] = u1; faces[10 + k][1] = l0; faces[10 + k][2] = l1;
		faces[15 + k][0] = 11; faces[15 + k][1] = l1; faces[15 + k][2] = l0;
	}

	DomeGeo g;
	g.pos.reserve(3000);
	g.uv.reserve(6000);
	const float inv = 1.0f / static_cast<float>(kDomeFreq);
	auto point = [&](const V3& A, const V3& B, const V3& C, int i, int j) {
		const V3 p = A + (B - A) * (static_cast<float>(i) * inv) + (C - A) * (static_cast<float>(j) * inv);
		return Normalize(p, V3{ 0.0f, 0.0f, 1.0f });
	};
	auto emit = [&](const V3& a, const V3& b, const V3& c) {
		if (std::max(a.z, std::max(b.z, c.z)) <= 1e-4f)
			return;
		const V3 t[3] = { a, b, c };
		for (int k = 0; k < 3; ++k)
		{
			g.pos.push_back(t[k]);
			g.uv.push_back(kTileUV[k][0]);
			g.uv.push_back(kTileUV[k][1]);
		}
	};
	for (const auto& f : faces)
	{
		const V3& A = ico[f[0]];
		const V3& B = ico[f[1]];
		const V3& C = ico[f[2]];
		for (int i = 0; i < kDomeFreq; ++i)
		{
			for (int j = 0; i + j < kDomeFreq; ++j)
			{
				emit(point(A, B, C, i, j), point(A, B, C, i + 1, j), point(A, B, C, i, j + 1));
				if (i + j + 2 <= kDomeFreq)
					emit(point(A, B, C, i + 1, j), point(A, B, C, i + 1, j + 1), point(A, B, C, i, j + 1));
			}
		}
	}
	return g;
}

const DomeGeo& DomeGeometry()
{
	static const DomeGeo geo = MakeDomeGeo();
	return geo;
}

void BuildDomeModel(eqg::Model& m)
{
	const DomeGeo& g = DomeGeometry();
	m = eqg::Model{};
	const uint32_t count = static_cast<uint32_t>(g.pos.size());
	m.vertices.assign(count, eqg::Vertex{});
	m.indices.resize(count);
	for (uint32_t i = 0; i < count; ++i)
		m.indices[i] = i;
	m.materials.resize(1);
	m.materials[0].name = "shell_dome";
	m.submeshes.resize(1);
	m.submeshes[0].name = "dome";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = count;
	m.submeshes[0].materialIndex = 0;
}

void BuildCrystalModel(eqg::Model& m)
{
	m = eqg::Model{};
	m.vertices.assign(kCrystalTotalVerts, eqg::Vertex{});
	m.indices.reserve(static_cast<size_t>(kCrystals) * 144);
	for (int c = 0; c < kCrystals; ++c)
	{
		const uint32_t base = static_cast<uint32_t>(c * kCrystalVerts);
		for (int q = 0; q < kHexSides * 2; ++q)
		{
			const uint32_t a = base + static_cast<uint32_t>(kLowerSideBase + q * 4);
			m.indices.insert(m.indices.end(), { a, a + 1, a + 3, a, a + 3, a + 2 });
		}
		for (int k = 0; k < kHexSides; ++k)
		{
			const uint32_t a = base + static_cast<uint32_t>(kTipBase + k * 3);
			m.indices.insert(m.indices.end(), { a, a + 1, a + 2 });
		}
		const int caps[3] = { kBaseCapBase, kMidCapLowBase, kMidCapHighBase };
		for (int cap : caps)
		{
			const uint32_t ctr = base + static_cast<uint32_t>(cap);
			for (int k = 0; k < kHexSides; ++k)
			{
				const uint32_t r0 = ctr + 1 + static_cast<uint32_t>(k);
				const uint32_t r1 = ctr + 1 + static_cast<uint32_t>((k + 1) % kHexSides);
				m.indices.insert(m.indices.end(), { ctr, r0, r1 });
			}
		}
	}
	m.materials.resize(1);
	m.materials[0].name = "shell_crystal";
	m.submeshes.resize(1);
	m.submeshes[0].name = "crystal";
	m.submeshes[0].firstIndex = 0;
	m.submeshes[0].indexCount = static_cast<uint32_t>(m.indices.size());
	m.submeshes[0].materialIndex = 0;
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

V3 PosOf(const MeshVertex& v) { return { v.px, v.py, v.pz }; }
V3 NrmOf(const MeshVertex& v) { return { v.nx, v.ny, v.nz }; }

void CopyColors(MeshDraw& draw, const ShellDesc& d)
{
	for (int k = 0; k < 4; ++k)
	{
		draw.tint[k] = d.tint[k];
		draw.glow[k] = d.glow[k];
	}
}

bool GenerateDome(const ShellDesc& d, std::vector<MeshVertex>& verts, MeshDraw& draw, float& edgeAlpha)
{
	const DomeGeo& g = DomeGeometry();
	const size_t count = g.pos.size();
	if (count == 0)
		return false;

	const V3 origin = { d.pos[0], d.pos[1], d.pos[2] };
	const float R = std::clamp(d.radius, 0.1f, 500.0f);
	const float Rz = d.height > 0.0f ? std::min(d.height, R) : R;
	const float growth = Clamp01(d.growth);
	const float shatter = Clamp01(d.shatter);
	const float rise = 1.0f - (1.0f - growth) * (1.0f - growth) * (1.0f - growth);
	const float expand = 1.0f + 0.06f * shatter;
	const float rxy = R * (0.92f + 0.08f * rise) * expand;
	const float rzz = std::max(Rz * 0.02f, Rz * rise) * expand;
	const float spin = std::isfinite(d.spin) ? d.spin : 0.0f;
	const float cs = std::cos(spin);
	const float sn = std::sin(spin);

	verts.resize(count);
	for (size_t i = 0; i < count; ++i)
	{
		const V3& u = g.pos[i];
		const V3 p = RotZ(V3{ u.x * rxy, u.y * rxy, u.z * rzz }, cs, sn) + origin;
		const V3 n = RotZ(Normalize(V3{ u.x / rxy, u.y / rxy, u.z / rzz }, V3{ 0.0f, 0.0f, 1.0f }), cs, sn);
		SetV(verts[i], p, n, g.uv[i * 2], g.uv[i * 2 + 1]);
	}

	const float fade = SmoothRange(0.0f, 0.25f, growth);
	draw = MeshDraw{};
	draw.vertCount = static_cast<uint32_t>(count);
	draw.alpha = 0.38f * fade;
	draw.dissolve = Clamp01(shatter * 1.1f);
	draw.clipZ = origin.z - 0.02f;
	draw.soilBand = 0.0f;
	CopyColors(draw, d);
	SetMeshOrigin(draw, verts);
	edgeAlpha = 0.85f * fade;
	return true;
}

struct CrystalSpec
{
	V3       base;
	V3       axis;
	V3       s1;
	V3       s2;
	V3       out;
	float    len = 1.0f;
	float    rad = 0.1f;
	float    m = 0.5f;
	float    tt = 0.82f;
	float    bulge = 1.06f;
	float    twist = 0.0f;
	float    tipX = 0.0f;
	float    tipY = 0.0f;
	float    delay = 0.0f;
	float    vOff = 0.0f;
	float    vScale = 1.0f;
	uint32_t key = 0;
};

void MakeCrystalSpec(const ShellDesc& d, int i, int n, float R, float H, CrystalSpec& c)
{
	const int nUpper = n >= 15 ? 3 : 2;
	const int nOuter = n >= 13 ? 3 : 2;
	const int nRing = n - nUpper - nOuter;
	const uint32_t key = static_cast<uint32_t>(i);
	const float h1 = Rand(d.seed, key, 1, 31);
	const float h2 = Rand(d.seed, key, 2, 31);
	const float h3 = Rand(d.seed, key, 3, 31);
	const float h4 = Rand(d.seed, key, 4, 31);
	const float h5 = Rand(d.seed, key, 5, 31);
	const float h6 = Rand(d.seed, key, 6, 31);
	const float h7 = Rand(d.seed, key, 7, 31);
	const float h8 = Rand(d.seed, key, 8, 31);
	const float seedAng = Hash01(d.seed ^ 0x2545F491u) * kTwoPi;
	const V3 up = { 0.0f, 0.0f, 1.0f };

	float ang;
	float tilt;
	float lean = 0.0f;
	V3 base;
	if (i < nRing)
	{
		ang = seedAng + kTwoPi * (static_cast<float>(i) + 0.7f * (h1 - 0.5f)) / static_cast<float>(nRing);
		const float rb = R * (0.36f + 0.24f * h2);
		base = { std::cos(ang) * rb, std::sin(ang) * rb, 0.0f };
		tilt = 0.12f + 0.30f * h3;
		lean = (h4 - 0.5f) * 0.3f;
		c.len = H * (0.68f + 0.45f * h5);
		c.rad = R * (0.15f + 0.10f * h6);
		c.delay = 0.25f * h8;
	}
	else if (i < nRing + nOuter)
	{
		const int o = i - nRing;
		ang = seedAng + kTwoPi * (static_cast<float>(o) + 0.25f + 0.5f * h1) / static_cast<float>(nOuter);
		const float rb = R * (0.72f + 0.28f * h2);
		base = { std::cos(ang) * rb, std::sin(ang) * rb, 0.0f };
		tilt = 0.45f + 0.45f * h3;
		lean = (h4 - 0.5f) * 0.4f;
		c.len = H * (0.22f + 0.20f * h5);
		c.rad = R * (0.07f + 0.05f * h6);
		c.delay = 0.10f + 0.25f * h8;
	}
	else
	{
		const int u = i - nRing - nOuter;
		ang = seedAng + kTwoPi * (static_cast<float>(u) + h1 * 0.6f) / static_cast<float>(nUpper) + 0.9f;
		const float off = R * 0.12f;
		if (u == 0)
		{
			base = { std::cos(ang) * off * 0.5f, std::sin(ang) * off * 0.5f, H * (0.72f + 0.08f * h2) };
			tilt = 0.05f + 0.20f * h3;
			c.len = H * (0.30f + 0.15f * h5);
		}
		else
		{
			base = { std::cos(ang) * off, std::sin(ang) * off, H * (0.48f + 0.30f * h2) };
			tilt = 0.35f + 0.60f * h3;
			c.len = H * (0.32f + 0.20f * h5);
		}
		c.rad = R * (0.10f + 0.05f * h6);
		c.delay = 0.30f + 0.20f * h8;
	}

	c.out = { std::cos(ang), std::sin(ang), 0.0f };
	const V3 tang = { -c.out.y, c.out.x, 0.0f };
	c.axis = Normalize(up * std::cos(tilt) + c.out * std::sin(tilt) + tang * std::sin(lean), up);
	c.rad = std::min(c.rad, c.len * 0.3f);
	if (base.z <= 0.0f)
		base = base - c.axis * (c.rad * 0.6f);
	c.base = base;
	c.s1 = AnyPerp(c.axis);
	c.s2 = Cross(c.axis, c.s1);
	c.m = 0.42f + 0.18f * h7;
	c.tt = 0.78f + 0.08f * Rand(d.seed, key, 9, 31);
	c.bulge = 1.02f + 0.08f * Rand(d.seed, key, 10, 31);
	c.twist = Rand(d.seed, key, 11, 31) * (kTwoPi / static_cast<float>(kHexSides));
	c.tipX = (Rand(d.seed, key, 12, 31) - 0.5f) * 0.3f;
	c.tipY = (Rand(d.seed, key, 13, 31) - 0.5f) * 0.3f;
	c.vOff = Rand(d.seed, key, 14, 31);
	c.vScale = std::clamp(c.len / std::max(0.01f, 2.0f * c.rad), 0.5f, 4.0f);
	c.key = key;
}

void WriteQuad(MeshVertex* o, const V3& p0, const V3& p1, const V3& p2, const V3& p3, const V3& fallback, float v0, float v1)
{
	const V3 n = Normalize(Cross(p3 - p0, p2 - p1), fallback);
	SetV(o[0], p0, n, 0.0f, v0);
	SetV(o[1], p1, n, 1.0f, v0);
	SetV(o[2], p2, n, 0.0f, v1);
	SetV(o[3], p3, n, 1.0f, v1);
}

void WriteCap(MeshVertex* o, const V3& center, const V3* ring, const V3& n, float vOff)
{
	SetV(o[0], center, n, 0.5f, vOff + 0.5f);
	for (int k = 0; k < kHexSides; ++k)
	{
		const float phi = kTwoPi * static_cast<float>(k) / static_cast<float>(kHexSides);
		SetV(o[1 + k], ring[k], n, 0.5f + 0.45f * std::cos(phi), vOff + 0.5f + 0.22f * std::sin(phi));
	}
}

void TransformRange(MeshVertex* o, int begin, int end, const V3& pivot, const V3& k, float c, float s, const V3& offset)
{
	for (int i = begin; i < end; ++i)
	{
		const V3 p = pivot + Rotate(PosOf(o[i]) - pivot, k, c, s) + offset;
		const V3 n = Rotate(NrmOf(o[i]), k, c, s);
		o[i].px = p.x;
		o[i].py = p.y;
		o[i].pz = p.z;
		o[i].nx = n.x;
		o[i].ny = n.y;
		o[i].nz = n.z;
	}
}

bool GenerateCrystals(const ShellDesc& d, std::vector<MeshVertex>& verts, MeshDraw& draw)
{
	const V3 origin = { d.pos[0], d.pos[1], d.pos[2] };
	const V3 up = { 0.0f, 0.0f, 1.0f };
	const float R = std::clamp(d.radius, 0.2f, 200.0f);
	const float H = std::clamp(d.height, 0.5f, 200.0f);
	const float growth = Clamp01(d.growth);
	const float shatter = Clamp01(d.shatter);
	const float spin = std::isfinite(d.spin) ? d.spin : 0.0f;
	const float cs = std::cos(spin);
	const float sn = std::sin(spin);
	const int rolled = kMinCrystals + static_cast<int>(Hash(d.seed ^ 0x5BD1E995u) % static_cast<uint32_t>(kCrystals - kMinCrystals + 1));
	const int n = eqgfx::perf::Get().meshDetail == eqgfx::perf::MeshDetail_Reduced ? std::min(rolled, 8) : rolled;

	verts.resize(kCrystalTotalVerts);
	for (int i = 0; i < kCrystals; ++i)
	{
		MeshVertex* out = verts.data() + static_cast<size_t>(i) * kCrystalVerts;
		if (i >= n)
		{
			Collapse(out, kCrystalVerts, origin);
			continue;
		}
		CrystalSpec c;
		MakeCrystalSpec(d, i, n, R, H, c);
		const float g = Clamp01((growth - c.delay) / std::max(0.05f, (1.0f - c.delay) * 0.8f));
		if (g <= 0.001f)
		{
			Collapse(out, kCrystalVerts, RotZ(c.base, cs, sn) + origin);
			continue;
		}
		const float ls = EaseOutBack(g);
		const float rs = 0.3f + 0.7f * Smooth(g);
		const float L = c.len * ls;
		const float tq[3] = { 0.0f, c.m, c.tt };
		const float sq[3] = { 1.0f, c.bulge, 0.88f };
		V3 ring[3][kHexSides];
		V3 radial[kHexSides];
		for (int k = 0; k < kHexSides; ++k)
		{
			const float phi = c.twist + kTwoPi * static_cast<float>(k) / static_cast<float>(kHexSides);
			radial[k] = c.s1 * std::cos(phi) + c.s2 * std::sin(phi);
		}
		for (int q = 0; q < 3; ++q)
		{
			for (int k = 0; k < kHexSides; ++k)
			{
				const float jit = 0.86f + 0.28f * Rand(d.seed, c.key, static_cast<uint32_t>(q * kHexSides + k), 41);
				ring[q][k] = c.base + c.axis * (L * tq[q]) + radial[k] * (c.rad * rs * sq[q] * jit);
			}
		}
		const V3 tip = c.base + c.axis * L + (c.s1 * c.tipX + c.s2 * c.tipY) * (c.rad * rs);

		for (int k = 0; k < kHexSides; ++k)
		{
			const int k1 = (k + 1) % kHexSides;
			const V3 fb = Normalize(radial[k] + radial[k1], radial[k]);
			const float vk = c.vOff + 0.37f * static_cast<float>(k);
			WriteQuad(out + kLowerSideBase + k * 4, ring[0][k], ring[0][k1], ring[1][k], ring[1][k1], fb,
				vk, vk + c.m * c.vScale);
			WriteQuad(out + kUpperSideBase + k * 4, ring[1][k], ring[1][k1], ring[2][k], ring[2][k1], fb,
				vk + c.m * c.vScale, vk + c.tt * c.vScale);
			MeshVertex* t = out + kTipBase + k * 3;
			const V3 tn = Normalize(Cross(ring[2][k1] - ring[2][k], tip - ring[2][k]), fb);
			const float vt = vk + c.tt * c.vScale;
			SetV(t[0], ring[2][k], tn, 0.0f, vt);
			SetV(t[1], ring[2][k1], tn, 1.0f, vt);
			SetV(t[2], tip, tn, 0.5f, vk + c.vScale);
		}
		const V3 midCenter = c.base + c.axis * (L * c.m);
		WriteCap(out + kBaseCapBase, c.base, ring[0], c.axis * -1.0f, c.vOff);

		float sp = 0.0f;
		if (shatter > 0.0f)
		{
			const float sd = 0.18f * Rand(d.seed, c.key, 1, 53);
			sp = Clamp01((shatter - sd) / (1.0f - sd));
		}
		if (sp > 0.0f)
		{
			WriteCap(out + kMidCapLowBase, midCenter, ring[1], c.axis, c.vOff + 0.5f);
			WriteCap(out + kMidCapHighBase, midCenter, ring[1], c.axis * -1.0f, c.vOff + 0.25f);
			const float e = 1.0f - (1.0f - sp) * (1.0f - sp);
			for (int p = 0; p < 2; ++p)
			{
				const uint32_t pk = static_cast<uint32_t>(p * 8);
				const V3 pivot = c.base + c.axis * (L * (p == 0 ? c.m * 0.5f : (c.m + 1.0f) * 0.5f));
				const V3 o = Normalize(V3{ pivot.x, pivot.y, 0.0f }, c.out);
				const V3 dir = Normalize(o + up * (0.45f + 0.5f * Rand(d.seed, c.key, pk + 2, 53)), o);
				const float dist = R * (0.9f + 1.3f * Rand(d.seed, c.key, pk + 3, 53)) * (p == 0 ? 0.65f : 1.0f);
				const V3 offset = dir * (dist * e) - up * (H * 0.4f * sp * sp);
				const V3 k = Normalize(V3{ Rand(d.seed, c.key, pk + 4, 53) - 0.5f, Rand(d.seed, c.key, pk + 5, 53) - 0.5f,
					Rand(d.seed, c.key, pk + 6, 53) - 0.5f }, c.s1);
				const float sign = Rand(d.seed, c.key, pk + 7, 53) < 0.5f ? -1.0f : 1.0f;
				const float ang = sp * (2.0f + 3.5f * Rand(d.seed, c.key, pk + 8, 53)) * sign;
				const float ca = std::cos(ang);
				const float sa = std::sin(ang);
				if (p == 0)
				{
					TransformRange(out, kLowerSideBase, kUpperSideBase, pivot, k, ca, sa, offset);
					TransformRange(out, kBaseCapBase, kMidCapHighBase, pivot, k, ca, sa, offset);
				}
				else
				{
					TransformRange(out, kUpperSideBase, kBaseCapBase, pivot, k, ca, sa, offset);
					TransformRange(out, kMidCapHighBase, kCrystalVerts, pivot, k, ca, sa, offset);
				}
			}
		}
		else
		{
			Collapse(out + kMidCapLowBase, (kHexSides + 1) * 2, midCenter);
		}

		for (int v = 0; v < kCrystalVerts; ++v)
		{
			const V3 p = RotZ(PosOf(out[v]), cs, sn) + origin;
			const V3 nn = RotZ(NrmOf(out[v]), cs, sn);
			out[v].px = p.x;
			out[v].py = p.y;
			out[v].pz = p.z;
			out[v].nx = nn.x;
			out[v].ny = nn.y;
			out[v].nz = nn.z;
		}
	}

	const float flash = SmoothRange(0.0f, 0.08f, shatter) * (1.0f - SmoothRange(0.10f, 0.45f, shatter));
	draw = MeshDraw{};
	draw.vertCount = kCrystalTotalVerts;
	draw.alpha = 0.8f * SmoothRange(0.0f, 0.12f, growth);
	draw.dissolve = SmoothRange(0.30f, 0.97f, shatter);
	draw.clipZ = origin.z - 0.02f;
	draw.soilBand = 0.0f;
	CopyColors(draw, d);
	draw.glow[3] = d.glow[3] * (1.0f + 1.6f * flash);
	SetMeshOrigin(draw, verts);
	return true;
}

} // namespace

void Shells::Build(const std::vector<ShellDesc>& descs)
{
	size_t n = 0;
	for (const ShellDesc& d : descs)
	{
		if (n >= kMaxShellDraws)
			break;
		if (d.kind != Shell_Dome && d.kind != Shell_Crystals)
			continue;
		if (!(d.growth > 0.0f) || !(d.shatter < 1.0f) || !(d.radius > 0.0f))
			continue;
		if (!std::isfinite(d.pos[0]) || !std::isfinite(d.pos[1]) || !std::isfinite(d.pos[2]))
			continue;
		if (m_build.size() <= n)
			m_build.resize(n + 1);
		Draw& dr = m_build[n];
		dr.kind = d.kind;
		dr.seed = d.seed;
		dr.edgeAlpha = 0.0f;
		const bool ok = d.kind == Shell_Dome ? GenerateDome(d, dr.verts, dr.draw, dr.edgeAlpha)
			: GenerateCrystals(d, dr.verts, dr.draw);
		if (!ok)
			continue;
		++n;
	}
	m_buildCount = n;

	std::scoped_lock lock(m_mutex);
	std::swap(m_build, m_ready);
	std::swap(m_buildCount, m_readyCount);
	m_fresh = true;
}

void Shells::Clear()
{
	std::scoped_lock lock(m_mutex);
	m_readyCount = 0;
	m_fresh = true;
}

bool Shells::EnsureAssets(MeshFX& mesh)
{
	if (m_owner == &mesh && mesh.HasAsset(m_domeAsset) && mesh.HasAsset(m_latticeAsset) && mesh.HasAsset(m_crystalAsset))
		return true;
	if (!m_modelsReady)
	{
		BuildDomeModel(m_domeModel);
		BuildCrystalModel(m_crystalModel);
		m_domeTextures.clear();
		m_domeTextures.push_back(MakeDomeCells());
		m_latticeTextures.clear();
		m_latticeTextures.push_back(MakeDomeLattice());
		m_crystalTextures.clear();
		m_crystalTextures.push_back(MakeCrystal());
		m_modelsReady = true;
	}
	m_domeAsset = mesh.AddAsset(m_domeModel, m_domeTextures);
	m_latticeAsset = mesh.AddAsset(m_domeModel, m_latticeTextures);
	m_crystalAsset = mesh.AddAsset(m_crystalModel, m_crystalTextures);
	m_owner = &mesh;
	return m_domeAsset >= 0 && m_latticeAsset >= 0 && m_crystalAsset >= 0;
}

void Shells::Render(MeshFX& mesh, const float viewProj[16], const float camPos[3], float timeSec)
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
	if (!EnsureAssets(mesh))
		return;

	const uint32_t domeCount = static_cast<uint32_t>(m_domeModel.vertices.size());
	MeshDraw draws[kMaxShellDraws * 2];
	size_t n = 0;
	for (size_t i = 0; i < m_renderCount && i < m_render.size() && n + 2 <= kMaxShellDraws * 2; ++i)
	{
		const Draw& d = m_render[i];
		const float phase = Hash01(d.seed ^ 0x68E31DA4u) * kTwoPi;
		if (d.kind == Shell_Dome)
		{
			if (domeCount == 0 || d.verts.size() != domeCount)
				continue;
			const float shimmer = 0.88f + 0.12f * std::sin(timeSec * 1.9f + phase);
			draws[n] = d.draw;
			draws[n].asset = m_domeAsset;
			draws[n].verts = d.verts.data();
			draws[n].vertCount = domeCount;
			draws[n].glow[3] = d.draw.glow[3] * shimmer;
			++n;
			if (d.edgeAlpha > 0.001f)
			{
				draws[n] = d.draw;
				draws[n].asset = m_latticeAsset;
				draws[n].verts = d.verts.data();
				draws[n].vertCount = domeCount;
				draws[n].alpha = d.edgeAlpha * (0.9f + 0.1f * std::sin(timeSec * 2.7f + phase * 1.3f));
				draws[n].glow[3] = d.draw.glow[3] * shimmer;
				++n;
			}
		}
		else
		{
			if (d.verts.size() != kCrystalTotalVerts)
				continue;
			draws[n] = d.draw;
			draws[n].asset = m_crystalAsset;
			draws[n].verts = d.verts.data();
			draws[n].vertCount = kCrystalTotalVerts;
			++n;
		}
	}
	if (n > 0)
		mesh.Render(draws, n, viewProj, camPos, static_cast<double>(timeSec));
}

} // namespace eqgfx::gpu
