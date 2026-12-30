// Whom a crew that another mod placed fights (B21Vehicles_Api sendCrew, crewFoes). Included into NpcDrive.inl.
RE::Actor* GuestTarget(NpcDrive& n, RE::Actor& rider, RE::PlayerCharacter& player, Vec3 origin, float delta)
{
    const auto fights = [&](RE::Actor* actor) {
        return actor && !actor->IsDead(true) && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D() && SameSpace(rider.GetParentCell(), actor->GetParentCell()) &&
            (ToVec(actor->data.location) - n.post).Length() < npcdrive::kCrewReach;
    };
    if ((n.foeLook -= delta) <= 0) {
        n.foeLook = kGangScanSeconds;
        std::vector<RE::Actor*> actors;
        if (auto* target = NpcTarget(rider, player, origin); fights(target)) actors.push_back(target);
        if (const auto crew = std::ranges::find(guestCrews, rider.GetFormID(), &GuestCrew::driver); crew != guestCrews.end())
            for (const auto id : crew->foes)
                if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id); fights(actor)) actors.push_back(actor);
        const Vec3 eye = origin + kUp * 150.0F;
        std::vector<npcdrive::Foe> foes;
        for (auto* actor : actors) {
            const Vec3 at = BodyMiddle(*actor);
            const float distance = (at - origin).Length();
            foes.push_back({distance, distance < kShootRange && !gunfire::Pick(rider.GetParentCell(), eye, at, false)});
        }
        const auto best = npcdrive::PickFoe(foes);
        const auto foe = best ? actors[*best]->GetHandle() : RE::ObjectRefHandle{};
        // The speed of the last one is not theirs.
        if (foe != n.foe) n.lastTarget.reset();
        n.foe = foe;
    }
    const auto foe = ActorOf(n.foe);
    return fights(foe.get()) ? foe.get() : nullptr;
}
