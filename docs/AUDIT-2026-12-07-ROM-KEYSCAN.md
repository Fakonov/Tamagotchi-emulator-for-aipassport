# 八台 Tamagotchi ROM 按键采样时序审计

日期：2026-12-07
范围：Windows 主机、`tools/probe/` 下的离线探针 + `firmware/tama-passport/main/core/digimon_core.c`。
**未接触串口（COM5 未打开）、未刷机、未修改固件源码。**

---

## 0. 结论先行

「按键不跟手」的第一原因不是主机 50Hz 帧循环，而是 ROM 自己的键扫描节拍。八台 ROM 分三档：

| 档位 | 机型 | 采样周期 | 单键延迟（实测） |
|---|---|---|---|
| 快 | P1 / P1J / P2 | **17.96 ms** | 2.4–20.7 ms |
| 中 | ANGEL / MORINO / UMINO | **27.03 ms** | 2.2–31.3 ms |
| 慢 + 去抖 | MOTHRA / GENJINTCH | 空闲 **500 ms**；按键事件下 **7.6–7.7 ms × 4 次 = 30.8 ms** | 30.4–38.7 ms（A+C 偶发 511 ms） |

另有 **MORINO 事件 3 等待循环每 546 ms 才读一次键值**（`0x0327`–`0x0332`），这是比扫描周期更长的、ROM 固有的采样间隔。

固件侧（BSP 去抖、按键队列、40 ms holdback、50 Hz 帧循环）的延迟链见 `docs/AUDIT-2026-12-07-INPUT-LATENCY.md`；本报告只覆盖 ROM 侧，两边的数字可以直接相加。

工程含义：

- ROM 的扫描周期、去抖次数、事件循环节拍都改不了（固件不碰 ROM）。
- 固件能改的只有「注入时机」：提前把键按下、把脉冲拉到覆盖至少一个采样窗口、在事件循环里补发、回读 RAM 键值字节确认已生效。
- 当前 `ac_inject()` 的 1500 ms 和事件 3 的 600 ms B 脉冲都在安全区；真正会漏键的是「短脉冲落在两次采样之间」，不是脉冲不够长。

---

## 1. 时基核实（osc1_div 与机型表）

### 1.1 core 的分频

`digimon_core.c`：

- 第 203 行：`#define OSC1_DIV_FX (1060000 / 32)` → `33125`
- 第 2982 行：`s_osc1_div_base = (int32_t)(hz / 32u);` → 1.6 MHz 时为 `50000`
- `dg_step()` 每条指令固定 `total = 7` 个 tick（第 2650 行 `int cycles = 7`），`osc1_counter -= 7 * osc1_div`，每 `osc1_div` 单位产生 1 个 tick。

所以 **tick 频率 = `clock_hz / 32`**，不是固定 32768 Hz：

| 机型时钟 | tick 频率 | 1 ms 对应 tick |
|---|---|---|
| 1.06 MHz | 33125 Hz | 33.125 |
| 1.60 MHz | 50000 Hz | 50.000 |

> 注意：`digimon_core.h` 与 `PROBE-tombstone-keys.md` 第 272–273 行把 tick 说成「32768 Hz、1 ms = 32.768 ticks」。对 1.06 MHz 只差 1.1%，对 1.6 MHz 差 **34%**。本报告所有 ms 都按 `hz/32` 换算。

### 1.2 机型表

`firmware/tama-passport/main/tama_models.h` 第 26–33 行：

| 槽 | 机型 | 长度 | clock_hz | CRC32 |
|---|---|---|---|---|
| 0 | P1 | 12288 | 1600000 | 5C864CB1 |
| 1 | P1J | 12288 | 1600000 | 15647A14 |
| 2 | P2 | 12288 | 1600000 | 9F97539E |
| 3 | ANGEL | 16384 | 1060000 | 87BCB59F |
| 4 | MORINO | 16384 | 1060000 | 647EA772 |
| 5 | MOTHRA | 16384 | 1060000 | 85E4BEE9 |
| 6 | UMINO | 16384 | 1060000 | BAAE4199 |
| 7 | GENJINTCH | 16384 | 1060000 | BBF6B4FE |

### 1.3 本次使用的 ROM 文件

设备上的 ROM 读不出来，本报告使用本地 MAME romset 的同 CRC 副本：

`<workstation>\Desktop\dsh sth\tama dg roms\tama roms\`

| 文件 | 字节 | CRC32 | 与机型表 |
|---|---|---|---|
| TamagotchiP1.bin | 12288 | 5C864CB1 | 一致 |
| TamagotchiP1J.bin | 12288 | 15647A14 | 一致 |
| TamagotchiP2.bin | 12288 | 9F97539E | 一致 |
| TamagotchiAngel.bin | 16384 | 87BCB59F | 一致 |
| TamagotchiMorino.bin | 16384 | 647EA772 | 一致 |
| TamagotchiMothra.bin | 16384 | 85E4BEE9 | 一致 |
| TamagotchiUmino.bin | 16384 | BAAE4199 | 一致 |
| TamagotchiGenjintch.bin | 16384 | BBF6B4FE | 一致 |

CRC 用 Python `zlib.crc32` 计算，与 `tama_models.h` 的键值逐台相同。

---

## 2. 每台的键扫描链路

K0 = I/O `0xF40`，低有效，`(~K0) & 0x7`，bit2=A、bit1=B、bit0=C。以下「读点」均由 `probe_keypoints.exe`（链接 `DG_KEY_TRACE` 插桩 core）动态确认，不是纯静态猜测。

### 2.1 P1 / P1J — IPT 定时器中断，17.96 ms

- 中断向量：`0x010C` → `jp 016F`（`dis_P1.txt` 0x010C 行）。`0x010C` 对应 core 的 IPT（可编程定时器）向量 0xC（`dg_step()` 第 2674 行 `IPT & EIPT` → `dg_interrupt(c, 0xC)`）。
- 中断服务：`0x016F` push 全套寄存器 → `0x0176 call 01A0`（定时器分频/计数）→ `0x017C ld B, M(X)`（X=`0x40`，XP=`0xF`，即读 `0xF40`）→ `0x017D xor B,0xF` → `0x017E and B,0x7` → `0x018C ldpx M(X),B` 写 `M(0x26)`。
- 去抖：**无**。`M(0x26)` 每次中断直接写当前掩码；`M(0x27)` 是「新按下」位，`M(0x3D)`/`M(0x3E)` 只做「连续相同 256 次后重复触发」的自动重复，不是消抖。
- 实测：`0x017C` 558 次 / 10.000 s = **17.921 ms**；3 s 窗口 167 次 = 17.964 ms。
- P1J 与 P1 的读点、周期、延迟逐项相同（ROM 只有轻微数据差异，代码同构）。

### 2.2 P2 — 17.96 ms

- 动态读点：**`0x1435`**（558 次 / 10 s = 17.921 ms），不是 P1 的 `0x017C`；P2 的代码布局整体不同。
- 键值字节仍是 `M(0x26)`（`probe_findkey` 实测：按 A 后 `26: 0 -> 4`）。
- 去抖：同 P1 家族，`M(0x26)` 立即写（`probe_findkey` 同时看到 `0x28`、`0x3D` 跟随变化）。
- 中断向量未逐条反汇编核对；按周期与 P1 相同推断为同一 IPT 节拍。**推测：P2 的 `0x1435` 在 IPT handler 内，与 P1 `0x017C` 同构。**

### 2.3 ANGEL — IPT 定时器中断，27.03 ms

- 中断向量：`0x010C` → `jp 016B`（`dis_Angel.txt`）。
- 服务：`0x016B` push 寄存器 → `0x0172 call 0196` → `0x0173 call 01D3` → `0x0178 ld B, M(X)`（X=`0x40`）→ `0x0179 xor B,0xF` → `0x017A and B,0x7` → `0x0182 ldpx M(X),B` 写 `M(0x26)`。
- 去抖：**无**，`M(0x26)` 立即写。
- 实测：`0x0178` 370 次 / 10 s = **27.027 ms**。

### 2.4 MORINO — IPT 定时器中断，27.03 ms

- 中断向量：`0x010C` → `jp 016D`（`dis_Morino.txt`）。
- 服务：`0x016D` → `0x0174 call 019A` → `0x0175 call 01D7` → `0x017A ld B, M(X)`（X=`0x40`）→ `0x017C and B,0x7` → `0x0186 ldpx M(X),B` 写 `M(0x26)`。
- 去抖：**无**，`M(0x26)` 立即写。
- 实测：`0x017A` 370 次 / 10 s = **27.027 ms**。
- 补充：`PROBE-tap-input.md` 第 134–136 行把 `0x26/0x27/0x3D/0x3E` 描述成「去抖结构」，严格说 `0x3D/0x3E` 只用于「按住后重复触发」，不延迟首次按键；首次按键由 `0x26` 立即反映。

### 2.5 UMINO — 主循环采样，27.03 ms

- 不靠中断取键：采样例程 `0x0DEA`（`ld Y,0x1C; callz 0011` 取旧值 → `0x0DF0 callz 0000` 读 K0 → `xor 0xF; and 0x7` → `0x0DF3 ld M(Y),A` 写 `M(0x1C)`，并把旧值存 `M(0x1D)`）。
- 调用点：`0x03AD call 0DDB`（A+C 判定）、`0x0136`、`0x0C0E`。`0x0DDB` 本身是边沿判定：`M(0x1C)==5 && M(0x1D)!=5`。
- 读点 `0x0002` 是通用 I/O 读子程序，被多处调用（4.29 ms 一次），**不宜当作键扫描周期**；真正的键采样入口 `0x0DEA` 是 27.03 ms。
- 去抖：**无**；但 A+C 用边沿，注入前必须先松开至少一个采样周期，否则第二次不会触发。
- 实测：`0x0DF0` 111 次 / 3 s = **27.027 ms**。

### 2.6 MOTHRA / GENJINTCH — 主循环去抖，空闲 500 ms，按键事件 30.8 ms

这是两台最特殊的，链路分三层：

1. **K0 中断**（向量 `0x0106` → `0x0764` / GENJINTCH `0x0768`）只做标志清理：`ld X,0x04; A=M(X); X=0x14; M(0x14)=0`，**不读键值、不更新 `M(0x02)`**。
2. **IPT 中断**（向量 `0x010C` → `0x0772` / GENJINTCH `0x0776`）进入先 `ld Y,0x12; ld M(Y),0`，**把去抖计数器 `M(0x12)` 清零**，然后读 `M(0x02)`。**推测：该中断周期为 500 ms**（与实测 `0x0704` 的 500 ms 节拍吻合，但 IPT 周期由 ROM 定时器寄存器决定，未逐条反汇编确认）。
3. **主循环** `0x0141`–`0x017F` 每轮调用 `0x0700`：`0x0704` 读 K0 → `xor 0xF; and 0x7`；`0x071A` 把 `M(0x12)` 加 1；`0x071B cp M(X),4`；只有连续 4 次一致才 `0x071F ld M(0x02),A`。

空闲时主循环 halt 在 `0x017F`，只被定时器中断唤醒，因此 `0x0704` 每 500 ms 才跑一次。按键边沿触发 K0 中断，把 CPU 从 halt 唤醒，主循环连续跑 4 轮（每轮约 7.6–7.7 ms），`M(0x12)` 在 500 ms 内累计到 4，`M(0x02)` 更新。**本次实测停在设时/蛋界面（`M(0x09)=1`、`M(0x0A)=1`），没有进入游戏主画面；游戏内的空闲节拍未实测，推测同为 500 ms 量级。**

实测：

- 空闲 `0x0704`：6 次 / 3 s = **500.000 ms**（MOTHRA）、**500.025 ms**（GENJINTCH）。
- 注入 A 后到 `M(0x02)==4`：MOTHRA **30.82–37.55 ms**（20 次，中位 30.85），GENJINTCH **30.43–38.67 ms**（12 次，中位 30.43）。
- 注入 A+C 时 MOTHRA 24 次里出现 **1 次 511.25 ms**（其余 21.6–42.8 ms），说明偶发情况下会退回到等下一个 500 ms 定时器。**推测：当 K0 中断没能让主循环进入连续 4 轮（例如 `M(0x08)` bit0 未置位、或去抖计数刚被 IPT 清零），按键要等下一个 500 ms 节拍；极端情况下 4 次计数跨不过 IPT 清零，按键可能一直不被承认。**

### 2.7 中断向量与扫描来源对照

| 机型 | 0x0102（IT） | 0x0106（IK0） | 0x010C（IPT） | 键扫描实际所在 |
|---|---|---|---|---|
| P1/P1J | jp 011D | jp 0116 | **jp 016F** | IPT handler |
| P2 | 未逐条核对 | 未逐条核对 | 未逐条核对 | 读点 0x1435（推测 IPT） |
| ANGEL | jp 011D | jp 0116 | **jp 016B** | IPT handler |
| MORINO | jp 011D | jp 0116 | **jp 016D** | IPT handler |
| MOTHRA | jp 0742 | **jp 0764**（只清标志） | **jp 0772**（清去抖计数） | 主循环 0x0700 |
| UMINO | jp 0E24 | jp 0F4E | jp 0E3E | 主循环 0x0DEA |
| GENJINTCH | jp 0746 | **jp 0768**（只清标志） | **jp 0776**（清去抖计数） | 主循环 0x0700 |

---

## 3. 实测方法与数据

### 3.1 探针

本次新建三个探针（源码在 `tools/probe/`）：

| 文件 | 作用 | 链接的 core |
|---|---|---|
| `probe_keypoints.c` | 统计每个 K0 读点的次数与平均周期 | `<workstation>\tama-probe\probe_core_keys\digimon_core_keys.c`（`DG_KEY_TRACE` 插桩副本） |
| `probe_keyscan.c` | 注入按键，扫相位测「ram 键值字节 == mask」的延迟 | 当前 `firmware/.../core/digimon_core.c` |
| `probe_findkey.c` | 注入按键后 diff RAM 0x00–0xFF，核实键值字节地址 | 当前 core |

现成 `probe_script.exe` 可以直接跑（`probe_script <rom> <save> <script>`，脚本命令 `run/press/poke/dump` 见源码第 6–17 行注释），但它不适合本任务：`press` 只负责按时序按键，`dump` 只在脚本指定点打印 RAM，没有「从 `dg_set_button()` 到目标 RAM 字节变化」的计时；它还硬编码 `dg_set_clock_hz(1060000)`（第 58 行）和 32768 时基（第 39 行）。所以延迟测量另写了 `probe_keyscan.c`，直接用 core API + `dg_osc1_ticks()`。

时基：所有 ms 都用 `dg_osc1_ticks()` 差值 ÷ `(hz/32)`，与第 1 节一致。

### 3.2 K0 读点（boot 3 s，窗口 10 s）

```
probe_keypoints <rom> <hz> 3000 10000
```

| 机型 | 读点 PC | 次数 / 10 s | 周期 |
|---|---|---|---|
| P1 | 017C | 558 | 17.921 ms |
| P1J | 017C | 558 | 17.921 ms |
| P2 | 1435 | 558 | 17.921 ms |
| ANGEL | 0178 | 370 | 27.027 ms |
| MORINO | 017A | 370 | 27.027 ms |
| MOTHRA | 0704 / 017B | 20 / 20 | 500.009 ms |
| UMINO | 0002（通用读口）/ 0DEA（键采样入口） | 699 / 3 s、111 / 3 s | 4.292 ms / 27.027 ms |
| GENJINTCH | 0704 / 0179 | 20 / 20 | 500.005 ms |

（MOTHRA/GENJINTCH 跑 60 s 仍是 495.9 ms/次，不是短窗口误差。UMINO 的 `0x0002` 被多处调用，4.292 ms 是所有 I/O 读的平均间隔；按键采样入口 `0x0DEA` 才是 27.027 ms。）

### 3.3 键值字节核实（`probe_findkey <rom> <hz> 3000 4 800`）

八台都确认：

- P1/P1J/P2/ANGEL/MORINO：`M(0x26)` 按 A 后 `0 -> 4`；`M(0x28)`、`M(0x3D)` 同步变化。
- MOTHRA/GENJINTCH：`M(0x02)` `0 -> 4`（去抖后）；`M(0x14)` 是 K1 bit3 的去抖值，不是 K0。
- UMINO：`M(0x1C)` `0 -> 4`，`M(0x1D)` 保存上次值。

### 3.4 单键延迟（相位扫描）

```
probe_keyscan <rom> <hz> 3000 <trials> <pcs> <ram> 4
```

每次 trial 前释放全部按键、等待 `period * t/trials` 的相位，再注入，记录到 RAM 字节等于 4 的时间。

| 机型 | trials | 最小 | 中位 | 平均 | 最大 | 同段执行指令数 |
|---|---|---|---|---|---|---|
| P1 | 16 | 2.40 | 11.02 | 10.22 | 20.70 ms | 22–179 |
| P1J | 16 | 2.40 | 11.02 | 10.22 | 20.70 ms | 22–179 |
| P2 | 16 | 3.18 | 11.02 | 10.27 | 17.68 ms | 20–154 |
| ANGEL | 12 | 4.44 | 15.46 | 14.23 | 29.34 ms | 25–2812 |
| MORINO | 12 | 6.70 | 17.60 | 17.56 | 31.31 ms | 38–2156 |
| UMINO | 12 | 2.20 | 13.71 | 12.74 | 24.66 ms | 100–650 |
| MOTHRA | 20 | 30.82 | 30.85 | 31.19 | 37.55 ms | 2698–3975 |
| GENJINTCH | 12 | 30.43 | 30.43 | 31.12 | 38.67 ms | 2623–3982 |

「执行指令数」是 `dg_instr_count()` 差值，只统计真正执行的指令（HALT 不计），所以它和 ms 不是线性关系；MOTHRA/GENJINTCH 在按键后进入 `CTRL_OSC` 高速模式，30 ms 内能跑 2600–4000 条。P1 家族 1.6 MHz 下 2.4 ms 只对应 22 条指令，是因为注入后几乎立刻被下一次 IPT 中断捕获。

A+C（mask 5）：

| 机型 | 范围 | 备注 |
|---|---|---|
| P1 | 2.00–15.48 ms | 8 次 |
| ANGEL | 4.08–28.98 ms | 8 次 |
| UMINO | 3.08–23.46 ms | 8 次；边沿判定要求先松开 |
| MOTHRA | 21.65–42.81 ms（20 次），另有 1 次 **511.25 ms**（24 次中） | 偶发退回 500 ms 节拍 |

### 3.5 与历史数据的交叉对照

- `PROBE-tombstone-keys.md` 第 271–283 行用 `probe_tomb_holdtime` 测得 P1 5–24 ms、MORINO 5–30 ms、MOTHRA 10–26 ms、GENJINTCH 10–42 ms、UMINO 7–27 ms。本次结果同量级，差异来自相位扫描点数与 boot 时刻不同。
- `PROBE-tap-input.md` 第 313 行记录 MOTHRA 主循环 K0 读间隔「平均 158 条指令，最小 99 条」；158 × 7 ÷ 33125 Hz ≈ 33.4 ms，与本次 30.8 ms 的 4 次去抖窗口一致。
- `PROBE-tombstone-keys.md` 第 289 行建议注入 100 ms；本次实测表明 MOTHRA/GENJINTCH 的 4 次去抖在 30.8 ms 内完成，100 ms 仍有余量，但**如果固件注入窗口短于 30.8 ms，MOTHRA/GENJINTCH 会直接丢键**。

---

## 4. 汇总表（任务要求的七列）

| 机型 | 键扫描来源 | 采样周期 | 去抖要求 | 典型延迟 | 最坏延迟（特殊界面） | 证据 |
|---|---|---|---|---|---|---|
| P1 | IPT 定时器中断 handler `0x016F`（向量 `0x010C`），`0x0176`→`0x017C` 读 K0，写 `M(0x26)` | 17.96 ms | 无（`0x26` 立即写；`0x27` 边沿由 `0x3D/0x3E` 重复触发） | 11.0 ms | 20.7 ms（普通界面）；墓碑状态 5 静态同为 18 ms 节拍（**推测：未在墓碑态实测**） | `dis_P1.txt` 0x010C/0x016F/0x017C；`probe_keypoints` 558 次/10 s；`probe_keyscan` 16 次相位扫描 |
| P1J | 同 P1，读点 `0x017C` | 17.96 ms | 无 | 11.0 ms | 20.7 ms | 实测与 P1 逐项相同 |
| P2 | 读点 `0x1435`（推测同 P1 的 IPT handler；未逐条反汇编） | 17.96 ms | 无（`M(0x26)` 立即写） | 11.0 ms | 17.7 ms | `probe_keypoints` 0x1435 558 次/10 s；`probe_findkey` `26:0->4` |
| ANGEL | IPT handler `0x016B`（向量 `0x010C`），`0x0178` 读 K0，写 `0x26`（`0x0182`） | 27.03 ms | 无 | 15.5 ms | 29.3 ms | `dis_Angel.txt` 0x010C/0x016B/0x0178；370 次/10 s；12 次扫描 |
| MORINO | IPT handler `0x016D`（向量 `0x010C`），`0x017A` 读 K0，写 `0x26`（`0x0186`） | 27.03 ms | 无 | 17.6 ms | **事件 3：546 ms + 采样延迟**（`0x0327`–`0x0332` 每轮 `call 0x0956` 才读一次键值）；普通界面 31.3 ms | `dis_Morino.txt` 0x010C/0x016D/0x017A/0x0327；`HANDOFF-TAP-2026-12-06.md` 第 42–45 行；`KNOCK-MODEL-2026-12-06.md` 第 105 行 |
| MOTHRA | 主循环 `0x0700`→`0x0704` 去抖；K0 中断 `0x0764` 只清 `M(0x14)`；IPT `0x0772` 清 `M(0x12)`（**推测：周期 500 ms**） | 空闲 500.0 ms；按键事件 7.6–7.7 ms × 4 | **连续 4 次一致**（`0x12` 到 4，`0x071F` 写 `M(0x02)`） | 30.8 ms | 511 ms（A+C 24 次中 1 次）；事件界面未测（**推测：仍受 500 ms 节拍约束**） | `dis_Mothra.txt` 0x0106/0x010C/0x0704/0x071A–0x071F/0x0764/0x0772；`probe_keyscan` 20 次；`PROBE-tap-input.md` 第 204–205 行 |
| UMINO | 主循环 `0x0DEA` 采样，`0x0DF0` 读 K0，写 `M(0x1C)`/`M(0x1D)` | 27.03 ms | 无；A+C 用边沿（`0x0DDB`：`M(0x1C)==5 && M(0x1D)!=5`） | 13.7 ms | 24.7 ms | `dis_Umino.txt` 0x0DEA–0x0DF3、0x0DDB；111 次/3 s；12 次扫描 |
| GENJINTCH | 同 MOTHRA（`0x0704` 去抖，`0x0179` IRQ 尾部；K0 `0x0768`、IPT `0x0776`，**推测：500 ms**） | 空闲 500.0 ms；按键事件 7.6 × 4 | **连续 4 次一致** | 30.4 ms | 38.7 ms（普通）；事件界面未测 | `dis_Genjintch.txt` 0x0106/0x010C/0x0704；`probe_keyscan` 12 次 |

---

## 5. 特殊界面

### 5.1 MORINO 事件 3：546 ms

`0x0327` 循环：

```
0327  pset 0xF
0328  call 0F16      ; 倒计时/超时
0329  jp nz, 0333
032A  callz 0018     ; 取键值 A=M(0x26), B=M(0x27)
032B  fan B, 0x6     ; A 或 B
032C  pset 0x03
032D  jp nz, 03CC    ; 命中 -> 捕食者流程
032E  callz 0031
032F  pset 0x05
0330  call 0586      ; 这一轮的主体（含画面/延时，约 546 ms）
0331  callz 0042
0332  jp 0327
```

每轮只在 `0x032A` 读一次键值；`0x0586` 一轮约 546 ms（`HANDOFF-TAP-2026-12-06.md` 第 42–45 行真机实测：15 轮每轮约 546 ms，120 ms 的 B 脉冲会落在两次读取之间，改成 600 ms 才稳定）。

**这是 ROM 固有：事件逻辑每 546 ms 才看一次键值，不是键扫描停了。** 后台 `M(0x26)` 仍按 27 ms 更新，但事件循环不读它。

### 5.2 MOTHRA / GENJINTCH 的空闲 500 ms

空闲时主循环 halt，只有 IPT 每 500 ms 唤醒一次；按键边沿会触发 K0 中断把主循环唤醒，进入 4 轮连续去抖（30.8 ms）。**如果某个界面把 K0 中断关掉（`di`）或主循环不进入连续路径，按键就要等 500 ms 节拍**；A+C 的 511 ms 偶发就是这种情况的实证。

### 5.3 P1 墓碑（状态 5）

`0x0374`–`0x03CF` 的主循环每轮 `0x03A0 callz 0021` 读键，等待 C 的循环 `0x03C9 call 0200; jp z, 03C8` 也是每轮一次。静态节拍与普通界面相同（18 ms），**推测：墓碑界面不会额外变慢；未在墓碑态做动态实测**（`PROBE-tombstone-keys.md` 6.1 记录该状态在模拟器里难以强制复现）。

### 5.4 主机 50Hz 帧循环

固件每 20 ms 按墙钟喂 tick，按键状态在这一刻被写入 core。ROM 采样是游戏时间；如果固件只在一帧里把键按下、下一帧就松开，脉冲宽度 = 20 ms，对 27 ms 采样周期只有 74% 覆盖，对 MOTHRA 的 30.8 ms 去抖窗口只有 65% 覆盖。**建议任何注入脉冲 ≥ 3 帧（60 ms）**，与现有 100 ms/600 ms 口径一致。

---

## 6. ROM 固有 vs 固件可补偿

### 6.1 固件改不了（只能对齐）

| 项 | 数值 | 说明 |
|---|---|---|
| P1 家族 IPT 扫描周期 | 17.96 ms | 中断频率由 ROM 定时器设置决定 |
| 16K 机型主循环/IPTh 周期 | 27.03 ms | 同上 |
| MOTHRA/GENJINTCH 去抖 | 连续 4 次 | `0x071B cp M(X),4` |
| MOTHRA/GENJINTCH 空闲节拍 | 500 ms | IPT handler `0x0772` |
| MORINO 事件 3 读取间隔 | 546 ms | `0x0330 call 0586` |
| UMINO A+C 边沿语义 | 必须先松开 | `0x0DDB` 比较 `M(0x1C)`/`M(0x1D)` |
| 墓碑/事件界面的等待循环 | 各自固定 | 不随固件变化 |

### 6.2 固件可以补偿

1. **脉冲拉长到覆盖一个采样窗口**：普通界面 ≥ 60 ms（3 帧）；MOTHRA/GENJINTCH ≥ 40 ms（覆盖 4 次去抖 30.8 ms + 余量）；事件 3 用 600 ms（已实现）。
2. **提前注入**：在进入事件/动画前把目标键按下，让 ROM 在进入判定点时已经看到稳定键值，而不是等界面到了再按。
3. **事件循环补发**：MORINO 事件 3 每 546 ms 读一次，600 ms 的 B 脉冲能覆盖至少一次读取；若掉帧导致脉冲被截短，需要在下一轮补发。
4. **回读 RAM 确认**：不要盲等固定时间。P1 家族读 `M(0x26)`，MOTHRA/GENJINTCH 读 `M(0x02)`，UMINO 读 `M(0x1C)`；值等于目标 mask 才算生效，否则继续补发。
5. **UMINO 边沿前先松开**：注入 A+C 前保证两键已松开 ≥ 27 ms（一个采样周期），否则 `M(0x1D)` 仍是 5，边沿不成立。`PROBE-tombstone-keys.md` 第 290 行已提出这一点。
6. **主机帧率抖动**：50Hz 帧循环下脉冲按墙钟计时，ROM 按游戏时间采样；如果 SKIP/加速导致 `osc1_div` 变化，同样墙钟脉冲覆盖的游戏时间会变。注入逻辑应按 `dg_osc1_ticks()` 或至少按帧数计时，不要用 `vTaskDelay` 的墙钟毫秒硬等。

### 6.3 对「按键不跟手」的解释优先级

1. MOTHRA/GENJINTCH：4 次去抖 + 空闲 500 ms 节拍 → 30.8 ms 常态、511 ms 偶发。
2. MORINO 事件 3：546 ms 读取间隔 → 短按必丢。
3. ANGEL/MORINO/UMINO：27 ms 采样 → 20 ms 脉冲只有 74% 覆盖率，容易漏。
4. P1 家族：18 ms 采样 → 20 ms 脉冲刚好覆盖，但相位不利时仍可能漏一帧。
5. 主机 50Hz：20 ms 帧粒度本身不是主因，但它决定了固件能产生的最短脉冲。

---

## 7. 工具问题（顺带记录）

`tools/probe/probe_script.c` 与 `probe_watch.c` 的 `run_ms()` 用固定 `32768.0` 换算 tick：

```c
double now = (double)(uint32_t)(dg_osc1_ticks() - t0) * 1000.0 / 32768.0;
```

- 对 1.06 MHz：实际 tick 频率 33125 Hz，误差 1.1%，可忽略。
- 对 1.6 MHz：实际 50000 Hz，`run 1000` 只跑 655 ms 游戏时间，**误差 34%**。
- 两个文件还硬编码 `dg_set_clock_hz(1060000)`，P1/P1J/P2 应传 1600000。

本次新探针全部按 `hz/32` 换算，并在命令行显式传时钟。历史 `probe_tomb_*` 的时间数字对 1.6 MHz 机型同样有 34% 偏差，引用时要注意。

---

## 8. 推测与未证实

以下条目没有动态实测支撑，按项目规则标注「推测」：

1. **推测：P2 的 `0x1435` 位于 IPT 中断 handler 内**，与 P1 `0x017C` 同构。依据是周期完全相同（17.921 ms）与 `M(0x26)` 行为一致，但未逐条反汇编 P2 的中断向量。
2. **推测：P1 墓碑状态 5 的按键延迟与普通界面相同（约 18 ms）**。静态看 `0x03A0 callz 0021` 每轮读键，但墓碑态在模拟器中未能稳定复现（`PROBE-tombstone-keys.md` 6.1），未做动态验证。
3. **推测：MOTHRA 的 511 ms 偶发来自「K0 中断未让主循环进入连续 4 轮」**。实测只看到现象（24 次 A+C 中 1 次 511 ms），未抓到当时的 `M(0x08)`/`M(0x12)` 轨迹。
4. **推测：MOTHRA/GENJINTCH 在事件/动画界面可能完全丢键**。机制上，若 IPT 每 500 ms 清 `M(0x12)` 而主循环在界面里跑不满连续 4 轮，去抖计数永远到不了 4。未在具体事件界面复现。
5. **未证实：真实按键抖动对 MOTHRA/GENJINTCH 去抖的影响**。模拟器注入是干净边沿；真实按键的 1–10 ms 抖动可能让 4 次采样中出现不一致，延迟会比 30.8 ms 更长。
6. **推测：MOTHRA/GENJINTCH 游戏主画面的扫描周期与设时界面相同（空闲 500 ms、按键 30.8 ms）**。本次探针只跑到设时/蛋界面（`M(0x09)=1`、`M(0x0A)=1`），没有孵化或进入游戏主画面；`PROBE-tap-input.md` 第 313 行记录的 18279 次读点（约 45 Hz）来自另一个运行状态，说明游戏中可能更快。\n7. **未证实：MORINO 事件 3 的 546 ms 是否在所有事件分支都成立**。该数字来自 `HANDOFF-TAP-2026-12-06.md` 的真机时间线（15 轮 × 546 ms），静态上 `0x0586` 的具体耗时未逐条指令核算。

---

## 9. 产物与复现

### 9.1 新增文件

| 文件 | 说明 |
|---|---|
| `tools/probe/probe_keypoints.c` / `.exe` | K0 读点直方图（链接插桩 core） |
| `tools/probe/probe_keyscan.c` / `.exe` | 按键延迟相位扫描（当前 core） |
| `tools/probe/probe_findkey.c` / `.exe` | 键值字节 diff 核实 |
| `tools/probe/probe_seqscan.c` / `.exe` | 按键脚本后统计扫描频率（用于确认 MOTHRA 设时界面） |

### 9.2 编译

```powershell
$gcc = "<workstation>\w64devkit\bin\gcc.exe"
$core = "<workspace>\tama-passport\firmware\tama-passport\main\core"
$probe = "<workspace>\tama-passport\tools\probe"

# 读点探针（插桩 core）
& $gcc -O2 -std=c99 -DDG_KEY_TRACE=1 -I <workstation>\tama-probe\probe_core_keys `
  -o "$probe\probe_keypoints.exe" "$probe\probe_keypoints.c" `
  <workstation>\tama-probe\probe_core_keys\digimon_core_keys.c -lm

# 延迟 / 键值探针（当前 core）
& $gcc -O2 -std=c99 -I $core -o "$probe\probe_keyscan.exe" "$probe\probe_keyscan.c" "$core\digimon_core.c" -lm
& $gcc -O2 -std=c99 -I $core -o "$probe\probe_findkey.exe" "$probe\probe_findkey.c" "$core\digimon_core.c" -lm
```

### 9.3 复现命令

```powershell
$r = "<workstation>\Desktop\dsh sth\tama dg roms\tama roms"

# 读点与周期
.\probe_keypoints.exe "$r\TamagotchiP1.bin"     1600000 3000 10000
.\probe_keypoints.exe "$r\TamagotchiMothra.bin" 1060000 3000 10000

# 键值字节
.\probe_findkey.exe "$r\TamagotchiUmino.bin" 1060000 3000 4 800

# 延迟（trials=16 扫 16 个相位）
.\probe_keyscan.exe "$r\TamagotchiP1.bin"     1600000 3000 16 017C 26 4
.\probe_keyscan.exe "$r\TamagotchiMothra.bin" 1060000 3000 20 0704 02 4
.\probe_keyscan.exe "$r\TamagotchiUmino.bin"  1060000 3000 12 0DF0 1C 4
```

---

## 10. 一句话总结

ROM 的键扫描节拍从 18 ms 到 546 ms 不等，MOTHRA/GENJINTCH 还额外要连续 4 次一致；固件唯一能做的是把按键提前、拉长到覆盖采样窗口，并回读 RAM 键值字节确认——扫描周期本身是 ROM 的，改不了。






