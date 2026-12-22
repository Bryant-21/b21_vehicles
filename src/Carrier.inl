// A trailer that carries a parked vehicle (Trailer::carry; rules: TrailerRules.h). Part of Vehicles.cpp.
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
    if (!CarrierOf(truck) || Laden(truck) || truck.IsDisabled() || truck.IsDeleted() || Destroyed(truck) || PlayerDrives(truck) || NpcDriven(truck)) return nullptr;
    auto* trailer = TrailerOf(truck);
    return trailer && trailer->Get3D() ? trailer : nullptr;
}

// The base form's bounds do not grow when larger wheels are fitted.
Box LoadBounds(const Trailer::Carry& deck, const Config& config, RE::TESObjectREFR& vehicle)
{
    auto box = BoundsOf(*vehicle.GetObjectReference());
    auto* root = vehicle.Get3D();
    if (!deck.ramp || !root) return box;
    const auto frame = FrameOfRef(vehicle);
    for (const auto& w : config.wheels) {
        const auto* hub = root->GetObjectByName(RE::BSFixedString(w.node));
        if (!hub) continue;
        const Vec3 centre = frame.ToLocal(ToVec(hub->world.translate)) + Vec3{w.trackOffset, w.aheadOffset, 0} * kHavokToGame;
        const float half = 0.5F * w.width * kHavokToGame, radius = w.radius * kHavokToGame;
        box.min.x = std::min(box.min.x, centre.x - half);
        box.max.x = std::max(box.max.x, centre.x + half);
        box.min.y = std::min(box.min.y, centre.y - radius);
        box.max.y = std::max(box.max.y, centre.y + radius);
    }
    return box;
}

bool Loads(const RE::TESObjectREFR& truck, RE::TESObjectREFR& vehicle)
{
    const auto* config = ConfigOf(&vehicle);
    const auto& deck = *CarrierOf(truck)->carry;
    return config && vehicle.Get3D() && !vehicle.IsDisabled() && !vehicle.IsDeleted() && !Destroyed(vehicle) && !NpcDriven(vehicle) &&
           !CargoOf(vehicle) && !MooringOf(vehicle) && !IsLifted(vehicle) && !garage::Reloading(vehicle) && Takes(deck, *config, LoadBounds(deck, *config, vehicle));
}

Vec3 LoadCenter(const RE::TESObjectREFR& truck, const RE::TESObjectREFR& trailer)
{
    const auto& deck = *CarrierOf(truck)->carry;
    return deck.ramp ? FrameOfRef(trailer).ToWorld(deck.front - Vec3{0, 0.5F * deck.length, 0}) : ToVec(trailer.data.location);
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
        return trailer && (LoadCenter(truck, *trailer) - at).Length() < kLoadReach && Loads(truck, vehicle);
    });
}

// The vehicle nearest the truck's empty trailer that it takes and nobody sits on.
RE::TESObjectREFR* LoadFor(RE::TESObjectREFR& truck)
{
    const auto* trailer = EmptyTrailer(truck);
    return trailer ? NearestVehicle(LoadCenter(truck, *trailer), kLoadReach, [&](RE::TESObjectREFR& one) { return Loads(truck, one) && !SomeoneIn(one); }) : nullptr;
}

// The trailer as this frame draws it, else where it hangs behind its parked truck.
Frame3D FrameOfTrailer(RE::TESObjectREFR& truck, const Trailer& t, const RE::TESObjectREFR* trailer)
{
    const auto *cell = truck.GetParentCell(), *own = trailer ? trailer->GetParentCell() : nullptr;
    if (cell && own && SamePlace(*cell, *own)) return FrameOfRef(*trailer);
    const auto parked = ParkedPose(ToVec(truck.data.location), truck.data.angle.z, t);
    return {parked.rotation, parked.origin};
}

bool LoadOnto(RE::TESObjectREFR& truck, RE::TESObjectREFR& vehicle)
{
    const auto& config = *ConfigOf(&vehicle);
    const auto& t = *CarrierOf(truck);
    // Takes: a dog's cart at the most, which comes again with the dog.
    if (auto* cart = config.trailer && config.trailer->dog ? TrailerOf(vehicle) : nullptr) {
        if (!MoveInventory(*cart, vehicle)) return false;
        Remove(cart->GetHandle());
        trailers.erase(vehicle.GetFormID());
    }
    const auto frame = FrameOfTrailer(truck, t, TrailerOf(truck));
    const auto box = LoadBounds(*t.carry, config, vehicle);
    const auto [here, facing] = OnFerry(frame, vehicle);
    const bool parked = t.carry->ramp && OnFlatbed(*t.carry, config, box, here, facing);
    Vec3 at = parked ? here : StandsOn(*t.carry, config, box);
    at.z = t.carry->front.z + config.stance;
    const Basis turn = parked ? RotateZ(-Heading(facing.c1)) : Basis{};
    // Warped there: the body of one set there (SetCargo) would be swept through whoever stands between.
    MoveParked(vehicle, config, frame.ToWorld(at), RefAngles(Compose(frame.axes, turn)));
    cargo.push_back({.ferry = truck.GetFormID(), .vehicle = vehicle.GetFormID(), .at = at, .turn = turn, .grid = ExteriorCell(ToVec(vehicle.data.location))});
    spdlog::info("vehicles: {} {:08X} is parked on the trailer of {:08X}", config.editorId, vehicle.GetFormID(), truck.GetFormID());
    if (!PlayerDrives(vehicle)) Notify(i18n::Format("{} is on the trailer.", garage::DisplayName(vehicle)).c_str());
    return true;
}

// Secure one parked vehicle where it stopped. Nothing else may be halfway aboard when the truck pulls away.
bool CheckFlatbed(RE::TESObjectREFR& truck, RE::TESObjectREFR& trailer, const Trailer::Carry& deck, bool secure)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !trailer.Get3D()) return false;
    const auto& ramp = *deck.ramp;
    const auto frame = FrameOfRef(trailer);
    const float half = deck.width * 0.5F;
    // The sloping section before the hinge must also be clear, but is not a parking spot.
    const Box floor{{-half, std::min(-deck.length, ramp.pivot.hinge.y - deck.front.y), -25}, {half, 0, 30}};
    RE::TESObjectREFR* parked = nullptr;
    bool clear = true;
    const bool empty = !Laden(truck);
    tes->ForEachReferenceInRange(ToNi(frame.ToWorld(ramp.pivot.hinge)), deck.length + ramp.length, [&](RE::TESObjectREFR* ref) {
        const auto* config = ref && ref != &truck && ref->Get3D() && !ref->IsDeleted() && !ref->IsDisabled() ? ConfigOf(ref) : nullptr;
        if (!config || CargoOf(*ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto [at, turn] = OnFerry(frame, *ref);
        auto box = LoadBounds(deck, *config, *ref);
        box.min.z = 0;
        box.max.z += config->stance;
        const Vec3 base = at - kUp * config->stance;
        if (AcrossRamp(ramp, box, base, turn)) clear = false;
        else if (TakesPlace(floor, deck.front, 0, box, base, Heading(turn.c1), 0)) {
            if (secure && empty && !parked && !SomeoneIn(*ref) && Loads(truck, *ref) && OnFlatbed(deck, *config, box, at, turn))
                parked = ref;
            else clear = false;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return clear && (!parked || LoadOnto(truck, *parked));
}

bool RaiseFlatbed(RE::TESObjectREFR& truck, RE::TESObjectREFR& trailer, const Trailer::Carry& deck, Flatbed& bed)
{
    if (!CheckFlatbed(truck, trailer, deck, true)) {
        if (!std::exchange(bed.toldBlocked, true)) Notify(i18n::Text("Clear the ramps and park fully on the trailer.").c_str());
        return false;
    }
    bed.ramp.down = false;
    return true;
}

void ToggleRamps(RE::TESObjectREFR& truck)
{
    if (FerryConfig(truck)) return ToggleRamp(truck);
    const auto* t = CarrierOf(truck);
    auto* trailer = t && t->carry->ramp ? TrailerOf(truck) : nullptr;
    auto* cell = trailer ? trailer->GetParentCell() : nullptr;
    if (!cell || !cell->GetbhkWorld() || !trailer->Get3D() || Destroyed(truck) || NpcDriven(truck)) return;
    auto& bed = flatbeds[truck.GetFormID()];
    bed.toldBlocked = false;
    if (bed.ramp.down) return void(RaiseFlatbed(truck, *trailer, *t->carry, bed));
    if (PlayerDrives(truck) && drive->built && Length(MotionOf(drive->built->np, BodyOf(*drive->built))->linearVelocity) > ferry::kRest)
        return Notify(i18n::Text("Stop to lower the ramps.").c_str());
    if (!CheckFlatbed(truck, *trailer, *t->carry, false)) return Notify(i18n::Text("Clear the ramps first.").c_str());
    const auto& ramp = *t->carry->ramp;
    const auto frame = FrameOfRef(*trailer);
    const auto rest = ferry::TruckRampRest(ramp, [&](float across, float behind) -> std::optional<float> {
        const auto at = frame.ToWorld(ramp.pivot.hinge + Vec3{across, -behind, 0});
        const Vec3 reach = frame.axes.c2 * (0.6F * ramp.length);
        const auto hit = PickRoundFerry(*cell, at + reach, at - reach, *trailer);
        return hit ? std::optional(Dot(*hit - at, frame.axes.c2)) : std::nullopt;
    });
    if (!rest) return Notify(i18n::Text("There is no room to lower the ramps here.").c_str());
    bed.ramp.rest = *rest;
    bed.ramp.down = true;
    spdlog::info("vehicles: {:08X} lowers trailer ramp to {:.1f} degrees", truck.GetFormID(), *rest);
}

// Keyframe both bodies while loading, so wheel casts from the load see the deck and ramp as solid ground.
bool HoldFlatbed(Drive& d, RE::TESObjectREFR& truck)
{
    auto& bed = flatbeds[truck.GetFormID()];
    if (!bed.ramp.down && bed.ramp.deg == ferry::kTruckRampUp) return false;
    if (!std::exchange(d.trailerChecked, true)) EnsureTrailer(truck, *d.config, "ramp");
    if (!TrailerOf(truck)) {
        bed.ramp.down = false;
        bed.ramp.deg = ferry::kTruckRampUp;
        d.trailerChecked = false;
        return false;
    }
    if (d.built) Unbuild(d);
    if (bed.ramp.down && Analog(d.keys).positionY != 0 && !bed.toldBlocked) {
        if (auto* trailer = TrailerOf(truck)) RaiseFlatbed(truck, *trailer, *d.config->trailer->carry, bed);
    } else if (Analog(d.keys).positionY == 0) bed.toldBlocked = false;
    return true;
}

void StepFlatbeds(float delta)
{
    for (auto it = flatbeds.begin(); it != flatbeds.end();) {
        auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(it->first);
        const auto* t = truck ? CarrierOf(*truck) : nullptr;
        if (truck && (!t || !t->carry->ramp || truck->IsDeleted())) {
            it = flatbeds.erase(it);
            continue;
        }
        auto& bed = (it++)->second;
        auto& ramp = bed.ramp;
        auto* trailer = truck && !truck->IsDisabled() ? TrailerOf(*truck) : nullptr;
        auto* root = trailer ? trailer->Get3D() : nullptr;
        if (!root) {
            ramp.node.reset();
            continue;
        }
        const auto& deck = *t->carry;
        const auto& pivot = deck.ramp->pivot;
        const bool fresh = !ramp.node || ramp.node->parent != root;
        if (fresh) {
            ramp.node.reset(root->GetObjectByName(RE::BSFixedString(pivot.node)));
            if (!ramp.node) continue;
            ramp.hinge = ramp.node->local;
            ramp.hinge.rotate = ToNi(Basis{});
        }
        const float last = std::exchange(ramp.deg, Approach(ramp.deg, ramp.down ? ramp.rest : ferry::kTruckRampUp, ferry::kRampDegPerS * delta));
        if (fresh || ramp.deg != last || PlayerDrives(*truck)) PoseRamp(ramp, pivot);
        if (ramp.down && !PlayerDrives(*truck) && !NpcDriven(*truck) && !Destroyed(*truck) && !Laden(*truck) && (bed.lookIn -= delta) <= 0) {
            bed.lookIn = kLookSeconds;
            CheckFlatbed(*truck, *trailer, deck, true);
        }
    }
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
    if (!LoadOnto(*truck, vehicle)) return false;
    d.placed = false;
    Notify(i18n::Text("Parked on the trailer. Hold E to get off.").c_str());
    return true;
}

// Off the trailer, onto clear ground behind it.
void UnloadTrailer(RE::TESObjectREFR& vehicle)
{
    const auto* load = CargoOf(vehicle);
    auto* truck = load ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(load->ferry) : nullptr;
    const auto* t = truck ? CarrierOf(*truck) : nullptr;
    if (!t) return;
    if (PlayerDrives(vehicle)) return Notify(i18n::Text("Get off to unload it.").c_str());
    const auto& config = *ConfigOf(&vehicle);
    const auto frame = FrameOfTrailer(*truck, *t, TrailerOf(*truck));
    const float heading = Heading(frame.axes.c1), length = t->carry->length;
    const auto& ramp = t->carry->ramp;
    const float rear = ramp ? ramp->pivot.hinge.y - ramp->length - BoundsOf(*vehicle.GetObjectReference()).max.y : t->carry->front.y - 1.5F * length;
    const auto place = FindUnstuck(vehicle, frame.ToWorld({0, rear - kUnstuckGap, 0}), heading);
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
        const auto* config = ConfigOf(vehicle);
        const bool gone = !config || vehicle->IsDeleted() || vehicle->IsDisabled();
        const bool pushed = PlayerDrives(*vehicle) && Analog(drive->keys).positionY != 0.0F;
        c.rested = c.rested || !pushed;
        if (pushed && c.rested && t && t->carry->ramp) {
            const auto& ramp = flatbeds[c.ferry].ramp;
            if (!ramp.down || ramp.deg != ramp.rest) {
                c.rested = false;
                Notify(i18n::Text("Lower the trailer ramps before driving off.").c_str());
            }
        }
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
        if (t->carry->ramp) c.at.z = t->carry->front.z + config->stance;
        else c.at = StandsOn(*t->carry, *config, BoundsOf(*vehicle->GetObjectReference()));
        SetCargo(c, *vehicle, *truck, FrameOfTrailer(*truck, *t, trailer), root != nullptr);
        return false;
    });
}
