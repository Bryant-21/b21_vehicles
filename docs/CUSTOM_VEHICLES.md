# Vehicle reference

If you are new to this, start with [Make your own vehicle](adding-vehicles.md). It takes you from nothing to a driving
car. This page is the full reference: every model part and every catalog field.

To add an APC or another compatible vehicle to the encounter, see [Gunner Plaza spawns](GUNNER_PLAZA.md).

Fusion Vehicles can drive any model that follows a few rules. You need three things, all in your own mod:

1. **A model** (NIF) laid out the way the plugin expects: the nose along +Y, a chassis collision body on the root,
   and a node for each wheel and other moving part.
2. **A furniture record** (FURN) in your own plugin that uses that model. To the game, every vehicle is a chair.
3. **A catalog** (a JSON file) in `Data/F4SE/Plugins/B21_Vehicles/` that says which FURN is a vehicle and how it
   drives.

You write no scripts and no DLL. The players need Fusion Vehicles, Fusion Framework and F4SE, as for the shipped
vehicles.

The shipped vehicles are working examples of everything below. Their catalogs are installed at
`Data/F4SE/Plugins/B21_Vehicles/*.json` (Coupe, Motorcycle, APC, Tank and so on), and their models are in
`B21_Vehicles - Main.ba2` under `Meshes/B21_Vehicles/`.

## Units and axes

- The model uses game units. About 70 game units make one metre (one unit is 0.0142875 m).
- The catalog's physics uses metres, kilograms and seconds. Engine speeds are in RPM. Keys ending in `_deg`
  are degrees, and keys ending in `_kmh` are km/h. Positions in the catalog (lamps, steering-wheel hands, the
  first-person eye) are game units, in the model's frame.
- The model's frame is the vehicle's frame: +X to the right, +Y forward (the nose), +Z up. A model built
  facing another way drives sideways or backwards.

## 1. The model

### What the plugin looks for

| Part | Where | Required | What the plugin does with it |
|---|---|---|---|
| Root node | the top of the NIF, with no rotation and scale 1 | yes | its axes are the vehicle's axes |
| `BSXFlags` named `BSX` | under the root, `Integer Data` 706 | yes | 706 is Havok, Dynamic, Articulated and External Emit, the value every shipped model uses |
| Chassis collision | a `bhkNPCollisionObject` on the root, holding a `bhkPhysicsSystem` with one body | yes | becomes the vehicle's physics body (the plugin gives it the catalog's mass) |
| Wheel nodes | an `NiNode` per wheel, at the wheel's hub, with that wheel's mesh under it | yes, 2 to 16 | where the physics wheels go; the plugin spins and steers these nodes |
| Body shapes | under the root (or under the lean node) | yes | what you see |
| Steering node | an `NiNode` directly under the root (or under the lean node), at the steering wheel's or handlebar's centre | no | turns as you steer; the driver's hands hold it |
| Lean node | an `NiNode` under the root, at the root's origin, with everything drawn under it | no, two-wheelers only | leans into turns, rider and all |
| `B21Veh_Lens` | an `NiNode` under the root (or under the steering node), with the headlamps' lens shapes under it | no | the lens shapes glow while the headlights are on |
| `B21Veh_BrakeLens` | an `NiNode` under the root (or under the lean node), with the tail lamps' lens shapes under it | no | the lens shapes glow red while the handbrake is held |
| Other parts | nodes named in the catalog: muzzles, a `TurretBase`, track wheels, lift arms, landing gear, suspension links | no | see [Other features](#other-features) |

The plugin finds every node by name anywhere under the root. The names are yours to choose, as long as the
catalog uses the same names. The shipped models use `WheelFL`, `WheelFR`, `WheelRL`, `WheelRR`,
`SteeringWheel` and `Lean`.

The shipped coupe's main parts (it also has suspension and tail-lamp nodes), as
`modkit nif inspect --path Coupe01.nif --block -1` shows them:

```
NiNode Coupe01                      root: no rotation, scale 1, origin on the ground
  BSXFlags BSX                      Integer Data 706
  bhkNPCollisionObject              the chassis body (layer ANIMSTATIC)
    bhkPhysicsSystem
  BSTriShape Coupe01:12 ...         body shapes, with their vanilla materials
  BSTriShape Coupe01:4              glass (an effect-shader material)
  BSTriShape Coupe01:11
  BSTriShape Coupe01:13 ...
  NiNode WheelFL                    at the front-left hub
    BSTriShape WheelFL:0            the wheel's mesh, centred on its node
  NiNode WheelFR
    BSTriShape WheelFR:3
  NiNode WheelRL
    BSTriShape WheelRL:1
  NiNode WheelRR
    BSTriShape WheelRR:2
  NiNode SteeringWheel              at the rim's centre, on the steering column
    BSTriShape SteeringWheel:6
  NiNode B21Veh_Lens                the headlamps' lenses
    BSTriShape B21Veh_Lens:4
```

### Origin and orientation

- Point the nose along +Y, with +Z up.
- Put the origin on the ground, under the middle of the vehicle. The game places the vehicle by its origin, and
  the plugin treats the origin as the bottom of the hull for water: splashes, and flooding when no `flood_depth`
  is set.
- Bake every turn and offset into the vertices, so the root has no rotation and a scale of 1.

### The chassis collision

The plugin drives the collision body on the root.

- It must be one body, made of one or more convex hulls fitted to the body shapes. (A moving part may have a keyframed body of its own on its node, as the Megaloader's forks do: the engine keeps it on the node.)
- Leave the wheels out of it. The body has to clear the ground with the car on its wheels. If the hull reaches
  the ground, the car rests on its body, its wheels carry no weight, and the pedal does nothing.
- Leave out anything that hangs low between the wheels: a frame, a belly pan, side pods. The shipped road vehicles
  drop everything below their axle height, so the belly clears a rock the tyres can climb and the low bodywork
  clips through it instead; the tank drops its tracks.
- Give it a motion. Use layer `ANIMSTATIC`, which gives a keyframed body with a motion, as the shipped models
  do; the plugin then sets the mass from the catalog. A body without a motion, such as a `STATIC`-layer one,
  can't be driven, and the log says the chassis body has no dynamic motion.

NifSkope and Outfit Studio can't build FO4 Havok collision. Either start from one of our NIFs, which have it, or use
`modkit` (free: [download](https://github.com/Bryant-21/modkit21/releases)); see step 7 of
[Build it by hand](#2-build-it-by-hand).

### Wheels

- Each wheel is its own shape under its own node. The node sits at the wheel's hub centre, and the shape is
  centred on the node.
- The plugin spins the node about the vehicle's X axis through the node's origin, and steers it about Z. A wheel
  whose mesh is off its node's centre wobbles.
- The node's rotation can be anything; keeping it the same as the root's is simplest.
- Where the wheel node sits in the model is where the physics wheel rests. Set `suspension_sag` in the catalog if
  the model shows the car standing on compressed springs (see [Wheels](#wheels-1)).
- A wheel can hang under the steering node, as the motorcycle's front wheel hangs under its fork. It then turns
  with the fork, not on its own.

### Steering wheel or handlebars

- Use one node directly under the root (on a two-wheeler, under the lean node), its origin at the centre of what
  turns: the rim's centre on the steering column, or the fork's head.
- The mesh under it must turn about that point. If the pivot is off, the wheel swings round the dashboard instead
  of turning in place.
- The catalog's `rider.steering.axis` gives the axis it turns about.

### Two-wheelers: the lean node

- Add a node under the root, at the root's origin, and hang everything drawn under it: the body, the steering
  node and the wheel nodes.
- Leave the collision on the root. The physics body stays upright; only the drawn bike and its rider lean.

### Headlamp lenses

- Put the shapes that should glow under a node named `B21Veh_Lens`: the glass, or the bulb and reflector behind
  it.
- They must use a lighting-shader material (a `.bgsm`, `BSLightingShaderProperty`). While the lights are on, the
  plugin turns up those shapes' own emissive colour on that one vehicle; your material files stay unchanged.
- Shapes with an effect-shader material (a `.bgem`, as most vehicle glass has) are not lit. With clear `.bgem`
  glass in front, light the bulb or reflector behind it instead.
- Vanilla cars are one fused mesh, so cut the lens triangles out into their own shape and keep its material.
- List each lens's middle in the catalog's `fx.lamps.at`; the headlight beam starts at their average.
- Tail lamps work the same way under `B21Veh_BrakeLens`, lit red while the handbrake is held (Space / RB); they need
  no catalog entry.

## 2. Build it by hand

Here are the steps the shipped models were built with, done by hand. Work on a copy of the model, saved
under your own folder. Never edit or replace a vanilla file in place.

1. Copy the model to `Meshes/<YourMod>/<YourVehicle>.nif`.
2. Remove what the drivable copy can't use: destruction stages (`BSDamageStage`, `BSBlastNode` and what is
   under them) and the model's own collision. In NifSkope, right-click a block and choose Block > Remove Branch.
   The collision is also replaced in step 7.
3. Turn the nose to +Y and set the origin on the ground, then bake the transform into the vertices.
   - Blender: rotate the objects, then apply the rotation (Ctrl+A).
   - A NIF whose shapes you turned in NifSkope: `modkit nif process apply-transform <in.nif> --output <out.nif>`
     moves the turn into the vertices.
   - Vanilla vehicle shapes are often `BSMeshLODTriShape`, which keeps its triangles in per-LOD runs. Before
     cutting triangles out of one, make it a plain `BSTriShape` with
     `modkit nif process convert-block-type <nif> --from BSMeshLODTriShape --to BSTriShape --in-place`. Otherwise
     parts of it can disappear.
4. Split the moving parts out of the body: each wheel, the steering wheel, and anything else that moves.
   - Outfit Studio: mask the part's vertices, then use Separate Vertices to move them to a new shape.
   - Blender: in Edit Mode, select the part (L selects a connected piece), then P > Selection.
   - Check that every triangle of the part left the body. Left-over vertices also stretch the collision fit
     (step 7) down to the ground.
5. Add a node for each part, named as the catalog will name it, at the part's pivot: the hub for a wheel, the
   rim's centre for a steering wheel. Then move the part's shape under its node and give the shape the opposite
   translation, so nothing moves on screen. The part now turns about its pivot.
   - NifSkope: right-click the root and choose Node > Attach Node, set the node's Translation, and reparent the
     shape by editing the parents' `Children` lists.
   - Blender: parent each part to an empty with the node's name (a NIF exporter such as PyNifly writes it as an
     `NiNode`).
6. Set the `BSX` block's `Integer Data` to 706. Add a `BSXFlags` block named `BSX` under the root if the
   model has none.
7. Fit the chassis collision with modkit:

   ```
   modkit nif open Meshes/MyMod/MyCar.nif
   modkit nif inspect --session <session id> --block -1
   modkit nif collision <session id> --node 0 --shape-type convex_fit --source-blocks <body shape ids> --layer ANIMSTATIC --replace
   modkit nif save <session id>
   modkit nif close <session id>
   ```

   - `open` prints the session id. `inspect` lists every block with its id: pass the body shapes' ids, never
     the wheels'.
   - The fit adds Havok's convex radius, about 3.5 units, all round.
   - To leave out low parts, duplicate the body shape, delete everything below the floor height from the copy,
     fit the collision to the copy alone, then delete the copy. The collision keeps its shape.
8. Cut the headlamp lenses (optional): move the lens triangles into a shape of their own, under a node named
   `B21Veh_Lens`.
9. Check the result ([Check your work](#6-check-your-work)).

### Measuring a model

This needs the mod's source code: the `tools` folder isn't in the download. Without it, read positions off the model in
Blender or NifSkope.

The shipped models are cut from the vanilla ones by `tools/make_model.py`, from an entry in its `SPECS`. To fill in
an entry, and the catalog, measure the model with `tools/measure_model.py` (it needs `modkit` on PATH):

```
uv run python tools/measure_model.py <command> <model> ...
```

`<model>` is a NIF path or a `SPECS` name. A name reads that entry's vanilla source from `--extracted` (the
extracted FO4 files), turned and raised as `make_model.py` turns and raises it, so the numbers go straight into
`SPECS`. To read a NIF path in that frame, pass `--yaw` (and `--raise`). Every number is in game units, in the
vehicle's frame (+Y forward).

1. Find the parts.
   - `tree <model>` prints the node tree with each shape's bounds.
   - `pieces <model> --min 50` lists each shape's separate mesh pieces. `make_model.py` cuts whole pieces.
   - `pieces <model> --near x y z 10 --axis` lists the pieces round a point with their main axis, for rods and arms.
2. Wheels. Draw a box round one wheel from the `pieces` bounds, then run `rim <model> x0 x1 y0 y1 z0 z1`.
   - The `hub` is the wheel's centre (`SPECS` `wheels`).
   - `outer radius` and `ring width` are its size (`wheel_radius`, `wheel_width`). The catalog's `radius` and
     `width` are these in metres (times 0.0142875).
3. Steering wheel. Run `rim` on a box round it.
   - The `hub` is the rim's centre: the node's origin, and the `centre` of the `SPECS` `boxes` entry.
   - The `axis` runs forward along the column (`rider.steering.axis`).
   - `left_hand` and `right_hand` are the hands on the rim (`rider.steering`).
   - If the rim is fused to the dashboard, add `--vertices`: it then uses every vertex in the box, not whole
     pieces.
4. Roof. `roof <model> x y z` casts up from z (under the roof, over the seated driver's head at x, y) on a
   small grid. The lowest hit is `rider.roof`. Cast down with `floor` inside the footwell for `rider.floor`.
   A cast over the cushion finds the seat height. A cast from above the car finds the roof.
5. Lenses. `lens <model> x z` lists the forward-facing triangles round a headlamp's axis (through x, z), by
   depth. The frontmost band is the lens' face: its y and its radius go into `SPECS` `lenses` (`at`, `radius`) and
   the catalog's `fx.lamps.at`.
6. Check a spec before cutting. `classify <name> [part ...]` lists the pieces each part would take (`TAKE`),
   and the pieces it holds only partly, which stay on the body. For those, widen the part's box, or list the part
   in `split`. For an FO76 spec, pass `--extracted` set to the converted meshes, and name the spec as
   `fo76_vehicles.json#GolfCart`.
7. Check the built model. After `make_model.py <name>`:
   - `nodes catalog/<Name>.json <built NIF>` checks that every node the catalog names is in the model.
   - `hull <built NIF>` prints the collision's bounds. Its floor should clear the ground under the tyres.
   - `compare <old NIF> <new NIF>` lists what a re-cut changed.

For a part fused into one piece with the body, use `box <model> x0 x1 y0 y1 z0 z1`. It counts the vertices in the
box; `--slice y` bands them along an axis, and `--list` prints each vertex with its UV.

## 3. The furniture record (FURN)

Make one FURN per vehicle, in your own plugin. The easiest start is a copy of the vanilla single-seat chair
`NpcChairAirplaneSit01` (`Fallout4.esm`, `149E92`). In the Creation Kit, duplicate it; in xEdit, copy it as a new
record into your plugin. Then set:

| Field | Value |
|---|---|
| EditorID | your own, with your mod's prefix |
| Name (FULL) | what the player sees |
| Model (MODL) | your model's path under `Meshes`, e.g. `MyMod\MyCar.nif` |
| Object Bounds | the model's extents, in game units |
| Keywords | keep the chair's two: `AnimFurnChairSitAnims` (`Fallout4.esm` `030BB2`) and `AnimFurnAllowEating` (`144A65`) |
| Active markers | one: marker 0 (`InteractionPoint0`) |
| Marker 0 offset | the driver's seat, in the model's frame (X right, Y forward, Z up) |
| Marker 0 rotation | 0, facing the nose |
| Marker 0 entry points | all (front, rear, left, right), as the chair has |
| Workbench | none |

- Marker 0 is always the driver's seat. It is where the seated actor is placed, as for any chair. Find the
  height by trying it in game. For example, the coupe's marker is at X -33.9, Y -4.0, Z 18, and the motorcycle's
  at X 0, Y -18, Z 30.
- The plugin does the rest at load:
  - it lets anyone sit in marker 0;
  - it adds `FurnitureCantWait`, so there is no Wait menu at the wheel;
  - it changes the prompt from "Sit" to "Drive";
  - it gives the vehicle health from the catalog.
- Don't attach a script to the FURN.

## 4. The catalog

### Where it goes and how it is read

Put a `.json` file in `Data/F4SE/Plugins/B21_Vehicles/`.

- Name it after your mod, e.g. `MyMod.json`. A file with the same name as one of ours (`Coupe.json` ...)
  replaces it.
- When the game's data has loaded, the plugin reads every `.json` file in that folder and merges them.
- It reads the folder from disk, so the catalog must be a loose file: a catalog inside a BA2 is never read.
- Each vehicle is keyed by its FURN: `"<plugin file>|<object ID>"`.
  - The plugin file is its name with the extension, e.g. `MyMod.esp`.
  - The object ID is six hex digits: the FormID without the load-order digits. FormID `0A000801` in a regular
    plugin, or `FE00A801` in a light one, becomes `MyMod.esp|000801`.
- A key that two catalogs both list is used only once, and which entry wins is not defined. Don't list another
  mod's vehicles.
- To add paint jobs to another mod's vehicle, list them in a top-level `paints` object instead, keyed by that
  vehicle's FURN: `{ "version": 1, "paints": { "B21_Vehicles.esp|000812": [{ "name": "Red" }, { "name": "Green",
  "swap": "MyMod.esp|000900" }] } }`. They follow the vehicle's own paints at the garage, whichever file is read
  first. An entry with no `swap` (the model's own look) is used only when the vehicle has no paints yet, so list
  it first for a vehicle that has none, as the shipped tractor.
- Unknown keys are ignored.
- A vehicle with a malformed required part is skipped. The log names the file and counts it (see
  [Check your work](#6-check-your-work)).
- A malformed optional field only leaves that feature off.

### A minimal catalog

This is enough to drive. Everything else falls back to defaults: a 5-speed automatic, a 130 km/h top speed,
1000 health, the vanilla car explosion and a fusion core for fuel. The springs are stiff and the model's pose is taken as
fully extended, so set `suspension` for a real car, as the [guide's catalog](adding-vehicles.md#3-write-the-json-file) does.

```json
{
  "version": 1,
  "vehicles": {
    "MyMod.esp|000800": {
      "editor_id": "MyMod_Buggy",
      "wheels": [
        { "node": "WheelFL", "axle": 0, "steers": true },
        { "node": "WheelFR", "axle": 0, "steers": true },
        { "node": "WheelRL", "axle": 1, "handbrake": true },
        { "node": "WheelRR", "axle": 1, "handbrake": true }
      ],
      "physics": {
        "chassis": { "mass": 1200.0 },
        "wheel": { "radius": 0.4, "width": 0.25 }
      }
    }
  }
}
```

Set `physics.wheel.radius` and `width` to your wheels' size in metres: game units × 0.0142875. A 28-unit wheel
radius is 0.4 m.

### A fuller catalog

This is the shipped coupe's catalog with its key and name changed. It adds the driver's pose on the steering wheel, a
first-person eye, headlights, sounds and tuned physics.

```json
{
  "version": 1,
  "vehicles": {
    "MyMod.esp|000801": {
      "editor_id": "MyMod_Coupe",
      "health": 800, "explosion": "Fallout4.esm|023D3B", "fuel_rate": 1.0,
      "first_person_eye": [0.0, 5.0, 0.0],
      "wheels": [
        { "node": "WheelFL", "axle": 0, "steers": true, "suspension_sag": 0.12 },
        { "node": "WheelFR", "axle": 0, "steers": true, "suspension_sag": 0.12 },
        { "node": "WheelRL", "axle": 1, "handbrake": true, "suspension_sag": 0.08 },
        { "node": "WheelRR", "axle": 1, "handbrake": true, "suspension_sag": 0.08 }
      ],
      "rider": { "roof": 117.5,
        "steering": { "node": "SteeringWheel", "axis": [0.0, 0.667, -0.745], "turn_deg": 80.0,
                      "left_hand": [-12.0, 4.8, 5.0], "right_hand": [12.0, 4.8, 5.0] },
        "lean_deg_per_g": 10.0
      },
      "fx": { "headlight": "Fallout4.esm|22B18F", "lamps": { "at": [[-76.75, 199.35, 39.0], [76.75, 199.35, 39.0]] } },
      "sounds": {
        "headlight_on": { "start_sndr": "Fallout4.esm|0481C0" },
        "headlight_off": { "start_sndr": "Fallout4.esm|0481C1" },
        "horn": { "start_sndr": "B21_Vehicles.esp|000833" },
        "motor": { "start_sndr": "Fallout4.esm|116872", "stop_sndr": "Fallout4.esm|116873", "rtpc": "rpm" }
      },
      "physics": {
        "chassis": { "mass": 1500.0, "torque_roll_factor": 0.3 },
        "driver_input": { "steer_seconds": 0.25 },
        "steering": { "max_steering_angle_deg": 30.0, "max_speed_full_steering_angle_kmh": 30.0, "shown_steering_angle_deg": 16.0 },
        "engine": { "max_torque": 120.0 },
        "transmission": { "top_speed_kmh": 110.0 },
        "wheel": { "radius": 0.4, "width": 0.29, "mass": 20.0, "friction": 1.2 },
        "suspension": { "suspension_length": 0.25, "suspension_strength": 35.0, "damping_compression": 3.0, "damping_relaxation": 1.75 }
      }
    }
  }
}
```

Forms in the catalog are `"<plugin>|<object ID>"` too.

- They are looked up when the game loads; they are not plugin masters. You can use vanilla forms, as above, and
  Fusion Vehicles' own forms, such as the horns `B21_Vehicles.esp|000830` to `00083D`, the back-up alarms `000841`
  (big rig) and `000842` (construction), the lift `000843` (loop) and `000844` (stop), and the propeller engine
  `000845` (start), `000846` (idle), `000847` / `000848` (flight), `000849` (wind-down), without adding a master.
- A form that isn't loaded is logged and left out.

### Field reference

Every field is optional except `wheels` (and an airship has none).

#### The vehicle

| Field | Default | Meaning |
|---|---|---|
| `editor_id` | none | a name for the log |
| `health` | 1000 | hit points (at least 1) |
| `explosion` | `Fallout4.esm\|023D3B` (the car nuke) | the EXPL it goes off with at 0 health. The motorcycle uses the smaller `Fallout4.esm\|248435` |
| `fuel` | true | `false` runs on nothing (the bicycle) |
| `fuel_rate` | 1.0 | tanks or fusion cores used per half hour at full throttle (1 is a car) |
| `fuel_type` | `"fusion_core"` | `"coolant"` or `"oil"` to run on the player's Coolant or Oil instead: a tank of 10 that fills when you get in and when it runs dry; a full tank lasts as long as a core at the same `fuel_rate`. Or an item's `"Plugin|ID"`: it runs on that item, one a full tank, taken when you get in with the tank dry and when it runs dry (the HUD and messages use the item's name) |
| `enclosed` | false | true for a vehicle whose seats are roofed and walled in (a car, a van, a cab, a cockpit): a seated rider is spared a share of the rads they take (`fShelterRadiation`, half by default), and with Nuclear Winter loaded it counts as shelter |
| `pedal_fallback` | none | `{ "max_torque": 3.3, "top_speed_kmh": 25.0 }`: with its fuel spent the rider pedals it, with this torque (through the engine's gearing) and top speed, silent and burning nothing. Give it `rider.pedals` too (the Scout 77) |
| `trunk` | none | the weight its trunk holds (R on foot, Trunk), e.g. 100 for a car |
| `paints` | none | the garage's paint jobs, its own first: `[{ "name": "Blue", "swap": "Fallout4.esm\|0A8488" }, ...]`, each an MSWP for your model (vanilla's or your own plugin's), or no `swap` for the model's own look. A paint's `vehicle_name` is what a vehicle wearing it is called, unless the player renames it. A FURN with a MODS lists that swap first, and a vehicle with a `turret` gives its own look as a swap too (to copies of its materials: a swap to the same name does nothing), since going back to the own look reloads its 3D. A trailer takes its own |
| `first_person` | true | false for a vehicle you can't see out of: it drives from the chase view only, and activating it seats you at once |
| `hide_driver` | the opposite of `first_person` | hides the driver's body while seated |
| `first_person_eye` | none | moves the first-person camera from the engine's spot above the seat marker, game units: to the seated driver's head, about 14 ahead of the shoulders the arms reach the steering from (the coupe: `[0, 5, 0]`). Further back, the view sits in the seat back and looking down shows the arms' open shoulder ends |
| `chase_distance` | 650 | game units from the driver to the chase camera |
| `lean_node` | none | the two-wheeler's lean node |
| `buildable` | true | false: no build terminal lists it, so it has to be spawned or placed |
| `spaceship` | false | true: only the Spaceship Terminal (`B21_VehiclesStarfield.esp`) builds and recalls it, on open ground up to 9000 units away |
| `one` | false | true: the player may own only one; the terminal says "You already have one." while theirs is not wrecked |
| `flood_depth` | half the vehicle's height (its bounds' top) | game units of water above the origin that flood the vehicle: where its engine takes in air |
| `wheels` | **required** | 2 to 16 entries, [below](#wheels-1) |
| `wheel_collide` | the `bRayCastWheels` setting (off: `"linearcast"`) | `"raycast"`: each wheel feels the ground with one ray down from its hub, so rock faces and kerb edges never push it back and it rises only once the hub is over them (Starfield's REV-8). `"linearcast"`: the whole tyre is swept down, so it rides up a kerb with its front. Any other value drops the vehicle |
| `rider` | none | the driver's pose; without it the driver keeps the stock sitting animation |
| `fx` | none | headlights, [below](#headlights-fx) |
| `sounds` | none | [below](#sounds) |
| `physics` | a default car | [below](#physics) |
| `seats` | none | companions' seats: `[{ "offset": [x, y, z] }, { "offset": [x, y, z] }, ...]`, the driver's and then one for each companion, filled in order. A companion goes where their offset is relative to the first (metres, the vehicle's axes); the driver stays at the FURN's marker. `"stand": true` on one is a deck or cabin floor, where they stand instead of sitting. `"faces_back": true` turns the seat to look out behind, `"facing_deg"` any way (degrees right of ahead: -90 faces left); a converted Starfield seat gives `"rotation_z"` in radians instead. `"dog": [x, y, z]` keeps the seat for a dog that comes along and is where the dog's origin goes (the model's frame, game units). `"tiller": { "node", "grip", "grip_radius", "deg" }` on a boat's seat has the companion there steer with a rudder: `node` hangs under the NIF root with its origin on the pivot and turns about its Z at most `deg` either way, `grip` is where the right hand holds it (the node's frame, game units); sit them to port of it. See `Coupe.json`, `FairwayCart.json` and `Rowboat.json` |
| `back` | false | true: companions without a seat ride too, out of sight (a van's cargo space). See `Van.json` |
| `armor` | 1 (0.25 with a `lean_node`) | the share of its riders' damage the vehicle takes, 0 to 1 |
| `resist` | `{"ballistic": 0.05, "energy": 0.05, "explosive": 0, "fire": 0, "radiation": 0.25}` | with `bDamageResistances` on (off by default), the share of each kind of hit it stops, -1 to 1 (under 0 it takes more); a key left out keeps its default. `"always": true` applies them with `bDamageResistances` off too (a heavy tank whose armor must hold for every player: `{"always": true, "ballistic": 1, "radiation": 1, "energy": 0, "explosive": 0}` stops bullets, melee and the Gamma Gun, while blasts and energy weapons still hurt it). Ballistic is every physical hit (bullets, melee), explosive a blast's physical damage, energy also electrical; cryo and poison are not resisted. Armor mods stack on top. Tanks: `Tank.json`, military: `APC.json` |
| `shield` | none | a ship's shield, which takes the hits before its health: `{"strength": 1500, "delay": 6, "recharge_seconds": 12}`. It starts to come back `delay` seconds after the last hit (default 6) and is full `recharge_seconds` later (default 12). The HUD shows it in the boost meter's place. Crashes, hard landings and burning go past it |
| `ballistics` | none | an armor model that decides which shots get through, [below](#armor-ballistics). Without it every hit costs health, as always |
| `ram_damage` | 1 | multiplies what it does to people it runs over (spikes: `RaiderMonowheel.json` has 4) |
| `hop_height` | 0.3; 0.8 with `lean_node` | metres the hop lifts the front wheels, or with `lean_node` (two-wheelers) the whole vehicle; 0 for none |
| `reorient` | `{ "strength": 10, "damping": 4 }` | how hard the roll-over assist pushes it back upright |
| `repair` | a car's, scaled by `health` | the scrap a full repair takes: `{ "steel", "rubber", "oil", "gears", "screws", "circuitry" }` |
| `vats` | the defaults | parts a shot can take off, beside the wheels, rotors and wings every vehicle has (only with `bVehiclePartDamage` on): `[{ "node", "kind": "body", "wheel", "wing" or "rotor", "health": share of the vehicle's, "with": [nodes that go with it], "explosion": an EXPL }]`. A part with its own collision body is hit where that is. `[]` in a mod's `set` leaves the defaults alone |
| `wreck` | none (its own model, charred) | a form whose model it becomes when destroyed, such as a STAT. A list gives each vehicle one of them; all but the first must be MSTTs no one places |
| `hulks` | none | wrecks in the world, as base forms (`["Plugin.ext\|ObjectID", ...]`), that can be restored into this vehicle and looted |
| `kept_wrecks` | none | placed wrecks of those bases, as references (`["Plugin.ext\|ObjectID", ...]`), that stay wrecks: a quest's, or one in a room too small |
| `restore_items` | none | items a restore takes besides its scrap: `{ "<form>": count }` |
| `wreck_loot` | `B21_Vehicles.esp\|000940` | the CONT a searched hulk holds |
| `skid` | tyre marks on, as wide as the wheels' `width` (link prints with `tracks`) | `{ "marks": false }` for none, `"width"` in game units |
| `weapons`, `turret` | none | [below](#weapons-and-turrets) |
| `interior` | none | a cell you can walk into, [below](#a-walk-in-interior-interior). A malformed one drops the vehicle |
| `gunners` | none | guns humanlike companions man when you get in, one each. `yaw_node` (+Y out of the door) and `tilt_node` under it turn onto enemies; `facing_deg` is the door's way, right of the nose; `left_grip` / `right_grip` are in the tilt node's frame; `floor` is the cabin floor's height. The rest is a weapon's, with one muzzle. `"player": true` (default false): the player may take it too, [below](#a-gun-the-player-can-take). See `Gunship.json` |

#### A gun the player can take

`"player": true` on a `gunners` entry lets the driver switch to that gun and back without getting out: **G**, or the
gamepad's **Back** held for half a second. With several such guns the key goes through them in the list's order, then back
to the driver's seat. A gun with no `player` stays the companions'.

```json
"gunners": [
  { "weapon": "Fallout4.esm|064B87", "muzzles": ["MyGunMuzzle"], "yaw_node": "MyGunYaw", "tilt_node": "MyGunTilt", "barrel_node": "MyGunBarrel",
    "facing_deg": 0.0, "aim": { "yaw_deg": 90.0, "pitch_deg": [-15.0, 40.0] }, "shots_per_charge": 60, "recharge_seconds": 4.0,
    "left_grip": [-10, -35, 25], "right_grip": [10, -35, 25], "stand": 22.0, "floor": 80.0, "player": true }
]
```

- The player stands at the gun as a companion does: feet on `floor`, `stand` behind the grips, a hand on each. Leave room for
  someone standing up, about 125 units over `floor`; the first-person eye is 104 over it.
- It follows the player's look within `aim`, fires with the fire key and uses the entry's own sound and rate. With an `ammo`
  it loads from the player's rounds, as the vehicle's own guns do; without one it recharges.
- A companion assigned to a gun takes the controls and holds the current course. Changing stations keeps the original speed,
  heading and climb or descent. Losing the driver returns the player to the controls.
- Without a companion a ground vehicle brakes, a boat coasts, a rotorcraft hovers and an airship stops. A solo pilot must
  land and stop a plane before switching. A `mech` ignores the key.
- It works the same in a vehicle mod's `gunners`. Shot off or taken off, the gun puts the player back in the driver's seat.

#### Wheels

`wheels` is a list. Every entry needs `node` and `axle`, and both axle 0 and axle 1 must be used: Havok's
vehicle has exactly two axles.

| Field | Default | Meaning |
|---|---|---|
| `node` | **required** | the wheel's node in the model |
| `axle` | **required** | 0 or 1, normally 0 front and 1 rear |
| `steers` | false | turns with the steering |
| `counter_steers` | false | turns the other way, for a rear-steered wheel (the forklift's) |
| `steer_ratio` | 1 with `steers`, -1 with `counter_steers`, else 0 | the tangent of its steering angle as a share of the steering one's, for wheels between the ends that turn about the same point (the tank's) |
| `handbrake` | false | locked by the handbrake key, and while the vehicle stands with no pedal pressed |
| `torque_ratio` | equal share | this wheel's share of the engine's torque. Rear-wheel drive is 0 front, 0.5 each rear. Below 30 km/h every driven wheel takes an equal share, back to these by 40 (for hills) |
| `driven` | true | false: never driven, whatever the player picks (the APC's middle axle, the shop vac's hidden skid). Implies `torque_ratio` 0 |
| `track_offset` | 0 | metres to the right of its node. Two entries on one node, at -0.35 and 0.35, hold a two-wheeler up (the motorcycle) |
| `suspension_sag` | 0 | metres the springs are already compressed in the pose the model shows, which is also how far the wheel drops below that pose when nothing is under it. 0 for wheels modelled hanging; cars use about 0.1 (the coupe 0.12 front and 0.08 rear). For the body to rest where the model shows it, the wheels' `suspension_strength` x `suspension_sag` should add up to about 14.8 (what a kg weighs on them); otherwise it settles lower or higher when the car first moves |
| `arch_rise` | 0.02 | metres the wheel may rise over the pose the model shows before its bump stop; more when nothing stands over the wheel (`VintageTank.json` 0.06) |
| any `wheel`, `suspension` or `brake` key from [physics](#physics) | the physics group's value | overrides it for this wheel, e.g. a bigger `radius` on the tractor's rear wheels |

#### Driver's pose (`rider`)

| Field | Default | Meaning |
|---|---|---|
| `roof` | none (open) | the height of the roof's underside over the seat (game units): the driver's head ducks under it |
| `floor` | none | Z of the cabin floor in the model's frame, in game units. Low boots lift and slide forward as the knees bend. Applies to the driver and seated passengers. |
| `footpeg_model` | none | For a bike missing its pegs, a NIF path under Meshes. `B21Veh_Footpegs` attaches at the origin of the lean node or, on a fixed frame, the chassis root. See `nv_Motorcycle.json`. |
| `footrest.left`, `footrest.right` | none | A pair of sole positions for the driver, each `[x, y, z]` in the model's frame in game units. Use these for car pedals or a stretched driving position. |
| `lean_deg_per_g` | 10 | the driver leans this many degrees per g of acceleration: positive away from a turn's centre (a car seat), negative into it (a motorbike); forward under braking either way |
| `looseness` | 0.25 | how loosely the driver rides, 0 to 1: the upper body lags speeding up, braking and turns, leans past and settles back, and bounces over bumps, while the hands stay on the steering and the feet on `feet`. 0 is stiff; the motorcycle and dirt bike use 0.7. Third person only; `[Vehicles] fRiderLooseness` scales it |
| `arm_reach` | 0.95 | how straight the first-person arms are, 0.8 to 0.99 (the bikes 0.98) |
| `steering.node` | none | the steering node; the hands hold it as it turns |
| `steering.axis` | `[0, 1, 0]` | the axis it turns about, pointing away from the driver (down the steering column) |
| `steering.turn_deg` | 80 | how far it turns at full lock |
| `steering.left_hand`, `right_hand` | none | the middle of what each hand holds, game units from the node's centre |
| `steering.left_grip`, `right_grip` | along the rim | the direction the held bar runs under each hand, index finger to little finger (handlebars) |
| `steering.grip_radius` | 1.2 | the held bar's radius, game units |
| `feet.left`, `feet.right` | none (the sit animation's feet) | the middle of each footpeg or footboard, `[x, y, z]` in the model's frame, game units (as `fx.lamps.at`). In third person the driver's legs bend to put the ball of each foot on it. Give both or neither. Measure them from the mesh: the Motorcycle's are the footpads on its frame rails, `[-28.3, 3.9, 31.7]` and `[28.3, 3.9, 31.7]` |
| `corner_leg_deg` | 0 | On a two-wheeler with `feet`, the lean angle in degrees that starts the dirt bike pose. The rider reaches forward and down with the inside boot and keeps the upper body more upright. The dirt bike uses 20. Leave it at 0 for a road bike. |
| `wheelie_deg` | 0 | degrees a two-wheeler with a hop rears up about its rear wheel while the hop key is held and it moves, instead of hopping. Only the model rears. Only while `[Vehicles] devRiderStunts` is on; set by the garage's Wheelie Tune (`Shared/Stunts.json`) |
| `air_stand` | 0 | game units the rider stands up off the seat, leaning forward, while no wheel is down; the landing after a jump (0.22 s or more in the air) dips the rider into the knees. With `feet` and this set, backing up under 2.5 m/s walks the bike back on both boots, the rider looking back over the shoulder and the engine at idle. Third person only. Only while `[Vehicles] devRiderStunts` is on. The dirt bike uses 8 |
| `whip_deg` | 0 | degrees the drawn bike whips sideways (a yaw, with three quarters of it as roll) to the steering once it has been in the air 0.22 s, so a bump does not whip it. Only the model turns. Only while `[Vehicles] devRiderStunts` is on. The dirt bike uses 30 |
| `crash_g` | 0 | the seat's deceleration along the nose, in g, past which a head-on stop throws the rider off: over a third of a speed of 45 km/h or more gone in one physics step (horizontal speed, so a hard landing does not count). Rolling the chassis onto its back at 25 km/h or more throws the rider too. The crash does its damage, the rider lands where a downed rider would, knocked down, and the vehicle is stood up on clear ground nearby, as Reset vehicle does. Only while `[Vehicles] devRiderStunts` is on. The motorbikes and the dirt bike use 4 |

#### Low seats and footwells

Set the seat marker so the hips meet the cushion, then set `rider.roof` and `rider.floor` to the two inside
surfaces. Use the model's Z coordinates, even for zero or negative heights. Measure the top of the
footwell where the boots rest. The Sedan uses `"floor": 39.1` beside `"roof": 114.9` in its
`rider` object. This leaves the seat in place
and adjusts each leg separately after the driver ducks. For thick boots, raise the floor a little.

For a longer reach, add both targets to `rider`. In the Sedan the driver sits left of centre and +Y points forward.

```json
{
  "roof": 114.9,
  "floor": 39.1,
  "footrest": {
    "left":  [-57.4, 62, 39.1],
    "right": [-37.4, 62, 39.1]
  }
}
```

Set `"allow_power_armor": true` on a roomy passenger bench in `seats` to admit companions in power armor.
Use the floor under the hips for the seat origin and leave clearance behind the back for the frame.
The Military Transport Truck uses this on its six rear seats. The vehicle-level setting controls only the driver.

Put `footrest` on an individual passenger entry in `seats` to position their feet. The same entry can
override `floor` for a raised rear bench. Both fields use absolute model coordinates, even though
`seats[].offset` uses metres. A target below the floor stops at the floor. Dogmeat keeps his sitting
pose and moves up as a whole if his paws would hang through. Use `dog` to position him along the bench.
Set `dog_facing_deg` on that seat to turn only the dog. It defaults to the passenger's facing.
For example, `90` faces the dog toward the vehicle's right side.

The driver's `pedals` and motorcycle `feet` take priority over cabin settings. Pillion and standing
passengers keep their own poses. No extra NIF nodes are needed.

#### Headlights (`fx`)

| Field | Meaning |
|---|---|
| `fx.headlight` | the LIGH placed while the lights are on. The shipped vehicles use `Fallout4.esm\|22B18F`, the workshop spotlight's beam: 1024 units' reach, a 70 degree cone, no shadows. Without it the vehicle has no headlights and no R key |
| `fx.lamps.at` | the middle of each lens's face, `[[x, y, z], ...]` in game units. The beam starts at their average and dips to meet the road |
| `fx.exhaust`, `fx.exhausts` | engine smoke: an ARTO and the pipes it comes out of while the engine runs: a node of the model (blowing along its +Z), or `{ "at": [x, y, z], "along": [x, y, z] }`, the pipe's mouth in the model's frame and the way it blows. `B21_Vehicles.esp\|000DF4` is Fallout 4's own dirty exhaust smoke. See `Monowheel.json` |

The lens shapes under `B21Veh_Lens` light up with the beam.

#### Sounds

`sounds` maps an event to `{ "start_sndr": "<plugin>|<SNDR>", "stop_sndr": ... }`. Each entry is optional.

| Event | Played |
|---|---|
| `motor` | the engine loop while the engine has power (`stop_sndr` when it stops). Its pitch follows the engine's RPM; `"rtpc": "speed"` makes it follow the speed instead. `"pitch": [idle, full]` sets the pitch range (default `[0.8, 1.6]`; a recorded idle wants `1.0` at idle) |
| `idle` | a recorded engine's idle beside `motor`, its drive (the motorcycle's). The two cross equal-power by the rpm (the drive alone from a third of the way up its range) or the pedal (half each when it is pressed at idle), gliding, so no `throttle_db` on either |
| `flight`, `jet` | an aircraft's further engine loops beside `motor` (a propeller's flight note, a burner's roar), each as loud as the throttle with `"throttle_db": [idle, full]` |
| `engine_start` | once as the engine comes alive (getting in, a fresh fusion core); `motor`, `idle`, `flight`, `jet` and the tracks wait until it has ended, or with `"loops_after": <seconds>` until then, starting under the start's own decay |
| `tracks`, `tracks_slow` | a tracked vehicle's track loops beside `motor`, pitched and as loud as their `rtpc` says (the tank's: `"rtpc": "speed"`, silent standing) |
| `gear_change` | once as the gearbox changes up one gear with the pedal down, at 5 km/h or more, at most every 4 s and not within 2 s of a downshift (a kerb drops a gear and climbs straight back) |
| `horn` | once per press of H |
| `reverse` | a loop while the gearbox is in reverse and the vehicle backs up or S is held (a back-up alarm) |
| `lift` | a loop at the lift's arms while they move (`stop_sndr` as they stop) |
| `headlight_on`, `headlight_off` | when the lights are switched |
| `saws`, `saws_cutting` | loops while saw blades run, and while they cut someone. As for every loop, the chase view listens from about 2300 units away: a sound whose output model fades out sooner is silent there |
| `tire_front_left`, `tire_front_right`, `tire_rear_left`, `tire_rear_right` | a rolling loop while that wheel is on the ground above 3 km/h. They belong to the first four `wheels` entries, in order, whatever their names |

#### Physics

Every physics key is optional, and a missing one keeps the default car's value. Don't type the `|`: it lists
alternatives. `unit_inertia_yaw|roll|pitch` stands for three keys: `unit_inertia_yaw`, `unit_inertia_roll` and
`unit_inertia_pitch`.

| Group | Keys you will most likely set |
|---|---|
| `chassis` | `mass` (kg, default 1000), `torque_roll_factor` (lower rolls less in corners) |
| `driver_input` | `steer_seconds` (how quickly a steering key turns the wheels from centre to full lock, at least 0.15; the stick always takes 0.15), `auto_reverse` (S reverses after a stop, default true) |
| `steering` | `max_steering_angle_deg` (35), `max_speed_full_steering_angle_kmh` (70), `shown_steering_angle_deg` (how far the drawn wheels turn, when fenders allow less) |
| `engine` | `max_torque` (500), `min_rpm` (1000), `opt_rpm` (5500), `max_rpm` (7500) |
| `transmission` | `top_speed_kmh` (130), `gear_ratios` (default `[2.0, 1.5, 1.15, 0.9, 0.75]`), `reverse_gear_ratio` (0 = first gear's) |
| `wheel` | `radius` (0.4 m), `width` (0.2 m), `mass` (10 kg), `friction` (1.5) |
| `suspension` | `suspension_length` (0.35 m), `suspension_strength` (50), `damping_compression` (2), `damping_relaxation` (2), `suspension_sag` (0) |
| `brake` | `max_braking_torque` (1500) |

The full key list:

- `chassis`: `mass`, `gravity`, `unit_inertia_yaw|roll|pitch`, `torque_roll|pitch|yaw_factor`, `extra_torque_factor`, `friction_equalizer`, `normal_clipping_angle_cos`, `max_friction_solver_mass_ratio`, `max_velocity_for_positional_friction`
- `driver_input`: `slope_change_point_x`, `initial_slope`, `dead_zone`, `auto_reverse`, `steer_seconds`
- `steering`: `max_steering_angle_deg`, `max_speed_full_steering_angle_kmh`, `shown_steering_angle_deg`
- `engine`: `max_torque`, `min_rpm`, `opt_rpm`, `max_rpm`, `torque_factor_at_min|max_rpm`, `resistance_factor_at_min|opt|max_rpm`, `clutch_slip_rpm`
- `transmission`: `downshift_rpm`, `upshift_rpm`, `clutch_delay_time`, `reverse_gear_ratio`, `gear_ratios`, `top_speed_kmh`, `primary_transmission_ratio`
- `brake`: `max_braking_torque`, `min_pedal_input_to_block`, `wheels_min_time_to_block`
- `wheel`: `radius`, `width`, `mass`, `friction`, `viscosity_friction`, `max_friction`, `slip_angle`, `force_feedback_multiplier`, `max_contact_body_acceleration`, `torque_ratio`
- `suspension`: `suspension_length`, `suspension_sag`, `suspension_strength`, `damping_compression`, `damping_relaxation`
- `aerodynamics`: `air_density`, `frontal_area`, `drag_coefficient`, `lift_coefficient`, `extra_gravity`
- `velocity_damper`: `normal_spin_damping`, `collision_spin_damping`, `collision_threshold`

The shipped catalogs are the best tuning references: a light car (Zip), a heavy one (van), a bike (Motorcycle) and
a tracked vehicle (Tank).

### Other features

Each shipped catalog that uses these fields shows them working:

| Feature | Fields | Model needs | Example |
|---|---|---|---|
| Mounted weapons | `weapons` (or `weapon` + `turret`), [below](#weapons-and-turrets) | muzzle or turret nodes | `APC.json`, `Tank.json` |
| Turning on the spot | `pivot_deg_per_s` | nothing | `Tank.json`, `Megaloader.json` |
| Tracks | `tracks` (a road wheel's `wheels`: the physics wheel it rides), `chains` (a pulley's fourth entry: the physics wheel that lifts it; `hinged` links) | a node per track wheel and per link | `Tank.json` |
| Loader arms | `lift` | arm, carriage and cylinder nodes; to lift anything, a keyframed collision (layer `ANIMSTATIC`) on the forks' or bucket's node, as the drawn lift alone passes through things | `Megaloader.json` |
| Forklift mast | `lift` with `slides` in place of `node` and `max_deg`: each `{node, by}` slides `by` (x, y, z in its parent's axes) over `seconds`; with `to` it stretches instead, from its origin to `to`, and that far end moves `by` (a ram's rod, a chain's straight run). The first entry must be one that slides | a node per part, each sliding one at its parent's origin (`centre` [0, 0, 0] in `make_model.py`), each stretching one at its fixed end; the forks' collision as for loader arms | `Forklift.json`, `london_Forklift.json` |
| Crane boom and hook | `lift` with `stretch` cylinders (wires and struts with no rod), `hook`: `node`, `reach` (default 150), `beam` (reels the load up: the UFO's), `max_load`: `width` (the load's shorter side) and `height` of the largest parked vehicle it takes (default any size), and `classes`, the `build_class` names it takes (default any; others are "too heavy to lift"). With `weapons` the hook is the weapon switch's last entry and has the fire key while selected | boom, hook-block and wire nodes; a hook point node under the hook block | `Crane.json` |
| Vacuum | `vacuum`: `mouth` (x, y, z), `half_width` (how far the mouth reaches to either side), `reach`; needs a `trunk`, and no `weapons` or `hook`; a `vacuum` sound loops while it is on | nothing | `StreetCleaner.json` |
| Saw blades | `saws`: `nodes`, `rpm` (500), `radius` (26), `damage` a second (20, a bare Ripper's; the player's Strength and melee perks raise it as they do a held Ripper's). They spin and cut while fire is held, guns or none; `saws` sounds while they run, `saws_cutting` while they cut | a node per blade on its axle, the blade flat about the node's Z, its teeth cutting clockwise from above | the Front Saw Blades in `Mods/Shared/Weapons.json` |
| Planes | `plane`: `flight`, `gear`, `flaps`, `ailerons`, `elevators`, `rudders`, `propeller`, `flames` | a node per moving part | `StingRay.json`, `76_Biplane.json` |
| Vertibirds | `rotor`: `flight`, `rotors`, `nacelles`, `gear` | rotor and nacelle nodes | `Vertibird.json`, `UFO.json` |
| Airships | `airship`: speeds, `hull_min`, `hull_max`, `exit`, `props`; no `wheels` | a keyframed collision to walk on | `Prydwen.json` |
| Hover cars | `hover`: `height`, `half_beam`, `half_length`, `thrust`, `top_speed_kmh`, `turn_deg_per_s`; with `flight` (a vertibird's `rotor.flight` fields) the land key switches it to flight mode and back | wheel nodes, as a boat's | `76_FlyingCar.json` |
| Amphibious vehicles | `amphibious`: `draft` (game units of water over the keel, the origin, at which it floats), `half_beam`, `half_length` (game units, the box it floats on, centred under its centre of mass), `thrust` (m/s² at full throttle), `top_speed_kmh` (its speed in water), `turn_deg_per_s`, and as a boat's `propeller` (the push's point, chassis game units; under water only), `propeller_spin`, `turns_at_rest` (default true: tracks churn it round standing), `spray`. Its `wheels` (and `tracks`, `skid_steer`) drive it on land; once the water over the ground under it is 1.2 drafts deep it floats and is sailed as a boat (W, S, A/D the rudder), its wheels off, and under 1.05 drafts its wheels take it up the bank. Afloat it never floods; wading it floods past `flood_depth`, so make that more than 1.2 drafts. Not with `boat`, `hover`, `plane` or `rotor` | wheel or track nodes, as on land | the LVTP-8A in B21_VehiclesPatches |
| Boost and jump jets | `boost`, `boost_tuning` (forces in newtons over the vehicle's mass; a `vertical_force` of 0 leaves the jump out and Space the handbrake, a `forward_force` of 0 leaves the boost ahead out; `vertical_accel` and `forward_accel`, in m/s², give the force by the vehicle's mass instead), `fx.thrusters`, `fx.vertical_thrusters` | thruster nodes | `76_FlyingCar.json` |
| A monowheel | `swing`: `node` (the frame with the seat), `deg_per_g` (how far it swings), `gear` and `gear_ratio` (a drive gear meshing inside the wheel); needs `lean_node` | the swing node under the lean node with its origin at the wheel's hub, the wheel beside it under the lean node, seat, engine and levers under it | `Monowheel.json` |
| Pedals, oars, a paddle | `rider.pedals`, `rider.oars`, `rider.paddle` | a node per crank, pedal, oar or paddle | `Tricycle.json`, `Rowboat.json`, `76_Canoe.json`, `SwanBoat.json` (a pedalled boat: its crank turns with its way) |
| A trailer | `trailer`: `form` (an ACTI), `hitch`, `kingpin`, `axle`, `fold_deg` (the most it swings from straight behind; none without it), its own `wheels` and `physics`, and what it is for, [below](#what-a-trailer-is-for) | a model of its own | `TruckTrailer.json` |
| Boats | `boat`: `draft`, `half_beam`, `half_length`, `propeller`, `thrust`, `top_speed_kmh`, `turn_deg_per_s`, `propeller_spin` (screws that turn: `node`/`nodes`, `axis`, `rpm`, as a plane's `propeller`) | the origin at the keel; a node per screw with its origin at the hub, if it is to turn; four empty wheel nodes at the hull's corners (they never touch anything, but `wheels` still needs them); a collision fitted to the hull up to the gunwale, leaving out masts and cabins | `BoatFishing.json`, `BoatTug.json` |
| Car ferries | a `boat` with `ferry`: `deck_min`, `deck_max` (where vehicles stand), `house_min`, `house_max` (what stands on it), `exit` (where the helmsman gets out), `flat_length`, `end_rise` (the keel: half the length of its flat bottom, and how far the ends rise), `ramps`: `length`, `half_width`, `hinges` (two: `node`, `at`). An aircraft carrier has no `ramps` but `docks`: each `at` [x, y, z, heading] on the flight deck, where a docked aircraft's origin stands, and `exit` [x, y, z], where its riders step off; any aircraft with a `dock` entry lands there from astern and takes off ahead, wings spread, and the carrier's own vehicle menu builds, recalls and boards them | the origin at the keel amidships, the same at both ends; collision of the hull, deck and walls on the root and one of its own on each ramp's node, all keyframed (layer `ANIMSTATIC`); no `wheels` | `Ferry.json` |
| Submarines | `boat.dive`: `climb` and `sink` (m/s), `exit` (where the driver gets out, on the deck); not with a `rotor`. Give it `"first_person": false` and a closed hull | a boat's; keep the driver's marker under the top of the tower | `Yangtze.json` |
| Missile tubes | a weapon with `"lob": true` and `muzzles` of `{ "node", "hatch" }`; `sounds.hatch_open` and `hatch_close` | an empty node at each tube's mouth, above the collision; a node per lid with its origin on the hinge, under a node whose +X runs along the hinge so that a right-handed turn about it opens the lid | `Yangtze.json` |
| A vehicle of a DLC your plugin does not master | `needs_plugin`: `"DLCCoast.esm"` | nothing: without that plugin the vehicle is left out | `Democracy.json` |
| Dust from the wheels | `surfaces.dust` | nothing | |
| Companion remarks | `barks` | nothing | |
| Moving suspension | `links` | a node per arm, strut, axle or tie rod | below |
| A walk-in interior | `interior`: `entry`, `exits`, `door` | nothing; an interior cell with its own doors | below |

### A walk-in interior (`interior`)

A houseboat, an RV or a flying house can have a room inside: an interior cell of your own plugin, or of the mod
you are patching.

```json
"interior": {
  "entry": "MyHome.esp|0275F0",
  "exits": ["MyHome.esp|0275F0", "MyHome.esp|05AD8B"],
  "door": [-150, 0, 0]
}
```

- `entry`: a reference inside the cell, such as a marker or the inside of the exit door. **Go inside**, in the
  vehicle menu (R on foot), puts the player there. It shows only while the vehicle is parked: nobody at the
  wheel, not flying a route, not wrecked. Companions come along as they do through any door.
- `exits`: the cell's doors out (references). Using one never runs the door's own teleport: the player comes out
  beside the vehicle instead. List every exit door the cell has, or one of them leads somewhere else.
- `door`: where they come out, in the model's frame and game units (`seats` offsets are metres; this is not). They face
  away from the vehicle, so pick a point outside its sides.

Which vehicle the exit leads to: the one the player last went inside (the save keeps it). Failing that, the nearest
loaded vehicle of that kind, then any that still exists. If none does (wrecked, disabled, deleted), the door takes the
player wherever it always did, so give the exit door a teleport of its own as a fallback.

An interior with fast travel of its own (buttons that leave one exit door enabled, the one leading to where you
travelled) can take the vehicle along: `stops` maps each exit door to the reference it leads out beside (the
destination's own APC, say), and `stop_place` is where the vehicle stands, `[x, y, z, yaw degrees]` in that
reference's frame. Leaving by an exit other than the one enabled when you went inside moves the vehicle to that
stop first. See the APC Home in B21_VehiclesPatches.

A plugin that is not loaded skips the vehicle, as with any catalog. If the exits' plugin is missing, the log names each one.

### Moving suspension (`links`)

Arms, struts, axles and tie rods modelled into the body stay still. Cut each one onto a node of its own and list
it in `links`, and the plugin poses it every frame from the same wheel travel and steering it draws the wheels with.

```json
"links": [
  { "node": "ArmFL",    "kind": "arm",   "wheels": ["WheelFL"] },
  { "node": "TieRodFL", "kind": "steer", "wheels": ["WheelFL"], "attach": [-70.0, 92.0, 26.0] },
  { "node": "StrutFL",  "kind": "strut", "wheels": ["WheelFL"], "attach": [-74.0, 102.6, 34.0],
    "rod": "StrutFLRod", "spring": "StrutFLSpring", "spring_length": 18.0 },
  { "node": "AxleR",    "kind": "axle",  "wheels": ["WheelRL", "WheelRR"] }
]
```

| Field | Meaning |
|---|---|
| `node` | the part's node, directly under the root (or the lean node). Put its origin at the end that stays on the body: an arm's inner pivot, a strut's top mount, the middle of an axle |
| `kind` | `arm`, `steer`, `strut` or `axle` (below) |
| `wheels` | the wheel node names it follows: one, or two for an `axle` |
| `attach` | where its other end meets the wheel side, in game units in the model's frame. Default: the first wheel's centre |
| `target` | instead of `attach`: a node to aim at wherever it has gone, for a skinned part whose far end is weighted to that node (as the converted REV-8's arms are). It never stretches, and it may hang under another link |
| `rod` | `strut` only: the lower tube, a node right under the strut at the same origin |
| `spring` | `strut` only: the coil, a node right under the strut with its origin at the spring's top seat |
| `spring_length` | the spring's length along the strut, game units. Default: from its top seat to `attach` |

- **arm** (wishbone, trailing arm, swingarm): turns about its origin to point at the attach point as the wheel moves
  up and down, and stretches along its length to keep its end on the hub (the drawn wheel moves straight up, so a
  sloping arm's reach changes).
- **steer** (tie rod, drag link): an arm whose attach point also turns with the wheel's steering, about the wheel's
  centre.
- **strut** (shock, coilover, oleo leg): turns to point at the attach point without stretching. Its `rod` slides out
  and in to keep the length from mount to attach point, and its `spring` stretches along the strut by the same
  amount, keeping the coils' width.
- **axle** (beam axle, bogie): rides up with its two wheels' average and rolls to stay on both. With one wheel it
  carries the hub: up and down with it and round with its steering about its own origin, so put that on the
  steering axis (a knuckle at its kingpin; a motorcycle fork's lower sliders, which can hang under the steering node
  with their wheel). A wheel node hung under its own one-wheel axle moves with it and only spins itself; put that
  axle's origin at the wheel's centre.

The plugin poses links in the order they are listed, so list a link after any link it hangs under or aims at. It
skips a link whose node or target it cannot find (it says so in `B21_Vehicles.log`) and drops an entry with an
unknown kind or wheel. `tools/make_model.py` cuts these parts the way it cuts a steering wheel: a `boxes` entry per
part, its `centre` being the node's origin (the pivot), and `split` when the part is fused to the body.

### Weapons and turrets

The shipped APC ([its catalog](#a-full-catalog-the-apc)) has a machine gun in a turret and two cannons in the hull. The
turret is part of its model: three nodes, each under the one before.

| Node | Where | Moves |
|---|---|---|
| `B21Veh_TurretAim` | the turret's pivot | turns left and right |
| `C_Head` | the barrel's pivot | tilts up and down |
| `ProjectileNode` | the muzzle | fires |

- All three nodes keep the root's axes, with the gun pointing along +Y.
- The turret turns toward where the camera aims, at the `turret` rates (degrees a second). The reticle shows where
  the barrel points.
- Each `weapons` entry is one weapon. Q switches between them, and the first is selected when you get in.
  - The machine gun (`1B5EDD`) has no `muzzles`, so it fires from the turret's `ProjectileNode`.
  - The cannons (`0FD11B`, the Broadsider) name two `muzzles` in the hull and fire them in turn.
  - A muzzle fixed to the hull doesn't turn. It fires toward the aim within 20 degrees either side, 20 down and
    15 up (`aim` changes this).

| Weapon field | Meaning |
|---|---|
| `weapon` | Any WEAP. Its projectile is what fires. |
| `ammo` | Rounds are loaded from your inventory. Without it the ammo is unlimited. |
| `projectile` | A PROJ fired instead of the ammo's. The APC's cannons fire a tank shell. |
| `shots_per_charge`, `recharge_seconds` | The weapon's meter: shots per full charge, and the time to refill it. |
| `reload_seconds` | Use this in place of `recharge_seconds` for a magazine. Set `shots_per_charge` to the number of rounds. The gun reloads all available rounds together after this many seconds. An empty gun starts immediately. A partial reload starts after two idle seconds and firing cancels it. |
| `fire_sndr` | Its fire sound. |
| `stream` | An ARTO shown on every muzzle while it fires, +Y out: a flamethrower's flame. |
| `penetration` | What its rounds do to an [armor model](#armor-ballistics). Each `warheads` entry can have its own. |
| `drop` | `true`: a bomb, falling from its muzzle with the vehicle's speed. Shapes under that muzzle are the bomb on its rack: gone once dropped, back with the next round. |
| `bay` | `true`: a plane's `bay_doors` open while this weapon is selected in the air, as they do for bombs, and shut once another is: a fighter's missiles, fired from under its weapons bay. It fires only once they are all the way open, so not on the ground. |
| `muzzles` | Nodes in the vehicle's model, fired in turn. A muzzle under `C_Head` aims with the turret, as the tank's two barrels do. `{ "node": …, "recoil": …, "travel": … }` slides a barrel node back as it fires; `"aims": …` names a node the muzzle hangs under, which turns to the aim within the weapon's `aim`; `"spins": …` a cluster of barrels that turns about its Y while it fires. Two muzzles are one gun's fire shared, not two guns'. |

| `crosshair` | The aiming reticle, in first and third person: `"ring"`, `"cross"`, `"cannon"`, `"missile"`, `"flame"`, `"bomb"` or `"dot"`, or a PNG or DDS under `Data` (`"Interface/MyMod/Reticle.png"`, drawn square, as wide as the spread). Without it the weapon's kind picks one: `stream` a flamer's, `drop` a bomb's, `lob` or `guided` a missile's, a `shell`, shells (`warheads`), a magazine or a second or more between shots a cannon's, 0.3 seconds or less between shots a machine gun's cross, anything else the ring. The player's Reticle style setting can draw one style for every gun. |

The reticle sits where the guns converge and opens with the spread: a turret or hull gun's shots (not lobbed missiles, bombs, broadsides or a door gun you man, which keep their own aim) stray within a cone that firing,
moving and turning the guns widen and that settles back when still (half as wide while aiming). Its kind (above, or a
named `crosshair`) sets the cone: about 0.4 to 3 degrees for a machine gun, 0.15 to 1.5 for a cannon (one shot opens it
all the way), 0.3 to 2 for a missile, 1.5 to 4 for a flamer, none for bombs, 0.3 to 2.5 for the rest. A picture or the
player's setting changes only the look, not the cone.

To restyle a reticle for every gun, give any `.json` in `Data/F4SE/Plugins/B21_Vehicles/` (a catalog, or a file of its own
such as `Reticles.json`) a top-level `reticles`: a picture under `Data` for each style it replaces. Styles left out stay
drawn; the first file (by name) to name a style keeps it, and a weapon's own `crosshair` picture still wins.

```json
{ "reticles": { "cross": "Interface/MyMod/Cross.png", "cannon": "Interface/MyMod/Cannon.dds" } }
```

`turret.pitch_deg` (`[down, up]`, degrees, default `[-25, 60]`) is how far the guns tilt, for a mantlet that would leave the
turret's front past it (`VintageTank.json`: `[-10, 25]`).

A turret that isn't part of the model:

- Put a `TurretBase` node in the vehicle's model.
- `turret.model` loads a turret there: any NIF, or the weapon's own model when absent. `turret.offset` places it, and
  `turret.muzzle_node` names its muzzle.
- That model turns at its `C_Spine` bone and tilts at `C_Head`. Starfield's REV-8 is built this way.

### Armor (`ballistics`)

A vehicle can have armor plates that decide which shots get through. Rifle fire bounces off, a shell can glance off a
sloped plate, and a big enough gun goes straight in. It is opt-in: none of the shipped vehicles use it, and a vehicle
without `ballistics` takes damage as it always has. It needs `bHealth` on.

**The armor model** is a NIF of its own, never drawn and never solid.

1. Copy the vehicle's model in your 3D program and build simple plates over it: a few flat faces a side are enough.
   Keep the vehicle's origin, axes and scale, with every part (the turret too) where it stands in the vehicle's model.
2. Make one mesh for each thickness and give each its own name: `Front`, `Sides`, `Rear`, `Turret`.
3. Export it as a Fallout 4 NIF of plain `BSTriShape` meshes. It needs no collision, materials or skinning.
4. Name it in the catalog, with each mesh's thickness.

```json
"ballistics": {
  "model": "MyMod\\MyTank_Armor.nif",
  "plates": {
    "Front":  { "mm": 80 },
    "Sides":  { "mm": 40 },
    "Rear":   { "mm": 30, "strength": 0.8 },
    "Turret": { "mm": 90, "node": "B21Veh_TurretAim" }
  }
}
```

| Plate field | Default | Meaning |
|---|---|---|
| `mm` | **required** | thickness in millimetres, measured straight through. Don't add anything for slope: the angle of the mesh does that |
| `strength` | 1 | the material, against good armor steel: about 0.5 for mild steel, 0.3 for aluminium |
| `node` | the hull | the node of the vehicle's model the plate moves with |

`model` is a path under `Meshes`. Only the first plate on a shot's way counts, so two plates one behind the other don't add
up. Both faces of a plate work. A shot that meets no plate does its normal damage: leave gaps on purpose for weak spots,
such as an open top or a driver's seat.

**What a shot does**

- **It goes through:** its normal damage.
- **It is stopped:** none. Its impact still shows.
- **It ricochets:** none, with sparks and a whine. A tank shell flies on as a second shell with half the damage, and can hit
  something else. Shells and bullets glance off past 70 degrees from straight on, unless they are three times as wide as
  the plate is thick.

Riders are hit as before: armor covers the vehicle, not a person on an open seat. Explosions, grenades, mines and melee are
weighed too, and get through thin plates only. Ramming ignores armor. With `bVehiclePartDamage` on, a plate also protects the
parts behind it.

**What a round goes through** comes from the De Marre formula, from its width, weight and speed when it hits. Shots lose
speed with distance. These are set already:

| Round | Straight on, close up |
|---|---|
| pistols and shotguns | 1 to 6 mm |
| 5.56, .308 | about 9, 10 mm |
| .50 | about 20 mm |
| 2mm EC (Gauss rifle) | 40 mm |
| missile launcher | 150 mm |
| 37 mm (APC), 76 mm (Tank) | 81, 143 mm |
| 90 mm, 120 mm | 183, 316 mm |
| the gun-launcher's missile | 400 mm |
| lasers, plasma | 5 to 8 mm |
| flamers | 1 mm |

Any other gun is judged by its damage: 0.2 mm a point for bullets, 0.15 for energy, 0.08 for blasts, 0.04 for melee.

Set your own with `penetration`, on a `weapons` entry or on one of its `warheads`. For ammo, projectiles and weapons on
foot, put a top-level `penetration` in any catalog file, keyed by the AMMO, PROJ or WEAP:

```json
{
  "penetration": {
    "MyMod.esp|000810": { "type": "ap", "caliber_mm": 76, "mass_kg": 7, "velocity_ms": 792 },
    "MyMod.esp|000811": { "type": "heat", "caliber_mm": 90, "penetration_mm": 250 }
  }
}
```

| `type` | How it behaves |
|---|---|
| `ap` (default) | a solid shot, by the formula |
| `apcr`, `apds` | a hard core: goes through more, loses more to slope. Give the core's `caliber_mm` and `mass_kg`, not the shell's |
| `apfsds` | a long dart; glances off only past 82 degrees |
| `heat` | the same at any range; needs `penetration_mm`. Fails past 80 degrees |
| `hesh` | the same at any range, and slope hardly matters; needs `penetration_mm` |
| `he` | its blast only; needs `penetration_mm` |
| `energy`, `fire` | needs `penetration_mm` |

`penetration_mm`, straight on at the muzzle, can stand in for the formula on any type. `k` (2000; about 2400 for poorer shot,
2800 for ball rounds), `n` (1.4; 1.15 for cores and darts) and `ricochet_deg` tune the rest.

**Testing it:** set `sLogLevel = "debug"` under `[General]` in `B21_Vehicles.toml` and shoot the vehicle. Each hit writes one line:

```
vehicles: 0A000801 plate Front: 80 mm at 34 degrees, 21 m; goes through 107.3 mm: penetrated
```

`hit where it has no plate` means a gap. The log also names a model that did not load, a mesh missing from `plates`, a
plate with no mesh, no `mm` or an unknown `node`. Any of those leaves that plate out (or on the hull) and the rest working.

### Vehicle mods (`Mods/`)

What a garage's Modify tab offers: every `.json` in `Data/F4SE/Plugins/B21_Vehicles/Mods/` and its folders adds to it, for your own vehicles or
anyone's. The first file to name a mod or a slot keeps it. Ours are in a folder for each vehicle (`Pickup/Armor.json`), and in `Shared/` what fits several
(`Wheels.json`, `Engines.json`, `Trailers.json`); the models are in the same folders of `Meshes/B21_Vehicles/Mods/`. Put yours in a folder of your own. A small one:

```json
{
  "slots": { "bumper": { "name": "Bumper", "stock": "Stock Bumper", "order": 45 } },
  "mods": {
    "mymod_bumper_ram": {
      "slot": "bumper", "name": "Ram Bumper", "note": "Welded rails.",
      "fits": { "vehicles": ["MyMod.esp|000801"] },
      "stats": { "mass": 1.05 },
      "set": { "ram_damage": 2.0 },
      "parts": [{ "model": "MyMod\\RamBumper.nif", "point": "P-Bumper" }],
      "cost": { "steel": 20, "screws": 6 },
      "perks": ["blacksmith_1"]
    }
  }
}
```

| Key | What it is |
|---|---|
| `slot` | one mod a slot; `stock` is what the slot's empty row is called |
| `fits` | `"points": true` (every vehicle the files give all the points of the mod's parts, [below](#a-mod-for-every-vehicle)), or `classes` (catalog `build_class`), `vehicles` (FURNs), `except`, and `needs`: `engine`, `springs` (a wheeled vehicle on four or more plain springs), `wheels` (anything that stands on wheels: cars, trucks, bikes, aircraft; not boats, hover cars or tracks), `dog_cart`, `wheelie` (a motorbike with a hop, while `devRiderStunts` is on) or `fuel` (anything that burns fuel) |
| `requires` | a plugin, as `"Nuclear Winter.esp"`: the mod is only offered while it is loaded. See the Heater in `Shared/Heater.json` (`"set": { "heater": true }`: with Nuclear Winter it warms the riders while the engine runs) |
| `stats` | multiply: `power`, `top_speed`, `fuel_use`, `mass`, `damage_taken`, `spring`, `damping`, `grip`, `wheel_radius`, `wheel_width`; add: `lift_cm`, `trunk` |
| `set` | anything else of the vehicle's catalog entry, laid over it as a JSON merge patch: an object's keys merge, a list is replaced whole, `null` removes. Seats, guns, trunk, trailer |
| `weapons`, `gunners` | guns and door guns added to the vehicle's own, as in its catalog entry (`player` on a door gun too). Each weapon needs `muzzles`: nodes of the mod's parts or of the vehicle |
| `parts` | models hung on the vehicle. Their nodes keep their names, for the mod's guns and `set` to use. `point`: its connect point. `wheel_radius` (and `wheel_width`) instead: a wheel put in place of the vehicle's own, its outer face +X, that many units in radius. `"bike": true`: one for bikes, finished on both sides |
| `hides` | nodes of the vehicle whose shapes and collision go while it is on |
| `cost` | `steel`, `rubber`, `oil`, `gears`, `screws`, `circuitry`, or an item as `"Plugin.esm|hex"`; `cost_by_size`: more for a bigger vehicle |
| `perks` | ranks asked for, as `armorer_2`: `blacksmith_1`..`3`, `armorer_1`..`3`, `gun_nut_1`..`4`, `science_2`..`4`, `nuclear_physicist_1`, `nuclear_physicist_3`, `robotics_expert_3` |
| `item` | the loose part, a MISC as `"Plugin.esp|hex"`: fitted in place of `cost` and `perks` when the player has it, and given back when the mod comes off. With `cost_by_size` a bigger vehicle takes several. Without `item`, the materials come back. Selling it is up to your plugin. A slot lists its mods cheapest first: by this part's value, or without one by how much scrap `cost` takes |

A connect point is the vehicle model's own (`BSConnectPoint::Parents`, named `P-...`, as a weapon's), and the part's origin goes there.
For a model you cannot change, the file gives the point: `"points": { "Some.esp|000801": { "P-Bumper": { "node": "", "at": [0, 190, 40], "yaw_deg": 0, "scale": 1 } } }`.
Such a point's node is named after it, so a mod's `fx.thrusters` or a gun's `muzzles` can name the point.
A part takes the vehicle's paint when it uses the same materials. It has no collision.

- **Tires:** slot `wheels`. `stats.grip` multiplies the friction every wheel holds the road with (and its limit), `wheel_radius` and
  `wheel_width` the size; `spring`, `damping`, `mass` and `top_speed` work here too. `"needs": "wheels"` fits them to anything
  that stands on wheels. A `part` with a `wheel_radius` swaps the model. Give several with their `wheel_width`, and each wheel takes the one
  whose proportions are nearest its own: a truck's double rear wheels one, its front wheels another. `wheel_width` is that of the wheels
  it goes in place of, at `wheel_radius`: the catalog's, which counts the hubcap. Model the tire itself at about 0.8 of it, or it goes through the fenders.
  Bikes (what leans, is pedalled or has a sidecar) take the `"bike": true` ones: a mod without any is not offered to them, nor one with
  nothing else to a car. `wheel_radius` and `lift_cm` in `stats` only count for `springs` vehicles: a bike, an aircraft or a big rig with its trailer has no
  room for bigger wheels. Give bigger ones a `lift_cm`: they fill the same arch. A vehicle's paint swaps materials by name, on these wheels too, so give them their own. A wheel the model does not show stays as it is. The finer numbers are the catalog's own, for all wheels at once:
  `"set": { "physics": { "wheel": { "friction": 1.8, "max_friction": 3.6, "viscosity_friction": 0.2, "slip_angle": 0 } } }`. `grip` multiplies
  what `set` left. Havok multiplies a tire's friction by the
  ground material's; a mod cannot give one kind of ground a grip of its own.
- **Armor:** slot `armor`, one mod a level (Light, Medium, Heavy), each with the `parts` that show it, `fits.vehicles` naming the vehicle it was modelled
  on, and a `damage_taken`. A vehicle has the slot once a file holds armor for it; the rest do not show it. The loose parts are there for any vehicle's:
  `B21_Vehicles.esp|000EB5`, `000EC3` and `000EB6`. Never an armor that fits a whole class: it would not be seen. See `Pickup/Armor.json`.
- **An engine for another fuel** is a `set` of `fuel_type` (and `sounds`): it is not offered to a vehicle that burns that fuel already. What is
  left in the tank stays, as the new fuel. See `b21_engine_oil` in `Shared/Engines.json`.
- **A turret** is a part with its muzzle node in it, not `turret.model`. Hang the gun on a point under `C_Head` and it aims
  with the turret; `hides` takes the old turret's shapes away. A `set` with `"weapons": []` takes the vehicle's own guns off.
- **A flamethrower:** `{ "weapon": "Fallout4.esm|0E5881", "name": "Flamethrower", "projectile": "B21_Vehicles.esp|000ED1",
  "stream": "B21_Vehicles.esp|000ED0", "fire_sndr": "Fallout4.esm|0EB267", "shots_per_charge": 60, "recharge_seconds": 6, "muzzles": ["MyNozzle"] }`.
  A WEAP's own flame (a PROJ of type Flame) would burn at the driver's hands. The flame reaches about 1000 units, and the game
  draws three at a time.
- **A trailer** is a `set` of `trailer`, whole: `form` (an ACTI), `kingpin`, `axle`, `wheels`, `physics`. `fold_deg` keeps it from
  swinging into the vehicle: the two pass through each other. Without `hitch` it is hitched
  to the vehicle's point named `Hitch`; the pickup, sedan, coupe and van have one, the middle of a tow ball
  (`B21_Vehicles\Mods\Shared\TowHitch01.nif`, a part for that point). Its brake lamps (`B21Veh_BrakeLens`) light with the vehicle's.
  A cart for the motorcycles only changes theirs: `form`, `"dog": null` and what it is for, as `b21_hitch_gun` does.

#### A mod for every vehicle

A mod with `"fits": { "points": true }` goes on any vehicle that has all the points its `parts` hang on, whoever's file gives them. So a
vehicle of yours takes our weapons, jets and saddlebags once a file of yours gives it their points, and no mod has to name it:

```json
{ "points": { "MyMod.esp|000801": { "RoofGun": { "at": [0, -20, 150], "scale": 0.85 } } } }
```

| Points | What fits there | Where the origin goes |
|---|---|---|
| `FrontGunR`, `FrontGunL` | Machine Guns | on the hood or the front of the roof, under the post |
| `RoofGun` | Roof Miniguns, Roof Rocket Launchers | the roof, under the middle of a turntable 31 in radius |
| `LanceR`, `LanceL` | Front Flamethrowers | the nose, the plate's back |
| `SawArmR`, `SawArmL`, `SawR`, `SawL` | Front Saw Blades | the nose, the plate's back; the blades' hubs 48 ahead of it and 4 up, times the scale |
| `JetFR`, `JetRR`, `JetFL`, `JetRL` | Jump Jets | the pods' middles, 24 out from the sill; the left ones `"yaw_deg": 180` |
| `BoosterR`, `BoosterL` | Jet Boosters | the nozzles, 19 out from the flank |
| `BikeGun` | a motorcycle's Machine Gun | the left of the fork, on the node `Steering` |
| `BagR`, `BagL`, `MiniBoosterR`, `MiniBoosterL` | Saddlebags, Mini Boosters | beside the rear wheel, on the node `Lean`; a bag by the top of its back |

`tools/fit_weapons.py` found ours (`Mods/<Vehicle>/Mounts.json`).

A roof gun of your own needs `"set": { "turret": { "yaw_deg_per_s": 90, "pitch_deg_per_s": 60, "pitch_deg": [-8, 40] } }` and, in its model, a
node `B21Veh_TurretAim` that turns with `C_Head` under it that tilts, its muzzles under that.

#### What a trailer is for

All optional, in `trailer`, in game units in the trailer's own frame. See `Mods/Shared/Trailers.json`.

| Key | What it does |
|---|---|
| `passengers` | places for companions, taken before the vehicle's own: `[{ "at": [x, y, z], "stand": true }, ...]`. `at` is the floor under the seat, its cushion 36 over it. Who cannot sit (power armor, a robot, a super mutant) takes only a `stand` place |
| `carry` | Room for one vehicle. `{ "front": [x, y, z], "width": 96, "length": 226 }` gives the front stop on the deck and the maximum width and length. Riders park with the Land key or use the vehicle menu. |
| `carry.ramp` | Optional hinged loading ramp. Give its `node`, `hinge` in trailer coordinates, `length` and `half_width`. Use a separate collision body under the hinge and model the extended ramp along −Y. See `vmods/Truck/Trailers.json`. |
| `gunners` | guns as a vehicle's, manned by companions or, with `"player": true`, by you. Everything in them, `facing_deg` too, is the trailer's |
| `own_wheels` | `true` keeps the trailer's own wheels. Without it the shapes under its wheel nodes make way for the towing vehicle's: those of its wheel mod, else copies of its own in its paint, at the size of the trailer's |

### A full catalog: the APC

This is the shipped `APC.json`. It has:

- six wheels on three beam axles;
- a machine gun in a turret, and two cannons in the hull;
- wrecks in the world that can be restored and hold military loot.

```json
{
  "version": 1,
  "vehicles": {
    "B21_Vehicles.esp|000802": {
      "editor_id": "B21_Veh_APC",
      "paints": [{ "name": "Clean", "swap": "B21_Vehicles.esp|0008B6" }, { "name": "Dirty", "swap": "B21_Vehicles.esp|0008B7" }],
      "reorient": { "strength": 10.0, "damping": 4.0 },
      "trunk": 300,
      "health": 3000, "explosion": "Fallout4.esm|023D3B", "fuel_rate": 2.0,
      "repair": { "steel": 60, "rubber": 16, "oil": 10, "gears": 10, "screws": 24, "circuitry": 6 },
      "hulks": ["Fallout4.esm|19432F",
        "Fallout4.esm|120921", "Fallout4.esm|152188", "Fallout4.esm|177F00",
        "SeventySix.esm|120921", "SeventySix.esm|152188", "SeventySix.esm|177F00", "SeventySix.esm|19432F"], "restore_items": { "Fallout4.esm|075FE4": 2 },
      "wreck_loot": "B21_Vehicles.esp|000947",
      "first_person": false,
      "chase_distance": 1600.0,
      "weapons": [
        { "weapon": "Fallout4.esm|1B5EDD", "ammo": "Fallout4.esm|01F278", "recharge_seconds": 3.0, "shots_per_charge": 12, "fire_sndr": "B21_Vehicles.esp|000868" },
        { "weapon": "Fallout4.esm|0FD11B", "ammo": "Fallout4.esm|0FD11C", "muzzles": ["B21Veh_CannonMuzzleL", "B21Veh_CannonMuzzleR"],
          "recharge_seconds": 1.75, "shots_per_charge": 1, "fire_sndr": "Fallout4.esm|0F583B", "projectile": "B21_Vehicles.esp|000924" }
      ],
      "turret": { "yaw_deg_per_s": 60.0, "pitch_deg_per_s": 40.0 },
      "fx": { "headlight": "Fallout4.esm|22B18F", "lamps": { "at": [[-106.8, 201.4, 119.8], [106.8, 201.4, 119.8]] } },
      "sounds": { "headlight_on": { "start_sndr": "Fallout4.esm|0481C0" }, "headlight_off": { "start_sndr": "Fallout4.esm|0481C1" }, "horn": { "start_sndr": "B21_Vehicles.esp|000836" },
        "engine_start": { "start_sndr": "B21_Vehicles.esp|00085C", "loops_after": 1.0 },
        "idle": { "start_sndr": "B21_Vehicles.esp|00085D", "rtpc": "rpm", "pitch": [1.0, 1.5] },
        "motor": { "start_sndr": "B21_Vehicles.esp|00085E", "stop_sndr": "B21_Vehicles.esp|00085F", "rtpc": "rpm", "pitch": [0.8, 1.1] },
        "gear_change": { "start_sndr": "B21_Vehicles.esp|000860" }
      },
      "wheels": [
        { "node": "WheelFL", "axle": 0, "steers": true, "torque_ratio": 0.25 },
        { "node": "WheelFR", "axle": 0, "steers": true, "torque_ratio": 0.25 },
        { "node": "WheelML", "axle": 1, "driven": false },
        { "node": "WheelMR", "axle": 1, "driven": false },
        { "node": "WheelRL", "axle": 1, "handbrake": true, "steer_ratio": -0.995, "torque_ratio": 0.25 },
        { "node": "WheelRR", "axle": 1, "handbrake": true, "steer_ratio": -0.995, "torque_ratio": 0.25 }
      ],
      "links": [
        { "node": "B21Veh_AxleF", "kind": "axle", "wheels": ["WheelFL", "WheelFR"] },
        { "node": "B21Veh_AxleM", "kind": "axle", "wheels": ["WheelML", "WheelMR"] },
        { "node": "B21Veh_AxleR", "kind": "axle", "wheels": ["WheelRL", "WheelRR"] }
      ],
      "physics": {
        "chassis": { "mass": 6000.0, "torque_roll_factor": 0.3 },
        "driver_input": { "steer_seconds": 0.35 },
        "steering": { "max_steering_angle_deg": 28.0, "max_speed_full_steering_angle_kmh": 25.0 },
        "engine": { "max_torque": 280.0 },
        "transmission": { "top_speed_kmh": 70.0 },
        "wheel": { "radius": 0.715, "width": 0.4, "mass": 60.0, "friction": 1.2 },
        "suspension": { "suspension_length": 0.35, "suspension_sag": 0.12, "suspension_strength": 20.5,
                        "damping_compression": 3.0, "damping_relaxation": 1.75 }
      }
    }
  }
}
```

What each part does, from the top:

| Field | In the APC |
|---|---|
| `B21_Vehicles.esp\|000802` | Its FURN, `B21_Veh_APC`. |
| `paints` | Two paint jobs, each a material swap (MSWP). |
| `reorient` | How hard the roll-over assist pushes it back upright. |
| `trunk` | Holds 300 weight. |
| `health`, `explosion` | 3000 hit points; the vanilla car nuke at 0. |
| `fuel_rate` | Burns its fuel twice as fast as a car. It has no `fuel_type`, so its fuel is a fusion core. |
| `repair` | The scrap a full repair takes. |
| `hulks` | The APC wreck bases in Fallout4.esm and SeventySix.esm. Their placed copies restore into this vehicle and can be looted. |
| `restore_items` | Restoring also takes 2 fusion cores (`Fallout4.esm\|075FE4`). |
| `wreck_loot` | The military loot container, so its wrecks also hold a gun and armor. |
| `first_person` | `false`: there is no view from inside. Getting in seats and hides you at once, and you drive from the chase view. |
| `chase_distance` | The chase camera sits 1600 units back. |
| `weapons`, `turret` | [Weapons and turrets](#weapons-and-turrets). |
| `fx` | The headlight beam (a LIGH) and where the two lamps are. |
| `sounds` | Horn, headlight clicks, engine start, an idle and a drive loop pitched by the rpm, and a gear change. |
| `wheels` | Six wheels. The front pair steers and the rear pair steers the other way (`steer_ratio` -0.995 turns all about the middle axle's line). The middle and rear pairs share axle 1. Front and rear drive (`torque_ratio` 0.25 each); the middle only rolls (`driven` false). The rear pair holds the handbrake. |
| `links` | Three beam axles, each riding up and rolling with its two wheels. |
| `physics` | 6 tonnes, 280 Nm, 70 km/h, 0.715 m wheels, and its springs. |

## 5. Files and packing

```
Data/
  MyMod.esp                                   your plugin: the FURN records
  MyMod - Main.ba2                            Meshes/MyMod/..., Materials/MyMod/... (General format)
  MyMod - Textures.ba2                        Textures/MyMod/... (DX10 format)
  F4SE/Plugins/B21_Vehicles/MyMod.json        the catalog, loose
```

- Use your own folder names (`Meshes/MyMod/`, `Materials/MyMod/`, `Textures/MyMod/`). Never put a file at a
  vanilla path or at one of Fusion Vehicles' paths: it would replace that file for every player. Pointing your model
  at vanilla materials and textures is fine.
- Name the archives after your plugin (`<plugin> - Main.ba2`, `<plugin> - Textures.ba2`), so the game loads
  them with it.
- Fusion Vehicles ships version 1 archives, which both supported runtimes (1.10.163 and the
  latest) read. Newer archive versions don't load on 1.10.163.
- The catalog can't go in an archive. It must stay a loose file.
- Your plugin can be light (ESL-flagged). It needs no master besides `Fallout4.esm`.

## 6. Check your work

Run these with `modkit`, the free command-line toolkit
([download](https://github.com/Bryant-21/modkit21/releases); `nif render` isn't in version 1.9.1 or older):

```
modkit nif inspect --path Meshes/MyMod/MyCar.nif --block -1
modkit nif collision-report Meshes/MyMod/MyCar.nif
modkit nif validate Meshes/MyMod/MyCar.nif
modkit nif render Meshes/MyMod/MyCar.nif -o MyCar.png --views side,front,top --color-parts
modkit esp check-errors MyMod.esp --no-fail
modkit esp check-runtime-hazards MyMod.esp
modkit archive list "MyMod - Main.ba2"
```

- `inspect` prints the node tree. Check that the wheel and steering nodes are named as in the catalog, the
  collision is on the root, and `BSX` is there.
- `collision-report` should show one body with `"collisionLayer": 2` (ANIMSTATIC).
- `render` draws the model from the side, front and top, one colour per part. Check that the nose points up
  the sheet in the top view, the wheels are separate parts, and the origin is on the ground.
- `check-errors` and `check-runtime-hazards` check the plugin.
- `archive list` shows the paths inside the archive.
- Validate the catalog's JSON in any JSON validator.

Then, in game:

1. Carry its fuel: a fusion core, unless the catalog sets `fuel_type` or `"fuel": false`.
2. Open the console, enter `help MyMod 4` to find your FURN, then `player.placeatme <FormID>`.
3. Activate the vehicle ("Drive") and drive it.

The plugin's log, `Documents\My Games\Fallout4\F4SE\B21_Vehicles.log`, says what it made of your vehicle. The
first five lines come when the game loads; the others come the first time the vehicle is driven:

| Log line | Meaning |
|---|---|
| `vehicles: MyMod.json: 1 vehicles, 0 paint lists, 0 malformed` | the catalog was read. A malformed vehicle has a bad key or one of these: a missing or bad `wheels`, an axle other than 0 or 1, one axle unused, fewer than 2 or more than 16 wheels, a mass of 0 or less, a unit inertia of 0 or less, a `slope_change_point_x` of exactly 1, a `top_speed_kmh` of 0 or less with no `primary_transmission_ratio`, more than 16 `gear_ratios`, a `suspension_strength` of 0 or less, a negative `suspension_sag` |
| `vehicles: <path>\MyMod.json is not a JSON object` | a syntax error in the file |
| `vehicles: MyMod.esp\|000800 (...) is not a loaded FURN` | the key is wrong, or the plugin isn't enabled |
| `vehicles: MyMod_Buggy (MyMod.esp): its model ... is not installed` | the FURN's model path doesn't match a file |
| `vehicles: MyMod_Buggy 0A000800: 4 wheels, 0 seats, 1200 kg` | the vehicle is set up |
| `... has no bhkNPCollisionObject on its NIF root; it cannot drive` | the collision is missing or not on the root |
| `... chassis body has no dynamic motion` | the collision body is static: refit it with layer `ANIMSTATIC` |
| `... has no wheel node WheelFL` | a wheel node's name doesn't match the catalog |
| `... has no steering node ...`, `... has no lean node ...` | that feature is off: check the name |

## 7. Common mistakes

| What you see | Why | Fix |
|---|---|---|
| The engine revs but the car doesn't move | the collision reaches the ground (wheels or low parts in the hull), so the wheels carry no weight | refit the collision to the body only, without the wheels and low-hanging parts |
| The wheels don't turn, or the body turns with them | the wheels are still part of the body mesh, or the body is under a wheel node | split each wheel into its own shape under its own node |
| A wheel wobbles or orbits | its mesh isn't centred on its node | put the node at the hub and give the shape the opposite offset |
| The steering wheel swings round the dashboard | its node isn't at the rim's centre on the column | move the node to the centre and offset the mesh back |
| It drives sideways or backwards | the nose isn't along +Y | turn the model and bake the turn into the vertices |
| It sinks into or floats above the ground, or drops when you get in | the origin isn't on the ground, or `suspension_sag` doesn't match the model's pose | set the origin on the ground, then tune `suspension_sag` |
| The car is tiny, huge or wildly slow or fast | the wheel `radius` and `width` are in game units, not metres | multiply game units by 0.0142875 |
| "It cannot drive" in the log | no collision on the root, or a static body | see [The chassis collision](#the-chassis-collision) |
| Nothing happens and the log doesn't name your vehicle | the catalog is in an archive, in the wrong folder, or not `.json` | put it loose in `Data/F4SE/Plugins/B21_Vehicles/` |
| One of our vehicles stopped working | your catalog has the same file name as one of ours | rename yours |
| The headlights shine but the lenses stay dark | the lens shapes use a `.bgem` effect material, or aren't under `B21Veh_Lens` | light a `.bgsm` shape (the bulb or reflector) under that node |
