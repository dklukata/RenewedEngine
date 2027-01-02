# Data format

To make a new engine step by step, with typical values and the checks to run, see
[AI_ENGINE_GUIDE.md](AI_ENGINE_GUIDE.md).

The plugin reads its data from `scripts\RenewedEngine\` (`data/` in the source tree):

```
RenewedEngine\
  Realistic\         engines.json, exhausts.json, vehicles.json
  Vanilla\           engines.json, exhausts.json, vehicles.json
```

`Pack=` in the ini picks the folder. Each pack is complete: nothing in it depends on the other one. Keys that start with
`_` are comments. After an edit, `python tools/tidy_data.py` lays the files out again and
`python tools/doc_tables.py` updates the tables of the docs. At start-up, the plugin builds **one synth profile per (car, exhaust line)**:

```
profile = engine  +  the car's "set" and "transmission"  +  stock exhaust line  +  the car's "line"  (+ tuning line)
```

Cars that share an engine and change nothing share their profiles. The synth of a profile is only built (calibrated)
when you get into the car, on a worker thread, along with the car's other exhaust lines.

The log (`RenewedEngine.log`) counts the engines, lines and cars it found, says which profile each car you drive gets,
and names any id that is missing.

## vehicles.json

```json
{
  "parts": { "exh_b_l": "tf-large", ... },
  "vehicles": {
    "sultan": { "engine": "i4-rally-turbo", "parts": { "exh_a_s": "sultan-alien", "exh_c_s": "sultan-xflow" } },
    "tornado": { "engine": "real-v8-4.6-smallblock", "line": {"lenScale": 0.95, "tips": {"n": 1}},
                 "transmission": {"upTime": 0.5}, "set": {"gears": [-2.08, 0, 2.48, 1.48, 1.0]} }
  }
}
```

| Key | Meaning |
|---|---|
| `parts` (top level) | exhaust parts that fit many cars → exhaust line id. A car only gets the parts `data\carmods.dat` lets it mount |
| `vehicles.<model>` | the car's model name, from `data\vehicles.ide` or the `.ide` of the mod that adds it |
| `engine` | engine id in `engines.json`. `none`: keep the game's sound. An id that is not written yet: the car keeps the game's sound until it is |
| `exhaust` | stock exhaust line id (default: the engine's `stockExhaust`). Not used when the ini gives the car another engine: that engine's `stockExhaust` then |
| `parts` | this car's own exhaust parts → line id (added to, or replacing, the generic ones) |
| `line` | this car's changes to the stock line, with the fields of a change of the stock line (below). Every car should have one: two cars with the same engine must not sound the same. Tuning parts then apply on top of it |
| `transmission` | this car's gearbox and the way it is driven: merged over the engine's, or replacing it when it has a `type` (below) |
| `set` | any engine field for this car only: `gears`, `finalDrive`, `idleRpm`, `soundTone`... |
| `exhaustAt` | where the exhaust is heard from, when the model's exhaust frame is wrong (side pipes, zoomies): `[side, along, height]` as shares of the car's box: side -1 left to 1 right (0: both sides), along 0 front to 1 back, height 0 bottom to 1 top. The Hotknife: `[0, 0.33, 0.42]` |

### transmission

Set in the engine (the usual gearbox for that engine) and per car: every car should have its own. The gearbox is
always shifted for the player, but it behaves like the real one.

| Field | Meaning |
|---|---|
| `type` | `converter`: torque converter automatic. The revs flare at a launch and settle as the converter couples, shifts are soft and the push never stops, the car creeps at a stop. `driver`: a manual gearbox shifted for you. Lift, clutch in (the engine falls back by its own inertia: fast for a light engine, slowly for a truck), next gear, clutch out, and a slipping clutch at a launch. `dual`: dual clutch / robotized. Quick, ignition cut going up under power, blips going down |
| `style` | the way it is driven: `calm` (short-shifts, slow shifts: an old automatic, a relaxed driver), `normal`, `sporty` (holds the gears, quick shifts, blips going down), `truck` (shifts high in a narrow band, slow double-clutched shifts). Default `normal`, `sporty` for `dual` |
| `upTime`, `downTime` | shift times in seconds. Defaults by type and style: converter 0.6 / 0.45 / 0.32 / 0.7 (calm, normal, sporty, truck), driver 0.85 / 0.6 / 0.4 / 1.1, dual 0.3 / 0.22 / 0.14 / 0.3; down-shifts a little quicker |
| `upLight`, `upFull` | up-shift rpm at light and at full throttle, as a share of the redline. Defaults: calm 0.30 / 0.86, normal 0.36 / 0.92, sporty 0.48 / 0.97, truck 0.68 / 0.95 |
| `lockup` | converter: the lock-up clutch couples the engine from this gear up when cruising (light throttle); heavy throttle unlocks it. 0 or absent = none (the automatics of the 50s-70s) |
| `blip` | driver: blip the throttle on the way down (`true` / `false`; default: sporty style) |
| `slip` | torque converter slip at full throttle once coupled (0.04 = 4 %) |
| `stall` | rpm the engine reaches at full throttle from standstill (converter stall, or the launch clutch) |

`gears` can also be a plain number, from 1 to 10 (`"set": {"gears": 6}`): the mod makes the ratios from those of the engine.
The ini does the same with `[Gears] bravura=6`, and wins over the pack.

The number of gears comes from `gears` (a 3-speed automatic for the 70s cars, for example), independently of the
game's own gear count.

The ini can change a car's engine without touching the files: `[Vehicles] kart=real-b-2t-250` (or `off`), with an id of
the pack in use. Any other id is named in the log and the car keeps its engine. A car the pack does not know (one added by a
mod) gets the engine as it is, with its stock exhaust.

## Packs

`Pack=` in the ini is the name of the folder to read: `Realistic`, `Vanilla`, or any other folder with the three files. A folder
that does not exist, or lacks a file: Realistic is used, and the log says why. To write one: [MAKE_A_PACK.md](MAKE_A_PACK.md).

The Realistic pack gives each car the engine of its real-life equivalent: real bore, stroke, compression, peak torque and
power, idle and redline. A two-stroke diesel is written with twice its cylinders, since it fires at every turn.

The Vanilla pack was written from the game itself: the layout from the engine modelled in each car (what is not modelled
follows the cars with the same original sound), petrol or diesel from `handling.cfg`, the revs and the tone from measurements of the original sounds. The stock exhausts suit each car, with one or two outlets as in `handling.cfg` (`0x2000`: double) and a stack where the model's exhaust frame is high. No
sample of the game is used.

## engines.json

One object per engine id, sorted by kind (petrol by cylinders, rotary, diesel, motorbikes), with the same fields in the same
order. The fields:

| Field | Meaning |
|---|---|
| `name`, `_cars` | display name; the cars that use the engine: a reminder written by `tidy_data.py`, `vehicles.json` decides |
| `cylinders`, `engineType` | cylinder count; `piston` (default), `rotary`, `diesel` or `2-stroke` (a RenewedEngine addition) |
| `turbo`, `turboSpool [start rpm, range]`, `turboBoost` (bar), `turboParallel` | turbo |
| `turboSpec` | the turbo's hardware (a RenewedEngine addition): `inducer` (compressor inducer, mm; 0 or absent = from the displacement), `blades [full, splitter]`, `turbineBlades`, `valve` (`atmo`: vents to the air, `recirc`: back to the inlet, `none`: the charge surges back through the compressor; default `recirc`, `none` on a diesel), `gate` (`internal` or `external`), `piping` (charge pipes and intercooler, litres; 0 = from the displacement), `gain` (a level trim, 1 by default) |
| `idleRpm`, `redlineRpm`, `limiterRpm` | rev range |
| `limiterType` (RenewedEngine) | the engine's rev limiter: `hard` (an old car's breaker or rotor cut: a deep "ra-ta-ta", ~7 Hz), `ecu` (an ECU's fuel cut: a quick "brrrap", ~12 Hz), `race` (a race ECU's ignition cut: sharp, ~18 Hz, with bangs), `soft` (an ECU that skips cylinders and retards the rest: the revs hold, a rough hum), `governor` (a diesel's or a small engine's governor: no cut, the fuel tapers off and the revs hunt a little). By default from the fuel system: carburettor `hard`, diesel `governor`, ignition cut `race`, else `ecu` |
| `torqueCurve [[rpm, Nm], ...]` | full-load torque; shapes the push and the shifts (the push is scaled to the game's performance) |
| `engineInertia` | the flywheel (kg·m²): how fast the free engine loses its revs; a car's is at least a street flywheel for its size |
| `gears [reverse, 0, 1st, 2nd, ...]`, `finalDrive`, `launchRpm`, `wheelRadius` | gearbox; the final drive is fitted to the game's top speed in game |
| `gearbox {shafts, fd [teeth, teeth]}` | gear whine |
| `exhaustBanks` | which manifold each cylinder feeds |
| `acoustics` | the engine geometry: `bore`, `stroke` (mm), `compression` (ratio), `valves` (per cylinder, 2-5), `rodRatio` (rod length / crank radius, ~3.3), `lobeSeparation` (cam lobe centres, degrees, 98-120: smaller = more overlap), `firing` order, `exCam`, `inCam` (degrees), `manifold {layout, primary [len m, d mm], primaryLens, cross, uppipe, secondary, dump}`, `intake {runner, throttle: single or itb, tb, plenum, duct, airbox, snorkel, filter: "cone" for an open cone instead of the airbox (automatic with a tuning exhaust)}`, `fan {ratio, blades}` (engine-driven fan), `fireAt` (degrees in the cycle where each cylinder fires, in firing order, for uneven firing such as a V-twin; a RenewedEngine addition), `blower {ratio, lobes, gain}` (a Roots supercharger's whine: crank ratio, pulses per blower turn, level; a RenewedEngine addition), `gearDrive` (0-1: the whirr of a timing gear train, big diesels and race engines), `caseCompression` (two-stroke: compression ratio of the crankcase, ~1.4). On a rotary: `ports` (0.5-2, 1 by default: how much larger than the usual ones the ports are), `spark` (degrees the spark comes earlier with the gas on, 0 by default) and `intake.pedal` (0.7-3, 1.7 by default: how late the throttle opens under the pedal, 1 = with it) |
| `soundTone` | mix of the synth: `bright`, `roar`, `pulse`, `noise`, `gain`, `intake`, `idleMap`, `closedMap`, `lope` (lumpy idle of a big cam), `elecFan` (0 = no electric fan), `turbo` (gain of the turbo whistle, 1 by default) and `knock` (gain of the diesel clatter, 1 by default): both RenewedEngine additions; `idleGain` (dB, RenewedEngine): brings a quiet idle up below 2 kHz (its body, not its hiss nor the turbo), fading out as the revs or the throttle rise (set per car in its `line`, so the tuning lines keep it). **On a four-stroke petrol engine or a rotary**, only `intake`, `lope` (not on a rotary), `idleMap`, `closedMap`, `turbo` and, a little, `bright` are heard: the rest comes from the geometry, and `voice` and `detail` are the way to change its level and tone |
| `voice` | (RenewedEngine) the tone curve of the whole engine, fitted in the Vanilla pack to the tone of the original sound: `full` and `idle` (dB at 100, 200, 400, 800, 1600, 3200 and 6400 Hz, with the gas and at idle), `level` and `idleLevel` (dB), `liftLevel` (dB more with the foot off). Without it, the engine is heard as simulated |
| `detail` | levels and pitches against a car's (1), set where the usual ones do not fit, on the bikes above all: `intake` (its level), `airbox` (pitch of the intake's resonances: a small airbox's is higher), `mech` and `mechTone` (level and pitch of the bare engine's noise), `chain` (0 = none), `uneven` (how much the cylinders differ). Four-stroke petrol engines also have `jet` (hiss of the gas, 0.24 by default), `plenum` (how far apart the runners are heard along it, 0.4 by default, 0 = all at one point), `exhaust` (its level against the intake and the block, 2 by default) and `steep` (how fast its waves steepen into shocks: 1 by default, 0 = never). A rotary has `out` (dB, -20 by default): its level, the same for all its lines; `intake`, `airbox`, `mechTone`, `jet`, `plenum`, `exhaust` and `steep` do nothing on it, the sizes decide |
| `afterfire` | `fuel` (`carb`, `spi`, `mpi`, `di`, `race`), `overrunFuel`, `cutDelay`, `film`, `lambdaOverrun`, `limiter` and `shiftCut` (`fuel` or `ignition`), `als` (anti-lag), `overlap`, `factory` (0 to 1: how clean the factory's fuelling is set, fewer misfires and pops off the gas; 0.85 by itself on a stock line with a muffler that is not `straight`) |
| `stockExhaust` | the exhaust line of this engine's cars, unless a car says otherwise |
| `line` | this engine's change of that line, applied before the car's own |

Manifold layouts the synth knows: `4-2-1`, `4-1`, `4-1-turbo`, `3-1x2`, `3-1x2-turbo`, `rotary-turbo`, and `zoomies`
(RenewedEngine): one open pipe per cylinder, with an empty `line` and one tip per pipe. `chambers` (RenewedEngine): a
two-stroke's expansion chamber per cylinder: `primary` = header, `secondary` = belly, `dump` = stinger. With `3-1x2`,
`cross` [length, diameter] makes the second bank's pipe that much longer: an uneven V8 keeps its rumble past the junction.

## exhausts.json

A **complete line** (from the turbo or the headers to the tips):

```json
"sultan-stock": {
  "name": "Stock: cat, resonator, muffler, single tip",
  "line": [ {"k": "pipe", "len": 0.35, "d": 63}, {"k": "cat", "len": 0.3, "d": 118}, ... ],
  "tips": {"n": 1, "len": 0.15, "d": 90}
}
```

Line elements, from front to back: `pipe`, `cat` (catalytic converter), `res` (resonator) and `muffler`. Each has a
length in metres and a diameter in millimetres. `tips`: number of tips, their length and their diameter.

On a rotary, a `res` or a `muffler` of type `straight` can also carry `wool`: how hard the packing around its pierced tube is to blow
through, in kPa·s/m² a metre (1 or 2: the thin steel wool of a race silencer, 5 loose, 20 tight). Without it, the packing is a simpler loss. The rotary plays
the sizes as they are: a line longer than the real one turns shrill at high revs.

A `muffler` can carry `type`, which shapes the engine's sound and the pops: `chambered` (baffles and hollow chambers, it
booms; the default of a carburettor engine), `straight` (straight-through perforated core in wool: glasspack, sport or
race can, the highs and the pops get through), `turbo` (S-flow, between the two), or none (a stock silencer, the most
muffled; `oem` asks for it on a carburettor engine).

A line can carry `dual`, for an engine with two banks: each bank gets its own pipe to the tips. `true` = nothing links
them, `h` = an H pipe between the two, `x` = they cross. Without it the banks join into one line.

A **change of the stock line** (`"base": "stock"`), for parts that fit many cars:

| Field | Meaning |
|---|---|
| `drop: ["res", "cat", "muffler", "premuffler"]` | those elements become a plain pipe of the same length (`premuffler`: every muffler but the last one). The tuning lines drop `cat`, `res` and `premuffler` |
| `pipeScale` | multiplies the pipe diameters |
| `mufflerScale [len, d]` | multiplies the muffler's length and diameter (smaller = less silencing) |
| `mufflerType` | the mufflers' `type` (see above) |
| `lenScale` | multiplies the pipe lengths (moves the pipe resonances: a long car, a lower and darker note) |
| `tips {...}`, `tipScale` | changes the tips (only the keys given), multiplies their diameter |

Both kinds can also carry:

| Field | Meaning |
|---|---|
| `gainScale` | multiplies the loudness (`soundTone.gain`). Diesels and two-strokes only: a rotary's loudness is its `detail.out`, a four-stroke petrol engine's comes from its power and its silencers, and `voice.level` (dB) moves it. A freer line is already louder, because the level is set on the stock line; in a car's `line` it brings the car to the loudness of its kind (measured A-weighted at full throttle against the Sultan: everyday cars 1 dB under it, trucks and supercars 0.5 to 1 dB over) |
| `stockGain` | on a stock line only: multiplies the loudness of the car as it left the factory. Its tuning lines do not inherit it |
| `soundTone {...}`, `afterfire {...}` | replace those engine fields |
