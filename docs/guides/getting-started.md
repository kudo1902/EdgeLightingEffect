# Getting started

From an empty project to a glowing rectangle, then how the config works and the
things most hosts do next: place shapes, change the look, animate it, combine layers. What each field does to the
picture is in [`effect-reference.md`](effect-reference.md); how the library works
inside is in [`implementation.md`](implementation.md).

## 1. Add the library

```cmake
cmake_minimum_required(VERSION 3.15)
project(MyApp C CXX)

add_subdirectory(EdgeLightingEffect/lib edge-lighting)

add_executable(my-app main.cpp)
target_link_libraries(my-app PRIVATE edge-lighting glad glfw)
```

`glad` and `glfw` are your own targets. The library needs a glad (it calls GL
through the copy you link) but ships none; GLFW is only this example's way to
open a window. Configure with `-DCMAKE_BUILD_TYPE=Release`: the library leaves
your build type alone, and an empty one is unoptimised. Only macOS builds today.

## 2. Draw the first frame

A complete `main.cpp`:

```cpp
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include "core/edge-lighting.h"

int main()
{
    if (!glfwInit())
    {
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    GLFWwindow *window = glfwCreateWindow(1000, 800, "Neon", nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) // before Initialize
    {
        glfwTerminate();
        return 1;
    }

    bool ok = false;
    { // The effect owns GL objects: destroy it while the context is alive.
        EdgeLighting::EdgeLightingEffect effect;
        effect.AddRenderer(EdgeLighting::RendererLayer::NEON);

        EdgeLighting::Config config;
        config.neon.enable = true; // off by default
        EdgeLighting::RectGeometry &geometry = config.shapes[0].geometry;
        geometry.position = glm::vec2(100.0f, 100.0f);
        geometry.width = 800.0f;
        geometry.height = 600.0f;
        effect.SetConfig(config);

        ok = effect.Initialize();
        double last = glfwGetTime();
        while (ok && !glfwWindowShouldClose(window))
        {
            const double now = glfwGetTime();
            effect.Update(static_cast<float>(now - last)); // seconds
            last = now;

            int width = 0;
            int height = 0;
            glfwGetFramebufferSize(window, &width, &height);
            glViewport(0, 0, width, height);
            glClearColor(0.03f, 0.03f, 0.05f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            effect.Render(width, height);

            glfwSwapBuffers(window);
            glfwPollEvents();
        }
    }

    glfwDestroyWindow(window);
    glfwTerminate();
    return ok ? 0 : 1;
}
```

You should see a rainbow outline whose colours move around it.

- **A layer needs two switches:** `AddRenderer` registers it, and its `enable`
  turns it on. To register all five in the usual stacking order, call
  `AddRenderer(id)` for each id in `EdgeLightingEffect::GetDefaultLayerOrder()`.
  That includes the debug layer, which draws a green box around the shape until
  you set `config.debug.showWireframe = false`.
- **Coordinates are framebuffer pixels**, origin top-left, y down. On a HiDPI
  display the framebuffer is larger than the window.
- **`Render(width, height)` draws over what is already there**, into the
  framebuffer that is bound, and sets the viewport. To draw into part of a
  target, use the overload that takes a framebuffer, an origin and a size.

## 3. How the config works

`Config` is a plain struct that describes the whole picture. It has one part per
layer, plus the shapes they share:

| Part | What it holds |
| ---- | ------------- |
| `shapes` | the outlines the layers follow |
| `neon` | the glow: its switch, its resolution, and a list of rects, each with its own look |
| `droplets` | rain drops in a band along a shape's edge |
| `lensFlare` | a sun that rides a shape's edge, with its rays and ghosts |
| `spotlight` | a list of lamps, placed anywhere |
| `debug` | overlays for inspecting the rest |

You never talk to a layer directly. Copy the config, edit the copy and set it back:

```cpp
EdgeLighting::Config config = effect.GetConfig(); // a copy
config.neon.enable = true;
config.droplets.enable = true;
config.droplets.amount = 0.9f;
effect.SetConfig(config);
```

What happens to it then:

1. **`SetConfig` cleans it.** NaN becomes the default, out-of-range values are
   clamped, and a reference to a shape that does not exist becomes 0. So `GetConfig`
   can return something other than what you set.
2. **It becomes the base config**, what `GetConfig` returns.
3. **The active config is built from it**: the base plus whatever the attached
   animations write. `Update` rebuilds it every frame, and `GetActiveConfig` returns it.
4. **If the active config changed, every layer is told.** If not, nothing happens, so
   setting the same config every frame is cheap.

- The change shows at the next `Render`. New neon colours fade in over
  the rect's `colorTransitionDuration`, 0.3 seconds by default; 0 switches at once.
- Editing your copy does nothing until you call `SetConfig`.
- Start from `GetConfig`, not `GetActiveConfig`, or you bake the animations' current
  values into your base.
- `SetConfig` is refused inside an animation's callback. Call it after `Update`.

### Changing it from another thread

Every call on an effect is made from one thread, the one that renders. If your
settings live on another thread, such as a UI thread, do not call `SetConfig` from
there. Post the config to a `PendingConfig` (`core/pending-config.h`) and let the
render thread pick it up:

```cpp
EdgeLighting::PendingConfig pendingConfig; // shared by both threads

// UI thread: keep your own copy, edit it, post all of it.
settings.droplets.amount = 0.9f;
pendingConfig.Post(settings);

// Render thread, once a frame:
if (auto config = pendingConfig.Take())
{
    effect.SetConfig(*config);
}
effect.Update(deltaTime);
```

- **It keeps only the newest config.** One that was replaced before the render thread
  took it is never shown.
- **Let one thread own the config.** A posted config replaces everything, including
  what the render thread set itself.
- **It carries configs only.** Attach and control animations on the render thread.

"Shared" means one object that both threads can reach. The simplest place for it is
the class that owns the render thread. The three functions at the end of this one are
yours to write, for your window system:

```cpp
#include "core/edge-lighting.h"
#include "core/pending-config.h"
#include <atomic>
#include <chrono>
#include <thread>

class NeonView
{
public:
    NeonView()
    {
        mSettings.droplets.enable = true; // off by default
        mPendingConfig.Post(mSettings);
        mThread = std::thread([this]() { renderLoop(); }); // after the rest is ready
    }

    ~NeonView()
    {
        mRunning = false;
        mThread.join(); // before any member it uses is destroyed
    }

    // UI thread.
    void SetDropletsAmount(float amount)
    {
        mSettings.droplets.amount = amount;
        mPendingConfig.Post(mSettings); // posts a copy
    }

private:
    // Render thread. The effect lives and dies here, while the context is current.
    void renderLoop()
    {
        makeContextCurrent();
        EdgeLighting::EdgeLightingEffect effect;
        effect.AddRenderer(EdgeLighting::RendererLayer::DROPLETS);
        if (!effect.Initialize())
        {
            return;
        }
        auto last = std::chrono::steady_clock::now();
        while (mRunning)
        {
            if (auto config = mPendingConfig.Take())
            {
                effect.SetConfig(*config);
            }
            const auto now = std::chrono::steady_clock::now();
            effect.Update(std::chrono::duration<float>(now - last).count()); // seconds
            last = now;

            int width = 0;
            int height = 0;
            beginFrame(width, height);
            effect.Render(width, height);
            swapBuffers();
        }
    }

    void makeContextCurrent();                // and load glad
    void beginFrame(int &width, int &height); // the framebuffer's size; clear it
    void swapBuffers();

private:
    EdgeLighting::Config mSettings;             // UI thread only
    EdgeLighting::PendingConfig mPendingConfig; // both threads
    std::atomic<bool> mRunning{true};           // both threads
    std::thread mThread;
};
```

- **Only `mPendingConfig` and `mRunning` are touched by both threads.** `mSettings` and
  the effect have no lock.
- **If your framework already has a render thread**, do not start another: call `Take`
  at the start of its draw callback.
- **To pass it to a thread as an argument**, use `std::ref(pendingConfig)`: it cannot be
  copied.

## 4. Place shapes

A shape is an outline: its rectangle, corner radius, and which side glows.
Shapes live in `Config::shapes`, and each layer names the one it follows by id.
A default config has one shape, id 1, and one neon rect on it.

Change the first shape, then add a second one with its own neon:

```cpp
EdgeLighting::Config config = effect.GetConfig();

if (EdgeLighting::Shape *first = config.GetShape(1))
{
    first->geometry.width = 400.0f;
    first->geometry.cornerRadius = 60.0f;
    first->glowSide = EdgeLighting::GlowSide::OUTSIDE;
}

EdgeLighting::Shape second;
second.id = 2; // unique, and not 0
second.geometry.position = glm::vec2(600.0f, 100.0f);
second.geometry.width = 300.0f;
second.geometry.height = 300.0f;
config.shapes.push_back(second);

EdgeLighting::NeonRectConfig neon; // a second neon, on the second shape
neon.shapeId = 2;
config.neon.rects.push_back(neon);

effect.SetConfig(config);
```

| Layer | Names its shape with |
| ----- | -------------------- |
| neon | `neon.rects[i].shapeId` |
| droplets | `droplets.followShape` |
| lens flare | `lensFlare.followShape` |
| debug box | `debug.shape` |
| spotlight | `spotlight.clipShape`, only while `spotlight.clipFollowsShape` is on |

- Several layers or rects may share a shape; moving it moves them all.
- `enable = false` on a shape hides everything on it, except that a spotlight
  clip keeps clipping.
- There can be at most 8 shapes (`MAX_SHAPES`) and 16 neon rects
  (`MAX_NEON_RECTS`).

### Why ids start at 1

Id 0 is reserved: on a layer it means "no particular shape, use the first one", and
it is the default. If a shape could have id 0, a layer left unset would look the same
as one that chose that shape.

| A layer's shape id | What it follows |
| ------------------ | --------------- |
| 0 (default) | whichever shape is first in the list |
| 1 | the shape whose id is 1, wherever it is in the list |
| 7, when no shape has id 7 | the first shape, as a fallback |

An id is a name, not a position: `shapes[0]` is the first slot, and in a default
config the shape in it has id 1. Reorder the list and a layer on id 1 stays with its
shape, while a layer on id 0 moves to the new first one.

With one shape, leave every layer's id at 0. With several, give each shape a unique
id from 1 up and set the id on each layer.

Every shape field is in
[`config-reference.md`](config-reference.md#shape-and-rectgeometry).

## 5. Change the look

Each neon rect has its own look:

```cpp
EdgeLighting::Config config = effect.GetConfig();
EdgeLighting::NeonRectConfig &rect = config.neon.rects[0];
rect.lineWidth = 6.0f;
rect.glowRadius = 20.0f;
rect.colorStops = {{0.0f, glm::vec4(0.0f, 0.8f, 1.0f, 1.0f)}}; // one stop: solid
rect.hueRotationRate = 0.0f;
effect.SetConfig(config);
```

For ready-made looks, see the recipes in
[`effect-reference.md`](effect-reference.md#4-common-recipes).

## 6. Animate it

Include `animation/animation-recipes.h`, attach an animation once and play it.
`Update` does the rest:

```cpp
auto comet = EdgeLighting::MakeSegmentTravel(1.5f, 0.06f, 6.0f);
effect.Attach(comet);
comet->Play();
```

An animation writes on top of your config, never into it: `GetConfig` returns
what you set, `GetActiveConfig` what is drawn. A neon animation drives rect 0
unless you call `SetNeonTarget(index)`. `Detach` removes it.

## 7. How the layers combine

Layers do not read each other's settings. They meet in three ways: a shared shape,
the order they are drawn in, and the neon's image.

**A shared shape.** Layers that name the same shape stay lined up: move the shape,
from your code or with an animation, and they all move. Turning one layer on or off
does not affect another.

**The order they are drawn in.** Each layer blends over the ones before it. The
default order, bottom first:

| Layer | How it lands on what is below |
| ----- | ----------------------------- |
| neon | covers it where the glow is bright, adds to it where the glow is dim |
| droplets | the drops cover it, the gaps between them leave it alone |
| lens flare | covers it at the bright core, adds to it in the faint ghosts |
| spotlight | only brightens, and less the brighter it already is |
| debug | the box, strip and buffer view replace it; the stop dots cover it |

So the default order puts drops on top of the glow, and light on top of both. To
change it, list every layer you added exactly once, bottom first. With only these
three added:

```cpp
using EdgeLighting::RendererLayer;
using EdgeLighting::ToId;
effect.SetLayerOrder({ToId(RendererLayer::LENS_FLARE), // now under the glow
                      ToId(RendererLayer::NEON),
                      ToId(RendererLayer::DROPLETS)});
```

A list that misses a layer or repeats one is refused and changes nothing. A neon rect
with `opaqueMode` set also paints a solid fill, which hides the layers below the neon
where it reaches; `OpaqueMode::ALL` fills the whole viewport.

**The neon's image.** Every frame has two steps: all layers first draw what they need
offscreen, then all of them draw onto your framebuffer in order. The neon's glow image
is therefore ready before any layer is drawn, whatever the order. Of the built-in
layers only debug reads it, for `debug.showSharedBuffer`; your own renderer can too
([internals](internals.md#shared-buffers)).

Two exceptions to "layers do not read each other's settings":

- **Debug** reads the neon rect that `debug.rect` picks, to draw its colour strip and
  stop dots. Both go away when the neon is off; the box stays.
- **`debug.opaqueOnly`** is read by the neon: it draws only the solid fill, even with
  `debug.enable` off.

Within the neon, up to 16 rects are drawn back to front in list order. Where glows
overlap, those of the backmost four add up as light, and later ones are drawn over
them.

## 8. If nothing shows

- `config.neon.enable` is still `false`, its default.
- The layer was never added with `AddRenderer`, or failed to initialise: check
  `effect.GetFailedLayers()`.
- The shape is off screen, or its `enable` is `false`.
- `Initialize` ran before glad was loaded, so it was refused.

Refusals and shader errors go to the log on standard output.
