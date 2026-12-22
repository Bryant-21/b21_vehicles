// An empty stern after launch is different from a ship that has never carried its rowboat.
constexpr std::uint32_t kDavitsRecord = 'DAVI';
std::unordered_set<std::uint32_t> suppliedShips;

void SupplyRowboat(RE::TESObjectREFR& ship)
{
    const auto id = ship.GetFormID();
    if (suppliedShips.contains(id) || ship.IsDeleted() || ship.IsDisabled() || Destroyed(ship)) return;
    // Placement previews have no live Havok body and must never create permanent vehicles.
    auto* collision = Chassis(ship.Get3D());
    if (!owned::Owns(ship) && (!collision || !collision->GetBody())) return;
    if (std::ranges::contains(moorings, id, &Mooring::ship)) {
        suppliedShips.insert(id);
        return;
    }
    for (const auto& [base, config] : configs) {
        if (!config.dock || !config.dock->davit) continue;
        auto* boat = RE::TESForm::GetFormByID<RE::TESFurniture>(base->GetFormID());
        if (boat && BuildDocked(&ship, *boat)) suppliedShips.insert(id);
        return;
    }
}

bool ClearStern(RE::TESObjectREFR& ship, const Dock& berth, const Docking& boat)
{
    auto* cell = ship.GetParentCell();
    if (!cell || !cell->GetbhkWorld()) return false;
    const auto frame = RotateZ(-ship.data.angle.z);
    const Vec3 origin = ToVec(ship.data.location);
    constexpr auto layers = (1ULL << std::to_underlying(RE::COL_LAYER::kStatic)) | (1ULL << std::to_underlying(RE::COL_LAYER::kTerrain)) |
                            (1ULL << std::to_underlying(RE::COL_LAYER::kGround)) | (1ULL << std::to_underlying(RE::COL_LAYER::kProps));
    for (const float time : {dock::kStart, dock::kDrift}) {
        const Vec3 at = dock::Place(berth, boat, time);
        for (const float x : {-120.0F, 0.0F, 120.0F}) {
            const Vec3 keel = origin + frame.Apply(at + Vec3{x, 0, 0});
            if (!WaterSurface(*cell, keel, boat.mark.z + 25.0F, 0.0F)) return false;
            if (PickOn(*cell, {keel.x, keel.y, origin.z + berth.at.at.z}, keel, layers)) return false;
        }
    }
    return true;
}

void MoveDavitLines(Mooring& m, RE::TESObjectREFR& ship, const Dock& berth, float height)
{
    auto* root = ship.Get3D() ? ship.Get3D()->IsNode() : nullptr;
    if (!root || m.approach) return;
    if (m.lines && m.lines->parent == root && m.way == 0) return;
    if (!m.lines) m.lines = LoadModel("B21_Vehicles\\Mods\\Constitution\\Davits01.nif");
    if (!m.lines) return;
    if (m.lines->parent != root) root->AttachChild(m.lines.get(), true);
    // The lines run diagonally in from the original pulleys. Keep their horizontal reach until the rowboat floats.
    const float stretch = 1.0F + (berth.at.at.z - height) / dock::kDavitDrop;
    for (const auto* name : {"B21Veh_DavitA", "B21Veh_DavitB"})
        if (auto* line = m.lines->GetObjectByName(RE::BSFixedString(name))) {
            line->local.scale = std::max(0.001F, dock::Ease(m.time / dock::kDrift));
            line->local.rotate = ToNi(Basis{{1, 0, 0}, {0, 1, 0}, {0, 0, stretch}});
        }
    UpdateNode(m.lines.get());
}

void SetCarried(RE::TESObjectREFR& vehicle, Vec3 at, const Basis& axes, std::array<int, 2>& grid);
