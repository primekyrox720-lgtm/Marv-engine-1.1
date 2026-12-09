# Marv Engine — Google Sign-In, Cloud Saves and ChatGPT MCP Authorization

## Status

Architecture specification for the next implementation phase. This document does not claim that Google Sign-In, cloud persistence, or OAuth authorization is implemented or deployed.

## Product flow

1. The user opens **Settings → Accounts** in Marv Engine.
2. **Connect Google** starts Google OpenID Connect authorization using Authorization Code + PKCE. Marv receives a verified identity (stable Google `sub`), not a password.
3. Marv creates or opens the user's account namespace. Project metadata, scenes, editor settings, and save versions are stored in the cloud and scoped to that account.
4. **Connect ChatGPT (MCP)** opens the Marv connection/authorization page and displays the MCP endpoint and connection instructions.
5. The user adds the remote MCP server to ChatGPT on the web and completes OAuth consent. ChatGPT receives a Marv-scoped OAuth token, not a Google token.
6. ChatGPT can use only the Marv tools and project data allowed by the granted scopes. Write operations remain subject to explicit confirmation/approval where supported.

## Important ChatGPT client limitation

Custom MCP server connections are currently configured from ChatGPT on the web; the ChatGPT mobile app does not currently expose the custom MCP server setup flow. The Android button must therefore open the Marv connection page and explain that initial linking is completed in ChatGPT web. Do not claim that Android can silently install a custom MCP connection into a ChatGPT account.

## Identity and authorization are separate

- **Google OIDC** authenticates the human user to Marv.
- **Marv OAuth 2.1 authorization server** authorizes ChatGPT as an MCP client.
- Google access/ID tokens must never be accepted as MCP bearer tokens.
- The MCP authorization server issues short-lived access tokens and rotating/ revocable refresh tokens, bound to the Marv account and granted scopes.
- Use Authorization Code + PKCE, state, nonce, exact redirect URI matching, issuer/audience validation, and secure token storage.
- Publish OAuth authorization-server and protected-resource discovery metadata required by the MCP authorization specification. Support the client registration mechanism selected for ChatGPT (DCR or Client ID Metadata Documents) and test it against the current ChatGPT connection flow before release.

## Suggested cloud architecture

- **Cloudflare Worker**: Google OIDC callback, Marv account/session endpoints, OAuth authorization endpoints, MCP resource server, and device command gateway.
- **Durable Objects**: per-device command queue and live connection state.
- **D1**: account records, project metadata, scene metadata, settings, save/version index, OAuth grants, refresh-token hashes, and revocation state.
- **R2**: project documents, scene snapshots, thumbnails, viewport captures, and user-uploaded project files.
- **GitHub repository**: canonical read-only source for the shared asset library. The Asset Store indexes all configured asset roots recursively and fetches binaries on demand; it must not copy the full asset repository into the APK.

Do not assume a specific free-tier quota or promise unlimited storage. Keep project metadata and binary object storage separate, and show storage usage/limits in Settings.

## Account data model

Every user-owned row/object must be scoped by an immutable internal `user_id`, derived from the verified Google identity. Never use a client-supplied email or user ID as authorization proof.

Suggested records:
- `users(user_id, google_sub, email, display_name, created_at, updated_at)`
- `projects(project_id, user_id, name, created_at, updated_at)`
- `scene_saves(save_id, project_id, user_id, object_key, version, created_at)`
- `user_settings(user_id, settings_json, updated_at)`
- `oauth_grants(grant_id, user_id, client_id, scopes, refresh_token_hash, expires_at, revoked_at)`

Enforce ownership on every read, write, asset-import, command, and capture operation. A device must be paired to a user/project before it can receive that user's MCP commands.

## MCP scopes and consent

Start with narrow scopes:
- `marv:projects:read`
- `marv:projects:write`
- `marv:scenes:read`
- `marv:scenes:write`
- `marv:assets:read`
- `marv:editor:control`
- `marv:captures:read`

Show the account, project, requested permissions, and whether write/control permissions are included on the consent screen. Allow revocation from both Marv Settings and the Marv account page. Default to least privilege; do not silently grant editor control when the user only requested read access.

## Android settings UX

Add an Accounts section:
- Google account: Disconnected / Connected, account email, Sync status, Disconnect.
- ChatGPT MCP: Not linked / Authorization pending / Connected, endpoint, granted scopes, Revoke access, and **Open ChatGPT setup**.
- Cloud saves: last successful sync, pending changes, storage usage, retry, and conflict resolution.

The Android client should use the system browser or a trusted browser tab for OAuth. Do not collect Google passwords in a WebView or custom password form. Store refresh/session credentials using Android Keystore-backed encryption, not plain SharedPreferences.

## Sync behavior

- Save locally first; enqueue cloud synchronization in the background.
- Use monotonically increasing save versions and ETags/revisions to detect concurrent edits.
- Never silently overwrite a newer cloud save. Present a conflict choice or preserve both versions.
- Support offline editing and retry after reconnecting.
- Keep large asset files in the shared repository/object storage; user saves should normally store references plus user-created data, not duplicate the entire asset library.

## Device pairing and command safety

- Pair each Android editor installation to one Marv account using a short-lived one-time pairing code.
- Bind the device ID to the authenticated user and selected project.
- Replace the shared static `MARV_API_TOKEN` model with revocable per-device credentials.
- Validate every MCP command against the user's scopes, project ownership, payload schema, and safe asset-root allowlist.
- Never expose arbitrary filesystem paths, shell execution, raw GitHub write access, or unrestricted account data through MCP.
- Log command ID, actor, project, action, and result without logging access tokens or private file contents.
- Make destructive actions (delete project, overwrite save, remove assets) require explicit confirmation.

## Implementation sequence

1. Add D1/R2 bindings and migrations; create account/project/save ownership model.
2. Implement Google OIDC Authorization Code + PKCE and secure Android browser callback.
3. Implement Marv OAuth 2.1 authorization server, discovery metadata, consent, token rotation, and revocation.
4. Protect MCP tools with per-user scopes and project ownership; add device pairing.
5. Add Android Settings UI and cloud save/sync UX.
6. Add integration tests for cross-account isolation, expired/revoked tokens, PKCE/state/nonce validation, device pairing, and write approvals.
7. Test the actual ChatGPT web connection flow end-to-end before marking the feature ready.

## Acceptance criteria

- A user can sign in with Google without entering a password into Marv.
- Two Google accounts cannot read or modify each other's projects, saves, captures, or device queues.
- ChatGPT authorization is separately consented, scoped, expiring, refreshable, and revocable.
- Revoking MCP access prevents subsequent tool calls.
- Disconnecting Google does not accidentally expose or transfer account data.
- A project can be restored after reinstalling Marv and signing into the same Google account.
- Shared repository assets remain remotely indexed and are fetched only when needed.
- The APK does not bundle the full asset repository.
