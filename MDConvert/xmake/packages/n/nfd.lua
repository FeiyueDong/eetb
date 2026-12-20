-- 本地 xmake 包定义：xmake-repo 尚未提供 nativefiledialog-extended。
-- 固定版本 v1.4.1，CMake 构建为静态库；Linux 默认使用 GTK3 后端（X11）。
package("nfd")
    set_homepage("https://github.com/btzy/nativefiledialog-extended")
    set_description("Native File Dialog Extended (static library, GTK3 on Linux)")
    set_license("zlib")

    add_urls("https://github.com/btzy/nativefiledialog-extended/archive/refs/tags/v$(version).tar.gz")
    add_versions("1.4.1", "4a01eafa921169f009f3e83bea8e287d9e5d0b94ca9064cf7f0a546652d7c884")

    add_deps("cmake")

    on_install(function (package)
        local configs = {
            "-DCMAKE_BUILD_TYPE=" .. (package:is_debug() and "Debug" or "Release"),
            "-DBUILD_SHARED_LIBS=OFF",
            "-DNFD_BUILD_TESTS=OFF",
            "-DNFD_BUILD_SDL2_TESTS=OFF",
            "-DNFD_BUILD_SDL3_TESTS=OFF",
            "-DNFD_BUILD_GLFW3_TESTS=OFF",
            "-DNFD_INSTALL=ON",
            "-DNFD_PORTAL=OFF",
            "-DNFD_X11=ON",
            "-DNFD_WAYLAND=OFF",
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
        }
        if package:is_plat("windows") then
            -- 统一 MSVC 运行库，与主程序保持一致。
            table.insert(configs, "-DCMAKE_MSVC_RUNTIME_LIBRARY=" ..
                         (package:has_runtime("MT") and "MultiThreaded" or "MultiThreadedDLL"))
        end
        import("package.tools.cmake").install(package, configs)
    end)

    on_test(function (package)
        assert(package:check_csnippets({test = [[
            #include <nfd.h>
            void test() {
                (void)NFD_GetError;
            }
        ]]}, {configs = {languages = "cxx20"}, includes = "nfd.h"}))
    end)
package_end()
