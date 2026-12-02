#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/tools.hpp"

namespace agent {

// 一个技能包：目录下的 SKILL.md（可带 frontmatter）或单个 .md 文件
struct Skill {
    std::string name;         // 技能标识（用于 use_skill）
    std::string description;  // 一句话说明，供模型判断何时使用
    std::string path;         // 源文件路径
    std::string body;         // 正文（去掉 frontmatter 的完整指令）
};

class SkillRegistry {
public:
    // 扫描目录：子目录里的 SKILL.md 优先，其次目录下的 *.md 单文件
    void scan(const std::string& dir);

    void add(Skill skill);

    bool empty() const { return skills_.empty(); }
    std::size_t size() const { return skills_.size(); }

    const std::vector<Skill>& all() const { return skills_; }
    const Skill* find(const std::string& name) const;

    std::vector<std::string> names() const;

    // 供 system prompt 使用的技能清单（name：description）
    std::string summary() const;

    nlohmann::json toJson() const;

    // 注册 use_skill 工具：模型调用后拿到完整技能指令
    Tool makeUseSkillTool() const;

private:
    std::vector<Skill> skills_;
};

}  // namespace agent
