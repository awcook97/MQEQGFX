#pragma once

#include "Widgets.h"

#include <string>
#include <utility>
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
	std::vector<std::pair<eqlib::CXWnd*, uint8_t>>* popups = nullptr;
	bool                dynamic = false;
	bool                hostsOnly = false;
};

void DrawWindowTree(DrawContext& ctx, eqlib::CXWnd* wnd, uint8_t alpha = 255);

const char* FirstUncovered(const eqlib::CXWnd* wnd);

bool HasOpenDropdown(eqlib::CXWnd* wnd);

std::string LabelText(int eqType);

void ForgetControlCache();

void ForgetUiDrawCache();

void InitControls();

void ShutdownControls();

std::string MapStatus();

bool MapDebug();
void SetMapDebug(bool on);

void PulseSideEffectGauges();

} // namespace eqgfx::ui
