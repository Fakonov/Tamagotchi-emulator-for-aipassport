# tama-passport 全面审核报告（2026-12-06 晚）

> 范围：项目全量文档 + `firmware/tama-passport/main/` 全部源码 + 八台 ROM 反汇编 + 主机模拟器实测。
> 方式：四路并行（文档/代码偏差、三机型输入取证、ROM 端口审计、同类开源调研）+ 主审交叉复核。
> 状态：**只审不改**。本报告不含代码改动，未刷机。

---

## 0. 结论摘要

1. **方向没错，但输入层走过一段明确的弯路。** 2026-12-05 22:00 → 12-06 15:00 的十二小时，全部建立在三个错误前提上：把事件 4 当成事件 3、把 `?` 框当成"可以拍"的信号、判据读错 RAM 页。`AUDIT-2026-12-06.md` 已经自认。
2. **输入通道的底层判断一直是错的，而且错误结论还写在代码注释里。** `PROBE-tap-input.md` 在 IDLE 界面测出"没有第 4 条输入线"，于是把敲击实现成"按键线脉冲"。实际 Angel / Morino / Umino 三台的 ROM 都在 **K0 bit3** 读传感器；MAME 的 `tamaang` 驱动直接把这一位命名成 `"Vibration Sensor"`。`digimon_core.h` 里"no fourth input line exists"的注释仍在误导后来人。
3. **三款带传感器的机型，只接了一款。** `s_knock_gate = (idx == 4)`，Angel（槽 3）和 Umino（槽 6）的 bit3 从未打开。它们的敲击事件在固件下恒为"0 边沿"，按 ROM 的带阻判据等于**自动通过**，玩法被静默跳过。
4. **"八槽全开"是加载层面的真话，不是可玩层面的真话。** P1 / P2 / Angel 有真机验证；MORINO 判定链打通但收尾有 ROM 缺陷；MOTHRA / UMINO / GENJINTCH 没有一份"能玩"的真机记录。MOTHRA "卡死"这一条在主机核心上复现不出来（见 §3.5）。
5. **文档债已经影响到判断。** 25 条可检验的声称里，4 条未实现、5 条部分实现、10 条文档自相矛盾或过时（其中 3 条是用户指定的设计变更：长按 C 1.5 s、`SEND A+C`、长按 A 无条件触发——代码正确，是文档没跟上）。最典型的是版本号双源：同一份镜像里同时存在 `1.2.0` 和 `V1.1.4`。

---

## 1. 现在到底做到哪一步

| 层 | 状态 | 证据 |
|---|---|---|
| E0C6200 解释器 | 可用。P1/P2/Angel 真机跑通，取指热路径 40.5 Mstep/s（host） | `AUDIT-2026-11-12.md`；`PERF` 八台实测 |
| ROM 槽 / 存档 | 可用。8 槽，存档按 ROM CRC32，真机 round-trip 3/3 | `HANDOFF.md:75`；`dg_rom_store.h:34` |
| 显示（皮肤/点阵/图标） | 可用，八台皮肤与图标段均已铺 | `HANDOVER-2026-12-03.md` |
| 按键（A/B/C） | 可用，A/B 都能进 MORINO 小游戏（`0x032B fan B,0x6`） | `KNOCK-MODEL` §6 |
| 敲击传感器 | **只有 MORINO 接了 K0 bit3**；Angel/Umino 未接；Mothra/Genjintch 不需要 | 本报告 §4 |
| 声音 | CPU 侧蜂鸣器已接，真机音质与音量未做验收 | `PROBE-audio.md`；无真机录音证据 |
| 发布 | V1.2.0 已刷 COM5，但**未提交 git** | `git log` 最后一条是 `e1aa90d V1.1.1` |

### 1.1 可玩性分层（回答"哪几台已经能玩"）

| 层 | 机型 | 依据 |
|---|---|---|
| **三键玩法真机验证过** | P1、P2、Angel | 孵化、喂食、清洁、存档往返、走时都有真机记录（`HANDOFF.md` §1、§10） |
| **三键玩法未验收** | Mothra、Genjintch、Umino | 只有 `PERF` 帧率与"能加载"记录，没有一份完整玩法记录。Mothra 另有一条"RAM 全 0、停蛋"的旧记录，本轮用主机核心跑 200 万步证明 ROM 正常（§3.5），疑为固件侧测量问题 |
| **敲击通道已接** | Morino | `80` 从 `F` 到 `0`、`41=4`，真机 15 轮全过；但传感器模型是构造的（§2.3） |
| **敲击通道未接** | Angel、Umino | `s_knock_gate=(idx==4)`，这两台的 bit3 从未打开；事件会"自动成功"，玩法被静默跳过 |

**关键区分：「没有第四种输入」不等于「已经能玩」。** Mothra / Genjintch 的问题是**验收缺口**（没人完整玩过、没记录），不是输入缺失；Angel / Umino 的问题是**输入没接**，基础玩法反而验证过。

一句话：**能玩的是 P1/P2/Angel；MORINO 半通；另外四台是"能加载、没验收"。**

---

## 2. 走弯路清单

### 2.1 十二小时错误前提（12-05 22:00 → 12-06 15:00）

| 错误前提 | 实际 | 代价 |
|---|---|---|
| 事件 3 会自然出现，`?` 框 = 等待拍壳 | 事件 3 约 4–5 分钟才派发；`?` 框在事件 4 的 2.5 分钟演出里也亮 | 全部"按 B 后敲无效"的调试都在事件 4 窗口里做 |
| `RAM[0x09] == 0xD` 是事件 3 判据 | 写的是 `RAM[0x209]`（`0x0309 callz 00DC` 把 YP 设成 2） | 判据被误删，换成了更不可靠的 `?` 框 |
| `0x0A44` 是"敲一下过一轮" | 256 次采样、数上升沿、按高半字节判定；静默也会过 | 阈值、脉宽、抖动强度全部调错方向 |

`AUDIT-2026-12-06.md` §6 已把这套教训写成方法论，仍然有效。

### 2.2 固件替 ROM 做决定

V1.1.x 期间陆续加了：core 级 `dg_event3_guard`、`REOPEN 5C=3`、敲击时补按 B 2 秒、每帧清 `0x20/0x21`、`PRED` 写 `0x5C`、`QFORCE` 点 `?` 框。
V1.2.0 删掉了 app 侧的调用点，但 **core 的守卫分支仍在热路径、`QFORCE`/`DRIVE` 仍能写 `0x5C`**（见 §3 第 4、6 条）。"纯传感器"这个口径只兑现了一半。

### 2.3 传感器模型是构造的，不是标定的

`mode 1`（静默时每 3 次采样翻转 → 85 边沿 → 失败）是为了让"不敲就过不了"人为设的。而 ROM 的判据是带阻型：**0–15 边沿过、16–111 失败、112+ 过**。也就是说：

- 真机上如果传感器静默输出干净电平（0 边沿），ROM 本来就会判成功；
- 我们用 mode 1 把"静默"强行做成失败态，等于**替 ROM 改了世界观**；
- 真机的底噪到底落在哪个区间，从未测过。

这一条不影响"输入链路是否通"的结论（15 轮全过是真的），但影响"玩法是否还原"。

### 2.4 输入通道判错，且错误结论留在代码里

`PROBE-tap-input.md`（12-04）的结论是"只有 K0 低 3 位在用，敲击并联在按键线上，脉冲打 A"。
实际：

- `dis_Angel.txt:0x0A42` 有一段与 MORINO `0x0A44` **逐指令同构**的 bit3 采样器，4 个调用点；
- `dis_Umino.txt:0x0AB5` 直接读 K0 bit3，命中后 `RAM[0xC7] += 1`，`0x0D61` 有消费点；
- MAME `hh_e0c6200.cpp` 的 `tamaang` 驱动把 K0 bit3 定义为 `IPT_BUTTON4`，名字就叫 **"Vibration Sensor"**。

错误原因：PROBE 的动态统计窗口停在 IDLE 界面，敲击例程由事件子状态调用，IDLE 下永远不执行；它把"没跑到"当成了"不存在"。

后果：`dg_tap_knock()`（打 K0 bit3 的旧 API）零调用但仍在；`digimon_core.h` 的注释仍在说"没有第 4 条线"。

---

## 3. 文档声称 vs 代码实际（25 条，重点 8 条）

完整表见附录 A。这里只列会直接害人的八条。

| # | 声称 | 实际 | 影响 |
|---|---|---|---|
| 1 | 版本号唯一来源 `version.txt` | `digimon_app.c:1569` 硬编码 `TAMA_VERSION "V1.1.4"`，`3344` 行标题用它；镜像里 `1.2.0`@0x30 与 `SETTINGS V1.1.4`@25840 同时存在 | 用户报版本会说错 |
| 2 | V1.2.0 删掉 core 事件守卫，"没有路径能打开它" | `core:1183-1210` 定义 + `dg_set_mem()` 热路径分支 + 头文件导出全在，只是 app 不调用 | 一行即可恢复"改 ROM 调度" |
| 3 | `TAPG 1` = 只在 `?` 框亮时响应 | `4431-4433` 采了 `?` 框只写进没人读的 `s_qbox_hist`；`4483` 判据只有 `s_knock_gate` | 任何房间噪声都触发 1.5 s 敲击抖动 |
| 4 | 长按 A→A+C 有"画面静止 / B 后 30 s"双闸门 | `4528-4534` 无条件注入。**V1.1.1 起是有意改成无条件**（commit `e1aa90d` 标题即"长按 A 无条件触发"），四个判据变量成为残骸 | 行为是设计，但注释与 HANDOFF 仍写双闸门；宠物界面长按 A 会静音 |
| 5 | 长按 C 3 秒开设置面板 | `MENU_HOLD_US 1500000`（1.5 s）。**1.5 秒是用户指定值**（参照 digimon 项目改），文档与注释未同步 | 文档错误，代码正确 |
| 6 | 面板 7 行含 `SET CLOCK` | 实际是 `"SEND A+C"`。**改名是用户指定**，文档未同步 | 文档错误，代码正确 |
| 7 | 敲击抖动保持 700 ms | `KNOCK_JIT_US 1500000`（1500 ms）；里程碑 README 也写 1500 | 同一天两份文档差 2 倍 |
| 8 | 调试命令"发版前全部摘掉" | 52 条命令全在 `console_poll()`，出厂 bin 就是这份代码 | POKE/DRIVE/QFORCE 可直接改 ROM 状态 |

其余：`GATE` 字段过期、`rom_screen()` 已删仍被引用、图标段表 16/137 vs 34/36/38 两份文档互斥、网页自检 13/13 vs 14 条、`loud >= 6` 实际是 `>= 3`、`PEDAL` 判据从未执行过、`s_pred_on` 置位后永不复位。

### 3.1 用户指定的设计变更（不算缺陷，算文档未同步）

以下三项经用户确认是**有意为之**，代码正确、文档过期，不应按 bug 修：

| 项 | 现行行为 | 原因 | 要改的是 |
|---|---|---|---|
| 长按 C 开设置面板 | **1.5 s**（`MENU_HOLD_US 1500000`） | 用户要求参照 digimon 项目改 | `HANDOFF.md:215,535` 与 `digimon_app.c:521` 注释里的"3 s" |
| 设置面板入口名 | **`SEND A+C`** | 用户要求改名 | `HANDOFF.md:220-221,536` 的 `SET CLOCK` |
| 长按 A 触发 A+C | **无条件** | V1.1.1 有意移除双闸门（commit `e1aa90d`） | 注释与 HANDOFF 仍描述旧的双闸门判据；残留的 `s_a_vram_hash` 等死变量建议删掉 |

结论：这三条从"未实现"重新归类为"文档过时"。真正要动的是文档和死变量，不是行为。

另：**V1.2.0 没有 git 提交**，当前工作区是一份未提交的改动 + 一堆未跟踪文档。里程碑包只是文件拷贝，没有 tag/commit 对应。

---

## 4. Angel / Mothra / Umino 的输入方式（本次核心结论）

### 4.1 一句话答案

**Angel 和 Umino 有第四种输入，Mothra 没有。** 那条输入不是新硬件类型，是压在 **K0 bit3** 上的一路"音/振动传感器"；官方原文叫「音反応機能」。三台都没有光照、温度、磁铁、红外、外接端子。

### 4.2 逐台

| 机型 | ABC 之外 | 是什么 | 何时用 | 项目现状 |
|---|---|---|---|---|
| **Angel** | **有** | 敲壳 / 摇 / 大声响 → K0 bit3 | ①蝙蝠偷巧克力，敲走；②天使散步（门口画面），先按「表扬」再敲叫回 | **未接**（`s_knock_gate` 只对槽 4 开） |
| **Mothra** | **没有** | 纯三键 | — | 不需要 |
| **Umino** | **有** | 敲壳 → K0 bit3（电平判定） | 白天小睡时北极熊靠近，先按 A 开「よびかけ」图标，再敲 | **未接** |

### 4.3 证据

**官方说明书（Bandai 1998 原站镜像，本轮实测可访问）**

- Angel：「ＨＯＵＳＥの側面を軽く指でトントンとたたくと、てんしっちが反応するヨ！（音反応機能）」
  <https://dk.toastednet.org/tamagotch.channel.or.jp/tensi/tenhon/tenhon.htm>
- Angel 吃饭页：「コウモリがよこどりしにくるので…側面を軽く指先でたたいて追い払って」
  <https://dk.toastednet.org/tamagotch.channel.or.jp/tensi/tenhow/tenh02/tenh02.htm>
- Umino：「音で知らせて起こしてあげられます。（音反応機能）」；「『よびかけ』をしてから…側面をかるくたたいて」
  <https://dk.toastednet.org/tamagotch.channel.or.jp/umi/umihon/umihon.html>
  <https://dk.toastednet.org/tamagotch.channel.or.jp/umi/umihow/uh05/uh05.htm>
- Mothra 育て方 8 页全是按键，无任何传感器描述。
  <https://dk.toastednet.org/tamagotch.channel.or.jp/mothra/mothhow/mothhowt/mothhowt.html>

**ROM 证据**

- Angel `0x0A42–0x0A59`：`ld B,M(X)` 读 K0 → `and B,0x8` → `xor/and` 数上升沿 → 16×16 计数 → `cp YH,0x7` 判成功。与 MORINO `0x0A44` 逐指令同构。调用点 4 处：`0x0253`、`0x0A17`、`0x0EBE`、`0x0EC3`。
- Umino `0x0AA9–0x0ABB`：`0x0AB5 ld A,M(X)` 读 K0 → `0x0AB6 and A,0x8` → `0x0ABA add M(0xC7),1`；`0x0D61 cp M(0xC7),0x2` 有消费点。电平判定，不是边沿计数。
- Mothra `0x0708` 读 K1 bit3 → 写 `RAM[0x14]`，`0x1DEC` 有消费但只在启动分支；全 ROM 无 bit3 采样循环。
- 五台 ROM 的 `P0–P3` 读取次数为 0，`K2/K3` 在核心实现里不存在。

**外部实现**

- MAME `hh_e0c6200.cpp`：`PORT_BIT(0x08, IP_ACTIVE_LOW, IPT_BUTTON4) PORT_NAME("Vibration Sensor")`（`tamaang`）。
- TamaLIB `hw.c`：`case BTN_TAP: cpu_set_input_pin(PIN_K03, ...)`。

### 4.4 这意味着什么

1. **修法很小**：`s_knock_gate` 从"只槽 4"改成"槽 3/4/6"，再把 jitter 的波形按机型分两种（Angel/Morino 边沿计数、Umino 电平）。
2. **不修的后果不是报错，是静默跳过**：bit3 恒高时 Angel/Umino 的采样器读到 0 边沿，按带阻判据直接算成功，玩家不敲也能过。这比"玩不了"更难发现。
3. **`PROBE-tap-input.md` 与 `digimon_core.h` 的结论要正式作废**，否则下一个人还会按"打 A 键线"去做。

---

## 5. 同类开源项目（能不能抄）

| 项目 | 语言/许可 | 能抄什么 | 局限 |
|---|---|---|---|
| [TamaLIB](https://github.com/jcrona/tamalib) | C / GPL-2.0 | `hw.c` 的 `BTN_TAP→K03`、`seg_pos[]` 段表、`LOW_FOOTPRINT` 打包 | 只背书 P1/P2/Angel；GPL 传染 |
| [MAME e0c6200](https://github.com/mamedev/mame/blob/master/src/devices/cpu/e0c6200/e0c6s46.cpp) | C++ / BSD-3 | 端口 IRQ 边沿语义、DFK0、PTIMER 联动；Angel 传感器定义 | 无 Morino/Umino/Genjintch |
| [BrickEmuPy](https://github.com/azya52/BrickEmuPy) | Python / CC0 | 八机型全；`pin_handler` 与 `E0C6200dasm.py`；本机已有 | 无 MCU 调度 |
| [mcugotchi](https://github.com/jcrona/mcugotchi) | C / GPL-2.0 | 10 ms 时间片 + 追赶循环 | 单 ROM（P1） |
| [tamaputer](https://github.com/mindovermiles262/tamaputer) | C++ / 无 License | ESP32-S3 Cardputer 的完整 HAL 写法 | 无 License，只能看不能抄 |

**判断**：CPU 核与显示是重复造轮子（自研 136 KB vs MAME 一份 BSD-3 驱动），但「八 ROM + 三键 + 麦克风」这个组合确实没人做过。最该借的两块是 **TamaLIB 的输入抽象** 和 **mcugotchi 的时间片调度**；段表可以用 TamaLIB 的 `seg_pos[]` 与 `tama_segmaps.h` 做逐段 diff，比继续调试快。

---

## 6. 建议行动（按性价比）

**P0 · 半天，不刷机**

1. `s_knock_gate` 覆盖槽 3/4/6；Umino 分支用"电平保持"而不是"边沿翻转"。
2. 删 `core` 的 `g_ev3_guard` 分支与 `dg_tap_knock`，改掉 `digimon_core.h` 的"没有第四条线"注释。
3. `TAMA_VERSION` 改读 `esp_app_get_description()->version`，消掉 1.2.0 / V1.1.4 双源。
4. `PROBE-tap-input.md` 顶部加"结论已作废"横幅，指向本报告。

**P1 · 一天，要真机**

5. Angel 真机验证：等蝙蝠/散步事件，确认 bit3 注入能改变走向（当前是自动通过，需要先证明"不注入会失败"）。
6. Umino 真机验证：等北极熊，先按 A 开「よびかけ」再敲。
7. `TAPG` 二选一：恢复 `?` 框判据，或改名"敲击总开关"并同步文档。

**P2 · 要标定**

8. 真机敲击波形（示波器或录音包络），定 `KNOCK_JIT_US` 与阈值；当前 1500 ms 是从采样窗口反推的。
9. 复查 Mothra 在真机上的加载/测量流程（见 §3.5）。

### 3.5 附：Mothra "卡死"复核

`HANDOFF.md §10.6` 记录"MOTHRA RAM 全 0、`pc=0x180` 待机循环、`SKIP 30` 后毫无变化"。
本轮用主机核心直接加载 `TamagotchiMothra.bin`（16,384 B，CRC32 `85E4BEE9`）跑 2,000,000 步：

```
pc=0x1064  instr=1,010,616
pc page 1: 1,027,758   page 6: 263,802   page F: 236,779
ram nonzero=72  first=0x000
```

ROM 在正常跑主循环，不是 halt 死等。**"卡死"是固件侧加载或测量的问题，不是 ROM/核心的问题。** 这一条推翻了 HANDOFF 的结论，需要单独一轮复现。

---

## 7. 证据索引

| 内容 | 位置 |
|---|---|
| 文档/代码偏差 25 条 | `<workspace>\digimon-passport\_audit\drift.md` |
| 五机型输入位映射表 | `<workspace>\digimon-passport\_audit\PORTS-INPUT-MAP.md` |
| 反汇编（五台） | `<workspace>\digimon-passport\_audit\dis_{ANGEL,MOTHRA,UMINO,GENJINTCH,MORINO}.txt` |
| 动态 IO 图 | `<workspace>\digimon-passport\_audit\io_*.log` |
| Mothra 复核探针 | `<workspace>\digimon-passport\_audit\probe_mothra.c` |
| 既有审计 | `docs\AUDIT-2026-12-06.md`、`docs\VERIFY-2026-12-06.md`、`docs\KNOCK-MODEL-2026-12-06.md` |
| 手册考据 | `docs\MANUALS-5-MODELS.md`（§6.4 的"推断"现已被 ROM 证实） |

---

## 附录 A：25 条偏差总表

见 `_audit\drift.md` §一。判定分布：已实现 6 / 部分实现 5 / 未实现 6 / 文档自相矛盾或过时 8。

## 附录 B：本次未做的事

- 未改任何源码、未刷机、未提交 git。
- Angel/Umino 的敲击事件未做真机复现（需要事件窗口，且当前固件对它们未接 bit3）。
- 真机敲击波形未测（无示波器数据）。
- Mothra 的固件侧加载流程未逐行核对（只证明了 ROM+核心能跑）。

