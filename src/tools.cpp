#include "agent/tools.hpp"
#include "agent/platform.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;

namespace agent {
namespace {

// 把请求里的路径参数统一成列表：支持单值 path 和批量 paths
std::vector<std::string> collectPaths(const nlohmann::json& args, const char* single_key,
                                      const char* array_key) {
    std::vector<std::string> out;
    if (args.contains(array_key)) {
        const auto& arr = args[array_key];
        if (arr.is_array()) {
            for (const auto& v : arr) {
                if (v.is_string()) out.push_back(v.get<std::string>());
            }
        } else if (arr.is_string()) {
            out.push_back(arr.get<std::string>());
        }
    }
    if (out.empty() && args.contains(single_key) && args[single_key].is_string()) {
        out.push_back(args[single_key].get<std::string>());
    }
    if (out.size() > 50) out.resize(50);  // 单次批量上限
    return out;
}

}  // namespace

void ToolRegistry::add(Tool tool) { tools_.push_back(std::move(tool)); }

nlohmann::json ToolRegistry::schemaForLlm() const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : tools_) {
        arr.push_back({{"type", "function"},
                       {"function",
                        {{"name", t.name},
                         {"description", t.description},
                         {"parameters", t.parameters}}}});
    }
    return arr;
}

std::string ToolRegistry::execute(const std::string& name, const nlohmann::json& args) const {
    for (const auto& t : tools_) {
        if (t.name != name) continue;
        try {
            return t.handler(args);
        } catch (const std::exception& e) {
            return std::string("工具执行异常: ") + e.what();
        }
    }
    return "未知工具: " + name;
}

std::vector<std::string> ToolRegistry::names() const {
    std::vector<std::string> out;
    out.reserve(tools_.size());
    for (const auto& t : tools_) out.push_back(t.name);
    return out;
}

ToolRegistry ToolRegistry::makeBuiltin(const std::string& workspace_root) {
    ToolRegistry reg;
    const std::string root = fs::weakly_canonical(workspace_root).string();
    reg.setWorkspaceRoot(root);

    reg.add({"get_current_time", "获取本机当前日期与时间（含星期）。",
             nlohmann::json{{"type", "object"},
                            {"properties", nlohmann::json::object()},
                            {"required", nlohmann::json::array()}},
             [](const nlohmann::json&) {
                 const auto now = std::chrono::system_clock::now();
                 const std::time_t t = std::chrono::system_clock::to_time_t(now);
                 std::tm tm{};
                 platform::localTime(t, &tm);
                 char buf[80];
                 std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %A", &tm);
                 return std::string(buf);
             }});

    reg.add({"read_file",
             "读取工作目录内一个或多个文本文件。默认每个文件最多 20000 字符，"
             "超出会被截断；大文件请用 offset/limit 按行号分段读取。"
             "一次要读多个文件时用 paths 数组，不要拆成多次调用。",
             nlohmann::json{
                 {"type", "object"},
                 {"properties",
                  {{"path",
                    {{"type", "string"}, {"description", "单个文件路径（相对工作目录）"}}},
                   {"paths",
                    {{"type", "array"},
                     {"items", {{"type", "string"}}},
                     {"description", "批量读取的路径列表，最多 50 个"}}},
                   {"offset",
                    {{"type", "integer"},
                     {"description", "起始行号（从 1 开始），用于分段读取大文件"}}},
                   {"limit",
                    {{"type", "integer"},
                     {"description", "读取的行数上限，默认读到文件末尾"}}}}},
                 {"required", nlohmann::json::array()}},
             [root](const nlohmann::json& args) {
                 const auto paths = collectPaths(args, "path", "paths");
                 if (paths.empty()) return std::string("请提供 path 或 paths");

                 const long offset = args.value("offset", 0L);
                 const long limit = args.value("limit", 0L);

                 std::ostringstream os;
                 const bool multi = paths.size() > 1;
                 int okCount = 0;
                 for (const auto& p : paths) {
                     if (multi) os << "--- " << p << " ---\n";
                     try {
                         const std::string abs = resolveWorkspacePath(root, p);
                         std::ifstream in(abs, std::ios::binary);
                         if (!in) {
                             os << (multi ? "(无法打开)\n" : "无法打开文件: " + p);
                             continue;
                         }
                         std::ostringstream ss;
                         ss << in.rdbuf();
                         std::string s = ss.str();

                         if (offset > 0 || limit > 0) {
                             // 按行范围读取（大文件分段）
                             std::istringstream lines(s);
                             std::string line;
                             long ln = 0, taken = 0;
                             const long from = (offset > 0) ? offset : 1;
                             std::ostringstream picked;
                             long total = 0;
                             while (std::getline(lines, line)) {
                                 ++ln;
                                 ++total;
                                 if (ln < from) continue;
                                 if (limit > 0 && taken >= limit) continue;  // 继续数总行数
                                 picked << line << "\n";
                                 ++taken;
                             }
                             os << picked.str();
                             os << "（文件共 " << total << " 行，本次返回第 " << from << "-"
                                << (from + taken - 1) << " 行";
                             if (taken == 0) os << "，范围超出行数";
                             os << "）\n";
                         } else {
                             constexpr size_t kMax = 20000;
                             if (s.size() > kMax) {
                                 s = truncateUtf8(s, kMax) +
                                     "\n...[已截断，请用 offset/limit 分段读取剩余部分]";
                             }
                             os << s;
                             if (!s.empty() && s.back() != '\n') os << "\n";
                         }
                         ++okCount;
                     } catch (const std::exception& e) {
                         os << "已拒绝: " << e.what() << "\n";
                     }
                 }
                 if (multi) {
                     os << "（共请求 " << paths.size() << " 个文件，成功读取 " << okCount
                        << " 个）\n";
                 }
                 return os.str();
             }});

    reg.add({"list_dir",
             "列出工作目录内一个或多个目录的文件名。一次要列多个目录时用 paths 数组。",
             nlohmann::json{
                 {"type", "object"},
                 {"properties",
                  {{"path",
                    {{"type", "string"},
                     {"description", "单个目录路径（相对工作目录），默认 ."}}},
                   {"paths",
                    {{"type", "array"},
                     {"items", {{"type", "string"}}},
                     {"description", "批量列出的目录列表"}}}}},
                 {"required", nlohmann::json::array()}},
             [root](const nlohmann::json& args) {
                 auto paths = collectPaths(args, "path", "paths");
                 if (paths.empty()) paths.push_back(".");
                 std::ostringstream os;
                 const bool multi = paths.size() > 1;
                 for (const auto& p : paths) {
                     if (multi) os << "--- " << p << " ---\n";
                     try {
                         const std::string abs = resolveWorkspacePath(root, p);
                         int n = 0;
                         for (const auto& e : fs::directory_iterator(abs)) {
                             os << e.path().filename().string();
                             if (e.is_directory()) os << "/";
                             os << "\n";
                             ++n;
                         }
                         if (n == 0) os << "(空目录)\n";
                     } catch (const std::exception& e) {
                         os << "已拒绝: " << e.what() << "\n";
                     }
                 }
                 return os.str();
             }});

    return reg;
}

}  // namespace agent
