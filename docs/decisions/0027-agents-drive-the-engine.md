# 0027 — AI agents can drive the engine

**Date:** 2026-12-08. Decided by the owner: build everything with AI in
mind, so the engine is easy to connect to an AI agent harness.

**Status:** In force. Console commands describe their arguments and
results (#1287). `engine_player --mcp` serves MCP over stdio, so a
harness starts a headless player as its server (#1288,
`engine_player_mcp_stdio`). Point 4's pause, step and state hash exist
(#1290, `engine_player_mcp_coin_run`), as do recording and replay (the
same test), capture (`engine_player_mcp_capture_gpu`) and the log read
(`engine_unit_log_journal`). Point 1's scene and entity editing exists
(#1289, `engine_player_mcp_scene`), in the editor on its open scene
(#1622, `engine_editor_mcp_scene`). The editor and the player serve MCP on
a loopback port with `--mcp-port` (#1327, `engine_unit_mcp_socket`), and
`engine_mcp` is point 3's relay to it, starting a headless player when
none runs (`engine_mcp_relay`, `engine_mcp_relay_editor`). Unattended
runs are #1274's.

## Context

Every major engine now lets an agent drive its editor through the Model
Context Protocol (MCP), the open standard agent harnesses such as Claude
Code, Codex and Cursor speak:
- Unreal embeds an MCP server in the editor process. It answers over
  local HTTP and runs each tool call on the game thread, one at a time.
- Unity runs a small relay that speaks MCP over stdio and forwards each
  call to a bridge inside the editor, which dispatches it from a tool
  registry.
- Godot's are add-ons with the same shape.

An agent can only do what the engine exposes to it. It also cannot use
a run that waits for a click or answers in prose.

## Decision

1. **Everything an author can do, an agent can do.** Each capability is
   reachable without a human:
   - from a console command or a command-line flag, so a script can reach
     it;
   - unattended, never waiting on a dialog: `--headless`, `--max-frames`
     and `ENGINE_UNATTENDED` already guarantee this;
   - with a machine-readable result: an exit code, a named state hash, a
     file, or structured output.
2. **One registry of tools.** The console command registry
   (`engine/core/console.h`) is already the place systems register
   commands. Each command also describes its arguments and its result,
   so the agent server can list and call it as an MCP tool. No system
   learns about MCP. The registry sits in `core`, so low layers register
   and never call up.
3. **An MCP server, built the way Unreal and Unity built theirs:**
   - inside the editor and the player, it runs tool calls on the main
     thread between frames, one at a time;
   - a stdio relay connects a harness to a running editor, or starts a
     headless engine when none is running.
4. **Deterministic play for agents.** An agent can step N fixed steps,
   read the state hash, capture a frame, inject recorded input, and run
   the same steps again. It verifies its own changes the way CI does.

## Consequences

- A change that adds a capability adds its command, its unattended path
  and its machine-readable result. Review checks this.
- The server is tracked work in milestone 1. Each tool family is its own
  issue, so the surface grows with the engine rather than in one drop.
