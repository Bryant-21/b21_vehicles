RE::TESFaction* PlazaFaction()
{
    static auto* faction = fusionframework::forms::LookupForm<RE::TESFaction>(0x058303, "Fallout4.esm");
    return faction;
}

// Reserve the poses as soon as the pilot boards. The two actors' 3D may arrive after the next gang.
void ReserveNpcDoorSlots(NpcDrive& n)
{
    if (!n.crew || !n.d.config->rotor) return;
    for (std::size_t i = 0; i < std::min(n.doors.size(), n.d.assets->doorGuns.size()); ++i)
        if (n.doors[i] && !n.doorSlots[i] && n.d.assets->doorGuns[i].form) n.doorSlots[i] = FreeNpcSlot().value_or(0);
}

void CarryNpcDoorCrew(NpcDrive& n, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin,
    std::optional<Vec3> target, float delta)
{
    auto& d = n.d;
    if (d.gunners.size() < n.doors.size()) {
        ReserveNpcDoorSlots(n);
        for (std::size_t i = 0; i < n.doors.size(); ++i) {
            if (!n.doorSlots[i] || std::ranges::contains(d.gunners, i, &Drive::Gunner::index)) continue;
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(n.doors[i]);
            if (!actor) continue;
            if (actor->IsDeleted() || actor->IsDead(true)) {
                n.doors[i] = 0;
                n.doorSlots[i] = 0;
                continue;
            }
            auto* faction = PlazaFaction();
            if (actor->IsDisabled() || !actor->Get3D() || !ControllerOf(*actor) || !faction || !actor->IsInFaction(faction) || NpcRides(actor->GetHandle()) ||
                (drive && Rides(*drive, actor->GetHandle())) || !NodesOf(ref, d.config->gunners[i])) continue;
            Drive::Gunner gunner{i, actor->GetHandle()};
            gunner.poseSlot = n.doorSlots[i];
            gunner.idle = GunnerStance();
            actor->DrawWeaponMagicHands(false);
            RestrainRider(*actor);
            gunner.savedGroup = SetRiderGroup(*actor, n.group);
            spdlog::info("vehicles: {:08X} mans door gun {} on {:08X} (pose slot {})", n.doors[i], i, ref.GetFormID(), gunner.poseSlot);
            d.gunners.push_back(std::move(gunner));
        }
    }
    CarryGunners(d, player, ref, chassis, origin, delta, target);
}

// A boat's crew too. `ashore`: where they all go.
void ReleaseNpcDoorCrew(NpcDrive& n, bool wake, std::optional<Vec3> ashore = std::nullopt)
{
    if (n.d.gunners.empty() && n.d.passengers.empty()) return;
    const auto actors = CompanionsAboard(n.d);
    const auto ref = n.d.handle.get();
    UnloadCompanions(n.d, wake ? ref.get() : nullptr, ashore);
    for (const auto& actor : actors)
        if (auto* controller = ControllerOf(*actor)) controller->fakeSupport = false;
    if (wake)
        for (const auto& actor : actors)
            if (!n.onLine && actor->Get3D() && !actor->IsDisabled() && !actor->IsDeleted()) WakeRider(*actor, false);
}
