// One encounter per save. Keep the record even after the crew dies or the player takes the vehicle.
constexpr std::uint32_t kPlazaRecord = 'GNPL';
constexpr Vec3 kPlazaPost{-12040.0F, -74210.0F, 1170.0F};
struct PlazaCrew {
    std::uint32_t driver, vehicle;
    std::array<std::uint32_t, 2> doors{};
};
std::optional<PlazaCrew> plaza;
std::vector<plazaspawn::Entry> plazaEntries;

void ReadPlazaEntries(const nlohmann::json& document)
{
    const auto first = plazaEntries.size();
    const auto skipped = plazaspawn::Append(document, plazaEntries);
    if (skipped) spdlog::warn("vehicles: ignored {} malformed gunner_plaza entries", skipped);
    for (auto i = first; i < plazaEntries.size(); ++i) {
        const auto& row = plazaEntries[i];
        spdlog::info("vehicles: Gunner Plaza entry {}|{:06X}, level {}, weight {}", row.key.plugin, row.key.local, row.minLevel, row.weight);
    }
}

bool PlazaVehicleLoaded(const FormKey& key)
{
    auto* base = fusionframework::forms::LookupForm<RE::TESFurniture>(key.local, key.plugin);
    const auto found = configs.find(base);
    if (!base || base->markersArray.empty() || found == configs.end() || !plazaspawn::Compatible(found->second)) return false;
    const auto& guns = AssetsOf(found->second).guns;
    return !guns.empty() && guns.front().config.form == found->second.weapons.front().form;
}

void SupplyPlazaVehicle(RE::TESObjectREFR& vehicle, int level)
{
    const auto* config = ConfigOf(&vehicle);
    if (!config) return;
    const auto paint = std::ranges::find(config->paints, "Gunners", &Paint::name);
    if (paint != config->paints.end()) garage::SetPaint(vehicle, paint - config->paints.begin());
    // The searchable wreck is the very same reference. Its trunk survives unloading, repairs and saves.
    if (!vehicle.inventoryList) vehicle.CreateInventoryList(nullptr);
    const auto add = [&](std::uint32_t id, int count) {
        if (auto* item = fusionframework::forms::LookupForm<RE::TESBoundObject>(id, "Fallout4.esm"))
            vehicle.AddObjectToContainer(item, {}, count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    };
    const int tier = std::min(level / 20, 2);
    add(0x00000F, 300 + tier * 100);  // Caps
    add(0x075FE4, 2 + tier);          // Fusion cores
    add(0x023736, 4 + tier);          // Stimpaks
    add(0x154AD2, 3);                 // Military-grade circuit boards
}

// GNN's own location keeps no settlement keyword under Sim Settlements 2: its raid quest "End of the Beginning" makes the
// plaza its HQ. Its stages only move on, and from 160 (the time skip before the assault) the plaza is SS2's.
bool PlazaTaken()
{
    static auto* gnn = fusionframework::forms::LookupForm<RE::BGSLocation>(0x0291CE, "Fallout4.esm");
    static auto* raid = fusionframework::forms::LookupForm<RE::TESQuest>(0x021E0D, "SS2_XPAC_Chapter2.esm");
    if (InSettlement(gnn)) return true;
    return raid && ((raid->data.flags & std::to_underlying(RE::QuestFlag::kCompleted)) || raid->currentStage >= 160);
}

void TendPlaza(RE::PlayerCharacter& player)
{
    auto* cell = player.GetParentCell();
    if (!cell || !cell->worldSpace || cell->worldSpace->GetFormID() != 0x00003C) return;
    const float range = (ToVec(player.data.location) - kPlazaPost).Length();
    if (range > npcdrive::kCrewReach) return;
    const auto slot = FreeNpcSlot();
    if (!plaza) {
        if (!healthOn || !slot || range < 500.0F || !HasCellAt(player, kPlazaPost) || PlazaTaken()) return;
        constexpr float heading = 66.0F * kDegToRad;
        const int level = player.GetLevel();
        const auto choice = plazaspawn::Choose(level, Roll(), plazaEntries, PlazaVehicleLoaded);
        if (!choice) return;
        const auto id = PlaceGangRef(choice->local, player, kPlazaPost, heading, choice->plugin.c_str());
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!vehicle) return;
        const auto* config = ConfigOf(vehicle);
        if (!config || !plazaspawn::Compatible(*config)) return Remove(vehicle->GetHandle());
        const auto gunner = [&](float side) {
            return PlaceGangRef(0x0DE969, player, kPlazaPost + Vec3{side, 270, 0}, heading, "Fallout4.esm");
        };
        const auto driver = gunner(0);
        if (!driver) return Remove(vehicle->GetHandle());
        plaza = PlazaCrew{driver, id};
        if (config->rotor) {
            const auto& doors = AssetsOf(*config).doorGuns;
            for (std::size_t i = 0; i < std::min(plaza->doors.size(), doors.size()); ++i)
                if (doors[i].form) plaza->doors[i] = gunner(i == 0 ? -100.0F : 100.0F);
        }
        SupplyPlazaVehicle(*vehicle, level);
        spdlog::info("vehicles: Gunner Plaza level {}, Gunner {:08X}, vehicle {:08X} ({}|{:06X})", level, driver, id, choice->plugin, choice->local);
    }
    auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(plaza->vehicle);
    if (!vehicle || NpcDriven(*vehicle)) return;
    const auto* config = ConfigOf(vehicle);
    if (!config || !plazaspawn::Compatible(*config) || vehicle->IsDeleted() || Destroyed(*vehicle) || owned::Owns(*vehicle)) {
        plaza->driver = 0;
        return;
    }
    auto* driver = plaza->driver ? RE::TESForm::GetFormByID<RE::Actor>(plaza->driver) : nullptr;
    if (plaza->driver && !driver) return;
    // Older saves can have retired the pilot while the intact hull is still parked in midair.
    if (!driver || driver->IsDead(true) || driver->IsDeleted()) {
        if (config->rotor && vehicle->Get3D() && SameSpace(vehicle->GetParentCell(), cell)) LetFall(*vehicle, {}, true);
        plaza->driver = 0;
        return;
    }
    auto* faction = PlazaFaction();
    if (!healthOn || !slot || vehicle->IsDisabled() || driver->IsDisabled() || !vehicle->Get3D() || !driver->Get3D() || !faction || !driver->IsInFaction(faction) ||
        !SameSpace(vehicle->GetParentCell(), player.GetParentCell()) || NpcRides(driver->GetHandle()) ||
        (drive && drive->handle == vehicle->GetHandle()) || MooringOf(*vehicle) || IsLifted(*vehicle) || CargoOf(*vehicle)) return;
    if (auto n = BoardNpc(*driver, *vehicle, *slot, true)) {
        n->post = kPlazaPost;
        n->doors = plaza->doors;
        npcDrives.push_back(std::move(*n));
        if (config->rotor) ReserveNpcDoorSlots(npcDrives.back());
        vats::SetCrewTarget(plaza->vehicle);
    }
}
