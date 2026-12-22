// A home belongs to the first surviving ship of its type in the ownership list, including older saves with several.
struct ShipHome {
    const RE::TESFurniture* base;
    const ShipCabin* home;
    std::uint32_t hatch, marker, arrival;
    std::vector<std::uint32_t> exits;
    std::optional<HomePlace> at, marked;
    float timer = 0;
    std::optional<float> held;
};
std::vector<ShipHome> shipHomes;

void RegisterShipHome(const RE::TESFurniture& base, const ShipCabin& home)
{
    const auto id = [](const FormKey& key) {
        const auto* ref = fusionframework::forms::LookupForm<RE::TESObjectREFR>(key.local, key.plugin);
        return ref ? ref->GetFormID() : 0u;
    };
    ShipHome ship{&base, &home, id(home.hatch), id(home.marker), id(home.arrival)};
    const auto missing = [&](const FormKey& key) {
        spdlog::warn("vehicles: {:08X} has no walk-in home: {}|{:06X} is not a loaded reference", base.GetFormID(), key.plugin, key.local);
    };
    if (!ship.hatch) return missing(home.hatch);
    if (!ship.marker) return missing(home.marker);
    if (!ship.arrival) return missing(home.arrival);
    for (const auto& exit : home.exits) {
        const auto door = id(exit);
        if (!door) return missing(exit);
        ship.exits.push_back(door);
    }
    shipHomes.push_back(std::move(ship));
}

void ResetShipHomes()
{
    for (auto& ship : shipHomes) {
        ship.at.reset();
        ship.marked.reset();
        ship.held.reset();
        ship.timer = 0;
    }
}

RE::TESObjectREFR* ShipHatch(const RE::TESObjectREFR& vehicle)
{
    for (const auto& ship : shipHomes)
        if (ship.at && ship.at->ship == vehicle.GetFormID()) return RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.hatch);
    return nullptr;
}

void ShipWaysOut(std::vector<WayOut>& ways)
{
    for (const auto& ship : shipHomes) {
        const auto* door = ship.at ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.hatch) : nullptr;
        for (const auto id : ship.exits)
            if (auto* exit = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id))
                ways.push_back({exit, door, ship.home->door, ship.home->deck});
    }
}

void AddToMap(RE::TESObjectREFR& marker);
void WaitForDeck(RE::PlayerCharacter& player, const RE::TESObjectREFR& ship, std::optional<float>& held, float delta);

void TendShipHomes(RE::PlayerCharacter& player, bool teleported, float delta)
{
    if (shipHomes.empty()) return;
    const auto owners = owned::Ids();
    for (auto& ship : shipHomes) {
        auto* hatch = RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.hatch);
        auto* marker = RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.marker);
        auto* arrival = RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.arrival);
        if (!hatch || !marker || !arrival) continue;
        const auto usable = [&](RE::TESObjectREFR* candidate) {
            return candidate && std::ranges::contains(owners, candidate->GetFormID()) && candidate->GetObjectReference() == ship.base &&
                !candidate->IsDeleted() && !candidate->IsDisabled() && !Destroyed(*candidate);
        };
        // The one the player drives, then the one it is on; after a load the nearest, else the first owned.
        const auto driven = drive && drive->config->cabin ? drive->handle.get() : nullptr;
        RE::TESObjectREFR* ref = usable(driven.get()) ? driven.get() : nullptr;
        if (auto* kept = ship.at ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.at->ship) : nullptr; !ref && usable(kept)) ref = kept;
        if (!ref) {
            const auto* here = player.GetParentCell();
            float best = std::numeric_limits<float>::max();
            for (const auto id : owners) {
                auto* candidate = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
                if (!usable(candidate)) continue;
                const auto* cell = candidate->GetParentCell();
                const float away = here && cell && !here->IsInterior() && cell->worldSpace == here->worldSpace
                    ? (ToVec(candidate->data.location) - ToVec(player.data.location)).Length()
                    : std::numeric_limits<float>::max() / 2;
                if (ref && away >= best) continue;
                ref = candidate;
                best = away;
            }
        }
        if (!ref) {
            if (ship.at) spdlog::info("vehicles: hatch {:08X} is put away: no owned ship of its kind is left", ship.hatch);
            for (auto* fixture : {hatch, marker})
                if (!fixture->IsDisabled() && airship::DoorCell(fixture->GetParentCell(), fixture->GetSaveParentCell())) fixture->Disable();
            ship.at.reset();
            ship.marked.reset();
            continue;
        }
        // A ship outside the loaded grid still has a saved exterior cell when the player loads inside its cabin.
        const auto* cell = airship::DoorCell(ref->GetParentCell(), ref->GetSaveParentCell());
        auto* world = cell ? cell->worldSpace : nullptr;
        if (!world) continue;
        // Under way the reference records only the heading. Its hull pitches and rolls with the water.
        const auto* root = ref->Get3D();
        const auto angles = root ? RefAngles(FromNi(root->world.rotate)) : ToVec(ref->data.angle);
        const auto origin = root ? ToVec(root->world.translate) : ToVec(ref->data.location);
        const HomePlace now{ref->GetFormID(), world->GetFormID(), origin, angles.z, angles.x, angles.y};
        if (!ship.at || ship.at->ship != now.ship)
            spdlog::info("vehicles: hatch {:08X} goes on {:08X} at {:.0f} {:.0f} {:.0f}", ship.hatch, now.ship, origin.x, origin.y, origin.z);
        // The moving hatch's separate collision presses the submarine's stern underwater.
        if (drive && !drive->standing && drive->handle == ref->GetHandle() && drive->config->boat && drive->config->boat->dive) {
            if (!hatch->IsDisabled()) hatch->Disable();
        } else if (ship.at != now || hatch->IsDisabled()) {
            PlaceOnShip(*hatch, *world, now, ship.home->door);
            if (hatch->IsDisabled()) {
                hatch->Enable(false);
                ship.timer = 0;
            }
        }
        ship.at = now;
        const bool arrived = !ship.marked || ship.marked->world != now.world || ship.marked->ship != now.ship;
        if (arrived || (ship.timer -= delta) <= 0) {
            ship.timer = kHomeMarkerSeconds;
            if (ship.marked != now) {
                PlaceOnShip(*marker, *world, now, {});
                // The player stands upright even on a sloping deck.
                const auto& deck = ship.home->deck;
                PlaceOnShip(*arrival, *world, {now.ship, now.world, OnShip(now, deck), now.heading + deck.heading}, {});
                if (marker->IsDisabled()) marker->Enable(false);
                if (arrived) AddToMap(*marker);
                owned::HomeMarkerMoved();
                ship.marked = now;
            }
            if (auto* data = marker->GetMapMarkerData()) {
                const auto name = garage::DisplayName(*ref);
                if (const char* old = data->fullName.c_str(); !old || name != old) data->fullName = std::string_view(name);
            }
        }
        const auto* here = player.GetParentCell();
        if (teleported && here && here->worldSpace == world && (ToVec(player.data.location) - OnShip(now, ship.home->deck)).Length() < 250.0F)
            ship.held = 0.0F;
        WaitForDeck(player, *ref, ship.held, delta);
    }
}
