constexpr std::uint32_t kCampRecord = 'CAMP';
// Local IDs from the one optional ESL survive a load-order change and saves made with the ESL disabled.
std::unordered_set<std::uint32_t> visitedCamps;

void VisitRaiderCamps(RE::PlayerCharacter& player)
{
    static const auto* camps = fusionframework::forms::LookupForm<RE::BGSListForm>(0x000800, "B21_VehiclesEncounters.esl");
    auto* cell = player.GetParentCell();
    if (!camps || !cell || cell->IsInterior() || !cell->worldSpace || !cell->GetbhkWorld()) return;
    static const auto* bike = fusionframework::forms::LookupForm<RE::TESFurniture>(kGangMotorcycle, "B21_Vehicles.esp");
    if (!bike || !configs.contains(bike)) return;
    for (auto* form : camps->arrayOfForms) {
        auto* marker = form ? form->As<RE::TESObjectREFR>() : nullptr;
        if (!marker || marker->GetFile(0) != camps->GetFile(0) || marker->IsDeleted() || marker->IsDisabled()) continue;
        const auto key = marker->GetLocalFormID();
        if (visitedCamps.contains(key) || marker->data.location.GetDistance(player.data.location) > camp::kReach) continue;
        const auto* here = marker->GetParentCell() ? marker->GetParentCell() : marker->GetSaveParentCell();
        const Vec3 at = ToVec(marker->data.location);
        if (!SameSpace(here, cell) || !OverLoadedGround(*cell, at)) continue;
        const auto yaw = RotateZ(-marker->data.angle.z);
        const Box box = BoundsOf(*bike);
        const auto spot = camp::BikeSpot(box, at, GroundUnder(cell, at, yaw));
        if (!spot || !BoxClear(*cell, box, {*spot, yaw}) || WaterSurface(*cell, *spot, box.max.z + 1000.0F, 0.0F)) continue;
        if (!camp::RollBike(visitedCamps, key, Roll())) {
            spdlog::info("vehicles: raider camp {:08X} rolled no bike", marker->GetFormID());
            continue;
        }
        const auto id = PlaceGangRef(kGangMotorcycle, player, *spot, marker->data.angle.z);
        if (auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)) fuel::FillNew(*vehicle);
        spdlog::info("vehicles: raider camp {:08X} motorcycle {:08X}", marker->GetFormID(), id);
    }
}
