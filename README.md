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

Needs CMake 3.24+ and a C++23 compiler. glm and stb are fetched by CMake.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build

## Preview

    ./build/flowfx-preview --effect thick-coolant-fog --out fog.png
    ./build/flowfx-preview --contact-sheet --out sheet_
    ./build/flowfx-preview --help
