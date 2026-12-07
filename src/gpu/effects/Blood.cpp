#include "Blood.h"
#include "Summons.h"

#include "../../MQEQGFX.h"
#include "../../SettingsFile.h"
#include "../Particles.h"
#include "../FxMath.h"
#include "../Bones.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace eqgfx::gpu {

static constexpr const char* kSection = "Blood";
static constexpr float  kTau = 6.2831853f;
static constexpr float  kNearRange = 200.0f;
static constexpr size_t kMaxQueue = 64;
static constexpr int    kHitsPerPulse = 16;
static constexpr size_t kPulseBudget = 900;
static constexpr float  kStep = 1.0f / 60.0f;
static constexpr float  kDropGravity = 32.0f;
static constexpr float  kDropDrag = 0.8f;
static constexpr float  kStainLife = 20.0f;
static constexpr int    kFloorQueriesPerPulse = 200;

static std::atomic<bool>  s_enabled{ true };
static std::atomic<float> s_amount{ 1.0f };
static std::atomic<float> s_distance{ 250.0f };

struct Hit
{
	int     attacker = 0;
	int     target = 0;
	int64_t damage = 0;
	int     spellId = 0;
	bool    crit = false;
};

static std::mutex       s_queueMutex;
static std::vector<Hit> s_queue;
static std::vector<Hit> s_work;
static bool             s_stainsLive = false;
static int              s_floorBudget = 0;

static XorShiftRng s_rng{ 0xB1D0C0DEu };

static float Density()
{
	switch (FxQuality())
	{
	case FxQuality_Low:    return 0.0f;
	case FxQuality_Medium: return 0.6f;
	case FxQuality_Ultra:  return 1.4f;
	default:               return 1.0f;
	}
}

static float Floor(float x, float y, float z)
{
	CDisplay* display = pDisplay.get();
	if (!display || s_floorBudget <= 0)
		return z;
	--s_floorBudget;
	const float f = display->GetFloorHeight(y, x, z + 3.0f, 0.0f);
	return (f > -32000.0f && f <= z + 3.0f && f >= z - 20.0f) ? f : z;
}

static float GroundUnder(PlayerClient* sp)
{
	const float h = BodyHeight(sp);
	CDisplay* display = pDisplay.get();
	if (display)
	{
		const float f = display->GetFloorHeight(sp->Y, sp->X, sp->Z + 0.5f, 0.0f);
		if (f > -32000.0f && f <= sp->Z + 0.5f && sp->Z - f <= std::max(h, 6.0f) * 2.0f)
			return f;
	}
	const float gap = sp->Z - sp->FloorHeight;
	return (gap >= -1.0f && gap <= h) ? sp->FloorHeight : sp->Z - h * 0.5f;
}

enum Fluid : int
{
	Fluid_Blood = 0,
	Fluid_Ichor,
	Fluid_Sparks,
};

static Fluid FluidFor(const PlayerClient* sp)
{
	bool undead = false;
	bool hard = false;
	for (const int* prop = sp->Properties.WalkFirst(); prop; prop = sp->Properties.WalkNext(prop))
	{
		switch (*prop)
		{
		case CharacterProperty_Undead:
			undead = true;
			break;
		case CharacterProperty_Construct:
		case CharacterProperty_Elemental:
		case CharacterProperty_SummonedElemental:
			hard = true;
			break;
		default:
			break;
		}
	}
	if (hard)
		return Fluid_Sparks;
	return undead ? Fluid_Ichor : Fluid_Blood;
}

static float Severity(const PlayerClient* t, int64_t damage)
{
	const double dmg = static_cast<double>(std::max<int64_t>(damage, 0));
	double pool = 0.0;
	if (t->HPMax > 100)
		pool = static_cast<double>(t->HPMax);
	else
	{
		const double lvl = static_cast<double>(std::clamp<int>(t->Level, 1, 130));
		pool = std::max(200.0, 0.5 * std::pow(lvl, 2.6));
	}
	const double ratio = std::clamp(dmg / pool, 0.0, 1.0);
	return static_cast<float>(std::log1p(ratio * 40.0) / std::log1p(40.0));
}

struct Look
{
	float drop[3];
	float fresh[3];
	float dried[3];
	float mist[3];
	float mistAlpha;
};

static constexpr Look kBloodLook = {
	{ 1.0f, 1.0f, 1.0f },
	{ 1.25f, 1.15f, 1.15f },
	{ 0.62f, 0.58f, 0.55f },
	{ 1.0f, 1.0f, 1.0f },
	0.7f,
};

static constexpr Look kIchorLook = {
	{ 0.40f, 0.75f, 0.70f },
	{ 0.48f, 0.85f, 0.80f },
	{ 0.32f, 0.62f, 0.58f },
	{ 0.45f, 0.80f, 0.72f },
	0.5f,
};

struct Burst
{
	float                  now = 0.0f;
	float                  ground = 0.0f;
	float                  scale = 1.0f;
	const Look*            look = &kBloodLook;
	std::vector<Particle>* out = nullptr;
	bool                   stained = false;
};

static void SetColor(Particle& p, const float rgb[3], float k, float a, const float rgbEnd[3], float kEnd, float aEnd)
{
	for (int c = 0; c < 3; ++c)
	{
		p.rgba[c] = rgb[c] * k;
		p.rgbaEnd[c] = rgbEnd[c] * kEnd;
	}
	p.rgba[3] = a;
	p.rgbaEnd[3] = aEnd;
}

static bool Land(const float o[3], const float v0[3], float groundZ, float& lx, float& ly, float& t, float& speed)
{
	float p[3] = { o[0], o[1], o[2] };
	float v[3] = { v0[0], v0[1], v0[2] };
	const float k = std::clamp(1.0f - kDropDrag * kStep, 0.0f, 1.0f);
	for (int i = 1; i <= 240; ++i)
	{
		v[2] -= kDropGravity * kStep;
		v[0] *= k; v[1] *= k; v[2] *= k;
		p[0] += v[0] * kStep;
		p[1] += v[1] * kStep;
		p[2] += v[2] * kStep;
		if (p[2] < groundZ)
		{
			lx = p[0];
			ly = p[1];
			t = static_cast<float>(i) * kStep;
			speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
			return true;
		}
	}
	return false;
}

static void Stain(Burst& b, uint32_t kind, float x, float y, float z, float size, float grow, float rot, float birth, float alpha)
{
	Particle p;
	p.pos[0] = x;
	p.pos[1] = y;
	p.pos[2] = z;
	p.groundZ = z;
	p.kind = kind;
	p.flags = ParticleFlag_Flat | ParticleFlag_Persistent;
	p.size = size * grow;
	p.sizeEnd = size;
	p.rot = rot;
	p.birth = birth;
	p.life = kStainLife;
	p.gravity = 0.0f;
	p.drag = 0.0f;
	const float v = s_rng.Range(0.88f, 1.12f);
	SetColor(p, b.look->fresh, v, alpha, b.look->dried, v, alpha * 0.97f);
	b.out->push_back(p);
	b.stained = true;
}

static void Drop(Burst& b, const float o[3], const float v[3], float size, float delay, bool stain)
{
	float lx = 0.0f, ly = 0.0f, t = 0.0f, speed = 0.0f;
	float floorZ = b.ground;
	const bool landed = Land(o, v, floorZ, lx, ly, t, speed);
	if (landed)
	{
		const float fl = Floor(lx, ly, b.ground);
		if (std::fabs(fl - floorZ) > 0.05f)
		{
			float lx2 = 0.0f, ly2 = 0.0f, t2 = 0.0f, s2 = 0.0f;
			if (Land(o, v, fl, lx2, ly2, t2, s2))
			{
				lx = lx2; ly = ly2; t = t2; speed = s2;
				floorZ = fl;
			}
		}
	}

	Particle p;
	p.pos[0] = o[0]; p.pos[1] = o[1]; p.pos[2] = o[2];
	p.vel[0] = v[0]; p.vel[1] = v[1]; p.vel[2] = v[2];
	p.kind = Particle_BloodDrop;
	p.flags = ParticleFlag_Streak | ParticleFlag_Bounce;
	p.gravity = kDropGravity;
	p.drag = kDropDrag;
	p.bounce = 0.1f;
	p.groundZ = floorZ;
	p.size = size;
	p.sizeEnd = size * 0.8f;
	p.rot = s_rng.Range(0.0f, kTau);
	p.birth = b.now + delay;
	p.life = landed ? t + s_rng.Range(0.1f, 0.18f) : 1.2f;
	SetColor(p, b.look->drop, 1.0f, 1.0f, b.look->drop, 0.85f, 0.8f);
	b.out->push_back(p);

	if (!landed || !stain)
		return;
	const float spread = std::clamp(0.75f + speed * 0.035f, 0.8f, 1.6f);
	Stain(b, Particle_BloodSplat, lx, ly, floorZ, size * s_rng.Range(4.5f, 7.0f) * spread, 0.9f, s_rng.Range(0.0f, kTau),
		b.now + delay + t, s_rng.Range(0.82f, 0.95f));
}

static void Mist(Burst& b, const float o[3], float dx, float dy, float q, float amount)
{
	const int n = std::clamp(static_cast<int>(std::lround((2.0f + 4.0f * q) * amount)), 1, 10);
	for (int i = 0; i < n; ++i)
	{
		Particle p;
		p.pos[0] = o[0] + s_rng.Range(-0.15f, 0.15f) * b.scale;
		p.pos[1] = o[1] + s_rng.Range(-0.15f, 0.15f) * b.scale;
		p.pos[2] = o[2] + s_rng.Range(-0.15f, 0.15f) * b.scale;
		const float sp = s_rng.Range(2.0f, 6.0f) * (0.7f + 0.6f * q);
		p.vel[0] = dx * sp + s_rng.Range(-0.8f, 0.8f);
		p.vel[1] = dy * sp + s_rng.Range(-0.8f, 0.8f);
		p.vel[2] = s_rng.Range(-0.3f, 1.2f);
		p.kind = Particle_BloodMist;
		p.gravity = 3.0f;
		p.drag = 2.6f;
		p.groundZ = b.ground;
		p.size = s_rng.Range(0.35f, 0.6f) * b.scale;
		p.sizeEnd = p.size * s_rng.Range(2.2f, 3.2f);
		p.rot = s_rng.Range(0.0f, kTau);
		p.rotVel = s_rng.Range(-1.0f, 1.0f);
		p.birth = b.now + s_rng.Range(0.0f, 0.04f);
		p.life = s_rng.Range(0.45f, 0.85f);
		SetColor(p, b.look->mist, 1.0f, b.look->mistAlpha, b.look->mist, 0.8f, 0.0f);
		b.out->push_back(p);
	}
}

static float SlopeLimit(float x, float y, float ground, float size)
{
	const float r = size * 0.5f;
	float worst = 0.0f;
	worst = std::max(worst, std::fabs(Floor(x + r, y, ground) - ground));
	worst = std::max(worst, std::fabs(Floor(x - r, y, ground) - ground));
	worst = std::max(worst, std::fabs(Floor(x, y + r, ground) - ground));
	worst = std::max(worst, std::fabs(Floor(x, y - r, ground) - ground));
	return worst > size * 0.2f ? size * 0.55f : size;
}

static void Sparks(Burst& b, const float o[3], float dx, float dy, float q, float amount, bool big)
{
	const int n = std::clamp(static_cast<int>(std::lround((6.0f + 18.0f * q) * amount)), 2, 60);
	for (int i = 0; i < n; ++i)
	{
		Particle p;
		p.pos[0] = o[0]; p.pos[1] = o[1]; p.pos[2] = o[2];
		const float yaw = std::atan2(dy, dx) + s_rng.Range(-0.9f, 0.9f);
		const float elev = s_rng.Range(-0.2f, 0.9f);
		const float sp = s_rng.Range(7.0f, 18.0f) * (0.7f + 0.5f * q);
		p.vel[0] = std::cos(yaw) * std::cos(elev) * sp;
		p.vel[1] = std::sin(yaw) * std::cos(elev) * sp;
		p.vel[2] = std::sin(elev) * sp;
		p.kind = Particle_Spark;
		p.flags = ParticleFlag_Additive | ParticleFlag_Streak | ParticleFlag_Bounce;
		p.gravity = 22.0f;
		p.drag = 1.2f;
		p.bounce = 0.4f;
		p.groundZ = b.ground;
		p.size = s_rng.Range(0.06f, 0.12f) * b.scale;
		p.sizeEnd = p.size * 0.5f;
		p.birth = b.now;
		p.life = s_rng.Range(0.3f, 0.7f);
		p.rgba[0] = 1.0f; p.rgba[1] = 0.78f; p.rgba[2] = 0.38f; p.rgba[3] = 1.0f;
		p.rgbaEnd[0] = 1.0f; p.rgbaEnd[1] = 0.3f; p.rgbaEnd[2] = 0.05f; p.rgbaEnd[3] = 0.0f;
		b.out->push_back(p);
	}
	const int puffs = std::clamp(static_cast<int>(std::lround((1.0f + 3.0f * q) * amount)), 1, 8);
	for (int i = 0; i < puffs; ++i)
	{
		Particle p;
		p.pos[0] = o[0] + s_rng.Range(-0.2f, 0.2f) * b.scale;
		p.pos[1] = o[1] + s_rng.Range(-0.2f, 0.2f) * b.scale;
		p.pos[2] = o[2];
		p.vel[0] = dx * s_rng.Range(0.8f, 2.0f);
		p.vel[1] = dy * s_rng.Range(0.8f, 2.0f);
		p.vel[2] = s_rng.Range(0.2f, 0.8f);
		p.kind = Particle_Dust;
		p.drag = 1.2f;
		p.groundZ = b.ground;
		p.size = s_rng.Range(0.5f, 0.8f) * b.scale;
		p.sizeEnd = p.size * s_rng.Range(2.0f, 2.8f);
		p.rot = s_rng.Range(0.0f, kTau);
		p.rotVel = s_rng.Range(-0.6f, 0.6f);
		p.birth = b.now;
		p.life = s_rng.Range(0.8f, 1.4f);
		p.rgba[0] = 0.55f; p.rgba[1] = 0.52f; p.rgba[2] = 0.48f; p.rgba[3] = 0.4f;
		p.rgbaEnd[0] = 0.55f; p.rgbaEnd[1] = 0.52f; p.rgbaEnd[2] = 0.48f; p.rgbaEnd[3] = 0.0f;
		b.out->push_back(p);
	}
	if (!big)
		return;
	const int bits = std::clamp(static_cast<int>(std::lround(4.0f * amount)), 1, 12);
	for (int i = 0; i < bits; ++i)
	{
		Particle p;
		p.pos[0] = o[0]; p.pos[1] = o[1]; p.pos[2] = o[2];
		const float yaw = std::atan2(dy, dx) + s_rng.Range(-0.8f, 0.8f);
		const float sp = s_rng.Range(3.0f, 7.0f);
		p.vel[0] = std::cos(yaw) * sp;
		p.vel[1] = std::sin(yaw) * sp;
		p.vel[2] = s_rng.Range(2.0f, 6.0f);
		p.kind = Particle_Shard;
		p.flags = ParticleFlag_Bounce;
		p.gravity = 28.0f;
		p.drag = 0.4f;
		p.bounce = 0.35f;
		p.groundZ = b.ground;
		p.size = s_rng.Range(0.08f, 0.18f) * b.scale;
		p.sizeEnd = p.size;
		p.rot = s_rng.Range(0.0f, kTau);
		p.rotVel = s_rng.Range(-8.0f, 8.0f);
		p.birth = b.now;
		p.life = s_rng.Range(1.2f, 2.0f);
		p.rgba[0] = 0.62f; p.rgba[1] = 0.6f; p.rgba[2] = 0.56f; p.rgba[3] = 1.0f;
		p.rgbaEnd[0] = 0.62f; p.rgbaEnd[1] = 0.6f; p.rgbaEnd[2] = 0.56f; p.rgbaEnd[3] = 0.0f;
		b.out->push_back(p);
	}
}

static void BoneDust(Burst& b, const float o[3], float dx, float dy, float q, float amount)
{
	const int n = std::clamp(static_cast<int>(std::lround((2.0f + 4.0f * q) * amount)), 1, 10);
	for (int i = 0; i < n; ++i)
	{
		Particle p;
		p.pos[0] = o[0] + s_rng.Range(-0.2f, 0.2f) * b.scale;
		p.pos[1] = o[1] + s_rng.Range(-0.2f, 0.2f) * b.scale;
		p.pos[2] = o[2] + s_rng.Range(-0.3f, 0.2f) * b.scale;
		p.vel[0] = dx * s_rng.Range(1.0f, 3.0f) + s_rng.Range(-0.4f, 0.4f);
		p.vel[1] = dy * s_rng.Range(1.0f, 3.0f) + s_rng.Range(-0.4f, 0.4f);
		p.vel[2] = s_rng.Range(-0.6f, 0.4f);
		p.kind = Particle_Dust;
		p.gravity = 1.5f;
		p.drag = 1.4f;
		p.groundZ = b.ground;
		p.size = s_rng.Range(0.4f, 0.7f) * b.scale;
		p.sizeEnd = p.size * s_rng.Range(2.0f, 3.0f);
		p.rot = s_rng.Range(0.0f, kTau);
		p.rotVel = s_rng.Range(-0.5f, 0.5f);
		p.birth = b.now;
		p.life = s_rng.Range(1.0f, 1.8f);
		p.rgba[0] = 0.78f; p.rgba[1] = 0.74f; p.rgba[2] = 0.64f; p.rgba[3] = 0.42f;
		p.rgbaEnd[0] = 0.7f; p.rgbaEnd[1] = 0.66f; p.rgbaEnd[2] = 0.58f; p.rgbaEnd[3] = 0.0f;
		b.out->push_back(p);
	}
}

static bool Splash(const Hit& h, float now, PlayerClient* me, std::vector<Particle>& out)
{
	PlayerClient* t = GetSpawnByID(h.target);
	if (!t)
		return false;
	const float reach = std::min(kNearRange, s_distance.load());
	const float mx = t->X - me->X, my = t->Y - me->Y, mz = t->Z - me->Z;
	if (mx * mx + my * my + mz * mz > reach * reach)
		return false;

	const float height = BodyHeight(t);
	const float scale = std::clamp(height / 6.0f, 0.5f, 3.5f);
	const float ground = GroundUnder(t);
	const Fluid fluid = FluidFor(t);

	float dx = 0.0f, dy = 0.0f;
	PlayerClient* a = (h.attacker > 0 && h.attacker != h.target) ? GetSpawnByID(h.attacker) : nullptr;
	if (a)
	{
		dx = t->X - a->X;
		dy = t->Y - a->Y;
	}
	float len = std::sqrt(dx * dx + dy * dy);
	if (len < 0.1f)
	{
		const float yaw = kTau * 0.25f - t->Heading * (kTau / 512.0f) + kTau * 0.5f + s_rng.Range(-1.0f, 1.0f);
		dx = std::cos(yaw);
		dy = std::sin(yaw);
	}
	else
	{
		dx /= len;
		dy /= len;
	}
	if (h.spellId > 0)
	{
		const float yaw = std::atan2(dy, dx) + s_rng.Range(-0.8f, 0.8f);
		dx = std::cos(yaw);
		dy = std::sin(yaw);
	}

	float q = Severity(t, h.damage);
	if (h.crit)
		q = std::min(1.0f, q * 1.25f + 0.1f);
	const float amount = s_amount.load() * Density();
	const bool big = q > 0.45f || (h.crit && q > 0.3f);

	const float o[3] = { t->X + dx * height * 0.08f, t->Y + dy * height * 0.08f, ground + height * 0.68f };

	Burst b;
	b.now = now;
	b.ground = ground;
	b.scale = scale;
	b.out = &out;

	if (fluid == Fluid_Sparks)
	{
		Sparks(b, o, dx, dy, q, amount, big);
		return true;
	}

	const bool ichor = fluid == Fluid_Ichor;
	b.look = ichor ? &kIchorLook : &kBloodLook;
	Mist(b, o, dx, dy, q, amount * (ichor ? 0.6f : 1.0f));
	if (ichor)
		BoneDust(b, o, dx, dy, q, amount);

	const float spellSpread = h.spellId > 0 ? 1.6f : 1.0f;
	const float dropScale = std::sqrt(scale);
	const int drops = std::clamp(static_cast<int>(std::lround((6.0f + 24.0f * q) * amount * (ichor ? 0.6f : 1.0f))), 2, 90);
	for (int i = 0; i < drops; ++i)
	{
		const float yaw = std::atan2(dy, dx) + s_rng.Range(-0.65f, 0.65f) * spellSpread;
		const float elev = s_rng.Range(-0.25f, 0.75f);
		const float sp = s_rng.Range(4.0f, 12.0f) * (0.7f + 0.6f * q) * dropScale;
		const float v[3] = {
			std::cos(yaw) * std::cos(elev) * sp,
			std::sin(yaw) * std::cos(elev) * sp,
			std::sin(elev) * sp + s_rng.Range(0.0f, 1.5f),
		};
		const float p[3] = {
			o[0] + s_rng.Range(-0.15f, 0.15f) * scale,
			o[1] + s_rng.Range(-0.15f, 0.15f) * scale,
			o[2] + s_rng.Range(-0.2f, 0.2f) * scale,
		};
		const float size = s_rng.Range(0.05f, 0.12f) * dropScale * (0.8f + 0.5f * q);
		Drop(b, p, v, size, s_rng.Range(0.0f, 0.06f), s_rng.Next() < 0.85f);
	}

	if (big)
	{
		const float rot = std::atan2(dy, dx);
		const float smear = scale * s_rng.Range(2.2f, 3.4f) * (0.6f + 0.6f * q);
		const float cx = t->X + dx * (0.3f * scale + 0.29f * smear);
		const float cy = t->Y + dy * (0.3f * scale + 0.29f * smear);
		Stain(b, Particle_BloodSmear, cx, cy, Floor(cx, cy, ground), smear, 0.8f, rot, now + 0.2f, s_rng.Range(0.8f, 0.92f));

		const float pool = SlopeLimit(t->X, t->Y, ground, scale * s_rng.Range(1.3f, 2.0f) * (0.5f + 0.7f * q) * (ichor ? 0.7f : 1.0f));
		Stain(b, Particle_BloodSplat, t->X, t->Y, ground, pool, 0.35f, s_rng.Range(0.0f, kTau), now + 0.35f, s_rng.Range(0.88f, 0.96f));
	}

	if (h.crit && !ichor)
	{
		const float yaw0 = std::atan2(dy, dx) + s_rng.Range(-0.3f, 0.3f);
		const float elev0 = s_rng.Range(0.3f, 0.6f);
		const int spurts = std::clamp(static_cast<int>(std::lround(s_rng.Range(10.0f, 16.0f) * amount)), 3, 40);
		for (int i = 0; i < spurts; ++i)
		{
			const float pulse = 1.0f + 0.35f * std::sin(static_cast<float>(i) * 0.9f);
			const float yaw = yaw0 + s_rng.Range(-0.08f, 0.08f);
			const float elev = elev0 + s_rng.Range(-0.08f, 0.08f);
			const float sp = s_rng.Range(13.0f, 17.0f) * pulse * dropScale;
			const float v[3] = {
				std::cos(yaw) * std::cos(elev) * sp,
				std::sin(yaw) * std::cos(elev) * sp,
				std::sin(elev) * sp,
			};
			const float size = s_rng.Range(0.07f, 0.11f) * dropScale;
			Drop(b, o, v, size, static_cast<float>(i) * 0.028f + s_rng.Range(0.0f, 0.01f), (i & 1) == 0);
		}
	}

	if (b.stained)
		s_stainsLive = true;
	return true;
}

static void ClearStains()
{
	const float center[3] = { 0.0f, 0.0f, 0.0f };
	SummonsCullPersistent(center, 0.0f);
	s_stainsLive = false;
}

static void PrintStatus()
{
	WriteChatf("\ag[MQEQGFX]\ax blood mode %s, amount %.2f, stains cleaned beyond %.0f%s", s_enabled.load() ? "\agon\ax" : "\aroff\ax",
		s_amount.load(), s_distance.load(), Density() <= 0.0f ? " (effects quality low: no blood)" : "");
}

void BloodNoteHit(int attackerId, int targetId, int64_t damage, int spellId, bool crit)
{
	if (!s_enabled.load(std::memory_order_relaxed) || damage <= 0 || targetId <= 0)
		return;
	std::scoped_lock lock(s_queueMutex);
	if (s_queue.size() >= kMaxQueue)
		return;
	Hit h;
	h.attacker = attackerId;
	h.target = targetId;
	h.damage = damage;
	h.spellId = spellId;
	h.crit = crit;
	s_queue.push_back(h);
}

void PulseBlood()
{
	if (!s_enabled.load() || Density() <= 0.0f)
	{
		{
			std::scoped_lock lock(s_queueMutex);
			s_queue.clear();
		}
		if (s_stainsLive)
			ClearStains();
		return;
	}

	PlayerClient* me = pLocalPlayer.get();
	if (!me)
		return;
	if (s_stainsLive)
	{
		const float center[3] = { me->X, me->Y, me->Z };
		SummonsCullPersistent(center, s_distance.load());
	}

	s_work.clear();
	{
		std::scoped_lock lock(s_queueMutex);
		s_work.swap(s_queue);
	}
	if (s_work.empty())
		return;

	const float now = FxClockNow();
	s_floorBudget = kFloorQueriesPerPulse;
	std::vector<Particle> out;
	out.reserve(256);
	int done = 0;
	for (const Hit& h : s_work)
	{
		if (done >= kHitsPerPulse || out.size() >= kPulseBudget)
			break;
		if (Splash(h, now, me, out))
			++done;
	}
	s_work.clear();
	if (!out.empty())
		SummonsSpawnParticles(out);
}

void ForgetBlood()
{
	{
		std::scoped_lock lock(s_queueMutex);
		s_queue.clear();
	}
	ClearStains();
}

bool BloodEnabled()
{
	return s_enabled.load();
}

void SetBloodEnabled(bool on)
{
	if (s_enabled.exchange(on) == on)
		return;
	if (!on)
		ForgetBlood();
	FlushBloodSettings();
}

bool BloodCommand(const char* args)
{
	char a1[MAX_STRING] = { 0 }, a2[MAX_STRING] = { 0 };
	int first = 1;
	GetArg(a1, args ? args : "", first);
	if (ci_equals(a1, "blood"))
	{
		++first;
		GetArg(a1, args, first);
	}
	GetArg(a2, args ? args : "", first + 1);

	if (!a1[0] || ci_equals(a1, "toggle"))
		SetBloodEnabled(!s_enabled.load());
	else if (ci_equals(a1, "on"))
		SetBloodEnabled(true);
	else if (ci_equals(a1, "off"))
		SetBloodEnabled(false);
	else if (ci_equals(a1, "amount"))
	{
		if (!a2[0])
		{
			WriteChatf("\ag[MQEQGFX]\ax usage: blood amount <0.25-3>");
			return true;
		}
		s_amount = std::clamp(static_cast<float>(std::atof(a2)), 0.25f, 3.0f);
		FlushBloodSettings();
	}
	else if (ci_equals(a1, "distance"))
	{
		if (!a2[0])
		{
			WriteChatf("\ag[MQEQGFX]\ax usage: blood distance <50-1000>");
			return true;
		}
		s_distance = std::clamp(static_cast<float>(std::atof(a2)), 50.0f, 1000.0f);
		FlushBloodSettings();
	}
	else if (!ci_equals(a1, "status"))
	{
		WriteChatf("\ag[MQEQGFX]\ax usage: blood [on|off|toggle|amount <0.25-3>|distance <50-1000>|status]");
		return false;
	}
	PrintStatus();
	return true;
}

void DrawBloodOptions()
{
	bool on = s_enabled.load();
	float amount = s_amount.load();
	float distance = s_distance.load();

	if (ImGui::Checkbox("blood mode", &on))
		SetBloodEnabled(on);
	bool changed = false;
	ImGui::BeginDisabled(!on);
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("blood amount", &amount, 0.25f, 3.0f, "%.2fx");
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("stain cleanup distance", &distance, 50.0f, 1000.0f, "%.0f");
	ImGui::EndDisabled();
	if (on && FxQuality() == FxQuality_Low)
		ImGui::TextDisabled("effects quality is low: no blood is drawn");

	if (changed)
	{
		s_amount = std::clamp(amount, 0.25f, 3.0f);
		s_distance = std::clamp(distance, 50.0f, 1000.0f);
		FlushBloodSettings();
	}
}

void LoadBloodSettings()
{
	s_enabled = eqgfx::settings::Global().GetBool(kSection, "Enabled", true);
	s_amount = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Amount", 1.0f), 0.25f, 3.0f);
	s_distance = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Distance", 250.0f), 50.0f, 1000.0f);
}

void FlushBloodSettings()
{
	eqgfx::settings::Section sec;
	sec.PutBool("Enabled", s_enabled.load());
	sec.PutFloat("Amount", s_amount.load());
	sec.PutFloat("Distance", s_distance.load());
	eqgfx::settings::Global().SetSection(kSection, std::move(sec));
}

} // namespace eqgfx::gpu
