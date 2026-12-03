#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace agent {

// 人格：一套命名的系统提示词（可选带一句说明），可切换、可增删
struct Persona {
    std::string name;         // 唯一标识，也用于界面显示
    std::string description;  // 一句话说明，便于挑
    std::string system_prompt;

    nlohmann::json toJson() const;
    static Persona fromJson(const nlohmann::json& j);
};

// 找不到返回 nullptr
const Persona* findPersona(const std::vector<Persona>& list, const std::string& name);
int indexOfPersona(const std::vector<Persona>& list, const std::string& name);

// 按名字新增或覆盖；名字为空返回 false
bool upsertPersona(std::vector<Persona>& list, const Persona& p);

// 按名字删除；不存在返回 false
bool removePersona(std::vector<Persona>& list, const std::string& name);

// 配置里既没有 personas 也没有 persona 时，内置人格用这个名字（与其它人格完全等价）
inline constexpr const char* kDefaultPersonaName = "如承";

// 把 [{name, description, system_prompt}] 解析成人格列表，忽略非法项
std::vector<Persona> parsePersonas(const nlohmann::json& j);

}  // namespace agent
