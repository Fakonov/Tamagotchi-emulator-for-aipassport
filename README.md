# Tamagotchi on AI Passport

<p align="center">
  <img src="docs/images/glass-pet.png" width="260" alt="真机玻璃：P2 在养">
  <img src="docs/images/glass-slots.png" width="260" alt="卡带列表：八个槽位">
  <img src="docs/images/glass-settings.png" width="260" alt="设置面板">
</p>
<p align="center"><sub>画面全部来自真机截图：玻璃、点阵、图标都是固件真实输出，不是效果图</sub></p>

> **本仓库不包含任何游戏 ROM 文件。**
> Tamagotchi / 拓麻歌子 是 Bandai 的注册商标。这里没有原机固件镜像、没有带 ROM 的整片镜像、
> 没有说明书扫描件；ROM 在固件里走独立的 `roms` 数据分区，刷完显示 `NO ROM` 是正常的，
> 用你自己合法持有的镜像通过网页工具或控制台 `ROMIN` 传进去。
> 说明见 [`roms/README.md`](roms/README.md)，素材边界见 [`THIRD-PARTY.md`](THIRD-PARTY.md)。

把 Bandai 拓麻歌子系列（1997–2008，Epson E0C6200 核心）的**原版固件**跑在
**FoloToy AI Passport**（ESP32-C3，320×240 横屏，三个按键）上。

不是复刻玩法，也不是像素重绘 —— 是把原机的 4-bit MCU 完整模拟出来：CPU、定时器、
中断、按键扫描、1-bit 蜂鸣器全部按原机行为实现，再把原机玻璃的三条带（上排图标 /
点阵 / 下排图标）按真机版式铺到屏幕上。

**v1.2.6** · MIT · 不含任何 Bandai 的固件或美术资源（ROM 需自备，见 [`roms/README.md`](roms/README.md)）

## 支持机型

七台机型，八个卡带位（P1 的日版 P1J 单独占一个槽，同一台机器占两个槽养两只也行）：

| 槽位 | 机型 | ROM 大小 | 说明 |
|---|---|---|---|
| 0 | P1 | 12 KB | 初代，1996 |
| 1 | P1J | 12 KB | 日版 P1 |
| 2 | P2 | 12 KB | 第二代，图标略有不同 |
| 3 | Angel | 16 KB | 天使版，养成失败也不死 |
| 4 | Morino | 16 KB | 昆虫版，可投喂捕食 |
| 5 | Mothra | 16 KB | 蛾版，双人合养 |
| 6 | Umino | 16 KB | 海版，养水母 |
| 7 | Genjintch | 16 KB | 原始人版 |

## v1.2.6（2026-12-07）

这一版只修手感与效率，没有新玩法。

**按键跟手。** 按键队列原来排在仿真之后——按下之后，键写进 K0 还要等下一帧才被 ROM 读到，
白等 20 ms。现在按键在仿真之前消费，按下当帧生效。左键还有一段 40 ms 的「扣留」，
用来给长按 A+C 让路，也压到 0 了。固件侧延迟实测：A 1.1 ms、B/C 0.6 ms。

**每帧少花两成 CPU。** 串口轮询空闲时降到每两帧一次（有数据仍满速），画面脏检测加了
169 字节 memcmp 快路径，删掉一段每帧都跑但结果没人读的死代码。ANGEL 槽实测
每帧 1196 → 978 µs。

**息屏降频。** 屏灭时 CPU 从 160 MHz 降到 80 MHz，唤醒回 160 MHz 并强制整幅重绘。

**新增 `LAT` 控制台命令**：读「BSP 回调 → K0 电平」的固件侧延迟，配合 `BTN` 命令可回归。

## 特性

- **ROM 与固件分离**：ROM 走独立 `roms` 数据分区（8 槽 × 32 KB），网页端一键上传 / 切换 / 擦除，
  刷固件不动存档。ROM 由你自备，仓库里一个字节都没有。
- **存档**：每槽一份 NVS 存档（magic + ROM CRC + 状态 CRC），**3 分钟**滚动保存
  （写入在后台任务里做，不占帧循环；切机型、退菜单、关机前都会立刻存），
  可导出成文本备份、可跨机器导入。
- **原版玻璃版式**：上下两条图标带是独立的 LCD 段，由 ROM 自己点亮（不是固件画死的）；
  中间点阵按真机 31×16 格、每格 6 px 还原。八张皮肤对应八台机器的真实外壳图案，
  底图不被点阵网格遮住。
- **长按左键 = 原版 A+C**：原机要同时按 A、C，本机三键共用一个 ADC 脚，物理上按不出组合键。
  固件在长按 1.2 秒后把 A+C 注入 ROM —— 正常养宠时是蜂鸣器静音开关，画面静止时
  （蛋 / 墓碑）是重置孵新蛋。屏幕会弹三秒提示条告诉你刚才按了什么。
- **长按中键 = 设置面板**：快进时间（真执行，不是改数值）、亮度、音量、自动关机、卡带位。
- **PC 控制台**：单文件 `tools/tama_studio.html`，Web Serial 直连，四页 —— ROM / 存档 /
  养成 / 调试。导出的存档能原样导回去。
- **可复现构建**：所有编译期配置都在 `sdkconfig.defaults` 里，删掉缓存重新编译得到同一个镜像
  （曾经有一半配置只存在于本地 `sdkconfig`，重编译会静默退化成未优化版本）。

## 快速开始

### 1. 构建

需要 ESP-IDF 5.5.x：

```bash
cd firmware/tama-passport
idf.py set-target esp32c3
idf.py build
```

Windows 上直接跑 `build_local.ps1` 也行，它会自己找 IDF 环境。

### 2. 刷机

```bash
# 只刷 app（保留存档、ROM、皮肤）
esptool --chip esp32c3 -p COM5 -b 921600 write_flash 0x10000 build/FoloToy-AI-Passport.bin

# 整片（新机器 / 救砖，会清空存档与 ROM）
esptool --chip esp32c3 -p COM5 -b 921600 write_flash 0x0 <release>/FoloToy-AI-Passport-full.bin
```

### 3. 传 ROM（ROM 不在本仓库）

**固件不含任何游戏 ROM**：ROM 是 Bandai 的作品，本仓库与发布用的整片镜像都不带。
刷完开机屏幕显示 `NO ROM` 是正常的。用电脑打开 `tools/tama_studio.html`，连上串口，
选槽位、填机型名、把自备的 ROM 镜像传进去。也可以走控制台命令 `ROMIN`。

ROM 的获取不在本项目范围内 —— 手上有真机的话，从原机读出来是唯一干净的做法。

## 文档

| 文件 | 内容 |
|---|---|
| [`docs/HANDOFF.md`](docs/HANDOFF.md) | 交接单：架构七层、按键语义、控制台命令全表、串口坑位清单 |
| [`docs/HANDOVER-2026-12-04-V1.1.4.md`](docs/HANDOVER-2026-12-04-V1.1.4.md) | 响应性修复：存档离循环、A 键跟手 |
| [`docs/AUDIT-2026-12-07-PERF-POWER-INPUT.md`](docs/AUDIT-2026-12-07-PERF-POWER-INPUT.md) | 2026-12-07 审计：效率 / 续航 / 冗余 / 按键逐游戏排查 |
| [`docs/HANDOVER-2026-12-04-V1.1.3.md`](docs/HANDOVER-2026-12-04-V1.1.3.md) | 上一轮收口：digimon 对照排查与三项加固 |
| [`docs/TAMA-CROSSCHECK.md`](docs/TAMA-CROSSCHECK.md) | 与姊妹项目 digimon-passport 的逐条缺陷对照（101 条判定） |
| [`docs/DIGIMON-BUG-HISTORY.md`](docs/DIGIMON-BUG-HISTORY.md) | 姊妹项目踩过的 101 个坑，按主题分类 |
| [`docs/PROBE-*.md`](docs) | 逆向探针：A+C 组合键、墓碑按键、图标段、音频通路 |

## 已知限制

- **P1 / P1J / P2 共用同一张皮肤**。这三台原机本来就是同一套外壳模具，手上也只有一份 P1 的
  矢量素材，所以画面完全一致；区别在 ROM 行为本身。
- **五台 16K 机型的机内快进偏慢**。这些 ROM 自身 busy-wait 指令多，模拟器跑同样多的指令要
  更长时间，`SKIP` 比 P1/P2 慢几倍。是 ROM 特性，不是计时错误。
- **音量刷机后回到 20%**。想听声音先在设置里调上去。
- **Angel 没有「蛋」画面**。它的开机流程是设完时间直接进出生等待，等几分钟才孵出来。
- 点阵区中间那条淡横线是外壳印刷的分界线，皮肤素材本身带的，不是渲染接缝。

## 许可与致谢

代码以 MIT 分发（见 `LICENSE`）。核心是 [BrickEmuPy](https://github.com/azya52/BrickEmuPy)（CC0-1.0）的
C99 移植；BSP 来自 [FoloToy AI Passport](https://github.com/FoloToy)（MIT）；
[MAME](https://github.com/mamedev/mame) 的 `hh_e0c6200.cpp` 仅作行为参考。

**游戏 ROM 不属于本项目**：原机固件镜像、说明书扫描件、拓麻歌子形象均不随本仓库与发布包分发，
版权归各自权利人。需要时请使用你自己合法持有的镜像（见 [`roms/README.md`](roms/README.md)）。
详见 [`THIRD-PARTY.md`](THIRD-PARTY.md)。

本项目与 Bandai、FoloToy 均无隶属关系，也不提供、不托管、不分发任何原机固件。


