# 按键延迟链审计 · tama-passport（2026-12-07）

> 只读审计。未改固件、未编译、未碰串口（COM5 当时正被 PERF 扫频进程占用，本报告引用的
> `docs/shots/perf-audit-2026-12-07.log` 就是那次扫频的输出）。
> 所有行号以当前工作树为准：`digimon_app.c` 5024 行、`digimon_core.c` 3062 行、
> `bsp_button.c` 272 行、`bsp_pins.h` 96 行、`iot_button.c` 749 行。
> 数值分三类：**实测**（有日志/探针记录）、**推算**（由代码常量算出，标注算式）、
> **推测**（无直接证据，只能给区间）。凡没标"实测"的都要按后两类读。

---

## 0. 结论先行

1. **A 键现在不是"慢一帧"，是慢 4 帧多。** 从手指按下到 ROM 的 K0 端口第一次出现低电平：
   典型 **≈87 ms**、最坏 **≈110 ms**。拆开是：BSP 去抖 5–10 ms + 队列等帧 0–20.4 ms +
   40 ms holdback（帧量化后 40–60.8）+ **本帧不跑仿真、要等下一帧** 19.2–20.4 ms。
2. **多出来的那一帧是结构性的、纯浪费。** `dg_task` 先跑 `dg_step()`（`digimon_app.c:4250`）、
   再消费键队列（`:4275`），所以任何键写进 core 之后都要等下一帧的 step 循环才被 ROM 看见。
   这一条对 A/B/C 三键、对菜单、对 `BTN` 命令全部适用，**单独就值 19–20 ms**。
3. **B/C 键** 到 ROM 端口：典型 **≈37 ms**、最坏 **≈51 ms**；再叠加 ROM 自己的采样
   5–42 ms（探针实测，`PROBE-tombstone-keys.md:275-283`）。按下到画面变化典型 **≈70 ms**。
4. **A 按住 150 ms–1.2 s，ROM 只看到一次 150–170 ms 的低脉冲**，而且脉冲宽度与手指按多久无关：
   按 200 ms 是 150 ms，按 1.19 s 还是 150 ms。1.2 s 起才叠 A+C（`:4586-4606`）。
5. **文档/注释里的过期数字有 6 处**（见 §9），其中"菜单长按 3 s""A 键点击 90 ms""1 条指令
   0.077 ms"三处会直接误导改代码的人。
6. **每帧可省约 190–215 µs**（占 busy 的 16–18%），其中 `console_poll()` 一项就占
   142–156 µs（实测 `con=`），三项 `dg_vram()` 拷贝和每帧 512 格 `lcd_sample()` 是小头。
   `vram_hash()` **不是**每帧调用的（题设此条不成立），它只在 A 按下、A+C 期间、注入时调用，
   而且按下时那次是**纯死代码**（写进两个没人读的变量）。
7. **把 A 压到 ≤1 帧只需要三处小改**（搬顺序 + 事件唤醒 + `AC_TAP_US` 40 ms→0），
   预期 A 的端口延迟落到 **5–10.4 ms**，A+C 长按语义完全不动（判定仍在 1.2 s）。
   把 `FRAME_MS` 降到 10 ms **不是必要条件**，而且单独降帧周期对 A 帮助有限（A 的瓶颈是
   holdback 的 40 ms，不是帧长）。

---

## 1. 本次核实结果（题设 vs 代码）

| 题设 | 核实 | 依据 |
|---|---|---|
| 主循环 50 Hz，`FRAME_MS=20` | ✅ | `digimon_app.c:321`、`:4823`；实测帧周期 20.39–20.50 ms（`HANDOVER-2026-12-04-V1.1.4.md:98-105` 的 `gap`） |
| `s_key_q` 在每帧开头消费 | ⚠️ 是"帧首"，但在 `dg_step()` **之后** | `digimon_app.c:4250` vs `:4275` |
| "`dg_pin_handler` 写 K0 端口锁存" | ⚠️ K0 没有锁存寄存器。它写 `port_input[PORT_K0][0/1]` 并置 `IK0` 边沿标志（`DFK0` 参与判定）；ROM 读 `0xF40` 时由 `dg_port_read()` 用 `PDIR/PULLUP/port_input` 现算 | `digimon_core.c:1433-1473`、`:986-994`、`:1027-1043` |
| A 按下不转发，40 ms 后注入 150 ms tap | ✅ | `:249`（`AC_TAP_US 40000`）、`:255`（`A_TAP_PULSE_US 150000`）、`:4565-4571` |
| 长按 1.2 s 触发 A+C | ✅ | `:212`（`AC_HOLD_US 1200000`）、`:4586-4606` |
| OK 按住 1.5 s 开菜单 | ✅（注释与文档写成 3 s，是错的） | `:538`（`MENU_HOLD_US 1500000`）；错处：`:534` 注释、`HANDOFF.md:258` |
| `KEY_MIN_HOLD_US=70000` | ✅ | `:553`、`:4387-4407`、`:4410-4414` |
| ROM 键扫描 27.3 ms（P1 家族） | ✅ 口径成立，实测 5–42 ms | `HANDOFF.md:436`；`PROBE-tombstone-keys.md:275-283` |
| MOTHRA/GENJINTCH 需连续 4 次一致 | ✅ | `PROBE-tombstone-keys.md:32-33`、`:154-160` |
| 某些路径 546 ms 才采一次 | ✅（MORINO 事件 3 等待环） | `HANDOFF-TAP-2026-12-06.md:44` |
| sdkconfig 四个值 | ✅ | `sdkconfig:2001/2002/2008/1283` |
| "每帧无条件 `vram_hash()`" | ❌ 不成立 | `vram_hash()` 调用点只有 `:4358`、`:4617`、`:2463`；`lcd_sample`/`icons_sample` 用的是 `dg_vram()` 不是 hash |
| `console_poll()` 实测 151 µs/帧 | ✅ 142–156 µs | 见 §5 表；今日 `con=148/156/142/148` |

补充两条容易被误判的：

- `BSP_BTN_SHORT_PRESS_MS=180`、`BSP_BTN_LONG_PRESS_MS=500`（`bsp_pins.h:67-68`）**不增加任何延迟**。
  `on_button()` 只认 `PRESS/RELEASE` 两个事件，`CLICK/DOUBLE/LONG` 在 `:1310-1314` 被直接丢掉。
  改这两个值对跟手没有任何影响。
- `iot_button` 的 `DEBOUNCE_TICKS=2` 是"连续 2 次读数与当前状态不同才翻状态"
  （`iot_button.c:124-131`），不是"等 2 个周期才上报"。所以去抖实际是 **5 ms 再加一个采样相位**。

---

## 2. 完整延迟链（一级一行）

约定：t=0 为手指按下；"典型"取均匀分布的中间值；"最坏"取相位最差 + 实测上界。
"可否消除"栏：**可**＝改代码能去掉；**半**＝能压缩但有代价；**否**＝物理/ROM 固有。

| # | 级别 | 典型 | 最坏 | 依据（文件:行） | 可否消除 |
|---|---|---|---|---|---|
| L0 | 手指按下 → ADC 轮到采样（5 ms 轮询相位） | 2.5 ms | 5.0 ms | `bsp_button.c:42-70`；`sdkconfig:2001` | 半（周期改 2 ms，噪声↑） |
| L1 | ADC 单次转换 + 校准到 mV | 30 µs | 60 µs | `bsp_button.c:52-65`；`CONFIG_ADC_BUTTON_SAMPLE_TIMES=1`（`sdkconfig:2008`） | 否 |
| L2 | iot_button 去抖第 2 拍 → `BUTTON_PRESS_DOWN` 回调 | 5.0 ms | 5.0 ms | `iot_button.c:124-141`；`sdkconfig:2002` | 可（=1 拍省 5 ms，抖动风险） |
| L3 | `on_button()` → `xQueueSend(s_key_q)` | 3 µs | 8 µs | `digimon_app.c:1299-1318`（`:1317`） | 否（已最小） |
| L4 | 队列 → 帧首 `xQueueReceive` | 10.2 ms | 20.4 ms | `:4275`、`:4823`；实测 `gap` 20390–20497 µs | 可（事件唤醒） |
| L5 | 帧首 → 写 K0（B/C 直通） | 1 µs | 3 µs | `:4382` → `digimon_core.c:2777-2785` → `:1433-1473` | — |
| L5a | **A 专用**：holdback 到期（40 ms，按帧量化） | 50 ms | 60.8 ms | `:249`、`:4565-4571` | 可（→0，见 §7） |
| L6 | **写完键到"仿真真的跑"之间空等一帧** | 19.2 ms | 20.4 ms | `:4250`（step 在前）vs `:4275`（键在后） | 可（顺序对调） |
| L7 | ROM 采样 K0（含其自身去抖） | 10–27 ms | 42 ms | `HANDOFF.md:436`；`PROBE-tombstone-keys.md:275-283` | 否（ROM 固有） |
| L7a | 特例：MORINO 事件 3 等待环 | — | 546 ms | `HANDOFF-TAP-2026-12-06.md:44` | 否 |
| L8 | ROM 状态机 → 写 VRAM | ≤20 ms | 20 ms | `digimon_core.c:2647-2719`（每帧 655 tick＝20 ms） | 否（已含在 L7 实测里） |
| L9 | `lcd_sample()` 发现变化 | 0（同帧） | 0 | `:4775`、`:1351-1385` | 否 |
| L10 | 拿 LVGL 锁 | 0.05 ms | 10 ms 超时 → 丢帧 +20.4 ms | `:4783-4794`（`bsp_lvgl_lock(10)`） | 半 |
| L11 | LVGL 刷新相位（`LV_DEF_REFR_PERIOD=20`） | 10 ms | 20 ms | `sdkconfig:2082`；`esp_lvgl_port.h:65-72` | 可（10 ms，需同步 LVGL） |
| L12 | 软件渲染脏带 + `swap_bytes` | 2 ms | 3.7 ms | `esp_lvgl_port_disp.c:739-759` | 半 |
| L13 | SPI flush（80 MHz，37.4 KB 满画布） | 0.5 ms | 3.74 ms | `bsp_pins.h:26`；`esp_lvgl_port_disp.c:758` | 否（80 MHz 已到顶） |
| L14 | 面板扫描相位（无 TE 同步） | 8 ms | 16.7 ms | 推测：60 Hz 面板，无撕裂同步 | 否 |

### 2.1 合计（手指按下 → 画面可见）

| 场景 | 典型 | 最坏 |
|---|---|---|
| B / C 键 | **≈72 ms** | **≈133 ms** |
| A 键（短按，≤40 ms 松手） | **≈92 ms** | **≈173 ms** |
| A 键（按住 ≥40 ms，<1.2 s） | **≈122 ms** | **≈194 ms** |
| 菜单内 A/B（不进 ROM） | **≈30 ms** | **≈71 ms** |
| 首次按键唤醒熄屏 | 第一下**不产生动作** | 同左（`:4283-4289` 整只吞掉） |

### 2.2 算式（可复核）

固定段（不含 A 的 holdback、不含手指按住时长）：
`7.5(L0–L2) + 10.2(L4) + 19.2(L6) + 15(L7) + 10(L11) + 2(L12) + 8(L14) ≈ 71.9 ms`

- B/C = 固定段 = **71.9 ms**；最坏 `10 + 20.4 + 20.4 + 42 + 20 + 3.7 + 16.7 = 133.2`
- A 短按 = 固定段 + 手指时长(0–40，均值 20) = **91.9 ms**；最坏 `+40` → `173.2`
- A 按住 = 固定段 + holdback(40–60.8，均值 50) = **121.9 ms**；最坏 `10+20.4+60.8+20.4+42+20+3.7+16.7 = 194`
- 菜单内 = `7.5 + 10.2 + 10(L11，跳过 L7/L12 的 ROM 与画布渲染) + 2 ≈ 30 ms`
- 帧周期取实测 `gap` 中位 20.4 ms（`HANDOVER-2026-12-04-V1.1.4.md:98-105` 八台
  `gap=20379…20497`），不是标称的 20.0 ms。
- **注意**：§0 结论里的 87/110 ms 是"到 ROM 端口写入"，本表是"到画面可见"，别混用。

---

## 3. 逐级拆解（带代码证据）

### L0–L2 BSP 与 iot_button

```
bsp_button.c:42  static uint8_t button_level(button_driver_t *driver)
bsp_button.c:47      if (!s_sample_valid || now - s_sample_time >= 1000)   // 1 ms 缓存
bsp_button.c:52          for (i < CONFIG_ADC_BUTTON_SAMPLE_TIMES)  adc_oneshot_read(...)
bsp_button.c:60      adc_cali_raw_to_voltage(...)
bsp_button.c:68      return 落在 BTN_MV[index] 半开窗口 ? BUTTON_ACTIVE : BUTTON_INACTIVE
```

- 三键共用一个 ADC 通道（`bsp_pins.h:56-61`，GPIO0 / ADC1_CH0），靠分压 0 / 300 / 595 / 3300 mV
  区分（`bsp_pins.h:43-51`、`:72`）。1 ms 缓存让同一拍里三个键只做一次转换。
- 定时器：`esp_timer_start_periodic(..., TICKS_INTERVAL*1000)`（`iot_button.c:628-632`），
  `TICKS_INTERVAL = CONFIG_BUTTON_PERIOD_TIME_MS = 5`（`:95`、`sdkconfig:2001`）。
  回调走 `ESP_TIMER_TASK`（`:693`），即 **esp_timer 任务上下文**（优先级 22），不是 ISR。
- 去抖：`if (read != button_level) { if (++debounce_cnt >= DEBOUNCE_TICKS) 翻转 }`
  （`iot_button.c:124-131`）。第 1 拍只把计数置 1，**第 2 拍（+5 ms）才翻状态**，
  同一拍里 `PRESS_DOWN_CHECK` 立刻发事件（`:135-141`）。
- 结论：物理边沿 → `on_button()` = `(0…5 ms 相位) + 5 ms`。

> 备注：`bsp_button.c:47` 的 1 ms 缓存理论上可让三键读数不同步最多 1 ms，但三键在同一个
> `button_cb()` 里背靠背轮询（`iot_button.c:345-350`），实际差异在 µs 级。

### L3–L6 应用层（这里是浪费集中的地方）

```
digimon_app.c:4823   vTaskDelayUntil(&next, pdMS_TO_TICKS(FRAME_MS));   // 20 ms 固定节拍
digimon_app.c:4250       while (dg_osc1_ticks() < want) dg_step();     // 先跑 655 tick 的仿真
digimon_app.c:4275       while (xQueueReceive(s_key_q, &e, 0)) { ... }  // 再消费键
digimon_app.c:4382               rom_key(e.mask, 1);                   // B/C 在这里才写进 core
```

顺序问题很直接：**这一帧的 ROM 时间已经跑完了，才把键写进端口**。`dg_set_button()` 只改
`port_input` 并置 `IK0`（`digimon_core.c:1447-1463`），没有任何东西会把它"补跑"进本帧，
所以键要等到下一次 `dg_step()`——也就是下一个 20.4 ms 帧——才第一次被 ROM 读到。

如果 L0–L5 发生在帧内 T 时刻，本帧剩余处理约 1.2 ms（实测 `busy≈1162 µs`），则
`L6 ≈ 20.4 − 1.2 = 19.2 ms`。

### L7 ROM 侧采样（为什么是 27.3 ms 而不是 1 ms）

ROM 在 `0xF40` 读 K0（`digimon_core.c:1027-1043`），各机型读点见
`PROBE-tombstone-keys.md:36-37`。探针实测两件事：

- 两次 K0 读之间平均 **158 条指令**、最小 99 条（`PROBE-tap-input.md:313`，
  5,708,053 指令 / 36,144 次读）；
- 从注入到"ROM 的键值字节变成目标值"的延迟：**5–42 ms**，按机型/开机阶段分布
  （`PROBE-tombstone-keys.md:275-283`：P1 9.19–23.83 ms、MOTHRA 9.83–26.34、
  GENJINTCH 10.10–41.78、UMINO 6.84–26.67、MORINO 5.52–30.49）。

两者不矛盾：158 是**执行指令数**，两次读之间夹着成千上万个 `HALT` 步。`dg_step()` 在
`HALT` 时仍然扣时间（`digimon_core.c:2656-2671` + `:2689-2715`），所以 ROM 的"等待"照样
吃掉 ROM 时间；扫描节拍由 ROM 自己的定时器中断决定，实测就是 27.3 ms 量级
（`HANDOFF.md:436`）。**158 条指令 ÷ 27.3 ms 不能反推单指令时间**，那会把 HALT 时间丢掉。

> 顺带纠正 `HANDOFF.md:543` 的"1 条指令 ≈ 0.077 ms"：core 里每步固定 7 个 OSC1 tick
> （`digimon_core.c:2651-2652`、`:2689-2715`，`OSC1_HZ=32768` 见 `digimon_app.c:331`），
> 慢模式 1 步 = 7/32768 = **213.6 µs**，快模式（`IO_CLKCHG`）1 步 = 7/1024 tick = **6.6 µs**。
> 0.077 ms 两头都不对，是旧版 core 的残留。

### L8–L14 显示路径

```
digimon_app.c:4775   lcd_dirty = lcd_sample();        // 扫 16×32=512 格，跟影子比
digimon_app.c:4784   if (bsp_lvgl_lock(10)) { lcd_paint(); ... }
digimon_app.c:1478       lv_obj_invalidate_area(s_canvas, &area);   // 只是标脏，不画
```

`lv_obj_invalidate_area()` 只标脏，不会唤醒 LVGL 任务。LVGL 任务以 5 ms 周期唤醒
（`esp_lvgl_port.h:65-72`），但真正的重绘由 `LV_DEF_REFR_PERIOD=20 ms` 的刷新定时器决定
（`sdkconfig:2082`），所以标脏到开画是 **0–20 ms**。之后是软件渲染 + `swap_bytes`
（`esp_lvgl_port_disp.c:739-759`）与 80 MHz SPI（`bsp_pins.h:26`）；画布满重绘
193×97×2 = 37,442 B → **3.74 ms**，一条 2 格高的脏带（193×12×2 = 4.6 KB）→ **0.46 ms**。

锁失败（10 ms 超时）时 `s_pic_valid=false`（`:4789-4794`），下一帧重来：**+20.4 ms**，
`PERF` 的 `miss` 加一。16 ms 帧周期实验里这个数是 9 次/10 s（`docs/shots/perf-16ms.log:6-12`），
现行 20 ms 下今日扫频 `miss=0`（P2 为 2）。

---

## 4. A / B / C 三键专项

### 4.1 A 键：从手指按下到 ROM 第一次看到 A 低

| 时刻（典型） | 发生什么 | 代码 |
|---|---|---|
| 0 ms | 手指按下 | — |
| 2.5 ms | ADC 采到窗口内的电压 | `bsp_button.c:42-70` |
| 7.5 ms | 第 2 拍去抖通过，`PRESS_DOWN` | `iot_button.c:124-141` |
| 7.5 ms | `on_button()` → 入队 | `digimon_app.c:1317` |
| 17.7 ms | 帧首出队，`s_a_press_us=T0`，`s_a_deferred=true`，**不写端口** | `:4275-4380` |
| 67.7 ms | 下一次帧检查 `now-T0 ≥ 40 ms`，`dg_set_button(4,1)` | `:4565-4571` |
| 86.9 ms | **下一帧**的 `dg_step()` 才让 ROM 读到 A 低 | `:4250` |

- **端口写入：典型 67.7 ms（=7.5+10.2+50），最坏 10+20.4+60.8 = 91.2 ms；加上 L6 后典型 87 ms、最坏 111.6 ms。**
- 再叠 ROM 采样（5–42 ms）才是"ROM 真的读到"：典型 **≈100 ms**、最坏 **≈152 ms**。
- 若在 40 ms 前松手：tap 在松手那一帧注入（`:4396-4400`），端口延迟 ≈ `5–10 + 0–20.4 + 手指时长 + 19.2`。

**为什么 holdback 只能压到 40 ms 而不是 0**：注释（`:244-248`）给的实测理由是 120 ms
"按键发黏"，40 ms 已经能落进一个 ROM 扫描周期。但真正的约束不是"能不能看到"，而是
"长按要不要交给 ROM"——P1 收到按住 A 会进图标选择（`HANDOFF.md:245-251`），所以按下瞬间
就把 A 交给 ROM 等于放弃 chord 语义。**这一点在 §7 的改法里被绕开了：tap 仍然只发一次，
只是把它从"40 ms 后"改成"立刻"。**

### 4.2 A 按住 >150 ms 但 <1.2 s：ROM 到底看到什么

**只有一次脉冲，宽度 150–170 ms，与手指按多久无关。**

```
digimon_app.c:4565  if (s_a_armed && s_a_deferred && !s_a_tapped && now - s_a_press_us >= AC_TAP_US)
digimon_app.c:4568      dg_set_button(4, 1);
digimon_app.c:4570      s_inj_until_us = now + A_TAP_PULSE_US;      // 150 ms
digimon_app.c:4416  if (s_inj_mask && now >= s_inj_until_us) dg_set_button(s_inj_mask, 0);
```

- 起点：按下后 40–60.8 ms（帧量化）。
- 终点：`now + 150 ms`，再由 `:4416` 在帧边界处释放 → 实际低电平 **150–170.4 ms**。
- 手指在 150 ms 之后松手不会缩短它（释放路径 `:4390-4401` 只在 `!s_a_tapped` 时补拍，
  此时 `s_a_tapped` 已为 true）。
- 手指在 1.19 s 松手也一样：ROM 只看到那一次 150 ms 的按下。
- 对 ROM 的意义：150 ms ÷ 27.3 ms ≈ **5–6 个扫描周期**，稳过 P1/MORINO 的"2 次一致"和
  MOTHRA/GENJINTCH 的"4 次一致"去抖（`PROBE-tombstone-keys.md:32-33`、`:318-322`）。
  这也解释了为什么 90 ms 的旧脉冲会偶发漏采（`HANDOFF.md:435-437`）。
- **副作用（现存缺陷）**：150 ms 的宽度是写死的，所以"按住 200 ms"和"按住 1.19 s"在 ROM
  看来完全一样。想区分"轻点/按住"只能靠 1.2 s 的 chord，中间没有第三档。

### 4.3 A 按住 ≥1.2 s：ROM 看到两段

1. 40 ms 起：150–170 ms 的 tap（一次 click，图标会走一格）；
2. 1.2 s 起（`:4586-4606`）：`rom_key(4,0)` 先松 A，`ac_inject(1500)` 立刻
   `dg_set_button(4,0)` + `dg_set_button(5,1)`（`:2459-2460`），A+C 同时按下；
   松开条件是"≥700 ms 且矩阵哈希变了"或 1.5 s 到期（`:4616-4629`）。
3. 物理松手被丢弃（`:4604` `s_key_mask = 0`），避免多一个 A 边沿取消刚打开的设时屏。

> **风险点（现存）**：`ac_inject()` 里 `A 松` 和 `A+C 按` 是**同一帧**完成的，K0 掩码从
> `0x4` 直接变 `0x5`，A 位从未真正回到高电平一个采样周期。对"边沿语义"的 UMINO
> （`PROBE-tombstone-keys.md:290` 明确要求"注入前两键都松开至少一个采样周期"）这是隐患。
> 证据只到静态+对照层面，未在真机复现 → **推测：UMINO 上 A+C 可能偶发不生效**。

### 4.4 B / C 键

| 段 | 典型 | 最坏 | 依据 |
|---|---|---|---|
| 按下 → 端口（`rom_key(2/1,1)`） | 36.9 ms | 50.8 ms | `:4382` |
| 端口 → ROM 读到 | 15 ms | 42 ms | `PROBE-tombstone-keys.md:277-281` |
| 松开（`KEY_MIN_HOLD_US` 兜底） | 70 ms 起 | 70 + 20.4 ms | `:4387-4414` |
| 菜单内（不进 ROM，直接 `menu_key`） | ≈30 ms | ≈71 ms | `:4332-4345`、§2.1 |

`KEY_MIN_HOLD_US=70 ms`（`:553`）的副作用：**两次间隔 <70 ms 的快速点按会被合并成一次长按**
（第一次的释放被推迟到 70 ms，`:4410-4414`）。ROM 那边需要一个"松开沿"才算一次 click，
所以连点丢步是结构性的，不只是节奏问题。

### 4.5 边界情况（都会被用户当成"不跟手"）

1. **熄屏后的第一下被整只吞掉**（`:4283-4289`）：只负责亮屏，`s_wake_mask` 还会把它的
   释放也吞掉（`:4290-4296`）。AUTO OFF 生效后，"按一下没反应、再按一下才动"。
2. **A 连点合并**：第二下 A 在 40 ms 内到达时，`:4568` 会**重写** `s_inj_until_us`，
   脉冲不断开 → ROM 看到一次长按而不是两次 click。快速双击 A 会丢一次。
3. **帧尾抖动**：今日扫频 `gap` 最大 88–94 ms（`perf-audit-2026-12-07.log`），
   落在这段里的按键要多等最多 ~70 ms。成因**推测**：ROM 切换后的首帧全量重绘 / 存档快照。

---

## 5. 可消除的浪费（每帧成本）

实测基线（`docs/shots/perf-audit-2026-12-07.log`，2026-12-07 20:40–20:44，30 s 窗口）：

```
P1     busy=1162 sim=671 con=148 max=68715 over=1 miss=0 paint=244 gap=88002
P1J    busy=1155 sim=631 con=156 max=66418 over=1 miss=0 paint=249 gap=86003
P2     busy=1163 sim=629 con=142 max=34906 over=1 miss=2 paint=287 gap=34926
ANGEL  busy=1200 sim=754 con=148 max=74063 over=1 miss=0 paint= 89 gap=94004
```

即：**每帧 busy ≈ 1.16 ms，其中仿真 0.63–0.75 ms、console 0.14–0.16 ms**，
剩下 ~0.34 ms 才是采样/绘制/音频/记账。

| 项 | 每帧成本 | 依据 | 是否必要 | 建议 |
|---|---|---|---|---|
| `console_poll()` 32 次 `fgetc` | **142–156 µs（实测）** | `:2473-2479`、`:4665`、`:2105-2108`；`PERF con=` | 否（命令要读，但不必盲读 32 次） | 先查 USB-Serial-JTAG RX FIFO 有无数据，有才进循环 → 省 ~135 µs |
| `lcd_sample()` 512 格全扫 | ~40 µs（推算：512×~12 cycle @160 MHz） | `:1351-1372`、`:4775` | 半 | core 增加"VRAM 脏"标志，脏了才扫 |
| `dg_vram()` 每帧 3 次整块拷贝 | 3–6 µs | `:1353`（lcd）、`:3945`（icons）、`:4481`（qbox）；`digimon_core.c:2721-2753`（memcpy 169 B + 8 次端口读） | 否 | 每帧取一次指针传下去 |
| `icons_sample()` 10 次查表 | ~2 µs | `:3939-3955` | 是 | 与上一条合并 |
| `?` 框采样块 | ~1.5 µs | `:4476-4504` | 仅敲击门控需要 | 外面套 `if (s_knock_gate)` |
| `boot_assist_tick()` | ~0.05 µs（未武装时立即返回） | `:2362-2370` | 台架用 | 保留，不用动 |
| `toast_tick()` | ~0.05 µs | `:2446-2449` | 是 | 保留 |
| `vram_hash()` | 2–5 µs **每次 A 按下**，且结果写进死变量 | `:4358-4359`、`:3925-3933`；`s_a_vram_hash`/`s_a_vram_seen` 全文件只有写、没有读 | **不必要** | 删掉变量和这次调用 |
| `s_pf_*` 记账 + ~15 次 `esp_timer_get_time()` | 4–7 µs | `:4809-4822`、`:4233-4779` 多处 | 仅 `PERF` 诊断用 | release 里 `#ifdef` 掉；或每帧只取一次时间戳 |
| 锁竞争 `miss` | 0（今日）/ 每次 +20.4 ms | `:4783-4794`；`perf-16ms.log:6-12` miss=9 | 结构性 | 见 §7 的帧长建议 |
| **结构性空等一帧** | **19.2–20.4 ms** | `:4250` vs `:4275` | 否 | §7 改法 1 |
| 死常量 `AC_INJECT_US` | 0 | `:213`（无引用） | 否 | 删 |

合计可省 CPU：**≈190–215 µs/帧**（busy 的 16–18%），加上 19.2 ms 的结构性空等。

> 这些 CPU 省下来**不会让 A 变快**——A 的瓶颈是 holdback 和帧序，不是算力。
> 它们的真正价值是给"降帧周期 / 更高刷新率"腾预算，以及减少帧尾抖动。

---

## 6. 为什么"降帧周期"不是 A 键的解

| 方案 | A 的端口延迟 | 代价 |
|---|---|---|
| 只把 `FRAME_MS` 20→10 | `5–10 + 0–10.2 + 40–50.4 + 9.6 ≈ 55–80 ms` | 固定开销翻倍（console+采样+音频 ≈ +236 µs/帧 → 占用 1.2%→2.4%）；LVGL 刷新必须同步到 10 ms，否则重现 16 ms 实验的锁 miss（`docs/shots/perf-16ms.log:6-12` 9 次/10 s）；SPI 带宽翻倍（满画布 3.7 MB/s，80 MHz 上限 10 MB/s，够） |
| 只搬顺序（§7 改法 1） | `5–10 + 0–20.4 + 40–60.8 + 0.001 ≈ 45–91 ms` | 零成本 |
| 搬顺序 + 事件唤醒 | `5–10 + 0.1 + 40–60.8 ≈ 45–71 ms` | 需重写等待逻辑 |
| 搬顺序 + 事件唤醒 + `AC_TAP_US=0` | **5–10.4 ms** | 见 §7 风险 |

结论：**不降帧周期也能进 1 帧**，前提是动 `AC_TAP_US`。降帧周期只是把 L4/L6 各减半，
对 A 的 40 ms holdback 无能为力。

---

## 7. 把 A 键压到 ≤1 帧的具体改法

### 改法 1（必做，低风险）：把键处理搬到 `dg_step()` 之前

现状（`:4224-4275`）：

```c
for (;;) {
    pf_t0 = esp_timer_get_time();
    if (s_have_rom) { ... pacing ...; while (...) dg_step(); }   // 4250
    ...
    while (xQueueReceive(s_key_q, &e, 0)) { ... rom_key() ... }   // 4275
```

改成：

```c
for (;;) {
    pf_t0 = esp_timer_get_time();
    /* 1) 先把上一帧攒下的键打进 core —— 本帧的 dg_step() 立刻就能看见 */
    while (xQueueReceive(s_key_q, &e, 0) == pdTRUE) { ... }        // 原 4275-4419
    /* A tap / A+C / OK hold / 菜单重复 / knock / predator 一并提前 */
    ...                                                            // 原 4421-4644
    /* 2) 再跑本帧的 ROM 时间 */
    if (s_have_rom) { ... pacing ...; while (...) dg_step(); }
    ...                                                            // 其余不动
```

- **收益**：−19.2 ms（A/B/C 全部受益）。
- **风险**：低。搬过去的块只读 `esp_timer_get_time()`、RAM/VRAM 和键队列；其中
  `:4617` 的 `vram_hash()` 会早一帧看到 VRAM——A+C 的"落地"判定要求 ≥700 ms，
  早 20 ms 无影响。`:4451` 的 `dg_ram(0x5D)` 同理。
- **注意**：`s_pf_sim_us` 仍要只包住仿真段；`age_tick()`、`console_poll()` 位置随意。

### 改法 2（必做，低风险）：按键到达即唤醒帧循环

```c
static TaskHandle_t s_dg_task;                       // :4980 保存句柄
// on_button():
xQueueSend(s_key_q, &e, 0);
xTaskNotifyGive(s_dg_task);                          // 新增

// dg_task 尾部：把 vTaskDelayUntil 换成"等到 deadline 或被通知"
const TickType_t period = pdMS_TO_TICKS(FRAME_MS);
TickType_t deadline = xTaskGetTickCount() + period;
for (;;) {
    ...
    TickType_t now = xTaskGetTickCount();
    if ((int32_t)(deadline - now) > 0) ulTaskNotifyTake(pdTRUE, deadline - now);
    now = xTaskGetTickCount();
    deadline = ((int32_t)(now - deadline) > (int32_t)period) ? now + period
                                                             : deadline + period;
}
```

- **收益**：L4 从 10.2 ms 均值降到 ~0.1 ms。
- **风险**：中低。要点有三：① 必须保留 `s_pace_frac` 的按墙钟补 tick（`:4233-4257`），
  提前醒来只是"这次少跑几 tick"，不会跑快；② 保留原有的"落后两帧就 resync"保护
  （`:4806-4808`）；③ 连续按键会让帧率短时高于 50 Hz（每次提前醒来多一次固定开销
  ≈0.24 ms，按 10 次/秒算可以忽略）。
- **验证**：`PERF` 的 `gap` 仍应 ≈20.4 ms、`max` 不升、`miss` 不升。

### 改法 3（必做，唯一有语义风险的一条）：`AC_TAP_US 40000 → 0`

- **收益**：−40…−60.8 ms。配合 1+2，A 的端口延迟 **5–10.4 ms**（≤1 帧）。
- **语义变化**：A 的"点击"从"按下 40 ms 后"提前到"按下当帧"。ROM 侧看到的仍是
  **一次 150 ms 的脉冲**，只是早 40 ms；1.2 s 的 chord 路径一行不改。
- **风险**：① 手指误触（<5 ms）现在也会发一次 click——但 BSP 已经要求连续 2 拍去抖
  （≥5 ms），误触本来就过不去；② 若某机型"按下即长按"的判定窗口 <150 ms，会从
  "无动作"变成"一次 click"——目前没有证据表明有这种机型（P1/MORINO 的 click 都是边沿触发，
  `PROBE-tap-input.md:118-136`）。
- **验证**：P1 时钟界面"先 B 再长按 A 1.2 s"，画面应出现 `HH:MM am + SET`
  （`HANDOFF.md:237-251`）；连点 A 3 次应让功能图标前进 3 格且**不合并**。

### 改法 4（可选，补掉 4.2 的副作用）：把 tap 宽度做成可配置

想让"轻点/按住"在 ROM 侧可区分，只能改脉冲宽度：例如 <300 ms 松手给 150 ms，
≥300 ms 且 <1.2 s 给 400 ms（≈15 个扫描周期，足以让 ROM 的按住逻辑启动）。
**风险**：P1 的按住行为就是"进图标选择"，等于把现在的 holdback 目的废掉一半。
只有确认目标机型能接受时才做。
**验证**：改后在宠物界面按住 A 0.8 s，观察图标是否出现"持续高亮/自动前进"（ROM 的按住行为）；
若出现，说明该机型不能用这一档，回退到 150 ms 固定宽度。

### 改法 5（不推荐）：A 按下立即转发 + 长按回滚

按下立刻 `dg_set_button(4,1)`，1.2 s 判定命中后再"松开 → 压 A+C"。
好处是延迟直接归零；坏处是 0–1.2 s 这段 ROM 完全看得到"按住 A"，即 `HANDOFF.md:245-251`
明确要避免的"进图标选择、chord 落在变了样的界面"。**除非改 ROM 或用 C 键替代 chord，
否则不建议。**
**验证**（若仍要试）：时钟界面长按 A 1.25 s，看是否还能出现 `HH:MM am + SET`；
再看宠物界面按住 A 0.8 s，图标是否被 ROM 自己抢走（预期会）。

### 改法 6（不建议）：把 A+C 判定挪到 ROM 侧

ROM 的判定是 `cp A,0x5`（P1 `0x0202`，`PROBE-tombstone-keys.md:46-52`），改 ROM 等于
改游戏本体，且八台机型各有各的地址。硬件侧也不可能：三键共用一个 ADC 分压，
两键同按是并联电阻，落不进任何电压窗口（`bsp_pins.h:43-51`、`:72`）。
**验证**（若真去改 ROM）：用 `probe_tomb_holdtime.exe` 同一套方法测 A+C 的 latch 延迟，
并在八台上跑 `KEY 5 600` 对照；任何一台的行为与固件合成不一致即判失败。

### 最小改动集与预期

| 改动 | 位置 | 省下 | 累计 A 端口延迟 |
|---|---|---|---|
| 现状 | — | — | 64–110 ms（典型 87） |
| 1 搬顺序 | `:4275-4644` → `:4250` 之前 | 19.2 ms | 45–91 ms |
| 2 事件唤醒 | `on_button` + 循环尾部 | 0–10.2 ms | 45–81 ms |
| 3 `AC_TAP_US=0` | `:249` | 40–60.8 ms | **5–10.4 ms** |

---

## 8. 验证方案（不写代码也能做，需等 COM5 空出来）

1. **基线**：`ROMBOOT <slot>` → 等 12 s → `PERF` 清零 → 30 s → `PERF`，记录
   `busy/sim/con/max/gap/over/miss`。
2. **端到端延迟（键盘注入）**：`WATCH 26 600 10`（P1 的键值字节，`PROBE-tombstone-keys.md:30`）
   然后 `BTN A 1`。
   注意 `BTN` 自己是走 `on_button()` 的（`:2827`），但它在 `console_poll()`（`:4665`）里执行，
   而队列消费在 `:4275`，所以**注入本身固定多两帧**；只比较改前/改后的**相对差**，
   不要拿绝对值对表。
   MOTHRA/GENJINTCH 看 `M(0x02)`，UMINO 看 `M(0x1C)`，MORINO 看 `M(0x26)`。
3. **chord 回归**：P1 时钟界面 → 长按 A 1.25 s → 期望 `HH:MM am + SET`；
   日志应出现 `A+C released (... held ≥700 ms ...)`。八台各跑一遍，重点 UMINO（§4.3 风险）。
4. **连点回归**：A 连点 5 次（间隔 120 ms），功能图标应前进 5 格；B 连点 3 次，
   时钟/宠物应切换 3 次（受 `KEY_MIN_HOLD_US` 影响，间隔要 >90 ms）。
5. **帧预算**：改后 `over` 应保持 0、`gap` ≈20.4 ms、`max` 不高于改前；
   `con` 若做了 FIFO 预判应降到 <20 µs。
6. **最硬的证据（需临时插桩，另开一次改动）**：在 `dg_set_button()` 入口和
   `dg_io_get(0xF40)` 首次读到目标位为低的时刻各打一条 `esp_timer_get_time()`，
   一次按键即可得到精确到 µs 的 L0–L7 总和。这是唯一能把"≤1 帧"钉死的办法。

---

## 9. 文档与代码不一致清单（会误导改代码）

| # | 文档/注释 | 代码事实 | 影响 |
|---|---|---|---|
| 1 | `HANDOFF.md:258`"长按 C 3 秒开面板"；`digimon_app.c:534` 注释同 | `MENU_HOLD_US 1500000`（`:538`） | 按 3 s 去测会以为功能坏了 |
| 2 | `HANDOFF.md:247`"松手时补发 90 ms 点击" | 现在 40 ms 后注入、150 ms 宽（`:249`、`:255`） | 会按旧值评估 |
| 3 | `HANDOFF.md:543`"1 条指令 ≈ 0.077 ms" | 慢模式 213.6 µs/步、快模式 6.6 µs/步 | 所有时间估算会错 3–12 倍 |
| 4 | 题设/口头"每帧无条件 `vram_hash()`" | 只有 A 按下/A+C 期间调用，且按下那次是死代码 | 优化错方向 |
| 5 | `digimon_app.c:4582-4585` 注释"两个门控已恢复" | 实际 `a_held` 只看时间（`:4586`），`s_a_vram_hash` 无人读 | 以为有画面门控 |
| 6 | `digimon_app.c:222` 注释提到 `AC_FORCE_US` 已删 | 同族的 `AC_INJECT_US`（`:213`）也是死常量 | 噪声 |

---

## 10. 未证实项（明确标注）

1. **推测**：ADC 单次转换 + 校准 30–60 µs。没有仪器实测，取 C3 oneshot + curve-fitting 的经验值。
2. **推测**：`lcd_sample()` 512 格 ≈40 µs（按 512×12 cycle @160 MHz 估）。
3. **推测**：`fill_audio()` 320 采样 ≈30–50 µs/帧。
4. **推测**：今日 `max=68–74 ms`、`gap=88–94 ms` 的尖峰来自 ROM 切换后的首帧全量重绘
   或存档快照（`save_snapshot` 约 30 µs，但 `dg_state_save` 的 memcpy 未单独计时）。
5. **推测**：面板无 TE 同步带来的 0–16.7 ms 扫描相位。
6. **推测**：UMINO 的 A+C 可能因"A 位从未真正回到高电平"而偶发失败（§4.3），未在真机复现。
7. **未做**：任何编译、烧写、串口交互；未修改固件源码。

---

## 附录：关键代码摘录

```c
/* digimon_app.c:321-332 */
#define FRAME_MS        20      /* 50 fps. 16 ms was tried (2026-11-11) and measured worse */
#define OSC1_HZ         32768
#define TICKS_PER_FRAME (OSC1_HZ * FRAME_MS / 1000)      /* 655 */

/* digimon_app.c:212-255 */
#define AC_HOLD_US     1200000
#define AC_MIN_HOLD_US 700000
#define AC_TAP_US      (40000)
#define A_TAP_PULSE_US (150000)

/* digimon_app.c:538 / :553 */
#define MENU_HOLD_US    1500000
#define KEY_MIN_HOLD_US 70000

/* digimon_app.c:4565-4571 —— A 的 40 ms holdback 到期 */
if (s_a_armed && s_a_deferred && !s_a_tapped &&
    (esp_timer_get_time() - s_a_press_us) >= AC_TAP_US) {
    s_a_tapped = true;
    dg_set_button(4, 1);
    s_inj_mask = 4;
    s_inj_until_us = esp_timer_get_time() + A_TAP_PULSE_US;
}

/* digimon_app.c:4586-4606 —— 1.2 s 的 chord */
const bool a_held = s_a_armed && (esp_timer_get_time() - s_a_press_us) >= AC_HOLD_US;
if (a_held && !s_menu_open && !s_screen_off && s_have_rom) {
    s_a_armed = false; s_a_deferred = false; s_a_holdback = false; s_a_tapped = false;
    rom_key(4, 0);
    s_key_mask = 0;
    ac_inject(AC_UI_MS);          /* 1500 ms，或 ≥700 ms 且画面变了就松 */
}

/* digimon_core.c:2777-2785 —— 端口写入（不涉及 PLATCH） */
void dg_set_button(uint8_t mask, int pressed) {
    dg_pin_handler(&g_cpu, PORT_K0, mask, pressed ? 0 : -1);
}
/* digimon_core.c:1447-1463 —— 只有这里会置 IK0（边沿中断） */
prev_state = dg_port_read(c, port) & mask;
... port_input[port][level] |= mask;
if (port == PORT_K0) {
    new_state = dg_port_read(c, PORT_K0) & mask;
    if ((prev_state & c->EIK0) != (new_state & c->EIK0)) {
        if ((c->DFK0 & mask) != new_state) c->IK0 |= IO_IK0;
    }
}
```
