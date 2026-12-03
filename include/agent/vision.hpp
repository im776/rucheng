#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace agent {

// 标准 base64 编码
std::string base64Encode(const std::string& data);

// 按扩展名猜 MIME 类型（png/jpg/jpeg/webp/gif），未知返回 application/octet-stream
std::string guessMimeType(const std::string& path);

// 读取图片并生成 OpenAI 兼容的 image_url 内容块（data URL 内联）
// 失败时返回 null，并把原因写入 error
nlohmann::json buildImagePart(const std::string& path, std::string* error);

// 构造一条用户消息的 content：有图片时返回内容数组，否则返回纯文本
nlohmann::json buildUserContent(const std::string& text,
                                const std::vector<std::string>& image_paths,
                                std::vector<std::string>* errors);

// 输入内容里除文本外还有结构化块（图片）时，提取全部文本用于显示/统计
std::string extractText(const nlohmann::json& content);

// 去除消息里内联的图片数据（data URL），换成文字占位，避免会话文件/接口响应被 base64 撑爆。
// 返回新的副本，原对象不改。超过 max_inline 字节的 data URL 才会被替换。
nlohmann::json stripInlineImages(const nlohmann::json& messages, size_t max_inline = 8192);

}  // namespace agent
