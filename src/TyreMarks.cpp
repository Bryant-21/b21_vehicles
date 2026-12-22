#include "pch.h"

#include "TyreMarks.h"

#include "GameIDs.h"
#include "NiBasis.h"

#include <RE/B/BSModelDB.h>
#include <RE/B/BSPrecomputedVisibility.h>
#include <RE/N/NiCloningProcess.h>
#include <RE/N/NiUpdateData.h>

#include <array>
#include <format>
#include <optional>
#include <utility>

namespace vehicles::marks {
namespace {
// Meshes\B21_Vehicles\TyreMark.nif (in B21_Vehicles - Main.ba2): one BSTriShape in the strips' vertex format with an
// alpha-blended effect shader whose texture (in B21_Vehicles - Textures.ba2) is the tread (white, its alpha the pattern).
// WakeFoam.nif is the same with the foam's texture, TrackMark.nif with a tank track's links.
enum class Kind : std::uint8_t { kTyre, kFoam, kTrack };
constexpr std::array<const char*, 3> kTemplates{"B21_Vehicles\\TyreMark.nif", "B21_Vehicles\\WakeFoam.nif", "B21_Vehicles\\TrackMark.nif"};
constexpr std::array<const char*, 3> kNames{"tyre marks", "wake foam", "track marks"};
// A vehicle laid nothing for this long (no longer driven): its strips end, so they age and fade.
constexpr double kStaleSeconds = 1.0;
// A drifting chunk moves whole between rebuilds; it is rebuilt once a point may have strayed this far (game units) from
// where its own drift took it, at most every kRedrawSeconds: a chunk laid while the boat sped up or turned.
constexpr float kDriftSlack = 8.0F;
constexpr double kRedrawSeconds = 0.25;

using CreateTriShapeFn = RE::BSGraphics::TriShape* (*)(RE::BSGraphics::Renderer*, std::uint32_t&, void*, std::uint64_t, RE::BSGraphics::IndexBuffer*);
using CreateIndexBufferFn = RE::BSGraphics::IndexBuffer* (*)(RE::BSGraphics::Renderer*, std::uint32_t, const std::uint16_t*);

bool enabled = true;
// A template could not be used: logged once, none of that kind this session.
std::array<bool, 3> broken{};
std::array<RE::NiPointer<RE::NiNode>, 3> sources;
RE::BSGraphics::IndexBuffer* indexBuffer = nullptr;

struct Chunk {
    // Its clone of the template, the shape in it and the template's renderer data the clone came with (its reference
    // goes with the shape, so this plugin never releases it).
    RE::NiPointer<RE::NiNode> root;
    RE::BSTriShape* shape = nullptr;
    void* templateData = nullptr;
    Kind kind = Kind::kTyre;
    // The cell whose 3D it hangs under, by id (a runtime cell can be freed before the marks fade), and its attach node
    // as it was then (an unloaded cell's is gone: compared, never used).
    std::uint32_t cell = 0;
    RE::NiNode* parent = nullptr;
    std::vector<skid::StripPoint> points;
    Vec3 origin;
    // Foam moves on as it ages, each point at its own drift (wake::Drifted). The node moves `offset` from the origin at
    // the mean of its points' drifts (game units/s), and each rebuild draws every point where its own drift took it;
    // `spread` is how far the furthest point's drift is off that mean, so how fast the drawing goes stale.
    Vec3 offset, drift;
    float spread = 0;
    double drawnAt = 0;
    float width = 0, vStart = 0, vEnd = 0;
    // Seconds since its last point; the fade it was last drawn at.
    float age = 0, drawnFade = -1;
    bool dirty = false;
};

struct LaneState {
    std::optional<std::size_t> chunk;
    Vec3 last;
};

struct VehicleMarks {
    std::uint32_t vehicle = 0;
    Kind kind = Kind::kTyre;
    std::vector<Chunk> chunks;
    skid::Ring ring;
    std::vector<LaneState> lanes;
    double laid = 0;
};
std::vector<VehicleMarks> vehicles;
double clock = 0;

RE::BSGraphics::Renderer* Renderer()
{
    auto* data = RE::BSGraphics::GetRendererData();
    return data ? reinterpret_cast<RE::BSGraphics::Renderer*>(reinterpret_cast<std::byte*>(data) - offsetof(RE::BSGraphics::Renderer, data)) : nullptr;
}

void Fail(Kind kind, std::string_view why)
{
    if (!std::exchange(broken[std::to_underlying(kind)], true)) spdlog::error("vehicles: {} off for this session: {}", kNames[std::to_underlying(kind)], why);
}

float Fade(const Chunk& c) { return c.kind == Kind::kFoam ? wake::SteppedFade(c.age) : skid::SteppedFade(c.age); }

RE::BSTriShape* FirstShape(RE::NiAVObject* object)
{
    if (!object) return nullptr;
    if (auto* shape = object->IsTriShape()) return shape;
    if (auto* node = object->IsNode())
        for (auto& child : node->children)
            if (auto* shape = FirstShape(child.get())) return shape;
    return nullptr;
}

bool Ready(Kind kind)
{
    const auto k = std::to_underlying(kind);
    if (broken[k]) return false;
    if (!sources[k]) {
        RE::BSModelDB::DBTraits::ArgsType args{};
        args.prepareAfterLoad = true;
        args.performProcess = true;
        args.loadTextures = true;
        if (RE::BSModelDB::Demand(kTemplates[k], &sources[k], args) != RE::BSResource::ErrorCode::kNone || !sources[k] || !FirstShape(sources[k].get())) {
            sources[k].reset();
            Fail(kind, std::format("Meshes\\{} did not load (is B21_Vehicles - Main.ba2 installed?)", kTemplates[k]));
            return false;
        }
    }
    if (!indexBuffer) {
        auto* renderer = Renderer();
        const auto indices = skid::QuadIndices();
        static REL::Relocation<CreateIndexBufferFn> create{ids::CreateIndexBuffer};
        indexBuffer = renderer ? create(renderer, static_cast<std::uint32_t>(indices.size()), indices.data()) : nullptr;
        if (!indexBuffer) {
            Fail(kind, "the renderer made no index buffer");
            return false;
        }
    }
    return true;
}

RE::NiPointer<RE::NiNode> Clone(Kind kind)
{
    auto& source = sources[std::to_underlying(kind)];
    RE::NiCloningProcess cloning{};
    cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
    cloning.scale = {1.0F, 1.0F, 1.0F};
    RE::NiPointer<RE::NiObject> copy{source->CreateClone(cloning)};
    source->ProcessClone(cloning);
    RE::NiPointer<RE::NiNode> root(copy ? copy->IsNode() : nullptr);
    // A cloned fade node starts faded out (BSFadeNode::Init), and the shape is registered without it (ShowInWorld), so
    // nothing would fade it in: SetIgnoreFade(true) and TurnFadeNodeOn's writes, the same on OG and AE.
    if (auto* fade = root ? root->IsFadeNode() : nullptr) {
        fade->currentFade = fade->currentDecalFade = fade->previousMaxA = 1.0F;
        fade->flags.flags |= 0x8000 | 0x2000000000;
    }
    return root;
}

void UpdateNode(RE::NiAVObject* node)
{
    RE::NiUpdateData update;
    node->Update(update);
}

// With Previs active, DrawWorld::MainAccum draws the visibility query's results and not the portal graph, so the shape
// joins the query; with Previs off no query runs (DrawWorld::DoUmbraQuery) and it is culled under DynamicNode instead.
void ShowInWorld(RE::BSTriShape* shape, bool shown)
{
    using Fn = void (*)(RE::BSPrecomputedVisibility::MultiCellVisibilityData*, RE::NiAVObject*);
    static REL::Relocation<Fn> add{ids::RegisterDynamicObject};
    static REL::Relocation<Fn> remove{ids::UnregisterDynamicObject};
    if (auto* visibility = RE::BSPrecomputedVisibility::MultiCellVisibilityData::GetSingleton()) (shown ? add : remove)(visibility, shape);
}

RE::TESObjectCELL* CellOf(const Chunk& c) { return c.cell ? RE::TESForm::GetFormByID<RE::TESObjectCELL>(c.cell) : nullptr; }

RE::NiNode* CellAttachNode(const RE::TESObjectCELL* cell)
{
    auto* cell3D = cell && cell->loadedData ? cell->loadedData->cell3D.get() : nullptr;
    if (!cell3D) return nullptr;
    // cell3D's first 10 children are fixed engine buckets; non-Previs culling skips arbitrary NiNodes appended directly
    // to cell3D, whereas slot 4 (DynamicNode) is registered in BSPortalGraph and culled whenever Previs is inactive.
    if (cell3D->children.data() && cell3D->children.capacity() > 4)
        if (auto* dynamic = cell3D->children[4] ? cell3D->children[4]->IsNode() : nullptr) return dynamic;
    return cell3D;
}

bool Attached(const Chunk& c)
{
    const auto* cell = c.root && c.parent && c.root->parent == c.parent ? CellOf(c) : nullptr;
    return cell && CellAttachNode(cell) == c.parent;
}

// Takes the chunk out of the scene and forgets its strip; its clone is kept for the next strip.
void Empty(Chunk& c)
{
    if (c.root) {
        // With no parent too: an unloaded cell's 3D clears it, and the renderer keeps the bare pointer past the shape (a crash).
        ShowInWorld(c.shape, false);
        if (Attached(c)) c.parent->DetachChild(c.root.get());
        // Its cell unloaded, and that 3D with it: the parent it still names is gone.
        else c.root->parent = nullptr;
    }
    c.cell = 0;
    c.parent = nullptr;
    c.points.clear();
    c.offset = {};
    c.drift = {};
    c.spread = 0;
    c.age = 0;
    c.drawnFade = -1;
    c.dirty = false;
}

// Under the cell's 3D (at the world's origin, unrotated, in practice): the chunk's origin, as far as it has drifted, in
// its frame.
void Place(Chunk& c)
{
    const auto& frame = c.parent->world;
    const Basis axes = FromNi(frame.rotate);
    c.root->local.rotate = ToNi(Basis{axes.ApplyInverse(kRight), axes.ApplyInverse(kForward), axes.ApplyInverse(kUp)});
    c.root->local.translate = ToNi(axes.ApplyInverse(c.origin + c.offset - ToVec(frame.translate)) * (1.0F / frame.scale));
    c.root->local.scale = 1.0F / frame.scale;
}

// Hands the renderer the chunk's strip at its fade, under its cell's 3D.
void Draw(Chunk& c)
{
    c.dirty = false;
    const float fade = Fade(c);
    c.drawnFade = fade;
    c.drawnAt = clock;
    auto strip = skid::StripVertices(wake::Drifted(c.points, clock, c.offset), c.origin, c.width, c.vStart, fade);
    c.vEnd = strip.vEnd;
    if (strip.triangles == 0) return;
    if (!c.root) {
        c.root = Clone(c.kind);
        c.shape = c.root ? FirstShape(c.root.get()) : nullptr;
        if (!c.shape) {
            c.root.reset();
            return Fail(c.kind, "the template mesh did not clone");
        }
        c.templateData = c.shape->rendererData;
        c.shape->local.MakeIdentity();
    }
    if (!c.root->parent) {
        auto* parent = CellAttachNode(CellOf(c));
        if (!parent) return;
        c.parent = parent;
        c.parent->AttachChild(c.root.get(), true);
        ShowInWorld(c.shape, true);
    }
    Place(c);

    auto* renderer = Renderer();
    auto* resources = RE::BSShaderResourceManager::GetSingleton();
    if (!renderer || !resources) return;
    auto size = static_cast<std::uint32_t>(strip.vertices.size());
    static REL::Relocation<CreateTriShapeFn> create{RE::ID::BSGraphics::Renderer::CreateTriShape};
    auto* data = create(renderer, size, strip.vertices.data(), skid::kVertexDesc, indexBuffer);
    if (!data) return;
    auto* old = std::exchange(c.shape->rendererData, data);
    if (old && old != c.templateData) resources->DecRefTriShape(old);
    c.shape->vertexDesc.desc = skid::kVertexDesc;
    c.shape->numTriangles = strip.triangles;
    c.shape->numVertices = static_cast<std::uint16_t>(c.points.size() * 2);
    c.shape->modelBound.center = ToNi(strip.centre);
    c.shape->modelBound.fRadius = strip.radius;
    UpdateNode(c.root.get());
}

VehicleMarks& MarksOf(std::uint32_t vehicle, Kind kind)
{
    const auto known = std::ranges::find_if(vehicles, [&](const VehicleMarks& m) { return m.vehicle == vehicle && m.kind == kind; });
    if (known != vehicles.end()) return *known;
    if (vehicles.size() >= skid::kVehicles) {
        auto oldest = std::ranges::min_element(vehicles, {}, &VehicleMarks::laid);
        for (auto& c : oldest->chunks) Empty(c);
        vehicles.erase(oldest);
    }
    auto& marks = vehicles.emplace_back();
    marks.vehicle = vehicle;
    marks.kind = kind;
    marks.chunks.reserve(skid::kChunks);
    return marks;
}

// A chunk for a strip of `lane`: the ring's next (a strip still running in it, another lane's or this one's, ends).
std::size_t Open(VehicleMarks& m, RE::TESObjectCELL* cell, Vec3 origin, float width, float vStart)
{
    const auto slot = m.ring.Take();
    if (slot == m.chunks.size()) m.chunks.emplace_back();
    for (auto& lane : m.lanes)
        if (lane.chunk == slot) lane.chunk.reset();
    auto& c = m.chunks[slot];
    Empty(c);
    c.kind = m.kind;
    c.cell = cell->GetFormID();
    c.origin = origin;
    c.width = width;
    c.vStart = vStart;
    return slot;
}

// The node's drift, its points' mean, and how far the furthest is off it.
void Steer(Chunk& c)
{
    Vec3 sum;
    for (const auto& p : c.points) sum = sum + p.drift;
    c.drift = sum * (1.0F / static_cast<float>(c.points.size()));
    c.spread = 0;
    for (const auto& p : c.points) c.spread = std::max(c.spread, (p.drift - c.drift).Length());
}

// `width`: the next chunk's, should this one be full (absent: the run's).
void Append(VehicleMarks& m, LaneState& lane, RE::TESObjectCELL* cell, const skid::StripPoint& point, std::optional<float> width = std::nullopt)
{
    auto* c = &m.chunks[*lane.chunk];
    if (c->points.size() >= skid::kChunkPoints) {
        // Full: the strip runs on in a new chunk from this one's last point, opened where it has drifted to.
        const auto last = c->points.back();
        const float v = c->vEnd;
        const float runWidth = width.value_or(c->width);
        if (c->dirty) Draw(*c);
        const auto next = Open(m, cell, last.at + last.drift * static_cast<float>(clock - last.laid), runWidth, v);
        lane.chunk = next;
        c = &m.chunks[next];
        c->points.push_back(last);
    }
    c->points.push_back(point);
    Steer(*c);
    c->age = 0;
    c->dirty = true;
}
}

void SetEnabled(bool on)
{
    enabled = on;
    if (on) return;
    std::erase_if(vehicles, [](VehicleMarks& m) {
        if (m.kind == Kind::kFoam) return false;
        for (auto& c : m.chunks) Empty(c);
        return true;
    });
}

bool Enabled() { return enabled; }

void Lay(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<skid::Lane>& lanes, const std::vector<Contact>& contacts, bool tracked)
{
    const auto kind = tracked ? Kind::kTrack : Kind::kTyre;
    if (!enabled || broken[std::to_underlying(kind)] || !cell || lanes.size() != contacts.size()) return;
    auto& m = MarksOf(vehicle, kind);
    if (m.lanes.size() != lanes.size()) m.lanes.assign(lanes.size(), {});
    for (std::size_t i = 0; i < lanes.size(); ++i) {
        const auto& at = contacts[i];
        auto& lane = m.lanes[i];
        const auto style = at.down ? skid::StyleOf(at.surface) : std::nullopt;
        const float alpha = at.down ? skid::MarkAlpha(at.surface, at.intensity, tracked) : 0.0F;
        if (lane.chunk && (!at.down || (at.at - lane.last).Length() > skid::kJump)) lane.chunk.reset();
        if (alpha <= 0.0F) {
            // The strip ends where the marking did, faded out over its last stretch.
            if (lane.chunk && style && skid::NextPoint(lane.last, at.at, skid::kSpacing * 0.5F))
                Append(m, lane, cell, {at.at, at.normal, style->colour, 0.0F});
            lane.chunk.reset();
            continue;
        }
        if (!Ready(kind)) return;
        m.laid = clock;
        if (!lane.chunk) {
            // A new strip fades in over its first stretch.
            lane.chunk = Open(m, cell, at.at, lanes[i].width * style->widthScale, 0.0F);
            m.chunks[*lane.chunk].points.push_back({at.at, at.normal, style->colour, 0.0F});
            lane.last = at.at;
            continue;
        }
        if (!skid::NextPoint(lane.last, at.at)) continue;
        Append(m, lane, cell, {at.at, at.normal, style->colour, alpha});
        lane.last = at.at;
    }
    for (auto& c : m.chunks)
        if (c.dirty) Draw(c);
}

void LayFoam(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<wake::FoamHead>& heads)
{
    if (heads.empty() || !cell) {
        for (auto& m : vehicles)
            if (m.vehicle == vehicle && m.kind == Kind::kFoam)
                for (auto& lane : m.lanes) lane.chunk.reset();
        return;
    }
    if (!Ready(Kind::kFoam)) return;
    auto& m = MarksOf(vehicle, Kind::kFoam);
    m.laid = clock;
    for (const auto& head : heads) {
        if (head.lane < 0) continue;
        const auto index = static_cast<std::size_t>(head.lane);
        if (m.lanes.size() <= index) m.lanes.resize(index + 1);
        auto& lane = m.lanes[index];
        if (lane.chunk && !wake::Continues(lane.last, head.at)) lane.chunk.reset();
        if (!lane.chunk) {
            // A new strip fades in over its first stretch.
            lane.chunk = Open(m, cell, head.at, head.width, 0.0F);
            auto& c = m.chunks[*lane.chunk];
            c.points.push_back({head.at, kUp, {1, 1, 1}, 0.0F, head.drift, clock});
            Steer(c);
            lane.last = head.at;
            continue;
        }
        if (!skid::NextPoint(lane.last, head.at, wake::Spacing(head.width))) continue;
        Append(m, lane, cell, {head.at, kUp, {1, 1, 1}, head.alpha, head.drift, clock}, head.width);
        lane.last = head.at;
    }
    for (auto& c : m.chunks)
        if (c.dirty) Draw(c);
}

void Tick(float delta)
{
    clock += delta;
    for (auto& m : vehicles) {
        if (clock - m.laid > kStaleSeconds)
            for (auto& lane : m.lanes) lane.chunk.reset();
        for (std::size_t slot = 0; slot < m.chunks.size(); ++slot) {
            auto& c = m.chunks[slot];
            if (c.points.empty()) continue;
            const auto running = std::ranges::find(m.lanes, std::optional(slot), &LaneState::chunk);
            if (running == m.lanes.end()) c.age += delta;
            c.offset = c.offset + c.drift * delta;
            // A chunk whose cell went (unloaded with its marks) or that has faded out is free again.
            if ((c.parent && !Attached(c)) || Fade(c) <= 0.0F) {
                if (running != m.lanes.end()) running->chunk.reset();
                Empty(c);
                continue;
            }
            const double since = clock - c.drawnAt;
            if (Fade(c) != c.drawnFade || (since >= kRedrawSeconds && c.spread * static_cast<float>(since) > kDriftSlack)) Draw(c);
            else if ((c.drift.x != 0.0F || c.drift.y != 0.0F) && Attached(c)) {
                Place(c);
                UpdateNode(c.root.get());
            }
        }
    }
}

void Clear()
{
    for (auto& m : vehicles)
        for (auto& c : m.chunks) Empty(c);
    vehicles.clear();
}
}
