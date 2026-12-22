constexpr std::uint32_t kRaiderFlareRecord = 'RFLR';
gang::FlareClock flareClock;

struct RaiderSignal {
    RE::ObjectRefHandle projectile;
    float startZ;
    std::array<int, 2> cell;
    float age = 0;
    bool seen = false;
    int attempt = 0;
};
std::optional<RaiderSignal> raiderSignal;

// BoardRaiders has already checked race, faction, life state, hostility, combat and seats.
void TryRaiderFlare(RE::PlayerCharacter& player, RE::Actor& rider)
{
    if (flareClock.wait > 0 || flareClock.quiet > 0 || raiderSignal || !gangMembers.empty()) return;
    static auto* gangFaction = fusionframework::forms::LookupForm<RE::TESFaction>(kGangFaction, "B21_Vehicles.esp");
    if (!gangFaction || rider.IsInFaction(gangFaction) || rider.currentCombatTarget.get().get() != &player ||
        InSettlement(rider.GetCurrentLocation()) || !rider.GetWeaponMagicDrawn()) return;
    auto* hand = Find(rider, "WEAPON");
    if (!hand) hand = Find(rider, "RArm_Hand");
    if (!hand) return;
    auto* cell = rider.GetParentCell();
    const Vec3 direction = Unit(kUp + RotateZ(-rider.data.angle.z).c0 * 0.15F);
    const Vec3 origin = ToVec(hand->world.translate) + direction * 24.0F;
    const Vec3 eye = gunfire::CameraPoint(0);
    if ((eye - origin).Length() > kShootRange || gang::OutOfView(gunfire::CameraPoint(1) - eye, origin - eye) ||
        gunfire::Pick(cell, eye, origin, false) || gunfire::Pick(cell, origin, origin + direction * 1800.0F)) return;

    const auto moment = MomentOf(player);
    if (!flareClock.Try(moment, Roll())) {
        if (flareClock.quiet > 0) spdlog::debug("vehicles: raider flare declined this fight");
        return;
    }
    // The usual flare gun's explosion starts MinFlareGun. Use AmmoFlareProjectile and replace its
    // persistent emergency light with the damage-free SpotlightExplosion on this shot alone.
    static auto* gun = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(0x1025AC, "Fallout4.esm");
    static auto* flare = fusionframework::forms::LookupForm<RE::BGSProjectile>(0x0A292A, "Fallout4.esm");
    static auto* sparks = fusionframework::forms::LookupForm<RE::BGSExplosion>(0x1A92A0, "Fallout4.esm");
    static auto* sound = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x1163B7, "Fallout4.esm");
    if (!gun || !flare || !sparks) return;
    const auto handle = gunfire::Launch(*gun, *flare, rider, cell, origin, direction);
    const auto shot = handle.get();
    auto* p = shot ? shot->As<RE::Projectile>() : nullptr;
    if (!p) return;
    p->damage = 0;
    p->explosion = sparks;
    if (sound) gunfire::PlaySoundAt(sound, ToNi(origin));
    raiderSignal = RaiderSignal{handle, origin.z, ExteriorCell(ToVec(player.data.location))};
    spdlog::info("vehicles: raider flare fired by {:08X}, projectile {:08X}", rider.GetFormID(), shot->GetFormID());
}

void TendRaiderFlare(RE::PlayerCharacter& player)
{
    if (!raiderFlares || !raiderBikers) {
        raiderSignal.reset();
        return;
    }
    flareClock.Step(player.IsInCombat(), kGangScanSeconds);
    if (!raiderSignal) return;
    auto& signal = *raiderSignal;
    const auto moment = MomentOf(player);
    const auto here = ToVec(player.data.location);
    const auto slot = FreeNpcSlot();
    if (!moment.commonwealth || !moment.combat || !gang::MayManeuver(moment) || player.IsDead(false) ||
        ExteriorCell(here) != signal.cell || !gangMembers.empty() || !slot || !FreeNpcSlot(*slot + 1)) {
        spdlog::debug("vehicles: raider flare cancelled, encounter changed");
        return raiderSignal.reset();
    }
    signal.age += kGangScanSeconds;
    if (!signal.seen) {
        const auto shot = signal.projectile.get();
        auto* root = shot ? shot->Get3D() : nullptr;
        if (!root || root->world.translate.z < signal.startZ + 100.0F) {
            spdlog::debug("vehicles: raider flare failed to rise");
            return raiderSignal.reset();
        }
        if (auto* node = root->IsNode()) {
            if (auto burst = LoadModel("Effects\\FlareFXExplosion.nif")) {
                node->AttachChild(burst.get(), true);
                UpdateNode(burst.get());
            }
        }
        signal.seen = true;
    }
    if (signal.age < 2.0F) return;
    float heading = 0;
    const auto spots = GangPlaces(player, gang::kFlareBikes, heading, gang::FarEdge(here, signal.attempt++));
    if (spots.empty()) {
        if (signal.attempt < gang::kEdgeTries) return;
        spdlog::debug("vehicles: raider flare unanswered, no hidden route");
        return raiderSignal.reset();
    }
    for (int i = 0; i < gang::kFlareBikes; ++i) {
        PlaceGangMember(player, i, gang::kFlareBikes, spots[static_cast<std::size_t>(i)], heading);
        if (gangMembers.back().rider && gangMembers.back().bike) continue;
        for (const auto& member : gangMembers) {
            if (auto* rider = GangRider(member)) Remove(rider->GetHandle());
            if (auto* bike = GangBike(member)) Remove(bike->GetHandle());
        }
        gangMembers.clear();
        spdlog::warn("vehicles: raider flare unanswered, incomplete squad removed");
        return raiderSignal.reset();
    }
    flareClock.wait = gang::kWaitShortest;
    gangWait = -1;
    spdlog::info("vehicles: raider flare answered, two bikes in cell {} {}", signal.cell[0], signal.cell[1]);
    raiderSignal.reset();
}
