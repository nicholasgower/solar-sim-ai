# solar-sim-ai

A 2D solar system simulation (C++ / SDL2) with five fictional planets orbiting a
locked, central sun. Each body is a circle with a fading motion trail. Orbital
periods are 10/20/30/40/50 s, so the average planet completes an orbit in 30 s.

## Build & run

Requires g++ and SDL2 development headers (`libsdl2-dev`).

```sh
make
./solar-sim
# or: make run
```

## Controls

- Space — pause / resume
- Esc or Q — quit

