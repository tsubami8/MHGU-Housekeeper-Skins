# MHGU Housekeeper Skins（自定义管家外观）— Relink Runtime Mod

适用于 **[MHGUXX-Relink](https://github.com/MHRelink/MHGUXX-Relink)** 分支全新 `runtime-mod` 途径的自定义管家外观插件（Windows x64 原生 DLL，Relink Native ABI v17）。

> 本版本（`v2.0.0`）已从旧版 Recomp Forge NRO + `skin-loader` 迁移至 **[MHGUXX-Relink](https://github.com/MHRelink/MHGUXX-Relink)** 的 `runtime-mod`，并改为联动新版 `runtime-mod` 猎人衣橱 **[MHGU-Hunter-Wardrobe](https://github.com/Daozaa/MHGU-Hunter-Wardrobe)**，不再联动 `skin-loader`。
> 旧版 Recomp Forge NRO 源码与安装包仍保留在 [`v1.0.0`](../../releases/tag/v1.0.0) 标签中。

## 主要功能

- **原版 + 内置 + 猎人衣橱混合列表**
  - 「更改管家」菜单顺序：**已解锁的原版管家 → 内置 `Manuka` → 内置 `Shinano` → `hunter-wardrobe` 外观**（自动递归扫描 `runtime_mods/hunter-wardrobe/mods/`，支持 `arc`、`nativeNX/arc`、`romfs/nativeNX/arc` 目录结构，读取 `skin.json` / `name.txt` / 文件夹名，保留原名与字母序，不做去重检测）。
  - 无需安装 `hunter-wardrobe` 或 `skin-loader` 即可独立使用内置的 `Manuka` 与 `Shinano` 模型；安装 `hunter-wardrobe` 时自动扩展列表，与猎人衣橱、助战队友共存且互不干涉。
- **原生样式分页与交互**
  - 每页 7 项，总上限 266 项；同页内按上/下首尾循环，左/右翻页并播放游戏原生翻页音效。
  - 使用游戏原生右对齐 `cUIOPage` 翻页控件（`< 页码 / 总页数 >` + 左右黄色闪烁箭头），支持多位页码。
- **动作、语音与目标箭头适配**
  - 待机期间持续拍手（`motion 2206`）；开始交互瞬间播放已降噪的 `voice_enter.wav`（同时抑制原版管家音效）并执行一次行礼（`motion 2201`），随后在交互期间持续循环跳舞（`motion 2208`）；退出交互播放 `voice_exit.wav`。
  - 管家头顶的红色目标指示箭头高度自动跟随所选模型的头部骨骼高度。
- **独立隔离挂载链 & 配置持久化**
  - 采用独立虚拟路径 `app:/nativeNX/arc/hk/%04u.arc` 串接 GOT FS 回调与延迟 HLE 钩子，仅作用于管家预览猎人（`slot=11`），完全绕过 `hunter-wardrobe`，防止本地玩家外观被误触发或循环重载。
  - 选定外观保存于 `runtime_mods/housekeeper-skins/data/config.ini`。

## 安装与升级

1. 确保使用支持 Native ABI v17 的 **[MHGUXX-Relink](https://github.com/MHRelink/MHGUXX-Relink)**；如需除自带 `Manuka` / `Shinano` 外的更多外观，请同时安装 **[MHGU-Hunter-Wardrobe](https://github.com/Daozaa/MHGU-Hunter-Wardrobe)** 并将外观包放入 `runtime_mods/hunter-wardrobe/mods/`。
2. 从 [Releases](../../releases) 下载 `MHGU-Housekeeper-Skins-Relink-v2.0.0.zip`，解压后将 `runtime_mods/housekeeper-skins` 放入游戏目录的 `runtime_mods/` 下。
3. 在 `runtime_mods/enabled.txt` 末尾另起一行添加 `housekeeper-skins`（建议放在 `hunter-wardrobe` 和 `counter-support` 之后）。
4. **从 `v1.0.0` 旧版升级**：请在 `mods/load_order.txt` 中停用（`# off: ...`）或移除旧版 Forge 自定义管家外观 Mod，避免与新 `runtime-mod` 重复挂钩。

### Mod 目录结构

```text
runtime_mods/housekeeper-skins/
├── housekeeper-skins.dll
├── mod.ini
├── README.md
├── locales/zh.ini
└── assets/
    ├── voice_enter.wav
    ├── voice_exit.wav
    ├── manuka/{arm,body,helm,leg,wst}.arc
    └── shinano/{arm,body,helm,leg,wst}.arc
```

## 从源码构建

需要 Zig（`x86_64-windows-gnu`）与 MHGUXX-Relink v17 SDK 头文件（`runtime/mod_native.h`）：

```bash
python build.py
```

`build.py` 会编译 `housekeeper-skins.dll` 并将 `mod.ini`、`locales/zh.ini` 与内置资源打包至 `dist/housekeeper-skins/`。
