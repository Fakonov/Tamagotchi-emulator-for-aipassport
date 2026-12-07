# tama-passport 综合审计：运行效率 / 电池续航 / 冗余 / 按键不跟手

日期：2026-12-07
对象：`<workspace>\tama-passport`（V1.2.5 审计 → V1.2.6 落地）
方法：四路并行审计（输入链路 / 电源性能 / 八台 ROM 键扫描 / 冗余死代码）
+ 真机测量（COM5，八槽 PERF、逐槽按键采样、LAT 探针）+ 代码修改与回归。

分报告（证据原文）：

| 报告 | 内容 |
|---|---|
| `docs/AUDIT-2026-12-07-INPUT-LATENCY.md` | 按键延迟链逐级拆解、每帧开销 |
| `docs/AUDIT-2026-12-07-POWER-PERF.md` | 电流预算、PM/DFS、HALT 空转、优化排序 |
| `docs/AUDIT-2026-12-07-ROM-KEYSCAN.md` | 八台 ROM 键扫描周期/去抖/事件窗口 |
| `docs/AUDIT-2026-12-07-DEADCODE.md` | 符号表级死代码、LVGL 裁剪、低风险清单 |

---

## 0. 一句话结论

**模拟器本身不慢（每帧只花 0.7–0.8 ms，占 20 ms 预算的 4%）。**

“按键不跟手”是三件事叠出来的：
1. 按键队列在 `dg_step()` **之后**消费，写完 K0 还要等下一帧才被 ROM 看到（+20 ms）；
2. A 键按下被**故意扣留** 40 ms 才注入（+40–60 ms）；
3. 每台 ROM 自己的键扫描/去抖不同（MOTHRA、GENJINTCH 最慢，+15–20 ms；MORINO 事件 3 有 546 ms 死窗口）。

**电池不是算力问题，是“CPU 从不停”**：一帧 21 ms 里只有 1 ms 在干活，其余时间 160 MHz 空转，
`CONFIG_PM_ENABLE` 没开，息屏也只关背光。

本轮已落地 7 项改动（V1.2.6，已刷 COM5），实测：

| 指标 | V1.2.5 | V1.2.6 | 变化 |
|---|---|---|---|
| busy（每帧 CPU 时间） | 1196 µs | 978 µs | **−18%** |
| con（串口轮询） | 122 µs | 65 µs | **−47%** |
| sim（模拟器） | 790 µs | 713 µs | −10% |
| 固件侧按键延迟 A | 40–60 ms（holdback+排队） | **1.1 ms**（avg，max 3.5 ms） | **−98%** |
| 固件侧按键延迟 B / C | 10–20 ms（等帧） | **0.6 ms** / **0.6 ms** | −95% |
| 帧率 | 49 Hz | 49 Hz | 不变 |

---

## 1. 运行效率：钱花在哪，能省多少

### 1.1 实测基线

八槽 30–45 s 干净窗口（ROMBOOT → 冷却 10–12 s → `PERF` 清零 → 窗口 → `PERF`）：

| 槽 | 机型 | busy µs/帧 | sim µs | con µs | max µs | over | miss |
|---|---|---|---|---|---|---|---|
| 0 | P1 | 1162 | 671 | 148 | 68715* | 1 | 0 |
| 3 | ANGEL | 1196 | 790 | 122 | 5011 | 0 | 0 |

\* 切槽后的第一帧（整幅重建 + 皮肤），稳态窗口内 `max` 5 ms 以内。

`busy` 的构成（ANGEL）：模拟器 790 + 串口轮询 122 + 显示/图标/音频/按键约 250 + 统计开销。

### 1.2 已落地

| 改动 | 位置 | 实测收益 |
|---|---|---|
| 按键队列在 `dg_step()` 之前消费 | `dg_task` 循环开头 | 每键少等 1 帧（20 ms） |
| `xTaskNotifyGive()` 唤醒帧任务 | `on_button()` + 循环尾 | 按键 0–20 ms 等待 → <1 ms |
| `AC_TAP_US` 40 ms → 0 | `digimon_app.c` 常量 | A 键少 40–60 ms |
| `console_poll()` 空闲降频（有数据仍满速） | 帧循环 | con 122 → 65 µs/帧 |
| `lcd_sample()` 169 B `memcmp` 快路径 | `lcd_sample()` | 98% 的帧跳过 512 格扫描 |
| 删 qbox 死块 + 3 个死变量 | `digimon_app.c` | 每帧 1 次 `dg_vram()`（169 B）+ 2 次 `dg_ram()` |
| 息屏降频 80 MHz，唤醒回 160 MHz | `screen_set()` | 息屏 CPU 功耗约减半（推算） |

### 1.3 还没做（按收益排序）

| 项 | 收益 | 风险 | 依据 |
|---|---|---|---|
| **HALT 快进**：ROM 在 HALT 时一次跳过整段 tick，而不是每 7 tick 调一次 `dg_step()` | busy 1.0 → 0.5 ms | 中高：中断时序、tap 宽度按 tick 计 | power-perf §6 |
| **console_poll 改用非阻塞底层读**（绕开 `fgetc` 的 VFS 开销） | 再省 ~50 µs/帧 | 中：与 VFS 缓冲混用会丢字节 | deadcode §3.1 |
| **LVGL 只编译用到的 widget** | flash −32 KB，编译时间 −30% | 低（界面只用 canvas/image/label/obj） | deadcode §6 |
| **删源码级死文件**：`digimon_icons.h`(199 KB)、`ui_pixel*.c`、`tamago_menu_font_14.c`(102 KB) | flash 0（链接器早删了），源码 −300 KB、grep 干净 | 低 | deadcode §7 |

---

## 2. 电池续航：现在的电都去哪了

### 2.1 电流预算（power-perf 推算，500 mAh 电芯）

| 项 | 亮屏 | 熄屏（现状 V1.2.5） | 说明 |
|---|---|---|---|
| CPU 160 MHz 常开 | 23 mA | 23 mA | 94% 时间在 idle，但频率不降 |
| 背光 100% | 15 mA | 0 | PWM 5000 Hz |
| 面板 | 2 mA | 2 mA | 面板仍供电 |
| ES8311 codec + I2S DMA | 2.5 mA | 2.5 mA | 静音也每帧写 320 采样 |
| 功放 | 3 mA | 3 mA | |
| 其他 | 0.15 mA | 0.15 mA | |
| **合计** | **≈45.7 mA** | **≈30.7 mA** | 日耗约 858 mAh（14 h 一充） |

对照历史实测（digimon 同板，round 119）：**息屏 + 80 MHz + 停渲染 + 挂 codec = 18.8 mA，
推算待机 26 h**。tama 现在熄屏只关背光，等于几乎不省电。

### 2.2 已落地

- **息屏降频 80 MHz**（`screen_set()`）：CPU 23 mA → 约 11.5 mA（推算）。
- 息屏时跳过 `fill_audio()` 的波形计算（I2S 仍写静音块，功耗不变）。

### 2.3 建议下一步（按性价比）

1. **息屏调 `bsp_audio_sleep()`**（BSP 已有、有单元测试、主程序 0 调用）：
   −5.5 mA，且是以后开 light sleep 的前置条件。风险：唤醒 20–60 ms 有 pop，敲击检测在息屏时失效
   （本来也不该工作）。需要真机听一次。
2. **开 `CONFIG_PM_ENABLE` + DFS（160↔80）+ tickless idle**：
   亮屏 −25~38%，熄屏 −82%（power-perf §5）。风险高：I2S 连续 DMA 会阻塞 light sleep、
   USB-Serial-JTAG 在 light sleep 下断链、5 ms LVGL 定时器与 5 s WDT 约束。
   建议先只开 DFS（不 sleep），验证 USB 与 I2S 不受影响。
3. **默认自动关屏**：现在默认 `NEVER`。改 60 s 能把日耗从 858 mAh 压到 ~350 mAh（2.4× 续航），
   代价是看宠物要按键唤醒。**这是产品决策，本轮没动默认值。**
4. **亮度默认 100% → 70%**：背光 15 mA → 10.5 mA，肉眼几乎无差。

---

## 3. 冗余清理

### 3.1 已删（本轮）

| 项 | 证据 | 收益 |
|---|---|---|
| qbox 采样块（`s_qbox_hist`、`ev3_wait`） | 只写不读，`(void)ev3_wait` | 2–3 µs/帧 + 1 次 `dg_vram()` |
| `s_ev3_guard_until_us` / `s_ev3_reopen_us` / `s_knock_settle_us` | 全文件引用数 = 1（只有声明） | 0（源码干净） |

### 3.2 待删（不影响帧率，只影响源码与 flash）

- `main/core/digimon_icons.h`（199 KB，16 个 sprite）：`nm` 无符号，链接器早已丢弃；
  唯一引用链是死函数 `render_icons()`。
- `main/ui_pixel.c` / `ui_pixel_math.c`：不在 CMakeLists，只有 tests 引用。
- `assets/fonts/tamago_menu_font_14.c`（102 KB）：未进任何 CMakeLists。
- `render_icons` / `ICON_SEG` / `blit_slot` 等约 90 行死代码。

### 3.3 必须保留（别手痒）

`tama_icons.h` 八套图标、`tama_segmaps.h` 六张段表、knock 链路、save/age/NVS —— 全部有活引用，
`nm` 可证（deadcode §2 C 组）。

---

## 4. 按键不跟手：逐游戏排查

### 4.1 延迟链（改前 → 改后）

```
手指按下
  → ADC 轮询相位 + 去抖            2.5–7.5 ms   （不变）
  → 队列 → 帧边界                   0–20.4 ms   → <1 ms（notify 唤醒）
  → 键写入 K0
  → 等下一帧 dg_step() 才被 ROM 读  19.2–20.4 ms → 0（块已前置）
  → A 键 holdback                   40–60.8 ms  → 0（AC_TAP_US=0）
  → ROM 自身键扫描                   14–38 ms    （ROM 固有，改不了）
  → VRAM → lcd_sample → LVGL → SPI  0–40 ms     （不变）
```

改前 A 键到 ROM 端口 **≈87–112 ms**，到画面 **≈130–150 ms**；
改后 A 键到端口 **≈1 ms + ROM 采样**，到画面 **≈30–60 ms**。

### 4.2 八台 ROM 的差异（rom-keyscan 实测 + 真机对照）

> 修正：rom-keyscan 报告把 `osc1_div = clock_hz/32` 当成了 tick 频率，按 `hz/32` 换算 ms，
> 对 P1 家族（1.6 MHz）差 34%。core 的 tick 率恒为 **32768 Hz**
> （`osc1_div/1024` 个 CPU 周期 = 1 tick，与 `clock_hz` 无关；`HANDOFF.md` 的
> “121.46 s / 3,980,006 ticks = 32767.8 Hz” 实测可证）。
> 下表的 ms 已按 32768 Hz 重算。

| 槽 | 机型 | 键值字节 | 扫描来源 | 扫描周期 | 去抖 | ROM 侧延迟 | 真机 KEY→RAM* |
|---|---|---|---|---|---|---|---|
| 0 | P1 | `M(0x26)` | IPT 中断 `0x017C` 读 K0 | 27.4 ms | 无 | 17–32 ms | 61.5 ms |
| 1 | P1J | `M(0x26)` | 同上 | 27.4 ms | 无 | 17–32 ms | 36.5 ms |
| 2 | P2 | `M(0x26)` | 同上（`0x1435`） | 27.4 ms | 无 | 17–32 ms | 45.0 ms |
| 3 | ANGEL | `M(0x26)` | IPT `0x0178` | 27.3 ms | 无 | 16–30 ms | 38.0 ms |
| 4 | MORINO | `M(0x26)` | IPT `0x017A` | 27.3 ms | 无 | 18–31 ms；**事件 3 = 546 ms** | 47.0 ms |
| 5 | MOTHRA | `M(0x02)` | 主循环 `0x0704` | 空闲 505 ms；按键中断后 7.7 ms × 4 | **连续 4 次一致** | 31–38 ms；A+C 偶发 511 ms | **81.0 ms** |
| 6 | UMINO | `M(0x1C)` | 主循环 `0x0DF0` | 27.3 ms | 无（A+C 用边沿） | 14–25 ms | 57.5 ms |
| 7 | GENJINTCH | `M(0x02)` | 主循环 `0x0704` | 同 MOTHRA | **连续 4 次一致** | 31–39 ms | **65.5 ms** |

\* 真机 `KEY 4 400` → `WATCH` 首非零，含串口命令解析与 20 ms 采样粒度，两次平均。

**结论：**

- **P1/P1J/P2/ANGEL**：ROM 采样最快（27 ms 周期，无去抖），主要痛点本来是固件的 40 ms holdback + 一帧排队 —— 已修。
- **MORINO**：平时跟 P1 一样快，但**事件 3（捕食者）等待循环每 546 ms 才读一次键**，
  这个界面里短于 546 ms 的按键脉冲必丢。固件已把事件 3 的 B 脉冲拉到 600 ms，属于正确补偿。
- **UMINO**：A+C 是**边沿判定**（`M(0x1C)==5 && M(0x1D)!=5`），注入前两键必须先松开 ≥27 ms。
  当前 `ac_inject()` 从 `0x4` 直接改 `0x5`，A 位没有真正回到高电平一个采样周期 ——
  静态与对照层面可能偶发失效，真机未复现（input-audit §7 隐患条）。
- **MOTHRA / GENJINTCH**：两处慢的叠加 —— 4 次一致去抖（+30 ms）与空闲 500 ms 节拍
  （A+C 偶发要等 511 ms，24 次里 1 次）。这两个型号的“不跟手”有一半是 ROM 固有的，
  固件只能靠“按下即注入 + 保持到松手”把可见延迟压到下限。

### 4.3 本轮为跟手做的修改

1. 按键块整体前置到 `dg_step()` 之前。
2. `AC_TAP_US 40000 → 0`。
3. `on_button()` → `xTaskNotifyGive()`，主循环 `ulTaskNotifyTake()`。
4. 新增 `LAT` 命令用于回归：`BTN A 1` / `LAT` 读固件侧延迟。

**实测（V1.2.6，6 次）**：

| 键 | avg | max |
|---|---|---|
| A | 1099 µs | 3544 µs |
| B | 612 µs | 671 µs |
| C | 597 µs | 625 µs |

**回归**：长按 A 1.5 s → `A+C injected (1500 ms)`，松开后按画面变化提前释放（held 719 ms）；
长按 OK 1.7 s → `menu open`；`GATE` 状态无异常。

### 4.4 还能再压的部分

- **ROM 侧 27 ms 采样改不了**，但可以把注入做成“按住直到松手”，让 ROM 在任何采样相位都能读到
  （当前 A 的 tap 是 150 ms 定宽脉冲；MOTHRA 的空闲 500 ms 节拍下，A+C 仍需 511 ms）。
- **UMINO 的 A+C**：注入前强制 A、C 各松一个采样周期（27 ms）。
- **事件 3（MORINO）**：保持 600 ms B 脉冲，不要缩短。

---

## 5. 验证方法与数据文件

| 内容 | 文件 |
|---|---|
| 八槽按键采样原始日志 | `docs/shots/keysweep-slot{0..7}-*.log` |
| 汇总表 | `docs/shots/keysweep-summary.md` |
| 改前 PERF（ANGEL 45 s） | `docs/shots/audit-steady-angel.log` |
| 改后 PERF（ANGEL 30/45 s） | 本报告 §0 表；串口日志见 `perf-after-*.log` |
| 四份分报告 | 见文首表格 |

工具（本工作区 `tools/`，可重复跑）：

- `audit_probe.ps1`：常驻串口，`-Mode steady|sweep|keylat`，切槽/清零/窗口/采样一条龙。
- `audit_keysweep.ps1`：八槽按键延迟批量。
- `lat_test.ps1`：`BTN` + `LAT` 测固件侧延迟。

---

## 6. 遗留与建议

1. **息屏路径未真机验证**：菜单 AUTO 值本轮没改成功（`GATE off=0`），80 MHz 降频只做了编译与代码审查。
   下次上机先设 AUTO 30 s，确认 `screen off (cpu 80 MHz)` 日志、USB 控制台与 I2S 不断。
2. **codec sleep**（`bsp_audio_sleep()`）未接：收益 −5.5 mA，需听一次唤醒 pop。
3. **PM/DFS/tickless** 未开：收益最大但风险最高，建议单独一轮做，先 DFS 后 light sleep。
4. **默认 AUTO OFF** 与**默认亮度**是产品决策，本轮没改。
5. **MOTHRA/GENJINTCH 的 A+C 偶发 511 ms**：如果要做“跟手到底”，需要把 A+C 注入改成
   “保持到 ROM 确认”（回读 `M(0x26)/M(0x02)`），而不是定宽脉冲。
6. 文档过期数字已由 input-audit §9 列出（菜单长按 3 s 实为 1.5 s、A 点击 90 ms 实为 40 ms 等），
   下次改代码顺手清。

---

## 7. 交付物

| 类型 | 路径 | 大小 |
|---|---|---|
| 固件 | `<workspace>\tama-passport\dist\tama-passport1.2.6.bin` | 909,600 B（SHA256 `263B02D0…316E3F`） |
| 源码 | `<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c` | 已改（见 §1.2 / §4.3） |
| 报告 | `<workspace>\tama-passport\docs\AUDIT-2026-12-07-PERF-POWER-INPUT.md` | 本文件 |
| 分报告 | 同目录四份 `AUDIT-2026-12-07-*.md` | 33–42 KB 各 |
| 工具 | `tools\audit_probe.ps1`、`audit_keysweep.ps1`、`lat_test.ps1` | 新增 |

