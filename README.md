# MQEQGFX

A MacroQuest plugin that draws in the EverQuest 3D world. It adds:

- Unit frames (player, target, focus, group, raid, pet, extended targets) with click and hover casting.
- `/attarget`, to cast at another unit without changing your target.
- Spell animations, a target ring and auto attack indicators.
- Optional replacements for stock windows (spell gems, hot bars, spell book, inventory, chat and more).
- A Lua module for drawing in the world, projecting positions to the screen, recoloring models and reading cast and damage events.
- A way to grab Hit & Heal values from the game and use them however you would like (parsing, hit detection, etc.)

![Group and extended target frames with a player tooltip, and stock windows replaced](assets/unit_frames.png)

| | |
| --- | --- |
| ![Stock Mirror UI with nothing targeted](assets/stock_ui.png) | ![Target frame, extended target and target ring](assets/target_frame.png) |
| ![Rune circle target ring](assets/target_ring.png) | ![Target ring settings beside the paladin animation previews](assets/target_ring_options.png) |
| ![Rings around the caster during a cast](assets/cast_rings.png) | ![A pet summoned in a column of lightning](assets/pet_summon.png) |
| ![A fire spell landing on the caster](assets/fire_spell.png) | ![Shadow knight lifetap arcing to the target](assets/preview_shadow_knight.png) |
| ![Previewing bard animations](assets/preview_bard.png) | ![Previewing druid animations](assets/preview_druid.png) |

## Install

```txt
/plugin MQEQGFX
```

For the bundled Lua scripts, copy `lua/eqgfx` to `<MQ>/lua/eqgfx/`:

```txt
/lua run eqgfx/nameplates
/lua run eqgfx/indicators
/lua run eqgfx/dmgnums
/lua run eqgfx/highlight
```

`/eqgfx help` lists the plugin commands; `/eqgfx options` opens the settings window.

## Documentation

- [Overview and settings](docs/index.md)
- [/eqgfx](docs/cmd-eqgfx.md) and [/attarget](docs/cmd-attarget.md)
- [Unit frames](docs/unit-frames.md)
- [Stock windows](docs/native-ui.md)
- [Lua API](docs/lua-eqgfx.md)
- [Lua scripts](docs/lua-scripts.md)
- [Building](docs/DEVELOPING.md)

Requires the 64-bit DirectX 11 client.
