#include "Rig.h"

#include "../MQEQGFX.h"
#include "../model/pfs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace eqgfx::gpu {

static std::string Upper(std::string s)
{
	for (char& c : s)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return s;
}

static void QuatMat(const float q[4], float R[9])
{
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y - z * w);     R[2] = 2 * (x * z + y * w);
	R[3] = 2 * (x * y + z * w);     R[4] = 1 - 2 * (x * x + z * z); R[5] = 2 * (y * z - x * w);
	R[6] = 2 * (x * z - y * w);     R[7] = 2 * (y * z + x * w);     R[8] = 1 - 2 * (x * x + y * y);
}

static void Mul3(const float* A, const float* B, float* o)
{
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			o[i * 3 + j] = A[i * 3 + 0] * B[0 * 3 + j] + A[i * 3 + 1] * B[1 * 3 + j] + A[i * 3 + 2] * B[2 * 3 + j];
}

static void Vec3(const float* A, const float* v, float* o)
{
	for (int i = 0; i < 3; ++i)
		o[i] = A[i * 3 + 0] * v[0] + A[i * 3 + 1] * v[1] + A[i * 3 + 2] * v[2];
}

static bool SampleQuat(const wld::Animation* an, size_t bone, float frame, float q[4], float t[3])
{
	if (!an || bone >= an->bones.size() || an->bones[bone].empty())
		return false;
	const std::vector<wld::AnimFrame>& frames = an->bones[bone];
	const size_t n = frames.size();
	const float f = std::fmod(std::max(frame, 0.0f), static_cast<float>(n));
	const size_t i0 = std::min(static_cast<size_t>(f), n - 1);
	const size_t i1 = (i0 + 1) % n;
	const float k = n > 1 ? f - static_cast<float>(i0) : 0.0f;
	const wld::AnimFrame& a = frames[i0];
	const wld::AnimFrame& b = frames[i1];
	const float dot = a.q[0] * b.q[0] + a.q[1] * b.q[1] + a.q[2] * b.q[2] + a.q[3] * b.q[3];
	const float s = dot < 0.0f ? -1.0f : 1.0f;
	for (int c = 0; c < 4; ++c)
		q[c] = a.q[c] * (1.0f - k) + b.q[c] * s * k;
	for (int c = 0; c < 3; ++c)
		t[c] = a.t[c] * (1.0f - k) + b.t[c] * k;
	return true;
}

static void Normalize(float q[4])
{
	float len = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
	len = len > 0.0f ? 1.0f / std::sqrt(len) : 1.0f;
	for (int c = 0; c < 4; ++c)
		q[c] *= len;
}

static void Place(const Rig& rig, const RigPlacement& at, const float m[3], float out[3], bool point)
{
	const float s = at.scale;
	const float cy = std::cos(at.yaw), sy = std::sin(at.yaw);
	const float cp = std::cos(at.pitch), sp = std::sin(at.pitch);
	const float mx = m[0] * (point ? s : 1.0f);
	const float my = m[1] * (point ? s : 1.0f);
	const float mz = (point ? (m[2] - rig.footZ) * s : m[2]);
	const float px = mx * cp + mz * sp;
	const float pz = -mx * sp + mz * cp;
	const float ex = px * cy - my * sy;
	const float ey = px * sy + my * cy;
	out[0] = ey + (point ? at.x : 0.0f);
	out[1] = ex + (point ? at.y : 0.0f);
	out[2] = pz + (point ? at.z : 0.0f);
}

const wld::Animation* Rig::Find(const std::string& c) const
{
	for (const wld::Animation& an : anims)
		if (an.code == c && an.frames > 1)
			return &an;
	return nullptr;
}

const wld::Animation* Rig::Find(std::initializer_list<const char*> codes) const
{
	for (const char* c : codes)
		if (const wld::Animation* an = Find(std::string(c)))
			return an;
	return nullptr;
}

int Rig::Bone(std::initializer_list<const char*> suffixes) const
{
	const std::string prefix = Upper(code);
	for (const char* want : suffixes)
		for (size_t b = 0; b < model.skeleton.size(); ++b)
		{
			std::string n = Upper(model.skeleton[b].name);
			if (n.compare(0, prefix.size(), prefix) == 0)
				n.erase(0, prefix.size());
			if (n.size() > 4 && n.compare(n.size() - 4, 4, "_DAG") == 0)
				n.erase(n.size() - 4);
			if (n == want)
				return static_cast<int>(b);
		}
	return -1;
}

float AnimFrames(const wld::Animation* an)
{
	return an ? static_cast<float>(std::max(an->frames, 1)) : 1.0f;
}

bool LoadRig(const std::string& archive, const std::string& wldName, const std::string& code, Rig& out, std::string& err)
{
	out = Rig{};
	out.code = Upper(code);
	std::string dir = gPathEverQuest;
	if (!dir.empty() && dir.back() != '\\' && dir.back() != '/')
		dir += '\\';

	pfs::Archive arc;
	std::vector<uint8_t> data;
	if (!arc.Open(dir + archive) || !arc.Extract(wldName, data))
	{
		err = archive + " not readable";
		return false;
	}
	if (!wld::ParseCharacter(data.data(), data.size(), code, out.model, err))
		return false;
	const size_t nv = out.model.vertices.size();
	if (out.model.skeleton.empty() || out.model.localVertices.size() != nv || out.model.vertexBone.size() != nv)
	{
		err = code + " has no bones";
		return false;
	}
	if (!wld::ParseAnimations(data.data(), data.size(), code, out.model.skeleton.size(), out.anims, err))
		return false;

	out.textures.assign(out.model.materials.size(), dds::Image{});
	for (size_t i = 0; i < out.model.materials.size(); ++i)
	{
		const std::string& tex = out.model.materials[i].diffuseTexture;
		if (tex.empty() || tex == "None")
			continue;
		std::vector<uint8_t> buf;
		if (arc.Extract(tex, buf))
			dds::ParseTexture(buf.data(), buf.size(), out.textures[i], out.model.materials[i].masked);
	}

	const size_t nb = out.model.skeleton.size();
	std::vector<char> done(nb, 0);
	bool progress = true;
	while (progress)
	{
		progress = false;
		for (size_t b = 0; b < nb; ++b)
		{
			if (done[b])
				continue;
			const int p = out.model.skeleton[b].parent;
			if (p >= 0 && (static_cast<size_t>(p) >= nb || !done[p]))
				continue;
			done[b] = 1;
			out.order.push_back(static_cast<int>(b));
			progress = true;
		}
	}
	out.footZ = out.model.minB[2];
	out.height = std::max(1.0f, out.model.maxB[2] - out.model.minB[2]);
	return true;
}

void PoseRig(const Rig& rig, const wld::Animation* an, float frame, const wld::Animation* blendAn, float blendFrame,
	float blend, RigPose& pose)
{
	const size_t nb = rig.model.skeleton.size();
	pose.R.assign(nb * 9, 0.0f);
	pose.T.assign(nb * 3, 0.0f);
	for (size_t b = 0; b < nb; ++b)
	{
		pose.R[b * 9] = 1.0f;
		pose.R[b * 9 + 4] = 1.0f;
		pose.R[b * 9 + 8] = 1.0f;
	}
	blend = std::clamp(blend, 0.0f, 1.0f);
	for (int b : rig.order)
	{
		const eqg::Bone& bone = rig.model.skeleton[b];
		float lR[9], lT[3];
		float qa[4], ta[3], qb[4], tb[3];
		const bool hasA = SampleQuat(an, static_cast<size_t>(b), frame, qa, ta);
		const bool hasB = blend > 0.0f && SampleQuat(blendAn, static_cast<size_t>(b), blendFrame, qb, tb);
		if (hasA || hasB)
		{
			float q[4], t[3];
			if (hasA && hasB)
			{
				const float dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
				const float s = dot < 0.0f ? -1.0f : 1.0f;
				for (int c = 0; c < 4; ++c)
					q[c] = qa[c] * (1.0f - blend) + qb[c] * s * blend;
				for (int c = 0; c < 3; ++c)
					t[c] = ta[c] * (1.0f - blend) + tb[c] * blend;
			}
			else if (hasA)
			{
				std::memcpy(q, qa, sizeof(q));
				std::memcpy(t, ta, sizeof(t));
			}
			else
			{
				std::memcpy(q, qb, sizeof(q));
				std::memcpy(t, tb, sizeof(t));
			}
			Normalize(q);
			QuatMat(q, lR);
			std::memcpy(lT, t, sizeof(lT));
		}
		else
		{
			std::memcpy(lR, bone.localR, sizeof(lR));
			std::memcpy(lT, bone.localT, sizeof(lT));
		}
		const int p = bone.parent;
		if (p < 0)
		{
			std::memcpy(&pose.R[b * 9], lR, sizeof(lR));
			std::memcpy(&pose.T[b * 3], lT, sizeof(lT));
		}
		else
		{
			Mul3(&pose.R[p * 9], lR, &pose.R[b * 9]);
			float rt[3];
			Vec3(&pose.R[p * 9], lT, rt);
			for (int c = 0; c < 3; ++c)
				pose.T[b * 3 + c] = rt[c] + pose.T[p * 3 + c];
		}
	}
}

void SkinRig(const Rig& rig, const RigPose& pose, const RigPlacement& at, std::vector<MeshVertex>& out)
{
	const size_t nb = rig.model.skeleton.size();
	const size_t nv = rig.model.localVertices.size();
	out.resize(nv);
	for (size_t i = 0; i < nv; ++i)
	{
		const eqg::Vertex& lv = rig.model.localVertices[i];
		const int b = rig.model.vertexBone[i];
		float mp[3] = { lv.px, lv.py, lv.pz }, mn[3] = { lv.nx, lv.ny, lv.nz };
		if (b >= 0 && static_cast<size_t>(b) < nb && pose.R.size() >= nb * 9)
		{
			float r[3];
			Vec3(&pose.R[b * 9], mp, r);
			for (int c = 0; c < 3; ++c)
				mp[c] = r[c] + pose.T[b * 3 + c];
			Vec3(&pose.R[b * 9], mn, r);
			std::memcpy(mn, r, sizeof(r));
		}
		float wp[3], wn[3];
		Place(rig, at, mp, wp, true);
		Place(rig, at, mn, wn, false);
		MeshVertex& v = out[i];
		v.px = wp[0]; v.py = wp[1]; v.pz = wp[2];
		v.nx = wn[0]; v.ny = wn[1]; v.nz = wn[2];
		v.u = lv.u; v.v = lv.v;
	}
}

bool RigBoneWorld(const Rig& rig, const RigPose& pose, const RigPlacement& at, int bone, float out[3])
{
	if (bone < 0 || static_cast<size_t>(bone) * 3 + 2 >= pose.T.size())
		return false;
	Place(rig, at, &pose.T[static_cast<size_t>(bone) * 3], out, true);
	return true;
}

} // namespace eqgfx::gpu
