#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/agent.hpp"

namespace agent {

// 从 JSON 覆盖 AgentOptions（只覆盖出现过的字段）
bool applyJson(AgentOptions& opts, const nlohmann::json& j, std::string* err);

// 从文件读取 JSON 配置（文件不存在返回 false 且不报错）
bool loadConfigFile(AgentOptions& opts, const std::string& path, std::string* err);

// 从环境变量覆盖（RUCHENG_* 优先，MY_AGENT_* 保留兼容）：
//   RUCHENG_API_KEY / DEEPSEEK_API_KEY / OPENAI_API_KEY
//   RUCHENG_BASE_URL / RUCHENG_MODEL / RUCHENG_SYSTEM_PROMPT
//   RUCHENG_SEARCH_PROVIDER / TAVILY_API_KEY / SEARX_URL
void applyEnv(AgentOptions& opts);

// 人格持久化：把 personas / 当前人格写回配置文件（保留文件里其余字段与注释外内容）
// 文件不存在则新建；返回 false 时 err 里是原因
bool savePersonas(const std::string& config_path, const std::vector<Persona>& personas,
                  const std::string& active, std::string* err);

// 服务商档案相关
std::vector<std::string> providerNames(const AgentOptions& opts);
// 把某个档案设为当前生效配置；名字不存在返回 false
bool useProvider(AgentOptions& opts, const std::string& name);
// 探测当前接口是否可用（GET {base_url}/models），info 返回详情
bool testProviderApi(const AgentOptions& opts, std::string* info);

// 校验并纠正明显不合理的参数，把调整说明写进 warnings
void validateOptions(AgentOptions& opts, std::vector<std::string>* warnings);

// 环境变量展开：支持 "$VAR" 与 "${VAR}"，未定义则展开为空串
std::string expandEnv(const std::string& raw);

// 把当前配置导出为 JSON（便于打印/dump 配置）
nlohmann::json toJson(const AgentOptions& opts);

// 打印一份脱敏后的配置（key 只显示首尾）
std::string describe(const AgentOptions& opts);

}  // namespace agent
