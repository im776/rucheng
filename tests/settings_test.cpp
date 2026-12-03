// 版本比较 / 权限预设 / 运行期切换 测试
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "agent/config.hpp"

#include "agent/agent.hpp"
#include "agent/updater.hpp"

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
}  // namespace

int main() {
    using namespace agent;

    std::cout << "=== 语义化版本比较 ===\n";
    expect(compareVersions("0.4.0", "0.4.0") == 0, "相同版本相等");
    expect(compareVersions("0.5.0", "0.4.0") == 1, "0.5.0 > 0.4.0");
    expect(compareVersions("0.4.1", "0.4.0") == 1, "补丁号更大");
    expect(compareVersions("1.0.0", "0.99.99") == 1, "主版本号优先");
    expect(compareVersions("v0.4.0", "0.4.0") == 0, "忽略 v 前缀");
    expect(compareVersions("0.4.0", "0.4") == 0, "缺省补零");
    expect(compareVersions("0.4.0", "0.5.0") == -1, "旧版本更小");

    std::cout << "\n=== 权限预设解析 ===\n";
    expect(toString(PermissionPreset::ReadOnly) == "readonly", "readonly 序列化");
    expect(toString(PermissionPreset::Standard) == "standard", "standard 序列化");
    expect(toString(PermissionPreset::Trusted) == "trusted", "trusted 序列化");
    expect(permissionPresetFromString("readonly") == PermissionPreset::ReadOnly, "解析 readonly");
    expect(permissionPresetFromString("trusted") == PermissionPreset::Trusted, "解析 trusted");
    expect(permissionPresetFromString("allow-high") == PermissionPreset::Trusted, "别名 allow-high");
    expect(permissionPresetFromString("乱写") == PermissionPreset::Standard, "未知值回退 standard");

    std::cout << "\n=== 运行期切换权限（影响工具表）===\n";
    {
        AgentOptions opts;
        opts.llm.api_key = "dummy";      // 构造 Agent 不需要真实 key
        opts.enable_search_tool = false; // 去掉网络相关工具，便于计数
        Agent bot(opts);

        auto names = bot.tools().names();
        auto has = [&](const std::string& n) {
            for (const auto& x : names) if (x == n) return true;
            return false;
        };
        expect(has("write_file") && has("run_command"), "standard：含写文件与命令执行");
        const size_t standard_count = names.size();

        bot.setPermissionPreset(PermissionPreset::ReadOnly);
        names = bot.tools().names();
        expect(!has("write_file"), "readonly：禁用 write_file");
        expect(!has("run_command"), "readonly：禁用 run_command");
        expect(names.size() < standard_count, "readonly 工具数变少（" +
                                                  std::to_string(names.size()) + " < " +
                                                  std::to_string(standard_count) + "）");
        expect(bot.permissionPreset() == PermissionPreset::ReadOnly, "预设状态已更新");

        bot.setPermissionPreset(PermissionPreset::Trusted);
        names = bot.tools().names();
        expect(has("write_file") && has("run_command"), "trusted：恢复写与执行");
        expect(bot.options().shell.allow_high_without_approval, "trusted：高权限免认证已开");

        bot.setPermissionPreset(PermissionPreset::Standard);
        expect(!bot.options().shell.allow_high_without_approval,
               "standard：高权限免认证已关");
    }

    std::cout << "\n=== 人格：增删改查 ===\n";
    {
        std::vector<Persona> list;
        Persona a{"如承", "工程搭档", "你是如承。"};
        Persona b{"小老师", "讲给新手", "你是小老师。"};
        expect(upsertPersona(list, a), "新增第一个人格");
        expect(upsertPersona(list, b), "新增第二个人格");
        expect(list.size() == 2, "列表长度 2");
        expect(findPersona(list, "小老师") != nullptr, "按名字能找到");
        expect(findPersona(list, "不存在") == nullptr, "不存在返回空");
        expect(!upsertPersona(list, Persona{"", "", "x"}), "空名字被拒绝");

        Persona a2{"如承", "改过的说明", "你是如承（改）。"};
        expect(upsertPersona(list, a2), "同名覆盖");
        expect(list.size() == 2, "覆盖不增加数量");
        expect(findPersona(list, "如承")->description == "改过的说明", "覆盖生效");

        expect(!removePersona(list, "不存在"), "删除不存在的返回 false");
        expect(removePersona(list, "小老师"), "删除存在的人格");
        expect(list.size() == 1, "删除后剩 1 个");

        const auto parsed = parsePersonas(nlohmann::json::parse(
            R"([{"name":"A","description":"d","system_prompt":"p"},{"name":""},{"name":"A"}])"));
        expect(parsed.size() == 1, "解析时丢掉空名与重复项");
        expect(parsed[0].system_prompt == "p", "解析出提示词");
        expect(parsePersonas(nlohmann::json::array()).empty(), "空数组解析为空");
        expect(parsePersonas(nlohmann::json("x")).empty(), "非数组解析为空");
    }

    std::cout << "\n=== 人格：Agent 切换 ===\n";
    {
        AgentOptions o;
        o.llm.api_key = "sk-test";
        o.system_prompt = "原始提示词";
        o.personas = {Persona{"甲", "一号", "你是甲。"}, Persona{"乙", "二号", "你是乙。"}};
        o.active_persona = "乙";
        Agent bot(o);
        expect(bot.activePersona() == "乙", "按配置激活乙");
        expect(bot.options().system_prompt == "你是乙。", "system_prompt 取乙的提示词");
        expect(bot.history()[0]["content"].get<std::string>().find("你是乙") != std::string::npos,
               "system 消息同步成乙");

        std::string err;
        expect(bot.setPersona("甲", &err), "切换到甲");
        expect(bot.options().system_prompt == "你是甲。", "提示词换成甲");
        expect(bot.history()[0]["content"].get<std::string>().find("你是甲") != std::string::npos,
               "system 消息同步成甲（下一轮立即生效）");
        expect(!bot.setPersona("丙", &err) && !err.empty(), "切到不存在的人格失败并给原因");

        expect(bot.upsertPersona(Persona{"丙", "三号", "你是丙。"}, &err), "新增人格丙");
        expect(bot.setPersona("丙", &err), "能切到新加的丙");

        expect(bot.deletePersona("丙", &err), "删除丙");
        expect(bot.activePersona() == "甲", "删掉当前人格后回落到第一个");
        expect(bot.personas().size() == 2, "剩两个人格");
        expect(bot.deletePersona("甲", &err), "还能再删一个");
        expect(!bot.deletePersona("乙", &err) && !err.empty(), "只剩一个时不允许删（给原因）");
    }

    std::cout << "\n=== 人格：兜底与持久化 ===\n";
    {
        AgentOptions o;
        o.llm.api_key = "sk-test";
        o.system_prompt = "只有提示词，没有 personas";
        Agent bot(o);
        expect(bot.personas().size() == 1, "没有 personas 时内置一个人格");
        expect(bot.activePersona() == std::string(kDefaultPersonaName), "内置人格名正确");
        expect(!bot.personas()[0].description.empty(), "内置人格也有说明（不特殊对待）");

        const auto dir = std::filesystem::temp_directory_path() / "rucheng_persona_test";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const std::string path = (dir / "config.json").string();
        {
            std::ofstream out(path);
            out << R"({"model":"m","api_key":"k","personas":[{"name":"旧","system_prompt":"旧提示"}]})";
        }
        std::string err;
        std::vector<Persona> list{Persona{"甲", "一", "你是甲。"}, Persona{"乙", "二", "你是乙。"}};
        expect(savePersonas(path, list, "乙", &err), "写回配置文件");
        {
            std::ifstream in(path);
            nlohmann::json j;
            in >> j;
            expect(j.value("model", "") == "m", "保留文件里原有字段");
            expect(j.value("persona", "") == "乙", "写入当前人格");
            expect(j["personas"].size() == 2, "写入全部人格");
        }
        AgentOptions re;
        re.llm.api_key = "sk-test";
        expect(loadConfigFile(re, path, &err), "重新加载配置文件");
        expect(re.personas.size() == 2, "重新加载后人格数正确");
        expect(re.active_persona == "乙", "重新加载后当前人格正确");
        expect(re.system_prompt == "你是乙。", "重新加载后提示词跟随人格");
        Agent bot2(re);
        expect(bot2.activePersona() == "乙", "Agent 按加载的配置激活人格");
        expect(bot2.history()[0]["content"].get<std::string>().find("你是乙") != std::string::npos,
               "加载后 system 消息是乙的提示词");
        std::filesystem::remove_all(dir, ec);
    }


    std::cout << "\n=== 内置人格与其它人格等价 ===\n";
    {
        // 只写 "persona": "老王"（没有 personas）时，内置人格就叫老王
        const auto dir = std::filesystem::temp_directory_path() / "rucheng_persona_named";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const std::string path = (dir / "config.json").string();
        {
            std::ofstream out(path);
            out << R"({"api_key":"k","system_prompt":"我是老王的提示词","persona":"老王"})";
        }
        AgentOptions o;
        std::string err;
        expect(loadConfigFile(o, path, &err), "加载只有 persona 的配置");
        Agent bot(o);
        expect(bot.personas().size() == 1, "内置人格只有 1 个");
        expect(bot.activePersona() == "老王", "内置人格沿用 persona 名字");
        expect(bot.options().system_prompt == "我是老王的提示词", "提示词来自 system_prompt");

        // 内置人格能改名（等价于新增同名再删旧名）
        expect(bot.upsertPersona(Persona{"老王（正式）", "工程搭档", "我是老王的提示词"}, &err),
               "内置人格可以改名成新名字");
        expect(bot.personas().size() == 2, "改名后两个名字并存");
        expect(bot.deletePersona("老王", &err), "旧名字可以删掉");
        expect(bot.setPersona("老王（正式）", &err), "能切到改名后的人格");

        // 有第二个人格时，内置人格可以被删掉（不是特殊保护对象）
        AgentOptions o2;
        o2.llm.api_key = "sk-test";
        o2.system_prompt = "内置提示词";
        o2.personas = {Persona{"甲", "一", "你是甲。"}, Persona{"乙", "二", "你是乙。"}};
        Agent bot2(o2);
        expect(bot2.deletePersona("甲", &err), "普通人格可删");
        expect(bot2.personas().size() == 1, "删完剩 1 个");
        std::filesystem::remove_all(dir, ec);
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
