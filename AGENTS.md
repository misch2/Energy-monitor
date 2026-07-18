# Repository Guidelines

## Project Structure & Module Organization

This is a PlatformIO ESP32 firmware project. `platformio.ini` sets `client/src` as source, `client/include` as includes, and `client/lib` for local libraries. Core modules live in `client/src/*.cpp` with matching headers in `client/include/*.h`.

Generated LVGL/SquareLine UI code is under `client/src/ui`; prefer changing it in SquareLine Studio. The original project and assets live in `SquareLineStudio_sources/`. Unit tests are in `test/`, and local machine settings belong in ignored `local/` files.

## Build, Test, and Development Commands

- `pio run` builds the default `esp32dev` firmware.
- `pio run -e native` builds the native test target.
- `pio test -e native` runs Unity unit tests on the host.
- `pio run -e esp32dev -t upload` uploads firmware to the configured board.
- `pio device monitor -b 115200` opens the serial monitor.

Before compiling for hardware, copy `client/include/secrets.example.h` to `client/include/secrets.h` and set MQTT, syslog, and hostname values.

## Coding Style & Naming Conventions

Use C++17-compatible code for shared logic. Follow the existing style: two-space indentation, same-line braces, `camelCase` functions and variables, `PascalCase` classes, and uppercase `#define` constants.

Include order matters in `client/src/main.cpp`: `Arduino.h` must remain first, and the guarded LVGL include block should stay intact.

## Testing Guidelines

Tests use Unity through PlatformIO. Add tests under `test/` and register them from `test/test_main.cpp`. Name test functions with the `test_` prefix, for example `test_circular_buffer_clear`. Favor native tests for logic that does not require ESP32 hardware.

Run `pio test -e native` before submitting changes that touch shared logic.

## Commit & Pull Request Guidelines

Recent commits use short, imperative, lower-case summaries such as `fix display colors`, `separate the demo mode`, and `configurable colors`.

Pull requests should describe firmware behavior changed, list tests run, and note hardware validation. Include screenshots or photos for UI, color, LVGL layout, or SquareLine asset changes.

## Security & Configuration Tips

Do not commit credentials, local upload ports, WiFi details, MQTT credentials, or generated build output. `.pio/`, `local/`, and `client/include/secrets.h` should remain local-only. MQTT configuration payloads should match `client/config.example.json` and be published retained so the device reloads configuration after restart.
