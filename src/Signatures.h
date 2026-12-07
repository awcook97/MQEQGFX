#pragma once

#include "PatternScan.h"

#include <cstdint>

namespace eqgfx::sig {

using eqgfx::scan::SigList;

inline constexpr SigList CEverQuest__StartCasting {
	"48 8B C4 48 89 58 08 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 B0 48 81 EC 50 01 00 00 0F 29 70 B8 0F 29 78 A8",
	"48 8B C4 48 89 48 08 55 53 56 57 41 54 41" };
inline constexpr SigList PlayerZoneClient__IWasHit {
	"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 50 "
	"4D 8B F1 4D 8B F8 48 8B FA 48 8B F1 40 32 ED 48 8B 91 ?? ?? 00 00 45 33 E4 48 85 D2 75 05 41 8B DC EB 1B",
	"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 60 0F 29 74 24 50" };
inline constexpr const char* CRenderStateCache__FlushToDevice =
	"40 53 55 56 57 41 56 48 83 EC 30 FF 81 CC 33 00 00 33 ED 48 8B 05";
inline constexpr const char* CRenderStateCache__SetStreamSource =
	"48 89 5C 24 08 44 8B 5C 24 28 44 8B D2 49 8D 5A 6E 48 03 DB";
inline constexpr const char* CRenderStateCache__SetTexture =
	"8B C2 4C 39 84 C1 E0 07 00 00 74 26 4C 89 84 C1 E0 07 00 00";
inline constexpr const char* CRenderStateCache__SetFVF =
	"39 11 74 24 33 C0 89 11 FF 81 D8 33 00 00 48 89 81 A0 10 00 00";
inline constexpr const char* CRenderStateCache__SetIndices =
	"48 39 51 10 74 14 FF 81 D8 33 00 00 33 C0 C6 81 AC 32 00 00 01";
inline constexpr SigList CFontManager__GetFont {
	"48 63 81 B0 00 00 00 4C 8B D9 0F B6 49 7C 4C 8B C8 49 D3 F9",
	"4C 63 89 B0 00 00 00 4C 8B D9 8B 49 7C" };
inline constexpr const char* CRender__EQG_CreateVertexBuffer =
	"40 53 55 56 57 41 56 48 83 EC 60 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 58 48 8B 89 08 0F 00 00";
inline constexpr const char* CRender__EQG_ReleaseVertexBuffer =
	"48 89 5C 24 08 57 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4";
inline constexpr SigList CTextObjectBase__PrepareVB {
	"48 89 5C 24 20 57 48 83 EC 40 80 79 40 00 48 8B D9 75 0B 48 83 79 38 00",
	"40 53 57 48 83 EC 58 80 79 40 00 48 8D 79 38" };
inline constexpr const char* CTextObjectBase__Render =
	"40 57 48 83 EC 30 48 8B 41 08 48 8B F9 48 85 C0 74 7E 83 78 08 00";
inline constexpr SigList CStringSpriteText__BuildGlyphs {
	"40 55 56 41 56 48 83 EC 40 48 8B EA 48 8B F1 8B 51 10 48 8B 0D ?? ?? ?? ??",
	"40 55 41 56 41 57 48 83 EC 50 4C 8B F2 48 8B E9 8B 51 10" };
inline constexpr SigList CTextObject__BuildGlyphs {
	"41 54 41 55 48 83 EC 68 4C 8B E2 4C 8B E9",
	"40 55 41 56 41 57 48 83 EC 50 4C 8B F2 48 8B E9 8B 51 10 48 8B 0D ?? ?? ?? ??" };
inline constexpr const char* CCachedFont__DrawPageRun =
	"48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 40 48 8B D9 49 63 F0 48 8B 0D ?? ?? ?? ??";
inline constexpr SigList CActor__Update {
	"4C 8B DC 53 48 81 EC 90 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 70 80 B9 F0 01 00 00 00",
	"40 57 48 81 EC 80 00 00 00 80 B9 F0 01 00 00 00" };
inline constexpr SigList CParticleSystem__ProcessFrame {
	"48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D 68 A1 48 81 EC 00 01 00 00",
	"48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D 68 A1" };
inline constexpr const char* CParticlePoint__GetAlpha =
	"48 8B C1 48 8B 49 50 48 85 C9 74 0A 48 8B 01 48 FF A0 58 01 00 00 48 8B 48 58 48 85 C9 74 0A 48";
inline constexpr SigList CParticlePoint__GetParticleScaleFactor {
	"48 83 EC 28 48 8B 49 60 48 85 C9 74 17 48 8B 01 FF 50 28 48 8B C8 48 8B 10 48 83 C4 28 48 FF A2 38 04 00 00",
	"48 83 EC 28 48 8B 49 60 48 85 C9 74 1A 48 8B 01" };
inline constexpr SigList CParticleSystem__DrawGate {
	"48 8B 55 F8 39 8A 14 01 00 00 0F 85 ?? ?? ?? ?? F3 44 0F 10 35",
	"48 8B 45 E0 39 88 14 01 00 00 0F 85 ?? ?? ?? ?? F3 0F 10 35" };
inline constexpr SigList C2DPrimitiveManager__InsertDeferredText {
	"4C 8B D2 4C 8B C9 48 85 D2 0F 84 ?? ?? ?? ?? 48 83 7A 68 00 74 50 4C 8D 42 58",
	"4C 8B D2 4C 8B C9 48 85 D2 0F 84 ?? ?? ?? ?? 48 83 7A 68 00" };
inline constexpr SigList C2DPrimitiveManager__Instance {
	"40 53 48 83 EC 30 8B 0D ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 BA ?? ?? ?? ?? "
	"48 8B 0C C8 8B 04 0A 39 05 ?? ?? ?? ?? 7F ?? 48 8D 05",
	"40 53 48 83 EC 30 8B 0D ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 BA" };

struct RipRef { uint32_t insn, disp, len; };

inline constexpr RipRef pinstCFontManager    { 0x12, 3, 7 };
inline constexpr RipRef pinstCFontManagerAlt { 0x13, 3, 7 };
inline constexpr RipRef pinstCRender         { 0x1B, 3, 7 };
inline constexpr RipRef __DebugLineBuffer    { 0x29, 3, 7 };

inline constexpr SigList MapViewMap__PreCalcRenderValues {
	"40 53 48 83 EC 70 F3 0F 10 1D ?? ?? ?? ?? 33 C0 F3 0F 10 25 ?? ?? ?? ?? 48 8B D9 0F 29 74 24 60 "
	"F3 0F 10 B1 ?? 02 00 00",
	"40 53 48 83 EC 70 48 8B 01 48 8B D9" };
inline constexpr SigList pinstCurrentMapLine {
	"33 D2 48 89 15 ?? ?? ?? ?? 48 89 15 ?? ?? ?? ?? 44 8B EA",
	"33 F6 48 89 35 ?? ?? ?? ?? 48 89 35 ?? ?? ?? ?? 44 8B E6" };
inline constexpr RipRef pinstCurrentMapLineRef { 2, 3, 7 };
inline constexpr SigList pinstMapPanning {
	"80 3D ?? ?? ?? ?? 01 F3 44 0F 11 05",
	"80 3D ?? ?? ?? ?? 00 F3 44 0F 11 05" };
inline constexpr RipRef pinstMapPanningRef { 0, 2, 7 };

inline constexpr SigList CharacterZoneClient__CastSpell {
	"48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 F8 FE FF FF 48 81 EC C8 01 00 00 "
	"0F 29 70 A8 0F 29 78 98 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 90 00 00 00",
	"48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 A8" };

} // namespace eqgfx::sig
