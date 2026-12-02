// 技能系统测试：扫描、frontmatter 解析、清单、use_skill 工具行为
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "agent/skills.hpp"

namespace fs = std::filesystem;

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main(int argc, char** argv) {
    using namespace agent;
    const std::string dir = argc > 1 ? argv[1] : "skills";
    const std::string tmp = "skills_test_tmp";

    std::cout << "=== 扫描真实技能目录 ===\n";
    {
        SkillRegistry reg;
        reg.scan(dir);
        expect(!reg.empty(), "扫描到技能（" + std::to_string(reg.size()) + " 个）");
        const auto names = reg.names();
        bool has_commit = false, has_review = false;
        for (const auto& n : names) {
            if (n == "commit-message") has_commit = true;
            if (n == "code-review") has_review = true;
        }
        expect(has_commit, "包含 commit-message");
        expect(has_review, "包含 code-review");

        const Skill* s = reg.find("commit-message");
        expect(s != nullptr, "能按名字取到技能");
        if (s) {
            expect(s->description.find("提交信息") != std::string::npos,
                   "frontmatter 的 description 被解析：" + s->description.substr(0, 20));
            expect(s->body.find("Conventional Commits") != std::string::npos || !s->body.empty(),
                   "正文非空");
            expect(s->body.find("---") == std::string::npos || s->body.rfind("---", 0) != 0,
                   "正文已去掉 frontmatter");
        }

        const std::string summary = reg.summary();
        expect(summary.find("可用技能") != std::string::npos, "summary 含标题");
        expect(summary.find("commit-message") != std::string::npos, "summary 列出技能名");
    }

    std::cout << "\n=== use_skill 工具 ===\n";
    {
        SkillRegistry reg;
        reg.scan(dir);
        const Tool tool = reg.makeUseSkillTool();
        expect(tool.name == "use_skill", "工具名为 use_skill");

        const std::string out = tool.handler({{"name", "code-review"}});
        expect(out.find("# 技能：code-review") != std::string::npos, "返回技能正文标题");
        expect(out.find("审查顺序") != std::string::npos, "返回完整步骤内容");

        const std::string bad = tool.handler({{"name", "no-such-skill"}});
        expect(bad.find("没有名为") != std::string::npos, "未知技能给出明确提示");
        expect(bad.find("commit-message") != std::string::npos, "未知技能时列出可用清单");

        const std::string empty = tool.handler({{"name", ""}});
        expect(empty.find("请提供技能名") != std::string::npos, "空名字被拒绝");
    }

    std::cout << "\n=== 无 frontmatter 的单个 md 文件 ===\n";
    {
        fs::remove_all(tmp);
        fs::create_directories(tmp);
        std::ofstream(tmp + "/plain.md") << "# 标题\n这是没有 frontmatter 的技能说明。\n";
        fs::create_directories(tmp + "/withdir");
        std::ofstream(tmp + "/withdir/SKILL.md")
            << "---\nname: dir-skill\ndescription: 目录形式的技能\n---\n正文内容\n";

        SkillRegistry reg;
        reg.scan(tmp);
        expect(reg.size() == 2, "扫到 2 个（单文件 + 目录/SKILL.md），实际 " +
                                    std::to_string(reg.size()));
        const Skill* plain = reg.find("plain");
        expect(plain != nullptr, "无 frontmatter 时用文件名作技能名");
        if (plain) {
            expect(plain->description.find("没有 frontmatter") != std::string::npos,
                   "无描述时取正文首行：" + plain->description.substr(0, 16));
        }
        expect(reg.find("dir-skill") != nullptr, "目录形式技能按 frontmatter 命名");
    }

    std::cout << "\n=== 边界情况 ===\n";
    {
        SkillRegistry reg;
        reg.scan("definitely-not-here-dir");
        expect(reg.empty(), "目录不存在时不报错、为空");

        Skill a;
        a.name = "dup";
        a.description = "first";
        reg.add(a);
        Skill b;
        b.name = "dup";
        b.description = "second";
        reg.add(b);
        expect(reg.size() == 1, "同名技能覆盖而非重复");
        expect(reg.find("dup")->description == "second", "后加入的覆盖前者");
    }

    fs::remove_all(tmp);
    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
