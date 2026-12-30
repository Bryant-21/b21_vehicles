// --- A mech following the player on its own (FollowRules.h) -----------------------------------------------
// Included into Vehicles.cpp after the drive's functions: as an NPC's drive, a Drive of its own worked by the player's
// functions (WalkMech, UpdateTurret), with follow::Brain in place of the keys and Drive::orders in place of the view.
// One at a time: SpareOwn's sparedMech names one mech.

void MoveInto(RE::TESObjectREFR& ref, RE::TESObjectCELL& cell, Vec3 at, const RE::NiPoint3& angle);
void MoveParked(RE::TESObjectREFR& ref, const Config& config, Vec3 at, Vec3 angles);

constexpr std::uint32_t kFollowRecord = 'PFOL';
// How often it looks for a target and tells B21_Teams its row; seconds between bombs; how far behind the player a warp
// puts it, and how long until the next one, for its 3D to load or for the player to move on to where it has room.
constexpr float kTargetScanSeconds = 0.5F, kGuestSeconds = 0.5F, kBombSeconds = 12.0F, kWarpBehind = 1500.0F, kWarpWait = 10.0F;
// Of the hostiles round it, only this many nearest get a line-of-sight pick each scan.
constexpr std::size_t kSightPicks = 8;
// Fallout4.esm WorkshopNPCFaction: settlers.
constexpr std::uint32_t kSettlerFaction = 0x0337F3;

struct Follower {
    Drive d;
    follow::Brain brain;
    follow::Barks barks;
    RE::ObjectRefHandle target;
    float scan = 0, guest = 0, bomb = 0, warpWait = 0, portraitWait = 0;
    // Asked to stop (or out of power): it lands and stands first.
    bool stopping = false;
    bool toldWaits = false;
    // His head and shoulders for the team row, 128 square RGBA; empty until drawn.
    std::vector<std::uint8_t> portrait;
};
std::optional<Follower> follower;
// From the co-save: the mech to follow again (form id; 0 none).
std::uint32_t followAfterLoad = 0;
// [Vehicles] bFollowerVoice.
bool followVoice = true;

bool Follows(RE::TESObjectREFR& vehicle) { return follower && follower->d.handle == vehicle.GetHandle(); }

// An owned, whole mech one stands in (not ridden astride), that nobody drives.
bool MayFollow(RE::TESObjectREFR& vehicle)
{
    const auto* config = ConfigOf(&vehicle);
    return config && config->mech && !config->mech->creature && owned::Owns(vehicle) && !Destroyed(vehicle) && !vehicle.IsDeleted() &&
           !vehicle.IsDisabled() && !(drive && drive->handle == vehicle.GetHandle()) && !NpcDriven(vehicle);
}

void RemoveGuest(std::uint32_t id)
{
    if (const auto* teams = Teams(); FUSIONFRAMEWORK_API_HAS(teams, removeGuest)) teams->removeGuest(id);
}

// `told`: a notice says so.
void EndFollow(bool told)
{
    if (!follower) return;
    auto& d = follower->d;
    const auto ref = d.handle.get();
    StopFireLoop(d);
    EndEffects(d.boostEffects);
    ForgetLoops(d.loops);
    if (d.walking) HoldBomb(d, false);
    sparedMech.store(0, std::memory_order_relaxed);
    if (ref) {
        RemoveGuest(ref->GetFormID());
        if (told) Notify(i18n::Format("{} stops following you.", garage::DisplayName(*ref)).c_str());
        spdlog::info("vehicles: {} {:08X} stops following", d.config->editorId, ref->GetFormID());
    }
    follower.reset();
}

void StartFollow(RE::TESObjectREFR& vehicle, bool told)
{
    EndFollow(false);
    Follower f;
    auto& d = f.d;
    d.handle = vehicle.GetHandle();
    d.config = ConfigOf(&vehicle);
    d.assets = &AssetsOf(*d.config);
    d.power.resize(d.assets->guns.size());
    for (std::size_t i = 0; i < d.assets->guns.size(); ++i)
        if (const auto& gun = d.assets->guns[i]; RoundsOf(gun)) ammo::Restore(vehicle, *gun.form, gun.slot, gun.config, d.power[i]);
    // The laser is the gun it holds; the bomb goes by its own clip (HurledGun).
    if (const auto laser = std::ranges::find_if(d.assets->guns, [](const Gun& gun) { return !gun.config.hurled; }); laser != d.assets->guns.end())
        d.weaponIndex = static_cast<std::size_t>(laser - d.assets->guns.begin());
    d.grid = ExteriorCell(ToVec(vehicle.data.location));
    d.orders.emplace();
    f.bomb = kBombSeconds / 2;
    follower = std::move(f);
    if (told) Notify(i18n::Format("{} follows you.", garage::DisplayName(vehicle)).c_str());
    spdlog::info("vehicles: {} {:08X} follows the player", d.config->editorId, vehicle.GetFormID());
}

void StopFollow()
{
    if (!follower || follower->stopping) return;
    follower->stopping = true;
    if (const auto ref = follower->d.handle.get()) Notify(i18n::Format("{} stops following you.", garage::DisplayName(*ref)).c_str());
}

// kPreSaveGame: the thruster effects are open-ended, and nothing tracks them after a load.
void ParkFollower()
{
    if (!follower) return;
    EndEffects(follower->d.boostEffects);
    follower->d.boostShown = follower->d.verticalShown = false;
}

// Onto clear ground behind the player. False: it stays where it is, with no room there (a tight street, the deck of an
// airship high up) or a warp just made.
bool Warp(Follower& f, RE::TESObjectREFR& ref, RE::PlayerCharacter& player)
{
    auto* cell = player.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !base || f.warpWait > 0) return false;
    const float heading = player.data.angle.z;
    const Vec3 behind = ToVec(player.data.location) - RotateZ(-heading).c1 * kWarpBehind;
    auto& d = f.d;
    const auto place = FindRoom(*cell, *base, behind, heading, true);
    if (!place) {
        f.warpWait = kWarpWait;
        spdlog::info("vehicles: {} {:08X} finds no room behind the player ({:.0f} {:.0f} {:.0f}) and waits", d.config->editorId, ref.GetFormID(), behind.x, behind.y, behind.z);
        return false;
    }
    const Vec3 at = place->origin + place->axes.c2 * d.config->stance;
    d.walking.reset();
    f.brain = {};
    const auto* from = ref.GetParentCell();
    const bool here = ref.Get3D() && from && SamePlace(*from, *cell);
    if (here) MoveParked(ref, *d.config, at, {0, 0, heading});
    else {
        LeaveLight(ref);
        MoveInto(ref, *cell, at, {0, 0, heading});
        f.warpWait = kWarpWait;
    }
    d.grid = ExteriorCell(at);
    spdlog::info("vehicles: {} {:08X} warps behind the player ({:.0f} {:.0f} {:.0f}{})", d.config->editorId, ref.GetFormID(), at.x, at.y, at.z,
        here ? "" : ", waiting for its 3D");
    return true;
}

// The player's nearest enemy in its sight (follow::Choose), kept while not much farther than the nearest or a bomb is meant for it.
RE::ObjectRefHandle FollowTarget(Follower& f, RE::PlayerCharacter& player, RE::TESObjectCELL& cell, Vec3 eyes, bool throwing)
{
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return {};
    static auto* const settlers = fusionframework::forms::LookupForm<RE::TESFaction>(kSettlerFaction, "Fallout4.esm");
    const auto friends = FindCompanions(f.d, player);
    std::vector<std::pair<follow::Candidate, RE::NiPointer<RE::Actor>>> seen;
    for (const auto& handle : lists->highActorHandles) {
        auto actor = handle.get();
        if (!actor || actor->IsDisabled() || !actor->Get3D() || !actor->GetHostileToActor(&player)) continue;
        const float distance = (BodyMiddle(*actor) - eyes).Length();
        if (distance > follow::kFightRange) continue;
        seen.push_back({{distance, true, actor.get() == &player || std::ranges::contains(friends, actor.get()), settlers && actor->IsInFaction(settlers),
                            actor->IsDead(false)}, std::move(actor)});
    }
    std::ranges::sort(seen, {}, [](const auto& one) { return one.first.distance; });
    if (seen.size() > kSightPicks) seen.resize(kSightPicks);
    std::vector<follow::Candidate> candidates;
    std::optional<std::size_t> current;
    for (auto& [candidate, actor] : seen) {
        candidate.seen = follow::Targetable({candidate.distance, true, candidate.friendly, candidate.settler, candidate.dead, true}) &&
                         !gunfire::Pick(&cell, eyes, BodyMiddle(*actor), false);
        if (actor->GetHandle() == f.target) current = candidates.size();
        candidates.push_back(candidate);
    }
    const auto chosen = follow::Choose(candidates, current, throwing);
    return chosen ? seen[*chosen].second->GetHandle() : RE::ObjectRefHandle{};
}

// His head and shoulders as a silhouette, from the front: the top third of his model as it stands. Empty while its
// geometry has no CPU copy yet (fusionframework::icons::Collect).
std::vector<std::uint8_t> FollowPortrait(RE::NiAVObject& root)
{
    namespace icons = fusionframework::icons;
    constexpr int kSide = 128;
    std::vector<icons::Triangle> triangles;
    bool loading = false;
    if (!icons::Collect(root, icons::ModelSpace(), triangles, loading) || triangles.empty()) return {};
    float low = triangles.front()[0].z, high = low;
    for (const auto& triangle : triangles)
        for (const auto& p : triangle) low = std::min(low, p.z), high = std::max(high, p.z);
    const float cut = high - (high - low) / 3.0F;
    std::erase_if(triangles, [cut](const icons::Triangle& t) { return std::ranges::all_of(t, [cut](const icons::Point& p) { return p.z < cut; }); });
    const auto icon = icons::Downsample(icons::Rasterize(triangles, icons::View::Front), icons::kWidth, kSide);
    if (icon.empty()) return {};
    std::vector<std::uint8_t> rgba(kSide * kSide * 4, 0);
    for (const auto& run : icon)
        for (int x = std::max(run.x, 0); x < std::min(run.x + run.length, kSide); ++x) {
            if (run.y < 0 || run.y >= kSide) continue;
            auto* pixel = &rgba[static_cast<std::size_t>(run.y * kSide + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = 255;
            pixel[3] = static_cast<std::uint8_t>(run.alpha);
        }
    return rgba;
}

// Its row on B21_Teams' team HUD: name, health and its picture.
void TellTeams(Follower& f, RE::TESObjectREFR& ref, float delta)
{
    const auto* teams = Teams();
    if (!FUSIONFRAMEWORK_API_HAS(teams, setGuest) || (f.guest -= delta) > 0) return;
    f.guest = kGuestSeconds;
    if (auto* root = ref.Get3D(); f.portrait.empty() && root && (f.portraitWait -= kGuestSeconds) <= 0) {
        f.portrait = FollowPortrait(*root);
        f.portraitWait = 5.0F;
        if (!f.portrait.empty()) spdlog::info("vehicles: {}'s team portrait drawn", f.d.config->editorId);
    }
    const auto name = garage::DisplayName(ref);
    const B21Teams_Guest guest{sizeof(guest), ref.GetFormID(), name.c_str(), healthOn ? HealthFraction(ObjectHealth(ref), f.d.config->health) : -1.0F,
                               f.portrait.empty() ? nullptr : f.portrait.data()};
    teams->setGuest(&guest);
}

// Main thread, every frame after the NPCs' drives.
void Following(RE::PlayerCharacter& player, float delta)
{
    if (followAfterLoad && !follower) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(std::exchange(followAfterLoad, 0));
        if (ref && MayFollow(*ref)) StartFollow(*ref, false);
    }
    if (!follower) return;
    auto& f = *follower;
    auto& d = f.d;
    const auto ref = d.handle.get();
    if (!ref || !MayFollow(*ref)) {
        // The player got in, or it was wrecked, scrapped or lost: no notice needed.
        return EndFollow(false);
    }
    f.warpWait = std::max(0.0F, f.warpWait - delta);
    TellTeams(f, *ref, delta);
    auto* here = player.GetParentCell();
    if (here->IsInterior()) {
        if (!std::exchange(f.toldWaits, true)) Notify(i18n::Format("{} waits outside.", garage::DisplayName(*ref)).c_str());
        return;
    }
    f.toldWaits = false;
    auto* root = ref->Get3D();
    auto* cell = ref->GetParentCell();
    const bool loaded = root && cell && cell->GetbhkWorld();
    const bool sameWorld = cell && !cell->IsInterior() && cell->worldSpace == here->worldSpace;
    const Vec3 origin = ToVec(ref->data.location), to = ToVec(player.data.location) - origin;
    const float distance = std::hypot(to.x, to.y);
    if (!f.stopping && follow::Warps(loaded, sameWorld, distance) && Warp(f, *ref, player)) return;
    if (!loaded) return;

    const auto* w = d.walking ? &*d.walking : nullptr;
    const Vec3 eyes = w ? ToVec(w->root->world.translate) + FromNi(w->root->world.rotate).Apply(w->eye) : origin + kUp * 800.0F;
    const bool throws = w && mech::WindsUp(w->walker, *d.assets->rig);
    bool spotted = false;
    if ((f.scan -= delta) <= 0) {
        f.scan = kTargetScanSeconds;
        const bool had = static_cast<bool>(f.target.get());
        f.target = f.stopping ? RE::ObjectRefHandle{} : FollowTarget(f, player, *cell, eyes, throws);
        spotted = !had && f.target.get();
    }
    const auto target = ActorOf(f.target);
    const auto aim = target && !target->IsDead(false) ? std::optional{BodyMiddle(*target)} : std::nullopt;
    // What the target of a throw hides behind: the bomb flies nearly level and may burst there.
    const auto cover = throws && aim ? gunfire::Pick(cell, eyes, *aim, false) : std::nullopt;

    const follow::Situation s{distance, to.z, std::remainder(Heading(to) - ref->data.angle.z, 2.0F * kPi), w ? w->stop : mech::Stop::kNone,
                              BoostsUp(*d.config), d.boostMeter.charge, w && w->jet.airborne};
    const auto orders = f.stopping ? follow::Orders{} : follow::Step(f.brain, s, delta);
    if (orders.warp && Warp(f, *ref, player)) return;
    d.keys = {};
    d.keys.stickY = orders.ahead;
    d.keys.stickX = orders.turn;
    d.boostHeld = orders.run;
    d.orders->aim = aim;
    d.fireDown = aim && !cover;
    if (d.walking) {
        // The key itself: let go before it lights, Jetpack::Press would stomp.
        d.walking->jet.key.Press(orders.jet);
        f.bomb -= delta;
        // Only with one loaded: HurlReady clicks dry at the player for none.
        const auto hurled = HurledGun(d);
        const bool bombReady = hurled && d.power[*hurled].cooldown <= 0.0F &&
                            (GodMode() || ammo::Loaded(d.power[*hurled].charge, ammo::Capacity(d.assets->guns[*hurled].config)) > 0);
        const Vec3 burst = aim ? eyes + (*aim - eyes) * cover.value_or(1.0F) : origin;
        float nearest = 0;
        if (aim && (throws || (bombReady && f.bomb <= 0))) {
            const auto clear = [&](const RE::Actor& who) {
                const Vec3 at = ToVec(who.data.location);
                return std::min((*aim - at).Length(), (burst - at).Length());
            };
            nearest = clear(player);
            for (const auto* other : FindCompanions(d, player)) nearest = std::min(nearest, clear(*other));
        }
        if (throws) d.walking->lowerAsked = follow::PutsBack(std::hypot(burst.x - origin.x, burst.y - origin.y), nearest);
        else if (aim && bombReady && f.bomb <= 0 && follow::Bombs((*aim - origin).Length(), nearest)) {
            d.walking->hurlAsked = true;
            f.bomb = kBombSeconds;
        }
    }
    WalkMech(d, player, *ref, *root, delta);
    if (!d.walking) return;
    const Basis chassis = RotateZ(-ref->data.angle.z);
    UpdateTurret(d, player, *ref, chassis, delta);
    MoveHeadlight(*ref, *d.config, *d.assets, chassis, ToVec(ref->data.location));
    if (followVoice && !f.stopping && f.barks.Step(delta, spotted, aim.has_value(), Roll())) Speak(d);
    if (!d.powered && !f.stopping) {
        Notify(i18n::Format("{} is out of power and stops following you.", garage::DisplayName(*ref)).c_str());
        f.stopping = true;
    }
    if (f.stopping && !d.walking->jet.airborne && d.walking->walker.gait == mech::Gait::kIdle) EndFollow(false);
}

void SaveFollow(const F4SE::SerializationInterface* serial)
{
    const auto ref = follower && !follower->stopping ? follower->d.handle.get() : nullptr;
    if (ref && serial->OpenRecord(kFollowRecord, 1)) serial->WriteRecordData(ref->GetFormID());
}

bool LoadFollow(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kFollowRecord) return false;
    std::uint32_t id = 0;
    if (version == 1 && length == sizeof(id) && serial->ReadRecordData(id) == 4) followAfterLoad = serial->ResolveFormID(id).value_or(0);
    return true;
}

// kPreLoadGame's Reset has ended the old game's follower already.
void RevertFollow() { followAfterLoad = 0; }
