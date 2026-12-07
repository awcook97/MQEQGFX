local T = {}

---@enum DmgAnimStyle  how a number travels after it spawns
T.AnimStyle = { FLOAT = 1, ARC = 2, FOUNTAIN = 3, STATIC = 4 }
T.AnimStyleLabels = { 'Float up', 'Arc (toss to the side)', 'Fountain (burst)', 'Static (fade in place)' }

T.MissCodes = {
	[0]  = 'MISS',
	[-1] = 'INVUL',
	[-2] = 'RIPOSTE',
	[-3] = 'PARRY',
	[-4] = 'DODGE',
	[-5] = 'BLOCK',
	[-6] = 'ABSORB',
}

T.Source = { MINE = 'mine', PET = 'pet', OTHERS = 'others', INCOMING = 'incoming' }

T.Kind = { MELEE = 'melee', SPELLS = 'spells', DOTS = 'dots', HEALS = 'heals', MISSES = 'misses' }

---@enum DmgHitFlag  eqlib EQSuccessfulHitFlags
T.HitFlags = {
	wild_rampage    = 0x00000001,
	rampage         = 0x00000002,
	overtime        = 0x00000004,
	double_bow_shot = 0x00000008,
	force_spell_msg = 0x00000010,
	flurry          = 0x00000020,
	riposte         = 0x00000040,
	crit            = 0x00000080,
	lucky           = 0x00000100,
	finishing_blow  = 0x00000200,
	crippling_blow  = 0x00000400,
	assassinate     = 0x00000800,
	deadly_strike   = 0x00001000,
	slay_undead     = 0x00002000,
	headshot        = 0x00004000,
	strikethrough   = 0x00008000,
	lucky_riposte   = 0x00010000,
	twincast        = 0x00020000,
	shield_block    = 0x00040000,
	staff_block     = 0x00080000,
	locked          = 0x00100000,
}

---@enum DmgHealFlag  eqlib EQSuccessfulHealFlags
T.HealFlags = {
	overtime          = 0x00000001,
	overtime_channel  = 0x00000002,
	crit              = 0x00000004,
	lucky             = 0x00000008,
	twincast          = 0x00000010,
	no_land_message_a = 0x00000020,
	no_land_message_b = 0x00000040,
}

---@class DmgFloater  one live on-screen number
---@field spawnID integer   anchor spawn (screen pos re-read live while it exists)
---@field text string       main text ("1234", "12.3k", "+512", "DODGE")
---@field sub string|nil    optional second line (spell name)
---@field color number[]    {r,g,b,a}
---@field size number       font px at scale 1
---@field dscale number     distance multiplier (already in size; also sizes the spell-name line)
---@field bornAt number     frame-time the floater spawned
---@field dx number         horizontal spread offset (px)
---@field dy0 number        burst-stack spawn offset (px above the anchor)
---@field vx number         horizontal velocity (px/s, ARC/FOUNTAIN)
---@field vy number         initial vertical velocity (px/s, ARC/FOUNTAIN)
---@field sx number|nil     last projected screen x (fallback when spawn dies)
---@field sy number|nil     last projected screen y

return T
