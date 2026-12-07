#include <mq/Plugin.h>

#include "MeshFX.h"

#include <d3d11.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace eqgfx::gpu {

namespace {

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

constexpr double kTimeWrap = 16384.0;

struct CB
{
	float viewProj[16];
	float camPos[4];
	float tint[4];
	float glow[4];
	float params[4];
	float origin[4];
};
static_assert(sizeof(CB) == 144, "CB must match the HLSL cbuffer");
static_assert(sizeof(MeshVertex) == 32, "MeshVertex must match the input layout");

const char* kMeshShader = R"HLSL(
cbuffer MeshCB : register(b0)
{
    row_major float4x4 gViewProj;
    float4 gCamPos;
    float4 gTint;
    float4 gGlow;
    float4 gParams;
    float4 gOrigin;
};

Texture2D    gTex : register(t0);
SamplerState gSmp : register(s0);

struct VSIn
{
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv  : TEXCOORD0;
};

struct VSOut
{
    float4 pos  : SV_POSITION;
    float3 wpos : TEXCOORD1;
    float3 nrm  : NORMAL;
    float2 uv   : TEXCOORD0;
};

VSOut VSMain(VSIn v)
{
    VSOut o;
    o.pos  = mul(float4(v.pos, 1.0f), gViewProj);
    o.wpos = v.pos;
    o.nrm  = v.nrm;
    o.uv   = v.uv;
    return o;
}

float Hash3(float3 p)
{
    p = frac(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float Noise3(float3 x)
{
    float3 c = floor(x);
    float3 f = frac(x);
    f = f * f * (3.0f - 2.0f * f);
    float n000 = Hash3(c);
    float n100 = Hash3(c + float3(1.0f, 0.0f, 0.0f));
    float n010 = Hash3(c + float3(0.0f, 1.0f, 0.0f));
    float n110 = Hash3(c + float3(1.0f, 1.0f, 0.0f));
    float n001 = Hash3(c + float3(0.0f, 0.0f, 1.0f));
    float n101 = Hash3(c + float3(1.0f, 0.0f, 1.0f));
    float n011 = Hash3(c + float3(0.0f, 1.0f, 1.0f));
    float n111 = Hash3(c + float3(1.0f, 1.0f, 1.0f));
    float x00 = lerp(n000, n100, f.x);
    float x10 = lerp(n010, n110, f.x);
    float x01 = lerp(n001, n101, f.x);
    float x11 = lerp(n011, n111, f.x);
    return lerp(lerp(x00, x10, f.y), lerp(x01, x11, f.y), f.z);
}

float4 PSMain(VSOut i) : SV_TARGET
{
    float4 tex = gTex.Sample(gSmp, i.uv);
    clip(tex.a - 0.5f);
    clip(i.wpos.z - gParams.x);

    float3 q = i.wpos - gOrigin.xyz;

    float3 V = gCamPos.xyz - i.wpos;
    float vl = length(V);
    if (vl > 1e-4f)
        V = V / vl;
    else
        V = float3(0.0f, 0.0f, 1.0f);

    float3 N = i.nrm;
    float nl = length(N);
    if (nl > 1e-4f)
        N = N / nl;
    else
        N = V;
    if (dot(N, V) < 0.0f)
        N = -N;

    float3 Vh = float3(V.x, V.y, 0.0f);
    float hl = length(Vh);
    if (hl > 1e-4f)
        Vh = Vh / hl;
    else
        Vh = float3(0.0f, 0.0f, 0.0f);
    float3 L = normalize(float3(0.0f, 0.0f, 1.0f) + Vh * 0.7f + float3(Vh.y, -Vh.x, 0.0f) * 0.35f);

    float diff = saturate(dot(N, L));
    float rim  = pow(1.0f - saturate(dot(N, V)), 3.0f);
    float3 base = tex.rgb * gTint.rgb;
    float3 col  = base * (0.45f + 0.65f * diff) + rim * 0.18f * float3(0.85f, 0.9f, 1.0f);

    if (gParams.y > 0.0f)
    {
        float s = 1.0f - saturate((i.wpos.z - gParams.x) / gParams.y);
        s = s * s * (3.0f - 2.0f * s);
        float grain = Noise3(q * 9.0f) * 0.6f + Noise3(q * 23.0f) * 0.4f;
        float3 dirt = float3(0.25f, 0.18f, 0.11f) * (0.7f + 0.6f * grain) * (0.55f + 0.45f * diff);
        float amt = saturate(s * (0.8f + 0.35f * grain));
        col = lerp(col, dirt, amt);
    }

    float3 emis = gGlow.rgb * gGlow.a * (0.35f + rim * 1.4f);

    if (gParams.w > 0.0f)
    {
        float n = Noise3(q * 1.1f) * 0.65f + Noise3(q * 3.3f) * 0.35f;
        float t = gParams.w * 1.001f;
        clip(n - t);
        float edge = 1.0f - saturate((n - t) / 0.05f);
        float pulse = 0.85f + 0.15f * sin(gCamPos.w * 6.0f);
        emis += gGlow.rgb * edge * 2.0f * pulse;
    }

    float a = saturate(gParams.z);
    return float4((col + emis) * a, a);
}
)HLSL";

bool Compile(const char* src, const char* entry, const char* target, std::string& code, std::string& error)
{
	ID3DBlob* blob = nullptr;
	ID3DBlob* err = nullptr;
	const bool ok = SUCCEEDED(D3DCompile(src, std::strlen(src), "MeshFX", nullptr, nullptr, entry, target, 0, 0,
		&blob, &err)) && blob;
	if (ok)
		code.assign(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize());
	else
	{
		std::string msg;
		if (err && err->GetBufferSize())
			msg.assign(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize());
		while (!msg.empty() && (msg.back() == '\0' || msg.back() == '\n' || msg.back() == '\r'))
			msg.pop_back();
		error = std::string(entry) + ": " + (msg.empty() ? std::string("compile failed") : msg.substr(0, 300));
	}
	Rel(blob);
	Rel(err);
	return ok;
}

float Channel(uint32_t tint, int shift)
{
	return static_cast<float>((tint >> shift) & 0xFF) / 255.0f;
}

void BuildMips(const dds::Image& img, std::vector<std::vector<uint8_t>>& levels)
{
	uint32_t w = img.width;
	uint32_t h = img.height;
	std::vector<uint8_t> top(static_cast<size_t>(w) * h * 4);
	for (uint32_t y = 0; y < h; ++y)
		std::memcpy(top.data() + static_cast<size_t>(y) * w * 4, img.pixels.data() + static_cast<size_t>(y) * img.rowPitch,
			static_cast<size_t>(w) * 4);
	levels.clear();
	levels.push_back(std::move(top));
	while ((w > 1 || h > 1) && levels.size() < 15)
	{
		const uint32_t nw = std::max(1u, w / 2);
		const uint32_t nh = std::max(1u, h / 2);
		std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4);
		const uint8_t* src = levels.back().data();
		for (uint32_t y = 0; y < nh; ++y)
		{
			const uint32_t y0 = std::min(y * 2, h - 1);
			const uint32_t y1 = std::min(y * 2 + 1, h - 1);
			for (uint32_t x = 0; x < nw; ++x)
			{
				const uint32_t x0 = std::min(x * 2, w - 1);
				const uint32_t x1 = std::min(x * 2 + 1, w - 1);
				const uint8_t* a = src + (static_cast<size_t>(y0) * w + x0) * 4;
				const uint8_t* b = src + (static_cast<size_t>(y0) * w + x1) * 4;
				const uint8_t* c = src + (static_cast<size_t>(y1) * w + x0) * 4;
				const uint8_t* d = src + (static_cast<size_t>(y1) * w + x1) * 4;
				uint8_t* o = next.data() + (static_cast<size_t>(y) * nw + x) * 4;
				for (int k = 0; k < 4; ++k)
					o[k] = static_cast<uint8_t>((a[k] + b[k] + c[k] + d[k] + 2) >> 2);
			}
		}
		levels.push_back(std::move(next));
		w = nw;
		h = nh;
	}
}

ID3D11ShaderResourceView* CreateTextureSrv(ID3D11Device* device, const dds::Image& img)
{
	if (!device || !img.valid())
		return nullptr;
	DXGI_FORMAT fmt;
	uint32_t rows;
	uint32_t minPitch;
	switch (img.format)
	{
	case dds::Image::BC1:   fmt = DXGI_FORMAT_BC1_UNORM; rows = (img.height + 3) / 4; minPitch = (img.width + 3) / 4 * 8; break;
	case dds::Image::BC2:   fmt = DXGI_FORMAT_BC2_UNORM; rows = (img.height + 3) / 4; minPitch = (img.width + 3) / 4 * 16; break;
	case dds::Image::BC3:   fmt = DXGI_FORMAT_BC3_UNORM; rows = (img.height + 3) / 4; minPitch = (img.width + 3) / 4 * 16; break;
	case dds::Image::RGBA8: fmt = DXGI_FORMAT_R8G8B8A8_UNORM; rows = img.height; minPitch = img.width * 4; break;
	default: return nullptr;
	}
	if (img.rowPitch < minPitch || img.pixels.size() < static_cast<size_t>(img.rowPitch) * rows)
		return nullptr;

	std::vector<std::vector<uint8_t>> levels;
	std::vector<D3D11_SUBRESOURCE_DATA> subs;
	if (img.format == dds::Image::RGBA8)
	{
		BuildMips(img, levels);
		subs.resize(levels.size());
		for (size_t i = 0; i < levels.size(); ++i)
		{
			const uint32_t lw = std::max(1u, img.width >> i);
			subs[i].pSysMem = levels[i].data();
			subs[i].SysMemPitch = lw * 4;
			subs[i].SysMemSlicePitch = 0;
		}
	}
	else
	{
		subs.resize(1);
		subs[0].pSysMem = img.pixels.data();
		subs[0].SysMemPitch = img.rowPitch;
		subs[0].SysMemSlicePitch = 0;
	}

	D3D11_TEXTURE2D_DESC td = {};
	td.Width = img.width;
	td.Height = img.height;
	td.MipLevels = static_cast<UINT>(subs.size());
	td.ArraySize = 1;
	td.Format = fmt;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_IMMUTABLE;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	ID3D11Texture2D* tex = nullptr;
	if (FAILED(device->CreateTexture2D(&td, subs.data(), &tex)) || !tex)
		return nullptr;
	ID3D11ShaderResourceView* srv = nullptr;
	const HRESULT hr = device->CreateShaderResourceView(tex, nullptr, &srv);
	tex->Release();
	return SUCCEEDED(hr) ? srv : nullptr;
}

} // namespace

MeshFX::~MeshFX() { ReleaseAll(); }

void MeshFX::Fail(const std::string& msg)
{
	m_error = msg;
	m_failed = true;
	if (!m_reported)
	{
		m_reported = true;
		WriteChatf("\ag[MQEQGFX]\ax mesh shader: %s", m_error.c_str());
	}
}

void MeshFX::ReleaseAsset(Asset& a)
{
	Rel(a.ib);
	Rel(a.vb);
	for (ID3D11ShaderResourceView*& srv : a.textures)
		Rel(srv);
	a.textures.clear();
	a.uploaded = false;
}

void MeshFX::ReleaseObjects()
{
	for (Asset& a : m_assets)
		ReleaseAsset(a);
	Rel(m_vs); Rel(m_ps); Rel(m_layout); Rel(m_cb);
	Rel(m_sampler); Rel(m_blend);
	Rel(m_dss); Rel(m_dssNoWrite); Rel(m_raster);
	Rel(m_white);
	m_ready = false;
}

void MeshFX::ReleaseDeviceObjects()
{
	ReleaseObjects();
	Rel(m_ctx);
	m_device = nullptr;
	m_failed = false;
}

void MeshFX::ReleaseAll()
{
	ReleaseDeviceObjects();
	m_assets.clear();
}

bool MeshFX::CreateShaders()
{
	if (m_vsCode.empty() || m_psCode.empty())
	{
		std::string vs, ps, error;
		if (!Compile(kMeshShader, "VSMain", "vs_5_0", vs, error) || !Compile(kMeshShader, "PSMain", "ps_5_0", ps, error))
		{
			Fail(error);
			return false;
		}
		m_vsCode = std::move(vs);
		m_psCode = std::move(ps);
	}

	if (FAILED(m_device->CreateVertexShader(m_vsCode.data(), m_vsCode.size(), nullptr, &m_vs))
		|| FAILED(m_device->CreatePixelShader(m_psCode.data(), m_psCode.size(), nullptr, &m_ps)))
	{
		Fail("shader object creation failed");
		return false;
	}

	const D3D11_INPUT_ELEMENT_DESC il[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};
	if (FAILED(m_device->CreateInputLayout(il, 3, m_vsCode.data(), m_vsCode.size(), &m_layout)))
	{
		Fail("input layout creation failed");
		return false;
	}

	D3D11_BUFFER_DESC cbd = {};
	cbd.ByteWidth = sizeof(CB);
	cbd.Usage = D3D11_USAGE_DYNAMIC;
	cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&cbd, nullptr, &m_cb)))
	{
		Fail("constant buffer creation failed");
		return false;
	}
	return true;
}

bool MeshFX::CreateStates()
{
	D3D11_BLEND_DESC bd = {};
	bd.RenderTarget[0].BlendEnable = TRUE;
	bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	if (FAILED(m_device->CreateBlendState(&bd, &m_blend)))
	{
		Fail("blend state creation failed");
		return false;
	}

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthEnable = TRUE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	dd.StencilEnable = FALSE;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dss)))
	{
		Fail("depth state creation failed");
		return false;
	}
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dssNoWrite)))
	{
		Fail("no-write depth state creation failed");
		return false;
	}

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(m_device->CreateRasterizerState(&rd, &m_raster)))
	{
		Fail("rasterizer state creation failed");
		return false;
	}

	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_ANISOTROPIC;
	sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	sd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	sd.MaxAnisotropy = 8;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MinLOD = 0.0f;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(m_device->CreateSamplerState(&sd, &m_sampler)))
	{
		Fail("sampler creation failed");
		return false;
	}

	const uint32_t white = 0xFFFFFFFFu;
	D3D11_TEXTURE2D_DESC wd = {};
	wd.Width = 1;
	wd.Height = 1;
	wd.MipLevels = 1;
	wd.ArraySize = 1;
	wd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	wd.SampleDesc.Count = 1;
	wd.Usage = D3D11_USAGE_IMMUTABLE;
	wd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SUBRESOURCE_DATA wsd = {};
	wsd.pSysMem = &white;
	wsd.SysMemPitch = 4;
	ID3D11Texture2D* whiteTex = nullptr;
	if (FAILED(m_device->CreateTexture2D(&wd, &wsd, &whiteTex)) || !whiteTex)
	{
		Fail("white texture creation failed");
		return false;
	}
	const HRESULT hr = m_device->CreateShaderResourceView(whiteTex, nullptr, &m_white);
	whiteTex->Release();
	if (FAILED(hr))
	{
		Fail("white texture view creation failed");
		return false;
	}
	return true;
}

bool MeshFX::EnsureInit(ID3D11Device* device)
{
	if (m_ready && m_device == device)
		return true;
	if (!device)
	{
		m_error = "no d3d11 device";
		return false;
	}
	if (m_device && m_device != device)
		ReleaseDeviceObjects();
	if (m_failed && m_device == device)
		return false;

	m_device = device;
	if (!m_ctx)
		m_device->GetImmediateContext(&m_ctx);
	if (!m_ctx)
	{
		Fail("no immediate context");
		return false;
	}
	if (m_device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0)
	{
		Fail("device feature level below 11_0");
		return false;
	}

	ReleaseObjects();
	if (!CreateShaders() || !CreateStates())
	{
		ReleaseObjects();
		m_failed = true;
		return false;
	}

	m_error.clear();
	m_failed = false;
	m_ready = true;
	return true;
}

int MeshFX::AddAsset(const eqg::Model& model, const std::vector<dds::Image>& textures)
{
	if (model.vertices.empty() || model.indices.empty())
		return -1;

	Asset a;
	a.vertCount = static_cast<uint32_t>(model.vertices.size());
	a.model = model;
	a.images = textures;

	const uint32_t total = static_cast<uint32_t>(model.indices.size());
	for (const eqg::SubMesh& sm : model.submeshes)
	{
		if (sm.indexCount == 0 || sm.firstIndex >= total)
			continue;
		Part p;
		p.firstIndex = sm.firstIndex;
		p.indexCount = std::min(sm.indexCount, total - sm.firstIndex);
		p.texture = sm.materialIndex;
		if (sm.materialIndex >= 0 && static_cast<size_t>(sm.materialIndex) < model.materials.size())
			p.tint = model.materials[sm.materialIndex].tint;
		a.parts.push_back(p);
	}
	if (a.parts.empty())
	{
		Part p;
		p.firstIndex = 0;
		p.indexCount = total;
		a.parts.push_back(p);
	}

	m_assets.push_back(std::move(a));
	return static_cast<int>(m_assets.size() - 1);
}

bool MeshFX::HasAsset(int asset) const
{
	return asset >= 0 && static_cast<size_t>(asset) < m_assets.size();
}

bool MeshFX::Upload(Asset& a)
{
	ReleaseAsset(a);
	a.uploaded = true;
	if (!m_device || a.vertCount == 0 || a.model.indices.empty())
		return false;

	D3D11_BUFFER_DESC id = {};
	id.ByteWidth = static_cast<UINT>(a.model.indices.size() * sizeof(uint32_t));
	id.Usage = D3D11_USAGE_IMMUTABLE;
	id.BindFlags = D3D11_BIND_INDEX_BUFFER;
	D3D11_SUBRESOURCE_DATA isd = {};
	isd.pSysMem = a.model.indices.data();
	if (FAILED(m_device->CreateBuffer(&id, &isd, &a.ib)))
	{
		a.ib = nullptr;
		Fail("mesh index buffer creation failed");
		return false;
	}

	D3D11_BUFFER_DESC vd = {};
	vd.ByteWidth = static_cast<UINT>(static_cast<size_t>(a.vertCount) * sizeof(MeshVertex));
	vd.Usage = D3D11_USAGE_DYNAMIC;
	vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	vd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&vd, nullptr, &a.vb)))
	{
		a.vb = nullptr;
		Rel(a.ib);
		Fail("mesh vertex buffer creation failed");
		return false;
	}

	a.textures.assign(a.images.size(), nullptr);
	for (size_t i = 0; i < a.images.size(); ++i)
		a.textures[i] = CreateTextureSrv(m_device, a.images[i]);
	return true;
}

void MeshFX::Render(const MeshDraw* draws, size_t count, const float viewProj[16], const float camPos[3], double timeSec)
{
	if (!m_ready || !m_ctx || !draws || count == 0 || !viewProj || !camPos)
		return;
	if (count > kMaxMeshDraws)
		count = kMaxMeshDraws;

	auto drawAlpha = [](const MeshDraw& d) {
		return std::clamp(d.alpha * d.tint[3], 0.0f, 1.0f);
	};
	auto drawable = [&](const MeshDraw& d) {
		if (!HasAsset(d.asset) || !d.verts || d.vertCount == 0)
			return false;
		const Asset& a = m_assets[static_cast<size_t>(d.asset)];
		return d.vertCount == a.vertCount && drawAlpha(d) > 0.001f;
	};

	bool any = false;
	for (size_t i = 0; i < count; ++i)
	{
		if (!drawable(draws[i]))
			continue;
		Asset& a = m_assets[static_cast<size_t>(draws[i].asset)];
		if (!a.uploaded)
			Upload(a);
		if (a.vb && a.ib)
			any = true;
	}
	if (!any)
		return;

	D3D11_VIEWPORT vp = {};
	UINT vpCount = 1;
	m_ctx->RSGetViewports(&vpCount, &vp);
	if (vpCount == 0 || !(vp.Width > 0.0f) || !(vp.Height > 0.0f))
		return;

	ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
	ID3D11DepthStencilView* dsv = nullptr;
	m_ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
	if (!rtvs[0])
	{
		for (ID3D11RenderTargetView*& r : rtvs)
			Rel(r);
		Rel(dsv);
		return;
	}
	bool extraTargets = false;
	for (UINT i = 1; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
		if (rtvs[i])
			extraTargets = true;

	ID3D11InputLayout* oldLayout = nullptr;
	ID3D11Buffer* oldVb = nullptr;
	UINT oldVbStride = 0, oldVbOffset = 0;
	ID3D11Buffer* oldIb = nullptr;
	DXGI_FORMAT oldIbFormat = DXGI_FORMAT_UNKNOWN;
	UINT oldIbOffset = 0;
	D3D11_PRIMITIVE_TOPOLOGY oldTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ID3D11VertexShader* oldVs = nullptr;
	ID3D11HullShader* oldHs = nullptr;
	ID3D11DomainShader* oldDs = nullptr;
	ID3D11GeometryShader* oldGs = nullptr;
	ID3D11PixelShader* oldPs = nullptr;
	ID3D11Buffer* oldVsCb = nullptr;
	ID3D11Buffer* oldPsCb = nullptr;
	ID3D11ShaderResourceView* oldPsSrv = nullptr;
	ID3D11SamplerState* oldSampler = nullptr;
	ID3D11RasterizerState* oldRaster = nullptr;
	ID3D11BlendState* oldBlend = nullptr;
	float oldBlendFactor[4] = { 0, 0, 0, 0 };
	UINT oldSampleMask = 0xFFFFFFFF;
	ID3D11DepthStencilState* oldDss = nullptr;
	UINT oldStencilRef = 0;

	m_ctx->IAGetInputLayout(&oldLayout);
	m_ctx->IAGetVertexBuffers(0, 1, &oldVb, &oldVbStride, &oldVbOffset);
	m_ctx->IAGetIndexBuffer(&oldIb, &oldIbFormat, &oldIbOffset);
	m_ctx->IAGetPrimitiveTopology(&oldTopology);
	m_ctx->VSGetShader(&oldVs, nullptr, nullptr);
	m_ctx->HSGetShader(&oldHs, nullptr, nullptr);
	m_ctx->DSGetShader(&oldDs, nullptr, nullptr);
	m_ctx->GSGetShader(&oldGs, nullptr, nullptr);
	m_ctx->PSGetShader(&oldPs, nullptr, nullptr);
	m_ctx->VSGetConstantBuffers(0, 1, &oldVsCb);
	m_ctx->PSGetConstantBuffers(0, 1, &oldPsCb);
	m_ctx->PSGetShaderResources(0, 1, &oldPsSrv);
	m_ctx->PSGetSamplers(0, 1, &oldSampler);
	m_ctx->RSGetState(&oldRaster);
	m_ctx->OMGetBlendState(&oldBlend, oldBlendFactor, &oldSampleMask);
	m_ctx->OMGetDepthStencilState(&oldDss, &oldStencilRef);

	if (extraTargets)
		m_ctx->OMSetRenderTargets(1, rtvs, dsv);

	const float blendFactor[4] = { 0, 0, 0, 0 };
	m_ctx->IASetInputLayout(m_layout);
	m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_ctx->VSSetShader(m_vs, nullptr, 0);
	m_ctx->HSSetShader(nullptr, nullptr, 0);
	m_ctx->DSSetShader(nullptr, nullptr, 0);
	m_ctx->GSSetShader(nullptr, nullptr, 0);
	m_ctx->PSSetShader(m_ps, nullptr, 0);
	m_ctx->VSSetConstantBuffers(0, 1, &m_cb);
	m_ctx->PSSetConstantBuffers(0, 1, &m_cb);
	m_ctx->PSSetSamplers(0, 1, &m_sampler);
	m_ctx->RSSetState(m_raster);
	m_ctx->OMSetBlendState(m_blend, blendFactor, 0xFFFFFFFF);

	CB cb = {};
	std::memcpy(cb.viewProj, viewProj, sizeof(cb.viewProj));
	cb.camPos[0] = camPos[0];
	cb.camPos[1] = camPos[1];
	cb.camPos[2] = camPos[2];
	cb.camPos[3] = static_cast<float>(timeSec - std::floor(timeSec / kTimeWrap) * kTimeWrap);

	const UINT stride = sizeof(MeshVertex);
	const UINT offset = 0;
	for (size_t i = 0; i < count; ++i)
	{
		const MeshDraw& d = draws[i];
		if (!drawable(d))
			continue;
		Asset& a = m_assets[static_cast<size_t>(d.asset)];
		if (!a.vb || !a.ib)
			continue;

		D3D11_MAPPED_SUBRESOURCE map = {};
		if (FAILED(m_ctx->Map(a.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
			continue;
		std::memcpy(map.pData, d.verts, static_cast<size_t>(a.vertCount) * sizeof(MeshVertex));
		m_ctx->Unmap(a.vb, 0);

		const float alpha = drawAlpha(d);
		m_ctx->IASetVertexBuffers(0, 1, &a.vb, &stride, &offset);
		m_ctx->IASetIndexBuffer(a.ib, DXGI_FORMAT_R32_UINT, 0);
		m_ctx->OMSetDepthStencilState(alpha >= 0.99f ? m_dss : m_dssNoWrite, 0);

		for (int k = 0; k < 4; ++k)
			cb.glow[k] = d.glow[k];
		cb.params[0] = d.clipZ;
		cb.params[1] = d.soilBand;
		cb.params[2] = alpha;
		cb.params[3] = std::clamp(d.dissolve, 0.0f, 1.0f);
		double sum[3] = { 0.0, 0.0, 0.0 };
		for (uint32_t v = 0; v < a.vertCount; ++v)
		{
			sum[0] += d.verts[v].px;
			sum[1] += d.verts[v].py;
			sum[2] += d.verts[v].pz;
		}
		for (int k = 0; k < 3; ++k)
			cb.origin[k] = static_cast<float>(sum[k] / static_cast<double>(a.vertCount));
		cb.origin[3] = 0.0f;

		for (const Part& p : a.parts)
		{
			cb.tint[0] = d.tint[0] * Channel(p.tint, 16);
			cb.tint[1] = d.tint[1] * Channel(p.tint, 8);
			cb.tint[2] = d.tint[2] * Channel(p.tint, 0);
			cb.tint[3] = 1.0f;
			if (FAILED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
				continue;
			std::memcpy(map.pData, &cb, sizeof(cb));
			m_ctx->Unmap(m_cb, 0);

			ID3D11ShaderResourceView* srv = m_white;
			if (p.texture >= 0 && static_cast<size_t>(p.texture) < a.textures.size() && a.textures[p.texture])
				srv = a.textures[p.texture];
			m_ctx->PSSetShaderResources(0, 1, &srv);
			m_ctx->DrawIndexed(p.indexCount, p.firstIndex, 0);
		}
	}

	m_ctx->IASetInputLayout(oldLayout);
	m_ctx->IASetVertexBuffers(0, 1, &oldVb, &oldVbStride, &oldVbOffset);
	m_ctx->IASetIndexBuffer(oldIb, oldIbFormat, oldIbOffset);
	m_ctx->IASetPrimitiveTopology(oldTopology);
	m_ctx->VSSetShader(oldVs, nullptr, 0);
	m_ctx->HSSetShader(oldHs, nullptr, 0);
	m_ctx->DSSetShader(oldDs, nullptr, 0);
	m_ctx->GSSetShader(oldGs, nullptr, 0);
	m_ctx->PSSetShader(oldPs, nullptr, 0);
	m_ctx->VSSetConstantBuffers(0, 1, &oldVsCb);
	m_ctx->PSSetConstantBuffers(0, 1, &oldPsCb);
	m_ctx->PSSetShaderResources(0, 1, &oldPsSrv);
	m_ctx->PSSetSamplers(0, 1, &oldSampler);
	m_ctx->RSSetState(oldRaster);
	m_ctx->OMSetBlendState(oldBlend, oldBlendFactor, oldSampleMask);
	m_ctx->OMSetDepthStencilState(oldDss, oldStencilRef);
	if (extraTargets)
		m_ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);

	Rel(oldLayout); Rel(oldVb); Rel(oldIb);
	Rel(oldVs); Rel(oldHs); Rel(oldDs); Rel(oldGs); Rel(oldPs);
	Rel(oldVsCb); Rel(oldPsCb); Rel(oldPsSrv); Rel(oldSampler);
	Rel(oldRaster); Rel(oldBlend); Rel(oldDss);
	for (ID3D11RenderTargetView*& r : rtvs)
		Rel(r);
	Rel(dsv);
}

} // namespace eqgfx::gpu
