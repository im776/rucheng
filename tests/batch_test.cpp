// 批量调用单测：一次调用处理多个请求（paths / files / commands / queries）
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "agent/shell.hpp"
#include "agent/tools.hpp"

namespace fs = std::filesystem;

namespace {
int failures = 0;

void expect(bool cond, const std::string& what) {
    std::cout << (cond ? "  ✓ " : "  ✗ ") << what << "\n";
    if (!cond) ++failures;
}

std::string readAll(const std::string& p) {
    std::ifstream in(p);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string run(agent::ToolRegistry& reg, const std::string& name, const nlohmann::json& args) {
    return reg.execute(name, args);
}

}  // namespace

int main() {
    using namespace agent;

    const std::string dir = "batch_test_tmp";
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        std::ofstream(dir + "/a.txt") << "AAA";
        std::ofstream(dir + "/b.txt") << "BBB";
        fs::create_directories(dir + "/sub");
        std::ofstream(dir + "/sub/z.txt") << "ZZZ";
    }

    ToolRegistry reg = ToolRegistry::makeBuiltin(dir);

    std::cout << "=== read_file 批量（paths 数组）===\n";
    {
        const auto out = run(reg, "read_file",
                             {{"paths", nlohmann::json::array({"a.txt", "b.txt"})}});
        expect(out.find("AAA") != std::string::npos, "读到文件 a 的内容");
        expect(out.find("BBB") != std::string::npos, "读到文件 b 的内容");
        expect(out.find("共请求 2 个文件") != std::string::npos, "输出带批量汇总");
    }

    std::cout << "\n=== read_file 单个仍兼容 ===\n";
    {
        const auto out = run(reg, "read_file", {{"path", "a.txt"}});
        expect(out.find("AAA") != std::string::npos, "path 单值仍可用");
        expect(out.find("---") == std::string::npos, "单文件输出不加分隔头");
    }

    std::cout << "\n=== list_dir 批量 ===\n";
    {
        const auto out = run(reg, "list_dir",
                             {{"paths", nlohmann::json::array({".", "sub"})}});
        expect(out.find("a.txt") != std::string::npos, "列出根目录内容");
        expect(out.find("z.txt") != std::string::npos, "列出子目录内容");
    }

    std::cout << "\n=== write_file 批量（files 数组）===\n";
    {
        FileWriteConfig fw;
        fw.workspace_root = dir;
        fw.audit_log_path = "/dev/null";
        ToolRegistry wr;
        wr.add(makeWriteFileTool(fw));

        const auto out = wr.execute(
            "write_file",
            {{"files", nlohmann::json::array({{{"path", "x.txt"}, {"content", "X"}},
                                              {{"path", "y.txt"}, {"content", "Y"}}})},
             {"purpose", "批量写两个文件"},
             {"confirm", true}});
        expect(readAll(dir + "/x.txt") == "X", "第一个文件写入成功");
        expect(readAll(dir + "/y.txt") == "Y", "第二个文件写入成功");
        expect(out.find("成功 2") != std::string::npos, "汇总显示成功 2 个");
    }

    std::cout << "\n=== write_file 批量：混入隐藏文件时只拦隐藏的那个 ===\n";
    {
        FileWriteConfig fw;
        fw.workspace_root = dir;
        fw.audit_log_path = "/dev/null";
        int approveCalls = 0;
        fw.approver = [&approveCalls](const std::string&, Privilege lvl, const std::string&) {
            ++approveCalls;
            return lvl != Privilege::High;  // 隐藏文件一律拒绝
        };
        ToolRegistry wr;
        wr.add(makeWriteFileTool(fw));

        wr.execute("write_file",
                   {{"files", nlohmann::json::array({{{"path", "normal.txt"}, {"content", "N"}},
                                                     {{"path", ".hidden_env"}, {"content", "S"}}})},
                    {"purpose", "混合批量写入"},
                    {"confirm", true}});
        expect(readAll(dir + "/normal.txt") == "N", "普通文件照常写入");
        expect(!fs::exists(dir + "/.hidden_env"), "隐藏文件因未认证被拦下");
        expect(approveCalls == 1, "整批只弹一次认证（实际 " + std::to_string(approveCalls) + " 次）");
    }

    std::cout << "\n=== run_command 批量（commands 数组）===\n";
    {
        ShellConfig sc;
        sc.workspace_root = dir;
        sc.audit_log_path = "/dev/null";
        ToolRegistry sr;
        sr.add(makeShellTool(sc));

        const auto out = sr.execute(
            "run_command",
            {{"commands", nlohmann::json::array({"echo one", "echo two", "pwd"})},
             {"purpose", "批量执行测试"},
             {"confirm", true}});
        expect(out.find("one") != std::string::npos, "第 1 条命令有输出");
        expect(out.find("two") != std::string::npos, "第 2 条命令有输出");
        expect(out.find("batch_test_tmp") != std::string::npos, "第 3 条命令在正确目录执行");
        expect(out.find("共 3 条命令") != std::string::npos, "显示批量汇总");
    }

    std::cout << "\n=== run_command 批量：混入 blocked 时整批拒绝 ===\n";
    {
        ShellConfig sc;
        sc.workspace_root = dir;
        sc.audit_log_path = "/dev/null";
        ToolRegistry sr;
        sr.add(makeShellTool(sc));

        const auto out = sr.execute(
            "run_command",
            {{"commands", nlohmann::json::array({"echo safe", "sudo rm -rf /"})},
             {"purpose", "测试整批拦截"},
             {"confirm", true}});
        expect(out.find("已拦截") != std::string::npos, "整批被拦截");
        expect(!fs::exists(dir + "/safe.txt"), "后续命令未执行");
    }

    std::cout << "\n=== 批量未确认时整体拒绝 ===\n";
    {
        FileWriteConfig fw;
        fw.workspace_root = dir;
        fw.audit_log_path = "/dev/null";
        ToolRegistry wr;
        wr.add(makeWriteFileTool(fw));
        const auto out = wr.execute("write_file",
                                    {{"files", nlohmann::json::array(
                                                    {{{"path", "n1.txt"}, {"content", "1"}}})},
                                     {"purpose", ""},
                                     {"confirm", false}});
        expect(out.find("自行确认") != std::string::npos, "缺 purpose/confirm 时给出纠正提示");
        expect(!fs::exists(dir + "/n1.txt"), "文件未创建");
    }

    fs::remove_all(dir);
    std::cout << "\n" << (failures == 0 ? "全部通过 ✅" : "有失败 ❌")
              << "（失败数: " << failures << "）\n";
    return failures == 0 ? 0 : 1;
}
