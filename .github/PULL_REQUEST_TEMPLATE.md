## 这个 PR 做了什么

<!-- 一句话说明，关联 issue 请写 Closes #123 -->

## 改动类型

- [ ] 修复 bug
- [ ] 新功能
- [ ] 重构（不改变行为）
- [ ] 文档
- [ ] 构建 / CI

## 自检清单

- [ ] `./scripts/build.sh` 零警告
- [ ] `cd build && ctest --output-on-failure` 全绿
- [ ] 若改了 `src/platform.cpp` 或 `src/interrupt.cpp`：`./scripts/check_win32.sh` 通过
- [ ] 若改了权限相关逻辑：补了 `tests/policy_test.cpp` 用例
- [ ] 若改了前端：跑过 `./scripts/preview.sh` 并目视确认
- [ ] 没有提交任何 API key、会话记录、`.agent_*` 日志
- [ ] 新增依赖已说明理由（项目刻意保持依赖极少）

## 安全性说明

<!-- 若改动涉及命令执行、文件写入、权限判定，请说明边界与绕过风险 -->
