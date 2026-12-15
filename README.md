# MHGU Housekeeper Skins（自定义管家外观）

适用于 **MHGU Recomp**（Forge 2.0.0）的管家外观替换插件，可将自家管家的模型、动作、进出交互语音及菜单分页整体替换为自定义猎人/外观模型。

## 主要功能

- **原版 + 内置 + `skin-loader` 混合列表**
  - 始终保留当前存档已解锁的原版管家选项在列表最前，其后紧跟本 Mod 自带的 **`Manuka`** 与 **`Shinano`**，最后追加 `skin-loader` 已加载的全部外观（保留原名与原有排序，不做去重检测，互不干涉）。
  - 无需安装 `skin-loader` 即可独立使用自带的两套模型；安装 `skin-loader` 时自动共存扩展。
- **原生样式分页菜单**
  - 每页最多 7 项，总上限 266 项；同页内按上/下首尾循环，左/右翻页并播放游戏原生翻页音效。
  - 复刻游戏原生右对齐 `cUIOPage` 页码控件（`< 页码 / 总页数 >` + 左右黄色闪烁箭头）。
- **动作、语音与目标箭头适配**
  - 待机期间持续保持拍手动作（`motion 2206`）；进入对话瞬间播放打招呼语音 `voice_enter.wav`（同时抑制原版管家问候音效），并执行一次行礼（`motion 2201`），随后整个交互期间持续保持跳舞动作（`motion 2208`）；退出对话时播放离开语音 `voice_exit.wav`。
  - 管家头顶的红色目标指示箭头自动跟随所选模型的头部骨骼高度。
- **配置持久化**
  - 选定的管家外观保存于 `savedata:/HousekeeperSkins/config.ini`，重启或读档后自动恢复。

## 安装方式

1. 确保已安装 MHGU Recomp 的 Forge 插件加载器；如需加载除自带 `Manuka`、`Shinano` 之外的外观，可搭配 `skin-loader` 使用。
2. 从 [Releases](../../releases) 下载发布压缩包，解压后将 `MHGU-Housekeeper-Skins` 文件夹放入 `mods/` 目录并启用即可。

### Mod 目录结构

```text
MHGU-Housekeeper-Skins/
├── 说明.txt
└── romfs/nativeNX/
    ├── plugins/housekeeper_skins.nro
    ├── housekeeper_skins/
    │   ├── voice_enter.wav
    │   └── voice_exit.wav
    └── arc/housekeeper_skins/
        ├── manuka/{arm,body,helm,leg,wst}.arc
        └── shinano/{arm,body,helm,leg,wst}.arc
```

## 从源码构建

需要已配置好的 `cargo-forge` 与 `armv7a-none-eabi` 工具链：

```bash
cargo forge build --release
```

生成产物为 `housekeeper_skins.nro`。
