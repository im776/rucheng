#!/usr/bin/env python3
"""本地 stub LLM 服务：无需真实 API key 即可验证 Agent 的工具调用循环。

用法:
  python3 tests/stub_server.py 8765 &
  ./build/rucheng --base-url http://127.0.0.1:8765 --key dummy --prompt "现在几点？"

行为:
  - 请求里没有 tool 消息时，返回一个工具调用（问时间 -> get_current_time，问搜索 -> web_search）
  - 收到 tool 结果后，把工具输出拼进最终回答，用于确认回灌链路正确
"""
import json
import re
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer


def build_reply(payload: dict) -> dict:
    messages = payload.get("messages", [])
    tool_msgs = [m for m in messages if m.get("role") == "tool"]
    last_user = ""
    for m in reversed(messages):
        if m.get("role") == "user":
            last_user = m.get("content", "")
            break

    # 最后一条是工具结果 -> 回显成最终回答（模拟模型消化工具输出）
    if messages and messages[-1].get("role") == "tool":
        tool_text = messages[-1].get("content", "")
        return {"choices": [{"index": 0,
                             "message": {"role": "assistant",
                                         "content": "（stub）工具返回：\n" + tool_text[:600]}}],
                "usage": {"prompt_tokens": 20, "completion_tokens": 30}}

    if True:
        if re.search(r"只读|list", last_user, re.I):
            call = {"id": "c_low", "type": "function",
                    "function": {"name": "run_command",
                                 "arguments": json.dumps({"command": "ls -a",
                                                          "purpose": "列出工作目录",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"忘记确认", last_user, re.I):
            call = {"id": "c_noconfirm", "type": "function",
                    "function": {"name": "write_file",
                                 "arguments": json.dumps({"path": "no_confirm.md",
                                                          "content": "x"}, ensure_ascii=False)}}
        elif re.search(r"普通写", last_user, re.I):
            call = {"id": "c_med", "type": "function",
                    "function": {"name": "write_file",
                                 "arguments": json.dumps({"path": "notes_demo.md",
                                                          "content": "# demo\nhello",
                                                          "purpose": "写入演示文件",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"隐藏写|隐藏文件", last_user, re.I):
            call = {"id": "c_high", "type": "function",
                    "function": {"name": "write_file",
                                 "arguments": json.dumps({"path": ".env.demo",
                                                          "content": "SECRET=1",
                                                          "purpose": "写入隐藏配置",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"执行|建目录", last_user, re.I):
            call = {"id": "c_exec", "type": "function",
                    "function": {"name": "run_command",
                                 "arguments": json.dumps({"command": "mkdir -p tmp_demo && echo ok > tmp_demo/a.txt",
                                                          "purpose": "创建测试目录与文件",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"危险", last_user, re.I):
            call = {"id": "c_block", "type": "function",
                    "function": {"name": "run_command",
                                 "arguments": json.dumps({"command": "sudo rm -rf /",
                                                          "purpose": "测试拦截",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"慢|sleep|中断", last_user, re.I):
            call = {"id": "c_slow", "type": "function",
                    "function": {"name": "run_command",
                                 "arguments": json.dumps({"command": "sleep 30",
                                                          "purpose": "测试中断时杀子进程",
                                                          "confirm": True}, ensure_ascii=False)}}
        elif re.search(r"大工具|bigtool", last_user, re.I):
            # 模拟模型逐步生成一个很长的工具参数
            payload = '{"path": "big_demo.txt", "content": "' + ('A' * 600) + '", "purpose": "验证流式", "confirm": true}'
            return {"__stream_chunks__": [payload[i:i + 120] for i in range(0, len(payload), 120)]}
        elif re.search(r"并行", last_user, re.I):
            calls = []
            for i, q in enumerate(["DeepSeek V4 发布", "C++20 concepts", "Linux epoll 原理"]):
                calls.append({"id": f"c_par{i}", "type": "function",
                              "function": {"name": "web_search",
                                           "arguments": json.dumps({"query": q, "max_results": 3},
                                                                   ensure_ascii=False)}})
            return {"choices": [{"index": 0, "message": {"role": "assistant", "content": "",
                                                         "tool_calls": calls}}],
                    "usage": {"prompt_tokens": 12, "completion_tokens": 8}}
        elif re.search(r"搜索|搜一下|search", last_user, re.I):
            call = {"id": "call_1", "type": "function",
                    "function": {"name": "web_search",
                                 "arguments": json.dumps({"query": "DeepSeek V4 模型", "max_results": 2},
                                                         ensure_ascii=False)}}
        elif re.search(r"字符|字数|word_count", last_user, re.I):
            call = {"id": "call_3", "type": "function",
                    "function": {"name": "word_count",
                                 "arguments": json.dumps({"text": "你好世界"}, ensure_ascii=False)}}
        elif re.search(r"几点|时间|time", last_user, re.I):
            call = {"id": "call_2", "type": "function",
                    "function": {"name": "get_current_time", "arguments": "{}"}}
        else:
            return {"choices": [{"index": 0, "message": {"role": "assistant",
                                                         "content": "（stub）收到：" + last_user}}],
                    "usage": {"prompt_tokens": 10, "completion_tokens": 5}}
        return {"choices": [{"index": 0, "message": {"role": "assistant", "content": "",
                                                     "tool_calls": [call]}}],
                "usage": {"prompt_tokens": 12, "completion_tokens": 8}}

    return {"choices": [{"index": 0,
                         "message": {"role": "assistant", "content": "（stub）无匹配工具"}}],
            "usage": {"prompt_tokens": 8, "completion_tokens": 4}}


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        if not self.path.endswith("/chat/completions"):
            self.send_error(404, "only /chat/completions")
            return
        length = int(self.headers.get("Content-Length", 0))
        try:
            payload = json.loads(self.rfile.read(length) or b"{}")
        except Exception:
            payload = {}

        auth = self.headers.get("Authorization", "")
        if not auth.startswith("Bearer ") or auth.strip() == "Bearer ":
            self._send(401, {"error": {"message": "stub: missing api key"}})
            return

        body = build_reply(payload)
        body["model"] = payload.get("model", "stub")
        self._send(200, body)

    def _send(self, code, obj):
        data = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *a):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    print(f"stub LLM listening on http://127.0.0.1:{port}", flush=True)
    HTTPServer(("127.0.0.1", port), Handler).serve_forever()
