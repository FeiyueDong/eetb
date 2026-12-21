set_xmakever("3.0.0")
set_project("GMTools")
set_version("0.1.0")
set_languages("cxx20")
set_encodings("utf-8")
set_warnings("all", "extra")
set_defaultmode("release")
add_rules("mode.debug", "mode.release")
if is_plat("windows") then
    -- Match Qt's MSVC runtime throughout the static-library/executable graph.
    set_runtimes(is_mode("debug") and "MDd" or "MD")
end

option("build_gui")
    set_default(true)
    set_showmenu(true)
    set_description("Build the Qt 6 Widgets application")
option_end()

option("build_imgui")
    set_default(false)
    set_showmenu(true)
    set_description("Build the Dear ImGui / ImPlot application (no Qt dependency)")
option_end()

option("build_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Build non-visual logic tests for the ImGui workspace and plotting helpers")
option_end()

option("enable_mseed")
    set_default(true)
    set_showmenu(true)
    set_description("Build the standard miniSEED 2/3 adapter with libmseed 3 (disable for a minimal build)")
option_end()

option("mseed_sdk")
    set_showmenu(true)
    set_description("Installed libmseed prefix (include/ and lib/ or lib64/)")
option_end()

add_requires("nlohmann_json >=3.10.0 <4.0.0")

-- Standard miniSEED support uses libmseed 3. An explicit --mseed_sdk wins.
-- Otherwise a matching system package is used when available, and only then
-- does xmake fetch and build the pinned v3.5.3 source archive.
if has_config("enable_mseed") then
    package("libmseed")
        set_kind("library")
        set_description("EarthScope libmseed 3, standard miniSEED 2/3 codec")
        set_homepage("https://github.com/EarthScope/libmseed")
        set_license("Apache-2.0")
        add_configs("sdk", {description = "Installation prefix", type = "string"})
        add_urls("https://github.com/EarthScope/libmseed/archive/refs/tags/v$(version).tar.gz",
                 "https://github.com/EarthScope/libmseed.git")
        -- v3.5.3 tag, commit 2d34a80a2edd8ea8c1adc3169726fb6f8e0c2578
        add_versions("3.5.3", "1173bf3bcdb16a94b3d360d46ab4b3b7f2e22733a894babd625e9671d7cd9278")
        add_links("mseed")
        if is_plat("linux", "bsd", "macosx") then
            add_syslinks("m")
        elseif is_plat("windows") then
            add_syslinks("ws2_32")
        end
        on_fetch("linux", "macosx", "bsd", "windows", function (package, opt)
            if not opt.system then
                return
            end
            import("core.base.semver")
            local sdk = package:config("sdk")
            local result
            if sdk then
                import("lib.detect.find_library")
                local header = path.join(sdk, "include", "libmseed.h")
                assert(os.isfile(header), "libmseed.h not found under --mseed_sdk=" .. sdk)
                local version = io.readfile(header):match('#define%s+LIBMSEED_VERSION%s+"([^"]+)"')
                local library = find_library("mseed", {path.join(sdk, "lib"), path.join(sdk, "lib64")},
                                             {plat = package:plat()})
                assert(library, "mseed library not found under --mseed_sdk=" .. sdk)
                result = {includedirs = {path.join(sdk, "include")}, linkdirs = {library.linkdir},
                          links = {"mseed"}, libfiles = {path.join(library.linkdir, library.filename)},
                          version = version}
            else
                result = package:find_package("pkgconfig::mseed")
                if not result then
                    -- Not installed system-wide: let xmake build the pinned archive.
                    return nil
                end
            end
            assert(result.version and semver.satisfies(result.version, ">=3.5.3 <4.0.0"),
                   "libmseed 3.5.3 or newer 3.x is required (found " .. (result.version or "unknown") .. ")")
            return result
        end)
        on_install(function (package)
            local configs = {
                "-DCMAKE_BUILD_TYPE=Release",
                "-DBUILD_SHARED_LIBS=OFF",
                "-DBUILD_STATIC_LIBS=ON",
                "-DBUILD_EXAMPLES=OFF",
                "-DBUILD_TESTS=OFF",
                "-DLIBMSEED_URL=OFF"
            }
            if package:is_plat("windows") then
                table.join2(configs, {"-DCMAKE_C_FLAGS=/D_CRT_SECURE_NO_WARNINGS"})
            end
            import("package.tools.cmake").install(package, configs)
        end)
        on_test(function (package)
            assert(package:has_cfuncs("msr3_parse", {includes = "libmseed.h"}))
        end)
    package_end()

    local sdk = get_config("mseed_sdk")
    if sdk then
        sdk = path.absolute(sdk, os.projectdir())
        add_requires("libmseed >=3.5.3 <4.0.0", {system = true, configs = {sdk = sdk}})
    else
        -- Prefer a matching system installation: a pkg-config file plus a
        -- header whose LIBMSEED_VERSION is inside the supported range.
        local system_mseed = false
        if not is_plat("windows") then
            local function at_least_3_5_3(text)
                local major, minor, patch = (text or ""):match("(%d+)%.(%d+)%.(%d+)")
                if not major then return false end
                major, minor, patch = tonumber(major), tonumber(minor), tonumber(patch)
                if major ~= 3 then return major > 3 and major < 4 end
                if minor ~= 5 then return minor > 5 end
                return patch >= 3
            end
            local prefixes = {}
            local pcpath = os.getenv("PKG_CONFIG_PATH")
            if pcpath then
                for dir in pcpath:gmatch("[^:]+") do
                    table.insert(prefixes, path.directory(path.directory(dir)))
                end
            end
            table.join2(prefixes, {"/usr", "/usr/local", "/opt/homebrew"})
            for _, prefix in ipairs(prefixes) do
                local header = path.join(prefix, "include", "libmseed.h")
                if os.isfile(header) then
                    local text = io.readfile(header) or ""
                    local version = text:match('#define%s+LIBMSEED_VERSION%s+"([^"]+)"')
                    if at_least_3_5_3(version) then
                        system_mseed = true
                        break
                    end
                end
            end
        end
        print("[gmtools] system libmseed detected:", system_mseed)
        if system_mseed then
            add_requires("libmseed >=3.5.3 <4.0.0", {system = true})
        else
            add_requires("libmseed >=3.5.3 <4.0.0")
        end
    end
end

add_requires("eigen >=3.3", {system = true})

-- The new ImGui GUI is an independent target. Enabling it never pulls in Qt
-- or Qt Linguist; the transitional Qt target above remains controlled solely
-- by --build_gui.
if has_config("build_imgui") then
    includes("xmake/packages/n/nfd.lua")
    add_requires("imgui 1.91.9", {configs = {glfw = true, opengl3 = true}})
    add_requires("nfd 1.4.1")
end

target("gmtools_core")
    set_kind("static")
    set_default(false)
    add_includedirs("include", {public = true})
    add_includedirs("src", {public = false})
    add_packages("nlohmann_json", "eigen")
    add_files("src/analysis/statistics.cpp", "src/analysis/intensity.cpp", "src/analysis/spectrum.cpp",
              "src/analysis/response_spectrum.cpp", "src/analysis/result_io.cpp")
    add_files("src/processing/processing.cpp", "src/processing/steps.cpp", "src/processing/filter.cpp",
              "src/processing/resample.cpp", "src/processing/recipe.cpp", "src/processing/result_io.cpp")
    add_files("src/core/data.cpp", "src/core/metadata.cpp", "src/core/files.cpp", "src/core/profile.cpp",
              "src/core/preset.cpp", "src/core/batch.cpp",
              "src/formats/registry.cpp", "src/formats/text.cpp", "src/formats/text_provenance.cpp", "src/formats/peer.cpp",
              "src/formats/modified_mseed.cpp", "src/formats/knet.cpp", "src/formats/sac.cpp")
    if has_config("enable_mseed") then
        add_files("src/formats/mseed.cpp")
        add_defines("GMTOOLS_HAVE_LIBMSEED")
        add_packages("libmseed", {public = true})
    end
    -- This is an internal implementation library, not an installed SDK.
    on_install(function () end)
    on_uninstall(function () end)
target_end()

target("gmtools")
    set_kind("binary")
    set_rundir("$(projectdir)")
    add_deps("gmtools_core")
    add_includedirs("src", {public = false})
    add_files("src/cli/main.cpp")
    if is_plat("mingw") then
        add_ldflags("-municode")
    end
target_end()

if has_config("build_gui") then
    target("gmtools_gui")
        add_rules("qt.widgetapp")
        set_rundir("$(projectdir)")
        add_deps("gmtools_core")
        add_includedirs("src", {public = false})
        add_frameworks("QtConcurrent")
        add_files("src/gui/main.cpp", "src/gui/export_options.cpp", "src/gui/main_window.cpp", "src/gui/parse_dialog.cpp",
                  "src/gui/plot.cpp", "src/gui/theme.cpp", "src/gui/ui_helpers.cpp",
                  "src/gui/localization.cpp", "src/gui/settings.cpp", "src/gui/settings_dialog.cpp",
                  "src/gui/preset_store.cpp", "src/gui/preset_dialog.cpp", "src/gui/batch_dialog.cpp",
                  "src/gui/analysis_plot.cpp", "src/gui/analysis_dialog.cpp",
                  "src/gui/processing_dialog.cpp", "src/gui/processing_export_dialog.cpp",
                  "src/gui/plot_range.cpp", "src/gui/plot_points.cpp")
        add_files("src/gui/*.hpp")
        after_build(function (target)
            import("lib.detect.find_program")
            local ts = path.join(os.projectdir(), "translations", "gmtools_zh_CN.ts")
            local outdir = path.join(target:targetdir(), "translations")
            local qm = path.join(outdir, "gmtools_zh_CN.qm")
            local lrelease = find_program("lrelease")
            if not lrelease then
                local qt = get_config("qt")
                if qt then
                    local candidate = path.join(qt, "bin", is_host("windows") and "lrelease.exe" or "lrelease")
                    if os.isfile(candidate) then lrelease = candidate end
                end
            end
            assert(lrelease, "lrelease was not found; install the Qt Linguist tools or pass --qt=/path/to/Qt")
            assert(os.isfile(ts), "translations/gmtools_zh_CN.ts is missing")
            os.mkdir(outdir)
            os.execv(lrelease, {ts, "-qm", qm})
        end)
        on_install(function (target)
            -- The GUI locates translations next to the executable, so the
            -- compiled catalogue must be installed into bin/translations.
            local qm = path.join(target:targetdir(), "translations", "gmtools_zh_CN.qm")
            assert(os.isfile(qm), "translations/gmtools_zh_CN.qm is missing; build the GUI first")
            local bin = path.join(target:installdir(), "bin")
            os.mkdir(bin)
            os.cp(target:targetfile(), bin)
            local dest = path.join(bin, "translations")
            os.mkdir(dest)
            os.cp(qm, dest)
        end)
        on_config(function (target)
            import("core.base.semver")
            local qt = target:data("qt")
            assert(qt and qt.sdkver and semver.satisfies(qt.sdkver, ">=6.2.0 <7.0.0"),
                   "Qt 6.2 or newer 6.x is required; select a Qt 6 SDK with --qt=/path/to/Qt")
        end)
    target_end()
end

if has_config("build_tests") then
    target("gmtools_imgui_tests")
        set_kind("binary")
        add_deps("gmtools_core")
        add_packages("nlohmann_json")
        add_includedirs("src/gui_imgui")
        add_files("tests/test_imgui_logic.cpp",
                  "src/gui_imgui/common/axis.cpp",
                  "src/gui_imgui/common/chart_export.cpp",
                  "src/gui_imgui/common/chart_keys.cpp",
                  "src/gui_imgui/common/format.cpp",
                  "src/gui_imgui/common/localization.cpp",
                  "src/gui_imgui/common/plot_series.cpp",
                  "src/gui_imgui/common/png_capture.cpp",
                  "src/gui_imgui/common/preset_store.cpp",
                  "src/gui_imgui/common/settings.cpp",
                  "src/gui_imgui/common/xy_plot.cpp",
                  "src/gui_imgui/workspace/workspace.cpp")
        if is_plat("windows") then
            add_syslinks("advapi32")
        end
        set_rundir("$(projectdir)")
    target_end()
end

if has_config("build_imgui") then
    target("gmtools_imgui")
        set_kind("binary")
        add_deps("gmtools_core")
        add_packages("imgui", "glfw", "nfd", "nlohmann_json")
        add_includedirs("src/gui_imgui", "third_party/implot")
        add_files("src/gui_imgui/*.cpp",
                  "src/gui_imgui/common/*.cpp",
                  "src/gui_imgui/workspace/*.cpp",
                  "src/gui_imgui/pages/*.cpp",
                  "src/gui_imgui/dialogs/*.cpp",
                  "third_party/implot/implot.cpp", "third_party/implot/implot_items.cpp")
        if is_plat("linux") then
            -- NFD's static Linux build uses the GTK3 backend.
            add_syslinks("gtk-3", "gobject-2.0", "glib-2.0", "gdk-3", "pango-1.0", "cairo",
                         "gdk_pixbuf-2.0", "GL", "dl", "pthread")
        elseif is_plat("windows") then
            add_syslinks("opengl32", "ole32", "uuid", "shell32", "user32", "gdi32", "imm32",
                         "advapi32")
        elseif is_plat("macosx") then
            add_frameworks("Cocoa", "IOKit", "AppKit", "UniformTypeIdentifiers")
        end
        set_rundir("$(projectdir)")
    target_end()
end
