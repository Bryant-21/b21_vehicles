#include "pch.h"

#include "Trajectory.h"

#include "GameIDs.h"
#include "Gunfire.h"
#include "NiBasis.h"
#include "TrailerRules.h"

#include <RE/N/NiUpdateData.h>

#include <cmath>

// Mirrors PerkUtilities::UpdateGrenadeTrajectory (OG 0xEC4430, AL 381377; inlined on AE in
// PlayerCharacter::UpdateMainThread 0xD81120), which the engine runs only for a thrown grenade.
namespace vehicles::trajectory {
namespace {
// BSBezierCurve::Sample: a point and its distance along the path. GetPositionAtDistance steps through the samples by
// that distance, 16 bytes apart (OG 0x1CF7C40, AE 0x1804E60).
struct Sample {
    RE::NiPoint3 position;
    float distance = 0;
};
static_assert(sizeof(Sample) == 0x10);

// BSBezierCurve: control points, then samples. With no control points GetPositionAtDistance runs straight between the
// samples, as the grenade's curve, which CalculateGrenadeTrajectory fills with AddSamplePoint alone. QApproximateLength
// reads the samples' size at +0x28 and buffer at +0x18 (OG 0x1CF7EA0, AE 0x18050F0).
struct BezierCurve {
    RE::BSTArray<RE::NiPoint3> points;
    RE::BSTArray<Sample> samples;
};
static_assert(sizeof(BezierCurve) == 0x30);

// BSProceduralGeometry::BendableSpline::GenerationParams: the OG UpdateGrenadeTrajectory writes it and both
// CreateInstances read it at these offsets. The defaults are UpdateGrenadeTrajectory's before the settings.
struct GenerationParams {
    RE::NiPoint3 start;
    RE::NiPoint3 end;
    float thickness = 10.0F;
    float segmentLength = 0;
    float segmentLengthMult = 1.0F;
    float slack = 0;
    float flexibility = 0;
    float windSensibility = 0;
    bool endDetached = false;
    float numTiles = 1.0F;
    RE::NiColor color{0.1F, 0.1F, 0.1F};
    std::uint16_t slices = 4;
    // 1: each segment's turn ignores its Y, so the curve must lie in the reference's X-Z plane.
    std::uint8_t bendAxis = 1;
    bool scaleTextureCoords = false;
};
static_assert(offsetof(GenerationParams, end) == 0x0C);
static_assert(offsetof(GenerationParams, thickness) == 0x18);
static_assert(offsetof(GenerationParams, segmentLength) == 0x1C);
static_assert(offsetof(GenerationParams, segmentLengthMult) == 0x20);
static_assert(offsetof(GenerationParams, windSensibility) == 0x2C);
static_assert(offsetof(GenerationParams, endDetached) == 0x30);
static_assert(offsetof(GenerationParams, numTiles) == 0x34);
static_assert(offsetof(GenerationParams, color) == 0x38);
static_assert(offsetof(GenerationParams, slices) == 0x44);
static_assert(offsetof(GenerationParams, bendAxis) == 0x46);
static_assert(offsetof(GenerationParams, scaleTextureCoords) == 0x47);
static_assert(sizeof(GenerationParams) == 0x48);

// UpdateGrenadeTrajectory moves the end marker by writing +0x60 of each root child (OG and AE): its local translate.
static_assert(offsetof(RE::NiAVObject, local) + offsetof(RE::NiTransform, translate) == 0x60);

// CreateInstance counts the tube's vertices, (slices + 1) x (segments + 1), in 16 bits.
constexpr float kMaxSegments = 256.0F;
constexpr int kMaxSlices = 64;
// The grenade's tube and target are sized for an arc beside the thrower; from further off they grow with the distance,
// so the helm's view keeps them slim and the chase view, ten times as far, still sees them.
constexpr float kSlimView = 500.0F;
// With a blast's reach shown: the share of the far end's distance the tube is sized for, and GrenadeArcTarget.nif's radius.
constexpr float kFarShare = 0.4F, kTargetRadius = 10.6F;

RE::ObjectRefHandle shown;
RE::NiPointer<RE::ShaderReferenceEffect> effect;

RE::TESForm* DefaultForm(std::string_view editorId)
{
    if (auto* objects = RE::BGSDefaultObject::GetSingleton())
        for (auto* object : *objects)
            if (object && object->formEditorID.c_str() && editorId == object->formEditorID.c_str()) return object->form;
    return nullptr;
}

RE::Setting* GameSetting(const char* name)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    return settings ? settings->GetSetting(name) : nullptr;
}

const RE::BSFixedString& SplineName()
{
    static const RE::BSFixedString name{"GrenadeTrajectory"};
    return name;
}

// The game's settings for the grenade arc's look, and a segment length that keeps the tube's vertices in CreateInstance's
// 16 bits (its own count: one segment a fSegmentLength, or segments growing by fSegmentLengthMult).
void Look(GenerationParams& p, float length)
{
    static auto* const thickness = GameSetting("fPerkGrenadeTrajectorySplineThickness");
    static auto* const segmentLength = GameSetting("fPerkGrenadeTrajectorySplineSegmentLength");
    static auto* const segmentLengthMult = GameSetting("fPerkGrenadeTrajectorySplineSegmentLengthMult");
    static auto* const slices = GameSetting("iPerkGrenadeTrajectorySplineSliceCount");
    static auto* const color = GameSetting("iPerkGrenadeTrajectorySplineColor");
    if (thickness) p.thickness = thickness->GetFloat();
    if (segmentLength) p.segmentLength = segmentLength->GetFloat();
    if (segmentLengthMult) p.segmentLengthMult = segmentLengthMult->GetFloat();
    if (slices) p.slices = static_cast<std::uint16_t>(std::clamp(slices->GetInt(), 3, kMaxSlices));
    if (color) {
        const auto rgb = static_cast<std::uint32_t>(color->GetInt());
        p.color = {float(rgb & 0xFF) / 255.0F, float((rgb >> 8) & 0xFF) / 255.0F, float((rgb >> 16) & 0xFF) / 255.0F};
    }
    const float even = length / p.segmentLength;
    const float segments = p.segmentLengthMult > 1.0F ? std::log((even + 1.0F) * p.segmentLengthMult - even) / std::log(p.segmentLengthMult) : even;
    if (!(p.segmentLength > 0.0F) || !(segments <= kMaxSegments)) {
        p.segmentLength = length / kMaxSegments;
        p.segmentLengthMult = 1.0F;
    }
}

RE::NiPointer<RE::TESObjectREFR> Place(RE::TESObjectCELL& cell, RE::TESBoundObject& object, Vec3 at, Vec3 angles)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return {};
    RE::NEW_REFR_DATA create;
    create.location = ToNi(at);
    create.direction = ToNi(angles);
    create.object = &object;
    if (cell.IsInterior()) create.interior = &cell;
    else create.world = cell.worldSpace;
    return data->CreateReferenceAtLocation(create).get();
}

// ShaderReferenceEffect::Update3D, vtable slot 61 on OG and AE (CommonLib's ReferenceEffect lists it three slots early):
// it puts the shader on the 3D's geometry as it is now, which UpdateGrenadeTrajectory needs for each new spline.
void Reapply(RE::ShaderReferenceEffect& e)
{
    using Update3D = void (*)(RE::ShaderReferenceEffect*);
    (*reinterpret_cast<Update3D* const*>(&e))[61](&e);
}
}

void Show(RE::TESObjectCELL* cell, const std::vector<Vec3>& path, float blast)
{
    static auto* const object = DefaultForm("PerkGrenadeTrajectoryObject_DO");
    auto* base = object ? object->As<RE::TESBoundObject>() : nullptr;
    const Vec3 span = path.size() >= 2 ? path.back() - path.front() : Vec3{};
    const Vec3 across{span.x, span.y, 0};
    if (!cell || !base || across.Length() < 1.0F) return Hide();
    const Vec3 angles{0, 0, Heading(across) - kPi / 2.0F};
    auto ref = shown.get();
    if (!ref) {
        // A reference lost without Hide leaves an effect on no target, which Update3D would follow.
        Hide();
        ref = Place(*cell, *base, path.front(), angles);
        if (!ref) return;
        shown = ref->GetHandle();
    }
    ref->SetLocationOnReference(ToNi(path.front()));
    ref->SetAngleOnReference(ToNi(angles));
    if (ref->GetParentCell() != cell) {
        static REL::Relocation<void (*)(RE::TESObjectREFR*)> updateParentCell{ids::UpdateParentCell};
        updateParentCell(ref.get());
    }
    auto* loaded = ref->Get3D();
    auto* root = loaded ? loaded->IsNode() : nullptr;
    if (!root) return;
    ref->Update3DPosition(true);
    // The root's scale grows the tube's thickness and the target alike; the path goes in divided by it.
    const Vec3 eye = gunfire::CameraPoint(0.0F);
    const float far = blast > 0 ? (eye - path.back()).Length() * kFarShare : 0.0F;
    const float scale = std::max(1.0F, std::max((eye - path.front()).Length(), far) / kSlimView);
    root->local.scale = scale;

    const Basis turn = RefRotation(angles);
    BezierCurve curve;
    curve.samples.reserve(static_cast<std::uint32_t>(path.size()));
    float distance = 0;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (i > 0) distance += (path[i] - path[i - 1]).Length() / scale;
        curve.samples.push_back({ToNi(turn.ApplyInverse(path[i] - path.front()) * (1.0F / scale)), distance});
    }
    GenerationParams params;
    params.start = curve.samples.front().position;
    params.end = curve.samples.back().position;
    Look(params, distance);

    using CreateInstance = void (*)(RE::NiNode*, const GenerationParams*, BezierCurve*, RE::BSTextureSet*, bool, bool);
    static REL::Relocation<CreateInstance> createInstance{ids::BendableSplineCreateInstance};
    static REL::Relocation<RE::BSLightingShaderProperty* (*)(RE::NiNode*)> findPerPixelLighting{ids::FindPerPixelLighting};
    RE::NiPointer<RE::NiNode> spline(new RE::NiNode(0));
    spline->name = SplineName();
    createInstance(spline.get(), &params, &curve, nullptr, true, false);
    RE::NiPointer<RE::NiAlphaProperty> alpha(new RE::NiAlphaProperty());
    alpha->flags.flags |= 0x200;
    alpha->alphaTestRef = -1;
    spline->AttachProperty(alpha.get());
    if (auto* lighting = findPerPixelLighting(spline.get())) lighting->SetFlag(RE::BSShaderProperty::EShaderPropertyFlag::kCastShadows, false);

    root->SetAppCulled(false);
    if (auto* old = root->GetObjectByName(SplineName())) root->DetachChild(old);
    for (auto& child : root->children)
        if (child) {
            child->local.translate = params.end;
            child->local.scale = blast > 0 ? blast / (kTargetRadius * scale) : 1.0F;
        }
    root->AttachChild(spline.get(), true);
    static auto* const shader = DefaultForm("PerkGrenadeTrajectoryShader_DO");
    if (effect) Reapply(*effect);
    else if (auto* green = shader ? shader->As<RE::TESEffectShader>() : nullptr) effect.reset(ref->ApplyEffectShader(green, -1.0F));
    RE::NiUpdateData update;
    root->Update(update);
}

void Hide()
{
    if (effect) effect->finished = true;
    effect.reset();
    if (const auto ref = shown.get()) {
        ref->Disable();
        ref->SetDelete(true);
    }
    shown.reset();
}
}
