#include <mq/Plugin.h>

#include "Shimmer.h"
#include "../PerfStats.h"
#include "StateGuard.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace eqgfx::gpu {

namespace {
struct CB
{
	float rect[4];
	float params[4];
};
}
static_assert(sizeof(CB) == 32, "shimmer cbuffer must be 32 bytes");

static const char kShader[] = R"(
cbuffer CB : register(b0)
{
    float4 gRect;
    float4 gParams;
};

Texture2D gScene : register(t0);
SamplerState gSamp : register(s0);

struct VSOut
{
    float4 pos : SV_Position;
    float2 local : TEXCOORD0;
};

static const float2 kCorner[6] = {
    float2(0, 0), float2(1, 0), float2(0, 1),
    float2(0, 1), float2(1, 0), float2(1, 1)
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 c = kCorner[vid % 6];
    float2 ndc = lerp(gRect.xy, gRect.zw, c);
    o.pos = float4(ndc, 0.5f, 1.0f);
    o.local = c;
    return o;
}

float hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float vnoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = hash21(i);
    float b = hash21(i + float2(1, 0));
    float c = hash21(i + float2(0, 1));
    float d = hash21(i + float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float4 PSMain(VSOut i) : SV_Target
{
    float2 l = i.local;
    float side = 1.0f - smoothstep(0.28f, 0.5f, abs(l.x - 0.5f));
    float rise = smoothstep(0.0f, 0.22f, l.y) * (1.0f - smoothstep(0.55f, 1.0f, l.y));
    float mask = side * rise;
    if (mask < 0.01f)
        discard;
    float t = gParams.y;
    float2 q = float2(l.x * 6.0f, l.y * 4.0f - t * 1.7f);
    float2 off;
    off.x = vnoise(q) + 0.5f * vnoise(q * 2.3f + 11.7f) - 0.75f;
    off.y = vnoise(q * 1.3f + 5.1f) + 0.5f * vnoise(q * 2.7f + 3.3f) - 0.75f;
    float2 suv = i.pos.xy * gParams.zw;
    float2 uv = saturate(suv + off * gParams.x * 0.011f * mask);
    float3 col = gScene.SampleLevel(gSamp, uv, 0).rgb;
    return float4(col, mask);
}
)";

static bool Compile(const char* entry, const char* target, ID3DBlob** blob, std::string& error)
{
	ID3DBlob* err = nullptr;
	const HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, "shimmer", nullptr, nullptr, entry, target,
		D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &err);
	if (FAILED(hr))
	{
		std::string msg = err ? std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize())
			: std::string("compile failed");
		for (char& c : msg)
			if (c == '\n' || c == '\r')
				c = ' ';
		error = std::string(entry) + ": " + msg.substr(0, 300);
		SafeRelease(err);
		return false;
	}
	SafeRelease(err);
	return true;
}

static DXGI_FORMAT ViewFormat(DXGI_FORMAT f)
{
	switch (f)
	{
	case DXGI_FORMAT_R8G8B8A8_TYPELESS:    return DXGI_FORMAT_R8G8B8A8_UNORM;
	case DXGI_FORMAT_B8G8R8A8_TYPELESS:    return DXGI_FORMAT_B8G8R8A8_UNORM;
	case DXGI_FORMAT_B8G8R8X8_TYPELESS:    return DXGI_FORMAT_B8G8R8X8_UNORM;
	case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
	case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
	default:                               return f;
	}
}

Shimmer::~Shimmer()
{
	ReleaseAll();
}

void Shimmer::Fail(const std::string& msg)
{
	m_error = msg;
	m_ready = false;
	m_failedDevice = m_device;
	if (!m_reported)
	{
		m_reported = true;
		WriteChatf("\ag[MQEQGFX]\ax heat shimmer: %s", msg.c_str());
	}
}

void Shimmer::ReleaseDeviceObjects()
{
	SafeRelease(m_vs);
	SafeRelease(m_ps);
	SafeRelease(m_cb);
	SafeRelease(m_copySrv);
	SafeRelease(m_copy);
	m_copyW = m_copyH = m_copyFormat = 0;
	SafeRelease(m_sampler);
	SafeRelease(m_blend);
	SafeRelease(m_dss);
	SafeRelease(m_raster);
	SafeRelease(m_ctx);
	m_device = nullptr;
	m_failedDevice = nullptr;
	m_ready = false;
}

void Shimmer::ReleaseAll()
{
	ReleaseDeviceObjects();
}

bool Shimmer::CreateObjects()
{
	ID3DBlob* vs = nullptr;
	ID3DBlob* ps = nullptr;
	std::string error;
	if (!Compile("VSMain", "vs_5_0", &vs, error) || !Compile("PSMain", "ps_5_0", &ps, error))
	{
		SafeRelease(vs);
		SafeRelease(ps);
		Fail(error);
		return false;
	}
	const bool shaders = SUCCEEDED(m_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_vs))
		&& SUCCEEDED(m_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_ps));
	SafeRelease(vs);
	SafeRelease(ps);
	if (!shaders)
	{
		Fail("shader object creation failed");
		return false;
	}

	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = sizeof(CB);
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&bd, nullptr, &m_cb)))
	{
		Fail("constant buffer creation failed");
		return false;
	}

	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(m_device->CreateSamplerState(&sd, &m_sampler)))
	{
		Fail("sampler creation failed");
		return false;
	}

	D3D11_BLEND_DESC bl = {};
	bl.RenderTarget[0].BlendEnable = TRUE;
	bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
	bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN
		| D3D11_COLOR_WRITE_ENABLE_BLUE;
	if (FAILED(m_device->CreateBlendState(&bl, &m_blend)))
	{
		Fail("blend state creation failed");
		return false;
	}

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthEnable = FALSE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
	if (FAILED(m_device->CreateDepthStencilState(&dd, &m_dss)))
	{
		Fail("depth state creation failed");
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
	return true;
}

bool Shimmer::EnsureInit(ID3D11Device* device)
{
	if (!device)
		return false;
	if (m_ready && m_device == device)
		return true;
	if (m_failedDevice == device)
		return false;
	if (m_device && m_device != device)
		ReleaseDeviceObjects();

	m_device = device;
	m_device->GetImmediateContext(&m_ctx);
	if (!m_ctx)
	{
		Fail("no immediate context");
		return false;
	}
	if (!CreateObjects())
	{
		ID3D11Device* failed = m_device;
		ReleaseDeviceObjects();
		m_failedDevice = failed;
		return false;
	}
	m_error.clear();
	m_ready = true;
	return true;
}

bool Shimmer::EnsureCopy(uint32_t width, uint32_t height, uint32_t format)
{
	if (m_copy && m_copyW == width && m_copyH == height && m_copyFormat == format)
		return true;
	SafeRelease(m_copySrv);
	SafeRelease(m_copy);
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = width;
	td.Height = height;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = static_cast<DXGI_FORMAT>(format);
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(m_device->CreateTexture2D(&td, nullptr, &m_copy)))
		return false;
	D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
	sv.Format = ViewFormat(td.Format);
	sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	sv.Texture2D.MipLevels = 1;
	if (FAILED(m_device->CreateShaderResourceView(m_copy, &sv, &m_copySrv)))
	{
		SafeRelease(m_copy);
		return false;
	}
	m_copyW = width;
	m_copyH = height;
	m_copyFormat = format;
	return true;
}

void Shimmer::Render(const ShimmerZone* zones, size_t count, const float viewProj[16], float timeSec)
{
	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::Volumes);
	if (!m_ready || !zones || count == 0)
		return;

	struct Rect
	{
		float r[4];
		float strength;
	};
	Rect rects[kMaxShimmerZones];
	size_t n = 0;
	for (size_t z = 0; z < count && n < kMaxShimmerZones; ++z)
	{
		const ShimmerZone& s = zones[z];
		const float rad = s.radius * 1.25f;
		const float z0 = s.pos[2] + s.height * 0.35f, z1 = s.pos[2] + s.height * 1.9f;
		float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
		bool ok = true;
		for (int k = 0; k < 8 && ok; ++k)
		{
			const float p[3] = { s.pos[0] + ((k & 1) ? rad : -rad), s.pos[1] + ((k & 2) ? rad : -rad), (k & 4) ? z1 : z0 };
			float clip[4];
			for (int j = 0; j < 4; ++j)
				clip[j] = p[0] * viewProj[0 * 4 + j] + p[1] * viewProj[1 * 4 + j] + p[2] * viewProj[2 * 4 + j] + viewProj[3 * 4 + j];
			if (clip[3] <= 0.05f)
			{
				ok = false;
				break;
			}
			for (int j = 0; j < 2; ++j)
			{
				const float v = clip[j] / clip[3];
				lo[j] = std::min(lo[j], v);
				hi[j] = std::max(hi[j], v);
			}
		}
		if (!ok || hi[0] < -1.0f || lo[0] > 1.0f || hi[1] < -1.0f || lo[1] > 1.0f)
			continue;
		if ((hi[0] - lo[0]) * (hi[1] - lo[1]) < 1e-5f)
			continue;
		Rect& r = rects[n++];
		r.r[0] = lo[0]; r.r[1] = lo[1]; r.r[2] = hi[0]; r.r[3] = hi[1];
		r.strength = std::clamp(s.strength, 0.0f, 2.0f);
	}
	if (n == 0)
		return;

	ID3D11RenderTargetView* rtv = nullptr;
	ID3D11DepthStencilView* dsv = nullptr;
	m_ctx->OMGetRenderTargets(1, &rtv, &dsv);
	SafeRelease(dsv);
	if (!rtv)
		return;
	ID3D11Resource* res = nullptr;
	rtv->GetResource(&res);
	ID3D11Texture2D* src = nullptr;
	if (res)
		res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&src));
	SafeRelease(res);
	if (!src)
	{
		SafeRelease(rtv);
		return;
	}
	D3D11_TEXTURE2D_DESC desc = {};
	src->GetDesc(&desc);
	if (!EnsureCopy(desc.Width, desc.Height, static_cast<uint32_t>(desc.Format)))
	{
		SafeRelease(src);
		SafeRelease(rtv);
		return;
	}
	D3D11_RENDER_TARGET_VIEW_DESC rd = {};
	rtv->GetDesc(&rd);
	const UINT srcSub = rd.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D ? rd.Texture2D.MipSlice : 0;
	if (desc.SampleDesc.Count > 1)
		m_ctx->ResolveSubresource(m_copy, 0, src, srcSub, ViewFormat(desc.Format));
	else
		m_ctx->CopySubresourceRegion(m_copy, 0, 0, 0, 0, src, srcSub, nullptr);
	SafeRelease(src);
	SafeRelease(rtv);

	ID3D11VertexShader* oldVs = nullptr;
	ID3D11PixelShader* oldPs = nullptr;
	ID3D11GeometryShader* oldGs = nullptr;
	ID3D11InputLayout* oldLayout = nullptr;
	D3D11_PRIMITIVE_TOPOLOGY oldTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ID3D11Buffer* oldVsCb = nullptr;
	ID3D11Buffer* oldPsCb = nullptr;
	ID3D11ShaderResourceView* oldSrv = nullptr;
	ID3D11SamplerState* oldSamp = nullptr;
	ID3D11BlendState* oldBlend = nullptr;
	float oldFactor[4] = {};
	UINT oldMask = 0;
	ID3D11DepthStencilState* oldDss = nullptr;
	UINT oldRef = 0;
	ID3D11RasterizerState* oldRaster = nullptr;
	m_ctx->VSGetShader(&oldVs, nullptr, nullptr);
	m_ctx->PSGetShader(&oldPs, nullptr, nullptr);
	m_ctx->GSGetShader(&oldGs, nullptr, nullptr);
	m_ctx->IAGetInputLayout(&oldLayout);
	m_ctx->IAGetPrimitiveTopology(&oldTopo);
	m_ctx->VSGetConstantBuffers(0, 1, &oldVsCb);
	m_ctx->PSGetConstantBuffers(0, 1, &oldPsCb);
	m_ctx->PSGetShaderResources(0, 1, &oldSrv);
	m_ctx->PSGetSamplers(0, 1, &oldSamp);
	m_ctx->OMGetBlendState(&oldBlend, oldFactor, &oldMask);
	m_ctx->OMGetDepthStencilState(&oldDss, &oldRef);
	m_ctx->RSGetState(&oldRaster);

	const float factor[4] = { 0, 0, 0, 0 };
	m_ctx->IASetInputLayout(nullptr);
	m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_ctx->VSSetShader(m_vs, nullptr, 0);
	m_ctx->PSSetShader(m_ps, nullptr, 0);
	m_ctx->GSSetShader(nullptr, nullptr, 0);
	m_ctx->VSSetConstantBuffers(0, 1, &m_cb);
	m_ctx->PSSetConstantBuffers(0, 1, &m_cb);
	m_ctx->PSSetShaderResources(0, 1, &m_copySrv);
	m_ctx->PSSetSamplers(0, 1, &m_sampler);
	m_ctx->OMSetBlendState(m_blend, factor, 0xFFFFFFFFu);
	m_ctx->OMSetDepthStencilState(m_dss, 0);
	m_ctx->RSSetState(m_raster);

	const float t = std::fmod(timeSec, 600.0f);
	for (size_t i = 0; i < n; ++i)
	{
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		if (FAILED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			break;
		CB cb = {};
		std::memcpy(cb.rect, rects[i].r, sizeof(cb.rect));
		cb.params[0] = rects[i].strength;
		cb.params[1] = t;
		cb.params[2] = 1.0f / static_cast<float>(std::max(desc.Width, 1u));
		cb.params[3] = 1.0f / static_cast<float>(std::max(desc.Height, 1u));
		std::memcpy(mapped.pData, &cb, sizeof(cb));
		m_ctx->Unmap(m_cb, 0);
		m_ctx->Draw(6, 0);
	}

	ID3D11ShaderResourceView* none = nullptr;
	m_ctx->PSSetShaderResources(0, 1, oldSrv ? &oldSrv : &none);
	m_ctx->VSSetShader(oldVs, nullptr, 0);
	m_ctx->PSSetShader(oldPs, nullptr, 0);
	m_ctx->GSSetShader(oldGs, nullptr, 0);
	m_ctx->IASetInputLayout(oldLayout);
	m_ctx->IASetPrimitiveTopology(oldTopo);
	m_ctx->VSSetConstantBuffers(0, 1, &oldVsCb);
	m_ctx->PSSetConstantBuffers(0, 1, &oldPsCb);
	m_ctx->PSSetSamplers(0, 1, &oldSamp);
	m_ctx->OMSetBlendState(oldBlend, oldFactor, oldMask);
	m_ctx->OMSetDepthStencilState(oldDss, oldRef);
	m_ctx->RSSetState(oldRaster);
	SafeRelease(oldVs);
	SafeRelease(oldPs);
	SafeRelease(oldGs);
	SafeRelease(oldLayout);
	SafeRelease(oldVsCb);
	SafeRelease(oldPsCb);
	SafeRelease(oldSrv);
	SafeRelease(oldSamp);
	SafeRelease(oldBlend);
	SafeRelease(oldDss);
	SafeRelease(oldRaster);
}

} // namespace eqgfx::gpu
