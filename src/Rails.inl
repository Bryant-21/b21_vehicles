// Locomotives are registered by reference, never as catalog entries: one would also let the road chassis builder,
// garage and wreck recovery move them off their track. A furniture engine gets the parked-vehicle prompt (Activate,
// OpenContainerMenu send its E and R to `railHandlers`).
struct RailEngine {
    Config config;
    Assets assets;
    bool (*read)(std::uint32_t, B21RailState*);
};
std::map<std::uint32_t, RailEngine> trains;
bool IsTrain(std::uint32_t vehicle) { return trains.contains(vehicle); }
B21RailHandlers railHandlers{};
B21RailLights railLights{};

bool RegisterRail(const B21RailEngine* spec)
{
    if (!spec || !spec->read || !spec->plugin || spec->topSpeed <= 0 || spec->chaseDistance <= 0) return false;
    auto* ref = fusionframework::forms::LookupForm<RE::TESObjectREFR>(spec->reference, spec->plugin);
    auto* horn = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(spec->horn, spec->plugin);
    auto* base = ref ? ref->GetObjectReference() : nullptr;
    if (!base || !horn || trains.contains(ref->GetFormID())) return false;
    // The quick container's R) Transfer needs a container on the base (GameIDs.h).
    if (auto* furniture = base->As<RE::TESFurniture>()) {
        static REL::Relocation<RE::TESContainer* (*)(RE::TESFurniture*)> addContainer{ids::FurnitureGetOrAddContainer};
        addContainer(furniture);
    }
    auto& rail = trains[ref->GetFormID()];
    rail.read = spec->read;
    auto& c = rail.config;
    c.rail = true;
    c.railLights = railLights.toggle != nullptr;
    c.hideDriver = spec->hideDriver;
    c.firstPerson = true;
    c.key = {spec->plugin, base->GetLocalFormID()};
    c.editorId = std::format("{}|{:06X}", spec->plugin, c.key.local);
    c.chaseDistance = spec->chaseDistance;
    c.physics.topSpeedKmh = spec->topSpeed * kGameToHavok * 3.6F;
    c.fuelType = spec->diesel ? fuel::Type::kOil : fuel::Type::kCore;
    c.sounds["horn"].start = FormKey{spec->plugin, spec->horn};
    rail.assets.sounds["horn"].start = horn;
    // The road vehicles' switch clicks.
    for (const auto& [name, id] : {std::pair{"headlight_on", 0x0481C0U}, std::pair{"headlight_off", 0x0481C1U}}) {
        c.sounds[name].start = FormKey{"Fallout4.esm", id};
        rail.assets.sounds[name].start = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(id, "Fallout4.esm");
    }
    spdlog::info("vehicles: registered rail engine {} at {:08X}", c.editorId, ref->GetFormID());
    return true;
}

bool BeginRail(std::uint32_t id)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
    const auto it = trains.find(id);
    B21RailState state{};
    if (it == trains.end() || drive || mounting || !player || !ref || ref->IsDisabled() || ref->IsDeleted() ||
        !ref->Get3D() || !it->second.read(id, &state)) return false;
    ParkCoasting();
    // A drawn weapon shows its own crosshair over the controls.
    if (player->GetWeaponMagicDrawn()) player->DrawWeaponMagicHands(false);
    auto& d = drive.emplace();
    d.handle = ref->GetHandle();
    d.config = &it->second.config;
    d.assets = &it->second.assets;
    d.camera = settings::CameraFor(d.config->key, true);
    d.forcedThird = FirstPerson();
    SetCamera(RE::CameraState::k3rdPerson);
    SetViewSprings(d, true);
    Repedal(d);
    Restrict(true);
    const auto& keys = Bindings(d);
    Notify(i18n::Format("Hold {} or {} to get out when stopped.", keys.Hint("E", false), keys.Hint("A", true)).c_str());
    spdlog::info("vehicles: entered rail engine {:08X}", id);
    return true;
}

bool RailDriver(std::uint32_t id)
{
    if (!drive || !drive->config->rail) return false;
    const auto ref = drive->handle.get();
    return ref && ref->GetFormID() == id;
}

void RailPump(std::uint32_t id, const B21RailPump* bars)
{
    if (!bars || !RailDriver(id)) return;
    const auto vec = [](B21RailPump::Point p) { return Vec3{p.x, p.y, p.z}; };
    for (std::size_t slot = 0; slot < 2; ++slot) {
        auto* actor = slot ? (bars->helper ? RE::TESForm::GetFormByID<RE::Actor>(bars->helper) : nullptr) :
            RE::PlayerCharacter::GetSingleton();
        if (!actor || !actor->Get3D()) {
            pose::Clear(slot);
            continue;
        }
        const float sign = slot ? -1.0F : 1.0F;
        const auto right = vec(bars->right) * sign, forward = vec(bars->forward) * sign;
        const auto up = Cross(right, forward);
        const auto origin = ToVec(actor->GetPosition());
        const auto bar = vec(slot ? bars->helperBar : bars->driverBar) - origin;
        pose::Pose asked;
        asked.firstPerson = !slot && FirstPerson();
        if (asked.firstPerson)
            asked.tilt = Compose(Basis{right, forward, up}, Transposed(Stood(actor->data.angle.z, actor->data.angle.x)));
        else
            asked.platformOrigin = origin;
        asked.right = right;
        asked.forward = forward;
        asked.chest = bar - up * kChestDrop;
        const float press = std::clamp((110.0F - Dot(bar, up)) / 46.0F, 0.0F, 1.0F);
        asked.leanPitch = 0.04F + press * 0.23F;
        asked.waistTop = 64.0F - press * 7.0F;
        asked.pedal = true;
        asked.floor = 0.0F;
        asked.grip = true;
        asked.gripRadius = 1.6F;
        for (int side = 0; side < 2; ++side) {
            asked.grips[side] = right * (side ? 1.0F : -1.0F);
            asked.hands[side] = bar + asked.grips[side] * 17.0F;
            asked.feet[side] = asked.grips[side] * 10.0F + forward * (side ? 4.0F : -4.0F);
        }
        pose::Set(*actor, asked, slot);
    }
}

bool RailControls(std::uint32_t id, B21RailControls* out)
{
    if (!out || !RailDriver(id)) return false;
    auto& d = *drive;
    *out = {-Analog(d.keys).positionY, d.keys.handbrake, d.exitHeld >= kExitHoldSeconds};
    if (out->leave) d.exitDown = false, d.exitHeld = 0;
    return true;
}

void RailFrame(Drive& d, RE::PlayerCharacter& player, float delta)
{
    const auto ref = d.handle.get();
    B21RailState state{};
    if (!ref || ref->IsDisabled() || ref->IsDeleted() ||
        !trains.at(ref->GetFormID()).read(ref->GetFormID(), &state)) return End();
    // Between two worlds the engine has no model for a few frames. The provider ends the drive if it stays away.
    if (!ref->Get3D()) return;
    if (MenuHasInput()) {
        ReleaseControls(d);
        Repedal(d);
        return;
    }
    if (d.exitDown) d.exitHeld += delta;
    ShowHud(d, *ref, std::abs(state.speed) * kGameToHavok * 3.6F, &state);
    ShowAskedView(d);
    HideDriver(d, player, d.config->hideDriver);
    const float heading = ref->data.angle.z;
    const bool third = !FirstPerson();
    const float turn = d.lastChassisHeading ? std::remainder(heading - *d.lastChassisHeading, 2.0F * kPi) : 0.0F;
    player.SetHeading(third || FixedView(d) ? heading : player.GetHeading() + turn);
    RE::BSTSmartPointer<RE::ThirdPersonState> chase;
    if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && third) chase = camera->GetState<RE::ThirdPersonState>();
    // The driver stands, so nothing keeps the engine's free rotation on (a drawn weapon turns it off): the look
    // would turn the player, whom this keeps facing the controls.
    if (chase) {
        if (!d.savedFreeRotation) d.savedFreeRotation = chase->freeRotationEnabled;
        chase->SetFreeRotationMode(true, false);
    }
    if (third != std::exchange(d.chase, third) && third) {
        ChaseCamera(d, player, heading);
        d.chaseBlock = {};
        d.steadyEye.reset();
    } else if (chase && AbsoluteChase(d, *chase)) {
        chase->freeRotation.x += turn;
    }
    d.lastChassisHeading = heading;
    if (third) EaseChase(d, delta);
    d.frameDelta = delta;
}

bool SetRailHandlers(const B21RailHandlers* handlers)
{
    if (!handlers || !handlers->enter || !handlers->transfer) return false;
    railHandlers = *handlers;
    return true;
}

bool SetRailLights(const B21RailLights* lights)
{
    if (!lights || !lights->toggle || !lights->lit) return false;
    railLights = *lights;
    return true;
}

bool RailLit(std::uint32_t id) { return railLights.lit(id); }

// The provider's own text: Trains has no translations of its own.
bool AddRailAction(const B21RailAction* spec)
{
    if (!spec || !spec->label || !*spec->label || !spec->shown || !(spec->chosen || (spec->options && spec->take))) return false;
    const auto action = *spec;
    garage::MenuEntry entry{.label = action.label, .vehicle = true};
    entry.shown = [action](RE::TESObjectREFR& ref) { return action.shown(ref.GetFormID()); };
    if (action.chosen) {
        entry.chosen = [action](RE::TESObjectREFR& ref) { action.chosen(ref.GetFormID()); };
    } else {
        entry.page = [action](RE::TESObjectREFR& ref) {
            std::array<B21RailOption, 16> rows{};
            const auto count = std::min<std::uint32_t>(action.options(ref.GetFormID(), rows.data(), rows.size()), rows.size());
            garage::MenuPage page;
            for (const auto& row : std::span(rows).first(count))
                page.options.push_back({.label = row.label ? row.label : "", .detail = row.detail ? row.detail : "", .enabled = row.enabled});
            return page;
        };
        entry.take = [action](RE::TESObjectREFR& ref, std::size_t option) {
            action.take(ref.GetFormID(), static_cast<std::uint32_t>(option));
            return true;
        };
    }
    garage::AddMenuEntry(std::move(entry));
    return true;
}

bool RailButton(Control control)
{
    switch (control) {
    case Control::kForward: case Control::kBack: case Control::kBrake: case Control::kThrottle:
    case Control::kHorn: case Control::kTogglePov: case Control::kZoomIn: case Control::kZoomOut:
    case Control::kExit: case Control::kVerticalBoost: case Control::kHeadlights: return true;
    default: return false;
    }
}
