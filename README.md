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

