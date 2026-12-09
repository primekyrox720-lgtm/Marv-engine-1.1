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

## Deploy on the free Cloudflare Workers plan

1. Install Node.js 20+ and run `npm install` in this directory.
2. Create a free Cloudflare account and authenticate with `npx wrangler login`.
3. Set a long random shared secret: `npx wrangler secret put MARV_API_TOKEN`.
4. Deploy: `npm run deploy`.
5. Protect the `/mcp` route with Cloudflare Access or another authenticated gateway before connecting a remote MCP client. Do not publish an unauthenticated MCP endpoint.
6. Configure the ChatGPT MCP connection with the deployed HTTPS `/mcp` endpoint and the chosen authentication method.

Cloudflare free-plan quotas and product availability can change; check the current Cloudflare dashboard before deployment.

## Android bridge HTTP contract

Base URL: the deployed Worker URL. Send `Authorization: Bearer <MARV_API_TOKEN>` on every `/device/*` request.

- `POST /device/heartbeat` — body may be empty; call periodically while the app is connected.
- `GET /device/next` — returns `{ "command": null }` or a command object. Poll at a modest interval (for example, 1–2 seconds).
- `POST /device/result` — JSON body: `{ "id": "...", "state": "succeeded" | "failed", "result": {}, "error": "..." }`.

The bridge must validate every command and asset path, use a project-root allowlist, and marshal engine mutations onto the render/editor thread. Never execute arbitrary shell commands or arbitrary filesystem paths from MCP input.

## Local development

```sh
npm install
npx wrangler dev
```

For local testing, configure a development secret with `npx wrangler secret put MARV_API_TOKEN`.

## Next implementation step

Implement the Android-side bridge in Marv Engine: authenticated HTTPS polling, command validation/dispatch, command acknowledgements, and real viewport capture upload. Then test each tool against the running app before describing it as operational.
