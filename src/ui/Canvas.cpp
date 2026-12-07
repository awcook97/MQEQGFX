#include "ClassProfile.h"
#include "Controls.h"
#include "HotButtons.h"
#include "NativeUi.h"
#include "Skins.h"
#include "Suppress.h"
#include "Widgets.h"
#include "../PerfOptions.h"
#include "../PerfStats.h"

#include <imgui_internal.h>
#include <mq/imgui/Widgets.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace eqgfx::ui {

static SkinnedWindow* GenericFor(const CXWnd* wnd, std::vector<SkinnedWindow>& windows)
{
	for (SkinnedWindow& w : windows)
		if (w.wnd == wnd && w.skin == Skin::Generic)
			return &w;
	return nullptr;
}

static void CollectHoles(CXWnd* wnd, std::vector<CXRect>& out)
{
	const CXStr* name = wnd->GetWindowName();
	if (name && !name->empty())
	{
		out.push_back(wnd->GetScreenRect());
		return;
	}
	for (CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
		if (child->IsVisible())
			out.push_back(child->GetScreenRect());
}

static std::vector<CXRect> Subtract(const CXRect& bounds, const std::vector<CXRect>& holes)
{
	std::vector<CXRect> pieces{ bounds };
	for (const CXRect& h : holes)
	{
		std::vector<CXRect> next;
		for (const CXRect& p : pieces)
		{
			if (p.left >= h.right || p.right <= h.left || p.top >= h.bottom || p.bottom <= h.top)
			{
				next.push_back(p);
				continue;
			}
			const int top = std::max(p.top, h.top);
			const int bottom = std::min(p.bottom, h.bottom);
			if (p.top < h.top)
				next.emplace_back(p.left, p.top, p.right, h.top);
			if (p.bottom > h.bottom)
				next.emplace_back(p.left, h.bottom, p.right, p.bottom);
			if (p.left < h.left)
				next.emplace_back(p.left, top, h.left, bottom);
			if (p.right > h.right)
				next.emplace_back(h.right, top, p.right, bottom);
		}
		pieces.swap(next);
	}
	return pieces;
}

struct DrawCopy
{
	ImVector<ImDrawCmd>  cmds;
	ImVector<ImDrawIdx>  idx;
	ImVector<ImDrawVert> vtx;
};

static void AppendClipped(ImDrawList* dst, const ImVector<ImDrawCmd>& cmds, const ImVector<ImDrawIdx>& idxBuf,
	const ImVector<ImDrawVert>& vtxBuf, const ImVec4& clip)
{
	for (const ImDrawCmd& cmd : cmds)
	{
		if (cmd.UserCallback)
		{
			dst->AddCallback(cmd.UserCallback, cmd.UserCallbackData, static_cast<size_t>(cmd.UserCallbackDataSize));
			continue;
		}
		if (cmd.ElemCount == 0)
			continue;
		const ImVec4 r(std::max(cmd.ClipRect.x, clip.x), std::max(cmd.ClipRect.y, clip.y),
			std::min(cmd.ClipRect.z, clip.z), std::min(cmd.ClipRect.w, clip.w));
		if (r.x >= r.z || r.y >= r.w)
			continue;
		const ImDrawIdx* idx = idxBuf.Data + cmd.IdxOffset;
		unsigned int lo = idx[0];
		unsigned int hi = idx[0];
		for (unsigned int i = 1; i < cmd.ElemCount; ++i)
		{
			lo = std::min<unsigned int>(lo, idx[i]);
			hi = std::max<unsigned int>(hi, idx[i]);
		}
		const int vcount = static_cast<int>(hi - lo + 1);
		dst->PushClipRect(ImVec2(r.x, r.y), ImVec2(r.z, r.w), false);
		dst->PushTexture(cmd.TexRef);
		dst->PrimReserve(static_cast<int>(cmd.ElemCount), vcount);
		const unsigned int base = dst->_VtxCurrentIdx;
		std::memcpy(dst->_VtxWritePtr, vtxBuf.Data + cmd.VtxOffset + lo, vcount * sizeof(ImDrawVert));
		for (unsigned int i = 0; i < cmd.ElemCount; ++i)
			dst->_IdxWritePtr[i] = static_cast<ImDrawIdx>(base + idx[i] - lo);
		dst->_VtxWritePtr += vcount;
		dst->_IdxWritePtr += cmd.ElemCount;
		dst->_VtxCurrentIdx += vcount;
		dst->PopTexture();
		dst->PopClipRect();
	}
}

static ImDrawList* Scratch(const ImDrawList* like)
{
	static ImGuiContext* owner = nullptr;
	static ImDrawList* scratch = nullptr;
	if (owner != ImGui::GetCurrentContext())
	{
		if (scratch)
			IM_DELETE(scratch);
		scratch = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
		owner = ImGui::GetCurrentContext();
	}
	scratch->_ResetForNewFrame();
	scratch->Flags = like->Flags;
	scratch->PushTexture(like->_CmdHeader.TexRef);
	return scratch;
}

struct CachedDraw
{
	DrawCopy copy;
	double   at = -1.0;
	CXRect   bounds;
	uint8_t  alpha = 0;
	uint32_t generation = 0;
	bool     dynamic = true;
	bool     valid = false;
	int      controls = 0;
};

static std::unordered_map<const CXWnd*, CachedDraw> s_cache;
static uintptr_t                                    s_cacheAtlas = 0;
static ImGuiContext*                                s_cacheOwner = nullptr;

static uintptr_t AtlasSignature()
{
	uintptr_t sig = 0;
	const auto mix = [&sig](const ImFontAtlas* atlas) {
		if (!atlas)
			return;
		const ImTextureData* tex = atlas->TexData;
		sig ^= reinterpret_cast<uintptr_t>(tex) * 31u;
		if (tex)
			sig ^= (static_cast<uintptr_t>(tex->Width) << 20) ^ static_cast<uintptr_t>(tex->Height);
	};
	mix(ImGui::GetIO().Fonts);
	if (ImFont* font = mq::imgui::GetEQImFont(FontStyle_12); font && font->OwnerAtlas != ImGui::GetIO().Fonts)
		mix(font->OwnerAtlas);
	return sig;
}

static void PrepareCache(double now)
{
	const uintptr_t atlas = AtlasSignature();
	if (s_cacheOwner != ImGui::GetCurrentContext() || atlas != s_cacheAtlas || perf::UiRateSeconds() <= 0.0)
	{
		s_cache.clear();
		s_cacheOwner = ImGui::GetCurrentContext();
		s_cacheAtlas = atlas;
		return;
	}
	for (auto it = s_cache.begin(); it != s_cache.end(); )
		it = now - it->second.at > 5.0 ? s_cache.erase(it) : std::next(it);
}

static bool UnderMouse(const CXRect& bounds)
{
	if (!pWndMgr)
		return false;
	const CXPoint& m = pWndMgr->MousePoint;
	return m.x >= bounds.left && m.x < bounds.right && m.y >= bounds.top && m.y < bounds.bottom;
}

static void DrawDirect(DrawContext& ctx, ImDrawListSplitter& layers, CXWnd* wnd, uint8_t alpha, const CXRect& bounds,
	const std::vector<CXRect>& pieces)
{
	if (pieces.size() == 1)
	{
		ctx.dl->PushClipRect(ctx.map.Min(pieces[0]), ctx.map.Max(pieces[0]), true);
		layers.Split(ctx.dl, 2);
		DrawWindowTree(ctx, wnd, alpha);
		layers.Merge(ctx.dl);
		ctx.dl->PopClipRect();
		return;
	}

	ImDrawList* target = ctx.dl;
	ImDrawList* scratch = Scratch(target);
	scratch->PushClipRect(ctx.map.Min(bounds), ctx.map.Max(bounds), false);
	ctx.dl = scratch;
	layers.Split(scratch, 2);
	DrawWindowTree(ctx, wnd, alpha);
	layers.Merge(scratch);
	ctx.dl = target;
	for (const CXRect& piece : pieces)
	{
		const ImVec2 mn = ctx.map.Min(piece);
		const ImVec2 mx = ctx.map.Max(piece);
		AppendClipped(target, scratch->CmdBuffer, scratch->IdxBuffer, scratch->VtxBuffer, ImVec4(mn.x, mn.y, mx.x, mx.y));
	}
}

static void AppendPieces(DrawContext& ctx, ImDrawList* target, const DrawCopy& copy, const std::vector<CXRect>& pieces)
{
	for (const CXRect& piece : pieces)
	{
		const ImVec2 mn = ctx.map.Min(piece);
		const ImVec2 mx = ctx.map.Max(piece);
		AppendClipped(target, copy.cmds, copy.idx, copy.vtx, ImVec4(mn.x, mn.y, mx.x, mx.y));
	}
}

static void DrawPieces(DrawContext& ctx, ImDrawListSplitter& layers, CXWnd* wnd, uint8_t alpha, const CXRect& bounds,
	const std::vector<CXRect>& holes)
{
	const std::vector<CXRect> pieces = Subtract(bounds, holes);
	if (pieces.empty())
		return;
	ctx.hosts = true;

	const double every = perf::UiRateSeconds();
	if (every <= 0.0)
	{
		DrawDirect(ctx, layers, wnd, alpha, bounds, pieces);
		return;
	}

	const double now = ImGui::GetTime();
	CachedDraw& c = s_cache[wnd];
	ImDrawList* target = ctx.dl;
	const bool mouse = UnderMouse(bounds);
	const bool same = c.alpha == alpha && c.bounds == bounds && c.generation == perf::Generation();

	if (c.valid && !c.dynamic && !mouse && same && now - c.at < every)
	{
		AppendPieces(ctx, target, c.copy, pieces);
		ctx.dl = Scratch(target);
		ctx.hostsOnly = true;
		layers.Split(ctx.dl, 2);
		DrawWindowTree(ctx, wnd, alpha);
		layers.Merge(ctx.dl);
		ctx.hostsOnly = false;
		ctx.dl = target;
		ctx.controls += c.controls;
		return;
	}

	const bool outerDynamic = ctx.dynamic;
	const int controlsBefore = ctx.controls;
	ctx.dynamic = false;
	if (mouse || (c.at >= 0.0 && c.dynamic))
	{
		DrawDirect(ctx, layers, wnd, alpha, bounds, pieces);
		c.valid = false;
	}
	else
	{
		ImDrawList* scratch = Scratch(target);
		scratch->PushClipRect(ctx.map.Min(bounds), ctx.map.Max(bounds), false);
		ctx.dl = scratch;
		layers.Split(scratch, 2);
		DrawWindowTree(ctx, wnd, alpha);
		layers.Merge(scratch);
		ctx.dl = target;
		c.copy.cmds.swap(scratch->CmdBuffer);
		c.copy.idx.swap(scratch->IdxBuffer);
		c.copy.vtx.swap(scratch->VtxBuffer);
		c.valid = true;
		AppendPieces(ctx, target, c.copy, pieces);
	}
	c.at = now;
	c.alpha = alpha;
	c.bounds = bounds;
	c.generation = perf::Generation();
	c.dynamic = ctx.dynamic;
	c.controls = ctx.controls - controlsBefore;
	ctx.dynamic = outerDynamic;
}

static float UiScale()
{
	const float extent = static_cast<float>(pWndMgr->ScreenExtentX);
	if (extent <= 0.0f)
		return 1.0f;
	const float scale = ImGui::GetIO().DisplaySize.x / extent;
	return (scale > 0.25f && scale < 8.0f) ? scale : 1.0f;
}

void ForgetUiDrawCache()
{
	s_cache.clear();
}

void DrawNativeUi()
{
	UpdateProfile();
	UpdateHotButtons();
	if (GetGameState() != GAMESTATE_INGAME || !pWndMgr)
		return;

	std::vector<SkinnedWindow>& windows = SkinnedWindows();
	bool any = MirroredCount() != 0;
	for (const SkinnedWindow& w : windows)
		any |= w.wnd != nullptr;
	if (!any)
		return;

	static ImDrawListSplitter layers;

	const perf::Options& perfOptions = perf::Get();
	struct UiLook
	{
		ImDrawList*      dl;
		ImDrawListFlags  flags;
		float            rounding;
		~UiLook()
		{
			dl->Flags = flags;
			MutableColors().rounding = rounding;
		}
	} look{ ImGui::GetBackgroundDrawList(), ImGui::GetBackgroundDrawList()->Flags, Colors().rounding };
	if (!perfOptions.antiAlias)
		look.dl->Flags &= ~(ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedLinesUseTex | ImDrawListFlags_AntiAliasedFill);
	if (perfOptions.squareCorners)
		MutableColors().rounding = 0.0f;
	PrepareCache(ImGui::GetTime());

	DrawContext ctx;
	ctx.dl = ImGui::GetBackgroundDrawList();
	ctx.layers = &layers;
	ctx.map.scale = UiScale();
	ctx.outlines = Debug().outlines;

	eqgfx::perf::Scope perfScope(eqgfx::perf::Section::NativeUiDraw);

	static std::vector<CXWnd*> order;
	static std::vector<CXRect> rects;
	static std::vector<CXRect> holes;
	static std::vector<CXRect> above;
	static std::vector<std::pair<CXWnd*, uint8_t>> popups;
	order.clear();
	rects.clear();
	for (CXWnd* top : pWndMgr->ParentAndContextMenuWindows)
	{
		if (!top || top->GetParentWindow() || !top->IsVisible())
			continue;
		order.push_back(top);
		rects.push_back(top->GetScreenRect());
	}

	for (size_t k = 0; k < order.size(); ++k)
	{
		CXWnd* top = order[k];
		SkinnedWindow* w = GenericFor(top, windows);
		if (!w && !IsMirrored(top))
			continue;

		holes.clear();
		above.clear();
		for (size_t j = k + 1; j < order.size(); ++j)
		{
			if (HiddenByUs(order[j]))
			{
				if (GenericFor(order[j], windows))
					above.push_back(rects[j]);
				continue;
			}
			if (IsMirrored(order[j]))
				above.push_back(rects[j]);
			else
				CollectHoles(order[j], holes);
		}
		above.insert(above.end(), holes.begin(), holes.end());
		if (Debug().keepNative || perfOptions.drawOver)
			holes.clear();
		ctx.above = &above;

		const CXRect bounds(rects[k].left - 4, rects[k].top - 4, rects[k].right + 4, rects[k].bottom + 4);

		const auto start = std::chrono::steady_clock::now();
		ctx.controls = 0;
		popups.clear();
		ctx.popups = &popups;
		DrawPieces(ctx, layers, top, 255, bounds, holes);
		ctx.popups = nullptr;
		for (const auto& [popup, popupAlpha] : popups)
		{
			const CXRect r = popup->GetScreenRect();
			const CXRect popupBounds(r.left - 4, r.top - 4, r.right + 4, r.bottom + 4);
			DrawPieces(ctx, layers, popup, popupAlpha, popupBounds, holes);
		}
		if (!w)
			continue;
		const float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - start).count();

		w->drawUs = w->drawUs * 0.9f + us * 0.1f;
		w->controls = ctx.controls;
	}

	const Palette& skin = Colors();
	const ChromeScope chrome(skin.panel, skin.panelBorder, skin.title, skin.text, skin.textDim, skin.rounding,
		SkinTextScale());

	for (SkinnedWindow& w : windows)
	{
		if (!w.wnd)
			continue;
		const auto start = std::chrono::steady_clock::now();
		switch (w.skin)
		{
		case Skin::Gems:   DrawGemBar(w); break;
		case Skin::Hotbar: DrawHotbar(w); break;
		case Skin::SpellBook: DrawSpellBook(w); break;
		case Skin::Actions: DrawActions(w); break;
		case Skin::CombatAbilities: DrawCombatAbilities(w); break;
		case Skin::Inventory: DrawInventory(w); break;
		case Skin::Chat: DrawChat(w); break;
		case Skin::AltAbilities: DrawAltAbilities(w); break;
		case Skin::Bandolier: DrawBandolier(w); break;
		case Skin::KeyRing: DrawKeyRing(w); break;
		case Skin::Mercenary: DrawMercenary(w); break;
		case Skin::Bags: DrawBags(w); break;
		default:           continue;
		}
		const float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - start).count();
		w.drawUs = w.drawUs * 0.9f + us * 0.1f;
	}

	DrawHotButtonEditor();
}

} // namespace eqgfx::ui
