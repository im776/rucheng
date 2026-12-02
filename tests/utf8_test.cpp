// UTF-8 安全截断回归测试：
// 历史 bug —— 会话标题按字节截断 40，把中文切成半个字符，json.dump() 抛
// type_error.316 导致整个 Web 服务 SIGABRT。
#include <iostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/approval.hpp"

namespace {
int failures = 0;

void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}

bool isValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t extra = 0;
        if (c < 0x80) extra = 0;
        else if ((c & 0xE0) == 0xC0) extra = 1;
        else if ((c & 0xF0) == 0xE0) extra = 2;
        else if ((c & 0xF8) == 0xF0) extra = 3;
        else return false;  // 非法起始字节
        if (i + extra >= s.size() + 0 && extra > 0 && i + extra > s.size() - 1) return false;
        for (size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}
}  // namespace

int main() {
    using agent::truncateUtf8;

    const std::vector<std::string> corpus = {
        "先看一眼项目根目录有哪些目录，再告诉我 build 目录大不大",
        "把 src/shell.cpp 里 find 的 -delete 漏洞修一下，然后跑测试确认",
        "emoji 也要能截断 ✅🚀🧪",
        "mixed 中英文 English 混排 text",
        std::string("a"),
    };

    std::cout << "=== 任意字节长度截断都必须保持合法 UTF-8 ===\n";
    for (const auto& text : corpus) {
        bool ok = true;
        for (size_t n = 0; n <= text.size() + 2; ++n) {
            if (!isValidUtf8(truncateUtf8(text, n))) {
                ok = false;
                std::cout << "      截断 " << n << " 字节时产生非法 UTF-8\n";
            }
        }
        const std::string label = text.size() > 18 ? text.substr(0, 18) + "…" : text;
        expect(ok, "全部长度均合法：" + label);
    }

    std::cout << "\n=== 截断不超过上限、且不夹在中间 ===\n";
    {
        const std::string text = "中文中文中文";
        const std::string cut = truncateUtf8(text, 7);
        expect(cut.size() <= 7, "结果长度 <= 上限（实际 " + std::to_string(cut.size()) + "）");
        expect(cut == "中文", "7 字节只保留完整的前两个字");
        expect(truncateUtf8("abc", 100) == "abc", "不足上限时原样返回");
    }

    std::cout << "\n=== 复现历史崩溃场景：截断 + json.dump ===\n";
    {
        const std::string longChinese =
            "先看一眼项目根目录有哪些目录，再告诉我 build 目录大不大，最后给一句总结建议";
        bool threw = false;
        try {
            nlohmann::json j = {{"title", truncateUtf8(longChinese, 40) + "…"}};
            const std::string dumped = j.dump(2);
            expect(dumped.find("title") != std::string::npos, "安全截断后 dump 正常");
        } catch (const std::exception& e) {
            threw = true;
            std::cout << "      抛异常：" << e.what() << "\n";
        }
        expect(!threw, "安全截断后 dump 不抛异常");

        // 再验证：即使真的混入非法字节，容错 dump 也不会抛
        bool threwRaw = false;
        try {
            std::string broken = longChinese.substr(0, 40);  // 故意切坏
            nlohmann::json j = {{"title", broken}};
            const std::string dumped =
                j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
            expect(!dumped.empty(), "容错 dump 可处理非法 UTF-8");
        } catch (const std::exception& e) {
            threwRaw = true;
            std::cout << "      容错 dump 仍抛异常：" << e.what() << "\n";
        }
        expect(!threwRaw, "error_handler::replace 兜住非法 UTF-8");
    }

    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
