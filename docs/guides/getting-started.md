# Getting started

From an empty project to a glowing rectangle, then the three things most hosts
do next: place shapes, change the look, animate it. What each field does to the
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

## 3. Place shapes

A shape is an outline: its rectangle, corner radius, and which side glows.
Shapes live in `Config::shapes`, and each layer names the one it follows by id.
A default config has one shape, id 1, and one neon rect on it.

To change something later, copy the config, edit the copy and set it back:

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

- Id 0, or an id no shape has, means the first shape.
- Several layers or rects may share a shape; moving it moves them all.
- `enable = false` on a shape hides everything on it, except that a spotlight
  clip keeps clipping.
- There can be at most 8 shapes (`MAX_SHAPES`) and 16 neon rects
  (`MAX_NEON_RECTS`).

Every shape field is in
[`config-reference.md`](config-reference.md#shape-and-rectgeometry).

## 4. Change the look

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

`SetConfig` clamps out-of-range values, so `GetConfig` can return something
other than what you set. For ready-made looks, see the recipes in
[`effect-reference.md`](effect-reference.md#4-common-recipes).

## 5. Animate it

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

## 6. If nothing shows

- `config.neon.enable` is still `false`, its default.
- The layer was never added with `AddRenderer`, or failed to initialise: check
  `effect.GetFailedLayers()`.
- The shape is off screen, or its `enable` is `false`.
- `Initialize` ran before glad was loaded, so it was refused.

Refusals and shader errors go to the log on standard output.
