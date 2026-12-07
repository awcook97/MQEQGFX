# Changelog

### Added

- **Unit frames**: player, target, focus, group, raid, pet and extended target windows with click and hover casting, gem rotations, buffs (click to remove, right-click to inspect), role menus and per-window options. See `/eqgfx uf`.
- **`/attarget`**: run any target-based command at another unit without changing your target.
- **Stock window replacements** (`/eqgfx ui`): spell gems, hot bars with the plugin's own buttons, spell book, chat, actions, combat abilities, inventory, bags, alternate abilities, bandolier, key rings and mercenaries. Layouts and hot buttons are saved per class.
- **Mirror UI** (`/eqgfx ui mirror on`): redraws every other open window in place, with the stock window kept underneath for input.
- **UI layouts** (`/eqgfx ui layout`): save and load window positions, bars, unit frames and replaced windows.
- **Spell animations** (`/eqgfx spells`): a look for every class's spell lines and activated AAs, chosen from what the spell does. Animations scale with spell level; buffs can keep a persistent aura.
- **Target ring** and **auto attack indicators**, configurable in the options window.
- **Health bar attack animation**: the player health bar flashes or gets a chasing border while you auto attack.
- **Performance options**: nametag batching (`/eqgfx nametags`), UI text batching (`/eqgfx uitext`), animation LOD for distant actors (`/eqgfx animlod`) and GPU particles (`/eqgfx particles`).
- **Lua**: animated effects (`fx_add` and the `FX_*` forms, glyphs), spell animation control (`spellfx_*`), unit frame functions (`focus`, `hover`, `cast_at`, ...), `poll_interrupts()`, `interrupt_serial()`, named hit and heal flags (`eqgfx.hit_flags`, `eqgfx.heal_flags`), and DoT ticks in `poll_damage()` with the correct target.
- **Model highlighting** (`eqgfx.highlight`, `/eqgfx highlight`): recolor a spawn's 3D model.
- **`highlight` script**: target tinting, main tank and main assist markers, per-class ambient animations and cast animations, all in `/hlmenu`.
- **Nameplates**: line-of-sight filter, distance scaling, click to target, and overlap handling.
- **Damage numbers**: tags for every hit and heal flag, larger crits, DoT ticks from the plugin.
- All bundled scripts can pause while the game isn't rendering or isn't in the foreground.

### Changed

- Settings are JSON in `config/MQEQGFX/` (`MQEQGFX.json`, `classes/<class>.json`). Old ini files are converted on first load.
- Chat tabs use EverQuest's own chat filters; the chat window only sends slash commands.
- Persistent buff auras and class animations have separate opacity, motion and fade settings.
- Cooldown sweeps on gems and hot buttons are read straight from the game and run smoothly.
- Reloading the plugin no longer freezes the game: shaders compile in the background and are cached.
- The primitive scene is double buffered, so animated drawings no longer flicker. `present()` and `blank()` were added.
- World lines passing behind the camera are clipped instead of dropped.

### Fixed

- Chat wraps long lines containing links correctly.
- The Alternate Abilities window lists every ability your class has.
- `fx_add` effects no longer disappear after one frame.

## [0.3.0] - 2026-07-07

- Damage numbers script (`/lua run eqgfx/dmgnums`).
- `eqgfx.poll_damage()` combat event feed.
- `${Spawn[...].CastTimeLeft}` for any spawn.
- 3D portraits (experimental).

## [0.2.0] - 2026-07-02

- The native side is now a MacroQuest plugin (`MQEQGFX.dll`) instead of a standalone DLL loaded through FFI. `require('eqgfx')` returns the same API.
- Added `eqgfx.poll_casts()` and the `/eqgfx` status command.
- Removed the FFI interface and the hot-copy loader.

## [0.1.0] - 2026-06-11

- Nameplates with cast bars, buffs and AE cast highlighting (`/npmenu`).
- Plates pass under open EverQuest windows (`/npui`).
- Spell area indicators (`/lua run eqgfx/indicators`, `/aemenu`).
