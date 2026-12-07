# Stock windows

MQEQGFX can draw selected EverQuest windows with its own versions. A replaced window is hidden and passes clicks through, but stays open and keeps working as the game's own, so keybinds, page keys and anything that reads it continue to work. No window is replaced until you turn it on.

## Replacing a window

```eqcommand
/eqgfx ui                     list the windows and which are replaced
/eqgfx ui CastSpellWnd on     replace the spell gem bar
/eqgfx ui CastSpellWnd off    restore the stock window
/eqgfx ui all on              replace every listed window
/eqgfx ui all off             restore every stock window
/eqgfx ui mirror on           redraw every other window, see Mirror UI
/eqgfx ui mirror off          turn Mirror UI off
/eqgfx ui mirror list         which windows are mirrored, and why the others are not
```

The same list is in the plugin options window (`/eqgfx options`, **Native UI**).

| Window | Replacement |
|--------|-------------|
| `PlayerWindow`, `TargetWindow`, `TargetOfTargetWindow`, `GroupWindow`, `PetInfoWindow`, `ExtendedTargetWnd`, `RaidWindow`, `CastingWindow`, `BuffWindow`, `ShortDurationBuffWindow` | Hidden; the [unit frames](unit-frames.md) show the same information. Additions other plugins make to these windows, such as MQ2TargetInfo and MQ2XTarInfo, stay on the hidden window. |
| `CastSpellWnd` | Spell gem bar. |
| `HotButtonWnd`, `HotButtonWnd2` ... | Hot bars with the plugin's own hot buttons. |
| `SpellBookWnd` | Spell book. |
| `ActionsWindow` | Actions window. |
| `CombatAbilityWnd` | Combat abilities. |
| `AAWindow` | Alternate abilities. |
| `InventoryWindow` | Inventory, with attributes and stats, alternate currency, alternate personas, and automatic saving and loading of equipment sets. |
| `Bags` | Open bags. |
| `ChatWindows` | Chat, with its own tabs. |
| `BandolierWnd` | Bandolier. |
| `KeyRingWnd` | Key rings. |
| `MMGW_ManageWnd` | Mercenary management. |
| `CompassWindow`, `SelectorWnd` | Redrawn in place; clicks still go to the stock window. |

Other window names can be given to `/eqgfx ui <name> on`; they are redrawn in place from their own controls. Use MacroQuest's `/windows` command to find names.

`/eqgfx ui native on` keeps EverQuest drawing the stock windows underneath the replacements, to check that they line up.

## Mirror UI

With **Mirror UI** on, every other open window is redrawn in place by the plugin. The stock window stays open underneath, hidden, so clicks, typing, dragging and keybinds still go to the game.

* Most controls are supported: labels, buttons, gauges, lists, drop-downs, edit boxes, item slots, sliders, tabs and text boxes (with the game's colors, pictures and links).
* Extra drawing some windows do is included: the map, the player window's combat border, compass markers and the extended target highlight.
* A window with a control or extra drawing the plugin can't handle is left to the game. `/eqgfx ui mirror list` shows which windows are mirrored and, for the rest, what stopped them.
* Scroll bars and the title bar's close and minimize buttons are ImGui's own, and act on the stock window.
* Where a mirrored window sits under one the game still draws itself (the map, for example), it is left to the game while they overlap, so stacking and clicks stay the same.

The setting is in the plugin options window under **Native UI**. It is saved with the plugin settings, not in layouts.

## Colours and scale

**Colours** in the plugin options window sets the look of the plugin's windows: a colour theme, corner rounding, text size, button size, and separate scales for hot bars, spell gems, chat, panels and unit frames. Changes can apply to every window the plugin draws or to the mirrored windows only.

## Button bars

The gem bar and hot bars share one layout: the stock window's arrangement or a grid, with button size, spacing, columns, background opacity, labels, key labels and a lock. Right-click a bar's background for these options. In grid mode the bar resizes freely and the number of columns follows its width.

Hot buttons are the plugin's own: each has a label, an icon and a list of commands. There are as many bars, pages and slots as EverQuest has, the page shown is EverQuest's current page, and EverQuest's hot bar keys run the plugin's buttons. The first time a class has no hot buttons, EverQuest's current bars are imported. Buttons can be made by dragging from the cursor, a spell gem or the spell book, and edited from the button's context menu.

## Per-class profiles

Window positions, bar layouts, hot buttons, button sets and chat tabs are kept per class in `MQEQGFX/classes/<class>.json` (for example `classes/shm.json`) in the MacroQuest `config` folder. Every character of that class shares it, and the profile switches when you log in a character of another class.

## Themes

A theme arranges every window and hot bar for your screen size in one command:

```eqcommand
/eqgfx ui theme <big|small|optimal> [left|right|bottom|top|surround] [size=small|medium|large]
                [scale=1.0] [bars=1.0] [gems=1.0] [chat=1.0] [panels=1.0] [units=1.0] [nobuttons]
```

| Option | Description |
|--------|-------------|
| `big`, `small`, `optimal` | The theme. Required. |
| `left`, `right`, `bottom`, `top`, `surround` | Where the hot bars go (`bottom` by default). |
| `size=` | Overall element size (`medium` by default). |
| `scale=` | Scale of everything; `bars=`, `gems=`, `chat=`, `panels=` and `units=` scale one part. Each is 0.25 to 4. |
| `nobuttons` | Don't fill empty hot bar slots. By default the theme adds buttons for your activated AAs and disciplines. |

Themes apply in game only. Before applying one, the current layout is saved as `before theme <date> <time>`, so `/eqgfx ui layout load` can undo it. `/eqgfx ui layout deletebackups` removes those backups. If the screen runs out of room, the windows that did not fit are listed.

## Layouts

A layout is a snapshot of the class profile, the unit frame settings and the list of replaced windows, saved to `MQEQGFX/layouts/<name>.json`:

```eqcommand
/eqgfx ui layout list
/eqgfx ui layout save raid
/eqgfx ui layout savebuttons raid-full
/eqgfx ui layout load raid
/eqgfx ui layout delete raid
/eqgfx ui layout deletebackups
```

`save` leaves hot buttons and button sets out; `savebuttons` includes them. Loading a layout replaces the matching parts of the current class profile. Layouts can also be managed from the plugin options window under **UI layouts**.
