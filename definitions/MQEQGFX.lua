---@meta plugin.MQEQGFX

--- MQEQGFX Lua bindings.
---
---     local eqgfx = require('eqgfx')           -- bundled lua/eqgfx package, adds TargetType
---     local eqgfx = require('plugin.MQEQGFX')  -- the plugin table on its own
---
--- Every script gets its own copy of the table. The primitive scene, the effect list and the
--- window-name list are per script; highlights and portraits are released when the script stops.
--- World positions are MacroQuest TLO order: spawn.X(), spawn.Y(), spawn.Z().

---@class EQGfxHitFlags Bits of DamageEvent.flags for hits. Matches eqlib SuccessfulHitFlag_*.
---@field wild_rampage integer # 0x1
---@field rampage integer # 0x2
---@field overtime integer # 0x4 - a DoT tick, reported as source 'message'
---@field double_bow_shot integer # 0x8
---@field force_spell_msg integer # 0x10
---@field flurry integer # 0x20
---@field riposte integer # 0x40
---@field crit integer # 0x80
---@field lucky integer # 0x100
---@field finishing_blow integer # 0x200
---@field crippling_blow integer # 0x400
---@field assassinate integer # 0x800
---@field deadly_strike integer # 0x1000
---@field slay_undead integer # 0x2000
---@field headshot integer # 0x4000
---@field strikethrough integer # 0x8000
---@field lucky_riposte integer # 0x10000
---@field twincast integer # 0x20000
---@field shield_block integer # 0x40000
---@field staff_block integer # 0x80000
---@field locked integer # 0x100000

---@class EQGfxHealFlags Bits of DamageEvent.flags when heal is true. Matches eqlib SuccessfulHealFlag_*.
---@field overtime integer # 0x1
---@field overtime_channel integer # 0x2
---@field crit integer # 0x4
---@field lucky integer # 0x8
---@field twincast integer # 0x10
---@field no_land_message_a integer # 0x20
---@field no_land_message_b integer # 0x40

---@class EQGfxGlyphs Glyph ids for the FX_GLYPH p0 parameter, 0 to 65.
---@field cross integer
---@field ankh integer
---@field heart integer
---@field skull integer
---@field eye integer
---@field star integer
---@field z integer
---@field moon integer
---@field sun integer
---@field hourglass integer
---@field shield integer
---@field lightning integer
---@field note integer
---@field paw integer
---@field snowflake integer
---@field leaf integer
---@field skeleton integer
---@field sword integer
---@field feather integer
---@field link integer
---@field spiral integer
---@field drop integer
---@field arrowup integer
---@field arrowdown integer
---@field flame integer
---@field pentagram integer
---@field rock integer
---@field wave integer
---@field tornado integer
---@field hand integer
---@field hammer integer
---@field scales integer
---@field crown integer
---@field chalice integer
---@field book integer
---@field steed integer
---@field dove integer
---@field anvil integer
---@field banner integer
---@field shackle integer
---@field tower integer
---@field fist integer
---@field lantern integer
---@field helm integer
---@field horn integer
---@field tree integer
---@field fleurdelis integer
---@field cog integer
---@field coin integer
---@field door integer
---@field gem integer
---@field mask integer
---@field fang integer
---@field scythe integer
---@field claw integer
---@field lute integer
---@field drum integer
---@field totem integer
---@field spirit integer
---@field snake integer
---@field insect integer
---@field mouth integer
---@field bat integer
---@field clef integer
---@field wolf integer
---@field doll integer

---@class EQGfxGlyphAnim Animation bits for the FX_GLYPH p3 parameter; add them together.
---@field rise integer # 0x1
---@field bob integer # 0x2
---@field spin integer # 0x4
---@field pop integer # 0x8
---@field wiggle integer # 0x10
---@field ascend integer # 0x20
---@field descend integer # 0x40
---@field roll integer # 0x80

---@class EQGfxTargetType Spell target type values by name, added by require('eqgfx').
---@field AEPC_v1 integer # 2
---@field Group_v1 integer # 3
---@field PBAE integer # 4
---@field Single integer # 5
---@field Self integer # 6
---@field TargetArea integer # 8
---@field TargetAEDrain integer # 20
---@field TargetAEUndead integer # 24
---@field TargetAESummoned integer # 25
---@field CasterAreaPC integer # 36
---@field CasterAreaNPC integer # 37
---@field AEPC_v2 integer # 40
---@field Group_v2 integer # 41
---@field DirectionalCone integer # 42
---@field Beam integer # 44
---@field FreeTarget integer # 45
---@field AreaDetrimental integer # 50

---@class EQGfxFxOptions Options table for eqgfx.fx_add.
---@field radius? number # size of the shape, default 3
---@field height? number # height of the shape, default 4
---@field speed? number # animation speed multiplier, default 1
---@field tilt? number # tilt in radians, default 0
---@field phase? number # animation offset 0 to 1, default 0
---@field width? number # line half-width in world units, default 0.05; pixels with screenwidth
---@field segments? integer # line segments, 1 to 128, default 40; FX_GLYPH defaults to the whole glyph
---@field color? integer # ARGB, default white
---@field color2? integer # ARGB at the far end of the gradient
---@field yaw? number # facing in radians, for directional forms
---@field to? number[] # second point {x, y, z} for FX_SEGMENT, FX_LIGHTNING, FX_BOLT and FX_DRAIN
---@field life? number # play once over this many seconds instead of looping, minimum 0.05
---@field delay? number # with life: seconds before it starts
---@field comet? boolean # a bright head chases around the shape
---@field additive? boolean # additive blending
---@field nodepth? boolean # draw over the world instead of being hidden by it
---@field reverse? boolean # run the animation backwards
---@field screenwidth? boolean # width is in pixels
---@field noenvelope? boolean # skip the fade in and out of a life effect
---@field p0? number # form-specific, see the Forms table in docs/lua-eqgfx.md
---@field p1? number
---@field p2? number
---@field p3? number
---@field p4? number
---@field p5? number

---@class EQGfxHighlightRow
---@field id integer # spawn id
---@field color integer # ARGB
---@field mode integer # HIGHLIGHT_TINT, HIGHLIGHT_AMBIENT or both
---@field applied boolean # false until the highlight has been drawn

---@class EQGfxCastEvent
---@field spellID integer # spell being cast
---@field spawnID integer # caster
---@field castTimeMs integer # base cast time, before the caster's haste and focus
---@field timestamp integer # game time in milliseconds

---@class EQGfxInterruptEvent
---@field spellID integer
---@field spawnID integer # caster found by name, 0 when no spawn matches
---@field spellName string
---@field kind '"interrupt"'|'"fizzle"'
---@field timestamp integer # game time in milliseconds

---@class EQGfxDamageEvent
---@field attackerID integer # healer for a heal, 0 for a DoT on you with no caster named
---@field targetID integer # healed for a heal
---@field damage integer # dealt or healed; 0 or less is a miss, dodge, parry or similar
---@field spellID integer # 0 for melee
---@field spellName string # from the message for source 'message', empty for hits and heals
---@field source '"hit"'|'"message"' # the game's own report, or a damage message read for a DoT tick
---@field skill integer # melee skill for hits, 0 for heals
---@field heal boolean
---@field totalHeal integer # for heals, the amount before the cap: overheal is totalHeal - damage
---@field flags integer # name the bits with eqgfx.hit_flags or eqgfx.heal_flags
---@field timestamp integer # game time in milliseconds

---@class EQGfxUnitCast
---@field spell integer # spell id
---@field start integer # cast start, game time in milliseconds
---@field total integer # cast time in milliseconds

---@class EQGfxUiRect A window rectangle: [1]=x0, [2]=y0, [3]=x1, [4]=y1.
---@field [1] number
---@field [2] number
---@field [3] number
---@field [4] number
---@field idx integer # 1-based position in this script's set_ui_names list
---@field name string # window name

---@class EQGfxPortraitOptions
---@field enabled? boolean # default true
---@field subject? '"self"'|'"target"'|'"none"' # default 'self'
---@field window? string # a window name to follow, such as 'TargetWindow'
---@field x0? integer # pixel rectangle, used when window is not given
---@field y0? integer
---@field x1? integer
---@field y1? integer
---@field color? integer # ARGB, default 0xFFFFFFFF

--- While the plugin's cast feed is live it keeps every spawn's cast state current, which adds
--- this member to the spawn datatype (and so to target). Check eqgfx.cast_feed_live() first.
---@class spawn
---@field public CastTimeLeft MQTimeStamp # Time left on this spawn's cast, 0 when it is not casting

--- What require('eqgfx') returns: the plugin table plus the TargetType map that
--- lua/eqgfx/init.lua adds from eqgfx.core._types.
---@class EQGfx : EQGfxPlugin
---@field TargetType EQGfxTargetType

---@class EQGfxPlugin
---@field hit_flags EQGfxHitFlags
---@field heal_flags EQGfxHealFlags
---@field GLYPH EQGfxGlyphs
---@field GLYPH_ANIM EQGfxGlyphAnim
---@field HIGHLIGHT_TINT integer # 1 - multiply the color into the model
---@field HIGHLIGHT_AMBIENT integer # 2 - add the color as a glow; combine with TINT for both
---@field FX_RING integer # 0 - circle in a tilted, spinning plane
---@field FX_HELIX integer # 1 - strand climbing around a column; p0 turns
---@field FX_ORBIT integer # 2 - short dashes on independent orbits
---@field FX_POLYGON integer # 3 - flat polygon; p0 sides
---@field FX_BLOOM integer # 4 - rings expanding outward and fading
---@field FX_SPIRE integer # 5 - vertical rays fanning from the center
---@field FX_LATTICE integer # 6 - two rings joined by verticals
---@field FX_SEGMENT integer # 7 - line to `to`
---@field FX_FLAME integer # 9 - flames rising; p0 tongues, p1 base spread 0-1, p2 length
---@field FX_VINES integer # 10 - vines spiralling up; p0 vines, p1 turns, p3 1 = curl in from outside
---@field FX_THORNS integer # 11 - spikes along vines; p0 vines, p1 turns, p2 thorns per vine, p3 as vines
---@field FX_GLYPH integer # 12 - line-art symbol; p0 glyph, p1 orientation, p2 copies, p3 anim bits, p4 size
---@field FX_WINGS integer # 13 - flapping wings; p0 feathers, p1 flap rate, p2 span, uses yaw
---@field FX_LIGHTNING integer # 14 - jagged bolt to `to`; p0 strands, p1 jaggedness, p2 re-strike rate
---@field FX_BOLT integer # 15 - projectile to `to`; p0 tail strands, p1 spiral radius, p2 tail length, p3 arc height
---@field FX_RAIN integer # 16 - falling streaks; p0 drops, p1 streak length, p2 slant
---@field FX_SPARKLE integer # 17 - twinkling motes; p0 motes, p1 size, p2 mode (0 rise, 1 fall, 2 gather)
---@field FX_RUNE integer # 18 - magic circle; p0/p1 star points/step, p2 ticks, p3 orientation
---@field FX_VORTEX integer # 19 - funnel of strands; p0 strands, p1 flare, p2 turns, p3 spin rate
---@field FX_DOME integer # 20 - shield bubble; p0 meridians, p1 parallels
---@field FX_CRYSTAL integer # 21 - crystals jutting out; p0 crystals, p1 1 = from the ground, p2 length
---@field FX_DRAIN integer # 22 - motes streaming to `to`; p0 strands, p1 bulge, p2 motes per strand
---@field FX_BUBBLES integer # 23 - rising bubbles; p0 bubbles, p1 size
---@field FX_WIND integer # 24 - streaks flowing past; p0 streaks, p1 length, uses yaw
---@field FX_BURST integer # 25 - expanding rings and rays; p0 rings, p1 rise, p2 rays
---@field FX_CRACKS integer # 26 - fissures over the ground; p0 cracks, p1 jaggedness
local eqgfx = {}

--- Whether the plugin is ready to draw. Returns false and a reason before you are in game.
---@return boolean ok
---@return string|nil err
function eqgfx.init() end

--- Show the scene built since the last clear() and start a new one. Call once per main loop pass.
function eqgfx.clear() end

--- Show the scene built so far without starting a new one, for a scene built once and left up.
function eqgfx.present() end

--- Remove every primitive now, including the scene on screen. Use when pausing or stopping.
function eqgfx.blank() end

--- Identical to blank().
function eqgfx.shutdown() end

--- Build date and time of the loaded plugin.
---@return string
function eqgfx.build() end

--- Rendered frame counter and the primitives drawn in the last frame.
---@return integer frames
---@return integer draws
function eqgfx.stats() end

--- Horizontal circle centered on a world point.
---@param x number
---@param y number
---@param z number
---@param radius number
---@param color integer # ARGB, from eqgfx.argb
---@param segments? integer # default 48, clamped to 3 to 128
function eqgfx.add_circle(x, y, z, radius, color, segments) end

--- Pie slice: an arc from startRad to endRad closed back to the center.
---@param x number
---@param y number
---@param z number
---@param radius number
---@param startRad number # radians
---@param endRad number # radians
---@param color integer # ARGB
---@param segments? integer # default 24, clamped to 1 to 128
function eqgfx.add_arc(x, y, z, radius, startRad, endRad, color, segments) end

--- Line between two world points. Depth tested: terrain and models in front of it hide it.
---@param x1 number
---@param y1 number
---@param z1 number
---@param x2 number
---@param y2 number
---@param z2 number
---@param color integer # ARGB
function eqgfx.add_line(x1, y1, z1, x2, y2, z2, color) end

--- Line in screen pixels.
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param color integer # ARGB
function eqgfx.add_screen_line(x1, y1, x2, y2, color) end

--- Filled rectangle in screen pixels.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param color integer # ARGB
function eqgfx.add_screen_rect(x0, y0, x1, y1, color) end

--- Line width in pixels for world and screen lines. Default 3, negative values clamp to 0.
---@param px integer
function eqgfx.set_thickness(px) end

--- Recolor a spawn's 3D model. Lasts until unhighlight(), the spawn despawns, you zone, the
--- script stops or the plugin unloads. clear() does not remove it. Up to 256 spawns at once.
---@param spawnID integer
---@param color integer # ARGB
---@param mode? integer # HIGHLIGHT_TINT (default), HIGHLIGHT_AMBIENT, or both
function eqgfx.highlight(spawnID, color, mode) end

--- Remove a spawn's highlight, restoring the default look.
---@param spawnID integer
function eqgfx.unhighlight(spawnID) end

--- Remove every highlight.
function eqgfx.clear_highlights() end

--- Every active highlight.
---@return EQGfxHighlightRow[]
function eqgfx.highlights() end

--- Remove every effect added from Lua.
function eqgfx.fx_clear() end

--- Add an animated effect at a world point. It stays until fx_clear(), until its life ends, or
--- until the script stops. Up to 4096 effects.
---@param form integer # an FX_* constant
---@param x number
---@param y number
---@param z number
---@param opts? EQGfxFxOptions
---@return boolean # false when form is invalid or the list is full
function eqgfx.fx_add(form, x, y, z, opts) end

--- Add one of the built-in class animations.
---@param class string # short class name such as 'WIZ', see fx_catalog()
---@param index integer # 0-based
---@param x number
---@param y number
---@param z number
---@param phase? number # default 0
---@param alpha? number # default 1
---@return boolean # false when the class or index is unknown, or the list is full
function eqgfx.fx_preset(class, index, x, y, z, phase, alpha) end

--- The built-in class animations: { WIZ = { 'Arcane', ... }, ... }.
---@return table<string, string[]>
function eqgfx.fx_catalog() end

--- Get or set whether effects are drawn at all (the gpu effects option).
---@param on? boolean
---@return boolean
function eqgfx.fx_enabled(on) end

--- Effects and segments drawn last frame, whether the effect renderer is ready, and its last error.
---@return integer instances
---@return integer segments
---@return boolean ready
---@return string error
function eqgfx.fx_stats() end

--- The clock, in seconds, that the life and delay options are measured against.
---@return number
function eqgfx.fx_now() end

--- Get or set whether the plugin's own spell animations are on (/eqgfx spells).
---@param on? boolean
---@return boolean
function eqgfx.spellfx_enabled(on) end

--- Play a spell's animation. Defaults to you casting at your target, instantly.
---@param spellID integer
---@param casterID? integer # default you
---@param targetID? integer # default your target, or you
---@param castMs? integer # default 0
function eqgfx.spellfx_play(spellID, casterID, targetID, castMs) end

--- The look a spell gets, for example 'fireball + stun'.
---@param spellID integer
---@return string
function eqgfx.spellfx_look(spellID) end

--- Get or set your focus (secondary target). 0 means none.
---@param spawnID? integer
---@return integer
function eqgfx.focus(spawnID) end

--- Get or set the hover unit (the unit under the mouse). 0 means none.
---@param spawnID? integer
---@return integer
function eqgfx.hover(spawnID) end

--- The hover unit, or, with fallback on, your focus, then your target. 0 when there is none.
---@return integer
function eqgfx.cast_unit() end

--- Cast a memorized gem at a spawn without changing your target.
---@param spawnID integer
---@param gem integer # 1-based gem number
---@return boolean
function eqgfx.cast_at(spawnID, gem) end

--- A spawn's current cast, or nil when it is not casting.
---@param spawnID integer
---@return EQGfxUnitCast|nil
function eqgfx.unit_cast(spawnID) end

--- Screen pixels of a world point. visible is true when the point is in front of the camera
--- and on screen.
---@param x number
---@param y number
---@param z number
---@return number sx
---@return number sy
---@return boolean visible
function eqgfx.world_to_screen(x, y, z) end

--- Screen pixels without the on-screen check. infront is true when the point is in front of the
--- camera even if off screen; use it for shapes you may be standing inside.
---@param x number
---@param y number
---@param z number
---@return number sx
---@return number sy
---@return boolean infront
function eqgfx.project(x, y, z) end

--- Screen size in pixels.
---@return integer width
---@return integer height
function eqgfx.get_screen() end

--- Ids of the spawns matching a MacroQuest spawn search, nearest first. You are included when
--- you match, as with NearestSpawn.
---@param spec string # for example 'npc radius 200 zradius 50'
---@param max? integer # default unlimited
---@return integer[]
function eqgfx.spawn_search(spec, max) end

--- A spell's geometry, or nil for an unknown spell. Cone angles are degrees relative to facing;
--- the area radius is aeRange when it is greater than 0, otherwise range.
---@param spellID integer
---@return SpellGeom|nil
function eqgfx.spell_geom(spellID) end

--- Set this script's list of EverQuest window names to scan. Names over 200 characters are
--- dropped. Find names with /windows.
---@param names string[]
function eqgfx.set_ui_names(names) end

--- Screen rectangles of this script's open, visible windows, clamped to the screen.
--- Near-fullscreen layers are left out.
---@return EQGfxUiRect[]
function eqgfx.get_ui_rects() end

--- The parts of a screen rectangle not covered by this script's windows, or nil when no window
--- overlaps it. Past cap pieces the smallest are dropped.
---@param x0 number
---@param y0 number
---@param x1 number
---@param y1 number
---@param cap? integer # default 24, clamped to 1 to 64
---@return number[][]|nil
function eqgfx.ui_subtract(x0, y0, x1, y1, cap) end

--- Window names scanned and rectangles found in the last scan.
---@return integer names
---@return integer found
function eqgfx.ui_stats() end

--- Pack an ARGB color. Each component is clamped to 0 to 255. The result is a signed 32-bit
--- integer, so it is negative once alpha reaches 128.
---@param a integer
---@param r integer
---@param g integer
---@param b integer
---@return integer
function eqgfx.argb(a, r, g, b) end

--- Pack a color in ABGR order, the order ImGui colors use. Signed 32-bit, as with argb.
---@param a integer
---@param b integer
---@param g integer
---@param r integer
---@return integer
function eqgfx.abgr(a, b, g, r) end

--- The camera's eye offset. Zero when the render interface is not up yet.
---@return number x
---@return number y
---@return number z
function eqgfx.get_eye() end

--- A world point in camera space. Zero when the render interface is not up yet.
---@param x number
---@param y number
---@param z number
---@return number x
---@return number y
---@return number z
function eqgfx.world_to_camera(x, y, z) end

--- The 16 floats of the view-projection matrix, row major, or zeros when the render interface
--- is not up yet.
---@return number[]
function eqgfx.dump_matrix() end

--- Whether the plugin's cast feed is running on this client. When it is, the plugin also keeps
--- other spawns' cast state current, so Spawn(id).CastTimeLeft works for any spawn.
---@return boolean
function eqgfx.cast_feed_live() end

--- Cast starts since the last call. Each poll_* call empties its queue, so each feed should
--- have one reader. The cast queue holds 64 events; when full the oldest is dropped. For cast
--- bars prefer require('eqgfx.casts'), which gives every script its own tracker.
---@return EQGfxCastEvent[]
function eqgfx.poll_casts() end

--- Interrupts and fizzles since the last call, read from the chat lines. The plugin also ends
--- that spawn's recorded cast, so CastTimeLeft drops. Queue of 64.
---@return EQGfxInterruptEvent[]
function eqgfx.poll_interrupts() end

--- How many interrupts the plugin has seen for a spawn. It only goes up, so compare it with the
--- value from when a cast started. Unlike poll_interrupts() it does not drain.
---@param spawnID integer
---@return integer
function eqgfx.interrupt_serial(spawnID) end

--- Hits, misses and heals since the last call. Queue of 256; when full the oldest is dropped.
--- The bundled damage numbers script reads this feed while it runs.
---@return EQGfxDamageEvent[]
function eqgfx.poll_damage() end

--- Number of portrait slots (2). Portraits are in development; the API may change.
---@return integer
function eqgfx.portrait_slots() end

--- Configure a portrait slot. Out-of-range slots are ignored, as is a window name over 200
--- characters.
---@param slot integer # 0-based
---@param opts EQGfxPortraitOptions
function eqgfx.set_portrait(slot, opts) end

--- Release a portrait slot.
---@param slot integer # 0-based
function eqgfx.clear_portrait(slot) end

return eqgfx
