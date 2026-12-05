# capi-check

Headless check of the C ABI's neon rect group (step 5 of
[`docs/design/neon-multi-rect-plan.md`](../../docs/design/neon-multi-rect-plan.md)).
Built with the other tools:

```bash
cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
cmake --build build --target capi-check
./build/tools/capi-check/capi-check [--verbose]
```

It links ONLY `libedge-lighting-c`, like a real host: linking the static
library into the same binary would put two copies of glad in one process. It
includes only `lib/capi`, so it can use nothing the ABI does not export. A
hidden GLFW window gives the one GL context the capture round trip needs; glad
is the host's own, loaded as `demo-capi` loads it.

What it asserts (56 checks): a fresh effect has one rect, target 0, the rect
enabled; count -1 and count above `EL_MAX_NEON_RECTS` and target -1 and target
at the maximum are `EL_ERROR_INVALID_PARAMETER` with no change; growing keeps
rect 0 and appends DEFAULT rects; every setter (intensity, glow radius,
geometry, winding, arc count, the rect's switch) lands in the targeted rect and
the others read what they held; the layer-wide scale and switch read the same
under every target; shrinking below the target leaves it, a setter then returns
`EL_ERROR_INVALID_HANDLE` and changes nothing, a getter reads a default rect,
and growing again appends a default rect, not the one dropped; count 0 is legal;
null handles, null out pointers and NaN; the animation target's default, range
and group presets; and `el_effect_capture` before init (refused), then
after `el_effect_update`, restoring count, values and switches but not the
target. Exit code is non-zero on any failure.

Planted defects (reverted): `el_effect_set_intensity` addressing rect 0 and
`el_effect_get_glow_radius` reading rect 0 fail 5 checks.
