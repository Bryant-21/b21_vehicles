// Keep the existing Havok action and its velocity. A normal dismount freezes the body.
void Coast(Drive& d, RE::TESObjectREFR& ref)
{
    if (!d.built || Destroyed(ref) || !ref.GetParentCell() || ref.GetParentCell()->GetbhkWorld() != d.built->world.get() ||
        ref.Get3D() != d.built->collision->sceneObject) return;
    const float speed = Length(MotionOf(d.built->np, BodyOf(*d.built))->linearVelocity);
    if (speed * 3.6F < kParkedKmh && OnWheels(*d.built)) return;

    auto& free = coasting.emplace();
    free.handle = d.handle;
    free.config = d.config;
    free.assets = d.assets;
    free.grid = d.grid;
    free.rideRaise = d.rideRaise;
    free.powered = false;
    free.built = std::exchange(d.built, std::nullopt);
    free.trailer = std::exchange(d.trailer, std::nullopt);
    free.trailerHandle = d.trailerHandle;
    free.trailerGrid = d.trailerGrid;
    free.trailerChecked = true;
    free.savedTrailerGroup = d.savedTrailerGroup;
    free.joint = std::move(d.joint);
    free.jointId = std::exchange(d.jointId, 0x7FFF'FFFF);
    auto& input = free.built->objects->status;
    input.positionX = input.positionY = 0;
    input.handbrakeButtonPressed = false;
    pose::Clear();
    spdlog::info("vehicles: {} coasting without a driver at {:.1f} km/h", d.config->editorId, speed * 3.6F);
}

void StepCoasting(float delta)
{
    if (!coasting) return;
    auto& d = *coasting;
    auto& b = *d.built;
    const auto ref = d.handle.get();
    auto* cell = ref ? ref->GetParentCell() : nullptr;
    auto* root = ref ? ref->Get3D() : nullptr;
    if (!root || !cell || !cell->IsAttached() || cell->GetbhkWorld() != b.world.get() || root != b.collision->sceneObject ||
        ref->IsDeleted() || ref->IsDisabled() || Destroyed(*ref)) return ParkCoasting();

    const auto& body = BodyOf(b);
    const auto frame = FrameOf(body);
    const auto& axes = frame.rotation;
    const Vec3 origin = b.refOrigin + (frame.translation - b.bodyOrigin) * kHavokToGame;
    RejoinBody(b, *d.config, *root, axes, origin);
    const auto& v = MotionOf(b.np, body)->linearVelocity;
    const Vec3 velocity{v.x, v.y, v.z};
    const float speed = std::hypot(v.x, v.y);
    b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);
    if (const Boat* sailed = SailingAs(d)) Sail(d, b, *ref, axes, origin, {}, delta, *sailed);
    if (OnWheels(b)) {
        b.objects->status.handbrakeButtonPressed = IdleHandbrake(0, speed * 3.6F);
        Push(b, axes, Vec3{v.x, v.y, 0} * (std::exp(-0.45F * FrameStepTime()) - 1.0F), 0);
    }
    if (d.trailer) Tow(d, b, *ref, axes, origin);
    ref->SetLocationOnReference(ToNi(origin));
    ref->SetAngleOnReference({0, 0, Heading(axes.c1)});
    if (const auto grid = ExteriorCell(origin); cell->IsExterior() && grid != d.grid) {
        d.grid = grid;
        UpdateParentCell(ref.get());
    }
    UpdateWheels(b, axes, *d.config, {}, delta);
    if (d.config->skidSteer) UpdateTracks(d, b, axes, velocity, BodySpin(b), delta);
    MoveHeadlight(*ref, *d.config, *d.assets, axes, origin);
    d.clock += delta;
    if ((speed * 3.6F < kParkedKmh && std::abs(velocity.z) < 0.5F && (OnWheels(b) || d.config->boat)) || d.clock > 15.0)
        ParkCoasting();
}

std::optional<Vec3> DownSpot(RE::TESObjectREFR& ref, const Drive& d)
{
    const auto* root = ref.Get3D();
    auto* cell = ref.GetParentCell();
    if (!root || !cell) return std::nullopt;
    const auto axes = FromNi(root->world.rotate);
    const auto origin = ToVec(ref.data.location);
    if (d.config->airship) return origin + axes.Apply(d.config->airship->exit);
    if (const auto* ferry = FerryConfig(ref)) return origin + axes.Apply(ferry->exit);
    const auto place = d.config->boat ? BoatExit(ref, axes, origin, d) : ExitSpot(ref, axes, origin, d, true);
    if (place.way != ExitWay::kNone) return place.spot;
    // A normal exit probes only as far as the step down from a parked vehicle.
    if (const auto clear = ClearOfFall(ref, d.lastVelocity)) return PickPast(*cell, *clear + kUp * 50, *clear - kUp * kUnstuckDepth, ref);
    return std::nullopt;
}

void PreparePlayerDown()
{
    PackParachute();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    if (mounting) EndMount(*player, mounting->handle.get().get(), false, true);
    if (drive && drive->config->rail) End();
    if (drive) {
        const auto ref = drive->handle.get();
        if (ref && !drive->standing) {
            const auto beside = DownSpot(*ref, *drive);
            Coast(*drive, *ref);
            GetOut(*drive, *player, *ref, beside, true);
        } else if (SeatedVehicle(*player)) ForceOut(*drive, *player);
        End();
    } else if (SeatedVehicle(*player)) player->StopInteractingQuick(true, true, true);

    std::erase_if(npcDrives, [](NpcDrive& n) {
        if (!n.follows) return false;
        if (const auto ref = n.d.handle.get()) n.dryExit = DownSpot(*ref, n.d);
        ReleaseNpc(n, true);
        return true;
    });
    PublishRiders(*player);
}
