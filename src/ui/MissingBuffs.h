#pragma once

#include <string>
#include <utility>
#include <vector>

namespace eqgfx::ui {

void DrawMissingBuffsOptions();
bool MissingBuffsCommand(const char* szLine);
std::vector<std::pair<std::string, int>> MissingCustomLines();

} // namespace eqgfx::ui
