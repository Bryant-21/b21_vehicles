// --- NPC drivers (NpcDriveRules.h) ------------------------------------------------------------------------
// Included into Vehicles.cpp's unnamed namespace, after the drive's functions: an NPC's drive is a Drive of its own,
// worked by the player's functions, with the steering brain in place of the keys and the rider carried and posed as a
// passenger and the player are. Ground vehicles only so far.

// B21_Veh_GangFaction: what tells a rider of ours (B21_Veh_GangRider) from a later reference with the same form ID.
constexpr std::uint32_t kGangFaction = 0x000C40;
// B21_Veh_GangRider, and B21_Veh_GangTest: set from the console, that many ride in at once (ScanGang).
constexpr std::uint32_t kGangRider = 0x000C41, kGangTest = 0x000C42;
// Where that test puts them, ahead of the player.
constexpr float kGangTestAhead = 800.0F;
// B21_Veh_Motorcycle, what most ride, B21_Veh_RaiderMonowheel (gang::OnMonowheel), and how far to its left they start.
constexpr std::uint32_t kGangMotorcycle = 0x000801, kGangMonowheel = 0x000DF1;
constexpr float kGangBesideBike = 120.0F;
constexpr std::uint32_t kGangRecord = 'GANG';
// How near a rider a free vehicle is taken, and how often the riders are looked after.
constexpr float kBoardReach = 500.0F, kGangScanSeconds = 0.5F;
// Past this the target is let go and the rider stops.
constexpr float kChaseRange = 15000.0F;
// Within this the rider shoots (RiderGunUp, HullGunFires).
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
// B21_Teams.esp B21_Teams_av_Drives: 1 while a member is told to drive (TEAM menu, "Drive a vehicle").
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
    std::optional<Vec3> lastTarget;
    Vec3 targetVelocity;
    // The burst clock (npcdrive::InBurst) and the seconds to the next ArmRider.
    float burst = -npcdrive::kAimSeconds, armWait = 0;
    // Who the next ram is for (RamTarget), and the seconds to the next look for someone when there is nobody.
    RE::ObjectRefHandle ram;
    float ramLook = 0;
    bool rammed = false;
    // The gun at d.weaponIndex as this rider fires it (npcdrive::HullGun, gang::GunFor).
    std::optional<Gun> gun;
    // A team member following the player (ScanTeam), not a gang rider.
    bool follows = false;
};
std::vector<NpcDrive> npcDrives;
// The gang about: each rider and their bike by form ID (0: gone, or the player's now) and the seconds since the player was
// near either, and the seconds to the next gang (under 0: not rolled yet). Kept in the co-save, whose handlers may run
// off the main thread.
struct GangMember {
    std::uint32_t rider = 0, bike = 0;
    float away = 0;
};
std::vector<GangMember> gangMembers;
float gangWait = -1.0F;
std::mutex gangLock;
// [Vehicles] bRaiderBikers.
bool raiderBikers = false;
// Riders who got off this session (stuck): they fight on foot.
std::unordered_set<std::uint32_t> onFoot;
// The vehicle each team member drove last, taken again when the player rides again; the members who got off while the
// player still rode (stuck, left behind), who wait until the player is off.
std::unordered_map<std::uint32_t, RE::ObjectRefHandle> teamVehicles;
std::unordered_set<std::uint32_t> teamOnFoot;
float npcScan = 0;

bool NpcDriven(RE::TESObjectREFR& ref)
{
    return std::ranges::any_of(npcDrives, [handle = ref.GetHandle()](const NpcDrive& n) { return n.d.handle == handle; });
}

bool NpcRides(const RE::ObjectRefHandle& handle)
{
    return std::ranges::any_of(npcDrives, [&](const NpcDrive& n) { return n.rider == handle; });
}

std::optional<std::size_t> FreeNpcSlot()
{
    for (std::size_t slot = pose::kNpcSlot; slot < pose::kSlots; ++slot)
        if (std::ranges::none_of(npcDrives, [&](const NpcDrive& n) { return n.slot == slot; })) return slot;
    return std::nullopt;
}

// A loaded, whole vehicle an NPC can drive that nobody drives, the player rides or, unless `owned`, owns.
bool FreeForNpc(RE::TESObjectREFR& ref, bool owned)
{
    const auto* config = !ref.IsDisabled() && !ref.IsDeleted() && !Destroyed(ref) ? ConfigOf(&ref) : nullptr;
    auto* collision = config && npcdrive::Rideable(*config) ? Chassis(ref.Get3D()) : nullptr;
    return collision && collision->GetBody() && !MooringOf(ref) && !IsLifted(ref) && !NpcDriven(ref) && (owned || !owned::Owns(ref)) &&
        !(drive && drive->handle == ref.GetHandle());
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
        if (const float distance = ref->data.location.GetDistance(rider.data.location); distance < nearest) {
            nearest = distance;
            best.reset(ref);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

std::optional<NpcDrive> BoardNpc(RE::Actor& rider, RE::TESObjectREFR& vehicle, std::size_t slot)
{
    auto* root = vehicle.Get3D();
    const auto* furniture = vehicle.GetObjectReference()->As<RE::TESFurniture>();
    auto* collision = Chassis(root);
    if (!root || !furniture || furniture->markersArray.empty() || !collision || !collision->GetBody()) return std::nullopt;
    NpcDrive n;
    auto& d = n.d;
    d.handle = vehicle.GetHandle();
    d.config = ConfigOf(&vehicle);
    d.assets = &AssetsOf(*d.config);
    d.seat = ToVec(furniture->markersArray[0].position);
    d.seatHeading = d.headingOffset = furniture->markersArray[0].heading;
    d.grid = ExteriorCell(ToVec(vehicle.data.location));
    d.savedGroup = collision->GetBody()->m_collisionFilterInfo >> 16;
    d.power.resize(d.assets->guns.size());
    if (const auto gun = std::ranges::find_if(d.assets->guns, npcdrive::HullGun, &Gun::config); gun != d.assets->guns.end()) {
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

void WakeRider(RE::Actor& rider, bool follows)
{
    using Evaluate = void (*)(RE::Actor*, bool, bool);
    static REL::Relocation<Evaluate> evaluate{ids::ActorEvaluatePackage};
    using StartCombat = bool (*)(RE::Actor*, RE::Actor*, std::uint64_t);
    static REL::Relocation<StartCombat> fight{ids::ActorStartCombat};
    if (rider.IsDead(true)) return;
    evaluate(&rider, false, false);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!follows && player && NpcTarget(rider, *player, ToVec(rider.data.location)) && !rider.IsInCombat()) fight(&rider, player, 0);
}

// The rider is free again, beside the vehicle when `getOff` (else where they are: dead, they fall off), and the
// vehicle is parked. Not `wake`: they are about to be removed.
void ReleaseNpc(NpcDrive& n, bool getOff, bool wake = true)
{
    auto& d = n.d;
    StopEffects(d);
    Unbuild(d, n.slot);
    const auto ref = d.handle.get();
    auto* root = ref ? ref->Get3D() : nullptr;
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
    if (getOff && root)
        rider->SetPosition(ToNi(ToVec(root->world.translate) + FromNi(root->world.rotate).Apply(ExitProbes(d.seat, kExitSide)[1])), true);
    if (wake) WakeRider(*rider, n.follows);
    spdlog::info("vehicles: {:08X} {} {} (in combat: {})", rider->GetFormID(), getOff ? "got off" : "left", d.config->editorId, rider->IsInCombat());
}

// Who the rider rides after: the player, while they are hostile to the rider and within kChaseRange in the same world.
// shortcut: the player only; take the rider's combat target once NPC drivers should fight other NPCs (patrols).
bool SameSpace(const RE::TESObjectCELL* here, const RE::TESObjectCELL* there)
{
    return here && there && (here->IsInterior() ? here == there : !there->IsInterior() && here->worldSpace == there->worldSpace);
}

RE::Actor* NpcTarget(RE::Actor& rider, RE::PlayerCharacter& player, Vec3 origin)
{
    if (!SameSpace(rider.GetParentCell(), player.GetParentCell()) || player.IsDead(false) || !rider.GetHostileToActor(&player)) return nullptr;
    return (ToVec(player.data.location) - origin).Length() < kChaseRange ? &player : nullptr;
}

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
// aircraft they ride with the player as before.
bool LeaderRides() { return drive && !drive->standing && npcdrive::Rideable(*drive->config); }

// What a member told to drive takes: the vehicle they drove last, else the nearest free one, the player's own included.
RE::NiPointer<RE::TESObjectREFR> TeamVehicleFor(RE::Actor& member)
{
    if (const auto last = teamVehicles.find(member.GetFormID()); last != teamVehicles.end())
        if (const auto ref = last->second.get(); ref && FreeForNpc(*ref, true) && ref->data.location.GetDistance(member.data.location) < kTeamBoardReach)
            return ref;
    return FreeVehicleNear(member, kTeamBoardReach, true);
}

// A member who drives their own vehicle after the player, or will (a free one is near), instead of riding along.
bool TeamDrives(RE::Actor& actor)
{
    return NpcRides(actor.GetHandle()) || (LeaderRides() && ToldToDrive(actor) && !teamOnFoot.contains(actor.GetFormID()) && TeamVehicleFor(actor));
}

void TrackTarget(NpcDrive& n, Vec3 at, float delta)
{
    if (n.lastTarget) n.targetVelocity = n.targetVelocity + ((at - *n.lastTarget) * (1.0F / delta) - n.targetVelocity) * std::min(1.0F, delta / kTargetSmoothing);
    n.lastTarget = at;
}

// How clear five lines from the nose are (NpcDriveRules.h Feelers) of walls: statics, trees, props, parked vehicles and
// the terrain where the surface is steeper than the wheels climb. The lines follow the chassis's pitch from a kerb's
// height over its floor: level lines met the road or the hill ahead on every slope and slowed the rider to a crawl.
npcdrive::Feelers Feel(RE::TESObjectCELL& cell, const RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float length)
{
    constexpr float kHeight = 50.0F, kAhead = 20.0F, kClimbNormal = 0.6F;
    static const std::uint64_t layers = [] {
        std::uint64_t bits = 0;
        for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps, RE::COL_LAYER::kTerrain,
                 RE::COL_LAYER::kGround})
            bits |= 1ULL << std::to_underlying(layer);
        return bits;
    }();
    const Vec3 nose = origin + chassis.c1 * (BoundsOf(*ref.GetObjectReference()).max.y + kAhead) + chassis.c2 * kHeight;
    const auto clear = [&](float angle, float share) {
        const float reach = length * share;
        Vec3 normal;
        const auto hit = PickOn(cell, nose, nose + RotateZ(angle).Apply(chassis.c1) * reach, layers, nullptr, &normal);
        return hit && normal.z < kClimbNormal ? (*hit - nose).Length() / reach : 1.0F;
    };
    using npcdrive::kFeelerAngle, npcdrive::kWhiskerAngle, npcdrive::kWhiskerShare;
    // RotateZ turns counter-clockwise seen from above: a positive angle is to the left.
    return {clear(kFeelerAngle, 1.0F), clear(0.0F, 1.0F), clear(-kFeelerAngle, 1.0F), clear(kWhiskerAngle, kWhiskerShare), clear(-kWhiskerAngle, kWhiskerShare),
        length};
}

// A pistol in the right hand of a rider holding another weapon or none (ride-guns fires only a pistol): a 10mm with
// its default parts and some rounds, given once, and equipped. It stays holstered; ride-guns shows it while it is up.
void ArmRider(NpcDrive& n, RE::Actor& rider, float delta)
{
    if ((n.armWait -= delta) > 0) return;
    n.armWait = kArmSeconds;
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
bool RiderGunUp(NpcDrive& n, RE::Actor& rider, RE::Actor* target, RE::TESObjectCELL& cell, const Basis& leaned, Vec3 base, std::size_t index, float delta)
{
    auto& d = n.d;
    d.gunAim.reset();
    if (rider.GetWeaponMagicDrawn()) rider.DrawWeaponMagicHands(false);
    if (!d.config->rider.gun || !d.assets->guns.empty()) return false;
    const Basis seated = Compose(leaned, RotateZ(-d.seatHeading));
    const Vec3 from = base + leaned.Apply(d.seat);
    const Vec3 at = target ? BodyMiddle(*target) : Vec3{};
    const bool sight = target && (at - from).Length() < kShootRange && !gunfire::Pick(&cell, from + seated.c2 * kShoulderOverSeat, at, false);
    d.gunHold = sight ? ridegun::kHoldSeconds : std::max(0.0F, d.gunHold - delta);
    const auto wanted = target && d.gunHold > 0 ? std::optional{at} : std::nullopt;
    const auto aim = ridegun::Raise(rider, wanted, from, seated.c1, seated.c0, delta);
    if (!aim) {
        n.burst = -npcdrive::kAimSeconds;
        if (wanted) ArmRider(n, rider, delta);
        return false;
    }
    d.gunAim = *aim - base;
    const bool reach = Dot(ridegun::AimWithin(at - from, seated.c1, seated.c0), Unit(at - from)) > kReachCos;
    return sight && reach && npcdrive::TriggerHeld(n.burst, index, delta);
}

// The vehicle's own gun fixed to its hull, in bursts as the rider's shots while `target` is within its arc and
// kShootRange with nothing solid between. It takes no ammo, as a gunner's door gun.
void HullGunFires(NpcDrive& n, RE::Actor& rider, RE::Actor* target, RE::TESObjectREFR& ref, const Basis& chassis, std::size_t index, float delta)
{
    auto& d = n.d;
    if (!n.gun) return;
    const auto& gun = *n.gun;
    auto& power = d.power[d.weaponIndex];
    power.Step(delta, gun.config);
    PoseRecoils(d, ref, delta);
    RemoveFlashes(d, delta);
    bool fires = false;
    if (auto* muzzle = target ? MuzzleOf(d, ref, gun) : nullptr) {
        const Vec3 from = ToVec(muzzle->world.translate), at = BodyMiddle(*target);
        const auto aim = gunner::AimInArc(chassis.ApplyInverse(at - from), gun.config.arc);
        if (!aim || (at - from).Length() > kShootRange || gunfire::Pick(ref.GetParentCell(), from, at, false)) n.burst = -npcdrive::kAimSeconds;
        else if ((fires = npcdrive::InBurst(n.burst, index, delta))) {
            static std::minstd_rand random{std::random_device{}()};
            std::uniform_real_distribution<float> stray(-gunner::kSpread, gunner::kSpread);
            FireGun(d, rider, ref, gun, *muzzle, AimDirection(chassis, {aim->yaw + stray(random), aim->pitch + stray(random)}));
        }
    }
    if (!FireLoopOn(fires, power.sinceShot, d.shotInterval)) StopFireLoop(d);
}

enum class NpcEnd { kRides, kLeaves, kGetsOff };

// One frame of `n`'s drive, the `index`th of `riders`.
NpcEnd NpcFrame(NpcDrive& n, RE::PlayerCharacter& player, float delta, std::size_t index, std::size_t riders)
{
    auto& d = n.d;
    const auto ref = d.handle.get();
    const auto rider = ActorOf(n.rider);
    if (!ref || !rider || rider->IsDead(true) || !rider->Get3D() || ref->IsDeleted() || ref->IsDisabled() || Destroyed(*ref)) return NpcEnd::kLeaves;
    auto* root = ref->Get3D();
    auto* cell = ref->GetParentCell();
    if (!root || !cell) return NpcEnd::kLeaves;
    if (d.built && (cell->GetbhkWorld() != d.built->world.get() || root != d.built->collision->sceneObject)) Unbuild(d, n.slot);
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
    d.lastVelocity = velocity;
    d.haveVelocity = true;

    npcdrive::Controls controls;
    // No one to ride after: it brakes to a stop and waits there.
    controls.throttle = alongKmh > npcdrive::kCreepKmh ? -1.0F : 0.0F;
    auto* target = n.follows ? nullptr : NpcTarget(*rider, player, origin);
    const auto situation = [&](Vec3 at) {
        return npcdrive::Situation{origin, Unit(npcdrive::Level(chassis.c1)), alongKmh, d.config->physics.topSpeedKmh, at, n.targetVelocity, index, riders,
            Feel(*cell, *ref, chassis, origin, npcdrive::FeelerLength(speedKmh)), n.gun.has_value()};
    };
    if (n.follows) {
        // The player, or the vehicle they ride.
        const bool riding = LeaderRides();
        const auto vehicle = riding ? drive->handle.get() : RE::NiPointer<RE::TESObjectREFR>{};
        RE::TESObjectREFR& lead = vehicle ? *vehicle : static_cast<RE::TESObjectREFR&>(player);
        const Vec3 at = ToVec(lead.data.location);
        if (!SameSpace(cell, lead.GetParentCell()) || (at - origin).Length() > kTeamLeftBehind) return NpcEnd::kGetsOff;
        TrackTarget(n, at, delta);
        const bool told = ToldToDrive(*rider);
        if (told) {
            auto s = situation(at);
            s.follows = true;
            s.parking = !riding;
            s.targetForward = RotateZ(-lead.data.angle.z).Apply(kForward);
            controls = npcdrive::Step(n.brain, s, delta);
            if (npcdrive::GivesUp(n.brain)) return NpcEnd::kGetsOff;
        }
        // Told to stop driving, it gets off where it stops; with the player off their vehicle, once stopped near them.
        if ((!told || (!riding && (at - origin).Length() < kParkReach)) && std::abs(alongKmh) < kParkedKmh) return NpcEnd::kGetsOff;
    } else if (target) {
        const Vec3 at = ToVec(target->data.location);
        TrackTarget(n, at, delta);
        // A hostile rider never gets off by itself: stuck, it backs off and tries again, and shoots from the saddle
        // meanwhile ("the gang riders got off their vehicles when I did... that shouldnt happen", 12-09).
        auto s = situation(at);
        s.ram = RamTarget(n, player, origin, n.rammed && !n.brain.ramming, delta);
        n.rammed = n.brain.ramming;
        controls = npcdrive::Step(n.brain, s, delta);
    } else {
        n.lastTarget.reset();
    }
    d.keys.stickX = controls.steer;
    d.keys.stickY = controls.throttle;
    StepSteer(d.steer, d.steerRate, controls.steer, d.config->physics.steerSeconds, delta);
    const float pedal = -controls.throttle;
    b.objects->status.positionX = SteeringInputFor(d.steer, d.config->physics);
    b.objects->status.positionY = LimitedPedal(pedal, alongKmh, d.config->physics.topSpeedKmh);
    b.objects->status.handbrakeButtonPressed = Handbrake(false, pedal, speedKmh);
    for (std::size_t i = 0; i < d.config->wheels.size() && i < havok::kMaxWheels; ++i) b.objects->torqueRatios[i] = DriveShare(*d.config, i, speedKmh);
    b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);
    b.objects->aerodynamics.extraGravityws = havok::V(ExtraGravity(d.config->physics.extraGravity, chassis, OnWheels(b)));
    Shift(d, b, chassis, b.objects->status.positionY, speedKmh, delta, root);
    RollAssist(b, d, chassis, delta);
    // A follower pulling up beside the player and the team must not knock them down.
    if (!n.follows) RamActors(d, b, *rider, chassis, origin, velocity, delta);
    UpdateAudio(d, *ref, b, speedKmh, alongKmh, delta);
    ExhaustSmoke(d, *ref);
    Skid(d, *ref, b, delta);
    b.np->ActivateBody(BodyId(b.body));
    ref->SetLocationOnReference(ToNi(origin));
    ref->SetAngleOnReference({0, 0, Heading(chassis.c1)});
    if (const auto grid = ExteriorCell(origin); cell->IsExterior() && grid != d.grid) {
        d.grid = grid;
        UpdateParentCell(ref.get());
    }
    UpdateWheels(b, chassis, *d.config);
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
    const bool fire = RiderGunUp(n, *rider, target, *cell, leaned, ToVec(root->world.translate), index, delta);
    PoseRider(d, *rider, leaned, delta, n.slot);
    if (auto* shown = rider->Get3D()) UpdateNode(shown);
    // The pistol is in the posed hand now, so its shot leaves this frame's muzzle.
    if (d.gunAim) ridegun::Trigger(*rider, fire);
    HullGunFires(n, *rider, target, *ref, drawn, index, delta);
    return NpcEnd::kRides;
}

// A reference of ours at `at`, kept in memory once its cell unloads (forcePersist) so it can still be removed. An actor
// rolls its leveled raider at the player's level.
std::uint32_t PlaceGangRef(std::uint32_t local, RE::PlayerCharacter& player, Vec3 at, float heading)
{
    auto* base = fusionframework::forms::LookupForm<RE::TESBoundObject>(local, "B21_Vehicles.esp");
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
    return placed ? placed->GetFormID() : 0;
}

void PlaceGangMember(RE::PlayerCharacter& player, std::uint32_t vehicle, Vec3 at, float heading)
{
    GangMember m;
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

// Once the player has driven the bike, or left something in its trunk, it is theirs.
RE::TESObjectREFR* GangBike(const GangMember& m)
{
    static const std::array vehicles{fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangMotorcycle, "B21_Vehicles.esp"),
        fusionframework::forms::LookupForm<RE::TESBoundObject>(kGangMonowheel, "B21_Vehicles.esp")};
    auto* bike = m.bike ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.bike) : nullptr;
    if (!bike || bike->IsDeleted() || !std::ranges::contains(vehicles, bike->GetObjectReference()) || owned::Owns(*bike)) return nullptr;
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
    const auto* cell = player.GetParentCell();
    const auto* config = drive ? drive->config : nullptr;
    return {.commonwealth = cell && !cell->IsInterior() && cell->worldSpace && cell->worldSpace->GetFormID() == kCommonwealth,
        .settlement = InSettlement(player.GetCurrentLocation()),
        .combat = player.IsInCombat(),
        .talking = player.GetCurrentScene() || fusionui::fo4::menurefs::IsOpen<RE::DialogueMenu>(),
        .grounded = !config || !(config->plane || config->rotor || config->boat || config->airship),
        .level = static_cast<int>(player.GetLevel())};
}

std::uint32_t GangVehicle(int index, int count) { return gang::OnMonowheel(index, count) ? kGangMonowheel : kGangMotorcycle; }

// One try at a place for `count` bikes abreast, facing the player: open, dry, level ground out of the player's sight and of
// any settlement. Empty when the place rolled will not do; the next scan rolls another.
std::vector<Vec3> GangPlaces(RE::PlayerCharacter& player, int count, float& heading)
{
    auto* cell = player.GetParentCell();
    if (!cell || !cell->worldSpace) return {};
    const Vec3 here = ToVec(player.data.location);
    const Vec3 out = RotateZ(Roll() * 2.0F * kPi).Apply(kForward);
    heading = Heading(out * -1.0F);
    const Basis yaw = RotateZ(-heading);
    const Vec3 middle = here + out * (gang::kStartNear + (gang::kStartFar - gang::kStartNear) * Roll());
    const Vec3 eye = gunfire::CameraPoint(0.0F), view = gunfire::CameraPoint(1.0F) - eye;
    std::vector<Vec3> places;
    for (int i = 0; i < count; ++i) {
        const auto* vehicle = fusionframework::forms::LookupForm<RE::TESBoundObject>(GangVehicle(i, count), "B21_Vehicles.esp");
        if (!vehicle) return {};
        const Box box = BoundsOf(*vehicle);
        Vec3 at = middle + yaw.Apply(kRight * ((static_cast<float>(i) - 0.5F * static_cast<float>(count - 1)) * gang::kApart));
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
        places.push_back(at);
    }
    return places;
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
            for (std::size_t i = npcDrives.size(); rider && i-- > 0;) {
                if (npcDrives[i].rider != rider->GetHandle()) continue;
                ReleaseNpc(npcDrives[i], false, false);
                npcDrives.erase(npcDrives.begin() + static_cast<std::ptrdiff_t>(i));
            }
            if (rider) Remove(rider->GetHandle());
            if (bike) Remove(bike->GetHandle());
            return true;
        }
        if (!raiderBikers || !rider || !bike || rider->IsDead(true) || !rider->Get3D() || !rider->GetParentCell() || onFoot.contains(m.rider) ||
            NpcRides(rider->GetHandle()) || !FreeForNpc(*bike, false) || bike->data.location.GetDistance(rider->data.location) > kBoardReach)
            return false;
        if (const auto slot = FreeNpcSlot())
            if (auto n = BoardNpc(*rider, *bike, *slot)) npcDrives.push_back(std::move(*n));
        return false;
    });
}

// Every kGangScanSeconds. Off, only what is still about is looked after, until the player leaves it behind.
void ScanGang(RE::PlayerCharacter& player)
{
    const std::scoped_lock guard(gangLock);
    static auto* test = fusionframework::forms::LookupForm<RE::TESGlobal>(kGangTest, "B21_Vehicles.esp");
    if (!gangMembers.empty()) TendGang(player);
    if (test && test->value >= 1.0F) {
        const int count = std::min(static_cast<int>(test->value), static_cast<int>(pose::kSlots - pose::kNpcSlot));
        test->value = 0;
        if (!raiderBikers) return Notify(i18n::Text("Raider bikers are off. Turn them on in the Vehicles settings first.").c_str());
        const Basis yaw = RotateZ(-player.data.angle.z);
        for (int i = 0; i < count; ++i) {
            const float across = (static_cast<float>(i) - 0.5F * static_cast<float>(count - 1)) * gang::kApart;
            PlaceGangMember(player, GangVehicle(i, count), ToVec(player.data.location) + yaw.Apply({across, kGangTestAhead, 0}), player.data.angle.z + kPi);
        }
        return;
    }
    if (!raiderBikers) return;
    if (gangWait < 0.0F) gangWait = gang::WaitOf(Roll());
    if (!gang::Due(gangWait, !gangMembers.empty(), gangMembers.empty() && gang::MayRideIn(MomentOf(player)), kGangScanSeconds)) return;
    float heading = 0;
    const auto places = GangPlaces(player, gang::SizeOf(Roll()), heading);
    const int count = static_cast<int>(places.size());
    for (int i = 0; i < count; ++i) PlaceGangMember(player, GangVehicle(i, count), places[static_cast<std::size_t>(i)], heading);
    if (!places.empty()) gangWait = -1.0F;
}

void SaveGang(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(gangLock);
    if ((gangMembers.empty() && gangWait < 0.0F) || !serial->OpenRecord(kGangRecord, 1)) return;
    serial->WriteRecordData(gangWait);
    for (const auto& m : gangMembers) {
        serial->WriteRecordData(m.rider);
        serial->WriteRecordData(m.bike);
    }
}

bool LoadGang(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kGangRecord) return false;
    const std::scoped_lock guard(gangLock);
    if (version != 1 || serial->ReadRecordData(gangWait) != 4) return true;
    if (!std::isfinite(gangWait)) gangWait = -1.0F;
    GangMember m;
    for (std::uint32_t read = 4; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(m.rider) != 4 || serial->ReadRecordData(m.bike) != 4) break;
        gangMembers.push_back({serial->ResolveFormID(m.rider).value_or(0), serial->ResolveFormID(m.bike).value_or(0)});
    }
    return true;
}

void RevertGang()
{
    const std::scoped_lock guard(gangLock);
    gangMembers.clear();
    gangWait = -1.0F;
}

// [Vehicles] bRaiderBikers, main thread. Off, whoever is riding gets off beside their bike and fights on foot.
void SwitchRaiderBikers(bool on)
{
    raiderBikers = on;
    if (on) return ridegun::Install();
    for (auto& n : npcDrives)
        if (!n.follows) ReleaseNpc(n, true);
    std::erase_if(npcDrives, [](const NpcDrive& n) { return !n.follows; });
}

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
        ScanTeam();
    }
    // Each kind counts its own places: the gang's across the target's path, the team's in the convoy.
    std::array<std::size_t, 2> counts{}, next{};
    for (const auto& n : npcDrives) ++counts[n.follows];
    for (std::size_t i = 0; i < npcDrives.size();) {
        auto& n = npcDrives[i];
        const auto end = NpcFrame(n, player, delta, next[n.follows]++, counts[n.follows]);
        if (end == NpcEnd::kRides) {
            ++i;
            continue;
        }
        if (const auto rider = ActorOf(n.rider); rider && end == NpcEnd::kGetsOff) {
            if (!n.follows) onFoot.insert(rider->GetFormID());
            else if (LeaderRides()) teamOnFoot.insert(rider->GetFormID());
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
        Unbuild(n.d, n.slot);
        if (const auto rider = ActorOf(n.rider)) SetRestrained(*rider, false);
    }
}

// kPreLoadGame: the riders and vehicles are the old game's. The loaded one's get back on their bikes (TendGang).
void EndNpcDrives()
{
    for (auto& n : npcDrives) {
        StopEffects(n.d);
        Unbuild(n.d, n.slot);
        if (const auto rider = ActorOf(n.rider)) ridegun::Release(*rider);
    }
    npcDrives.clear();
    onFoot.clear();
    teamVehicles.clear();
    teamOnFoot.clear();
}
