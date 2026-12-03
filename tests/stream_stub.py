#!/usr/bin/env python3
"""流式桩服务端：把一次工具调用拆成多个 SSE chunk 返回，用于验证 tool_delta 事件。

用法:
  python3 tests/stream_stub.py 8799 &
  ./build/rucheng --base-url http://127.0.0.1:8799 --key dummy --prompt "大工具"
  # 或经 Web 服务验证 SSE：
  ./build/rucheng --web 8798 --base-url http://127.0.0.1:8799   # 需改 config 或用 settings 切换
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

TOOL_ARGS = json.dumps(
    {"path": "demo_stream.txt", "purpose": "验证流式工具参数", "confirm": True,
     "content": "line\n" * 200},
    ensure_ascii=False)


def sse(obj) -> bytes:
    return ("data: " + json.dumps(obj, ensure_ascii=False) + "\n\n").encode()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_POST(self):
        if not self.path.endswith("/chat/completions"):
            self.send_error(404)
            return
        length = int(self.headers.get("Content-Length", 0))
        payload = json.loads(self.rfile.read(length) or b"{}")
        want_stream = payload.get("stream") is True
        messages = payload.get("messages", [])
        has_tool_result = any(m.get("role") == "tool" for m in messages)

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream; charset=utf-8")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(obj):
            self.wfile.write(sse(obj))
            self.wfile.flush()

        base = {"id": "chunk", "object": "chat.completion.chunk", "model": "stub-stream"}

        if has_tool_result:
            # 第二步：收到工具结果，输出最终文本
            for piece in ["已写入", " demo_stream.txt", "（流式验证完成）"]:
                emit({**base, "choices": [{"index": 0, "delta": {"content": piece}}]})
                time.sleep(0.05)
            emit({**base, "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
                  "usage": {"prompt_tokens": 100, "completion_tokens": 10}})
        else:
            # 第一步：分片生成工具调用参数
            emit({**base, "choices": [{"index": 0, "delta": {
                "role": "assistant", "content": None}}]})
            emit({**base, "choices": [{"index": 0, "delta": {"tool_calls": [
                {"index": 0, "id": "call_stream", "type": "function",
                 "function": {"name": "write_file", "arguments": ""}}]}}]})
            step = 120
            for i in range(0, len(TOOL_ARGS), step):
                emit({**base, "choices": [{"index": 0, "delta": {"tool_calls": [
                    {"index": 0, "function": {"arguments": TOOL_ARGS[i:i + step]}}]}}]})
                time.sleep(0.08)   # 让客户端有时间显示进度
            emit({**base, "choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}],
                  "usage": {"prompt_tokens": 80, "completion_tokens": 240}})

        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *a):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8799
    print(f"stream stub on http://127.0.0.1:{port}", flush=True)
    HTTPServer(("127.0.0.1", port), Handler).serve_forever()
