// 多模态工具函数单测：base64、MIME、内容块构造、体积限制
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "agent/vision.hpp"

namespace fs = std::filesystem;

namespace {
int failures = 0;
void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}
void expectEq(const std::string& got, const std::string& want, const std::string& what) {
    const bool ok = got == want;
    std::cout << (ok ? "  ✓ " : "  ✗ ") << what << " = \"" << got << "\"";
    if (!ok) std::cout << "（期望 \"" << want << "\"）";
    std::cout << "\n";
    if (!ok) ++failures;
}

std::string base64Decode(const std::string& in) {
    static const std::string kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int val = 0, bits = -8;
    for (char c : in) {
        if (c == '=') break;
        const auto pos = kTable.find(c);
        if (pos == std::string::npos) continue;
        val = (val << 6) + static_cast<int>(pos);
        bits += 6;
        if (bits >= 0) {
            out += static_cast<char>((val >> bits) & 0xFF);
            bits -= 8;
        }
    }
    return out;
}
}  // namespace

int main() {
    using namespace agent;

    std::cout << "=== base64 编码 ===\n";
    expectEq(base64Encode(""), "", "空串");
    expectEq(base64Encode("f"), "Zg==", "1 字节补 ==");
    expectEq(base64Encode("fo"), "Zm8=", "2 字节补 =");
    expectEq(base64Encode("foo"), "Zm9v", "3 字节");
    expectEq(base64Encode("foobar"), "Zm9vYmFy", "6 字节");
    {
        std::string binary;
        for (int i = 0; i < 256; ++i) binary += static_cast<char>(i);
        expect(base64Decode(base64Encode(binary)) == binary, "256 字节二进制往返一致");
    }

    std::cout << "\n=== MIME 类型 ===\n";
    expectEq(guessMimeType("a.png"), "image/png", "png");
    expectEq(guessMimeType("a.JPEG"), "image/jpeg", "JPEG（大写）");
    expectEq(guessMimeType("a.webp"), "image/webp", "webp");
    expectEq(guessMimeType("a.gif"), "image/gif", "gif");
    expectEq(guessMimeType("a.txt"), "application/octet-stream", "未知扩展名");

    const std::string dir = "vision_test_tmp";
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        std::ofstream(dir + "/tiny.png", std::ios::binary) << "PNGDATA";
    }

    std::cout << "\n=== 内容块构造 ===\n";
    {
        const auto plain = buildUserContent("你好", {}, nullptr);
        expect(plain.is_string() && plain.get<std::string>() == "你好", "无图片时退化为纯文本");
    }
    {
        std::vector<std::string> errors;
        const auto content = buildUserContent("这是什么", {dir + "/tiny.png"}, &errors);
        expect(content.is_array() && content.size() == 2, "有图片时是内容数组（文本+图片）");
        expect(content[0].value("type", "") == "text", "第一块是文本");
        expect(content[1].value("type", "") == "image_url", "第二块是 image_url");
        const std::string url = content[1]["image_url"].value("url", "");
        expect(url.rfind("data:image/png;base64,", 0) == 0, "使用 data URL 且 MIME 正确");
        expect(base64Decode(url.substr(url.find(',') + 1)) == "PNGDATA", "base64 内容可还原");
        expect(errors.empty(), "无错误");
    }
    {
        std::vector<std::string> errors;
        const auto content = buildUserContent("x", {dir + "/missing.png"}, &errors);
        expect(content.is_string(), "图片读取失败时退回纯文本");
        expect(errors.size() == 1, "错误信息被记录");
    }

    std::cout << "\n=== 浏览器上传（data URL 直传）===\n";
    {
        std::string err;
        const auto part = buildImagePart("data:image/png;base64,iVBORw0KGgo=", &err);
        expect(!part.is_null(), "data URL 可直接转成图片块");
        expect(part["image_url"].value("url", "").rfind("data:image/png", 0) == 0,
               "URL 原样保留");
        const auto bad = buildImagePart("data:image/png,notbase64", &err);
        expect(bad.is_null(), "缺少 base64 的 data URL 被拒绝");
        const auto remote = buildImagePart("https://example.com/a.png", &err);
        expect(!remote.is_null(), "http(s) 图片地址可用");
    }

    std::cout << "\n=== 体积限制 ===\n";
    {
        std::ofstream big(dir + "/big.png", std::ios::binary);
        big.seekp(9 * 1024 * 1024 - 1);
        big.put('\0');
        big.close();
        std::string err;
        const auto part = buildImagePart(dir + "/big.png", &err);
        expect(part.is_null(), "超过 8MB 的图片被拒绝");
        expect(err.find("过大") != std::string::npos, "错误信息说明过大");
    }

    std::cout << "\n=== extractText ===\n";
    {
        nlohmann::json content = nlohmann::json::array();
        content.push_back({{"type", "text"}, {"text", "第一段"}});
        content.push_back(
            {{"type", "image_url"}, {"image_url", {{"url", "data:image/png;base64,AAA"}}}});
        content.push_back({{"type", "text"}, {"text", "第二段"}});
        expectEq(extractText(content), "第一段\n第二段", "多块文本按顺序拼接");
        expectEq(extractText(nlohmann::json("纯文本")), "纯文本", "字符串原样返回");
    }

    fs::remove_all(dir);
    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    // 会话保存/接口返回时，内联图片要被替换成占位，避免 base64 撑爆
    {
        const std::string big = "data:image/png;base64," + std::string(9000, 'A');
        const std::string small = "data:image/png;base64,AAAA";
        nlohmann::json msgs = nlohmann::json::array();
        msgs.push_back({{"role", "user"},
                        {"content", nlohmann::json::array({
                            {{"type", "text"}, {"text", "看图"}},
                            {{"type", "image_url"}, {"image_url", {{"url", big}}}},
                            {{"type", "image_url"}, {"image_url", {{"url", small}}}}})}});
        auto out = agent::stripInlineImages(msgs);
        const auto& parts = out[0]["content"];
        expect(parts[1]["type"] == "text" && parts[1]["text"] == "[图片内容已省略]", "大图被替换成占位");
        expect(parts[2]["type"] == "image_url", "小图保留");
        expect(msgs[0]["content"][1]["type"] == "image_url", "原对象未被修改");
        expect(out.dump().size() < 1000, "脱敏后体积很小");
    }

    return failures == 0 ? 0 : 1;
}
