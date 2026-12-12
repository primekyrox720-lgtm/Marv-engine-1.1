# Marv Engine — Vulkan renderer rearchitecture

## Goal

Evolve the existing Android/Vulkan renderer toward a modular, scalable renderer suitable for the Marv City open-world project. This work is an original Marv implementation informed by public rendering concepts and the high-level organization of Unreal's Renderer module. It does not copy Epic source files.

## Baseline inspected

- `engine/VulkanEngine.cpp` is an approximately 89 KB implementation that currently owns instance/device setup, Android surface and swapchain, depth/MSAA resources, render passes, framebuffers, descriptor layouts, pipelines, shadow resources, command buffers, synchronization, per-frame buffers, asset registration and draw submission.
- `engine/VulkanEngine.h` exposes mesh/texture/material registration, camera and lighting setup, draw submission, UI submission, and frame rendering. It also stores most Vulkan handles and resource registries directly.
- Existing rendering features include PBR materials, static and skinned meshes, shadow maps, MSAA when supported, point lights, UI, frustum culling, and deferred GPU-resource deletion.
- `shaders/` contains static/skinned vertex shaders, PBR fragment shader, shadow shaders, and UI shaders.
- `CMakeLists.txt` compiles GLSL to SPIR-V and builds the renderer into the Android shared library.

## Migration rules

1. Keep the current renderer operational as the reference/fallback while new modules are introduced.
2. Do not delete or replace the existing render configuration until the new path builds and passes visual/regression checks on Android.
3. Keep the first migration incremental: preserve the public `VulkanEngine` API while moving implementation behind smaller internal components.
4. Keep Android/Vulkan 1.0 compatibility as the baseline; gate optional capabilities and provide fallbacks.
5. Track all GPU resource ownership and frame-in-flight lifetime explicitly. Never destroy resources still referenced by submitted GPU work.
6. No Epic source code is copied into this repository. Reimplement required behavior in original Marv code and maintain a provenance/third-party notice for every external dependency.
7. Before any direct use or redistribution of Unreal Engine code, verify the exact EULA applicable to the checked-out Unreal version and ensure the required licensee/guardian conditions are met.

## Implementation status

### Phase A — first extraction landed

- Added `engine/RenderCapabilitiesVk.h/.cpp` as an original Marv module.
- Device selection now records the selected GPU properties, Vulkan features, HDR floating-point color-attachment/sample support, depth-format support, and device-local heap capacity.
- The renderer logs the selected GPU, whether an HDR color target is supported, and the selected MSAA level.
- This discovery does not enable optional Vulkan features by itself; it only reports support. The existing render path remains unchanged.
- Android compilation and emulator screenshot capture are being checked by the pull-request workflow before the next rendering feature is added.

## Proposed architecture

### Phase A — isolate existing responsibilities (no behavior change)

- `RenderDeviceVk`: instance, physical/logical device, queues, capability discovery.
- `SwapchainVk`: surface, swapchain, image views, resize/recreation.
- `GpuResourceStore`: buffers, images, samplers, descriptors, deferred destruction.
- `RenderPipelineLibrary`: pipeline layouts and static/skinned/blended/double-sided variants.
- `ShadowRenderer`: shadow image, pass, sampler, and shadow pipelines.
- `FrameScheduler`: per-frame resources, fences, semaphores, command buffers.
- `SceneRenderer`: camera, lights, draw queues, visibility and render submission.

### Phase B — add a lightweight render graph

Represent each pass with declared inputs, outputs, resource usage, and dependencies. Start with the current sequence (shadow depth, scene color/depth, UI, present). Validate resource transitions and pass ordering before adding more complex effects.

### Phase C — improve image quality

Prioritize a stable HDR scene target, physically based exposure/tonemapping, image-based lighting, cascaded shadow maps, screen-space ambient occlusion, temporal anti-aliasing where supported, and a scalable post-processing chain. Each feature must have a lower-cost fallback for mobile GPUs.

### Phase D — open-world scalability

Add GPU-driven visibility/indirect drawing only where device features permit, material/mesh batching, streaming-aware resource residency, and profiling counters. Avoid assuming desktop-only features exist on Android.

## Acceptance criteria

- Existing game path still renders with the old implementation.
- New renderer components compile with the current C++17/Android NDK toolchain.
- No Vulkan validation errors in initialization, resize, frame submission, or shutdown.
- No use-after-free across frames in flight.
- Visual comparison covers opaque, alpha-tested, blended, skinned, shadowed, and UI draws.
- Performance is measured on target devices; no illustrative FPS values are treated as benchmark results.
- The old implementation is removed only in a later reviewed change after parity is demonstrated.

## First implementation task

Extract device/capability discovery and swapchain lifecycle behind internal classes while preserving the `VulkanEngine` public interface. Do not change shader output or visual behavior in this first step.
