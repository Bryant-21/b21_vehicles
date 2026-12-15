#include "pch.h"

#include "Mods.h"

#include "GameIDs.h"
#include "Garage.h"
#include "NiBasis.h"
#include "VatsBridge.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/Paths.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <utility>

namespace vehicles::mods {
namespace {
constexpr std::uint32_t kRecord = 'VMOD';

Library library;

// The vehicle references with mods, by form id. `config` is worked out when first asked for, as a save names a vehicle
// before its base is known, and again when the base under the id is another (an id used again).
struct Entry {
    std::vector<std::string> ids;
    const Config* own = nullptr;
    const Config* config = nullptr;
};
std::shared_mutex lock;
std::unordered_map<std::uint32_t, Entry> fitted;
// Every vehicle asks for its config many times a frame, on several threads: none with mods costs no lock.
std::atomic<bool> any{false};
// Each vehicle and set of mods fitted this session, once. Never freed: a drive holds its config across frames.
std::map<std::pair<const Config*, std::vector<std::string>>, std::unique_ptr<const Config>> configs;
// Set by the co-save's revert (under `lock`): `dressed` belongs to the game that was.
bool reverted = false;

// `lock` held alone.
const Config& Interned(const std::vector<std::string>& ids, const Config& own)
{
    const auto mods = Fitted(library, ids, own);
    if (mods.empty()) return own;
    std::vector<std::string> names;
    for (const auto* mod : mods) names.push_back(mod->id);
    auto& config = configs[{&own, names}];
    if (!config) {
        const auto points = library.points.find(own.key);
        config = std::make_unique<const Config>(points == library.points.end() ? Fit(own, mods) : Fit(own, mods, points->second));
    }
    return *config;
}

// What a vehicle's 3D was given, to take off again. Main thread.
struct Dressed {
    RE::NiPointer<RE::NiAVObject> root;
    // `passed`: the nodes hidden, whose collision is off too.
    std::vector<RE::NiPointer<RE::NiAVObject>> added, hidden, passed;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> moved;
    // A trailer's: the paint its vehicle had, which is on the copies of its wheels.
    std::size_t paint = 0;
};
std::unordered_map<std::uint32_t, Dressed> dressed;

void Undress(Dressed& d)
{
    for (const auto& part : d.added)
        if (part->parent) part->parent->DetachChild(part.get());
    for (const auto& shape : d.hidden) shape->SetAppCulled(false);
    for (const auto& node : d.passed) RE::bhkWorld::EnableCollision(node.get(), true, true, true);
    for (const auto& [node, rest] : d.moved) {
        node->local = rest;
        UpdateNode(node.get());
    }
    d = {};
}

// The wheel nodes, with the axles and knuckles that carry some, let down by `drop` in the model's frame: each by the
// highest node that moves it.
void DropWheels(Dressed& d, RE::NiAVObject& root, const Config& config, float drop)
{
    std::vector<RE::NiAVObject*> nodes;
    const auto add = [&](const std::string& name) {
        auto* node = root.GetObjectByName(RE::BSFixedString(name));
        if (node && node->parent && !std::ranges::contains(nodes, node)) nodes.push_back(node);
    };
    for (const auto& wheel : config.wheels) add(wheel.node);
    for (const auto& link : config.links)
        if (link.kind == LinkKind::Axle) add(link.node);
    const Basis model = FromNi(root.world.rotate);
    for (auto* node : nodes) {
        bool carried = false;
        for (auto* up = node->parent; up; up = up->parent) carried |= std::ranges::contains(nodes, up);
        if (carried) continue;
        const auto& parent = node->parent->world;
        d.moved.emplace_back(node, node->local);
        node->local.translate += ToNi(FromNi(parent.rotate).ApplyInverse(model.Apply({0, 0, -drop})) * (1.0F / parent.scale));
        UpdateNode(node);
    }
}

// A part's shapes under a plain node: a model's own root is a fade node, which starts faded out.
RE::NiPointer<RE::NiNode> LoadPart(const Part& part, const Config& config, const char* where)
{
    auto model = LoadModel(part.model.c_str());
    if (!model) {
        spdlog::warn("vehicles: {}: the mod part {} did not load; nothing is on its {}", config.editorId, part.model, where);
        return {};
    }
    auto holder = RE::NiPointer<RE::NiNode>(new RE::NiNode(0));
    std::vector<RE::NiPointer<RE::NiAVObject>> shapes;
    for (const auto& child : model->children)
        if (child) shapes.push_back(child);
    for (const auto& shape : shapes) {
        model->DetachChild(shape.get());
        holder->AttachChild(shape.get(), true);
    }
    return holder;
}

void Hide(Dressed& d, RE::NiAVObject& under)
{
    RE::BSVisit::TraverseScenegraphGeometries(&under, [&](RE::BSGeometry* shape) {
        if (!shape->GetAppCulled()) {
            shape->SetAppCulled(true);
            d.hidden.emplace_back(shape);
        }
        return RE::BSVisitControl::kContinue;
    });
}

// The node a part hangs on: the model's connect point, or the file's for a model without one.
RE::NiPointer<RE::NiNode> PointNode(Dressed& d, RE::NiAVObject& root, const FormKey& key, const std::string& name)
{
    auto* top = root.IsNode();
    if (!top) return {};
    if (const auto points = library.points.find(key); points != library.points.end())
        if (const auto found = points->second.find(name); found != points->second.end()) {
            const auto& point = found->second;
            auto* under = point.node.empty() ? top : root.GetObjectByName(RE::BSFixedString(point.node));
            if (!under || !under->IsNode()) return {};
            auto node = RE::NiPointer<RE::NiNode>(new RE::NiNode(0));
            // What the mod sets (a thruster, a muzzle) may name it.
            node->name = name;
            node->local.translate = ToNi(point.at);
            node->local.rotate = ToNi(RotateZ(point.yawDeg * kDegToRad));
            node->local.scale = point.scale;
            under->IsNode()->AttachChild(node.get(), true);
            d.added.emplace_back(node.get());
            return node;
        }
    using Find = RE::NiNode* (*)(RE::NiNode*, const RE::BSFixedString&, const char*, RE::NiNode*, void (*)(RE::NiAVObject*, RE::NiNode*));
    static REL::Relocation<Find> find{ids::ConnectPointFindOrCreateNode};
    return RE::NiPointer<RE::NiNode>(find(top, RE::BSFixedString(name), nullptr, nullptr, nullptr));
}

bool HasShapes(RE::NiAVObject& under)
{
    bool any = false;
    RE::BSVisit::TraverseScenegraphGeometries(&under, [&](RE::BSGeometry*) {
        any = true;
        return RE::BSVisitControl::kStop;
    });
    return any;
}

// `shapes` in place of those of the wheel node `node`: `scale` and `axes`, theirs in the model's frame.
void PutOnWheel(Dressed& d, const Basis& model, RE::NiNode& node, RE::NiNode& shapes, const Basis& axes, float scale)
{
    Hide(d, node);
    const Basis facing = Compose(model, axes), own = FromNi(node.world.rotate);
    shapes.local.rotate = ToNi(Basis{own.ApplyInverse(facing.c0), own.ApplyInverse(facing.c1), own.ApplyInverse(facing.c2)});
    shapes.local.scale = scale / node.world.scale;
    node.AttachChild(&shapes, true);
    d.added.emplace_back(&shapes);
}

// 180 degrees about the vertical on the left, for the outer face of a wheel made for the right.
Basis Outward(bool left) { return RotateZ(left ? kPi : 0.0F); }

float Across(const RE::NiAVObject& root, const RE::NiAVObject& node) { return FromNi(root.world.rotate).ApplyInverse(ToVec(node.world.translate) - ToVec(root.world.translate)).x; }

// `config`: the vehicle's, or its trailer's, whose wheels are for a vehicle that is a `bike` or not.
void AddWheels(Dressed& d, RE::NiAVObject& root, const Config& config, const Mod& mod, bool bike)
{
    const Basis model = FromNi(root.world.rotate);
    // A bike's two wheels are four to Havok, two a node.
    std::set<std::string_view> done;
    for (const auto& wheel : config.wheels) {
        if (!done.insert(wheel.node).second) continue;
        const auto* part = WheelPart(mod, bike, wheel);
        if (!part) return;
        auto* found = root.GetObjectByName(RE::BSFixedString(wheel.node));
        auto* node = found ? found->IsNode() : nullptr;
        // A wheel the model does not show (a skid, one that is part of the body) stays as it is.
        auto shapes = node && HasShapes(*node) ? LoadPart(*part, config, wheel.node.c_str()) : nullptr;
        if (shapes) PutOnWheel(d, model, *node, *shapes, Outward(Across(root, *node) < 0.0F), wheel.radius * kHavokToGame / part->wheelRadius);
    }
}

// Copies of the wheels of `model`, the vehicle `own`'s, in place of its trailer's.
void CopyWheels(Dressed& d, RE::NiAVObject& root, const Config& trailer, const char* model, const Config& own, const std::function<void(RE::NiAVObject&)>& paint)
{
    constexpr float kMiddle = 1.0F;
    const Basis frame = FromNi(root.world.rotate);
    std::set<std::string_view> done;
    for (const auto& wheel : trailer.wheels) {
        if (!done.insert(wheel.node).second) continue;
        auto* found = root.GetObjectByName(RE::BSFixedString(wheel.node));
        auto* node = found ? found->IsNode() : nullptr;
        if (!node || !HasShapes(*node)) continue;
        // One a wheel, as its shapes are moved out of it.
        const auto source = LoadModel(model);
        if (!source) return;
        UpdateNode(source.get());
        std::vector<RE::NiNode*> nodes;
        std::vector<std::optional<int>> sides;
        for (const auto& theirs : own.wheels) {
            auto* object = source->GetObjectByName(RE::BSFixedString(theirs.node));
            auto* at = object ? object->IsNode() : nullptr;
            nodes.push_back(at);
            const float x = at ? Across(*source, *at) : 0.0F;
            sides.push_back(at && HasShapes(*at) ? std::optional(std::abs(x) < kMiddle ? 0 : x < 0.0F ? -1 : 1) : std::nullopt);
        }
        const int side = Across(root, *node) < 0.0F ? -1 : 1;
        const auto which = WheelToCopy(own, sides, wheel, side);
        if (!which) return;
        auto& from = *nodes[*which];
        auto holder = RE::NiPointer<RE::NiNode>(new RE::NiNode(0));
        std::vector<RE::NiPointer<RE::NiAVObject>> shapes;
        for (const auto& child : from.children)
            if (child) shapes.push_back(child);
        for (const auto& shape : shapes) {
            from.DetachChild(shape.get());
            holder->AttachChild(shape.get(), true);
        }
        if (paint) paint(*holder);
        const bool turned = sides[*which] == 0 ? side < 0 : sides[*which] != side;
        PutOnWheel(d, frame, *node, *holder, Compose(Outward(turned), FromNi(from.world.rotate)), wheel.radius / own.wheels[*which].radius * from.world.scale);
    }
}

// `part` on its point of the model `root`, whose points the files give under `key`.
void Hang(Dressed& d, RE::NiAVObject& root, const FormKey& key, const Config& config, const Part& part, const std::function<void(RE::NiAVObject&)>& paint)
{
    const auto point = PointNode(d, root, key, part.point);
    if (!point) return spdlog::warn("vehicles: {} has no connect point {} for {}", config.editorId, part.point, part.model);
    auto shapes = LoadPart(part, config, part.point.c_str());
    if (!shapes) return;
    if (paint) paint(*shapes);
    point->AttachChild(shapes.get(), true);
    d.added.emplace_back(shapes.get());
}

void Dress(Dressed& d, RE::NiAVObject& root, const Config& config, const std::vector<const Mod*>& mods, const std::function<void(RE::NiAVObject&)>& paint)
{
    d.root.reset(&root);
    if (config.wheelDrop != 0.0F) DropWheels(d, root, config, config.wheelDrop);
    // Before any part: one may hang on a node another mod hides.
    for (const auto* mod : mods)
        for (const auto& name : mod->hides)
            if (auto* node = root.GetObjectByName(RE::BSFixedString(name))) {
                Hide(d, *node);
                d.passed.emplace_back(node);
            }
    for (const auto* mod : mods) {
        AddWheels(d, root, config, *mod, IsBike(config));
        for (const auto& part : mod->parts)
            if (!part.point.empty()) Hang(d, root, config.key, config, part, paint);
    }
    UpdateNode(&root);
}

// Takes off what `id`'s 3D was given.
void Strip(std::uint32_t id)
{
    const auto found = dressed.find(id);
    if (found == dressed.end()) return;
    Undress(found->second);
    dressed.erase(found);
}

// Puts on a trailer, as its 3D (re)loads, the wheels of its vehicle (a mod's, else copies of its own in its paint) and what
// the vehicle's mods have for it too (OnTrailer).
void DressTrailer(RE::TESObjectREFR& vehicle, RE::TESObjectREFR& trailer)
{
    const auto id = trailer.GetFormID();
    auto* root = trailer.Get3D();
    auto* base = vehicle.GetObjectReference();
    const auto* own = base && root ? VehicleConfig(*base) : nullptr;
    const auto* config = own ? &With(vehicle, *own) : nullptr;
    if (!config || !config->trailer) {
        dressed.erase(id);
        return;
    }
    const auto paint = garage::PaintIndex(vehicle);
    auto& held = dressed[id];
    if (held.root.get() == root) {
        if (held.paint == paint) return;
        Undress(held);
    }
    held = {};
    held.root.reset(root);
    held.paint = paint;
    const auto& t = *config->trailer;
    const auto ids = Of(vehicle);
    const auto mods = Fitted(library, ids, *own);
    const auto wheels = std::ranges::find_if(mods, [&](const Mod* mod) { return !own->wheels.empty() && WheelPart(*mod, IsBike(*own), own->wheels.front()); });
    if (wheels != mods.end()) AddWheels(held, *root, t.vehicle, **wheels, IsBike(*own));
    else if (const auto* model = t.ownWheels ? nullptr : base->As<RE::TESModel>())
        CopyWheels(held, *root, t.vehicle, model->GetModel(), *own, [&](RE::NiAVObject& wheel) {
            if (paint < own->paints.size()) garage::PaintModel(wheel, own->paints[paint]);
        });
    for (const auto* part : OnTrailer(library, mods, t.form)) Hang(held, *root, t.form, t.vehicle, *part, {});
    UpdateNode(root);
}

// A co-save string is at most this long: a longer one is a broken record.
constexpr std::uint32_t kLongestId = 256;

void Save(const F4SE::SerializationInterface* serial)
{
    const std::shared_lock guard(lock);
    if (fitted.empty() || !serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [ref, entry] : fitted) {
        serial->WriteRecordData(ref);
        serial->WriteRecordData(static_cast<std::uint32_t>(entry.ids.size()));
        for (const auto& id : entry.ids) {
            serial->WriteRecordData(static_cast<std::uint32_t>(id.size()));
            serial->WriteRecordData(id.data(), static_cast<std::uint32_t>(id.size()));
        }
    }
}

bool LoadSaved(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1) return true;
    const std::unique_lock guard(lock);
    std::uint32_t read = 0;
    const auto number = [&](std::uint32_t& out) { return read + 4 <= length && serial->ReadRecordData(out) == 4 && (read += 4, true); };
    for (std::uint32_t ref = 0, count = 0; number(ref) && number(count);) {
        Entry entry;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t size = 0;
            if (!number(size) || size == 0 || size > kLongestId || size > length - read) return true;
            std::string id(size, '\0');
            if (serial->ReadRecordData(id.data(), size) != size) return true;
            read += size;
            entry.ids.push_back(std::move(id));
        }
        if (const auto now = serial->ResolveFormID(ref); now && !entry.ids.empty()) fitted[*now] = std::move(entry);
    }
    any = !fitted.empty();
    return true;
}

// May run off the main thread: the dressed 3D is let go by the next Update.
void Revert()
{
    const std::unique_lock guard(lock);
    fitted.clear();
    any = false;
    reverted = true;
}
}

void Load()
{
    const auto folder = fusionframework::paths::GameRoot() / L"Data" / L"F4SE" / L"Plugins" / L"B21_Vehicles" / L"Mods";
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const auto& path = it->path();
        if (path.extension() != L".json") continue;
        const auto text = fusionframework::config::ReadFile(path);
        const auto document = text ? nlohmann::json::parse(*text, nullptr, false) : nlohmann::json();
        if (!document.is_object()) {
            spdlog::error("vehicles: {} is not a JSON object", fusionframework::config::Utf8(path));
            continue;
        }
        AddFile(library, document);
    }
    for (auto& [id, mod] : library.mods)
        if (const auto* part = mod.item ? fusionframework::forms::LookupForm<RE::TESForm>(mod.item->local, mod.item->plugin) : nullptr)
            mod.value = RE::TESValueForm::GetFormValue(part, nullptr);
    spdlog::info("vehicles: {} vehicle mods in {} slots ({} malformed)", library.mods.size(), library.slots.size(), library.skipped);
}

const Library& All() { return library; }

const Config& With(const RE::TESObjectREFR& vehicle, const Config& own)
{
    if (!any.load(std::memory_order_relaxed)) return own;
    const auto id = vehicle.GetFormID();
    {
        const std::shared_lock guard(lock);
        const auto found = fitted.find(id);
        if (found == fitted.end()) return own;
        if (found->second.own == &own) return *found->second.config;
    }
    const std::unique_lock guard(lock);
    const auto found = fitted.find(id);
    if (found == fitted.end()) return own;
    auto& entry = found->second;
    entry.own = &own;
    entry.config = &Interned(entry.ids, own);
    return *entry.config;
}

const Config& With(const std::vector<std::string>& ids, const Config& own)
{
    const std::unique_lock guard(lock);
    return Interned(ids, own);
}

std::vector<std::string> Of(const RE::TESObjectREFR& vehicle)
{
    const std::shared_lock guard(lock);
    const auto found = fitted.find(vehicle.GetFormID());
    return found == fitted.end() ? std::vector<std::string>{} : found->second.ids;
}

void Set(RE::TESObjectREFR& vehicle, std::vector<std::string> ids)
{
    const auto* before = VehicleConfig(vehicle);
    if (!before) return;
    vats::Refit(vehicle);
    const auto id = vehicle.GetFormID();
    {
        const std::unique_lock guard(lock);
        if (ids.empty()) fitted.erase(id);
        else fitted[id] = {std::move(ids)};
        any = !fitted.empty();
    }
    Strip(id);
    if (const auto* trailer = TrailerFor(vehicle)) Strip(trailer->GetFormID());
    Refitted(vehicle, *before);
}

void Update()
{
    {
        const std::unique_lock guard(lock);
        if (std::exchange(reverted, false)) dressed.clear();
        // One not loaded may be out of the form table for now: only a deleted one counts.
        std::erase_if(fitted, [](const auto& entry) {
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first);
            const bool gone = ref && ref->IsDeleted();
            if (gone) dressed.erase(entry.first);
            return gone;
        });
    }
    // A trailer's entry outlives it otherwise: it is not among `fitted`.
    std::erase_if(dressed, [](const auto& entry) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first);
        return !ref || ref->IsDeleted();
    });
    for (const auto& [vehicle, trailer] : Trailers()) DressTrailer(*vehicle, *trailer);
    if (!any.load(std::memory_order_relaxed)) return;
    std::vector<std::pair<std::uint32_t, std::vector<std::string>>> loaded;
    {
        const std::shared_lock guard(lock);
        for (const auto& [id, entry] : fitted) {
            auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
            auto* root = ref ? ref->Get3D() : nullptr;
            const auto held = dressed.find(id);
            if (root ? held == dressed.end() || held->second.root.get() != root : held != dressed.end()) loaded.emplace_back(id, entry.ids);
        }
    }
    // The model may be dressed before its bodies are in the physics world, where switching them off does nothing.
    static std::chrono::steady_clock::time_point next;
    if (const auto now = std::chrono::steady_clock::now(); now >= next) {
        next = now + std::chrono::seconds(1);
        for (const auto& [id, d] : dressed)
            for (const auto& node : d.passed) RE::bhkWorld::EnableCollision(node.get(), false, true, true);
    }
    for (const auto& [id, names] : loaded) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        auto* root = ref ? ref->Get3D() : nullptr;
        dressed.erase(id);
        const auto* own = root ? VehicleConfig(*ref->GetObjectReference()) : nullptr;
        if (!own) continue;
        auto& held = dressed[id];
        held.root.reset(root);
        // A wreck is its hulk model, which no part fits.
        if (!Wrecked(*ref))
            Dress(held, *root, With(*ref, *own), Fitted(library, names, *own), [ref, own](RE::NiAVObject& part) {
                if (const auto paint = garage::PaintIndex(*ref); paint < own->paints.size()) garage::PaintModel(part, own->paints[paint]);
            });
    }
}

void DressModel(RE::NiAVObject& model, const Config& own, const std::vector<std::string>& ids)
{
    // A fade node lists its shapes anew when some are added, and those of a culled one as culled for good: the preview
    // hides a new model until it is posed and shows it without marking it changed. It is listed as shown.
    constexpr std::uint64_t kAppCulled = 1;
    const auto culled = model.flags.flags & kAppCulled;
    model.flags.flags &= ~kAppCulled;
    // Kept by the model alone.
    Dressed held;
    Dress(held, model, With(ids, own), Fitted(library, ids, own), {});
    model.flags.flags |= culled;
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = LoadSaved, .revert = Revert}; }

}
