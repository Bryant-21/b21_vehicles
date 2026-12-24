constexpr std::uint32_t kTraderRecord = 'VTRD', kTraderNpc = 0x000FE2, kTraderPickup = 0x000821, kTraderChest = 0x000FEF;
constexpr float kTraderRange = 5700.0F;
enum class Visit : std::uint32_t { kArriving, kOpen, kLeaving, kGone };

struct TraderVisit {
    std::uint32_t post = 0, truck = 0, driver = 0, unused = 0;  // The last keeps the co-save record's layout.
    Vec3 park, exit;
    Visit phase = Visit::kArriving;
    float closes = 0, nextVisit = 0;
};
TraderVisit visit;
std::mutex traderLock;
bool vehicleTrader = true;
float traderScan = 0, traderWait = 0, deliveryWait = 0, leaving = 0;
unsigned traderLane = 0;
// How often the driver has taken the wheel on this leg. Not saved.
unsigned traderTries = 0;
constexpr unsigned kTraderTries = 2;
// Where the trader's first leg ends and the lane past the post begins, until the pickup gets there. Not saved: after a
// load it heads straight for the post.
std::optional<Vec3> traderEntry;

float TraderDay()
{
    const auto* calendar = RE::Calendar::GetSingleton();
    return calendar && calendar->gameDaysPassed ? calendar->gameDaysPassed->GetValue() : 0.0F;
}

bool IsTraderTruck(const RE::TESObjectREFR& ref)
{
    return visit.truck && ref.GetFormID() == visit.truck &&
        ref.GetObjectReference() == fusionframework::forms::LookupForm<RE::TESFurniture>(kTraderPickup, "B21_Vehicles.esp");
}

RE::ObjectRefHandle TraderPickup()
{
    auto* truck = visit.truck ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(visit.truck) : nullptr;
    return truck && !truck->IsDeleted() && IsTraderTruck(*truck) && !owned::Owns(*truck) ? truck->GetHandle() : RE::ObjectRefHandle{};
}

RE::Actor* TraderDriver()
{
    auto* driver = visit.driver ? RE::TESForm::GetFormByID<RE::Actor>(visit.driver) : nullptr;
    auto* base = fusionframework::forms::LookupForm<RE::TESNPC>(kTraderNpc, "B21_Vehicles.esp");
    return driver && !driver->IsDeleted() && base && driver->GetObjectReference() == base ? driver : nullptr;
}

RE::BGSKeyword* TraderChestLink()
{
    static auto* const link = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x10FCD1, "Fallout4.esm");  // VendorContainerKeyword01
    return link;
}

// The chest of goods that lasts the visit: the game's trade window copies in what the actor's vendor chest links hold.
// Placed as the trader opens, not from our own Trade: FusionFramework's quick trade opens that window by itself.
void StockTrader(RE::PlayerCharacter& player, RE::TESObjectREFR& driver)
{
    auto* link = TraderChestLink();
    if (!link || driver.GetLinkedRef(link)) return;
    const auto id = PlaceGangRef(kTraderChest, player, ToVec(driver.data.location) - kUp * 500.0F, 0);
    auto* chest = id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr;
    if (!chest) return spdlog::warn("vehicles: trader {:08X} has no goods: their chest could not be placed", driver.GetFormID());
    driver.SetLinkedRef(chest, link);
    spdlog::info("vehicles: trader {:08X} stocked from chest {:08X}", driver.GetFormID(), id);
}

void OpenTraderBarter(RE::TESObjectREFR& driver)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return;
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::Actor>(), &driver);
    vm->DispatchMethodCall(handle, "Actor", "ShowBarterMenu", [](RE::BSScrapArray<RE::BSScript::Variable>&) { return true; },
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

bool TraderPost(RE::TESObjectREFR& ref)
{
    const auto* base = ref.GetObjectReference();
    if (!base || base->GetFormID() != 0x0A46FC || ref.IsDisabled() || ref.IsDeleted() || !ref.Get3D()) return false;
    static auto* const linked = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
    auto* bench = linked ? ref.GetLinkedRef(linked) : nullptr;
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!bench || bench->IsDisabled() || bench->IsDeleted() || !vm) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), bench);
    RE::BSTSmartPointer<RE::BSScript::Object> script;
    if (handle == policy.EmptyHandle() || !vm->FindBoundObject(handle, "WorkshopScript", false, script, false) || !script) return false;
    const auto* owned = script->GetProperty(RE::BSFixedString("OwnedByPlayer"));
    return owned && owned->is<bool>() && RE::BSScript::get<bool>(*owned);
}

bool TraderOpen()
{
    if (!vehicleTrader || visit.phase != Visit::kOpen) return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* driver = TraderDriver();
    const auto truck = TraderPickup().get();
    return player && !drive && !player->IsInCombat() && driver && driver->Get3D() && !driver->IsDead(true) && !driver->IsInCombat() &&
        truck && truck->Get3D() && !Destroyed(*truck) && truck->data.location.GetDistance(driver->data.location) < 700.0F &&
        truck->data.location.GetDistance(player->data.location) < 850.0F;
}

bool TraderTruckText(RE::TESObjectREFR&, RE::BSString& text)
{
    if (!TraderOpen()) return false;
    text.Set(std::format("{}\n{}", i18n::Text("Traveling Vehicle Trader"), i18n::Text("Trade")).c_str(), 0);
    return true;
}

bool TradeAtTruck()
{
    if (!TraderOpen()) return false;
    OpenTraderBarter(*TraderDriver());
    return true;
}

void SetVehicleTrader(bool on)
{
    vehicleTrader = on;
    traderScan = 0;
}

void RegisterTrader()
{
    garage::AddMenuEntry({.label = i18n::Text("Trade"),
        .shown = [](RE::TESObjectREFR& ref) { return ref.GetFormID() == visit.driver && TraderOpen(); },
        .chosen = &OpenTraderBarter});
}

void RetireTrader()
{
    const auto truck = TraderPickup();
    auto* driver = TraderDriver();
    std::erase_if(npcDrives, [&](NpcDrive& n) {
        if (!n.delivery) return false;
        ReleaseNpc(n, false, false);
        return true;
    });
    if (driver) {
        auto* link = TraderChestLink();
        auto* chest = link ? driver->GetLinkedRef(link) : nullptr;
        if (chest) Remove(chest->GetHandle());
        Remove(driver->GetHandle());
    }
    Remove(truck);
    spdlog::info("vehicles: trader {:08X} left post {:08X}", visit.driver, visit.post);
    visit = {.nextVisit = visit.nextVisit};
    traderWait = 0;
    traderTries = 0;
    traderEntry.reset();
}

constexpr unsigned kTraderLanes = 96;

bool CallTrader(RE::PlayerCharacter& player, RE::TESObjectREFR& post)
{
    auto* cell = post.GetParentCell();
    auto* pickup = fusionframework::forms::LookupForm<RE::TESFurniture>(kTraderPickup, "B21_Vehicles.esp");
    const auto* config = pickup ? VehicleConfig(*pickup) : nullptr;
    if (!config || !cell || !cell->worldSpace || !FreeNpcSlot()) return false;

    // Try one through route at a time, kTraderLanes in all. The same lane must let the loaded pickup arrive and leave.
    const auto lane = traderLane++;
    const Basis yaw = RotateZ(-post.data.angle.z + (lane % 16) * (kPi / 8.0F));
    const float side = ((lane / 16) % 2 ? -1.0F : 1.0F) * (520.0F + 350.0F * ((lane / 32) % 3));
    const auto middle = ToVec(post.data.location) + yaw.c0 * side;
    const auto box = BoundsOf(*pickup);
    const auto spot = [&](Vec3 at, const Basis& yaw, float reach = 360.0F) -> std::optional<Vec3> {
        if (!OverLoadedGround(*cell, at)) return {};
        const auto hit = gunfire::Pick(cell, at + kUp * reach, at - kUp * reach);
        if (!hit) return {};
        at.z += reach - 2.0F * reach * *hit;
        const auto place = PlaceOn(box, GroundUnder(cell, at, yaw), {});
        if (!place) return {};
        at = at + place->origin;
        if (WaterSurface(*cell, at, box.max.z + 500.0F, 0) || !BoxClear(*cell, box, {at, yaw})) return {};
        return at;
    };
    constexpr float kRun = 1700.0F;
    const auto entry = spot(middle - yaw.c1 * kRun, yaw);
    if (!entry) return false;
    const auto park = spot(middle, yaw), end = spot(middle + yaw.c1 * kRun, yaw);
    if (!park || !end || std::abs(park->z - post.data.location.z) > 150.0F) return false;
    bool wet = false;
    const auto floor = RoadFloor(*cell, *config, box, wet);
    const auto clear = [&](Vec3 a, Vec3 b) {
        const auto blocked = [&](Vec3 start, Vec3 finish) { return gunfire::Pick(cell, start, finish, false); };
        return npcdrive::RoadClear(a, b, (box.max.x - box.min.x) * 0.5F, blocked, floor, (b - a).Length() + 1);
    };
    if (!clear(*entry, *park) || !clear(*park, *end)) return false;

    // The pickup comes from well outside the settlement, out of sight, to where the lane begins. After every lane has been
    // tried once, ground that is not clear all the way will do: the driver steers around what is in the way.
    struct Start {
        Vec3 at, beside;
        float heading;
    };
    const auto eye = gunfire::CameraPoint(0), view = gunfire::CameraPoint(1) - eye;
    const auto start = [&]() -> std::optional<Start> {
        for (const float run : {3000.0F, 2200.0F, 1500.0F})
            for (const float turn : {0.0F, kPi / 6, -kPi / 6, kPi / 3, -kPi / 3}) {
                const Basis way = RotateZ(-post.data.angle.z + (lane % 16) * (kPi / 8.0F) + turn);
                const auto at = spot(*entry - way.c1 * run, way);
                if (!at || (*at - ToVec(player.data.location)).Length() < 2000.0F) continue;
                const auto cab = *at + kUp * 120.0F;
                if (!gang::OutOfView(view, cab - eye) && !gunfire::Pick(cell, eye, cab)) continue;
                const auto sideSpot = *at - way.c0 * (50.0F - box.min.x);
                const auto ground = floor(sideSpot);
                if (!ground || (lane < kTraderLanes && !clear(*at, *entry))) continue;
                const Vec3 beside{sideSpot.x, sideSpot.y, *ground};
                if (BoxClear(*cell, {{-30, -30, 0}, {30, 30, 180}}, {beside, way})) return Start{*at, beside, Heading(way.c1)};
            }
        return {};
    }();
    if (!start) return false;

    // They leave the way they were heading, about a cell past the post, or as far as there is ground to stand on. The way
    // need not be clear: the driver steers around what is in it.
    const auto exit = [&] {
        for (const float run : {4096.0F, 3000.0F, 2000.0F, 1000.0F})
            for (const float turn : {0.0F, kPi / 6, -kPi / 6, kPi / 3, -kPi / 3}) {
                const Basis way = RotateZ(-post.data.angle.z + (lane % 16) * (kPi / 8.0F) + turn);
                if (const auto at = spot(*end + way.c1 * run, way, 1500.0F)) return *at;
            }
        return *end;
    }();

    visit = {.post = post.GetFormID(), .park = *park, .exit = exit};
    traderEntry = *entry;
    visit.truck = PlaceGangRef(kTraderPickup, player, start->at, start->heading);
    visit.driver = PlaceGangRef(kTraderNpc, player, start->beside, start->heading);
    const auto truck = TraderPickup().get();
    if (!truck || !TraderDriver()) {
        RetireTrader();
        return false;
    }
    mods::Set(*truck, {"b21_suspension_offroad", "b21_wheels_offroad", "b21_luggage_rack", "b21_trader_load"});
    std::vector<std::size_t> rusty;
    for (std::size_t i = 0; i < config->paints.size(); ++i)
        if (config->paints[i].name.starts_with("Rusty")) rusty.push_back(i);
    if (!rusty.empty()) garage::SetPaint(*truck, rusty[std::min(rusty.size() - 1, static_cast<std::size_t>(Roll() * static_cast<float>(rusty.size())))]);
    traderLane = 0;
    spdlog::info("vehicles: trader {:08X} bringing pickup {:08X} to post {:08X} from {:.0f} away", visit.driver, visit.truck, visit.post,
        (start->at - ToVec(post.data.location)).Length());
    return true;
}

void StepVehicleTrader(RE::PlayerCharacter& player, float delta)
{
    static const bool registered = [] { RegisterTrader(); return true; }();
    if (!vehicleTrader && !visit.truck && !visit.driver) return;
    if ((traderScan -= delta) > 0) return;
    const std::scoped_lock guard(traderLock);
    const float today = TraderDay();
    const auto* cell = player.GetParentCell();
    traderScan = 0.5F;
    if (!visit.truck && !visit.driver) {
        if (today < visit.nextVisit || !cell || !cell->worldSpace || player.IsInCombat() || !cell->GetbhkWorld()) return;
        auto* tes = RE::TES::GetSingleton();
        if (!tes) return;
        RE::NiPointer<RE::TESObjectREFR> post;
        tes->ForEachReferenceInRange(player.data.location, kTraderRange, [&](RE::TESObjectREFR* ref) {
            if (!ref || !TraderPost(*ref)) return RE::BSContainer::ForEachResult::kContinue;
            post.reset(ref);
            return RE::BSContainer::ForEachResult::kStop;
        });
        if (post) CallTrader(player, *post);
        else traderScan = 5.0F;
        return;
    }
    auto* post = visit.post ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(visit.post) : nullptr;
    auto* driver = TraderDriver();
    const auto truck = TraderPickup().get();
    if (!vehicleTrader || !post || !driver || !truck || !SameSpace(cell, post->GetParentCell()) ||
        post->data.location.GetDistance(player.data.location) > kTraderRange + 1400.0F || !TraderPost(*post) ||
        driver->IsDead(true) || Destroyed(*truck)) {
        RetireTrader();
        return;
    }
    if (visit.phase == Visit::kGone) {
        const Vec3 eye = gunfire::CameraPoint(0);
        if (gang::OutOfView(gunfire::CameraPoint(1) - eye, ToVec(truck->data.location) - eye) &&
            truck->data.location.GetDistance(player.data.location) > 1200.0F) RetireTrader();
        return;
    }
    if (visit.phase == Visit::kOpen) {
        StockTrader(player, *driver);
        const auto* ui = RE::UI::GetSingleton();
        if ((deliveryWait -= traderScan) <= 0 && truck->Get3D() && ui && !ui->GetMenuOpen(RE::BarterMenu::MENU_NAME))
            deliveryWait = repair::DeliverFromTrader(*truck) ? 0.0F : 10.0F;
        if (today < visit.closes || player.IsInCombat() || driver->IsInCombat() || truck->data.location.GetDistance(player.data.location) < 550.0F) return;
        visit.phase = Visit::kLeaving;
        leaving = 0;
        spdlog::info("vehicles: trader {:08X} setting out for {:.0f} away", visit.driver, (visit.exit - ToVec(truck->data.location)).Length());
    }
    const bool arriving = visit.phase == Visit::kArriving;
    // Wedged on something on the way out: gone once out of sight.
    if (!arriving && (leaving += traderScan) > 120.0F) {
        visit.phase = Visit::kGone;
        return;
    }
    // Past the turn into the lane without stopping there.
    if (!arriving || (traderEntry && npcdrive::Level(*traderEntry - ToVec(truck->data.location)).Length() < 600.0F)) traderEntry.reset();
    const auto target = traderEntry ? *traderEntry : arriving ? visit.park : visit.exit;
    if (const auto driving = std::ranges::find_if(npcDrives, [](const NpcDrive& n) { return n.delivery; }); driving != npcDrives.end()) {
        driving->post = target;
        return;
    }
    // A driver who has given up on the way in that often is walled off (a closed gate): they trade where they stand, or
    // they would climb back in and ram it for the rest of the visit. On the way out they are done.
    const bool walledOff = traderTries >= kTraderTries;
    if (walledOff || npcdrive::Level(target - ToVec(truck->data.location)).Length() < npcdrive::kFollowArrive + 50.0F) {
        if (arriving) {
            if (walledOff) visit.exit = ToVec(truck->data.location);
            visit.phase = Visit::kOpen;
            visit.closes = today + 6.0F / 24.0F;
            visit.nextVisit = today + 2.0F + 2.0F * Roll();
            spdlog::info("vehicles: trader {:08X} open for business at {:08X}{}", visit.driver, visit.post, walledOff ? ", as near as they got" : "");
        } else visit.phase = Visit::kGone;
        traderWait = 0;
        traderTries = 0;
        return;
    }
    if ((traderWait += traderScan) > 15.0F) {
        visit.phase = Visit::kGone;
        return;
    }
    if (!driver->Get3D() || !driver->GetParentCell() || !truck->Get3D() || driver->IsInCombat() ||
        driver->data.location.GetDistance(truck->data.location) > 700.0F) return;
    if (const auto slot = FreeNpcSlot())
        if (auto n = BoardNpc(*driver, *truck, *slot)) {
            n->follows = n->delivery = true;
            n->post = target;
            npcDrives.push_back(std::move(*n));
            ++traderTries;
        }
}

void SaveTrader(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(traderLock);
    if ((visit.truck || visit.nextVisit > 0) && serial->OpenRecord(kTraderRecord, 1)) serial->WriteRecordData(visit);
}

bool LoadTrader(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kTraderRecord) return false;
    TraderVisit saved;
    if (version != 1 || length != sizeof(saved) || serial->ReadRecordData(saved) != sizeof(saved)) return true;
    if (saved.post) saved.post = serial->ResolveFormID(saved.post).value_or(0);
    if (saved.driver) saved.driver = serial->ResolveFormID(saved.driver).value_or(0);
    if (saved.truck) saved.truck = serial->ResolveFormID(saved.truck).value_or(0);
    const std::scoped_lock guard(traderLock);
    visit = saved;
    return true;
}

void RevertTrader()
{
    const std::scoped_lock guard(traderLock);
    visit = {};
    traderScan = traderWait = deliveryWait = leaving = 0;
    traderLane = traderTries = 0;
    traderEntry.reset();
}
