#include "RealForms.h"

#include "Summons.h"
#include "../Particles.h"
#include "../Shells.h"
#include "../Shimmer.h"
#include "../Vines.h"
#include "../Wings.h"
#include "../VolumeFX.h"
#include "../../MQEQGFX.h"
#include "../../PerfOptions.h"
#include "../FxMath.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace eqgfx::gpu {

static constexpr float kTau = 6.2831853f;

struct Emitter
{
	float embers = 0.0f;
	float smoke = 0.0f;
	float accent = 0.0f;
	float last = -1.0f;
	bool  burst = false;
};

static constexpr size_t kMaxSpawnPerPulse = 1500;

static std::vector<VolumeDesc>               s_fireBuild;
static std::vector<VineDesc>                 s_vineBuild;
static std::mutex                            s_fireMutex;
static std::vector<VolumeDesc>               s_fireFrame;
static std::unordered_map<uint64_t, Emitter> s_emitters;
static std::vector<Particle>                 s_spawn;
static VolumeFX                              s_volumes;
static Vines                                 s_vines;
static Shells                                s_shells;
static Shimmer                               s_shimmer;
static Wings                                 s_wings;
static std::vector<ShellDesc>                s_shellBuild;

struct DomeState
{
	ShellDesc desc;
	float     first = 0.0f;
	float     last = 0.0f;
};

static std::unordered_map<int, DomeState> s_domes;
static std::vector<WingDesc>                 s_wingBuild;
static std::atomic<bool>                     s_fireBroken{ false };
static std::atomic<bool>                     s_vinesBroken{ false };

static XorShiftRng s_rng{ 0x2545F491u };

float EffectDensity()
{
	switch (FxQuality())
	{
	case FxQuality_Low:    return 0.0f;
	case FxQuality_Medium: return 0.5f;
	case FxQuality_Ultra:  return 1.6f;
	default:               return 1.0f;
	}
}

static float LifeOf(const FxInstance& ix, float now)
{
	if (ix.life <= 0.0f || (ix.flags & FxFlag_NoEnvelope))
		return -1.0f;
	return (now - ix.birth) / ix.life;
}

static float Envelope(float u)
{
	if (u < 0.0f)
		return 1.0f;
	return glm::smoothstep(0.0f, 0.08f, u) * (1.0f - glm::smoothstep(0.68f, 1.0f, u));
}

static uint64_t KeyOf(const FxInstance& ix, int spawnId)
{
	uint32_t birth = 0;
	std::memcpy(&birth, &ix.birth, sizeof(birth));
	return (static_cast<uint64_t>(static_cast<uint32_t>(spawnId)) << 32)
		^ (static_cast<uint64_t>(ix.form) << 24) ^ birth ^ static_cast<uint64_t>(ix.phase * 65535.0f);
}

static bool LooksLikeFire(const float c[4])
{
	return c[0] > 0.55f && c[0] >= c[1] && c[0] > c[2] * 1.4f;
}

static void FireParticles(const FxInstance& ix, const VolumeDesc& d, int spawnId, float now, float density)
{
	Emitter& em = s_emitters[KeyOf(ix, spawnId)];
	const float dt = em.last < 0.0f ? 0.0f : std::clamp(now - em.last, 0.0f, 0.1f);
	em.last = now;
	const float k = d.intensity * density;

	em.embers += (6.0f + 6.0f * d.radius) * k * dt;
	while (em.embers >= 1.0f)
	{
		em.embers -= 1.0f;
		Particle p;
		const float a = s_rng.Range(0.0f, kTau);
		const float r = std::sqrt(s_rng.Next()) * d.radius * 0.6f;
		p.pos[0] = d.pos[0] + std::cos(a) * r;
		p.pos[1] = d.pos[1] + std::sin(a) * r;
		p.pos[2] = d.pos[2] + s_rng.Range(0.1f, d.height * 0.35f);
		p.vel[0] = s_rng.Range(-0.6f, 0.6f);
		p.vel[1] = s_rng.Range(-0.6f, 0.6f);
		p.vel[2] = s_rng.Range(2.0f, 5.0f);
		p.gravity = -1.2f;
		p.drag = 0.6f;
		p.size = s_rng.Range(0.04f, 0.09f);
		p.sizeEnd = p.size * 0.4f;
		p.life = s_rng.Range(0.8f, 1.7f);
		p.birth = now;
		std::copy(d.rgbaHot, d.rgbaHot + 3, p.rgba);
		p.rgba[3] = 1.0f;
		std::copy(d.rgbaCool, d.rgbaCool + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		p.kind = Particle_Ember;
		p.flags = ParticleFlag_Additive | ParticleFlag_Streak;
		s_spawn.push_back(p);
	}

	if (d.kind != Volume_Fire)
		return;
	em.smoke += 2.5f * k * dt;
	while (em.smoke >= 1.0f)
	{
		em.smoke -= 1.0f;
		Particle p;
		p.pos[0] = d.pos[0] + s_rng.Range(-0.3f, 0.3f) * d.radius;
		p.pos[1] = d.pos[1] + s_rng.Range(-0.3f, 0.3f) * d.radius;
		p.pos[2] = d.pos[2] + d.height * s_rng.Range(0.75f, 0.95f);
		p.vel[0] = s_rng.Range(-0.3f, 0.3f);
		p.vel[1] = s_rng.Range(-0.3f, 0.3f);
		p.vel[2] = s_rng.Range(0.8f, 1.6f);
		p.gravity = -0.2f;
		p.drag = 0.5f;
		p.size = d.radius * s_rng.Range(0.6f, 0.9f);
		p.sizeEnd = d.radius * s_rng.Range(2.0f, 2.8f);
		p.rot = s_rng.Range(0.0f, kTau);
		p.rotVel = s_rng.Range(-0.4f, 0.4f);
		p.life = s_rng.Range(2.5f, 4.0f);
		p.birth = now;
		p.rgba[0] = 0.12f; p.rgba[1] = 0.11f; p.rgba[2] = 0.1f; p.rgba[3] = 0.32f * d.intensity;
		std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		p.kind = Particle_Smoke;
		s_spawn.push_back(p);
	}
}

static void Tint(Particle& p, const FxInstance& ix, float alpha, float a0, float a1)
{
	std::copy(ix.rgba, ix.rgba + 3, p.rgba);
	p.rgba[3] = a0 * alpha;
	std::copy(ix.rgba2, ix.rgba2 + 3, p.rgbaEnd);
	p.rgbaEnd[3] = a1 * alpha;
}

static void Push(const Particle& p)
{
	if (s_spawn.size() < kMaxSpawnPerPulse)
		s_spawn.push_back(p);
}

static void Lerp3(const float a[3], const float b[3], float t, float out[3])
{
	for (int c = 0; c < 3; ++c)
		out[c] = a[c] + (b[c] - a[c]) * t;
}

static void Spark(const FxInstance& ix, const float at[3], float now, float alpha, float speed, float life)
{
	Particle p;
	std::copy(at, at + 3, p.pos);
	const float a = s_rng.Range(0.0f, kTau), e = s_rng.Range(-0.4f, 1.2f);
	p.vel[0] = std::cos(a) * std::cos(e) * speed;
	p.vel[1] = std::sin(a) * std::cos(e) * speed;
	p.vel[2] = std::sin(e) * speed;
	p.gravity = 12.0f;
	p.drag = 1.2f;
	p.size = s_rng.Range(0.035f, 0.07f);
	p.sizeEnd = p.size * 0.5f;
	p.life = life * s_rng.Range(0.7f, 1.3f);
	p.birth = now;
	Tint(p, ix, alpha, 1.0f, 0.0f);
	p.rgba[0] = std::min(1.0f, p.rgba[0] + 0.35f);
	p.rgba[1] = std::min(1.0f, p.rgba[1] + 0.35f);
	p.rgba[2] = std::min(1.0f, p.rgba[2] + 0.35f);
	p.kind = Particle_Spark;
	p.flags = ParticleFlag_Additive | ParticleFlag_Streak;
	Push(p);
}

static void Glint(const FxInstance& ix, const float at[3], float now, float alpha, float size, float life, float rise)
{
	Particle p;
	std::copy(at, at + 3, p.pos);
	p.vel[0] = s_rng.Range(-0.3f, 0.3f);
	p.vel[1] = s_rng.Range(-0.3f, 0.3f);
	p.vel[2] = rise * s_rng.Range(0.6f, 1.4f);
	p.drag = 0.8f;
	p.size = size * s_rng.Range(0.7f, 1.3f);
	p.sizeEnd = p.size * 0.2f;
	p.rot = s_rng.Range(0.0f, kTau);
	p.rotVel = s_rng.Range(-2.0f, 2.0f);
	p.life = life * s_rng.Range(0.7f, 1.3f);
	p.birth = now;
	Tint(p, ix, alpha, 1.0f, 0.0f);
	p.kind = Particle_Ember;
	p.flags = ParticleFlag_Additive;
	Push(p);
}

static void Puff(const FxInstance& ix, const float at[3], float now, float alpha, float size, uint32_t kind)
{
	Particle p;
	std::copy(at, at + 3, p.pos);
	p.vel[0] = s_rng.Range(-0.5f, 0.5f);
	p.vel[1] = s_rng.Range(-0.5f, 0.5f);
	p.vel[2] = s_rng.Range(0.3f, 1.0f);
	p.gravity = -0.1f;
	p.drag = 0.7f;
	p.size = size;
	p.sizeEnd = size * s_rng.Range(2.2f, 3.0f);
	p.rot = s_rng.Range(0.0f, kTau);
	p.rotVel = s_rng.Range(-0.5f, 0.5f);
	p.life = s_rng.Range(1.6f, 2.6f);
	p.birth = now;
	Tint(p, ix, alpha, 0.35f, 0.0f);
	p.kind = kind;
	Push(p);
}

static void OnCircle(const FxInstance& ix, float radius, float z, float out[3])
{
	const float a = s_rng.Range(0.0f, kTau);
	out[0] = ix.pos[0] + std::cos(a) * radius;
	out[1] = ix.pos[1] + std::sin(a) * radius;
	out[2] = z;
}

static void Accent(const FxInstance& ix, int spawnId, float now, float alpha, float density)
{
	Emitter& em = s_emitters[KeyOf(ix, spawnId)];
	const float dt = em.last < 0.0f ? 0.0f : std::clamp(now - em.last, 0.0f, 0.1f);
	em.last = now;
	const bool first = !em.burst;
	em.burst = true;
	const float r = std::max(ix.radius, 0.3f);
	const float k = alpha * density;
	float rate = 0.0f;
	float at[3];

	switch (ix.form)
	{
	case FxForm_Lightning:
	case FxForm_Bolt:
		rate = 30.0f;
		break;
	case FxForm_Burst:
		if (first)
		{
			for (int i = 0; i < static_cast<int>(40 * density); ++i)
			{
				OnCircle(ix, r * s_rng.Range(0.0f, 0.4f), ix.pos[2] + s_rng.Range(0.2f, 1.5f), at);
				Spark(ix, at, now, alpha, s_rng.Range(6.0f, 12.0f), 0.7f);
			}
			for (int i = 0; i < static_cast<int>(14 * density); ++i)
			{
				OnCircle(ix, r * s_rng.Range(0.6f, 1.0f), ix.pos[2] + 0.2f, at);
				Puff(ix, at, now, alpha, r * 0.35f, Particle_Dust);
			}
			const int ring = static_cast<int>(28 * density);
			for (int i = 0; i < ring; ++i)
			{
				const float a = kTau * (static_cast<float>(i) + s_rng.Next() * 0.5f) / static_cast<float>(std::max(ring, 1));
				Particle p;
				p.pos[0] = ix.pos[0] + std::cos(a) * r * 0.2f;
				p.pos[1] = ix.pos[1] + std::sin(a) * r * 0.2f;
				p.pos[2] = ix.pos[2] + 0.15f;
				p.vel[0] = std::cos(a) * r * s_rng.Range(4.0f, 5.5f);
				p.vel[1] = std::sin(a) * r * s_rng.Range(4.0f, 5.5f);
				p.vel[2] = s_rng.Range(0.2f, 0.8f);
				p.drag = 3.2f;
				p.size = r * 0.25f;
				p.sizeEnd = r * 0.7f;
				p.rot = s_rng.Range(0.0f, kTau);
				p.life = s_rng.Range(0.7f, 1.1f);
				p.birth = now;
				p.groundZ = ix.pos[2];
				Tint(p, ix, alpha, 0.45f, 0.0f);
				p.kind = Particle_Dust;
				Push(p);
			}
			for (int i = 0; i < static_cast<int>(18 * density); ++i)
			{
				OnCircle(ix, r * s_rng.Range(0.1f, 0.5f), ix.pos[2] + 0.1f, at);
				Particle p;
				std::copy(at, at + 3, p.pos);
				const float a = s_rng.Range(0.0f, kTau);
				p.vel[0] = std::cos(a) * s_rng.Range(2.0f, 6.0f);
				p.vel[1] = std::sin(a) * s_rng.Range(2.0f, 6.0f);
				p.vel[2] = s_rng.Range(4.0f, 9.0f);
				p.gravity = 26.0f;
				p.bounce = 0.3f;
				p.groundZ = ix.pos[2];
				p.size = s_rng.Range(0.07f, 0.18f);
				p.sizeEnd = p.size;
				p.rotVel = s_rng.Range(-8.0f, 8.0f);
				p.life = s_rng.Range(1.2f, 2.0f);
				p.birth = now;
				p.rgba[0] = 0.4f; p.rgba[1] = 0.33f; p.rgba[2] = 0.25f; p.rgba[3] = 1.0f;
				std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
				p.rgbaEnd[3] = 0.0f;
				p.kind = i % 2 ? Particle_Pebble : Particle_Dirt;
				p.flags = ParticleFlag_Bounce;
				Push(p);
			}
		}
		return;
	case FxForm_Rain:
		rate = 25.0f * r;
		break;
	case FxForm_Sparkle:
	case FxForm_Crystal:
	case FxForm_Dome:
		rate = 14.0f;
		break;
	case FxForm_Drain:
		rate = 22.0f;
		break;
	case FxForm_Bubbles:
		rate = 10.0f;
		break;
	case FxForm_Wind:
	case FxForm_Vortex:
		rate = 8.0f;
		break;
	case FxForm_Cracks:
		rate = 6.0f;
		break;
	case FxForm_Glyph:
		rate = 3.0f;
		break;
	default:
		rate = 4.0f * std::min(r, 6.0f);
		break;
	}

	em.accent += rate * k * dt;
	while (em.accent >= 1.0f)
	{
		em.accent -= 1.0f;
		switch (ix.form)
		{
		case FxForm_Lightning:
		case FxForm_Bolt:
			Lerp3(ix.pos, ix.pos2, s_rng.Next(), at);
			Spark(ix, at, now, alpha, s_rng.Range(3.0f, 7.0f), 0.45f);
			break;
		case FxForm_Rain:
		{
			const float h = ix.height > 0.5f ? ix.height : 8.0f;
			OnCircle(ix, r * std::sqrt(s_rng.Next()), ix.pos[2] + h, at);
			Particle p;
			std::copy(at, at + 3, p.pos);
			p.vel[2] = -s_rng.Range(16.0f, 22.0f);
			p.size = s_rng.Range(0.03f, 0.05f);
			p.sizeEnd = p.size;
			p.life = h / 18.0f + 0.25f;
			p.birth = now;
			p.groundZ = ix.pos[2];
			p.bounce = 0.12f;
			Tint(p, ix, alpha, 0.7f, 0.0f);
			p.kind = Particle_Spark;
			p.flags = ParticleFlag_Streak | ParticleFlag_Bounce;
			Push(p);
			Particle ripple;
			ripple.pos[0] = at[0]; ripple.pos[1] = at[1]; ripple.pos[2] = ix.pos[2] + 0.03f;
			ripple.size = 0.05f;
			ripple.sizeEnd = s_rng.Range(0.35f, 0.6f);
			ripple.life = 0.45f;
			ripple.birth = now + (at[2] - ix.pos[2]) / -p.vel[2];
			Tint(ripple, ix, alpha, 0.5f, 0.0f);
			ripple.kind = Particle_Dust;
			ripple.flags = ParticleFlag_Flat;
			Push(ripple);
			break;
		}
		case FxForm_Sparkle:
		case FxForm_Crystal:
		case FxForm_Dome:
		{
			const float a = s_rng.Range(0.0f, kTau), e = s_rng.Range(0.0f, 1.4f);
			const float h = ix.height > 0.5f ? ix.height : r;
			at[0] = ix.pos[0] + std::cos(a) * std::cos(e) * r;
			at[1] = ix.pos[1] + std::sin(a) * std::cos(e) * r;
			at[2] = ix.pos[2] + std::sin(e) * h;
			Glint(ix, at, now, alpha, 0.12f, 0.8f, 0.2f);
			break;
		}
		case FxForm_Drain:
		{
			Particle p;
			Lerp3(ix.pos, ix.pos2, s_rng.Range(0.0f, 0.3f), p.pos);
			p.life = s_rng.Range(0.6f, 1.0f);
			for (int c = 0; c < 3; ++c)
				p.vel[c] = (ix.pos2[c] - p.pos[c]) / p.life + s_rng.Range(-0.8f, 0.8f);
			p.size = s_rng.Range(0.25f, 0.45f);
			p.sizeEnd = p.size * 0.4f;
			p.rot = s_rng.Range(0.0f, kTau);
			p.rotVel = s_rng.Range(-3.0f, 3.0f);
			p.birth = now;
			Tint(p, ix, alpha, 0.7f, 0.0f);
			p.kind = Particle_Wisp;
			p.flags = ParticleFlag_Additive;
			Push(p);
			break;
		}
		case FxForm_Bubbles:
			OnCircle(ix, r * std::sqrt(s_rng.Next()), ix.pos[2] + s_rng.Range(0.0f, 1.0f), at);
			Glint(ix, at, now, alpha * 0.6f, 0.18f, 1.6f, 1.2f);
			break;
		case FxForm_Wind:
		case FxForm_Vortex:
		{
			const float a = s_rng.Range(0.0f, kTau);
			Particle p;
			p.pos[0] = ix.pos[0] + std::cos(a) * r;
			p.pos[1] = ix.pos[1] + std::sin(a) * r;
			p.pos[2] = ix.pos[2] + s_rng.Range(0.2f, std::max(ix.height, 2.0f));
			p.vel[0] = -std::sin(a) * 4.0f;
			p.vel[1] = std::cos(a) * 4.0f;
			p.vel[2] = s_rng.Range(0.5f, 1.5f);
			p.drag = 0.4f;
			p.size = s_rng.Range(0.4f, 0.8f);
			p.sizeEnd = p.size * 2.0f;
			p.rot = s_rng.Range(0.0f, kTau);
			p.rotVel = s_rng.Range(-2.0f, 2.0f);
			p.life = s_rng.Range(1.0f, 1.8f);
			p.birth = now;
			Tint(p, ix, alpha, 0.3f, 0.0f);
			p.kind = Particle_Dust;
			Push(p);
			break;
		}
		case FxForm_Cracks:
			OnCircle(ix, r * s_rng.Range(0.3f, 1.0f), ix.pos[2] + 0.1f, at);
			Puff(ix, at, now, alpha, 0.5f, Particle_Dust);
			break;
		case FxForm_Glyph:
			OnCircle(ix, r * 0.5f, ix.pos[2] + std::max(ix.height, 0.5f), at);
			Glint(ix, at, now, alpha, 0.1f, 1.0f, 0.6f);
			break;
		default:
			OnCircle(ix, r, ix.pos[2] + ix.height * s_rng.Next(), at);
			Glint(ix, at, now, alpha, 0.09f, 0.7f, 0.5f);
			break;
		}
	}
}

struct BoltRng
{
	uint32_t s;
	float Next()
	{
		s = Hash(s + 0x9E3779B9u);
		return static_cast<float>(s & 0xFFFFFF) / static_cast<float>(0x1000000);
	}
	float Signed() { return Next() * 2.0f - 1.0f; }
};

static void BoltPath(const float a[3], const float b[3], int levels, float rough, BoltRng& rng, std::vector<std::array<float, 3>>& pts)
{
	pts.clear();
	pts.push_back({ a[0], a[1], a[2] });
	pts.push_back({ b[0], b[1], b[2] });
	float len = 0.0f;
	for (int c = 0; c < 3; ++c)
		len += (b[c] - a[c]) * (b[c] - a[c]);
	float amp = std::sqrt(len) * rough;
	for (int l = 0; l < levels; ++l)
	{
		std::vector<std::array<float, 3>> next;
		next.reserve(pts.size() * 2);
		for (size_t i = 0; i + 1 < pts.size(); ++i)
		{
			next.push_back(pts[i]);
			std::array<float, 3> m;
			for (int c = 0; c < 3; ++c)
				m[c] = (pts[i][c] + pts[i + 1][c]) * 0.5f + rng.Signed() * amp;
			next.push_back(m);
		}
		next.push_back(pts.back());
		pts.swap(next);
		amp *= 0.52f;
	}
}

static void BoltStrip(const std::vector<std::array<float, 3>>& pts, const FxInstance& ix, float alpha, float core, float glow,
	std::vector<FxInstance>& out)
{
	if (pts.size() < 2 || out.size() + (pts.size() - 1) * 2 > kMaxInstances)
		return;
	for (int layer = 0; layer < 2; ++layer)
		for (size_t i = 0; i + 1 < pts.size(); ++i)
		{
			FxInstance s = {};
			s.form = FxForm_Segment;
			s.segments = 1;
			s.speed = 1.0f;
			s.flags = FxFlag_Additive;
			std::copy(pts[i].begin(), pts[i].end(), s.pos);
			std::copy(pts[i + 1].begin(), pts[i + 1].end(), s.pos2);
			if (layer == 0)
			{
				s.width = glow;
				std::copy(ix.rgba2, ix.rgba2 + 3, s.rgba);
				s.rgba[3] = 0.35f * alpha;
			}
			else
			{
				s.width = core;
				for (int c = 0; c < 3; ++c)
					s.rgba[c] = 0.55f + 0.45f * ix.rgba[c];
				s.rgba[3] = alpha;
			}
			out.push_back(s);
		}
}

static bool Lightning(const FxInstance& ix, int spawnId, float now, float alpha, std::vector<FxInstance>& out)
{
	float a[3], b[3];
	const bool hasEnd = ix.pos2[0] != 0.0f || ix.pos2[1] != 0.0f || ix.pos2[2] != 0.0f;
	if (ix.form == FxForm_Lightning && (ix.p3 > 0.5f || !hasEnd))
	{
		const float* g = hasEnd ? ix.pos2 : ix.pos;
		std::copy(g, g + 3, b);
		std::copy(g, g + 3, a);
		a[2] += std::max(ix.height, 14.0f);
		a[0] += std::sin(ix.phase * 40.0f) * 2.0f;
		a[1] += std::cos(ix.phase * 40.0f) * 2.0f;
	}
	else
	{
		std::copy(ix.pos, ix.pos + 3, a);
		std::copy(ix.pos2, ix.pos2 + 3, b);
	}

	const uint32_t key = static_cast<uint32_t>(KeyOf(ix, spawnId) & 0xFFFFFFFFu);
	const uint32_t tick = static_cast<uint32_t>(now * 14.0f);
	BoltRng rng{ Hash(key ^ (tick * 0x27d4eb2du)) };
	const float flick = rng.Next() < 0.18f ? 0.25f : 0.75f + 0.25f * rng.Next();
	const float a1 = alpha * flick;
	const int levels = FxQuality() >= FxQuality_High ? 5 : 4;

	std::vector<std::array<float, 3>> pts;
	BoltPath(a, b, levels, 0.11f, rng, pts);
	BoltStrip(pts, ix, a1, 0.045f, 0.32f, out);

	const int branches = 2 + static_cast<int>(rng.Next() * 3.0f);
	std::vector<std::array<float, 3>> twig;
	for (int k = 0; k < branches && pts.size() > 4; ++k)
	{
		const size_t at = 1 + static_cast<size_t>(rng.Next() * static_cast<float>(pts.size() - 3));
		float s[3] = { pts[at][0], pts[at][1], pts[at][2] }, e[3];
		float dir[3];
		float len = 0.0f;
		for (int c = 0; c < 3; ++c)
		{
			dir[c] = b[c] - s[c];
			len += dir[c] * dir[c];
		}
		len = std::sqrt(std::max(len, 1e-4f));
		const float reach = len * (0.25f + 0.25f * rng.Next());
		for (int c = 0; c < 3; ++c)
			e[c] = s[c] + dir[c] / len * reach + rng.Signed() * reach * 0.6f;
		BoltPath(s, e, levels - 1, 0.16f, rng, twig);
		BoltStrip(twig, ix, a1 * 0.6f, 0.025f, 0.18f, out);
	}
	return true;
}

static float Ramp(float u, float span)
{
	return u < 0.0f ? 1.0f : std::clamp(u / span, 0.0f, 1.0f);
}

static float Fade(float u, float from)
{
	return u < 0.0f ? 0.0f : std::clamp((u - from) / (1.0f - from), 0.0f, 1.0f);
}

static bool Shell(const FxInstance& ix, int spawnId, float now, float u, float alpha)
{
	if (s_shellBuild.size() >= kMaxShellDraws)
		return false;
	ShellDesc d;
	std::copy(ix.pos, ix.pos + 3, d.pos);
	std::copy(ix.rgba, ix.rgba + 3, d.tint);
	d.tint[3] = 1.0f;
	std::copy(ix.rgba2, ix.rgba2 + 3, d.glow);
	d.glow[3] = 0.6f * std::min(alpha, 1.0f);
	d.seed = static_cast<uint32_t>(spawnId) * 2246822519u + static_cast<uint32_t>(ix.phase * 1000.0f);
	if (ix.form == FxForm_Dome)
	{
		d.kind = Shell_Dome;
		PlayerClient* sp = spawnId > 0 ? GetSpawnByID(spawnId) : nullptr;
		const float body = sp && sp->AvatarHeight > 0.5f ? sp->AvatarHeight : 6.0f;
		d.radius = std::max({ ix.radius, ix.height * 0.6f, body * 0.85f, 3.0f });
		d.height = d.radius;
		d.spin = 0.0f;
		const int key = spawnId != 0 ? spawnId
			: static_cast<int>(std::floor(ix.pos[0] * 0.5f)) * 73856093 ^ static_cast<int>(std::floor(ix.pos[1] * 0.5f)) * 19349663;
		DomeState& st = s_domes[key];
		if (st.last <= 0.0f || now - st.last > 1.2f)
			st.first = now;
		st.last = now;
		st.desc = d;
		return true;
	}
	else
	{
		d.kind = Shell_Crystals;
		PlayerClient* sp = spawnId > 0 ? GetSpawnByID(spawnId) : nullptr;
		const float body = sp && sp->AvatarHeight > 0.5f ? sp->AvatarHeight : 6.0f;
		d.radius = std::max(ix.radius, body * 0.35f);
		d.height = std::max(ix.height, body * 1.05f);
		d.growth = Ramp(u, 0.25f);
		d.shatter = Fade(u, 0.8f);
	}
	if (d.growth <= 0.0f || d.shatter >= 1.0f)
		return true;
	s_shellBuild.push_back(d);
	return true;
}

static bool Wing(const FxInstance& ix, int spawnId, float u, float alpha)
{
	if (spawnId <= 0)
		return false;
	WingDesc w;
	w.spawnId = spawnId;
	w.growth = Ramp(u, 0.3f);
	w.fade = Fade(u, 0.85f);
	std::copy(ix.rgba, ix.rgba + 3, w.tint);
	w.tint[3] = 1.0f;
	std::copy(ix.rgba2, ix.rgba2 + 3, w.glow);
	w.glow[3] = 0.35f * std::min(alpha, 1.0f);
	const float lum = 0.3f * ix.rgba[0] + 0.59f * ix.rgba[1] + 0.11f * ix.rgba[2];
	w.demonic = lum < 0.35f;
	w.seed = static_cast<uint32_t>(spawnId) * 3266489917u;
	for (const WingDesc& have : s_wingBuild)
		if (have.spawnId == spawnId)
			return true;
	if (s_wingBuild.size() >= kMaxWingDraws || w.fade >= 1.0f)
		return w.fade >= 1.0f;
	s_wingBuild.push_back(w);
	return true;
}

struct GroundGrid
{
	std::unordered_map<int64_t, float> cells;
	float                              stamp = -1.0f;
};

static GroundGrid s_grid;

static float GroundAt(float x, float y, float refZ, float reach)
{
	const int64_t qx = static_cast<int64_t>(std::floor(x));
	const int64_t qy = static_cast<int64_t>(std::floor(y));
	const int64_t qz = static_cast<int64_t>(std::floor(refZ * 0.25f));
	const int64_t key = (qx << 40) ^ ((qy & 0xFFFFF) << 20) ^ (qz & 0xFFFFF);
	if (const auto it = s_grid.cells.find(key); it != s_grid.cells.end())
		return it->second;
	float z = refZ;
	if (CDisplay* display = pDisplay.get())
	{
		const float f = display->GetFloorHeight(y, x, refZ + reach, 0.0f);
		if (f > -32000.0f && f <= refZ + reach && f >= refZ - reach * 2.0f)
			z = f;
	}
	s_grid.cells.emplace(key, z);
	return z;
}

static void DrapedStrip(const std::vector<std::array<float, 2>>& pts, bool closed, const FxInstance& ix, float reach,
	const float rgba[4], float width, float alpha, std::vector<FxInstance>& out)
{
	const size_t n = pts.size();
	if (n < 2 || alpha <= 0.002f)
		return;
	const size_t count = closed ? n : n - 1;
	if (out.size() + count > kMaxInstances)
		return;
	auto lift = [&](const std::array<float, 2>& p, float o[3]) {
		o[0] = p[0];
		o[1] = p[1];
		o[2] = GroundAt(p[0], p[1], ix.pos[2], reach) + 0.08f;
	};
	float a[3], b[3];
	lift(pts[0], a);
	for (size_t i = 0; i < count; ++i)
	{
		lift(pts[(i + 1) % n], b);
		FxInstance s = {};
		s.form = FxForm_Segment;
		s.segments = 1;
		s.speed = 1.0f;
		s.width = width;
		s.flags = (ix.flags & FxFlag_Additive) | (ix.flags & FxFlag_NoDepth);
		std::copy(a, a + 3, s.pos);
		std::copy(b, b + 3, s.pos2);
		std::copy(rgba, rgba + 3, s.rgba);
		s.rgba[3] = alpha;
		out.push_back(s);
		std::copy(b, b + 3, a);
	}
}

static void DrapedRing(const FxInstance& ix, float radius, float reach, const float rgba[4], float width, float alpha,
	std::vector<FxInstance>& out)
{
	const int n = std::clamp(static_cast<int>(radius * 4.0f), 32, 112);
	std::vector<std::array<float, 2>> pts;
	pts.reserve(n);
	for (int i = 0; i < n; ++i)
	{
		const float a = kTau * static_cast<float>(i) / static_cast<float>(n);
		pts.push_back({ ix.pos[0] + std::cos(a) * radius, ix.pos[1] + std::sin(a) * radius });
	}
	DrapedStrip(pts, true, ix, reach, rgba, width, alpha, out);
}

static bool Draped(const FxInstance& ix, int spawnId, float now, float u, float alpha, std::vector<FxInstance>& out)
{
	const float r = ix.radius;
	const float reach = std::max(4.0f, r * 0.5f);
	const float w = std::max(ix.width, 0.06f + r * 0.004f);
	const float t = u < 0.0f ? (now * 0.5f - std::floor(now * 0.5f)) : std::clamp(u, 0.0f, 1.0f);
	float glow[4];
	std::copy(ix.rgba2, ix.rgba2 + 4, glow);

	if (ix.form == FxForm_Burst)
	{
		const float e = 1.0f - (1.0f - t) * (1.0f - t);
		const float fade = std::pow(1.0f - t, 1.2f);
		const float rr = r * (0.1f + 0.9f * e);
		DrapedRing(ix, rr, reach, ix.rgba, w, alpha * fade, out);
		DrapedRing(ix, rr * 0.82f, reach, glow, w * 2.5f, alpha * fade * 0.35f, out);
		DrapedRing(ix, rr * 0.64f, reach, ix.rgba, w * 0.7f, alpha * fade * 0.3f, out);
		return true;
	}
	if (ix.form == FxForm_Ring)
	{
		DrapedRing(ix, r * (ix.p2 > 0.0f ? ix.p2 : 1.0f), reach, ix.rgba, w, alpha, out);
		return true;
	}

	const int cracks = std::clamp(static_cast<int>(ix.p0), 3, 16);
	const float grow = 1.0f - std::pow(1.0f - std::min(1.0f, t * 3.0f), 3.0f);
	const float fade = 1.0f - glm::smoothstep(0.7f, 1.0f, t);
	const float jag = (ix.p1 > 0.0f ? ix.p1 : 1.0f) * 0.1f;
	BoltRng rng{ Hash(static_cast<uint32_t>(KeyOf(ix, spawnId) & 0xFFFFFFFFu)) };
	std::vector<std::array<float, 2>> pts, twig;
	for (int k = 0; k < cracks; ++k)
	{
		const float base = kTau * (static_cast<float>(k) + rng.Signed() * 0.35f) / static_cast<float>(cracks);
		const float len = r * (0.55f + 0.45f * rng.Next()) * grow;
		const int steps = 12;
		pts.clear();
		float x = ix.pos[0], y = ix.pos[1], heading = base;
		pts.push_back({ x, y });
		for (int s = 1; s <= steps; ++s)
		{
			heading += rng.Signed() * jag * 3.0f;
			const float step = len / static_cast<float>(steps);
			x += std::cos(heading) * step;
			y += std::sin(heading) * step;
			pts.push_back({ x, y });
			if (s == 5 && rng.Next() < 0.45f)
			{
				twig.clear();
				float bx = x, by = y, bh = heading + (rng.Next() < 0.5f ? 0.7f : -0.7f);
				twig.push_back({ bx, by });
				for (int q = 0; q < 6; ++q)
				{
					bh += rng.Signed() * jag * 3.0f;
					bx += std::cos(bh) * len * 0.06f;
					by += std::sin(bh) * len * 0.06f;
					twig.push_back({ bx, by });
				}
				DrapedStrip(twig, false, ix, reach, glow, w * 2.2f, alpha * fade * 0.3f, out);
				DrapedStrip(twig, false, ix, reach, ix.rgba, w * 0.6f, alpha * fade, out);
			}
		}
		DrapedStrip(pts, false, ix, reach, glow, w * 2.8f, alpha * fade * 0.35f, out);
		DrapedStrip(pts, false, ix, reach, ix.rgba, w, alpha * fade, out);
	}
	return true;
}

static bool Fire(const FxInstance& ix, int spawnId, float now, float alpha, float density)
{
	if (s_fireBuild.size() >= kMaxVolumes)
		return false;
	VolumeDesc d;
	std::copy(ix.pos, ix.pos + 3, d.pos);
	d.radius = std::max(0.4f, ix.radius);
	d.height = std::max(1.0f, ix.height > 0.0f ? ix.height : d.radius * 3.0f);
	d.intensity = alpha;
	const bool fire = LooksLikeFire(ix.rgba2) || LooksLikeFire(ix.rgba);
	d.kind = fire ? Volume_Fire : Volume_Plasma;
	std::copy(ix.rgba, ix.rgba + 3, d.rgbaHot);
	d.rgbaHot[3] = 1.0f;
	std::copy(ix.rgba2, ix.rgba2 + 3, d.rgbaCool);
	d.rgbaCool[3] = 1.0f;
	d.seed = ix.phase * 97.0f + static_cast<float>(spawnId % 1000) * 0.37f;
	s_fireBuild.push_back(d);
	FireParticles(ix, d, spawnId, now, density);
	return true;
}

static bool Vine(const FxInstance& ix, int spawnId, float u, float alpha)
{
	if (spawnId <= 0)
		return false;
	VineDesc v;
	v.spawnId = spawnId;
	v.growth = u < 0.0f ? 1.0f : std::clamp(u / 0.45f, 0.0f, 1.0f);
	v.wither = u < 0.0f ? 0.0f : std::clamp((u - 0.78f) / 0.22f, 0.0f, 1.0f);
	for (int c = 0; c < 3; ++c)
		v.tint[c] = 0.65f + 0.35f * ix.rgba[c];
	v.tint[3] = 1.0f;
	std::copy(ix.rgba2, ix.rgba2 + 3, v.glow);
	v.glow[3] = 0.22f * std::min(alpha, 1.0f);
	v.thorns = ix.form == FxForm_Thorns;
	v.flowers = ix.form == FxForm_Vines && ix.rgba[1] >= ix.rgba[0];
	v.seed = static_cast<uint32_t>(spawnId) * 2654435761u + static_cast<uint32_t>(ix.phase * 1000.0f);

	for (VineDesc& have : s_vineBuild)
		if (have.spawnId == spawnId)
		{
			have.growth = std::max(have.growth, v.growth);
			have.wither = std::min(have.wither, v.wither);
			have.thorns = have.thorns || v.thorns;
			have.flowers = have.flowers || v.flowers;
			return true;
		}
	if (s_vineBuild.size() >= kMaxVineDraws)
		return false;
	s_vineBuild.push_back(v);
	return true;
}

bool RealFormEmit(const FxInstance& ix, int spawnId, float now, std::vector<FxInstance>& out)
{
	const float density = EffectDensity();
	if (density <= 0.0f)
		return false;
	const float u = LifeOf(ix, now);
	if (ix.form != FxForm_Flame && ix.form != FxForm_Vines && ix.form != FxForm_Thorns)
	{
		if (u <= 1.0f && !(ix.flags & FxFlag_ScreenSpace) && ix.form != FxForm_Segment && ix.form != FxForm_Rect)
		{
			const float alpha = std::max(ix.rgba[3], ix.rgba2[3]) * Envelope(u);
			if (alpha > 0.02f)
				Accent(ix, spawnId, now, std::min(alpha, 1.0f), density);
			if ((ix.form == FxForm_Lightning || ix.form == FxForm_Bolt) && FxQuality() >= FxQuality_High)
				return alpha <= 0.02f || Lightning(ix, spawnId, now, std::min(alpha, 1.0f), out);
			const bool ground = ix.radius > 2.5f && !(ix.flags & FxFlag_NoDepth)
				&& (ix.form == FxForm_Cracks || ix.form == FxForm_Burst
					|| (ix.form == FxForm_Ring && std::fabs(ix.tilt) < 0.05f && ix.height < 0.5f));
			if (ground)
				return alpha <= 0.02f || Draped(ix, spawnId, now, u, std::min(alpha, 1.0f), out);
			const bool meshOk = !s_vinesBroken.load(std::memory_order_relaxed);
			if ((ix.form == FxForm_Dome || ix.form == FxForm_Crystal) && meshOk)
				return Shell(ix, spawnId, now, u, alpha);
			if (ix.form == FxForm_Wings && meshOk)
				return Wing(ix, spawnId, u, alpha);
		}
		return false;
	}

	if (u > 1.0f)
		return true;
	const float alpha = std::max(ix.rgba[3], ix.rgba2[3]) * Envelope(u);
	if (alpha <= 0.002f && ix.form == FxForm_Flame)
		return true;

	if (ix.form == FxForm_Flame)
		return !s_fireBroken.load(std::memory_order_relaxed) && Fire(ix, spawnId, now, alpha, density);
	return !s_vinesBroken.load(std::memory_order_relaxed) && Vine(ix, spawnId, u, alpha);
}

bool SubmitVolume(const VolumeDesc& d)
{
	if (EffectDensity() <= 0.0f || s_fireBroken.load(std::memory_order_relaxed) || s_fireBuild.size() >= kMaxVolumes)
		return false;
	s_fireBuild.push_back(d);
	return true;
}

bool SubmitVine(const VineDesc& v)
{
	if (EffectDensity() <= 0.0f || s_vinesBroken.load(std::memory_order_relaxed) || v.spawnId <= 0)
		return false;
	for (VineDesc& have : s_vineBuild)
		if (have.spawnId == v.spawnId && have.seed == v.seed)
		{
			have = v;
			return true;
		}
	if (s_vineBuild.size() >= kMaxVineDraws)
		return false;
	s_vineBuild.push_back(v);
	return true;
}

bool SubmitWings(const WingDesc& w)
{
	if (EffectDensity() <= 0.0f || s_vinesBroken.load(std::memory_order_relaxed) || s_wingBuild.size() >= kMaxWingDraws)
		return false;
	s_wingBuild.push_back(w);
	return true;
}

bool RealFormsFireAvailable()
{
	return EffectDensity() > 0.0f && !s_fireBroken.load(std::memory_order_relaxed);
}

bool RealFormsMeshAvailable()
{
	return EffectDensity() > 0.0f && !s_vinesBroken.load(std::memory_order_relaxed);
}

void ApplyRealForms(std::vector<FxInstance>& out, size_t from, float now)
{
	if (from >= out.size() || EffectDensity() <= 0.0f)
		return;
	std::vector<FxInstance> tail(out.begin() + static_cast<std::ptrdiff_t>(from), out.end());
	out.resize(from);
	for (const FxInstance& ix : tail)
		if (!RealFormEmit(ix, 0, now, out))
			out.push_back(ix);
}

void CommitRealForms(float now)
{
	if (s_grid.stamp < 0.0f || now - s_grid.stamp > 5.0f || s_grid.cells.size() > 40000)
	{
		s_grid.cells.clear();
		s_grid.stamp = now;
	}
	std::erase_if(s_emitters, [now](const auto& kv) { return now - kv.second.last > 1.0f; });
	if (!s_spawn.empty())
	{
		SummonsSpawnParticles(s_spawn);
		s_spawn.clear();
	}
	const eqgfx::perf::Options& perf = eqgfx::perf::Get();
	if (!perf.vines)
		s_vineBuild.clear();
	s_vines.Build(s_vineBuild);
	s_vineBuild.clear();
	for (auto it = s_domes.begin(); it != s_domes.end(); )
	{
		DomeState& st = it->second;
		const float gone = now - st.last;
		if (gone > 1.2f + 0.8f)
		{
			it = s_domes.erase(it);
			continue;
		}
		if (s_shellBuild.size() < kMaxShellDraws)
		{
			ShellDesc d = st.desc;
			const float age = now - st.first;
			d.growth = std::clamp(age / 0.6f, 0.0f, 1.0f);
			d.shatter = gone > 1.2f ? std::clamp((gone - 1.2f) / 0.8f, 0.0f, 1.0f) : 0.0f;
			d.spin = (now - st.first) * 0.12f;
			if (d.growth > 0.0f && d.shatter < 1.0f)
				s_shellBuild.push_back(d);
		}
		++it;
	}
	if (!perf.shells)
		s_shellBuild.clear();
	s_shells.Build(s_shellBuild);
	s_shellBuild.clear();
	if (!perf.wings)
		s_wingBuild.clear();
	s_wings.Build(s_wingBuild);
	s_wingBuild.clear();
	if (!perf.volumes && !perf.shimmer)
		s_fireBuild.clear();
	std::scoped_lock lock(s_fireMutex);
	s_fireFrame.swap(s_fireBuild);
	s_fireBuild.clear();
}

void RenderRealForms(ID3D11Device* device, MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3],
	const float camRight[3], const float camUp[3], double timeSec, float viewportW, float viewportH)
{
	if (EffectDensity() <= 0.0f || !device)
		return;
	const float t = static_cast<float>(std::fmod(timeSec, 3600.0));
	s_vinesBroken.store(!meshReady && mesh.LastError()[0] != 0, std::memory_order_relaxed);
	if (meshReady)
	{
		const eqgfx::perf::Options& perf = eqgfx::perf::Get();
		if (perf.vines)
			s_vines.Render(mesh, viewProj, camPos, t);
		if (perf.wings)
			s_wings.Render(mesh, viewProj, camPos, t);
		if (perf.shells)
			s_shells.Render(mesh, viewProj, camPos, t);
	}

	std::scoped_lock lock(s_fireMutex);
	if (s_fireFrame.empty())
		return;
	if (eqgfx::perf::Get().shimmer && FxQuality() >= FxQuality_High && s_shimmer.EnsureInit(device))
	{
		ShimmerZone zones[kMaxShimmerZones];
		size_t nz = 0;
		for (const VolumeDesc& d : s_fireFrame)
		{
			if (nz >= kMaxShimmerZones)
				break;
			if (d.kind != Volume_Fire || d.intensity < 0.05f)
				continue;
			ShimmerZone& z = zones[nz++];
			std::copy(d.pos, d.pos + 3, z.pos);
			z.radius = d.radius;
			z.height = d.height;
			z.strength = std::min(d.intensity, 1.0f);
		}
		s_shimmer.Render(zones, nz, viewProj, t);
	}

	if (!eqgfx::perf::Get().volumes)
		return;
	const bool fireReady = s_volumes.EnsureInit(device);
	s_fireBroken.store(!fireReady && s_volumes.LastError()[0] != 0, std::memory_order_relaxed);
	if (fireReady)
		s_volumes.Render(s_fireFrame.data(), std::min(s_fireFrame.size(), kMaxVolumes), viewProj, camPos, camRight, camUp,
			t, viewportW, viewportH);
}

void ReleaseRealFormsDevice()
{
	s_volumes.ReleaseDeviceObjects();
	s_shimmer.ReleaseDeviceObjects();
	s_fireBroken.store(false);
	s_vinesBroken.store(false);
}

void ForgetRealForms()
{
	s_fireBuild.clear();
	s_vineBuild.clear();
	s_emitters.clear();
	s_spawn.clear();
	s_vines.Clear();
	s_shellBuild.clear();
	s_wingBuild.clear();
	s_domes.clear();
	s_shells.Clear();
	s_wings.Clear();
	std::scoped_lock lock(s_fireMutex);
	s_fireFrame.clear();
}

void ShutdownRealForms()
{
	ForgetRealForms();
	s_volumes.ReleaseAll();
	s_shimmer.ReleaseAll();
}

} // namespace eqgfx::gpu
