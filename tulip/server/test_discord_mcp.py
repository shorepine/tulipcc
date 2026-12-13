"""Tests for discord_mcp: MCP protocol, public-channel gate, GET-only Discord access.

Run: python3 -m pytest tulip/server/test_discord_mcp.py   (or python3 test_discord_mcp.py)
"""
import json
import os
import sys
from datetime import datetime, timedelta, timezone

sys.path.insert(0, os.path.dirname(__file__))
os.environ["DISCORD_MCP_SECRET"] = "s" * 32
os.environ["WORLD_DISCORD_BOT_TOKEN"] = "fake"
os.environ["DISCORD_MCP_TEAM_USER_IDS"] = "900"

import discord_mcp as dm  # noqa: E402
from fastapi import FastAPI  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

G = "100"
now = datetime.now(timezone.utc)


def sf(dt):
    return dm._snowflake_for(dt)


RECENT = sf(now - timedelta(hours=1))
OLD = sf(now - timedelta(days=5))

CHANNELS = [
    {"id": "1", "type": 4, "name": "Community"},
    {"id": "10", "type": 0, "name": "general", "parent_id": "1", "position": 0},
    {"id": "11", "type": 0, "name": "admin-actions", "parent_id": "1", "position": 1,
     "permission_overwrites": [{"id": G, "type": 0, "allow": "0", "deny": str(dm.VIEW_CHANNEL)}]},
    {"id": "12", "type": 15, "name": "help-forum", "position": 2},
]
THREADS = {"threads": [
    {"id": "20", "type": 11, "parent_id": "12", "name": "my board won't boot", "last_message_id": RECENT},
    {"id": "21", "type": 12, "parent_id": "10", "name": "private thread", "last_message_id": RECENT},
    {"id": "22", "type": 11, "parent_id": "11", "name": "thread in private chan", "last_message_id": RECENT},
]}
MSG = {"id": RECENT, "timestamp": now.isoformat(), "content": "how do I flash amyboard?",
       "author": {"id": "5", "username": "user5"}, "type": 0}
REPLY = {"id": str(int(RECENT) + 1), "timestamp": now.isoformat(), "content": "use the web flasher",
         "author": {"id": "900", "username": "brian"}, "type": 19, "referenced_message": MSG}

calls = []


def fake_get(path, params=None):
    calls.append(path)
    if path == "/users/@me/guilds":
        return [{"id": G, "name": "SPSS"}]
    if path == f"/guilds/{G}/roles":
        return [{"id": G, "permissions": str(dm.VIEW_CHANNEL)}]
    if path == f"/guilds/{G}/channels":
        return CHANNELS
    if path == f"/guilds/{G}/threads/active":
        return THREADS
    if path.startswith("/channels/") and path.endswith("/messages"):
        cid = path.split("/")[2]
        if cid in ("11", "21", "22"):
            raise AssertionError(f"read private channel {cid}")
        return [REPLY, MSG] if not (params or {}).get("before") else []
    if path.startswith("/channels/"):
        cid = path.split("/")[2]
        for t in THREADS["threads"]:
            if t["id"] == cid:
                return t
        raise dm.ToolError("404")
    raise AssertionError(path)


dm._get = fake_get
app = FastAPI()
app.include_router(dm.router)
client = TestClient(app)
URL = "/mcp/discord/" + "s" * 32


def rpc(method, params=None, mid=1):
    r = client.post(URL, json={"jsonrpc": "2.0", "id": mid, "method": method, "params": params or {}})
    assert r.status_code == 200, r.text
    return r.json()


def call(name, **args):
    res = rpc("tools/call", {"name": name, "arguments": args})["result"]
    return res, (json.loads(res["content"][0]["text"]) if not res["isError"] else res["content"][0]["text"])


def test_auth():
    assert client.post("/mcp/discord/wrong", json={}).status_code == 404
    assert client.get(URL).status_code == 405


def test_initialize_and_list():
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "t"}})
    assert r["result"]["protocolVersion"] == "2025-06-18"
    assert "tools" in r["result"]["capabilities"]
    n = client.post(URL, json={"jsonrpc": "2.0", "method": "notifications/initialized"})
    assert n.status_code == 202
    tools = rpc("tools/list")["result"]["tools"]
    assert {t["name"] for t in tools} == set(dm.TOOLS)
    assert all(t["annotations"]["readOnlyHint"] for t in tools)
    assert rpc("nope")["error"]["code"] == -32601


def test_list_channels_hides_private():
    _, data = call("list_channels", include_threads=True)
    names = [c["name"] for c in data["guilds"][0]["channels"]]
    assert names == ["help-forum", "general"] or set(names) == {"general", "help-forum"}
    assert "admin-actions" not in names
    assert [t["id"] for t in data["guilds"][0]["active_threads"]] == ["20"]


def test_read_gate():
    res, err = call("read_messages", channel_id="11")
    assert res["isError"] and "Not a public" in err
    res, err = call("read_messages", channel_id="21")
    assert res["isError"]
    res, err = call("read_messages", channel_id="22")
    assert res["isError"]
    res, err = call("read_messages", channel_id="12")
    assert res["isError"] and "forum" in err


def test_read_messages_shape():
    _, data = call("read_messages", channel_id="10", limit=10)
    m = data["messages"]
    assert [x["content"] for x in m] == ["how do I flash amyboard?", "use the web flasher"]
    assert m[1]["author"]["team"] is True and m[1]["reply_to"]["id"] == RECENT
    assert m[0]["url"] == f"https://discord.com/channels/{G}/10/{RECENT}"
    _, data = call("read_messages", channel_id="20")
    assert data["kind"] == "thread" and data["parent"] == "help-forum"


def test_recent_activity():
    _, data = call("recent_activity", hours=24)
    assert [c["name"] for c in data["channels"]] == ["general"]
    assert [t["id"] for t in data["threads"]] == ["20"]


def test_only_get():
    # every Discord access goes through _get (GET). Make sure the module never
    # references a write verb on the HTTP session.
    src = open(dm.__file__).read()
    for verb in (".post(", ".put(", ".patch(", ".delete(", "method="):
        assert verb not in src.split("router = APIRouter()")[0], verb


if __name__ == "__main__":
    for k, v in list(globals().items()):
        if k.startswith("test_"):
            v()
            print("ok", k)
