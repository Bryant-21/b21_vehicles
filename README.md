# Fusion Vehicles: Havok cars, planes, boats and tanks

Drive the cars, trucks, motorcycles, boats, tanks and aircraft of Fallout 4. Get in, press W and go. Restore a wreck you
find on the road, fill it up, put your junk in the trunk and take your companion along. If your favorite ride isn't
here, you can [add your own](docs/adding-vehicles.md) without scripting.

- [Install](#install)
- [Your first drive](#your-first-drive)
- [Controls](#controls)
- [Vehicles](#vehicles)
- [How it works](#how-it-works)
- [Make your own vehicle](#make-your-own-vehicle)
- [Questions](#questions)
- [Settings](#settings)

## Requirements

- Fallout 4 Old Gen 1.10.163, Next Gen 1.10.984 or the latest Anniversary Edition (1.11.x). Next Gen 1.10.980 is not
  supported.
- F4SE and Address Library, for your version of the game.
- [Fusion Framework](https://github.com/Bryant-21/fusion-framework-fo4) 4.1.0 or later.

You can also use these, but don't have to:

- Fusion HUD shows your vehicles on the compass, and lists them on the Pip-Boy's STAT > FLEET tab.
- Fusion Map shows them on the map, and lets you plan routes for the Airship.
- B21 Condition adds repair kits.

## Install

1. Install the requirements above.
2. Install Fusion Vehicles with your mod manager. Its installer asks whether you want the ship interiors
   (`B21_VehiclesPrydwen.esp`, a load order slot) and whether raiders use vehicles. `B21_Vehicles.esp` is a light plugin, so it doesn't use one up.
3. Start the game through F4SE.

The mod's files are all named `B21_Vehicles`. That's normal.

## Your first drive

The quick way, with the console:

1. Go outside, somewhere flat with some room.
2. Open the console (`~`) and enter `help Coupe 4`. Find the `FURN` line and its id.
3. Enter `player.placeatme` and that id, then close the console.
4. Get some coolant. Coolant pumps have it: look at one and press R. Or skip fuel altogether: pause menu, FUSION
   SETTINGS, Vehicles, turn off Fuel.
5. Look at the coupe and press E to get in. W drives, S brakes and reverses, A and D steer.
6. To get out, stop and hold E.

`help B21_Veh 4` lists every vehicle.

Without the console: find a burned-out car, look at it and press your VATS key (Q by default), then choose Restore. It
takes a lot of scrap: about 40 steel and 15 rubber for a coupe, plus some oil, gears, screws and circuitry. See
[Restoring wrecks](#restoring-wrecks).

## Controls

| Key | Gamepad | Does |
|---|---|---|
| E | A | Drive (on foot) |
| R | X | Vehicle menu (on foot); headlights, the Airship's spotlights (driving) |
| Q | LB | Salvage (on foot, aiming at a wreck): your VATS key |
| W / S | left stick | Accelerate / brake, then reverse |
| A / D | left stick | Steer |
| Space | RB | Handbrake (Y with jet boosters fitted) |
| C | left stick click | Hop: a motorcycle or bicycle jumps with both wheels, a car lifts its front wheels |
| Space | Y | Climb, or nose up in a plane |
| U | D-pad down | The Airship's emergency stop |
| P | D-pad up | Plan a route at the Airship's helm (with Fusion Map) |
| Ctrl | LB | Descend, or nose down in a plane |
| Z / C | D-pad left / right | A plane's rudder |
| Shift | RB | Fly fast in a vertibird; boost in the hover car or with jet boosters |
| Left click | RT | Fire the selected weapon; grab or drop a loose object or a parked vehicle with the crane's hook, the Heavy Lift's winch or the UFO's beam; hook or set down a vehicle with the tow truck; switch the street cleaner's vacuum on or off |
| Q | D-pad | Switch weapon |
| Z | D-pad left or right (hold) | Work the lift, tipping bed or crane boom (hold); lower or raise the Car Ferry's ramps |
| L | A, tapped | Land the vertibird or the Airship; switch the hover car to flight mode, and land it again; dock an aircraft near the Airship; park in a free bay of a garage, carport or other workshop item, or moor the Airship at its tower (shown when one is near) |
| G | Back, held | Switch between the driver's seat and a gun you can take over (a Military Jeep's, a Gun Trailer's, a door gun) |
| H | right stick click | Horn |
| V | Back | First person / chase view (hold V and turn the mouse wheel: the chase distance) |
| U, held | D-pad down, held | Get unstuck, below 20 km/h |
| E, held | A, held | Get out, below 5 km/h (the Airship's helm at any speed: onto its deck) |

While you drive, the keys the vehicle answers to are listed on the screen, in the HUD style.

Every driving key can be changed, keyboard and controller, with separate land, air and sea sets: Fusion Settings >
Keybindings, or the Controls page of the Vehicles settings. They are saved in `FusionUI.toml`. The engine on/off key
has no button until you give it one.

On a gamepad the triggers layout is the default: RT accelerates (in a rotorcraft or the Airship, climbs), LT brakes and
reverses, the left stick only steers, RB fires, LB aims and Y is the handbrake. The table's Gamepad column is the
standard layout, which Gamepad layout on the settings page brings back.

You can fast travel while driving using the Pip-Boy or Fusion Map, within the same world. The usual travel restrictions
still apply. Outdoors you return to the driver's seat of the same vehicle. Indoors, or in another world (Far Harbor,
Nuka-World), you arrive on foot and the vehicle stays where you left it.

Cars and aircraft need clear ground nearby, boats need suitable water, and the Airship hovers above
the destination. If there's no safe spot, the vehicle stays behind. Undock aircraft and unload the Car
Ferry before traveling.

## Vehicles

These come with the mod:

- Cars and trucks: coupe, Atomic V-8, Cherry Bomb, station wagon, Pick-R Truck, Military Jeep, Military Transport Truck, van, Zip, Flea, truck (alone or with its
  trailer), bus, Caddy (a golf cart; its roof is a mod)
- Two and three wheels: motorcycle, Road Hound (a vintage motorcycle), moped, monowheel (you ride inside its one big
  wheel), Scout 77 (a moped you pedal when its oil runs out), bicycles (a cruiser and two city bikes, one with a rear
  rack; a wire basket is a mod), tricycle
- Work and military: tractor, forklift (its forks lift), street cleaner (its vacuum pulls loose items into its trunk), Megaloader, crane, APC, tank, Vintage Tank (a Sherman with a cannon and a coaxial machine gun)
- Aircraft: StingRay, vertibird (door guns are a mod), Heavy Lift Vertibird, Hoodlum (Ka-26 helicopter), UFO, the Airship (a Prydwen you can walk the deck of in flight), Pocket Carrier (a small airship with a launch deck)
- Boats: fishing boat, trawler, tugboat, rowboat, speedboat, motorboat, salvage ship, swan boat, car ferry (carries your parked vehicles), the USS
  Constitution (it also flies on its rockets), and two submarines: the Yangtze, and the USS Democracy with Far Harbor

### Fallout 76 and New Vegas vehicles

If you converted Fallout 76 or New Vegas to Fallout 4 with [BACUP](https://github.com/Bryant-21/bacup), you get more.
BACUP installs the plugins for them, `B21_Vehicles76.esp` and `B21_VehiclesNV.esp`. Without a conversion you don't need
those and won't see these vehicles.

- Fallout 76:
  - cars and trucks: police car, off-road vehicle, the Pegasus, limousine, raider limousine, raider truck with its trailer, fire truck, cement mixer (its drum turns), tow truck (it tows other vehicles), ambulance, GNN news van, shuttle bus, airport tram, golf cart, hover car, camper truck
  - bikes: dirt bike, classic motorcycle, bicycle
  - work vehicles: dump truck, haul truck, skid loader, wheel loader, industrial tractor, shop vac
  - military: Army APC (tracked, with a turret)
  - aircraft: biplane
  - boats: jet ski, jet boat, canoe, houseboat
- New Vegas:
  - cars and trucks: sedan, patrol car, rocket car, pickup, semi truck, fire truck, army truck, flatbed, front loader, golf cart
  - bikes: motorbike
  - aircraft: bomber, fighter jet, prop plane, vertibird
  - boats: rowboat, cabin cruiser, fishing boat

If you converted Fallout 3 too, you also get the City Liner bus. The Capital Wasteland's cars, rocket cars,
motorcycles, semis, army trucks, fighter jets and Adams Air Force Base's vertibirds can be restored into New Vegas's.

## How it works

You can pilot the Airship, the Pocket Carrier and the submarines in power armor. Step out of it for everything else.

### Fuel

- Most vehicles burn Coolant. The motorcycles, the moped, the monowheel, the Scout 77, tractors, forklift, street cleaner, Military Jeep and Vintage Tank burn Oil, and so does any with an Oil Engine. The tank, APC and
  aircraft run on a fusion core, except the biplane, the bomber and the prop plane, which burn Coolant. The bicycles, tricycle, rowboat, canoe and swan boat need nothing.
- Getting in fills the tank from your inventory, up to 10 units; a fusion-core vehicle takes your most charged core.
  An empty tank refills itself the same way. With nothing left, the engine dies.
- A full tank lasts a car about 24 minutes flat out, and idling uses very little.
- Only a running engine burns fuel. It stops by itself after 10 seconds at a standstill with no control touched, and starts
  again as soon as you touch one. Getting out stops it too, so a parked vehicle keeps its fuel.
  A hover car or an aircraft in the air needs its engine to stay up, and a fitted Heater needs it for the warmth, so those
  keep burning while you sit in them.
  The engine starts when you get in. With Turn Vehicles On Automatically off (`bAutoEngine`) you start it with the Engine key,
  which you bind in Vehicles > Controls; a message tells you when you try to move with the engine off.
- Coolant comes from coolant pumps: look at a pump and press R (Collect). Each pump gives 1 to 25 Coolant once a game
  day. The hanging arm of a Red Rocket "Fast Coolant Recharge" arch counts as a pump too.
- You can also make Coolant at a Chemistry Workbench under **Utility** from 2 acid and 1 plastic, or buy it: general stores
  always have 10 after they restock.

### Health

- Gunfire, explosions and melee wear a vehicle's health down, parked or driven. So do crashes: a sudden horizontal
  speed change of more than 54 km/h (61 km/h on leaning bikes). One crash never takes more than half of its health. Bumps, kerbs and
  landings cost nothing.
- Resistances by kind of hit (off by default: Damage resistances in Fuel & Damage): civilian vehicles stop 5% of bullets and energy; military ones (APC, Army Truck,
  vertibirds) a quarter of bullets, though vertibirds take 25% more from explosives; tanks (Tank, Vintage Tank, Army APC) half of
  bullets and a quarter of energy and fire, but take 25% more from explosives. Armor mods stack on top.
- While you ride, the vehicle takes the damage meant for you: all of it in a closed cab, part of it on an open seat.
- A damaged engine vents steam or throws sparks below 65% health, and smokes below 40%.
- Below half health a running engine leaks, up to 15% more oil or coolant, until you repair it. Fusion cores don't leak.
- Below 25% health it burns, and below 20% it burns down.
- At 0 it explodes. Anyone aboard is put out beside it and takes the blast. The wreck stays and can't be driven.
- Wrecked in the air, it falls; wrecked on water, it sinks to the bottom (a boat too). The Airship's wreck stays up.

### Repair

- On foot: R, then Repair.
- It takes B21 Condition's repair kits (a kit restores half the health; an improved kit repairs to 150%, on a whole vehicle too, and what is above 100% wears off first; vertibirds, tanks, the
  Prydwen take improved kits only, two for a full repair; with Condition's separate kits on, only its vehicle repair kits), or scrap as a
  workbench takes it: steel, rubber, oil, gears, screws, circuitry. Junk counts for what it scraps into.
- Scrap repairs as far as your parts reach. A car's full repair is about 20 steel, 8 rubber, 4 oil, 4 gears,
  8 screws and 2 circuitry. Bigger vehicles take more.
- A wreck can be rebuilt only by one full repair at once: a full repair's kits or its scrap.
- A repair that would leave the vehicle burning is refused.

### Restoring wrecks

- The burned-out hulks of a vehicle's model in the world can be brought back: Salvage (your VATS key, Q or LB by
  default), then Restore.
- It costs two full repairs' scrap at once, plus fusion cores for the tank, APC, vertibird and Flea.
- The wreck becomes that working vehicle where it stood, in a matching paint, else a rusty one.
- That goes for the forklifts, farm tractors and rowboats standing around too, and for the vehicles standing in a converted
  Appalachia, New Vegas or Capital Wasteland. A boat goes on the nearest water.
- Hulks built into the game's precombined meshes (most of the static ones along the roads) can't be hidden: the hulk
  stays, and the vehicle is set down on clear ground beside it.
- World placement, an option of the installer (ticked unless you clear it), stands 74 wrecks of this mod's own vehicles around
  the world, to loot and restore as any other: bikes, mopeds, motorcycles, Caddies, monowheels, vintage tanks, Military Jeeps and Hoodlum
  helicopters. One ESL a map: `B21_VehicleWrecks_Commonwealth.esl` (54), `B21_VehicleWrecks_FarHarbor.esl` (10) and
  `B21_VehicleWrecks_NukaWorld.esl` (10). A restored wreck never comes back. Removing an ESL takes its wrecks away and
  leaves the vehicles you restored.

### Looting wrecks

- The same hulks can be searched: Salvage, then Loot. E takes from the quick-loot list as from any container.
- A wreck's contents are rolled once, when it is first searched, at your level: usually coolant, junk, a piece of
  clothing, a low-level weapon, and sometimes a pistol or ammo. Military wrecks (tank, APC, army truck, Military Jeep) can also hold a
  gun, armor, ammo and shells. What you leave stays in it.
- Other mods' weapons and clothes show up in wrecks when they add themselves to the vendors' leveled lists. To add
  items to wrecks only, add them to `B21_Vehicles.esp|000946` (weapons) or `|000945` (apparel).

### Trunk, horn and name

- On foot, R opens the vehicle menu:
  - Trunk: storage, limited by weight. A car holds 100, a truck 400.
  - Customize: the horn. Paint is a garage's work (Vehicle mods, below).
  - Rename: a name of your own.
  - Restore: a clean paint for a rusty one, for paint cans, acid and coolant.
- A wrecked vehicle keeps what is in its trunk.

### Vehicle mods

- At any garage terminal (bike rack, carport, garage, motor pool, helipad, landing strip, pier, or a terminal on its own) the **Modify** tab lists your vehicles parked
  there (near it, at a terminal on its own). Pick one, then a slot, then an option: its model turns beside the list with the option on it, and the numbers show what changes.
  The Airship is bought, modified and recalled at its mooring tower's terminal, and the aircraft in its docks at its Vertibird Terminal: the same menu, without Store. A recalled Airship flies to the tower.
- Parts are paid in materials from the settlement's workbench and those its supply lines reach first, then from what you carry, then from Fusion Framework's shared stash if it is on (outside a settlement: what you carry, then the stash; repairs and restores count the same way); the better ones need a perk: Gun Nut 1 for the saw blades,
  2 for machine guns and wing bombs, 3 for flamethrowers, 4 for miniguns, rockets, door guns, the APC's turrets, the gun trailer and the gun cart; Armorer 1, 2 and 3 for
  light, medium and heavy armor; Science! 2 for boosters and the racing engine, 4 for jump jets; Blacksmith 1 for oil engines, off-road suspension and the other
  trailers and carts (not the motorcycle trailer), 2 for the tuned engine and sport suspension.
- Taking a part off gives you the loose part, in a crate with a steering wheel on the lid, to fit on another vehicle or sell. Fitting one takes
  the part in place of the materials and needs no perk. Trucks, tanks and ships take several of the engine, suspension, wheel and armor ones.
- **Door guns** turn the Vertibird into the gunship: the side doors come off and a minigun goes in each doorway, for your companions. The
  gunship is no longer sold on its own; one you already have stays as it is.
- **Wing bombs** go on any plane without bombs of its own: one under each wing. Fire drops one, and it is replaced after about ten
  seconds.
- **Paint** (and a trailer's): 2 adhesive and 2 oil, junk counting for what it scraps into. `bPaintCost = false` makes it free.
- **Engine:** Tuned (15% more power), Racing (30% more power, burns half as much fuel again) or, for cars, trucks and small motors that burn coolant or fusion cores, an Oil Engine: it burns Oil, with other engine sounds, a fifth less power
  and 15% less top speed. What is left in the tank stays, as oil. **Suspension:** Sport (lower, stiffer) or Off-Road (raised, softer). **Wheels,** on anything
  that stands on them, from bicycles to aircraft. Off-Road Wheels: 12% more grip and 5% less top speed; cars and trucks get 6% bigger ones and stand 12 cm higher.
  **Monster Truck Tires** fit the Pickup, Coupe, Sedan, Sports Car, Station Wagon and 76 Camper Truck. The kit raises the suspension 118 cm and fits tires 72% taller than stock.
  You get 18% more grip and lose 15% of top speed. Remove any trailer first because the lift puts the hitch too high.
  Racing Slicks: 20% more grip and 4% more top speed, and 15% more fuel burned. Whitewall and Cream Steel ones are lighter and faster with less grip; Army, Truck and Farm ones are heavier and slower
  and take 12%, 6% and 5% off all damage, the Farm ones with 8% more grip. Worn Whitewalls are for their looks. These are not for bikes, which have their own: Wire (lighter, 6% faster,
  8% less grip), Scout 77 (spoked: 3% faster, 4% less grip) and White Steel (5% more grip). Not on tracks, boats, the Tram, the 76 Biplane, the UFO or the monowheels, whose tire is an off-road one already. A trailer or cart wears the wheels of whatever pulls it.
- **Military Jeep:** its back takes the passenger bench, Cargo (150 trunk instead of 100) or an M2 .50 Caliber for you or a companion. The windshield folds, and a spare tire and a gas can strap on.
- **Military Transport Truck:** two seats in the cab and six on benches in the back, where companions in power armor can sit too. Troop Bed picks an open bed or a canvas top. It carries 500.
- **Flag:** eleven flags on a pole, for the Military Jeep, Military Transport Truck, Pick-R Truck, Coupe, Atomic V-8, Station Wagon, Cherry Bomb and Van.
- **Open Caddy:** a roof. **Bicycle, City Bicycle and Rack Bicycle:** a wire basket. The baskets hold more.
- **Hitch** (motorcycles, the moped and the Scout 77): Dogmeat's Cart, which comes when a dog does, No Trailer, or one always hitched: a Cargo Wagon, whose load is in the vehicle's trunk, a Companion Cart with a seat, or a Gun Cart with a minigun or an M2.
- **Scrap armor,** on cars, vans, trucks, buses, motorcycles, mopeds, golf carts, the monowheel, work vehicles such as tractors and forklifts, and the raiders' boats (Trawler, Speedboat, Motorboat and Salvage Ship): Light (15% off all damage), Medium (25%) or Heavy (40%), each heavier and slower than the last. Every vehicle has
  its own plates, bars and spikes. Not on what is armored already.
- **Weapons,** one at a time, on most of the same vehicles: Machine Guns, Front Flamethrowers or Front Saw Blades (hold Fire to spin them; they cut like a Ripper, Strength and Big Leagues included) on the front, Roof Miniguns or Roof Rocket Launchers
  on a turntable on the roof. They come in pairs that share one gun's rate of fire. Motorcycles have one small Machine Gun, bicycles nothing. A vehicle without a good place for one does not list it.
  Every gun you fire loads its own ammo from your inventory or the trunk: .50 caliber for the M2, 5.56 for machine guns, 5mm for miniguns (the vertibirds' too), Flamer Fuel, Missiles for
  rockets and wing bombs, Mini Nukes for the bombers. Guns your companions man need none.
- **Jump Jets** (Space) or **Jet Boosters** (hold Shift), on most cars, vans and trucks.
- **Motorcycles:** Leather Saddlebags (more trunk) or Mini Boosters (hold Shift), where the bike has room for them.
- **Trailers** (pickup, Military Jeep, sedan, coupe and van): the pickup bed (150 more trunk); the same with a minigun or an M2 in it; a Cargo Trailer (300 more trunk); a Companion Trailer (four seats, and
  room for two who stand); a Motorcycle Trailer, which a motorcycle or bicycle parks on with the Land key or from the menu. Behind a vehicle with jump jets each has its own.
- **Truck trailers** are garage options for the Truck, Truck and Trailer, and 76 Raider Truck. The Standard Trailer doubles storage from 400 to 800. Up to four companions can crew the Battle Trailer's two miniguns and two rocket launchers behind sandbags. The M2 Battle Trailer has .50 caliber guns in place of the miniguns.
  To load the Flatbed Trailer, brake to a stop on level ground. Press **Z**, tap left or right on the D-pad, or choose **Lower or raise the ramps** in the truck menu.
  Drive one vehicle fully onto the deck, clear of the hinge, and get out to secure it. Pulling away raises the ramps automatically. Lower them fully before backing off.
- **The gun** of a Military Jeep, Gun Trailer or Gun Cart is a companion's, or yours: G (gamepad: hold Back) takes you to it and back. A humanlike companion aboard tries to hold your speed and heading meanwhile.
- **APC:** a tank turret or a flame turret in place of its own.
- **Boats:** a **Bow Gun** for the Trawler, Fishing Boat, Tugboat and Motorboat, a **Stern Gun** for the Trawler and Motorboat, and a **Port Gun** and **Starboard Gun** on the Salvage Ship's wheelhouse roof. Each is an M2 .50 Caliber or a missile launcher, or a minigun on the first three. A companion aboard mans it while you steer, or G (hold Back) takes you to it.
  The Trawler also takes Roof Miniguns or Roof Rocket Launchers and the Fishing Boat and Motorboat Machine Guns, fired from the wheel. Tuned and Racing Engines make any motor boat faster, and all six fly the flags.
- **The Airship** (at its mooring tower): a **Launch Deck** on top, where three aircraft park and take off straight ahead with no docking flight (climb to go;
  one parked in front has to go first; **Go up to the Launch Deck** and **Go down from the Launch Deck** in the Airship's vehicle menu take you there and back); a **Cargo Hook** under the gondola that carries any vehicle the Heavy Lift can (fire to hook and drop); and
  a gun at each corner of the deck, each its own choice of **M2 .50 Caliber**, **Railing Minigun**, **Railing Missile Launcher** or **Bomb Chute**, that companions aboard man
  while you fly. G (hold Back) takes you to a gun or missile launcher; from a bomb chute companions drop bombs on enemies below, leading them by the
  ship's height and speed.
- The roofed Caddy and the Basket Bicycle are no longer built; the ones you have stay.
- Mods stay on through wrecking and repair. A wreck does not show them.

### Your vehicles

- A vehicle is yours from the first time you drive it, one you build or restore at once.
- With Fusion HUD it shows on the compass within about 500 m. With Fusion Map it shows on the map.
  Each vehicle has its own outline there.
- With Fusion HUD's Pip-Boy tabs on, STAT > FLEET shows where each one is, its condition, fuel, cargo and crew.
- Build a place for them at a settlement workbench, under the Vehicles tab: a bike rack, a single or double carport, a single or large garage, a
  motor pool, a helipad, a large helipad (the Brotherhood's, 22 m across, with room for the Heavy Lift Vertibird), a landing strip, a pier or a long pier
  (for the Constitution and the USS Democracy). The Airship has its own mooring tower (below). Its terminal builds vehicles that fit it. A garage's big door opens by itself when someone comes near;
  its terminal is inside, by the side door (E).
- Build a vehicle trader's stand there and assign a settler to it: they sell vehicle mod parts, tank ammo and a parachute, and repair kits if you have B21_CND. It needs Local Leader 2 and 600 caps.
- A traveling vehicle trader visits the settlements you own that have a caravan trading post and a clear way in. At the parked pickup, Trade opens the game's
  trade window (mod parts, fuel, coolant, oil, antifreeze, junk, tank ammo, a parachute, four vehicles, and repair kits if you have B21_CND). A vehicle you buy is delivered near the truck. The trader stays at least six game hours, and comes again two to four game days later.
- The landing strip takes planes as well as vertibirds and helicopters. It is 22 m wide and 66 m long, so it needs a large settlement.
- At any garage terminal, the **Store** tab puts a vehicle parked near it away, with its trunk, mods and paint, and takes it out again. The **Recall**
  tab brings any vehicle of yours that the place can build there, stored or not, from wherever it is: helicopters come to a helipad or landing strip, planes to a
  landing strip, boats to a pier, cars to a carport or garage, bikes to a bike rack too, anything on the ground to a motor pool. A vehicle's trailer comes with it.
- Your companions, Dogmeat and Fusion Teams members included, ride along in vehicles with room for them. In vans, tanks, ships and the like the whole team fits: whoever has no seat rides in the back, out of sight. Fusion Teams members left behind come to you when you get out. With Fusion Teams you can also order a companion into one vehicle, a tank for example: they drive it, man its gun or take a seat, and stay in it. Companions told to wait stay put.
- In the vertibird gunship, or a vertibird with door guns, up to two humanlike companions (humans, ghouls, Nick Valentine) near you man the door miniguns and shoot enemies on their side.
  With Fusion Teams, team members do too.

### Stuck, rolled over, flooded

- To get unstuck, hold U below 20 km/h. The vehicle is moved upright to the last place it drove through cleanly, else
  to the nearest clear spot.
- A tipping vehicle is pushed back upright and levels itself in the air. A vehicle already on its side or roof needs U.
- Water up to the engine floods a vehicle, and its riders are put out on dry land. A parked, flooded vehicle offers
  Reset, which moves it to dry ground. Boats float, and the hover car hovers over water.

### Aircraft and boats

- **Lifting vehicles**: the crane's hook, the Heavy Lift's winch and the UFO's beam pick up parked vehicles, wrecks and attached trailers.
  - Bring the hook close over the vehicle's roof, or hover the UFO over it, and left click (RB, or RT on the standard layout). Press again to let go.
  - The **Heavy Lift Vertibird** has one pilot seat, four rotors and paired wheels on each rear leg. Hover with the open bay over the load and left click (RB, or RT on the standard layout). Four cables lower the magnet and reel in the load on contact. Press again to cancel or release. Let the magnet retract before docking. The wings fold and the tail hook extends to meet the Airship arm.
  - The UFO's beam shows as a cone of light while it holds something, and for a moment when you press with nothing to take.
  - Let go, it comes down and stands upright on the ground, or floats if it is a boat in deep water. The drop does it no damage. You can't drop it onto another vehicle.
  - The crane takes cars, vans, bikes and small boats: nothing wider than about 3.8 m or higher than 3.5 m. The Heavy Lift takes loads up to about 12.9 m wide and 5.4 m tall, including a parked UFO. The UFO takes any size.
  - None of them can pick up the Airship, the Car Ferry, the USS Constitution, the submarines, a vehicle with someone in it, an aircraft docked at the Airship, or one under a roof (a carport's or garage's too).
- **Towing** (the Fallout 76 tow truck): back up to the front or rear of a parked vehicle, stop close to it and left click (RB, or RT on the standard layout). The boom comes down, hooks it and lifts that end; the other wheels roll along. Left click again sets it down.
  - It tows cars, vans and trucks up to 9 tonnes: broken-down, out of fuel, wrecked or your own. They keep their owner, fuel, damage, trunk, mods and paint.
  - It stays hooked when you get out, save and load, fast travel or drive to another area. Storing, parking at a garage or losing the truck lets it go.
  - It can't tow aircraft, boats, bikes, hover cars, a vehicle with its own trailer, or one with someone in it. Old wrecks have to be restored first.
- Planes (StingRay, biplane, bomber, jet): W taxis, slowly. Hold W and Space together to take off (gamepad: throttle and Y, or RT with the stick pulled back); A/D bank. The landing gear
  goes up and down by itself. The flaps come down at low speed or with the air brake (S).
  - Place one in the air with Fusion Tools (hold Alt to raise it), look at it and press E: you start in flight.
  - In the air the throttle stays where W leaves it until S closes it. Let go of the other keys and it slowly levels itself.
  - Hold A or D to roll right over. Hold Space to loop, with speed and height to spare. Z and C work the rudder.
  - To turn, tap A or D to bank; add Space to tighten it.
  - Hard turns cost speed. Too slow, the plane stalls and the nose drops: let it dive, then pull up.
- Vertibirds and the helicopter: the rotors spin up for 2 seconds after you get in. Space climbs, Ctrl descends, W/S/A/D fly,
  L lands. Let go of W and it drifts on, slowing down; S brakes. With no fuel left in the air, it comes down where it is.
- Emergency parachute: made at a Chemistry Workbench under Utility from 12 cloth, 4 leather, 3 steel and 2 adhesive, or bought from either vehicle trader, and worn in the backpack slot.
  - Hold E to bail out of a plane or rotorcraft, then press Jump to open it. It opens by itself if your aircraft is destroyed in flight. Steer with the movement keys.
  - Once it is fully open, hold Jump for half a second to cut it loose: you fall. It can be used again after landing.
- The Pocket Carrier: bought at a mooring tower for 7,000 caps, four fusion cores and scrap. It has two crew stations, one aircraft berth and a launch deck, cruises at 85 km/h and
  boosts to 135. You can own it beside the Airship. With `B21_VehiclesPrydwen.esp` its deck hatch leads to a cabin with a bed, a workshop and storage.
- The Airship:
  - Space climbs, Ctrl descends, W/S/A/D fly, Shift flies fast, L lands.
  - It keeps moving when you let go of W, and slides wide through turns. Hold S to slow it down, or press U (D-pad
    down) for an emergency stop.
  - Hold E to leave the helm at any height. The ship flies on without you, so stop it first if you want it to stay. It
    still brakes for what is ahead. Loading a save stops it.
  - To dock an aircraft, fly a vertibird, gunship, Heavy Lift, Hoodlum, UFO, StingRay, fighter jet, prop plane or biplane near the Airship's arms and press L (A). The arm takes
    hold of it beside the deck, a vertibird's wings fold, and it moves with the ship. There are four docks. To leave, get in and climb; a plane
    launches into flight.
    The Airship has to be at least 25 m up.
  - To moor it, build an Airship Mooring Tower at a settlement. Near it, "Moor at" shows at the helm: press L (A) and the ship glides in, nose to the tower.
    Walk up the stairs: the first deck is level with the ship's, and the platform at the top has a gangplank to the door in its nose.
    The terminal at the foot (E) calls your airship there from anywhere, or sells you one. Away from the tower, the ship's own
    menu (R) has Return to dock. Use Space to climb away, or S to back out, before you turn.
  - To plan a route (R at the ship or P at the helm, with Fusion Map installed), pick any spot on any world's map. The Airship gets its
    own map marker and a line to the destination. It flies there by itself and holds overhead, so you choose where to land. You can
    walk the deck on the way.
  - A route to another world (Far Harbor, Nuka-World) climbs, counts down 10 seconds, then crosses with you aboard, through a loading screen.
    Your companion comes too. Without you aboard it waits.
  - Taking the helm or R > Cancel route ends the route. The ship only flies while it is near you.
  - Inside: the door at the top of the deck stairs leads to the command deck. Use the ship's wheel there to take the
    helm; leave the helm and you are back inside. The ladder goes down to the main deck, a settlement like Vault 88:
    build at its workbench, scrap the cargo and barricades, put up a recruitment beacon, and settlers sent there are aboard when you next visit. Your own
    Quarters are off the main deck, with lockers, a bed and their own workbench. The door in the ship's nose leads to the main deck. Needs `B21_VehiclesPrydwen.esp`;
    without it both doors lead to your Quarters.
  - The Airship is always on your map with its own icon, and you can fast travel to it.
- Boats: W/S throttle and astern, A/D rudder. A boat turns only while it moves, except the rowboat and canoe.
  The rowboat has a rudder: a companion on its stern bench steers it.
  Getting out puts you on a dock or the shore nearby, else in the water.

## Make your own vehicle

[Make your own vehicle](docs/adding-vehicles.md) is the place to start. You copy our coupe and get it driving under your own
name, then swap in your model. It takes a model, one furniture record and a short text file. You don't write scripts or
code.

Already know the basics? [CUSTOM_VEHICLES.md](docs/CUSTOM_VEHICLES.md) covers every setting: guns, trailers, boats,
aircraft and the rest.

## Questions

### It won't start

It probably has no fuel. Check what it burns under [Fuel](#fuel).

### I'm stuck, or upside down

Hold U.

### The prompt says Sit, not Drive

Check that Fusion Framework is installed and up to date, and that you started the game through F4SE.
`Documents\My Games\Fallout4\F4SE\B21_Vehicles.log` says what went wrong.

### How is this different from ASA Havok Truck Revisit?

ASA moves its trucks with game scripts, so it needs no F4SE DLL.
You build them at a workbench, and they jump, boost and spin. Fusion Vehicles is an F4SE plugin that uses the vehicle
physics already in Fallout 4's engine, with real wheels and suspension. It has more kinds of vehicles, with fuel,
damage and repairs, and you find wrecks to restore or spawn vehicles from the console.

## Settings

Open **Fusion Settings → Fusion → Vehicles** and pick a category on the Overview or sidebar. Controller bumpers cycle through
Handling, Controls, Combat, Riders, Camera & HUD, Fuel & Damage, Garage & Wrecks, Effects and Experimental. Search jumps to individual
settings. A dot marks a change and the reset button beside it restores the default.

Changes are saved in `Data/F4SE/Plugins/B21_Vehicles.toml`. Restart Fallout 4 after changing Vehicle health
or Vehicles shield riders. Other settings apply immediately unless noted. Missing keys use the defaults below. Every key is under
`[Vehicles]` except `sLogLevel`.

Under **Handling**, skidding (`bSkidding`) and standing burnouts (`bBurnouts`) start on.
Rolling burnouts (`bRollingBurnouts`), donuts (`bDonuts`), drifting (`bDrifting`) and surface traction
(`bSurfaceTraction`) start off. Drift assist (`fDriftAssist`) starts at 50%.

First-person camera by model, under **Camera & HUD**, sets the driver's camera height, depth, side position and field of
view for each vehicle model.

If you used a test build, the old combat and health bar switches are ignored. Review the new defaults
under **Combat** and **Camera & HUD**.

* Companion passengers (`[Vehicles] bPassengers = true`) - Your companions ride along in a vehicle's seats, or in its back. Changes the next time you get in.
* Dogmeat's cart (`[Vehicles] bDogCart = true`) - A dog companion rides in a cart behind your motorcycle or moped. Off: no cart, and the dog runs along. Changes the next time you get on.
* Bike mounting animations (`[Vehicles] bBikeAnimations = true`) - You get on and off motorcycles and bicycles with the sit-down and stand-up animations. Off: you are on or off at once, as with every other vehicle.
* Automatic garage doors (`[Vehicles] bAutoGarageDoors = true`) - A garage's big door opens by itself when someone comes near and shuts behind them. Off: you open and shut it yourself, on foot. It never shuts on a vehicle.
* Traveling vehicle trader (`[Vehicles] bVehicleTrader = true`) - A trader drives a pickup to your settlements that have a caravan trading post. Off: no visits.
* Vehicle health (`[Vehicles] bHealth = true`) - Gunfire, explosions and hard crashes wear a vehicle's health down, and at 0 it blows up. Off: vehicles can't be damaged, and wrecks can be driven again. Restart required.
* Health as numbers (`[Vehicles] bHealthNumbers = true`) - The HUD's health meter shows hit points, such as 160/200. Off: a percentage.
* Durability (`[Vehicles] fDurability = 1.0`) - How much damage every vehicle stands, 0.25 to 10: at 2 hits and crashes hurt it half as much, at 0.5 twice as much.
* Damage resistances (`[Vehicles] bDamageResistances = false`) - Vehicles resist kinds of damage ([Health](#health)). Off: every hit counts alike.
* Invulnerable airships (`[Vehicles] bInvulnerableAirship = false`) - Airships take no damage from gunfire, explosions, crashes or fire.
* Vehicles shield riders (`[Vehicles] bAbsorbDamage = true`) - With `bHealth` on, a vehicle takes the damage meant for you and your passenger: all of it in a closed cab, part of it on an open seat (a motorcycle, a jet ski). Crash and fall damage only spares you, since the vehicle already took its own crash damage. Restart required.
* Shelter from radiation (`[Vehicles] fShelterRadiation = 0.5`) - The share of radiation from storms, the Glowing Sea and the ground that riders in an enclosed vehicle are spared, 0 to 1. Food and drink are not covered.
* Turn Vehicles On Automatically (`[Vehicles] bAutoEngine = true`) - The engine starts when you get in. Off: you start it with the Engine key, which you bind in Vehicles > Controls.
* Fuel (`[Vehicles] bFuel = true`) - Vehicles run on fuel from your inventory: most fill a tank of 10 Coolant, the motorcycles, tractors, forklift and Vintage Tank 10 Oil, and the tank, APC, vertibirds and jets take a fusion core (your most charged; one that runs dry is swapped for your next). Without fuel the engine is dead. Off: nothing is burned or taken.
* Fuel leaks (`[Vehicles] bFuelLeaks = true`) - A running engine below half health uses up to 15% more oil or coolant. Needs `bFuel`.
* Auto-scrap oil junk (`[Vehicles] bAutoScrapOil = true`) - When loose Oil runs out, oil-bearing junk from your inventory or the trunk is broken down for the tank, and the other materials stay. Off: only loose Oil is used.
* Fuel use (`[Vehicles] fFuelUse = 1.0`) - How fast every vehicle burns its fuel, 0.1 to 5: 0.5 makes it last twice as long, 2 half as long.
* Anti-freeze in Nuclear Winter (`[Vehicles] bAntifreeze = false`) - With Fallout 2287 Nuclear Winter installed, cars and trucks use anti-freeze while their engine runs in the cold, a bottle about every 36 minutes, and the HUD shows the engine's temperature. Without any the engine overheats and seizes until a bottle goes in. Wrecks sometimes hold one. Needs `bFuel`.
* Limited ammo (`[Vehicles] bAmmo = true`) - Vehicle guns load their rounds from your inventory or the trunk: each reload takes what its magazine has room for, and a partly loaded magazine stays in the vehicle. Off: unlimited ammo.
* Tank shells (`[Vehicles] bTankShells = true`) - The cannons fire their calibre's shells: 37 mm on the APC's hull cannons, 76 mm on the Vintage Tank, 90 mm on its 90 mm Gun upgrade and the APC's tank turret, 120 mm on the tank, and 152 mm missiles in the tank's gun-launcher. Weapon vendors (Arturo, KL-E-0, Cricket and the Far Harbor and Nuka-World weapon traders) and both vehicle traders sell them (37 mm common, 76 and 90 mm uncommon, 120 mm and missiles rare), and military wrecks sometimes hold them; the Chemistry Workbench makes them (Explosives) from steel, acid and lead. Off: the cannons fire cannonballs and no shells or missiles are sold, found or crafted.
* Roll-over assist (`[Vehicles] bRollAssist = true`) - Ground vehicles resist rolling over: the chassis is turned back toward upright, gently on all its wheels and harder as it tips or its wheels leave the ground, and levelled in the air so jumps land on the wheels. Boats, the hover car and aircraft have their own handling.
* Ride height (`[Vehicles] fRideHeight = 0.0`) - How many centimeters higher cars, trucks and buses ride on their wheels while you drive, 0 to 30: they clear more and roll over more easily. Not motorcycles, bicycles, tracked vehicles or trucks with a trailer. Needs `bRayCastWheels`.
* Ray-cast wheels (`[Vehicles] bRayCastWheels = true`) - Wheels feel the ground with one ray down from each hub: rock faces and kerb edges never push a tyre back, and the wheel rises once the hub is over them. Off sweeps the whole tyre down its suspension instead, which rides up a kerb with its front. Changes the next time you get in.
* Tyre marks (`[Vehicles] bTyreMarks = true`) - Wheels leave tyre marks as wide as the tyre: tracks on dirt and grass, dark skids on roads, none in water. Tanks leave track prints. They stay for about a minute and a half, then fade.
* Dust from the wheels (`[Vehicles] bGroundDust = true`) - Wheels and tracks kick up dust on dirt, sand, gravel and mud, and bits of grass on grass, from about 12 km/h: more and bigger the faster you go or the harder you skid. Nothing in the air or in water.
* Sparks from tank tracks (`[Vehicles] bTankSparks = true`) - Tank tracks now and then strike small sparks off concrete, stone, metal and roads, more often the faster they go.
* Dust and sparks (`[Vehicles] fGroundEffects = 1.0`) - How often dust and sparks come, 0 to 2: 1 is normal, 2 twice as often, 0 none.
* Sweeping airship searchlights (`[Vehicles] bSearchlightSweep = true`) - While its lights are on, the Airship's searchlights sweep from side to side as the Brotherhood's do. Off: they look straight ahead.
* Horns alert enemies (`[Vehicles] sHornAlert = "loud"`) - How loud a honk is to enemies, as a gunshot or an explosion is: `off`, `quiet`, `normal`, `loud` or `very_loud`. Hostiles near enough hear it and come looking: `loud` is most guns' level, and `very_loud` is heard from further off.
* Gamepad layout (`[Vehicles] sGamepadLayout = "triggers"`) - `triggers`, a racing game's: RT accelerates and LT brakes, or in a rotorcraft or the Airship climbs and descends; fire moves to RB, aim to LB, the handbrake to Y. `standard`: the left stick drives, RT fires, LT aims, RB is the handbrake. Keyboard and mouse are the same in both.
* Rider looseness (`[Vehicles] fRiderLooseness = 1.0`) - How loosely riders sit, 0 to 2: their upper body lags the vehicle's speeding up, braking and turns, leans past and settles back, and bounces over bumps, while the hands stay on the steering and the feet on the pegs. 1 is each vehicle's own (lively on the motorcycle and dirt bike, subtle in cars), 0 holds riders stiff. Third person, and the first-person head with `bHeadSway`.
* Drunk driving (`[Vehicles] bDrunkDriving`, off by default) - While alcohol is still working on you, your hands react late, turn too far and drift, more with every drink still in effect, up to six. It wears off with the drinks.
* Ram damage (`[Vehicles] fRamDamage = 1.0`) - Running someone over, 0 to 5: 1 is a car taking some health from about 15 km/h and all of it at 70 km/h; the vehicle's mass scales it (a motorcycle half, a bus twice). 0: struck actors are only knocked down.
* First-person head sway (`[Vehicles] bHeadSway = true`) - In first person your head lags, nods and leans a little with the vehicle (pushed back as it speeds up, forward as it brakes, away from a turn) and bounces over bumps. `fRiderLooseness` sets how lively it is. Off: the view rides rigidly with the seat.
* First-person camera (`[Vehicles] sCamera = "free_look"`) - `free_cam` stays level and looks around freely. `fixed_cam` tilts with the vehicle and faces the way you sit; hold aim or fire to look around. `free_look` tilts with the vehicle and looks around freely.
* Smooth first-person camera (`[Vehicles] bSmoothCamera = true`) - In first person the camera follows hills and leans but not every small bump. Off: it moves exactly with the vehicle.
* Steady third-person camera (`[Vehicles] bSteadyChaseCamera = true`) - The chase camera holds its height through bumps and rises only when a hill or the vehicle comes too close. Off: it follows every bump.
* Aiming reticle (`[Vehicles] bShowReticle = true`) - A reticle marks where a vehicle's guns, or your raised pistol, will hit. Off: it never shows, and the guns still aim where you look.
* Reticle style (`[Vehicles] sReticleStyle = "auto"`) - `auto` gives each gun its own: a cross for machine guns, a ladder for cannons, brackets for missiles, a wide ring for flamers, a diamond for bombs. Or one for every gun: `ring`, `cross`, `cannon`, `missile`, `flame`, `bomb` or `dot`. The reticle opens while you fire, move or turn the guns, and shots stray as far as it shows.
* Classic speedometer for all vehicles (`[Vehicles] bClassicHud = false`) - Every vehicle shows the speedometer dial instead of its own HUD.
* Controls panel (`[Vehicles] sControlsPanel = "always"`) - `always`, `contextual` (a few seconds each time you get in) or `hidden`.
* Vehicles on the compass (`[Vehicles] bCompassMarkers = true`) - Your vehicles show on Fusion HUD's compass. Off: only on the map.
* Trader on the map (`[Vehicles] bVehicleTraderMarker = true`) - The traveling trader's pickup shows on Fusion Map. Off: it still visits.
* Vehicles burn below (`[Vehicles] fCriticalFire = 0.25`) - With `bHealth` on, a vehicle below this share of its health catches fire, parked or driven, until it is repaired above it. Below 0.2 it also burns down to a wreck. 0 to 1 (a percentage on the settings page); 0 turns fires off.
* Wrecks that can be restored (`[Vehicles] sRestoreWrecks = "all"`) - `all`, `bikes` (the motorcycles, dirt bike, bicycles and tricycle) or `none`.
* Wreck restore cost (`[Vehicles] fRestoreCost = 1.0`) - Restoring a burned-out wreck takes two full repairs' scrap, times this (0.1 to 10), plus fusion cores for the tank, the APC, the vertibird and the Flea.
* Repainting costs materials (`[Vehicles] bPaintCost = true`) - Changing a vehicle's paint at a garage takes 2 adhesive and 2 oil, junk counting for what it scraps into. Off: repainting is free.
* Modify from the vehicle (`[Vehicles] bModifyAnywhere = false`) - On: your vehicle's own menu gets Modify wherever it is parked, with the same parts, costs and perks as a garage terminal, paid from your inventory. Not while it is in use, held, aboard a ship or flying.
* Loot wrecks (`[Vehicles] bLootWrecks = true`) - Wrecks in the world can be searched for loot (Salvage, then Loot). Off: no Loot, and a wreck that cannot be restored shows no prompt.
* Precombined wrecks (`[Vehicles] bPrecombinedWrecks = true`) - Wrecks built into the game's precombined meshes stay in place when restored, with the vehicle set down beside them. Off: they show no prompt, so they can't be salvaged, restored or looted.
* Hide restored wrecks (`[Vehicles] bHidePrecombinedWrecks = false`) - On: restoring a wreck built into the game's precombined meshes hides it and puts the vehicle in its place, like any other wreck. A boat is still set down on the nearest water.
* Mounted shooting (`bMountedShooting = true`) lets you use your pistol on motorcycles and other open seats. On vehicles with guns, the onboard guns take priority.
* Turret lock key (`[Vehicles] bTurretLock = false`) - X holds a vehicle's turret and guns where they point, so you can look around while they fire along that line. X again lets them follow your aim. Keyboard only.
* Companion shooting (`bCompanionShooting = true`) lets companions on open seats use the pistol or two-handed gun they have equipped. Truck beds, cab windows, the Military Jeep, golf carts and open boats take rifles and shotguns too; motorcycles and sidecars take pistols only. Heavy guns, launchers and other big blasts are never fired from a seat.
* Raider encounters (`bRaiderEncounters = true`) bring raiders on motorcycles and monowheels, and by trawler, speedboat, motorboat or salvage ship where there is open water. **Spawn a bike gang** is on the Experimental page.
* Vehicle part damage (`bVehiclePartDamage = false`) is optional. Enable it in Combat for breakable wheels, wings and rotors and VATS targeting. Requires vehicle health.
* Track repair (`[Vehicles] sTrackRepair = "both"`) - How a tank's broken track is fixed, with vehicle part damage on: `hand` (get out, Repair track, 5 steel), `timed` (after a minute) or `both`.
* Enemy vehicle health bar (`bEnemyVehicleHealthBar = true`) shows a hostile rider's vehicle health under their own health bar. Your gauge stays beside the speedometer. Requires vehicle health.
* Experimental options for wheelies (`devRiderStunts`), raiders who call in two more riders with a flare (`devRaiderFlares`, needs raider encounters), adaptive loading (`devAdaptiveHighSpeedLoading`) and gradual scenery restoration (`devGradualSceneryRestoration`) all start off.
* Log level (`[General] sLogLevel = "info"`) - How much `B21_Vehicles.log` (in the F4SE log folder) records: `trace`, `debug`, `info`, `warn`, `error` or `off`.

## Languages

The settings page, notices, menus, gauges, controls panel and vehicle names come in English, French, German,
Italian, Spanish, Latin American Spanish, Polish, Brazilian Portuguese, Russian, Japanese, Traditional Chinese and
Simplified Chinese. They follow Fusion Framework's language (`[Localization] sLanguage` in `FusionFramework.toml`;
`auto` follows Fallout 4's). The tables are `Data/F4SE/Plugins/B21_Vehicles_<language>.txt`; a missing line shows the
English.

## Known limitations

- Working vehicles are placed in the world only from the console, at a settlement or by restoring wrecks.
- Headlights cast no shadows.
- The chassis is one convex hull round the bodywork, so it rides up onto low obstacles.
- Above 40 km/h, grass and small objects ahead load only once you slow below 25 km/h.

## Building

Needs MSVC with C++23 and xmake.

```
git clone --recursive https://github.com/Bryant-21/B21_Vehicles.git
cd B21_Vehicles
xmake f -p windows -a x64 -m releasedbg -y
xmake build B21_Vehicles
```

The DLL, its config and the translation tables are staged in `F4SE/Plugins`.

## Credits

Everyone who has contributed code: [CONTRIBUTORS.md](CONTRIBUTORS.md).

Decal meshes for the vertibirds, the APC and the tanks, and the rowboat's oars and rudder, by Gizmo.

The models of the car ferry, the Vintage Tank, the Caddies and the monowheels were bought on CGTrader, under its
Royalty Free licence.

Horn sounds and the Kubelwagen, Lada and Opel Blitz engines from the Sonniss GDC Game Audio Bundle (royalty-free); car
horns, the jeep's horn and those engines by Pole Position Production; the industrial horn and the big-truck back-up alarm by SoundEffectsFactory (youtube.com/SoundEffectsFactory).

## License

Copyright (C) 2026 Bryant21

Fusion Vehicles is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version (`GPL-3.0-or-later`). See [LICENSE](LICENSE).

The models built from Fallout 4's own meshes remain Bethesda's, and the sounds keep their authors' licenses (see
Credits). How AI tools were used: [AI_CONTRIBUTIONS.md](AI_CONTRIBUTIONS.md).
