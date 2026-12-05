# Tests

CPU unit tests for the library, built on GoogleTest (vendored in
`external/googletest`, see `external/googletest/VENDORED.md`).

## Run

```bash
cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The option is OFF by default and nothing of GoogleTest is configured without it.

## Rule: no GL context

A test never creates a window or a GL context, and never calls a function that
touches GL. The binary links `edge-lighting` (and with it glad) only for the
pure CPU code; calling any `gl*` function would crash. Test only headers and
units that compute, not draw.

## What is tested

One file per unit, `*-test.cpp`:

- `clock-test.cpp` - `Clock`, `WrapPeriod`, `GetCyclePhase`, `PhaseAccumulator`
- `segment-utils-test.cpp` - the preserved/transient segment pools
- `color-utils-test.cpp` - HSV/HSL conversions, stop blending, sorting, ring sampling
- `geometry-utils-test.cpp` - corner-radius clamp, perimeter positions, app-to-local
- `config-test.cpp` - neon rect accessors, rect cap, `IsAnyNeonEnabled`, `operator==`

`lib/src` is on the test target's private include path so later steps can test
internal headers such as `renderer/neon/neon-geometry.h`.
