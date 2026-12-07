#include "Controls.h"
#include "Skins.h"
#include "Suppress.h"
#include "../PatternScan.h"
#include "../Detours.h"
#include "../Signatures.h"
#include "../PerfOptions.h"

#include <mq/imgui/Widgets.h>

#include <algorithm>
#include <cmath>
#include <imgui_internal.h>

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>

namespace eqgfx::ui {

using GaugeValueFn = float (*)(int eqType, CXStr* text, bool* smooth, CGaugeWnd* gauge);
using LabelFn = bool (*)(int eqType, CXStr* text, bool* enabled, COLORREF* color);

static constexpr int kGaugeMemorize = 9;
static constexpr int kGaugeScribe = 10;
static float s_sideEffectValue[2] = { -1.0f, -1.0f };

enum class Widget
{
	None,
	Screen,
	Button,
	SpellGem,
	Gauge,
	Label,
	List,
	Combo,
	Edit,
	InvSlot,
	Slider,
	Tabs,
	Stml,
	HotButton,
	Map,
	Container,
};

struct CachedType
{
	const void* vtable;
	UIType      type;
	Widget      widget;
};
static std::unordered_map<const CXWnd*, CachedType> s_types;

static const CachedType& Lookup(const CXWnd* wnd);

static Widget Classify(UIType type, const CXWnd* wnd)
{
	if (pContextMenuManager)
	{
		if (wnd == pContextMenuManager)
			return Widget::Container;
		if (wnd->GetParentWindow() == pContextMenuManager)
			return Widget::List;
	}
	if (const CXWnd* parent = wnd->GetParentWindow(); parent && Lookup(parent).widget == Widget::Combo
		&& static_cast<const CComboWnd*>(parent)->pListWnd == wnd)
		return Widget::List;
#if HAS_FOF_XPAC
	if (pMapViewWnd && wnd == pMapViewWnd->MapView)
		return Widget::Map;
#else
	if (pMapViewWnd && wnd == &pMapViewWnd->MapView)
		return Widget::Map;
#endif
	switch (type)
	{
	case UI_Screen:
	case UI_Page:           return Widget::Screen;
	case UI_Button:         return Widget::Button;
	case UI_SpellGem:       return Widget::SpellGem;
	case UI_Gauge:          return Widget::Gauge;
	case UI_Label:          return Widget::Label;
	case UI_Listbox:
	case UI_TreeView:       return Widget::List;
	case UI_Combobox:       return Widget::Combo;
	case UI_EditBox:        return Widget::Edit;
	case UI_InvSlot:        return Widget::InvSlot;
	case UI_Slider:         return Widget::Slider;
	case UI_TabBox:         return Widget::Tabs;
	case UI_STMLBox:        return Widget::Stml;
	case UI_HotButton:      return Widget::HotButton;
	case UI_LayoutBox:
	case UI_HorizontalLayoutBox:
	case UI_VerticalLayoutBox:
	case UI_TileLayoutBox:
	case UI_FinderBox:      return Widget::Container;
	case UI_Unknown:
		if (std::strcmp(wnd->GetWndClassName(), "CListWnd") == 0)
			return Widget::List;

		return Widget::None;
	default:                return Widget::None;
	}
}

static const CachedType& Lookup(const CXWnd* wnd)
{
	const void* vtable = const_cast<CXWnd*>(wnd)->GetVFTable();
	auto it = s_types.find(wnd);
	if (it != s_types.end() && it->second.vtable == vtable)
		return it->second;
	const UIType type = wnd->GetType();
	const Widget widget = Classify(type, wnd);
	return s_types[wnd] = CachedType{ vtable, type, widget };
}

static UIType TypeOf(const CXWnd* wnd)    { return Lookup(wnd).type; }
static Widget WidgetOf(const CXWnd* wnd)  { return Lookup(wnd).widget; }

static int FontOf(const CXWnd* wnd)
{
	return wnd->pFont ? wnd->pFont->FontStyle : FontStyle_12;
}

static ImU32 TextColor(COLORREF argb, ImU32 fallback)
{
	if ((argb & 0xffffff) == 0)
		return fallback;
	return FromARGB(argb | 0xff000000);
}

static void SyncClip(ImDrawList* dl)
{
	dl->PushClipRect(dl->GetClipRectMin(), dl->GetClipRectMax());
	dl->PopClipRect();
}

static void ControlText(DrawContext& ctx, int fontStyle, const char* text, const CXRect& rect, ImU32 color, uint16_t flags)
{
	if (!text || !*text)
		return;
	ImFont* font = mq::imgui::GetEQImFont(fontStyle);
	if (!font || !font->OwnerAtlas)
		return;
	if (perf::Get().fastText)
		flags = static_cast<uint16_t>(flags & ~DrawText_Elide);

	ctx.layers->SetCurrentChannel(ctx.dl, 1);
	SyncClip(ctx.dl);
	const ImVec2 clipMin = ctx.dl->GetClipRectMin();
	const ImVec2 clipMax = ctx.dl->GetClipRectMax();
	const int before = ctx.dl->CmdBuffer.Size;
	const bool reused = before > 0 && ctx.dl->CmdBuffer[before - 1].ElemCount == 0;
	ctx.dl->PushTexture(font->OwnerAtlas->TexRef);
	Text(ctx.dl, ctx.map, fontStyle, text, rect, color, flags);
	ctx.dl->PopTexture();
	for (int i = reused ? before - 1 : before; i < ctx.dl->CmdBuffer.Size; ++i)
	{
		ImVec4& clip = ctx.dl->CmdBuffer[i].ClipRect;
		clip.x = std::max(clip.x, clipMin.x);
		clip.y = std::max(clip.y, clipMin.y);
		clip.z = std::min(clip.z, clipMax.x);
		clip.w = std::min(clip.w, clipMax.y);
	}
	ctx.layers->SetCurrentChannel(ctx.dl, 0);
	SyncClip(ctx.dl);
}

static void Outline(DrawContext& ctx, const CXRect& r)
{
	ctx.dl->AddRect(ctx.map.Min(r), ctx.map.Max(r), Colors().outline);
}

static void DrawTitleButtons(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect& title);

static ImU32 Tinted(ImU32 color, const CXWnd* wnd)
{
	if (!perf::Get().followEqWindow)
		return color;
	const uint32_t tint = wnd->Enabled ? wnd->BGColor : wnd->DisabledBackground;
	const auto mul = [](uint32_t c, uint32_t t) { return (c * t + 127) / 255; };
	return IM_COL32(
		mul((color >> IM_COL32_R_SHIFT) & 0xff, (tint >> 16) & 0xff),
		mul((color >> IM_COL32_G_SHIFT) & 0xff, (tint >> 8) & 0xff),
		mul((color >> IM_COL32_B_SHIFT) & 0xff, tint & 0xff),
		mul((color >> IM_COL32_A_SHIFT) & 0xff, (tint >> 24) & 0xff));
}

static CXRect Pixels(DrawContext& ctx, const CXRect& r);
static void DrawAnim(ImDrawList* dl, CTextureAnimation* ta, const CXPoint& pos, const CXSize& size, const mq::MQColor& color);
static void DrawAnim(ImDrawList* dl, CTextureAnimation* ta, const CXRect& pixels, const mq::MQColor& color);

static bool DrawTemplateBackground(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect& rect)
{
	const CXWndDrawTemplate* tmpl = wnd->DrawTemplate;
	if (perf::Get().background != perf::Background_EqTexture || wnd->BGType != 1 || !tmpl || !tmpl->tiBackground.bValid)
		return false;
	const CUITextureInfo& tex = tmpl->tiBackground;
	const int tw = tex.TextureSize.cx;
	const int th = tex.TextureSize.cy;
	if (tw <= 0 || th <= 0)
		return false;

	const uint32_t tint = !perf::Get().followEqWindow ? 0xffffffff : wnd->Enabled ? wnd->BGColor : wnd->DisabledBackground;
	const mq::MQColor color((tint >> 16) & 0xff, (tint >> 8) & 0xff, tint & 0xff, ((tint >> 24) & 0xff) * a / 255);
	const CXSize tile(static_cast<int>(tw * ctx.map.scale), static_cast<int>(th * ctx.map.scale));
	const auto draw = [&](int x, int y, const CXSize& size) {
		const ImVec2 at = ctx.map.Point(x, y);
		mq::imgui::DrawUITexture(ctx.dl, tex, CXPoint(static_cast<int>(at.x), static_cast<int>(at.y)), size,
			CXRect(0, 0, -1, -1), color);
	};

	ctx.dl->PushClipRect(ctx.map.Min(rect), ctx.map.Max(rect), true);
	const int cx = rect.left + (rect.GetWidth() - tw) / 2;
	const int cy = rect.top + (rect.GetHeight() - th) / 2;
	switch (tmpl->nBackgroundDrawType)
	{
	case eDrawStretch:
		draw(rect.left, rect.top, Pixels(ctx, rect).GetSize());
		break;
	case eDrawNormal:
		draw(rect.left, rect.top, tile);
		break;
	case eDrawCentered:
		draw(cx, cy, tile);
		break;
	case eDrawCenteredVertical:
		draw(rect.left, cy, tile);
		break;
	case eDrawCenteredHorizontal:
		draw(cx, rect.top, tile);
		break;
	default:
		for (int y = rect.top; y < rect.bottom; y += th)
			for (int x = rect.left; x < rect.right; x += tw)
				draw(x, y, tile);
		break;
	}
	ctx.dl->PopClipRect();
	return true;
}

static void DrawScreen(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	const uint32_t style = wnd->WindowStyle;
	const ImVec2 mn = ctx.map.Min(rect);
	const ImVec2 mx = ctx.map.Max(rect);

	if (wnd->GetParentWindow())
	{
		if (!(style & CWS_TRANSPARENT) && DrawTemplateBackground(ctx, wnd, a, rect))
			return;
		if (wnd->BGType == 2 && !(style & CWS_TRANSPARENT))
		{
			const CXRect client = wnd->GetClientClipRect();
			ctx.dl->AddRectFilled(ctx.map.Min(client), ctx.map.Max(client),
				WithAlpha(FromARGB(wnd->BGColor), a));
		}
		return;
	}

	if (!(style & CWS_TRANSPARENT))
	{
		if (wnd->BGType == 2 && perf::Get().followEqWindow)
			ctx.dl->AddRectFilled(mn, mx, WithAlpha(FromARGB(wnd->Enabled ? wnd->BGColor : wnd->DisabledBackground), a));
		else if (!DrawTemplateBackground(ctx, wnd, a, rect))
			ctx.dl->AddRectFilled(mn, mx, WithAlpha(Tinted(p.panel, wnd), a), p.rounding);
	}

	if (style & CWS_TITLE)
	{
		const CXRect client = wnd->GetClientRect();
		if (client.top > rect.top)
		{
			const CXRect title(rect.left, rect.top, rect.right, client.top);
			ctx.dl->AddRectFilled(mn, ctx.map.Max(title), WithAlpha(Tinted(p.title, wnd), a), p.rounding,
				ImDrawFlags_RoundCornersTop);
			const int buttons = ((style & CWS_CLOSE) ? 1 : 0) + ((style & CWS_MINIMIZE) ? 1 : 0);
			const int reserved = static_cast<int>(buttons * (ImGui::GetFontSize() + 4.0f) / ctx.map.scale);
			const CXRect textRect(title.left + 6, title.top, title.right - 6 - reserved, title.bottom);
			ControlText(ctx, FontOf(wnd), wnd->WindowText.c_str(), textRect, WithAlpha(p.titleText, a),
				DrawText_NoWrap | DrawText_VCenter | DrawText_Elide);
			DrawTitleButtons(ctx, wnd, a, title);
		}
	}

	if (style & CWS_BORDER)
		ctx.dl->AddRect(mn, mx, WithAlpha(Tinted(p.panelBorder, wnd), a), p.rounding);
}

static void DrawCooldown(DrawContext& ctx, const CButtonWnd* b, ImVec2 mn, ImVec2 mx, uint8_t a)
{
	const uint32_t total = b->GetCoolDownTotalDuration();
	if (!total)
		return;
	ctx.dynamic = true;
	const uint32_t left = b->GetCoolDownTimeRemaining();
	if (left)
		CooldownSweep(ctx.dl, mn, mx, static_cast<float>(left) / total, WithAlpha(Colors().cooldown, a));
}

static void DrawCheckbox(DrawContext& ctx, CButtonWnd* b, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	const int box = std::min(rect.GetHeight(), 14);
	const CXRect boxRect(rect.left, rect.top + (rect.GetHeight() - box) / 2, rect.left + box,
		rect.top + (rect.GetHeight() - box) / 2 + box);
	const ImVec2 bmn = ctx.map.Min(boxRect);
	const ImVec2 bmx = ctx.map.Max(boxRect);

	ctx.dl->AddRectFilled(bmn, bmx, WithAlpha(b->MouseOver ? p.buttonHover : p.button, a), p.rounding);
	ctx.dl->AddRect(bmn, bmx, WithAlpha(p.buttonEdge, a), p.rounding);
	if (b->Checked)
	{
		const float s = bmx.x - bmn.x;
		const ImVec2 pts[3] = {
			ImVec2(bmn.x + s * 0.22f, bmn.y + s * 0.52f),
			ImVec2(bmn.x + s * 0.42f, bmn.y + s * 0.72f),
			ImVec2(bmn.x + s * 0.78f, bmn.y + s * 0.28f),
		};
		ctx.dl->AddPolyline(pts, 3, WithAlpha(p.text, a), ImDrawFlags_None, 2.0f);
	}

	const CXRect textRect(boxRect.right + 4, rect.top, rect.right, rect.bottom);
	ControlText(ctx, FontOf(b), b->WindowText.c_str(), textRect,
		WithAlpha(b->Enabled ? TextColor(b->CRNormal, p.text) : p.textDim, a),
		DrawText_NoWrap | DrawText_VCenter);
}

static void DrawButton(DrawContext& ctx, CButtonWnd* b, uint8_t a, const CXRect& rect)
{
	const bool textured = b->DrawTemplate.ptaNormal || b->DrawTemplate.ptaNormalDecal;
	if (b->bIsCheckbox && !textured)
	{
		DrawCheckbox(ctx, b, a, rect);
		return;
	}

	const Palette& p = Colors();
	const bool enabled = b->Enabled;
	const bool hover = b->MouseOver;
	const bool down = hover && b->MouseButtonState != 0;
	const bool on = b->Checked;
	const ImVec2 mn = ctx.map.Min(rect);
	const ImVec2 mx = ctx.map.Max(rect);
	const CXStr& label = b->WindowText;

	if (textured)
	{
		const mq::MQColor tint(255, 255, 255, a);
		const CXRect scaled(static_cast<int>(mn.x), static_cast<int>(mn.y), static_cast<int>(mx.x), static_cast<int>(mx.y));
		if (CTextureAnimation* ta = b->DrawTemplate.GetAnimation(down || on, hover, !enabled, false))
			DrawAnim(ctx.dl, ta, scaled, tint);
		if (CTextureAnimation* decal = b->DrawTemplate.GetAnimation(down || on, hover, !enabled, true))
		{
			const CXSize size = (b->DecalSize.cx > 0 && b->DecalSize.cy > 0) ? b->DecalSize : rect.GetSize();
			const ImVec2 at = ctx.map.Point(rect.left + b->DecalOffset.x, rect.top + b->DecalOffset.y);
			const uint32_t dt = b->DecalTint ? b->DecalTint : 0xffffffff;
			DrawAnim(ctx.dl, decal,
				CXPoint(static_cast<int>(at.x), static_cast<int>(at.y)),
				CXSize(static_cast<int>(size.cx * ctx.map.scale), static_cast<int>(size.cy * ctx.map.scale)),
				mq::MQColor((dt >> 16) & 0xff, (dt >> 8) & 0xff, dt & 0xff, a));
		}
		if (!label.empty())
		{
			const bool beside = b->DrawTemplate.ptaNormalDecal && !b->DrawTemplate.ptaNormal;
			const int left = beside ? rect.left + b->DecalOffset.x + b->DecalSize.cx + 4 : rect.left;
			ControlText(ctx, FontOf(b), label.c_str(), CXRect(left, rect.top, rect.right, rect.bottom),
				WithAlpha(enabled ? TextColor(b->CRNormal, p.text) : p.textDim, a),
				(beside ? DrawText_NoWrap | DrawText_VCenter : DrawText_NoWrap | DrawText_HCenter | DrawText_VCenter) | DrawText_Elide);
		}
	}
	else
	{
		const ImU32 fill = !enabled ? p.disabled : down ? p.buttonDown : on ? p.buttonOn : hover ? p.buttonHover : p.button;
		ctx.dl->AddRectFilled(mn, mx, WithAlpha(fill, a), p.rounding);
		if (!(b->ButtonStyle & ButtonStyle_NoBorder))
			ctx.dl->AddRect(mn, mx, WithAlpha(p.buttonEdge, a), p.rounding);
		ControlText(ctx, FontOf(b), label.c_str(), rect,
			WithAlpha(enabled ? TextColor(b->CRNormal, p.text) : p.textDim, a),
			DrawText_NoWrap | DrawText_HCenter | DrawText_VCenter | DrawText_Elide);
	}

	DrawCooldown(ctx, b, mn, mx, a);
}

static void DrawSpellGem(DrawContext& ctx, CSpellGemWnd* gem, uint8_t a, const CXRect& rect)
{
	const ImVec2 mn = ctx.map.Min(rect);
	mq::imgui::DrawSpellGem(ctx.dl, gem, CXPoint(static_cast<int>(mn.x), static_cast<int>(mn.y)), gem->MouseOver);
	if (gem->SpellIconIndex < 0)
		return;
	uint32_t total = 0;
	const uint32_t left = GemCooldown(gem->SpellSlot, total);
	DrawCooldownOverlay(ctx.dl, mn, ctx.map.Max(rect), left, total);
}

static void DrawGauge(DrawContext& ctx, CGaugeWnd* g, uint8_t a)
{
	const Palette& p = Colors();

	CXStr text;
	float value;
	if (g->EQType == kGaugeMemorize || g->EQType == kGaugeScribe)
		value = s_sideEffectValue[g->EQType - kGaugeMemorize];
	else if (g->bUseTargetVal)
		value = g->TargetVal;
	else
	{
		bool smooth = g->bSmooth;
		value = reinterpret_cast<GaugeValueFn>(__GetGaugeValueFromEQ)(g->EQType, &text, &smooth, g);
	}
	if (value == -1.0f)
		return;

	ImU32 fill = FromARGB(g->FillTint | 0xff000000);
	if (value == -2.0f)
	{
		value = 1000.0f;
		fill = Colors().gaugeSpecial[0];
	}
	else if (value <= -10.0f && value >= -110.0f)
	{
		value = (value + 110.0f) * 10.0f;
		fill = Colors().gaugeSpecial[1];
	}
	else if (value <= -1000.0f && value >= -2000.0f)
	{
		value += 2000.0f;
		fill = Colors().gaugeSpecial[2];
	}

	const CXRect client = g->GetClientRect();
	const int barHeight = g->DrawTemplate.ptaFill ? g->DrawTemplate.ptaFill->GetHeight() : 8;
	const CXRect bar(client.left + g->GaugeOffsetX, client.top + g->GaugeOffsetY, client.right,
		client.top + g->GaugeOffsetY + std::max(barHeight, 2));
	Bar(ctx.dl, ctx.map.Min(bar), ctx.map.Max(bar), value / 1000.0f, WithAlpha(fill, a),
		WithAlpha(p.barBack, a), p.rounding);

	const CXStr& shown = text.empty() ? g->WindowText : text;
	if (!shown.empty())
	{
		const CXRect textRect(client.left + g->TextOffsetX, client.top + g->TextOffsetY, client.right, client.bottom);
		ControlText(ctx, FontOf(g), shown.c_str(), textRect, WithAlpha(TextColor(g->CRNormal, p.text), a),
			DrawText_NoWrap);
	}
}

static void DrawLabel(DrawContext& ctx, CLabel* l, uint8_t a, const CXRect& rect)
{
	COLORREF color = l->CRNormal;
	CXStr text;
	if (l->EQType > 0)
	{
		ctx.dynamic = true;
		bool enabled = true;
		reinterpret_cast<LabelFn>(__GetLabelFromEQ)(l->EQType, &text, &enabled, &color);
	}
	const CXStr& shown = !text.empty() ? text : !l->Text.empty() ? l->Text : l->WindowText;
	if (shown.empty())
		return;

	uint16_t flags = 0;
	if (l->bNoWrap)
		flags |= DrawText_NoWrap;
	if (l->bAlignRight)
		flags |= DrawText_RightJustify;
	else if (l->bAlignCenter)
		flags |= DrawText_HCenter;
	const CXRect textRect(rect.left + l->xOffset, rect.top, rect.right, rect.bottom);
	ControlText(ctx, FontOf(l), shown.c_str(), textRect, WithAlpha(TextColor(color, Colors().text), a), flags);
}

static CXRect Pixels(DrawContext& ctx, const CXRect& r)
{
	const ImVec2 mn = ctx.map.Min(r);
	const ImVec2 mx = ctx.map.Max(r);
	return CXRect(static_cast<int>(mn.x), static_cast<int>(mn.y), static_cast<int>(mx.x), static_cast<int>(mx.y));
}

static void DrawAnim(ImDrawList* dl, CTextureAnimation* ta, const CXPoint& pos, const CXSize& size, const mq::MQColor& color)
{
	if (!ta)
		return;
	if (!perf::Get().animateTextures && !ta->IsGrid() && ta->Frames.GetLength() > 1)
	{
		const STextureAnimationFrame& frame = ta->Frames[0];
		mq::imgui::DrawUITexture(dl, frame.Piece.GetTextureInfo(), pos, size, frame.Piece.GetRect(), color);
		return;
	}
	mq::imgui::DrawTextureAnimation(dl, ta, pos, size, color);
}

static void DrawAnim(ImDrawList* dl, CTextureAnimation* ta, const CXRect& pixels, const mq::MQColor& color)
{
	DrawAnim(dl, ta, pixels.TopLeft(), pixels.GetSize(), color);
}

static void DrawAnimation(DrawContext& ctx, const CTextureAnimation* ta, const CXRect& rect, uint8_t a)
{
	if (ta)
		DrawAnim(ctx.dl, const_cast<CTextureAnimation*>(ta), Pixels(ctx, rect), mq::MQColor(255, 255, 255, a));
}

static void DrawTinted(DrawContext& ctx, const CTextureAnimation* ta, const CXRect& rect, uint32_t tint, uint8_t a)
{
	DrawAnim(ctx.dl, const_cast<CTextureAnimation*>(ta), Pixels(ctx, rect),
		mq::MQColor((tint >> 16) & 0xff, (tint >> 8) & 0xff, tint & 0xff, ((tint >> 24) & 0xff) * a / 255));
}

static CXRect PieceRect(const CScreenPieceTemplate* piece, const CXRect& base)
{
	CXRect r = piece->rect;
	if (piece->bAutoStretchVertical)
	{
		r.top = piece->bTopAnchorToTop ? piece->nTopOffset : base.GetHeight() - piece->nTopOffset;
		r.bottom = piece->bBottomAnchorToTop ? piece->nBottomOffset : base.GetHeight() - piece->nBottomOffset;
	}
	if (piece->bAutoStretchHorizontal)
	{
		r.left = piece->bLeftAnchorToLeft ? piece->nLeftOffset : base.GetWidth() - piece->nLeftOffset;
		r.right = piece->bRightAnchorToLeft ? piece->nRightOffset : base.GetWidth() - piece->nRightOffset;
	}
	if (piece->bRelativePosition)
	{
		r.left += base.left;
		r.right += base.left;
		r.top += base.top;
		r.bottom += base.top;
	}
	return r;
}

static void DrawStaticPieces(DrawContext& ctx, CXWnd* wnd, uint8_t a)
{
	CScreenTemplate* tmpl = static_cast<CSidlScreenWnd*>(wnd)->SidlPiece;
	if (!tmpl)
		return;

	CXRect base = wnd->GetClientRect();
	base.left -= wnd->HScrollPos;
	base.right -= wnd->HScrollPos;
	base.top -= wnd->VScrollPos;
	base.bottom -= wnd->VScrollPos;

	const Palette& p = Colors();
	for (int i = 0; i < tmpl->Pieces.GetLength(); ++i)
	{
		const CScreenPieceTemplate* piece = tmpl->Pieces[i];
		if (!piece)
			continue;
		const EStaticScreenPieceClasses kind = pSidlMgr->GetScreenPieceEnum(piece);
		if (kind != StaticScreenPieceText && kind != StaticScreenPieceAnimation
			&& kind != StaticScreenPieceTintedBlendAnimation)
			continue;
		if (!static_cast<const CStaticScreenPieceTemplate*>(piece)->bAutoDraw)
			continue;

		const CXRect rect = PieceRect(piece, base);
		if (kind == StaticScreenPieceAnimation)
			DrawAnimation(ctx, static_cast<const CStaticAnimationTemplate*>(piece)->ptaTextureAnimation, rect, a);
		else if (kind == StaticScreenPieceTintedBlendAnimation)
		{
			const auto* blend = static_cast<const CStaticTintedBlendAnimationTemplate*>(piece);
			if (blend->ptaLayerOneTexture)
				DrawTinted(ctx, blend->ptaLayerOneTexture, rect, blend->ptaLayerTwoTexture ? blend->colorLayerOneTint : 0xffffffff, a);
			if (blend->ptaLayerTwoTexture)
				DrawTinted(ctx, blend->ptaLayerTwoTexture, rect, blend->ptaLayerOneTexture ? blend->colorLayerTwoTint : 0xffffffff, a);
		}
		else
			ControlText(ctx, static_cast<int>(piece->nFont), piece->strText.c_str(), rect,
				WithAlpha(TextColor(piece->colorText, p.text), a), static_cast<const CStaticTextTemplate*>(piece)->TextFlags);
	}
}

static uint16_t Justify(int justification)
{
	switch (justification)
	{
	case 1:  return DrawText_HCenter;
	case 2:  return DrawText_RightJustify;
	default: return 0;
	}
}

static std::unordered_map<const void*, const CTextureAnimation*> s_animLookups[3];

static const CTextureAnimation* CachedAnimation(int slot, const void* key, const std::function<CXStr()>& name)
{
	auto it = s_animLookups[slot].find(key);
	if (it != s_animLookups[slot].end())
		return it->second;
	const CTextureAnimation* found = pSidlMgr ? pSidlMgr->FindAnimation(name()) : nullptr;
	if (pSidlMgr)
		s_animLookups[slot][key] = found;
	return found;
}

static const CTextureAnimation* TreeArrow(bool expanded)
{
	const char* name = expanded ? "A_TreeCollapse" : "A_TreeExpand";
	return CachedAnimation(0, name, [name] { return CXStr(name); });
}

static bool TreeExpanded(const SListWndLine& line)
{
	void* owner = reinterpret_cast<void*>(line.Data);
	if (!owner)
		return false;
	using GetNode = void* (*)(void*, void**);
	void* node = nullptr;
	reinterpret_cast<GetNode>((*reinterpret_cast<void***>(owner))[0x78 / 8])(owner, &node);
	return node && *(reinterpret_cast<const bool*>(node) + 0x38);
}

static const CTextureAnimation* Suffixed(const CTextureAnimation* ta, bool selected)
{
	const char* suffix = selected ? "Selected" : "Hover";
	return CachedAnimation(selected ? 1 : 2, ta,
		[ta, suffix] { return CXStr(std::string(ta->GetName().c_str()) + suffix); });
}

static void ThemeArrow(DrawContext& ctx, const CXRect& box, bool expanded, uint8_t a)
{
	const ImVec2 mn = ctx.map.Min(box);
	const ImVec2 mx = ctx.map.Max(box);
	const float s = std::min(mx.x - mn.x, mx.y - mn.y) * 0.3f;
	const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
	const ImU32 color = WithAlpha(Colors().text, a);
	if (expanded)
		ctx.dl->AddTriangleFilled(ImVec2(c.x - s, c.y - s * 0.5f), ImVec2(c.x + s, c.y - s * 0.5f), ImVec2(c.x, c.y + s * 0.6f), color);
	else
		ctx.dl->AddTriangleFilled(ImVec2(c.x - s * 0.5f, c.y - s), ImVec2(c.x - s * 0.5f, c.y + s), ImVec2(c.x + s * 0.6f, c.y), color);
}

static void DrawList(DrawContext& ctx, CListWnd* list, uint8_t a)
{
	const Palette& p = Colors();
	const int count = list->GetItemCount();
	const int columns = list->GetColumnCount();
	if (columns <= 0)
		return;
	const CXRect client = list->GetClientRect();

	if (list->ListWndStyle & 0x200000)
	{
		int x = client.left;
		for (int col = 0; col < columns; ++col)
		{
			const SListWndColumn& column = list->Columns[col];
			const CXRect head(x, client.top, x + column.Width, client.top + list->HeaderHeight);
			x += column.Width;
			ctx.dl->AddRectFilled(ctx.map.Min(head), ctx.map.Max(head), WithAlpha(p.title, a));
			ControlText(ctx, FontOf(list), column.StrLabel.c_str(), head, WithAlpha(p.titleText, a),
				static_cast<uint16_t>(DrawText_NoWrap | DrawText_VCenter | DrawText_Elide | Justify(static_cast<int>(list->Columns[col].Flags & 3))));
		}
	}

	if (columns > 1 && list->pColumnSep && (list->ListWndStyle & 0x200000))
	{
		int x = client.left;
		for (int col = 0; col < columns - 1; ++col)
		{
			x += list->Columns[col].Width;
			const ImVec2 top = ctx.map.Point(x, client.top);
			const ImVec2 bottom = ctx.map.Point(x, client.bottom);
			ctx.dl->AddLine(top, bottom, WithAlpha(p.panelBorder, static_cast<uint8_t>(a / 2)));
		}
	}

	for (int row = list->FirstVisibleLine; row >= 0 && row < count; ++row)
	{
		const SListWndLine& line = list->ItemsArray[row];
		if (!line.bVisible)
			continue;
		const CXRect first = list->GetItemRect(row, 0);
		if (first.top >= client.bottom)
			break;
		const CXRect last = list->GetItemRect(row, columns - 1);

		if (line.bIsSeparator == 1)
		{
			const float y = ctx.map.Point(0, (first.top + first.bottom) / 2).y;
			ctx.dl->AddLine(ImVec2(ctx.map.Min(first).x, y), ImVec2(ctx.map.Max(last).x, y), WithAlpha(p.panelBorder, a));
			continue;
		}

		if (row == list->CurSel || line.bSelected)
		{
			const CXRect whole(first.left, first.top, last.right, first.bottom);
			ctx.dl->AddRectFilled(ctx.map.Min(whole), ctx.map.Max(whole), WithAlpha(p.buttonOn, a), p.rounding);
		}

		const int cells = line.Cells.GetLength();
		for (int col = 0; col < columns && col < cells; ++col)
		{
			CXRect cell = list->GetItemRect(row, col);
			const SListWndCell& c = line.Cells[col];
			CXRect r = cell;
			const CTextureAnimation* ta = c.pTA;
			if (c.bOnlyDrawTexture && ta)
			{
				r.left += line.Treedata.Depth * 23 - (line.Treedata.bIsExpandable ? 20 : 0);
				r.right = r.left + const_cast<CTextureAnimation*>(ta)->GetWidth();
				if (perf::Get().stockControlTextures)
				{
					if (row == list->CurSel)
						ta = Suffixed(ta, true);
					else if (line.bEnabled && pWndMgr && cell.ContainsPoint(pWndMgr->MousePoint))
						ta = Suffixed(ta, false);
				}
			}
			if (ta)
			{
				const SListWndColumn& column = list->Columns[col];
				if (column.TextureSize.cx && column.TextureSize.cy)
				{
					const int dx = (column.TextureSize.cx - r.GetWidth()) / 2;
					const int dy = (column.TextureSize.cy - r.GetHeight()) / 2;
					r = CXRect(r.left - dx, r.top - dy, r.right + dx, r.bottom + dy);
				}
				r = CXRect(r.left + column.TextureOffset.x, r.top + column.TextureOffset.y,
					r.right + column.TextureOffset.x, r.bottom + column.TextureOffset.y);
				if (line.Treedata.bIsExpandable)
				{
					if (const CTextureAnimation* arrow = TreeArrow(TreeExpanded(line)))
					{
						CTextureAnimation* at = const_cast<CTextureAnimation*>(arrow);
						const CXRect box(r.left, r.top, r.left + at->GetWidth(), r.top + at->GetHeight());
						if (perf::Get().stockControlTextures)
							DrawAnimation(ctx, at, box, a);
						else
							ThemeArrow(ctx, box, TreeExpanded(line), a);
						r.left += at->GetWidth();
						r.right += at->GetWidth();
					}
				}
				CTextureAnimation* t = const_cast<CTextureAnimation*>(ta);
				DrawAnimation(ctx, t, CXRect(r.left, r.top, r.left + t->GetWidth(), r.top + t->GetHeight()), a);
				r.left += t->GetWidth();
			}
			if (c.bOnlyDrawTexture)
				continue;
			const CXStr text = list->GetItemText(row, col);
			if (text.empty())
				continue;
			const ImU32 color = line.bEnabled ? TextColor(c.Color, p.text) : p.textDim;
			ControlText(ctx, FontOf(list), text.c_str(), r, WithAlpha(color, a),
				static_cast<uint16_t>(DrawText_NoWrap | DrawText_VCenter | DrawText_Elide | Justify(static_cast<int>(list->Columns[col].Flags & 3))));
		}
	}
}

static void DrawCombo(DrawContext& ctx, CComboWnd* combo, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	const ImVec2 mn = ctx.map.Min(rect);
	const ImVec2 mx = ctx.map.Max(rect);
	ctx.dl->AddRectFilled(mn, mx, WithAlpha(combo->MouseOver ? p.buttonHover : p.button, a), p.rounding);
	ctx.dl->AddRect(mn, mx, WithAlpha(p.buttonEdge, a), p.rounding);

	const CXRect client = combo->GetClientRect();
	const int arrow = std::min(client.GetHeight(), 18);
	const CXRect textRect(client.left + 4, client.top, client.right - arrow, client.bottom);
	const CXStr text = combo->GetCurChoiceText();
	ControlText(ctx, FontOf(combo), text.c_str(), textRect, WithAlpha(combo->Enabled ? p.text : p.textDim, a),
		DrawText_NoWrap | DrawText_VCenter | DrawText_Elide);

	const ImVec2 c = ctx.map.Point(client.right - arrow / 2, (client.top + client.bottom) / 2);
	const float s = 3.5f * ctx.map.scale;
	ctx.dl->AddTriangleFilled(ImVec2(c.x - s, c.y - s * 0.5f), ImVec2(c.x + s, c.y - s * 0.5f), ImVec2(c.x, c.y + s * 0.6f),
		WithAlpha(combo->Enabled ? p.text : p.textDim, a));
}

static void DrawEdit(DrawContext& ctx, CEditWnd* edit, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	ctx.dl->AddRectFilled(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(p.barBack, a), p.rounding);
	ctx.dl->AddRect(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(p.buttonEdge, a), p.rounding);

	const CXRect client = edit->GetClientRect();
	const bool focused = pWndMgr && pWndMgr->FocusWindow == edit;

	if (focused && edit->StartPos != edit->EndPos)
	{
		const CXPoint s = edit->GetCharIndexPt(std::min(edit->StartPos, edit->EndPos));
		const CXPoint e = edit->GetCharIndexPt(std::max(edit->StartPos, edit->EndPos));
		const CXRect sel(s.x, client.top, e.x, client.bottom);
		ctx.dl->AddRectFilled(ctx.map.Min(sel), ctx.map.Max(sel), WithAlpha(p.buttonOn, a));
	}

	const CXStr text = edit->GetDisplayString();
	uint16_t flags = DrawText_NoWrap | DrawText_VCenter;
	if (edit->EditStyle & ewsMultiline)
		flags = 0;
	if (edit->eAlign == eta_Center)
		flags |= DrawText_HCenter;
	else if (edit->eAlign == eta_Right)
		flags |= DrawText_RightJustify;
	ControlText(ctx, FontOf(edit), text.c_str(), client, WithAlpha(p.text, a), flags);

	if (focused && (GetTickCount() / 500) % 2 == 0)
	{
		const CXPoint caret = edit->GetCaretPt();
		const CXRect line(caret.x, client.top + 1, caret.x + 1, client.bottom - 1);
		ctx.dl->AddRectFilled(ctx.map.Min(line), ctx.map.Max(line), WithAlpha(p.text, a));
	}
}

static void DrawInvSlot(DrawContext& ctx, CInvSlotWnd* slot, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	const ImVec2 mn = ctx.map.Min(rect);
	const ImVec2 mx = ctx.map.Max(rect);
	ctx.dl->AddRectFilled(mn, mx, WithAlpha(slot->MouseOver ? p.buttonHover : p.button, a), p.rounding);

	if (slot->ptItem)
	{
		const CXRect itemRect(rect.left + slot->ItemOffsetX, rect.top + slot->ItemOffsetY,
			rect.right - slot->ItemOffsetX, rect.bottom - slot->ItemOffsetY);
		DrawAnimation(ctx, slot->ptItem, itemRect, a);
	}

	if (slot->Quantity > 0)
	{
		char count[16];
		std::snprintf(count, sizeof(count), "%d", slot->Quantity);
		const CXRect countRect(rect.left, rect.bottom - 12, rect.right - 1, rect.bottom);
		ControlText(ctx, slot->TextFontStyle, count, countRect, WithAlpha(p.text, a),
			DrawText_NoWrap | DrawText_RightJustify);
	}

	ImU32 edge = p.buttonEdge;
	if (slot->bSelected)
		edge = p.selected;
	else if (slot->bFindSelected)
		edge = p.findSelected;
	ctx.dl->AddRect(mn, mx, WithAlpha(edge, a), p.rounding);
}

static void DrawSlider(DrawContext& ctx, CSliderWnd* slider, uint8_t a)
{
	const Palette& p = Colors();
	const CXRect client = slider->GetClientRect();
	const int cy = (client.top + client.bottom) / 2;
	const int thumb = std::min(client.GetHeight(), 12);
	const CXRect track(client.left + thumb / 2, cy - 2, client.right - thumb / 2, cy + 2);
	ctx.dl->AddRectFilled(ctx.map.Min(track), ctx.map.Max(track), WithAlpha(p.barBack, a), p.rounding);

	const int span = std::max(slider->NumTicks - 1, 1);
	const float ratio = std::clamp(static_cast<float>(slider->Value) / span, 0.0f, 1.0f);
	const int x = track.left + static_cast<int>(ratio * track.GetWidth());
	const CXRect filled(track.left, track.top, x, track.bottom);
	ctx.dl->AddRectFilled(ctx.map.Min(filled), ctx.map.Max(filled), WithAlpha(p.buttonOn, a), p.rounding);

	const CXRect knob(x - thumb / 2, cy - thumb / 2, x + thumb / 2, cy + thumb / 2);
	ctx.dl->AddRectFilled(ctx.map.Min(knob), ctx.map.Max(knob), WithAlpha(slider->MouseOver ? p.buttonDown : p.buttonHover, a), p.rounding);
	ctx.dl->AddRect(ctx.map.Min(knob), ctx.map.Max(knob), WithAlpha(p.buttonEdge, a), p.rounding);
}

using StmlLines = CircularArrayClass2<STextLine>;

static const STextLine* StmlLine(const StmlLines& lines, int i)
{
	if (!lines.Chunks)
		return nullptr;
	const int index = i + (i < lines.WrapIndex ? lines.HeadIndex : -lines.WrapIndex);
	const STextLine* chunk = lines.Chunks[index >> lines.ChunkShift];
	return chunk ? chunk + (index & lines.ChunkMask) : nullptr;
}

static ImU32 UserColor(int index)
{
	return GetColorForChatColor(index).ToImU32();
}

static ImU32 StmlColor(const CStmlWnd* stml, const SFormattedText& piece)
{
	const int id = piece.LinkID;
	if (id < 0 || id >= stml->Links.GetLength())
		return FromARGB(piece.Font.color);

	const int type = stml->Links[id].Type;
	const bool over = id == stml->MousedOverLinkID;
	if (over)
	{
		if (type == STML_LINK_PLAYER)
			return Colors().playerLinkHover;
		if (type == STML_LINK_SPAM)
			return Colors().spamLinkHover;
		return FromARGB(id == stml->CapturedLinkID ? stml->ALinkColor : stml->MLinkColor);
	}

	switch (type)
	{
	case 6:
	case 12:
	case 15:  return UserColor(USERCOLOR_LINK);
	case STML_LINK_PLAYER: return FromARGB(piece.Font.color);
	case STML_LINK_SPAM:   return Colors().spamLink;
	case 11:  return UserColor(USERCOLOR_ACHIEVEMENT);
	case 13:
	case 14:  return UserColor(USERCOLOR_DIALOG_LINK);
	case 17:  return UserColor(USERCOLOR_FACTION_LINK);
	default:  return FromARGB(stml->LinkColor);
	}
}

static void DrawStmlLines(DrawContext& ctx, CStmlWnd* stml, const StmlLines& lines, const CXRect& origin, uint8_t a);

static void DrawStmlTable(DrawContext& ctx, CStmlWnd* stml, const STextLine* line, int tableId, const CXRect& origin, uint8_t a)
{
	if (tableId < 0 || tableId >= stml->Tables.GetLength())
		return;
	const STable& table = stml->Tables[tableId];
	int y = line->yTop + origin.top;
	for (int r = 0; r < table.Rows.GetLength(); ++r)
	{
		const ArrayClass2<STableCell>& cells = table.Rows[r];
		int x = origin.left;
		int bottom = y;
		for (int c = 0; c < cells.GetLength(); ++c)
		{
			const STableCell& cell = cells[c];
			const CXRect rect(cell.Rect.left + x, cell.Rect.top + y, cell.Rect.right + x, cell.Rect.bottom + y);
			DrawStmlLines(ctx, stml, cell.Lines, rect, a);
			x = rect.right;
			bottom = rect.bottom;
		}
		y = bottom;
	}
}

static void DrawStmlLines(DrawContext& ctx, CStmlWnd* stml, const StmlLines& lines, const CXRect& origin, uint8_t a)
{
	const int count = lines.GetLength();
	for (int i = 0; i < count; ++i)
	{
		const STextLine* line = StmlLine(lines, i);
		if (!line)
			continue;
		if (line->yBottom - stml->VScrollPos < 0)
			continue;
		if (line->yTop - stml->VScrollPos + origin.top > origin.bottom)
			break;

		for (int j = 0; j < line->TextPieces.GetLength(); ++j)
		{
			const SFormattedText& piece = line->TextPieces[j];
			const int x = piece.Left - stml->HScrollPos + origin.left;
			const ImU32 color = StmlColor(stml, piece);

			if (piece.Texture)
			{
				const int w = piece.Texture->GetWidth();
				const int h = piece.Texture->GetHeight();
				const int top = line->yBottom - stml->VScrollPos - h + origin.top;
				if (piece.LinkID >= 0)
				{
					const CXRect back(x - 1, top - 1, x + w + 1, top + h + 1);
					ctx.dl->AddRectFilled(ctx.map.Min(back), ctx.map.Max(back), WithAlpha(color, a));
				}
				DrawAnimation(ctx, piece.Texture, CXRect(x, top, x + w, top + h), a);
			}
			else if (piece.TableID != -1)
				DrawStmlTable(ctx, stml, line, piece.TableID, origin, a);
			else if (piece.Font.face && !piece.Text.empty())
			{
				const int h = piece.Font.face->GetHeight();
				const int top = line->yBottom - stml->VScrollPos - h + origin.top;
				if (top <= origin.top - h || top >= origin.bottom)
					continue;
				ControlText(ctx, piece.Font.face->FontStyle, piece.Text.c_str(), CXRect(x, top, origin.right + 5, top + h),
					WithAlpha(color, a), stml->bAlignCenter ? DrawText_NoWrap | DrawText_HCenter : DrawText_NoWrap);
			}
		}
	}
}

static void DrawStml(DrawContext& ctx, CStmlWnd* stml, uint8_t a)
{
	if (stml->bReparseNow)
		return;
	DrawStmlLines(ctx, stml, stml->TextLines, stml->GetClientClipRect(), a);
}

static bool BeginHost(const void* key, int part, const ImVec2& pos, const ImVec2& size, uint8_t a)
{
	char name[48];
	std::snprintf(name, sizeof(name), "##mirror%p.%d", key, part);
	ImGui::SetNextWindowPos(pos);
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_Alpha, a / 255.0f);
	const bool open = ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground
		| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav
		| ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
	ImGui::PopStyleVar(3);
	return open;
}

static bool Occluded(const DrawContext& ctx, const ImVec2& pos, const ImVec2& size)
{
	if (!ctx.above)
		return false;
	for (const CXRect& r : *ctx.above)
	{
		const ImVec2 mn = ctx.map.Min(r);
		const ImVec2 mx = ctx.map.Max(r);
		if (pos.x < mx.x && pos.x + size.x > mn.x && pos.y < mx.y && pos.y + size.y > mn.y)
			return true;
	}
	return false;
}

static void DrawScrollbar(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect& rect, bool vertical)
{
	if (!ctx.hosts)
		return;
	const CXRect client = wnd->GetClientRect();
	const int max = vertical ? wnd->VScrollMax : wnd->HScrollMax;
	const int pos = vertical ? wnd->VScrollPos : wnd->HScrollPos;
	const int view = vertical ? client.GetHeight() : client.GetWidth();
	if (max <= 0 || view <= 0)
		return;

	const float thickness = ImGui::GetStyle().ScrollbarSize;
	const ImVec2 mn = ctx.map.Min(client);
	const ImVec2 mx = ctx.map.Max(client);
	const ImVec2 edge = ctx.map.Max(rect);
	const ImVec2 at = vertical ? ImVec2(edge.x - thickness, mn.y) : ImVec2(mn.x, edge.y - thickness);
	const ImVec2 size = vertical ? ImVec2(thickness, mx.y - mn.y) : ImVec2(mx.x - mn.x, thickness);
	if (size.x <= 0.0f || size.y <= 0.0f || Occluded(ctx, at, size))
		return;

	if (BeginHost(wnd, vertical ? 1 : 2, at, size, a))
	{
		ImGuiWindow* host = ImGui::GetCurrentWindow();
		const ImGuiAxis axis = vertical ? ImGuiAxis_Y : ImGuiAxis_X;
		ImS64 scroll = pos;
		const ImRect bb(host->Pos, ImVec2(host->Pos.x + size.x, host->Pos.y + size.y));
		ImGui::ScrollbarEx(bb, host->GetID(vertical ? "##v" : "##h"), axis, &scroll, view, static_cast<ImS64>(view) + max,
			ImDrawFlags_RoundCornersAll);
		if (scroll != pos)
		{
			if (vertical)
				wnd->SetVScrollPos(static_cast<int>(scroll));
			else
				wnd->SetHScrollPos(static_cast<int>(scroll));
		}
	}
	ImGui::End();
}

static void DrawTitleButtons(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect& title)
{
	if (!ctx.hosts)
		return;
	const uint32_t style = wnd->WindowStyle;
	const bool close = (style & CWS_CLOSE) != 0;
	const bool minimize = (style & CWS_MINIMIZE) != 0;
	if (!close && !minimize)
		return;

	const float button = ImGui::GetFontSize();
	const float gap = 4.0f;
	const ImVec2 mn = ctx.map.Min(title);
	const ImVec2 mx = ctx.map.Max(title);
	const ImVec2 size((close && minimize ? 2.0f : 1.0f) * button + (close && minimize ? gap : 0.0f), button);
	const ImVec2 at(mx.x - size.x - 4.0f, mn.y + (mx.y - mn.y - button) * 0.5f);
	if (Occluded(ctx, at, size))
		return;

	if (BeginHost(wnd, 3, at, size, a))
	{
		ImGuiWindow* host = ImGui::GetCurrentWindow();
		float x = host->Pos.x;
		if (minimize)
		{
			host->Collapsed = wnd->Minimized;
			if (ImGui::CollapseButton(host->GetID("##minimize"), ImVec2(x, host->Pos.y), nullptr))
				wnd->Minimize(!wnd->Minimized);
			host->Collapsed = false;
			x += button + gap;
		}
		if (close && ImGui::CloseButton(host->GetID("##close"), ImVec2(x, host->Pos.y)))
			wnd->Show(false, false);
	}
	ImGui::End();
}

static void DrawHotButton(DrawContext& ctx, CHotButton* hot, uint8_t a, const CXRect& rect)
{
	const Palette& p = Colors();
	const ImVec2 mn = ctx.map.Min(rect);
	const ImVec2 mx = ctx.map.Max(rect);
	ctx.dl->AddRectFilled(mn, mx, WithAlpha(hot->MouseOver ? p.buttonHover : p.button, a), p.rounding);
	DrawAnimation(ctx, hot->DecalIcon, CXRect(rect.left + 2, rect.top + 2, rect.right - 2, rect.bottom - 2), a);
	if (!hot->LastLabel.empty())
		ControlText(ctx, FontOf(hot), hot->LastLabel.c_str(), rect, WithAlpha(p.text, a),
			DrawText_NoWrap | DrawText_HCenter | DrawText_VCenter | DrawText_Elide);
	ctx.dl->AddRect(mn, mx, WithAlpha(p.buttonEdge, a), p.rounding);
}

struct MapSnapshot
{
	struct Line
	{
		float    x1, y1, x2, y2, z1, z2;
		uint32_t color;
		int      layer;
		bool     marked;
		const void* live;
	};
	struct Label
	{
		float       x, y, z;
		uint32_t    color;
		int         layer;
		int         size;
		int         width, height, offsetX, offsetY;
		bool        selected;
		std::string text;
		const void* live;
	};
	std::vector<Line>  lines;
	std::vector<Label> labels;
};

static MapSnapshot s_mapSnapshot;
static bool        s_mapCapture = false;
static bool        s_mapHooked = false;
static uintptr_t   s_mapDrawAddress = 0;
static int         s_mapDraws = 0;
static int         s_mapPostDraws = 0;
static int         s_mapCaptures = 0;
static CXRect      s_mapInner;
static bool        s_mapActive = false;
static bool        s_mapDebug = false;
static uintptr_t   s_mapPanning = 0;

template <typename T>
static T Field(const void* base, size_t offset);

static void TakeMapSnapshot(const MapViewMap* map)
{
	MapSnapshot& snap = s_mapSnapshot;
	snap.lines.clear();
	snap.labels.clear();

	std::vector<const void*> marked;
	for (const MapViewLineNode* node = map->markedLines; node; node = node->pNext)
		marked.push_back(node->pLine);
	const void* selected = map->markedLabel;

	for (const MapViewLine* line = map->pLines; line; line = line->pNext)
		snap.lines.push_back({ line->Start.X, line->Start.Y, line->End.X, line->End.Y, line->Start.Z, line->End.Z,
			Field<uint32_t>(&line->Color, 0), line->Layer, std::find(marked.begin(), marked.end(), line) != marked.end(), line });

	for (const MapViewLabel* label = map->pLabels; label; label = label->pNext)
		snap.labels.push_back({ label->Location.X, label->Location.Y, label->Location.Z, Field<uint32_t>(&label->Color, 0),
			label->Layer, label->Size, label->Width, label->Height, label->OffsetX, label->OffsetY, label == selected,
			label->Label ? label->Label : "", label });
}

class MapDrawHook
{
public:
	DETOUR_TRAMPOLINE_DEF_MEMBER(MapDrawHook, int, PostDraw_Trampoline, ())
	int PostDraw_Detour()
	{
		if (s_mapCapture)
		{
			++s_mapCaptures;
			TakeMapSnapshot(reinterpret_cast<const MapViewMap*>(this));
			return 0;
		}
		return PostDraw_Trampoline();
	}
};

static constexpr size_t kPostDrawSlot = 0x28 / sizeof(void*);

using PreCalcRenderValuesFn = void (*)(MapViewMap*);

static PreCalcRenderValuesFn s_preCalcRenderValues = nullptr;
static uintptr_t             s_currentMapLine = 0;

// MapViewMap::TransformPoint (2026-11-12 live @ 0x14047CC10)
static ImVec2 MapPoint(const MapViewMap* map, float x, float y, const CXRect& client)
{
	x += map->mapViewMaxX;
	y += map->mapViewMaxY;
	if (map->zoom != 1.0f)
	{
		x = x * map->zoom - map->lineOffsetX;
		y = y * map->zoom - map->lineOffsetY;
	}
	x *= map->mapViewScaleX;
	y *= map->mapViewScaleY;
	if (map->zoom == 1.0f)
	{
		x += map->scaleDiffX;
		y += map->scaleDiffY;
	}
	else
	{
		x += static_cast<float>(client.right - client.left) * 0.5f;
		y += static_cast<float>(client.bottom - client.top) * 0.5f;
	}
	return ImVec2(x + static_cast<float>(map->panOffsetX), y + static_cast<float>(map->panOffsetY));
}

template <typename T>
static T Field(const void* base, size_t offset)
{
	T value;
	std::memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(T));
	return value;
}

static ImU32 Opaque(uint32_t argb)
{
	return FromARGB(argb | 0xff000000);
}

static void DrawPlayerIndicators(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect&)
{
	const auto* player = static_cast<const CPlayerWnd*>(wnd);
	const bool attacking = player->bDrawAutoAttackRect;
	if (!attacking && !player->bDrawAutoRangeAttackRect)
		return;
	const uint32_t pulse = static_cast<uint32_t>(player->AttackIndicatorPulseValue);
	uint32_t tint = pulse << 8 | (pulse & 0xff);
	tint = attacking ? (tint | ToARGB(Colors().autoAttack)) : ((tint << 8) | ToARGB(Colors().autoRange));

	const CXRect base = wnd->GetClientRect();
	const CStaticAnimationTemplate* pieces[] = { player->pAttackIndicatorAnimTop, player->pAttackIndicatorAnimBottom,
		player->pAttackIndicatorAnimLeft, player->pAttackIndicatorAnimRight, player->pAttackIndicatorAnimFill };
	for (const auto* piece : pieces)
	{
		if (piece && piece->ptaTextureAnimation)
			DrawTinted(ctx, piece->ptaTextureAnimation, PieceRect(piece, base), tint, a);
	}
}

static void DrawTargetIndicators(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect&)
{
	const auto* targetWnd = static_cast<const CTargetWnd*>(wnd);
	const uint32_t tint = targetWnd->conColorRgba;
	if (!pTarget || tint == 0)
		return;
	const CXRect base = wnd->GetClientRect();
	const CStaticAnimationTemplate* pieces[] = { targetWnd->pTargetBoxAnimTop, targetWnd->pTargetBoxAnimBottom,
		targetWnd->pTargetBoxAnimLeft, targetWnd->pTargetBoxAnimRight, targetWnd->pTargetBoxAnimFill };
	for (const auto* piece : pieces)
	{
		if (piece && piece->ptaTextureAnimation)
			DrawTinted(ctx, piece->ptaTextureAnimation, PieceRect(piece, base), tint, a);
	}
}

static void DrawCompassMarkers(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect&)
{
	auto* compass = static_cast<CCompassWnd*>(wnd);
	const CXRect inner = wnd->GetInnerRect();
	for (int i = 0; i < compass->lineData.GetLength(); ++i)
	{
		CompassLineSource* marker = compass->lineData[i];
		if (!marker)
			continue;
		if (marker->ShowLineCallback)
			marker->ShowLine = marker->ShowLineCallback(marker->ShowLineContext);
		if (!marker->ShowLine || !marker->InView)
			continue;

		const int x = marker->OffsetX + inner.left;
		const ImU32 color = WithAlpha(IM_COL32(marker->Red & 0xff, marker->Green & 0xff, marker->Blue & 0xff, 255), a);
		for (int dx = 0; dx < 2; ++dx)
			ctx.dl->AddLine(ctx.map.Point(x + dx, inner.top + 4), ctx.map.Point(x + dx, inner.bottom), color);
	}
}

static void DrawExtendedTargetHighlight(DrawContext& ctx, CXWnd* wnd, uint8_t a, const CXRect&)
{
	const auto* extended = static_cast<const CExtendedTargetWnd*>(wnd);
	const int index = extended->SelectedIndex;
	if (index < 0 || index >= MAX_EXTENDED_TARGET_SIZE)
		return;
	CXWnd* upper = extended->pHPGauge[index];
	CXWnd* lower = extended->pAggroPctLbl[index];
	if (!upper || !lower)
		return;
	const CXRect top = upper->GetClientRect();
	const CXRect bottom = lower->GetClientRect();
	const CXRect box(bottom.left - 1, top.top, top.right + 1, bottom.bottom + 1);
	ctx.dl->AddRect(ctx.map.Min(box), ctx.map.Max(box), WithAlpha(Opaque(upper->CRNormal), a));
}

static void DrawMap(DrawContext& ctx, CXWnd* wnd, uint8_t a)
{
	MapViewMap* map = static_cast<MapViewMap*>(wnd);
	const CXRect inner = wnd->GetInnerRect();
	s_mapInner = inner;
	s_mapActive = wnd->IsActive();
	++s_mapDraws;
	if (inner.GetWidth() <= 0 || inner.GetHeight() <= 0)
		return;

	if (ctx.hosts && s_mapHooked)
	{
		s_mapCapture = true;
		++s_mapPostDraws;
		wnd->PostDraw();
		s_mapCapture = false;
	}
	if (s_preCalcRenderValues)
		s_preCalcRenderValues(map);
	const CXRect client = wnd->GetClientRect();
	const auto eq = [&](float x, float y)
	{
		const ImVec2 p = MapPoint(map, x, y, client);
		return ImVec2(inner.left + p.x, inner.top + p.y);
	};
	const auto project = [&](float x, float y)
	{
		const ImVec2 at = eq(x, y);
		return ImVec2(at.x * ctx.map.scale, at.y * ctx.map.scale);
	};

	if (s_mapDebug && ctx.hosts)
	{
		const CXPoint mp = pWndMgr ? pWndMgr->MousePoint : CXPoint();
		const ImVec2 origin = eq(0.0f, 0.0f);
		char text[512];
		std::snprintf(text, sizeof(text),
			"map %p active %d panning %s\n"
			"zoom %.3f  pan %d,%d  lineOff %.1f,%.1f\n"
			"maxXY %.1f,%.1f  scaleDiff %.1f,%.1f  scale %.4f,%.4f\n"
			"inner %d,%d %dx%d  client %dx%d\n"
			"mouse %d,%d  world origin -> %.0f,%.0f  precalc %s  hooked %d  captures %d",
			static_cast<const void*>(map), wnd->IsActive() ? 1 : 0,
			s_mapPanning ? (*reinterpret_cast<const uint8_t*>(s_mapPanning) ? "YES" : "no") : "?",
			map->zoom, map->panOffsetX, map->panOffsetY, map->lineOffsetX, map->lineOffsetY,
			map->mapViewMaxX, map->mapViewMaxY, map->scaleDiffX, map->scaleDiffY, map->mapViewScaleX, map->mapViewScaleY,
			inner.left, inner.top, inner.GetWidth(), inner.GetHeight(), client.GetWidth(), client.GetHeight(),
			mp.x, mp.y, origin.x, origin.y, s_preCalcRenderValues ? "ok" : "MISSING", s_mapHooked ? 1 : 0, s_mapCaptures);
		ImDrawList* fg = ImGui::GetForegroundDrawList();
		const ImVec2 at = ctx.map.Point(inner.left + 4, inner.top + 4);
		const ImVec2 size = ImGui::CalcTextSize(text);
		fg->AddRectFilled(ImVec2(at.x - 2, at.y - 2), ImVec2(at.x + size.x + 2, at.y + size.y + 2), IM_COL32(0, 0, 0, 200));
		fg->AddText(at, IM_COL32(255, 255, 0, 255), text);
		const ImVec2 o(origin.x * ctx.map.scale, origin.y * ctx.map.scale);
		fg->AddCircle(o, 6.0f, IM_COL32(255, 0, 255, 255), 12, 2.0f);
	}

	const PlayerClient* me = pLocalPlayer.get();
	const bool zoneMatches = me && static_cast<int>(me->Zone) == static_cast<int>(map->zoneId);
	float zLow = 0.0f, zHigh = 0.0f;
	if (me)
	{
		const float feet = me->Z - me->Height * 0.625f;
		zLow = feet - static_cast<float>(map->minZ);
		zHigh = feet + static_cast<float>(map->maxZ);
	}
	const bool zFilter = map->zFilterActive && me;

	const auto visible = [&](int layer) { return layer >= 0 && layer < 4 && ((map->layerFilter >> layer) & 1); };

	const MapSnapshot::Label* hoverLabel = nullptr;
	const MapSnapshot::Line*  hoverLine = nullptr;
	const CXPoint mouse = pWndMgr ? pWndMgr->MousePoint : CXPoint();
	if (wnd->IsActive() && mouse.x >= inner.left && mouse.x < inner.right && mouse.y >= inner.top && mouse.y < inner.bottom)
	{
		float labelDistance = 20.0f;
		float lineDistance = 3.0f;
		for (const MapSnapshot::Label& label : s_mapSnapshot.labels)
		{
			if (!visible(label.layer) || (zFilter && (label.z < zLow || label.z > zHigh)))
				continue;
			const ImVec2 at = eq(label.x, label.y);
			const float distance = std::hypot(mouse.x - at.x, mouse.y - at.y);
			if (distance < labelDistance)
			{
				hoverLabel = &label;
				labelDistance = distance;
			}
		}
		for (const MapSnapshot::Line& line : s_mapSnapshot.lines)
		{
			if (!visible(line.layer) || (zFilter && ((line.z1 < zLow && line.z2 < zLow) || (line.z1 > zHigh && line.z2 > zHigh))))
				continue;
			const ImVec2 a0 = eq(line.x1, line.y1);
			const ImVec2 b0 = eq(line.x2, line.y2);
			const float vx = b0.x - a0.x, vy = b0.y - a0.y;
			float dx = mouse.x - a0.x, dy = mouse.y - a0.y;
			const float along = dx * vx + dy * vy;
			if (along > 0.0f)
			{
				const float length = vx * vx + vy * vy;
				if (along < length)
				{
					dx = mouse.x - (a0.x + along / length * vx);
					dy = mouse.y - (a0.y + along / length * vy);
				}
				else
				{
					dx = mouse.x - b0.x;
					dy = mouse.y - b0.y;
				}
			}
			const float distance = std::hypot(dx, dy);
			if (distance < lineDistance)
			{
				hoverLine = &line;
				lineDistance = distance;
			}
		}
		if (hoverLabel && hoverLine)
		{
			if (labelDistance <= lineDistance)
				hoverLine = nullptr;
			else
				hoverLabel = nullptr;
		}
	}
	if (ctx.hosts)
	{
		if (__CurrentMapLabel)
			*reinterpret_cast<const void**>(__CurrentMapLabel) = hoverLabel ? hoverLabel->live : nullptr;
		if (s_currentMapLine)
			*reinterpret_cast<const void**>(s_currentMapLine) = hoverLine ? hoverLine->live : nullptr;
	}

	ctx.dl->PushClipRect(ctx.map.Min(inner), ctx.map.Max(inner), true);

	for (const MapSnapshot::Line& line : s_mapSnapshot.lines)
	{
		if (!visible(line.layer))
			continue;
		if (zFilter && ((line.z1 < zLow && line.z2 < zLow) || (line.z1 > zHigh && line.z2 > zHigh)))
			continue;
		const ImU32 color = (line.marked || &line == hoverLine) ? Colors().selected : WithAlpha(Opaque(line.color), a);
		ctx.dl->AddLine(project(line.x1, line.y1), project(line.x2, line.y2), color);
	}

	if (map->lineActive && me)
		ctx.dl->AddLine(project(map->currentPoint.X, map->currentPoint.Y), project(-me->X, -me->Y),
			WithAlpha(Opaque(Field<uint32_t>(&map->currentColor, 0)), a));

	for (const MapSnapshot::Label& label : s_mapSnapshot.labels)
	{
		if (!visible(label.layer))
			continue;
		if (zFilter && (label.z < zLow || label.z > zHigh))
			continue;
		const bool highlighted = label.selected || &label == hoverLabel;
		const ImU32 color = highlighted ? Colors().selected : WithAlpha(Opaque(label.color), a);
		const ImVec2 at = project(label.x, label.y);
		const float s = ctx.map.scale;
		ctx.dl->AddLine(ImVec2(at.x - s, at.y), ImVec2(at.x + 2.0f * s, at.y), color);
		ctx.dl->AddLine(ImVec2(at.x, at.y - s), ImVec2(at.x, at.y + 2.0f * s), color);

		if ((!map->showLabels && !highlighted) || label.text.empty())
			continue;
		const int style = std::clamp(label.size, 1, 3) - 1;
		int x = static_cast<int>(at.x / s);
		int y = static_cast<int>(at.y / s);
		if (label.offsetX == 0 && label.offsetY == 0)
		{
			x -= label.width / 2;
			y -= label.height + 2;
		}
		else
		{
			x += label.offsetX;
			y += label.offsetY;
		}
		ControlText(ctx, style, label.text.c_str(), CXRect(x, y, x + 300, y + label.height), color, DrawText_NoWrap);
	}

	const CGroup* group = pLocalPC ? pLocalPC->Group : nullptr;
	if (map->showGroup && zoneMatches && group)
	{
		for (const CGroupMember* member : *group)
		{
			const PlayerClient* spawn = member ? member->pPlayer : nullptr;
			if (!spawn || spawn == me)
				continue;
			const ImVec2 at = project(-spawn->X, -spawn->Y);
			const float s = 4.0f * ctx.map.scale;
			const ImU32 color = WithAlpha(Opaque(Field<uint32_t>(&map->groupColor, 0)), a);
			ctx.dl->AddQuad(ImVec2(at.x, at.y - s), ImVec2(at.x + s, at.y), ImVec2(at.x, at.y + s), ImVec2(at.x - s, at.y), color);
			if (map->showNames)
			{
				const char* name = spawn->Name;
				ControlText(ctx, 1, name, CXRect(static_cast<int>(at.x / ctx.map.scale) - 50, static_cast<int>(at.y / ctx.map.scale) - 16,
					static_cast<int>(at.x / ctx.map.scale) + 50, static_cast<int>(at.y / ctx.map.scale)), color, DrawText_NoWrap | DrawText_HCenter);
			}
		}
	}

	if (map->canAddToMap && me)
	{
		const ImVec2 at = project(-me->X, -me->Y);
		const float angle = me->Heading * (6.2831853f / 512.0f);
		const ImVec2 forward(-std::sin(angle), -std::cos(angle));
		const ImVec2 side(-forward.y, forward.x);
		const float s = ctx.map.scale;
		const ImVec2 tip(at.x + forward.x * 7.0f * s, at.y + forward.y * 7.0f * s);
		const ImVec2 left(at.x - forward.x * 4.0f * s + side.x * 4.0f * s, at.y - forward.y * 4.0f * s + side.y * 4.0f * s);
		const ImVec2 right(at.x - forward.x * 4.0f * s - side.x * 4.0f * s, at.y - forward.y * 4.0f * s - side.y * 4.0f * s);
		ctx.dl->AddTriangleFilled(tip, left, right, WithAlpha(Opaque(Field<uint32_t>(&map->myColor, 0)), a));
	}

	ctx.dl->PopClipRect();

	char range[16];
	std::snprintf(range, sizeof(range), "%d", map->range);
	const char* format = pStringTable ? pStringTable->getString(0x1a4a) : nullptr;
	std::string text = format ? format : "%s";
	if (const size_t at = text.find("%s"); at != std::string::npos)
		text.replace(at, 2, range);
	else
		text = range;
	ControlText(ctx, 1, text.c_str(), CXRect(inner.left, inner.bottom - 14, inner.right - 2, inner.bottom),
		WithAlpha(TextColor(wnd->CRNormal, Colors().text), a), DrawText_NoWrap | DrawText_RightJustify);
}

static void DrawTabs(DrawContext& ctx, CTabWnd* tabs, uint8_t a)
{
	const Palette& p = Colors();
	const CXRect page = tabs->GetPageClientRect();
	ctx.dl->AddRect(ctx.map.Min(page), ctx.map.Max(page), WithAlpha(p.panelBorder, a), p.rounding);
	if (!tabs->bShowTabs)
		return;

	for (int i = 0; i < tabs->GetNumTabs(); ++i)
	{
		const CPageWnd* tabPage = tabs->GetPageFromTabIndex(i);
		if (!tabPage)
			continue;
		const CXRect tab = tabs->GetTabRect(i);
		const bool current = i == tabs->GetCurrentTabIndex();
		ctx.dl->AddRectFilled(ctx.map.Min(tab), ctx.map.Max(tab), WithAlpha(current ? p.buttonOn : p.button, a), p.rounding,
			ImDrawFlags_RoundCornersTop);
		ctx.dl->AddRect(ctx.map.Min(tab), ctx.map.Max(tab), WithAlpha(p.buttonEdge, a), p.rounding, ImDrawFlags_RoundCornersTop);
		CXRect textRect = tab;
		const CTextureAnimation* icon = current && tabPage->pTATabIconActive ? tabPage->pTATabIconActive : tabPage->pTATabIcon;
		const CXStr label = tabPage->GetTabText();
		if (icon)
		{
			CTextureAnimation* ta = const_cast<CTextureAnimation*>(icon);
			const int w = std::min(ta->GetWidth(), tab.GetWidth());
			const int h = std::min(ta->GetHeight(), tab.GetHeight());
			const int left = label.empty() ? tab.left + (tab.GetWidth() - w) / 2 : tab.left + 2;
			const int top = tab.top + (tab.GetHeight() - h) / 2;
			DrawAnimation(ctx, ta, CXRect(left, top, left + w, top + h), a);
			textRect.left = left + w + 2;
		}
		if (!label.empty())
			ControlText(ctx, FontOf(tabs), label.c_str(), textRect, WithAlpha(p.text, a),
				static_cast<uint16_t>(DrawText_NoWrap | DrawText_VCenter | (icon ? 0 : DrawText_HCenter) | DrawText_Elide));
	}
}

std::string LabelText(int eqType)
{
	CXStr text;
	bool enabled = true;
	COLORREF color = 0;
	reinterpret_cast<LabelFn>(__GetLabelFromEQ)(eqType, &text, &enabled, &color);
	return text.c_str();
}

void ForgetControlCache()
{
	ForgetUiDrawCache();
	s_types.clear();
	for (auto& lookups : s_animLookups)
		lookups.clear();
}

bool MapDebug()          { return s_mapDebug; }
void SetMapDebug(bool on) { s_mapDebug = on; }

std::string MapStatus()
{
	char buffer[200];
	std::snprintf(buffer, sizeof(buffer), "map: hook %s, drawn %d, PostDraw calls %d, captures %d, lines %zu, labels %zu, inner %dx%d, active %d",
		s_mapHooked ? "on" : "off", s_mapDraws, s_mapPostDraws, s_mapCaptures, s_mapSnapshot.lines.size(),
		s_mapSnapshot.labels.size(), s_mapInner.GetWidth(), s_mapInner.GetHeight(), s_mapActive ? 1 : 0);
	return buffer;
}

void InitControls()
{
	const scan::Module game = scan::Game();
	s_preCalcRenderValues = reinterpret_cast<PreCalcRenderValuesFn>(MapViewMap__PreCalcRenderValues
		? MapViewMap__PreCalcRenderValues : scan::Find(game, sig::MapViewMap__PreCalcRenderValues));
	if (const uintptr_t hit = scan::Find(game, sig::pinstCurrentMapLine))
	{
		const sig::RipRef& ref = sig::pinstCurrentMapLineRef;
		s_currentMapLine = scan::Rip(game, hit + ref.insn, ref.disp, ref.len);
	}
	if (const uintptr_t hit = scan::Find(game, sig::pinstMapPanning))
	{
		const sig::RipRef& ref = sig::pinstMapPanningRef;
		s_mapPanning = scan::Rip(game, hit + ref.insn, ref.disp, ref.len);
	}

	void* const* vtable = reinterpret_cast<void* const*>(MapViewMap__vftable);
	s_mapDrawAddress = reinterpret_cast<uintptr_t>(vtable[kPostDrawSlot]);
	s_mapHooked = EzDetour(s_mapDrawAddress, &MapDrawHook::PostDraw_Detour, &MapDrawHook::PostDraw_Trampoline);
}

void ShutdownControls()
{
	if (s_mapHooked)
		RemoveDetour(s_mapDrawAddress);
	s_mapHooked = false;
}

void PulseSideEffectGauges()
{
	s_sideEffectValue[0] = s_sideEffectValue[1] = -1.0f;
	const CXWnd* bookWnd = pSpellBookWnd.get();
	if (!bookWnd || !bookWnd->IsVisible() || Debug().keepNative)
		return;
	const SkinnedWindow* book = FindSkinned("SpellBookWnd");
	const bool native = book && book->replace && book->wnd == bookWnd;
	if (!native && !IsMirrored(bookWnd))
		return;
	bool smooth = false;
	s_sideEffectValue[0] = reinterpret_cast<GaugeValueFn>(__GetGaugeValueFromEQ)(kGaugeMemorize, nullptr, &smooth, nullptr);
	s_sideEffectValue[1] = reinterpret_cast<GaugeValueFn>(__GetGaugeValueFromEQ)(kGaugeScribe, nullptr, &smooth, nullptr);
}

using CustomDrawFn = void (*)(DrawContext&, CXWnd*, uint8_t, const CXRect&);

using VTableFn = void* const* (*)();

struct CustomDraw
{
	const char*  name;
	VTableFn     vtable;
	size_t       slot;
	CustomDrawFn draw;
};

template <typename T>
void* const* VTableOf(const T& pointer)
{
	const auto* wnd = pointer.get();
	return wnd ? *reinterpret_cast<void* const* const*>(wnd) : nullptr;
}

const CustomDraw kCustomDraws[] = {
	{ "CBuffWindow::PostDraw",     [] { return VTableOf(pBuffWnd); },                                          0x28, nullptr },
	{ "CCastSpellWnd::PostDraw",   [] { return VTableOf(pCastSpellWnd); },                                     0x28, nullptr },
	{ "CContainerWnd::PostDraw",   [] { return reinterpret_cast<void* const*>(CContainerWnd__vftable); },      0x28, nullptr },
	{ "CPlayerWnd::Draw",          [] { return VTableOf(pPlayerWnd); },                                        0x20, DrawPlayerIndicators },
	{ "CTargetWnd::Draw",          [] { return VTableOf(pTargetWnd); },                                        0x20, DrawTargetIndicators },
	{ "CCompassWnd::PostDraw",     [] { return VTableOf(pCompassWnd); },                                       0x28, DrawCompassMarkers },
	{ "CExtendedTargetWnd::Draw",  [] { return VTableOf(pExtendedTargetWnd); },                                0x20, DrawExtendedTargetHighlight },
};

constexpr size_t kDrawSlots[] = { 0x18, 0x20, 0x28, 0x48 };

void* const* BaseVTable(Widget widget)
{
	if (widget == Widget::Screen)
		return reinterpret_cast<void* const*>(CSidlScreenWnd__vftable);
	if (widget == Widget::Button)
		return reinterpret_cast<void* const*>(CButtonWnd__vftable);
	return nullptr;
}

const CustomDraw* FindCustomDraw(const void* function)
{
	for (const CustomDraw& custom : kCustomDraws)
		if (void* const* vtable = custom.vtable(); vtable && vtable[custom.slot / 8] == function)
			return &custom;
	return nullptr;
}

bool InEqImage(const void* address)
{
	static uintptr_t size = 0;
	if (!size)
	{
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(EQGameBaseAddress);
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(EQGameBaseAddress + dos->e_lfanew);
		size = nt->OptionalHeader.SizeOfImage;
	}
	const uintptr_t at = reinterpret_cast<uintptr_t>(address);
	return at >= EQGameBaseAddress && at < EQGameBaseAddress + size;
}

const char* UnhandledDraw(const CXWnd* wnd, Widget widget)
{
	void* const* base = BaseVTable(widget);
	if (!base)
		return nullptr;
	void* const* vtable = *reinterpret_cast<void* const* const*>(wnd);
	if (!InEqImage(vtable))
		return nullptr;
	static char reason[96];
	for (const size_t slot : kDrawSlots)
	{
		if (vtable[slot / 8] == base[slot / 8] || FindCustomDraw(vtable[slot / 8]))
			continue;
		std::snprintf(reason, sizeof(reason), "%s slot 0x%zx @ %llx", wnd->GetWndClassName(), slot,
			static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vtable[slot / 8]) - EQGameBaseAddress + EQGamePreferredAddress));
		return reason;
	}
	return nullptr;
}

void RunCustomDraws(DrawContext& ctx, CXWnd* wnd, Widget widget, uint8_t a, const CXRect& rect, bool post)
{
	void* const* base = BaseVTable(widget);
	if (!base)
		return;
	void* const* vtable = *reinterpret_cast<void* const* const*>(wnd);
	if (!InEqImage(vtable))
		return;
	for (const size_t slot : kDrawSlots)
		if ((slot == 0x28) == post && vtable[slot / 8] != base[slot / 8])
			if (const CustomDraw* custom = FindCustomDraw(vtable[slot / 8]); custom && custom->draw)
			{
				ctx.dynamic = true;
				custom->draw(ctx, wnd, a, rect);
			}
}

const char* FirstUncovered(const CXWnd* wnd)
{
	if (!wnd->IsVisible())
		return nullptr;
	const Widget widget = WidgetOf(wnd);
	if (widget == Widget::None)
		return UITypeToString(TypeOf(wnd));
	if (widget == Widget::List && static_cast<const CListWnd*>(wnd)->bOwnerDraw)
		return "Listbox (owner drawn)";
	if (const char* reason = UnhandledDraw(wnd, widget))
		return reason;
	if (!wnd->Minimized && widget != Widget::HotButton)
		for (const CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
			if (const char* uncovered = FirstUncovered(child))
				return uncovered;
	return nullptr;
}

bool HasOpenDropdown(CXWnd* wnd)
{
	for (CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
	{
		if (!child->IsVisible())
			continue;
		if (WidgetOf(child) == Widget::Combo)
			if (const CListWnd* list = static_cast<CComboWnd*>(child)->pListWnd; list && list->IsVisible())
				return true;
		if (HasOpenDropdown(child))
			return true;
	}
	return false;
}

void DrawWindowTree(DrawContext& ctx, CXWnd* wnd, uint8_t alpha)
{
	if (!wnd->IsVisible())
		return;
	if (ctx.popups && !wnd->bClipToParent && wnd->GetParentWindow())
	{
		auto& popups = *ctx.popups;
		if (std::none_of(popups.begin(), popups.end(), [wnd](const auto& p) { return p.first == wnd; }))
			popups.emplace_back(wnd, alpha);
		return;
	}
	const CXRect clip = wnd->GetScreenClipRect();
	if (wnd->bFullyScreenClipped)
		return;

	uint8_t a = alpha;
	if (perf::Get().followEqWindow)
	{
		if (wnd->WindowStyle & CWS_USEMYALPHA)
			a = wnd->GetAlpha();
		if (wnd->Fades)
			a = static_cast<uint8_t>(wnd->FadeAlpha * a / 255);
	}

	const CXRect rect = wnd->GetScreenRect();
	ctx.dl->PushClipRect(ctx.map.Min(clip), ctx.map.Max(clip), true);
	++ctx.controls;

	if (ctx.hostsOnly)
	{
		if (WidgetOf(wnd) == Widget::Screen && !wnd->GetParentWindow() && (wnd->WindowStyle & CWS_TITLE))
		{
			const CXRect client = wnd->GetClientRect();
			if (client.top > rect.top)
				DrawTitleButtons(ctx, wnd, a, CXRect(rect.left, rect.top, rect.right, client.top));
		}
		if (wnd->WindowStyle & CWS_VSCROLL)
			DrawScrollbar(ctx, wnd, a, rect, true);
		if (wnd->WindowStyle & CWS_HSCROLL)
			DrawScrollbar(ctx, wnd, a, rect, false);
		if (!wnd->Minimized && WidgetOf(wnd) != Widget::HotButton)
			for (CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
				DrawWindowTree(ctx, child, a);
		ctx.dl->PopClipRect();
		return;
	}

	switch (WidgetOf(wnd))
	{
	case Widget::Screen:
		DrawScreen(ctx, wnd, a, rect);
		DrawStaticPieces(ctx, wnd, a);
		RunCustomDraws(ctx, wnd, Widget::Screen, a, rect, false);
		break;
	case Widget::Button:
		DrawButton(ctx, static_cast<CButtonWnd*>(wnd), a, rect);
		RunCustomDraws(ctx, wnd, Widget::Button, a, rect, false);
		break;
	case Widget::Map:
		ctx.dynamic = true;
		if (wnd->BGType == 2 && !(wnd->WindowStyle & CWS_TRANSPARENT))
			ctx.dl->AddRectFilled(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(FromARGB(wnd->BGColor), a));
		DrawMap(ctx, wnd, a);
		break;
	case Widget::SpellGem:
		ctx.dynamic = true;
		DrawSpellGem(ctx, static_cast<CSpellGemWnd*>(wnd), a, rect);
		break;
	case Widget::Gauge:
		ctx.dynamic = true;
		DrawGauge(ctx, static_cast<CGaugeWnd*>(wnd), a);
		break;
	case Widget::Label:
		DrawLabel(ctx, static_cast<CLabel*>(wnd), a, rect);
		break;
	case Widget::List:
		if (!wnd->bClipToParent)
		{
			const Palette& p = Colors();
			if (!(wnd->WindowStyle & CWS_TRANSPARENT) && !DrawTemplateBackground(ctx, wnd, a, rect))
				ctx.dl->AddRectFilled(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(Tinted(p.panel, wnd), a), p.rounding);
			if (wnd->WindowStyle & CWS_BORDER)
				ctx.dl->AddRect(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(Tinted(p.panelBorder, wnd), a), p.rounding);
		}
		DrawList(ctx, static_cast<CListWnd*>(wnd), a);
		break;
	case Widget::Combo:
		DrawCombo(ctx, static_cast<CComboWnd*>(wnd), a, rect);
		break;
	case Widget::Edit:
		ctx.dynamic = true;
		DrawEdit(ctx, static_cast<CEditWnd*>(wnd), a, rect);
		break;
	case Widget::InvSlot:
		ctx.dynamic = true;
		DrawInvSlot(ctx, static_cast<CInvSlotWnd*>(wnd), a, rect);
		break;
	case Widget::Slider:
		DrawSlider(ctx, static_cast<CSliderWnd*>(wnd), a);
		break;
	case Widget::Tabs:
		DrawTabs(ctx, static_cast<CTabWnd*>(wnd), a);
		break;
	case Widget::Stml:
		DrawStml(ctx, static_cast<CStmlWnd*>(wnd), a);
		break;
	case Widget::HotButton:
		ctx.dynamic = true;
		DrawHotButton(ctx, static_cast<CHotButton*>(wnd), a, rect);
		break;
	default:
		if (wnd->BGType == 2 && !(wnd->WindowStyle & CWS_TRANSPARENT))
			ctx.dl->AddRectFilled(ctx.map.Min(rect), ctx.map.Max(rect), WithAlpha(FromARGB(wnd->BGColor), a));
		break;
	}

	if (wnd->WindowStyle & CWS_VSCROLL)
		DrawScrollbar(ctx, wnd, a, rect, true);
	if (wnd->WindowStyle & CWS_HSCROLL)
		DrawScrollbar(ctx, wnd, a, rect, false);

	if (ctx.outlines)
		Outline(ctx, rect);

	if (!wnd->Minimized && WidgetOf(wnd) != Widget::HotButton)
		for (CXWnd* child = wnd->GetFirstChildWnd(); child; child = child->GetNextSiblingWnd())
			DrawWindowTree(ctx, child, a);

	if (const Widget widget = WidgetOf(wnd); widget == Widget::Screen || widget == Widget::Button)
		RunCustomDraws(ctx, wnd, widget, a, rect, true);

	ctx.dl->PopClipRect();
}

} // namespace eqgfx::ui
