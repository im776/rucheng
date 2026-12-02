# 贡献指南

感谢你愿意改进如承 (Rucheng)。这是一个小型 C++20 项目，改动门槛刻意保持低。

## 开发环境

```bash
git clone <repo> && cd rucheng
./scripts/setup_deps.sh      # 无 root 拉取 libcurl / nlohmann-json 头文件
./scripts/build.sh           # 编译
```

需要 g++ 13+（或 clang 16+）与 CMake 3.16+。

## 提交前自检

```bash
./scripts/build.sh                          # 必须零警告
./build/policy_test && ./build/shell_exec_test && ./build/batch_test \
  && ./build/provider_test && ./build/interrupt_test && ./build/vision_test \
  && ./build/plan_test && ./build/utf8_test && ./build/mcp_test && ./build/skills_test
./scripts/check_win32.sh                    # 若改动了 platform/interrupt
```

如果改动了前端，跑一次渲染检查：

```bash
./scripts/preview.sh build/ui.png && ./scripts/preview.sh build/s.png settings
```

## 代码约定

- `-Wall -Wextra -Wpedantic` 零警告；不引入新的第三方依赖（除非有充分理由）
- 平台相关代码只能写在 `src/platform.cpp` 的 `#ifdef _WIN32` 分支里，
  业务代码禁止直接使用 POSIX API（`check_win32.sh` 会检查）
- 字符串截断一律用 `truncateUtf8()`，JSON 序列化用 `error_handler_t::replace`
- 新增工具必须走 `ToolRegistry`，并在描述里写清参数含义与风险
- 权限相关的改动必须补 `policy_test` 用例

## 提交信息

遵循 Conventional Commits：`feat:` / `fix:` / `refactor:` / `docs:` / `test:` / `chore:`。
（模型自己开工时会加载 `skills/commit-message/SKILL.md` 按此规范生成。）

## 安全

- 不要提交任何密钥、会话记录、`.agent_*` 日志；`scripts/backup_clean.sh` 会自动校验
- 发现安全问题时请先私下联系维护者，不要在公开 issue 里贴可利用细节

## 许可

提交即表示同意以 Apache-2.0 授权你的贡献。
注意不要引入 GPL 代码 —— 现有的 readline 依赖是**可选且默认关闭**的。
