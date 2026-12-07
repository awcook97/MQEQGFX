#include "MQEQGFX.h"
#include "SettingsFile.h"
#include "gpu/FxCatalog.h"
#include "gpu/Bones.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace eqgfx {

using eqgfx::gpu::FxInstance;

static constexpr const char* kSection = "TargetRing";

enum Style
{
	Style_Ring, Style_Double, Style_Comet, Style_Sparks, Style_Rune, Style_Pulse,
	Style_Triangle, Style_Diamond, Style_Hexagon, Style_Triple, Style_Pentagon, Style_Octagon,
	Style_Star, Style_Crosshair, Style_Brackets, Style_Count
};
static constexpr const char* kStyles[] = {
	"ring", "double ring", "comet chase", "orbiting sparks", "rune circle", "pulsing waves",
	"triangle", "diamond", "hexagon", "triple ring", "pentagon", "octagon",
	"star", "crosshair", "corner brackets",
};

enum ColorMode { Color_Con, Color_Class, Color_Custom, Color_Health, Color_Count };
static constexpr const char* kColorModes[] = { "con color", "class color", "custom", "target health" };

struct Settings
{
	bool  enabled      = true;
	int   style        = Style_Comet;
	int   colorMode    = Color_Con;
	float custom[4]    = { 1.0f, 0.85f, 0.25f, 1.0f };
	float opacity      = 0.85f;
	float size         = 1.0f;
	float thickness    = 0.18f;
	float spin         = 0.6f;
	float height       = 0.0f;
	bool  pulse        = false;
	float pulseRate    = 1.0f;
	bool  glow         = true;
	bool  throughWalls = false;
	bool  attackRed    = true;
	bool  hideSelf     = true;
	bool  terrain      = true;
	int   smoothness   = 64;
	bool  scaleToBody  = true;
	float fixedRadius  = 4.0f;
	bool  arrow        = false;

	bool operator==(const Settings&) const = default;
};

static std::mutex s_mutex;
static Settings   s_cfg;

static Settings Cfg()
{
	std::scoped_lock lock(s_mutex);
	return s_cfg;
}

static constexpr float kLift = 0.06f;
static constexpr float kTau = 6.2831853f;
static constexpr float kNoFloor = -32000.0f;

static float LegacyFeetZ(const PlayerClient* sp)
{
	const float gap = sp->Z - sp->FloorHeight;
	return (gap >= -1.0f && gap <= gpu::BodyHeight(sp)) ? sp->FloorHeight : sp->Z;
}

static float FloorBelow(float x, float y, float fromZ)
{
	if (!pDisplay)
		return kNoFloor;
	return pDisplay->GetFloorHeight(y, x, fromZ, 0.0f);
}

struct GroundCache
{
	int   spawn = -1;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float ground = 0.0f;
	std::unordered_map<int64_t, float> cells;
};

static GroundCache s_ground;

static float TargetGround(const PlayerClient* sp)
{
	const bool moved = s_ground.spawn != static_cast<int>(sp->SpawnID)
		|| std::fabs(sp->X - s_ground.x) > 0.25f || std::fabs(sp->Y - s_ground.y) > 0.25f
		|| std::fabs(sp->Z - s_ground.z) > 0.25f;
	if (!moved)
		return s_ground.ground;

	if (s_ground.spawn != static_cast<int>(sp->SpawnID) || std::fabs(sp->X - s_ground.x) > 1.0f
		|| std::fabs(sp->Y - s_ground.y) > 1.0f || std::fabs(sp->Z - s_ground.z) > 1.0f)
		s_ground.cells.clear();

	s_ground.spawn = static_cast<int>(sp->SpawnID);
	s_ground.x = sp->X;
	s_ground.y = sp->Y;
	s_ground.z = sp->Z;

	const float h = gpu::BodyHeight(sp);
	const float floor = FloorBelow(sp->X, sp->Y, sp->Z + 0.5f);
	s_ground.ground = (floor > kNoFloor && floor <= sp->Z + 0.5f && sp->Z - floor <= std::max(h, 6.0f) * 2.0f)
		? floor : LegacyFeetZ(sp);
	return s_ground.ground;
}

static float GroundAt(float x, float y, float ground, float radius)
{
	const int64_t qx = static_cast<int64_t>(std::floor(x * 2.0f));
	const int64_t qy = static_cast<int64_t>(std::floor(y * 2.0f));
	const int64_t key = (qx << 32) ^ (qy & 0xffffffff);
	if (const auto it = s_ground.cells.find(key); it != s_ground.cells.end())
		return it->second;

	const float reach = std::max(2.0f, radius * 0.75f + 1.5f);
	const float floor = FloorBelow(x, y, ground + reach);
	const float z = (floor > kNoFloor && floor <= ground + reach && floor >= ground - reach * 1.5f) ? floor : ground;
	s_ground.cells.emplace(key, z);
	return z;
}

static void ColorOf(const Settings& c, const PlayerClient* sp, float out[4])
{
	if (c.attackRed && pEverQuestInfo && pEverQuestInfo->bAutoAttack)
	{
		out[0] = 1.0f; out[1] = 0.15f; out[2] = 0.1f; out[3] = 1.0f;
		return;
	}
	if (c.attackRed && pEverQuestInfo && pEverQuestInfo->bAutoRangeAttack)
	{
		out[0] = 0.15f; out[1] = 0.45f; out[2] = 1.0f; out[3] = 1.0f;
		return;
	}
	out[3] = 1.0f;
	if (c.colorMode == Color_Con)
	{
		UnpackArgb(ConColorToARGB(ConColor(const_cast<PlayerClient*>(sp))), out);
		return;
	}
	if (c.colorMode == Color_Class)
	{
		if (const eqgfx::gpu::ClassFx* fx = eqgfx::gpu::FindClassFxById(sp->GetClass()))
		{
			std::copy(fx->defs[0].rgba, fx->defs[0].rgba + 3, out);
			return;
		}
		out[0] = out[1] = out[2] = 0.75f;
		return;
	}
	if (c.colorMode == Color_Health)
	{
		const float hp = sp->HPMax > 0
			? std::clamp(static_cast<float>(sp->HPCurrent) / static_cast<float>(sp->HPMax), 0.0f, 1.0f) : 1.0f;
		out[0] = hp > 0.5f ? (1.0f - hp) * 2.0f : 1.0f;
		out[1] = hp > 0.5f ? 1.0f : hp * 2.0f;
		out[2] = 0.1f;
		return;
	}
	std::copy(c.custom, c.custom + 4, out);
}

static float RadiusOf(const Settings& c, const PlayerClient* sp)
{
	const float base = c.scaleToBody ? std::max(2.5f, gpu::BodyHeight(sp) * 0.6f) : c.fixedRadius;
	return base * c.size;
}

static FxInstance Base(const Settings& c, const PlayerClient* sp, float ground, const float rgba[4], float alpha)
{
	FxInstance fx = {};
	fx.pos[0] = sp->X; fx.pos[1] = sp->Y; fx.pos[2] = ground + kLift + c.height;
	fx.radius = RadiusOf(c, sp);
	fx.width = c.thickness;
	fx.speed = 1.0f;
	fx.segments = static_cast<uint32_t>(c.smoothness);
	fx.flags = (c.glow ? eqgfx::gpu::FxFlag_Additive : 0u) | (c.throughWalls ? eqgfx::gpu::FxFlag_NoDepth : 0u);
	fx.rgba[0] = rgba[0]; fx.rgba[1] = rgba[1]; fx.rgba[2] = rgba[2]; fx.rgba[3] = rgba[3] * alpha;
	return fx;
}

struct Pt
{
	float x, y;
};

struct Path
{
	std::vector<Pt> pts;
	bool closed = true;
	bool comet = false;
};

static float CometGain(float t, float head)
{
	float d = t - head;
	d -= std::floor(d);
	d = std::min(d, 1.0f - d);
	const float u = 1.0f - d * 2.0f;
	return 0.18f + 0.82f * u * u * u;
}

static Path Circle(float radius, int samples, float rot, bool comet)
{
	Path path;
	path.comet = comet;
	for (int i = 0; i < samples; ++i)
	{
		const float a = rot + kTau * static_cast<float>(i) / static_cast<float>(samples);
		path.pts.push_back({ std::cos(a) * radius, std::sin(a) * radius });
	}
	return path;
}

static Path Outline(const std::vector<Pt>& corners, int samples, bool closed)
{
	Path path;
	path.closed = closed;
	const int edges = static_cast<int>(corners.size()) - (closed ? 0 : 1);
	const int per = std::max(1, samples / std::max(1, edges));
	for (int e = 0; e < edges; ++e)
	{
		const Pt a = corners[e];
		const Pt b = corners[(e + 1) % corners.size()];
		for (int k = 0; k < per; ++k)
		{
			const float t = static_cast<float>(k) / static_cast<float>(per);
			path.pts.push_back({ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t });
		}
	}
	if (!closed && !corners.empty())
		path.pts.push_back(corners.back());
	return path;
}

static std::vector<Pt> Regular(int sides, float radius, float rot, int step = 1)
{
	std::vector<Pt> pts;
	for (int i = 0; i < sides; ++i)
	{
		const float a = rot + kTau * static_cast<float>((i * step) % sides) / static_cast<float>(sides);
		pts.push_back({ std::cos(a) * radius, std::sin(a) * radius });
	}
	return pts;
}

static Path Arc(float radius, float from, float to, int samples)
{
	Path path;
	path.closed = false;
	const int n = std::max(2, samples);
	for (int i = 0; i <= n; ++i)
	{
		const float a = from + (to - from) * static_cast<float>(i) / static_cast<float>(n);
		path.pts.push_back({ std::cos(a) * radius, std::sin(a) * radius });
	}
	return path;
}

static Path Line(Pt a, Pt b, int samples)
{
	return Outline({ a, b }, samples, false);
}

static void Emit(std::vector<FxInstance>& out, const FxInstance& base, const Path& path, const Settings& c,
	float ground, float radius, float head)
{
	const size_t n = path.pts.size();
	if (n < 2)
		return;
	const size_t count = path.closed ? n : n - 1;
	if (out.size() + count > eqgfx::gpu::kMaxInstances)
		return;

	auto lift = [&](const Pt& p, float out3[3]) {
		out3[0] = base.pos[0] + p.x;
		out3[1] = base.pos[1] + p.y;
		out3[2] = (c.terrain ? GroundAt(out3[0], out3[1], ground, radius) : ground) + kLift + c.height;
	};

	float a[3], b[3];
	lift(path.pts[0], a);
	for (size_t i = 0; i < count; ++i)
	{
		lift(path.pts[(i + 1) % n], b);
		FxInstance seg = base;
		seg.form = eqgfx::gpu::FxForm_Segment;
		seg.segments = 1;
		seg.flags &= ~static_cast<uint32_t>(eqgfx::gpu::FxFlag_Comet);
		std::copy(a, a + 3, seg.pos);
		std::copy(b, b + 3, seg.pos2);
		if (path.comet)
			seg.rgba[3] *= CometGain((static_cast<float>(i) + 0.5f) / static_cast<float>(count), head);
		out.push_back(seg);
		std::copy(b, b + 3, a);
	}
}

static bool NeedsPaths(const Settings& c)
{
	switch (c.style)
	{
	case Style_Sparks:
	case Style_Rune:
	case Style_Pulse:
		return false;
	case Style_Triple:
	case Style_Pentagon:
	case Style_Octagon:
	case Style_Star:
	case Style_Crosshair:
	case Style_Brackets:
		return true;
	default:
		return c.terrain;
	}
}

static void BuildPaths(const Settings& c, float radius, float tm, std::vector<Path>& paths)
{
	const int samples = c.smoothness;
	const float rot = tm * c.spin;
	switch (c.style)
	{
	case Style_Ring:
		paths.push_back(Circle(radius, samples, 0.0f, false));
		break;
	case Style_Double:
		paths.push_back(Circle(radius, samples, 0.0f, false));
		paths.push_back(Circle(radius * 0.75f, samples * 3 / 4, 0.0f, false));
		break;
	case Style_Triple:
		paths.push_back(Circle(radius, samples, 0.0f, false));
		paths.push_back(Circle(radius * 0.78f, samples * 3 / 4, 0.0f, false));
		paths.push_back(Circle(radius * 0.56f, samples / 2, 0.0f, false));
		break;
	case Style_Comet:
		paths.push_back(Circle(radius, samples, 0.0f, true));
		break;
	case Style_Triangle:
	case Style_Diamond:
	case Style_Hexagon:
	case Style_Pentagon:
	case Style_Octagon:
	{
		const int sides = c.style == Style_Triangle ? 3 : c.style == Style_Diamond ? 4 : c.style == Style_Pentagon ? 5
			: c.style == Style_Hexagon ? 6 : 8;
		paths.push_back(Outline(Regular(sides, radius, rot), samples, true));
		break;
	}
	case Style_Star:
		paths.push_back(Outline(Regular(5, radius, rot + kTau * 0.25f, 2), samples, true));
		paths.push_back(Circle(radius, samples, 0.0f, false));
		break;
	case Style_Crosshair:
		paths.push_back(Circle(radius * 0.85f, samples, 0.0f, false));
		for (int k = 0; k < 4; ++k)
		{
			const float a = rot + kTau * 0.25f * static_cast<float>(k);
			const Pt dir{ std::cos(a), std::sin(a) };
			paths.push_back(Line({ dir.x * radius * 0.55f, dir.y * radius * 0.55f },
				{ dir.x * radius * 1.3f, dir.y * radius * 1.3f }, 6));
		}
		break;
	case Style_Brackets:
		for (int k = 0; k < 4; ++k)
		{
			const float mid = rot + kTau * (0.125f + 0.25f * static_cast<float>(k));
			paths.push_back(Arc(radius, mid - 0.45f, mid + 0.45f, std::max(4, samples / 8)));
		}
		break;
	default:
		break;
	}
}

static void BuildArrow(std::vector<FxInstance>& out, const FxInstance& base, const Settings& c, const PlayerClient* sp,
	float ground, float radius)
{
	const float yaw = kTau * 0.25f - sp->Heading * (kTau / 512.0f);
	const Pt f{ std::cos(yaw), std::sin(yaw) };
	const Pt r{ std::sin(yaw), -std::cos(yaw) };
	const Pt tip{ f.x * radius * 1.45f, f.y * radius * 1.45f };
	const Pt back{ f.x * radius * 1.05f, f.y * radius * 1.05f };
	const float w = radius * 0.22f;
	const Path head = Outline({ { back.x + r.x * w, back.y + r.y * w }, tip, { back.x - r.x * w, back.y - r.y * w } },
		8, false);
	Emit(out, base, head, c, ground, radius, 0.0f);
}

void BuildTargetRing(std::vector<FxInstance>& out)
{
	const Settings c = Cfg();
	PlayerClient* target = pTarget.get();
	if (!c.enabled || !target || out.size() + 3 > eqgfx::gpu::kMaxInstances)
		return;
	if (c.hideSelf && pLocalPlayer && target->SpawnID == pLocalPlayer->SpawnID)
		return;

	float rgba[4];
	ColorOf(c, target, rgba);
	float alpha = c.opacity;
	const float tm = FxClockNow();
	if (c.pulse)
		alpha *= 0.45f + 0.55f * (0.5f + 0.5f * std::sin(tm * kTau * c.pulseRate));

	const float ground = TargetGround(target);
	FxInstance fx = Base(c, target, ground, rgba, alpha);
	const float radius = fx.radius;

	if (c.arrow)
		BuildArrow(out, fx, c, target, ground, radius);

	if (NeedsPaths(c))
	{
		std::vector<Path> paths;
		BuildPaths(c, radius, tm, paths);
		float head = tm * c.spin;
		head -= std::floor(head);
		for (const Path& path : paths)
			Emit(out, fx, path, c, ground, radius, head);
		return;
	}

	switch (c.style)
	{
	case Style_Ring:
		fx.form = eqgfx::gpu::FxForm_Ring;
		fx.p1 = c.spin; fx.p2 = 1.0f;
		out.push_back(fx);
		break;
	case Style_Double:
	{
		fx.form = eqgfx::gpu::FxForm_Ring;
		fx.p1 = c.spin; fx.p2 = 1.0f;
		out.push_back(fx);
		FxInstance inner = fx;
		inner.p1 = -c.spin;
		inner.p2 = 0.75f;
		inner.width = c.thickness * 0.7f;
		out.push_back(inner);
		break;
	}
	case Style_Comet:
		fx.form = eqgfx::gpu::FxForm_Ring;
		fx.flags |= eqgfx::gpu::FxFlag_Comet;
		fx.p1 = 0.0f; fx.p2 = 1.0f; fx.p3 = c.spin;
		out.push_back(fx);
		break;
	case Style_Sparks:
		fx.form = eqgfx::gpu::FxForm_Orbit;
		fx.p0 = 14.0f;
		fx.height = 0.8f;
		fx.speed = std::max(0.1f, std::fabs(c.spin) * 1.5f);
		out.push_back(fx);
		break;
	case Style_Rune:
		fx.form = eqgfx::gpu::FxForm_Rune;
		fx.p0 = 5.0f; fx.p1 = 2.0f; fx.p2 = 10.0f; fx.p3 = 0.0f;
		fx.speed = c.spin;
		fx.segments = 96;
		out.push_back(fx);
		break;
	case Style_Pulse:
		fx.form = eqgfx::gpu::FxForm_Bloom;
		fx.p0 = 3.0f;
		fx.speed = std::max(0.2f, c.spin);
		out.push_back(fx);
		break;
	case Style_Triangle:
	case Style_Diamond:
	case Style_Hexagon:
		fx.form = eqgfx::gpu::FxForm_Polygon;
		fx.p0 = c.style == Style_Triangle ? 3.0f : c.style == Style_Diamond ? 4.0f : 6.0f;
		fx.p1 = c.spin;
		fx.p2 = 1.0f;
		out.push_back(fx);
		break;
	default:
		break;
	}
}

void DrawTargetRingOptions()
{
	Settings c = Cfg();
	bool changed = false;

	changed |= ImGui::Checkbox("show a ring under my target", &c.enabled);
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::Combo("style", &c.style, kStyles, Style_Count);
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::Combo("color", &c.colorMode, kColorModes, Color_Count);
	if (c.colorMode == Color_Custom)
	{
		ImGui::SameLine();
		changed |= ImGui::ColorEdit4("##custom", c.custom, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar);
	}
	changed |= ImGui::Checkbox("red while attacking, blue on autofire", &c.attackRed);

	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("opacity", &c.opacity, 0.05f, 1.0f, "%.2f");
	changed |= ImGui::Checkbox("scale to the target's body", &c.scaleToBody);
	if (!c.scaleToBody)
	{
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.0f);
		changed |= ImGui::SliderFloat("##radius", &c.fixedRadius, 1.0f, 20.0f, "%.1f radius");
	}
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("size", &c.size, 0.3f, 3.0f, "%.2f");
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("thickness", &c.thickness, 0.03f, 0.6f, "%.2f");
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("spin", &c.spin, -3.0f, 3.0f, "%.2f");
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderFloat("height above floor", &c.height, 0.0f, 6.0f, "%.1f");
	changed |= ImGui::Checkbox("follow the terrain", &c.terrain);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("the ring bends over slopes and bumps instead of staying flat");
	ImGui::SetNextItemWidth(200.0f);
	changed |= ImGui::SliderInt("smoothness", &c.smoothness, 24, 128);
	changed |= ImGui::Checkbox("arrow showing where the target faces", &c.arrow);

	changed |= ImGui::Checkbox("pulse", &c.pulse);
	if (c.pulse)
	{
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.0f);
		changed |= ImGui::SliderFloat("##rate", &c.pulseRate, 0.2f, 4.0f, "%.1f / s");
	}
	changed |= ImGui::Checkbox("glow", &c.glow);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("through walls", &c.throughWalls);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("not on myself", &c.hideSelf);

	if (changed)
	{
		{
			std::scoped_lock lock(s_mutex);
			s_cfg = c;
		}
		FlushTargetRingSettings();
	}
}

void LoadTargetRingSettings()
{
	Settings c;
	c.enabled      = eqgfx::settings::Global().GetBool(kSection, "Enabled", c.enabled);
	c.style        = std::clamp(eqgfx::settings::Global().GetInt(kSection, "Style", c.style), 0, Style_Count - 1);
	c.colorMode    = std::clamp(eqgfx::settings::Global().GetInt(kSection, "Color", c.colorMode), 0, Color_Count - 1);
	c.custom[0]    = eqgfx::settings::Global().GetFloat(kSection, "CustomR", c.custom[0]);
	c.custom[1]    = eqgfx::settings::Global().GetFloat(kSection, "CustomG", c.custom[1]);
	c.custom[2]    = eqgfx::settings::Global().GetFloat(kSection, "CustomB", c.custom[2]);
	c.custom[3]    = eqgfx::settings::Global().GetFloat(kSection, "CustomA", c.custom[3]);
	c.opacity      = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Opacity", c.opacity), 0.05f, 1.0f);
	c.size         = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Size", c.size), 0.3f, 3.0f);
	c.thickness    = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Thickness", c.thickness), 0.03f, 0.6f);
	c.spin         = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Spin", c.spin), -3.0f, 3.0f);
	c.height       = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "Height", c.height), 0.0f, 6.0f);
	c.pulse        = eqgfx::settings::Global().GetBool(kSection, "Pulse", c.pulse);
	c.pulseRate    = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "PulseRate", c.pulseRate), 0.2f, 4.0f);
	c.glow         = eqgfx::settings::Global().GetBool(kSection, "Glow", c.glow);
	c.throughWalls = eqgfx::settings::Global().GetBool(kSection, "ThroughWalls", c.throughWalls);
	c.attackRed    = eqgfx::settings::Global().GetBool(kSection, "AttackRed", c.attackRed);
	c.hideSelf     = eqgfx::settings::Global().GetBool(kSection, "HideSelf", c.hideSelf);
	c.terrain      = eqgfx::settings::Global().GetBool(kSection, "Terrain", c.terrain);
	c.smoothness   = std::clamp(eqgfx::settings::Global().GetInt(kSection, "Smoothness", c.smoothness), 24, 128);
	c.scaleToBody  = eqgfx::settings::Global().GetBool(kSection, "ScaleToBody", c.scaleToBody);
	c.fixedRadius  = std::clamp(eqgfx::settings::Global().GetFloat(kSection, "FixedRadius", c.fixedRadius), 1.0f, 20.0f);
	c.arrow        = eqgfx::settings::Global().GetBool(kSection, "Arrow", c.arrow);
	std::scoped_lock lock(s_mutex);
	s_cfg = c;
}

void FlushTargetRingSettings()
{
	const Settings c = Cfg();
	eqgfx::settings::Section sec;
	sec.PutBool("Enabled", c.enabled);
	sec.PutInt("Style", c.style);
	sec.PutInt("Color", c.colorMode);
	sec.PutFloat("CustomR", c.custom[0]);
	sec.PutFloat("CustomG", c.custom[1]);
	sec.PutFloat("CustomB", c.custom[2]);
	sec.PutFloat("CustomA", c.custom[3]);
	sec.PutFloat("Opacity", c.opacity);
	sec.PutFloat("Size", c.size);
	sec.PutFloat("Thickness", c.thickness);
	sec.PutFloat("Spin", c.spin);
	sec.PutFloat("Height", c.height);
	sec.PutBool("Pulse", c.pulse);
	sec.PutFloat("PulseRate", c.pulseRate);
	sec.PutBool("Glow", c.glow);
	sec.PutBool("ThroughWalls", c.throughWalls);
	sec.PutBool("AttackRed", c.attackRed);
	sec.PutBool("HideSelf", c.hideSelf);
	sec.PutBool("Terrain", c.terrain);
	sec.PutInt("Smoothness", c.smoothness);
	sec.PutBool("ScaleToBody", c.scaleToBody);
	sec.PutFloat("FixedRadius", c.fixedRadius);
	sec.PutBool("Arrow", c.arrow);
	eqgfx::settings::Global().SetSection(kSection, std::move(sec));
}

} // namespace eqgfx
