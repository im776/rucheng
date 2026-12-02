#include "agent/plan.hpp"

#include <sstream>
#include <vector>

namespace agent {
namespace {

constexpr std::size_t kMaxSteps = 30;

std::string trim(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

}  // namespace

std::string toString(StepStatus s) {
    switch (s) {
        case StepStatus::Pending: return "pending";
        case StepStatus::InProgress: return "in_progress";
        case StepStatus::Done: return "done";
        case StepStatus::Failed: return "failed";
    }
    return "pending";
}

StepStatus stepStatusFromString(const std::string& s) {
    const std::string v = trim(s);
    if (v == "in_progress" || v == "in-progress" || v == "doing" || v == "进行中") {
        return StepStatus::InProgress;
    }
    if (v == "done" || v == "completed" || v == "finished" || v == "完成") {
        return StepStatus::Done;
    }
    if (v == "failed" || v == "error" || v == "失败") return StepStatus::Failed;
    return StepStatus::Pending;
}

bool PlanStore::set(const nlohmann::json& steps, std::string* err) {
    const nlohmann::json* arr = nullptr;
    if (steps.is_array()) {
        arr = &steps;
    } else if (steps.is_object() && steps.contains("steps") && steps["steps"].is_array()) {
        arr = &steps["steps"];
    }
    if (!arr) {
        if (err) *err = "steps 必须是数组";
        return false;
    }
    if (arr->empty()) {
        if (err) *err = "steps 不能为空；要清空计划请用 /plan clear";
        return false;
    }
    if (arr->size() > kMaxSteps) {
        if (err) *err = "步骤过多（超过 " + std::to_string(kMaxSteps) + " 条）";
        return false;
    }

    std::vector<PlanStep> parsed;
    parsed.reserve(arr->size());
    for (const auto& item : *arr) {
        PlanStep st;
        if (item.is_string()) {
            st.title = trim(item.get<std::string>());
        } else if (item.is_object()) {
            st.title = trim(item.value("title", item.value("step", "")));
            st.status = stepStatusFromString(item.value("status", "pending"));
        }
        if (st.title.empty()) {
            if (err) *err = "存在空标题的步骤";
            return false;
        }
        parsed.push_back(std::move(st));
    }
    if (parsed.empty()) {
        if (err) *err = "解析后没有有效步骤";
        return false;
    }

    steps_ = std::move(parsed);
    ++revision_;
    return true;
}

void PlanStore::clear() {
    if (steps_.empty()) return;
    steps_.clear();
    ++revision_;
}

int PlanStore::doneCount() const {
    int n = 0;
    for (const auto& s : steps_) {
        if (s.status == StepStatus::Done) ++n;
    }
    return n;
}

int PlanStore::inProgressCount() const {
    int n = 0;
    for (const auto& s : steps_) {
        if (s.status == StepStatus::InProgress) ++n;
    }
    return n;
}

std::string PlanStore::render() const {
    if (steps_.empty()) return "(暂无计划)";
    std::ostringstream os;
    os << "任务清单（" << doneCount() << "/" << steps_.size() << " 完成）\n";
    int idx = 1;
    for (const auto& s : steps_) {
        const char* mark = "○";
        switch (s.status) {
            case StepStatus::Done: mark = "✓"; break;
            case StepStatus::InProgress: mark = "▶"; break;
            case StepStatus::Failed: mark = "✗"; break;
            case StepStatus::Pending: mark = "○"; break;
        }
        os << "  " << mark << " " << idx++ << ". " << s.title;
        if (s.status == StepStatus::InProgress) os << "   ← 进行中";
        else if (s.status == StepStatus::Failed) os << "   ← 失败";
        os << "\n";
    }
    return os.str();
}

nlohmann::json PlanStore::toJson() const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& s : steps_) {
        arr.push_back({{"title", s.title}, {"status", toString(s.status)}});
    }
    return arr;
}

bool PlanStore::fromJson(const nlohmann::json& j) {
    std::string err;
    if (j.is_array()) return set(j, &err);
    if (j.is_object() && j.contains("steps")) return set(j["steps"], &err);
    return false;
}

Tool makePlanTool(PlanStore* store) {
    Tool t;
    t.name = "update_plan";
    t.description =
        "维护当前会话的任务清单，用于多步任务的规划与进度跟踪。"
        "整表替换语义：每次调用要传入完整的步骤列表（含已完成步骤），框架据此显示进度。"
        "使用原则：只有需要 3 步以上、跨多次工具调用才能完成的任务才建计划；"
        "简单问题不要建计划。执行中把正在做的那一步标为 in_progress（同一时刻只保留一个），"
        "完成后立即改为 done，失败改成 failed。";
    t.parameters = nlohmann::json{
        {"type", "object"},
        {"properties",
         {{"steps",
           {{"type", "array"},
            {"description", "完整的任务步骤列表（最多 30 条）"},
            {"items",
             {{"type", "object"},
              {"properties",
               {{"title", {{"type", "string"}, {"description", "这一步要做什么（简短）"}}},
                {"status",
                 {{"type", "string"},
                  {"enum", nlohmann::json::array(
                               {"pending", "in_progress", "done", "failed"})},
                  {"description", "步骤状态，默认 pending"}}}}},
              {"required", nlohmann::json::array({"title"})}}}}},
          {"note", {{"type", "string"}, {"description", "可选：本次进度更新的简短说明"}}}}},
        {"required", nlohmann::json::array({"steps"})}};

    t.handler = [store](const nlohmann::json& args) -> std::string {
        if (store == nullptr) return "计划未启用";
        std::string err;
        if (!store->set(args.value("steps", nlohmann::json::array()), &err)) {
            return "计划更新失败：" + err;
        }
        std::string out = store->render();
        const int ip = store->inProgressCount();
        if (ip > 1) {
            out += "提示：当前有 " + std::to_string(ip) +
                   " 步同时处于 in_progress，建议只保留一步在进行中。\n";
        }
        const std::string note = trim(args.value("note", ""));
        if (!note.empty()) out += "说明：" + note + "\n";
        if (store->doneCount() == static_cast<int>(store->size())) {
            out += "全部步骤已完成。\n";
        }
        return out;
    };
    return t;
}

}  // namespace agent
