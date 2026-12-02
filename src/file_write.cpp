#include "agent/tools.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;

namespace agent {
namespace {

std::string trimCopy(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

}  // namespace

nlohmann::json FileWriteConfig::toJson() const {
    return {{"enabled", enabled},
            {"workspace_root", workspace_root},
            {"allow_high_without_approval", allow_high_without_approval},
            {"max_content_bytes", max_content_bytes}};
}

FileWriteConfig FileWriteConfig::fromJson(const nlohmann::json& j) {
    FileWriteConfig c;
    if (!j.is_object()) return c;
    c.enabled = j.value("enabled", c.enabled);
    c.workspace_root = j.value("workspace_root", c.workspace_root);
    c.allow_high_without_approval = j.value("allow_high_without_approval", c.allow_high_without_approval);
    c.max_content_bytes = j.value("max_content_bytes", c.max_content_bytes);
    return c;
}

Tool makeWriteFileTool(FileWriteConfig cfg) {
    if (cfg.audit_log_path.empty() && !cfg.workspace_root.empty()) {
        cfg.audit_log_path = (fs::path(cfg.workspace_root) / ".agent_audit.log").string();
    }

    Tool t;
    t.name = "write_file";
    t.description =
        "在工作目录内创建或覆盖文本文件。一次要写多个文件时用 files 数组，"
        "不要拆成多次调用。安全策略：写入普通文件属于 medium，必须设置 confirm=true 并在 "
        "purpose 说明用途；写入隐藏文件/隐藏目录内（.env、.git/config、.bashrc 等）属于 high，"
        "需要用户认证，认证不通过则不写入。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"path", {{"type", "string"}, {"description", "单个文件路径（相对工作目录）"}}},
          {"content", {{"type", "string"}, {"description", "单个文件的内容"}}},
          {"files",
           {{"type", "array"},
            {"description", "批量写入：每项为 {path, content}"},
            {"items",
             {{"type", "object"},
              {"properties",
               {{"path", {{"type", "string"}}}, {"content", {{"type", "string"}}}}},
              {"required", nlohmann::json::array({"path", "content"})}}}}},
          {"purpose", {{"type", "string"}, {"description", "写这些文件的用途（必填，批量时统一说明）"}}},
          {"confirm", {{"type", "boolean"}, {"description", "必须显式设为 true"}}}}},
        {"required", nlohmann::json::array()}};

    t.handler = [cfg](const nlohmann::json& args) -> std::string {
        struct Entry {
            std::string path;
            std::string content;
            std::string abs;
            bool hidden = false;
            bool ok = true;
            std::string err;
        };

        std::vector<Entry> entries;
        if (args.contains("files") && args["files"].is_array()) {
            for (const auto& f : args["files"]) {
                if (!f.is_object()) continue;
                Entry e;
                e.path = trimCopy(f.value("path", ""));
                e.content = f.value("content", "");
                if (!e.path.empty()) entries.push_back(std::move(e));
                if (entries.size() >= 30) break;
            }
        }
        if (entries.empty()) {
            Entry e;
            e.path = trimCopy(args.value("path", ""));
            e.content = args.value("content", "");
            if (!e.path.empty()) entries.push_back(std::move(e));
        }
        if (entries.empty()) return std::string("请提供 path+content 或 files 数组");

        const std::string purpose = trimCopy(args.value("purpose", ""));
        const bool confirm = args.value("confirm", false);
        const bool multi = entries.size() > 1;

        // 逐条做路径与体积校验
        int hiddenCount = 0;
        for (auto& e : entries) {
            try {
                e.abs = resolveWorkspacePath(cfg.workspace_root, e.path);
            } catch (const std::exception& ex) {
                e.ok = false;
                e.err = ex.what();
                appendAudit(cfg.audit_log_path, "write_file", e.path, Privilege::Blocked,
                            "blocked", e.err, -1);
                continue;
            }
            if (e.content.size() > cfg.max_content_bytes) {
                e.ok = false;
                e.err = "内容超过上限";
                continue;
            }
            e.hidden = isHiddenPath(e.path);
            if (e.hidden) ++hiddenCount;
        }

        const Privilege level = hiddenCount > 0 ? Privilege::High : Privilege::Medium;

        // AI 自己确认（整批一次）
        if (!confirm || purpose.empty()) {
            appendAudit(cfg.audit_log_path, "write_file",
                        multi ? std::to_string(entries.size()) + " 个文件" : entries[0].path,
                        level, "needs_self_confirm", purpose, -1);
            return "需要你先自行确认：本次写入属于 " + toString(level) + " 级操作。" +
                   "请重新调用 write_file，填写 purpose 说明用途，并设置 confirm=true。";
        }

        // 隐藏文件：整批一次用户认证
        bool highApproved = false;
        if (hiddenCount > 0) {
            std::string targets;
            for (const auto& e : entries) {
                if (e.hidden) targets += (targets.empty() ? "" : ", ") + e.path;
            }
            if (cfg.allow_high_without_approval) {
                highApproved = true;
                appendAudit(cfg.audit_log_path, "write_file", targets, Privilege::High,
                            "approved_by_flag", purpose, -1);
            } else if (cfg.approver &&
                       cfg.approver("write_file: " + targets, Privilege::High,
                                    "写入 " + std::to_string(hiddenCount) +
                                        " 个隐藏文件，需要用户认证")) {
                highApproved = true;
            }
        }

        std::ostringstream os;
        if (multi) os << "批量写入 " << entries.size() << " 个文件：\n";
        int written = 0, denied = 0, skipped = 0;
        for (auto& e : entries) {
            if (!e.ok) {
                os << "  ✗ " << e.path << " —— " << e.err << "\n";
                ++skipped;
                continue;
            }
            if (e.hidden && !highApproved) {
                os << "  ✗ " << e.path << " —— 隐藏文件未通过用户认证，未写入\n";
                appendAudit(cfg.audit_log_path, "write_file", e.path, Privilege::High, "denied",
                            "隐藏文件写入未通过用户认证", -1);
                ++denied;
                continue;
            }
            try {
                const fs::path target(e.abs);
                if (target.has_parent_path()) fs::create_directories(target.parent_path());
                std::ofstream out(e.abs, std::ios::binary | std::ios::trunc);
                if (!out) {
                    os << "  ✗ " << e.path << " —— 无法写入\n";
                    ++skipped;
                    continue;
                }
                out << e.content;
                out.close();
                os << "  ✓ " << e.path << "（" << e.content.size() << " 字节";
                if (e.hidden) os << "，high 级";
                os << "）\n";
                appendAudit(cfg.audit_log_path, "write_file", e.path,
                            e.hidden ? Privilege::High : Privilege::Medium, "executed", purpose,
                            0);
                ++written;
            } catch (const std::exception& ex) {
                os << "  ✗ " << e.path << " —— " << ex.what() << "\n";
                ++skipped;
            }
        }
        if (multi) {
            os << "汇总：成功 " << written << "，因未认证跳过 " << denied << "，失败 " << skipped
               << "\n";
        }
        return os.str();
    };
    return t;
}

Tool makeEditFileTool(FileWriteConfig cfg) {
    if (cfg.audit_log_path.empty() && !cfg.workspace_root.empty()) {
        cfg.audit_log_path = (fs::path(cfg.workspace_root) / ".agent_audit.log").string();
    }

    Tool t;
    t.name = "edit_file";
    t.description =
        "定点修改已有文件：把 old_string 精确替换为 new_string。"
        "改代码优先用它——只传需要改的那一段，不要整文件重写。"
        "old_string 必须在文件中唯一（或设置 replace_all=true）。"
        "安全策略同 write_file：普通文件 medium（需 confirm=true 与 purpose），隐藏文件 high（需用户认证）。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"path", {{"type", "string"}, {"description", "相对工作目录的文件路径"}}},
          {"old_string",
           {{"type", "string"}, {"description", "要被替换的原文（须与文件内容完全一致，含缩进）"}}},
          {"new_string", {{"type", "string"}, {"description", "替换后的新内容"}}},
          {"replace_all",
           {{"type", "boolean"}, {"description", "是否替换所有出现，默认 false"}}},
          {"purpose", {{"type", "string"}, {"description", "这次修改的用途（必填）"}}},
          {"confirm", {{"type", "boolean"}, {"description", "必须显式设为 true"}}}}},
        {"required", nlohmann::json::array({"path", "old_string", "new_string"})}};

    t.handler = [cfg](const nlohmann::json& args) -> std::string {
        const std::string path = trimCopy(args.value("path", ""));
        const std::string oldStr = args.value("old_string", "");
        const std::string newStr = args.value("new_string", "");
        const std::string purpose = trimCopy(args.value("purpose", ""));
        const bool confirm = args.value("confirm", false);
        const bool replaceAll = args.value("replace_all", false);

        if (path.empty() || oldStr.empty()) return std::string("path 与 old_string 不能为空");

        std::string abs;
        try {
            abs = resolveWorkspacePath(cfg.workspace_root, path);
        } catch (const std::exception& ex) {
            appendAudit(cfg.audit_log_path, "edit_file", path, Privilege::Blocked, "blocked",
                        ex.what(), -1);
            return std::string("已拒绝：") + ex.what();
        }

        const bool hidden = isHiddenPath(path);
        const Privilege level = hidden ? Privilege::High : Privilege::Medium;

        if (!confirm || purpose.empty()) {
            appendAudit(cfg.audit_log_path, "edit_file", path, level, "needs_self_confirm",
                        purpose, -1);
            return "需要你先自行确认：修改 " + path + " 属于 " + toString(level) +
                   " 级操作。请重新调用 edit_file，填写 purpose，并设置 confirm=true。";
        }
        if (hidden) {
            bool ok = false;
            if (cfg.allow_high_without_approval) {
                ok = true;
            } else if (cfg.approver && cfg.approver("edit_file: " + path, level,
                                                    "修改隐藏文件，需要用户认证")) {
                ok = true;
            }
            if (!ok) {
                appendAudit(cfg.audit_log_path, "edit_file", path, level, "denied",
                            "隐藏文件修改未通过用户认证", -1);
                return "已拒绝：修改隐藏文件 " + path + " 需要用户认证，文件未改动。";
            }
        }

        std::ifstream in(abs, std::ios::binary);
        if (!in) return "无法打开文件: " + path;
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string content = ss.str();
        in.close();

        // 统计出现次数
        std::vector<size_t> hits;
        for (size_t pos = content.find(oldStr); pos != std::string::npos;
             pos = content.find(oldStr, pos + oldStr.size())) {
            hits.push_back(pos);
            if (hits.size() > 100) break;
        }
        if (hits.empty()) {
            return "未找到 old_string，文件未改动。请先用 read_file 确认要替换的原文（注意缩进与空格须完全一致）。";
        }
        if (hits.size() > 1 && !replaceAll) {
            return "old_string 在文件中出现 " + std::to_string(hits.size()) +
                   " 次，无法确定改哪一处。请提供更长的上下文使其唯一，或设置 replace_all=true。";
        }

        size_t count = 0;
        if (replaceAll) {
            size_t pos = 0;
            while ((pos = content.find(oldStr, pos)) != std::string::npos) {
                content.replace(pos, oldStr.size(), newStr);
                pos += newStr.size();
                ++count;
            }
        } else {
            content.replace(hits[0], oldStr.size(), newStr);
            count = 1;
        }

        std::ofstream out(abs, std::ios::binary | std::ios::trunc);
        if (!out) return "无法写入文件: " + path;
        out << content;
        out.close();

        appendAudit(cfg.audit_log_path, "edit_file", path, level, "executed", purpose, 0);
        return "已修改 " + path + "（替换 " + std::to_string(count) + " 处，" +
               std::to_string(oldStr.size()) + " -> " + std::to_string(newStr.size()) +
               " 字节，" + toString(level) + " 级）";
    };
    return t;
}


}  // namespace agent
