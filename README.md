# Stash Page Grid

Stash Page Grid is a D2RLoader plugin for Diablo II: Resurrected by Unique OC. It adds numbered shortcuts to the shared stash, a search box for the personal and shared stash, and an optional Deposit Materials button.

Stash Page Grid 是 Unique OC 制作的《暗黑破坏神 II：重制版》D2RLoader 插件。它提供共享仓库快捷翻页格、个人与共享仓库搜索，以及可选的一键存入材料按钮。

## Downloads / 下载

Both packages contain the same DLL. Choose the TOML you prefer. The in-game interface follows the game's text language.

两套包使用同一份 DLL，可按注释语言和备注字体选择 TOML。插件界面跟随游戏文字语言。

Open [Releases](https://github.com/jaycachou-svg/stash-page-grid/releases), choose a version, and download the CN or EN RAR from its assets.

打开 [发行版](https://github.com/jaycachou-svg/stash-page-grid/releases)，选择版本后，在附件中下载 CN 或 EN 的 RAR。

| Package / 安装包 | Configuration / 配置 |
| --- | --- |
| EN | English comments and Segoe UI page notes / 英文注释，页备注使用 Segoe UI |
| CN | Simplified Chinese comments and Microsoft YaHei page notes / 简体中文注释，页备注使用微软雅黑 |

## Features / 功能

- **Shared stash navigation.** Click a numbered tile to jump to a page. Right-click to add a note and choose its text color. The TOML lets you customize the grid layout, note font, and tile skin. Choose from `classic`, `darkred-lite`, and `darkred-ultra`.
- **Stash search.** Search by item name, base type, set name, or runeword. To find Magic items by their affixes, enter the prefix, a space, and the suffix. Results display item quality colors and socket counts. Magic names are blue, Rare names yellow, Unique names gold, and Set names green.
- **Jump and preview.** Previews show available item stats. Clicking a result jumps to the corresponding page and highlights the item. The page grid keeps its scroll position when the destination tile is fully visible. The selection effect can be set to `gold-embers`, `gold-orbit`, or `ice-starlight`.
- **Deposit Materials.** The optional inventory button transfers stackable materials and is disabled by default.

- **共享仓库快捷翻页。** 点击编号格直达对应页，右键可编辑备注并选择文字颜色。可在 TOML 中自定义格子布局、备注字体和皮肤。皮肤有 `classic`、`darkred-lite` 和 `darkred-ultra`。
- **仓库搜索。** 可按物品名、底材、套装名或符文之语搜索。搜索魔法物品词缀时，可以输入前缀、空格和后缀。结果会显示装备品质颜色和孔数，魔法为蓝色、亮金为黄色、暗金为金色、套装为绿色。
- **跳转与预览。** 预览显示可读到的物品属性。点击结果会跳到对应页并高亮装备。目标页格完整可见时，翻页格保持当前位置。选中高亮可选 `gold-embers`、`gold-orbit` 或 `ice-starlight`。
- **一键存入材料。** 可启用背包按钮存入堆叠材料，默认关闭。

## Installation / 安装

Requires D2RLoader on Windows x64. Check the release notes for version compatibility. Install one package.

1. Fully exit the game. When upgrading, back up your current `stash-page-grid.toml`.
2. Copy the DLL into `d2rloader/plugins` and the TOML into `d2rloader/config` in the active client or mod. To keep your existing layout and notes, retain your TOML and use the included template as a reference.
3. Restart the game and open the shared stash.

需要 Windows x64 和 D2RLoader。适用的登录器版本见发行说明，选择一个安装包即可。

1. 完全退出游戏。升级前先备份现用的 `stash-page-grid.toml`。
2. 把 DLL 放入当前客户端或 MOD 的 `d2rloader/plugins`，把 TOML 放入 `d2rloader/config`。想保留原布局和备注时，可继续使用现有 TOML，并参考新模板补入所需设置。
3. 重启游戏并打开共享仓库。

## Compatibility / 兼容性

- If the plugin fails to load, check the active client's or mod's loader log. If Stash Search is installed, back up and temporarily remove `StashSearch.dll`, then fully restart the game to check for conflicts.
- Some mods provide limited preview data or customize item names and glyphs. Set `search_preview_enabled = false` to hide previews. Try `search_name_mode = "original"` to show the title text as read by the plugin. Both name modes use the same search rules. Use `search_extra_symbols` to add characters supported by the fonts.
- For `deposit_mode = "compatible"`, keep Bulk Currency Deposit installed and disable its own inventory button. For `"builtin"`, disable other material deposit plugins first.

- 插件加载失败时，请先查看当前客户端或 MOD 的加载日志。如果同时装了 Stash Search，可备份并暂时移出 `StashSearch.dll`，完整重启游戏后排查冲突。
- 部分 MOD 提供的预览属性有限，或自定义了物品名与图标。可用 `search_preview_enabled = false` 关闭预览。名称显示不完整时，可将 `search_name_mode` 改为 `"original"` 查看插件读到的标题原文，两种模式共用搜索规则。可用 `search_extra_symbols` 添加字体支持的字符。
- 材料存入使用 `deposit_mode = "compatible"` 时，保留 Bulk Currency Deposit 并关闭它自带的背包按钮。使用 `"builtin"` 时，先停用其他材料存入插件。

When reporting an issue, please include the game, loader, plugin, and mod versions, along with your search terms and a screenshot if relevant.

反馈问题时，欢迎提供游戏、登录器、插件和 MOD 的版本。搜索问题可附上关键词和截图。

## Source, Credits, and Notices / 源码、致谢与许可

Each release has a versioned directory containing its `source/` folder. The project documentation below applies across releases.

每个版本使用独立的版本目录，源码统一放在该版本的 `source/` 下。以下项目文档供各版本共用。

[Build instructions / 编译说明](./docs/BUILD.md) · [Project credits / 项目致谢](./docs/CREDITS.md) · [Third-party notices / 第三方许可](./docs/THIRD-PARTY-NOTICES.md)
