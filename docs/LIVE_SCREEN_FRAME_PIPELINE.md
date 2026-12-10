# Marv live screen bridge — implementation plan

## Goal

After a remote editor action, ChatGPT's connected client should receive a real frame produced by the Android Marv app, inspect it, and decide the next action. The first milestone is **one frame per requested capture/action**, not a continuous video stream.

## Current baseline

- The Android bridge polls remote commands and executes them from the NativeActivity loop.
- `get_editor_state` serializes the CPU-side `EditorScene` document.
- `capture_viewport` currently returns “not implemented”; no image is captured, uploaded, or returned.
- The current MCP `marv_capture_viewport` tool only queues a command. It does not return image content.
- No Cloudflare Worker deployment or Android device round-trip has been verified.

## Target flow

```text
ChatGPT tool call
  -> MCP: marv_capture_viewport
  -> Durable Object: enqueue capture command
  -> Android app: capture the Marv viewport after the next completed render
  -> Android app: encode a bounded JPEG/WebP frame
  -> authenticated upload to Worker / R2
  -> Durable Object: store frame metadata (frame id, sequence, dimensions, timestamp)
  -> MCP tool: return the actual image content (or a short-lived frame reference)
  -> ChatGPT inspects frame before issuing the next action
```

The command result must not report success until the image upload and frame metadata write both succeed. A queued command or an editor-state JSON response is not a screenshot.

## Capture strategy

### Preferred first implementation: in-app viewport capture

Capture only Marv's own rendered viewport, not the rest of the phone. Add a render-target/readback path to the Vulkan renderer after a completed frame. Use a staging buffer with explicit GPU-to-CPU synchronization, convert the renderer's pixel format to a supported image format, and encode at a modest resolution/quality suitable for inspection.

This avoids Android screen-recording permission prompts and avoids accidentally capturing notifications or unrelated apps. The implementation must be based on the actual swapchain/render-pass layout and synchronization in `VulkanEngine`; do not guess the pixel format or copy from an image whose layout is unknown.

### Fallback: Android MediaProjection

Use only if full-app UI capture is genuinely required and the Vulkan readback path cannot include the relevant UI. Android requires a visible user consent flow for screen capture. Do not attempt silent capture, Accessibility permission abuse, or bypass Android privacy protections. Explain that this mode can expose other apps and notifications.

## Cloud transport

- Do not put base64 frame bytes in Durable Object storage or command JSON.
- Store frame bytes in an object store (Cloudflare R2 is the intended option); store only metadata and an opaque object key in Durable Object storage.
- Authenticate uploads with a device-scoped credential, enforce a strict content type and byte-size limit, and generate unpredictable frame IDs.
- Keep only the latest few frames per device and apply a short retention policy.
- Do not expose a permanent public bucket URL. Return an authenticated frame retrieval response or a short-lived signed URL.
- Add sequence numbers so an old frame cannot overwrite a newer frame.

## MCP contract

The eventual capture tool must:
1. enqueue a capture request;
2. wait/poll for that exact command result with a bounded timeout;
3. fail clearly if the device is offline, capture fails, or the frame is stale;
4. return the real image as MCP image content where the client supports it, plus frame metadata.

A text response saying “capture requested” is not a completed capture. A URL alone is not visual inspection unless the client can actually fetch and render it.

## Action/verification loop

For the first safe milestone, keep editor actions structured (create object, set transform, select asset) rather than arbitrary phone-wide taps. After each successful mutation, request a frame and compare it with the expected scene state. Add click/drag/keyboard input only after the editor UI exposes a stable coordinate space and the action is constrained to the Marv app.

Use:
- monotonically increasing action/frame sequence numbers;
- device heartbeat expiry and explicit offline status;
- per-action acknowledgement and timeout;
- a visible pause/stop control in the Android app;
- confirmation for destructive operations (delete, overwrite, project reset);
- no action execution when the device pairing token is invalid.

## Product integration limitation

An MCP server is only a tool endpoint. It does not create a continuous video channel into every ChatGPT conversation. The client must support the custom MCP connection and MCP image content. If the current ChatGPT plan/client cannot connect this custom server, the same protocol can be tested first with a separate MCP client or a small Marv companion dashboard; this must not be described as a live connection to this ChatGPT conversation.

## Acceptance criteria for milestone 1

- Android build succeeds.
- On-device capture produces a real image of the Marv viewport.
- The frame is uploaded and associated with the exact capture command.
- MCP returns image content, not only a textual acknowledgement.
- A test client displays the image and the image corresponds to the latest rendered frame.
- A failed capture never reports `succeeded`.
- No deployment, device test, or live ChatGPT connection is claimed until each has actually been completed.
