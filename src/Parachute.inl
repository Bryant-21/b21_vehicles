// Part of Vehicles.cpp. The folded pack stays equipped. Only the inflated canopy belongs to the current descent.
struct Parachute {
    enum class State { kPacked, kOpen, kCutting, kCut };
    State state = State::kPacked;
    bool bailout = false, airborne = false;
    bool gamepad = false, hints = false;
    float waiting = 0, inflating = 0;
    Vec3 velocity;
    RE::NiPointer<RE::NiNode> canopy;
    RE::BSClothExtraData* cloth = nullptr;  // Owned by the cloned canopy.
};
std::optional<Parachute> parachute;

bool BailingOut() { return parachute && parachute->bailout; }

bool WearingParachute(const RE::PlayerCharacter& player)
{
    static const auto* const pack = fusionframework::forms::LookupForm<RE::TESObjectARMO>(0x000FC0, "B21_Vehicles.esp");
    const auto& biped = player.GetBiped(false);
    return pack && biped && biped->object[std::to_underlying(RE::BIPED_OBJECT::kUnnamed1)].parent.object == pack;
}

bool CanParachute(RE::PlayerCharacter& player)
{
    return RE::ACTOR_LIFE_STATE(player.lifeState) == RE::ACTOR_LIFE_STATE::kAlive && !player.IsDead(false) &&
        !player.IsSwimming() && WearingParachute(player);
}

void RefreshPlayerCloth(RE::PlayerCharacter* player)
{
    if (!player || !player->currentProcess) return;
    static REL::Relocation<void (*)(RE::AIProcess*, const RE::Actor&)> refresh{ids::RefreshClothCache};
    refresh(player->currentProcess, *player);
}

void DropCanopy(Parachute& p)
{
    if (std::exchange(p.hints, false)) ui::Hide();
    if (!p.canopy) return;
    if (p.cloth) cloth::SetWorld(p.cloth, nullptr);
    if (p.canopy->parent) p.canopy->parent->DetachChild(p.canopy.get());
    if (std::exchange(p.cloth, nullptr)) RefreshPlayerCloth(RE::PlayerCharacter::GetSingleton());
    p.canopy = nullptr;
    pose::Clear();
}

void PackParachute()
{
    if (parachute) DropCanopy(*parachute);
    parachute.reset();
}

void Coast(Drive& d, RE::TESObjectREFR& ref);

bool BailOut(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, bool shotDown)
{
    if (!(d.config->plane || d.config->rotor) || !CanParachute(player)) return false;
    if (!shotDown && d.exitWarned) return true;
    auto* cell = ref.GetParentCell();
    const Vec3 velocity = d.haveVelocity ? d.lastVelocity : Vec3{};
    const Vec3 side = RotateZ(-ref.data.angle.z).c0 * 2.0F;
    std::optional<Vec3> clear;
    for (const auto way : {velocity, side, side * -1.0F}) {
        const auto spot = ClearOfFall(ref, way);
        if (cell && spot && HasCellAt(player, *spot) && !ExitPick(*cell, *spot + kUp * 5, *spot + kUp * 130)) {
            clear = spot;
            break;
        }
    }
    // A wreck whose 3D is still loading must eject even without a clear probe. ForceOut uses the engine's own spot.
    if (!clear && !shotDown) {
        d.exitWarned = true;
        Notify(i18n::Text("The vehicle is obstructed. Cannot exit.").c_str());
        return true;
    }
    // The normal exit gathers everyone around the driver. Keep companions without packs out of the free fall.
    if (cell && (!d.passengers.empty() || !d.gunners.empty())) {
        const auto at = clear.value_or(ToVec(ref.data.location));
        auto below = PickPast(*cell, at, at - kUp * 100000, ref);
        if (const auto water = WaterSurface(*cell, at, 5, 100000); water && (!below || *water > below->z)) below = Vec3{at.x, at.y, *water};
        if (below) UnloadCompanions(d, &ref, below);
    }
    if (!shotDown) Coast(d, ref);
    const bool pad = d.gamepad;
    GetOut(d, player, ref, clear, true);
    auto& p = parachute.emplace();
    p.bailout = true;
    p.gamepad = pad;
    if (shotDown) p.state = Parachute::State::kOpen;
    p.velocity = Vec3{velocity.x, velocity.y, 0} * (10.0F / std::max(10.0F, std::hypot(velocity.x, velocity.y)));
    spdlog::info("vehicles: bailed out of {}{}", d.config->editorId, shotDown ? " on destruction" : "");
    return true;
}

// The Jump press may come before the controller notices the empty air under a vacated seat. On foot, require an
// actual fall with room below (e.g. stepping off an airship deck), so a normal jump keeps its own animation.
void ParachuteJump(const RE::ButtonEvent& jump)
{
    using enum Parachute::State;
    if (parachute) {
        auto& p = *parachute;
        // Require a fresh hold after inflation. Holding the deployment press must never cut the lines.
        if (jump.QJustPressed()) {
            if (p.state == kPacked) p.state = kOpen;
            else if (p.state == kOpen && p.inflating >= 1) p.state = kCutting;
        } else if (p.state == kCutting) {
            if (jump.heldDownSecs >= 0.5F) {
                p.state = kCut;
                DropCanopy(p);
                Notify(i18n::Text("Cord cut. Free fall until landing.").c_str());
                spdlog::info("vehicles: parachute cord cut");
            } else if (!jump.QPressed()) p.state = kOpen;
        }
        return;
    }
    if (!jump.QJustPressed()) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* controller = player ? ControllerOf(*player) : nullptr;
    if (drive || mounting || !controller || controller->context.m_currentState != RE::hknpCharacterState::hknpCharacterStateType::kInAir ||
        controller->outVelocity.z >= 0 || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || !CanParachute(*player)) return;
    auto* cell = player->GetParentCell();
    const auto at = ToVec(player->data.location);
    if (!cell || ExitPick(*cell, at, at - kUp * 150)) return;
    parachute.emplace().state = kOpen;
}

constexpr char kCanopyModel[] = "B21_Vehicles\\ParachuteCanopy.nif";

void StartCanopyCloth(Parachute& p, RE::PlayerCharacter& player)
{
    auto& canopy = *p.canopy;
    auto* world = player.GetParentCell()->GetbhkWorld();
    if (!world || !world->m_clothWorld || canopy.name != "B21_ParachuteRoot") return;
    p.cloth = cloth::Create(canopy, kCanopyModel);
    if (p.cloth) {
        cloth::SetWorld(p.cloth, world->m_clothWorld.get());
        RefreshPlayerCloth(&player);
        spdlog::debug("vehicles: parachute cloth attached");
    }
}

void ShowParachute(Parachute& p, RE::PlayerCharacter& player)
{
    auto* root = player.Get3D(false);
    auto* body = root ? root->IsNode() : nullptr;
    if (!body || !p.canopy) return;
    auto& canopy = *p.canopy;
    if (canopy.parent != body) {
        if (canopy.parent) canopy.parent->DetachChild(&canopy);
        body->AttachChild(&canopy, true);
    }
    constexpr Vec3 shoulder{0, -9, 101};
    const Basis axes = FromNi(body->world.rotate);
    const auto drift = axes.ApplyInverse(p.velocity);
    const Basis bank = Compose(RotateY(drift.x * 0.025F), RotateX(drift.y * 0.015F));
    canopy.local.translate = ToNi(shoulder);
    canopy.local.rotate = ToNi(bank);
    canopy.local.scale = std::lerp(0.2F, 1.0F, Eased(p.inflating));
    UpdateNode(&canopy);
    if (p.inflating >= 1 && !p.cloth) StartCanopyCloth(p, player);
    if (player.GetWeaponMagicDrawn()) return pose::Clear();
    pose::Pose asked;
    asked.forward = axes.c1;
    asked.right = axes.c0;
    asked.leanRoll = drift.x * 0.012F;
    asked.grip = asked.pedal = true;
    if (p.inflating < 1) {
        auto& blend = asked.mounting.emplace();
        blend.body = blend.seats[0] = blend.seats[1] = Eased(p.inflating);
        blend.hands[0] = blend.hands[1] = Eased(std::max(0.0F, (p.inflating - 0.3F) / 0.7F));
    }
    for (int side = 0; side < 2; ++side) {
        const float out = side ? 1.0F : -1.0F;
        const Vec3 toggle{21 * out, 19, 29};
        asked.hands[side] = axes.Apply(shoulder + bank.Apply(toggle) * canopy.local.scale) * body->world.scale;
        asked.grips[side] = axes.Apply(bank.c2) * -1.0F;
        asked.feet[side] = axes.Apply({8 * out, 14, 16}) * body->world.scale;
    }
    pose::Set(player, asked);
}

void ParachuteControls(Parachute& p)
{
    if (controlsPanel == ui::View::ControlsShown::kHidden) {
        if (std::exchange(p.hints, false)) ui::Hide();
        return;
    }
    const auto* map = RE::ControlMap::GetSingleton();
    const auto key = [&](std::string_view action, std::string_view fallback) {
        const auto device = p.gamepad ? RE::INPUT_DEVICE::kGamepad : RE::INPUT_DEVICE::kKeyboard;
        const auto code = map ? map->GetMappedKey(action, device) : RE::ControlMap::kInvalid;
        if (code != RE::ControlMap::kInvalid) return bindings::Name(p.gamepad ? code | 0x10000 : code);
        if (map && !p.gamepad) {
            const auto mouse = map->GetMappedKey(action, RE::INPUT_DEVICE::kMouse);
            if (mouse != RE::ControlMap::kInvalid) return bindings::Name(bindings::mouse | mouse);
        }
        return i18n::Text(fallback);
    };
    ui::View view;
    view.look = settings::HudLook();
    view.gamepad = p.gamepad;
    view.controlsOnly = true;
    const auto jump = key("Jump", "Jump");
    if (p.state == Parachute::State::kPacked) {
        view.controls.emplace_back(jump, i18n::Text("Open parachute"));
    } else {
        if (p.gamepad) view.controls.emplace_back("L stick", i18n::Text("Steer parachute"));
        else {
            view.controls.emplace_back(key("Forward", "Forward") + " / " + key("Back", "Back"), i18n::Text("Glide forward / back"));
            view.controls.emplace_back(key("StrafeLeft", "Left") + " / " + key("StrafeRight", "Right"), i18n::Text("Steer left / right"));
        }
        view.controls.emplace_back(p.gamepad ? "R stick" : "Mouse", i18n::Text("Look"));
        if (p.inflating >= 1) view.controls.emplace_back(i18n::Format("Hold {}", jump), i18n::Text("Cut parachute cord"));
    }
    ui::Show(std::move(view));
    p.hints = true;
}

void StepParachute(RE::PlayerCharacter& player, float delta)
{
    if (!parachute || (drive && drive->standing)) return;
    auto& p = *parachute;
    auto* controller = ControllerOf(player);
    if (drive || mounting || !controller || player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal ||
        RE::ACTOR_LIFE_STATE(player.lifeState) != RE::ACTOR_LIFE_STATE::kAlive || player.IsDead(false)) return PackParachute();
    const auto at = ToVec(player.data.location);
    auto& cell = *player.GetParentCell();
    const bool wet = player.IsSwimming() || WaterSurface(cell, at, 100, 0).has_value();
    if (wet || controller->context.m_currentState != RE::hknpCharacterState::hknpCharacterStateType::kInAir) {
        if (!wet && !p.airborne && (p.waiting += delta) < 0.75F) return;
        const bool recall = p.bailout;
        PackParachute();
        if (recall) BringTeam(player);
        return;
    }
    if (p.state == Parachute::State::kCut) return;
    if (!WearingParachute(player)) return PackParachute();
    ParachuteControls(p);
    if (!std::exchange(p.airborne, true) && p.bailout) {
        controller->outVelocity.x = p.velocity.x;
        controller->outVelocity.y = p.velocity.y;
        controller->SetLinearVelocityImpl(controller->outVelocity);
    }
    if (p.state == Parachute::State::kPacked) return;
    if (p.inflating == 0) {
        p.canopy = LoadModel(kCanopyModel);
        const auto& v = controller->outVelocity;
        p.velocity = {v.x, v.y, std::clamp(v.z, -14.0F, 0.0F)};
        spdlog::info("vehicles: parachute opened at {:.0f} {:.0f} {:.0f}, canopy loaded: {}", at.x, at.y, at.z, bool(p.canopy));
    }
    p.inflating = std::min(p.inflating + delta / 0.55F, 1.0F);
    const auto* controls = RE::PlayerControls::GetSingleton();
    const auto move = controls ? controls->data.moveInputVec : RE::NiPoint2{};
    const Vec3 steer = RotateZ(-ViewHeading()).Apply({move.x, move.y, 0});
    const Vec3 glide = steer * (6.0F / std::max(1.0F, steer.Length()));
    const auto floor = ExitPick(cell, at, at - kUp * 180);
    const float height = floor ? std::clamp((at.z - floor->z) / 180.0F, 0.0F, 1.0F) : 1.0F;
    const Vec3 target = glide * height - kUp * std::lerp(1.5F, 4.0F, height);
    p.velocity = target + (p.velocity - target) * std::exp(-5.0F * delta);
    // Keep the engine's in-air controller and its collision response. Only a deployed chute breaks the accumulated fall.
    RE::hkVector4f position;
    controller->GetPositionImpl(position, true);
    controller->fallStartHeight = position.z * kHavokToGame;
    controller->fallTime = 0;
    controller->outVelocity = {p.velocity.x, p.velocity.y, p.velocity.z, 0};
    controller->SetLinearVelocityImpl(controller->outVelocity);
    ShowParachute(p, player);
}
