# How to make an engine (a guide for AI agents)

This guide is written for an AI agent (or a person) asked to **add or change an engine** in RenewedEngine. Engines
are data: you edit JSON files, not C++. Follow the steps in order. Every check below can be run without the game.

You cannot hear the result. Measure what you can with the offline tool, then **ask the human to listen in game**
before you call an engine done. Never claim that an engine "sounds right" from the numbers alone.

## 0. Ground rules

- **Say where the numbers come from** when you hand it over: the engine's published figures, or the kind of engine it
  follows. Every number you have to estimate must be plausible for that engine.
- **No recordings and no code from other mods** go into the project.
- **English** everywhere: names, comments, docs.
- **Keep the JSON valid.** Keys that start with `_` are comments. After every edit, parse the file (for example
  `python -c "import json; json.load(open('data/Realistic/engines.json', encoding='utf-8'))"`), then run
  `python tools/tidy_data.py`: it sorts the engines and lays them out.
- **Change data, not code.** If an engine seems to need a code change, stop and say so instead.

## 1. The files

| File | What you do there |
|---|---|
| `data/<pack>/engines.json` | the engine itself: one entry per engine id. There are two packs, `Realistic` and `Vanilla`: ask which one |
| `data/<pack>/exhausts.json` | the exhaust lines; reuse one, or add one |
| `data/<pack>/vehicles.json` | which game models use the engine, and each car's own changes |
| `docs/ENGINES.md`, `docs/EXHAUSTS.md` | their tables are generated: run `python tools/doc_tables.py` after any change |
| `docs/VEHICLES.md` | generated: run `python tools/vehicle_table.py <game folder>` after changing `vehicles.json` |

Every field is described in [DATA_FORMAT.md](DATA_FORMAT.md). This guide says how to choose the values.

## 2. Gather the game data

For each car that will use the engine, note:

| From | What |
|---|---|
| `data/vehicles.ide` | the model name (the key in `vehicles.json`) and the class (car, bike, truck…) |
| `data/handling.cfg` | mass, drive (F, R, 4), number of gears, max velocity, acceleration, engine type (petrol, diesel, electric) |
| `docs/VEHICLES.md` | the same, already in a table, with the engine the car has today |

The cars that share an engine should be close: same kind of car, similar mass and acceleration. If two of them differ
a lot, they need two engines.

## 3. Start from the closest engine

Do not write an engine from nothing. Copy the closest existing one and change it. A quick map of the
Realistic pack:

| Kind | Start from |
|---|---|
| inline 4, old, carburettor | `real-i4-1.8-twin-carb` |
| inline 4, everyday | `real-i4-2.0-sedan`, `real-i4-2.2-economy` |
| inline 4, sporty, revs high | `real-i4-1.6-sport` |
| inline 4 turbo | `real-i4-2.0-turbo-coupe`, `i4-rally-turbo` (flat-four rally) |
| inline 6 | `real-i6-3.8-wagon` (old), `real-i6-3.4-sedan`, `i6-turbo-sport` (turbo) |
| V6 | `real-v6-3.0-sedan`, `v6-turbo-sport` |
| V8 | `real-v8-5.9-bigblock` (60s), `real-v8-7.5-rocket` (muscle), `real-v8-5.7-sedan` (90s cop car), `v8-truck`, `v8-race`, `real-v8-5.4-supercharged`, `real-v8-2.9-twin-turbo`, `v8-hotrod-blown` (open headers) |
| V10 / flat 12 | `v10-sport`, `real-f12-4.9` |
| flat engines | `flat4-aircooled`, `real-f6-3.0-aircooled` |
| rotary | `rotary-turbo` |
| diesel | `real-d-i4-2.4`, `real-d-v8-7.3` (van), `real-d-i6-14-turbo` (truck), `v12-diesel-tank` |
| small utility engine | `real-s-i3-0.7` |
| bikes | `i4-bike` (600), `i4-bike-400`, `real-b-i4-1000-air` (big, old), `2t-race-bike`, `single-2t-scooter`, `real-b-v2-1200` |

## 4. Fill in the engine

Give the new entry an id in lower case with dashes. In Realistic: `real-<layout>-<litres>-<kind>` (`real-v6-3.9-van`), with
`real-d-` for a diesel, `real-b-` for a bike and `real-s-` for a small machine. In Vanilla: `van-<family>-<layout>`
(`van-sedan-v8`). In your own pack: as you like. Then go
through the fields in this order.

### Identity and rev range

| Field | How to choose it |
|---|---|
| `name` | a plain description: "3.0 V6, 90s van, injection" |
| `cylinders` | the cylinder count (a rotary: 2 rotors) |
| `engineType` | `piston` (default), `diesel`, `2-stroke` or `rotary` |
| `idleRpm` | 600-700 big or old engines and diesel trucks, 650-850 most cars, 850-1100 sports and race engines, 1300-2000 bikes |
| `redlineRpm` | big old engine 4500-5000; 90s sedan 5500-6800; sports 6500-8500; diesel car or van 3400-4200, truck 2100-2600; bikes 5500 (V-twin) to 13000 |
| `limiterRpm` | 100-300 above the redline |
| `limiterType` | `hard` (carburettor, old), `ecu` (injected road car), `race` (sports ECU with an ignition cut), `soft` (V10/V12, modern luxury), `governor` (diesel, small utility engines) |

### Torque and gearing

| Field | How to choose it |
|---|---|
| `torqueCurve` | `[[rpm, Nm], ...]` from 0 to 200-500 rpm above the limiter, every 500 rpm. The peak sets the character: low and flat for a big V8 or a diesel, rising late for a sports engine, a step where a turbo spools. It must stay above 0 everywhere |
| `engineInertia` | kg·m²: 0.01-0.06 bikes, 0.1-0.15 small and sports engines, 0.15-0.3 most cars and V8s, 0.4-1.5 diesel trucks |
| `gears` | `[reverse, 0, 1st, 2nd, ...]`; the reverse is negative and the second entry is always `0`. A 70s automatic has 3 forward gears, a 90s car 4-5, a truck 5-10 |
| `finalDrive` | 2.9-3.7 big engines, 3.9-4.6 small or sporty ones, more for utility vehicles and small bikes. In game it is fitted to the car's top speed, so only the ratio between the gears really matters |
| `launchRpm`, `wheelRadius` | copy them from the engine you started from |
| `transmission` | the usual gearbox for these cars: `{"type": "converter"|"driver"|"dual", "style": "calm"|"normal"|"sporty"|"truck"}` (see DATA_FORMAT) |

### Geometry (`acoustics`), the part that shapes the sound most

| Field | How to choose it |
|---|---|
| `bore`, `stroke` | mm. Displacement = cylinders × π/4 × bore² × stroke must match the `name` (a 4.6 L V8: bore 90, stroke 90 gives 4.58 L) |
| `firing` | the firing order, by cylinder number from 1: one entry per cylinder, each number once. Use the usual order for the layout (inline 4: `1,3,4,2`; inline 6: `1,5,3,6,2,4`; cross-plane V8: `1,8,4,3,6,5,7,2`) |
| `exCam`, `inCam` | cam durations in degrees: 220-245 road, 250-265 sporty, 280-300 race or blown (a lumpy idle); two-strokes use their port timing (180-200) |
| `manifold.layout` | `4-1` (all pipes into one), `4-2-1` (pairs, then one), `3-1x2` (one collector per bank: V engines, boxers), `4-1-turbo` (one turbo), `3-1x2-turbo` (one turbo per bank), `rotary-turbo`, `zoomies` (one open pipe per cylinder, no line) |
| `manifold.primary` | `[length m, diameter mm]`: 0.12-0.3 m for cast manifolds, 0.35-0.8 m for tuned headers; 32-48 mm for cars, 50-70 mm for big blown or diesel engines, 22-40 mm for bikes and small engines. `primaryLens`: one length per **cylinder number**, a few cm apart (cast manifolds are uneven) |
| `manifold.dump`, `secondary`, `uppipe`, `cross` | the pipes after the primaries, as in the engine you copied |
| `intake` | `runner`, `throttle` (`single` or `itb` for one throttle per cylinder), `tb` (throttle diameter mm), `plenum`, `duct`, `airbox`, `snorkel` |
| `fireAt` | only for uneven firing (a V-twin, a big-bang engine): the crank angle of each firing, in firing order |
| `blower` | only for a Roots supercharger: `{ratio, lobes, gain}`. Keep `ratio × lobes` between two multiples of half the cylinders (a V8: 10.5, not 8.1), or its note hides under the engine's |

`exhaustBanks` (at the top level, not in `acoustics`) is one entry per cylinder **in firing order** (0 or 1): which
bank's collector that cylinder feeds. For an inline engine with a single collector, use all `0` or split them as
the engine you copied does.

### Turbo (only if the engine has one)

`turbo: true`, `turboSpool [start rpm, range rpm]` (boost builds from `start` and is full at `start + range`),
`turboBoost` (bar: 0.9-1.1 for the petrol turbos of the game, 0.7-0.9 diesel cars and vans, 1.2-1.6 diesel trucks), `turboParallel` (twin turbo), and
`turboSpec`:

| Key | How to choose it |
|---|---|
| `inducer` | compressor inducer in mm, per turbo: 38-47 for a 2-3 L engine, ~52 for a 6.5 L V8 diesel, 72-76 for a truck or a tank |
| `blades` | `[full, splitter]`, usually `[6, 6]`, `[5, 5]` small, `[7, 7]` big |
| `valve` | `atmo` (blow-off to the air: *pshhh*), `recirc` (muffled), `none` (no valve: the turbo flutters, *stu-tu-tu*; also every diesel) |
| `piping` | litres of charge pipes and intercooler: 5-8 small, 10-16 big intercooler, 25-40 truck. More piping, slower flutter |
| `gain` | level trim of the turbo's sound, 1 by default |

### Fuel system and pops

| Field | How to choose it |
|---|---|
| `afterfire.fuel` | `carb`, `spi` (single-point), `mpi` (multi-point), `di` (direct), `race`. Diesels have no `afterfire` |
| `afterfire.limiter`, `shiftCut` | `fuel` or `ignition` (an ignition cut sends raw fuel into the exhaust: bangs) |

### Mix

Copy the values of the engine you started from, then change one at a time by small steps (±20 %). What works depends on the
engine:

- **Four-stroke petrol engines**: the sound comes from the geometry above and the exhaust line. To adjust it: `voice.level` and
  `voice.idleLevel` (dB, the whole engine), `voice.full` and `voice.idle` (a tone curve), `detail` (small noises) and, in `soundTone`, `intake`, `lope`
  and `turbo`. The other `soundTone` values are hardly heard on them. Use a tone curve only to imitate another sound, as
  the Vanilla pack does: on an engine that sounds wrong it hides the defect. Correct the size that is wrong, most often in the exhaust line.
- **The rotary**: the same, with `detail.out` for its level. No tone curve.
- **Diesels, two-strokes**: `soundTone`: `bright`, `roar`, `pulse`, `noise`, `gain`, `intake`, `idleGain`, `turbo` and
  `knock` (diesel).

`stockExhaust` names the exhaust line of the engine's cars.

## 5. The exhaust line

Reuse a line from the pack's `exhausts.json` if one fits (a van's line for a van). Otherwise add one: a list of `pipe`,
`cat`, `res` and `muffler` elements from front to back, each with `len` (m) and `d` (mm), and `tips`. The whole line
of a car is 2-5 m long. A car's own changes go in its `line` in `vehicles.json`, not in a new line.

## 6. Give it to the cars

In the pack's `vehicles.json`, under `vehicles`, set `"engine": "<your id>"` for each model. **Give every car its own `line`**:
two cars with the same engine must not sound the same. Small changes are enough:
- `lenScale` 0.9-1.1 (a longer car: a lower note);
- `mufflerScale`;
- its level: `voice.level` in its `set` (a four-stroke petrol engine), or `gainScale` in its `line` (the others);
- a `soundTone` or `detail` change.

Also give each car its own `transmission`, and its own `set` (`idleRpm`, `gears`, `finalDrive`) if it needs one. Map
its tuning exhaust parts in `parts` if it can take any (see [EXHAUSTS.md](EXHAUSTS.md)).

## 7. Check it offline

Build once (`cmake -S . -B build -A Win32`, then `cmake --build build --config Release`). The test tool drives the
car with the Sultan's handling unless told otherwise: give it the car's own with
`RE_CAR=<gears>,<top speed km/h>,<acceleration>,<k>`. The first three are in `docs/VEHICLES.md` (or `handling.cfg`).
`k` is 5 when the handling flags have `1G_BOOST` (bit 0), 4 with `2G_BOOST` (bit 1), and 3 otherwise. Then render
each car:

```
export RE_CAR=5,160,15,3     # RE_PACK=Vanilla for that pack
build/Release/RenewedEngineTest data <car> out full
build/Release/RenewedEngineTest data <car> out idle
build/Release/RenewedEngineTest data <car> out lift
build/Release/RenewedEngineTest data <car> out limit
RE_VIEW=in build/Release/RenewedEngineTest data <car> out full
```

Read the last line of each run, and the lines above it:

| Check | Pass |
|---|---|
| the run ends with `finite` | always: otherwise the synth blew up; change the geometry back toward the engine you copied |
| `peak` | under 0.9 |
| `synth cost` | under ~8 % of a core (a V12 is the costliest at ~7 %) |
| loudness (`rms` of `full`) | compare with `sultan` run the same way: everyday cars ~1 dB under it, trucks and supercars 0.5-1 dB over. Fix with `voice.level` (four-stroke petrol) or the car's `gainScale` (the others) |
| `our up-shifts` vs `game's up-shifts` | close to each other: if ours are far off, change the gear ratios |
| `idle` | the revs hold steady and the level is steady (no pumping); a big cam may lope |
| `lift` | the revs fall to idle without stalling; a turbo engine fades out and does not come back louder |
| `limit` | the limiter has the rate of its type |
| `RE_VIEW=in` | the cabin mix is not louder than the outside one |

The CSV next to each WAV has the revs, the gear, the throttle and the load per step. `RE_TBLOG=1` adds the turbo's state
(boost, surge flow, blow-off valve), and `RE_AFLOG=1` adds the pops. If you can, make a spectrogram of the WAV: a clean
engine shows steady firing harmonics that follow the revs.

## 8. Document it

- `python tools/tidy_data.py`, then `python tools/doc_tables.py`: the tables of `docs/ENGINES.md` and `docs/EXHAUSTS.md`.
- `python tools/vehicle_table.py <game folder>`: `docs/VEHICLES.md`.
- `CHANGELOG.md`: one line, in words a player understands.

## 9. Hand over to the human

Say which cars to try, and what to listen for: the idle, a full-throttle pull, a lift, the limiter, and the cockpit
view. Copy the asi to the game's `scripts` folder and the pack's folder (`data/Realistic`, for example) to `scripts/RenewedEngine/`.
`RenewedEngine.log` says which profile a car gets and names any id it could not find.

## Common mistakes

- `firing`, `primaryLens` and `exhaustBanks` must each have one entry per cylinder.
- `primaryLens` is indexed by cylinder number, while `exhaustBanks` follows the firing order.
- `limiterRpm` is at or below `redlineRpm`.
- `torqueCurve` stops before the limiter, or drops to 0.
- A diesel left with an `afterfire` block or a `hard` limiter.
- `gears` without the `0` in second place.
- Two cars with the same engine and no `line` of their own.
- A `soundTone` changed by large steps: change it ±20 % at a time and measure again.
- Editing the tables of `docs/` by hand: they are generated.
