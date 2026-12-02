# 安全策略

## 报告漏洞

**请不要在公开 issue 里贴可利用细节。** 优先使用 GitHub 的
[私密漏洞报告](https://docs.github.com/en/code-security/security-advisories/guidance-on-reporting-and-writing-information-about-vulnerabilities/privately-reporting-a-security-vulnerability)
（仓库 Security 标签页 → Report a vulnerability）。

如果暂时无法使用该渠道，可以开一个 issue 只写"存在安全问题，请给联系方式"，
维护者会与你建立私下沟通。

## 支持范围

| 版本 | 是否接受安全修复 |
| --- | --- |
| 最新 release | ✅ |
| main 分支 | ✅ |
| 更早版本 | ❌（请先升级） |

## 已知的设计边界（不是漏洞）

本项目是一个**本地 Agent**，它会按用户授权执行命令、读写文件、联网请求。
以下行为是设计如此，不算漏洞：

1. **`--allow-high` 会关闭高权限认证**：这是显式危险开关，启动横幅会标注。
2. **命令分级是文本启发式**：刻意构造的混淆（变量展开、编码后再执行）可能绕过分级判定。
   真实隔离需要内核级沙箱（Landlock 等），属于待办项而非缺陷；
   在不可信的工作目录里，建议不要启用 `run_command`（`--shell off`）。
3. **技能 / MCP 工具不会绕过权限**：它们只影响"做什么"，不改变授权判定。
4. **本地 Web UI 无鉴权**：默认只监听 `127.0.0.1`；若你改成监听公网地址，
   必须自行加反向代理鉴权。

## 我们关心的真实问题

- 权限判定可以被**非刻意构造**的常规命令绕过（例如某个常用命令被误判为只读）
- 路径越界（`..` / 符号链接）导致写到工作目录之外
- 环境变量脱敏失效，把 `*_API_KEY` 泄漏给子进程
- 会话/日志文件权限不当，导致其他本地用户可读
- 解析远程响应时的内存安全（我们用 ASan + UBSan 跑 CI）
- 非法 UTF-8 等输入导致的崩溃（已有 `tests/utf8_test.cpp` 回归）

## 处理流程

1. 48 小时内确认收到
2. 评估影响范围与修复方案
3. 修复并发布补丁版本，Release Notes 中致谢（除非你要求匿名）
