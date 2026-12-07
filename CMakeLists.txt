cmake_minimum_required(VERSION 3.10)
project(ShutdownAssistant VERSION 1.5.3 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    # /utf-8 (防乱码) 和 UNICODE 定义 (防类型错误)
    add_compile_options("/utf-8" "/W4" "/permissive-" "/GS" "/sdl")
    add_compile_definitions(UNICODE _UNICODE)
    # 链接加固：ASLR + DEP
    add_link_options("/DYNAMICBASE" "/NXCOMPAT")
endif()

# 包含目录
include_directories(include)

# 源文件列表
set(SOURCES
    src/main.c
    src/globals.c
    src/config.c
    src/gui.c
    src/system_ops.c
    src/guard.c
    src/logfile.c
    src/ipc.c
    src/hotkey.c
    src/selftest.c
)

# 资源文件
set(RESOURCES resources/resource.rc)

# 生成可执行文件
add_executable(ShutdownTray WIN32 ${SOURCES} ${RESOURCES})

# 链接库
# PowrProf: SetSuspendState（睡眠）；Shcore: 高分屏辅助
target_link_libraries(ShutdownTray User32 Kernel32 Advapi32 Shell32 Gdi32 ComCtl32 PowrProf)

# 安装规则
install(TARGETS ShutdownTray RUNTIME DESTINATION bin)
install(FILES README.md DESTINATION share/doc/ShutdownTray)

# 打包（CPack ZIP，便于分发）
set(CPACK_PACKAGE_NAME "ShutdownTray")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_GENERATOR "ZIP")
include(CPack)
