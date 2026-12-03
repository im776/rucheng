cmake_minimum_required(VERSION 3.16)
project(rucheng LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------
# 依赖：本机无 root，开发头文件来自 third_party/sysroot 里解包的 .deb
# ---------------------------------------------------------------------------
set(SYSROOT "${CMAKE_SOURCE_DIR}/third_party/sysroot/usr")

# ---------------------------------------------------------------------------
# 依赖探测：优先用仓库内的 third_party/sysroot（无 root 环境、脚本生成），
#          找不到就回退到系统安装的依赖（CI / 有 root 的环境 / 发行版打包）。
# ---------------------------------------------------------------------------
find_path(NLOHMANN_JSON_INCLUDE nlohmann/json.hpp
  HINTS "${SYSROOT}/include" /usr/include /usr/local/include
        /opt/homebrew/include /opt/homebrew/opt/nlohmann-json/include)
if(NOT NLOHMANN_JSON_INCLUDE)
  message(FATAL_ERROR
    "找不到 nlohmann/json.hpp。二选一：\n"
    "  1) 无 root 环境：运行 ./scripts/setup_deps.sh（下载并解包到 third_party/sysroot）\n"
    "  2) 有 root 环境：apt install nlohmann-json3-dev  或  vcpkg install nlohmann-json")
endif()

find_path(CURL_INCLUDE_DIR curl/curl.h
  HINTS "${SYSROOT}/include/x86_64-linux-gnu" "${SYSROOT}/include"
        /usr/include/x86_64-linux-gnu /usr/include /usr/local/include
        /opt/homebrew/include /opt/homebrew/opt/curl/include)
find_library(CURL_LIB
  NAMES curl.so.4 libcurl.so.4 curl libcurl
  HINTS "${SYSROOT}/lib/x86_64-linux-gnu" /usr/lib/x86_64-linux-gnu /usr/lib /usr/local/lib
        /opt/homebrew/lib /opt/homebrew/opt/curl/lib)
if(NOT CURL_LIB OR NOT CURL_INCLUDE_DIR)
  message(FATAL_ERROR
    "找不到 libcurl。二选一：\n"
    "  1) 无 root 环境：运行 ./scripts/setup_deps.sh\n"
    "  2) 有 root 环境：apt install libcurl4-openssl-dev  或  vcpkg install curl")
endif()

get_filename_component(_dep_origin "${NLOHMANN_JSON_INCLUDE}" DIRECTORY)
message(STATUS "nlohmann/json -> ${NLOHMANN_JSON_INCLUDE}")
message(STATUS "libcurl       -> ${CURL_LIB}")
message(STATUS "libcurl 头文件 -> ${CURL_INCLUDE_DIR}")

# ---------------------------------------------------------------------------
# 核心库：agent_core（可被其他 CMake 工程直接 link 复用）
# ---------------------------------------------------------------------------
add_library(agent_core STATIC
  src/http_client.cpp
  src/llm_client.cpp
  src/tools.cpp
  src/search.cpp
  src/approval.cpp
  src/interrupt.cpp
  src/vision.cpp
  src/plan.cpp
  src/web_server.cpp
  src/mcp.cpp
  src/platform.cpp
  src/updater.cpp
  src/sandbox.cpp
  src/persona.cpp
  src/skills.cpp
  src/shell.cpp
  src/file_write.cpp
  src/agent.cpp
  src/config.cpp
)
target_include_directories(agent_core PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
  "${NLOHMANN_JSON_INCLUDE}"
  "${CURL_INCLUDE_DIR}"
)
target_link_libraries(agent_core PUBLIC ${CURL_LIB})

# ---------------------------------------------------------------------------
# Windows：链接 Winsock，关掉 readline，统一字符集与最小 Win32 定义
# ---------------------------------------------------------------------------
if(WIN32)
  target_compile_definitions(agent_core PUBLIC
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0601
    _CRT_SECURE_NO_WARNINGS
  )
  target_link_libraries(agent_core PUBLIC ws2_32)
  message(STATUS "Windows 目标：已启用 Winsock，读取行编辑（readline）不可用")
endif()

# ---------------------------------------------------------------------------
# 可选依赖：GNU readline（行编辑与历史）
#
# 注意：readline 是 GPL-3.0。本项目以 Apache-2.0 发布，**默认关闭**以避免
# 许可证传染；需要行编辑时显式开启，此时你的构建产物需按 GPL-3.0 分发。
#   cmake -S . -B build -DRUCHENG_USE_READLINE=ON
# ---------------------------------------------------------------------------
option(RUCHENG_USE_READLINE "启用 GNU readline 行编辑（GPL-3.0，会传染你的构建产物）" OFF)
find_library(READLINE_LIB NAMES readline.so.8 libreadline.so.8 readline
  HINTS "${SYSROOT}/lib/x86_64-linux-gnu" "/usr/lib/x86_64-linux-gnu")
find_path(READLINE_INCLUDE_DIR readline/readline.h
  HINTS "${SYSROOT}/include" /usr/include /usr/local/include)
if(RUCHENG_USE_READLINE AND NOT WIN32 AND READLINE_INCLUDE_DIR AND READLINE_LIB)
  message(WARNING "已启用 readline（GPL-3.0）：你分发的二进制需遵循 GPL-3.0")
  message(STATUS "readline -> ${READLINE_LIB}")
  target_include_directories(agent_core PUBLIC "${READLINE_INCLUDE_DIR}")
  target_compile_definitions(agent_core PUBLIC HAVE_READLINE=1)
  target_link_libraries(agent_core PUBLIC ${READLINE_LIB})
else()
  if(RUCHENG_USE_READLINE)
    message(STATUS "readline 不可用，交互模式退化为普通 getline")
  else()
    message(STATUS "readline 未启用（默认关闭以保证 Apache-2.0 干净）；需要行编辑用 -DRUCHENG_USE_READLINE=ON")
  endif()
endif()
target_compile_options(agent_core PRIVATE -Wall -Wextra -Wpedantic)

# ---------------------------------------------------------------------------
# 可执行程序 / 示例 / 自检
# ---------------------------------------------------------------------------
add_executable(rucheng src/main.cpp)
target_link_libraries(rucheng PRIVATE agent_core)
target_compile_options(rucheng PRIVATE -Wall -Wextra -Wpedantic)

# examples/*.cpp 每个文件自动成为一个可执行目标（例：build/custom_call、build/kaljf）
file(GLOB MY_EXAMPLE_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/examples/*.cpp")
foreach(example_src ${MY_EXAMPLE_FILES})
  get_filename_component(example_name ${example_src} NAME_WE)
  add_executable(${example_name} ${example_src})
  target_link_libraries(${example_name} PRIVATE agent_core)
  target_compile_options(${example_name} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()

add_executable(smoke_net tests/smoke_net.cpp)
target_link_libraries(smoke_net PRIVATE agent_core)

# ---------------------------------------------------------------------------
# 安装规则：把库和头文件装到工程内 dist/，方便别的项目 include
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS agent_core ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

add_executable(search_probe tests/search_probe.cpp)
target_link_libraries(search_probe PRIVATE agent_core)

add_executable(policy_test tests/policy_test.cpp)
target_link_libraries(policy_test PRIVATE agent_core)

add_executable(shell_exec_test tests/shell_exec_test.cpp)
target_link_libraries(shell_exec_test PRIVATE agent_core)

add_executable(batch_test tests/batch_test.cpp)
target_link_libraries(batch_test PRIVATE agent_core)

add_executable(provider_test tests/provider_test.cpp)
target_link_libraries(provider_test PRIVATE agent_core)

add_executable(interrupt_test tests/interrupt_test.cpp)
target_link_libraries(interrupt_test PRIVATE agent_core)

add_executable(vision_test tests/vision_test.cpp)
target_link_libraries(vision_test PRIVATE agent_core)

add_executable(plan_test tests/plan_test.cpp)
target_link_libraries(plan_test PRIVATE agent_core)

add_executable(utf8_test tests/utf8_test.cpp)
target_link_libraries(utf8_test PRIVATE agent_core)

add_executable(mcp_test tests/mcp_test.cpp)
target_link_libraries(mcp_test PRIVATE agent_core)

add_executable(skills_test tests/skills_test.cpp)
target_link_libraries(skills_test PRIVATE agent_core)

# ---------------------------------------------------------------------------
# 测试：ctest 一条命令跑完全部 10 套
# ---------------------------------------------------------------------------
add_executable(settings_test tests/settings_test.cpp)
target_link_libraries(settings_test PRIVATE agent_core)

add_executable(sandbox_test tests/sandbox_test.cpp)
target_link_libraries(sandbox_test PRIVATE agent_core)

enable_testing()
foreach(test_name policy_test shell_exec_test batch_test provider_test interrupt_test
                  vision_test plan_test utf8_test mcp_test skills_test settings_test
                  sandbox_test)
  if(TARGET ${test_name})
    add_test(NAME ${test_name} COMMAND ${test_name}
             WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 120)
  endif()
endforeach()
# mcp_test 需要桩服务端路径
add_test(NAME mcp_test_with_stub
         COMMAND mcp_test "${CMAKE_SOURCE_DIR}/tests/mcp_server_stub.py"
         WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
