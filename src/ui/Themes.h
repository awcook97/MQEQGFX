#pragma once

namespace eqgfx::ui {

enum class Theme { Big, Small, Optimal, Count };
enum class ThemeSize { Small, Medium, Large, Count };
enum class BarSide { Left, Right, Bottom, Top, Surround, Count };

struct ThemeScale
{
	float master = 1.0f;
	float bars   = 1.0f;
	float gems   = 1.0f;
	float chat   = 1.0f;
	float panels = 1.0f;
	float units  = 1.0f;
};

const char* ThemeName(Theme theme);
const char* ThemeSizeName(ThemeSize size);
const char* BarSideName(BarSide side);
bool ParseTheme(const char* text, Theme& out);
bool ParseThemeSize(const char* text, ThemeSize& out);
bool ParseBarSide(const char* text, BarSide& out);

bool ApplyTheme(Theme theme, BarSide side, bool addButtons, ThemeSize size = ThemeSize::Medium,
	const ThemeScale& scale = ThemeScale{});
bool ThemeCommand(const char* szLine);

} // namespace eqgfx::ui
