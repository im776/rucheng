#include "agent/persona.hpp"

#include <algorithm>

namespace agent {

nlohmann::json Persona::toJson() const {
    return {{"name", name}, {"description", description}, {"system_prompt", system_prompt}};
}

Persona Persona::fromJson(const nlohmann::json& j) {
    Persona p;
    if (j.is_string()) {  // 简写："personas": ["名字"] 无意义，但别崩
        p.name = j.get<std::string>();
        return p;
    }
    if (!j.is_object()) return p;
    p.name = j.value("name", "");
    p.description = j.value("description", "");
    p.system_prompt = j.value("system_prompt", "");
    return p;
}

const Persona* findPersona(const std::vector<Persona>& list, const std::string& name) {
    for (const auto& p : list) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

int indexOfPersona(const std::vector<Persona>& list, const std::string& name) {
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

bool upsertPersona(std::vector<Persona>& list, const Persona& p) {
    if (p.name.empty()) return false;
    const int idx = indexOfPersona(list, p.name);
    if (idx >= 0) {
        list[static_cast<std::size_t>(idx)] = p;
    } else {
        list.push_back(p);
    }
    return true;
}

bool removePersona(std::vector<Persona>& list, const std::string& name) {
    const int idx = indexOfPersona(list, name);
    if (idx < 0) return false;
    list.erase(list.begin() + idx);
    return true;
}

std::vector<Persona> parsePersonas(const nlohmann::json& j) {
    std::vector<Persona> out;
    if (!j.is_array()) return out;
    for (const auto& item : j) {
        Persona p = Persona::fromJson(item);
        if (p.name.empty()) continue;
        // 同名只保留第一个
        if (findPersona(out, p.name) != nullptr) continue;
        out.push_back(std::move(p));
    }
    return out;
}

}  // namespace agent
