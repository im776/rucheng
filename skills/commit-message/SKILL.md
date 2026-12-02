---
name: commit-message
description: 根据当前改动生成符合 Conventional Commits 规范的提交信息
---

# 生成提交信息

## 步骤

1. 用 `run_command` 看改动范围（只读，自动放行）：
   - `git status --short`
   - `git diff --stat`
   - 需要细节时 `git diff`（只挑关键片段）
2. 判断改动类型，映射到 Conventional Commits 前缀：

   | 改动 | 前缀 |
   | --- | --- |
   | 新功能 | `feat` |
   | 修 bug | `fix` |
   | 重构（不改行为） | `refactor` |
   | 文档 | `docs` |
   | 测试 | `test` |
   | 构建 / CI | `chore` / `ci` |
   | 性能 | `perf` |

3. 输出格式（首行 ≤ 72 字符，不加句号）：

   ```
   <type>(<scope>): <简短描述>

   - 要点一
   - 要点二
   ```

4. 只输出提交信息本身，不要额外解释；若要真的提交，先问用户是否执行 `git commit`。

## 注意

- 不要把多个不相关的改动塞进一条提交
- 描述写"做了什么"，而不是"改了哪个文件"
