# Doxygen reference

`Doxyfile` builds an HTML reference from the comments in `lib/include/` and
`lib/internal/`, with `mainpage.md` as its front page.

## Building it

From the repository root:

```bash
doxygen docs/doxygen/Doxyfile
```

This writes `docs/doxygen/html/index.html`, which git ignores. With Doxygen
installed, CMake also adds a target that writes the reference under the build
directory, at `<build>/doxygen/html/index.html`:

```bash
cmake --build build --target edge-lighting-docs
```

Doxygen is optional. Without it, configure prints a status line and there is
neither the target nor the gate below. The output was written with Doxygen
1.16.1. There are no class graphs (`HAVE_DOT = NO`), so Graphviz is not
needed.

## The gate

With tests on (`-DEDGE_LIGHTING_BUILD_TESTS=ON`), ctest runs `doxygen-refs`.
It runs Doxygen with XML output only and every warning treated as an error. It
fails on:

- a `@ref` to a symbol that was renamed or removed;
- markup Doxygen cannot parse.

Undocumented members are not warned about. It takes about a second.

## Writing comments it can resolve

Doxygen's resolver has a few rules that differ from what reads naturally in
the source. Each of these was a warning the first time it ran:

- **Qualify a member of another class.** A `@ref` resolves in the comment's
  own scope and the scopes around it. So `NeonRectState` writes
  `@ref NeonInstance::OnConfigChanged` and `@ref NeonPasses::RenderGatherPass`,
  not the bare name.
- **No colon straight after a name.** Doxygen reads `@ref Config:` as a
  scoped name and fails to resolve it. Give the link text instead:
  `@ref Config "Config":`.
- **Arguments in a ref must be types.** `@ref Run(int)` resolves;
  `@ref Update(dt)` does not.
- **Enum values of a `typedef enum class` cannot be referenced at all.** Write
  them as code: `@c RendererId::NONE`. Name the enum itself with `@ref` if you
  want a link.
- **Members in a struct's own comment need the struct's name.** The structs
  are written `typedef struct X { } X;`, and Doxygen copies the struct's
  comment onto the typedef, where the struct's members are out of scope. So
  `PipelineState`'s comment writes `@ref PipelineState::Opaque`.
  `TYPEDEF_HIDES_STRUCT = YES` would avoid this copy, but in Doxygen 1.16 it
  breaks every unqualified `@ref` inside such a struct instead.
- **Angle brackets are HTML to Doxygen.** Escape them as `\<leaf\>`, or write
  them inside backticks.
- **Comments attach to the next declaration.** A class comment written above
  a helper namespace documents the namespace. Put the comment directly above
  the class.
