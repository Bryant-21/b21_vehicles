// GroundTop includes water and leaves the aircraft itself out. The horizontal picks catch thin obstacles between samples.
std::optional<float> NpcFlightTop(RE::TESObjectCELL& cell, Vec3 origin, Vec3 way, float reach, npcflight::Clearance route = {}, bool crossing = false)
{
    const Vec3 right{way.y, -way.x, 0};
    float highest = std::numeric_limits<float>::lowest();
    for (float aside : {0.0F, -600.0F, 600.0F}) {
        const Vec3 start = origin + right * aside;
        const int steps = route.advance > 0 && aside == 0 ? 8 : 2;
        for (int i = 0; i <= steps; ++i) {
            const Vec3 at = start + way * (reach * i / steps);
            auto top = OverLoadedGround(cell, at) ? GroundTop(cell, at) : std::nullopt;
            // The next world has no collision here yet. Hold altitude across that gap and still avoid local obstacles.
            if (!top && crossing) {
                const auto [x, y] = ExteriorCell(at);
                const auto world = cell.worldSpace->GetFormID();
                const auto next = taxi::RegionAt(FlightRegions(), world, x, y);
                if (next && next != world) top = origin.z - route.cruise;
            }
            if (!top) return std::nullopt;
            highest = std::max(highest, *top);
        }
        const Vec3 from = start + kUp * 175.0F;
        if (gunfire::Pick(&cell, from, from + way * reach, false)) highest = std::max(highest, from.z);
        if (route.advance > 0 && origin.z - highest >= route.advance) {
            const Vec3 floor = start - kUp * (route.advance - 1.0F);
            if (gunfire::Pick(&cell, floor, floor + way * reach, false)) highest = floor.z;
        }
    }
    return highest;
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
