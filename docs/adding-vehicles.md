# Make your own vehicle

You can add a vehicle to Fallout 4 without writing a script or any code. A vehicle is three files:

| File | What it is |
|---|---|
| `MyCar.nif` | The model. |
| `MyMod.esp` | A plugin with one furniture record. To the game, every vehicle is a chair. |
| `MyMod.json` | A small text file that tells Fusion Vehicles the chair has wheels. |

We'll do it in two parts. In part 1 you copy our coupe and get your copy driving, with no modelling at all. In part 2
you replace the coupe's model with yours. Do them in that order: when something breaks in part 2, you'll know it's the
model.

Every name starting with `My` is a placeholder. Use your own names, spelled the same everywhere.

## What you need

For part 1:

- Fusion Vehicles, installed and working (its files are named `B21_Vehicles`). Drive one of its cars first.
- [FO4Edit](https://www.nexusmods.com/fallout4/mods/2737) (xEdit), to make the plugin.
- A BA2 extractor, such as Bethesda Archive Extractor (BAE).
- Notepad, or any text editor.

For part 2, also:

- NifSkope.
- Blender or another 3D program that can export Fallout 4 NIFs.
- Maybe [modkit](https://github.com/Bryant-21/modkit21/releases), our free command-line tool
  (`modkit-…-win64.zip`). You need it only if your vehicle isn't about the size of our coupe.

## Part 1: get a copy of the coupe driving

### 1. Copy the model

1. Open `B21_Vehicles - Main.ba2` in your BA2 extractor.
2. Extract `meshes\b21_vehicles\coupe01.nif`.
3. Save it as `Data\Meshes\MyMod\MyCar.nif`.

If you use a mod manager, make a new empty mod and treat its folder as `Data`.

### 2. Make the plugin

1. Start FO4Edit and load `B21_Vehicles.esp`.
2. Under `B21_Vehicles.esp` > Furniture, find `B21_Veh_Coupe`.
3. Right-click it and choose **Copy as new record into...**. Pick a new `.esp` file and call it `MyMod`.
4. Change three things in your copy:

   | Field | Set it to |
   |---|---|
   | EDID - Editor ID | `MyMod_MyCar` |
   | FULL - Name | `My Car` |
   | Model > MODL | `MyMod\MyCar.nif` (no `Meshes\` in front) |

5. Write down the record's FormID and drop its first two characters. `02000800` becomes `000800`. If it starts with
   `FE`, keep only the last three characters and put `000` in front: `FE001800` becomes `000800`.
6. Close FO4Edit and save.

### 3. Write the JSON file

Paste this into your text editor:

```json
{
  "version": 1,
  "vehicles": {
    "MyMod.esp|000800": {
      "editor_id": "MyMod_MyCar",
      "fuel": false,
      "wheels": [
        { "node": "WheelFL", "axle": 0, "steers": true },
        { "node": "WheelFR", "axle": 0, "steers": true },
        { "node": "WheelRL", "axle": 1, "handbrake": true },
        { "node": "WheelRR", "axle": 1, "handbrake": true }
      ],
      "physics": {
        "chassis": { "mass": 1500, "torque_roll_factor": 0.3 },
        "steering": { "max_steering_angle_deg": 30, "max_speed_full_steering_angle_kmh": 30 },
        "engine": { "max_torque": 120 },
        "transmission": { "top_speed_kmh": 110 },
        "wheel": { "radius": 0.4, "width": 0.29, "mass": 20, "friction": 1.2 },
        "suspension": { "suspension_length": 0.25, "suspension_sag": 0.1, "suspension_strength": 37,
                        "damping_compression": 3, "damping_relaxation": 1.75 }
      }
    }
  }
}
```

Change two lines:

- `MyMod.esp|000800`: your plugin's file name, a `|`, and the number you wrote down. This is how the mod finds your
  chair, so it has to match exactly.
- `MyMod_MyCar`: any name. The log uses it.

Leave the rest alone for now. Here's what it says:

| Line | Meaning |
|---|---|
| `fuel` | `false` runs on nothing, so you can test without carrying coolant. |
| `wheels` | One line per wheel. `node` is the wheel's name in the model. `axle` is 0 for the front and 1 for the rear. |
| `steers` | This wheel turns when you steer. |
| `handbrake` | The handbrake locks this wheel. |
| `mass` | The vehicle's weight in kilograms. |
| `radius`, `width` | The wheel's size in meters. |

The other numbers are the coupe's engine, steering and springs. There's a [tuning table](#tuning) below.

Save it as `Data\F4SE\Plugins\B21_Vehicles\MyMod.json`. Check that Windows didn't name it `MyMod.json.txt`.

### 4. Check your files

```
Data\
  MyMod.esp
  Meshes\MyMod\MyCar.nif
  F4SE\Plugins\B21_Vehicles\MyMod.json
```

Enable `MyMod.esp` in your mod manager.

### 5. Drive it

1. Start the game and load a save outdoors, somewhere flat.
2. Open the console with `~` and enter `help "My Car" 4`. You'll get a line like `FURN: (FE012800) 'My Car'`.
3. Enter `player.placeatme FE012800`, with your own number.
4. Close the console, look at the car and press E. The prompt should say **Drive**.

It should drive like our coupe. If it doesn't, go to [It doesn't work](#it-doesnt-work) before part 2.

The JSON is read only when the game starts, so restart the game after every change to it.

## Part 2: use your own model

Keep the `MyCar.nif` from part 1 as the base. It already has the parts that are annoying to make: the collision, the
physics flags and a node for each wheel.

### 1. Prepare it in Blender

- The nose points along +Y and the roof along +Z.
- The ground is at Z = 0, and the middle of the vehicle is at X = 0, Y = 0.
- 70 units in the game is 1 meter. The coupe is about 205 wide, 490 long and 120 high.
- Separate the wheels from the body. Each wheel has to be its own object.
- Write down where the center of each wheel is (X, Y and Z). Left wheels have a negative X.
- Then move each wheel so that its center is at 0, 0, 0. If it isn't centered, it wobbles.
- Apply all rotation and scale, then export the body and the wheels as Fallout 4 NIFs. If your four wheels look the
  same, one wheel file is enough.

Paint and textures work as they do for any Fallout 4 model.

### 2. Put it in the coupe's NIF

Open your `MyCar.nif` in NifSkope. The list on the left looks like this:

```
NiNode Coupe01
  BSXFlags BSX               keep
  bhkNPCollisionObject       keep (the collision)
  BSTriShape Coupe01:...     delete: the coupe's body (there are several)
  NiNode WheelFL             keep the node, delete the BSTriShape inside
  NiNode WheelFR             same
  NiNode WheelRL             same
  NiNode WheelRR             same
  NiNode SteeringWheel       delete
  NiNode B21Veh_...          delete all of these
```

1. To delete something, right-click it and choose **Block > Remove Branch**.
2. Open your body NIF in a second NifSkope window. Right-click its shape and choose **Block > Copy Branch**. Back in
   `MyCar.nif`, right-click the top node and choose **Block > Paste Branch**.
3. Paste a wheel onto each of the four wheel nodes the same way. The names are front left, front right, rear left and
   rear right.
4. Click each wheel node and set its **Translation** to the wheel center you wrote down.
5. Don't rename the wheel nodes: the JSON looks for those names.
6. Save.

### 3. Check the collision

The collision is the invisible shape that hits walls. Yours is still the coupe's: 205 wide, 486 long, and from 27 to
122 above the ground. If your vehicle is about that size, skip to the next step.

Otherwise make a new one with modkit. NifSkope can't. In a command prompt, in the folder with your NIF:

1. Open the file. This prints a session id:

   ```
   modkit nif open MyCar.nif
   ```

2. List its parts, and note the id of each **body** shape:

   ```
   modkit nif inspect --session SESSION_ID
   ```

3. Fit the collision to those ids. Never include the wheels:

   ```
   modkit nif collision SESSION_ID --node 0 --shape-type convex_fit --source-blocks 3,6 --layer ANIMSTATIC --replace
   ```

4. Save and close:

   ```
   modkit nif save SESSION_ID
   modkit nif close SESSION_ID
   ```

Two rules decide whether it drives:

- The collision must not reach the ground. If it does, the vehicle sits on its belly and the wheels hang in the
  air. Leave out anything below the wheel centers. If your body hangs lower than that, split the low part into its own
  object in Blender, so you can leave its id out.
- The layer must be `ANIMSTATIC`. With any other layer it may not move at all.

### 4. Update the record

In FO4Edit, open your furniture record again:

- OBND (Object Bounds): your model's smallest and largest X, Y and Z. Z1 is 0 when the tires touch the ground. A
  parked vehicle stands on this number.
- SNAM (Marker Parameters, Offset X, Y and Z): where the driver sits. The coupe's is -33.9, -4, 18: a little left
  of the middle, 18 above the ground. It takes a few tries. Z is roughly where the seat's floor is, not the cushion.

### 5. Update the JSON

- `radius` and `width`: measure your wheel in game units and multiply by 0.0142875. A wheel with a radius of 28 units
  is `0.4`.
- `mass`: a small car is about 1000, a van 2500, a truck 8000.

Restart the game, spawn a new one and drive it.

## Tuning

Change one number at a time, restart, and drive.

| You want | Change |
|---|---|
| A faster top speed | Raise `top_speed_kmh`. If it never gets there, raise `max_torque` too. |
| Quicker acceleration, better climbing | Raise `max_torque`. If you double the `mass`, double this. |
| Sharper steering | Raise `max_steering_angle_deg`. |
| Steadier steering at speed | Lower `max_speed_full_steering_angle_kmh`. |
| More grip | Raise `friction`. Around 1.2 is normal. Too much makes it tip over. |
| Less body roll in corners | Lower `torque_roll_factor`. |
| Softer or harder springs | `suspension_sag` and `suspension_strength`, together (below). |
| Less bouncing | Raise both `damping_` numbers. |

**Springs:** for a four-wheeler, `suspension_strength` = 3.7 ÷ `suspension_sag`. So a sag of 0.1 goes with 37, and a
softer 0.15 goes with about 25. Keep `suspension_length` at least 0.05 more than the sag. With six wheels, use 2.5
instead of 3.7.

## Adding the extras

Paste any of these under the `editor_id` line. All of them are optional.

```
"fuel_type": "coolant",
"health": 800,
"trunk": 100,
"sounds": {
  "horn": { "start_sndr": "B21_Vehicles.esp|000833" },
  "motor": { "start_sndr": "Fallout4.esm|116872", "stop_sndr": "Fallout4.esm|116873", "rtpc": "rpm" }
},
"fx": {
  "headlight": "Fallout4.esm|22B18F",
  "lamps": { "at": [[-76, 199, 39], [76, 199, 39]] }
},
```

| Line | What it does |
|---|---|
| `fuel_type` | `"coolant"`, `"oil"` or `"fusion_core"`. Remove the `"fuel": false` line when you add it. |
| `health` | How much damage it takes before it blows up. Without it, 1000. |
| `trunk` | Gives it a trunk that holds this much weight. |
| `horn`, `motor` | Our car horn and one of Fallout 4's engines. |
| `fx` | Headlights. `at` is where the lamps are on your model. |

Guns, a steering wheel you hold, a passenger seat, paint jobs, trailers, boats and aircraft are all in
[CUSTOM_VEHICLES.md](CUSTOM_VEHICLES.md). You can also read ours: every vehicle's file is in
`Data\F4SE\Plugins\B21_Vehicles`. Don't edit those, copy from them.

## It doesn't work

Look at the log first. It usually tells you what's wrong:

```
Documents\My Games\Fallout4\F4SE\B21_Vehicles.log
```

Search it for your file name, then for your `editor_id`. This is a healthy start:

```
vehicles: MyMod.json: 1 vehicles, 0 paint lists, 0 malformed
vehicles: MyMod_MyCar FE012800: 4 wheels, 0 seats, 1500 kg
```

`0 seats` is fine: it counts passenger setups. Ignore lines about `B21_Vehicles76.esp` and `B21_VehiclesNV.esp` too.
Those vehicles need a converted game.

### It stays a chair

The prompt says Sit, not Drive.

| The log says | Fix |
|---|---|
| Nothing about `MyMod.json` | It's in the wrong folder, inside a BA2, or really named `MyMod.json.txt`. It must be a loose file. |
| `is not a JSON object` | There's a typo in the file. Paste it into any online JSON checker. Usually it's a missing comma, or one too many. |
| `1 malformed` | The file reads fine, but the vehicle is wrong. Every wheel needs a `node` and an `axle`, you need at least one wheel on axle 0 and one on axle 1, and `mass` and `radius` must be above 0. So must `suspension_strength` and `top_speed_kmh` (or give `primary_transmission_ratio`), `suspension_sag` can't be negative, and there are at most 16 `gear_ratios`. |
| `is not a loaded FURN` | `MyMod.esp\|000800` is wrong, or the plugin isn't enabled. |
| `its model ... is not installed` | The path in the record's Model field doesn't match where the NIF is. |

### You can get in, but it won't move

| What you see | Fix |
|---|---|
| Log: `has no wheel node WheelFL` | That name isn't in your NIF. Check the spelling, capitals included. |
| Log: `has no bhkNPCollisionObject on its NIF root` | The collision was deleted, or isn't on the top node. Do the collision step again. |
| Log: `chassis body has no dynamic motion` | The collision isn't on layer `ANIMSTATIC`. Do the collision step again. |
| The game says it needs coolant, oil or a fusion core | Carry some, or put `"fuel": false` back. |
| The engine revs but nothing happens | The collision reaches the ground, so the wheels can't. Make it shorter at the bottom. |
| It can't climb a hill | Raise `max_torque`. |

### It sinks, floats or drops

| What you see | Fix |
|---|---|
| The wheels are in the ground while parked | Z1 in the record's Object Bounds should be the bottom of the tires. |
| It drops or rises when you get in | The springs don't match. See the spring rule under [Tuning](#tuning). |
| It rides too high or too low | `radius` is wrong. It's in meters: multiply game units by 0.0142875. |

### It rolls over

Try these in order: lower `friction` to 1.0, lower `torque_roll_factor` to 0.1, lower `max_steering_angle_deg`. If it's
still tippy, your collision is probably too tall. Refit it without roof racks, cargo and antennas.

### The wheels look wrong

| What you see | Fix |
|---|---|
| A wheel wobbles or swings in a circle | Its mesh isn't centered on its node. Center it on 0, 0, 0 in Blender and paste it again. |
| The wheels don't turn at all | They're still part of the body mesh. |
| The wrong wheels steer | `steers` is on the wrong lines in the JSON. |
| They roll backward, or it drives sideways | The nose doesn't point along +Y. Turn the model, apply the rotation and export again. |

### A change did nothing

- Restart the game. Loading a save doesn't reread the file.
- Numbers and `true`/`false` must not be in quotes. `"mass": "1500"` is ignored.
- A misspelled setting is ignored without a warning.

## Sharing your vehicle

- Upload the three files. List Fusion Vehicles as a requirement.
- You can pack the model and textures into a BA2. The JSON must stay loose.
- Use your own folder and file names. A JSON named like one of ours replaces ours.
- Only use models you're allowed to share.
