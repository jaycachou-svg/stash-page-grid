# Build OC Stash Page Grid / 编译 OC Stash Page Grid

The source in this directory builds the shared Windows x64 plugin. Open an x64 Native Tools Command Prompt for Visual Studio with the Windows SDK and Python 3 installed. Set these environment variables to the dependency source roots.

此目录中的源码用于构建中英文配置包共用的 Windows x64 DLL。从装有 Windows SDK 和 Python 3 的 Visual Studio x64 Native Tools 命令行运行。将以下环境变量设为相应依赖的源码目录。

| Variable / 变量 | Dependency / 依赖 |
| --- | --- |
| PLUGIN_SDK | [D2RLoader PluginSDK (ABI 3)](https://github.com/D2RLoader/PluginSDK/tree/4933e2c42cb2592958cd0df3b6dc5003102252d1) |
| IMGUI_DIR | [Dear ImGui 1.91.5](https://github.com/ocornut/imgui/tree/v1.91.5) |
| MINHOOK_DIR | [MinHook](https://github.com/TsudaKageyu/minhook) |

Run **python build.py** from this directory. The script builds the DLL and runs the unit and grid regression tests. The default output is **.build/out/stash-page-grid.dll**. Set STASH_BUILD_DIR to place build files elsewhere.

在本目录运行 **python build.py**。脚本会生成 DLL，并运行单元测试和翻页格回归测试。默认输出为 **.build/out/stash-page-grid.dll**。可用 STASH_BUILD_DIR 指定其他构建目录。

The [source TOML](./stash-page-grid.toml) is the embedded fallback bundled into the DLL. The separate CN and EN packages supply the user-facing configuration installed in d2rloader/config.

[源码中的 TOML](./stash-page-grid.toml) 是 DLL 的内嵌回退配置。CN 和 EN 目录提供安装到 d2rloader/config 下的用户配置。

[Credits / 致谢](./CREDITS.md) · [Third-party notices / 第三方许可](./licenses/)

