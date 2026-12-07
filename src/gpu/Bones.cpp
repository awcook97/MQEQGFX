#include "Bones.h"

#include "../MQEQGFX.h"
#include "../PatternScan.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <string>
#include <mutex>
#include <unordered_map>

namespace eqgfx::gpu {

namespace {

using Vec3 = std::array<float, 3>;

constexpr int    kMaxBoneScan = 512;
constexpr size_t kMaxTagLen = 96;
constexpr int    kMaxExtraChains = 2;
constexpr float  kMinEnvelope = 6.0f;

struct Tagged
{
	CBoneInterface* bone = nullptr;
	std::string     name;
	std::string     core;
	std::string     compact;
};

struct Joint
{
	bool            ok = false;
	Vec3            p = { 0.0f, 0.0f, 0.0f };
	CBoneInterface* bone = nullptr;
};

struct Skeleton
{
	Joint pelvis, chest, chest1, chest2, neck, head;
	Joint clav[2], upper[2], fore[2], hand[2], finger[2];
	Joint thigh[2], calf[2], foot[2], toe[2];
	bool  fromSlots = false;
};

Vec3 Add(const Vec3& a, const Vec3& b) { return { a[0] + b[0], a[1] + b[1], a[2] + b[2] }; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
Vec3 Mul(const Vec3& a, float s) { return { a[0] * s, a[1] * s, a[2] * s }; }
Vec3 Lerp(const Vec3& a, const Vec3& b, float t) { return Add(a, Mul(Sub(b, a), t)); }
float Len(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

Vec3 NormOr(const Vec3& a, const Vec3& fallback)
{
	const float l = Len(a);
	if (!(l > 1e-5f))
		return fallback;
	return Mul(a, 1.0f / l);
}

bool Finite(const CVector3& v)
{
	return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z)
		&& std::fabs(v.X) < 1.0e6f && std::fabs(v.Y) < 1.0e6f && std::fabs(v.Z) < 1.0e6f;
}

void Blank(CVector3& v)
{
	const float none = std::numeric_limits<float>::quiet_NaN();
	v.Set(none, none, none);
}

bool WorldOfBone(CActorInterface* actor, CBoneInterface* bone, CVector3& v)
{
	Blank(v);
	if (!bone)
		return false;
	actor->GetBoneWorldPosition(bone, &v, false);
	return Finite(v);
}

bool WorldOfSlot(CActorInterface* actor, int slot, CVector3& v)
{
	Blank(v);
	actor->GetBoneWorldPosition(slot, &v, false);
	return Finite(v);
}

std::string NormalizeTag(const char* tag)
{
	std::string s;
	for (size_t i = 0; i < kMaxTagLen && tag[i]; ++i)
		s.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(tag[i]))));
	if (s.size() > 4 && s.compare(s.size() - 4, 4, "_DAG") == 0)
		s.erase(s.size() - 4);
	return s;
}

void CollectTagged(CActorInterface* actor, std::vector<Tagged>& out)
{
	const int n = actor->GetNumberOfBones();
	if (n <= 0)
		return;
	const int count = std::min(n, kMaxBoneScan);
	out.reserve(static_cast<size_t>(count));
	for (int i = 0; i < count; ++i)
	{
		CBoneInterface* bone = actor->GetBone(i);
		if (!bone)
			continue;
		const char* tag = bone->GetTag();
		if (!tag || !tag[0])
			continue;
		Tagged t;
		t.bone = bone;
		t.name = NormalizeTag(tag);
		if (t.name.empty())
			continue;
		bool decoy = false;
		for (const char* bad : { "POINT", "ROBE", "TORCH", "WEAPON", "SHIELD", "HOLSTER", "NULL", "TIP", "BUSINESSEND",
				 "CAM", "EYEPOINT", "_NAME", "ROOT", "ACC" })
			if (t.name.find(bad) != std::string::npos)
			{
				decoy = true;
				break;
			}
		if (decoy)
			continue;
		if (t.name.size() > 3)
			t.core = t.name.substr(3);
		for (char c : t.name)
			if (c != '_' && c != ' ' && c != '-')
				t.compact.push_back(c);
		out.push_back(std::move(t));
	}
}

CBoneInterface* FindBone(const std::vector<Tagged>& bones, const std::vector<std::string>& exact, const char* keyword,
	char side)
{
	for (const std::string& want : exact)
		for (const Tagged& t : bones)
			if (t.core == want || t.name == want || t.compact == want)
				return t.bone;
	for (const std::string& want : exact)
		if (want.size() >= 6)
			for (const Tagged& t : bones)
				if (t.compact.size() > want.size() && t.compact.compare(t.compact.size() - want.size(), want.size(), want) == 0)
					return t.bone;
	if (!keyword)
		return nullptr;
	const std::string kw(keyword);
	for (const Tagged& t : bones)
	{
		const std::string& c = t.compact;
		const size_t at = c.find(kw);
		if (at == std::string::npos)
			continue;
		if (!side)
			return t.bone;
		const size_t end = at + kw.size();
		const bool before = at > 0 && c[at - 1] == side;
		const bool after = end < c.size() && c[end] == side;
		const bool word = c.find(side == 'L' ? "LEFT" : "RIGHT") != std::string::npos;
		if (before || after || word)
			return t.bone;
	}
	return nullptr;
}

std::string S(const char* a, char side)
{
	std::string s(a);
	s.push_back(side);
	return s;
}

bool ReadBone(CActorInterface* actor, CBoneInterface* bone, Joint& j)
{
	j.ok = false;
	CVector3 v;
	if (!WorldOfBone(actor, bone, v))
		return false;
	j.p = { v.X, v.Y, v.Z };
	j.ok = true;
	j.bone = bone;
	return true;
}

bool ReadSlot(CActorInterface* actor, int slot, Joint& j)
{
	j.ok = false;
	if (!actor->GetBoneByIndex(slot))
		return false;
	CVector3 v;
	if (!WorldOfSlot(actor, slot, v))
		return false;
	j.p = { v.X, v.Y, v.Z };
	j.ok = true;
	return true;
}

std::string Side(char s, const char* part)
{
	return std::string(s == 'L' ? "LEFT" : "RIGHT") + part;
}

CBoneInterface* FindAny(const std::vector<Tagged>& bones, const std::vector<std::string>& exact,
	std::initializer_list<const char*> keywords, char side)
{
	if (CBoneInterface* b = FindBone(bones, exact, nullptr, side))
		return b;
	for (const char* kw : keywords)
		if (CBoneInterface* b = FindBone(bones, {}, kw, side))
			return b;
	return nullptr;
}

void ReadNamed(CActorInterface* actor, const std::vector<Tagged>& bones, Skeleton& sk)
{
	ReadBone(actor, FindAny(bones, { "PEPELVIS", "PE", "PELVIS", "PEBIP01", "BIP01PELVIS" }, { "PELVIS" }, 0), sk.pelvis);
	ReadBone(actor, FindAny(bones, { "CHCHEST", "CH", "CHEST", "WAIST3", "SPINE2", "SPINE1", "WAIST2" }, { "CHEST", "SPINE" }, 0),
		sk.chest);
	ReadBone(actor, FindBone(bones, { "CHCHEST1" }, nullptr, 0), sk.chest1);
	ReadBone(actor, FindBone(bones, { "CHCHEST2" }, nullptr, 0), sk.chest2);
	ReadBone(actor, FindAny(bones, { "NENECK", "NE", "NECK" }, { "NECK" }, 0), sk.neck);
	ReadBone(actor, FindAny(bones, { "HEHEAD", "HE", "HEAD" }, { "HEAD" }, 0), sk.head);

	const char sides[2] = { 'L', 'R' };
	for (int k = 0; k < 2; ++k)
	{
		const char s = sides[k];
		ReadBone(actor, FindAny(bones, { S("BICLAV", s), S("CLAV", s), Side(s, "CLAVICLE") }, { "CLAV" }, s), sk.clav[k]);
		ReadBone(actor, FindAny(bones, { S("BIBICEP", s), S("BI_", s), S("BICEP", s), Side(s, "UPPERARM") },
			{ "BICEP", "UPPERARM" }, s), sk.upper[k]);
		ReadBone(actor, FindAny(bones, { S("FOFOREARM", s), S("FO_", s), S("FOREARM", s), Side(s, "FOREARM") },
			{ "FOREARM" }, s), sk.fore[k]);
		ReadBone(actor, FindAny(bones, { S("FIHAND", s), S("FI_", s), S("HAND", s), Side(s, "HAND") }, { "HAND", "WRIST" }, s),
			sk.hand[k]);
		ReadBone(actor, FindBone(bones, { S("FIFINGER", s) + "2", S("FIFINGER", s) + "1", S("FI_", s) + "2",
			Side(s, "MIDDLEB"), Side(s, "MIDDLEA") }, nullptr, 0), sk.finger[k]);
		ReadBone(actor, FindAny(bones, { S("THTHIGH", s), S("TH_", s), S("THIGH", s), Side(s, "THIGH") }, { "THIGH" }, s),
			sk.thigh[k]);
		ReadBone(actor, FindAny(bones, { S("CACALF", s), S("CA_", s), S("CALF", s), Side(s, "SHIN"), Side(s, "CALF") },
			{ "CALF", "SHIN" }, s), sk.calf[k]);
		ReadBone(actor, FindAny(bones, { S("BOFOOT", s), S("BO_", s), S("FOOT", s), Side(s, "FOOT") }, { "FOOT" }, s),
			sk.foot[k]);
		ReadBone(actor, FindAny(bones, { S("TOTOE", s), S("TO_", s), S("TOE", s), Side(s, "TOE") }, { "TOE" }, s), sk.toe[k]);
	}
}

bool NamedUsable(const Skeleton& sk)
{
	const bool spine = (sk.pelvis.ok || sk.chest.ok) && sk.head.ok;
	const bool leg = (sk.thigh[0].ok && sk.foot[0].ok) || (sk.thigh[1].ok && sk.foot[1].ok);
	return spine || leg;
}

void ReadSlots(CActorInterface* actor, Skeleton& sk)
{
	sk = Skeleton{};
	sk.fromSlots = true;
	ReadSlot(actor, eBonePelvis, sk.pelvis);
	ReadSlot(actor, eBoneChest, sk.chest);
	ReadSlot(actor, eBoneHead, sk.head);
	ReadSlot(actor, eBoneLeftShoulder, sk.upper[0]);
	ReadSlot(actor, eBoneRightShoulder, sk.upper[1]);
	ReadSlot(actor, eBoneLeftBracer, sk.hand[0]);
	ReadSlot(actor, eBoneRightBracer, sk.hand[1]);
	ReadSlot(actor, eBoneLeftGlove, sk.finger[0]);
	ReadSlot(actor, eBoneRightGlove, sk.finger[1]);
	ReadSlot(actor, eBoneLeftBoot, sk.foot[0]);
	ReadSlot(actor, eBoneRightBoot, sk.foot[1]);
}

void ToPlugin(Skeleton& sk)
{
	Joint* all[] = {
		&sk.pelvis, &sk.chest, &sk.chest1, &sk.chest2, &sk.neck, &sk.head,
		&sk.clav[0], &sk.clav[1], &sk.upper[0], &sk.upper[1], &sk.fore[0], &sk.fore[1],
		&sk.hand[0], &sk.hand[1], &sk.finger[0], &sk.finger[1],
		&sk.thigh[0], &sk.thigh[1], &sk.calf[0], &sk.calf[1], &sk.foot[0], &sk.foot[1], &sk.toe[0], &sk.toe[1],
	};
	for (Joint* j : all)
		if (j->ok)
			std::swap(j->p[0], j->p[1]);
}

bool PlausibleNearSpawn(const Skeleton& sk, PlayerClient* sp, float height)
{
	const Joint* ref = sk.pelvis.ok ? &sk.pelvis : (sk.chest.ok ? &sk.chest : (sk.head.ok ? &sk.head : nullptr));
	for (int k = 0; k < 2 && !ref; ++k)
		if (sk.thigh[k].ok)
			ref = &sk.thigh[k];
	for (int k = 0; k < 2 && !ref; ++k)
		if (sk.foot[k].ok)
			ref = &sk.foot[k];
	if (!ref)
		return false;
	const float h = std::max(height, kMinEnvelope);
	if (std::hypot(ref->p[0] - sp->X, ref->p[1] - sp->Y) > 1.0f * h + 2.0f)
		return false;
	if (std::fabs(ref->p[2] - sp->Z) > 1.5f * h + 3.0f)
		return false;
	return true;
}

void PushPoint(BoneChain& c, const Vec3& p, float r, float minGap)
{
	if (!c.pts.empty() && Len(Sub(p, c.pts.back())) < minGap)
	{
		c.radii.back() = std::max(c.radii.back(), r);
		return;
	}
	c.pts.push_back(p);
	c.radii.push_back(r);
}

void FinishChain(BoneChain& c, std::vector<BoneChain>& out)
{
	if (c.pts.size() < 2)
		return;
	float sum = 0.0f;
	for (float r : c.radii)
		sum += r;
	c.radius = sum / static_cast<float>(c.radii.size());
	out.push_back(std::move(c));
}

float SpawnHeight(PlayerClient* sp)
{
	return sp->AvatarHeight > 0.5f && sp->AvatarHeight < 200.0f ? sp->AvatarHeight : 6.0f;
}

void BuildChains(const Skeleton& sk, PlayerClient* sp, std::vector<BoneChain>& out)
{
	float bottom = 1.0e9f;
	for (int k = 0; k < 2; ++k)
	{
		if (sk.foot[k].ok) bottom = std::min(bottom, sk.foot[k].p[2]);
		if (sk.toe[k].ok) bottom = std::min(bottom, sk.toe[k].p[2]);
	}
	const Joint& low = sk.pelvis.ok ? sk.pelvis : sk.chest;
	float H = SpawnHeight(sp);
	if (sk.head.ok)
	{
		if (bottom > 1.0e8f && low.ok)
			bottom = low.p[2] - (sk.head.p[2] - low.p[2]) * 1.1f;
		if (bottom < 1.0e8f)
		{
			const float h = (sk.head.p[2] - bottom) / 0.88f;
			if (h > 0.5f)
				H = h;
		}
	}
	H = std::clamp(H, 0.5f, 200.0f);
	const float gap = 0.01f * H;
	const Vec3 up = { 0.0f, 0.0f, 1.0f };

	if ((sk.pelvis.ok || sk.chest.ok) && sk.head.ok)
	{
		BoneChain c;
		c.kind = BoneChainKind::Spine;
		if (sk.pelvis.ok) PushPoint(c, sk.pelvis.p, 0.10f * H, gap);
		if (sk.chest.ok) PushPoint(c, sk.chest.p, 0.115f * H, gap);
		if (sk.chest1.ok) PushPoint(c, sk.chest1.p, 0.11f * H, gap);
		if (sk.chest2.ok) PushPoint(c, sk.chest2.p, 0.10f * H, gap);
		if (sk.neck.ok) PushPoint(c, sk.neck.p, 0.045f * H, gap);
		const Vec3 below = c.pts.empty() ? Sub(sk.head.p, Mul(up, 0.1f * H)) : c.pts.back();
		PushPoint(c, sk.head.p, 0.065f * H, gap);
		const Vec3 dir = NormOr(Sub(sk.head.p, below), up);
		PushPoint(c, Add(sk.head.p, Mul(dir, 0.11f * H)), 0.04f * H, gap);
		FinishChain(c, out);
	}

	Vec3 side = { 1.0f, 0.0f, 0.0f };
	bool haveSide = false;
	if (sk.upper[0].ok && sk.upper[1].ok)
	{
		side = NormOr(Sub(sk.upper[0].p, sk.upper[1].p), side);
		haveSide = true;
	}
	else if (sk.foot[0].ok && sk.foot[1].ok)
	{
		side = NormOr(Sub(sk.foot[0].p, sk.foot[1].p), side);
		haveSide = true;
	}

	for (int k = 0; k < 2; ++k)
	{
		if (!sk.upper[k].ok || !(sk.hand[k].ok || sk.fore[k].ok))
			continue;
		BoneChain c;
		c.kind = k == 0 ? BoneChainKind::ArmLeft : BoneChainKind::ArmRight;
		if (sk.clav[k].ok) PushPoint(c, sk.clav[k].p, 0.04f * H, gap);
		PushPoint(c, sk.upper[k].p, 0.045f * H, gap);
		Vec3 elbow = sk.fore[k].ok ? sk.fore[k].p : Lerp(sk.upper[k].p, sk.hand[k].p, 0.5f);
		PushPoint(c, elbow, 0.037f * H, gap);
		if (sk.hand[k].ok)
		{
			PushPoint(c, sk.hand[k].p, 0.03f * H, gap);
			if (sk.finger[k].ok)
				PushPoint(c, sk.finger[k].p, 0.022f * H, gap);
			else
				PushPoint(c, Add(sk.hand[k].p, Mul(NormOr(Sub(sk.hand[k].p, elbow), Mul(up, -1.0f)), 0.06f * H)),
					0.022f * H, gap);
		}
		FinishChain(c, out);
	}

	for (int k = 0; k < 2; ++k)
	{
		Joint hip = sk.thigh[k];
		if (!hip.ok && sk.fromSlots && sk.pelvis.ok && haveSide && sk.foot[k].ok)
		{
			hip.p = Add(sk.pelvis.p, Mul(side, (k == 0 ? 1.0f : -1.0f) * 0.08f * H));
			hip.ok = true;
		}
		if (!hip.ok || !sk.foot[k].ok)
			continue;
		BoneChain c;
		c.kind = k == 0 ? BoneChainKind::LegLeft : BoneChainKind::LegRight;
		PushPoint(c, hip.p, 0.07f * H, gap);
		PushPoint(c, sk.calf[k].ok ? sk.calf[k].p : Lerp(hip.p, sk.foot[k].p, 0.5f), 0.05f * H, gap);
		PushPoint(c, sk.foot[k].p, 0.04f * H, gap);
		if (sk.toe[k].ok)
			PushPoint(c, sk.toe[k].p, 0.03f * H, gap);
		FinishChain(c, out);
	}
}

} // namespace

namespace {

struct GeoPt
{
	CBoneInterface* bone;
	Vec3            engine;
	float           s, f, t;
};

bool ReadGeometric(CActorInterface* actor, PlayerClient* sp, Skeleton& sk)
{
	sk = Skeleton{};
	const int n = std::min(actor->GetNumberOfBones(), kMaxBoneScan);
	if (n < 4)
		return false;
	const float h = sp->Heading * (6.2831853f / 512.0f);
	const float fx = std::sin(h), fy = std::cos(h);
	const float rx = std::cos(h), ry = -std::sin(h);
	std::vector<GeoPt> pts;
	pts.reserve(static_cast<size_t>(n));
	float minZ = 1.0e9f, maxZ = -1.0e9f;
	for (int i = 0; i < n; ++i)
	{
		CBoneInterface* bone = actor->GetBone(i);
		if (!bone)
			continue;
		CVector3 v;
		if (!WorldOfBone(actor, bone, v))
			continue;
		const float px = v.Y, py = v.X;
		const float dx = px - sp->X, dy = py - sp->Y;
		pts.push_back({ bone, { v.X, v.Y, v.Z }, dx * rx + dy * ry, dx * fx + dy * fy, v.Z });
		minZ = std::min(minZ, v.Z);
		maxZ = std::max(maxZ, v.Z);
	}
	const float H = maxZ - minZ;
	if (pts.size() < 4 || H < 0.5f || H > 400.0f)
		return false;
	for (GeoPt& g : pts)
		g.t = (g.t - minZ) / H;

	auto take = [](const GeoPt* g, Joint& j) {
		if (!g)
			return;
		j.ok = true;
		j.p = g->engine;
		j.bone = g->bone;
	};
	auto nearest = [&](float s, float t) -> const GeoPt* {
		const GeoPt* best = nullptr;
		float bd = 1.0e18f;
		for (const GeoPt& g : pts)
		{
			const float ds = (g.s - s) / H, dt = g.t - t;
			const float d = ds * ds + dt * dt;
			if (d < bd)
			{
				bd = d;
				best = &g;
			}
		}
		return best;
	};

	const GeoPt* head = nullptr;
	for (const GeoPt& g : pts)
		if (std::fabs(g.s) < 0.3f * H && (!head || g.t > head->t))
			head = &g;
	take(head, sk.head);
	take(nearest(0.0f, 0.45f), sk.pelvis);
	take(nearest(0.0f, 0.70f), sk.chest);
	take(nearest(0.0f, 0.84f), sk.neck);

	for (int k = 0; k < 2; ++k)
	{
		const float sg = k == 0 ? -1.0f : 1.0f;
		const GeoPt* hand = nullptr;
		for (const GeoPt& g : pts)
			if (g.t > 0.25f && g.t < 0.95f && g.s * sg > 0.0f && (!hand || g.s * sg > hand->s * sg))
				hand = &g;
		const GeoPt* foot = nullptr;
		for (const GeoPt& g : pts)
			if (g.t < 0.2f && g.s * sg > -0.02f * H && (!foot || g.t < foot->t))
				foot = &g;
		const GeoPt* shoulder = nearest(sg * 0.16f * H, 0.78f);
		const GeoPt* hip = nearest(sg * 0.09f * H, 0.46f);
		take(shoulder, sk.upper[k]);
		take(hand, sk.hand[k]);
		take(hip, sk.thigh[k]);
		take(foot, sk.foot[k]);
		if (sk.upper[k].ok && sk.hand[k].ok)
		{
			sk.fore[k].ok = true;
			sk.fore[k].p = Lerp(sk.upper[k].p, sk.hand[k].p, 0.5f);
		}
		if (sk.thigh[k].ok && sk.foot[k].ok)
		{
			sk.calf[k].ok = true;
			sk.calf[k].p = Lerp(sk.thigh[k].p, sk.foot[k].p, 0.5f);
		}
	}
	return sk.head.ok && (sk.pelvis.ok || sk.chest.ok);
}

struct Node
{
	CBoneInterface*  bone = nullptr;
	int              model = -1;
	std::string      tag;
	Vec3             p = { 0.0f, 0.0f, 0.0f };
	float            s = 0.0f, f = 0.0f;
	int              parent = -1;
	std::vector<int> kids;
	bool             decoy = false;
};

struct Tree
{
	std::vector<Node> nodes;
	float             minZ = 0.0f, maxZ = 0.0f, H = 1.0f;
	int               links = 0;
};

bool IsDecoyTag(const std::string& name)
{
	for (const char* bad : { "POINT", "ROBE", "TORCH", "WEAPON", "SHIELD", "HOLSTER", "NULL", "TIP", "BUSINESSEND",
			 "CAM", "EYEPOINT", "_NAME", "ROOT", "ACC" })
		if (name.find(bad) != std::string::npos)
			return true;
	return false;
}

bool InGraphics(uintptr_t addr)
{
	static const scan::Module g = scan::Graphics();
	return g.base && addr >= g.base && addr < g.base + g.size;
}

bool ReadTree(CActorInterface* actor, PlayerClient* sp, Tree& tree)
{
	tree = Tree{};
	const int n = std::min(actor->GetNumberOfBones(), kMaxBoneScan);
	if (n < 3)
		return false;
	std::unordered_map<CBoneInterface*, int> index;
	tree.nodes.reserve(static_cast<size_t>(n));
	const float h = sp->Heading * (6.2831853f / 512.0f);
	const float fx = std::sin(h), fy = std::cos(h);
	const float rx = std::cos(h), ry = -std::sin(h);
	tree.minZ = 1.0e9f;
	tree.maxZ = -1.0e9f;
	for (int i = 0; i < n; ++i)
	{
		CBoneInterface* bone = actor->GetBone(i);
		if (!bone || index.count(bone) || !InGraphics(*reinterpret_cast<const uintptr_t*>(bone)))
			continue;
		CVector3 v;
		if (!WorldOfBone(actor, bone, v))
			continue;
		Node nd;
		nd.bone = bone;
		nd.model = i;
		const char* tag = bone->GetTag();
		nd.tag = tag ? NormalizeTag(tag) : std::string();
		nd.decoy = IsDecoyTag(nd.tag);
		nd.p = { v.Y, v.X, v.Z };
		const float dx = nd.p[0] - sp->X, dy = nd.p[1] - sp->Y;
		nd.s = dx * rx + dy * ry;
		nd.f = dx * fx + dy * fy;
		index.emplace(bone, static_cast<int>(tree.nodes.size()));
		tree.nodes.push_back(std::move(nd));
	}
	for (Node& nd : tree.nodes)
	{
		CEQBone* parent = static_cast<CEQBone*>(nd.bone)->m_pBoneAttachedTo;
		if (!parent)
			continue;
		auto it = index.find(parent);
		if (it == index.end() || tree.nodes[it->second].bone == nd.bone)
			continue;
		nd.parent = it->second;
	}
	for (size_t i = 0; i < tree.nodes.size(); ++i)
	{
		int seen = 0;
		for (int p = tree.nodes[i].parent; p >= 0 && seen <= kMaxBoneScan; p = tree.nodes[p].parent)
			++seen;
		if (seen > kMaxBoneScan)
			tree.nodes[i].parent = -1;
	}
	for (size_t i = 0; i < tree.nodes.size(); ++i)
	{
		Node& nd = tree.nodes[i];
		if (nd.parent >= 0)
		{
			tree.nodes[nd.parent].kids.push_back(static_cast<int>(i));
			++tree.links;
		}
		if (!nd.decoy)
		{
			tree.minZ = std::min(tree.minZ, nd.p[2]);
			tree.maxZ = std::max(tree.maxZ, nd.p[2]);
		}
	}
	tree.H = tree.maxZ - tree.minZ;
	return tree.links >= 2 && tree.H > 0.3f && tree.H < 400.0f;
}

struct PlanChain
{
	BoneChainKind    kind = BoneChainKind::Extra;
	std::vector<int> model;
	float            r0 = 0.0f, r1 = 0.0f;
	bool             extend = false;
};

struct BonePlan
{
	std::vector<PlanChain>       chains;
	std::vector<CBoneInterface*> check;
	int                          boneCount = 0;
	float                        H = 1.0f;
	bool                         ok = false;
	bool                         quadruped = false;
	int                          leaves = 0;
	int                          feet = 0;
	uint32_t                     seen = 0;
	uint32_t                     retryAt = 0;
	uint32_t                     retryMs = 0;
};

std::unordered_map<CActorInterface*, BonePlan> s_plans;
std::mutex                                     s_planMutex;
uint32_t                                       s_planSweep = 0;

std::vector<int> Ancestors(const Tree& t, int i)
{
	std::vector<int> out;
	for (; i >= 0; i = t.nodes[i].parent)
		out.push_back(i);
	return out;
}

std::vector<int> TreePath(const Tree& t, int a, int b)
{
	const std::vector<int> up = Ancestors(t, a);
	std::vector<int> tail;
	int lca = -1;
	for (int j = b; j >= 0; j = t.nodes[j].parent)
	{
		if (std::find(up.begin(), up.end(), j) != up.end())
		{
			lca = j;
			break;
		}
		tail.push_back(j);
	}
	std::vector<int> out;
	if (lca < 0)
		return out;
	for (int i : up)
	{
		out.push_back(i);
		if (i == lca)
			break;
	}
	out.insert(out.end(), tail.rbegin(), tail.rend());
	return out;
}

float PathLength(const Tree& t, const std::vector<int>& path)
{
	float len = 0.0f;
	for (size_t i = 1; i < path.size(); ++i)
		len += Len(Sub(t.nodes[path[i]].p, t.nodes[path[i - 1]].p));
	return len;
}

int Degree(const Tree& t, int i)
{
	const Node& nd = t.nodes[i];
	int d = (nd.parent >= 0 && !t.nodes[nd.parent].decoy) ? 1 : 0;
	for (int k : nd.kids)
		if (!t.nodes[k].decoy)
			++d;
	return d;
}

bool HeadTag(const Node& nd)
{
	if (nd.tag.find("HEAD") != std::string::npos)
		return true;
	if (nd.tag.rfind("HE", 0) == 0 && nd.tag.rfind("HEEL", 0) != 0)
		return true;
	return nd.tag.size() > 5 && nd.tag.compare(3, 2, "HE") == 0 && nd.tag.compare(3, 4, "HEEL") != 0;
}

PlanChain MakePlanChain(const Tree& t, const std::vector<int>& path, BoneChainKind kind, float r0, float r1)
{
	PlanChain c;
	c.kind = kind;
	c.r0 = r0;
	c.r1 = r1;
	for (int i : path)
		if (!t.nodes[i].decoy)
			c.model.push_back(t.nodes[i].model);
	return c;
}

bool Classify(const Tree& t, BonePlan& plan)
{
	const float H = t.H;
	plan.H = H;
	const int n = static_cast<int>(t.nodes.size());

	std::vector<int> leaves;
	for (int i = 0; i < n; ++i)
		if (!t.nodes[i].decoy && Degree(t, i) == 1)
			leaves.push_back(i);
	plan.leaves = static_cast<int>(leaves.size());
	if (leaves.size() < 3)
		return false;

	std::vector<int> low;
	for (int i : leaves)
		if (t.nodes[i].p[2] - t.minZ < 0.15f * H)
			low.push_back(i);
	std::sort(low.begin(), low.end(), [&](int a, int b) { return t.nodes[a].p[2] < t.nodes[b].p[2]; });
	std::vector<int> feet;
	for (int i : low)
	{
		bool samePaw = false;
		for (int f : feet)
			if (Len(Sub(t.nodes[i].p, t.nodes[f].p)) < 0.12f * H)
				samePaw = true;
		if (!samePaw)
			feet.push_back(i);
	}
	plan.feet = static_cast<int>(feet.size());
	if (feet.size() < 2)
		return false;

	auto isFootLeaf = [&](int i) {
		for (int f : feet)
			if (Len(Sub(t.nodes[i].p, t.nodes[f].p)) < 0.12f * H)
				return true;
		return false;
	};

	int head = -1;
	for (int i = 0; i < n; ++i)
		if (!t.nodes[i].decoy && HeadTag(t.nodes[i]) && (head < 0 || t.nodes[i].p[2] > t.nodes[head].p[2]))
			head = i;
	if (head < 0)
	{
		float best = -1.0e9f;
		for (int i : leaves)
		{
			const Node& nd = t.nodes[i];
			if (isFootLeaf(i) || std::fabs(nd.s) > 0.3f * H)
				continue;
			const float score = (nd.p[2] - t.minZ) + 0.8f * nd.f;
			if (score > best)
			{
				best = score;
				head = i;
			}
		}
	}
	if (head < 0)
		return false;

	struct Leg
	{
		int              foot;
		int              join;
		int              hops;
		std::vector<int> chain;
	};
	std::vector<std::vector<int>> toHead;
	for (int f : feet)
		toHead.push_back(TreePath(t, f, head));
	std::vector<Leg> legs;
	for (size_t a = 0; a < feet.size(); ++a)
	{
		const std::vector<int>& pa = toHead[a];
		if (pa.size() < 3)
			continue;
		size_t joinAt = pa.size() - 1;
		for (size_t k = 1; k < pa.size() && joinAt == pa.size() - 1; ++k)
			for (size_t b = 0; b < feet.size(); ++b)
				if (b != a && std::find(toHead[b].begin(), toHead[b].end(), pa[k]) != toHead[b].end())
				{
					joinAt = k;
					break;
				}
		std::vector<int> chain(pa.begin(), pa.begin() + static_cast<std::ptrdiff_t>(joinAt) + 1);
		std::reverse(chain.begin(), chain.end());
		if (PathLength(t, chain) < 0.2f * H)
			continue;
		legs.push_back({ feet[a], pa[joinAt], static_cast<int>(pa.size() - 1 - joinAt), std::move(chain) });
	}
	if (legs.size() < 2 || legs.size() == 3)
		return false;

	std::sort(legs.begin(), legs.end(), [](const Leg& a, const Leg& b) { return a.hops > b.hops; });
	if (legs.size() == 2)
	{
		const Node& hip = t.nodes[legs.front().join];
		const Node& hd = t.nodes[head];
		const float run = std::hypot(hd.p[0] - hip.p[0], hd.p[1] - hip.p[1]);
		if (run > 1.3f * std::fabs(hd.p[2] - hip.p[2]))
			return false;
	}
	plan.quadruped = legs.size() >= 4;
	std::vector<char> used(static_cast<size_t>(n), 0);
	auto mark = [&](const std::vector<int>& path) {
		for (int i : path)
			used[i] = 1;
	};
	auto side = [&](const Leg& a, const Leg& b, BoneChainKind left, BoneChainKind right, float r0, float r1) {
		const bool aLeft = t.nodes[a.foot].s < t.nodes[b.foot].s;
		plan.chains.push_back(MakePlanChain(t, a.chain, aLeft ? left : right, r0, r1));
		plan.chains.push_back(MakePlanChain(t, b.chain, aLeft ? right : left, r0, r1));
		mark(a.chain);
		mark(b.chain);
	};

	int pelvis = legs.front().join;
	if (plan.quadruped)
	{
		side(legs[0], legs[1], BoneChainKind::LegLeft, BoneChainKind::LegRight, 0.08f * H, 0.035f * H);
		const size_t last = legs.size() - 1;
		side(legs[last - 1], legs[last], BoneChainKind::ArmLeft, BoneChainKind::ArmRight, 0.07f * H, 0.03f * H);
	}
	else
		side(legs[0], legs[1], BoneChainKind::LegLeft, BoneChainKind::LegRight, 0.07f * H, 0.03f * H);

	std::vector<int> spine = TreePath(t, pelvis, head);
	if (spine.size() < 2)
		return false;
	{
		PlanChain c = MakePlanChain(t, spine, BoneChainKind::Spine, (plan.quadruped ? 0.16f : 0.1f) * H, 0.05f * H);
		c.extend = true;
		plan.chains.push_back(std::move(c));
		mark(spine);
	}

	auto attachPath = [&](int leaf) -> std::vector<int> {
		std::vector<int> path = TreePath(t, leaf, head);
		size_t k = 0;
		while (k < path.size() && !used[path[k]])
			++k;
		if (k >= path.size())
			return {};
		std::vector<int> chain(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(k) + 1);
		std::reverse(chain.begin(), chain.end());
		return chain;
	};

	if (!plan.quadruped)
	{
		int best[2] = { -1, -1 };
		std::vector<int> bestPath[2];
		for (int i : leaves)
		{
			if (used[i] || isFootLeaf(i))
				continue;
			std::vector<int> path = attachPath(i);
			if (path.size() < 3 || PathLength(t, path) < 0.18f * H)
				continue;
			const float s = t.nodes[i].s;
			const int k = s < 0.0f ? 0 : 1;
			if (std::fabs(s) < 0.06f * H)
				continue;
			if (best[k] < 0 || std::fabs(s) > std::fabs(t.nodes[best[k]].s))
			{
				best[k] = i;
				bestPath[k] = std::move(path);
			}
		}
		for (int k = 0; k < 2; ++k)
			if (best[k] >= 0)
			{
				plan.chains.push_back(MakePlanChain(t, bestPath[k], k == 0 ? BoneChainKind::ArmLeft : BoneChainKind::ArmRight,
					0.045f * H, 0.022f * H));
				mark(bestPath[k]);
			}
	}

	struct Rest
	{
		int              leaf;
		float            len;
		std::vector<int> path;
	};
	std::vector<Rest> rest;
	for (int i : leaves)
		if (!used[i])
		{
			std::vector<int> path = attachPath(i);
			if (path.size() >= 2)
				rest.push_back({ i, PathLength(t, path), std::move(path) });
		}
	std::sort(rest.begin(), rest.end(), [](const Rest& a, const Rest& b) { return a.len > b.len; });
	const Node& pv = t.nodes[pelvis];
	for (Rest& r : rest)
	{
		r.path = attachPath(r.leaf);
		if (r.path.size() < 2)
			continue;
		const float len = PathLength(t, r.path);
		if (len < 0.02f * H)
			continue;
		const Node& tip = t.nodes[r.leaf];
		const Node& base = t.nodes[r.path.front()];
		BoneChainKind kind = BoneChainKind::Extra;
		float r0 = 0.03f * H, r1 = 0.015f * H;
		const bool nearPelvis = Len(Sub(base.p, pv.p)) < 0.2f * H;
		if (nearPelvis && tip.f < pv.f - 0.1f * H && len > 0.12f * H)
		{
			kind = BoneChainKind::Tail;
			r0 = 0.05f * H;
			r1 = 0.012f * H;
		}
		else if (len < 0.15f * H)
		{
			kind = BoneChainKind::Digit;
			r0 = 0.012f * H;
			r1 = 0.007f * H;
		}
		plan.chains.push_back(MakePlanChain(t, r.path, kind, r0, r1));
		mark(r.path);
	}
	return true;
}

BonePlan* PlanFor(CActorInterface* actor, PlayerClient* sp)
{
	const uint32_t now = static_cast<uint32_t>(EQGetTime());
	if (now - s_planSweep > 10000)
	{
		s_planSweep = now;
		for (auto it = s_plans.begin(); it != s_plans.end(); )
			it = (now - it->second.seen > 30000) ? s_plans.erase(it) : std::next(it);
	}
	const int count = std::min(actor->GetNumberOfBones(), kMaxBoneScan);
	uint32_t carriedRetryMs = 0;
	auto it = s_plans.find(actor);
	if (it != s_plans.end())
	{
		BonePlan& p = it->second;
		bool valid = p.boneCount == count;
		for (size_t i = 0; valid && i < p.check.size(); i += std::max<size_t>(1, p.check.size() / 8))
			valid = actor->GetBone(static_cast<int>(i)) == p.check[i];
		if (valid)
		{
			p.seen = now;
			if (p.ok || now < p.retryAt)
				return &p;
			carriedRetryMs = p.retryMs;
		}
		s_plans.erase(it);
	}
	BonePlan& p = s_plans[actor];
	p.boneCount = count;
	p.seen = now;
	p.check.resize(static_cast<size_t>(count));
	for (int i = 0; i < count; ++i)
		p.check[static_cast<size_t>(i)] = actor->GetBone(i);
	Tree tree;
	const bool moving = std::fabs(sp->SpeedRun) > 0.01f || std::hypot(sp->SpeedX, sp->SpeedY) > 0.01f;
	const bool built = ReadTree(actor, sp, tree) && Classify(tree, p);
	p.ok = built;
	if (p.ok && moving && !p.quadruped)
		p.ok = false;
	if (!p.ok)
	{
		p.chains.clear();
		if (built)
			p.retryMs = 1500;
		else
			p.retryMs = carriedRetryMs ? std::min<uint32_t>(carriedRetryMs * 2, 30000) : 1500;
		p.retryAt = now + p.retryMs;
	}
	return &p;
}

bool PlanChains(CActorInterface* actor, const BonePlan& plan, std::vector<BoneChain>& out, bool extrasOnly)
{
	const float gap = 0.01f * plan.H;
	for (const PlanChain& pc : plan.chains)
	{
		const bool extra = pc.kind == BoneChainKind::Tail || pc.kind == BoneChainKind::Digit || pc.kind == BoneChainKind::Extra;
		if (extrasOnly && !extra)
			continue;
		BoneChain c;
		c.kind = pc.kind;
		const size_t n = pc.model.size();
		for (size_t i = 0; i < n; ++i)
		{
			CBoneInterface* bone = actor->GetBone(pc.model[i]);
			CVector3 v;
			if (!WorldOfBone(actor, bone, v))
				continue;
			const float u = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
			PushPoint(c, { v.Y, v.X, v.Z }, pc.r0 + (pc.r1 - pc.r0) * u, gap);
		}
		if (pc.extend && c.pts.size() >= 2)
		{
			const Vec3 last = c.pts.back();
			const Vec3 dir = NormOr(Sub(last, c.pts[c.pts.size() - 2]), Vec3{ 0.0f, 0.0f, 1.0f });
			PushPoint(c, Add(last, Mul(dir, (plan.quadruped ? 0.14f : 0.1f) * plan.H)), 0.04f * plan.H, gap);
		}
		FinishChain(c, out);
	}
	return !out.empty();
}

bool Overlaps(const BoneChain& c, const std::vector<BoneChain>& existing, float tol)
{
	int close = 0;
	for (const auto& p : c.pts)
	{
		bool hit = false;
		for (const BoneChain& e : existing)
		{
			for (const auto& q : e.pts)
				if (Len(Sub(p, q)) < tol)
				{
					hit = true;
					break;
				}
			if (hit)
				break;
		}
		if (hit)
			++close;
	}
	return close * 5 >= static_cast<int>(c.pts.size()) * 3;
}

bool HorizontalSpine(const Skeleton& sk)
{
	const Joint& low = sk.pelvis.ok ? sk.pelvis : sk.chest;
	if (!low.ok || !sk.head.ok)
		return false;
	const float run = std::hypot(sk.head.p[0] - low.p[0], sk.head.p[1] - low.p[1]);
	const float rise = sk.head.p[2] - low.p[2];
	return run > 1.3f * std::fabs(rise);
}

bool TreeNearSpawn(const std::vector<BoneChain>& chains, PlayerClient* sp)
{
	const float H = std::max(SpawnHeight(sp), kMinEnvelope);
	for (const BoneChain& c : chains)
		if (c.kind == BoneChainKind::Spine && !c.pts.empty())
		{
			const auto& p = c.pts.front();
			return std::hypot(p[0] - sp->X, p[1] - sp->Y) <= 1.0f * H + 2.0f
				&& std::fabs(p[2] - sp->Z) <= 1.5f * H + 3.0f;
		}
	return false;
}

bool ChainOnSpawn(const BoneChain& c, PlayerClient* sp, float H)
{
	const float wide = 1.5f * H + 2.0f;
	const float tall = 1.5f * H + 3.0f;
	const float span = std::max(H, 4.0f);
	for (size_t i = 0; i < c.pts.size(); ++i)
	{
		const Vec3& p = c.pts[i];
		if (std::hypot(p[0] - sp->X, p[1] - sp->Y) > wide || std::fabs(p[2] - sp->Z) > tall)
			return false;
		if (i > 0 && Len(Sub(p, c.pts[i - 1])) > span)
			return false;
	}
	return c.pts.size() >= 2;
}

bool CoreChain(BoneChainKind kind)
{
	return kind == BoneChainKind::Spine || kind == BoneChainKind::LegLeft || kind == BoneChainKind::LegRight;
}

bool CullChains(std::vector<BoneChain>& chains, PlayerClient* sp)
{
	const float H = std::max(SpawnHeight(sp), kMinEnvelope);
	bool hadSpine = false;
	for (const BoneChain& c : chains)
		hadSpine = hadSpine || c.kind == BoneChainKind::Spine;

	std::vector<BoneChain> keep;
	keep.reserve(chains.size());
	int extras = 0;
	bool core = false;
	bool spine = false;
	for (BoneChain& c : chains)
	{
		if (c.kind == BoneChainKind::Digit)
			continue;
		if (c.kind == BoneChainKind::Extra && extras >= kMaxExtraChains)
			continue;
		if (!ChainOnSpawn(c, sp, H))
			continue;
		if (c.kind == BoneChainKind::Extra)
			++extras;
		core = core || CoreChain(c.kind);
		spine = spine || c.kind == BoneChainKind::Spine;
		keep.push_back(std::move(c));
	}
	chains = std::move(keep);
	if (!core || (hadSpine && !spine))
	{
		chains.clear();
		return false;
	}
	return true;
}

} // namespace

bool SpawnBoneChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out)
{
	out.clear();
	if (!sp)
		return false;
	CActorInterface* actor = sp->mActorClient.pActor;
	if (!actor)
		return false;

	std::vector<Tagged> bones;
	CollectTagged(actor, bones);

	Skeleton sk;
	if (!bones.empty())
		ReadNamed(actor, bones, sk);
	const bool named = NamedUsable(sk);
	if (named)
		ToPlugin(sk);
	const bool namedOk = named && PlausibleNearSpawn(sk, sp, SpawnHeight(sp)) && !HorizontalSpine(sk);

	std::vector<BoneChain> topo;
	bool quadruped = false;
	bool extrasOnly = false;
	{
		std::lock_guard<std::mutex> lock(s_planMutex);
		BonePlan* plan = PlanFor(actor, sp);
		if (plan && plan->ok)
		{
			quadruped = plan->quadruped;
			extrasOnly = namedOk && !quadruped;
			PlanChains(actor, *plan, topo, extrasOnly);
		}
	}
	if (!extrasOnly && !topo.empty() && !TreeNearSpawn(topo, sp))
		topo.clear();

	if (namedOk && !quadruped)
	{
		BuildChains(sk, sp, out);
		const float tol = 0.03f * SpawnHeight(sp);
		for (BoneChain& c : topo)
			if (!Overlaps(c, out, tol))
				out.push_back(std::move(c));
		if (CullChains(out, sp))
			return true;
	}
	else if (!topo.empty())
	{
		out = std::move(topo);
		if (CullChains(out, sp))
			return true;
	}

	ReadSlots(actor, sk);
	bool ok = sk.pelvis.ok && (sk.foot[0].ok || sk.foot[1].ok);
	if (ok)
	{
		ToPlugin(sk);
		ok = PlausibleNearSpawn(sk, sp, SpawnHeight(sp));
	}
	if (!ok && SpellFxAllModels() && ReadGeometric(actor, sp, sk))
	{
		ToPlugin(sk);
		ok = PlausibleNearSpawn(sk, sp, SpawnHeight(sp));
	}
	if (!ok)
		return false;

	BuildChains(sk, sp, out);
	return CullChains(out, sp);
}

bool SpawnCapsuleChains(eqlib::PlayerClient* sp, std::vector<BoneChain>& out)
{
	out.clear();
	if (!sp)
		return false;
	const float H = SpawnHeight(sp);
	float z0 = sp->Z;
	bool grounded = false;
	if (CDisplay* display = pDisplay.get())
	{
		const float f = display->GetFloorHeight(sp->Y, sp->X, sp->Z + 0.5f, 0.0f);
		if (f > -32000.0f && f <= sp->Z + 0.5f && sp->Z - f <= std::max(H, 6.0f) * 2.0f)
		{
			z0 = f;
			grounded = true;
		}
	}
	if (!grounded)
	{
		const float gap = sp->Z - sp->FloorHeight;
		if (gap >= -1.0f && gap <= H)
			z0 = sp->FloorHeight;
	}

	const float h = sp->Heading * (6.28318531f / 512.0f);
	const Vec3 fwd = { std::sin(h), std::cos(h), 0.0f };
	const Vec3 side = { std::cos(h), -std::sin(h), 0.0f };
	const Vec3 base = { sp->X, sp->Y, z0 };
	auto at = [&](float s, float f, float z) {
		return Add(base, Add(Add(Mul(side, s * H), Mul(fwd, f * H)), Vec3{ 0.0f, 0.0f, z * H }));
	};
	const float gap = 0.01f * H;

	{
		BoneChain c;
		c.kind = BoneChainKind::Spine;
		PushPoint(c, at(0.0f, 0.0f, 0.52f), 0.10f * H, gap);
		PushPoint(c, at(0.0f, 0.0f, 0.70f), 0.115f * H, gap);
		PushPoint(c, at(0.0f, 0.0f, 0.84f), 0.05f * H, gap);
		PushPoint(c, at(0.0f, 0.0f, 0.90f), 0.065f * H, gap);
		PushPoint(c, at(0.0f, 0.0f, 1.00f), 0.04f * H, gap);
		FinishChain(c, out);
	}
	for (int k = 0; k < 2; ++k)
	{
		const float sg = k == 0 ? 1.0f : -1.0f;
		BoneChain c;
		c.kind = k == 0 ? BoneChainKind::ArmLeft : BoneChainKind::ArmRight;
		PushPoint(c, at(sg * 0.19f, 0.0f, 0.81f), 0.045f * H, gap);
		PushPoint(c, at(sg * 0.22f, -0.02f, 0.63f), 0.037f * H, gap);
		PushPoint(c, at(sg * 0.23f, 0.02f, 0.46f), 0.03f * H, gap);
		PushPoint(c, at(sg * 0.23f, 0.03f, 0.39f), 0.022f * H, gap);
		FinishChain(c, out);
	}
	for (int k = 0; k < 2; ++k)
	{
		const float sg = k == 0 ? 1.0f : -1.0f;
		BoneChain c;
		c.kind = k == 0 ? BoneChainKind::LegLeft : BoneChainKind::LegRight;
		PushPoint(c, at(sg * 0.08f, 0.0f, 0.50f), 0.07f * H, gap);
		PushPoint(c, at(sg * 0.085f, 0.015f, 0.27f), 0.05f * H, gap);
		PushPoint(c, at(sg * 0.09f, 0.0f, 0.05f), 0.04f * H, gap);
		PushPoint(c, at(sg * 0.09f, 0.09f, 0.02f), 0.03f * H, gap);
		FinishChain(c, out);
	}
	return !out.empty();
}

void DescribeSpawnBones(eqlib::PlayerClient* sp, std::vector<std::string>& lines)
{
	lines.clear();
	if (!sp)
	{
		lines.push_back("no spawn");
		return;
	}
	CActorInterface* actor = sp->mActorClient.pActor;
	if (!actor)
	{
		lines.push_back("spawn has no actor");
		return;
	}
	std::vector<Tagged> bones;
	CollectTagged(actor, bones);
	char buf[256];
	std::snprintf(buf, sizeof(buf), "%s: %d bones, %zu usable tags", sp->Name, actor->GetNumberOfBones(), bones.size());
	lines.push_back(buf);

	Skeleton sk;
	if (!bones.empty())
		ReadNamed(actor, bones, sk);
	const bool named = NamedUsable(sk);
	if (!named)
		ReadSlots(actor, sk);
	const bool usable = named || (sk.fromSlots && sk.pelvis.ok && (sk.foot[0].ok || sk.foot[1].ok));
	ToPlugin(sk);
	bool plausible = usable && PlausibleNearSpawn(sk, sp, SpawnHeight(sp));
	std::string source = named ? "bone names" : (sk.fromSlots ? "attachment slots" : "none");
	if (!plausible && SpellFxAllModels() && ReadGeometric(actor, sp, sk))
	{
		ToPlugin(sk);
		plausible = PlausibleNearSpawn(sk, sp, SpawnHeight(sp));
		source = "bone positions (no known names)";
	}
	lines.push_back("source: " + source + (plausible ? "" : " (rejected, capsule fallback used)"));

	auto tagOf = [&](const Joint& j) -> std::string {
		if (!j.ok)
			return "-";
		for (const Tagged& t : bones)
			if (t.bone == j.bone)
				return t.name;
		return sk.fromSlots ? "slot" : "?";
	};
	auto line = [&](const char* label, const Joint& j) {
		if (j.ok)
			std::snprintf(buf, sizeof(buf), "  %-8s %-24s %+.1f %+.1f %+.1f", label, tagOf(j).c_str(),
				j.p[0] - sp->X, j.p[1] - sp->Y, j.p[2] - sp->Z);
		else
			std::snprintf(buf, sizeof(buf), "  %-8s missing", label);
		lines.push_back(buf);
	};
	line("pelvis", sk.pelvis);
	line("chest", sk.chest);
	line("head", sk.head);
	const char* side[2] = { "L", "R" };
	for (int k = 0; k < 2; ++k)
	{
		std::string l = side[k];
		line((l + " upper").c_str(), sk.upper[k]);
		line((l + " fore").c_str(), sk.fore[k]);
		line((l + " hand").c_str(), sk.hand[k]);
		line((l + " thigh").c_str(), sk.thigh[k]);
		line((l + " foot").c_str(), sk.foot[k]);
	}
	{
		std::lock_guard<std::mutex> lock(s_planMutex);
		Tree tree;
		const bool haveTree = ReadTree(actor, sp, tree);
		s_plans.erase(actor);
		const BonePlan* plan = PlanFor(actor, sp);
		if (haveTree && plan && plan->ok)
		{
			int count[8] = {};
			for (const PlanChain& c : plan->chains)
				++count[std::clamp(static_cast<int>(c.kind), 0, 7)];
			std::snprintf(buf, sizeof(buf),
				"hierarchy: %zu bones, %d links, %d end bones, %d feet, %s; chains: spine %d arms %d legs %d tails %d digits %d other %d",
				tree.nodes.size(), tree.links, plan->leaves, plan->feet, plan->quadruped ? "four-legged" : "upright", count[0],
				count[1] + count[2], count[3] + count[4], count[5], count[6], count[7]);
		}
		else
			std::snprintf(buf, sizeof(buf), "hierarchy: %s (%d end bones, %d feet found)",
				haveTree ? "not classified" : "unavailable", plan ? plan->leaves : 0, plan ? plan->feet : 0);
		lines.push_back(buf);
	}
	std::string some = "tags:";
	for (size_t i = 0; i < bones.size() && i < 40; ++i)
		some += " " + bones[i].name;
	lines.push_back(some);
}

} // namespace eqgfx::gpu
