# Marv Engine Editor — architecture (Android-first)

## Product target

Build a native Android editor around the existing Marv C++17/Vulkan runtime. The visual language is inspired by Unreal Engine 5 (dark panels, compact toolbars, hierarchy, Details panel and Content Browser), but the editor remains touch-first and must fit phone/tablet displays.

This is an editor roadmap, not a claim that the editor UI already exists.

## Existing foundation verified in this repository

- C++17 Android NativeActivity application.
- Vulkan renderer and GLSL-to-SPIR-V build pipeline.
- glTF/GLB model loader, texture loader, animation system and world streamer.
- Jolt Physics, miniaudio, OpenSLES/AAudio.
- Existing touch input path in `game/AndroidMain.cpp` and game callbacks in `game/Game.h`.
- Existing world/entity description types in `engine/WorldData.h`.

The current Android manifest launches a NativeActivity with a game library. The current CMake target builds the game/runtime library; it does not build a separate editor executable or a full editor UI.

## Target module boundaries

```
Android application / NativeActivity
  ├── Editor Shell (tool mode, panels, touch/keyboard routing)
  ├── Editor UI (UE-inspired responsive panels and toolbars)
  ├── Editor Session (selection, active tool, dirty state, undo/redo)
  ├── Editor Document (scene graph, entities, components, serialization)
  ├── Content Browser (asset index, import, thumbnails, metadata)
  └── Marv Runtime
       ├── Vulkan Renderer
       ├── glTF / Texture / Animation
       ├── World Streaming
       ├── Jolt Physics
       └── Audio
```

The editor must reuse the runtime renderer and asset pipeline rather than fork them.

## Initial scene model

- Stable 64-bit node IDs, independent of display names.
- Parent/child hierarchy with cycle prevention.
- Local transform, visibility and lock state.
- Optional model asset path for imported GLB content.
- Scene roots preserve insertion order.
- Mutations are isolated behind the EditorScene API so undo/redo and serialization can be added without rewriting UI code.

## Android-first interaction

- Landscape initially, with responsive compact layout for phone screens.
- Tap to select; long-press/context menu for hierarchy actions.
- Drag handles for translate/rotate/scale, with large touch targets.
- Two-finger viewport navigation; optional mouse/keyboard support on tablets.
- Panels become drawers/overlays on narrow screens.
- Avoid loading the entire asset library into RAM; use indexed browsing and on-demand thumbnails.

## Milestones

### M0 — editor foundation (this branch)
- Document the architecture and Android constraints.
- Add a standalone scene graph/editor data model.
- Keep the game target building against the same runtime.

### M1 — visible editor shell
- Editor mode switch and responsive UE-inspired toolbar.
- World Outliner and Details panel.
- Selection synchronization between hierarchy and viewport.
- Save/load scene document.

### M2 — viewport and content
- Reuse Vulkan renderer for editor camera and object picking.
- GLB import into the document.
- Content Browser with asynchronous indexing and thumbnail cache.

### M3 — authoring tools
- Transform gizmos, undo/redo, materials, lighting and terrain.
- Physics and animation inspection.
- Play-in-editor with isolated runtime state.

### M4 — Android production workflow
- Project settings, memory/performance budgets, autosave.
- Export/build APK workflow and device diagnostics.

## Technical decisions and constraints

- Keep C++17 and the existing Android NDK/CMake build.
- Do not introduce a desktop-only dependency as a prerequisite for the Android editor.
- Dear ImGui may be evaluated for a debug/tools prototype, but the shipping touch UI should be designed around Android ergonomics; an ImGui desktop layout alone is not the product.
- Preserve the current game entry point until the editor shell can launch safely as a separate mode.
- Build and device-test each milestone; no successful Android build is claimed by this architecture commit.
