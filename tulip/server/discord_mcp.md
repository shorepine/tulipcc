# Discord MCP connector (read-only)

A remote MCP server, mounted into the World DB API on Railway, that gives a
Claude client (claude.ai custom connector, Claude Duet, …) **read-only** access
to the **public** channels of our Discord. Code: [`discord_mcp.py`](discord_mcp.py),
tests: [`test_discord_mcp.py`](test_discord_mcp.py).

- Only HTTP GETs to Discord, ever — it borrows the World DB API's
  `WORLD_DISCORD_BOT_TOKEN` but never posts.
- "Public" = `@everyone` can view the channel. Private channels the bot can see
  (e.g. #admin-actions) and private threads are hidden from every tool,
  including direct reads by id.
- Tools: `list_channels`, `read_messages` (channel or thread; before/after/around
  paging), `recent_activity` (last N hours across all public channels + active
  public threads/forum posts).

## Setup

1. Set the secret on Railway (service `tulipcc`) — the endpoint is off without it:

   ```bash
   railway variables --set DISCORD_MCP_SECRET=$(openssl rand -hex 24)
   ```

   Optional: `DISCORD_MCP_TEAM_USER_IDS=<id>,<id>` (Discord user ids; their
   messages get `"team": true` so Claude can tell a question was already
   answered), `DISCORD_MCP_GUILD_ID=<id>` to limit to one server.

2. Connector URL (no OAuth; the secret path is the credential — treat it like a password):

   ```
   https://tulipcc-production.up.railway.app/mcp/discord/<DISCORD_MCP_SECRET>
   ```

   Add it in Claude → Settings → Connectors → Add custom connector.

3. Rotate by changing `DISCORD_MCP_SECRET` and re-adding the connector.

Smoke test:

```bash
curl -s -X POST https://tulipcc-production.up.railway.app/mcp/discord/$SECRET \
  -H 'Content-Type: application/json' -H 'Accept: application/json, text/event-stream' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_channels","arguments":{}}}'
```
