# solar-sim-ai
Fully vibe-coded solar system simulation designed by a locally-hosted Qwen-3.8-27B instance managed by OpenCode. Development is ongoing due to relative lack of locally available compute.

Human-generated text ends here.

A 2D solar system simulation (C++ / SDL2 + embedded Lua) with five fictional
planets orbiting a locked, central sun. Each body is a circle with a fading
motion trail, and all rendering scales with the window size. Orbital periods
are 10/20/30/40/50 s, so the average planet completes an orbit in 30 s.
Bodies carry on-screen name labels, a HUD reports the config and current
zoom, and pausing shows an overlay — all rendered with the Inconsolata font.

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

A different script can be passed as the first argument: `./build/solar-sim my_planets.lua`.

## Build & run

Requires g++, SDL2, SDL2_ttf and Lua development packages
(`libsdl2-dev`, `libsdl2-ttf-dev`, `liblua5.4-dev`).

```sh
make          # builds build/solar-sim and copies planets.lua into build/
make run      # or: ./build/solar-sim
```

`make` also looks for an Inconsolata font on the system (`fonts-inconsolata`)
and bundles it into `build/` for the on-screen text; without one, the sim
still runs, just without any text.

## Input configuration

All input bindings are defined in `config.ini` in the directory of the
executable (with this Makefile: `build/config.ini`). If the file is missing,
it is created there on first run with the default bindings:

| Action | Default binding |
|--------|-----------------|
| Pause / resume | `space` |
| Quit | `escape`, `q` |
| Zoom in | `wheel_up` |
| Zoom out | `wheel_down` |

`config.ini` format (INI):

```ini
[binds]
pause = space
quit  = escape q

[mouse]
zoom_in  = wheel_up
zoom_out = wheel_down

[zoom]
step = 1.15
min  = 0.25
max  = 4.0
```

- Key names are SDL key names, case-insensitive (`a`–`z`, `0`–`9`, `space`,
  `enter`, `escape`, `tab`, `lshift`, `lctrl`, `lalt`, `f1`–`f12`,
  `left`/`right`/`up`/`down`, ...).
- Mouse names: `left`, `middle`, `right`, `wheel_up`, `wheel_down`,
  `wheel_left`, `wheel_right`.
- Each binding may list several values, separated by spaces or commas — any of
  them triggers the action.
- `step` is the zoom factor applied per step; `min`/`max` clamp the total zoom.
- Unknown keys/actions or malformed entries are reported in the log and the
  built-in default for that entry is used.

## On-screen text

Planet/moon name labels, a HUD (planet count, average period, zoom, active
bindings) and the pause overlay are drawn with SDL2_ttf using the
Inconsolata font. Font lookup order at run time: the directory of the
executable (where `make` bundles it), then `~/.local/share/fonts`,
`~/.fonts`, and the usual system font directories. The font's pixel size
tracks the window height and zoom, so the text stays proportional when the
window is resized. If no font can be found, text is silently disabled.

