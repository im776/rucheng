#include "agent/skills.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include <cctype>

namespace fs = std::filesystem;

namespace agent {
namespace {

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// 读取文件；解析可选的 --- frontmatter ---
bool parseSkillFile(const std::string& path, Skill* out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "无法读取: " + path;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string raw = ss.str();
    if (raw.empty()) {
        if (error) *error = "文件为空: " + path;
        return false;
    }

    std::string body = raw;
    // frontmatter: 以 --- 开头，到下一行 --- 结束
    const size_t head = raw.find_first_not_of(" \t\r\n");
    if (head != std::string::npos && raw.compare(head, 3, "---") == 0) {
        const size_t fm_begin = raw.find('\n', head);
        if (fm_begin != std::string::npos) {
            const size_t fm_end = raw.find("\n---", fm_begin);
            if (fm_end != std::string::npos) {
                const std::string fm = raw.substr(fm_begin + 1, fm_end - fm_begin - 1);
                std::istringstream ls(fm);
                std::string line;
                while (std::getline(ls, line)) {
                    const auto colon = line.find(':');
                    if (colon == std::string::npos) continue;
                    const std::string key = toLower(trim(line.substr(0, colon)));
                    std::string value = trim(line.substr(colon + 1));
                    if (value.size() >= 2 &&
                        ((value.front() == '"' && value.back() == '"') ||
                         (value.front() == '\'' && value.back() == '\''))) {
                        value = value.substr(1, value.size() - 2);
                    }
                    if (key == "name") out->name = value;
                    else if (key == "description") out->description = value;
                }
                body = raw.substr(raw.find('\n', fm_end + 1) == std::string::npos
                                      ? raw.size()
                                      : raw.find('\n', fm_end + 1) + 1);
            }
        }
    }

    out->body = trim(body);
    out->path = path;

    // 没有 name 就用文件名/目录名；没有 description 就取正文第一行非标题文本
    if (out->name.empty()) {
        const fs::path p(path);
        out->name = p.filename() == "SKILL.md" ? p.parent_path().filename().string()
                                               : p.stem().string();
    }
    if (out->description.empty()) {
        std::istringstream ls(out->body);
        std::string line;
        while (std::getline(ls, line)) {
            const std::string t = trim(line);
            if (t.empty() || t[0] == '#') continue;
            out->description = t.size() > 120 ? t.substr(0, 120) + "…" : t;
            break;
        }
    }
    if (out->name.empty()) {
        if (error) *error = "无法确定技能名: " + path;
        return false;
    }
    return true;
}

}  // namespace

void SkillRegistry::add(Skill skill) {
    for (auto& s : skills_) {
        if (s.name == skill.name) {
            s = std::move(skill);  // 同名覆盖
            return;
        }
    }
    skills_.push_back(std::move(skill));
}

void SkillRegistry::scan(const std::string& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_directory()) {
            const auto skill_md = entry.path() / "SKILL.md";
            if (fs::exists(skill_md, ec)) files.push_back(skill_md);
            continue;
        }
        if (entry.path().extension() == ".md" && entry.path().filename() != "README.md") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    for (const auto& f : files) {
        Skill s;
        std::string err;
        if (parseSkillFile(f.string(), &s, &err)) add(std::move(s));
    }
}

const Skill* SkillRegistry::find(const std::string& name) const {
    for (const auto& s : skills_) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

std::vector<std::string> SkillRegistry::names() const {
    std::vector<std::string> out;
    out.reserve(skills_.size());
    for (const auto& s : skills_) out.push_back(s.name);
    return out;
}

std::string SkillRegistry::summary() const {
    if (skills_.empty()) return "";
    std::ostringstream os;
    os << "## 可用技能\n"
       << "需要特定流程时调用 use_skill(name) 加载完整步骤，再按步骤执行：\n";
    for (const auto& s : skills_) {
        os << "- " << s.name;
        if (!s.description.empty()) os << "：" << s.description;
        os << "\n";
    }
    return os.str();
}

nlohmann::json SkillRegistry::toJson() const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& s : skills_) {
        arr.push_back({{"name", s.name}, {"description", s.description}, {"path", s.path}});
    }
    return arr;
}

Tool SkillRegistry::makeUseSkillTool() const {
    Tool t;
    t.name = "use_skill";
    t.description =
        "加载一个技能包的完整指令（步骤/规范/检查清单）。"
        "当任务与某个技能的描述匹配时，先调用它拿到步骤再执行，不要凭印象瞎做。"
        "调用后按返回的指令办事；若技能里要求跑命令或写文件，仍走对应的工具与授权流程。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"name", {{"type", "string"}, {"description", "技能名（见系统提示里的可用技能）"}}}}},
        {"required", nlohmann::json::array({"name"})}};

    const auto skills_copy = skills_;
    t.handler = [skills_copy](const nlohmann::json& args) -> std::string {
        const std::string want = trim(args.value("name", ""));
        if (want.empty()) return "请提供技能名";
        for (const auto& s : skills_copy) {
            if (s.name == want) {
                std::ostringstream os;
                os << "# 技能：" << s.name << "\n";
                if (!s.description.empty()) os << "> " << s.description << "\n";
                os << "\n" << s.body << "\n";
                return os.str();
            }
        }
        std::ostringstream os;
        os << "没有名为 \"" << want << "\" 的技能。可用技能：\n";
        for (const auto& s : skills_copy) os << "- " << s.name << "\n";
        return os.str();
    };
    return t;
}

}  // namespace agent
