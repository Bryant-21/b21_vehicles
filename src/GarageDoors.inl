// The workshop garages' doors (rules: GarageDoorRules.h). Part of Vehicles.cpp.
//
// The garage doors open by themselves for whoever comes up to them (on E with bAutoGarageDoors off), the side door on E. Each panel's and leaf's keyframed body follows its
// node, as a ferry's ramps do.

struct GarageDoor {
    garagedoor::Doorway way;
    std::array<RE::NiPointer<RE::NiAVObject>, garagedoor::kPanels> panels;
    std::array<RE::NiTransform, garagedoor::kPanels> shut;
    float lift = 0;
    // `asked` open by someone near, or on E; a vehicle under it keeps it `open`.
    bool asked = false, open = false, blocked = false;
    // Seconds since it last moved: its panels are set down for a moment longer, so no body keeps the last move's speed.
    float still = kSettled;
};
struct SideDoor {
    RE::NiPointer<RE::NiAVObject> leaf;
    RE::NiTransform shut;
    float deg = 0, scale = 1;
    bool open = false;
    float still = kSettled;
};
struct GarageDoors {
    std::uint32_t garage = 0;
    // The 3D the panels were found in, still shut then.
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<GarageDoor> doors;
    SideDoor side;
};
std::vector<GarageDoors> garageDoors;

// What of a garage the player looks at: none, its terminal, or a door they can open, by what asks it open.
struct AimedAt {
    bool any = false;
    bool* door = nullptr;
};
AimedAt AimedPart(const RE::TESObjectREFR& ref)
{
    const auto kind = BayKind(ref);
    const auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* camera = RE::PlayerCamera::GetSingleton();
    if (garagedoor::DoorwaysOf(kind).empty() || !player || !camera || !camera->cameraRoot) return {};
    const Vec3 eye = ToVec(camera->cameraRoot->world.translate), look = FromNi(camera->cameraRoot->world.rotate).c1;
    // From the player's chest: the third-person camera stands well behind it.
    constexpr float kReach = 220.0F, kChest = 90.0F;
    const Vec3 at = ToVec(player->data.location);
    AimedAt out;
    float nearest = std::numeric_limits<float>::max();
    const auto aim = [&](const Box& box, const Frame3D& frame, bool* door) {
        const auto enters = RayEnters(box, frame.ToLocal(eye), frame.axes.ApplyInverse(look));
        if (!enters || *enters >= nearest || (eye + look * *enters - at - kUp * kChest).Length() > kReach) return;
        nearest = *enters;
        out = {true, door};
    };
    const auto frame = FrameOfRef(ref);
    if (const auto garage = std::ranges::find(garageDoors, ref.Get3D(), [](const GarageDoors& g) { return g.root.get(); }); garage != garageDoors.end()) {
        if (auto& side = garage->side; side.leaf) aim(garagedoor::SideLeaf(side.scale), {FromNi(side.leaf->world.rotate), ToVec(side.leaf->world.translate)}, &side.open);
        if (!autoGarageDoors)
            for (auto& door : garage->doors) aim(garagedoor::DoorFront(door.way), {frame.axes, frame.ToWorld({door.way.x, door.way.y, 0})}, &door.asked);
    }
    if (garagedoor::Inside(kind, frame.ToLocal(at))) aim(garagedoor::kTerminalBox, {frame.axes, frame.ToWorld(garagedoor::TerminalAt(kind))}, nullptr);
    return out;
}

void ScanGarages(const RE::PlayerCharacter& player)
{
    constexpr float kReach = 4000.0F, kVehicleReach = 2000.0F;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    tes->ForEachReferenceInRange(player.data.location, kReach, [&](RE::TESObjectREFR* ref) {
        auto* root = ref && !ref->IsDeleted() && !ref->IsDisabled() ? ref->Get3D() : nullptr;
        const auto ways = root ? garagedoor::DoorwaysOf(BayKind(*ref)) : std::vector<garagedoor::Doorway>{};
        if (ways.empty() || std::ranges::contains(garageDoors, root, [](const GarageDoors& g) { return g.root.get(); })) return RE::BSContainer::ForEachResult::kContinue;
        GarageDoors found{.garage = ref->GetFormID(), .root = RE::NiPointer<RE::NiAVObject>(root)};
        for (std::size_t d = 0; d < ways.size(); ++d) {
            auto& door = found.doors.emplace_back(GarageDoor{.way = ways[d]});
            for (std::size_t i = 0; i < door.panels.size(); ++i) {
                door.panels[i].reset(root->GetObjectByName(RE::BSFixedString(std::format("Door{}Panel{}", d, i))));
                if (door.panels[i]) door.shut[i] = door.panels[i]->local;
                else spdlog::warn("vehicles: {:08X} has no Door{}Panel{}", found.garage, d, i);
            }
        }
        found.side.leaf.reset(root->GetObjectByName(RE::BSFixedString("SideDoor")));
        found.side.scale = ways.front().scale;
        if (found.side.leaf) found.side.shut = found.side.leaf->local;
        else spdlog::warn("vehicles: {:08X} has no SideDoor", found.garage);
        garageDoors.push_back(std::move(found));
        return RE::BSContainer::ForEachResult::kContinue;
    });
    for (auto& garage : garageDoors) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(garage.garage);
        if (!ref) continue;
        for (auto& door : garage.doors) door.blocked = false;
        const auto frame = FrameOfRef(*ref);
        tes->ForEachReferenceInRange(ref->data.location, kVehicleReach, [&](RE::TESObjectREFR* one) {
            if (one && !one->IsDeleted() && !one->IsDisabled() && ConfigOf(one))
                for (auto& door : garage.doors)
                    door.blocked = door.blocked || garagedoor::Blocked(door.way, BoundsOf(*one->GetObjectReference()), frame.ToLocal(ToVec(one->data.location)),
                                                                       one->data.angle.z - ref->data.angle.z);
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
}

void PoseDoor(GarageDoor& door)
{
    for (std::size_t i = 0; i < door.panels.size(); ++i) {
        auto* node = door.panels[i].get();
        if (!node) continue;
        const float foot = garagedoor::kPanel * static_cast<float>(i);
        const auto shut = garagedoor::PanelAt(foot), at = garagedoor::PanelAt(foot + door.lift);
        node->local.translate = door.shut[i].translate + RE::NiPoint3{0.0F, (shut.into - at.into) * door.way.scale, (at.up - shut.up) * door.way.scale};
        node->local.rotate = ToNi(Compose(RotateX(at.tilt - shut.tilt), FromNi(door.shut[i].rotate)));
        UpdateNode(node);
    }
}

void StepSideDoor(SideDoor& door, float delta)
{
    constexpr std::uint32_t kOpenSound = 0x106A21, kShutSound = 0x102D44;  // WrhsDoorSmMetal01's
    if (!door.leaf) return;
    const float last = std::exchange(door.deg, Approach(door.deg, door.open ? garagedoor::kSideDoorDeg : 0.0F, garagedoor::kSideDoorDeg / garagedoor::kSideSeconds * delta));
    // Its shutting is heard as it falls to, its opening as it goes.
    const bool opens = last == 0.0F && door.deg != 0.0F, shuts = last != 0.0F && door.deg == 0.0F;
    if (opens || shuts) PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(opens ? kOpenSound : kShutSound, "Fallout4.esm"), door.leaf->world.translate);
    door.still = door.deg != last ? 0.0F : door.still + delta;
    if (door.still >= kSettled) return;
    door.leaf->local.rotate = ToNi(Compose(FromNi(door.shut.rotate), RotateZ(-door.deg * kDegToRad)));
    UpdateNode(door.leaf.get());
}

void StepGarageDoors(const RE::PlayerCharacter& player, float delta)
{
    constexpr std::uint32_t kOpenSound = 0x13FB7E, kShutSound = 0x13FB7F;  // DRSGarageMetalOpen, DRSGarageMetalClose
    static float scan = 0;
    if ((scan -= delta) <= 0) {
        scan = kLookSeconds;
        ScanGarages(player);
    }
    std::erase_if(garageDoors, [&](GarageDoors& garage) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(garage.garage);
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || ref->Get3D() != garage.root.get()) return true;
        const auto frame = FrameOfRef(*ref);
        const auto comes = [&](const garagedoor::Doorway& way, RE::Actor* actor) {
            return actor && !actor->IsDead(true) && garagedoor::OpensFor(way, frame.ToLocal(ToVec(actor->data.location)), RiddenBy(*actor) != nullptr);
        };
        for (auto& door : garage.doors) {
            const auto* lists = RE::ProcessLists::GetSingleton();
            if (autoGarageDoors)
                door.asked = comes(door.way, RE::PlayerCharacter::GetSingleton()) ||
                             (lists && std::ranges::any_of(lists->highActorHandles, [&](const RE::ActorHandle& handle) { return comes(door.way, handle.get().get()); }));
            const bool open = door.blocked || door.asked;
            if (std::exchange(door.open, open) != open)
                PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(open ? kOpenSound : kShutSound, "Fallout4.esm"),
                            ToNi(frame.ToWorld({door.way.x, door.way.y, garagedoor::kBend * door.way.scale * 0.5F})));
            const float last = std::exchange(door.lift, Approach(door.lift, open ? garagedoor::kOpenLift : 0.0F, garagedoor::kOpenLift / garagedoor::kSeconds * delta));
            door.still = door.lift != last ? 0.0F : door.still + delta;
            if (door.still < kSettled) PoseDoor(door);
        }
        StepSideDoor(garage.side, delta);
        return false;
    });
}
