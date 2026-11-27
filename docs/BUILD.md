# Build OC Stash Page Grid / 编译 OC Stash Page Grid

Open the `source/` directory for the release you want to build. Its `README.md` lists the dependency versions and build steps for that release.

打开要编译的版本自带的 `source/` 目录。目录里的 `README.md` 记录该版本的依赖版本和构建步骤。

For the Windows x64 build, use Visual Studio's x64 Native Tools Command Prompt with the Windows SDK and Python 3 installed. Follow the release's instructions to set `PLUGIN_SDK`, `IMGUI_DIR`, and `MINHOOK_DIR` to their dependency source directories.

编译 Windows x64 版时，使用已安装 Windows SDK 和 Python 3 的 Visual Studio x64 Native Tools 命令行。按该版本的说明，将 `PLUGIN_SDK`、`IMGUI_DIR` 和 `MINHOOK_DIR` 指向对应依赖的源码目录。

Run `python build.py` in the release's `source/` directory. The script builds the DLL and runs the unit and grid regression tests. The default output is `.build/out/stash-page-grid.dll`. Set `STASH_BUILD_DIR` to use another build directory.

在该版本的 `source/` 目录运行 `python build.py`。脚本会生成 DLL，并运行单元测试和翻页格回归测试。默认输出为 `.build/out/stash-page-grid.dll`。可用 `STASH_BUILD_DIR` 指定其他构建目录。

The `stash-page-grid.toml` in `source/` supplies the DLL's embedded fallback. The CN and EN packages supply the user-facing TOML for `d2rloader/config`.

`source/` 里的 `stash-page-grid.toml` 是 DLL 的内嵌回退配置。CN 和 EN 安装包提供放入 `d2rloader/config` 的用户配置。
