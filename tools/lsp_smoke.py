#!/usr/bin/env python3
"""PL/0 LSP 端到端冒烟测试：通过真实二进制管道驱动 `pl0 lsp`。"""
from __future__ import annotations

import argparse
import json
import queue
import subprocess
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def frame_bytes(message: dict) -> bytes:
    payload = json.dumps(message, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    return b"Content-Length: " + str(len(payload)).encode("ascii") + b"\r\n\r\n" + payload


def send(proc: subprocess.Popen, message: dict) -> None:
    proc.stdin.write(frame_bytes(message))
    proc.stdin.flush()


def read_frames(stream, out: queue.Queue) -> None:
    try:
        while True:
            headers = {}
            while True:
                line = stream.readline()
                if not line:
                    return
                if line in (b"\r\n", b"\n"):
                    break
                text = line.decode("ascii", errors="replace").strip()
                if ":" not in text:
                    raise AssertionError(f"畸形帧头：{text!r}")
                key, value = text.split(":", 1)
                headers[key.strip().lower()] = value.strip()
            length = int(headers.get("content-length", "0"))
            chunks = []
            remaining = length
            while remaining > 0:
                chunk = stream.read(remaining)
                if not chunk:
                    return
                chunks.append(chunk)
                remaining -= len(chunk)
            body = b"".join(chunks)
            out.put(json.loads(body.decode("utf-8")))
    except Exception as error:  # noqa: BLE001 - 线程内错误交回主线程
        out.put({"_reader_error": str(error)})


def read_stderr(stream, sink: list) -> None:
    sink.extend(stream.read().decode("utf-8", errors="replace").splitlines())


def child_names(symbol: dict) -> set[str]:
    names = {symbol.get("name", "")}
    for child in symbol.get("children", []):
        names |= child_names(child)
    return names


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pl0", type=Path, required=True)
    args = parser.parse_args()
    pl0 = args.pl0.resolve()
    if not pl0.is_file():
        parser.error(f"找不到 pl0 可执行文件：{pl0}")

    fact = ROOT / "tests" / "cases" / "m0" / "fact_recursive" / "prog.pl0"
    fact_uri = fact.as_uri()
    source = fact.read_text(encoding="utf-8")

    proc = subprocess.Popen(
        [str(pl0), "lsp"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        cwd=str(ROOT),
    )
    frames: queue.Queue = queue.Queue()
    stderr_lines: list = []
    reader = threading.Thread(target=read_frames, args=(proc.stdout, frames), daemon=True)
    err_reader = threading.Thread(target=read_stderr, args=(proc.stderr, stderr_lines), daemon=True)
    reader.start()
    err_reader.start()
    pending: list = []

    def receive(timeout: float = 15.0) -> dict:
        message = frames.get(timeout=timeout)
        if "_reader_error" in message:
            raise AssertionError(f"读取帧失败：{message['_reader_error']}")
        return message

    def request(req_id: int, method: str, params: dict) -> dict:
        send(proc, {"jsonrpc": "2.0", "id": req_id, "method": method, "params": params})
        while True:
            message = receive()
            if "method" not in message and message.get("id") == req_id:
                return message
            pending.append(message)

    def notify(method: str, params: dict) -> None:
        send(proc, {"jsonrpc": "2.0", "method": method, "params": params})

    def wait_notification(method: str, uri: str) -> dict:
        for index, message in enumerate(pending):
            if message.get("method") == method and message.get("params", {}).get("uri") == uri:
                return pending.pop(index)
        while True:
            message = receive()
            if message.get("method") == method and message.get("params", {}).get("uri") == uri:
                return message
            pending.append(message)

    try:
        init = request(
            1,
            "initialize",
            {
                "processId": None,
                "rootUri": ROOT.as_uri(),
                "capabilities": {},
            },
        )
        assert "result" in init, init
        capabilities = init["result"]["capabilities"]
        assert capabilities["textDocumentSync"] == 1, capabilities
        for key in (
            "hoverProvider",
            "definitionProvider",
            "referencesProvider",
            "documentSymbolProvider",
            "foldingRangeProvider",
            "documentFormattingProvider",
            "codeActionProvider",
        ):
            assert capabilities[key] is True, key
        assert capabilities["renameProvider"]["prepareProvider"] is True
        print("[ok] initialize")

        notify("initialized", {})
        notify(
            "textDocument/didOpen",
            {
                "textDocument": {
                    "uri": fact_uri,
                    "languageId": "pl0",
                    "version": 1,
                    "text": source,
                }
            },
        )
        published = wait_notification("textDocument/publishDiagnostics", fact_uri)
        assert published["params"]["diagnostics"] == [], published
        print("[ok] didOpen -> publishDiagnostics (0 diagnostics)")

        max_position = {"line": 10, "character": 10}
        hover = request(2, "textDocument/hover", {"textDocument": {"uri": fact_uri}, "position": max_position})
        contents = hover["result"]["contents"]
        assert contents["kind"] == "markdown", contents
        assert "max" in contents["value"] and "Const" in contents["value"], contents["value"]
        print("[ok] hover")

        definition = request(
            3, "textDocument/definition", {"textDocument": {"uri": fact_uri}, "position": max_position}
        )
        locations = definition["result"] if isinstance(definition["result"], list) else [definition["result"]]
        assert locations and locations[0]["uri"] == fact_uri, definition
        assert locations[0]["range"]["start"]["line"] == 1, definition
        print("[ok] definition")

        references = request(
            4,
            "textDocument/references",
            {
                "textDocument": {"uri": fact_uri},
                "position": max_position,
                "context": {"includeDeclaration": True},
            },
        )
        ref_locations = references["result"]
        assert len(ref_locations) >= 2, references
        lines = {location["range"]["start"]["line"] for location in ref_locations}
        assert 1 in lines and 10 in lines, ref_locations
        print("[ok] references")

        symbols = request(5, "textDocument/documentSymbol", {"textDocument": {"uri": fact_uri}})
        assert symbols["result"], symbols
        root_symbol = symbols["result"][0]
        assert root_symbol["name"] == "demo" and root_symbol["kind"] == 2, root_symbol
        names = child_names(root_symbol)
        assert {"max", "n", "r", "fact"} <= names, names
        print("[ok] documentSymbol")

        folding = request(6, "textDocument/foldingRange", {"textDocument": {"uri": fact_uri}})
        ranges = folding["result"]
        assert ranges, folding
        assert all(item["startLine"] < item["endLine"] for item in ranges), ranges
        print("[ok] foldingRange")

        formatting = request(
            7, "textDocument/formatting", {"textDocument": {"uri": fact_uri}, "options": {"tabSize": 2}}
        )
        edits = formatting["result"]
        assert len(edits) == 1, formatting
        assert edits[0]["range"]["start"] == {"line": 0, "character": 0}, edits[0]
        assert edits[0]["newText"].endswith("\n") and "if k <= 1 then\n" in edits[0]["newText"]
        print("[ok] formatting")

        rename = request(
            8,
            "textDocument/rename",
            {
                "textDocument": {"uri": fact_uri},
                "position": {"line": 2, "character": 7},
                "newName": "k",
            },
        )
        assert "error" in rename and rename["error"]["code"] == -32602, rename
        print("[ok] rename rejected (-32602: cross-scope capture)")

        shutdown = request(9, "shutdown", {})
        assert "result" in shutdown and shutdown["result"] is None, shutdown
        notify("exit", {})
        proc.stdin.close()
        exit_code = proc.wait(timeout=15)
        assert exit_code == 0, f"pl0 lsp exit={exit_code}, stderr={stderr_lines}"
        reader.join(timeout=2)
        err_reader.join(timeout=2)
        print("[ok] shutdown -> exit (exit code 0)")

        json_files = sorted((ROOT / "vscode").rglob("*.json"))
        assert len(json_files) >= 3, json_files
        for path in json_files:
            json.loads(path.read_text(encoding="utf-8"))
        print(f"[ok] vscode JSON valid ({len(json_files)} files)")
    except Exception:
        if proc.poll() is None:
            proc.kill()
        err_reader.join(timeout=2)
        if stderr_lines:
            print("server stderr:", "\n".join(stderr_lines), file=sys.stderr)
        raise

    print("PASS lsp.smoke: initialize/didOpen/hover/definition/references/documentSymbol/foldingRange/formatting/rename-reject/shutdown/exit")
    return 0


if __name__ == "__main__":
    sys.exit(main())
