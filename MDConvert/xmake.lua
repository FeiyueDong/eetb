set_xmakever("3.0.0")
set_project("MDConvert")
set_version("0.1.0")
set_languages("cxx20")
set_encodings("utf-8")
set_warnings("all", "extra")
set_defaultmode("release")
add_rules("mode.debug", "mode.release")
if is_plat("windows") then
    -- 与 GMTools 一致，在整个静态库/可执行文件依赖图中统一 MSVC 运行库。
    set_runtimes(is_mode("debug") and "MDd" or "MD")
end

option("build_gui")
    set_default(true)
    set_showmenu(true)
    set_description("Build the Dear ImGui / ImPlot desktop application")
option_end()

option("build_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Build the core verification executable (mdconvert_tests)")
option_end()

add_requires("nlohmann_json 3.12.0")

if has_config("build_gui") then
    includes("xmake/packages/n/nfd.lua")
    add_requires("imgui 1.91.9", {configs = {glfw = true, opengl3 = true}})
    add_requires("nfd 1.4.1")
end

target("mdconvert_core")
    set_kind("static")
    add_includedirs("src", {public = true})
    add_packages("nlohmann_json", {public = true})
    add_files("src/core/*.cpp", "src/readers/*.cpp", "src/writers/*.cpp")
    -- 这是内部静态库，不作为 SDK 安装。
    on_install(function () end)
    on_uninstall(function () end)
target_end()

if has_config("build_gui") then
    target("mdconvert")
        set_kind("binary")
        add_deps("mdconvert_core")
        add_packages("imgui", "glfw", "nfd", "nlohmann_json")
        add_includedirs("src", "third_party/implot")
        add_files("src/main.cpp", "src/app.cpp", "src/ui/*.cpp",
                  "third_party/implot/implot.cpp", "third_party/implot/implot_items.cpp")
        if is_plat("linux") then
            -- NFD 静态库在 Linux 使用 GTK3 后端，需要显式链接其系统依赖。
            add_syslinks("gtk-3", "gobject-2.0", "glib-2.0", "gdk-3", "pango-1.0", "cairo",
                         "gdk_pixbuf-2.0", "GL", "dl", "pthread")
        elseif is_plat("windows") then
            add_syslinks("opengl32", "ole32", "uuid", "shell32", "user32", "gdi32", "imm32")
            -- GUI 子系统：直接启动时不创建控制台窗口。入口仍使用本项目的 main()，
            -- 因此显式采用 CRT 的 mainCRTStartup，而不是默认的 WinMainCRTStartup。
            set_values("windows.subsystem", "windows")
            add_ldflags("/ENTRY:mainCRTStartup", {force = true})
        elseif is_plat("macosx") then
            add_frameworks("Cocoa", "IOKit", "AppKit", "UniformTypeIdentifiers")
        end
        set_rundir("$(projectdir)")
    target_end()
end

if has_config("build_tests") then
    target("mdconvert_tests")
        set_kind("binary")
        add_deps("mdconvert_core")
        add_includedirs("src")
        add_packages("nlohmann_json")
        add_files("tests/test_core.cpp")
        set_rundir("$(projectdir)")
    target_end()

    if has_config("build_gui") then
        -- 无窗口界面冒烟测试：只创建 ImGui/ImPlot 上下文，不创建 GLFW 窗口、不截图。
        target("mdconvert_ui_smoke")
            set_kind("binary")
            add_deps("mdconvert_core")
            add_includedirs("src", "third_party/implot")
            add_packages("imgui", "glfw", "nfd", "nlohmann_json")
            add_files("tests/test_ui_smoke.cpp", "src/app.cpp", "src/ui/*.cpp",
                      "third_party/implot/implot.cpp", "third_party/implot/implot_items.cpp")
            if is_plat("linux") then
                add_syslinks("gtk-3", "gobject-2.0", "glib-2.0", "gdk-3", "pango-1.0", "cairo",
                             "gdk_pixbuf-2.0", "GL", "dl", "pthread")
            elseif is_plat("windows") then
                add_syslinks("opengl32", "ole32", "uuid", "shell32", "user32", "gdi32", "imm32")
            elseif is_plat("macosx") then
                add_frameworks("Cocoa", "IOKit", "AppKit", "UniformTypeIdentifiers")
            end
            set_rundir("$(projectdir)")
        target_end()
    end
end
