// --- NPC drivers (NpcDriveRules.h) ------------------------------------------------------------------------
// Included into Vehicles.cpp's unnamed namespace, after the drive's functions: an NPC's drive is a Drive of its own,
// worked by the player's functions, with the steering brain in place of the keys and the rider carried and posed as a
// passenger and the player are.

// B21_Veh_GangFaction: what tells a rider of ours (B21_Veh_GangRider) from a later reference with the same form ID.
constexpr std::uint32_t kGangFaction = 0x000C40;
// B21_Veh_GangRider, and B21_Veh_GangTest: set from the console, that many ride in at once (ScanGang).
constexpr std::uint32_t kGangRider = 0x000C41, kGangTest = 0x000C42;
// Where that test puts them, ahead of the player.
constexpr float kGangTestAhead = 800.0F;
// B21_Veh_Motorcycle, what most ride, B21_Veh_RaiderMonowheel (gang::OnMonowheel), and how far to its left they start.
constexpr std::uint32_t kGangMotorcycle = 0x000801, kGangMonowheel = 0x000DF1;
// B21_Veh_Truck and B21_Veh_Pickup, which come in columns only.
constexpr std::uint32_t kGangTruck = 0x000854, kGangPickup = 0x000821;
constexpr float kGangBesideBike = 120.0F;
// B21_Veh_BoatTrawler, _Speedboat, _Motorboat and _SalvageShip, the raiders' boats,
// and how far ahead of the player the test looks for their water.
constexpr std::array<std::uint32_t, 4> kGangBoats{0x000961, 0x000CE0, 0x000CE1, 0x000CE2};
constexpr float kGangTestSea = 3000.0F;
// Its crew, along its deck or in the water beside it, boards from farther than a biker: this far past the hull's ends.
constexpr float kBoatBoardReach = 700.0F;
constexpr std::uint32_t kGangRecord = 'GANG';
// Holds nothing. In a save it says that the gang is a column (columnLeft).
constexpr std::uint32_t kColumnRecord = 'RCOL';
// How near a rider a free vehicle is taken, and how often the riders are looked after.
constexpr float kBoardReach = 500.0F, kGangScanSeconds = 0.5F;
constexpr float kAbandonHealth = 0.25F;
// Past this the target is let go and the rider stops.
constexpr float kChaseRange = 15000.0F;
// Within this the rider shoots (RiderGunUp, NpcGunFires).
constexpr float kShootRange = 3000.0F;
// A shot's line of sight leaves from this high over the seat, about the shoulder.
constexpr float kShoulderOverSeat = 45.0F;
// A target whose way is within this (cosine) of where the arm can point the pistol is within its reach.
constexpr float kReachCos = 0.996F;
// Fallout4.esm 10mm and Ammo10mm: what a rider with no pistol is given (ArmRider), kPistolRounds of it; how often
// the pistol is equipped again while the right hand holds another weapon.
constexpr std::uint32_t kGangPistol = 0x004822, kGangAmmo = 0x01F276;
constexpr std::uint32_t kPistolRounds = 36;
constexpr float kArmSeconds = 2.0F;
// Seconds over which the target's velocity is smoothed: its frame-to-frame steps are uneven.
constexpr float kTargetSmoothing = 0.3F;
// B21_Teams.esp B21_Teams_av_Drives: 1 while a member is told to drive (TEAM menu, "Follow me in a vehicle").
constexpr std::uint32_t kTeamDrives = 0x000811;
// How far from a member the vehicle they drove last, or a free one, is taken when the player rides again.
constexpr float kTeamBoardReach = 2000.0F;
// A follower this far from the player gets off where they are; the engine's follower warp brings them on foot.
constexpr float kTeamLeftBehind = 12000.0F;
// With the player off their vehicle, a follower stopped (under kParkedKmh) within kParkReach of them gets off.
constexpr float kParkReach = 1500.0F, kParkedKmh = 2.0F;

struct NpcDrive {
    Drive d;
    RE::ObjectRefHandle rider;
    std::size_t slot = pose::kNpcSlot;
    // The collision group the chassis shares with the rider, and the rider's before (none: theirs is kept).
    std::uint32_t group = kCameraGroup, savedRiderGroup = 0xFFFF'FFFF;
    RE::TESIdleForm* idle = nullptr;
    float idleWait = 0;
    npcdrive::Brain brain;
    npcdrive::Road road;
    float lookIn = 0, singleFileLeft = 0;
    float reserveLeft = 0, retreatLeft = -1;
    std::optional<Vec3> dryExit;
    bool yielding = false;
    std::optional<Vec3> lastTarget;
    Vec3 targetVelocity;
    // The burst clock (npcdrive::InBurst) and the seconds to the next ArmRider.
    float burst = -npcdrive::kRaiderAimSeconds, armWait = 0;
    // Who the next ram is for (RamTarget), and the seconds to the next look for someone when there is nobody.
    RE::ObjectRefHandle ram;
    float ramLook = 0;
    bool rammed = false;
    // The gun at d.weaponIndex as this rider fires it (npcdrive::HullGun, gang::GunFor).
    std::optional<Gun> gun;
    // A team member following the player (ScanTeam), not a gang rider.
    bool follows = false;
    // Ordered into this vehicle (TeamOrder.inl): with the player off theirs they pull up and stay in, `parked`.
    bool ordered = false, parked = true;
    bool delivery = false;
    // In a raider column (StepColumn): it heads for `post` at `lineKmh` and leaves the player alone.
    bool onLine = false;
    float lineKmh = 0;
    bool crew = false;
    // A crew another mod placed (GuestCrew.inl), and whom it fights now.
    bool guest = false;
    RE::ObjectRefHandle foe;
    float foeLook = 0;
    float reported{1.0F};  // health a guest crew's log line last told
    Vec3 post;
    npcflight::Pilot pilot;
    // A boat's (NpcBoat.inl): the clear water round it, felt one bearing a frame.
    npcboat::Brain helm;
    std::optional<npcboat::Rooms> rooms;
    int bearing = 0;
    std::array<std::uint32_t, 2> doors{};
    std::array<std::size_t, 2> doorSlots{};
    std::optional<bool> abandon;

    bool Raider() const { return !follows && !crew; }
    // Takes no place among those who hunt the player.
    bool Apart() const { return crew || delivery || onLine; }
};
std::vector<NpcDrive> npcDrives;
struct GuestCrew {
    std::uint32_t vehicle, driver;
    std::vector<std::uint32_t> foes;
};
std::vector<GuestCrew> guestCrews;
npcdrive::Trail gangTrail;
bool tacticsAllowed = false;
// The gang about: each rider and their bike by form ID (0: gone, or the player's now) and the seconds since the player was
// near either, and the seconds to the next gang (under 0: not rolled yet). Kept in the co-save, whose handlers may run
// off the main thread.
struct GangMember {
    std::uint32_t rider = 0, bike = 0;
    float away = 0;
    bool reserve = false;
};
std::vector<GangMember> gangMembers;
float gangWait = -1.0F;
std::mutex gangLock;
// In a column somebody has noticed the player or was hit by them (any thread), somebody is stuck, and the vehicles whose
// driver is dead or that are wrecks. StepColumn takes them all.
std::atomic_bool columnRoused = false;
bool columnStuck = false;
std::vector<std::uint32_t> columnLost;
// The gang in the loaded save was a column that had not noticed the player.
bool columnLeft = false;
// [Vehicles] bRaiderEncounters.
bool raiderBikers = false;
bool raiderFlares = false;
void SetRaiderFlares(bool on) { raiderFlares = on; }
// Riders whose vehicle could not be built or could not get free must not board it again every scan.
std::unordered_set<std::uint32_t> onFoot;
// The vehicle each team member drove last, taken again when the player rides again; the members who got off while the
// player still rode (stuck, left behind), who wait until the player is off.
std::unordered_map<std::uint32_t, RE::ObjectRefHandle> teamVehicles;
std::unordered_set<std::uint32_t> teamOnFoot;
float npcScan = 0;
// The vehicle the player ordered each team member into (TeamOrder.inl). `active`: they go there or are aboard; else it is
// only the one they take first when the player rides. Kept in the co-save, whose handlers may run off the main thread.
struct TeamOrder {
    std::uint32_t vehicle = 0;
    bool active = false;
    npcdrive::OrderWalk walk{};
    float away = 0;
    // The team's own script sets kTeamDrives a few frames after the order: until it has, that does not end the order.
    float unheard = 5.0F;
};
std::unordered_map<std::uint32_t, TeamOrder> teamOrders;
std::mutex teamOrdersLock;

std::optional<TeamOrder> TeamOrderOf(std::uint32_t member)
{
    const std::scoped_lock guard(teamOrdersLock);
    const auto found = teamOrders.find(member);
    return found == teamOrders.end() ? std::nullopt : std::optional(found->second);
}

bool IsTraderTruck(const RE::TESObjectREFR& ref);

bool NpcDriven(RE::TESObjectREFR& ref)
{
    if (IsTraderTruck(ref)) return true;
    return std::ranges::any_of(npcDrives, [handle = ref.GetHandle()](const NpcDrive& n) { return n.d.handle == handle; });
}

bool NpcRides(const RE::ObjectRefHandle& handle)
{
    return std::ranges::any_of(npcDrives, [&](const NpcDrive& n) { return n.rider == handle || Rides(n.d, handle); });
}

std::optional<std::size_t> FreeNpcSlot(std::size_t first = pose::kNpcSlot)
{
    for (std::size_t slot = first; slot < pose::kSlots; ++slot)
        if (std::ranges::none_of(npcDrives, [&](const NpcDrive& n) {
            return n.slot == slot || std::ranges::contains(n.doorSlots, slot) || std::ranges::contains(n.d.passengers, slot, &Drive::Passenger::npcSlot) ||
                std::ranges::contains(n.d.gunners, slot, &Drive::Gunner::poseSlot);
        })) return slot;
    return std::nullopt;
}

// A loaded, whole vehicle an NPC can drive that nobody drives, the player rides or, unless `owned`, owns. A boat only for the
// raiders who came in it (`theirs`), a tank only for whom the player ordered into it (`ordered`).
bool FreeForNpc(RE::TESObjectREFR& ref, bool owned, bool theirs = false, bool ordered = false)
{
    const auto* config = !ref.IsDisabled() && !ref.IsDeleted() && !Destroyed(ref) ? ConfigOf(&ref) : nullptr;
    auto* collision = config && (npcdrive::Rideable(*config) || (theirs && config->boat) || (ordered && npcdrive::TeamDrivable(*config))) ? Chassis(ref.Get3D()) : nullptr;
    if (!collision || !collision->GetBody() || MooringOf(ref) || IsLifted(ref) || CargoOf(ref) || NpcDriven(ref) ||
        (drive && drive->handle == ref.GetHandle()) || (coasting && coasting->handle == ref.GetHandle())) return false;
    if (owned) return true;
    if (owned::Owns(ref) || ref.GetOwner() || (ref.inventoryList && !ref.inventoryList->data.empty()) ||
        (ref.extraList && ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kUsedMarkers))) return false;
    if (const auto* door = ref.GetLock(); door && (door->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked))) return false;
    // Its crew has nowhere better to be than a battered boat.
    if (config->boat) return true;
    const auto box = BoundsOf(*ref.GetObjectReference());
    const auto at = ToVec(ref.data.location);
    if (auto* cell = ref.GetParentCell(); cell && Flooded(WaterSurface(*cell, at, WaterAbove(config, box)), at.z, FloodDepth(*config, box.max.z))) return false;
    return !healthOn || HealthFraction(ObjectHealth(ref), config->health) > kAbandonHealth;
}

// The nearest free vehicle (FreeForNpc) within `reach` of `rider`.
RE::NiPointer<RE::TESObjectREFR> FreeVehicleNear(RE::Actor& rider, float reach = kBoardReach, bool owned = false)
{
    RE::NiPointer<RE::TESObjectREFR> best;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return best;
    float nearest = reach;
    tes->ForEachReferenceInRange(rider.data.location, reach, [&](RE::TESObjectREFR* ref) {
        if (!ref || !FreeForNpc(*ref, owned)) return RE::BSContainer::ForEachResult::kContinue;
        if (!owned) {
            // A gang bike belongs to its original pair for cleanup, even when its rider is dead.
            if (std::ranges::any_of(gangMembers, [&](const GangMember& m) { return m.bike == ref->GetFormID(); }))
                return RE::BSContainer::ForEachResult::kContinue;
            const Vec3 from = ToVec(rider.data.location), to = ToVec(ref->data.location);
            if (std::abs(to.z - from.z) > 120.0F || gunfire::Pick(rider.GetParentCell(), from + kUp * 80, to + kUp * 80, false))
                return RE::BSContainer::ForEachResult::kContinue;
        }
        if (const float distance = ref->data.location.GetDistance(rider.data.location); distance < nearest) {
            nearest = distance;
            best.reset(ref);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

std::optional<NpcDrive> BoardNpc(RE::Actor& rider, RE::TESObjectREFR& vehicle, std::size_t slot, bool crew = false)
{
    auto* root = vehicle.Get3D();
    const auto* furniture = vehicle.GetObjectReference()->As<RE::TESFurniture>();
    auto* collision = Chassis(root);
    if (!root || !furniture || furniture->markersArray.empty() || !collision || !collision->GetBody()) return std::nullopt;
    NpcDrive n;
    n.crew = crew;
    auto& d = n.d;
    d.handle = vehicle.GetHandle();
    d.config = ConfigOf(&vehicle);
    d.assets = &AssetsOf(*d.config);
    d.seat = ToVec(furniture->markersArray[0].position);
    d.seatHeading = d.headingOffset = furniture->markersArray[0].heading;
    d.grid = ExteriorCell(ToVec(vehicle.data.location));
    d.savedGroup = collision->GetBody()->m_collisionFilterInfo >> 16;
    d.power.resize(d.assets->guns.size());
    if (crew && !d.assets->guns.empty()) {
        n.gun = d.assets->guns.front();
    } else if (const auto gun = std::ranges::find_if(d.assets->guns, npcdrive::HullGun, &Gun::config); gun != d.assets->guns.end()) {
        d.weaponIndex = static_cast<std::size_t>(gun - d.assets->guns.begin());
        n.gun = *gun;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player && gun->form->GetFormID() == gang::kStrongestGun)
            if (auto* milder = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(gang::GunFor(player->GetLevel()), "Fallout4.esm")) n.gun->form = milder;
    }
    // The chassis takes the rider's own collision group, so their body inside it does not throw it about while it still
    // meets the other NPC vehicles and the player's (the player's drive puts theirs in kCameraGroup).
    n.group = rider.GetCollisionFilter().filter >> 16;
    if (n.group == 0) {
        n.group = kCameraGroup;
        n.savedRiderGroup = SetRiderGroup(rider, kCameraGroup);
    }
    RE::bhkWorld::SetCollisionGroup(root, n.group, true, true);
    rider.DrawWeaponMagicHands(false);
    RestrainRider(rider);
    n.rider = rider.GetHandle();
    n.slot = slot;
    n.idle = fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000990, "B21_Vehicles.esp");
    spdlog::info("vehicles: {:08X} drives {} {:08X} (collision group {}, pose slot {})", rider.GetFormID(), d.config->editorId, vehicle.GetFormID(), n.group, slot);
    return n;
}

// Out of the saddle, the rider's own AI again: their package, and a hostile rider's fight with the player, which a
// restrained actor (life state 6) cannot be in: off the vehicle they stood and did nothing (12-09 play test).
RE::Actor* NpcTarget(RE::Actor& rider, RE::PlayerCharacter& player, Vec3 origin);

// Whoever fights a crew another mod placed has to see them through the hull, as the player's enemies see the player.
// shortcut: as many as guestBodies holds, make it larger for battles of more vehicles.
void SeeIntoCrews()
{
    std::size_t i = 0;
    for (const auto& n : npcDrives) {
        if (!n.guest || i == guestBodies.size()) continue;
        const auto ref = n.d.handle.get();
        auto* collision = ref && !Destroyed(*ref) ? Chassis(ref->Get3D()) : nullptr;
        if (const auto* body = collision ? collision->GetBody() : nullptr) guestBodies[i++].store(body->m_id.m_value, std::memory_order_relaxed);
    }
    for (; i < guestBodies.size(); ++i) guestBodies[i].store(kNoBody, std::memory_order_relaxed);
}

void WakeRider(RE::Actor& rider, bool follows)
{
    using Evaluate = void (*)(RE::Actor*, bool, bool);
    static REL::Relocation<Evaluate> evaluate{ids::ActorEvaluatePackage};
    using StartCombat = bool (*)(RE::Actor*, RE::Actor*, std::uint64_t);
    static REL::Relocation<StartCombat> fight{ids::ActorStartCombat};
    // Once disabled (console, scripts) they lose their AI process, which StartCombat reads unasked.
    if (rider.IsDead(true) || rider.IsDisabled() || !rider.currentProcess) return;
    evaluate(&rider, false, false);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!follows && player && NpcTarget(rider, *player, ToVec(rider.data.location)) && !rider.IsInCombat()) fight(&rider, player, 0);
}

#include "NpcDoorCrew.inl"

RE::TESFaction* RaiderFaction()
{
    static auto* raiders = fusionframework::forms::LookupForm<RE::TESFaction>(0x01CBED, "Fallout4.esm");
    return raiders;
}

bool NpcAlly(RE::Actor& driver, RE::Actor& actor, bool crew)
{
    auto* faction = crew ? PlazaFaction() : RaiderFaction();
    return faction && !actor.IsPlayerRef() && actor.IsInFaction(faction) && !driver.GetHostileToActor(&actor);
}

// Nobody a guest crew has no quarrel with is in its way, the player included.
bool GuestAlly(RE::Actor& driver, RE::Actor& actor)
{
    const auto crew = std::ranges::find(guestCrews, driver.GetFormID(), &GuestCrew::driver);
    return crew != guestCrews.end() && !std::ranges::contains(crew->foes, actor.GetFormID()) && !driver.GetHostileToActor(&actor);
}

bool ToldToDrive(RE::Actor& actor);

// gunfire::Pick excludes actors. Check the firing lane, including the cone of stray shots.
bool AllyInFire(RE::Actor& rider, bool crew, Vec3 from, Vec3 to)
{
    const auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return false;
    const bool guest = std::ranges::contains(guestCrews, rider.GetFormID(), &GuestCrew::driver);
    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool ours = !guest && player && ToldToDrive(rider);
    const Vec3 way = Unit(to - from);
    const float range = (to - from).Length();
    const auto inWay = [&](RE::Actor& actor) {
        const Vec3 offset = ToVec(actor.data.location) + kUp * 60.0F - from;
        const float along = Dot(way, offset);
        if (along <= 0 || along >= range || (offset - way * along).Length() > 65.0F + gunner::kSpread * along) return false;
        return !actor.IsDisabled() && actor.Get3D() && !actor.IsDead(true) && (ours ? !actor.GetHostileToActor(player) : guest ? GuestAlly(rider, actor) : NpcAlly(rider, actor, crew));
    };
    if ((guest || ours) && player && inWay(*player)) return true;
    for (const auto& handle : lists->highActorHandles)
        if (const auto actor = handle.get(); actor && actor.get() != &rider && inWay(*actor)) return true;
    return false;
}

// The rider is free again, beside the vehicle when `getOff` (else where they are: dead, they fall off), and the
// vehicle is parked. Not `wake`: they are about to be removed. StepColumn wakes those of a column, if it fights.
void ReleaseNpc(NpcDrive& n, bool getOff, bool wake = true)
{
    auto& d = n.d;
    const auto ref = d.handle.get();
    auto* root = ref ? ref->Get3D() : nullptr;
    ExitPlace overboard;
    if (getOff && root && d.config->boat && !n.dryExit) {
        overboard = BoatExit(*ref, FromNi(root->world.rotate), ToVec(root->world.translate), d);
        if (auto* cell = ref->GetParentCell(); cell && overboard.way != ExitWay::kNone && !WaterSurface(*cell, overboard.spot, 1000.0F, 0.0F)) n.dryExit = overboard.spot;
    }
    ReleaseNpcDoorCrew(n, wake, getOff && d.config->boat ? n.dryExit : std::nullopt);
    if (n.crew && !n.guest) vats::SetCrewTarget(0);
    StopEffects(d);
    if (root && (n.crew || n.ordered) && !d.config->rotor && Destroyed(*ref)) getOff = true;
    if (ref && d.assets->headlight && Lit(*ref)) PutOut(*ref);
    const auto exit = overboard.way != ExitWay::kNone ? overboard
        : getOff && root && (!n.follows || n.ordered) && !n.dryExit ? ExitSpot(*ref, FromNi(root->world.rotate), ToVec(root->world.translate), d) : ExitPlace{};
    Unbuild(d, n.slot);
    if (root && d.savedGroup != 0xFFFF'FFFF) RE::bhkWorld::SetCollisionGroup(root, d.savedGroup, true, true);
    const auto rider = ActorOf(n.rider);
    if (!rider) return;
    ridegun::Release(*rider);
    if (n.idle) StopIdle(*rider);
    SetRestrained(*rider, false);
    SetRiderGroup(*rider, n.savedRiderGroup);
    // SetRiderGroup ends the seat's hold (HoldRider) only when it puts a group back: a rider who kept their own stood
    // on the air where the seat was, and their AI walked them nowhere.
    if (auto* controller = ControllerOf(*rider)) controller->fakeSupport = false;
    if (auto* body = rider->Get3D(); body && d.config->hideDriver) body->SetAppCulled(false);
    if (d.config->boat && rider->IsDead(true)) getOff = false;
    else if (getOff && n.dryExit) rider->SetPosition(ToNi(*n.dryExit), true);
    else if (exit.way != ExitWay::kNone) rider->SetPosition(ToNi(exit.spot), true);
    else if (getOff && root && n.follows)
        rider->SetPosition(ToNi(ToVec(root->world.translate) + FromNi(root->world.rotate).Apply(ExitProbes(d.seat, kExitSide)[1])), true);
    // Whom a guest fights on foot is for the mod that placed them to say.
    if (wake && !n.onLine) WakeRider(*rider, n.follows || n.guest);
    spdlog::info("vehicles: {:08X} {} {} (in combat: {})", rider->GetFormID(), getOff ? "got off" : "left", d.config->editorId, rider->IsInCombat());
}

// Who the rider rides after: the player, while they are hostile to the rider and within kChaseRange in the same world.
// Only a guest crew fights others (GuestTarget).
bool SameSpace(const RE::TESObjectCELL* here, const RE::TESObjectCELL* there)
{
    return here && there && (here->IsInterior() ? here == there : !there->IsInterior() && here->worldSpace == there->worldSpace);
}

RE::Actor* NpcTarget(RE::Actor& rider, RE::PlayerCharacter& player, Vec3 origin)
{
    if (!SameSpace(rider.GetParentCell(), player.GetParentCell()) || player.IsDead(false) || !rider.GetHostileToActor(&player)) return nullptr;
    return (ToVec(player.data.location) - origin).Length() < kChaseRange ? &player : nullptr;
}

#include "GuestCrew.inl"

float Roll()
{
    static std::minstd_rand random{std::random_device{}()};
    return std::uniform_real_distribution<float>{0.0F, 1.0F}(random);
}

// On their own feet within kRamReach of `origin`: not dead, nor in or on any vehicle.
bool OnFootNear(RE::Actor& actor, Vec3 origin)
{
    if (actor.IsDead(true) || !actor.Get3D() || (ToVec(actor.data.location) - origin).Length() > npcdrive::kRamReach) return false;
    if (actor.IsPlayerRef()) return !drive || drive->standing;
    return !NpcRides(actor.GetHandle()) && !(drive && Rides(*drive, actor.GetHandle()));
}

// Where whoever `n` is to ram stands: the player or a companion on foot near, one at random, kept until a ram at them is
// over (`done`) or they are no longer on foot.
std::optional<Vec3> RamTarget(NpcDrive& n, RE::PlayerCharacter& player, Vec3 origin, bool done, float delta)
{
    const auto held = ActorOf(n.ram);
    if (held && !done && OnFootNear(*held, origin)) return ToVec(held->data.location);
    n.ram = {};
    if ((n.ramLook -= delta) > 0) return std::nullopt;
    n.ramLook = kGangScanSeconds;
    static const Drive nobody;
    auto victims = FindCompanions(nobody, player);
    victims.push_back(&player);
    std::erase_if(victims, [&](RE::Actor* actor) { return !OnFootNear(*actor, origin); });
    if (victims.empty()) return std::nullopt;
    auto* victim = victims[std::min(victims.size() - 1, static_cast<std::size_t>(Roll() * static_cast<float>(victims.size())))];
    n.ram = victim->GetHandle();
    return ToVec(victim->data.location);
}

// A B21_Teams member told to drive (the TEAM menu sets B21_Teams_av_Drives to 1) and not told to wait.
bool ToldToDrive(RE::Actor& actor)
{
    static auto* drives = fusionframework::forms::LookupForm<RE::ActorValueInfo>(kTeamDrives, "B21_Teams.esp");
    const auto* teams = Teams();
    return drives && actor.GetActorValue(*drives) == 1.0F && !Waits(actor) && FUSIONFRAMEWORK_API_HAS(teams, isMember) && teams->isMember(actor.GetFormID());
}

// The player rides a vehicle the team can follow on theirs: on the ground, and not getting off. Aboard a boat or an
// aircraft they ride with the player as before. Whoever was `ordered` into a vehicle of their own follows a tank too.
bool LeaderRides(bool ordered = false)
{
    return drive && !drive->standing && (npcdrive::Rideable(*drive->config) || (ordered && npcdrive::TeamDrivable(*drive->config)));
}

// What a member told to drive takes: the one they were ordered into, the one they drove last, else the nearest free one,
// the player's own included.
RE::NiPointer<RE::TESObjectREFR> TeamVehicleFor(RE::Actor& member)
{
    if (const auto order = TeamOrderOf(member.GetFormID()))
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(order->vehicle);
            ref && FreeForNpc(*ref, true, false, true) && ref->data.location.GetDistance(member.data.location) < kTeamBoardReach)
            return RE::NiPointer<RE::TESObjectREFR>(ref);
    if (const auto last = teamVehicles.find(member.GetFormID()); last != teamVehicles.end())
        if (const auto ref = last->second.get(); ref && FreeForNpc(*ref, true) && ref->data.location.GetDistance(member.data.location) < kTeamBoardReach)
            return ref;
    return FreeVehicleNear(member, kTeamBoardReach, true);
}

// A member who drives their own vehicle after the player, or will (a free one is near), instead of riding along.
bool TeamDrives(RE::Actor& actor)
{
    if (const auto order = TeamOrderOf(actor.GetFormID()); order && order->active) {
        const auto ours = drive ? drive->handle.get() : nullptr;
        return !ours || ours->GetFormID() != order->vehicle;
    }
    return NpcRides(actor.GetHandle()) || (LeaderRides() && ToldToDrive(actor) && !teamOnFoot.contains(actor.GetFormID()) && TeamVehicleFor(actor));
}

void TrackTarget(NpcDrive& n, Vec3 at, float delta)
{
    if (n.lastTarget) n.targetVelocity = n.targetVelocity + ((at - *n.lastTarget) * (1.0F / delta) - n.targetVelocity) * std::min(1.0F, delta / kTargetSmoothing);
    n.lastTarget = at;
}

// Above the ground, over a kerb.
constexpr float kFeelHeight = 50.0F;

// The share of the way from `from` to `to` that is clear of walls: statics, trees, props, parked vehicles and the terrain
// where the surface is steeper than the wheels climb.
// `onLine`: the column's other vehicles are no walls. YieldTo keeps the distance, and steering clear of them left the lane.
float ClearOfWalls(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, bool onLine)
{
    constexpr float kClimbNormal = 0.6F;
    static const std::uint64_t layers = [] {
        std::uint64_t bits = 0;
        for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps, RE::COL_LAYER::kTerrain,
                 RE::COL_LAYER::kGround})
            bits |= 1ULL << std::to_underlying(layer);
        return bits;
    }();
    Vec3 normal;
    std::uint32_t body = 0;
    const auto hit = PickOn(cell, from, to, layers, &body, &normal);
    if (!hit || normal.z >= kClimbNormal) return 1.0F;
    if (onLine) {
        auto* world = cell.GetbhkWorld();
        auto* np = world ? world->m_worldNP.get() : nullptr;
        auto* other = np ? FindBodyIdRef(np, body) : nullptr;
        if (other && std::ranges::any_of(npcDrives, [handle = other->GetHandle()](const NpcDrive& n) { return n.onLine && n.d.handle == handle; })) return 1.0F;
    }
    return (*hit - from).Length() / (to - from).Length();
}

// How clear five lines from the nose are (NpcDriveRules.h Feelers). The lines follow the chassis's pitch from a kerb's
// height over its floor: level lines met the road or the hill ahead on every slope and slowed the rider to a crawl.
npcdrive::Feelers Feel(RE::TESObjectCELL& cell, const RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float length, bool onLine)
{
    constexpr float kAhead = 20.0F;
    const Vec3 nose = origin + chassis.c1 * (BoundsOf(*ref.GetObjectReference()).max.y + kAhead) + chassis.c2 * kFeelHeight;
    const auto clear = [&](float angle, float share) {
        return ClearOfWalls(cell, nose, nose + RotateZ(angle).Apply(chassis.c1) * (length * share), onLine);
    };
    using npcdrive::kFeelerAngle, npcdrive::kWhiskerAngle, npcdrive::kWhiskerShare;
    // RotateZ turns counter-clockwise seen from above: a positive angle is to the left.
    return {clear(kFeelerAngle, 1.0F), clear(0.0F, 1.0F), clear(-kFeelerAngle, 1.0F), clear(kWhiskerAngle, kWhiskerShare), clear(-kWhiskerAngle, kWhiskerShare),
        length};
}

bool InSettlement(const RE::BGSLocation* location);

// Use the top of the road (including a static bridge deck) as the reference for flood depth. A ray to terrain
// alone would see the river bed. Leave out keyframed bodies so another rider cannot count as road.
auto RoadFloor(RE::TESObjectCELL& cell, const Config& config, const Box& box, bool& wet)
{
    const float depth = FloodDepth(config, box.max.z);
    return [&, depth](Vec3 at) -> std::optional<float> {
        const auto hit = gunfire::Pick(&cell, at + kUp * 115.0F, at - kUp * 115.0F, false, false, false);
        if (!hit) return {};
        at.z += 115.0F - *hit * 230.0F;
        if (Flooded(WaterSurface(cell, at, WaterAbove(&config, box), 0), at.z, depth)) {
            wet = true;
            return {};
        }
        return at.z;
    };
}

npcdrive::Road LookAhead(RE::TESObjectCELL& cell, const NpcDrive& n, const Box& box, const npcdrive::Situation& s)
{
    bool wet = false;
    const auto floor = RoadFloor(cell, *n.d.config, box, wet);
    const float half = (box.max.x - box.min.x) * 0.5F;
    const Vec3 right{s.forward.y, -s.forward.x, 0};
    const float speed = std::max(0.0F, s.alongKmh) * 70.0F / 3.6F;
    const float reach = box.max.y + std::min(650.0F + speed * speed / (2.0F * npcdrive::kBraking), 2500.0F);
    npcdrive::Road road;
    const auto track = [&](float side) { return npcdrive::Supported(s.origin + right * side, s.forward, reach, floor); };
    const float left = track(-half), rightTrack = track(half);
    road.deepWater = wet;
    npcdrive::Edge(road, left, rightTrack, reach, box.max.y);
    if (s.alongKmh < npcdrive::kTurnKmh) {
        const float back = -box.min.y + 380.0F;
        for (float side : {-half, half})
            if (npcdrive::Supported(s.origin + right * side, s.forward * -1.0F, back, floor) < back) road.reverse = false;
    }
    if (s.follows) return road;
    if (s.vehicle && s.riders > 1) {
        const auto ahead = s.origin + s.forward * 350.0F;
        if (std::min(s.clear.left, s.clear.right) < 0.85F || !floor(ahead - right * (half + npcdrive::kLane)) || !floor(ahead + right * (half + npcdrive::kLane)))
            road.singleFile = true;
    }
    if (s.vehicle || !s.sight || road.singleFile || n.road.via || s.retreat) {
        const auto blocked = [&](Vec3 from, Vec3 to) { return gunfire::Pick(&cell, from, to, false); };
        const auto clear = [&](Vec3 from, Vec3 to) { return npcdrive::RoadClear(from, to, half, blocked, floor); };
        // The trail is the player's, and a guest crew mostly fights others.
        static const npcdrive::Trail none;
        road.via = (n.guest ? none : gangTrail).Join(s.origin, s.target, clear, n.road.via);
        if (tacticsAllowed && (s.retreat || (!road.via && !road.singleFile && n.singleFileLeft <= 0))) {
            const auto aim = npcdrive::Maneuver(s);
            if (aim && (!s.crew || (aim->at - n.post).Length() <= npcdrive::kCrewReach) && OverLoadedGround(cell, aim->at) &&
                !InSettlement(cell.worldSpace->cellMap.find(ExteriorCellKey(aim->at))->second->GetLocation()) && clear(s.origin, aim->at))
                road.maneuver = aim;
        }
    }
    return road;
}

bool Coordinate(NpcDrive& n, RE::TESObjectCELL& cell, RE::TESObjectREFR& ref, npcdrive::Situation& s, float delta)
{
    const auto box = BoundsOf(*ref.GetObjectReference());
    n.singleFileLeft = std::max(0.0F, n.singleFileLeft - delta);
    if ((n.lookIn -= delta) <= 0 || (n.road.via && (*n.road.via - s.origin).Length() < 180.0F)) {
        const auto water = WaterSurface(cell, s.origin, WaterAbove(n.d.config, box), 0);
        if (Flooded(water, s.origin.z, FloodDepth(*n.d.config, box.max.z))) {
            if (n.crew) {
                n.road = {.limit = 0, .reverse = false, .deepWater = true};
                n.lookIn = 0.15F;
                s.road = n.road;
                return true;
            }
            constexpr Box kRider{{-30, -30, 0}, {30, 30, 180}};
            n.dryExit = DryLand(cell, kRider, s.origin, Heading(s.forward), *water, 700.0F);
            spdlog::debug("vehicles: {:08X} flooded, rider getting off", ref.GetFormID());
            return false;
        }
        auto road = LookAhead(cell, n, box, s);
        if (road.maneuver && road.maneuver->kmh == 0 && (!n.road.maneuver || n.road.maneuver->kmh != 0))
            spdlog::debug("vehicles: {:08X} blocking player's route", ref.GetFormID());
        if (road.singleFile || road.via) n.singleFileLeft = 0.9F;
        road.singleFile = n.singleFileLeft > 0;
        if (road.via.has_value() != n.road.via.has_value() || road.singleFile != n.road.singleFile || road.deepWater != n.road.deepWater ||
            (road.limit == 0) != (n.road.limit == 0))
            spdlog::debug("vehicles: {:08X} pursuit slot {} at {:.0f} {:.0f}, trail {}, single file {}, edge stop {}, deep water {}", ref.GetFormID(), s.slot,
                s.origin.x, s.origin.y, road.via.has_value(), road.singleFile, road.limit == 0, road.deepWater);
        n.road = road;
        n.lookIn = 0.15F;
    }
    s.road = n.road;
    if (n.follows) return true;
    if (!tacticsAllowed || (!s.vehicle && !s.retreat)) s.road.maneuver.reset();
    for (const auto& peer : npcDrives) {
        if (&n == &peer || peer.follows || peer.d.config->rotor) continue;
        const auto other = peer.d.handle.get();
        if (!other || !SameSpace(&cell, other->GetParentCell())) continue;
        const auto bounds = BoundsOf(*other->GetObjectReference());
        const float width = (box.max.x - box.min.x + bounds.max.x - bounds.min.x) * 0.5F + 30.0F;
        npcdrive::YieldTo(s, ToVec(other->data.location), peer.d.lastVelocity * kHavokToGame, width, box.max.y - bounds.min.y, peer.slot < n.slot);
    }
    const bool waiting = s.trafficKmh < npcdrive::kCreepKmh;
    if (std::exchange(n.yielding, waiting) != waiting)
        spdlog::debug("vehicles: {:08X} {} gang traffic", ref.GetFormID(), waiting ? "yielding to" : "clear of");
    return true;
}

// A pistol in the right hand of a rider holding another weapon or none (ride-guns fires only a pistol): a 10mm with
// its default parts and some rounds, given once, and equipped. It stays holstered; ride-guns shows it while it is up.
void ArmRider(float& wait, RE::Actor& rider, float delta)
{
    if ((wait -= delta) > 0) return;
    wait = kArmSeconds;
    static auto* pistol = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(kGangPistol, "Fallout4.esm");
    static auto* ammo = fusionframework::forms::LookupForm<RE::TESAmmo>(kGangAmmo, "Fallout4.esm");
    auto* equip = RE::ActorEquipManager::GetSingleton();
    if (!pistol || !equip) return;
    if (rider.GetInventoryObjectCount(pistol) == 0) {
        // A bare form added to an inventory has no parts: the engine's default template gives it its receiver, barrel
        // and grip, as a placed one gets.
        RE::BSTSmartPointer<RE::ExtraDataList> extra{new RE::ExtraDataList()};
        RE::BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra(*pistol, *extra, nullptr, true);
        rider.AddObjectToContainer(pistol, extra, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        if (ammo) rider.AddObjectToContainer(ammo, nullptr, kPistolRounds, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        spdlog::info("vehicles: {:08X} given a 10mm pistol to ride with", rider.GetFormID());
    }
    equip->EquipObject(&rider, {pistol, nullptr}, 0, 1, nullptr, false, false, false, true, false);
}

// The rider's own pistol from the saddle of a vehicle that lets them shoot (catalog rider.gun, no guns of its own): up
// while `target` is within kShootRange with nothing solid between, and ridegun::kHoldSeconds after; while the shot is
// clear and within the arm's reach the trigger goes in bursts (npcdrive::TriggerHeld). Sets d.gunAim for PoseRider
// (`leaned`: the chassis as PoseRider takes it, `base` its origin) and returns whether the trigger is held, for
// ridegun::Trigger once the pose is on the skeleton. A weapon the combat AI draws is put away again: ride-guns fires
// the pistol holstered.
bool RiderGunUp(NpcDrive& n, RE::Actor& rider, std::optional<Vec3> target, bool sight, const Basis& leaned, Vec3 base, std::size_t index, float delta)
{
    auto& d = n.d;
    d.gunAim.reset();
    if (rider.GetWeaponMagicDrawn()) rider.DrawWeaponMagicHands(false);
    if (n.crew || !RiderPistol(*d.config)) return false;
    const Basis seated = Compose(leaned, RotateZ(-d.seatHeading));
    const Vec3 from = base + leaned.Apply(d.seat);
    d.gunHold = sight ? ridegun::kHoldSeconds : std::max(0.0F, d.gunHold - delta);
    const auto wanted = d.gunHold > 0 ? target : std::nullopt;
    const auto aim = ridegun::Raise(rider, wanted, from, seated.c1, seated.c0, delta);
    if (!aim) {
        n.burst = -npcdrive::kRaiderAimSeconds;
        if (wanted) ArmRider(n.armWait, rider, delta);
        return false;
    }
    d.gunAim = *aim - base;
    // A turn out of reach used to freeze a rider in the rest between bursts.
    const bool pull = npcdrive::TriggerHeld(n.burst, index, delta, true);
    return sight && pull && Dot(Unit(*aim - from), Unit(*wanted - from)) > kReachCos &&
        !AllyInFire(rider, false, from + kUp * kShoulderOverSeat, *wanted);
}

// NPC vehicles use the same charge cycle as a companion's door gun.
void NpcGunFires(NpcDrive& n, RE::Actor& rider, std::optional<Vec3> target, RE::TESObjectREFR& ref, const Basis& chassis, std::size_t index, float delta)
{
    auto& d = n.d;
    if (!n.gun) return;
    const auto& gun = *n.gun;
    auto& power = d.power[d.weaponIndex];
    power.Step(delta, gun.config);
    if ((n.crew || n.ordered) && !d.config->rotor && (!d.turret || !Under(d.turret->mount.get(), ref.Get3D())))
        d.turret = EnsureTurret(ref, *d.config, *d.assets);
    PoseRecoils(d, ref, delta);
    RemoveFlashes(d, delta);
    bool fires = false;
    if (auto* muzzle = target ? MuzzleOf(d, ref, gun) : nullptr) {
        const Vec3 local = chassis.ApplyInverse(*target - ToVec(muzzle->world.translate));
        std::optional<Aim> aim;
        if (d.turret) {
            aim = npcdrive::TrackTurret(d.aim, local, d.config->turret, delta);
            PoseTurret(*d.turret, chassis, d.aim.at);
        } else {
            aim = gunner::AimInArc(local, gun.config.arc);
            if (aim && AimHullGuns(d, ref, gun, chassis, *aim, delta) && !gunner::OnTarget(d.hullAim.at, *aim)) aim.reset();
        }
        const Vec3 from = ToVec(muzzle->world.translate);
        if (!aim || (*target - from).Length() > kShootRange || gunfire::Pick(ref.GetParentCell(), from, *target, false) ||
            AllyInFire(rider, n.crew, from, *target)) n.burst = -npcdrive::kRaiderAimSeconds;
        else if ((fires = npcdrive::InBurst(n.burst, index, delta, true))) {
            static std::minstd_rand random{std::random_device{}()};
            std::uniform_real_distribution<float> stray(-gunner::kSpread, gunner::kSpread);
            if (FireGun(d, rider, ref, gun, *muzzle, AimDirection(chassis, {aim->yaw + stray(random), aim->pitch + stray(random)})))
                spdlog::debug("vehicles: {:08X} fired onboard {:08X} on {:08X}", rider.GetFormID(), gun.form->GetFormID(), ref.GetFormID());
        }
        if (n.guest && n.burst >= npcdrive::kBurstSeconds) n.burst = -npcdrive::kGuestRestSeconds;
    }
    if (FireLoopOn(fires, power.sinceShot, d.shotInterval)) SpinBarrels(d, ref, gun, delta);
    else StopFireLoop(d);
}

#include "NpcFlight.inl"

std::uint32_t PlaceGangRef(std::uint32_t local, RE::PlayerCharacter& player, Vec3 at, float heading, const char* plugin = "B21_Vehicles.esp");
#include "NpcBoat.inl"

// Whom one ordered into a vehicle shoots at: the player's nearest enemy their gun reaches, as a door gunner. Not with the
// player hiding from them, nor next to anyone of the player's.
RE::ObjectRefHandle OrderedFoe(const NpcDrive& n, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 shoulder)
{
    constexpr float kClearOfBlast = 500.0F;
    if (player.IsSneaking() && !player.IsInCombat()) return {};
    const auto* muzzle = n.gun ? MuzzleOf(n.d, ref, *n.gun) : nullptr;
    if (!muzzle && !(passengerGuns && RiderPistol(*n.d.config))) return {};
    static const Drive nobody;
    auto friends = FindCompanions(nobody, player);
    friends.push_back(&player);
    const Vec3 from = muzzle ? ToVec(muzzle->world.translate) : shoulder;
    return NearestEnemy(player, ref, from, kShootRange, [&](Vec3 at) {
        if (!muzzle) return true;
        if (std::ranges::any_of(friends, [&](RE::Actor* actor) { return (ToVec(actor->data.location) - at).Length() < kClearOfBlast; })) return false;
        const Vec3 local = chassis.ApplyInverse(at - from);
        const float pitch = AimAngles(local).pitch;
        return n.d.turret ? TurretPitch(pitch, n.d.config->turret) == pitch : gunner::AimInArc(local, n.gun->config.arc).has_value();
    });
}

enum class NpcEnd { kRides, kLeaves, kGetsOff };

bool NightDrive()
{
    const auto* calendar = RE::Calendar::GetSingleton();
    const auto* sky = RE::Sky::GetSingleton();
    const auto* climate = sky ? sky->currentClimate : nullptr;
    if (!calendar || !calendar->gameHour) return false;
    const float hour = calendar->gameHour->GetValue();
    return climate ? npcdrive::AfterDark(hour, climate->sunriseBegin, climate->sunriseEnd, climate->sunsetBegin, climate->sunsetEnd)
                   : hour < 7 || hour >= 19;
}

// One frame of `n`'s drive, the `index`th of `riders`.
NpcEnd NpcFrame(NpcDrive& n, RE::PlayerCharacter& player, float delta, std::size_t index, std::size_t riders)
{
    auto& d = n.d;
    const auto ref = d.handle.get();
    const auto rider = ActorOf(n.rider);
    if (!ref || ref->IsDeleted() || ref->IsDisabled()) return NpcEnd::kLeaves;
    auto* root = ref->Get3D();
    auto* cell = ref->GetParentCell();
    if (!root || !cell) return NpcEnd::kLeaves;
    // Releasing the pilot parks the chassis, even in midair. Hand it to the wreck simulation first.
    const bool lost = rider && (rider->IsDead(true) || rider->IsDeleted());
    // Not left to StepColumn: a gunner may have the wheel before it looks.
    if (n.onLine && (lost || Destroyed(*ref))) columnLost.push_back(ref->GetFormID());
    if (n.crew && d.config->rotor && (lost || Destroyed(*ref))) LetFall(*ref, d.haveVelocity ? d.lastVelocity : Vec3{}, lost);
    if (Destroyed(*ref)) {
        // Leaving deletes this drive. The persistent trunk keeps the result even if the wreck is searched later.
        if (npcdrive::DropsFuel(*d.config, Roll())) {
            if (auto* item = fuel::RefillItem(*d.config)) {
                if (!ref->inventoryList) ref->CreateInventoryList(nullptr);
                ref->AddObjectToContainer(item, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
                spdlog::info("vehicles: NPC wreck {:08X} salvaged fuel {:08X}", ref->GetFormID(), item->GetFormID());
            }
        }
        return d.config->boat ? NpcEnd::kGetsOff : NpcEnd::kLeaves;
    }
    if (d.config->boat && (!rider || lost) && TakeHelm(n)) return NpcEnd::kRides;
    if (!rider || lost || !rider->Get3D()) return NpcEnd::kLeaves;
    if (d.built && (cell->GetbhkWorld() != d.built->world.get() || root != d.built->collision->sceneObject || !LiveChassis(*d.built))) Unbuild(d, n.slot);
    if (!d.built && !d.unbuildable) {
        // A new 3D (reloaded) has its own group again.
        RE::bhkWorld::SetCollisionGroup(root, n.group, true, true);
        d.built = BuildVehicle(*d.config, *ref, d.unbuildable);
    }
    if (!d.built) return d.unbuildable ? NpcEnd::kGetsOff : NpcEnd::kRides;
    auto& b = *d.built;
    const auto& body = BodyOf(b);
    const auto frame = FrameOf(body);
    const Basis chassis = frame.rotation;
    const Vec3 origin = b.refOrigin + (frame.translation - b.bodyOrigin) * kHavokToGame;
    RejoinBody(b, *d.config, *root, chassis, origin);
    const auto& moving = MotionOf(b.np, body)->linearVelocity;
    const Vec3 velocity{moving.x, moving.y, moving.z};
    d.felt = chassis.ApplyInverse(d.seatAcceleration.Sample(velocity, FrameStepTime()));
    const float speedKmh = velocity.Length() * 3.6F;
    const float alongKmh = Dot(velocity, chassis.c1) * 3.6F;
    Crash(d, *ref, velocity, delta);
    // A crash's last health frees the chassis body at once (the wreck swap); the next frame takes the wreck's way out.
    if (Destroyed(*ref)) return NpcEnd::kRides;
    d.lastVelocity = velocity;
    d.haveVelocity = true;

    npcdrive::Controls controls;
    // No one to ride after: it brakes to a stop and waits there.
    controls.throttle = alongKmh > npcdrive::kCreepKmh ? -1.0F : 0.0F;
    auto* target = n.follows || n.reserveLeft > 0 ? nullptr : n.guest ? GuestTarget(n, *rider, player, origin, delta) : NpcTarget(*rider, player, origin);
    if (n.crew && target && (ToVec(target->data.location) - n.post).Length() > npcdrive::kCrewReach) target = nullptr;
    const bool chasing = target == &player && drive && !drive->standing;
    std::optional<Vec3> shot;
    bool sight = false;
    if (target) {
        // In first person the hidden body can have its bounds at the world origin, even on foot.
        shot = chasing || (target == &player && FirstPerson()) ? ToVec(player.data.location) + kUp * (chasing ? kShoulderOverSeat : 60.0F) : BodyMiddle(*target);
        const Vec3 shoulder = origin + chassis.Apply(d.seat) + chassis.c2 * kShoulderOverSeat;
        sight = (*shot - shoulder).Length() < kShootRange && !gunfire::Pick(cell, shoulder, *shot, false);
    }
    if (n.onLine) {
        if (sight && column::Noticed((*shot - origin).Length(), player.IsSneaking())) columnRoused = true;
        target = nullptr;
        shot.reset();
        sight = false;
    }
    if (n.ordered) {
        const Vec3 shoulder = origin + chassis.Apply(d.seat) + chassis.c2 * kShoulderOverSeat;
        if ((n.foeLook -= delta) <= 0) {
            n.foeLook = kGangScanSeconds;
            n.foe = OrderedFoe(n, player, *ref, chassis, shoulder);
        }
        if (const auto foe = ActorOf(n.foe); foe && !foe->IsDead(true)) {
            shot = BodyMiddle(*foe);
            sight = !n.gun && passengerGuns && !gunfire::Pick(cell, shoulder, *shot, false);
        }
    }
    const float health = healthOn && !n.follows ? HealthFraction(ObjectHealth(*ref), d.config->health) : 1.0F;
    if (n.guest && health <= n.reported - 0.1F) {
        n.reported = health;
        spdlog::info("vehicles: {:08X} {} is down to {:.0f}% health", ref->GetFormID(), d.config->editorId, health * 100.0F);
    }
    if (n.Raider() && !n.onLine && !d.config->boat && !n.abandon && health <= kAbandonHealth) {
        n.abandon = Roll() < 0.5F;
        spdlog::debug("vehicles: {:08X} low vehicle health, leaving {:08X}: {}", rider->GetFormID(), ref->GetFormID(), *n.abandon);
    }
    const auto situation = [&](Vec3 at) {
        return npcdrive::Situation{origin, Unit(npcdrive::Level(chassis.c1)), alongKmh, d.config->physics.topSpeedKmh, at, n.targetVelocity, index, riders,
            Feel(*cell, *ref, chassis, origin, npcdrive::FeelerLength(speedKmh), n.onLine), n.gun.has_value()};
    };
    const bool flying = n.crew && d.config->rotor;
    if (flying) {
        FlyNpcRotor(n, *ref, chassis, origin, velocity, shot, delta);
    } else if (d.config->boat) {
        const auto keys = SteerBoat(n, *cell, *ref, chassis, origin, alongKmh, shot, sight, delta);
        if (!keys) return NpcEnd::kGetsOff;
        controls = *keys;
    } else if (n.delivery) {
        auto s = situation(n.post);
        s.follows = s.delivery = true;
        if (!Coordinate(n, *cell, *ref, s, delta) || npcdrive::GivesUp(n.brain)) return NpcEnd::kGetsOff;
        controls = npcdrive::Step(n.brain, s, delta);
        if (npcdrive::Level(n.post - origin).Length() < npcdrive::kFollowArrive) {
            controls.hold = true;
            if (speedKmh < kParkedKmh) return NpcEnd::kGetsOff;
        }
    } else if (n.onLine) {
        auto s = situation(n.post);
        s.follows = s.delivery = true;
        s.deliveryKmh = n.lineKmh;
        if (!Coordinate(n, *cell, *ref, s, delta)) return NpcEnd::kGetsOff;
        controls = npcdrive::Step(n.brain, s, delta);
        controls.hold |= npcdrive::Level(n.post - origin).Length() < npcdrive::kFollowArrive;
        if (npcdrive::GivesUp(n.brain)) {
            columnStuck = true;
            controls = {0, 0, true};
        }
    } else if (n.follows) {
        // The player, or the vehicle they ride.
        const bool riding = LeaderRides(n.ordered);
        const auto vehicle = riding ? drive->handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
        RE::TESObjectREFR& lead = vehicle ? *vehicle : static_cast<RE::TESObjectREFR&>(player);
        const Vec3 at = ToVec(lead.data.location);
        if (!SameSpace(cell, lead.GetParentCell()) || (at - origin).Length() > kTeamLeftBehind) return NpcEnd::kGetsOff;
        TrackTarget(n, at, delta);
        const bool told = ToldToDrive(*rider);
        if (riding || !n.ordered) n.parked = false;
        if (told && n.parked) {
            n.brain = {};
            controls.hold = true;
        } else if (told) {
            auto s = situation(at);
            s.follows = true;
            s.skidSteer = d.config->skidSteer;
            s.parking = !riding;
            s.targetForward = RotateZ(-lead.data.angle.z).Apply(kForward);
            if (!Coordinate(n, *cell, *ref, s, delta)) return NpcEnd::kGetsOff;
            controls = npcdrive::Step(n.brain, s, delta);
            if (npcdrive::GivesUp(n.brain)) return NpcEnd::kGetsOff;
        }
        // Told to stop driving, it gets off where it stops; with the player off their vehicle, once stopped near them.
        // One ordered into it stays in instead.
        if ((!told || (!riding && (at - origin).Length() < kParkReach)) && std::abs(alongKmh) < kParkedKmh) {
            if (!told || !n.ordered) return NpcEnd::kGetsOff;
            n.parked = true;
        }
    } else if (n.abandon.value_or(false)) {
        if (speedKmh < kIdleBrakeKmh) return NpcEnd::kGetsOff;
    } else if (target) {
        const auto vehicle = chasing ? drive->handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
        const Vec3 at = ToVec(vehicle ? vehicle->data.location : target->data.location);
        TrackTarget(n, at, delta);
        auto s = situation(at);
        if (n.retreatLeft < 0 && tacticsAllowed && health <= gang::kRetreatHealth && (at - origin).Length() < npcdrive::kAttackEnter) {
            n.retreatLeft = gang::kRetreatSeconds;
            n.lookIn = 0;
            spdlog::debug("vehicles: {:08X} breaking contact at {:.0f}% health", ref->GetFormID(), health * 100.0F);
        }
        if (n.retreatLeft > 0) {
            s.retreat = tacticsAllowed && (at - origin).Length() < npcdrive::kAttackLeave;
            n.retreatLeft = s.retreat ? std::max(0.0F, n.retreatLeft - delta) : 0.0F;
        }
        s.crew = n.crew;
        s.skidSteer = d.config->skidSteer;
        s.vehicle = chasing;
        s.sight = sight && (n.gun || RiderPistol(*d.config));
        if (chasing) {
            if (drive->haveVelocity) s.targetVelocity = drive->lastVelocity * kHavokToGame;
            n.ram = {};
        } else if (n.Raider()) {
            s.ram = RamTarget(n, player, origin, n.rammed && !n.brain.ramming, delta);
        }
        n.rammed = n.brain.ramming;
        if (!Coordinate(n, *cell, *ref, s, delta)) return NpcEnd::kGetsOff;
        controls = npcdrive::Step(n.brain, s, delta);
        if (n.Raider() && npcdrive::GivesUp(n.brain) && speedKmh < kIdleBrakeKmh) {
            spdlog::debug("vehicles: {:08X} stuck after {} attempts, continuing on foot", ref->GetFormID(), n.brain.reverses);
            return NpcEnd::kGetsOff;
        }
    } else {
        if (n.crew || n.reserveLeft > 0) {
            n.brain = {};
            controls.hold = true;
        }
        n.lastTarget.reset();
        n.road = {};
        n.lookIn = n.singleFileLeft = 0;
    }
    if (!flying) {
        d.keys.stickX = controls.steer;
        d.keys.stickY = controls.throttle;
        d.keys.handbrake = n.abandon.value_or(false) || controls.hold;
        StepSteer(d.steer, d.steerRate, controls.steer, d.config->physics.steerSeconds, delta);
        const float pedal = -controls.throttle;
        b.objects->status.positionX = SteeringInputFor(d.steer, d.config->physics);
        b.objects->status.positionY = LimitedPedal(pedal, alongKmh, d.config->physics.topSpeedKmh);
        b.objects->status.handbrakeButtonPressed = Handbrake(d.keys.handbrake, pedal, speedKmh);
        for (std::size_t i = 0; i < d.config->wheels.size() && i < havok::kMaxWheels; ++i) b.objects->torqueRatios[i] = DriveShare(*d.config, i, speedKmh);
        if (d.config->skidSteer || vats::LostTracks(b.objects->ref)) DriveTracks(d, b, chassis, pedal, alongKmh, speedKmh, d.config->physics.topSpeedKmh);
        b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);
        b.objects->aerodynamics.extraGravityws = havok::V(ExtraGravity(d.config->physics.extraGravity, chassis, OnWheels(b)));
        Shift(d, b, chassis, b.objects->status.positionY, speedKmh, delta, root);
        RollAssist(b, d, chassis, delta);
        if (n.Raider()) RamActors(d, b, *rider, chassis, origin, velocity, delta);
        if (d.config->boat) {
            InWater(d, b, player, *ref, chassis, origin, speedKmh, false, delta);
            Sail(d, b, *ref, chassis, origin, Analog(d.keys), delta, *d.config->boat);
        }
        UpdatePropeller(d, b, delta);
    }
    UpdateAudio(d, *ref, b, speedKmh, alongKmh, delta);
    ExhaustSmoke(d, *ref);
    if (!flying) Skid(d, *ref, b, speedKmh, delta);
    if (d.assets->headlight) {
        const bool on = NightDrive();
        SetHeadlights(d, on, root);
        if (on) MoveHeadlight(*ref, *d.config, *d.assets, chassis, origin);
    }
    b.np->ActivateBody(BodyId(b.body));
    ref->SetLocationOnReference(ToNi(origin));
    ref->SetAngleOnReference({0, 0, Heading(chassis.c1)});
    FollowCells(*ref, d.grid, origin);
    UpdateWheels(b, chassis, *d.config);
    if (d.config->skidSteer) UpdateTracks(d, b, chassis, velocity, BodySpin(b), delta);
    TurnSwingGear(d, b);
    if (b.lean) LeanBody(d, b, *root, BodyLean(d.felt.x), delta);
    // The rider on the seat as this frame draws the chassis, as Place puts the player.
    const Basis drawn = FromNi(root->world.rotate);
    const float heading = Heading(drawn.c1) + d.headingOffset;
    rider->SetPosition(ToNi(ToVec(root->world.translate) + drawn.Apply(Carried(d, d.seat))), true);
    rider->SetHeading(heading);
    HoldRider(*rider);
    RestrainRider(*rider);
    KeepIdle(*rider, n.idle, n.idleWait, delta);
    // A restrained actor's 3D does not take its heading.
    if (auto* shown = rider->Get3D()) {
        shown->local.rotate = ToNi(Stood(heading, 0));
        if (d.config->hideDriver) shown->SetAppCulled(true);
        UpdateNode(shown);
    }
    const Basis leaned = Compose(drawn, Carriage(d));
    const bool fire = RiderGunUp(n, *rider, shot, sight, leaned, ToVec(root->world.translate), index, delta);
    PoseRider(d, *rider, leaned, delta, n.slot);
    if (auto* shown = rider->Get3D()) UpdateNode(shown);
    // The pistol is in the posed hand now, so its shot leaves this frame's muzzle.
    if (d.gunAim) ridegun::Trigger(*rider, fire);
    NpcGunFires(n, *rider, shot, *ref, drawn, index, delta);
    if (flying) CarryNpcDoorCrew(n, player, *ref, drawn, ToVec(root->world.translate), shot, delta);
    if (d.config->boat || n.ordered) CarryGunners(d, player, *ref, drawn, ToVec(root->world.translate), delta, shot, n.ordered);
    CarryPassengers(d, player, *ref, drawn, ToVec(root->world.translate), delta, n.ordered ? nullptr : &shot);
    return NpcEnd::kRides;
}

void FitSpawnedVehicle(RE::TESObjectREFR& vehicle, const Config& config)
{
    std::vector<std::string> ids;
    const std::vector<const char*> slots = config.boat ? std::vector{"armor", "bow_gun", "stern_gun", "port_gun", "starboard_gun"} : std::vector{"engine", "armor", "wheels", "suspension", "saddlebags"};
    for (const auto* slot : slots) {
        // A raider boat always looks the part; only its stern gun is left to chance.
        if ((config.boat ? slot == std::string_view("stern_gun") : !ids.empty()) && Roll() < 0.5F) continue;
        auto choices = mods::Choices(mods::All(), slot, config);
        if (config.rotor) std::erase_if(choices, [](const auto* mod) { return mod->damage >= 1.0F; });
        // Missiles would kill a player of the level raiders start at.
        if (config.boat) std::erase_if(choices, [](const auto* mod) { return !mod->gunners.empty() && !mod->id.ends_with("_m2"); });
        if (choices.empty()) continue;
        const auto index = std::min(choices.size() - 1, static_cast<std::size_t>(Roll() * static_cast<float>(choices.size())));
        ids.push_back(choices[index]->id);
        spdlog::debug("vehicles: {} {:08X} spawned with {}", config.editorId, vehicle.GetFormID(), ids.back());
    }
    if (!ids.empty()) mods::Set(vehicle, std::move(ids));
}

// Keep the reference after its cell unloads so it can still be removed. Leveled actors roll at the player's level.
std::uint32_t PlaceGangRef(std::uint32_t local, RE::PlayerCharacter& player, Vec3 at, float heading, const char* plugin)
{
    auto* base = fusionframework::forms::LookupForm<RE::TESBoundObject>(local, plugin);
    auto* cell = player.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!base || !cell || !data) return 0;
    RE::INSTANCE_FILTER filter{};
    filter.levelOverride = static_cast<std::uint32_t>(player.GetLevel());
    RE::NEW_REFR_DATA create;
    create.location = ToNi(at);
    create.direction = {0, 0, heading};
    create.object = base;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    if (base->Is(RE::ENUM_FORM_ID::kNPC_)) create.instanceFilter = &filter;
    create.clearStillLoadingFlag = true;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (placed && base->Is(RE::ENUM_FORM_ID::kFURN))
        if (const auto* config = ConfigOf(placed.get())) FitSpawnedVehicle(*placed, *config);
    return placed ? placed->GetFormID() : 0;
}

std::uint32_t GangVehicle(int index, int count) { return gang::OnMonowheel(index, count) ? kGangMonowheel : kGangMotorcycle; }

void PlaceGangMember(RE::PlayerCharacter& player, int index, int count, Vec3 at, float heading)
{
    const auto vehicle = GangVehicle(index, count);
    GangMember m;
    m.reserve = count >= 3 && index == count - 2;
    m.bike = PlaceGangRef(vehicle, player, at, heading);
    m.rider = PlaceGangRef(kGangRider, player, at - RotateZ(-heading).Apply(kRight * kGangBesideBike), heading);
    spdlog::info("vehicles: gang rider {:08X} on {} {:08X} at {:.0f} {:.0f} {:.0f}", m.rider, vehicle == kGangMonowheel ? "monowheel" : "motorcycle", m.bike, at.x, at.y, at.z);
    gangMembers.push_back(m);
}

// The reference of a member while it is still ours to remove: not deleted, nor its ID another's.
RE::Actor* GangRider(const GangMember& m)
{
    static auto* faction = fusionframework::forms::LookupForm<RE::TESFaction>(kGangFaction, "B21_Vehicles.esp");
    auto* rider = m.rider && faction ? RE::TESForm::GetFormByID<RE::Actor>(m.rider) : nullptr;
    return rider && !rider->IsDeleted() && rider->IsInFaction(faction) ? rider : nullptr;
}

bool IsGangVehicle(const RE::TESBoundObject* base)
{
    static const std::array vehicles{fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangMotorcycle, "B21_Vehicles.esp"),
        fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangMonowheel, "B21_Vehicles.esp"),
        fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangTruck, "B21_Vehicles.esp"),
        fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangPickup, "B21_Vehicles.esp")};
    return base && std::ranges::contains(vehicles, base);
}

// Once the player has driven the bike, or left something in its trunk, it is theirs.
RE::TESObjectREFR* GangBike(const GangMember& m)
{
    auto* bike = m.bike ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.bike) : nullptr;
    if (!bike || bike->IsDeleted() || (!IsGangVehicle(bike->GetObjectReference()) && !IsRaiderBoat(bike->GetObjectReference())) || owned::Owns(*bike)) return nullptr;
    return bike->inventoryList && !bike->inventoryList->data.empty() ? nullptr : bike;
}

bool InSettlement(const RE::BGSLocation* location)
{
    // LocTypeWorkshop and LocTypeSettlement.
    static const std::array keywords{fusionframework::forms::LookupForm<RE::BGSKeyword>(0x0234F1, "Fallout4.esm"),
        fusionframework::forms::LookupForm<RE::BGSKeyword>(0x022611, "Fallout4.esm")};
    for (; location; location = location->parentLoc)
        for (const auto* keyword : keywords)
            if (keyword && location->HasKeyword(keyword, nullptr)) return true;
    return false;
}

gang::Moment MomentOf(RE::PlayerCharacter& player)
{
    constexpr std::uint32_t kCommonwealth = 0x00003C;
    static const auto* world = fusionframework::forms::LoadedFile("fusion-world-fo4-private.esl");
    auto* cell = player.GetParentCell();
    // Between the installed worlds Fusion World shows its own exteriors, on land and at sea.
    const bool country = world && cell && cell->worldSpace && cell->worldSpace->GetFile(0) == world && ConnectedFlight(player);
    const auto ground = country && cell->HasWater() ? GroundTop(*cell, ToVec(player.data.location)) : std::nullopt;
    const bool afloat = ground && *ground < cell->GetExteriorWaterHeight() - 300.0F;
    const auto* config = drive ? drive->config : nullptr;
    return {.commonwealth = cell && !cell->IsInterior() && cell->worldSpace && cell->worldSpace->GetFormID() == kCommonwealth,
        .wastes = country && !afloat,
        .atlantic = afloat,
        .settlement = InSettlement(player.GetCurrentLocation()),
        .combat = player.IsInCombat(),
        .talking = player.GetCurrentScene() || fusionui::fo4::menurefs::IsOpen<RE::DialogueMenu>(),
        .grounded = !config || !(config->plane || config->rotor || config->boat || config->airship),
        .afloat = config && config->boat,
        .level = static_cast<int>(player.GetLevel())};
}

// One try at a place for `count` bikes abreast, facing the player: open, dry, level ground out of the player's sight and of
// any settlement. Empty when the place rolled will not do; the next scan rolls another.
std::vector<Vec3> GangPlaces(RE::PlayerCharacter& player, int count, float& heading, std::optional<Vec3> edge = {})
{
    auto* cell = player.GetParentCell();
    if (!cell || !cell->worldSpace) return {};
    const Vec3 here = ToVec(player.data.location);
    const Vec3 out = edge ? Unit(*edge - here) : RotateZ(Roll() * 2.0F * kPi).Apply(kForward);
    heading = Heading(out * -1.0F);
    const Basis yaw = RotateZ(-heading);
    const Vec3 middle = edge ? *edge : here + out * (gang::kStartNear + (gang::kStartFar - gang::kStartNear) * Roll());
    const Vec3 eye = gunfire::CameraPoint(0.0F), view = gunfire::CameraPoint(1.0F) - eye;
    std::vector<Vec3> places;
    for (int i = 0; i < count; ++i) {
        const auto* vehicle = fusionframework::forms::LookupForm<RE::TESBoundObject>(GangVehicle(i, count), "B21_Vehicles.esp");
        if (!vehicle) return {};
        const Box box = BoundsOf(*vehicle);
        Vec3 at = middle + yaw.Apply(kRight * ((static_cast<float>(i) - 0.5F * static_cast<float>(count - 1)) * gang::kApart));
        if (edge && (ExteriorCell(at) != ExteriorCell(here) || Dot(view, at - eye) >= 0)) return {};
        if (!OverLoadedGround(*cell, at) || InSettlement(cell->worldSpace->cellMap.find(ExteriorCellKey(at))->second->GetLocation())) return {};
        // The first thing under the sky has to be the ground: no roof, tree or bridge over it.
        constexpr float kOpen = 60.0F;
        const Vec3 top = at + kUp * gang::kMostClimb, bottom = at - kUp * gang::kMostClimb;
        const auto land = gunfire::PickGround(cell, top, bottom), first = gunfire::Pick(cell, top, bottom);
        if (!land || !first || (*land - *first) * 2.0F * gang::kMostClimb > kOpen) return {};
        at = top + (bottom - top) * *first;
        const auto place = PlaceOn(box, GroundUnder(cell, at, yaw), {});
        if (!place) return {};
        at = at + place->origin;
        if (!BoxClear(*cell, box, {at, yaw}) || WaterSurface(*cell, at, box.max.z + 1000.0F, 0.0F)) return {};
        const Vec3 rider = at + kUp * 100.0F;
        if (!gang::OutOfView(view, rider - eye) && !gunfire::Pick(cell, eye, rider)) return {};
        if (edge) {
            const auto config = configs.find(vehicle);
            const Vec3 beside = at - yaw.c0 * kGangBesideBike;
            if (config == configs.end() || !npcdrive::Rideable(config->second) || ExteriorCell(beside) != ExteriorCell(here) ||
                Dot(view, rider - eye) >= 0 || Dot(view, beside + kUp * 120.0F - eye) >= 0) return {};
            constexpr Box kRider{{-30, -30, 0}, {30, 30, 180}};
            bool wet = false;
            const auto floor = RoadFloor(*cell, config->second, box, wet);
            const auto ground = floor(beside);
            if (!ground || std::abs(*ground - at.z) > 45.0F || !BoxClear(*cell, kRider, {beside, yaw})) return {};
            const auto blocked = [&](Vec3 from, Vec3 to) { return gunfire::Pick(cell, from, to, false); };
            if (!npcdrive::RoadClear(at, here, (box.max.x - box.min.x) * 0.5F, blocked, floor, (here - at).Length())) return {};
        }
        places.push_back(at);
    }
    return places;
}

void RemoveMember(RE::Actor* rider, RE::TESObjectREFR* bike)
{
    for (std::size_t i = npcDrives.size(); rider && i-- > 0;) {
        if (npcDrives[i].rider != rider->GetHandle() && !Rides(npcDrives[i].d, rider->GetHandle())) continue;
        ReleaseNpc(npcDrives[i], false, false);
        npcDrives.erase(npcDrives.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (rider) Remove(rider->GetHandle());
    if (bike) Remove(bike->GetHandle());
}

void RemoveGang()
{
    for (const auto& m : gangMembers) RemoveMember(GangRider(m), GangBike(m));
    gangMembers.clear();
}

// Riders get back on their own bike (after a load, or once the setting is on again), and what the player has left behind
// goes.
void TendGang(RE::PlayerCharacter& player)
{
    const auto near = [&](const RE::TESObjectREFR* ref) {
        return ref && SameSpace(ref->GetParentCell(), player.GetParentCell()) && ref->data.location.GetDistance(player.data.location) < gang::kLeftBehind;
    };
    std::erase_if(gangMembers, [&](GangMember& m) {
        auto* rider = GangRider(m);
        auto* bike = GangBike(m);
        if (!rider) m.rider = 0;
        if (!bike) m.bike = 0;
        if (!rider && !bike) return true;
        if (gang::Left(m.away, near(rider) || near(bike), kGangScanSeconds)) {
            spdlog::info("vehicles: gang rider {:08X} and vehicle {:08X} left behind, removed", m.rider, m.bike);
            RemoveMember(rider, bike);
            return true;
        }
        const auto* config = bike ? ConfigOf(bike) : nullptr;
        if (!raiderBikers || !rider || !bike || rider->IsDead(true) || !rider->Get3D() || !rider->GetParentCell() || onFoot.contains(m.rider) ||
            NpcRides(rider->GetHandle()) || bike->data.location.GetDistance(rider->data.location) > (config && config->boat ? config->boat->halfLength + kBoatBoardReach : kBoardReach))
            return false;
        const auto slot = FreeNpcSlot();
        const auto crewed = std::ranges::find_if(npcDrives, [&](const NpcDrive& n) { return n.Raider() && n.d.handle == bike->GetHandle(); });
        if (slot && crewed != npcDrives.end()) JoinCrew(*crewed, *rider, *slot);
        else if (slot && FreeForNpc(*bike, false, true))
            if (auto n = BoardNpc(*rider, *bike, *slot)) {
                if (std::exchange(m.reserve, false) && gang::MayManeuver(MomentOf(player))) n->reserveLeft = gang::kReserveSeconds;
                npcDrives.push_back(std::move(*n));
            }
        return false;
    });
}

#include "RaiderFlares.inl"

// A borrowed vehicle and an ordinary raider never enter the gang's persistent cleanup list.
void BoardRaiders(RE::PlayerCharacter& player)
{
    auto* raiders = RaiderFaction();
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    const auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || !raiders || !person || player.GetParentCell()->IsInterior() || !FreeNpcSlot()) return;
    for (const auto& handle : lists->highActorHandles) {
        const auto rider = handle.get();
        if (!rider || rider->IsDisabled() || rider->IsDeleted() || !rider->Get3D() || !rider->IsInCombat() ||
            RE::ACTOR_LIFE_STATE(rider->lifeState) != RE::ACTOR_LIFE_STATE::kAlive || rider->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal ||
            !rider->race || !rider->race->HasKeyword(person) || !rider->IsInFaction(raiders) || rider->GetCurrentScene() ||
            onFoot.contains(rider->GetFormID()) || NpcRides(rider->GetHandle()) || (drive && Rides(*drive, rider->GetHandle())) ||
            !NpcTarget(*rider, player, ToVec(rider->data.location))) continue;
        const auto slot = FreeNpcSlot();
        if (!slot) return;
        if (const auto vehicle = FreeVehicleNear(*rider)) {
            if (auto n = BoardNpc(*rider, *vehicle, *slot)) npcDrives.push_back(std::move(*n));
        } else if (raiderFlares && FreeNpcSlot(*slot + 1)) TryRaiderFlare(player, *rider);
    }
}

#include "GunnerPlaza.inl"

// A guest crew's place at the wheel, taken again when its cell loads anew.
void TendGuests(RE::PlayerCharacter& player)
{
    std::erase_if(guestCrews, [&](const GuestCrew& g) {
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(g.vehicle);
        auto* driver = RE::TESForm::GetFormByID<RE::Actor>(g.driver);
        if (!vehicle || !driver || vehicle->IsDeleted() || driver->IsDeleted() || Destroyed(*vehicle) || driver->IsDead(true) || owned::Owns(*vehicle)) return true;
        if (!vehicle->Get3D() || !driver->Get3D() || !driver->currentProcess || NpcDriven(*vehicle) || NpcRides(driver->GetHandle()) ||
            (drive && drive->handle == vehicle->GetHandle()) || !SameSpace(vehicle->GetParentCell(), player.GetParentCell())) return false;
        const auto slot = FreeNpcSlot();
        if (!slot) return false;
        if (auto n = BoardNpc(*driver, *vehicle, *slot, true)) {
            n->guest = true;
            n->post = ToVec(vehicle->data.location);
            npcDrives.push_back(std::move(*n));
        }
        return false;
    });
}

bool MayCrew(std::uint32_t base)
{
    const auto* furniture = RE::TESForm::GetFormByID<RE::TESFurniture>(base);
    const auto* config = furniture ? VehicleConfig(*furniture) : nullptr;
    // shortcut: ground vehicles; an aircraft needs its door gunners placed as well, add them when a battle wants one.
    return config && healthOn && raiderBikers && !config->rotor && PlazaVehicleLoaded(config->key) && FreeNpcSlot();
}

bool SendCrew(std::uint32_t vehicle, std::uint32_t driver, const char* paint)
{
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(vehicle);
    const auto* config = ref ? ConfigOf(ref) : nullptr;
    if (!config || !MayCrew(ref->GetObjectReference()->GetFormID()) || !RE::TESForm::GetFormByID<RE::Actor>(driver)) return false;
    if (paint)
        if (const auto coat = std::ranges::find(config->paints, std::string_view(paint), &Paint::name); coat != config->paints.end())
            garage::SetPaint(*ref, static_cast<std::size_t>(coat - config->paints.begin()));
    guestCrews.push_back({vehicle, driver, {}});
    return true;
}

void CrewFoes(std::uint32_t vehicle, const std::uint32_t* actors, std::uint32_t count)
{
    if (const auto crew = std::ranges::find(guestCrews, vehicle, &GuestCrew::vehicle); crew != guestCrews.end()) crew->foes.assign(actors, actors + count);
}

void DismissCrew(std::uint32_t vehicle)
{
    std::erase_if(guestCrews, [&](const GuestCrew& g) { return g.vehicle == vehicle; });
    std::erase_if(npcDrives, [&](NpcDrive& n) {
        const auto ref = n.guest ? n.d.handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (!ref || ref->GetFormID() != vehicle) return false;
        ReleaseNpc(n, false, false);
        return true;
    });
}
#include "RaiderColumn.inl"
#include "CampBikes.inl"

// Every kGangScanSeconds. Off, only what is still about is looked after, until the player leaves it behind.
void ScanGang(RE::PlayerCharacter& player)
{
    const std::scoped_lock guard(gangLock);
    TendPlaza(player);
    static auto* test = fusionframework::forms::LookupForm<RE::TESGlobal>(kGangTest, "B21_Vehicles.esp");
    if (std::exchange(columnLeft, false)) RemoveColumnLeft();
    if (!gangMembers.empty()) TendGang(player);
    if (test && test->value >= 1.0F) {
        const int count = std::min(static_cast<int>(test->value), static_cast<int>(pose::kSlots - pose::kNpcSlot));
        test->value = 0;
        if (!raiderBikers) return Notify(i18n::Text("Enable Raider encounters under Vehicles > Combat first.").c_str());
        const Basis yaw = RotateZ(-player.data.angle.z);
        for (int i = 0; i < count; ++i) {
            const float across = (static_cast<float>(i) - 0.5F * static_cast<float>(count - 1)) * gang::kApart;
            PlaceGangMember(player, i, count, ToVec(player.data.location) + yaw.Apply({across, kGangTestAhead, 0}), player.data.angle.z + kPi);
        }
        return;
    }
    if (test && test->value <= -1.0F) {
        const auto which = static_cast<std::size_t>(-test->value) - 1;
        test->value = 0;
        if (!raiderBikers) return Notify(i18n::Text("Enable Raider encounters under Vehicles > Combat first.").c_str());
        auto* cell = player.GetParentCell();
        const auto* base = RaiderBoat(which);
        const auto* config = base ? VehicleConfig(*base) : nullptr;
        if (!cell || cell->IsInterior() || !config || !config->boat) return;
        const float heading = player.data.angle.z + 0.5F * kPi;
        const Vec3 ahead = ToVec(player.data.location) + RotateZ(-player.data.angle.z).Apply(kForward * kGangTestSea);
        const auto at = NearestWater(*cell, BoundsOf(*base), *config->boat, ahead, RotateZ(-heading), kResetReach);
        if (!at) return Notify(i18n::Text("No open water nearby to move the boat to.").c_str());
        return PlaceGangBoat(player, *base, *at, heading);
    }
    TendRaiderFlare(player);
    if (!raiderBikers) return;
    VisitRaiderCamps(player);
    BoardRaiders(player);
    if (gangWait < 0.0F) gangWait = gang::WaitOf(Roll());
    const auto moment = gangMembers.empty() ? MomentOf(player) : gang::Moment{};
    const bool rides = gang::MayRideIn(moment), sails = gang::MaySailIn(moment);
    if (!gang::Due(gangWait, !gangMembers.empty(), rides || sails, kGangScanSeconds)) return;
    float heading = 0;
    const auto* boat = sails ? RaiderBoat(static_cast<std::size_t>(Roll() * static_cast<float>(kGangBoats.size()))) : nullptr;
    if (const auto at = boat ? GangBoatPlace(player, *boat, heading) : std::nullopt) {
        PlaceGangBoat(player, *boat, *at, heading);
        gangWait = -1.0F;
        return;
    }
    if (!rides) return;
    const auto places = GangPlaces(player, gang::SizeOf(Roll()), heading);
    const int count = static_cast<int>(places.size());
    for (int i = 0; i < count; ++i) PlaceGangMember(player, i, count, places[static_cast<std::size_t>(i)], heading);
    if (!places.empty()) gangWait = -1.0F;
}

void SaveGang(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(gangLock);
    if ((flareClock.wait > 0 || flareClock.quiet > 0) && serial->OpenRecord(kRaiderFlareRecord, 1)) serial->WriteRecordData(flareClock);
    if (plaza && serial->OpenRecord(kPlazaRecord, 1)) serial->WriteRecordData(*plaza);
    if (!visitedCamps.empty() && serial->OpenRecord(kCampRecord, 1))
        for (auto key : visitedCamps) serial->WriteRecordData(key);
    // A column out of the loaded save may still be about, too.
    if (raiderColumn.OnLine() || columnLeft) serial->OpenRecord(kColumnRecord, 1);
    if ((gangMembers.empty() && gangWait < 0.0F) || !serial->OpenRecord(kGangRecord, 1)) return;
    serial->WriteRecordData(gangWait);
    for (const auto& m : gangMembers) {
        serial->WriteRecordData(m.rider);
        serial->WriteRecordData(m.bike);
    }
}

bool LoadGang(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kGangRecord && type != kPlazaRecord && type != kCampRecord && type != kRaiderFlareRecord && type != kColumnRecord) return false;
    const std::scoped_lock guard(gangLock);
    if (type == kColumnRecord) {
        columnLeft = true;
        return true;
    }
    if (type == kRaiderFlareRecord) {
        gang::FlareClock saved;
        if (version == 1 && length == sizeof(saved) && serial->ReadRecordData(saved) == sizeof(saved) &&
            saved.wait >= 0 && saved.wait <= gang::kWaitShortest && saved.quiet >= 0 && saved.quiet <= gang::kEndFight) flareClock = saved;
        return true;
    }
    if (type == kCampRecord) {
        if (version != 1) return true;
        std::uint32_t key = 0;
        for (std::uint32_t i = 0; i < length / sizeof(key); ++i) {
            if (serial->ReadRecordData(key) != sizeof(key)) break;
            visitedCamps.insert(key);
        }
        return true;
    }
    if (type == kPlazaRecord) {
        PlazaCrew saved{};
        if (version == 1 && length == sizeof(saved) && serial->ReadRecordData(saved) == sizeof(saved)) {
            saved.driver = serial->ResolveFormID(saved.driver).value_or(0);
            saved.vehicle = serial->ResolveFormID(saved.vehicle).value_or(0);
            for (auto& id : saved.doors)
                if (id) id = serial->ResolveFormID(id).value_or(0);
            plaza = saved;
        }
        return true;
    }
    float wait{};
    if (version != 1 || length % 8 != 4 || serial->ReadRecordData(wait) != 4) return true;
    gangWait = std::isfinite(wait) ? wait : -1.0F;
    GangMember m;
    for (std::uint32_t i = 0; i < length / 8; ++i) {
        if (serial->ReadRecordData(m.rider) != 4 || serial->ReadRecordData(m.bike) != 4) break;
        gangMembers.push_back({serial->ResolveFormID(m.rider).value_or(0), serial->ResolveFormID(m.bike).value_or(0)});
    }
    return true;
}

void RevertGang()
{
    const std::scoped_lock guard(gangLock);
    plaza.reset();
    flareClock = {};
    raiderSignal.reset();
    visitedCamps.clear();
    gangMembers.clear();
    gangWait = -1.0F;
    raiderColumn = {};
    columnLeft = false;
}

// [Vehicles] bRaiderEncounters, main thread. Off, whoever is riding gets off beside their bike and fights on foot.
void SwitchRaiderBikers(bool on)
{
    raiderBikers = on;
    if (on) return ridegun::Install();
    for (auto& n : npcDrives)
        if (n.Raider()) ReleaseNpc(n, true);
    std::erase_if(npcDrives, [](const NpcDrive& n) { return n.Raider(); });
}

#include "TeamOrder.inl"

// Team members told to drive (B21_Teams' TEAM menu) take a vehicle while the player rides one they can follow (TeamDrives
// keeps them off the player's seats): the one they drove last, else the nearest free one. Off the player's vehicle,
// they park and get off (NpcFrame); those who got off while the player still rode wait for the next ride.
// shortcut: a member is put on the seat from up to kTeamBoardReach away, not walked there; give them a travel package
// if the jump shows.
void ScanTeam()
{
    if (!LeaderRides()) {
        teamOnFoot.clear();
        return;
    }
    const auto* teams = Teams();
    if (!FUSIONFRAMEWORK_API_HAS(teams, members) || !teams->enabled()) return;
    std::vector<B21Teams_Member> members(teams->members(nullptr, 0));
    members.resize(std::min<std::size_t>(members.size(), teams->members(members.data(), static_cast<std::uint32_t>(members.size()))));
    for (const auto& member : members) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
        if (!actor || actor->IsDead(true) || actor->IsDisabled() || !actor->Get3D() || !actor->GetParentCell() || teamOnFoot.contains(member.formID)) continue;
        if (NpcRides(actor->GetHandle()) || Rides(*drive, actor->GetHandle()) || !ToldToDrive(*actor)) continue;
        if (const auto order = TeamOrderOf(member.formID); order && order->active) continue;
        const auto slot = FreeNpcSlot();
        if (!slot) return;
        const auto vehicle = TeamVehicleFor(*actor);
        if (!vehicle) continue;
        if (auto n = BoardNpc(*actor, *vehicle, *slot)) {
            n->follows = true;
            teamVehicles[member.formID] = vehicle->GetHandle();
            npcDrives.push_back(std::move(*n));
        }
    }
}

// Main thread, every frame after the player's own drive.
void NpcDrives(RE::PlayerCharacter& player, float delta)
{
    if ((npcScan -= delta) <= 0) {
        npcScan = kGangScanSeconds;
        ScanGang(player);
        ScanOrders(player);
        ScanTeam();
        TendGuests(player);
        tacticsAllowed = !npcDrives.empty() && gang::MayManeuver(MomentOf(player));
    }
    StepColumn(player, delta);
    // Each kind counts its own places. A vehicle with a fixed gun gets the centre, the others take the sides.
    std::array<std::size_t, 2> counts{}, next{};
    bool tracking = false;
    for (auto& n : npcDrives) {
        if (n.reserveLeft > 0 && tacticsAllowed) {
            const bool needed = std::ranges::any_of(npcDrives, [](const NpcDrive& peer) {
                return peer.Raider() && (peer.retreatLeft > 0 || peer.abandon.value_or(false));
            });
            n.reserveLeft = needed ? 0.0F : std::max(0.0F, n.reserveLeft - delta);
            if (n.reserveLeft == 0) spdlog::debug("vehicles: gang reserve moving from slot {}", n.slot);
        }
        if (!n.Apart() && n.reserveLeft <= 0) ++counts[n.follows];
        if (!n.follows && !n.d.config->rotor) tracking = true;
    }
    const auto lead = std::ranges::find_if(npcDrives, [](const NpcDrive& n) { return n.Raider() && !n.onLine && n.reserveLeft <= 0 && n.gun; });
    const auto leadSlot = lead == npcDrives.end() ? pose::kSlots : lead->slot;
    if (leadSlot != pose::kSlots) ++next[false];
    const auto vehicle = LeaderRides() ? drive->handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
    if (!tracking || player.GetParentCell()->IsInterior() || (drive && !drive->standing && !vehicle)) gangTrail.points.clear();
    else if (!vehicle || (drive->built && OnWheels(*drive->built))) gangTrail.Record(ToVec(vehicle ? vehicle->data.location : player.data.location));
    for (std::size_t i = 0; i < npcDrives.size();) {
        auto& n = npcDrives[i];
        const auto index = n.Apart() || n.reserveLeft > 0 || n.slot == leadSlot ? 0 : next[n.follows]++;
        const auto end = NpcFrame(n, player, delta, index, n.Apart() ? 1 : counts[n.follows]);
        if (end == NpcEnd::kRides) {
            ++i;
            continue;
        }
        if (const auto rider = ActorOf(n.rider); rider && end == NpcEnd::kGetsOff) {
            if (n.follows && !n.delivery && LeaderRides()) teamOnFoot.insert(rider->GetFormID());
            // `dryExit`: a boat's crew has left it stuck for the shore.
            if (n.Raider() && (n.d.unbuildable || npcdrive::GivesUp(n.brain) || (n.d.config->boat && n.dryExit))) {
                onFoot.insert(rider->GetFormID());
                for (const auto& mate : CompanionsAboard(n.d)) onFoot.insert(mate->GetFormID());
            }
        }
        if (n.ordered) {
            const auto ref = n.d.handle.get();
            if (const auto rider = n.rider.get()) EndOrder(rider->GetFormID(), !ref || Lost(*ref));
        }
        ReleaseNpc(n, end == NpcEnd::kGetsOff);
        npcDrives.erase(npcDrives.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// kPreSaveGame: parked as the player's is, and the rider free in the save, whatever loads it; they drive on next frame
// (NpcFrame restrains them again).
void ParkNpcDrives()
{
    for (auto& n : npcDrives) {
        ReleaseNpcDoorCrew(n, false);
        Unbuild(n.d, n.slot);
        if (const auto rider = ActorOf(n.rider)) SetRestrained(*rider, false);
    }
    // A boat's crew is back in its seats by the next frame.
    npcScan = 0;
}

// kPreLoadGame: the riders and vehicles are the old game's. The loaded one's get back on their bikes (TendGang).
void EndNpcDrives()
{
    vats::SetCrewTarget(0);
    for (auto& n : npcDrives) {
        ReleaseNpcDoorCrew(n, false);
        StopEffects(n.d);
        Unbuild(n.d, n.slot);
        if (const auto rider = ActorOf(n.rider)) ridegun::Release(*rider);
    }
    npcDrives.clear();
    guestCrews.clear();
    gangTrail.points.clear();
    onFoot.clear();
    teamVehicles.clear();
    teamOnFoot.clear();
}
