// A vehicle towed behind a tow truck (rules: TowRules.h). Part of Vehicles.cpp.
//
// It is one of `lifted` (Lift.inl), so whatever asks whether a vehicle hangs on a hook has its answer, but it stays on when its
// truck is parked, saved or moved, whoever drives it, until it is set down or the truck is gone.

RE::TESObjectREFR* TowTruckOf(const Lifted& l) { return l.tow ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.tow->truck) : nullptr; }

Lifted* TowedBy(const RE::TESObjectREFR& truck)
{
    const auto found = std::ranges::find_if(lifted, [id = truck.GetFormID()](const Lifted& l) { return l.tow && l.tow->truck == id; });
    return found != lifted.end() ? &*found : nullptr;
}

tow::Rig RigOf(RE::TESObjectREFR& vehicle, const Config& config, bool front)
{
    std::vector<Vec3> hubs;
    if (auto* root = vehicle.Get3D()) {
        const auto frame = FrameOfRef(vehicle);
        for (const auto& w : config.wheels)
            if (const auto* hub = root->GetObjectByName(RE::BSFixedString(w.node))) hubs.push_back(frame.ToLocal(ToVec(hub->world.translate)));
    }
    return tow::RigOf(BoundsOf(*vehicle.GetObjectReference()), hubs, -config.stance, config.wheels.empty() ? 0.0F : config.wheels.front().radius * kHavokToGame, front);
}

struct TowHook {
    Vec3 at;
    float heading = 0;
};

std::optional<TowHook> HookOf(const RE::TESObjectREFR& truck, const Config& config)
{
    auto* root = truck.Get3D();
    const auto* node = root ? root->GetObjectByName(RE::BSFixedString(config.hook.node)) : nullptr;
    if (!node) return std::nullopt;
    return TowHook{ToVec(node->world.translate), Heading(FromNi(root->world.rotate).c1)};
}

// The boom of a truck nobody drives, which a load finds up: its 3D is new.
void PoseBoom(RE::NiAVObject& root, const Config& config, float position)
{
    const auto& lift = config.lift;
    auto* boom = root.GetObjectByName(RE::BSFixedString(lift.node));
    if (!boom) return;
    const float angle = position * lift.maxDeg * kDegToRad;
    if (auto* level = root.GetObjectByName(RE::BSFixedString(lift.levelNode))) level->local.rotate = ToNi(RotateX(-angle));
    boom->local.rotate = ToNi(RotateX(angle));
    UpdateNode(boom);
    for (const auto& c : lift.cylinders)
        if (auto* node = root.GetObjectByName(RE::BSFixedString(c.node))) {
            node->local.rotate = ToNi(StretchCylinder(ToVec(node->local.translate), c.attach, ToVec(boom->local.translate), angle));
            UpdateNode(node);
        }
}

std::string RefusalText(tow::Refusal why)
{
    switch (why) {
    case tow::Refusal::kNotTowable: return i18n::Text("It cannot be towed.");
    case tow::Refusal::kTooHeavy: return i18n::Text("It is too heavy to tow.");
    case tow::Refusal::kTooBig: return i18n::Text("It is too big to tow.");
    case tow::Refusal::kTrailer: return i18n::Text("It has a trailer of its own.");
    case tow::Refusal::kCarried: return i18n::Text("It is already being carried.");
    case tow::Refusal::kRidden: return i18n::Text("Someone is in it.");
    case tow::Refusal::kNone: break;
    }
    return {};
}

struct TowFind {
    RE::TESObjectREFR* vehicle = nullptr;
    tow::Rig rig;
    std::string why;
};

// The vehicle whose bumper is nearest the hook, or why there is none to take.
TowFind FindTow(RE::TESObjectREFR& truck, const Config& config, const TowHook& hook)
{
    constexpr float kLongest = 900.0F;
    TowFind best;
    float nearest = std::numeric_limits<float>::max();
    if (auto* tes = RE::TES::GetSingleton())
        tes->ForEachReferenceInRange(ToNi(hook.at), kLongest, [&](RE::TESObjectREFR* one) {
            const auto* load = one && one != &truck && one->Get3D() && !one->IsDeleted() && !one->IsDisabled() && !garage::Reloading(*one) ? ConfigOf(one) : nullptr;
            if (!load) return RE::BSContainer::ForEachResult::kContinue;
            const auto frame = FrameOfRef(*one);
            const Box box = BoundsOf(*one->GetObjectReference());
            for (const bool front : {true, false}) {
                const auto rig = RigOf(*one, *load, front);
                const auto fit = tow::FitOf(rig, frame.at, frame.axes, hook.at, hook.heading);
                const float off = (frame.ToWorld(rig.attach) - hook.at).Length();
                if (fit == tow::Fit::kFar || off >= nearest) continue;
                nearest = off;
                const auto refusal = tow::RefusalOf(config.hook, *load, box, SomeoneIn(*one), CargoOf(*one) || MooringOf(*one) || IsLifted(*one));
                best = {refusal == tow::Refusal::kNone && fit == tow::Fit::kFits ? one : nullptr, rig,
                    refusal != tow::Refusal::kNone ? RefusalText(refusal) : i18n::Text("Line up with its front or its rear.")};
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
    if (best.why.empty()) best.why = i18n::Text("Back up to a vehicle first.");
    return best;
}

void HookOn(RE::TESObjectREFR& truck, const TowFind& found, const TowHook& hook)
{
    auto& ref = *found.vehicle;
    const auto id = ref.GetFormID();
    if (const auto falls = fallingWrecks.find(id); falls != fallingWrecks.end()) {
        LetGo(ref, falls->second);
        fallingWrecks.erase(falls);
    }
    const auto frame = FrameOfRef(ref);
    Lifted l{.vehicle = id, .held = false, .box = BoundsOf(*ref.GetObjectReference()), .tow = TowState{.truck = truck.GetFormID(), .towed = tow::Take(found.rig, frame.at, frame.axes, hook.at)}};
    l.stand = {frame.at, UprightHeading(frame.axes), frame.axes};
    l.rest = {frame.at, frame.axes};
    l.grid = ExteriorCell(frame.at);
    lifted.push_back(std::move(l));
    // Unloaded with the place its truck leaves by fast travel, it could not be brought along.
    owned::Keep(ref);
    spdlog::info("vehicles: {:08X} tows {} {:08X} by its {}", truck.GetFormID(), ConfigOf(&ref)->editorId, id, found.rig.front ? "front" : "rear");
}

// Off the hook where it is; StepLifted brings it to the ground.
void Unhook(Lifted& l)
{
    spdlog::info("vehicles: {:08X} let go of {:08X}", l.tow->truck, l.vehicle);
    l.tow.reset();
}

void UnhookFrom(const RE::TESObjectREFR& truck)
{
    if (auto* l = TowedBy(truck)) Unhook(*l);
}

void SpinTowedWheels(RE::NiAVObject& root, const Config& config, TowState& t)
{
    if (t.root.get() != &root) {
        t.root.reset(&root);
        t.wheels.clear();
        const auto frame = Frame3D{FromNi(root.world.rotate), ToVec(root.world.translate)};
        const float middle = (t.towed.rig.lifted.y + t.towed.rig.axle.y) * 0.5F;
        for (const auto& w : config.wheels) {
            auto* node = root.GetObjectByName(RE::BSFixedString(w.node));
            if (node && (frame.ToLocal(ToVec(node->world.translate)).y > middle) != t.towed.rig.front) t.wheels.emplace_back(RE::NiPointer<RE::NiAVObject>(node), FromNi(node->local.rotate));
        }
    }
    for (const auto& [node, rest] : t.wheels) {
        const Basis axes = node->parent ? Compose(Transposed(FromNi(root.world.rotate)), FromNi(node->parent->world.rotate)) : Basis{};
        node->local.rotate = ToNi(Compose(Compose(Transposed(axes), Compose(RotateX(-t.towed.spin), axes)), rest));
        UpdateNode(node.get());
    }
}

// One frame of a towed vehicle: after its truck's own while the player drives that, else with the other lifts. True once it is
// no longer the hook's business.
bool StepTowed(Lifted& l, float delta)
{
    constexpr float kFetchSeconds = 1.0F, kRestSeconds = 0.25F;
    auto& t = *l.tow;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.vehicle);
    auto* truck = TowTruckOf(l);
    // Either may be out of the form table while it is not loaded.
    if (!ref || !truck) return false;
    if (garage::Reloading(*ref) || garage::Reloading(*truck)) return false;
    const auto &config = *ConfigOf(ref), *puller = ConfigOf(truck);
    if (ref->IsDeleted() || ref->IsDisabled()) return true;
    if (PlayerDrives(*ref) || NpcDriven(*ref)) return GiveBackGroups(l, *ref), true;
    if (!puller || !puller->hook.tow || truck->IsDeleted() || truck->IsDisabled() || Destroyed(*truck)) {
        Unhook(l);
        return !ref->Get3D() ? (SetDown(l, *ref, config), true) : false;
    }
    auto* root = truck->Get3D();
    const auto* cell = truck->GetParentCell();
    if (!root || !cell || cell->IsInterior() || !cell->worldSpace) return false;
    const bool driven = PlayerDrives(*truck) || NpcDriven(*truck);
    if (std::exchange(t.truckRoot, RE::NiPointer<RE::NiAVObject>(root)).get() != root && !driven) PoseBoom(*root, *puller, puller->hook.tow->carry);
    const auto hook = HookOf(*truck, *puller);
    if (!hook) return false;

    const Vec3 at = ToVec(truck->data.location);
    const bool moved = t.lastTruck && tow::Moved((at - *t.lastTruck).Length(), delta);
    t.lastTruck = at;
    const auto* own = ref->GetParentCell();
    const bool apart = !own || own->IsInterior() || own->worldSpace != cell->worldSpace;
    if (moved || apart) {
        t.towed = tow::Behind(t.towed.rig, hook->at, hook->heading);
        t.towed.axle.z = at.z - puller->stance;
        l.warp = true;
    }
    auto* bodies = cell->GetbhkWorld();
    if (!ref->Get3D() || apart) {
        // Left behind when its truck went somewhere else: it is brought along, and its 3D takes a few frames.
        // That comes with its own collision group: joined to the truck's anew, or the two would throw each other.
        l.group = kNoGroup;
        if ((t.fetchIn -= delta) > 0.0F) return false;
        const auto to = t.towed = tow::Behind(t.towed.rig, hook->at, hook->heading);
        l.warp = true;
        const RE::NiPoint3 angles{0, 0, to.heading};
        const Vec3 spot = Vec3{to.axle.x, to.axle.y, at.z - puller->stance + config.stance} - RotateZ(-to.heading).Apply({0, to.rig.axle.y, 0});
        if (apart || (ToVec(ref->data.location) - spot).Length() > hook::kSlipDistance) {
            t.fetchIn = kFetchSeconds;
            PutOut(*ref);
            ref->SetAngleOnReference(angles);
            MoveTo(*ref, *cell->worldSpace, spot, angles);
            spdlog::info("vehicles: towed {:08X} is brought along behind {:08X}", l.vehicle, l.tow->truck);
        }
        return false;
    }
    if (!bodies) return false;
    if (!driven) GiveBackGroups(l, *ref);
    else if (l.group == kNoGroup && !Destroyed(*ref)) l.group = JoinGroup(ref);
    if (Destroyed(*ref) && l.parts.root.get() != ref->Get3D()) {
        l.parts.held.clear();
        HoldBodies(bodies->m_worldNP.get(), *ref->Get3D(), l.parts.held);
        l.parts.root.reset(ref->Get3D());
    }

    const auto ground = [&](Vec3 foot) -> std::optional<float> {
        constexpr float kStep = 60.0F, kDrop = 300.0F;
        const auto hit = PickSolid(*ref->GetParentCell(), foot + kUp * kStep, foot - kUp * kDrop, [&](RE::TESObjectREFR* under) { return VehicleOf(under) == truck || !HoldsUp(*ref, under); });
        return hit ? std::optional(hit->first.z) : std::nullopt;
    };
    const auto feet = tow::Feet(t.towed);
    const Vec3 last = l.stand.at;
    const auto pulled = tow::Step(t.towed, hook->at, hook->heading, {ground(feet[0]), ground(feet[1])}, ground(l.stand.at + l.stand.axes.Apply(t.towed.rig.lifted)), delta);
    l.stand = pulled.stand;
    l.velocity = l.warp || delta <= 0.0F ? Vec3{} : (l.stand.at - last) * (1.0F / delta);
    t.down = pulled.down;
    if ((l.restIn -= delta) <= 0.0F) {
        l.restIn = kRestSeconds;
        if (const auto rest = RestOf(*ref, config, l.stand.at, l.stand.heading, truck)) l.rest = *rest;
    }
    // Under a parked truck it lies still, once it has.
    const bool still = !driven && (l.stand.at - last).Length() < 0.01F;
    t.still = still ? t.still + delta : 0.0F;
    if (t.still > kSettled && !l.warp) return false;
    SetLifted(l, *ref);
    if (auto* body = ref->Get3D(); body && !Destroyed(*ref)) SpinTowedWheels(*body, config, t);
    return false;
}

// At the wheel, after the boom was posed (UpdateLift): the fire key lets it down to take the vehicle behind or to set down the
// one it tows, and it comes up by itself.
void UpdateTow(Drive& d, RE::TESObjectREFR& truck, float delta)
{
    const auto& config = *d.config;
    const auto& tow = *config.hook.tow;
    const auto hook = HookOf(truck, config);
    if (!hook) return;
    auto* load = TowedBy(truck);
    if (std::exchange(d.hookAsked, false)) {
        if (d.lowering) d.lowering = false;
        else if (load) d.lowering = true;
        else {
            const auto found = FindTow(truck, config, *hook);
            d.lowering = found.vehicle != nullptr;
            if (!found.vehicle) {
                spdlog::info("vehicles: {:08X} tows nothing: {}", truck.GetFormID(), found.why);
                Notify(found.why.c_str());
            }
        }
    }
    if (load) {
        auto& l = *load;
        if (StepTowed(l, delta)) std::erase_if(lifted, [id = l.vehicle](const Lifted& one) { return one.vehicle == id; });
        else if (l.tow && d.lowering && (l.tow->down || d.lift.position >= 1.0F)) {
            Unhook(l);
            d.lowering = false;
            Notify(i18n::Text("Vehicle set down").c_str());
        }
    } else if (d.lowering && d.lift.position >= 1.0F) {
        d.lowering = false;
        const auto found = FindTow(truck, config, *hook);
        if (found.vehicle) HookOn(truck, found, *hook);
        Notify((found.vehicle ? i18n::Text("Load hooked") : found.why).c_str());
    }
    const float target = tow::BoomTarget(tow, d.lowering, TowedBy(truck) != nullptr), gap = target - d.lift.position;
    d.lift.held = std::abs(gap) > delta / config.lift.seconds;
    if (d.lift.held) d.lift.direction = gap > 0.0F ? 1.0F : -1.0F;
    else d.lift.position = target;
}

struct SavedTow {
    std::uint32_t truck = 0, vehicle = 0;
    bool front = true;
};
// The loaded game's, until both vehicles have their 3D.
std::vector<SavedTow> savedTows;

constexpr std::uint32_t kTowRecord = 'TOWD';

void SaveTows(const F4SE::SerializationInterface* serial)
{
    auto rows = savedTows;
    for (const auto& l : lifted)
        if (l.tow) rows.push_back({l.tow->truck, l.vehicle, l.tow->towed.rig.front});
    if (rows.empty() || !serial->OpenRecord(kTowRecord, 1)) return;
    for (const auto& row : rows)
        for (const std::uint32_t value : {row.truck, row.vehicle, std::uint32_t{row.front}}) serial->WriteRecordData(value);
}

bool LoadTows(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kTowRecord) return false;
    if (version != 1) return true;
    for (std::uint32_t read = 0; read + 12 <= length; read += 12) {
        std::uint32_t row[3]{};
        if (serial->ReadRecordData(row) != sizeof(row)) break;
        const auto truck = serial->ResolveFormID(row[0]), vehicle = serial->ResolveFormID(row[1]);
        if (truck && vehicle) savedTows.push_back({*truck, *vehicle, row[2] != 0});
    }
    return true;
}

void RevertTows() { savedTows.clear(); }

// The loaded game's tows go back on their hooks once both vehicles stand there.
void ResumeTows()
{
    std::erase_if(savedTows, [](const SavedTow& s) {
        auto *truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(s.truck), *ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(s.vehicle);
        if (!truck || !ref || !truck->Get3D() || !ref->Get3D()) return false;
        const auto *puller = ConfigOf(truck), *config = ConfigOf(ref);
        if (!puller || !puller->hook.tow || !config || TowedBy(*truck) || IsLifted(*ref) || Destroyed(*truck)) return true;
        PoseBoom(*truck->Get3D(), *puller, puller->hook.tow->carry);
        const auto hook = HookOf(*truck, *puller);
        if (!hook) return true;
        HookOn(*truck, {ref, RigOf(*ref, *config, s.front), {}}, *hook);
        return true;
    });
}

// The tows whose truck the player is not driving (UpdateTow).
void StepTows(float delta)
{
    ResumeTows();
    std::vector<std::uint32_t> towed;
    for (const auto& l : lifted)
        if (const auto* truck = TowTruckOf(l); l.tow && !(truck && PlayerDrives(*truck) && drive->built)) towed.push_back(l.vehicle);
    for (const auto id : towed) {
        const auto found = std::ranges::find(lifted, id, &Lifted::vehicle);
        if (found != lifted.end() && StepTowed(*found, delta)) std::erase_if(lifted, [id](const Lifted& l) { return l.vehicle == id; });
    }
}
