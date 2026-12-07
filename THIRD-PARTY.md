# 第三方组件与素材

本仓库的代码以 MIT 分发（见 `LICENSE`）。它站在下面这些成果上，各自的授权条件如下。

## 代码来源

| 来源 | 用途 | 许可 | 说明 |
|---|---|---|---|
| [BrickEmuPy](https://github.com/azya52/BrickEmuPy) | E0C6200 参考实现（Python） | **CC0-1.0** | `firmware/tama-passport/main/core/digimon_core.c` 是它的 C99 移植，加了 RAM 掩码、SP 回绕、OSC1 除法器恢复等修正 |
| [FoloToy AI Passport](https://github.com/FoloToy) | 硬件抽象层 `components/bsp`、应用骨架、`assets/fonts` | MIT | 见 `firmware/LICENSE` |
| [MAME](https://github.com/mamedev/mame) | `hh_e0c6200.cpp` 仅作**行为参考** | GPL-2.0 / BSD-3-Clause | 未复制其代码；指令语义已手写进移植核心并逐位比对 |
| [Lucide](https://lucide.dev) | `firmware/assets/images/tamago_lucide/*` 的图标 | ISC | 见同目录 `LICENSE` |
| Espressif ESP-IDF | 构建系统与驱动 | Apache-2.0 | 作为依赖引入，未修改 |

## 不随仓库分发的素材

| 内容 | 原因 |
|---|---|
| **游戏 ROM 文件**（`roms/*.bin`，各机型固件镜像） | Bandai 版权作品，本仓库一律不分发。用你自己合法持有的镜像，见 `roms/README.md` |
| 带 ROM 的整片镜像（`*-full-with-roms.bin`） | 同上；整片里直接内嵌 ROM，等于分发受版权保护的固件 |
| 整片镜像 `*-full.bin`（无 ROM 版） | 内嵌八张玻璃皮肤（外壳图案由原机扫描矢量化而来），只在本地发布包提供 |
| 带图版网页工具 | 说明书扫描件的版权原因；公开仓库版 `tools/tama_studio.html` 不含任何 `data:image` 嵌入图 |

## 关于逆向研究数据

`docs/PROBE-*.md` 里的内存写追踪、反汇编片段、VRAM 字节位置，都是从**用户自己的镜像**
跑出来的**观测数据**，不含原镜像字节。它们记录的是「这个程序怎么行为」，不是程序本身。

## 商标

Tamagotchi / 拓麻歌子 是 Bandai 的注册商标。本项目是个人向的硬件移植与研究，
与 Bandai 无任何关联，不提供、不托管、不分发任何原机固件或美术资源。
