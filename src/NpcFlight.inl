// GroundTop includes water and leaves the aircraft itself out. The horizontal picks catch thin obstacles between samples.
std::optional<float> NpcFlightTop(RE::TESObjectCELL& cell, Vec3 origin, Vec3 way, float reach)
{
    const Vec3 right{way.y, -way.x, 0};
    float highest = std::numeric_limits<float>::lowest();
    for (float aside : {0.0F, -600.0F, 600.0F}) {
        const Vec3 start = origin + right * aside;
        for (float share : {0.0F, 0.5F, 1.0F}) {
            const Vec3 at = start + way * (reach * share);
            const auto top = OverLoadedGround(cell, at) ? GroundTop(cell, at) : std::nullopt;
            if (!top) return std::nullopt;
            highest = std::max(highest, *top);
        }
        const Vec3 from = start + kUp * 175.0F;
        if (gunfire::Pick(&cell, from, from + way * reach, false)) highest = std::max(highest, from.z);
    }
    return highest;
}

// What a planned route passes: everything solid in the loaded cells, and past them the land the game knows from afar. Nothing is
// known of the country across a border, there the aircraft keeps its height.
std::vector<npcflight::Ahead> RouteAhead(RE::TESObjectCELL& cell, Vec3 origin, Vec3 way, float reach)
{
    static REL::Relocation<bool (*)(const RE::TESWorldSpace*, const RE::NiPoint3&, float&)> maxHeight{ids::WorldMaxHeightAt};
    constexpr float kLoaded = 12288.0F, kStep = 1024.0F, kQuarterCell = 2048.0F;
    const Vec3 right{way.y, -way.x, 0};
    std::vector<npcflight::Ahead> found;
    for (float aside : {0.0F, -600.0F, 600.0F}) {
        const Vec3 start = origin + right * aside;
        for (float away = 0; away <= reach; away += away < kLoaded ? kStep : kQuarterCell) {
            const Vec3 at = start + way * away;
            float land = 0;
            if (OverLoadedGround(cell, at)) {
                if (const auto top = GroundTop(cell, at)) found.push_back({away, *top});
            } else if (maxHeight(cell.worldSpace, ToNi(at), land)) found.push_back({away, land});
        }
        // Whatever is thinner than a step and reaches up to where it flies.
        const Vec3 low = start - kUp * npcflight::kPass;
        const float near = std::min(reach, kLoaded);
        if (const auto hit = gunfire::Pick(&cell, low, low + way * near, false)) {
            const float away = *hit * near;
            found.push_back({away, std::max(low.z, GroundTop(cell, start + way * (away + 32.0F)).value_or(low.z))});
        }
    }
    return found;
}

void FlyNpcRotor(NpcDrive& n, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, Vec3 velocity, std::optional<Vec3> target, float delta)
{
    auto& d = n.d;
    auto& b = *d.built;
    auto& cell = *ref.GetParentCell();
    const auto course = npcflight::Step(n.pilot, origin, rotor::FlatForward(chassis), velocity, n.post, target,
        std::ranges::contains(d.gunners, 0u, &Drive::Gunner::index), std::ranges::contains(d.gunners, 1u, &Drive::Gunner::index), d.config->rotor->flight, delta,
        [&](Vec3 way, float reach) { return NpcFlightTop(cell, origin, way, reach); });
    const bool grounded = OnWheels(b);
    // An encounter loaded in flight would drop during the two seconds a cold start takes.
    if (d.throttle == 0 && !grounded && HeightAboveGround(ref, origin) > plane::kAloft) d.throttle = 1.0F;
    d.keys.stickX = course.controls.turn;
    d.keys.stickY = course.controls.forward;
    b.objects->status.handbrakeButtonPressed = grounded;
    b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(BodyOf(b).m_collisionFilterInfo);
    b.objects->aerodynamics.extraGravityws = havok::V(ExtraGravity(d.config->physics.extraGravity, chassis, grounded));
    FlyRotor(d, b, ref, chassis, origin, Analog(d.keys), delta, &course.controls, course.speedLimit);
    UpdateGear(d, b, delta);
    UpdateRotors(d, b, chassis, velocity, delta);
}
