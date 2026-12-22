#pragma once

#include <array>
#include <cstdint>

// Looting a world wreck (a catalog's `hulks`): the odds of what its container (B21_Veh_WreckLoot, CONT 000940) holds.
// The engine rolls them from this plugin's leveled lists (yaml/records/LVLI), built on vanilla's, which carry the
// numbers here: nothing checks the two agree, so change them together. Each part is rolled on its own.
namespace vehicles::loot {

// B21_Veh_LL_WreckCoolant 000942: Coolant01.
inline constexpr float kCoolantChance = 0.10F;
// B21_Veh_LL_WreckJunk 000943: one of these counts of LL_Junk_Small rolls.
inline constexpr float kJunkChance = 0.60F;
inline constexpr std::array<std::uint32_t, 3> kJunkRolls{1, 2, 3};
// B21_Veh_LL_WreckRare 000944: one of a pistol (LL_Weapons_Guns_Short) or these rounds of LL_Ammo_Any_Same, alike.
inline constexpr float kRareChance = 0.06F;
inline constexpr std::array<std::uint32_t, 2> kAmmoRounds{8, 15};
// B21_Veh_LL_WreckApparel 000945: one of LL_Clothes_Any, LL_Clothing_Cosmetic_Headgear, LL_Clothing_Cosmetic_Eyewear,
// LLI_Vendor_Clothes_Any_Basic (the vendors' clothes, which apparel mods add to).
inline constexpr float kApparelChance = 0.15F;
inline constexpr std::array<const char*, 4> kApparelLists{"067390", "100ABE", "11A36E", "075931"};
// B21_Veh_LL_WreckWeapon 000946: one of LL_Pipe_All_Short, LL_Pipe_All_Long, LL_LeadPipe_Simple, LL_PipeWrench_Simple,
// LL_Vendor_Weapon_GunGeneralStore (level-scaled to 24; weapon mods add to it).
inline constexpr float kWeaponChance = 0.08F;
inline constexpr std::array<const char*, 5> kWeaponLists{"18DFEC", "18DFEB", "13BCD2", "0CFD41", "2049DD"};
// B21_Veh_LL_WreckAntifreeze 000FD0: AntiFreeze (Fallout4.esm 060E73), which Nuclear Winter makes cars need.
inline constexpr float kAntifreezeChance = 0.05F;
// A restored wreck's trunk holds a bottle this often (Repair.cpp Restore; no leveled list).
inline constexpr float kRestoredAntifreezeChance = 0.10F;

// Military wrecks (B21_Veh_WreckLootMilitary 000947 and B21_Veh_WreckLootJeep 000FD1) hold the above
// and B21_Veh_LL_WreckMilitary 000948, whose parts are at the player's level:
// B21_Veh_LL_WreckMilitaryWeapon 000949: LL_Weapons_Guns_Long (to level 28) or LL_Weapons_Guns_Short (to 22).
inline constexpr float kMilitaryWeaponChance = 0.25F;
inline constexpr std::array<const char*, 2> kMilitaryWeaponLists{"0673A1", "0673B2"};
// B21_Veh_LL_WreckMilitaryArmor 00094A: LL_Armor_Combat_Any or LL_Armor_Any.
inline constexpr float kMilitaryArmorChance = 0.25F;
inline constexpr std::array<const char*, 2> kMilitaryArmorLists{"121FBF", "09AC3F"};
// B21_Veh_LL_WreckMilitaryShells 000F9A: B21_Veh_LL_TankShells' stacks doubled; B21_Veh_LL_WreckMilitaryMissiles 000FA2:
// B21_Veh_LL_TankMissiles (none of either with [Vehicles] bTankShells off).
inline constexpr float kMilitaryShellChance = 0.20F;
inline constexpr float kMilitaryMissileChance = 0.08F;
// WreckMilitary556 (000FD4) is outside the shell toggle. The Jeep also rolls WreckJeepSidearm (000FD2)
// and WreckJeepM2Ammo (000FD3) independently of the shared military list.
inline constexpr float kMilitary556Chance = 0.50F;
inline constexpr float kJeepSidearmChance = 0.33F;
inline constexpr float kJeepM2AmmoChance = 0.50F;

// A leveled list's ChanceNone for a chance of something.
constexpr int ChanceNone(float chance) { return static_cast<int>(100.0F - chance * 100.0F + 0.5F); }
}
