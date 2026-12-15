// A trailer that carries a parked motorcycle (Trailer::carry; rules: TrailerRules.h). Part of Vehicles.cpp.
//
// What stands on it is cargo, as on a ferry (Ferry.inl), listed under its truck: a trailer left behind is replaced
// (EnsureTrailer), and the new one has its load. Whoever gets on it stays aboard until they ride off.

constexpr float kLoadReach = 450.0F;

void Ground(RE::TESObjectREFR& ref, const Config& config);

// The truck's trailer, if it carries a vehicle.
const Trailer* CarrierOf(const RE::TESObjectREFR& truck)
{
    const auto* config = ConfigOf(&truck);
    return config && config->trailer && config->trailer->carry ? config->trailer.get() : nullptr;
}

bool IsTrailered(const RE::TESObjectREFR& vehicle)
{
    const auto* c = CargoOf(vehicle);
    const auto* truck = c ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(c->ferry) : nullptr;
    return truck && !FerryConfig(*truck);
}

// What stands on the truck's trailer.
RE::TESObjectREFR* LoadOf(const RE::TESObjectREFR& truck)
{
    const auto found = CarrierOf(truck) ? std::ranges::find(cargo, truck.GetFormID(), &Cargo::ferry) : cargo.end();
    return found != cargo.end() ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->vehicle) : nullptr;
}

// The truck's trailer, standing empty and still.
RE::TESObjectREFR* EmptyTrailer(RE::TESObjectREFR& truck)
{
    if (!CarrierOf(truck) || std::ranges::contains(cargo, truck.GetFormID(), &Cargo::ferry) || truck.IsDisabled() || truck.IsDeleted() || PlayerDrives(truck) || NpcDriven(truck)) return nullptr;
    auto* trailer = TrailerOf(truck);
    return trailer && trailer->Get3D() ? trailer : nullptr;
}

bool Loads(const RE::TESObjectREFR& truck, RE::TESObjectREFR& vehicle)
{
    const auto* config = ConfigOf(&vehicle);
    return config && Takes(*CarrierOf(truck)->carry, *config, BoundsOf(*vehicle.GetObjectReference())) && vehicle.Get3D() && !vehicle.IsDisabled() && !vehicle.IsDeleted() &&
           !Destroyed(vehicle) && !NpcDriven(vehicle) && !CargoOf(vehicle) && !IsLifted(vehicle) && !garage::Reloading(vehicle);
}

// The nearest vehicle to `at` that `takes` takes.
template <class Accepts>
RE::TESObjectREFR* NearestVehicle(Vec3 at, float reach, Accepts&& takes)
{
    RE::TESObjectREFR* best = nullptr;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return best;
    tes->ForEachReferenceInRange(ToNi(at), reach, [&](RE::TESObjectREFR* one) {
        if (const float off = one ? (ToVec(one->data.location) - at).Length() : reach; off < reach && ConfigOf(one) && takes(*one)) best = one, reach = off;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// The truck whose empty trailer is nearest the vehicle and takes it.
RE::TESObjectREFR* CarrierFor(RE::TESObjectREFR& vehicle)
{
    // A trailer's middle from its truck's, at the most.
    constexpr float kBehind = 700.0F;
    const Vec3 at = ToVec(vehicle.data.location);
    return NearestVehicle(at, kLoadReach + kBehind, [&](RE::TESObjectREFR& truck) {
        const auto* trailer = &truck != &vehicle ? EmptyTrailer(truck) : nullptr;
        return trailer && (ToVec(trailer->data.location) - at).Length() < kLoadReach && Loads(truck, vehicle);
    });
}

// The vehicle nearest the truck's empty trailer that it takes and nobody sits on.
RE::TESObjectREFR* LoadFor(RE::TESObjectREFR& truck)
{
    const auto* trailer = EmptyTrailer(truck);
    return trailer ? NearestVehicle(ToVec(trailer->data.location), kLoadReach, [&](RE::TESObjectREFR& one) { return Loads(truck, one) && !SomeoneIn(one); }) : nullptr;
}

// The trailer as this frame draws it, else where it hangs behind its parked truck.
Frame3D FrameOfTrailer(RE::TESObjectREFR& truck, const Trailer& t, const RE::TESObjectREFR* trailer)
{
    const auto *cell = truck.GetParentCell(), *own = trailer ? trailer->GetParentCell() : nullptr;
    if (cell && own && SamePlace(*cell, *own)) return FrameOfRef(*trailer);
    const auto parked = ParkedPose(ToVec(truck.data.location), truck.data.angle.z, t);
    return {parked.rotation, parked.origin};
}

void LoadOnto(RE::TESObjectREFR& truck, RE::TESObjectREFR& vehicle)
{
    const auto& config = *ConfigOf(&vehicle);
    const auto& t = *CarrierOf(truck);
    // Takes: a dog's cart at the most, which comes again with the dog.
    if (auto* cart = TrailerOf(vehicle)) {
        Remove(cart->GetHandle());
        trailers.erase(vehicle.GetFormID());
    }
    const auto frame = FrameOfTrailer(truck, t, TrailerOf(truck));
    // Warped there: the body of one set there (SetCargo) would be swept through whoever stands between.
    MoveParked(vehicle, config, frame.ToWorld(StandsOn(*t.carry, config, BoundsOf(*vehicle.GetObjectReference()))), RefAngles(frame.axes));
    cargo.push_back({.ferry = truck.GetFormID(), .vehicle = vehicle.GetFormID(), .grid = ExteriorCell(ToVec(vehicle.data.location))});
    spdlog::info("vehicles: {} {:08X} is parked on the trailer of {:08X}", config.editorId, vehicle.GetFormID(), truck.GetFormID());
    if (!PlayerDrives(vehicle)) Notify(i18n::Format("{} is on the trailer.", garage::DisplayName(vehicle)).c_str());
}

// The land key beside an empty trailer: the driven vehicle onto it, its driver aboard.
bool ParkOnTrailer(Drive& d, RE::TESObjectREFR& vehicle)
{
    auto* truck = CarrierFor(vehicle);
    if (!truck) return false;
    Unbuild(d);
    d.felt = {};
    d.throttle = 0.0F;
    d.dockPrompt.clear();
    LoadOnto(*truck, vehicle);
    d.placed = false;
    Notify(i18n::Text("Parked on the trailer. Hold E to get off.").c_str());
    return true;
}

// Off the trailer, onto clear ground behind it.
void UnloadTrailer(RE::TESObjectREFR& vehicle)
{
    auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(CargoOf(vehicle)->ferry);
    const auto* t = CarrierOf(*truck);
    if (!t) return;
    if (PlayerDrives(vehicle)) return Notify(i18n::Text("Get off to unload it.").c_str());
    const auto& config = *ConfigOf(&vehicle);
    const auto frame = FrameOfTrailer(*truck, *t, TrailerOf(*truck));
    const float heading = Heading(frame.axes.c1), length = t->carry->length;
    const auto place = FindUnstuck(vehicle, frame.ToWorld({0, t->carry->front.y - 1.5F * length - kUnstuckGap, 0}), heading);
    if (!place) return Notify(i18n::Text("No clear ground nearby to set the vehicle on.").c_str());
    MoveParked(vehicle, config, place->origin, RefAngles(place->axes));
    Ground(vehicle, config);
    spdlog::info("vehicles: {} {:08X} is unloaded from the trailer of {:08X}", config.editorId, vehicle.GetFormID(), truck->GetFormID());
    Notify(i18n::Format("{} is off the trailer.", garage::DisplayName(vehicle)).c_str());
}

// Each frame, after the trucks have moved: every load where it stands on its trailer. One whose rider rides off is let go there, and
// one whose trailer is gone is set on the ground once that is out of the way.
void CarryLoads()
{
    std::erase_if(cargo, [](Cargo& c) {
        auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.ferry);
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.vehicle);
        // Either may be out of the form table while it is not loaded.
        if (!truck || !vehicle || FerryConfig(*truck) || garage::Reloading(*truck) || garage::Reloading(*vehicle)) return false;
        auto* root = vehicle->Get3D();
        auto* collision = root ? Chassis(root) : nullptr;
        const std::uint32_t group = collision && collision->GetBody() ? collision->GetBody()->m_collisionFilterInfo >> 16 : kNoGroup;
        const auto giveBack = [&] {
            if (const auto own = std::exchange(c.group, kNoGroup); own != kNoGroup && group == kCameraGroup) RE::bhkWorld::SetCollisionGroup(root, own, true, true);
        };
        const auto* t = truck->IsDeleted() || truck->IsDisabled() ? nullptr : CarrierOf(*truck);
        const bool gone = vehicle->IsDeleted() || vehicle->IsDisabled();
        const bool pushed = PlayerDrives(*vehicle) && Analog(drive->keys).positionY != 0.0F;
        c.rested = c.rested || !pushed;
        // A wreck comes down by itself (WreckFall.inl).
        const bool leaves = Destroyed(*vehicle) || NpcDriven(*vehicle) || (pushed && c.rested);
        if (!t || gone || leaves) {
            giveBack();
            if (!gone && !leaves) {
                if (const auto* trailer = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.trailer)) Park(*vehicle, *trailer);
                else Settle(c.vehicle);
            }
            spdlog::info("vehicles: {:08X} is off the trailer of {:08X} ({})", c.vehicle, c.ferry, gone ? "gone" : leaves ? "ridden off or wrecked" : "no trailer");
            return true;
        }
        auto* trailer = TrailerOf(*truck);
        if (trailer) c.trailer = trailer->GetFormID();
        // Hitched to a driven truck the trailer is a dynamic body, which one standing in it would throw: they share its group.
        if (!PlayerDrives(*truck)) giveBack();
        else if (group != kNoGroup && group != kCameraGroup) {
            c.group = group;
            RE::bhkWorld::SetCollisionGroup(root, kCameraGroup, true, true);
        }
        c.at = StandsOn(*t->carry, *ConfigOf(vehicle), BoundsOf(*vehicle->GetObjectReference()));
        c.turn = RotateZ(0);
        SetCargo(c, *vehicle, *truck, FrameOfTrailer(*truck, *t, trailer), root != nullptr);
        return false;
    });
}
