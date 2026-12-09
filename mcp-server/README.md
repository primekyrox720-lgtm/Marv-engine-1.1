# Marv MCP Cloud Server

Cloudflare Worker gateway that exposes Marv Engine commands over MCP and queues them for a connected Android editor/runtime.

> Status: scaffold / integration in progress. This is not deployed, and the Android command consumer is not implemented yet. A queued MCP command is **not** proof that the engine executed it.

## Architecture

`ChatGPT (MCP client) → HTTPS /mcp → MarvMCP Worker → DeviceHub Durable Object ← HTTPS polling ← Marv Engine Android bridge`

The phone initiates outbound HTTPS requests, so no public inbound port on Android is required.

## Current MCP tools

- `marv_device_status`
- `marv_create_project`
- `marv_create_scene`
- `marv_add_object`
- `marv_set_transform`
- `marv_run_scene`
- `marv_capture_viewport`
- `marv_command_status`

The command tools enqueue work and return a command ID. The Android bridge must poll for commands, execute them on the engine/editor thread, and post a success/failure result.

## Versioned REST API

The same Worker now exposes a versioned REST surface at `/api/v1` for authorized clients that need HTTP instead of MCP:

- `GET /api/v1` — API index.
- `GET /api/v1/status` — Worker and Android heartbeat.
- `GET /api/v1/capabilities` — command list with implementation status.
- `POST /api/v1/commands` — validate and enqueue a command (HTTP 202 means queued, not completed).
- `GET /api/v1/commands/{command_id}` — retrieve command state/result.

These endpoints use `Authorization: Bearer <MCP_ACCESS_TOKEN>` in this initial scaffold and share the MCP command queue. Full request/response examples and current limitations are documented in [API.md](./API.md). This is not yet the scoped OAuth 2.1 authorization server described in the authentication design.

## Deploy on the free Cloudflare Workers plan

1. Install Node.js 20+ and run `npm install` in this directory.
2. Create a free Cloudflare account and authenticate with `npx wrangler login`.
3. Set two different long random secrets: `npx wrangler secret put MARV_API_TOKEN` (Android bridge) and `npx wrangler secret put MCP_ACCESS_TOKEN` (ChatGPT MCP endpoint). Never reuse or commit these values.
4. Deploy: `npm run deploy`.
5. The Worker rejects requests to `/mcp` unless they carry `Authorization: Bearer <MCP_ACCESS_TOKEN>`. Configure the same bearer credential in the ChatGPT MCP connection. Keep both secrets private.
6. Configure the ChatGPT MCP connection with the deployed HTTPS `/mcp` endpoint and the chosen authentication method.

Cloudflare free-plan quotas and product availability can change; check the current Cloudflare dashboard before deployment.

## Android bridge HTTP contract

Base URL: the deployed Worker URL. Send `Authorization: Bearer <MARV_API_TOKEN>` on every `/device/*` request.

- `POST /device/heartbeat` — body may be empty; call periodically while the app is connected.
- `GET /device/next` — returns `{ "command": null }` or a command object. Poll at a modest interval (for example, 1–2 seconds).
- `POST /device/result` — JSON body: `{ "id": "...", "state": "succeeded" | "failed", "result": {}, "error": "..." }`.

The Android app now launches a setup dialog for the Worker HTTPS base URL and `MARV_API_TOKEN`, stores them in app-private preferences, and polls every two seconds. Native commands are queued from the Java network thread and dispatched on the native main loop. In this first bridge iteration, `create_scene`, `add_object`, and `set_transform` mutate the CPU-side `EditorScene` document; they do not yet render in Vulkan. `create_project`, `run_scene`, and `capture_viewport` deliberately return failure until those engine features are implemented. The bridge must validate every command and asset path, use a project-root allowlist, and marshal engine mutations onto the render/editor thread. Never execute arbitrary shell commands or arbitrary filesystem paths from MCP input.

## Local development

```sh
npm install
npx wrangler dev
```

For local testing, configure a development secret with `npx wrangler secret put MARV_API_TOKEN`.

## Next implementation step

Implement the Android-side bridge in Marv Engine: authenticated HTTPS polling, command validation/dispatch, command acknowledgements, and real viewport capture upload. Then test each tool against the running app before describing it as operational.
