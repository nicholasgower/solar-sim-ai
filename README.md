# solar-sim-ai

A 2D solar system simulation (C++ / SDL2 + embedded Lua) with five fictional
planets orbiting a locked, central sun. Each body is a circle with a fading
motion trail, and all rendering scales with the window size. Orbital periods
are 10/20/30/40/50 s, so the average planet completes an orbit in 30 s.

## Planet data (Lua)

All planet orbit information lives in `planets.lua`, which the embedded Lua
interpreter (Lua 5.4) executes at startup. The script must `return` a table of
planet tables:

```lua
return {
    { name = "Vexis", orbitRadius = 90, period = 10, theta = 0.6,
      bodyRadius = 7, color = { 232, 140, 60 } },
    -- ...
}
```

| field       | meaning                                          |
|-------------|--------------------------------------------------|
| `name`      | label (string)                                   |
| `orbitRadius` | orbit radius in reference px, scaled to window |
| `period`    | seconds per revolution (> 0)                     |
| `theta`     | starting angle, radians                          |
| `bodyRadius`| planet radius in reference px, scaled to window  |
| `color`     | `{ r, g, b }`, each channel 0..255               |
| `moons`     | *optional* list of moons (see below)             |

### Moons (moving orbits)

A planet may carry a `moons` table. Each moon rides a circle of radius
`orbitRadius` whose *center* (the anchor) drifts around the planet, so the
moon's orbit itself is in motion. Each moon needs `name`, `orbitRadius`,
`period`, `bodyRadius`, `color` (as above), plus:

| field          | meaning                                            |
|----------------|----------------------------------------------------|
| `anchorRadius` | orbit-center drift distance (default `0` = static orbit) |
| `anchorPeriod` | seconds per drift revolution; required > 0 when `anchorRadius` > 0 |
| `phase`        | starting moon angle, radians (default 0)           |
| `anchorPhase`  | starting anchor angle, radians (default 0)         |

```lua
{ name = "Thalor", orbitRadius = 270, period = 40, theta = 5.2, bodyRadius = 12,
  color = { 160, 90, 215 },
  moons = {
      { name = "Thalor-I", orbitRadius = 16, period = 5,
        anchorRadius = 26, anchorPeriod = 23,
        bodyRadius = 4, color = { 205, 175, 235 } },
  } },
```

A different script can be passed as the first argument: `./solar-sim my_planets.lua`.

## Build & run

Requires g++, SDL2 and Lua development packages (`libsdl2-dev`, `liblua5.4-dev`).

```sh
make
./solar-sim
# or: make run
```

## Controls

- Space — pause / resume
- Mouse wheel — zoom the scene (clamped to 0.25×–4×)
- Esc or Q — quit

