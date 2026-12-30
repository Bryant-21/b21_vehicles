#pragma once

// Address Library IDs missing from (or unwrapped by) upstream commonlibf4, as REL::VariantID{OG 1.10.163, AE}.
// Every ID this plugin uses lives here; CommonLib itself is never patched.
// "same body" = the OG and AE 1.11.240 decompilations match.
namespace vehicles::ids {
// hknpActionManager::addAction / removeAction(hkResult*, hknpAction*). Same body on AE (getBodies slot 4,
// onActionAdded slot 7, refcount on memSize).
inline constexpr REL::VariantID ActionManagerAdd{ 411727, 2255882 };
inline constexpr REL::VariantID ActionManagerRemove{ 104709, 2255883 };
// hknpWorld::setBodyMass(hknpBodyId, float): 0 keyframes the body, a mass makes it dynamic with the shape's inertia.
// It is bhkNPCollisionObject::SetMotionType's keyframed -> dynamic call. OG 0x14B5250, AE 0x1260AD0; same body
// (bodies +32, motions +224, mass property 0xF100).
inline constexpr REL::VariantID WorldSetBodyMass{ 1377602, 2255633 };
// hknpMotion::getPointVelocity(pointWs, velocityOut): both wheel casts call it for both bodies. Adds spin about the
// centre of mass to the linear velocity. OG 0x174ED00, AE 0x13BE4A0.
inline constexpr REL::VariantID MotionGetPointVelocity{ 1517161, 2258598 };
// hknpWorld::createConstraint(hknpConstraintId* out, const hknpConstraintCinfo&) (hidden return pointer) and
// destroyConstraints(const hknpConstraintId*, int): the trailer's hitch. OG 0x14C0390 / 0x14C0520, AE 0x1269AE0 /
// 0x1269C80; same body. The engine takes the world's write lock around them, so never call them inside a physics
// step. destroyConstraints does not check: destroy an id once.
inline constexpr REL::VariantID WorldCreateConstraint{ 441087, 2255691 };
inline constexpr REL::VariantID WorldDestroyConstraints{ 334340, 2255692 };
// hkpBallAndSocketConstraintData::hkpBallAndSocketConstraintData() (112 bytes, 16-aligned). Leaves memSizeAndRefCount
// 0xFFFF0001 at +8 and the pivots atom's two hkVector4f at +48 / +64, which setInBodySpace only stores. OG 0x192D360,
// AE 0x15044A0.
inline constexpr REL::VariantID BallAndSocketConstruct{ 404219, 2261961 };
// bhkWorld's step time (static float, seconds): the delta of the hknp step bhkWorld::Update is about to take, stored
// by bhkWorld::SetDeltaTime. OG 0x6542C1C, AE 0x3D87E8C. It follows the frame time under High FPS Physics Fix, where
// the solver's own delta lags a step.
inline constexpr REL::VariantID PhysicsStepTime{ 505537, 2704758 };
// bhkWorld's step count this frame (static uint32, 0..6): bhkWorld::SetDeltaTime stores
// min(6, (carried-over time + frame time) / step time) before the player's update, and bhkWorld::Update loops that
// many steps of PhysicsStepTime. OG 0x6542C34, AE 0x3D87EA4 (+0x18 from the step time on both).
inline constexpr REL::VariantID PhysicsStepCount{ 1163732, 2704764 };
// bhkCharacterController::SetCollisionGroup(uint): the controller's filter group, on its body and its shape's
// per-part filters. Actor::InitHavok calls it. OG 0x1D98E10, AE 0x18955E0; same body.
inline constexpr REL::VariantID CharacterControllerSetCollisionGroup{ 801609, 2278192 };
// NavMeshMovement::Move(Actor&, const NiPoint3& at, const NiPoint3& move, SIT_SLEEP_STATE), returns MOVE_RESULTS (1: not moved
// here, and its only caller Actor::Move goes on to the character controller). OG 0xDC85A0, AE 0xCB4A10; same body.
inline constexpr REL::VariantID NavMeshMovementMove{ 1226930, 2230573 };
// TESObjectREFR::UpdateParentCell(): re-cells a reference from data.location (TESDataHandler::SelectCell ->
// TESObjectCELL::AddReference). Same body.
inline constexpr REL::VariantID UpdateParentCell{ 1080481, 2201170 };
// TESObjectCELL::AddReference(TESObjectREFR*, bool onTop): takes the reference out of its own cell first. OG 0x3DF920,
// AE 0x4E8AF0 (the call in the handle overload UpdateParentCell uses).
inline constexpr REL::VariantID CellAddReference{ 128520, 2200618 };
// TESObjectCELL::QueueAttachChild(TESObjectREFR*, NiNode* parent, bool multiBoundTest), static: hangs the reference's 3D
// under `parent` at the next attach, in place of any attach still queued for it. OG 0x3E1000, AE 0x4EA820 (the call in
// FOIslandActivationListener::ReferenceActivated).
inline constexpr REL::VariantID CellQueueAttachChild{ 903730, 2200621 };
// Projectile::Launch(BSPointerHandle<Projectile>* out, const ProjectileLaunchData&): every projectile (weapons,
// spells, explosions) starts here. OG 0xFCA260, AE 0xE421E0 (the call in TESObjectWEAP::Fire after
// AimModel::CalculateFireVecs). Same body: projectile-type switch on flags & 0x7F0000, ProjectileLaunchData offsets
// 24..158.
inline constexpr REL::VariantID ProjectileLaunch{ 1452334, 2236958 };
// MuzzleFlash::SpawnMuzzleFlash(TESObjectREFR* shooter, Projectile*): a projectile's flash goes on its shooter, an
// actor's on its own weapon (AIProcess::CreateMuzzleFlash), any other reference's at it
// (ProcessLists::SpawnReferenceMuzzleFlash). OG 0xFC7B50, AE 0xE3FE80; same body. Not Projectile::SpawnMuzzleFlash,
// its caller: AE inlines that into Projectile::Do3DLoaded, so a hook there never runs.
inline constexpr REL::VariantID SpawnMuzzleFlash{ 962811, 2236923 };
// ShakeCamera(float strength, const NiPoint3& source, float duration, float radiusScale): Game.ShakeCamera's body.
// OG 0x82DBE0, AE 0x827370. Same body: distance falloff from the camera, strength and duration written to the shake
// globals.
inline constexpr REL::VariantID ShakeCamera{ 758209, 2214730 };
// PlayerCamera::CollideAndFadeOutActor(this, NiPoint3* collisionPoint, Actor** collided, bool fadeOutCloseActors), the
// end of ThirdPersonState::HandleCameraCollision. A seated (sit state 3) or sleeping target within
// fCameraCasterTargetFurnitureSize of the collided camera point is Actor::FadeOut, and faded in again once the call
// comes with fadeOutCloseActors false. OG 0x124C5D0, AE 0x10291F0; same callees (GetOccupiedFurniture, GetHeight,
// GetFadeState, FadeIn, FadeOut).
inline constexpr REL::VariantID CollideAndFadeOutActor{ 202079, 2248393 };
// TES::GetMaterialType(const NiPoint3&) -> the Havok material id of the first surface a short vertical pick at the
// point hits (the interior cell, else the grid centre cell). OG 0xFA880, AE 0x2D36D0. Same body (bhkPickData +-z,
// TESObjectCELL::Pick, bhkUtilFunctions::GetMaterialForShape).
inline constexpr REL::VariantID TESGetMaterialType{ 480596, 2192081 };
// Actor::SetRestrained(bool): Actor.SetRestrained's body (sit state 6 + StopMoving / back to 0). OG 0xD8A0D0,
// AE 0xC741C0.
inline constexpr REL::VariantID ActorSetRestrained{ 316742, 2229910 };
// Actor::EvaluatePackage(bool, bool resetAI): Actor.EvaluatePackage's body (mem_Actor_EvaluatePackage passes false,
// resetAI). OG 0xD7F980, AE 0xC695D0; AE matched by its callers (BGSRefAlias::ApplyToRef / RemoveFromRef,
// Actor::SetCurrentScene, Actor::SetUnconscious, ClearArrestState).
inline constexpr REL::VariantID ActorEvaluatePackage{ 1395257, 2229805 };
// Actor::InitiateFavorPackage(TESObjectREFR* target, COMMAND_TYPE): the walk of the game's own companion commands.
// OG 0xD81F50, NG 0xBE5D60, AE 1.11.240 0xC6BD30.
inline constexpr REL::VariantID ActorInitiateFavorPackage{ 1020961, 2229824 };
// Actor::StartCombat(Actor* target, 0) -> bool, as Actor::DoCommand starts a fight; a restrained actor (life state 6)
// is refused. OG 0xDFED60, AE 0xCCFD30; AE matched by its callers (AIProcess::EnterCombat_Low / _MiddleHigh,
// ProcessAmbushWait_High, ProcessTakeBackItem_High, Actor::DoCommand).
inline constexpr REL::VariantID ActorStartCombat{ 765218, 2231078 };
// GameScript::SayTopic(TESObjectREFR* speaker, TESTopic*, TESTopicInfo*, Actor* speakAs, TESObjectREFR* target,
// bool inHead): ObjectReference.Say's body. OG 0x140DFB0, AE 0x1183550. Same body (SetDoingSayTo,
// VoiceSoundFunctionEx for in-head, the dialogue item path).
inline constexpr REL::VariantID SayTopic{ 500225, 2254291 };
// TESObjectREFR::DamageObject(float damage, bool selfDamage): called by Papyrus DamageObject and
// Explosion::ProcessTargets. Through the resistance overload (damage resist AV) it reaches
// BGSDestructibleObjectForm::DamageObject only for a reference flagged destructible (form flag 0x1000000) and not
// destroyed (0x800000). OG 0x3EF280, AE 0x4F5910.
inline constexpr REL::VariantID DamageObject{ 771685, 2200750 };
// BGSDestructibleObjectForm::DamageObject(this, TESObjectREFR*, float damage, bool selfDamage): where every damage to a
// destructible reference ends. Its only caller is the resistance overload, reached from TESObjectREFR::DamageObject
// and the queued hits' TaskQueueInterface::TaskUnpackFunc. OG 0x13A5E0, AE 0x2FE390.
inline constexpr REL::VariantID DestructibleDamageObject{ 210663, 2192675 };
// BGSDestructibleObjectForm::DamageObject(this, TESObjectREFR*, const ActorValueInfo* resistance, float damage, bool
// selfDamage): DestructibleDamageObject's only caller. The resistance is the hit's: ActorValue's damageResistance for
// physical damage (TESObjectREFR::DamageObject(float, bool)), a BGSDamageType's own (+0x20) for typed damage
// (ApplyTypedDamageFunctor). It scales the damage by the DEST's damage-type list first. OG 0x13B870, AE 0x2FF7F0.
inline constexpr REL::VariantID ResistDamageObject{ 774939, 2192676 };
// Explosion::ProcessTargets(Explosion*): a blast damages each destructible in range from inside it
// (TESObjectREFR::DamageObject, then HitMe for actors). OG 0xFAD9B0, AE 0xE27B70 (same callees: InitializeExplosionData,
// CalcExplosionPower, RunLOSPick, DamageBodyHealth).
inline constexpr REL::VariantID ExplosionProcessTargets{ 1146379, 2236664 };
// Actor::ObjectHit(BGSEquipIndex): a melee swing that found no actor; it damages the object it lands on from inside
// (HitData::ApplyTypedDamageToDestructibleRef, TESObjectREFR::DamageObject). OG 0xE060A0, AE 0xCD7CB0 (matched as the one
// other caller of DamageObject; the rest are ProcessTargets, TaskUnpackFunc, CombatBehaviorFlipDynamicObject and Papyrus).
inline constexpr REL::VariantID ActorObjectHit{ 1289739, 2231182 };
// BGSDestructibleObjectForm::ClearDestruction(TESObjectREFR*): Papyrus ClearDestruction's body. A damaged destructible
// reference gets full health (ExtraHealth removed), loses the destroyed flag, its replacement model (ExtraModelSwap,
// the 3D reattached) and its place on the burning list. OG 0x13D230, AE 0x3014C0.
inline constexpr REL::VariantID ClearDestruction{ 1163157, 2192700 };
// Actor::ShouldUseAmmo(const BGSObjectInstanceT<TESObjectWEAP>&) -> bool: whether its shots take rounds from its inventory
// (a teammate's do, unless KeywordTeammateDontUseAmmo_DO or the weapon says not). Read on OG and AE.
inline constexpr REL::VariantID ActorShouldUseAmmo{ 771253, 2231062 };
// Actor::DoDamage(float healthDamage, Actor* source) -> bool dead: every health damage an actor takes (DoHitMe's hits,
// CombatHit's melee, ValueModifierEffect's effects and explosions, traps, TakeRagdollFallDamage, Actor::Update's
// landing). Scales the player's by difficulty, then ModActorValue(kDamage, Health). OG 0xD79EB0 (AL 1539010, og space
// only), AE 0xC63400 (AL 2229735, ng space only).
inline constexpr REL::VariantID DoDamage{ 1539010, 2229735 };
// Actor::ModActorValue(ACTOR_VALUE_MODIFIER, const ActorValueInfo&, float delta, Actor* source): every change to an actor's
// value, the virtual of the same name included. DoHitMe takes a hit's and a blast's limb damage off here, past DoDamage, as do
// effects (ValueModifierEffect), hard landings (Actor::ProcessEvent) and power armor (DamageExternalLimb). OG 0xDF7140,
// NG 0xC43BA0, AE 0xCC9B70.
inline constexpr REL::VariantID ActorModActorValue{ 1227917, 2230987 };
// FOCollisionListener::StoreObjectDamageHelper(this, float speed, bhkNPCollisionObject* hit, bhkNPCollisionObject*
// other, TESObjectREFR* hitRef, TESObjectREFR* otherRef): the engine's physics damage. OnContactImpulseEvent calls it
// both ways round for a contact whose impulse over the dynamic body's mass reaches fPhysicsDamageSpeedMin (500
// units/s), StoreObjectDamage for others. For a destructible (0x1000000), undestroyed, non-projectile hitRef it
// queues TESHavokUtilities::GetDamageForImpact(other's mass, 10000 if it has none, speed):
// (1 + 0.0001 x speed) x fPhysicsDamage1-3Damage by mass (exe defaults 1 / 5 / 10 from 10 / 50 / 100 kg;
// Fallout4.esm sets 1Mass 20 and 3Damage 100). FOCollisionListener::DealObjectDamage hands it to
// QueueUpdateDestructibleObject. OG 0x6314D0, AE 0x6A6920.
inline constexpr REL::VariantID StoreObjectDamageHelper{ 803500, 2208570 };
// Papyrus ObjectReference.MoveToNearestNavmeshLocation (MoveToNearestNavmeshLocFunctor::MoveObject, OG 0x13FF920 /
// AE 0x11501D0): Pathing::MakePathingLocation from the singleton, a FindTriangleForLocationTraversableFilter (flags 1,
// 0 above, 64 below), BSPathingLocation::ResolveToClosestNavmeshAndTriangle, then the location's point.
// The Pathing* global is at OG 0x58CD038, AE 0x30E54A0 (MoveObject's first argument).
inline constexpr REL::VariantID PathingInstance{ 358426, 2688746, 4796010 };
// Pathing::MakePathingLocation(BSPathingLocation* out, const NiPoint3&, TESObjectCELL*). OG 0x768690, AE 0x794690.
// AE inlines GetPathingCell(cell) (interior flag, formID or worldspace and grid), then calls the same
// BSPathingLocation constructor the ref overload (AE 0x794610, MoveObject's call) uses.
inline constexpr REL::VariantID MakePathingLocationAt{ 595941, 2212579 };
// FindTriangleForLocationTraversableFilter(uint8 traversalFlags, float maxDistAbove, float maxDistBelow), 24 bytes.
// OG 0x248C5C0, AE 0x1DF33B0 (MoveObject's call).
inline constexpr REL::VariantID TraversableFilter{ 523393, 2300685 };
// BSPathingLocation::ResolveToClosestNavmeshAndTriangle(FindTriangleForLocationFilter&) -> bool: the triangle under
// the point, else 90% of the way from the closest triangle's centre to its edge toward the point. OG 0x2489FB0,
// AE 0x1DF1210 (MoveObject's call); SetupData runs first.
inline constexpr REL::VariantID ResolveToClosestNavmesh{ 725364, 2300658 };
// hknpVehicleLinearCastWheelCollide::createWheelShape(float width, float radius) -> hknpConvexShape*: a 32-sided
// cylinder of half-height width / 2 about local z, which the wheel state's rotation turns onto the axle. OG 0x1F9BF40,
// AE 0x19A3360 (init calls it through vtable slot 4 for an empty m_wheelStates).
inline constexpr REL::VariantID LinearCastCreateWheelShape{ 513342, 2282275 };
// TESWaterSystem::AddRipple(this, const NiPoint3&, float size): a disturbance in the water-displacement quad (the 1024
// units round the player, none further than fWadingWaterQuadSize from them). `size` is in the quad's units (a splash's
// is 0.01). Task 37 of TaskQueueInterface::TaskUnpackFunc (a queued ripple: bullets, splashes) calls it. OG 0x7E0480,
// AE 0x7EFEA0.
inline constexpr REL::VariantID WaterAddRipple{ 1143423, 2213953 };
// ImageSpaceEffectWaterDisplacement::fDisplaceOffset / fLastDisplaceOffset: BSTArray<NiPoint2>, the strokes queued for
// this frame's displacement render (each from the last offset to this one; Render draws then empties both). AddRipple
// and UpdateWaterDisplacementSimulation append to them. OG 0x6732D90 / 0x6732DA8, AE 0x3E717A0 / 0x3E717B8.
inline constexpr REL::VariantID WaterDisplaceOffsets{ 85370, 2713168 };
inline constexpr REL::VariantID WaterLastDisplaceOffsets{ 743674, 2713171 };
// BGSWaterCollisionManager::PlaySplashEffects(float size, const NiPoint3&): CWaterLarge / Medium / Small by size
// against fSplashSoundHeavy / Medium / Light, sSplashParticles scaled by fSplashScale1-3 (not in dangerous water) and
// a 0.01 ripple. A body's size is its mass (kg) plus fSplashSoundVelocityMult x its vertical speed. OG 0x7D6760,
// AE 0x7E6C00 (task 36's call).
inline constexpr REL::VariantID PlaySplashEffects{ 954961, 2213848 };
// ContainerMenu::OpenContainerMenu(TESObjectREFR&, ContainerMenuMode, bool animateOpen): posts
// OpenContainerMenuEventData (mode 0 loot turns 1 steal on a non-actor the player does not own). OG 0x1264F40,
// AE 0x103E540. Same body (IsAnOwner, GetOwnedNoCrime, the event's notify).
inline constexpr REL::VariantID OpenContainerMenu{ 1105206, 2248608 };
// TaskQueueInterface::QueueApplyMaterialSwap(NiAVObject*, BGSMaterialSwap*, float colorRemap, bool, bool): packed task
// 124 (BGSModelMaterialSwap::Apply), queued unless called on the thread that last ran the queue.
// Inventory3DManager::FinishItemLoadTask passes the model's remap index (FLT_MAX: none) and 1, 1. OG 0xD5FAC0,
// AE 0xC4CA30.
inline constexpr REL::VariantID QueueApplyMaterialSwap{ 1311077, 2229312 };
// BGSModelMaterialSwap::Apply(NiAVObject*, const BGSMaterialSwap*, float baseRemap, float remap, QueuedHandles*
// requestOnly). OG 0x531B0, AE 0x256060 (called by TaskUnpackFunc's case 124, 0xC50229).
inline constexpr REL::VariantID ApplyMaterialSwap{ 708895, 2189271 };
// PlayerCharacter::UpdateHighSpeedLoadingFlag(): PlayerCharacter::Update's per-frame setter of useHighSpeedLoading
// (+0xE00 bit 4 on both runtimes), set only on a flying mount (the vertibird). Found set with none, it releases the
// weather override and calls QueueReferences(false) and QueueGrassData on every attached grid cell and the sky cell.
// While it is set TESObjectCELL::AttachToWorld queues no grass, CheckRefWants3D loads no clutter and
// TES::UpdateCurrentGridCell moves the grid without waiting for the middle cells' queued references. OG 0xEB9030,
// AE 0xD76500 (AE PlayerCharacter::Update's call).
inline constexpr REL::VariantID UpdateHighSpeedLoadingFlag{ 999772, 2233199 };
// PlayerCharacter::UpdateFreeCamera(float delta, bool freezeTime): Main::OnIdle_UpdatePlayer calls it in place of
// PlayerCharacter::Update while the free camera is on, in menus too. OG 0xE9E7A0, AE 0xD5A960; same body.
inline constexpr REL::VariantID UpdateFreeCamera{ 1532163, 2232923 };
// GetDesiredDegradeLevel(const NiPoint3& centre, float radius) -> 0 (full) .. 2 (lowest): the texture level the loaders
// (QueuedReference::BackgroundClone, DoAttach3D) and the per-frame texture update (ProcessObjects::UpdateRec) give an
// object. 2 for everything while useHighSpeedLoading is set; else one more per degrade distance its bound's near side
// lies past the update's start point (TextureUpdateStage::StartOver's copy of the player's position). OG 0xD6A5B0,
// AE 0xC552B0. It reads the start point (NiPoint3; OG 0x5AC6638, AE 0x32FF8C0) and the two distances (float[2];
// OG 0x5AC65A8, AE 0x32FF848).
inline constexpr REL::VariantID GetDesiredDegradeLevel{ 363807, 2229495 };
inline constexpr REL::VariantID TextureDegradeFrom{ 1091111, 2698360 };
inline constexpr REL::VariantID TextureDegradeDistances{ 306844, 2698341 };
// TESObjectCELL::QueueReferences(bool) and TESObjectCELL::QueueGrassData() (AddCellGrassTask::CreateGrassLoadTaskForCell,
// which does nothing while the cell's task is pending, but adds the grass again to a cell that has it). OG 0x3B5B00 /
// 0x3C2F70, AE 0x4CBC90 (UpdateHighSpeedLoadingFlag's call) / 0x4DA4B0.
inline constexpr REL::VariantID CellQueueReferences{ 1465588, 2200293 };
inline constexpr REL::VariantID CellQueueGrassData{ 714474, 2200438 };
// TESObjectREFR::Enable's ModelLoader, TES::GetCellPriority and ModelLoader::QueueReference. OG 0x40DA90,
// AE 0x515970. Queueing just the missing model leaves the reference's enable state alone.
inline constexpr REL::VariantID ModelLoader{ 1349853, 2688870, 4796161 };
inline constexpr REL::VariantID GetCellPriority{ 665767, 2192052 };
inline constexpr REL::VariantID QueueReference{ 83541, 2191867 };
// BSGraphics::Renderer::CreateIndexBuffer(uint count, const ushort*): the tyre marks' strips. OG 0x1D0D8C0,
// AE 0x181A7C0.
inline constexpr REL::VariantID CreateIndexBuffer{ 1071944, 2276871 };
// BSPrecomputedVisibility::MultiCellVisibilityData::RegisterDynamicObject(NiAVObject*) / UnregisterDynamicObject: what the
// renderer draws of what is under a cell's 3D and is no reference's (BSTempEffectParticle::Init calls it). It keeps the
// bare pointer, so whatever is registered is unregistered before it is freed. OG 0x27AF460 / 0x27AF590, AE 0x21B2F80 /
// 0x21B30B0.
inline constexpr REL::VariantID RegisterDynamicObject{ 272586, 2317373 };
inline constexpr REL::VariantID UnregisterDynamicObject{ 697930, 2317374 };
// CombatUtilities::CalculateMeleeDistanceSquared(Actor* attacker, const NiPoint3& at, Actor* target, const NiPoint3&
// targetAt) -> float: the horizontal distance squared plus the scaled height gap (each actor's height, float and
// ceiling offsets). Every melee range test reads it: CombatBehaviorContextMelee::CheckAttack / CheckAttackRange,
// GetFacingTarget (the swing's hit), chase, stalk, sweep attacks (the two-actor overload calls it). OG 0x10B6B90
// (AL 1145669, og space only), AE 0xEF8C20 (AL 2240663, ng space only: the callee of AE's two-actor overload).
inline constexpr REL::VariantID MeleeDistanceSquared{ 1145669, 2240663 };
// CombatUtilities::CalculateMovementLOS(Actor*, TESObjectREFR* target, const NiPoint3& from, const NiPoint3& to,
// NiPoint3* hitAt, TESObjectREFR** hitRef, float* fraction) -> bool: a ray on what the actor's character controller
// collides with; clear when it hits nothing or the target. Callers: CombatBehaviorContextMelee::CheckAttack (torso to
// torso) and CombatBehaviorCheckUnreachableTarget::Update. OG 0x10B16F0 (AL 422232, og space only), AE 0xEF4210
// (AL 2240620, ng space only).
inline constexpr REL::VariantID MovementLOS{ 422232, 2240620 };
// ActorUtils::InCanUseForCombatFurniture(const Actor*) -> bool: the actor is interacting (ActorState interactingState)
// with furniture that has CanUseFurnitureForCombat (TESFurniture::CanUseForCombat). Actor::AttackedBy stands up a
// sitting actor it is false for (StopInteractingQuick(this, false, true, true); not a mounted player, power armor or
// a flying mount). OG 0xCA6CE0 (AL 908161, og space only), AE 0xBB31F0 (AL 2227200, ng space only: the call in AE's
// AttackedBy 0xCD6F70 before its StopInteractingQuick).
inline constexpr REL::VariantID InCanUseForCombatFurniture{ 908161, 2227200 };
// Actor::CanKnockDown(bool allowDead) -> bool: asked before every knockdown: AIProcess::DoKnockExplosion and the queued
// KnockParalyze (both stand a sitting actor up, StopInteractingQuick, then ragdoll them), KnockdownHandler,
// KnockdownTargetHandler, the paralysis effect's target check. OG 0xD89DD0 (AL 1408026, og space only), AE 0xC73EC0
// (AL 2229906, ng space only).
inline constexpr REL::VariantID CanKnockDown{ 1408026, 2229906 };
// Actor::GetUnarmedWeapon(BGSObjectInstanceT<TESObjectWEAP>* result) -> result: the visuals race's unarmed weapon, else
// pDefaultUnarmedWeapon, with no instance data. Actor::ObjectHit sends its TESHitEvent with this weapon's form id
// for a fist or creature swing, and damages no object with it. OG 0xDFFD80 (AL 40229, og space only), AE 0xCD0F30
// (AL 2231094, ng space only).
inline constexpr REL::VariantID GetUnarmedWeapon{ 40229, 2231094 };
// HitData::ClearData(): the second half of HitData's constructor (zero damage, every multiplier 1, no weapon or
// material). AE inlines the constructor itself, so a HitData is zeroed, given equip index -1, then cleared. OG 0xFBDF70
// (AL 55727, og space only), AE 0xE36730 (AL 2236842, ng space only).
inline constexpr REL::VariantID HitDataClearData{ 55727, 2236842 };
// HitData::InitializeHitData(Actor* aggressor, Actor* target, const BGSObjectInstanceT<TESObjectWEAP>& weapon,
// BGSEquipIndex, bool melee): the overload Actor::ObjectHit calls (target null) to work out a melee swing's damage
// (healthDamage); no weapon means the aggressor's unarmed one. Not the VATSCommand overload (1451682/2236843).
// OG 0xFBE300 (AL 1330650, og space only), AE 0xE36AD0 (AL 2236845, ng space only).
inline constexpr REL::VariantID InitializeHitData{ 1330650, 2236845 };
// HitData::~HitData(). OG 0xFBDEF0 (AL 1292566, og space only), AE 0xE366A0 (AL 2236841, ng space only).
inline constexpr REL::VariantID HitDataDestructor{ 1292566, 2236841 };
// ViewCaster::IsActivatable(ViewCaster*, const TESObjectREFR*) -> bool: whether the closest reference under the
// crosshair becomes the activate pick (PickRefUpdateEvent, the HUD rollover, ActivateChoiceListener). False without a
// display name, and always for a STAT or SCOL base; an MSTT passes. Its only callers are 4 sites in
// ViewCaster::UpdatePickRef. OG 0x9DFEC0 (AL 1263461, og space only), AE 0x996E30 (AL 2219555, ng space only); AE
// calls HasDisplayFullName first too.
inline constexpr REL::VariantID IsActivatable{ 1263461, 2219555 };
// TESObjectCELL::IsCombinedObjectRef(const TESObjectREFR&) -> bool: the reference is drawn and collides as part of the
// cell's precombined meshes (bUseCombinedObjects on, the cell's ExtraCombinedRefs map). Such a ref has no 3D of its
// own, and Disable() hides nothing. OG 0x3B34C0 (AL 350700, og space only), AE 0x4C9520 (AL 2200244, ng space only).
inline constexpr REL::VariantID IsCombinedObjectRef{ 350700, 2200244 };
// ViewCaster::UpdatePickRef. OG 0x9DE450 (AL 795749), AE 0x994B80 (AL 2219554). FusionFramework owns its two
// FindReferenceFor3D calls (fusionframework/CrosshairPick.h).
inline constexpr REL::VariantID UpdatePickRef{ 795749, 2219554 };
// TESObjectREFR::FindReferenceFor3D(NiAVObject*) -> TESObjectREFR*. OG 0x408580, AE 0x510490.
inline constexpr REL::VariantID FindReferenceFor3D{ 766937, 2201082 };
// ViewCaster::UpdatePickRef stores its ViewCasterData (activate, magnetism, telekinesis and dialogue pick handles, then
// the hit's NiAVObject, the shape cast's, the collision group: 40 bytes) once at its end, whatever the cast hit. On OG
// ViewCasterBase::SetViewCasterData is inlined there and the call is ViewCasterUpdateData::ViewCasterUpdateData
// (ViewCasterUpdateData*, const ViewCasterData*) at +0x19B1 (0x9DFE01, to 0x9DDC10, AL 1423597). On AE it is
// ViewCasterBase::SetViewCasterData(ViewCasterBase*, const ViewCasterData*, const NiPoint3* contact) at +0x225B
// (0x996DDB, to 0x994570, AL 2219550). Both are E8 calls.
inline constexpr REL::VariantID PickRefStore{ 1423597, 2219550 };
inline constexpr std::ptrdiff_t kPickRefStoreOG = 0x19B1, kPickRefStoreAE = 0x225B;
// TESFurniture::GetOrAddContainer(): the FURN's TESContainer from AllFurnitureContainersMap, made and added if missing
// (TESFurniture::LoadFurnitureData calls it for a COCT/CNTO chunk). GetComponentsFURN answers 'CCNT' from that map, and
// TESObjectREFR::AddBoundObjectItem adds an item to a reference only if its base has one: without it, items moved
// into a FURN's inventory leave the giver and go nowhere. OG 0x316B40, AE 0x44E220.
inline constexpr REL::VariantID FurnitureGetOrAddContainer{ 42437, 2198064 };
// TESHavokUtilities::FindBodyIdRef(const hknpBSWorld&, hknpBodyId) -> TESObjectREFR*: the reference whose 3D holds the
// body (its bhkNPCollisionObject's scene object through FindReferenceFor3D), what the crane's hook took. OG 0x63BAF0,
// AE 0x6AD2F0; the same 42-byte body.
inline constexpr REL::VariantID FindBodyIdRef{ 881781, 2208693 };
// TESObjectREFR::AddReferenceItem(TESObjectREFR* item, int count): puts a world reference's item into this one's
// inventory with its extra data (mods, name, condition) and the ammo loaded in it; the reference itself is the caller's to
// delete. Actor::PickUpObject's own step. OG 0x3F9380, AE 0x500760.
inline constexpr REL::VariantID AddReferenceItem{ 1264370, 2200917 };
// GameScript::MoveObjectTo(TESObjectREFR&, const ObjectRefHandle& target, TESObjectCELL*, TESWorldSpace*, const NiPoint3&
// position, const NiPoint3& angle), Papyrus MoveTo's body: the player goes through PlayerCharacter::RequestPositionPlayer
// (a loading screen into another worldspace, teammates brought along after), any other reference into the cell or
// worldspace given. OG 0x13FE7E0, AE 0x1181020.
inline constexpr REL::VariantID MoveObjectTo{ 1332434, 2254251 };
// TESWorldSpace::LoadCell(int x, int y): the cell, read from the plugins if it is not yet; null when they have none there.
// OG 0x492560, AE 0x573210.
inline constexpr REL::VariantID WorldLoadCell{ 318817, 2202852 };
inline constexpr REL::VariantID GetCellFromCellCoord{ 385617, 2192295 };
// AIProcess::SetupSpecialIdle (PlayIdle) and StopCurrentIdle. CommonLib's AE ids for both are one function on.
inline constexpr REL::VariantID SetupSpecialIdle{ 1446774, 2231704 };
inline constexpr REL::VariantID StopCurrentIdle{ 434460, 2231705 };
// BSProceduralGeometry::BendableSpline::CreateInstance(NiNode* parent, const GenerationParams*, BSBezierCurve*,
// BSTextureSet*, bool generatePositionData, bool forceAnimatedSpline): a tube along the curve, under `parent`.
// PerkUtilities::UpdateGrenadeTrajectory draws the grenade arc with it (a new node, no texture set, true, false).
// OG 0x1CD94A0, AE 0x17EA5E0; both read GenerationParams at the same offsets (Trajectory.cpp).
inline constexpr REL::VariantID BendableSplineCreateInstance{ 43181, 2276108 };
// BSLightingShaderProperty::FindPerPixelLighting(NiNode*): the first lighting shader under the node, whose shadow the
// grenade arc turns off. OG 0x27CD220, AE 0x2179AC0; same body.
inline constexpr REL::VariantID FindPerPixelLighting{ 1287682, 2316426 };
// Papyrus ObjectReference.AddToMap's native (IVirtualMachine&, stack id, TESObjectREFR*, bool canTravel): the marker made
// visible and unhidden (and a travel spot), its change flag set, then TravelMarkerStateChange::NotifyOfChange, which the
// Pip-Boy map hears. The VM is only read to log "is not a map marker". OG 0x14031D0, AE 0x1153430; same body.
inline constexpr REL::VariantID ObjectReferenceAddToMap{ 1395341, 2253378 };
// PlayerCamera::IsInFurnitureMode() const. Besides the furniture camera's own start and stop, only Actor::Update asks: a
// player in it is not swimming, so has no breath to lose and takes no radiation from the water. OG 0x124B0F0, AE 0x1027B70.
inline constexpr REL::VariantID IsInFurnitureMode{ 808905, 2248372 };
// bool TESWorldSpace::GetMaxHeightAtPoint(const NiPoint3&, float&) const: a loaded cell's land there, else the highest land of
// that quarter cell from the WRLD's own MHDT. Outside both it leaves the height as it was. OG 0x497320, AE 0x578570.
inline constexpr REL::VariantID WorldMaxHeightAt{ 247237, 2202932 };
// void Workshop::AddOtherContainers(BSScrapArray<NiPointer<TESObjectREFR>>&, BGSLocation*, bool excludePlayer): the storage of
// every workshop its supply lines reach from that settlement, and the player unless excluded, as a crafting bench counts them.
// OG 0x1F9090, NG 0x335A00, AE 0x38A140; same body, called by WorkbenchMenuBase::BuildSharedContainer on each.
inline constexpr REL::VariantID WorkshopAddOtherContainers{ 190731, 2195029 };
// Explosion* Explosion::SpawnExplosion(SpawnExplosionData&), as Projectile::CheckExplosion calls it. Its cell only lends its
// 3D and physics world: the blast may be anywhere. OG 0xFAB970, AE 0xE25970; both read SpawnExplosionData at the same offsets
// (Vehicles.cpp).
inline constexpr REL::VariantID SpawnExplosion{ 1013178, 2236642 };
// BSSoundHandle::SetSoundCategory(const BSISoundCategory*, std::uint16_t fadeMs): the volume slider a sound goes by.
// OG 0x1AC8310, AE 0x162E020, where TESAudio::CategorizeVoice puts an actor's voice on it.
inline constexpr REL::VariantID SetSoundCategory{ 1140884, 2267052 };
// BSSoundHandle::SetFollowsListener(bool): while on, the sound plays 70 units ahead of the listener, wherever they and it are.
// OG 0x1AC8810, NG 0x1513EF0, AE 0x162E530; same body (posts message 38).
inline constexpr REL::VariantID SoundSetFollowsListener{ 1431146, 2267070 };
// BSSoundHandle::SetVolume(float): an amplitude, under which the sound's own attenuations go on; it ends a fade under way.
// OG 0x1AC8450, NG 0x1513B20, AE 0x162E160; same body (posts message 13).
inline constexpr REL::VariantID SoundSetVolume{ 422259, 2267057 };
// BGSSoundOutput::DynamicAttenuationCharacteristics::GetVolumeFromDistance(float): an output model's fade, as an amplitude.
// OG 0x4C05D0, NG 0x540DF0, AE 0x5950A0; same body.
inline constexpr REL::VariantID SoundVolumeFromDistance{ 896183, 2203620 };
// EquippedWeaponData::StopLoopingFireSounds(): stops the looping attack sound TESObjectWEAP::Fire's PlayFireSounds starts
// for an automatic gun, which the engine stops only when the hand's attack state leaves its automatic fire (a rider's
// shots never enter it). OG 0xE6F5D0, AE 0xD30A80 (B21_DualWield's, checked in game for its left gun).
inline constexpr REL::VariantID StopLoopingFireSounds{ 815659, 2232277 };

// The HUDDataModel singleton's pointer: FO4's HUD models, the enemy health bar's target among them (HealthBar.cpp).
inline constexpr REL::VariantID HUDDataModel{ 910584, 2694613, 4801904 };

// --- VATS (VatsBridge.cpp) ---
// VATSMenuPrivate::CollectPotentialTargets(bool restricted): gathers high-process actors, then live projectiles through
// the ForEach below, and nothing else. OG 0xBD49E0, AE 0xB164B0.
inline constexpr REL::VariantID VatsCollectPotentialTargets{ 1414565, 2224731 };
// BSTArray<Projectile handle>::ForEach(lambda&): its lambda holds {bool* restricted, AddTarget's context*}; called
// twice there (and by nothing else of VATS's), under the projectile manager's lock. OG 0xBE1710, AE 0xB21250.
inline constexpr REL::VariantID VatsForEachProjectile{ 400215, 2224787 };
// CollectPotentialTargets' add-target lambda (context*, TESObjectREFR*): within range of data.location, it adds the
// PotentialVATSTarget, an occlusion query and a sight ray to data.location (a non-actor's). OG 0xBD4C30, AE 0xB22ED0.
inline constexpr REL::VariantID VatsAddTarget{ 243792, 2224835 };
// VATSMenuPrivate::IsValidVATSTarget(ObjectRefHandle&, bool restricted): attached, with 3D. OG 0xBD48B0, AE 0xB16380.
inline constexpr REL::VariantID VatsIsValidTarget{ 989489, 2224730 };
// VATSMenuPrivate::VatsMenuObj::CollectTargetableParts(): an actor's parts from its BGSBodyPartData, any other
// reference's one PartInfo (no BGSBodyPart: its whole 3D). OG 0xBDA7E0, AE 0xB1C120.
inline constexpr REL::VariantID VatsCollectTargetableParts{ 1496467, 2224765 };
// VatsEffectTarget::VatsEffectTarget(NiAVObject*): refcount 0, the node added when not null. 168 bytes from the
// MemoryManager. OG 0x1E7D70, AE 0x378880 (redb names the AE one the destructor; the callers allocate then call it).
inline constexpr REL::VariantID VatsEffectTargetCtor{ 820921, 2194796 };
// Projectile::ProcessImpacts(): every impact not yet processed (impacts +0x110, ImpactData::processed +0x58), then marked
// processed; a destructible's damage is power (+0x218) x damage (+0x228) x the distance falloff. Virtual (D0); the
// missile's, cone's and barrier's overrides call it. Run on the projectile's thread. OG 0xFCC660, AE 0xE44930.
inline constexpr REL::VariantID ProjectileProcessImpacts{ 1011918, 2236980 };

// --- Mods (Mods.cpp) ---
// BSConnectPoint::FindOrCreateNode(NiNode* root, const BSFixedString& name, const char* suffix, NiNode* otherRoot, attach
// function): the node at a model's connect point, made under the point's parent the first time; null without the point.
// OG 0x1D67E20, AE 0x186EFA0; same body.
inline constexpr REL::VariantID ConnectPointFindOrCreateNode{ 629285, 2277627 };
// BSTempEffectParticle::Spawn(TESObjectCELL*, float lifetime, const char* model, const NiPoint3& normal,
// const NiPoint3& position, float scale, std::uint32_t flags, NiAVObject* parent): a model played once in the cell,
// turned to the normal at a random spin, aged out by the temp effect manager; no sound, no decal. Impacts, debris and
// blood call it (debris with flags 7 and no parent). OG 0x734560, AE 0x770470; same body.
inline constexpr REL::VariantID TempEffectParticleSpawn{ 1201446, 2212101 };
// BSClothUtils::CreateClothFor3d and BSClothExtraData::SetWorld, as used by Fusion's ObjectCloth.
inline constexpr REL::VariantID CreateClothFor3d{ 1322043, 2278338 };
inline constexpr REL::VariantID ClothSetWorld{ 19064, 2278307 };
// BSClothExtraData::SetTargetLODLevel(int): 1 simulated, 0 following the skeleton; ProcessLists::UpdateClothLOD alone calls it.
// OG 0x1DA79F0, NG 0x1786850, AE 1.11.240 0x18A1B20; same body.
inline constexpr REL::VariantID ClothSetTargetLod{ 26753, 2278313 };
// AIProcess::RefreshClothExtraDataCache(const Actor&). OG 0xE78FB0, AE 0xD3B420.
inline constexpr REL::VariantID RefreshClothCache{ 340568, 2232486 };
// PowerArmor::IsExitLocationClear(const Actor&, TESObjectREFR**) and the bhkNPCollisionObject::IsBodyKeyframed() it asks of the
// body the actor stands on. OG 0x9CCB90 / 0x1D80E10, NG 0x935BF0 / 0x17667B0, AE 1.11.240 0x989690 / 0x1881A80.
inline constexpr REL::VariantID PowerArmorIsExitLocationClear{ 1414982, 2219439 };
inline constexpr REL::VariantID IsBodyKeyframed{ 1277107, 2277960 };
// TESObjectDOOR::AutoDoorCallback(NiAVObject* door, std::uint32_t threshold, bool entered): the player crossed one of an
// automatic load door's two distances, 0 its name and 1 its teleport. OG 0x33DFC0, NG 0x417E30, AE 1.11.240 0x46BF80; same body.
inline constexpr REL::VariantID AutoDoorCallback{ 797145, 2198702 };
// PlayerCharacter::CheckInBorderRegion(bool* close) const: whether the player is inside the world's border, and whether
// they are about to leave it. OG 0xEB0450, NG 0xCE7370, AE 1.11.240 0xD6D3B0; same body.
inline constexpr REL::VariantID CheckInBorderRegion{ 73143, 2233055 };
// PlayerCharacter::ReturnToLastKnownGoodPosition(bool queue): back to the last place inside the border, at once or, after a
// loading screen or a change of cell, through a loading screen of its own. OG 0xEA0740, NG 0xCD69C0, AE 1.11.240 0xD5C9E0.
inline constexpr REL::VariantID ReturnToLastKnownGoodPosition{ 441922, 2232943 };
}
