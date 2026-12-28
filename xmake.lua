set_xmakever("3.0.0")
set_project("hdf5-browser")
set_version("0.1.0")
set_languages("cxx20")
set_encodings("utf-8")
set_warnings("all", "extra")
set_defaultmode("release")
add_rules("mode.debug", "mode.release")
if is_plat("windows") then
    -- Match the MSVC runtime across the static library/executable dependency graph.
    set_runtimes(is_mode("debug") and "MDd" or "MD")
end

option("build_gui")
    set_default(true)
    set_showmenu(true)
    set_description("Build the Dear ImGui / GLFW desktop application")
option_end()

option("build_tests")
    set_default(false)
    set_showmenu(true)
    set_description("Build core / document / verification tests (hdf5_browser_tests)")
option_end()

-- HDF5 C library: use the xmake-managed package built with the active toolchain.
-- Do not use the MSYS2 system package here: mixing MinGW headers/libraries with MSVC breaks the build.
add_requires("hdf5")

if has_config("build_gui") then
    includes("xmake/packages/n/nfd.lua")
    add_requires("imgui 1.91.9", {configs = {glfw = true, opengl3 = true}})
    add_requires("nfd 1.4.1")
end

-- Internal static library: HDF5 Core + Document session + Viewer adaptation.
-- Must not depend on ImGui, GLFW, OpenGL or other GUI libraries.
target("hdf5_browser_core")
    set_kind("static")
    add_includedirs("src", {public = true})
    add_packages("hdf5", {public = true})
    add_files("src/core/*.cpp", "src/platform/path.cpp", "src/platform/settings_file.cpp",
              "src/document/*.cpp", "src/viewer/*.cpp")
    -- Internal library, not an installed SDK.
    on_install(function () end)
    on_uninstall(function () end)
target_end()

if has_config("build_gui") then
    target("hdf5_browser")
        set_kind("binary")
        add_deps("hdf5_browser_core")
        add_packages("imgui", "glfw", "nfd", "hdf5")
        add_includedirs("src", "third_party/implot")
        add_files("src/main.cpp", "src/app/*.cpp", "src/browser/*.cpp",
                  "src/platform/file_dialog.cpp", "third_party/implot/implot.cpp",
                  "third_party/implot/implot_items.cpp")
        if is_plat("linux") then
            -- nfd's static Linux build uses the GTK3 backend.
            add_syslinks("gtk-3", "gobject-2.0", "glib-2.0", "gdk-3", "pango-1.0", "cairo",
                         "gdk_pixbuf-2.0", "GL", "dl", "pthread")
        elseif is_plat("windows") then
            add_syslinks("opengl32", "ole32", "uuid", "shell32", "user32", "gdi32", "imm32")
            -- GUI subsystem without creating a console window; keep standard main().
            set_values("windows.subsystem", "windows")
            add_ldflags("/ENTRY:mainCRTStartup", {force = true})
        elseif is_plat("macosx") then
            add_frameworks("Cocoa", "IOKit", "AppKit", "UniformTypeIdentifiers")
        end
        set_rundir("$(projectdir)")
    target_end()
end

if has_config("build_tests") then
    target("hdf5_browser_tests")
        set_kind("binary")
        add_deps("hdf5_browser_core")
        add_packages("hdf5")
        add_includedirs("src")
        add_files("tests/*.cpp")
        set_rundir("$(projectdir)")
    target_end()
end
