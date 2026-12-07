# Building and layout

## Building

MQEQGFX builds as part of a MacroQuest tree: put the repository in the tree's `plugins/` folder and build it with the rest (CMake picks up `CMakeLists.txt`; Visual Studio uses `MQEQGFX.vcxproj`). Its vcpkg dependencies are in `vcpkg_mq.txt`.

Don't build it on its own. It has to be compiled with the same settings as eqlib and MQ2Main, or the game structures won't line up and it will crash in game.

To update without restarting the game: `/plugin MQEQGFX unload`, replace the DLL, `/plugin MQEQGFX`. Lua scripts using the module stop on unload.

## Source layout

| Path | Contents |
|------|----------|
| `src/MQEQGFX.cpp` | Plugin entry, `/eqgfx`, the Lua module |
| `src/unitframes/`, `src/Units.cpp` | Unit frame windows; `/attarget` and focus are in `Units.cpp` |
| `src/ui/` | Stock window replacements and Mirror UI |
| `src/gpu/` | Effect renderer and spell animations (`gpu/effects/SpellFx*.cpp`, one file per class) |
| `src/fixes/` | Performance options: nametag batching, animation LOD, GPU particles |
| `src/CombatNumbers.cpp`, `src/Spells.cpp` | Damage and cast event feeds |
| `src/Highlight.cpp`, `src/TargetRing.cpp` | Model highlighting, target ring |
| `src/Models.cpp`, `src/model/` | Model viewer and portraits (experimental) |
| `lua/eqgfx/` | The Lua package: `init.lua`, the bundled scripts, `casts/`, `lib/` |

## C++ conventions

- Everything except the `PLUGIN_API` exports, `PreSetup` and `PLUGIN_VERSION` lives in `namespace eqgfx` (renderer code in `eqgfx::gpu`). File-local functions and variables are `static`, as in MacroQuest.
- Use glm (`glm::vec3`, `glm::mat3`) for vectors and matrices; don't declare new vector or matrix types.
- Reuse the shared helpers instead of copying them into a file:
  - `src/gpu/FxMath.h`: clamping, smoothstep, lerp, `Normalize` with fallback, hashing, `SeededRandom`, `XorShiftRng`, `TakeWholeTicks`
  - `src/gpu/TexGen.h`: RGBA image creation, `PutPixel`, tiling value and fractal noise
  - `src/gpu/StateGuard.h`: `SafeRelease` for COM objects
  - `src/gpu/MeshFX.h`, `src/gpu/FxCamera.h`, `src/gpu/Bones.h`: mesh vertex writes, camera position, spawn and body height
- Give every function a Doxygen comment (`@brief`, `@param`, `@return`) and use descriptive names.

## Lua conventions

- Each script keeps its types in a `_types.lua` with LuaLS annotations; keep `lua-language-server --check .` clean.
- Wrap TLO reads that can fail in `pcall`; members differ between MacroQuest builds.
- Don't scan windows through the Window TLO in a script loop: it is slow enough to delay events by seconds. Use `get_ui_rects()` / `eqgfx.lib.uirects`.
- To add a setting to a bundled script: add the default in `<script>/settings.lua` and a control in `<script>/menu.lua`.
