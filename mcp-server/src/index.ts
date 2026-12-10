import { McpAgent } from "agents/mcp";
import { DurableObject } from "cloudflare:workers";
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { z } from "zod";
import { handleMarvHttpApi } from "./http-api";

interface Env {
  MARV_MCP: DurableObjectNamespace;
  DEVICE_HUB: DurableObjectNamespace<DeviceHub>;
  MARV_API_TOKEN: string;
  MCP_ACCESS_TOKEN: string;
  MARV_DEVICE_ID: string;
}

type CommandState = "queued" | "running" | "succeeded" | "failed";
interface DeviceCommand {
  id: string;
  type: string;
  payload: Record<string, unknown>;
  state: CommandState;
  createdAt: string;
  updatedAt: string;
  result?: unknown;
  error?: string;
}

function hub(env: Env): DurableObjectStub<DeviceHub> {
  const id = env.DEVICE_HUB.idFromName(env.MARV_DEVICE_ID || "main-android-device");
  return env.DEVICE_HUB.get(id);
}

async function enqueue(env: Env, type: string, payload: Record<string, unknown>) {
  const response = await hub(env).fetch("https://device-hub/enqueue", {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ type, payload })
  });
  if (!response.ok) throw new Error("Impossible d'ajouter la commande à la file Marv.");
  return response.json() as Promise<{ id: string; state: CommandState }>;
}

export class MarvMCP extends McpAgent<Env> {
  server = new McpServer({ name: "marv-engine", version: "0.1.0" });

  async init() {
    this.server.tool(
      "marv_device_status",
      "Vérifie si l'agent Android Marv Engine communique avec le serveur cloud.",
      {},
      async () => {
        const response = await hub(this.env).fetch("https://device-hub/status");
        const status = await response.json();
        return { content: [{ type: "text", text: JSON.stringify(status) }] };
      }
    );

    this.server.tool(
      "marv_create_project",
      "Demande à Marv Engine de créer un projet. La commande doit être exécutée par l'agent Android.",
      { name: z.string().min(1).max(80), template: z.enum(["empty", "third_person", "open_world"]).default("empty") },
      async ({ name, template }) => {
        const queued = await enqueue(this.env, "create_project", { name, template });
        return { content: [{ type: "text", text: `Commande acceptée dans la file (ID ${queued.id}). Cela ne signifie pas encore que le projet est créé.` }] };
      }
    );

    this.server.tool(
      "marv_create_scene",
      "Demande la création d'une scène dans le projet Marv actif.",
      { name: z.string().min(1).max(100) },
      async ({ name }) => {
        const queued = await enqueue(this.env, "create_scene", { name });
        return { content: [{ type: "text", text: `Création de scène mise en attente (ID ${queued.id}).` }] };
      }
    );

    this.server.tool(
      "marv_add_object",
      "Demande l'ajout d'un objet à la scène active. L'agent doit confirmer l'import et l'ajout.",
      {
        name: z.string().min(1).max(120),
        asset: z.string().max(500).optional(),
        position: z.tuple([z.number(), z.number(), z.number()]).default([0, 0, 0]),
        rotation: z.tuple([z.number(), z.number(), z.number()]).default([0, 0, 0]),
        scale: z.tuple([z.number(), z.number(), z.number()]).default([1, 1, 1])
      },
      async (args) => {
        const queued = await enqueue(this.env, "add_object", args);
        return { content: [{ type: "text", text: `Ajout d'objet mis en attente (ID ${queued.id}).` }] };
      }
    );

    this.server.tool(
      "marv_set_transform",
      "Demande de modifier la position, rotation et échelle d'un objet existant.",
      {
        object_id: z.string().min(1),
        position: z.tuple([z.number(), z.number(), z.number()]).optional(),
        rotation: z.tuple([z.number(), z.number(), z.number()]).optional(),
        scale: z.tuple([z.number(), z.number(), z.number()]).optional()
      },
      async (args) => {
        const queued = await enqueue(this.env, "set_transform", args);
        return { content: [{ type: "text", text: `Modification mise en attente (ID ${queued.id}).` }] };
      }
    );

    this.server.tool(
      "marv_run_scene",
      "Demande à l'agent Android de lancer la scène active.",
      {},
      async () => {
        const queued = await enqueue(this.env, "run_scene", {});
        return { content: [{ type: "text", text: `Lancement demandé (ID ${queued.id}); attendre le résultat de l'appareil.` }] };
      }
    );

    this.server.tool(
      "marv_capture_viewport",
      "Demande une capture réelle du viewport de Marv Engine. L'agent devra renvoyer une référence de capture.",
      {},
      async () => {
        const queued = await enqueue(this.env, "capture_viewport", {});
        return { content: [{ type: "text", text: `Capture demandée (ID ${queued.id}); aucune image n'est disponible tant que l'appareil ne l'a pas envoyée.` }] };
      }
    );

    this.server.tool(
      "marv_get_editor_state",
      "Renvoie un instantané réel du document de scène actuellement en mémoire dans l’éditeur Android (nœuds, parents, transformations, assets et visibilité). Ne prétend pas fournir une capture du viewport.",
      {},
      async () => {
        const queued = await enqueue(this.env, "get_editor_state", {});
        return { content: [{ type: "text", text: `Lecture de l’état de l’éditeur demandée (ID ${queued.id}). Interroger marv_command_status jusqu’à succeeded pour obtenir l’instantané.` }] };
      }
    );

    this.server.tool(
      "marv_command_status",
      "Récupère l'état d'une commande précédemment envoyée à Marv Engine.",
      { command_id: z.string().min(1) },
      async ({ command_id }) => {
        const response = await hub(this.env).fetch(`https://device-hub/status/${encodeURIComponent(command_id)}`);
        const data = await response.json();
        return { content: [{ type: "text", text: JSON.stringify(data) }] };
      }
    );
  }
}

export class DeviceHub extends DurableObject<Env> {
  async fetch(request: Request): Promise<Response> {
    const url = new URL(request.url);
    const auth = request.headers.get("authorization");
    if (!this.env.MARV_API_TOKEN || auth !== `Bearer ${this.env.MARV_API_TOKEN}`) {
      // Internal MCP-to-DO calls are identified by the Worker service binding path.
      if (url.pathname.startsWith("/device/") || url.pathname === "/device") {
        return new Response("Unauthorized", { status: 401 });
      }
    }

    if (request.method === "POST" && url.pathname === "/enqueue") {
      const input = await request.json() as { type: string; payload: Record<string, unknown> };
      const id = crypto.randomUUID();
      const now = new Date().toISOString();
      const command: DeviceCommand = {
        id, type: input.type, payload: input.payload ?? {}, state: "queued",
        createdAt: now, updatedAt: now
      };
      await this.ctx.storage.put(`cmd:${id}`, command);
      return Response.json({ id, state: command.state });
    }

    if (request.method === "GET" && url.pathname === "/editor/state") {
      const state = await this.ctx.storage.get<unknown>("editor_state");
      return Response.json(state ?? { available: false, message: "Aucun instantané reçu de l’éditeur." });
    }

    if (request.method === "GET" && url.pathname === "/status") {
      const device = await this.ctx.storage.get<{ connected: boolean; lastSeen?: string }>("device");
      return Response.json({ connected: Boolean(device?.connected), lastSeen: device?.lastSeen ?? null });
    }

    if (request.method === "GET" && url.pathname.startsWith("/status/")) {
      const id = decodeURIComponent(url.pathname.slice("/status/".length));
      const command = await this.ctx.storage.get<DeviceCommand>(`cmd:${id}`);
      return command ? Response.json(command) : Response.json({ error: "Commande inconnue" }, { status: 404 });
    }

    // Endpoints consumed by the Android bridge. Protect them with MARV_API_TOKEN.
    if (url.pathname.startsWith("/device/") && auth !== `Bearer ${this.env.MARV_API_TOKEN}`) {
      return new Response("Unauthorized", { status: 401 });
    }

    if (request.method === "POST" && url.pathname === "/device/heartbeat") {
      const device = { connected: true, lastSeen: new Date().toISOString() };
      await this.ctx.storage.put("device", device);
      return Response.json({ ok: true });
    }

    if (request.method === "GET" && url.pathname === "/device/next") {
      const entries = await this.ctx.storage.list<DeviceCommand>({ prefix: "cmd:" });
      const next = [...entries.values()].find(command => command.state === "queued");
      if (!next) return Response.json({ command: null });
      next.state = "running";
      next.updatedAt = new Date().toISOString();
      await this.ctx.storage.put(`cmd:${next.id}`, next);
      return Response.json({ command: next });
    }

    if (request.method === "POST" && url.pathname === "/device/result") {
      const input = await request.json() as { id: string; state: "succeeded" | "failed"; result?: unknown; error?: string };
      const command = await this.ctx.storage.get<DeviceCommand>(`cmd:${input.id}`);
      if (!command) return Response.json({ error: "Commande inconnue" }, { status: 404 });
      command.state = input.state;
      command.result = input.result;
      command.error = input.error;
      command.updatedAt = new Date().toISOString();
      await this.ctx.storage.put(`cmd:${command.id}`, command);
      if (input.state === "succeeded" && input.result && typeof input.result === "object") {
        const result = input.result as { details?: { document?: unknown; runtime?: unknown } };
        if (result.details?.document) {
          await this.ctx.storage.put("editor_state", {
            available: true,
            receivedAt: command.updatedAt,
            document: result.details.document,
            runtime: result.details.runtime ?? { viewport: "not_reported" }
          });
        }
      }
      return Response.json({ ok: true });
    }

    return new Response("Not found", { status: 404 });
  }
}

const mcpHandler = MarvMCP.serve("/mcp");

export default {
  async fetch(request: Request, env: Env, ctx: ExecutionContext): Promise<Response> {
    const url = new URL(request.url);
    if (url.pathname === "/api/v1" || url.pathname.startsWith("/api/v1/")) {
      return handleMarvHttpApi(request, env);
    }
    if (url.pathname === "/mcp" || url.pathname.startsWith("/mcp/")) {
      if (!env.MCP_ACCESS_TOKEN || request.headers.get("authorization") !== `Bearer ${env.MCP_ACCESS_TOKEN}`) {
        return new Response("Unauthorized", { status: 401 });
      }
    }
    return mcpHandler.fetch(request, env, ctx);
  }
};
