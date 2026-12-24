local commonlib_dir = os.getenv("COMMONLIBF4RD_DIR") or "../TimeScaleGuard/lib/commonlibf4rd"
includes(commonlib_dir)

set_project("SeasonGrassCache")
set_version("2.1.0")
set_license("MIT")

add_requires("zlib", "lz4")

add_rules("mode.debug", "mode.releasedbg", "mode.release")
add_rules("plugin.vsxmake.autoupdate")

target("SeasonGrassCache")
    add_rules("commonlibf4rd.plugin")
    add_packages("zlib", "lz4")
    add_syslinks("user32", "psapi", "d3d11", "d3dcompiler", "dxgi")
