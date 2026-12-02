#pragma once
#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/tools.hpp"

namespace agent {

enum class StepStatus { Pending, InProgress, Done, Failed };

std::string toString(StepStatus s);
StepStatus stepStatusFromString(const std::string& s);

struct PlanStep {
    std::string title;
    StepStatus status = StepStatus::Pending;
};

// 任务清单：Agent 用它做多步任务的规划与进度跟踪（整表替换语义）
class PlanStore {
public:
    // 用新的步骤列表整体替换当前计划；失败返回 false 并写 err
    bool set(const nlohmann::json& steps, std::string* err);

    void clear();

    bool empty() const { return steps_.empty(); }
    std::size_t size() const { return steps_.size(); }
    int doneCount() const;
    int inProgressCount() const;

    // 人类可读的进度表（含 ✓ ▶ ○ ✗ 标记）
    std::string render() const;

    nlohmann::json toJson() const;
    bool fromJson(const nlohmann::json& j);

    // 每次修改自增，便于上层判断"计划是否变化"
    unsigned revision() const { return revision_; }

    const std::vector<PlanStep>& steps() const { return steps_; }

private:
    std::vector<PlanStep> steps_;
    unsigned revision_ = 0;
};

// 注册到 ToolRegistry 的 update_plan 工具（会话内维护任务清单）
Tool makePlanTool(PlanStore* store);

}  // namespace agent
