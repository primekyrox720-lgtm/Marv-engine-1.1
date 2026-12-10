import type { DeviceHub } from "./index";

interface ApiEnv {
  DEVICE_HUB: DurableObjectNamespace<DeviceHub>;
  MARV_API_TOKEN: string;
  MCP_ACCESS_TOKEN: string;
  MARV_DEVICE_ID: string;
}

type CommandType =
  | "create_project"
  | "create_scene"
  | "add_object"
  | "set_transform"
  | "run_scene"
  | "capture_viewport"
  | "get_editor_state";

const COMMAND_TYPES: CommandType[] = [
  "create_project",
  "create_scene",
  "add_object",
  "set_transform",
  "run_scene",
  "capture_viewport",
  "get_editor_state"
];

function json(data: unknown, status = 200): Response {
  return Response.json(data, {
    status,
    headers: { "cache-control": "no-store" }
  });
}

function validVector(value: unknown): value is [number, number, number] {
  return Array.isArray(value)
    && value.length === 3
    && value.every(v => typeof v === "number" && Number.isFinite(v));
}

function validateCommand(type: unknown, payload: unknown): string | null {
  if (typeof type !== "string" || !COMMAND_TYPES.includes(type as CommandType)) {
    return "Type de commande non pris en charge.";
  }
  if (!payload || typeof payload !== "object" || Array.isArray(payload)) {
    return "payload doit être un objet JSON.";
  }
  const p = payload as Record<string, unknown>;
  const validName = (max: number) =>
    typeof p.name === "string" && p.name.trim().length > 0 && p.name.length <= max;

  if (type === "create_project" && !validName(80)) return "name est requis (80 caractères maximum).";
  if (type === "create_scene" && !validName(100)) return "name est requis (100 caractères maximum).";
  if (type === "add_object") {
    if (!validName(120)) return "name est requis (120 caractères maximum).";
    if (p.asset !== undefined && (typeof p.asset !== "string" || p.asset.length > 500 || p.asset.startsWith("/") || p.asset.includes(".."))) {
      return "asset doit être un chemin relatif sûr.";
    }
    for (const key of ["position", "rotation", "scale"]) {
      if (p[key] !== undefined && !validVector(p[key])) return key + " doit contenir trois nombres finis.";
    }
  }
  if (type === "set_transform") {
    if (typeof p.object_id !== "string" || !/^\\d+$/.test(p.object_id)) return "object_id doit être un identifiant numérique.";
    for (const key of ["position", "rotation", "scale"]) {
      if (p[key] !== undefined && !validVector(p[key])) return key + " doit contenir trois nombres finis.";
    }
    if (!["position", "rotation", "scale"].some(key => p[key] !== undefined)) return "Au moins une transformation est requise.";
  }
  return null;
}

export async function handleMarvHttpApi(request: Request, env: ApiEnv): Promise<Response> {
  const url = new URL(request.url);
  if (!url.pathname.startsWith("/api/v1")) return new Response("Not found", { status: 404 });

  if (!env.MCP_ACCESS_TOKEN || request.headers.get("authorization") !== `Bearer ${env.MCP_ACCESS_TOKEN}`) {
    return json({ error: "unauthorized", message: "Jeton API invalide ou absent." }, 401);
  }

  if (request.method === "GET" && url.pathname === "/api/v1") {
    return json({
      name: "Marv Engine API",
      version: "1.0.0",
      docs: "/api/v1/capabilities",
      authentication: "Bearer token",
      endpoints: [
        "GET /api/v1/status",
        "GET /api/v1/capabilities",
        "GET /api/v1/editor/state",
        "POST /api/v1/commands",
        "GET /api/v1/commands/{command_id}"
      ]
    });
  }

  const deviceId = env.DEVICE_HUB.idFromName(env.MARV_DEVICE_ID || "main-android-device");
  const device = env.DEVICE_HUB.get(deviceId);

  if (request.method === "GET" && url.pathname === "/api/v1/capabilities") {
    return json({
      apiVersion: "1.0.0",
      commands: [
        { type: "create_scene", execution: "editor_document", status: "native_cpu_document" },
        { type: "add_object", execution: "editor_document", status: "native_cpu_document" },
        { type: "set_transform", execution: "editor_document", status: "native_cpu_document" },
        { type: "create_project", execution: "project_filesystem", status: "not_implemented" },
        { type: "run_scene", execution: "play_mode", status: "not_implemented" },
        { type: "capture_viewport", execution: "viewport_capture", status: "not_implemented" },
        { type: "get_editor_state", execution: "editor_document_readback", status: "implemented_cpu_document" }
      ],
      commandLifecycle: ["queued", "running", "succeeded", "failed"]
    });
  }

  if (request.method === "GET" && url.pathname === "/api/v1/editor/state") {
    const response = await device.fetch("https://device-hub/editor/state");
    const state = await response.json();
    return json(state);
  }

  if (request.method === "GET" && url.pathname === "/api/v1/status") {
    const response = await device.fetch("https://device-hub/status");
    const status = await response.json();
    return json({ api: "online", device: status });
  }

  if (request.method === "POST" && url.pathname === "/api/v1/commands") {
    let input: { type?: unknown; payload?: unknown };
    try {
      input = await request.json() as { type?: unknown; payload?: unknown };
    } catch {
      return json({ error: "invalid_json", message: "Corps JSON invalide." }, 400);
    }
    const validationError = validateCommand(input.type, input.payload ?? {});
    if (validationError) return json({ error: "invalid_command", message: validationError }, 400);

    const response = await device.fetch("https://device-hub/enqueue", {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ type: input.type, payload: input.payload ?? {} })
    });
    if (!response.ok) return json({ error: "queue_unavailable" }, 502);
    const command = await response.json();
    return json({ accepted: true, command }, 202);
  }

  const commandMatch = url.pathname.match(/^\/api\/v1\/commands\/([^/]+)$/);
  if (request.method === "GET" && commandMatch) {
    let id: string;
    try { id = decodeURIComponent(commandMatch[1]); } catch { return json({ error: "invalid_id" }, 400); }
    const response = await device.fetch("https://device-hub/status/" + encodeURIComponent(id));
    const data = await response.json();
    return json(data, response.status);
  }

  return json({ error: "not_found" }, 404);
}
