#pragma once
#include <string>

#include <nlohmann/json.hpp>

namespace agent {

// 自动更新：查询 GitHub Release，比较版本号，可选自替换二进制
struct UpdateConfig {
    bool check = true;                  // 启动时后台检查（不阻塞）
    std::string owner = "im776";
    std::string repo = "rucheng";
    int timeout_sec = 8;
};

struct UpdateInfo {
    bool checked = false;               // 是否真的查到结果
    bool available = false;             // 是否有新版本
    std::string current;                // 本地版本
    std::string latest;                 // 远端版本（去掉前缀 v）
    std::string release_url;            // Release 页面
    std::string asset_url;              // 当前平台对应的下载地址（可能为空）
    std::string error;                  // 失败原因

    nlohmann::json toJson() const;
};

// 查询最新版本（同步，带超时）
UpdateInfo checkForUpdate(const UpdateConfig& cfg, const std::string& current_version);

// 下载并用新版替换当前可执行文件（保留 .bak）；成功返回 true 并写入提示
bool downloadAndReplace(const UpdateInfo& info, std::string* message);

// 语义化版本比较：a > b 返回 1，相等 0，小于 -1
int compareVersions(const std::string& a, const std::string& b);

}  // namespace agent
