#include "MQEQGFX.h"
#include "SettingsFile.h"

#include "gpu/effects/Blood.h"
#include "gpu/effects/Demon.h"
#include "unitframes/UnitFrames.h"

#include <algorithm>
#include <iterator>

namespace eqgfx {

using eqgfx::settings::json;

struct Preset
{
	const char* name;
	const char* blurb;

	int   quality;
	bool  spellFx;
	int   scope;
	float range;
	float size;
	int   maxActive;
	bool  charge, travel, impacts, auras, landings, allModels, bonesOnly;
	int   persist;
	float duration;

	bool  classFx;
	bool  classFxNPCs;
	int   classFxMaxSpawns;
	float classFxRadius;
	bool  gpuEffects;

	bool  ring;
	int   ringStyle;
	int   ringSmoothness;
	bool  ringGlow, ringPulse, ringTerrain;
	float ringThickness;

	bool  blood;
	float bloodAmount, bloodDistance;

	bool  demon;

	int   atkPlain, atkStandard, atkFancy, atkBar;
	float atkSize;
};

static constexpr Preset kPresets[] = {
	{ "Bloons TowerQuest", "flash game on a work laptop: no spell effects, flat ring, no blood",
		eqgfx::gpu::FxQuality_Low, false, 0, 150.0f, 0.80f, 100,
		false, false, false, false, false, false, false, 0, 1.0f,
		false, false, 20, 200.0f, false,
		true, 0, 24, false, false, false, 0.12f,
		false, 0.5f, 150.0f,
		false,
		1, 0, 0, 1, 0.80f },
	{ "Papa's Norratheria", "browser game: impacts on your own casts, nothing else",
		eqgfx::gpu::FxQuality_Low, true, 0, 200.0f, 0.85f, 200,
		true, false, true, false, false, false, false, 0, 1.2f,
		false, false, 20, 200.0f, true,
		true, 0, 32, false, false, true, 0.14f,
		false, 0.75f, 150.0f,
		false,
		0, 1, 0, 1, 0.90f },
	{ "Stardew Norrath", "cosy indie: group effects, a comet ring and a little blood",
		eqgfx::gpu::FxQuality_Medium, true, 1, 300.0f, 1.00f, 400,
		true, true, true, false, true, true, false, 1, 1.4f,
		false, false, 40, 300.0f, true,
		true, 2, 48, true, false, true, 0.16f,
		true, 1.0f, 200.0f,
		false,
		0, 1, 0, 2, 1.00f },
	{ "Hades of Norrath", "indie action: everyone's spells, auras on, proper blood",
		eqgfx::gpu::FxQuality_Medium, true, 2, 400.0f, 1.10f, 700,
		true, true, true, true, true, true, false, 2, 1.5f,
		false, false, 60, 350.0f, true,
		true, 5, 56, true, true, true, 0.18f,
		true, 1.5f, 250.0f,
		false,
		0, 2, 0, 3, 1.10f },
	{ "The Elder Quest V: Skyrim", "AAA single player: high quality effects and class auras on players",
		eqgfx::gpu::FxQuality_High, true, 2, 450.0f, 1.20f, 1000,
		true, true, true, true, true, true, false, 2, 1.6f,
		true, false, 80, 400.0f, true,
		true, 4, 64, true, true, true, 0.20f,
		true, 2.0f, 300.0f,
		false,
		0, 2, 1, 3, 1.20f },
	{ "Baldur's Quest 3", "AAA cinematic: class auras on everything, meteors, the inner demon awake",
		eqgfx::gpu::FxQuality_High, true, 2, 500.0f, 1.30f, 1400,
		true, true, true, true, true, true, false, 2, 1.8f,
		true, true, 120, 500.0f, true,
		true, 12, 96, true, true, true, 0.22f,
		true, 2.5f, 350.0f,
		true,
		0, 3, 2, 3, 1.30f },
	{ "World of EverQuest", "ultra everything, but bones only, no class animations and no inner demon",
		eqgfx::gpu::FxQuality_Ultra, true, 2, 600.0f, 1.50f, 2000,
		true, true, true, true, true, true, true, 2, 2.0f,
		false, false, 200, 600.0f, true,
		true, 12, 128, true, true, true, 0.24f,
		true, 3.0f, 400.0f,
		false,
		0, 3, 3, 3, 1.40f },
	{ "Final Quest XIV", "ultra everything: every effect, every model, the inner demon included",
		eqgfx::gpu::FxQuality_Ultra, true, 2, 600.0f, 1.50f, 2000,
		true, true, true, true, true, true, false, 2, 2.0f,
		true, true, 200, 600.0f, true,
		true, 12, 128, true, true, true, 0.24f,
		true, 3.0f, 400.0f,
		true,
		0, 3, 3, 3, 1.40f },
};

static constexpr const char* kUnitFrames =
	R"json({"OnlyWhenForeground":true,"focusAnimDamageFlash":true,"focusAnimFlashDur":0.30000001192092896,"focusAnimFlashThreshold":0.029997996985912323,)json"
	R"json("focusAnimGlowSpeed":1.0,"focusAnimHealFlash":false,"focusAnimHpSmooth":true,"focusAnimHpSpeed":10.0,)json"
	R"json("focusAnimLowHpPulse":true,"focusAnimLowHpSpeed":1.5,"focusAnimLowHpThreshold":0.30000001192092896,)json"
	R"json("focusAnimTargetGlow":false,"focusAnimUseImAnim":true,"focusAnon":0,"focusAnonNPCs":false,"focusAutoResize":true,)json"
	R"json("focusAuxGap":1.0,"focusAuxHeight":2.0,"focusAuxInset":5.0,"focusBarBackdrop":true,"focusBarColorMode":0,)json"
	R"json("focusBarFill":0,"focusBarHeight":10.0,"focusBarReverse":false,"focusBindhotkey":"2|4","focusBindleft":"",)json"
	R"json("focusBindright":"","focusBorderAlways":false,"focusBorderThickness":1.5,"focusBuffBorders":true,)json"
	R"json("focusBuffDim":false,"focusBuffFilter":0,"focusBuffIconSize":12.0,"focusBuffMax":42,"focusBuffMineOnly":false,)json"
	R"json("focusBuffMode":0,"focusBuffPerRow":11,"focusBuffRefreshMs":250,"focusBuffSpacing":2.0,"focusBuffTimers":false,)json"
	R"json("focusBuffTooltip":true,"focusBuffs":true,"focusButtons":true,"focusCastHeight":8.0,"focusCastOnlyTarget":false,)json"
	R"json("focusCastOverlay":true,"focusCastShow":true,"focusCastSpellName":true,"focusCastTextPlace":1,"focusCastTextScale":0.8499999046325684,)json"
	R"json("focusCastTime":false,"focusClassStrip":4.0,"focusClickThrough":true,"focusColAggroHigh":"EB5046FF",)json"
	R"json("focusColAggroLow":"B09896E5","focusColAggroMid":"EBC85FFF","focusColAuxBack":"120A0B8C","focusColBg":"241416D9",)json"
	R"json("focusColBuffBen":"64C86EE5","focusColBuffDet":"EB5046E5","focusColBuffDim":"120A0B73","focusColBuffMine":"FAAA6EFF",)json"
	R"json("focusColCastBack":"120A0B99","focusColCastFill":"EB6E5FF2","focusColCastText":"F0E4E2E5","focusColDead":"521C19D9",)json"
	R"json("focusColEndurance":"DCAF5AE5","focusColFlash":"F0E4E2A6","focusColFocusBorder":"EB6E5FF2","focusColHealFlash":"64C86EA6",)json"
	R"json("focusColHoverBorder":"F0E4E2F2","focusColHpFixed":"64C86EE5","focusColHpHigh":"64C86EE5","focusColHpLow":"EB5046E5",)json"
	R"json("focusColHpMid":"EBC85FE5","focusColHpText":"F0E4E2E5","focusColIdleBorder":"70444699","focusColLowHp":"EB5046E5",)json"
	R"json("focusColMana":"6E8CE6E5","focusColMissingText":"EB5046FF","focusColName":"F0E4E2F2","focusColNameShadow":"070404E5",)json"
	R"json("focusColNeedsText":"EBC85FFF","focusColPetHp":"64C86EE5","focusColTag":"EB6E5FFF","focusColTargetBorder":"FAAA6EE5",)json"
	R"json("focusColTitleBg":"190E0FFF","focusColWindowBg":"241416F0","focusColWindowBorder":"70444699","focusHeight":78.0,)json"
	R"json("focusHideWhenEmpty":true,"focusHitPad":2.0,"focusHpAlign":2,"focusHpText":1,"focusInset":1.0,"focusLocked":false,)json"
	R"json("focusNoBackground":false,"focusNoTitleBar":true,"focusOpacity":0.8499999046325684,"focusPet":true,)json"
	R"json("focusRounding":3.0,"focusRowSpacing":2.0,"focusScrollbar":false,"focusShow":true,"focusShowHitRects":false,)json"
	R"json("focusTextAlign":0,"focusTextClass":false,"focusTextClassColor":false,"focusTextConColor":false,)json"
	R"json("focusTextDistance":false,"focusTextEdge":1,"focusTextEdgeOffset":1.0,"focusTextGuild":false,"focusTextLevel":false,)json"
	R"json("focusTextMaxChars":0,"focusTextName":true,"focusTextScale":0.5851852297782898,"focusTextSnap":true,)json"
	R"json("focusTextTag":true,"focusTipAggro":true,"focusTipBinds":false,"focusTipCasting":true,"focusTipClass":true,)json"
	R"json("focusTipCon":true,"focusTipDistance":true,"focusTipEnabled":true,"focusTipGuild":true,"focusTipHp":true,)json"
	R"json("focusTipName":true,"focusTipPet":true,"focusTipRace":true,"focusTipRealName":true,"focusTipRole":true,)json"
	R"json("focusTipTargetOf":true,"focusWidth":163.0,"groupAggro":true,"groupAnimDamageFlash":true,"groupAnimFlashDur":0.30000001192092896,)json"
	R"json("groupAnimFlashThreshold":0.029997996985912323,"groupAnimGlowSpeed":1.0,"groupAnimHealFlash":false,)json"
	R"json("groupAnimHpSmooth":true,"groupAnimHpSpeed":10.0,"groupAnimLowHpPulse":true,"groupAnimLowHpSpeed":1.5,)json"
	R"json("groupAnimLowHpThreshold":0.30000001192092896,"groupAnimTargetGlow":false,"groupAnimUseImAnim":true,)json"
	R"json("groupAnon":2,"groupAnonNPCs":false,"groupAssistCastBar":true,"groupAssistHeight":14.0,"groupAssistOnlyDifferent":false,)json"
	R"json("groupAssistSide":0,"groupAssistTarget":true,"groupAssistWidth":0.5999999046325684,"groupAutoResize":true,)json"
	R"json("groupAuxGap":0.0,"groupAuxHeight":2.0,"groupAuxInset":5.0,"groupBarBackdrop":true,"groupBarColorMode":0,)json"
	R"json("groupBarFill":1,"groupBarHeight":9.0,"groupBarReverse":false,"groupBindhotkey":"","groupBindleft":"6|7|4",)json"
	R"json("groupBindright":"8|1","groupBorderAlways":false,"groupBorderThickness":0.0,"groupBuffBorders":true,)json"
	R"json("groupBuffDim":false,"groupBuffFilter":0,"groupBuffIconSize":10.0,"groupBuffMax":42,"groupBuffMineOnly":false,)json"
	R"json("groupBuffMode":0,"groupBuffPerRow":9,"groupBuffRefreshMs":250,"groupBuffSpacing":2.0,"groupBuffTimers":false,)json"
	R"json("groupBuffTooltip":true,"groupBuffs":false,"groupCastHeight":8.0,"groupCastOnlyTarget":false,"groupCastOverlay":true,)json"
	R"json("groupCastShow":true,"groupCastSpellName":true,"groupCastTextPlace":1,"groupCastTextScale":0.8499999046325684,)json"
	R"json("groupCastTime":false,"groupClassStrip":8.0,"groupClickThrough":true,"groupColAggroHigh":"EB5046FF",)json"
	R"json("groupColAggroLow":"B09896E5","groupColAggroMid":"EBC85FFF","groupColAuxBack":"120A0B8C","groupColBg":"241416D9",)json"
	R"json("groupColBuffBen":"64C86EE5","groupColBuffDet":"EB5046E5","groupColBuffDim":"120A0B73","groupColBuffMine":"FAAA6EFF",)json"
	R"json("groupColCastBack":"120A0B99","groupColCastFill":"EB6E5FF2","groupColCastText":"F0E4E2E5","groupColDead":"521C19D9",)json"
	R"json("groupColEndurance":"DCAF5AE5","groupColFlash":"F0E4E2A6","groupColFocusBorder":"EB6E5FF2","groupColHealFlash":"64C86EA6",)json"
	R"json("groupColHoverBorder":"F0E4E2F2","groupColHpFixed":"64C86EE5","groupColHpHigh":"64C86EE5","groupColHpLow":"EB5046E5",)json"
	R"json("groupColHpMid":"EBC85FE5","groupColHpText":"F0E4E2E5","groupColIdleBorder":"70444699","groupColLowHp":"EB5046E5",)json"
	R"json("groupColMana":"6E8CE6E5","groupColMissingText":"EB5046FF","groupColName":"F0E4E2F2","groupColNameShadow":"070404E5",)json"
	R"json("groupColNeedsText":"EBC85FFF","groupColPetHp":"64C86EE5","groupColTag":"EB6E5FFF","groupColTargetBorder":"FAAA6EE5",)json"
	R"json("groupColTitleBg":"190E0FFF","groupColWindowBg":"241416F0","groupColWindowBorder":"70444699","groupEndurance":true,)json"
	R"json("groupHeight":220.0,"groupHideWhenEmpty":true,"groupHitPad":2.0,"groupHpAlign":2,"groupHpText":1,)json"
	R"json("groupInset":1.0,"groupLocked":false,"groupMana":true,"groupNoBackground":true,"groupNoTitleBar":true,)json"
	R"json("groupOffline":true,"groupOpacity":1.0,"groupPetBar":true,"groupRounding":3.0,"groupRowSpacing":0.0,)json"
	R"json("groupScrollbar":false,"groupShow":true,"groupShowHitRects":false,"groupShowSelf":true,"groupTextAlign":1,)json"
	R"json("groupTextClass":false,"groupTextClassColor":true,"groupTextConColor":false,"groupTextDistance":true,)json"
	R"json("groupTextEdge":1,"groupTextEdgeOffset":0.0,"groupTextGuild":false,"groupTextLevel":true,"groupTextMaxChars":0,)json"
	R"json("groupTextName":true,"groupTextScale":0.5851852297782898,"groupTextSnap":true,"groupTextTag":true,)json"
	R"json("groupTipAggro":true,"groupTipBinds":true,"groupTipCasting":true,"groupTipClass":true,"groupTipCon":true,)json"
	R"json("groupTipDistance":true,"groupTipEnabled":true,"groupTipGuild":true,"groupTipHp":true,"groupTipName":true,)json"
	R"json("groupTipPet":true,"groupTipRace":true,"groupTipRealName":true,"groupTipRole":true,"groupTipTargetOf":true,)json"
	R"json("groupWidth":111.0,"petAnimDamageFlash":true,"petAnimFlashDur":0.30000001192092896,"petAnimFlashThreshold":0.029997996985912323,)json"
	R"json("petAnimGlowSpeed":1.0,"petAnimHealFlash":false,"petAnimHpSmooth":true,"petAnimHpSpeed":10.0,"petAnimLowHpPulse":true,)json"
	R"json("petAnimLowHpSpeed":1.5,"petAnimLowHpThreshold":0.30000001192092896,"petAnimTargetGlow":false,"petAnimUseImAnim":true,)json"
	R"json("petAnon":0,"petAnonNPCs":false,"petAutoResize":true,"petAuxGap":1.0,"petAuxHeight":4.0,"petAuxInset":5.0,)json"
	R"json("petBarBackdrop":true,"petBarColorMode":0,"petBarFill":0,"petBarHeight":18.0,"petBarReverse":false,)json"
	R"json("petBindhotkey":"","petBindleft":"","petBindright":"","petBorderAlways":false,"petBorderThickness":1.5,)json"
	R"json("petBuffBorders":true,"petBuffDim":false,"petBuffFilter":0,"petBuffIconSize":18.0,"petBuffMax":20,)json"
	R"json("petBuffMineOnly":true,"petBuffMode":0,"petBuffPerRow":8,"petBuffPetFromWindow":true,"petBuffRefreshMs":250,)json"
	R"json("petBuffSpacing":2.0,"petBuffTimers":false,"petBuffTooltip":true,"petBuffs":true,"petButton0Cmd":"/pet taunt",)json"
	R"json("petButton0Label":"Taunt","petButton0Toggle":"${Pet.Taunt}","petButton1Cmd":"/pet swarm","petButton1Label":"Swarm",)json"
	R"json("petButton1Toggle":"","petButton2Cmd":"/pet qattack","petButton2Label":"QAttack","petButton2Toggle":"",)json"
	R"json("petButton3Cmd":"/pet qswarm","petButton3Label":"QSwarm","petButton3Toggle":"",)json"
	R"json("petButton4Cmd":"/pet ghold","petButton4Label":"GHold","petButton4Toggle":"${Pet.GHold}",)json"
	R"json("petButtonCount":5,"petButtonHeight":20.0,"petButtonOffColor":"383842FF","petButtonOnColor":"338C40FF",)json"
	R"json("petButtonStretch":true,"petButtons":true,"petButtonsPerRow":3,"petCastHeight":8.0,"petCastOnlyTarget":false,)json"
	R"json("petCastOverlay":true,"petCastShow":true,"petCastSpellName":true,"petCastTextPlace":1,"petCastTextScale":0.8499999046325684,)json"
	R"json("petCastTime":false,"petClassStrip":4.0,"petClickThrough":true,"petColAggroHigh":"EB5046FF","petColAggroLow":"B09896E5",)json"
	R"json("petColAggroMid":"EBC85FFF","petColAuxBack":"120A0B8C","petColBg":"241416D9","petColBuffBen":"64C86EE5",)json"
	R"json("petColBuffDet":"EB5046E5","petColBuffDim":"120A0B73","petColBuffMine":"FAAA6EFF","petColCastBack":"120A0B99",)json"
	R"json("petColCastFill":"EB6E5FF2","petColCastText":"F0E4E2E5","petColDead":"521C19D9","petColEndurance":"DCAF5AE5",)json"
	R"json("petColFlash":"F0E4E2A6","petColFocusBorder":"EB6E5FF2","petColHealFlash":"64C86EA6","petColHoverBorder":"F0E4E2F2",)json"
	R"json("petColHpFixed":"64C86EE5","petColHpHigh":"64C86EE5","petColHpLow":"EB5046E5","petColHpMid":"EBC85FE5",)json"
	R"json("petColHpText":"F0E4E2E5","petColIdleBorder":"70444699","petColLowHp":"EB5046E5","petColMana":"6E8CE6E5",)json"
	R"json("petColMissingText":"EB5046FF","petColName":"F0E4E2F2","petColNameShadow":"070404E5","petColNeedsText":"EBC85FFF",)json"
	R"json("petColPetHp":"64C86EE5","petColTag":"EB6E5FFF","petColTargetBorder":"FAAA6EE5","petColTitleBg":"190E0FFF",)json"
	R"json("petColWindowBg":"241416F0","petColWindowBorder":"70444699","petHeight":86.0,"petHideWhenEmpty":true,)json"
	R"json("petHitPad":2.0,"petHpAlign":2,"petHpText":1,"petInset":1.0,"petLocked":false,"petNoBackground":true,)json"
	R"json("petNoTitleBar":true,"petOpacity":0.8499999046325684,"petPetTarget":true,"petPetTargetHeight":12.0,)json"
	R"json("petRounding":3.0,"petRowSpacing":2.0,"petScrollbar":false,"petShowHitRects":false,)json"
	R"json("petTextAlign":0,"petTextClass":false,"petTextClassColor":false,"petTextConColor":false,"petTextDistance":false,)json"
	R"json("petTextEdge":1,"petTextEdgeOffset":1.0,"petTextGuild":false,"petTextLevel":false,"petTextMaxChars":0,)json"
	R"json("petTextName":true,"petTextScale":1.0,"petTextSnap":true,"petTextTag":true,"petTipAggro":true,"petTipBinds":false,)json"
	R"json("petTipCasting":true,"petTipClass":true,"petTipCon":true,"petTipDistance":true,"petTipEnabled":true,)json"
	R"json("petTipGuild":true,"petTipHp":true,"petTipName":true,"petTipPet":true,"petTipRace":true,"petTipRealName":true,)json"
	R"json("petTipRole":true,"petTipTargetOf":true,"petWidth":260.0,"playerAggro":true,"playerAnimDamageFlash":true,)json"
	R"json("playerAnimFlashDur":0.30000001192092896,"playerAnimFlashThreshold":0.029997996985912323,"playerAnimGlowSpeed":1.0,)json"
	R"json("playerAnimHealFlash":false,"playerAnimHpSmooth":true,"playerAnimHpSpeed":10.0,"playerAnimLowHpPulse":true,)json"
	R"json("playerAnimLowHpSpeed":1.5,"playerAnimLowHpThreshold":0.30000001192092896,"playerAnimTargetGlow":false,)json"
	R"json("playerAnimUseImAnim":true,"playerAnon":2,"playerAnonNPCs":true,"playerAutoResize":true,"playerAuxGap":1.0,)json"
	R"json("playerAuxHeight":2.0,"playerAuxInset":5.0,"playerBarBackdrop":true,"playerBarColorMode":0,"playerBarFill":1,)json"
	R"json("playerBarHeight":10.0,"playerBarReverse":false,"playerBindhotkey":"","playerBindleft":"6|7|4","playerBindright":"8|1",)json"
	R"json("playerBorderAlways":false,"playerBorderThickness":0.0,"playerBuffBorders":true,"playerBuffDim":false,)json"
	R"json("playerBuffFilter":0,"playerBuffIconSize":11.0,"playerBuffMax":93,"playerBuffMineOnly":false,"playerBuffMode":0,)json"
	R"json("playerBuffPerRow":12,"playerBuffRefreshMs":250,"playerBuffSpacing":2.0,"playerBuffTimers":true,)json"
	R"json("playerBuffTooltip":true,"playerBuffs":true,"playerCastHeight":8.0,"playerCastOnlyTarget":false,)json"
	R"json("playerCastOverlay":true,"playerCastShow":true,"playerCastSpellName":true,"playerCastTextPlace":1,)json"
	R"json("playerCastTextScale":0.8499999046325684,"playerCastTime":true,"playerClassStrip":4.0,"playerClickThrough":true,)json"
	R"json("playerColAggroHigh":"EB5046FF","playerColAggroLow":"B09896E5","playerColAggroMid":"EBC85FFF","playerColAuxBack":"120A0B8C",)json"
	R"json("playerColBg":"241416D9","playerColBuffBen":"64C86EE5","playerColBuffDet":"EB5046E5","playerColBuffDim":"120A0B73",)json"
	R"json("playerColBuffMine":"FAAA6EFF","playerColCastBack":"120A0B99","playerColCastFill":"EB6E5FF2","playerColCastText":"F0E4E2E5",)json"
	R"json("playerColDead":"521C19D9","playerColEndurance":"DCAF5AE5","playerColFlash":"F0E4E2A6","playerColFocusBorder":"EB6E5FF2",)json"
	R"json("playerColHealFlash":"64C86EA6","playerColHoverBorder":"F0E4E2F2","playerColHpFixed":"64C86EE5",)json"
	R"json("playerColHpHigh":"64C86EE5","playerColHpLow":"EB5046E5","playerColHpMid":"EBC85FE5","playerColHpText":"F0E4E2E5",)json"
	R"json("playerColIdleBorder":"70444699","playerColLowHp":"EB5046E5","playerColMana":"6E8CE6E5","playerColMissingText":"EB5046FF",)json"
	R"json("playerColName":"F0E4E2F2","playerColNameShadow":"070404E5","playerColNeedsText":"EBC85FFF","playerColPetHp":"64C86EE5",)json"
	R"json("playerColTag":"EB6E5FFF","playerColTargetBorder":"FAAA6EE5","playerColTitleBg":"190E0FFF","playerColWindowBg":"241416F0",)json"
	R"json("playerColWindowBorder":"70444699","playerEndurance":true,"playerHeight":64.0,"playerHideWhenEmpty":true,)json"
	R"json("playerHitPad":2.0,"playerHpAlign":2,"playerHpText":1,"playerInset":1.0,"playerLocked":false,"playerMana":true,)json"
	R"json("playerNoBackground":true,"playerNoTitleBar":true,"playerOpacity":1.0,"playerPetBar":true,"playerRounding":3.0,)json"
	R"json("playerRowSpacing":2.0,"playerScrollbar":false,"playerShow":true,"playerShowHitRects":false,"playerTextAlign":1,)json"
	R"json("playerTextClass":false,"playerTextClassColor":true,"playerTextConColor":false,"playerTextDistance":false,)json"
	R"json("playerTextEdge":1,"playerTextEdgeOffset":0.0,"playerTextGuild":false,"playerTextLevel":true,"playerTextMaxChars":0,)json"
	R"json("playerTextName":true,"playerTextScale":0.5851852297782898,"playerTextSnap":true,"playerTextTag":true,)json"
	R"json("playerTipAggro":true,"playerTipBinds":true,"playerTipCasting":true,"playerTipClass":true,"playerTipCon":true,)json"
	R"json("playerTipDistance":true,"playerTipEnabled":true,"playerTipGuild":true,"playerTipHp":true,"playerTipName":true,)json"
	R"json("playerTipPet":true,"playerTipRace":true,"playerTipRealName":true,"playerTipRole":true,"playerTipTargetOf":true,)json"
	R"json("playerWidth":163.0,"raidAnimDamageFlash":true,"raidAnimFlashDur":0.30000001192092896,"raidAnimFlashThreshold":0.029997996985912323,)json"
	R"json("raidAnimGlowSpeed":1.0,"raidAnimHealFlash":false,"raidAnimHpSmooth":true,"raidAnimHpSpeed":10.0,)json"
	R"json("raidAnimLowHpPulse":true,"raidAnimLowHpSpeed":1.5,"raidAnimLowHpThreshold":0.30000001192092896,)json"
	R"json("raidAnimTargetGlow":false,"raidAnimUseImAnim":true,"raidAnon":0,"raidAnonNPCs":false,"raidAutoResize":true,)json"
	R"json("raidAuxGap":1.0,"raidAuxHeight":4.0,"raidAuxInset":5.0,"raidBarBackdrop":true,"raidBarColorMode":0,)json"
	R"json("raidBarFill":0,"raidBarHeight":18.0,"raidBarReverse":false,"raidBindhotkey":"","raidBindleft":"",)json"
	R"json("raidBindright":"","raidBorderAlways":false,"raidBorderThickness":1.5,"raidBuffBorders":true,"raidBuffDim":false,)json"
	R"json("raidBuffFilter":0,"raidBuffIconSize":18.0,"raidBuffMax":20,"raidBuffMineOnly":false,"raidBuffMode":0,)json"
	R"json("raidBuffPerRow":8,"raidBuffRefreshMs":250,"raidBuffSpacing":2.0,"raidBuffTimers":false,"raidBuffTooltip":true,)json"
	R"json("raidBuffs":false,"raidCastHeight":8.0,"raidCastOnlyTarget":false,"raidCastOverlay":true,"raidCastShow":true,)json"
	R"json("raidCastSpellName":true,"raidCastTextPlace":1,"raidCastTextScale":0.8499999046325684,"raidCastTime":false,)json"
	R"json("raidClassStrip":4.0,"raidClickThrough":true,"raidColAggroHigh":"EB5046FF","raidColAggroLow":"B09896E5",)json"
	R"json("raidColAggroMid":"EBC85FFF","raidColAuxBack":"120A0B8C","raidColBg":"241416D9","raidColBuffBen":"64C86EE5",)json"
	R"json("raidColBuffDet":"EB5046E5","raidColBuffDim":"120A0B73","raidColBuffMine":"FAAA6EFF","raidColCastBack":"120A0B99",)json"
	R"json("raidColCastFill":"EB6E5FF2","raidColCastText":"F0E4E2E5","raidColDead":"521C19D9","raidColEndurance":"DCAF5AE5",)json"
	R"json("raidColFlash":"F0E4E2A6","raidColFocusBorder":"EB6E5FF2","raidColHealFlash":"64C86EA6","raidColHoverBorder":"F0E4E2F2",)json"
	R"json("raidColHpFixed":"64C86EE5","raidColHpHigh":"64C86EE5","raidColHpLow":"EB5046E5","raidColHpMid":"EBC85FE5",)json"
	R"json("raidColHpText":"F0E4E2E5","raidColIdleBorder":"70444699","raidColLowHp":"EB5046E5","raidColMana":"6E8CE6E5",)json"
	R"json("raidColMissingText":"EB5046FF","raidColName":"F0E4E2F2","raidColNameShadow":"070404E5","raidColNeedsText":"EBC85FFF",)json"
	R"json("raidColPetHp":"64C86EE5","raidColTag":"EB6E5FFF","raidColTargetBorder":"FAAA6EE5","raidColTitleBg":"190E0FFF",)json"
	R"json("raidColWindowBg":"241416F0","raidColWindowBorder":"70444699","raidEndurance":true,"raidGroupHeadings":true,)json"
	R"json("raidHeight":420.0,"raidHideWhenEmpty":true,"raidHitPad":2.0,"raidHpAlign":2,"raidHpText":1,"raidInset":1.0,)json"
	R"json("raidLocked":false,"raidMana":true,"raidNoBackground":false,"raidNoTitleBar":true,"raidOffline":false,)json"
	R"json("raidOnlyMyGroup":false,"raidOpacity":0.8499999046325684,"raidPetBar":false,"raidRounding":3.0,"raidRowSpacing":2.0,)json"
	R"json("raidScrollbar":false,"raidShow":false,"raidShowHitRects":false,"raidSort":0,"raidTextAlign":0,"raidTextClass":false,)json"
	R"json("raidTextClassColor":false,"raidTextConColor":false,"raidTextDistance":false,"raidTextEdge":1,"raidTextEdgeOffset":1.0,)json"
	R"json("raidTextGuild":false,"raidTextLevel":false,"raidTextMaxChars":0,"raidTextName":true,"raidTextScale":1.0,)json"
	R"json("raidTextSnap":true,"raidTextTag":true,"raidTipAggro":true,"raidTipBinds":false,"raidTipCasting":true,)json"
	R"json("raidTipClass":true,"raidTipCon":true,"raidTipDistance":true,"raidTipEnabled":true,"raidTipGuild":true,)json"
	R"json("raidTipHp":true,"raidTipName":true,"raidTipPet":true,"raidTipRace":true,"raidTipRealName":true,)json"
	R"json("raidTipRole":true,"raidTipTargetOf":true,"raidWidth":320.0,"targetAggro":true,"targetAnimDamageFlash":false,)json"
	R"json("targetAnimFlashDur":0.30000001192092896,"targetAnimFlashThreshold":0.029997996985912323,"targetAnimGlowSpeed":1.0,)json"
	R"json("targetAnimHealFlash":false,"targetAnimHpSmooth":true,"targetAnimHpSpeed":10.0,"targetAnimLowHpPulse":true,)json"
	R"json("targetAnimLowHpSpeed":1.5,"targetAnimLowHpThreshold":0.30000001192092896,"targetAnimTargetGlow":false,)json"
	R"json("targetAnimUseImAnim":true,"targetAnon":2,"targetAnonNPCs":false,"targetAutoResize":true,"targetAuxGap":1.0,)json"
	R"json("targetAuxHeight":2.0,"targetAuxInset":5.0,"targetBarBackdrop":true,"targetBarColorMode":0,"targetBarFill":0,)json"
	R"json("targetBarHeight":10.0,"targetBarReverse":false,"targetBindhotkey":"2","targetBindleft":"2","targetBindright":"2",)json"
	R"json("targetBorderAlways":false,"targetBorderThickness":0.0,"targetBuffBorders":true,"targetBuffDim":true,)json"
	R"json("targetBuffFilter":0,"targetBuffIconSize":12.0,"targetBuffMax":42,"targetBuffMineOnly":false,"targetBuffMode":0,)json"
	R"json("targetBuffPerRow":11,"targetBuffRefreshMs":250,"targetBuffSpacing":2.0,"targetBuffTimers":false,)json"
	R"json("targetBuffTooltip":true,"targetBuffs":true,"targetCastHeight":8.0,"targetCastOnlyTarget":false,)json"
	R"json("targetCastOverlay":true,"targetCastShow":true,"targetCastSpellName":true,"targetCastTextPlace":1,)json"
	R"json("targetCastTextScale":0.8499999046325684,"targetCastTime":true,"targetClassStrip":4.0,"targetClickThrough":true,)json"
	R"json("targetColAggroHigh":"EB5046FF","targetColAggroLow":"B09896E5","targetColAggroMid":"EBC85FFF","targetColAuxBack":"120A0B8C",)json"
	R"json("targetColBg":"241416D9","targetColBuffBen":"64C86EE5","targetColBuffDet":"EB5046E5","targetColBuffDim":"120A0B73",)json"
	R"json("targetColBuffMine":"FAAA6EFF","targetColCastBack":"120A0B99","targetColCastFill":"EB6E5FF2","targetColCastText":"F0E4E2E5",)json"
	R"json("targetColDead":"521C19D9","targetColEndurance":"DCAF5AE5","targetColFlash":"F0E4E2A6","targetColFocusBorder":"EB6E5FF2",)json"
	R"json("targetColHealFlash":"64C86EA6","targetColHoverBorder":"F0E4E2F2","targetColHpFixed":"64C86EE5",)json"
	R"json("targetColHpHigh":"64C86EE5","targetColHpLow":"EB5046E5","targetColHpMid":"EBC85FE5","targetColHpText":"F0E4E2E5",)json"
	R"json("targetColIdleBorder":"70444699","targetColLowHp":"EB5046E5","targetColMana":"6E8CE6E5","targetColMissingText":"EB5046FF",)json"
	R"json("targetColName":"F0E4E2F2","targetColNameShadow":"070404E5","targetColNeedsText":"EBC85FFF","targetColPetHp":"64C86EE5",)json"
	R"json("targetColTag":"EB6E5FFF","targetColTargetBorder":"FAAA6EE5","targetColTitleBg":"190E0FFF","targetColWindowBg":"241416F0",)json"
	R"json("targetColWindowBorder":"70444699","targetFocusButton":false,"targetHeight":78.0,"targetHideWhenEmpty":true,)json"
	R"json("targetHitPad":2.0,"targetHpAlign":2,"targetHpText":1,"targetInset":1.0,"targetLocked":false,"targetNoBackground":true,)json"
	R"json("targetNoTitleBar":true,"targetOpacity":1.0,"targetPet":true,"targetRounding":3.0,"targetRowSpacing":2.0,)json"
	R"json("targetScrollbar":false,"targetShow":true,"targetShowHitRects":false,"targetTargetOfTarget":true,)json"
	R"json("targetTextAlign":1,"targetTextClass":false,"targetTextClassColor":false,"targetTextConColor":true,)json"
	R"json("targetTextDistance":true,"targetTextEdge":1,"targetTextEdgeOffset":1.0,"targetTextGuild":false,)json"
	R"json("targetTextLevel":true,"targetTextMaxChars":0,"targetTextName":true,"targetTextScale":0.5851852297782898,)json"
	R"json("targetTextSnap":true,"targetTextTag":true,"targetTipAggro":true,"targetTipBinds":true,"targetTipCasting":true,)json"
	R"json("targetTipClass":true,"targetTipCon":true,"targetTipDistance":true,"targetTipEnabled":true,"targetTipGuild":true,)json"
	R"json("targetTipHp":true,"targetTipName":true,"targetTipPet":true,"targetTipRace":true,"targetTipRealName":true,)json"
	R"json("targetTipRole":true,"targetTipTargetOf":true,"targetTotCastBar":true,"targetTotHeight":12.0,"targetTotSide":0,)json"
	R"json("targetTotWidth":0.6999980211257935,"targetWidth":163.0,"xtargetAggro":true,"xtargetAnimDamageFlash":true,)json"
	R"json("xtargetAnimFlashDur":0.30000001192092896,"xtargetAnimFlashThreshold":0.029997996985912323,"xtargetAnimGlowSpeed":1.0,)json"
	R"json("xtargetAnimHealFlash":false,"xtargetAnimHpSmooth":true,"xtargetAnimHpSpeed":10.0,"xtargetAnimLowHpPulse":true,)json"
	R"json("xtargetAnimLowHpSpeed":1.5,"xtargetAnimLowHpThreshold":0.30000001192092896,"xtargetAnimTargetGlow":false,)json"
	R"json("xtargetAnimUseImAnim":true,"xtargetAnon":0,"xtargetAnonNPCs":false,"xtargetAutoResize":true,"xtargetAuxGap":1.0,)json"
	R"json("xtargetAuxHeight":2.0,"xtargetAuxInset":5.0,"xtargetBarBackdrop":true,"xtargetBarColorMode":0,"xtargetBarFill":0,)json"
	R"json("xtargetBarHeight":10.0,"xtargetBarReverse":false,"xtargetBindhotkey":"","xtargetBindleft":"","xtargetBindright":"",)json"
	R"json("xtargetBorderAlways":false,"xtargetBorderThickness":0.0,"xtargetBuffBorders":true,"xtargetBuffDim":false,)json"
	R"json("xtargetBuffFilter":0,"xtargetBuffIconSize":10.0,"xtargetBuffMax":42,"xtargetBuffMineOnly":false,)json"
	R"json("xtargetBuffMode":0,"xtargetBuffPerRow":14,"xtargetBuffRefreshMs":250,"xtargetBuffSpacing":2.0,"xtargetBuffTimers":false,)json"
	R"json("xtargetBuffTooltip":true,"xtargetBuffs":false,"xtargetCastHeight":8.0,"xtargetCastOnlyTarget":false,)json"
	R"json("xtargetCastOverlay":true,"xtargetCastShow":true,"xtargetCastSpellName":true,"xtargetCastTextPlace":1,)json"
	R"json("xtargetCastTextScale":0.8499999046325684,"xtargetCastTime":true,"xtargetClassStrip":4.0,"xtargetClickThrough":true,)json"
	R"json("xtargetColAggroHigh":"EB5046FF","xtargetColAggroLow":"B09896E5","xtargetColAggroMid":"EBC85FFF",)json"
	R"json("xtargetColAuxBack":"120A0B8C","xtargetColBg":"241416D9","xtargetColBuffBen":"64C86EE5","xtargetColBuffDet":"EB5046E5",)json"
	R"json("xtargetColBuffDim":"120A0B73","xtargetColBuffMine":"FAAA6EFF","xtargetColCastBack":"120A0B99","xtargetColCastFill":"EB6E5FF2",)json"
	R"json("xtargetColCastText":"F0E4E2E5","xtargetColDead":"521C19D9","xtargetColEndurance":"DCAF5AE5","xtargetColFlash":"F0E4E2A6",)json"
	R"json("xtargetColFocusBorder":"EB6E5FF2","xtargetColHealFlash":"64C86EA6","xtargetColHoverBorder":"F0E4E2F2",)json"
	R"json("xtargetColHpFixed":"64C86EE5","xtargetColHpHigh":"64C86EE5","xtargetColHpLow":"EB5046E5","xtargetColHpMid":"EBC85FE5",)json"
	R"json("xtargetColHpText":"F0E4E2E5","xtargetColIdleBorder":"70444699","xtargetColLowHp":"EB5046E5","xtargetColMana":"6E8CE6E5",)json"
	R"json("xtargetColMissingText":"EB5046FF","xtargetColName":"F0E4E2F2","xtargetColNameShadow":"070404E5",)json"
	R"json("xtargetColNeedsText":"EBC85FFF","xtargetColPetHp":"64C86EE5","xtargetColTag":"EB6E5FFF","xtargetColTargetBorder":"FAAA6EE5",)json"
	R"json("xtargetColTitleBg":"190E0FFF","xtargetColWindowBg":"241416F0","xtargetColWindowBorder":"70444699",)json"
	R"json("xtargetEmpty":false,"xtargetEndurance":true,"xtargetHeight":325.0,"xtargetHideDead":false,"xtargetHideWhenEmpty":true,)json"
	R"json("xtargetHitPad":2.0,"xtargetHpAlign":2,"xtargetHpText":1,"xtargetInset":1.0,"xtargetLocked":false,)json"
	R"json("xtargetMana":true,"xtargetMaxSlots":20,"xtargetNoBackground":true,"xtargetNoTitleBar":true,"xtargetOpacity":0.8499999046325684,)json"
	R"json("xtargetPet":true,"xtargetRange":0.0,"xtargetRoleNames":false,"xtargetRounding":3.0,"xtargetRowSpacing":2.0,)json"
	R"json("xtargetScrollbar":true,"xtargetShow":true,"xtargetShowHitRects":false,"xtargetSlotNumbers":true,)json"
	R"json("xtargetSort":0,"xtargetTextAlign":1,"xtargetTextClass":false,"xtargetTextClassColor":true,"xtargetTextConColor":false,)json"
	R"json("xtargetTextDistance":true,"xtargetTextEdge":1,"xtargetTextEdgeOffset":0.0,"xtargetTextGuild":false,)json"
	R"json("xtargetTextLevel":true,"xtargetTextMaxChars":0,"xtargetTextName":true,"xtargetTextScale":0.5851852297782898,)json"
	R"json("xtargetTextSnap":true,"xtargetTextTag":true,"xtargetTipAggro":true,"xtargetTipBinds":true,"xtargetTipCasting":true,)json"
	R"json("xtargetTipClass":true,"xtargetTipCon":true,"xtargetTipDistance":true,"xtargetTipEnabled":true,"xtargetTipGuild":true,)json"
	R"json("xtargetTipHp":true,"xtargetTipName":true,"xtargetTipPet":true,"xtargetTipRace":true,"xtargetTipRealName":true,)json"
	R"json("xtargetTipRole":true,"xtargetTipTargetOf":true,"xtargetWidth":203.0})json";

static json SectionOf(const char* name)
{
	const json& root = eqgfx::settings::Global().Root();
	const auto it = root.find(name);
	if (it != root.end() && it->is_object())
		return *it;
	return json::object();
}

int QualityPresetCount()
{
	return static_cast<int>(std::size(kPresets));
}

const char* QualityPresetName(int index)
{
	return index >= 0 && index < QualityPresetCount() ? kPresets[index].name : kPresets[0].name;
}

const char* QualityPresetBlurb(int index)
{
	return index >= 0 && index < QualityPresetCount() ? kPresets[index].blurb : kPresets[0].blurb;
}

void ApplyQualityPreset(int index)
{
	eqgfx::settings::File& file = eqgfx::settings::Global();
	if (!file.IsOpen())
		return;

	const Preset& p = kPresets[std::clamp(index, 0, QualityPresetCount() - 1)];

	json gfx = SectionOf("Gfx");
	gfx["ClassFx"] = p.classFx;
	gfx["ClassFxPCs"] = p.classFx;
	gfx["ClassFxNPCs"] = p.classFx && p.classFxNPCs;
	gfx["ClassFxRadius"] = p.classFxRadius;
	gfx["ClassFxMaxSpawns"] = p.classFxMaxSpawns;
	gfx["ClassFxSlotMask"] = -1;
	gfx["ClassFxOpacity"] = 1.0f;
	gfx["ClassFxMotion"] = 0.63f;
	gfx["ClassFxFadeAfter"] = 7.0f;
	gfx["ClassFxFadeTo"] = 0.13f;
	gfx["ClassFxBreathe"] = true;
	gfx["GpuEffects"] = p.gpuEffects;
	gfx["NametagBatching"] = true;
	gfx["UiTextBatching"] = true;
	gfx["AnimLod"] = true;
	gfx["AnimLodDistance"] = 10.0f;
	gfx["AnimLodInterval"] = 30;
	gfx["RenderInBackground"] = false;
	gfx["ParticleGpu"] = true;
	gfx["ParticleGpuBudget"] = kMaxParticleBudget;
	gfx["WorldHover"] = false;
	gfx["FocusMarker"] = true;
	gfx["HoverFallback"] = true;
	gfx["BuffProbe"] = false;
	file.SetSection("Gfx", std::move(gfx));
	LoadGfxSettings();

	json fx = SectionOf("SpellFx");
	fx["Enabled"] = p.spellFx;
	fx["Scope"] = p.scope;
	fx["Range"] = p.range;
	fx["Size"] = p.size;
	fx["MaxActive"] = p.maxActive;
	fx["Charge"] = p.charge;
	fx["Travel"] = p.travel;
	fx["Impacts"] = p.impacts;
	fx["Auras"] = p.auras;
	fx["Landings"] = p.landings;
	fx["AllModels"] = p.allModels;
	fx["BonesOnly"] = p.bonesOnly;
	fx["Persist"] = p.persist;
	fx["Duration"] = p.duration;
	fx["Quality"] = p.quality;
	fx["Alpha"] = 1.0f;
	fx["AuraTime"] = 8.0f;
	fx["AuraOpacity"] = 0.61f;
	fx["AuraMotion"] = 0.11f;
	fx["AuraFadeAfter"] = 8.0f;
	fx["AuraFadeTo"] = 0.0f;
	fx["AuraBreathe"] = false;
	fx["LevelScale"] = true;
	fx["LevelStrength"] = 1.0f;
	file.SetSection("SpellFx", std::move(fx));
	LoadSpellFxSettings();

	json ring = SectionOf("TargetRing");
	ring["Enabled"] = p.ring;
	ring["Style"] = p.ringStyle;
	ring["Smoothness"] = p.ringSmoothness;
	ring["Glow"] = p.ringGlow;
	ring["Pulse"] = p.ringPulse;
	ring["Terrain"] = p.ringTerrain;
	ring["Thickness"] = p.ringThickness;
	ring["ScaleToBody"] = true;
	file.SetSection("TargetRing", std::move(ring));
	LoadTargetRingSettings();

	json attack = SectionOf("Attack");
	attack["Plain"] = p.atkPlain;
	attack["Standard"] = p.atkStandard;
	attack["Fancy"] = p.atkFancy;
	attack["Bar"] = p.atkBar;
	attack["Size"] = p.atkSize;
	file.SetSection("Attack", std::move(attack));
	LoadAttackSettings();

	json blood = SectionOf("Blood");
	blood["Enabled"] = p.blood;
	blood["Amount"] = p.bloodAmount;
	blood["Distance"] = p.bloodDistance;
	file.SetSection("Blood", std::move(blood));
	eqgfx::gpu::LoadBloodSettings();

	eqgfx::gpu::SetDemonEnabled(p.demon);

	json frames = SectionOf("UnitFrames");
	const json wanted = json::parse(kUnitFrames, nullptr, false);
	if (wanted.is_object())
	{
		for (const auto& entry : wanted.items())
			frames[entry.key()] = entry.value();
		file.SetSection("UnitFrames", std::move(frames));
		eqgfx::unitframes::LoadSettings();
	}

	file.MarkDirty();
	WriteChatf("\ag[MQEQGFX]\ax defaults set to \ay%s\ax", p.name);
}

} // namespace eqgfx
