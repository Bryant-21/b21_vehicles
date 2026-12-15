#pragma once

#include "GangRules.h"
#include "fusionframework/CoSave.h"
#include "DockRules.h"
#include "VehicleRules.h"

// Drivable vehicles: a FURN named in a catalog (Data/F4SE/Plugins/B21_Vehicles/*.json) that the player sits in
// and drives on FO4's Havok hknpVehicleInstance.
namespace vehicles {
struct Settings {
    // The current companion rides in the second seat.
    bool passengers = true;
    // A dog companion rides in a cart behind a motorcycle (Trailer::dog); off, it runs along.
    bool dogCart = true;
    // Two-wheelers are got on and off with the animations; off, at once as any other vehicle.
    bool bikeAnimations = true;
    // The workshop garages' doors open and shut by themselves; off, on E.
    bool autoGarageDoors = true;
    // Vehicles have health and blow up at 0.
    bool health = true;
    // Divides the damage they take (fire's own aside).
    float durability = 1.0F;
    // Centimetres cars, trucks and buses ride higher on their wheels (VehicleRules.h Raisable).
    float rideHeight = 0.0F;
    // With health on: a vehicle takes the damage meant for its riders (all of it enclosed, its `armor` share open).
    bool absorb = true;
    // Vehicles run on Coolant, Oil or a fusion core (catalog `fuel_type`).
    bool fuel = true;
    // Scales how fast they burn it.
    float fuelUse = 1.0F;
    // Mounted guns with a catalog `ammo` load it from the inventory.
    bool ammo = true;
    // Ground vehicles resist rolling over and level in the air (RollRules.h).
    bool rollAssist = true;
    // Skidding wheels leave tyre marks.
    bool tyreMarks = true;
    // Below this share of its health a vehicle burns (FireRules.h); 0 never.
    float criticalFire = 0.25F;
    // How loud a honk is to the AI: a kHornAlerts level (VehicleRules.h).
    std::string hornAlert = "loud";
    // Scales every catalog's rider.looseness: 0 holds the riders stiff (RiderRules.h Sway).
    float riderLooseness = 1.0F;
    float ramDamage = 1.0F;
    // The first-person head sways with the vehicle (HeadRules.h).
    bool headSway = true;
    // [Vehicles] sCamera: "free_cam", "fixed_cam" or "free_look" (the default; VehicleRules.h CameraMode).
    std::string camera = "free_look";
    // The first-person eye does not take every bump (HeadRules.h SteadyView).
    bool smoothCamera = true;
    // The reticle marks where the vehicle's guns, or the rider's raised pistol, aim.
    bool showReticle = true;
    // [Vehicles] sGamepadLayout: "triggers" (the default) or "standard" (VehicleRules.h PadLayout).
    std::string gamepadLayout = "triggers";
    // Scales what restoring a world wreck costs (RepairRules.h RestoreBill).
    float restoreCost = 1.0F;
    // Precombined world wrecks, which cannot be hidden, can be salvaged.
    bool precombinedWrecks = true;
    // Which world wrecks can be restored: all, bikes or none.
    std::string restoreWrecks = "all";
    // World wrecks can be searched for loot.
    bool lootWrecks = true;
    // The rider fires their own pistol from an open seat (RideGun.h). Early: off by default.
    bool rideGun = kRideGunDefault;
    // Raider gangs ride in on motorcycles (NpcDrive.inl, GangRules.h). Early: off by default.
    bool raiderBikers = kRaiderBikersDefault;
    // Shots take wheels, wings and rotors off, and VATS targets driven vehicles (VatsBridge.h). Early: off by default.
    bool vehicleParts = kVehiclePartsDefault;
    // The health of the vehicle an enemy rides shows under theirs (HealthBar.h). Early: off by default.
    bool vehicleHealthBar = kVehicleHealthBarDefault;
    // The same under the player's own, for the vehicle they ride. Fusion HUD only.
    bool ownVehicleHealthBar = kOwnVehicleHealthBarDefault;
    // Companions fire their own pistols from open seats (PassengerGunRules.h). Early: off by default.
    bool passengerGuns = kPassengerGunsDefault;
};
// kGameDataReady: reads the catalogs and installs the per-frame and input hooks.
// [Vehicles] fDurability, clamped to 0.25..10.
void SetDurability(float scale);
void SetRideHeight(float cm);
void SetFirstPerson(bool headSway, std::string_view camera, bool smooth);
void SetGamepadLayout(std::string_view layout);
void SetRideGun(bool on);
void SetRaiderBikers(bool on);
// Main thread: four raider bikers ahead of the player, as `set B21_Veh_GangTest to 4` does.
void SpawnGang();
void SetPassengerGuns(bool on);
void SetDogCart(bool on);
// Nothing with health off.
void SetVehicleParts(bool on);
// Someone other than the player is at its controls (NpcDrive.inl); main thread.
bool DrivenByNpc(RE::TESObjectREFR& ref);
// Main thread: all but health and absorb, whose hooks Load installs.
void Apply(const Settings& settings);
void Load(const Settings& settings);
// kPreSaveGame: parks a driven vehicle (Havok action removed, chassis keyframed); driving resumes next frame.
void Park();
// kPreLoadGame: drops the driving state of the old game.
void Reset();
// Plugin load, for fusionframework::cosave::Add: which vehicles' headlights are on (they stay on parked).
fusionframework::cosave::Handler LightsCoSave();
// Plugin load, for fusionframework::cosave::Add: an airship's planned route (Plan route with Fusion Map), resumed after a
// load.
fusionframework::cosave::Handler VoyageCoSave();
fusionframework::cosave::Handler AirshipCoSave();
fusionframework::cosave::Handler InsideCoSave();
// The raider gang about, and the time to the next.
fusionframework::cosave::Handler GangCoSave();

// The aircraft docked to airships and carriers.
fusionframework::cosave::Handler MooringsCoSave();
// The ferries' ramps and the vehicles parked aboard them.
fusionframework::cosave::Handler FerriesCoSave();

// --- The airship's shipyard (its terminal aboard; main thread) ---
bool IsShipyard(const RE::TESObjectREFR& ref);
// The ship whose docks `ref`'s menu works: the player's airship for its shipyard terminal, an aircraft carrier of theirs for itself.
RE::TESObjectREFR* ShipyardShip(RE::TESObjectREFR& ref);
// The player's aircraft carrier, if they have one.
RE::TESObjectREFR* OwnCarrier();
// The docking bays of `ship`, an airship's top left out: nothing is built there.
struct Bays {
    std::size_t free = 0, all = 0;
};
Bays DockBays(const RE::TESObjectREFR* ship);
// The vehicles it builds (catalog `dock_build`, of the plugins loaded).
std::vector<RE::TESFurniture*> DockBuilds();
// A new `vehicle`, the player's, in the first free bay of `ship`; none without one.
RE::TESObjectREFR* BuildDocked(RE::TESObjectREFR* ship, RE::TESFurniture& vehicle);
// Whether `vehicle` is the player's aircraft and is in no dock while there is a `ship`; cheap, for a prompt.
bool IsAway(const RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle);
// Why HangInDock would not put `vehicle` in a dock of `ship` now (kNotListed: no owned aircraft, already in a dock, or no ship).
dock::Refusal DockRefusal(RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle);
// Every owned one that IsAway, by name.
std::vector<RE::TESObjectREFR*> AircraftAway(const RE::TESObjectREFR* ship);
// Where `vehicle` is, seen from `from`: how far off, or its worldspace's or interior's name.
std::string WhereFrom(const RE::TESObjectREFR* from, const RE::TESObjectREFR& vehicle);
// Puts the player's own `vehicle` in a free dock of `ship` at once, from wherever it is, with all it holds. False: refused.
bool HangInDock(RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle);
// The aircraft docked at `ship`, by name, and seating the player in one from anywhere aboard.
std::vector<RE::TESObjectREFR*> AircraftDocked(const RE::TESObjectREFR* ship);
bool BoardDocked(RE::TESObjectREFR& vehicle);
// --- Workshop bays: a settlement's helipad, carport and pier, each with a terminal that builds vehicles there ---
bool IsBay(const RE::TESObjectREFR& ref);
// Whether it is a workshop garage and the player looks at neither its terminal nor its side door.
bool AtGarageWall(const RE::TESObjectREFR& ref);
// The vehicles `bay` builds (helipad: rotorcraft, carport: ground vehicles, pier: boats), of the plugins loaded.
std::vector<RE::TESFurniture*> BayBuilds(const RE::TESObjectREFR& bay);
// Whether `bay` has a place with no vehicle on it for `vehicle` (a lone terminal: near it, BuildAtBay).
bool BayFree(const RE::TESObjectREFR& bay, const RE::TESFurniture& vehicle);
// Why `bay` has no place for a vehicle, for the player: a lone boat terminal's missing water, another lone terminal's
// ground, a bay's full spots.
std::string BayFullNotice(const RE::TESObjectREFR& bay, const RE::TESFurniture& vehicle);
// The same for one set near a terminal rather than in a bay: no clear ground, or no water.
std::string NoRoomNearby(const RE::TESFurniture& vehicle);
// Which workshop items take an owned `vehicle`, as it is (dock::PlacesFor).
std::string PlacesFor(const RE::TESObjectREFR& vehicle);
// The paint index a bay builds `vehicle` in over `current` (its catalog paint; 0, its own look, for one not built yet): what is
// small enough for a carport is rusty (GarageRules.h CarportPaint); none: as it is.
std::optional<std::size_t> BuiltPaint(const RE::TESFurniture& vehicle, std::size_t current = 0);
// A new `vehicle`, the player's, at `bay`'s first free place; none without one.
RE::TESObjectREFR* BuildAtBay(RE::TESObjectREFR& bay, RE::TESFurniture& vehicle);
// A garage's storage: the player's vehicles put away there stay where they were parked, disabled, with all they hold.
bool Stored(const RE::TESObjectREFR& vehicle);
// "Stored at Sanctuary".
std::string StoredWhere(const RE::TESObjectREFR& vehicle);
// The ones parked near `terminal`, whole and with nobody in them, and the ones stored there, by name.
std::vector<RE::TESObjectREFR*> Storable(const RE::TESObjectREFR& terminal);
dock::Refusal StoreRefusal(RE::TESObjectREFR& vehicle);
// False: refused. RecallToBay takes it out again, at any garage.
bool PutAway(RE::TESObjectREFR& vehicle);
// The player's vehicles, which any bay's terminal brings back, by name, and why one cannot come now.
std::vector<RE::TESObjectREFR*> Recallable();
dock::Refusal RecallRefusal(const RE::TESObjectREFR& bay, RE::TESObjectREFR& vehicle);
// Sets the player's own `vehicle` in `bay` at once, or near it when the bay is not for its kind or is full, from wherever
// it is, with all it holds. The airship comes to hover over it. False: refused.
bool RecallToBay(const RE::TESObjectREFR& bay, RE::TESObjectREFR& vehicle);
// The perk ranks building `vehicle` at a terminal asks for (BuildPerksOf): the first missing rank's own perk (its
// `swfFile` is the Vault Boy a workbench shows), the missing ones' names ("Blacksmith 2, Gun Nut 4"; all of them when
// none is missing) and whether any is; none when it asks for none.
struct PerkNeed {
    RE::BGSPerk* perk = nullptr;
    std::string label;
    bool missing = false;
};
std::optional<PerkNeed> BuildPerkNeed(const RE::TESFurniture& vehicle);
// The same for any `perks` (a vehicle mod's).
std::optional<PerkNeed> PerksNeed(const std::vector<BuildPerk>& perks);
// The player's own vehicles a garage's `terminal` can modify: parked at it (Vehicles.cpp ParkedAt), whole and with nobody in them; a
// mooring tower's the airship moored there.
std::vector<RE::TESObjectREFR*> Modifiable(const RE::TESObjectREFR& terminal);
// The airships' mooring towers (Vehicles.cpp Berths).
fusionframework::cosave::Handler BerthsCoSave();
// A mooring tower with the player at its terminal, which summons the player's airship to moor there or sells one. The whole
// tower is one activator: anywhere else on it there is nothing to use.
bool IsMooringTerminal(const RE::TESObjectREFR& ref);
// Whether the player has an airship that is not wrecked.
bool HasAirship();
// The player's airship comes to moor at `tower`.
void SummonAirship(RE::TESObjectREFR& tower);
// The airship a tower's terminal sells while the player has none; none otherwise.
RE::TESFurniture* AirshipForSale();
// A new airship, the player's, set over `tower` to moor there; none without one for sale.
RE::TESObjectREFR* BuyAirshipAt(RE::TESObjectREFR& tower);
// Whether `vehicle` is the airship that carries the player's home aboard: its own map marker marks it.
bool CarriesHome(const RE::TESObjectREFR& vehicle);
// Where the unstuck key's ring search sets `ref` down when its trail has no pose to go back to (ChooseUnstuck over its
// base's object bounds: ground picked on statics, terrain, ground, trees and props, the box clear of those, vehicles
// and actors), world space; never where it is. `origin` and `heading` are where it is and the heading it keeps.
std::optional<UnstuckPlace> FindUnstuck(RE::TESObjectREFR& ref, Vec3 origin, float heading);
// The same search for a `base` not yet placed, round `origin` in `cell`.
std::optional<UnstuckPlace> FindRoom(RE::TESObjectCELL& cell, const RE::TESBoundObject& base, Vec3 origin, float heading);
// Where a restored wreck's vehicle goes beside the precombined hulk at `origin`, round `player` first (ChooseRoomBeside);
// `stats` says why not.
std::optional<UnstuckPlace> FindRoomBeside(RE::TESObjectCELL& cell, const RE::TESFurniture& vehicle, Vec3 origin, float heading, Vec3 player, GroundSearch& stats);
// Whether `ref`'s worldspace has a cell at `at` (always, in an interior). An actor moved where it has none is left in
// no cell by the engine, and a cell-less player crashes PlayerCharacter::Update: nothing of ours moves the player or a
// vehicle there.
bool HasCellAt(RE::TESObjectREFR& ref, Vec3 at);
// The landscape's surface over (at.x, at.y), picked on the terrain layer alone from high above; none off the land.
std::optional<float> LandscapeTop(RE::TESObjectREFR& ref, Vec3 at);

// --- Health (main thread) ---
// The catalog entry of the vehicle `ref` is; none for any other reference.
const Config* VehicleConfig(const RE::TESObjectREFR& ref);
// The catalog entry of a vehicle base (FURN); none for any other form.
const Config* VehicleConfig(const RE::TESForm& base);
// The vehicle the player can get into that the activate pick cannot name: one they stand inside (a console placeatme
// puts it round them, and a ray from inside a hull does not hit it), or a plane parked in the air, out of its reach.
RE::TESObjectREFR* AimedVehicle(Vec3 eye, Vec3 look);
// Whether the player is driving a vehicle.
bool PlayerDrives();
// The vehicle `actor` drives or rides: the player's own, its passengers' and door gunners', an NPC driver's; none for
// anyone else, the player getting out included.
RE::TESObjectREFR* RiddenBy(RE::Actor& actor);
// The docked vehicle in view near the player, which its airship's hull keeps the pick from.
RE::TESObjectREFR* AimedDocked(Vec3 eye, Vec3 look);
// The vehicle a placed vanilla wreck (a base in a catalog's `hulks`) is restored into; none for anything else.
RE::TESFurniture* HulkVehicle(const RE::TESObjectREFR& ref);
// Its health as a share of the catalog's (0 a wreck); none with health off or for anything but a vehicle.
std::optional<float> Condition(const RE::TESObjectREFR& ref);
bool Wrecked(const RE::TESObjectREFR& ref);
// The console's tgm, read live: vehicles take no damage, boost never runs dry and repairs are free.
bool GodMode();
// [Vehicles] fDurability: what every damage a vehicle takes is divided by.
float Durability();
// Repairs `ref` to `share` (0..1] of its health: a wreck gets its own model back (the engine's ClearDestruction) and
// is parked again.
void Restore(RE::TESObjectREFR& ref, float share);
// Sets a vehicle the plugin just created in place of `hulk` (disabled) on the ground under it and parks it, as a 3D
// load does, once the hulk's 3D is gone: a created reference of a scriptless FURN never sends TESObjectLoadedEvent
// (TracksLoadEvents), so the load sink misses it.
void Park(RE::TESObjectREFR& ref, const RE::TESObjectREFR& hulk);
// Settles a vehicle whose 3D was reloaded with no TESObjectLoadedEvent (a repaint's Disable and Enable) as a load
// does: its lamps, and unless driven, grounded, keyframed, its turret and trailer.
void Resettle(RE::TESObjectREFR& ref);
// `ref`'s mods changed while nobody drives it (mods::Set): its height over the ground, its trailer and its trunk follow
// from what `before` had.
void Refitted(RE::TESObjectREFR& ref, const Config& before);
// A clone of a model's 3D (a path under Meshes\); none when it does not load.
RE::NiPointer<RE::NiNode> LoadModel(const char* path);
void UpdateNode(RE::NiAVObject* node);
// The trailer hitched to a truck; none for most.
RE::TESObjectREFR* TrailerFor(RE::TESObjectREFR& truck);
// Every truck seen this session with its trailer.
std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPointer<RE::TESObjectREFR>>> Trailers();
}
