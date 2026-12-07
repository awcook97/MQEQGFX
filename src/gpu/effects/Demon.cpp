#include "Demon.h"
#include "DemonBody.h"
#include "RealForms.h"
#include "Summons.h"

#include "../../MQEQGFX.h"
#include "../../SettingsFile.h"
#include "../MeshFX.h"
#include "../Particles.h"
#include "../VolumeFX.h"
#include "../Bones.h"
#include "../Wings.h"
#include "../FxMath.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace eqgfx::gpu {

static constexpr float  kTau = 6.2831853f;
static constexpr float  kPi = 3.14159265f;
static constexpr float  kReleaseTime = 2.0f;
static constexpr float  kRecallTime = 1.2f;
static constexpr float  kGrace = 1.0f;
static constexpr float  kTrailLife = 0.3f;
static constexpr size_t kTrailPoints = 48;
static constexpr size_t kMaxWaves = 6;
static constexpr float  kLeash = 400.0f;
static constexpr float  kTestTime = 8.0f;
static constexpr float  kModelScale = 2.5f;
static constexpr float  kBack = 0.55f;
static constexpr float  kRootUp = 0.62f;
static constexpr float  kClipRelease = 0.5f;
static constexpr float  kClipFight = 0.36f;
static constexpr float  kLiftDeep = -1.15f;
static constexpr const char* kSection = "Demon";

/**
 * @brief Rotation matrix for a turn about an axis (Rodrigues' formula).
 *
 * @param axis The rotation axis; it need not be unit length, and +X is used when it is degenerate
 * @param angle The rotation angle in radians
 *
 * @return glm::mat3 The rotation
 */
static glm::mat3 AxisAngle(glm::vec3 axis, float angle)
{
	const glm::vec3 unitAxis = Normalize(axis, glm::vec3(1.0f, 0.0f, 0.0f));
	const float cosine = std::cos(angle), sine = std::sin(angle), oneMinusCosine = 1.0f - cosine;
	glm::mat3 rotation(1.0f);
	rotation[0][0] = cosine + oneMinusCosine * unitAxis.x * unitAxis.x;
	rotation[1][0] = oneMinusCosine * unitAxis.x * unitAxis.y - sine * unitAxis.z;
	rotation[2][0] = oneMinusCosine * unitAxis.x * unitAxis.z + sine * unitAxis.y;
	rotation[0][1] = oneMinusCosine * unitAxis.y * unitAxis.x + sine * unitAxis.z;
	rotation[1][1] = cosine + oneMinusCosine * unitAxis.y * unitAxis.y;
	rotation[2][1] = oneMinusCosine * unitAxis.y * unitAxis.z - sine * unitAxis.x;
	rotation[0][2] = oneMinusCosine * unitAxis.z * unitAxis.x - sine * unitAxis.y;
	rotation[1][2] = oneMinusCosine * unitAxis.z * unitAxis.y + sine * unitAxis.x;
	rotation[2][2] = cosine + oneMinusCosine * unitAxis.z * unitAxis.z;
	return rotation;
}

/**
 * @brief Rotation that turns one direction part of the way toward another.
 *
 * @param from The starting direction
 * @param to The target direction
 * @param fraction The share of the full turn to apply
 * @param maxAngle The largest angle to turn, in radians
 *
 * @return glm::mat3 The rotation, or identity when the directions are parallel
 */
static glm::mat3 AimRot(glm::vec3 from, glm::vec3 to, float fraction, float maxAngle)
{
	const glm::vec3 fromUnit = Normalize(from, glm::vec3{ 0.0f, 0.0f, 1.0f }), toUnit = Normalize(to, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 turnAxis = glm::cross(fromUnit, toUnit);
	const float sineOfAngle = glm::length(turnAxis);
	if (sineOfAngle < 1.0e-5f)
		return glm::mat3(1.0f);
	const float angle = std::min(std::atan2(sineOfAngle, glm::dot(fromUnit, toUnit)) * fraction, maxAngle);
	return AxisAngle(turnAxis * (1.0f / sineOfAngle), angle);
}

static std::atomic<bool>  s_enabled{ false };
static std::atomic<float> s_scale{ 1.0f };
static std::atomic<bool>  s_cfgDirty{ false };
static std::atomic<bool>  s_testRequested{ false };
static bool               s_cfgLoaded = false;

static void LoadCfgOnce()
{
	if (s_cfgLoaded || !eqgfx::settings::Global().IsOpen())
		return;
	s_cfgLoaded = true;
	if (s_cfgDirty.load())
		return;
	s_enabled.store(eqgfx::settings::Global().GetBool(kSection, "Enabled", false));
	const float sc = eqgfx::settings::Global().GetFloat(kSection, "Scale", 1.0f);
	s_scale.store(std::isfinite(sc) ? std::clamp(sc, 0.5f, 2.0f) : 1.0f);
}

static void FlushCfg()
{
	if (!s_cfgLoaded || !eqgfx::settings::Global().IsOpen() || !s_cfgDirty.exchange(false))
		return;
	eqgfx::settings::Global().Set(kSection, "Enabled", s_enabled.load());
	eqgfx::settings::Global().Set(kSection, "Scale", s_scale.load());
}

static XorShiftRng s_rng{ 0x6C078965u };

static float Smooth01(float x)
{
	x = Clamp01(x);
	return x * x * (3.0f - 2.0f * x);
}

static float Window(float t, float a, float b)
{
	return Smooth01((t - a) / std::max(b - a, 1.0e-4f));
}

static float EaseIn(float x)
{
	x = Clamp01(x);
	return x * x;
}

static float EaseOut(float x)
{
	const float k = 1.0f - Clamp01(x);
	return 1.0f - k * k;
}

static float EaseOutBack(float x)
{
	x = Clamp01(x);
	const float c1 = 1.4f, c3 = c1 + 1.0f;
	const float k = x - 1.0f;
	return 1.0f + c3 * k * k * k + c1 * k * k;
}

static float Approach(float cur, float goal, float rate, float dt)
{
	return cur + (goal - cur) * std::min(1.0f, rate * dt);
}

static glm::vec3 ApproachV(glm::vec3 cur, glm::vec3 goal, float rate, float dt)
{
	return Lerp(cur, goal, std::min(1.0f, rate * dt));
}

static float Ground(PlayerClient* sp)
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
	return (gap >= -1.0f && gap <= h) ? sp->FloorHeight : sp->Z;
}

static float TargetRadius(PlayerClient* t)
{
	return std::clamp(BodyHeight(t) * 0.6f, 1.5f, 30.0f);
}

static PlayerClient* ValidTarget(PlayerClient* me, PlayerClient* t)
{
	if (!me || !t || t == me || t->SpawnID == me->SpawnID || t->Type == SPAWN_CORPSE)
		return nullptr;
	const float dx = t->X - me->X, dy = t->Y - me->Y;
	if (dx * dx + dy * dy > kLeash * kLeash)
		return nullptr;
	return t;
}

static int LookFor(int cls)
{
	return (cls >= 1 && cls < kDemonLooks) ? cls : 0;
}

enum BuildState : int { Build_Idle = 0, Build_Busy, Build_Ready, Build_Failed };

struct BodySlot
{
	std::atomic<int> state{ Build_Idle };
	DemonBody        body;
	int              asset = -1;
};

static BodySlot          s_bodies[kDemonLooks];
static std::thread       s_builder;
static std::atomic<bool> s_building{ false };
static std::atomic<bool> s_cancel{ false };

static void BuildBody(int look)
{
	BodySlot& s = s_bodies[look];
	const bool ok = BuildDemonBody(look, s.body, s_cancel);
	if (ok)
		s.state.store(Build_Ready, std::memory_order_release);
	else
		s.state.store(s_cancel.load() ? Build_Idle : Build_Failed, std::memory_order_release);
	s_building.store(false, std::memory_order_release);
}

static bool EnsureBody(int look)
{
	if (look < 0 || look >= kDemonLooks)
		return false;
	BodySlot& s = s_bodies[look];
	const int st = s.state.load(std::memory_order_acquire);
	if (st == Build_Ready)
		return true;
	if (st != Build_Idle)
		return false;
	bool expected = false;
	if (!s_building.compare_exchange_strong(expected, true))
		return false;
	if (s_builder.joinable())
		s_builder.join();
	s_cancel.store(false);
	s.state.store(Build_Busy, std::memory_order_release);
	s_builder = std::thread(BuildBody, look);
	return false;
}

static void StopBuilder()
{
	s_cancel.store(true);
	if (s_builder.joinable())
		s_builder.join();
	s_cancel.store(false);
	s_building.store(false);
}

enum Phase : int { Phase_Dormant = 0, Phase_Release, Phase_Fight, Phase_Recall };

enum AttackKind : int { Atk_Overhead = 0, Atk_Backhand, Atk_Slam, Atk_Lunge, Atk_Count };

enum Ease : int { Ease_InOut = 0, Ease_In, Ease_Out };

struct Key
{
	float t;
	float k;
	float o;
	float u;
	float f;
	float curl;
	float jaw;
	float lean;
	float twist;
	float pole;
	int   ease;
};

struct AttackDef
{
	const char* name;
	Key         key[3];
	bool        both;
	bool        slam;
	float       minDur;
	float       maxDur;
};

static constexpr AttackDef kAttacks[Atk_Count] = {
	{ "overhead claw",
	  { { 0.38f, 0.00f, 0.35f, 0.75f, -0.15f, 0.55f, 0.35f, 0.05f, -0.25f, 1.0f, Ease_InOut },
	    { 0.50f, 1.00f, 0.05f, 0.05f, 0.00f, 0.05f, 0.95f, 0.25f, 0.30f, 0.6f, Ease_In },
	    { 0.66f, 0.75f, -0.45f, -0.45f, 0.10f, 0.75f, 0.50f, 0.30f, 0.35f, 0.2f, Ease_Out } },
	  false, false, 0.9f, 1.4f },
	{ "backhand rake",
	  { { 0.35f, 0.35f, -0.55f, 0.10f, 0.15f, 0.50f, 0.25f, 0.10f, -0.35f, 0.3f, Ease_InOut },
	    { 0.48f, 1.00f, 0.00f, 0.00f, 0.00f, 0.10f, 0.85f, 0.20f, 0.10f, 0.2f, Ease_In },
	    { 0.64f, 0.60f, 0.75f, 0.15f, 0.15f, 0.65f, 0.45f, 0.15f, 0.40f, 0.2f, Ease_Out } },
	  false, false, 0.9f, 1.3f },
	{ "two-handed slam",
	  { { 0.45f, 0.00f, 0.15f, 0.85f, 0.05f, 0.40f, 1.00f, -0.10f, 0.00f, 1.0f, Ease_InOut },
	    { 0.56f, 1.00f, 0.12f, -0.15f, 0.00f, 0.15f, 0.80f, 0.40f, 0.00f, 0.5f, Ease_In },
	    { 0.70f, 1.00f, 0.14f, -0.30f, 0.05f, 0.70f, 0.40f, 0.45f, 0.00f, 0.3f, Ease_Out } },
	  true, true, 1.25f, 1.6f },
	{ "stabbing lunge",
	  { { 0.40f, 0.00f, 0.15f, -0.05f, -0.35f, 0.65f, 0.20f, -0.05f, -0.20f, 0.0f, Ease_InOut },
	    { 0.52f, 1.10f, 0.00f, 0.00f, 0.00f, -0.10f, 0.70f, 0.45f, 0.15f, 0.0f, Ease_In },
	    { 0.66f, 1.15f, 0.00f, -0.05f, 0.00f, 0.30f, 0.40f, 0.40f, 0.10f, 0.0f, Ease_Out } },
	  false, false, 0.9f, 1.2f },
};

struct Attack
{
	int   kind = -1;
	int   side = 1;
	float start = 0.0f;
	float dur = 1.2f;
	bool  hit = false;
};

struct DemonState
{
	int    phase = Phase_Dormant;
	int    look = 0;
	int    targetId = 0;
	float  phaseStart = 0.0f;
	float  lastEngaged = -100.0f;
	float  yaw = 0.0f;
	glm::vec3     base;
	bool   placed = false;
	float  lift = kLiftDeep;
	float  dissolve = 1.0f;
	float  lean = 0.28f;
	float  jaw = 0.0f;
	float  headUp = 0.0f;
	float  twist = 0.0f;
	float  clip = kClipRelease;
	float  fromLift = 0.0f;
	float  fromDissolve = 0.0f;
	glm::vec3     hand[2];
	float  curl[2] = { 0.3f, 0.3f };
	bool   handsSet = false;
	glm::vec3     lookDir = glm::vec3{ 0.0f, 1.0f, -0.3f };
	Attack atk;
	int    lastKind = -1;
	int    nextSide = 1;
	float  restUntil = 0.0f;
	bool   burst = false;
	bool   heaveDust = false;
	bool   roared = false;
	float  flashAt = -100.0f;
	float  embers = 0.0f;
	float  smoke = 0.0f;
	float  wisps = 0.0f;
	float  sparks = 0.0f;
};

static DemonState s_d;

namespace {
struct Pose
{
	glm::mat3 rot[kDemonBones];
	glm::vec3 pos[kDemonBones];
};
}

struct Frame
{
	glm::vec3    base;
	glm::mat3    yaw;
	float s = 1.0f;
};

static glm::vec3 ToWorld(const Frame& fr, glm::vec3 m)
{
	return fr.base + (fr.yaw * m) * fr.s;
}

static glm::vec3 ToModel(const Frame& fr, glm::vec3 w)
{
	return (glm::transpose(fr.yaw) * (w - fr.base) * (1.0f / fr.s));
}

static glm::vec3 BonePoint(const DemonBody& body, const Pose& ps, int bone, glm::vec3 bind)
{
	return ps.pos[bone] + (ps.rot[bone] * bind - glm::make_vec3(body.bones[bone].head));
}

static void Chain(const DemonBody& body, Pose& ps, int bone, const glm::mat3& local)
{
	const int par = body.bones[bone].parent;
	const glm::vec3 off = glm::make_vec3(body.bones[bone].head) - glm::make_vec3(body.bones[par].head);
	ps.rot[bone] = (ps.rot[par] * local);
	ps.pos[bone] = ps.pos[par] + (ps.rot[par] * off);
}

static void SolveArm(const DemonBody& body, Pose& ps, int side, glm::vec3 target, glm::vec3 poleHint, float stretch, float wrist, float curl)
{
	const DemonBoneDef* bn = body.bones;
	const int clav = DemonArmBone(side, DemonArm_Clav);
	const int upper = DemonArmBone(side, DemonArm_Upper);
	const int fore = DemonArmBone(side, DemonArm_Fore);
	const int hand = DemonArmBone(side, DemonArm_Hand);
	const glm::vec3 h0 = glm::make_vec3(bn[upper].head);
	const glm::vec3 e0 = glm::make_vec3(bn[fore].head);
	const glm::vec3 k0 = glm::make_vec3(bn[hand].tail);
	const float a = glm::length(e0 - h0) * stretch;
	const float b = glm::length(k0 - e0) * stretch;
	const glm::vec3 sh = ps.pos[upper];
	const glm::vec3 d = target - sh;
	const float raw = glm::length(d);
	const glm::vec3 dir = raw > 1.0e-5f ? d * (1.0f / raw) : Normalize((ps.rot[clav] * e0 - h0), glm::vec3{ 0.0f, 0.0f, 1.0f });
	const float dist = std::clamp(raw, std::fabs(a - b) + 1.0e-3f, (a + b) * 0.999f);
	const float cosA = std::clamp((a * a + dist * dist - b * b) / (2.0f * a * dist), -1.0f, 1.0f);
	const float sinA = std::sqrt(std::max(0.0f, 1.0f - cosA * cosA));
	glm::vec3 n = poleHint - dir * glm::dot(poleHint, dir);
	if (glm::length(n) < 1.0e-4f)
		n = glm::cross(dir, glm::vec3(1.0f, 0.0f, 0.0f));
	if (glm::length(n) < 1.0e-4f)
		n = glm::cross(dir, glm::vec3(0.0f, 1.0f, 0.0f));
	n = Normalize(n, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 elbow = sh + dir * (a * cosA) + n * (a * sinA);
	const glm::vec3 endp = sh + dir * dist;
	const glm::vec3 u1 = Normalize(elbow - sh, dir);
	const glm::vec3 f1 = Normalize(endp - elbow, dir);
	const glm::vec3 b1 = Normalize(glm::cross(n, dir), glm::vec3{ 0.0f, 0.0f, 1.0f });

	const glm::vec3 bdir = Normalize(k0 - h0, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 bn0 = Normalize((e0 - h0) - bdir * glm::dot(e0 - h0, bdir), glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 u0 = Normalize(e0 - h0, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 f0 = Normalize(k0 - e0, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 b0 = Normalize(glm::cross(bn0, bdir), glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::mat3 rUp = (glm::mat3(u1, b1, glm::cross(u1, b1)) * glm::transpose(glm::mat3(u0, b0, glm::cross(u0, b0))));
	const glm::mat3 rFo = (glm::mat3(f1, b1, glm::cross(f1, b1)) * glm::transpose(glm::mat3(f0, b0, glm::cross(f0, b0))));

	ps.rot[upper] = rUp;
	ps.rot[fore] = rFo;
	ps.pos[fore] = elbow;
	ps.rot[hand] = (rFo * AxisAngle(glm::make_vec3(bn[hand].curlAxis), wrist));
	ps.pos[hand] = elbow + (rFo * (glm::make_vec3(bn[hand].head) - e0) * stretch);
	for (int c = 0; c < 4; ++c)
	{
		const int c0 = DemonClawBone(side, c, 0);
		const int c1 = DemonClawBone(side, c, 1);
		const float thumb = c == 0 ? 0.6f : 1.0f;
		const float bend = (0.1f + curl * 0.95f) * thumb + 0.04f * static_cast<float>(c);
		ps.rot[c0] = (ps.rot[hand] * AxisAngle(glm::make_vec3(bn[c0].curlAxis), bend));
		ps.pos[c0] = ps.pos[hand] + (ps.rot[hand] * (glm::make_vec3(bn[c0].head) - glm::make_vec3(bn[hand].head)) * stretch);
		ps.rot[c1] = (ps.rot[c0] * AxisAngle(glm::make_vec3(bn[c1].curlAxis), 0.1f + curl * 0.85f));
		ps.pos[c1] = ps.pos[c0] + (ps.rot[c0] * glm::make_vec3(bn[c1].head) - glm::make_vec3(bn[c0].head));
	}
}

static void Skin(const DemonBody& body, const Pose& ps, const Frame& fr, std::vector<MeshVertex>& out)
{
	struct BoneMat
	{
		glm::mat3 r;
		glm::mat3 a;
		glm::vec3 c;
	};
	BoneMat bm[kDemonBones];
	for (int i = 0; i < kDemonBones; ++i)
	{
		const glm::mat3 rw = (fr.yaw * ps.rot[i]);
		bm[i].r = rw;
		bm[i].a = rw * fr.s;
		bm[i].c = fr.base + (fr.yaw * ps.pos[i] - (ps.rot[i] * glm::make_vec3(body.bones[i].head))) * fr.s;
	}
	const std::vector<eqg::Vertex>& src = body.model.vertices;
	const size_t n = src.size();
	out.resize(n);
	if (body.boneIdx.size() < n * 4 || body.boneW.size() < n * 4)
	{
		out.clear();
		return;
	}
	for (size_t v = 0; v < n; ++v)
	{
		const eqg::Vertex& sv = src[v];
		const glm::vec3 p = glm::vec3(sv.px, sv.py, sv.pz);
		const glm::vec3 nn = glm::vec3(sv.nx, sv.ny, sv.nz);
		glm::vec3 P, N;
		for (int j = 0; j < 4; ++j)
		{
			const float w = body.boneW[v * 4 + j];
			if (w <= 0.0f)
				continue;
			const BoneMat& b = bm[std::min<int>(body.boneIdx[v * 4 + j], kDemonBones - 1)];
			P = P + ((b.a * p) + b.c) * w;
			N = N + (b.r * nn) * w;
		}
		N = Normalize(N, glm::vec3{ 0.0f, 0.0f, 1.0f });
		MeshVertex& d = out[v];
		d.px = P.x;
		d.py = P.y;
		d.pz = P.z;
		d.nx = N.x;
		d.ny = N.y;
		d.nz = N.z;
		d.u = sv.u;
		d.v = sv.v;
	}
}

struct Palette
{
	float glow[3];
	float hot[3];
	float cool[3];
	float smoke[3];
	int   style;
	bool  fire;
};

static Palette PaletteFor(const DemonLook& lk)
{
	Palette p{};
	for (int c = 0; c < 3; ++c)
	{
		p.glow[c] = lk.vein[c];
		p.hot[c] = lk.veinHot[c];
		p.cool[c] = lk.vein[c] * 0.55f;
		p.smoke[c] = lk.smoke[c];
	}
	p.style = lk.style;
	p.fire = lk.fire;
	return p;
}

static void ClassParticle(const Palette& lk, glm::vec3 at, glm::vec3 push, float sz, float now, std::vector<Particle>& out)
{
	Particle p;
	CopyToArray(at, p.pos);
	p.birth = now;
	p.rot = s_rng.Range(0.0f, kTau);
	switch (lk.style)
	{
	case DemonStyle_Embers:
		p.kind = Particle_Ember;
		p.flags = ParticleFlag_Additive | ParticleFlag_Streak;
		p.vel[0] = push.x + s_rng.Range(-0.8f, 0.8f) * sz;
		p.vel[1] = push.y + s_rng.Range(-0.8f, 0.8f) * sz;
		p.vel[2] = push.z + s_rng.Range(1.5f, 3.5f) * sz;
		p.gravity = -1.2f;
		p.drag = 0.6f;
		p.size = s_rng.Range(0.05f, 0.11f) * sz;
		p.sizeEnd = p.size * 0.4f;
		p.life = s_rng.Range(0.7f, 1.5f);
		std::copy(lk.hot, lk.hot + 3, p.rgba);
		p.rgba[3] = 1.0f;
		std::copy(lk.glow, lk.glow + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		break;
	case DemonStyle_Wisps:
		p.kind = Particle_Wisp;
		p.flags = ParticleFlag_Additive;
		p.vel[0] = push.x + s_rng.Range(-0.4f, 0.4f) * sz;
		p.vel[1] = push.y + s_rng.Range(-0.4f, 0.4f) * sz;
		p.vel[2] = push.z + s_rng.Range(0.8f, 1.8f) * sz;
		p.drag = 0.4f;
		p.size = s_rng.Range(0.3f, 0.6f) * sz;
		p.sizeEnd = s_rng.Range(0.7f, 1.1f) * sz;
		p.rotVel = s_rng.Range(-1.5f, 1.5f);
		p.life = s_rng.Range(0.9f, 1.6f);
		std::copy(lk.glow, lk.glow + 3, p.rgba);
		p.rgba[3] = 0.55f;
		std::copy(lk.cool, lk.cool + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		break;
	case DemonStyle_Frost:
		p.kind = s_rng.Next() < 0.25f ? Particle_Shard : Particle_Spark;
		p.flags = ParticleFlag_Additive;
		p.vel[0] = push.x + s_rng.Range(-0.6f, 0.6f) * sz;
		p.vel[1] = push.y + s_rng.Range(-0.6f, 0.6f) * sz;
		p.vel[2] = push.z + s_rng.Range(-0.3f, 0.9f) * sz;
		p.gravity = 1.5f;
		p.drag = 1.0f;
		p.size = s_rng.Range(0.04f, 0.09f) * sz;
		p.sizeEnd = p.size * 0.2f;
		p.rotVel = s_rng.Range(-4.0f, 4.0f);
		p.life = s_rng.Range(0.6f, 1.2f);
		std::copy(lk.hot, lk.hot + 3, p.rgba);
		p.rgba[3] = 1.0f;
		std::copy(lk.glow, lk.glow + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		break;
	case DemonStyle_Shadow:
		p.kind = Particle_Smoke;
		p.flags = 0;
		p.vel[0] = push.x * 0.5f + s_rng.Range(-0.3f, 0.3f) * sz;
		p.vel[1] = push.y * 0.5f + s_rng.Range(-0.3f, 0.3f) * sz;
		p.vel[2] = push.z * 0.5f + s_rng.Range(0.4f, 1.1f) * sz;
		p.gravity = -0.2f;
		p.drag = 0.7f;
		p.size = s_rng.Range(0.5f, 0.9f) * sz;
		p.sizeEnd = s_rng.Range(1.4f, 2.2f) * sz;
		p.rotVel = s_rng.Range(-0.6f, 0.6f);
		p.life = s_rng.Range(1.2f, 2.0f);
		for (int c = 0; c < 3; ++c)
			p.rgba[c] = lk.cool[c] * 0.35f;
		p.rgba[3] = 0.5f;
		std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		break;
	default:
	{
		p.kind = Particle_Spark;
		p.flags = ParticleFlag_Additive | ParticleFlag_Streak;
		const float a = s_rng.Range(0.0f, kTau), e = s_rng.Range(-0.3f, 1.2f), sp = s_rng.Range(1.5f, 3.5f) * sz;
		p.vel[0] = push.x + std::cos(a) * std::cos(e) * sp;
		p.vel[1] = push.y + std::sin(a) * std::cos(e) * sp;
		p.vel[2] = push.z + std::sin(e) * sp;
		p.gravity = 5.0f;
		p.drag = 1.0f;
		p.size = s_rng.Range(0.03f, 0.06f) * sz;
		p.sizeEnd = p.size * 0.5f;
		p.life = s_rng.Range(0.4f, 0.8f);
		for (int c = 0; c < 3; ++c)
			p.rgba[c] = std::min(1.0f, lk.hot[c] + 0.2f);
		p.rgba[3] = 1.0f;
		std::copy(lk.glow, lk.glow + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		break;
	}
	}
	out.push_back(p);
}

static void Spark(const Palette& lk, glm::vec3 at, glm::vec3 dir, float speed, float groundZ, float sz, float now, std::vector<Particle>& out)
{
	Particle p;
	CopyToArray(at, p.pos);
	p.vel[0] = (dir.x + s_rng.Range(-0.55f, 0.55f)) * speed;
	p.vel[1] = (dir.y + s_rng.Range(-0.55f, 0.55f)) * speed;
	p.vel[2] = (dir.z + s_rng.Range(-0.55f, 0.55f)) * speed + s_rng.Range(0.5f, 3.0f) * sz;
	p.gravity = 24.0f * sz;
	p.drag = 0.9f;
	p.bounce = 0.4f;
	p.groundZ = groundZ;
	p.size = s_rng.Range(0.04f, 0.08f) * sz;
	p.sizeEnd = p.size * 0.4f;
	p.life = s_rng.Range(0.35f, 0.8f);
	p.birth = now;
	for (int c = 0; c < 3; ++c)
		p.rgba[c] = 0.55f + 0.45f * lk.hot[c];
	p.rgba[3] = 1.0f;
	std::copy(lk.glow, lk.glow + 3, p.rgbaEnd);
	p.rgbaEnd[3] = 0.0f;
	p.kind = Particle_Spark;
	p.flags = ParticleFlag_Additive | ParticleFlag_Streak | ParticleFlag_Bounce;
	out.push_back(p);
}

static void Flash(const Palette& lk, glm::vec3 at, float size, float life, float now, std::vector<Particle>& out)
{
	Particle p;
	CopyToArray(at, p.pos);
	p.size = size;
	p.sizeEnd = size * 2.2f;
	p.life = life;
	p.birth = now;
	p.rot = s_rng.Range(0.0f, kTau);
	for (int c = 0; c < 3; ++c)
		p.rgba[c] = 0.5f + 0.5f * lk.glow[c];
	p.rgba[3] = 0.9f;
	std::copy(lk.glow, lk.glow + 3, p.rgbaEnd);
	p.rgbaEnd[3] = 0.0f;
	p.kind = Particle_Wisp;
	p.flags = ParticleFlag_Additive;
	out.push_back(p);
}

static void GroundShock(const Palette& lk, glm::vec3 center, float ground, float radius, float sz, float density, float now,
	std::vector<Particle>& out)
{
	const int dust = static_cast<int>(36 * density);
	for (int i = 0; i < dust; ++i)
	{
		const float a = (static_cast<float>(i) + s_rng.Range(0.0f, 0.8f)) / static_cast<float>(std::max(dust, 1)) * kTau;
		Particle p;
		p.pos[0] = center.x + std::cos(a) * radius * 0.15f;
		p.pos[1] = center.y + std::sin(a) * radius * 0.15f;
		p.pos[2] = ground + 0.2f;
		const float sp = s_rng.Range(2.2f, 3.4f) * radius;
		p.vel[0] = std::cos(a) * sp;
		p.vel[1] = std::sin(a) * sp;
		p.vel[2] = s_rng.Range(0.2f, 0.8f) * sz;
		p.drag = 1.6f;
		p.size = s_rng.Range(0.5f, 0.8f) * sz;
		p.sizeEnd = s_rng.Range(2.0f, 3.0f) * sz;
		p.rotVel = s_rng.Range(-0.6f, 0.6f);
		p.life = s_rng.Range(1.0f, 1.6f);
		p.birth = now;
		p.groundZ = ground;
		p.rgba[0] = 0.55f;
		p.rgba[1] = 0.47f;
		p.rgba[2] = 0.38f;
		p.rgba[3] = 0.45f;
		std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		p.kind = Particle_Dust;
		out.push_back(p);
	}
	const int ring = static_cast<int>(18 * density);
	for (int i = 0; i < ring; ++i)
	{
		const float a = s_rng.Range(0.0f, kTau);
		Spark(lk, glm::vec3(center.x, center.y, ground + 0.4f), glm::vec3(std::cos(a), std::sin(a), 0.1f), s_rng.Range(2.5f, 4.0f) * radius,
			ground, sz, now, out);
	}
}

static void Impact(const Palette& lk, glm::vec3 at, glm::vec3 dir, float ground, float tR, float sz, float density, float now,
	std::vector<Particle>& out)
{
	const int sparks = static_cast<int>(22 * density);
	for (int i = 0; i < sparks; ++i)
		Spark(lk, at, glm::vec3(dir.x, dir.y, dir.z + 0.15f), s_rng.Range(7.0f, 15.0f) * sz, ground, sz, now, out);
	const int bits = static_cast<int>(12 * density);
	for (int i = 0; i < bits; ++i)
		ClassParticle(lk, at, dir * (s_rng.Range(2.0f, 5.0f) * sz), sz, now, out);
	Flash(lk, at, tR * 0.7f, 0.18f, now, out);
	s_d.flashAt = now;
}

struct TrailPt
{
	glm::vec3    p;
	float t = 0.0f;
};

struct Trail
{
	std::vector<TrailPt> pts;
	float                rgb[3] = { 1, 1, 1 };
	float                hot[3] = { 1, 1, 1 };
	float                width = 0.5f;
};

static Trail s_trails[8];

struct Wave
{
	glm::vec3    from;
	glm::vec3    to;
	float ground = 0.0f;
	float start = 0.0f;
	float dur = 0.2f;
	float width = 0.5f;
	float tR = 2.0f;
	float sz = 1.0f;
};

static std::vector<Wave> s_waves;

static void PushSeg(glm::vec3 a, glm::vec3 b, float width, const float rgb[3], float alpha, std::vector<FxInstance>& out)
{
	FxInstance ix = {};
	ix.form = FxForm_Segment;
	ix.segments = 1;
	ix.speed = 1.0f;
	ix.flags = FxFlag_Additive;
	CopyToArray(a, ix.pos);
	CopyToArray(b, ix.pos2);
	ix.width = width;
	std::copy(rgb, rgb + 3, ix.rgba);
	ix.rgba[3] = alpha;
	out.push_back(ix);
}

static void EmitTrails(float now, std::vector<FxInstance>& out)
{
	for (Trail& tr : s_trails)
	{
		std::erase_if(tr.pts, [now](const TrailPt& p) { return now - p.t > kTrailLife; });
		if (tr.pts.size() < 2)
			continue;
		const size_t segs = tr.pts.size() - 1;
		if (out.size() + segs * 2 > kMaxInstances)
			return;
		for (size_t i = 0; i < segs; ++i)
		{
			const TrailPt& a = tr.pts[i];
			const TrailPt& b = tr.pts[i + 1];
			if (glm::length(b.p - a.p) < 1.0e-4f)
				continue;
			const float age = now - 0.5f * (a.t + b.t);
			const float fade = 1.0f - Smooth01(age / kTrailLife);
			if (fade <= 0.01f)
				continue;
			const float rel = static_cast<float>(i + 1) / static_cast<float>(segs);
			const float taper = 0.35f + 0.65f * rel;
			PushSeg(a.p, b.p, tr.width * taper, tr.rgb, 0.5f * fade, out);
			PushSeg(a.p, b.p, tr.width * 0.3f * taper, tr.hot, fade, out);
		}
	}
}

static void EmitWaves(const Palette& lk, float now, float density, std::vector<FxInstance>& out, std::vector<Particle>& spawn)
{
	for (size_t w = 0; w < s_waves.size();)
	{
		const Wave& wv = s_waves[w];
		const float p = (now - wv.start) / std::max(wv.dur, 0.01f);
		const glm::vec3 dir = Normalize(wv.to - wv.from, glm::vec3(0.0f, 1.0f, 0.0f));
		if (p >= 1.0f)
		{
			Impact(lk, wv.to, dir, wv.ground, wv.tR, wv.sz, density, now, spawn);
			s_waves.erase(s_waves.begin() + static_cast<std::ptrdiff_t>(w));
			continue;
		}
		++w;
		if (p < 0.0f || out.size() + 32 > kMaxInstances)
			continue;
		const glm::vec3 c = Lerp(wv.from, wv.to, p);
		const glm::vec3 side = Normalize(glm::vec3(dir.y, -dir.x, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		const glm::vec3 up = Normalize(glm::cross(side, dir), glm::vec3{ 0.0f, 0.0f, 1.0f });
		const float r = wv.width * (2.5f + 1.5f * p);
		glm::vec3 prev;
		for (int i = 0; i <= 12; ++i)
		{
			const float th = (static_cast<float>(i) / 12.0f * 2.0f - 1.0f) * 1.2f;
			const glm::vec3 q = c + side * (std::sin(th) * r) + up * (std::sin(th * 0.5f) * r * 0.25f)
				- dir * ((1.0f - std::cos(th)) * r * 0.45f);
			if (i > 0)
			{
				const float taper = 0.35f + 0.65f * std::cos(th * 0.9f);
				PushSeg(prev, q, wv.width * taper, lk.glow, 0.55f, out);
				PushSeg(prev, q, wv.width * 0.3f * taper, lk.hot, 1.0f, out);
			}
			prev = q;
		}
	}
}

namespace {
struct FrameDraw
{
	std::vector<MeshVertex> verts;
	MeshDraw                draw;
	int                     look = -1;
};
}

static std::mutex  s_frameMutex;
static FrameDraw   s_frame;
static FrameDraw   s_build;

static std::mutex  s_statusMutex;
static std::string s_status = "inner demon dormant";
static int         s_statusKey = -1;

static float s_lastPulse = -1.0f;
static float s_testUntil = -1.0f;

static void Publish()
{
	std::scoped_lock lock(s_frameMutex);
	std::swap(s_frame, s_build);
}

static const char* PhaseName(int phase)
{
	switch (phase)
	{
	case Phase_Release: return "tearing free";
	case Phase_Fight:   return "fighting";
	case Phase_Recall:  return "recalling";
	default:            return "dormant";
	}
}

static void UpdateStatus(int wantLook)
{
	const int look = s_d.phase != Phase_Dormant ? s_d.look : wantLook;
	const int st = (look >= 0 && look < kDemonLooks) ? s_bodies[look].state.load(std::memory_order_acquire) : Build_Idle;
	const int atk = s_d.phase == Phase_Fight ? s_d.atk.kind + 1 : 0;
	const int key = ((s_d.phase * 8 + atk) * 32 + (look + 1)) * 8 + st + (s_enabled.load() ? 0 : 1 << 20);
	if (key == s_statusKey)
		return;
	s_statusKey = key;
	std::string text = std::string("inner demon ") + (s_enabled.load() ? PhaseName(s_d.phase) : "off");
	if (atk > 0)
		text += std::string(" (") + kAttacks[atk - 1].name + ")";
	if (look >= 0 && look < kDemonLooks)
	{
		const BodySlot& slot = s_bodies[look];
		text += " | ";
		text += DemonLookFor(look).name;
		switch (st)
		{
		case Build_Busy:
			text += " forming";
			break;
		case Build_Ready:
		{
			char buf[160];
			std::snprintf(buf, sizeof(buf), " ready (%d triangles, %zu vertices, voxel %.4f, %d pass%s, %.0f ms)",
				slot.body.triangles, slot.body.model.vertices.size(), slot.body.cell, slot.body.passes,
				slot.body.passes == 1 ? "" : "es", slot.body.buildMs);
			text += buf;
			break;
		}
		case Build_Failed:
			text += " failed: " + slot.body.error;
			break;
		default:
			text += " not formed";
			break;
		}
	}
	std::scoped_lock lock(s_statusMutex);
	s_status = std::move(text);
}

static void ResetState()
{
	s_d.phase = Phase_Dormant;
	s_d.atk = Attack{};
	s_d.targetId = 0;
	s_d.placed = false;
	s_d.handsSet = false;
	s_waves.clear();
}

static void BeginRelease(int look, float yaw, float now)
{
	s_d.phase = Phase_Release;
	s_d.phaseStart = now;
	s_d.look = look;
	s_d.yaw = yaw;
	s_d.placed = false;
	s_d.lift = kLiftDeep;
	s_d.dissolve = 1.0f;
	s_d.lean = 0.28f;
	s_d.jaw = 0.0f;
	s_d.headUp = 0.0f;
	s_d.twist = 0.0f;
	s_d.clip = kClipRelease;
	s_d.atk = Attack{};
	s_d.burst = false;
	s_d.heaveDust = false;
	s_d.roared = false;
	s_d.handsSet = false;
	s_d.lookDir = glm::vec3(0.0f, 1.0f, -0.3f);
}

static void BeginRecall(float now)
{
	s_d.phase = Phase_Recall;
	s_d.phaseStart = now;
	s_d.fromLift = s_d.lift;
	s_d.fromDissolve = s_d.dissolve;
	s_d.atk = Attack{};
	s_d.roared = false;
}

static void StartAttack(float now)
{
	int kind = std::min(static_cast<int>(s_rng.Next() * static_cast<float>(Atk_Count)), Atk_Count - 1);
	if (kind == s_d.lastKind)
		kind = (kind + 1 + static_cast<int>(s_rng.Next() * 2.0f)) % Atk_Count;
	const AttackDef& def = kAttacks[kind];
	s_d.lastKind = kind;
	s_d.atk.kind = kind;
	s_d.atk.side = s_d.nextSide;
	s_d.nextSide ^= 1;
	s_d.atk.start = now;
	s_d.atk.dur = s_rng.Range(def.minDur, def.maxDur);
	s_d.atk.hit = false;
}

static float EaseBy(int ease, float x)
{
	switch (ease)
	{
	case Ease_In:  return EaseIn(x);
	case Ease_Out: return EaseOut(x);
	default:       return Smooth01(x);
	}
}

static glm::vec3 CatRom(glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, float t)
{
	const float t2 = t * t, t3 = t2 * t;
	return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2
		+ (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
}

struct KeyScalars
{
	float k = 0.0f;
	float curl = 0.35f;
	float jaw = 0.0f;
	float lean = 0.0f;
	float twist = 0.0f;
	float pole = 0.0f;
};

static void KeySegment(const AttackDef& def, float u, int& seg, float& e)
{
	const float tt[5] = { 0.0f, def.key[0].t, def.key[1].t, def.key[2].t, 1.0f };
	seg = 0;
	for (int s = 0; s < 4; ++s)
		if (u >= tt[s])
			seg = s;
	const float local = (u - tt[seg]) / std::max(tt[seg + 1] - tt[seg], 1.0e-4f);
	e = EaseBy(seg < 3 ? def.key[seg].ease : Ease_InOut, local);
}

static KeyScalars KeyValues(const AttackDef& def, int seg, float e, float idleCurl)
{
	KeyScalars v[5];
	v[0].curl = idleCurl;
	v[4].curl = idleCurl;
	for (int i = 0; i < 3; ++i)
	{
		const Key& k = def.key[i];
		v[i + 1].k = k.k;
		v[i + 1].curl = k.curl;
		v[i + 1].jaw = k.jaw;
		v[i + 1].lean = k.lean;
		v[i + 1].twist = k.twist;
		v[i + 1].pole = k.pole;
	}
	const KeyScalars& a = v[seg];
	const KeyScalars& b = v[seg + 1];
	KeyScalars r;
	r.k = a.k + (b.k - a.k) * e;
	r.curl = a.curl + (b.curl - a.curl) * e;
	r.jaw = a.jaw + (b.jaw - a.jaw) * e;
	r.lean = a.lean + (b.lean - a.lean) * e;
	r.twist = a.twist + (b.twist - a.twist) * e;
	r.pole = a.pole + (b.pole - a.pole) * e;
	return r;
}

static glm::vec3 KeyPosition(const AttackDef& def, int seg, float e, glm::vec3 idle, glm::vec3 sh, glm::vec3 aim, glm::vec3 lat, glm::vec3 fwd, float armLen)
{
	const glm::vec3 up = glm::vec3(0.0f, 0.0f, 1.0f);
	glm::vec3 p[5];
	p[0] = idle;
	p[4] = idle;
	for (int i = 0; i < 3; ++i)
	{
		const Key& k = def.key[i];
		p[i + 1] = sh + (aim - sh) * k.k + (lat * k.o + up * k.u + fwd * k.f) * armLen;
	}
	return CatRom(p[std::max(seg - 1, 0)], p[seg], p[seg + 1], p[std::min(seg + 2, 4)], e);
}

struct Pillar
{
	glm::vec3    at;
	float top = 40.0f;
	float start = 0.0f;
	float width = 1.0f;
	float rgb[3] = { 1, 1, 1 };
	float hot[3] = { 1, 1, 1 };
};

static std::vector<Pillar>       s_pillars;
static std::vector<Particle>     s_spawn;
static std::vector<BoneChain>    s_wingChains;

static float WrapAngle(float a)
{
	return std::remainder(a, kTau);
}

static float YawToward(glm::vec3 from, glm::vec3 to)
{
	const glm::vec3 d = to - from;
	if (d.x * d.x + d.y * d.y < 1.0e-6f)
		return s_d.yaw;
	return std::atan2(-d.x, d.y);
}

static glm::vec3 Up()
{
	return glm::vec3(0.0f, 0.0f, 1.0f);
}

static glm::vec3 HammerBind(const DemonBody& body)
{
	const DemonBoneDef* bn = body.bones;
	const int fore = DemonArmBone(1, DemonArm_Fore);
	const int hand = DemonArmBone(1, DemonArm_Hand);
	const glm::vec3 wr = glm::make_vec3(bn[fore].tail);
	const glm::vec3 kn = glm::make_vec3(bn[hand].tail);
	const glm::vec3 hd = Normalize(kn - wr, glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 lat = Normalize(glm::cross(hd, Up()), glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 palm = Normalize(glm::cross(hd, lat), glm::vec3{ 0.0f, 0.0f, 1.0f });
	const glm::vec3 grip = (wr + kn) * 0.5f + palm * 0.045f;
	return grip + Normalize(lat * -1.0f + hd * 0.15f, glm::vec3{ 0.0f, 0.0f, 1.0f }) * 0.62f;
}

static glm::vec3 ClawTipBind(const DemonBody& body, int side, int claw)
{
	return glm::make_vec3(body.bones[DemonClawBone(side, claw, 1)].tail);
}

static void PushPillars(float now, std::vector<FxInstance>& out)
{
	for (size_t i = 0; i < s_pillars.size();)
	{
		const Pillar& p = s_pillars[i];
		const float age = now - p.start;
		if (age > 0.9f)
		{
			s_pillars.erase(s_pillars.begin() + static_cast<std::ptrdiff_t>(i));
			continue;
		}
		++i;
		if (out.size() + 4 > kMaxInstances)
			continue;
		const float a = age < 0.08f ? age / 0.08f : std::max(0.0f, 1.0f - (age - 0.08f) / 0.82f);
		const glm::vec3 top = p.at + Up() * p.top;
		PushSeg(top, p.at, p.width * (1.0f + age * 1.5f), p.rgb, 0.45f * a, out);
		PushSeg(top, p.at, p.width * 0.25f, p.hot, a, out);
	}
}

static void PushHalo(glm::vec3 center, glm::vec3 side, float radius, const Palette& pal, float alpha, float now, std::vector<FxInstance>& out)
{
	constexpr int kSegs = 40;
	if (out.size() + kSegs * 2 + 16 > kMaxInstances || alpha <= 0.01f)
		return;
	const glm::vec3 up = Up();
	glm::vec3 prev = center + side * radius;
	for (int i = 1; i <= kSegs; ++i)
	{
		const float a = static_cast<float>(i) / static_cast<float>(kSegs) * kTau;
		const glm::vec3 cur = center + side * (std::cos(a) * radius) + up * (std::sin(a) * radius);
		PushSeg(prev, cur, radius * 0.16f, pal.glow, 0.35f * alpha, out);
		PushSeg(prev, cur, radius * 0.045f, pal.hot, alpha, out);
		prev = cur;
	}
	for (int r = 0; r < 8; ++r)
	{
		const float a = static_cast<float>(r) / 8.0f * kTau + now * 0.25f;
		const float flick = 0.55f + 0.45f * std::sin(now * 5.0f + static_cast<float>(r) * 1.7f);
		const glm::vec3 dir = side * std::cos(a) + up * std::sin(a);
		PushSeg(center + dir * (radius * 1.08f), center + dir * (radius * (1.55f + 0.25f * flick)), radius * 0.05f, pal.hot,
			0.45f * alpha * flick, out);
	}
}

static void Wisp(const Palette& pal, glm::vec3 from, glm::vec3 to, float sz, float now)
{
	Particle p;
	CopyToArray(from, p.pos);
	p.life = s_rng.Range(0.5f, 0.9f);
	const glm::vec3 v = (to - from) * (1.0f / p.life);
	CopyToArray(v + glm::vec3(s_rng.Range(-0.5f, 0.5f), s_rng.Range(-0.5f, 0.5f), s_rng.Range(-0.5f, 0.5f)) * sz, p.vel);
	p.size = s_rng.Range(0.25f, 0.5f) * sz;
	p.sizeEnd = p.size * 0.3f;
	p.rot = s_rng.Range(0.0f, kTau);
	p.rotVel = s_rng.Range(-3.0f, 3.0f);
	p.birth = now;
	std::copy(pal.hot, pal.hot + 3, p.rgba);
	p.rgba[3] = 0.8f;
	std::copy(pal.glow, pal.glow + 3, p.rgbaEnd);
	p.rgbaEnd[3] = 0.0f;
	p.kind = Particle_Wisp;
	p.flags = ParticleFlag_Additive;
	s_spawn.push_back(p);
}

static void SubmitVolumeAt(glm::vec3 at, float radius, float height, const Palette& pal, bool fire, float intensity, float seed)
{
	if (intensity <= 0.02f || !RealFormsFireAvailable())
		return;
	VolumeDesc d;
	CopyToArray(at, d.pos);
	d.radius = radius;
	d.height = height;
	d.intensity = intensity;
	d.kind = fire ? Volume_Fire : Volume_Plasma;
	std::copy(pal.hot, pal.hot + 3, d.rgbaHot);
	d.rgbaHot[3] = 1.0f;
	std::copy(pal.glow, pal.glow + 3, d.rgbaCool);
	d.rgbaCool[3] = 1.0f;
	d.seed = seed;
	SubmitVolume(d);
}

static void PoseBody(const DemonBody& body, Pose& ps, float lean, float twist, float headPitch, float headYaw, float jaw)
{
	for (int i = 0; i < kDemonBones; ++i)
	{
		ps.rot[i] = glm::mat3(1.0f);
		ps.pos[i] = glm::make_vec3(body.bones[i].head);
	}
	const glm::vec3 xAxis = glm::vec3(1.0f, 0.0f, 0.0f);
	ps.rot[DemonBone_Root] = (AxisAngle(Up(), twist * 0.4f) * AxisAngle(xAxis, -lean * 0.45f));
	Chain(body, ps, DemonBone_Spine, (AxisAngle(Up(), twist * 0.3f) * AxisAngle(xAxis, -lean * 0.35f)));
	Chain(body, ps, DemonBone_Chest, (AxisAngle(Up(), twist * 0.3f) * AxisAngle(xAxis, -lean * 0.25f)));
	Chain(body, ps, DemonBone_Neck, (AxisAngle(Up(), headYaw * 0.4f) * AxisAngle(xAxis, -headPitch * 0.4f)));
	Chain(body, ps, DemonBone_Head, (AxisAngle(Up(), headYaw * 0.6f) * AxisAngle(xAxis, -headPitch * 0.6f)));
	Chain(body, ps, DemonBone_Jaw, AxisAngle(glm::make_vec3(body.bones[DemonBone_Jaw].curlAxis), jaw * 0.55f));
	for (int side = 0; side < 2; ++side)
	{
		const int clav = DemonArmBone(side, DemonArm_Clav);
		const int upper = DemonArmBone(side, DemonArm_Upper);
		Chain(body, ps, clav, glm::mat3(1.0f));
		Chain(body, ps, upper, glm::mat3(1.0f));
	}
}

static void ArmTo(const DemonBody& body, Pose& ps, int side, glm::vec3 target, float poleUp, float curl)
{
	const float sg = side == 0 ? -1.0f : 1.0f;
	const glm::vec3 pole = Normalize(glm::vec3(sg, -0.55f, -0.55f + poleUp * 1.4f), glm::vec3{ 0.0f, 0.0f, 1.0f });
	SolveArm(body, ps, side, target, pole, 1.0f, -0.15f + curl * 0.35f, curl);
}

static float ArmLength(const DemonBody& body, int side)
{
	const DemonBoneDef* bn = body.bones;
	const glm::vec3 h0 = glm::make_vec3(bn[DemonArmBone(side, DemonArm_Upper)].head);
	const glm::vec3 e0 = glm::make_vec3(bn[DemonArmBone(side, DemonArm_Fore)].head);
	const glm::vec3 k0 = glm::make_vec3(bn[DemonArmBone(side, DemonArm_Hand)].tail);
	return glm::length(e0 - h0) + glm::length(k0 - e0);
}

static glm::vec3 IdleHand(const DemonBody& body, const Pose& ps, int side, float now)
{
	const float sg = side == 0 ? -1.0f : 1.0f;
	const glm::vec3 sh = ps.pos[DemonArmBone(side, DemonArm_Upper)];
	const float br = std::sin(now * 1.6f + static_cast<float>(side) * 1.3f);
	return sh + glm::vec3(sg * (0.14f + 0.02f * br), 0.30f + 0.03f * br, -0.40f + 0.03f * std::sin(now * 1.1f + sg));
}

static void Engage(PlayerClient* me, float now, bool& engaged, PlayerClient*& target)
{
	target = nullptr;
	engaged = false;
	const bool attacking = pEverQuestInfo && (pEverQuestInfo->bAutoAttack || pEverQuestInfo->bAutoRangeAttack);
	const bool testing = now < s_testUntil;
	if (!attacking && !testing)
		return;
	target = ValidTarget(me, pTarget.get());
	engaged = target != nullptr;
}

static void Pulse(std::vector<FxInstance>& out)
{
	const float now = FxClockNow();
	const float dt = s_lastPulse < 0.0f ? 0.0f : std::clamp(now - s_lastPulse, 0.0f, 0.1f);
	s_lastPulse = now;
	LoadCfgOnce();
	FlushCfg();

	s_build.verts.clear();
	s_build.look = -1;
	s_wingChains.clear();

	PlayerClient* me = pLocalPlayer.get();
	const float density = EffectDensity();
	if (s_testRequested.exchange(false))
		s_testUntil = now + kTestTime;
	if (!me || !s_enabled.load() || density <= 0.0f)
	{
		if (s_d.phase != Phase_Dormant)
			ResetState();
		UpdateStatus(LookFor(me ? me->GetClass() : 0));
		Publish();
		return;
	}

	const int wantLook = LookFor(me->GetClass());
	const bool ready = EnsureBody(wantLook);
	bool engaged = false;
	PlayerClient* target = nullptr;
	Engage(me, now, engaged, target);
	if (engaged)
	{
		s_d.lastEngaged = now;
		s_d.targetId = static_cast<int>(target->SpawnID);
	}
	else if (s_d.targetId)
	{
		PlayerClient* last = GetSpawnByID(static_cast<uint32_t>(s_d.targetId));
		target = ValidTarget(me, last);
	}

	switch (s_d.phase)
	{
	case Phase_Dormant:
		if (engaged && ready)
			BeginRelease(wantLook, YawToward(glm::vec3(me->X, me->Y, me->Z), glm::vec3(target->X, target->Y, target->Z)), now);
		break;
	case Phase_Release:
		if (now - s_d.phaseStart >= kReleaseTime)
		{
			s_d.phase = Phase_Fight;
			s_d.phaseStart = now;
			s_d.restUntil = now + 0.2f;
		}
		break;
	case Phase_Fight:
		if (now - s_d.lastEngaged > kGrace || !target)
			BeginRecall(now);
		break;
	case Phase_Recall:
		if (engaged)
		{
			s_d.phase = Phase_Fight;
			s_d.phaseStart = now;
			s_d.restUntil = now + 0.3f;
		}
		else if (now - s_d.phaseStart >= kRecallTime)
			ResetState();
		break;
	default:
		break;
	}
	UpdateStatus(wantLook);

	if (s_d.phase == Phase_Dormant || s_bodies[s_d.look].state.load(std::memory_order_acquire) != Build_Ready)
	{
		EmitTrails(now, out);
		PushPillars(now, out);
		Publish();
		if (!s_spawn.empty())
		{
			SummonsSpawnParticles(s_spawn);
			s_spawn.clear();
		}
		return;
	}

	const DemonBody& body = s_bodies[s_d.look].body;
	const DemonLook& lk = DemonLookFor(s_d.look);
	const Palette pal = PaletteFor(lk);
	const bool divine = lk.divine;
	const float H = BodyHeight(me);
	const float s = H * kModelScale * std::clamp(s_scale.load(), 0.5f, 2.0f);
	const float sz = s / 15.0f;
	const float ground = Ground(me);
	const glm::vec3 mePos = glm::vec3(me->X, me->Y, ground);
	const glm::vec3 meChest = glm::vec3(me->X, me->Y, ground + H * 0.62f);
	const float t = now - s_d.phaseStart;

	glm::vec3 tChest = meChest + glm::vec3(0.0f, s * 0.6f, 0.0f);
	float tGround = ground;
	float tR = 2.0f;
	if (target)
	{
		tGround = Ground(target);
		tChest = glm::vec3(target->X, target->Y, tGround + BodyHeight(target) * 0.62f);
		tR = TargetRadius(target);
		const float goal = YawToward(mePos, tChest);
		const float diff = WrapAngle(goal - s_d.yaw);
		s_d.yaw = WrapAngle(s_d.yaw + diff * std::min(1.0f, 4.0f * dt));
	}

	float lift = 0.0f, dissolve = 0.0f, clipH = kClipFight;
	float lean = 0.18f + 0.03f * std::sin(now * 1.2f);
	float jaw = 0.06f + 0.04f * std::sin(now * 1.6f);
	float twist = 0.0f, headUp = 0.0f;
	if (s_d.phase == Phase_Release)
	{
		lift = kLiftDeep + (0.0f - kLiftDeep) * EaseOutBack(Window(t, 0.35f, 1.65f));
		dissolve = 1.0f - Window(t, 0.30f, 1.20f);
		clipH = kClipRelease + (kClipFight - kClipRelease) * Window(t, 1.2f, 2.0f);
		const float roar = Window(t, 1.25f, 1.45f) * (1.0f - Window(t, 1.75f, 2.0f));
		lean = 0.32f * (1.0f - Window(t, 0.8f, 1.3f)) - 0.32f * roar + 0.18f * Window(t, 1.7f, 2.0f);
		jaw = 0.2f + 0.8f * roar;
		headUp = 0.55f * roar;
	}
	else if (s_d.phase == Phase_Recall)
	{
		const float k = Clamp01(t / kRecallTime);
		lift = s_d.fromLift + (kLiftDeep * 0.75f - s_d.fromLift) * EaseIn(k);
		dissolve = s_d.fromDissolve + (1.0f - s_d.fromDissolve) * Window(t, 0.15f, 1.0f);
		jaw = 0.7f * (1.0f - Window(t, 0.0f, 0.5f));
		headUp = 0.4f * (1.0f - Window(t, 0.0f, 0.6f));
	}
	else
	{
		lift = Approach(s_d.lift, 0.0f, 3.0f, dt);
		dissolve = Approach(s_d.dissolve, 0.0f, 4.0f, dt);
	}
	s_d.lift = lift;
	s_d.dissolve = dissolve;

	Frame fr;
	fr.yaw = AxisAngle(Up(), s_d.yaw);
	fr.s = s;
	const glm::vec3 fwdW = (fr.yaw * glm::vec3(0.0f, 1.0f, 0.0f));
	const glm::vec3 sideW = (fr.yaw * glm::vec3(1.0f, 0.0f, 0.0f));
	fr.base = mePos - fwdW * (kBack * H) + Up() * (kRootUp * H + lift * s);

	const glm::vec3 aimModel = ToModel(fr, tChest);
	const glm::vec3 headBind = glm::make_vec3(body.bones[DemonBone_Head].head);
	const glm::vec3 toT = aimModel - headBind;
	const float pitch = std::atan2(-toT.z, std::max(0.05f, std::sqrt(toT.x * toT.x + toT.y * toT.y)));
	const float hyaw = std::clamp(std::atan2(-toT.x, std::max(0.05f, toT.y)), -0.5f, 0.5f);

	float curls[2] = { 0.35f, 0.35f };
	glm::vec3 handTarget[2];
	float poleUp[2] = { 0.0f, 0.0f };
	int atkSide = -1;
	bool strikeWindow = false;
	const AttackDef* def = nullptr;
	float atkU = 0.0f;

	Pose ps;
	PoseBody(body, ps, lean, twist, pitch * 0.5f - headUp, hyaw, jaw);
	for (int side = 0; side < 2; ++side)
		handTarget[side] = IdleHand(body, ps, side, now);

	if (s_d.phase == Phase_Release)
	{
		const float grip = 1.0f - Window(t, 0.75f, 1.35f);
		for (int side = 0; side < 2; ++side)
		{
			const float sg = side == 0 ? -1.0f : 1.0f;
			const glm::vec3 gripW = meChest - Up() * (H * 0.1f) + sideW * (sg * H * 0.55f) + fwdW * (H * 0.15f);
			const glm::vec3 gm = ToModel(fr, gripW);
			handTarget[side] = Lerp(handTarget[side], gm, grip);
			curls[side] = 0.35f + 0.55f * grip;
			poleUp[side] = 0.6f * grip;
		}
	}
	else if (s_d.phase == Phase_Fight && target)
	{
		if (s_d.atk.kind < 0 && now >= s_d.restUntil)
		{
			StartAttack(now);
			if (divine)
			{
				s_d.atk.side = 1;
				if (s_d.atk.kind == Atk_Lunge)
					s_d.atk.kind = Atk_Overhead;
			}
		}
		if (s_d.atk.kind >= 0)
		{
			def = &kAttacks[s_d.atk.kind];
			atkU = (now - s_d.atk.start) / std::max(s_d.atk.dur, 0.1f);
			if (atkU >= 1.0f)
			{
				s_d.atk.kind = -1;
				s_d.restUntil = now + s_rng.Range(0.6f, 1.4f);
				def = nullptr;
			}
		}
		if (def)
		{
			int seg = 0;
			float e = 0.0f;
			KeySegment(*def, atkU, seg, e);
			const KeyScalars kv = KeyValues(*def, seg, e, 0.35f);
			const float sgA = s_d.atk.side == 0 ? -1.0f : 1.0f;
			lean += kv.lean;
			twist = kv.twist * sgA;
			jaw = std::max(jaw, kv.jaw);
			PoseBody(body, ps, lean, twist, pitch * 0.5f, hyaw, jaw);
			for (int side = 0; side < 2; ++side)
			{
				const bool active = def->both || side == s_d.atk.side;
				handTarget[side] = IdleHand(body, ps, side, now);
				if (!active)
				{
					handTarget[side] = handTarget[side] + glm::vec3(0.0f, -0.05f, 0.12f);
					continue;
				}
				const float sg = side == 0 ? -1.0f : 1.0f;
				const glm::vec3 sh = ps.pos[DemonArmBone(side, DemonArm_Upper)];
				const float reach = ArmLength(body, side) * 0.98f;
				glm::vec3 aim = aimModel;
				if (glm::length(aim - sh) > reach)
					aim = sh + Normalize(aim - sh, glm::vec3{ 0.0f, 0.0f, 1.0f }) * reach;
				handTarget[side] = KeyPosition(*def, seg, e, handTarget[side], sh, aim, glm::vec3(sg, 0.0f, 0.0f),
					glm::vec3(0.0f, 1.0f, 0.0f), reach);
				curls[side] = kv.curl;
				poleUp[side] = kv.pole;
			}
			atkSide = s_d.atk.side;
			strikeWindow = atkU >= def->key[0].t && atkU <= def->key[2].t;
		}
	}

	for (int side = 0; side < 2; ++side)
	{
		if (!s_d.handsSet)
			s_d.hand[side] = handTarget[side];
		s_d.hand[side] = ApproachV(s_d.hand[side], handTarget[side], def ? 40.0f : 8.0f, dt);
		s_d.curl[side] = Approach(s_d.curl[side], curls[side], 10.0f, dt);
		ArmTo(body, ps, side, s_d.hand[side], poleUp[side], s_d.curl[side]);
	}
	s_d.handsSet = true;

	if (def && !s_d.atk.hit && atkU >= def->key[1].t)
	{
		s_d.atk.hit = true;
		const int side = atkSide >= 0 ? atkSide : 1;
		const glm::vec3 handW = ToWorld(fr, BonePoint(body, ps, DemonArmBone(side, DemonArm_Hand),
			glm::make_vec3(body.bones[DemonArmBone(side, DemonArm_Hand)].tail)));
		const glm::vec3 dir = Normalize(tChest - handW, fwdW);
		if (glm::length(tChest - handW) > tR + s * 0.15f && s_waves.size() < kMaxWaves)
		{
			Wave w;
			w.from = handW;
			w.to = tChest;
			w.ground = tGround;
			w.start = now;
			w.dur = std::clamp(glm::length(tChest - handW) / (60.0f * sz), 0.08f, 0.35f);
			w.width = 0.03f * s;
			w.tR = tR;
			w.sz = sz;
			s_waves.push_back(w);
		}
		else
			Impact(pal, tChest, dir, tGround, tR, sz, density, now, s_spawn);
		if (def->slam)
			GroundShock(pal, glm::vec3(tChest.x, tChest.y, tGround), tGround, tR * 1.6f, sz, density, now, s_spawn);
		if (divine)
		{
			Pillar p;
			p.at = glm::vec3(tChest.x, tChest.y, tGround);
			p.top = std::max(40.0f, s * 2.5f);
			p.start = now;
			p.width = tR * 0.9f;
			std::copy(pal.glow, pal.glow + 3, p.rgb);
			std::copy(pal.hot, pal.hot + 3, p.hot);
			s_pillars.push_back(p);
			GroundShock(pal, glm::vec3(tChest.x, tChest.y, tGround), tGround, tR * 2.0f, sz, density, now, s_spawn);
		}
	}

	if (strikeWindow && atkSide >= 0)
	{
		const int sides[2] = { atkSide, def && def->both ? 1 - atkSide : -1 };
		for (int k = 0; k < 2; ++k)
		{
			const int side = sides[k];
			if (side < 0)
				continue;
			if (divine && side == 1)
			{
				Trail& tr = s_trails[0];
				tr.width = 0.05f * s;
				std::copy(pal.glow, pal.glow + 3, tr.rgb);
				std::copy(pal.hot, pal.hot + 3, tr.hot);
				tr.pts.push_back({ ToWorld(fr, BonePoint(body, ps, DemonArmBone(1, DemonArm_Hand), HammerBind(body))), now });
				continue;
			}
			for (int c = 1; c < 4; ++c)
			{
				Trail& tr = s_trails[side * 4 + c];
				tr.width = 0.018f * s;
				std::copy(pal.glow, pal.glow + 3, tr.rgb);
				std::copy(pal.hot, pal.hot + 3, tr.hot);
				if (tr.pts.size() < kTrailPoints)
					tr.pts.push_back({ ToWorld(fr, BonePoint(body, ps, DemonClawBone(side, c, 1), ClawTipBind(body, side, c))), now });
			}
		}
	}

	EmitTrails(now, out);
	EmitWaves(pal, now, density, out, s_spawn);
	PushPillars(now, out);

	const float shown = 1.0f - dissolve;
	const glm::vec3 headW = ToWorld(fr, BonePoint(body, ps, DemonBone_Head, headBind));
	for (int side = 0; side < 2; ++side)
	{
		const glm::vec3 eyeW = ToWorld(fr, BonePoint(body, ps, DemonBone_Head, glm::make_vec3(body.eye[side])));
		if (!divine)
			SubmitVolumeAt(eyeW, 0.018f * s, 0.03f * s, pal, false, 0.9f * shown, static_cast<float>(side) * 13.0f);
	}
	const glm::vec3 chestW = ToWorld(fr, BonePoint(body, ps, DemonBone_Chest, glm::make_vec3(body.chestCrack)));
	SubmitVolumeAt(chestW, 0.045f * s, 0.10f * s, pal, pal.fire, 0.8f * shown, 7.0f);
	if (pal.fire)
	{
		const int hand = DemonArmBone(1, DemonArm_Hand);
		SubmitVolumeAt(ToWorld(fr, BonePoint(body, ps, hand, glm::make_vec3(body.bones[hand].tail))), 0.04f * s, 0.09f * s, pal, true,
			0.75f * shown, 3.0f);
	}

	if (divine)
	{
		const glm::vec3 backW = fwdW * -1.0f;
		PushHalo(headW + Up() * (0.10f * s) + backW * (0.07f * s), sideW, 0.17f * s, pal, shown, now, out);

		BoneChain spine;
		spine.kind = BoneChainKind::Spine;
		for (int b : { static_cast<int>(DemonBone_Root), static_cast<int>(DemonBone_Spine), static_cast<int>(DemonBone_Chest),
				 static_cast<int>(DemonBone_Neck), static_cast<int>(DemonBone_Head) })
		{
			const glm::vec3 p = ToWorld(fr, ps.pos[b]);
			spine.pts.push_back({ p.x, p.y, p.z });
			spine.radii.push_back(0.12f * s);
		}
		spine.radius = 0.12f * s;
		s_wingChains.push_back(spine);
		for (int side = 0; side < 2; ++side)
		{
			BoneChain arm;
			arm.kind = side == 0 ? BoneChainKind::ArmLeft : BoneChainKind::ArmRight;
			for (int part : { static_cast<int>(DemonArm_Upper), static_cast<int>(DemonArm_Fore) })
			{
				const glm::vec3 p = ToWorld(fr, ps.pos[DemonArmBone(side, part)]);
				arm.pts.push_back({ p.x, p.y, p.z });
				arm.radii.push_back(0.07f * s);
			}
			arm.radius = 0.07f * s;
			s_wingChains.push_back(arm);
		}
		WingDesc w;
		w.spawnId = static_cast<int>(me->SpawnID);
		w.chains = &s_wingChains;
		float heading = -s_d.yaw;
		heading = std::fmod(heading, kTau);
		if (heading < 0.0f)
			heading += kTau;
		w.heading = heading * (512.0f / kTau);
		w.height = s * 1.05f;
		w.growth = shown;
		w.fade = dissolve > 0.85f ? Clamp01((dissolve - 0.85f) / 0.15f) : 0.0f;
		w.tint[0] = 1.0f; w.tint[1] = 0.97f; w.tint[2] = 0.88f; w.tint[3] = 1.0f;
		std::copy(pal.glow, pal.glow + 3, w.glow);
		w.glow[3] = 0.45f * shown;
		w.demonic = false;
		w.seed = 0x0A11E1u;
		SubmitWings(w);
	}

	const float bodyRate = (s_d.phase == Phase_Release ? 70.0f : 28.0f) * density * shown;
	for (float n = TakeWholeTicks(s_d.embers, bodyRate, dt); n > 0.0f; n -= 1.0f)
	{
		const int b = static_cast<int>(s_rng.Next() * static_cast<float>(kDemonBones));
		const glm::vec3 at = ToWorld(fr, ps.pos[std::clamp(b, 0, kDemonBones - 1)]);
		ClassParticle(pal, at + glm::vec3(s_rng.Range(-0.05f, 0.05f), s_rng.Range(-0.05f, 0.05f), s_rng.Range(-0.05f, 0.05f)) * s, glm::vec3(0.0f, 0.0f, 0.0f),
			sz, now, s_spawn);
	}

	if (s_d.phase == Phase_Release)
	{
		SubmitVolumeAt(meChest - Up() * (H * 0.4f), H * 0.3f, H * 1.4f, pal, pal.fire,
			Window(t, 0.0f, 0.25f) * (1.0f - Window(t, 0.6f, 1.25f)), 21.0f);
		if (!s_d.burst && t >= 0.22f)
		{
			s_d.burst = true;
			Flash(pal, meChest, H * 0.9f, 0.35f, now, s_spawn);
			GroundShock(pal, mePos, ground, H * 1.2f, sz, density, now, s_spawn);
			for (int i = 0; i < static_cast<int>(40 * density); ++i)
				Spark(pal, meChest, Normalize(glm::vec3(s_rng.Range(-1.0f, 1.0f), s_rng.Range(-1.0f, 1.0f), s_rng.Range(0.2f, 1.0f)), glm::vec3{ 0.0f, 0.0f, 1.0f }), s_rng.Range(6.0f, 12.0f) * sz,
					ground, sz, now, s_spawn);
		}
		if (!s_d.heaveDust && t >= 1.0f)
		{
			s_d.heaveDust = true;
			GroundShock(pal, mePos, ground, H * 2.0f, sz, density, now, s_spawn);
		}
		if (!s_d.roared && t >= 1.3f)
		{
			s_d.roared = true;
			const glm::vec3 mouthW = ToWorld(fr, BonePoint(body, ps, DemonBone_Jaw, glm::make_vec3(body.mouth)));
			for (int i = 0; i < static_cast<int>(30 * density); ++i)
				ClassParticle(pal, mouthW, fwdW * (s_rng.Range(4.0f, 9.0f) * sz) + Up() * (2.0f * sz), sz, now, s_spawn);
		}
	}
	else if (s_d.phase == Phase_Recall)
	{
		for (float n = TakeWholeTicks(s_d.wisps, 110.0f * density * (1.0f - Window(t, 0.8f, 1.2f)), dt); n > 0.0f; n -= 1.0f)
		{
			const int b = static_cast<int>(s_rng.Next() * static_cast<float>(kDemonBones));
			Wisp(pal, ToWorld(fr, ps.pos[std::clamp(b, 0, kDemonBones - 1)]), meChest, sz, now);
		}
	}

	s_build.look = s_d.look;
	Skin(body, ps, fr, s_build.verts);
	MeshDraw& d = s_build.draw;
	d = MeshDraw{};
	d.vertCount = static_cast<uint32_t>(s_build.verts.size());
	d.clipZ = ground + clipH * H;
	d.soilBand = 0.0f;
	d.alpha = 1.0f;
	d.dissolve = std::clamp(dissolve, 0.0f, 1.0f);
	d.tint[0] = d.tint[1] = d.tint[2] = 1.0f;
	d.tint[3] = 1.0f;
	const float flash = std::max(0.0f, 1.0f - (now - s_d.flashAt) / 0.25f);
	std::copy(pal.glow, pal.glow + 3, d.glow);
	d.glow[3] = std::clamp(0.4f + 0.12f * std::sin(now * 2.3f) + 0.6f * flash + 0.5f * dissolve, 0.0f, 1.0f);

	Publish();
	if (!s_spawn.empty())
	{
		SummonsSpawnParticles(s_spawn);
		s_spawn.clear();
	}
}

void PulseDemon(std::vector<FxInstance>& out)
{
	Pulse(out);
}

void RenderDemon(MeshFX& mesh, bool meshReady, const float viewProj[16], const float camPos[3], float timeSec)
{
	if (!meshReady)
		return;
	std::scoped_lock lock(s_frameMutex);
	const int look = s_frame.look;
	if (look < 0 || look >= kDemonLooks || s_frame.verts.empty())
		return;
	BodySlot& slot = s_bodies[look];
	if (slot.state.load(std::memory_order_acquire) != Build_Ready)
		return;
	if (slot.asset < 0 || !mesh.HasAsset(slot.asset))
		slot.asset = mesh.AddAsset(slot.body.model, slot.body.textures);
	if (slot.asset < 0)
		return;
	MeshDraw d = s_frame.draw;
	d.asset = slot.asset;
	d.verts = s_frame.verts.data();
	d.vertCount = static_cast<uint32_t>(s_frame.verts.size());
	mesh.Render(&d, 1, viewProj, camPos, static_cast<double>(timeSec));
}

void ForgetDemon()
{
	ResetState();
	for (Trail& tr : s_trails)
		tr.pts.clear();
	s_pillars.clear();
	s_spawn.clear();
	s_build.verts.clear();
	s_build.look = -1;
	Publish();
}

void ReleaseDemonDevice()
{
}

void ShutdownDemon()
{
	ForgetDemon();
	StopBuilder();
	for (BodySlot& slot : s_bodies)
		slot.asset = -1;
}

bool DemonCommand(const char* args)
{
	char a1[MAX_STRING] = { 0 }, a2[MAX_STRING] = { 0 };
	GetArg(a1, args ? args : "", 1);
	GetArg(a2, args ? args : "", 2);
	if (ci_equals(a1, "on"))
	{
		s_enabled.store(true);
		s_cfgDirty.store(true);
	}
	else if (ci_equals(a1, "off"))
	{
		s_enabled.store(false);
		s_cfgDirty.store(true);
	}
	else if (ci_equals(a1, "test"))
		s_testRequested.store(true);
	else if (ci_equals(a1, "scale"))
	{
		const float v = static_cast<float>(std::atof(a2));
		if (v > 0.0f)
		{
			s_scale.store(std::clamp(v, 0.5f, 2.0f));
			s_cfgDirty.store(true);
		}
	}
	else if (a1[0] && !ci_equals(a1, "status"))
	{
		WriteChatf("\ag[MQEQGFX]\ax usage: /eqgfx demon on|off|test|scale <0.5-2>|status");
		return false;
	}
	WriteChatf("\ag[MQEQGFX]\ax %s (scale %.2f)", DemonStatus(), s_scale.load());
	return true;
}

void SetDemonEnabled(bool on)
{
	if (s_enabled.exchange(on) == on)
		return;
	s_cfgDirty.store(true);
}

void DrawDemonOptions()
{
	bool on = s_enabled.load();
	if (ImGui::Checkbox("inner demon", &on))
	{
		s_enabled.store(on);
		s_cfgDirty.store(true);
	}
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("a huge class avatar tears out of you and fights while auto attack or auto fire is on");
	float sc = s_scale.load();
	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::SliderFloat("demon size", &sc, 0.5f, 2.0f, "%.2f"))
	{
		s_scale.store(sc);
		s_cfgDirty.store(true);
	}
	if (ImGui::Button("test demon"))
		s_testRequested.store(true);
	ImGui::TextDisabled("%s", DemonStatus());
}

const char* DemonStatus()
{
	static std::string text;
	std::scoped_lock lock(s_statusMutex);
	text = s_status;
	return text.c_str();
}

} // namespace eqgfx::gpu
