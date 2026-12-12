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

- Fallout 4 Old Gen 1.10.163, or the latest Anniversary Edition (1.11.x). Next Gen 1.10.980 and 1.10.984 aren't
  supported.
- F4SE and Address Library, for your version of the game.
- [Fusion Framework](https://github.com/Bryant-21/fusion-framework-fo4) 1.8.0 or later.

You can also use these, but don't have to:

- Fusion HUD shows your vehicles on the compass.
- Fusion Map shows them on the map, and lets you plan routes for the Airship.
- B21 Condition adds repair kits.

## Install

1. Install the requirements above.
2. Install Fusion Vehicles with your mod manager. Its installer asks whether you want the Airship's interior
   (`B21_VehiclesPrydwen.esp`, a load order slot). `B21_Vehicles.esp` is a light plugin, so it doesn't use one up.
3. Start the game through F4SE.

The mod's files are all named `B21_Vehicles`. That's normal.

## Your first drive

The quick way, with the console:

1. Go outside, somewhere flat with some room.
2. Open the console (`~`) and enter `help Coupe 4`. Find the `FURN` line and its id.
3. Enter `player.placeatme` and that id, then close the console.
4. Get some coolant. Coolant pumps have it: look at one and press R. Or skip fuel altogether: pause menu, MOD
   SETTINGS, Vehicles, turn off Fuel and restart the game.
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
| Space | RB | Handbrake |
| C | left stick click | Front-wheel hop |
| Space | Y | Climb, or nose up in a plane (the Airship: C) |
| Space | D-pad down | The Airship's emergency stop |
| P | D-pad up | Plan a route at the Airship's helm (with Fusion Map) |
| Ctrl | LB | Descend, or nose down in a plane |
| Z / C | D-pad left / right | A plane's rudder |
| Shift | RB | Fly fast in a vertibird; boost in the hover car |
| Left click | RT | Fire the selected weapon; grab or drop a loose object with the crane's hook or the UFO's beam |
| Q | D-pad | Switch weapon |
| Z | A | Work the lift, tipping bed or crane boom (hold) |
| L | A | Land the vertibird or the Airship; dock an aircraft near the Airship |
| H | right stick click | Horn |
| V | Back | First person / chase view (hold V and turn the mouse wheel: the chase distance) |
| U, held | D-pad down, held | Get unstuck, below 20 km/h |
| E, held | B, held | Get out, below 5 km/h (the Airship's helm at any speed: onto its deck) |

While you drive, the keys the vehicle answers to are listed on the screen, in the HUD style.

## Vehicles

These come with the mod:

- Cars and trucks: coupe, Atomic V-8, Cherry Bomb, Pick-R Truck, van, Zip, Flea, truck (alone or with its
  trailer), bus
- Two and three wheels: motorcycle, tricycle
- Work and military: tractor, forklift, Megaloader, crane, APC, tank
- Aircraft: StingRay, vertibird, vertibird gunship, Hoodlum (Ka-26 helicopter), UFO, the Airship (a Prydwen you can walk the deck of in flight)
- Boats: fishing boat, trawler, tugboat, rowboat

### Fallout 76 and New Vegas vehicles

If you converted Fallout 76 or New Vegas to Fallout 4 with [BACUP](https://github.com/Bryant-21/bacup), you get more.
BACUP installs the plugins for them, `B21_Vehicles76.esp` and `B21_VehiclesNV.esp`. Without a conversion you don't need
those and won't see these vehicles.

- Fallout 76:
  - cars and trucks: police car, the Pegasus, limousine, raider limousine, raider truck with its trailer, fire truck, ambulance, GNN news van, shuttle bus, airport tram, golf cart, hover car, camper truck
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

### Fuel

- Most vehicles burn Coolant. The motorcycles, tractors and forklift burn Oil. The tank, APC and
  aircraft run on a fusion core, except the biplane, the bomber and the prop plane, which burn Coolant. The bicycle, tricycle, rowboat and canoe need nothing.
- Getting in fills the tank from your inventory, up to 10 units; a fusion-core vehicle takes your most charged core.
  An empty tank refills itself the same way. With nothing left, the engine dies.
- A full tank lasts a car about half an hour flat out, and idling uses very little.
- Coolant comes from coolant pumps: look at a pump and press R (Collect). Each pump gives 1 to 25 Coolant once a game
  day.

### Health

- Gunfire, explosions and melee wear a vehicle's health down, parked or driven. So do crashes: a sudden horizontal
  speed change of more than 25 km/h. One crash never takes more than three quarters of its health. Bumps, kerbs and
  landings cost nothing.
- While you ride, the vehicle takes the damage meant for you: all of it in a closed cab, part of it on an open seat.
- Below 25% health it burns, and below 20% it burns down.
- At 0 it explodes. Anyone aboard is put out beside it and takes the blast. The wreck stays and can't be driven.

### Repair

- On foot: R, then Repair.
- It takes B21 Condition's repair kits (a kit restores half the health, an improved kit all of it), or scrap as a
  workbench takes it: steel, rubber, oil, gears, screws, circuitry. Junk counts for what it scraps into.
- Scrap repairs as far as your parts reach. A car's full repair is about 20 steel, 8 rubber, 4 oil, 4 gears,
  8 screws and 2 circuitry. Bigger vehicles take more.
- A wreck can be rebuilt only by one full repair at once: two kits, one improved kit or a full repair's scrap.
- A repair that would leave the vehicle burning is refused.

### Restoring wrecks

- The burned-out hulks of a vehicle's model in the world can be brought back: Salvage (your VATS key, Q or LB by
  default), then Restore.
- It costs two and a half full repairs' scrap at once, plus fusion cores for the tank, APC, vertibird and Flea.
- The wreck becomes that working vehicle where it stood, in a matching paint, else a rusty one.
- Hulks built into the game's precombined meshes (most of the static ones along the roads) can't be hidden: the hulk
  stays, and the vehicle is set down on clear ground beside it.

### Looting wrecks

- The same hulks can be searched: Salvage, then Loot. E takes from the quick-loot list as from any container.
- A wreck's contents are rolled once, when it is first searched, at your level: usually coolant, junk, a piece of
  clothing, a low-level weapon, and sometimes a pistol or ammo. Military wrecks (tank, APC, army truck) also hold a
  gun and armor. What you leave stays in it.
- Other mods' weapons and clothes show up in wrecks when they add themselves to the vendors' leveled lists. To add
  items to wrecks only, add them to `B21_Vehicles.esp|000946` (weapons) or `|000945` (apparel).

### Trunk, paint and name

- On foot, R opens the vehicle menu:
  - Trunk: storage, limited by weight. A car holds 100, a truck 400.
  - Customize: the paint and the horn.
  - Rename: a name of your own.
  - Restore: a clean paint for a rusty one, for paint cans, acid and coolant.
- A wrecked vehicle keeps what is in its trunk.

### Your vehicles

- A vehicle is yours from the first time you drive it.
- With Fusion HUD it shows on the compass within about 500 m. With Fusion Map it shows on the map.
- Your companions, Dogmeat and Fusion Teams members included, ride along in vehicles with room for them. In vans, tanks, ships and the like the whole team fits: whoever has no seat rides in the back, out of sight. Fusion Teams members left behind come to you when you get out. Companions told to wait stay put.
- In the vertibird gunship, up to two humanlike companions (humans, ghouls, Nick Valentine) near you man the door miniguns and shoot enemies on their side.
  With Fusion Teams, team members do too.

### Stuck, rolled over, flooded

- To get unstuck, hold U below 20 km/h. The vehicle is moved upright to the last place it drove through cleanly, else
  to the nearest clear spot.
- A tipping vehicle is pushed back upright and levels itself in the air. A vehicle already on its side or roof needs U.
- Water up to the engine floods a vehicle, and its riders are put out on dry land. A parked, flooded vehicle offers
  Reset, which moves it to dry ground. Boats float, and the hover car hovers over water.

### Aircraft and boats

- Planes (StingRay, biplane, bomber, jet): throttle up, then lift the nose with Space; A/D bank. The landing gear
  goes up and down by itself. The flaps come down at low speed or with the air brake (S).
  - Place one in the air with Fusion Tools (hold Alt to raise it), look at it and press E: you start in flight.
  - In the air the throttle stays where W leaves it until S closes it. Let go of the other keys and it slowly levels itself.
  - Hold A or D to roll right over. Hold Space to loop, with speed and height to spare. Z and C work the rudder.
  - To turn, tap A or D to bank; add Space to tighten it.
  - Hard turns cost speed. Too slow, the plane stalls and the nose drops: let it dive, then pull up.
- Vertibirds and the helicopter: the rotors spin up for 2 seconds after you get in. Space climbs, Ctrl descends, W/S/A/D fly,
  L lands. Let go of W and it drifts on, slowing down; S brakes. With no fuel left in the air, it comes down where it is.
- The Airship:
  - C climbs, Ctrl descends, W/S/A/D fly, Shift flies fast, L lands.
  - It keeps moving when you let go of W, and slides wide through turns. Hold S to slow it down, or press Space (D-pad
    down) for an emergency stop.
  - Hold E to leave the helm at any height. The ship flies on without you, so stop it first if you want it to stay. It
    still brakes for what is ahead. Loading a save stops it.
  - To dock an aircraft, fly a vertibird, gunship, Hoodlum, UFO, StingRay, fighter jet, prop plane or biplane near the Airship's arms and press L (A). The arm takes
    hold of it beside the deck, a vertibird's wings fold, and it moves with the ship. There are four docks. To leave, get in and climb; a plane
    launches into flight.
    The Airship has to be at least 25 m up.
  - To plan a route (R at the ship or P at the helm, with Fusion Map installed), pick any spot on any world's map. The Airship gets its
    own map marker and a line to the destination. It flies there by itself and lands, and you can
    walk the deck on the way.
  - A route to another world (Far Harbor, Nuka-World) climbs, then crosses with you aboard, through a loading screen.
    Your companion comes too. Without you aboard it waits.
  - Taking the helm or R > Cancel route ends the route. The ship only flies while it is near you.
  - Inside: the door at the top of the deck stairs leads to the command deck. Use the ship's wheel there to take the
    helm; leave the helm and you are back inside. The ladder goes down to the main deck, a settlement like Vault 88:
    build at its workbench, scrap the cargo and barricades, put up a recruitment beacon, and settlers sent there are aboard when you next visit. Your own
    Quarters are off the main deck, with lockers, a bed and their own workbench. Needs `B21_VehiclesPrydwen.esp`.
  - The Airship is always on your map with its own icon, and you can fast travel to it.
- Boats: W/S throttle and astern, A/D rudder. A boat turns only while it moves, except the rowboat and canoe.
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

Change them in game: pause menu, MOD SETTINGS, Vehicles. They're saved in `Data/F4SE/Plugins/B21_Vehicles.toml`.
Changes take effect the next time Fallout 4 starts; `bRayCastWheels` also the next time you get in. Booleans are
`true` or `false`. Missing keys use the defaults below. Every key is under `[Vehicles]` except `sLogLevel`.

* Passengers (`[Vehicles] bPassengers = true`) - Your companions ride along in a vehicle's seats, or in its back. Restart required.
* Vehicle health (`[Vehicles] bHealth = true`) - Gunfire, explosions and hard crashes wear a vehicle's health down, and at 0 it blows up. Off: vehicles can't be damaged, and wrecks can be driven again. Restart required.
* Vehicle takes your damage (`[Vehicles] bAbsorbDamage = true`) - With `bHealth` on, a vehicle takes the damage meant for you and your passenger: all of it in a closed cab, part of it on an open seat (a motorcycle, a jet ski). Crash and fall damage only spares you, since the vehicle already took its own crash damage. Restart required.
* Fuel (`[Vehicles] bFuel = true`) - Vehicles run on fuel from your inventory: most fill a tank of 10 Coolant, the motorcycles, tractors and forklift 10 Oil, and the tank, APC, vertibirds and jets take a fusion core (your most charged; one that runs dry is swapped for your next). Without fuel the engine is dead. Off: nothing is burned or taken. Restart required.
* Limited ammo (`[Vehicles] bAmmo = true`) - Vehicle guns load their rounds from your inventory (the APC's 5.56 and cannonballs, the tank's cannonballs): each reload takes what its magazine has room for, and a partly loaded magazine stays in the vehicle. Off: unlimited ammo. Restart required.
* Roll assist (`[Vehicles] bRollAssist = true`) - Ground vehicles resist rolling over: the chassis is turned back toward upright, gently on all its wheels and harder as it tips or its wheels leave the ground, and levelled in the air so jumps land on the wheels. Boats, the hover car and aircraft have their own handling. Restart required.
* Ray-cast wheels (`[Vehicles] bRayCastWheels = true`) - Wheels feel the ground with one ray down from each hub: rock faces and kerb edges never push a tyre back, and the wheel rises once the hub is over them. Off sweeps the whole tyre down its suspension instead, which rides up a kerb with its front. Applies the next time you get in.
* Tyre marks (`[Vehicles] bTyreMarks = true`) - Skidding wheels leave tyre marks: dark on roads and concrete, ruts on dirt and grass, none in water. They stay for about a minute and a half, then fade. Restart required.
* Horns alert enemies (`[Vehicles] sHornAlert = "loud"`) - How loud a honk is to enemies, as a gunshot or an explosion is: `off`, `quiet`, `normal`, `loud` or `very_loud`. Hostiles near enough hear it and come looking: `loud` is most guns' level, and `very_loud` is heard from further off. Restart required.
* Rider looseness (`[Vehicles] fRiderLooseness = 1.0`) - How loosely riders sit, 0 to 2: their upper body lags the vehicle's speeding up, braking and turns, leans past and settles back, and bounces over bumps, while the hands stay on the steering and the feet on the pegs. 1 is each vehicle's own (lively on the motorcycle and dirt bike, subtle in cars), 0 holds riders stiff. Third person, and the first-person head with `bHeadSway`. Restart required.
* First-person head sway (`[Vehicles] bHeadSway = false`) - In first person your head lags, nods and leans a little with the vehicle (pushed back as it speeds up, forward as it brakes, away from a turn), bounces over bumps and follows a two-wheeler's lean half way. `fRiderLooseness` sets how lively it is. Off: the view rides rigidly with the seat. Restart required.
* Vehicles burn below (`[Vehicles] fCriticalFire = 0.25`) - With `bHealth` on, a vehicle below this share of its health catches fire, parked or driven, until it is repaired above it. Below 0.2 it also burns down to a wreck. 0 to 1; 0 turns fires off. Restart required.
* Restore cost (`[Vehicles] fRestoreCost = 1.0`) - Restoring a burned-out wreck takes two and a half full repairs' scrap, times this (0.1 to 10), plus fusion cores for the tank, the APC, the vertibird and the Flea. Restart required.
* Precombined wrecks (`[Vehicles] bPrecombinedWrecks = true`) - Wrecks built into the game's precombined meshes stay in place when restored, with the vehicle set down beside them. Off: they show no prompt, so they can't be salvaged, restored or looted. Restart required.
* Log level (`[General] sLogLevel = "info"`) - How much `B21_Vehicles.log` (in the F4SE log folder) records: `trace`, `debug`, `info`, `warn`, `error` or `off`. Restart required.

## Languages

The settings page, notices, menus, gauges, controls panel and vehicle names come in English, French, German,
Italian, Spanish, Latin American Spanish, Polish, Brazilian Portuguese, Russian, Japanese, Traditional Chinese and
Simplified Chinese. They follow Fusion Framework's language (`[Localization] sLanguage` in `FusionFramework.toml`;
`auto` follows Fallout 4's). The tables are `Data/F4SE/Plugins/B21_Vehicles_<language>.txt`; a missing line shows the
English.

## Known limitations

- Vehicles are placed in the world only from the console or by restoring wrecks.
- A damaged vehicle shows no smoke. The only sign is the fire below 25%.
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

Horn sounds from the Sonniss GDC Game Audio Bundle (royalty-free); car horns by Pole Position Production; the
industrial horn and the big-truck back-up alarm by SoundEffectsFactory (youtube.com/SoundEffectsFactory).

## License

Copyright (C) 2026 Bryant21

Fusion Vehicles is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version (`GPL-3.0-or-later`). See [LICENSE](LICENSE).

The models built from Fallout 4's own meshes remain Bethesda's, and the sounds keep their authors' licenses (see
Credits). How AI tools were used: [AI_CONTRIBUTIONS.md](AI_CONTRIBUTIONS.md).
