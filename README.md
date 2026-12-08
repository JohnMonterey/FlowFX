# FlowFX

CPU smoke and particle simulation. Parcels carry real mass, temperature and
moisture, so presets behave sensibly when the wind, temperature or humidity
changes.

Includes presets for exhaust, diesel soot, steam, coolant fog, tyre smoke,
road dust and brake dust, plus a headless preview tool that renders a preset
to a PNG.

| | |
|---|---|
| ![Thick coolant fog](docs/images/thick-coolant-fog.png) | ![Heavy floor fog](docs/images/heavy-floor-fog.png) |
| Thick coolant fog | Heavy floor fog |
| ![Coolant vent](docs/images/coolant-vent.png) | ![Exhaust oil smoke](docs/images/exhaust-oil-smoke.png) |
| Coolant vent | Exhaust oil smoke |
| ![Diesel stack](docs/images/diesel-stack.png) | ![Tyre smoke](docs/images/tyre-smoke.png) |
| Diesel stack | Tyre smoke |

Rendered with `flowfx-preview` at the preset defaults.

## Building

Needs CMake 3.24+ and a C++23 compiler. glm, stb, GLFW and Dear ImGui are
fetched by CMake.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build

On Linux the playground needs the X11 and OpenGL development packages, e.g. on
Ubuntu:

    sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev

Pass `-DFLOWFX_BUILD_PLAYGROUND=OFF` to skip the playground on headless machines.

## Preview

    ./build/flowfx-preview --effect thick-coolant-fog --out fog.png
    ./build/flowfx-preview --contact-sheet --out sheet_
    ./build/flowfx-preview --help

## Playground

    ./build/flowfx-playground

![Playground](docs/images/playground.png)

Pick a preset and play with the wind, humidity, temperature and the look of
the smoke while it runs. Drag in the viewport to orbit, scroll to zoom. The
smoke is drawn by the CPU preview renderer, so lower the resolution if it gets
slow.
