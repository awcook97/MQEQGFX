#include "Music.h"

#include "Summons.h"
#include "../Particles.h"
#include "../../MQEQGFX.h"
#include "../FxMath.h"
#include "../Bones.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace eqgfx::gpu {

static constexpr float kTau = 6.2831853f;
static constexpr float kBeat = 60.0f / 110.0f;
static constexpr int   kSkillBrass = 12;
static constexpr int   kSkillSinging = 41;
static constexpr int   kSkillStrings = 49;
static constexpr int   kSkillWind = 54;
static constexpr int   kSkillPercussion = 70;

enum Instrument : int { Inst_Voice = 0, Inst_Strings, Inst_Wind, Inst_Brass, Inst_Drums };

struct Mood
{
	float hot[3];
	float cool[3];
};

struct Performance
{
	int        spellId = 0;
	int        instrument = Inst_Voice;
	Mood       mood{};
	float      start = 0.0f;
	float      end = 0.0f;
	float      lastBeat = -1.0f;
	float      notes = 0.0f;
	float      sway = 0.0f;
	float      last = -1.0f;
};

struct Landing
{
	float when = -10.0f;
};

static std::unordered_map<int, Performance> s_shows;
static std::unordered_map<int64_t, Landing> s_landed;
static std::vector<Particle>                s_spawn;
static XorShiftRng s_rng{ 0x6D2B79F5u };

static float Density()
{
	switch (FxQuality())
	{
	case FxQuality_Low:    return 0.0f;
	case FxQuality_Medium: return 0.55f;
	case FxQuality_Ultra:  return 1.5f;
	default:               return 1.0f;
	}
}

static Mood MakeMood(float r0, float g0, float b0, float r1, float g1, float b1)
{
	Mood m;
	m.hot[0] = r0; m.hot[1] = g0; m.hot[2] = b0;
	m.cool[0] = r1; m.cool[1] = g1; m.cool[2] = b1;
	return m;
}

static bool CastByBard(const EQ_Spell* sp)
{
	const int lvl = sp->ClassLevel[Bard];
	return lvl > 0 && lvl < 254;
}

static bool BardOnly(const EQ_Spell* sp)
{
	if (!CastByBard(sp))
		return false;
	for (int c = 1; c <= MAX_CLASSES; ++c)
		if (c != Bard && sp->ClassLevel[c] > 0 && sp->ClassLevel[c] < 254)
			return false;
	return true;
}

static int InstrumentFor(const EQ_Spell* sp)
{
	switch (sp->Skill)
	{
	case kSkillStrings:    return Inst_Strings;
	case kSkillWind:       return Inst_Wind;
	case kSkillBrass:      return Inst_Brass;
	case kSkillPercussion: return Inst_Drums;
	default:               return Inst_Voice;
	}
}

static Mood MoodFor(EQ_Spell* sp)
{
	int64_t hp = 0, haste = 0, mana = 0, move = 0;
	bool mez = false, resist = false;
	for (int i = 0; i < sp->GetNumEffects(); ++i)
	{
		const int attrib = sp->GetEffectAttrib(i);
		const int64_t base = sp->GetEffectBase(i);
		switch (attrib)
		{
		case SPA_HP:            hp += base; break;
		case SPA_HASTE:         haste += base; break;
		case SPA_MANA:          mana += base; break;
		case SPA_MOVEMENT_RATE: move += base; break;
		case SPA_ENTHRALL:      mez = true; break;
		case SPA_RESIST_FIRE:
		case SPA_RESIST_COLD:
		case SPA_RESIST_MAGIC:
		case SPA_RESIST_ALL:    resist = true; break;
		default: break;
		}
	}
	if (mez)
		return MakeMood(0.92f, 0.80f, 1.00f, 0.55f, 0.40f, 1.00f);
	if (!sp->IsBeneficialSpell())
	{
		if (haste < 0 || move < 0)
			return MakeMood(0.70f, 0.85f, 1.00f, 0.20f, 0.40f, 1.00f);
		if (hp < 0)
			return MakeMood(1.00f, 0.55f, 0.50f, 0.80f, 0.05f, 0.12f);
		return MakeMood(1.00f, 0.60f, 0.95f, 0.60f, 0.12f, 0.70f);
	}
	if (hp > 0)
		return MakeMood(0.75f, 1.00f, 0.65f, 0.15f, 0.80f, 0.30f);
	if (mana > 0)
		return MakeMood(0.75f, 0.80f, 1.00f, 0.35f, 0.30f, 1.00f);
	if (resist)
		return MakeMood(0.75f, 1.00f, 1.00f, 0.10f, 0.75f, 0.85f);
	if (haste > 0 || move > 0)
		return MakeMood(1.00f, 0.92f, 0.55f, 1.00f, 0.55f, 0.10f);
	return MakeMood(1.00f, 0.95f, 0.70f, 0.95f, 0.70f, 0.20f);
}

static float GroundOf(PlayerClient* sp)
{
	const float h = BodyHeight(sp);
	if (CDisplay* display = pDisplay.get())
	{
		const float f = display->GetFloorHeight(sp->Y, sp->X, sp->Z + 0.5f, 0.0f);
		if (f > -32000.0f && f <= sp->Z + 0.5f && sp->Z - f <= std::max(h, 6.0f) * 2.0f)
			return f;
	}
	const float gap = sp->Z - sp->FloorHeight;
	return (gap >= -1.0f && gap <= h) ? sp->FloorHeight : sp->Z - h * 0.5f;
}

static void Forward(PlayerClient* sp, float& fx, float& fy)
{
	const float h = sp->Heading * (kTau / 512.0f);
	fx = std::sin(h);
	fy = std::cos(h);
}

static void Tint(Particle& p, const Mood& m, float a0, float a1)
{
	std::copy(m.hot, m.hot + 3, p.rgba);
	p.rgba[3] = a0;
	std::copy(m.cool, m.cool + 3, p.rgbaEnd);
	p.rgbaEnd[3] = a1;
}

static uint32_t NoteKind()
{
	const float r = s_rng.Next();
	if (r < 0.10f)
		return Particle_Clef;
	if (r < 0.45f)
		return Particle_NotePair;
	return Particle_Note;
}

static void Note(const float pos[3], const float vel[3], float size, float life, const Mood& m, float now, float delay = 0.0f)
{
	Particle p;
	std::copy(pos, pos + 3, p.pos);
	std::copy(vel, vel + 3, p.vel);
	p.gravity = -0.35f;
	p.drag = 0.55f;
	p.size = size;
	p.sizeEnd = size * 0.75f;
	p.rot = s_rng.Range(-0.35f, 0.35f);
	p.rotVel = s_rng.Range(-0.6f, 0.6f);
	p.life = life;
	p.birth = now + delay;
	Tint(p, m, 1.0f, 0.0f);
	p.kind = NoteKind();
	p.flags = ParticleFlag_Additive;
	s_spawn.push_back(p);
}

static void Ring(const float pos[3], float size0, float size1, float life, const Mood& m, float alpha, bool flat, float now,
	const float vel[3] = nullptr)
{
	Particle p;
	std::copy(pos, pos + 3, p.pos);
	if (vel)
		std::copy(vel, vel + 3, p.vel);
	p.size = size0;
	p.sizeEnd = size1;
	p.life = life;
	p.birth = now;
	Tint(p, m, alpha, 0.0f);
	p.kind = Particle_SoundRing;
	p.flags = ParticleFlag_Additive | (flat ? ParticleFlag_Flat : 0u);
	s_spawn.push_back(p);
}

static void Staff(const Performance& show, PlayerClient* sp, float ground, float s, float now, float alpha,
	std::vector<FxInstance>& out)
{
	constexpr int kLines = 5;
	constexpr int kSegs = 22;
	if (out.size() + kLines * kSegs > kMaxInstances)
		return;
	const float H = BodyHeight(sp);
	const float spin = now * 0.9f;
	const float radius = std::max(1.3f, H * 0.32f);
	const float band = H * 0.06f;
	const float baseZ = ground + H * 0.30f + std::sin(now * 0.7f + show.sway) * H * 0.05f;
	for (int line = 0; line < kLines; ++line)
	{
		const float lz = baseZ + static_cast<float>(line) * band * 0.45f;
		float prev[3] = {};
		for (int k = 0; k <= kSegs; ++k)
		{
			const float t = static_cast<float>(k) / static_cast<float>(kSegs);
			const float a = spin + t * kTau * 0.85f;
			const float rise = t * H * 0.35f;
			const float wob = std::sin(t * kTau * 2.0f + now * 2.4f) * band * 0.35f;
			const float cur[3] = { sp->X + std::cos(a) * radius, sp->Y + std::sin(a) * radius, lz + rise + wob };
			if (k > 0)
			{
				const float fade = std::sin(t * 3.14159f);
				FxInstance seg = {};
				seg.form = FxForm_Segment;
				seg.segments = 1;
				seg.speed = 1.0f;
				seg.width = 0.012f * s + 0.006f;
				seg.flags = FxFlag_Additive;
				std::copy(prev, prev + 3, seg.pos);
				std::copy(cur, cur + 3, seg.pos2);
				std::copy(show.mood.hot, show.mood.hot + 3, seg.rgba);
				seg.rgba[3] = 0.4f * alpha * fade;
				out.push_back(seg);
			}
			std::copy(cur, cur + 3, prev);
		}
	}
}

static void Perform(Performance& show, PlayerClient* sp, float now, float dt, float density, std::vector<FxInstance>& out)
{
	const float H = BodyHeight(sp);
	const float s = H / 6.0f;
	const float ground = GroundOf(sp);
	const float head = ground + H * 0.86f;
	const float chest = ground + H * 0.62f;
	const float alpha = std::clamp((now - show.start) / 0.35f, 0.0f, 1.0f) * std::clamp((show.end - now) / 0.6f, 0.0f, 1.0f);
	if (alpha <= 0.01f)
		return;
	float fx, fy;
	Forward(sp, fx, fy);

	Staff(show, sp, ground, s, now, alpha, out);

	show.notes += 11.0f * density * alpha * dt;
	while (show.notes >= 1.0f)
	{
		show.notes -= 1.0f;
		float pos[3], vel[3];
		const float size = s_rng.Range(0.32f, 0.55f) * s;
		switch (show.instrument)
		{
		case Inst_Strings:
		{
			const float a = s_rng.Range(0.0f, kTau);
			const float r = H * 0.28f;
			pos[0] = sp->X + std::cos(a) * r; pos[1] = sp->Y + std::sin(a) * r; pos[2] = ground + s_rng.Range(0.2f, 0.7f) * H;
			vel[0] = -std::sin(a) * 1.6f * s; vel[1] = std::cos(a) * 1.6f * s; vel[2] = s_rng.Range(0.8f, 1.4f) * s;
			Note(pos, vel, size, s_rng.Range(1.6f, 2.4f), show.mood, now);
			break;
		}
		case Inst_Wind:
		{
			const float a = now * 3.0f + s_rng.Range(0.0f, kTau);
			const float r = H * s_rng.Range(0.2f, 0.5f);
			pos[0] = sp->X + std::cos(a) * r; pos[1] = sp->Y + std::sin(a) * r; pos[2] = ground + s_rng.Range(0.1f, 0.5f) * H;
			vel[0] = -std::sin(a) * 2.8f * s; vel[1] = std::cos(a) * 2.8f * s; vel[2] = s_rng.Range(1.6f, 2.6f) * s;
			Note(pos, vel, size, s_rng.Range(1.4f, 2.0f), show.mood, now);
			break;
		}
		case Inst_Brass:
			break;
		case Inst_Drums:
			break;
		default:
		{
			pos[0] = sp->X + fx * 0.25f * s; pos[1] = sp->Y + fy * 0.25f * s; pos[2] = head;
			const float side = s_rng.Range(-0.7f, 0.7f);
			vel[0] = (fx + fy * side) * s_rng.Range(0.8f, 1.5f) * s;
			vel[1] = (fy - fx * side) * s_rng.Range(0.8f, 1.5f) * s;
			vel[2] = s_rng.Range(0.6f, 1.2f) * s;
			Note(pos, vel, size, s_rng.Range(1.8f, 2.6f), show.mood, now);
			break;
		}
		}
	}

	const float beatAt = show.start + std::floor((now - show.start) / kBeat) * kBeat;
	if (beatAt <= show.lastBeat)
		return;
	show.lastBeat = beatAt;
	const int beatIndex = static_cast<int>(std::floor((now - show.start) / kBeat));
	const bool down = beatIndex % 4 == 0;
	const float groundPos[3] = { sp->X, sp->Y, ground + 0.05f };
	Ring(groundPos, 0.6f * s, (down ? 9.0f : 6.0f) * s, down ? 1.0f : 0.75f, show.mood, (down ? 0.75f : 0.45f) * alpha, true, now);

	switch (show.instrument)
	{
	case Inst_Voice:
	{
		const float at[3] = { sp->X, sp->Y, head };
		const float v[3] = { fx * 2.0f * s, fy * 2.0f * s, 0.2f * s };
		Ring(at, 0.4f * s, 2.6f * s, 0.8f, show.mood, 0.5f * alpha, false, now, v);
		break;
	}
	case Inst_Brass:
	{
		const float at[3] = { sp->X + fx * 0.6f * s, sp->Y + fy * 0.6f * s, chest };
		const float v[3] = { fx * 6.0f * s, fy * 6.0f * s, 0.0f };
		Ring(at, 0.5f * s, 3.4f * s, 0.7f, show.mood, 0.7f * alpha, false, now, v);
		const int n = static_cast<int>((down ? 8 : 4) * density);
		for (int i = 0; i < n; ++i)
		{
			const float spread = s_rng.Range(-0.45f, 0.45f);
			const float vel[3] = { (fx + fy * spread) * s_rng.Range(4.0f, 6.5f) * s, (fy - fx * spread) * s_rng.Range(4.0f, 6.5f) * s,
				s_rng.Range(0.5f, 1.8f) * s };
			Note(at, vel, s_rng.Range(0.38f, 0.62f) * s, s_rng.Range(1.0f, 1.5f), show.mood, now, s_rng.Range(0.0f, 0.08f));
		}
		break;
	}
	case Inst_Drums:
	{
		Ring(groundPos, 0.4f * s, (down ? 12.0f : 8.0f) * s, 0.55f, show.mood, (down ? 0.9f : 0.6f) * alpha, true, now);
		const int n = static_cast<int>((down ? 10 : 5) * density);
		for (int i = 0; i < n; ++i)
		{
			const float a = s_rng.Range(0.0f, kTau);
			const float vel[3] = { std::cos(a) * s_rng.Range(2.5f, 4.5f) * s, std::sin(a) * s_rng.Range(2.5f, 4.5f) * s, s_rng.Range(3.5f, 6.0f) * s };
			Particle p;
			p.pos[0] = sp->X + std::cos(a) * 0.5f * s; p.pos[1] = sp->Y + std::sin(a) * 0.5f * s; p.pos[2] = ground + 0.3f;
			std::copy(vel, vel + 3, p.vel);
			p.gravity = 14.0f * s;
			p.bounce = 0.45f;
			p.groundZ = ground + 0.1f;
			p.drag = 0.4f;
			p.size = s_rng.Range(0.36f, 0.58f) * s;
			p.sizeEnd = p.size * 0.8f;
			p.rot = s_rng.Range(-0.3f, 0.3f);
			p.rotVel = s_rng.Range(-2.0f, 2.0f);
			p.life = s_rng.Range(1.1f, 1.6f);
			p.birth = now;
			Tint(p, show.mood, 1.0f, 0.0f);
			p.kind = NoteKind();
			p.flags = ParticleFlag_Additive | ParticleFlag_Bounce;
			s_spawn.push_back(p);
		}
		if (down)
			for (int i = 0; i < static_cast<int>(8 * density); ++i)
			{
				const float a = s_rng.Range(0.0f, kTau);
				Particle d;
				d.pos[0] = sp->X + std::cos(a) * 1.2f * s; d.pos[1] = sp->Y + std::sin(a) * 1.2f * s; d.pos[2] = ground + 0.15f;
				d.vel[0] = std::cos(a) * 3.0f * s; d.vel[1] = std::sin(a) * 3.0f * s; d.vel[2] = 0.4f;
				d.drag = 2.5f;
				d.size = 0.5f * s;
				d.sizeEnd = 1.6f * s;
				d.rot = s_rng.Range(0.0f, kTau);
				d.life = s_rng.Range(0.8f, 1.2f);
				d.birth = now;
				d.rgba[0] = 0.5f; d.rgba[1] = 0.44f; d.rgba[2] = 0.36f; d.rgba[3] = 0.35f;
				std::copy(d.rgba, d.rgba + 3, d.rgbaEnd);
				d.rgbaEnd[3] = 0.0f;
				d.kind = Particle_Dust;
				s_spawn.push_back(d);
			}
		break;
	}
	case Inst_Strings:
	{
		const float at[3] = { sp->X, sp->Y, chest };
		Ring(at, 0.3f * s, 2.2f * s, 0.9f, show.mood, 0.35f * alpha, false, now);
		break;
	}
	case Inst_Wind:
	{
		const float at[3] = { sp->X, sp->Y, ground + 0.1f };
		Ring(at, 2.0f * s, 0.4f * s, 0.9f, show.mood, 0.45f * alpha, true, now);
		break;
	}
	default:
		break;
	}
}

bool IsBardSong(int spellId)
{
	EQ_Spell* sp = spellId > 0 ? GetSpellByID(spellId) : nullptr;
	if (!sp)
		return false;
	const int skill = sp->Skill;
	if (skill == kSkillSinging || skill == kSkillBrass || skill == kSkillStrings || skill == kSkillWind
		|| skill == kSkillPercussion)
		return CastByBard(sp);
	return BardOnly(sp);
}

void MusicNoteCast(int spellId, int casterId, uint32_t castMs)
{
	if (Density() <= 0.0f || casterId <= 0 || SpellFxBonesOnly())
		return;
	EQ_Spell* sp = GetSpellByID(spellId);
	if (!sp)
		return;
	const float now = FxClockNow();
	Performance& show = s_shows[casterId];
	const bool fresh = show.end < now - 0.5f;
	if (fresh)
	{
		show = Performance{};
		show.start = now;
		show.sway = s_rng.Range(0.0f, kTau);
	}
	show.spellId = spellId;
	show.instrument = InstrumentFor(sp);
	show.mood = MoodFor(sp);
	show.end = std::max(show.end, now + std::max(castMs, 1000u) / 1000.0f + 1.2f);
}

void MusicNoteInterrupt(int casterId)
{
	const auto it = s_shows.find(casterId);
	if (it != s_shows.end())
		it->second.end = std::min(it->second.end, FxClockNow() + 0.5f);
}

void MusicNoteLanded(int casterId, int targetId, int spellId)
{
	if (Density() <= 0.0f || targetId <= 0 || SpellFxBonesOnly())
		return;
	PlayerClient* target = GetSpawnByID(targetId);
	EQ_Spell* sp = GetSpellByID(spellId);
	if (!target || !sp)
		return;
	const float now = FxClockNow();
	const int64_t key = (static_cast<int64_t>(targetId) << 32) ^ static_cast<int64_t>(spellId);
	Landing& l = s_landed[key];
	if (now - l.when < 1.5f)
		return;
	l.when = now;
	(void)casterId;

	const Mood mood = MoodFor(sp);
	const float H = BodyHeight(target);
	const float s = H / 6.0f;
	const float ground = GroundOf(target);
	const float at[3] = { target->X, target->Y, ground + H * 0.62f };
	Ring(at, 0.3f * s, 2.4f * s, 0.6f, mood, 0.6f, false, now);
	const int n = static_cast<int>(6 * Density());
	for (int i = 0; i < n; ++i)
	{
		const float a = s_rng.Range(0.0f, kTau);
		const float vel[3] = { std::cos(a) * s_rng.Range(1.0f, 2.2f) * s, std::sin(a) * s_rng.Range(1.0f, 2.2f) * s, s_rng.Range(1.2f, 2.4f) * s };
		Note(at, vel, s_rng.Range(0.28f, 0.45f) * s, s_rng.Range(1.0f, 1.6f), mood, now, s_rng.Range(0.0f, 0.15f));
	}
}

void PulseMusic(std::vector<FxInstance>& out)
{
	const float now = FxClockNow();
	const float density = Density();
	if (density <= 0.0f)
	{
		s_shows.clear();
		return;
	}
	std::erase_if(s_landed, [now](const auto& kv) { return now - kv.second.when > 10.0f; });
	for (auto it = s_shows.begin(); it != s_shows.end(); )
	{
		Performance& show = it->second;
		PlayerClient* sp = GetSpawnByID(it->first);
		if (!sp || now > show.end)
		{
			it = s_shows.erase(it);
			continue;
		}
		const float dt = show.last < 0.0f ? 0.0f : std::clamp(now - show.last, 0.0f, 0.1f);
		show.last = now;
		Perform(show, sp, now, dt, density, out);
		++it;
	}
	if (!s_spawn.empty())
	{
		SummonsSpawnParticles(s_spawn);
		s_spawn.clear();
	}
}

void ForgetMusic()
{
	s_shows.clear();
	s_landed.clear();
	s_spawn.clear();
}

} // namespace eqgfx::gpu
