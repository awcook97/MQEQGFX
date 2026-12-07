#include "Summons.h"
#include "BoneFX.h"
#include "Demon.h"
#include "RealForms.h"

#include "../../MQEQGFX.h"
#include "../../PerfOptions.h"
#include "../../PerfStats.h"
#include "../MeshFX.h"
#include "../Particles.h"
#include "../Rig.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace eqgfx::gpu {

namespace {

constexpr float kTau = 6.2831853f;
constexpr size_t kMaxRisers = 8;

enum LoadState : int { Load_Idle, Load_Busy, Load_Ready, Load_Failed };

struct Asset
{
	Rig                   rig;
	const wld::Animation* rise = nullptr;
	const wld::Animation* idle = nullptr;
};

std::atomic<int> s_load{ Load_Idle };
std::thread      s_loader;
Asset            s_asset;
std::mutex       s_statusMutex;
std::string      s_status = "skeleton model not loaded";

void SetStatus(std::string text)
{
	std::scoped_lock lock(s_statusMutex);
	s_status = std::move(text);
}

void LoadAsset()
{
	Asset a;
	std::string err;
	if (!LoadRig("global_chr.s3d", "global_chr.wld", "ske", a.rig, err))
	{
		SetStatus("skeleton: " + err);
		s_load.store(Load_Failed, std::memory_order_release);
		return;
	}
	s_asset = std::move(a);
	s_asset.rise = s_asset.rig.Find({ "O01", "P02", "P01" });
	s_asset.idle = s_asset.rig.Find({ "P01", "P03", "O01" });
	SetStatus("skeleton ready: " + std::to_string(s_asset.rig.model.vertices.size()) + " vertices, "
		+ std::to_string(s_asset.rig.model.skeleton.size()) + " bones, " + std::to_string(s_asset.rig.anims.size())
		+ " animations");
	s_load.store(Load_Ready, std::memory_order_release);
}

void EnsureLoading()
{
	int expected = Load_Idle;
	if (!s_load.compare_exchange_strong(expected, Load_Busy))
		return;
	SetStatus("loading skeleton model");
	if (s_loader.joinable())
		s_loader.join();
	s_loader = std::thread(LoadAsset);
}

uint32_t s_rng = 0x9E3779B9u;

float Rand()
{
	s_rng ^= s_rng << 13;
	s_rng ^= s_rng >> 17;
	s_rng ^= s_rng << 5;
	return static_cast<float>(s_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
}

float Range(float lo, float hi)
{
	return lo + (hi - lo) * Rand();
}

float Floor(float x, float y, float z)
{
	CDisplay* display = pDisplay.get();
	if (!display)
		return z;
	const float f = display->GetFloorHeight(y, x, z + 3.0f, 0.0f);
	return (f > -32000.0f && f <= z + 3.0f && f >= z - 20.0f) ? f : z;
}

float CasterGround(PlayerClient* sp)
{
	const float h = sp->AvatarHeight > 0.5f ? sp->AvatarHeight : 6.0f;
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

struct Riser
{
	float    x = 0, y = 0, ground = 0;
	float    yaw = 0;
	float    delay = 0;
	float    dirt = 0, pebbles = 0, dust = 0, wisps = 0;
	bool     erupted = false;
	bool     crumbled = false;
};

struct Summon
{
	int                caster = 0;
	int                spellId = 0;
	float              start = 0;
	float              release = 0;
	float              stopAt = -1.0f;
	std::vector<Riser> risers;
};

std::vector<Summon> s_summons;

constexpr float kCrack = 0.7f;
constexpr float kDissolve = 1.1f;

struct Timeline
{
	float t0, riseStart, riseDur, risenAt, holdUntil, end;
};

Timeline TimesFor(const Summon& s, const Riser& r)
{
	Timeline t;
	t.t0 = s.start + r.delay;
	t.riseStart = t.t0 + kCrack;
	t.riseDur = std::clamp((s.release - t.riseStart) * 0.85f, 1.6f, 4.0f);
	t.risenAt = t.riseStart + t.riseDur;
	t.holdUntil = std::max(s.release, t.risenAt) + 0.6f;
	if (s.stopAt >= 0.0f)
		t.holdUntil = std::min(t.holdUntil, s.stopAt);
	t.end = t.holdUntil + kDissolve;
	return t;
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

Particle Base(const Riser& r, float now, uint32_t kind)
{
	Particle p;
	const float a = Range(0.0f, kTau);
	const float d = std::sqrt(Rand()) * 1.2f;
	p.pos[0] = r.x + std::cos(a) * d;
	p.pos[1] = r.y + std::sin(a) * d;
	p.pos[2] = r.ground + 0.05f;
	p.birth = now;
	p.groundZ = r.ground;
	p.kind = kind;
	p.rot = Range(0.0f, kTau);
	return p;
}

void Clod(const Riser& r, float now, bool pebble, float power, std::vector<Particle>& out)
{
	Particle p = Base(r, now, pebble ? Particle_Pebble : Particle_Dirt);
	const float dx = p.pos[0] - r.x, dy = p.pos[1] - r.y;
	const float len = std::max(0.05f, std::sqrt(dx * dx + dy * dy));
	const float out1 = Range(1.2f, 3.8f) * power;
	p.vel[0] = dx / len * out1;
	p.vel[1] = dy / len * out1;
	p.vel[2] = Range(3.0f, 7.5f) * power;
	p.gravity = 28.0f;
	p.drag = 0.4f;
	p.bounce = pebble ? 0.45f : 0.28f;
	p.size = pebble ? Range(0.05f, 0.11f) : Range(0.1f, 0.26f);
	p.sizeEnd = p.size * 0.9f;
	p.rotVel = Range(-7.0f, 7.0f);
	p.life = Range(1.4f, 2.4f);
	const float shade = Range(0.75f, 1.1f);
	p.rgba[0] = 0.42f * shade; p.rgba[1] = 0.31f * shade; p.rgba[2] = 0.2f * shade; p.rgba[3] = 1.0f;
	std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
	p.rgbaEnd[3] = 0.0f;
	p.flags = ParticleFlag_Bounce;
	out.push_back(p);
}

void Dust(const Riser& r, float now, float power, std::vector<Particle>& out)
{
	Particle p = Base(r, now, Particle_Dust);
	p.pos[2] += 0.2f;
	p.vel[0] = (p.pos[0] - r.x) * 0.5f;
	p.vel[1] = (p.pos[1] - r.y) * 0.5f;
	p.vel[2] = Range(0.6f, 1.6f) * power;
	p.gravity = -0.15f;
	p.drag = 0.8f;
	p.size = Range(0.5f, 0.9f);
	p.sizeEnd = Range(2.0f, 3.0f);
	p.rotVel = Range(-0.6f, 0.6f);
	p.life = Range(2.2f, 3.4f);
	p.rgba[0] = 0.5f; p.rgba[1] = 0.42f; p.rgba[2] = 0.33f; p.rgba[3] = 0.38f;
	std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
	p.rgbaEnd[3] = 0.0f;
	out.push_back(p);
}

void Wisp(const Riser& r, float now, float z, std::vector<Particle>& out)
{
	Particle p = Base(r, now, Particle_Wisp);
	p.pos[2] = z;
	p.vel[2] = Range(1.0f, 2.4f);
	p.vel[0] = Range(-0.3f, 0.3f);
	p.vel[1] = Range(-0.3f, 0.3f);
	p.drag = 0.3f;
	p.size = Range(0.35f, 0.6f);
	p.sizeEnd = Range(0.8f, 1.3f);
	p.rotVel = Range(-1.5f, 1.5f);
	p.life = Range(1.0f, 1.8f);
	p.rgba[0] = 0.35f; p.rgba[1] = 1.0f; p.rgba[2] = 0.45f; p.rgba[3] = 0.55f;
	p.rgbaEnd[0] = 0.15f; p.rgbaEnd[1] = 0.6f; p.rgbaEnd[2] = 0.3f; p.rgbaEnd[3] = 0.0f;
	p.flags = ParticleFlag_Additive;
	out.push_back(p);
}

void Crumble(const Riser& r, float now, float density, std::vector<Particle>& out)
{
	const float height = s_load.load(std::memory_order_acquire) == Load_Ready ? s_asset.rig.height : 5.5f;
	const int shards = static_cast<int>(40 * density);
	for (int i = 0; i < shards; ++i)
	{
		Particle p = Base(r, now, Particle_Shard);
		p.pos[2] = r.ground + Range(0.2f, height);
		p.vel[0] = Range(-1.5f, 1.5f);
		p.vel[1] = Range(-1.5f, 1.5f);
		p.vel[2] = Range(-0.5f, 2.0f);
		p.gravity = 9.0f;
		p.drag = 0.6f;
		p.bounce = 0.2f;
		p.size = Range(0.06f, 0.16f);
		p.sizeEnd = p.size * 0.6f;
		p.rotVel = Range(-8.0f, 8.0f);
		p.life = Range(1.2f, 2.2f);
		p.rgba[0] = 0.92f; p.rgba[1] = 0.88f; p.rgba[2] = 0.78f; p.rgba[3] = 1.0f;
		std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		p.flags = ParticleFlag_Bounce;
		out.push_back(p);
	}
	const int smoke = static_cast<int>(18 * density);
	for (int i = 0; i < smoke; ++i)
	{
		Particle p = Base(r, now, Particle_Smoke);
		p.pos[2] = r.ground + Range(0.3f, height * 0.9f);
		p.vel[2] = Range(0.4f, 1.2f);
		p.drag = 0.5f;
		p.size = Range(0.8f, 1.3f);
		p.sizeEnd = Range(2.5f, 3.6f);
		p.rotVel = Range(-0.5f, 0.5f);
		p.life = Range(1.8f, 2.8f);
		p.rgba[0] = 0.3f; p.rgba[1] = 0.42f; p.rgba[2] = 0.32f; p.rgba[3] = 0.45f;
		std::copy(p.rgba, p.rgba + 3, p.rgbaEnd);
		p.rgbaEnd[3] = 0.0f;
		out.push_back(p);
	}
	for (int i = 0; i < static_cast<int>(24 * density); ++i)
		Wisp(r, now, r.ground + Range(0.5f, height), out);
}

ParticleFX s_particles;
MeshFX     s_mesh;
int        s_assetIndex = -1;

struct FrameDraw
{
	std::vector<MeshVertex> verts;
	MeshDraw                draw;
};

std::mutex             s_frameMutex;
std::vector<FrameDraw> s_frame;
std::vector<FrameDraw> s_build;

float Tick(float& acc, float rate, float dt)
{
	acc += rate * dt;
	const float n = std::floor(acc);
	acc -= n;
	return n;
}

float s_lastPulse = -1.0f;

} // namespace

void SummonsNoteCast(int spellId, int casterId, uint32_t castMs, int count)
{
	if (Density() <= 0.0f || casterId <= 0 || SpellFxBonesOnly())
		return;
	PlayerClient* caster = GetSpawnByID(casterId);
	if (!caster)
		return;
	EnsureLoading();

	for (Summon& s : s_summons)
		if (s.caster == casterId && s.stopAt < 0.0f)
			s.stopAt = FxClockNow();

	size_t live = 0;
	for (const Summon& s : s_summons)
		live += s.risers.size();
	count = std::clamp(count, 1, 5);
	if (live + static_cast<size_t>(count) > kMaxRisers)
		return;

	Summon s;
	s.caster = casterId;
	s.spellId = spellId;
	s.start = FxClockNow();
	s.release = s.start + std::max(castMs, 1500u) / 1000.0f;

	const float yawMq = kTau * 0.25f - caster->Heading * (kTau / 512.0f);
	const float fx = std::cos(yawMq), fy = std::sin(yawMq);
	const float rx = std::sin(yawMq), ry = -std::cos(yawMq);
	const float baseZ = CasterGround(caster);
	for (int i = 0; i < count; ++i)
	{
		const float lateral = count == 1 ? 0.0f : (static_cast<float>(i) - (count - 1) * 0.5f) * 4.0f;
		const float ahead = 6.0f + (count == 1 ? 0.0f : Range(-1.0f, 1.5f));
		Riser r;
		r.x = caster->X + fx * ahead + rx * lateral;
		r.y = caster->Y + fy * ahead + ry * lateral;
		r.ground = Floor(r.x, r.y, baseZ);
		r.yaw = caster->Heading * (kTau / 512.0f) + kTau * 0.5f + Range(-0.25f, 0.25f);
		r.delay = static_cast<float>(i) * 0.35f + (i ? Range(0.0f, 0.25f) : 0.0f);
		s.risers.push_back(r);
	}
	s_summons.push_back(std::move(s));
}

void SummonsNoteInterrupt(int casterId)
{
	const float now = FxClockNow();
	for (Summon& s : s_summons)
		if (s.caster == casterId && s.stopAt < 0.0f && now < s.release)
			s.stopAt = now;
}

void SummonsDemo(int count)
{
	if (PlayerClient* me = pLocalPlayer.get())
		SummonsNoteCast(0, static_cast<int>(me->SpawnID), 5000, count);
}

void OnSummonsSpawnRemoved(int spawnId)
{
	SummonsNoteInterrupt(spawnId);
}

void PulseSummons(std::vector<FxInstance>& out)
{
	const float now = FxClockNow();
	CommitRealForms(now);
	const float dt = s_lastPulse < 0.0f ? 0.0f : std::clamp(now - s_lastPulse, 0.0f, 0.1f);
	s_lastPulse = now;
	const float density = Density();

	s_build.clear();
	if (s_summons.empty() || density <= 0.0f)
	{
		std::scoped_lock lock(s_frameMutex);
		s_frame.swap(s_build);
		if (density <= 0.0f)
			s_summons.clear();
		return;
	}

	const bool ready = s_load.load(std::memory_order_acquire) == Load_Ready;
	std::vector<Particle> spawn;

	for (Summon& s : s_summons)
		for (Riser& r : s.risers)
		{
			const Timeline t = TimesFor(s, r);
			if (now < t.t0 || now > t.end)
				continue;

			const bool interrupted = s.stopAt >= 0.0f && s.stopAt < t.risenAt;
			const float x = std::clamp((now - t.riseStart) / t.riseDur, 0.0f, 1.0f);
			float u = 1.0f - (1.0f - x) * (1.0f - x) * (1.0f - x);
			if (interrupted && now > s.stopAt)
			{
				const float stopX = std::clamp((s.stopAt - t.riseStart) / t.riseDur, 0.0f, 1.0f);
				const float stopU = 1.0f - (1.0f - stopX) * (1.0f - stopX) * (1.0f - stopX);
				u = stopU * std::max(0.0f, 1.0f - (now - s.stopAt) / 0.7f);
			}
			const float dissolve = std::clamp((now - t.holdUntil) / kDissolve, 0.0f, 1.0f);

			if (now < t.risenAt + 0.4f)
			{
				const float crackA = std::clamp((now - t.t0) / 0.4f, 0.0f, 1.0f) * (1.0f - dissolve);
				if (out.size() < kMaxInstances)
				{
					FxInstance c = {};
					c.pos[0] = r.x; c.pos[1] = r.y; c.pos[2] = r.ground + 0.05f;
					c.form = FxForm_Cracks;
					c.radius = 1.8f;
					c.segments = 48;
					c.speed = 1.0f;
					c.p0 = 6.0f; c.p1 = 1.2f;
					c.width = 0.07f;
					c.flags = FxFlag_Additive;
					c.rgba[0] = 0.35f; c.rgba[1] = 1.0f; c.rgba[2] = 0.45f; c.rgba[3] = 0.85f * crackA;
					out.push_back(c);
				}
			}

			if (now < t.riseStart)
			{
				for (float n = Tick(r.wisps, 14.0f * density, dt); n > 0.0f; n -= 1.0f)
					Wisp(r, now, r.ground + 0.1f, spawn);
				for (float n = Tick(r.dust, 5.0f * density, dt); n > 0.0f; n -= 1.0f)
					Dust(r, now, 0.6f, spawn);
			}
			else if (x < 1.0f && !interrupted)
			{
				if (!r.erupted)
				{
					r.erupted = true;
					for (int i = 0; i < static_cast<int>(60 * density); ++i)
						Clod(r, now, i % 3 == 0, 1.3f, spawn);
					for (int i = 0; i < static_cast<int>(22 * density); ++i)
						Dust(r, now, 1.4f, spawn);
				}
				const float e = std::sqrt(1.0f - x);
				for (float n = Tick(r.dirt, 70.0f * e * density, dt); n > 0.0f; n -= 1.0f)
					Clod(r, now, false, 0.7f + 0.5f * e, spawn);
				for (float n = Tick(r.pebbles, 20.0f * e * density, dt); n > 0.0f; n -= 1.0f)
					Clod(r, now, true, 0.8f + 0.5f * e, spawn);
				for (float n = Tick(r.dust, 16.0f * e * density, dt); n > 0.0f; n -= 1.0f)
					Dust(r, now, 1.0f, spawn);
			}

			if (dissolve > 0.0f && !r.crumbled)
			{
				r.crumbled = true;
				Crumble(r, now, density, spawn);
			}

			if (!ready || u <= 0.0f || s_build.size() >= kMaxMeshDraws)
				continue;

			RigPlacement at;
			at.x = r.x + std::sin(now * 23.0f + r.delay * 7.0f) * 0.05f * (1.0f - u);
			at.y = r.y + std::cos(now * 19.0f + r.delay * 5.0f) * 0.05f * (1.0f - u);
			at.z = r.ground - (s_asset.rig.height + 0.4f) * (1.0f - u);
			at.yaw = r.yaw;
			at.pitch = 0.45f * (1.0f - u);

			const bool rising = now < t.risenAt;
			const wld::Animation* an = rising ? s_asset.rise : s_asset.idle;
			const float frame = (now - (rising ? t.riseStart : t.risenAt)) * (rising ? 14.0f : 10.0f);

			FrameDraw fd;
			RigPose pose;
			PoseRig(s_asset.rig, an, frame, nullptr, 0.0f, 0.0f, pose);
			SkinRig(s_asset.rig, pose, at, fd.verts);
			fd.draw.vertCount = static_cast<uint32_t>(fd.verts.size());
			fd.draw.clipZ = r.ground;
			fd.draw.soilBand = 0.35f + 1.1f * (1.0f - std::clamp((now - t.risenAt) / 2.0f, 0.0f, 1.0f));
			fd.draw.alpha = 1.0f;
			fd.draw.dissolve = dissolve;
			fd.draw.tint[0] = 0.95f; fd.draw.tint[1] = 0.92f; fd.draw.tint[2] = 0.85f; fd.draw.tint[3] = 1.0f;
			fd.draw.glow[0] = 0.35f; fd.draw.glow[1] = 1.0f; fd.draw.glow[2] = 0.45f;
			fd.draw.glow[3] = dissolve > 0.0f ? 0.9f : 0.12f + 0.5f * (1.0f - u);
			s_build.push_back(std::move(fd));
		}

	if (!spawn.empty())
		s_particles.Spawn(spawn);

	std::erase_if(s_summons, [now](const Summon& s) {
		for (const Riser& r : s.risers)
			if (now <= TimesFor(s, r).end + 0.1f)
				return false;
		return true;
	});

	std::scoped_lock lock(s_frameMutex);
	s_frame.swap(s_build);
}

void RenderSummons(ID3D11Device* device, const float viewProj[16], const float camPos[3], const float camRight[3],
	const float camUp[3], float viewportW, float viewportH)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::Summons);
	if (!device || Density() <= 0.0f)
		return;
	const float now = FxClockNow();

	const bool meshReady = s_mesh.EnsureInit(device);
	if (meshReady)
	{
		if (s_assetIndex < 0 && s_load.load(std::memory_order_acquire) == Load_Ready)
			s_assetIndex = s_mesh.AddAsset(s_asset.rig.model, s_asset.rig.textures);

		std::scoped_lock lock(s_frameMutex);
		if (s_assetIndex >= 0 && !s_frame.empty())
		{
			MeshDraw draws[kMaxMeshDraws];
			size_t n = 0;
			for (FrameDraw& fd : s_frame)
			{
				if (n >= kMaxMeshDraws)
					break;
				draws[n] = fd.draw;
				draws[n].asset = s_assetIndex;
				draws[n].verts = fd.verts.data();
				++n;
			}
			s_mesh.Render(draws, n, viewProj, camPos, static_cast<double>(now));
		}
	}

	if (meshReady)
	{
		RenderDemon(s_mesh, meshReady, viewProj, camPos, now);
		RenderBoneFx(s_mesh, meshReady, viewProj, camPos, now);
	}

	RenderRealForms(device, s_mesh, meshReady, viewProj, camPos, camRight, camUp, static_cast<double>(now),
		viewportW, viewportH);

	if (eqgfx::perf::Get().particles && s_particles.EnsureInit(device))
		s_particles.Render(viewProj, camPos, camRight, camUp, now, viewportW, viewportH);
}

void ReleaseSummonsDevice()
{
	s_mesh.ReleaseDeviceObjects();
	s_particles.ReleaseDeviceObjects();
	ReleaseRealFormsDevice();
	ReleaseDemonDevice();
	ReleaseBoneFxDevice();
}

void ForgetSummons()
{
	ForgetRealForms();
	ForgetDemon();
	ForgetBoneFx();
	s_summons.clear();
	s_particles.Clear();
	{
		std::scoped_lock lock(s_frameMutex);
		s_frame.clear();
	}
	if (s_loader.joinable())
		s_loader.join();
}

void ShutdownSummons()
{
	ForgetSummons();
	ShutdownRealForms();
	ShutdownDemon();
	ShutdownBoneFx();
	s_mesh.ReleaseAll();
	s_particles.ReleaseAll();
	s_assetIndex = -1;
}

void SummonsSpawnParticles(const std::vector<Particle>& ps)
{
	s_particles.Spawn(ps);
}

void SummonsCullPersistent(const float center[3], float radius)
{
	s_particles.CullPersistent(center, radius);
}

const char* SummonsStatus()
{
	static std::string text;
	std::scoped_lock lock(s_statusMutex);
	text = s_status + " | particles " + std::to_string(s_particles.Live()) + " | " + s_mesh.LastError();
	return text.c_str();
}

} // namespace eqgfx::gpu
