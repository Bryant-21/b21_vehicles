#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

// FO4's hknp vehicle layouts; the OG 1.10.163 and AE 1.11.240 hknpVehicleInstance::init bodies touch the
// same member offsets. Nothing here owns Havok memory: every object keeps memSize 0 in
// m_memSizeAndRefCount, so Havok never reference-counts or frees it, and every array is flagged
// DONT_DEALLOCATE with enough capacity that Havok never grows it. This plugin owns the whole block.
namespace vehicles::havok {

struct alignas(16) Vector4 {
    float x = 0, y = 0, z = 0, w = 0;
};

template <class T>
struct Array {
    T* data = nullptr;
    std::int32_t size = 0;
    std::int32_t capacityAndFlags = 0;
};
inline constexpr std::int32_t kDontDeallocate = static_cast<std::int32_t>(0x80000000u);

template <class T>
void Wire(Array<T>& array, T* storage, std::int32_t count)
{
    array = {storage, count, count | kDontDeallocate};
}

struct ReferencedObject {
    const void* vtable = nullptr;
    // Low 16 bits reference count, high 16 bits memory size; memory size 0 = never counted or freed.
    std::uint32_t memSizeAndRefCount = 1;
    std::uint32_t pad0C = 0;
};
static_assert(sizeof(ReferencedObject) == 16);

struct WheelComponentParams {
    float radius, mass, width, friction, viscosityFriction, maxFriction, slipAngle, forceFeedbackMultiplier, maxContactBodyAcceleration;
    std::int8_t axle;
    std::uint8_t pad25[3];
};
static_assert(sizeof(WheelComponentParams) == 40 && offsetof(WheelComponentParams, axle) == 36);

struct FrictionAxisDescription {
    float frictionCircleYtab[16];
    float xStep, xStart, wheelSurfaceInertia, wheelSurfaceInertiaInv, wheelChassisMassRatio, wheelRadius, wheelRadiusInv,
        wheelDownForceFactor, wheelDownForceSumFactor;
};
static_assert(sizeof(FrictionAxisDescription) == 100);

struct FrictionDescription : ReferencedObject {
    float wheelDistance, chassisMassInv;
    FrictionAxisDescription axleDescr[2];
};
static_assert(sizeof(FrictionDescription) == 224 && offsetof(FrictionDescription, axleDescr) == 24);

struct VehicleData : ReferencedObject {
    Vector4 gravity;
    std::int8_t numWheels;
    std::uint8_t pad21[15];
    Vector4 chassisOrientation[3];
    float torqueRollFactor, torquePitchFactor, torqueYawFactor, extraTorqueFactor, maxVelocityForPositionalFriction;
    float chassisUnitInertiaYaw, chassisUnitInertiaRoll, chassisUnitInertiaPitch;
    float frictionEqualizer, normalClippingAngleCos, maxFrictionSolverMassRatio;
    std::uint32_t pad8C;
    Array<WheelComponentParams> wheelParams;
    Array<std::int8_t> numWheelsPerAxle;
    FrictionDescription frictionDescription;
    Vector4 chassisFrictionInertiaInvDiag;
    bool alreadyInitialised;
    std::uint8_t pad1A1[15];
};
static_assert(sizeof(VehicleData) == 432);
static_assert(offsetof(VehicleData, gravity) == 16 && offsetof(VehicleData, numWheels) == 32 && offsetof(VehicleData, chassisOrientation) == 48);
static_assert(offsetof(VehicleData, torqueRollFactor) == 96 && offsetof(VehicleData, chassisUnitInertiaYaw) == 116);
static_assert(offsetof(VehicleData, maxFrictionSolverMassRatio) == 136 && offsetof(VehicleData, wheelParams) == 144);
static_assert(offsetof(VehicleData, numWheelsPerAxle) == 160 && offsetof(VehicleData, frictionDescription) == 176);
static_assert(offsetof(VehicleData, chassisFrictionInertiaInvDiag) == 400 && offsetof(VehicleData, alreadyInitialised) == 416);

struct DefaultAnalogDriverInput : ReferencedObject {
    float slopeChangePointX, initialSlope, deadZone;
    bool autoReverse;
    std::uint8_t pad1D[3];
};
static_assert(sizeof(DefaultAnalogDriverInput) == 32 && offsetof(DefaultAnalogDriverInput, autoReverse) == 28);

struct DriverInputAnalogStatus : ReferencedObject {
    float positionX, positionY;
    bool handbrakeButtonPressed, reverseButtonPressed;
    std::uint8_t pad1A[6];
};
static_assert(sizeof(DriverInputAnalogStatus) == 32 && offsetof(DriverInputAnalogStatus, handbrakeButtonPressed) == 24);

struct DefaultSteering : ReferencedObject {
    float maxSteeringAngle, maxSpeedFullSteeringAngle;
    Array<bool> doesWheelSteer;
};
static_assert(sizeof(DefaultSteering) == 40 && offsetof(DefaultSteering, doesWheelSteer) == 24);

using vehicles::kMaxGears;
using vehicles::kMaxWheels;

// Havok's default steering followed by this plugin's per-wheel steer ratios (Havok reads only its own part; the
// plugin's calcSteering wrapper reads the ratios).
struct Steering : DefaultSteering {
    float steerRatio[kMaxWheels]{};
};

// hknpVehicleSteering::SteeringAnglesOutput (calcSteering's last argument): the main angle, the same before the
// high-speed reduction, then each wheel's (an hkInplaceArray, read through its data pointer).
struct SteeringOutput {
    float mainSteeringAngle, mainSteeringAngleAssumingNoReduction;
    Array<float> wheelsSteeringAngle;
};
static_assert(offsetof(SteeringOutput, wheelsSteeringAngle) == 8);

// After hknpVehicleDefaultSteering::calcSteering, which gives every steering wheel the main angle: each takes its
// ratio of that angle's tangent (-1 turns a counter-steering wheel the other way).
inline void RatioSteer(const Steering& steering, SteeringOutput& out)
{
    for (std::int32_t i = 0; i < out.wheelsSteeringAngle.size && i < std::int32_t(kMaxWheels); ++i) {
        auto& angle = out.wheelsSteeringAngle.data[i];
        if (steering.steerRatio[i] != 0.0F) angle = std::atan(steering.steerRatio[i] * std::tan(angle));
    }
}

struct DefaultEngine : ReferencedObject {
    float minRPM, optRPM, maxRPM, maxTorque, torqueFactorAtMinRPM, torqueFactorAtMaxRPM, resistanceFactorAtMinRPM,
        resistanceFactorAtOptRPM, resistanceFactorAtMaxRPM, clutchSlipRPM;
};
static_assert(sizeof(DefaultEngine) == 56 && offsetof(DefaultEngine, clutchSlipRPM) == 52);

struct DefaultTransmission : ReferencedObject {
    float downshiftRPM, upshiftRPM, primaryTransmissionRatio, clutchDelayTime, reverseGearRatio;
    std::uint32_t pad24;
    Array<float> gearsRatio;
    Array<float> wheelsTorqueRatio;
};
static_assert(sizeof(DefaultTransmission) == 72 && offsetof(DefaultTransmission, gearsRatio) == 40 && offsetof(DefaultTransmission, wheelsTorqueRatio) == 56);

struct WheelBrakingProperties {
    float maxBreakingTorque, minPedalInputToBlock;
    bool isConnectedToHandbrake;
    std::uint8_t pad9[3];
};
static_assert(sizeof(WheelBrakingProperties) == 12);

struct DefaultBrake : ReferencedObject {
    Array<WheelBrakingProperties> wheelBrakingProperties;
    float wheelsMinTimeToBlock;
    std::uint32_t pad24;
};
static_assert(sizeof(DefaultBrake) == 40 && offsetof(DefaultBrake, wheelsMinTimeToBlock) == 32);

struct SuspensionWheelParameters {
    Vector4 hardpointChassisSpace, directionChassisSpace;
    float length;
    std::uint8_t pad24[12];
};
static_assert(sizeof(SuspensionWheelParameters) == 48 && offsetof(SuspensionWheelParameters, length) == 32);

struct WheelSpringSuspensionParameters {
    float strength, dampingCompression, dampingRelaxation;
};
static_assert(sizeof(WheelSpringSuspensionParameters) == 12);

struct DefaultSuspension : ReferencedObject {
    Array<SuspensionWheelParameters> wheelParams;
    Array<WheelSpringSuspensionParameters> wheelSpringParams;
};
static_assert(sizeof(DefaultSuspension) == 48 && offsetof(DefaultSuspension, wheelParams) == 16 && offsetof(DefaultSuspension, wheelSpringParams) == 32);

struct DefaultAerodynamics : ReferencedObject {
    float airDensity, frontalArea, dragCoefficient, liftCoefficient;
    Vector4 extraGravityws;
};
static_assert(sizeof(DefaultAerodynamics) == 48 && offsetof(DefaultAerodynamics, extraGravityws) == 32);

struct DefaultVelocityDamper : ReferencedObject {
    float normalSpinDamping, collisionSpinDamping, collisionThreshold;
    std::uint32_t pad1C;
};
static_assert(sizeof(DefaultVelocityDamper) == 32);

// hknpVehicleWheelCollide::WheelCollideType
inline constexpr std::uint8_t kRayCastWheelCollide = 1, kLinearCastWheelCollide = 2;
inline constexpr std::uint32_t kInvalidBodyId = 0x7FFF'FFFF;

// hknpVehicleLinearCastWheelCollide::WheelState: the wheel's shape, swept each step from `transform` (at the hardpoint)
// to `to` (the suspension's full length down), world space.
struct WheelState {
    Vector4 aabb[2];
    const void* shape;
    std::uint64_t pad28;
    Vector4 transform[4];
    Vector4 to;
};
static_assert(sizeof(WheelState) == 128 && offsetof(WheelState, shape) == 32 && offsetof(WheelState, transform) == 48 && offsetof(WheelState, to) == 112);

// hknpVehicleWheelCollide, then hknpVehicleLinearCastWheelCollide (the OG and AE
// castSingleWheel / init bodies read the same offsets). init makes a shape per wheel only into an empty wheelStates;
// wired with this plugin's states and shapes, it just places them and keeps the chassis body. The cast takes
// wheelCollisionFilterInfo as the raycast did, and FO4's hknpBSShapeCodec leaves it alone (no overrideInitialFilterData).
// hknpVehicleRayCastWheelCollide is the 24-byte hknpVehicleWheelCollide alone, so a ray-cast vehicle is this
// same storage with the ray cast's vtable and type; its code reads nothing past wheelCollisionFilterInfo.
struct LinearCastWheelCollide : ReferencedObject {
    bool alreadyUsed;
    std::uint8_t type;
    std::uint8_t pad12[2];
    std::uint32_t wheelCollisionFilterInfo;
    Array<WheelState> wheelStates;
    float maxExtraPenetration, startPointTolerance;
    std::uint32_t chassisBody;
    std::uint32_t pad34;
};
static_assert(sizeof(LinearCastWheelCollide) == 56 && offsetof(LinearCastWheelCollide, wheelCollisionFilterInfo) == 20);
static_assert(offsetof(LinearCastWheelCollide, wheelStates) == 24 && offsetof(LinearCastWheelCollide, maxExtraPenetration) == 40);
static_assert(offsetof(LinearCastWheelCollide, chassisBody) == 48);

// hknpVehicleWheelCollide::CollisionDetectionWheelOutput, what wheelCollideCallback (vtable slot 10) is handed.
struct WheelCollideOutput {
    Vector4 contactPosition, contactNormal;
    float contactFriction;
    std::uint32_t contactBodyId, contactShapeKey;
    float currentSuspensionLength, suspensionClosingSpeed, suspensionScalingFactor;
    std::uint8_t pad38[8];

    void SetSuspensionNormal(Vec3 normal, Vec3 up, Vec3 relativeVelocity)
    {
        contactNormal = {normal.x, normal.y, normal.z, contactNormal.w};
        suspensionScalingFactor = 1.0F / Dot(normal, up);
        suspensionClosingSpeed = Dot(relativeVelocity, normal) * suspensionScalingFactor;
    }
};
static_assert(sizeof(WheelCollideOutput) == 64 && offsetof(WheelCollideOutput, contactNormal) == 16 && offsetof(WheelCollideOutput, contactBodyId) == 36);
static_assert(offsetof(WheelCollideOutput, currentSuspensionLength) == 44 && offsetof(WheelCollideOutput, suspensionScalingFactor) == 52);

struct WheelInfo {
    Vector4 contactPosition, contactNormal;
    float contactFriction;
    std::uint32_t contactBodyId, contactShapeKey;
    std::uint32_t pad2C;
    Vector4 hardPointWs, rayEndPointWs;
    float currentSuspensionLength;
    std::uint8_t pad54[12];
    Vector4 suspensionDirectionWs, spinAxisChassisSpace, spinAxisWs, steeringOrientationChassisSpace;
    float spinVelocity, noSlipIdealSpinVelocity, spinAngle, skidEnergyDensity, sideForce, forwardSlipVelocity, sideSlipVelocity;
    std::uint32_t padBC;
};
static_assert(sizeof(WheelInfo) == 192);
static_assert(offsetof(WheelInfo, contactFriction) == 32 && offsetof(WheelInfo, hardPointWs) == 48 && offsetof(WheelInfo, currentSuspensionLength) == 80);
static_assert(offsetof(WheelInfo, suspensionDirectionWs) == 96 && offsetof(WheelInfo, steeringOrientationChassisSpace) == 144);
static_assert(offsetof(WheelInfo, spinVelocity) == 160 && offsetof(WheelInfo, spinAngle) == 168 && offsetof(WheelInfo, sideSlipVelocity) == 184);

struct FrictionAxisStatus {
    float forwardSlipVelocity, sideSlipVelocity, skidEnergyDensity, sideForce, delayedForwardImpulse, sideRhs, forwardRhs,
        relativeSideForce, relativeForwardForce;
};
static_assert(sizeof(FrictionAxisStatus) == 36);

// hknpVehicleInstance : hknpUnaryAction : hknpAction.
struct VehicleInstance : ReferencedObject {
    std::uint64_t userData;
    std::uint32_t bodyId;
    std::uint32_t pad1C;
    void* world;
    VehicleData* data;
    DefaultAnalogDriverInput* driverInput;
    DefaultSteering* steering;
    DefaultEngine* engine;
    DefaultTransmission* transmission;
    DefaultBrake* brake;
    DefaultSuspension* suspension;
    DefaultAerodynamics* aerodynamics;
    LinearCastWheelCollide* wheelCollide;
    void* tyreMarks;
    DefaultVelocityDamper* velocityDamper;
    Array<WheelInfo> wheelsInfo;
    FrictionAxisStatus frictionStatus[2];
    DriverInputAnalogStatus* deviceStatus;
    Array<bool> isFixed;
    float wheelsTimeSinceMaxPedalInput;
    bool tryingToReverse;
    std::uint8_t padF5[3];
    float torque, rpm, mainSteeringAngle, mainSteeringAngleAssumingNoReduction;
    Array<float> wheelsSteeringAngle;
    bool isReversing;
    std::int8_t currentGear;
    bool delayed;
    std::uint8_t pad11B;
    float clutchDelayCountdown;
};
static_assert(sizeof(VehicleInstance) == 288);
static_assert(offsetof(VehicleInstance, bodyId) == 24 && offsetof(VehicleInstance, world) == 32 && offsetof(VehicleInstance, data) == 40);
static_assert(offsetof(VehicleInstance, suspension) == 88 && offsetof(VehicleInstance, wheelCollide) == 104 && offsetof(VehicleInstance, velocityDamper) == 120);
static_assert(offsetof(VehicleInstance, wheelsInfo) == 128 && offsetof(VehicleInstance, frictionStatus) == 144 && offsetof(VehicleInstance, deviceStatus) == 216);
static_assert(offsetof(VehicleInstance, isFixed) == 224 && offsetof(VehicleInstance, wheelsTimeSinceMaxPedalInput) == 240 && offsetof(VehicleInstance, torque) == 248);
static_assert(offsetof(VehicleInstance, wheelsSteeringAngle) == 264 && offsetof(VehicleInstance, isReversing) == 280 && offsetof(VehicleInstance, clutchDelayCountdown) == 284);

// hknpMotion (128 bytes, hkArray element of hknpMotionManager::m_motions).
struct Motion {
    Vector4 centerOfMassAndMassFactor, orientation;
    // hkHalf: inverse inertia x, y, z and inverse mass.
    std::uint16_t inverseInertia[4];
    std::uint8_t pad28[16];
    // Index into hknpWorld::m_motionPropertiesLibrary's entries (BGSWaterCollisionManager's SetWaterGravityFactor reads
    // and replaces it on OG 1.10.163 and AE 1.11.240).
    std::uint16_t motionPropertiesId;
    std::uint8_t pad3A[6];
    Vector4 linearVelocity, angularVelocity, previousStepLinearVelocity, previousStepAngularVelocity;
};
static_assert(sizeof(Motion) == 128 && offsetof(Motion, inverseInertia) == 32 && offsetof(Motion, motionPropertiesId) == 56 &&
              offsetof(Motion, linearVelocity) == 64);

// hkHalf is the high 16 bits of a float (what hknpVehicleInstance::init writes back).
inline std::uint16_t ToHalf(float value) { return static_cast<std::uint16_t>(std::bit_cast<std::uint32_t>(value) >> 16); }
inline float FromHalf(std::uint16_t half) { return std::bit_cast<float>(static_cast<std::uint32_t>(half) << 16); }

// hknpShape's first fields.
struct Shape : ReferencedObject {
    std::uint16_t flags = 0;
    std::uint8_t numShapeKeyBits = 0, dispatchType = 0;
    float convexRadius = 0;
};
static_assert(offsetof(Shape, flags) == 16);

// hknpShape::SUPPORTS_COLLISIONS_WITH_INTERIOR_TRIANGLES.
inline constexpr std::uint16_t kInteriorTriangles = 0x40;

struct ShapeInstance {
    float transform[16], scale[4];
    Shape* shape;
    std::uint16_t shapeTag, destructionTag;
    std::uint8_t pad5C[4], isEmpty, pad61[31];
};
static_assert(sizeof(ShapeInstance) == 128 && offsetof(ShapeInstance, shape) == 80 && offsetof(ShapeInstance, isEmpty) == 96);

struct CompoundShape : Shape {
    std::uint8_t pad18[72];
    Array<ShapeInstance> instances;
};
static_assert(offsetof(CompoundShape, instances) == 96);

// Havok meets a mesh's interior triangles (a closed rock's sides, any edge under 70 degrees) as endless planes when the
// hull allows it, so a long hull passing over a rock is thrown back and pushed down by the plane of its buried side.
inline void MeetRealTriangles(Shape& hull, std::span<const void* const> compoundVtables)
{
    hull.flags &= static_cast<std::uint16_t>(~kInteriorTriangles);
    if (std::ranges::find(compoundVtables, hull.vtable) == compoundVtables.end()) return;
    const auto& instances = static_cast<CompoundShape&>(hull).instances;
    for (const auto& i : std::span(instances.data, static_cast<std::size_t>(instances.size)))
        if (!i.isEmpty && i.shape) MeetRealTriangles(*i.shape, compoundVtables);
}

// Every object one vehicle needs, with the array storage Havok reads and fills.
struct VehicleObjects {
    VehicleInstance instance{};
    VehicleData data{};
    DefaultAnalogDriverInput driverInput{};
    DriverInputAnalogStatus status{};
    Steering steering{};
    DefaultEngine engine{};
    DefaultTransmission transmission{};
    DefaultBrake brake{};
    DefaultSuspension suspension{};
    DefaultAerodynamics aerodynamics{};
    DefaultVelocityDamper velocityDamper{};
    LinearCastWheelCollide wheelCollide{};

    WheelState wheelStates[kMaxWheels]{};
    WheelComponentParams wheelParams[kMaxWheels]{};
    std::int8_t wheelsPerAxle[2]{};
    bool doesWheelSteer[kMaxWheels]{};
    float gearRatios[kMaxGears]{};
    float torqueRatios[kMaxWheels]{};
    WheelBrakingProperties braking[kMaxWheels]{};
    SuspensionWheelParameters suspensionParams[kMaxWheels]{};
    WheelSpringSuspensionParameters springs[kMaxWheels]{};
    WheelInfo wheelsInfo[kMaxWheels]{};
    bool isFixed[kMaxWheels]{};
    float steeringAngles[kMaxWheels]{};
    float archStops[kMaxWheels]{};
    bool splitTyre[kMaxWheels]{};
    // The vehicle's FormID (0 for a trailer): its wheel casts look up the wheels shot off (VatsBridge.h LostWheels),
    // whoever drives it.
    std::uint32_t ref = 0;
    float parkedSeconds = 0.0F, parkedZ = 0.0F;
};

// What a vehicle built again on the move would lose: a new one starts in first gear, and its first step picks the gear by
// the wheels' spin of the step before.
struct Running {
    std::int8_t gear = 0;
    bool reversing = false;
    float rpm = 0;
    float spin[kMaxWheels]{}, noSlipSpin[kMaxWheels]{};
};

inline Running RunningOf(const VehicleObjects& o)
{
    Running r{o.instance.currentGear, o.instance.isReversing, o.instance.rpm};
    for (std::size_t i = 0; i < kMaxWheels; ++i) {
        r.spin[i] = o.wheelsInfo[i].spinVelocity;
        r.noSlipSpin[i] = o.wheelsInfo[i].noSlipIdealSpinVelocity;
    }
    return r;
}

inline void KeepRunning(VehicleObjects& o, const Running& r)
{
    o.instance.currentGear = r.gear;
    o.instance.isReversing = r.reversing;
    o.instance.rpm = r.rpm;
    for (std::size_t i = 0; i < kMaxWheels; ++i) {
        o.wheelsInfo[i].spinVelocity = r.spin[i];
        o.wheelsInfo[i].noSlipIdealSpinVelocity = r.noSlipSpin[i];
    }
}

struct Vtables {
    const void *instance, *data, *driverInput, *status, *steering, *engine, *transmission, *brake, *suspension, *aerodynamics,
        *velocityDamper, *wheelCollide, *rayCastWheelCollide;
};

inline bool RayCast(const VehicleObjects& o) { return o.wheelCollide.type == kRayCastWheelCollide; }

inline Vector4 V(Vec3 v) { return {v.x, v.y, v.z, 0}; }

// Scales every wheel's grip from its catalog value. Havok reads it each step (getAxleParamsFromWheel sums contact
// friction x friction / viscosityFriction / maxFriction per axle), so a tracked vehicle turning on the spot lets go
// of the ground with it and keeps the turn its chassis is given.
inline void SetGrip(VehicleObjects& o, const Config& config, float scale)
{
    for (std::size_t i = 0; i < config.wheels.size() && i < kMaxWheels; ++i) {
        const auto& w = config.wheels[i];
        o.wheelParams[i].friction = w.friction * scale;
        o.wheelParams[i].viscosityFriction = w.viscosityFriction * scale;
        o.wheelParams[i].maxFriction = w.maxFriction * scale;
    }
}

// Fills `o` for `config` with wheel rest centres in chassis space (metres), its wheels ray cast or swept (UseRayCast).
// The instance's body id and world are the caller's; hknpVehicleInstance::init (vfunc 10) then derives the rest.
inline void Assemble(VehicleObjects& o, const Config& config, const std::vector<Vec3>& wheelCentres, const Vtables& vt, bool rayCast)
{
    const auto& p = config.physics;
    const auto n = static_cast<std::int32_t>(std::min(config.wheels.size(), kMaxWheels));
    o.data.vtable = vt.data;
    o.data.gravity = V(p.gravity);
    o.data.numWheels = static_cast<std::int8_t>(n);
    // Havok's chassis orientation columns are up, forward, right.
    o.data.chassisOrientation[0] = V(kUp);
    o.data.chassisOrientation[1] = V(kForward);
    o.data.chassisOrientation[2] = V(kRight);
    o.data.torqueRollFactor = p.torqueRollFactor;
    o.data.torquePitchFactor = p.torquePitchFactor;
    o.data.torqueYawFactor = p.torqueYawFactor;
    o.data.extraTorqueFactor = p.extraTorqueFactor;
    o.data.maxVelocityForPositionalFriction = p.maxVelocityForPositionalFriction;
    o.data.chassisUnitInertiaYaw = p.unitInertiaYaw;
    o.data.chassisUnitInertiaRoll = p.unitInertiaRoll;
    o.data.chassisUnitInertiaPitch = p.unitInertiaPitch;
    o.data.frictionEqualizer = p.frictionEqualizer;
    o.data.normalClippingAngleCos = p.normalClippingAngleCos;
    o.data.maxFrictionSolverMassRatio = p.maxFrictionSolverMassRatio;
    Wire(o.data.wheelParams, o.wheelParams, n);
    // hknpVehicleData::init sizes and counts this itself; it only needs the capacity.
    o.data.numWheelsPerAxle = {o.wheelsPerAxle, 0, 2 | kDontDeallocate};

    o.driverInput = {{vt.driverInput}, p.slopeChangePointX, p.initialSlope, p.deadZone, p.autoReverse, {}};
    o.status = {{vt.status}, 0, 0, false, false, {}};

    o.steering.vtable = vt.steering;
    o.steering.maxSteeringAngle = p.maxSteeringAngleDeg * kDegToRad;
    o.steering.maxSpeedFullSteeringAngle = p.maxSpeedFullSteeringAngleKmh / 3.6F;
    Wire(o.steering.doesWheelSteer, o.doesWheelSteer, n);

    o.engine = {{vt.engine}, p.minRpm, p.optRpm, p.maxRpm, p.maxTorque, p.torqueFactorAtMinRpm, p.torqueFactorAtMaxRpm,
        p.resistanceFactorAtMinRpm, p.resistanceFactorAtOptRpm, p.resistanceFactorAtMaxRpm, p.clutchSlipRpm};

    const auto ratios = ClimbGears(config);
    const auto gears = static_cast<std::int32_t>(std::min(ratios.size(), kMaxGears));
    for (std::int32_t g = 0; g < gears; ++g) o.gearRatios[g] = ratios[g];
    o.transmission.vtable = vt.transmission;
    o.transmission.downshiftRPM = p.downshiftRpm;
    o.transmission.upshiftRPM = p.upshiftRpm;
    o.transmission.clutchDelayTime = p.clutchDelayTime;
    o.transmission.reverseGearRatio = p.reverseGearRatio > 0 ? p.reverseGearRatio : ratios.front();
    o.transmission.primaryTransmissionRatio = p.primaryTransmissionRatio > 0 ? p.primaryTransmissionRatio :
        PrimaryTransmissionRatio(p.topSpeedKmh, config.wheels.front().radius, p.maxRpm, o.gearRatios[gears - 1]);
    Wire(o.transmission.gearsRatio, o.gearRatios, gears);
    Wire(o.transmission.wheelsTorqueRatio, o.torqueRatios, n);

    o.brake.vtable = vt.brake;
    o.brake.wheelsMinTimeToBlock = p.wheelsMinTimeToBlock;
    Wire(o.brake.wheelBrakingProperties, o.braking, n);

    o.suspension.vtable = vt.suspension;
    Wire(o.suspension.wheelParams, o.suspensionParams, n);
    Wire(o.suspension.wheelSpringParams, o.springs, n);

    o.aerodynamics = {{vt.aerodynamics}, p.airDensity, p.frontalArea, p.dragCoefficient, p.liftCoefficient, V(p.extraGravity)};
    o.velocityDamper = {{vt.velocityDamper}, p.normalSpinDamping, p.collisionSpinDamping, p.collisionThreshold, 0};
    // The constructor's tolerances (HK_REAL_EPSILON); the shapes are the caller's, set before init.
    o.wheelCollide = {{rayCast ? vt.rayCastWheelCollide : vt.wheelCollide}, false, rayCast ? kRayCastWheelCollide : kLinearCastWheelCollide, {}, 0,
        {}, std::numeric_limits<float>::epsilon(), std::numeric_limits<float>::epsilon(), kInvalidBodyId, 0};
    Wire(o.wheelCollide.wheelStates, o.wheelStates, n);

    for (std::int32_t i = 0; i < n; ++i) {
        const auto& w = config.wheels[i];
        o.wheelParams[i] = {w.radius, w.mass, w.width, w.friction, w.viscosityFriction, w.maxFriction, w.slipAngle,
            w.forceFeedbackMultiplier, w.maxContactBodyAcceleration, w.axle, {}};
        o.doesWheelSteer[i] = w.steerRatio != 0.0F;
        o.steering.steerRatio[i] = w.steerRatio;
        o.torqueRatios[i] = DriveShare(config, i, 0);
        o.braking[i] = {w.maxBrakingTorque, w.minPedalInputToBlock, w.handbrake, {}};
        const Vec3 centre = i < static_cast<std::int32_t>(wheelCentres.size()) ? wheelCentres[i] : Vec3{};
        const auto cast = ForCast(w, rayCast);
        o.suspensionParams[i] = {V(Hardpoint(centre, cast.restBelowHardpoint)), V(kUp * -1.0F), w.suspensionLength, {}};
        o.springs[i] = {cast.strength, w.dampingCompression, w.dampingRelaxation};
        // An aircraft's gear keeps its travel for landings.
        o.archStops[i] = rayCast && !config.plane && !config.rotor ? ArchStop(w) : 0.0F;
        o.splitTyre[i] = !config.leanNode.empty() && w.trackOffset != 0.0F;
    }

    auto& v = o.instance;
    v.vtable = vt.instance;
    v.data = &o.data;
    v.driverInput = &o.driverInput;
    v.steering = &o.steering;
    v.engine = &o.engine;
    v.transmission = &o.transmission;
    v.brake = &o.brake;
    v.suspension = &o.suspension;
    v.aerodynamics = &o.aerodynamics;
    v.wheelCollide = &o.wheelCollide;
    v.velocityDamper = &o.velocityDamper;
    v.deviceStatus = &o.status;
    Wire(v.wheelsInfo, o.wheelsInfo, n);
    Wire(v.isFixed, o.isFixed, n);
    Wire(v.wheelsSteeringAngle, o.steeringAngles, n);
}
}
