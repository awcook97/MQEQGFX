#pragma once

#include "Widgets.h"

#include <string>
#include <vector>

namespace eqgfx::ui {

struct DrawContext
{
	ImDrawList*         dl = nullptr;
	ImDrawListSplitter* layers = nullptr;
	Mapping             map;
	bool                outlines = false;
	const std::vector<eqlib::CXRect>* above = nullptr;
	bool                hosts = true;
	int                 controls = 0;
};

void DrawWindowTree(DrawContext& ctx, eqlib::CXWnd* wnd, uint8_t alpha = 255);

const char* FirstUncovered(const eqlib::CXWnd* wnd);

std::string LabelText(int eqType);

void ForgetControlCache();

void InitControls();

void ShutdownControls();

std::string MapStatus();

bool MapDebug();
void SetMapDebug(bool on);

void PulseSideEffectGauges();

} // namespace eqgfx::ui
