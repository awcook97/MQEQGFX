#pragma once

#include <d3d11.h>

namespace eqgfx::gpu {

/**
 * @brief Releases a COM object and clears the pointer.
 *
 * @param object The pointer to release; nothing happens when it is null
 */
template <class T>
void SafeRelease(T*& object)
{
	if (object)
	{
		object->Release();
		object = nullptr;
	}
}

class StateGuard
{
public:
	explicit StateGuard(ID3D11Device* device)
	{
		if (!device)
			return;
		device->GetImmediateContext(&m_ctx);
		if (!m_ctx)
			return;

		m_ctx->IAGetInputLayout(&m_layout);
		m_ctx->IAGetVertexBuffers(0, kVbSlots, m_vb, m_vbStride, m_vbOffset);
		m_ctx->IAGetIndexBuffer(&m_ib, &m_ibFormat, &m_ibOffset);
		m_ctx->IAGetPrimitiveTopology(&m_topology);

		m_ctx->VSGetShader(&m_vs, nullptr, nullptr);
		m_ctx->HSGetShader(&m_hs, nullptr, nullptr);
		m_ctx->DSGetShader(&m_ds, nullptr, nullptr);
		m_ctx->GSGetShader(&m_gs, nullptr, nullptr);
		m_ctx->PSGetShader(&m_ps, nullptr, nullptr);

		m_ctx->VSGetConstantBuffers(0, kCbSlots, m_vsCb);
		m_ctx->PSGetConstantBuffers(0, kCbSlots, m_psCb);
		m_ctx->GSGetConstantBuffers(0, kCbSlots, m_gsCb);
		m_ctx->VSGetShaderResources(0, kSrvSlots, m_vsSrv);
		m_ctx->PSGetShaderResources(0, kSrvSlots, m_psSrv);
		m_ctx->VSGetSamplers(0, kSamplerSlots, m_vsSampler);
		m_ctx->PSGetSamplers(0, kSamplerSlots, m_psSampler);

		m_ctx->RSGetState(&m_raster);
		m_viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		m_ctx->RSGetViewports(&m_viewports, m_viewport);
		m_scissors = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		m_ctx->RSGetScissorRects(&m_scissors, m_scissor);

		m_ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, m_rtv, &m_dsv);
		m_ctx->OMGetBlendState(&m_blend, m_blendFactor, &m_sampleMask);
		m_ctx->OMGetDepthStencilState(&m_dss, &m_stencilRef);
	}

	~StateGuard()
	{
		if (!m_ctx)
			return;

		m_ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, m_rtv, m_dsv);
		m_ctx->OMSetBlendState(m_blend, m_blendFactor, m_sampleMask);
		m_ctx->OMSetDepthStencilState(m_dss, m_stencilRef);

		m_ctx->RSSetState(m_raster);
		m_ctx->RSSetViewports(m_viewports, m_viewport);
		m_ctx->RSSetScissorRects(m_scissors, m_scissor);

		m_ctx->IASetInputLayout(m_layout);
		m_ctx->IASetVertexBuffers(0, kVbSlots, m_vb, m_vbStride, m_vbOffset);
		m_ctx->IASetIndexBuffer(m_ib, m_ibFormat, m_ibOffset);
		m_ctx->IASetPrimitiveTopology(m_topology);

		m_ctx->VSSetShader(m_vs, nullptr, 0);
		m_ctx->HSSetShader(m_hs, nullptr, 0);
		m_ctx->DSSetShader(m_ds, nullptr, 0);
		m_ctx->GSSetShader(m_gs, nullptr, 0);
		m_ctx->PSSetShader(m_ps, nullptr, 0);

		m_ctx->VSSetConstantBuffers(0, kCbSlots, m_vsCb);
		m_ctx->PSSetConstantBuffers(0, kCbSlots, m_psCb);
		m_ctx->GSSetConstantBuffers(0, kCbSlots, m_gsCb);
		m_ctx->VSSetShaderResources(0, kSrvSlots, m_vsSrv);
		m_ctx->PSSetShaderResources(0, kSrvSlots, m_psSrv);
		m_ctx->VSSetSamplers(0, kSamplerSlots, m_vsSampler);
		m_ctx->PSSetSamplers(0, kSamplerSlots, m_psSampler);

		SafeRelease(m_layout);
		for (ID3D11Buffer*& b : m_vb) SafeRelease(b);
		SafeRelease(m_ib);
		SafeRelease(m_vs); SafeRelease(m_hs); SafeRelease(m_ds); SafeRelease(m_gs); SafeRelease(m_ps);
		for (ID3D11Buffer*& b : m_vsCb) SafeRelease(b);
		for (ID3D11Buffer*& b : m_psCb) SafeRelease(b);
		for (ID3D11Buffer*& b : m_gsCb) SafeRelease(b);
		for (ID3D11ShaderResourceView*& s : m_vsSrv) SafeRelease(s);
		for (ID3D11ShaderResourceView*& s : m_psSrv) SafeRelease(s);
		for (ID3D11SamplerState*& s : m_vsSampler) SafeRelease(s);
		for (ID3D11SamplerState*& s : m_psSampler) SafeRelease(s);
		SafeRelease(m_raster);
		for (ID3D11RenderTargetView*& r : m_rtv) SafeRelease(r);
		SafeRelease(m_dsv);
		SafeRelease(m_blend);
		SafeRelease(m_dss);
		SafeRelease(m_ctx);
	}

	StateGuard(const StateGuard&) = delete;
	StateGuard& operator=(const StateGuard&) = delete;

private:
	static constexpr UINT kVbSlots = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
	static constexpr UINT kCbSlots = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
	static constexpr UINT kSrvSlots = 16;
	static constexpr UINT kSamplerSlots = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;

	ID3D11DeviceContext*      m_ctx = nullptr;

	ID3D11InputLayout*        m_layout = nullptr;
	ID3D11Buffer*             m_vb[kVbSlots] = {};
	UINT                      m_vbStride[kVbSlots] = {};
	UINT                      m_vbOffset[kVbSlots] = {};
	ID3D11Buffer*             m_ib = nullptr;
	DXGI_FORMAT               m_ibFormat = DXGI_FORMAT_UNKNOWN;
	UINT                      m_ibOffset = 0;
	D3D11_PRIMITIVE_TOPOLOGY  m_topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

	ID3D11VertexShader*       m_vs = nullptr;
	ID3D11HullShader*         m_hs = nullptr;
	ID3D11DomainShader*       m_ds = nullptr;
	ID3D11GeometryShader*     m_gs = nullptr;
	ID3D11PixelShader*        m_ps = nullptr;

	ID3D11Buffer*             m_vsCb[kCbSlots] = {};
	ID3D11Buffer*             m_psCb[kCbSlots] = {};
	ID3D11Buffer*             m_gsCb[kCbSlots] = {};
	ID3D11ShaderResourceView* m_vsSrv[kSrvSlots] = {};
	ID3D11ShaderResourceView* m_psSrv[kSrvSlots] = {};
	ID3D11SamplerState*       m_vsSampler[kSamplerSlots] = {};
	ID3D11SamplerState*       m_psSampler[kSamplerSlots] = {};

	ID3D11RasterizerState*    m_raster = nullptr;
	UINT                      m_viewports = 0;
	D3D11_VIEWPORT            m_viewport[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
	UINT                      m_scissors = 0;
	D3D11_RECT                m_scissor[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};

	ID3D11RenderTargetView*   m_rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
	ID3D11DepthStencilView*   m_dsv = nullptr;
	ID3D11BlendState*         m_blend = nullptr;
	FLOAT                     m_blendFactor[4] = {};
	UINT                      m_sampleMask = 0xFFFFFFFF;
	ID3D11DepthStencilState*  m_dss = nullptr;
	UINT                      m_stencilRef = 0;
};

} // namespace eqgfx::gpu
