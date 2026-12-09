# Marv Engine HTTP API v1

This API is hosted by the same Cloudflare Worker as the Marv MCP server. It gives other authorized clients a stable REST contract while MCP remains the preferred tool interface for AI clients.

Base URL: `https://<deployed-worker-host>/api/v1`

## Authentication

Every request requires:

```http
Authorization: Bearer <MCP_ACCESS_TOKEN>
Accept: application/json
```

Use a dedicated secret and keep it out of source control, logs, screenshots, and chat. The current v1 scaffold uses the existing shared MCP bearer secret. It is not yet per-user OAuth, Google sign-in, or project-scoped authorization. Those remain separate implementation work described in `AUTHENTICATION_AND_MCP_OAUTH.md`.

## Endpoints

### GET /

Returns API name, version, authentication mode, and endpoint list.

### GET /editor/state\n\nReturns the most recently received editor document snapshot (node hierarchy, IDs, parent IDs, transforms, model asset paths, visibility and lock flags). It is `available: false` until the Android editor has sent a successful `get_editor_state` command. The snapshot is the CPU-side scene document, not a screenshot or proof of what the GPU displayed.\n\nTo request a fresh snapshot, submit a `get_editor_state` command with `POST /commands`, then poll `GET /commands/{command_id}` until it is `succeeded`; the returned `result.details` contains the snapshot.\n\n### GET /status

Returns API availability and Android device heartbeat status.

Example:

```json
{
  "api": "online",
  "device": {
    "connected": true,
    "lastSeen": "2026-12-09T12:00:00.000Z"
  }
}
```

A connected heartbeat means the app is polling; it does not prove that rendering or every editor feature works.

### GET /capabilities

Returns each command and its actual implementation status. Consumers must inspect this before requesting a feature. Current CPU document operations are not equivalent to a fully rendered/imported scene.

### POST /commands

Queues one command for the paired Android editor.

```http
POST /api/v1/commands
Content-Type: application/json
```

Example:

```json
{
  "type": "add_object",
  "payload": {
    "name": "Test cube",
    "position": [0, 0, 0],
    "rotation": [0, 0, 0],
    "scale": [1, 1, 1]
  }
}
```

Returns HTTP 202 with `accepted: true` and a command ID. HTTP 202 means queued, not executed.

Supported types:
- `create_scene`: `{ "name": "Scene" }`
- `add_object`: `{ "name": "Cube", "asset": "optional/project-relative/path.glb", "position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1] }`
- `set_transform`: `{ "object_id": "1", "position": [1,0,0] }` (any one or more of position/rotation/scale)
- `create_project`, `run_scene`, `capture_viewport`: accepted by the queue, but currently report not implemented on the Android side.

### GET /commands/{command_id}

Returns the current command record and state: `queued`, `running`, `succeeded`, or `failed`.

## Current limitations

- The API is not deployed by this repository change.
- The v1 shared bearer token is temporary scaffolding; replace it with Marv OAuth 2.1 scoped access tokens and per-device credentials before production.
- The Android bridge currently applies scene/object/transform changes to the CPU-side EditorScene document. This API version does not claim that these objects are all rendered in the viewport.
- Real project persistence, asset catalogue/search/import, run mode, viewport capture/upload, viewport capture/upload, and end-to-end live ChatGPT connection still need implementation and tests. Scene readback is available for the CPU-side document only; GPU viewport verification is separate.
- The Android bridge currently stores its device token in app-private preferences; secure Keystore-backed storage and device pairing are required before production.

## Intended flow

`ChatGPT MCP client or another authorized client → Marv Worker REST/MCP → Durable Object command queue → Android bridge → editor main thread → command result`

MCP tools and REST endpoints share the same command queue and device bridge; there is no second editor-control implementation.
