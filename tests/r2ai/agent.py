"""Small ACP stdio fixture. Echo the turn number so a session restart is visible."""

import http.client
import json
import sys
from urllib.parse import urlsplit


def send(**message):
    print(json.dumps({"jsonrpc": "2.0", **message}), flush=True)


def request_seek(server):
    endpoint = urlsplit(server["url"])
    assert endpoint.hostname == "127.0.0.1"
    headers = {entry["name"]: entry["value"] for entry in server["headers"]}
    headers["Content-Type"] = "application/json"
    body = {"jsonrpc": "2.0", "id": 1, "method": "tools/call",
            "params": {"name": "r2cmd", "arguments": {"command": "s"}}}
    conn = http.client.HTTPConnection(endpoint.hostname, endpoint.port, timeout=10)
    try:
        conn.request("POST", endpoint.path, json.dumps(body), headers)
        result = json.load(conn.getresponse())["result"]
        return "declined" if result["isError"] else result["content"][0]["text"].strip()
    finally:
        conn.close()


turn = 0
tools = "--tools" in sys.argv
for line in sys.stdin:
    request = json.loads(line)
    params = request["params"]
    if request["method"] == "initialize":
        result = {"protocolVersion": 1, "agentCapabilities": {"mcpCapabilities": {"http": tools}}}
    elif request["method"] == "session/new":
        servers = params["mcpServers"]
        result = {"sessionId": "iaito"}
    elif request["method"] == "session/prompt":
        turn += 1
        text = params["prompt"][0]["text"]
        if tools:
            text = request_seek(servers[0])
        send(method="session/update", params={
            "sessionId": "iaito",
            "update": {
                "sessionUpdate": "agent_message_chunk",
                "content": {"type": "text", "text": f"{turn} {text}"},
            },
        })
        result = {"stopReason": "end_turn"}
    else:
        break
    send(id=request["id"], result=result)
