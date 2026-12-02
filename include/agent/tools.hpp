#pragma once
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/approval.hpp"

namespace agent {

// 工具统一签名：入参 JSON 对象，返回文本结果（直接回灌给模型）
using ToolHandler = std::function<std::string(const nlohmann::json&)>;

struct Tool {
    std::string name;
    std::string description;
    nlohmann::json parameters;  // JSON Schema
    ToolHandler handler;
};

class ToolRegistry {
public:
    void add(Tool tool);

    // OpenAI tools 数组；无工具时返回空数组
    nlohmann::json schemaForLlm() const;

    std::string execute(const std::string& name, const nlohmann::json& args) const;

    bool empty() const { return tools_.empty(); }
    size_t size() const { return tools_.size(); }
    std::vector<std::string> names() const;

    void setWorkspaceRoot(const std::string& root) { workspace_root_ = root; }
    const std::string& workspaceRoot() const { return workspace_root_; }

    // 内置工具：get_current_time / read_file / list_dir（均限制在工作目录内）
    static ToolRegistry makeBuiltin(const std::string& workspace_root = ".");

private:
    std::vector<Tool> tools_;
    std::string workspace_root_ = ".";
};

// ---------------------------------------------------------------------------
// 文件写入工具：普通文件 = AI 自行确认(medium)；隐藏文件 = 用户认证(high)
// ---------------------------------------------------------------------------
struct FileWriteConfig {
    bool enabled = true;
    std::string workspace_root = ".";
    ApprovalFn approver;                       // 交互式认证（CLI 注入）
    bool allow_high_without_approval = false;  // 显式放开隐藏文件认证（危险）
    std::string audit_log_path;                // 空则写 <workspace>/.agent_audit.log
    std::size_t max_content_bytes = 1024 * 1024;

    nlohmann::json toJson() const;
    static FileWriteConfig fromJson(const nlohmann::json& j);
};

Tool makeWriteFileTool(FileWriteConfig cfg);

// 定点修改：把文件里的 old_string 替换成 new_string（改动小、不易出错）
Tool makeEditFileTool(FileWriteConfig cfg);

}  // namespace agent
