// 任务规划单测：计划校验、进度渲染、JSON 往返、工具行为
#include <iostream>
#include <string>

#include "agent/plan.hpp"

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main() {
    using namespace agent;
    using nlohmann::json;

    std::cout << "=== 创建与校验 ===\n";
    PlanStore plan;
    {
        std::string err;
        expect(plan.set(json::array({"读代码", "改实现", "跑测试"}), &err), "字符串数组可建计划");
        expect(plan.size() == 3, "步骤数为 3");
        expect(plan.doneCount() == 0, "初始无已完成步骤");
    }
    {
        std::string err;
        expect(!plan.set(json::array(), &err), "空数组被拒绝");
        expect(!err.empty(), "给出错误原因");
        expect(!plan.set(json::array({json{{"title", ""}}}), &err), "空标题被拒绝");
        json many = json::array();
        for (int i = 0; i < 40; ++i) many.push_back("step " + std::to_string(i));
        expect(!plan.set(many, &err), "超过 30 步被拒绝");
        expect(plan.size() == 3, "失败时原计划保持不变");
    }

    std::cout << "\n=== 状态与进度 ===\n";
    {
        std::string err;
        const json steps = json::array({
            json{{"title", "读代码"}, {"status", "done"}},
            json{{"title", "改实现"}, {"status", "in_progress"}},
            json{{"title", "跑测试"}},
        });
        expect(plan.set(steps, &err), "对象数组（带状态）可建计划");
        expect(plan.doneCount() == 1, "已完成计数 = 1");
        expect(plan.inProgressCount() == 1, "进行中计数 = 1");
        expect(plan.steps()[2].status == StepStatus::Pending, "缺省状态为 pending");

        const std::string text = plan.render();
        expect(text.find("1/3 完成") != std::string::npos, "渲染显示 1/3 完成");
        expect(text.find("✓ 1. 读代码") != std::string::npos, "已完成显示 ✓");
        expect(text.find("▶ 2. 改实现") != std::string::npos, "进行中显示 ▶");
        expect(text.find("← 进行中") != std::string::npos, "进行中有文字标记");
        expect(text.find("○ 3. 跑测试") != std::string::npos, "未开始显示 ○");
    }

    std::cout << "\n=== revision 与 JSON 往返 ===\n";
    {
        const unsigned before = plan.revision();
        std::string err;
        plan.set(json::array({"唯一一步"}), &err);
        expect(plan.revision() > before, "修改后 revision 自增");

        const json saved = plan.toJson();
        PlanStore restored;
        expect(restored.fromJson(saved), "fromJson 成功");
        expect(restored.size() == 1 && restored.steps()[0].title == "唯一一步", "内容一致");
    }
    {
        const unsigned before = plan.revision();
        plan.clear();
        expect(plan.empty(), "clear 后为空");
        expect(plan.revision() > before, "clear 也自增 revision");
        expect(plan.render().find("暂无计划") != std::string::npos, "空计划渲染提示");
    }

    std::cout << "\n=== update_plan 工具 ===\n";
    {
        PlanStore store;
        const Tool tool = makePlanTool(&store);
        expect(tool.name == "update_plan", "工具名为 update_plan");

        const auto out = tool.handler(
            json{{"steps", json::array({json{{"title", "第一步"}, {"status", "in_progress"}},
                                        json{{"title", "第二步"}}})},
                 {"note", "先看现状"}});
        expect(out.find("0/2 完成") != std::string::npos, "返回渲染后的清单");
        expect(out.find("说明：先看现状") != std::string::npos, "回显 note");
        expect(store.size() == 2, "计划已写入 store");

        const auto multi = tool.handler(
            json{{"steps", json::array({json{{"title", "a"}, {"status", "in_progress"}},
                                        json{{"title", "b"}, {"status", "in_progress"}}})}});
        expect(multi.find("建议只保留一步在进行中") != std::string::npos,
               "多个 in_progress 会提示");

        const auto allDone = tool.handler(
            json{{"steps", json::array({json{{"title", "a"}, {"status", "done"}},
                                        json{{"title", "b"}, {"status", "done"}}})}});
        expect(allDone.find("全部步骤已完成") != std::string::npos, "全部完成时有提示");

        const auto bad = tool.handler(json{{"steps", json::array()}});
        expect(bad.find("失败") != std::string::npos, "非法输入返回失败说明");
    }

    std::cout << "\n=== 状态字符串解析 ===\n";
    {
        expect(stepStatusFromString("in_progress") == StepStatus::InProgress, "in_progress");
        expect(stepStatusFromString("done") == StepStatus::Done, "done");
        expect(stepStatusFromString("failed") == StepStatus::Failed, "failed");
        expect(stepStatusFromString("乱写") == StepStatus::Pending, "未知状态退化为 pending");
        expect(toString(StepStatus::InProgress) == "in_progress", "toString 双向一致");
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
