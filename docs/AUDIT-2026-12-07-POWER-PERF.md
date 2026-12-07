# tama-passport 功耗与运行效率审计

- **设备**：FoloToy AI Passport，ESP32-C3（单核 RV32，160 MHz），320×240 ST7789（SPI 80 MHz），ES8311 codec（全双工 I2S）+ 模拟麦，CW2017 电量计，三键 ADC 分压，500 mAh 电芯（`bsp_battery.c:26` 的 profile 注明 Wanli 500 mAh）
- **固件**：`firmware/tama-passport`，version.txt = **1.2.5**，app 镜像 909,152 B（2026-12-07 20:31 构建）
- **审计日期**：2026-12-07
- **审计方式**：只读。未改一行源码，未编译，未接串口（COM5 全程未动）。所有结论来自：源码静态阅读 + `build/FoloToy-AI-Passport.map` + 仓库内历史真机日志 + 本次 PERF 数据
- **本次实测数据**：2026-12-07 20:39，ANGEL 槽，24441 帧
  `PERF frames=24441 total=21227 busy=1227 max=64011 over=6 sim=791 con=151 miss=11 paint=457 gap=84000 saves=2 saveavg=21563`（µs）

## 证据等级标记

| 标记 | 含义 |
|---|---|
| **【实测】** | 真机日志 / PERF 输出 / 构建产物里的真实数字 |
| **【代码】** | 读源码可 100% 确定的事实（含行号） |
| **【规格】** | 芯片/器件规格书的典型值，**本机未实测** |
| **【推算】** | 由【实测】+【代码】+【规格】推导出的数 |
| **【推测】** | 有代码依据但未验证的机理假设，文中会写验证方法 |

---

## 0. 一句话结论

**这台机器不是"CPU 忙不过来"，而是"CPU 从来没有停过"。**

一帧 21.2 ms 里只有 **1.23 ms** 在干活（5.8%），其余 94% 的时间 CPU 以 160 MHz 空转——因为 `CONFIG_PM_ENABLE` 没开，既没有 DFS，也没有 tickless idle，更没有 light sleep。所以真正决定续航的是三个模拟量：**背光 ≈ 15 mA、CPU 常驻 160 MHz ≈ 23 mA、codec + 功放常开 ≈ 5.5 mA**，总 46 mA 量级。CPU 侧的微优化（少扫 512 格、少调十几次 `esp_timer_get_time`）对 mAh 的贡献几乎为零，**只有把它们换成"能睡下去"才有意义**。

按 8 h 亮屏 + 16 h 熄屏的日常用法估算：现状约 **858 mAh/天**（≈14 h 一充，一天得充快两次）；落地 P0 两项后压到 **≈302–347 mAh/天**（1.4–1.7 天一充），**续航 ×2.5–2.8**。收益里约 84% 来自"让 CPU 真的睡下去"，16% 来自"熄屏关音频"——而**后者是前者的前置条件**：I2S 只要还在连续 DMA，light sleep 就进不去。

---

## 1. 一帧到底花了多少：实测拆账

`total=21227 µs` 是帧间隔真实值（不是 20000：`vTaskDelayUntil` 的唤醒延迟 + 偶发超时造成的平均漂移）。

| 区段 | µs/帧 | 占 21.2 ms | 占 busy | 依据 |
|---|---:|---:|---:|---|
| **模拟器** `dg_step` 循环 + `age_tick` | 791 | 3.73% | 64.5% | 【实测】sim |
| **控制台轮询** `console_poll` | 151 | 0.71% | 12.3% | 【实测】con |
| **其余固件工作**（lcd_sample、icons_sample、fill_audio、battery、按键队列、PERF 记账） | 285 | 1.34% | 23.2% | 【推算】busy − sim − con |
| **空闲**（`vTaskDelayUntil` 等到下一帧） | 20 000 | 94.2% | — | 【推算】 |
| 合计 | 21 227 | 100% | — | 【实测】 |

折算到一小时：`3600 / 21.227 ms ≈ 169 600 帧`，其中干活 **208 s**、空转 **3 392 s**。

超时统计：`over=6`（0.025% 的帧超过 20 ms）、`max=64011 µs`（单帧 64 ms）、`gap=84000 µs`（帧间隔峰值 84 ms）、`miss=11`（LVGL 锁抢不到的次数）、`paint=457`（1.87% 的帧真的重画了点阵）。

**这些"长尾"是后文两节的钥匙**：64 ms 的单帧和 84 ms 的帧间隔，一个来自 USB 控制台写阻塞（单次上限 50 ms），一个来自 NVS 提交（实测 21.6 ms），二者叠加就够解释 84 ms。

---

## 2. 现状电流预算表

电芯 500 mAh（`bsp_battery.c:26`）。电压域 3.3 V（LDO），下表按电池端电流计。

| 项目 | 状态 | 电流 (mA) | 证据等级 | 说明 |
|---|---|---:|---|---|
| CPU + Flash XIP | 160 MHz，**100% 时间在 Active 域** | **23** | 【规格】 | ESP32-C3 典型值：CPU 160 MHz、外设关闭 23 mA、RTC 外设全开 28 mA（[ESP32-C3 Book 12.2.4](https://espressif.github.io/esp32-c3-book-en/chapter_12/12.2/12.2.4.html)、[ESP 低功耗入门](https://docs.espressif.com/projects/esp-techpedia/zh_CN/latest/esp-friends/advanced-development/performance/lowpower/lowpower-fundamental.html)）。WiFi/BT 未初始化，射频不耗电 |
| 背光（LEDC 5 kHz 10 bit，100%） | 常开 | **15**（区间 8–30） | 【规格】+【推测】 | 本表最大不确定项，见 §11.2 |
| ST7789 面板逻辑 | 常开（DISPON，未 Sleep In） | **2** | 【规格】 | 熄屏只关背光，面板仍在刷新（`screen_set` 只动 LEDC） |
| ES8311 codec（ADC+DAC，MCLK 4.096 MHz） | **常开**，从开机到断电 | **2.5** | 【规格】 | `bsp_audio_set_format()` 只开一次（`digimon_app.c:4966`） |
| 功放 PA | **常开**（`BSP_I2S_PA_CTRL = -1`，`bsp_pins.h:96`） | **3** | 【推测】 | 板上未接 PA 使能脚，硬件层面无法软件关断 |
| CW2017 电量计 | 常开（active 模式） | **0.05** | 【规格】 | 库仑计，`cw_enter_active()` 一直开着 |
| LDO 静态 + 杂项 | — | **0.1** | 【推测】 | |
| **合计（亮屏、空闲）** | | **≈ 45.7 → 46** | 【推算】 | 500 mAh ÷ 46 mA ≈ **10.9 h** |
| **合计（熄屏，现状）** | 只关背光 | **≈ 30.7** | 【推算】 | ≈ **16.3 h**；熄屏几乎不省电 |

**关键观察**：现状"熄屏"只省掉背光的 15 mA（−33%），CPU（23 mA）和音频（5.5 mA）照旧全速跑——因为 `screen_set()`（`digimon_app.c:1788`）只做了一件事：`bsp_display_backlight(0)`。

---

## 3. 专项一：空闲功耗结构（无 PM / 无 DFS / 无 tickless）

### 3.1 配置事实

| 项 | 值 | 位置 |
|---|---|---|
| `CONFIG_PM_ENABLE` | **未设置** | `sdkconfig:1043`（`# CONFIG_PM_ENABLE is not set`） |
| `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ` | 160 | `sdkconfig:1073` |
| `CONFIG_FREERTOS_HZ` | 1000（1 ms tick） | `sdkconfig:1283` |
| `esp_pm_configure()` 调用 | **全仓库 0 处** | 全树 grep 无命中 |
| tickless idle | 随 PM 一起才启用，故**关闭** | — |
| `CONFIG_FREERTOS_USE_TICKLESS_IDLE` | 未设置 | `sdkconfig` 无该项 |

后果链：**没有 tickless → idle 任务每 1 ms 被 tick 唤醒一次（1000 次/秒）→ 没有 light sleep → 芯片永远停在 Active 电源域**。即使 RISC-V 端口在空转时执行 `wfi`，那也只是关 CPU 时钟门控，Flash、APB、I2S、codec 全部照跑，电流与满速运行同量级。

### 3.2 "模拟器每帧占用 vs 空转"

| 机器状态 | 每帧 tick | 每帧 `dg_step` 调用 | 其中真执行指令 | 空转占比 | 出处 |
|---|---:|---:|---:|---:|---|
| P1（1.6 MHz 时基，常驻快速模式） | 655 | ≈ 3 030 | ≈ 116 | **96.2%** | 【实测】5785 instr/s ÷ 50（PROBE-audio.md:136） |
| MORINO（快速/慢速来回切） | 655 | 2 000–3 030 | ≈ 122 | **≥ 88%** | 【实测】日志 60 000→60 250 帧，`instr` 差 30 681 |
| ANGEL（1.06 MHz，来回切） | 655 | 2 000–3 030 | ≈ 192 | **≥ 88%** | 【实测】9576 instr/s ÷ 50 |

推算式（`digimon_core.c:2689-2715`）：`TICKS_PER_FRAME = 32768 × 20 / 1000 = 655`（`digimon_app.c:332`）。快速模式（`CTRL_OSC.CLKCHG=1`）下每条 7 周期指令只推进 `7 × 1024 / 33125 = 0.216` 个 OSC1 tick，所以 655 tick 需要 **最多 ≈ 3 030 次 `dg_step()`**；HALT 时同样是 0.216 tick/次。慢速模式下一次调用顶 7 tick，调用数掉到 94——**所以"每帧调用多少次"完全由 ROM 的快速/慢速占空比决定**，这也是表中给区间的原因。

反过来，per-call 成本把区间夹住了：实测 791 µs ÷ 3 030 = **261 ns/次（≈42 个 CPU 周期）**；如果调用真的只有 1 300 次，单次就得 608 ns（97 周期），而 HALT 路径只是两次内联服务调用 + 一次定点乘，跑不到那么慢【推算】。所以真实调用数在 **2 000–3 030** 之间，HALT 空转吃掉 791 µs 里的绝大部分。

也就是说：**每帧 791 µs 的模拟器时间里，96% 花在"什么都不做、只把时间推过去"的 HALT 空转上。**

### 3.3 开 PM / DFS / tickless 的收益估算

| 方案 | CPU 轨平均电流 | 相对现状 | 依据 |
|---|---:|---|---|
| 现状（无 PM） | 23 mA × 100% = **23 mA** | — | 【规格】 |
| 只开 DFS（160↔80 MHz；音频还在跑，light sleep 进不去） | ≈ 23×0.06 + 16×0.94 = **16.4 mA** | −29% | 【推算】80 MHz 典型 16 mA |
| DFS + light sleep（睡占比 75%，**前提是 I2S 已停**） | ≈ 23×0.25 + 0.13×0.75 = **5.8 mA** | −75% | 【推算】light sleep 130 µA |
| 同上，但把 5 ms 定时器放宽到 10–20 ms（睡占比 90%） | ≈ **2.4 mA** | −90% | 【推算】 |

**注意两点**：
1. 睡占比是被定时器切碎的，不是想睡多久就睡多久（5 ms 粒度决定上限约 75–80%）。
2. **light sleep 与"codec 常开、I2S 连续 DMA"互斥**（见 3.4 第 2 条）。所以现实里只有两条路：要么只吃 DFS 的 6.6 mA，要么先按需关音频再吃 light sleep 的 17 mA。**"关音频"不是一个独立小优化，它是 PM 生效的开关。**

### 3.4 light sleep 的六条硬约束（按杀伤力排序）

1. **USB-Serial-JTAG 连着电脑时，light sleep 被内核直接锁死**。【代码】IDF 的 `usb_serial_jtag_connection_monitor.c:63/77-80` 在检测到主机连接时 `esp_pm_lock_acquire(ESP_PM_NO_LIGHT_SLEEP)`。→ **台架插 USB 调试时测不到省电效果，必须拔线用电池测**。这也是"为什么以前没人发现"的合理解释【推测】。
2. **I2S 全双工常开**。DMA 6×240 帧（`bsp_audio.c:306-307`）持续搬运，`knock_task` 每 20 ms 阻塞读 320 采样（`digimon_app.c:4096`）、`audio_task` 每 20 ms 写 640 B（`digimon_app.c:4157`）。light sleep 期间 I2S/APB 停摆 → **必爆音/断音**。只能：要么 `esp_pm_lock(NO_LIGHT_SLEEP)` 保住音频（等于不睡），要么先 `bsp_audio_sleep()` 关 codec 再睡（见 §4）。
3. **LEDC 背光在 light sleep 期间定死电平**。5 kHz / 10 bit（`bsp_pins.h:34-38`），睡眠窗口 5–20 ms = 25–100 个 PWM 周期；睡下去后输出保持最后一次电平 → **亮度会跳变/闪烁**。要么睡之前 `ledc_stop()` 并把引脚拉到确定电平，要么接受亮度失真。
4. **5 ms 定时器把睡眠切碎**：`iot_button` 轮询周期 5 ms（`sdkconfig:2001`，`iot_button.c:699` 用 `esp_timer_start_periodic`）；`esp_lvgl_port` 的 tick 定时器 5 ms（`esp_lvgl_port.h` `ESP_LVGL_PORT_INIT_CONFIG` 的 `timer_period_ms = 5`）。→ 理论上最长只能连续睡 ~5 ms。
5. **LVGL 刷新周期 20 ms**（`sdkconfig:2082`），LVGL 任务每 20 ms 醒一次；`dg_task` 也是 20 ms。三者叠加 ≈ 300 次唤醒/秒。
6. **任务看门狗 5 s 且监视 IDLE**（`sdkconfig:1115-1116`）。PM 打开后如果任何任务占满 CPU 不让 IDLE 跑，5 s 后复位。当前 IDLE 有 94% 余量，安全，但改成"忙等"就危险。

**净收益判断**（三种落地程度，均按 §2 的电流表推算）：

| 落地程度 | 亮屏 | 熄屏 | 日耗（8h+16h） | 一充能用 |
|---|---:|---:|---:|---:|
| 现状 | 45.7 mA | 30.7 mA | **858 mAh** | 14 h |
| 只开 DFS | 39.1 mA | 24.1 mA | 698 mAh | 17 h |
| 关音频 + PM（亮屏按"无叫声的时间片 50% 能睡"保守估） | 34.2 mA | **4.6 mA** | **347 mAh** | 34 h |
| 关音频 + PM + 亮屏也能 75% 睡 | 28.5 mA | 4.6 mA | 302 mAh | 40 h |

**这是全篇最大的一笔**：熄屏从 30.7 mA 掉到 4.6 mA（−85%），而熄屏占日常时间的 2/3。

---

## 4. 专项二：音频链路

### 4.1 现状事实（全部【代码】）

| 问题 | 答案 | 位置 |
|---|---|---|
| codec 是否常开？ | **是**。`bsp_audio_set_format(16000,16,1)` 开机调一次，之后从不 close、不 sleep | `digimon_app.c:4966-4968` |
| 每帧是否无条件写 I2S？ | **是**。`fill_audio()` 在 ROM 无声音时 `memset` 0 后照样入队 → `audio_task` 照样 `bsp_audio_write(640 B)` | `digimon_app.c:4178-4181`、`4752-4760`、`4157` |
| 是 960 采样吗？ | **不是**。`AUDIO_HZ=16000`、`AUDIO_SAMPLES = 16000×20/1000 = 320` 采样/帧（16 bit 单声道 = 640 B/帧 = 32 kB/s） | `digimon_app.c:396-397` |
| 峰值扫描成本？ | `audio_task` 扫 320 采样求峰（≈1.5 µs），`knock_task` 扫 320 采样 + 数 `>400` 的个数（≈2.5 µs）。合计 **≈4 µs/帧**，占 busy 的 0.3% | `digimon_app.c:4151-4156`、`4100-4107` |
| 敲击任务是否常驻？ | **是**。`dg_knock` 优先级 3，永久阻塞在 `bsp_audio_read()`（20 ms 一块），使 I2S RX + codec ADC 常开 | `digimon_app.c:4092-4099`、`4974` |
| 功放能关吗？ | **不能**（软件层面）。`BSP_I2S_PA_CTRL = -1`，板上没接使能脚 | `bsp_pins.h:96`、`bsp_audio.c:363` |
| 默认音量 | 20%（`s_vol`），只影响 DAC 输出幅度，**不影响 codec/PA 的静态电流** | `bsp_audio.c:567-570` |

结论：**音频的代价不是 CPU（4 µs/帧），而是 5.5 mA 的模拟电流**，且 24 h 不停。

### 4.2 能不能停？

BSP 已经把工具做好了，只是没人用：

- `bsp_audio_sleep()`（`bsp_audio.c:487`）：删 codec 对象 → 强制 ES8311 睡眠寄存器序列（含 BCLK/LRCK 上拉关闭，`bsp_audio.c:139-144`）→ 停 I2S TX/RX，并有寄存器回读校验。
- `bsp_audio_wake()`（`bsp_audio.c:536`）：重新 open，格式沿用上次。
- 这两个函数**有完整单元测试**（`tests/test_bsp_audio_recovery.c:286-374` 覆盖了睡/醒/失败重试/半唤醒）。
- 全仓库对 `bsp_audio_sleep/wake` 的调用**只有测试**，固件主程序 0 处。

**可直接落地的策略**：

| 场景 | 动作 | 省 | 代价 |
|---|---|---:|---|
| 熄屏（`screen_set(true)`） | `bsp_audio_sleep()`；`fill_audio` 跳过；`knock_task` 因 `bsp_audio_read` 返回 `ESP_ERR_INVALID_STATE` 自动退化成 100 ms 轮询（`digimon_app.c:4097` 已写好） | **5.5 mA** | 熄屏时敲击检测失效；唤醒要重开 codec |
| 亮屏但连续 N 帧无声音（如 5 s） | 同上，但保留"每 250 ms 试开一次听敲击"的占空比 | ≈4 mA | 敲击有 ≤250 ms 盲区 |
| 菜单打开时 | 同上（菜单里不需要宠物叫） | 5.5 mA | 无 |

**唤醒延迟风险**：`bsp_audio_set_format()` 里 `audio_disable_i2s_channels → prepare_reopen → esp_codec_dev_open → set_in_gain → set_out_vol`，再加 ES8311 上电时序，**估计 20–60 ms**【推测】，需要实测。若超过 50 ms，按键"叮"声会迟到——那就只在熄屏时关，亮屏不关。

---

## 5. 专项三：显示链路

### 5.1 带宽账

| 量 | 值 | 依据 |
|---|---|---|
| 全屏像素 | 320 × 240 × 2 B = **153 600 B** | 【代码】`bsp_pins.h:16-17`、16 bit |
| SPI 时钟 | **80 MHz** | 【代码】`bsp_pins.h:26` |
| 全屏刷新理论时间 | 153 600 × 8 / 80e6 = **15.36 ms** | 【推算】= 一个 20 ms 帧预算的 **77%** |
| LVGL 单条 flush（40 行） | 320×40×2 = 25 600 B → **2.56 ms** | 【代码】`bsp_display_lvgl.c:12,86` |
| 点阵画布 | 193 × 97 × 2 = 37 442 B → **3.75 ms** | 【代码】`digimon_app.c:99-100` |

### 5.2 是否重复整屏刷新？背景图是否每次重建？

- **稳态不重刷整屏**。【代码】`lcd_sample()`（`digimon_app.c:1351-1385`）先把 32×16=512 个段位与 `s_last_pic` 影子比对，只有真的变了才置脏；`lcd_paint()`（`1420-1479`）只重画 `r0..r1` 这几行，并且 `lv_obj_invalidate_area()` 只失效这个矩形（`1476-1478`）。实测 `paint=457 / 24441 帧 = 1.87%`，即 **98% 的帧完全不碰 LVGL**。
- **背景不重建**。【代码】皮肤是 flash 里 mmap 的 320×240 图（`tama_skin.c:5-6`，8 张 × 153 600 B 放在 `0x4C0000` 起），`build_ui()` 里 `lv_image_set_src()` 一次（`digimon_app.c:3793-3797`）；`s_canvas_bg`（37 KB）也只在 `apply_shell()`/换肤时重建（`3658`）。
- **整屏重绘只发生在**：换肤、菜单开合、`s_pic_valid=false`（首次/LVGL 锁丢失后，实测 `miss=11`）。这时要付 15.36 ms 的 SPI + LVGL 软件渲染，**这就是 `max=64011 µs` 那类帧的来源之一**【推测】。

### 5.3 两块可省的成本

1. **`lcd_sample()` 每帧无条件扫 512 格**（`1358-1371`）：512 次 flash 表读（`s_seg`）+ 512 次 RAM 字节读 + 比较 + 写回。按每格 ~15–25 周期估 **50–80 µs/帧**（占 busy 4–6.5%）【推算】。
   → **快路径**：`dg_vram()` 已经返回 160 B 的 RAM 快照，先 `memcmp` 160 B（约 1–2 µs），相同就直接 `return false`。因为 VRAM 完全没变时，任何段位都不可能变（段位是 VRAM 的纯函数）。**收益 ≈ 50–78 µs/帧，风险接近零**。
2. **圆角遮罩对每一次 flush 都逐行逐像素跑**（`bsp_display_lvgl.c:31-54`）：即使这块区域在屏幕正中、离圆角十万八千里，也要对每一行算 span 再清左右两端。整屏刷新时是 **240 行 × 320 px = 76 800 次判断**，估 **2–4 ms/次**【推算】。
   → 只在 `area` 触及上下 `BSP_LVGL_SCREEN_RADIUS=30` 行时才跑遮罩，中间区域直接 return。

### 5.4 刷新率

`CONFIG_LV_DEF_REFR_PERIOD=20`（`sdkconfig:2082`）→ LVGL 50 Hz 轮询。但"轮询"≠"渲染"：没有脏区时 `lv_timer_handler` 只是走一遍定时器链（几十 µs）。**把刷新周期降到 30–50 ms 只在"点阵真的每秒变一次"时有意义**——实测 paint 只有 1.87%，说明点阵变化频率 ≈ 0.9 次/秒，50 Hz 轮询是纯浪费但浪费得很小（≈0.1 mA 量级）。

---

## 6. 专项四：Flash 保存（`saveavg = 21 563 µs`）

### 6.1 一次保存到底做了什么

`save_task`（`digimon_app.c:1228-1270`）每次提交做 **4 个 NVS 操作 + 1 次 commit**：

| # | 操作 | 行号 | 备注 |
|---|---|---|---|
| 1 | `nvs_set_blob(key, hdr+state)` | `1245` | 16 B 头 + **1304 B 状态**（日志实测 "1304 state bytes"）= 1320 B |
| 2 | `nvs_erase_key(旧 "s%d" 键)` | `1249` | 槽位键迁移的遗留清理 |
| 3 | `nvs_set_u32(play_time)` | `1251` | 游玩秒数 |
| 4 | `nvs_erase_key(旧 age 键)` | `1253` | 又一处遗留清理 |
| 5 | `nvs_commit()` | `1254` | 真正落盘 |

**实测 21 563 µs 的平均值，说明每次都在擦一个 4 KB 扇区**（NOR 扇区擦除典型 20–40 ms）【推算】。NVS 分区只有 **24 KB**（`partitions.csv`：`nvs, 0x9000, 0x6000`）——6 个扇区。每 180 s 存一次（`SAVE_INTERVAL_US`，`digimon_app.c:597`）。

### 6.2 XIP 停摆怎么伤到帧和按键

写/擦期间 SPI flash 控制器把 cache 关掉，**任何从 flash 取指的代码都会停住**：

- `dg_step()` 本体在 IRAM（`DG_IRAM`），但 `dg_op_tbl` 的 4096 个 handler 在 flash → 模拟器停摆；
- LVGL 渲染、I2C 驱动、`esp_timer` 回调都在 flash → 渲染任务停摆；
- `save_task` 优先级 2 低于 `dg_task`(5)，但**优先级救不了 cache 停摆**：`dg_task` 一旦取指就卡住，直到这次写完成。

对应实测：`max=64011 µs`（单帧 64 ms）、`gap=84000 µs`（帧间隔 84 ms ≈ 4 帧）、`over=6`、`miss=11`（LVGL 锁在停摆期间超时，画面要等下一帧才补）。而 `saves=2`（489 s ÷ 180 s ≈ 2.7）——**每次保存都是一次 20–60 ms 的可见卡顿**。

> 补充【推测】：64 ms 里可能有一部分不是 flash，而是 **USB 控制台写阻塞**。`usb_serial_jtag_vfs.c:78` 定义 `TX_FLUSH_TIMEOUT_US = 50 ms`，`fflush(stdout)` 在主机不取数据时最多转 50 ms 才丢字节（`usb_serial_jtag_vfs.c:344`）。而 `alive` 日志每 250 帧（5 s）打一条（`digimon_app.c:4825-4831`）。**验证方法**：拔掉 USB 用电池跑 5 分钟再看 PERF 的 `max/gap`；若大幅下降，说明长尾是台架专属，不是现场问题。

### 6.3 方案（按性价比）

| 方案 | 收益 | 风险 | 验证 |
|---|---|---|---|
| **A. 迁移清理只做一次**：把 `nvs_erase_key(旧键)`×2（`1249/1253`）改成"首次成功后写一个 `migrated=1` 标记再跳过" | 每次少 2 个 NVS 页操作，估 21.6 ms → **12–15 ms** | 极低（旧键留着不读也无害） | 连续 3 次 SAVE 看 `saveavg` |
| **B. 开 `CONFIG_SPI_FLASH_AUTO_SUSPEND=y`**（`sdkconfig:1851` 现在是 not set） | 擦除期间允许 XIP 读 → 卡顿从"整段 20–40 ms"变成"每次 ≤ 数百 µs 的孔" | 中：需要 flash 颗粒支持（`sdkconfig:1881-1893` 已勾选 XMC/GD/ISSI/MXIC/Winbond/Boya/TH，覆盖本机大概率型号）；不支持的颗粒会读到脏数据 → **必须 `esptool flash_id` 确认型号后再开**，且开完要跑 30 min 存档往返 | 长跑 + `SAVEOUT/SAVEIN` 校验 |
| **C. 只在"空闲"写**：把保存触发从"每 180 s 无条件"改成"熄屏时 / 菜单打开时 / 按键静默 ≥5 s 时" | 玩家正在玩时永不卡顿 | 低：最坏丢 3 分钟进度（现状也是 3 分钟粒度） | 人为连按 10 分钟，看 `over/max` |
| **D. 分片写**：把 1320 B 拆成 2 次 660 B，中间 `vTaskDelay(1)` | 单次阻塞减半 | 中：断电时可能只写一半（但 header 的 size/crc 校验会拒收，等价于丢一次存档）；代码复杂度上升 | 拔电测试 |
| **E. RAM 缓存 + 关机前写** | 省掉 99% 的写 | **不可行**：本机电源键是硬开关，直接断电（`digimon_app.c:4677` 注释），没有"关机前"这个时刻 | — |

推荐组合：**A + C 先上（零风险，21.6 ms → 12–15 ms 且不与玩家操作重叠），B 在确认颗粒型号后单独一轮验证**。

### 6.4 磨损（顺带一提）

24 KB 分区、每天 480 次保存、每次至少重写 1 页：6 个扇区摊下来 ≈ **80 次擦写/扇区/天 ≈ 2.9 万次/年**，在 10 万次寿命内（约 3.4 年）。如果每次 commit 真的都擦一个扇区且集中在一个扇区，则是 17.5 万次/年 → **7 个月就到寿命**。【推测】需要用 `nvs_stats()`/erase-count 确认。方案 A 能同时把磨损降 2/3。

---

## 7. 专项五：HALT 空转与每帧指令数

### 7.1 机理

`dg_step()`（`digimon_core.c:2647`）在 HALT 时不取指、不执行，只走 `total = 7`（`2650-2651`、`2671`）然后结算时间：

```c
int32_t ec = total;                                  // 7
if (!(c->CTRL_OSC & IO_CLKCHG)) ec *= c->osc1_div;    // 慢速: 7 tick
else                            ec *= (1 << 10);      // 快速: 7/32.35 tick
```

- **快速模式**（ROM 常驻 OSC3 1.06 MHz）：一次 HALT 只推进 0.216 tick → 每帧 655 tick 要调 **≈3 030 次**；
- **慢速模式**（CLKCHG=0）：一次 HALT 推进 7 tick → 每帧只需 **94 次**。

`PROBE-audio.md:136-137` 实测：P1 开机切一次 OSC3 就常驻快速；ANGEL/MORINO 每秒来回切 ~13 次。

### 7.2 每帧真指令数（实测）

从仓库日志里取相邻两条 `alive frame=N ... instr=` 求差（三个独立日志互相印证）：

| 日志 | 帧区间 | 指令差 | 指令/帧 |
|---|---|---:|---:|
| `morino-save-before-angel.log` | 60 000 → 60 250 | 30 681 | **122.7** |
| `state-2325.log` | 52 250 → 53 000 | 60 773 | **121.5** |
| `t1.log` | 500 → 750 | 30 630 | **122.5** |

配合 `PROBE-audio.md` 的 5 785 instr/s（P1）、9 576 instr/s（ANGEL）：

| 机型 | 指令/秒 | 指令/帧 | `dg_step` 调用/帧 | HALT 空转占比 |
|---|---:|---:|---:|---:|
| P1（1.6 MHz，常驻快速） | 5 785 | 116 | ≈ 3 030 | **96.2%** |
| MORINO | ≈6 000 | 122 | 2 000–3 030 | **≥ 88%** |
| ANGEL（1.06 MHz） | 9 576 | 192 | 2 000–3 030 | **≥ 88%** |

**结论：一帧 2 000–3 030 次 `dg_step()`，只有 120–190 次真的在跑 ROM，其余 ≥88% 是纯空转。按 261 ns/次算，空转成本 0.4–0.76 ms/帧，占 busy 的 37–62%。**

### 7.3 "HALT 快进"能省多少

若在 HALT 且无待处理中断时，一次把 `osc1_ticks` 推到"下一个事件"（timer / stopwatch / ptimer / tap 边沿 / 中断），则：

- 每帧 `dg_step` 调用从 2 000–3 030 降到 ≈ 200；
- sim 从 **791 µs → 估 50–80 µs**；
- busy 从 1 227 µs → **≈0.5 ms**，空闲率 94% → 97.5%。

**但要强调：这本身不省一毫安**——只要不开 PM，省下的 0.5–0.7 ms 也只是让 idle 多转一会儿。它的价值是 **让 light sleep 的窗口从 18.8 ms 变成 19.3–19.5 ms，并让"每帧必醒"的硬约束松动**。所以：**HALT 快进是 PM 的前置条件，不是替代品**。

风险：HALT 期间到达的中断时序、`dg_tap_service()` 的 12 ms/24 ms 脉冲宽度（`digimon_core.c:2796-2797`）、`osc1_ticks` 精确性。项目已有 host 端等价性探针（`dg_state` 哈希对比 30 M 指令），这条路是通的。

---

## 8. 专项六：冗余、死代码与编译进来的死重量

### 8.1 每帧/每步的真实开销

| 项 | 成本 | 依据 | 可省 |
|---|---:|---|---|
| `console_poll()` | **151 µs/帧**（busy 的 12.3%） | 【实测】con | **可省 90%**：主机没连时 `usb_serial_jtag_write/read` 会立刻返回 -1（`usb_serial_jtag_vfs.c:185`），但仍要付 newlib stdio 锁 + VFS 查找 + 寄存器探测的固定开销；改成"每 5 帧轮询一次"或"独立任务里 `select()` 阻塞等"即可 |
| `esp_timer_get_time()` 调用 | `dg_task` 内 **34 个调用点**（`4205,4212,4213,4215,4225,4233,4267,4276,4410,4416,4431,4541,4556,4566,4570,4587,4618,4620,4622,4637,4650,4664,4666,4672,4683,4684,4691,4699,4705,4706,4770,4779,4797,4810`），稳态每帧执行 **≈16 次** | 【代码】grep 全文件 73 处 | 每处 ~0.5–1.5 µs → **10–25 µs/帧**；每帧只取一次 `now_us` 可省 **8–20 µs** |
| `lcd_sample()` 512 格 | 50–80 µs/帧 | 【推算】 | 见 §5.3，可省 ~95% |
| `icons_sample()` | 1 次 `dg_vram()`（160 B memcpy + 8 次 port_read）+ 10 次查表 ≈ 5 µs | 【代码】`3939-3955` | 小 |
| `dg_vram()` 被调用 2–3 次/帧 | 每次 memcpy 160 B + `dg_port_read`×8 | 【代码】`2721-2752` | 合并成 1 次可省 ~5 µs |
| `fill_audio()` 320 次定点累加 | ≈4 µs/帧（无声时只是 memset） | 【代码】`4167-4193` | 小 |
| `s_pf_*` 统计本身 | 几次 uint32 累加 <1 µs | 【代码】`4809-4822` | 不值得动；贵的是它引入的 `esp_timer_get_time()` |
| `boot_assist_tick()` | 未武装时 2 次 load 即返回 | 【代码】`2369` | ≈0 |
| `toast_tick()` | 1 次 load | 【代码】`2446-2449` | ≈0 |
| **DEBUG 日志** | `alive frame=...` 每 250 帧（5 s）一条（`4825-4831`）；`CONFIG_LOG_DEFAULT_LEVEL_INFO=y`（`sdkconfig:1381`）→ 所有 `ESP_LOGI` 都编进镜像并会执行 | 【代码】 | 平均成本 ≈0.02 ms/s，**但单条写入最坏阻塞 50 ms**（`usb_serial_jtag_vfs.c:78` 的 `TX_FLUSH_TIMEOUT_US`，见 §6.2）。可省：`alive` 改成 1000 帧一条或移出帧任务；发版把默认级别降到 WARN（flash 略减，功耗不变） |
| `s_qbox_hist` | **只写不读**（写入 `4482`，全仓库无读取） | 【代码】grep 全树仅 2 处 | 删掉，省 3–5 周期/帧 |
| `s_a_vram_seen` | **只写不读**（`4359` 写，`4585` 只在注释里） | 【代码】 | 删掉 |
| `vram_hash()` | 只在 A 键按下 / A+C 检查时跑（160 B FNV） | 【代码】`3925-3933` | 无需动 |
| `render_icons()` | 老渲染路径，已标 `__attribute__((unused))`（`1539`），120 行 | 【代码】 | 已被 `--gc-sections` 丢弃，**flash 收益为 0**，只是源码垃圾 |

### 8.2 编译进来但 UI 从不创建的 LVGL 组件（map 文件实测）

`build/FoloToy-AI-Passport.map` 里这些 widget 的 `.text` 全部落在 `0x4203xxxx`（真进了镜像）：

| 组件 | flash | 组件 | flash |
|---|---:|---|---:|
| `lv_scale` | 7.0 KB | `lv_textarea` | 5.0 KB |
| `lv_chart` | 6.1 KB | `lv_dropdown` | 4.4 KB |
| `lv_buttonmatrix` | 5.2 KB | `lv_arc` | 4.3 KB |
| `lv_roller` | 3.7 KB | `lv_table` | 3.6 KB |
| `lv_slider` | 3.0 KB | `lv_bar` | 2.8 KB |
| `lv_calendar` 等其余 18 项 | 18.8 KB | | |
| **合计** | **55.9 KB** | | |

UI 实际只用到 `lv_obj / lv_image / lv_canvas / lv_label`（`build_ui()`，`3770-3859`）。`sdkconfig:2289-2342` 把 30+ 个 widget 全开了。

**收益**：flash −56 KB（909 KB → ≈853 KB），**RAM 0，功耗 0**。LVGL 用 clib malloc（`sdkconfig:2067`），widget 代码不占常驻内存。
**风险**：LVGL 主题/内置默认样式可能引用 `lv_arc`/`lv_bar`（`LV_USE_THEME_DEFAULT`），关之前要逐个关、逐个编译验证。
**定位**：这不是省电项，是"腾 flash / 减攻击面"项，优先级最低。

---

## 9. 优化清单（按 收益/风险 排序）

> 收益统一写成"整机电流变化"和"1 小时省多少电"（500 mAh 电芯：`ΔmA ÷ 5 = 每小时省掉的电量百分比`）。

### P0-1　熄屏 = 真低功耗档（最大单项）

| 项 | 内容 |
|---|---|
| **改什么** | `screen_set(true)`（`digimon_app.c:1788`）里除了 `bsp_display_backlight(0)`，再加：① `bsp_audio_sleep()`；② 帧循环里 `if (s_screen_off) 跳过 fill_audio/audio 入队`（`4752-4760`）；③ 打开 PM（见 P0-2）让 CPU 真的睡。 |
| **预计收益** | 熄屏整机 **30.7 → 25.2 mA**（−18%，−1.1%/h）。**注意它是 P0-2 的开关而不是独立大头**：I2S 不停，light sleep 就进不去，所以这 5.5 mA 的真实价值是"解锁后面 20.5 mA"。叠加 P0-2 后熄屏落到 **4.6 mA**（−85%） |
| **风险** | 中。① 熄屏时敲击检测失效（产品决策：熄屏本来也看不见宠物）；② 唤醒要重开 codec，估 20–60 ms【推测】，按键"叮"声会迟到；③ `bsp_audio_sleep()` 有失败重试与回读校验（`bsp_audio.c:169-226`），失败会留日志但不崩 |
| **验证** | 万用表串电池测熄屏电流；`SOUND` 命令确认唤醒后 `frames/on` 正常涨；连续熄屏/唤醒 100 次看是否卡死（`tests/test_bsp_audio_recovery.c` 已覆盖失败路径） |
| **文件** | `digimon_app.c:1788`、`4092-4143`、`4752-4760`、`4966-4975`；`bsp_audio.c:487,536`；`bsp_pins.h:96` |

### P0-2　开 PM + DFS + tickless（配合 P0-1）

| 项 | 内容 |
|---|---|
| **改什么** | `sdkconfig` 打开 `CONFIG_PM_ENABLE=y`、`CONFIG_PM_DFS_INIT_AUTO=y`、`CONFIG_FREERTOS_USE_TICKLESS_IDLE=y`；`digimon_app_start()`（`4850`）里 `esp_pm_configure({max=160, min=80, light_sleep_enable=true})`；音频活动期间用 `esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP)` 挡住 sleep（或干脆靠 P0-1 关 codec 来解除） |
| **预计收益** | 亮屏：CPU 轨 **23 → 5.8 mA**（−75%）；整机视亮屏能睡多少而定 **45.7 → 28.5~34.2 mA**（−25%~−38%，−2.3~−3.5%/h）。熄屏（配合 P0-1 关音频）：**25.2 → 4.6 mA**（−82%，**−3.9%/h**） |
| **风险** | **高**。① USB 连着时内核直接锁 NO_LIGHT_SLEEP（`usb_serial_jtag_connection_monitor.c:63`）→ 台架测不出效果，容易误判"无效"；② LEDC 背光在睡眠期间定死电平 → 亮度失真（需 `ledc_stop` + 引脚定电平）；③ I2S 未关就睡 → 爆音；④ 5 ms 定时器把睡眠切成 5 ms 片，唤醒开销 ~200–400 µs/次 × 200 次/s = **4–8% 的额外占用**；⑤ 开 PM 后如果哪个任务忙等，5 s 任务看门狗（`sdkconfig:1115`，监视 IDLE）会复位 |
| **验证** | `CONFIG_PM_PROFILING=y` + `esp_pm_dump_locks()` 看谁在挡 sleep；示波器看背光 PWM 与 I2S BCLK；电池串表测平均电流；`PERF` 的 `over/miss/gap` 不应变差 |
| **文件** | `sdkconfig:1043`、`digimon_app.c:4850-4996`、`bsp_display.c:234-241`、`bsp_pins.h:34-38`、`sdkconfig:2001`（按键 5 ms）、`esp_lvgl_port.h`（tick 5 ms） |

### P1-1　HALT 快进（PM 的前置条件）

| 项 | 内容 |
|---|---|
| **改什么** | `dg_step()`（`digimon_core.c:2657`）在 `c->HALT` 时不要每次只走 7 个周期：计算"下一个会改变状态的事件"（`timer_counter`/`stopwatch_counter`/`ptimer_counter`/tap deadline/IPT·IT 等中断源）还差多少 tick，一次 `dg_clock_osc1_batch()` 推过去。 |
| **预计收益** | 每帧 `dg_step` 3 030 → ≈200 次；busy **1 227 → ≈500 µs**（−59%）；sim 791 → 50–80 µs。**直接省电 0 mA**（仍要配合 PM），但让 PM 的睡眠窗口从 18.8 ms 变成 19.5 ms 并去掉"每帧必醒"的硬约束 |
| **风险** | 中高。中断在 HALT 期间到达的时序、tap 脉冲 12 ms/24 ms 宽度（`2796-2797`）、`osc1_ticks` 精度都可能偏。慢速模式（CLKCHG=0）与快速模式必须分别验证 |
| **验证** | 项目已有 host 端等价性探针（30 M 指令 RAM/VRAM 哈希一致）；真机 `TICK` 命令核 32768 tick/s；8 机型各跑 30 min 比对 |
| **文件** | `digimon_core.c:2647-2719`、`1336-1420`、`2905-2922` |

### P1-2　控制台轮询降频

| 项 | 内容 |
|---|---|
| **改什么** | `console_poll()`（`digimon_app.c:2473`）现在每帧调、每次最多 32 次 `fgetc`。改成每 5 帧一次（`if (++s_con_tick % 5)`），或搬进独立任务用 `select()` 阻塞等。 |
| **预计收益** | **151 → ≈10 µs/帧**，busy −11%；整机 −0.15 mA（**−0.03%/h**，几乎不省电，但省 CPU 余量） |
| **风险** | 低。控制台命令延迟 +80 ms，人手打字完全无感 |
| **验证** | `PERF` 的 `con=` 应降到 &lt;15；敲一串命令确认不丢字符 |
| **文件** | `digimon_app.c:2473-2479`、`2105-2108`、`4663-4667` |

### P2-1　`lcd_sample()` 先比 VRAM 再扫格

| 项 | 内容 |
|---|---|
| **改什么** | `lcd_sample()`（`1351`）开头加：把 `dg_vram()` 的 160 B 与上一帧副本 `memcmp`，相同直接 `return false`。 |
| **预计收益** | **50–78 µs/帧**（busy −5%），整机 −0.05~0.09 mA（**−0.01~0.02%/h**）。同样主要是省 CPU 余量 |
| **风险** | 极低（段位是 VRAM 的纯函数；`dg_vram_len()` 变化时也要视为"变了"） |
| **验证** | `PERF` 的 `paint` 计数不应变化；`TAMA` 各机型图标对照 |
| **文件** | `digimon_app.c:1351-1385`、`2721-2752` |

### P2-2　Flash 保存瘦身

| 项 | 内容 |
|---|---|
| **改什么** | ① 迁移清理只做一次（`1249/1253` 两个 `nvs_erase_key` 加 `migrated` 标记后用条件跳过）；② 保存触发改为"熄屏/菜单/按键静默 ≥5 s"时才提交（`4683`）；③ 确认颗粒型号后开 `CONFIG_SPI_FLASH_AUTO_SUSPEND`（`sdkconfig:1851`） |
| **预计收益** | `saveavg` **21.6 → 12–15 ms**；玩家操作期间的卡顿 ≈ 0；擦写磨损 −2/3 |
| **风险** | ① 低；② 低（最坏丢 3 分钟）；③ 中（依赖颗粒，开错会读到脏数据） |
| **验证** | 连做 3 次 `SAVE` 看 `PERF` 的 `saves/saveavg`；长跑后 `SAVEOUT→SAVEIN` 校验；`esptool flash_id` 记型号 |
| **文件** | `digimon_app.c:1228-1270`、`4683-4685`、`597`、`sdkconfig:1851,1873` |

### P3-1　收敛 `esp_timer_get_time()` 调用

| 项 | 内容 |
|---|---|
| **改什么** | 帧循环开头取一次 `now_us`，其余 15–20 处复用（注意跨越 `vTaskDelayUntil` 的语义） |
| **预计收益** | **8–20 µs/帧**（busy −1.5%），整机 −0.02 mA |
| **风险** | 低，但要小心 `s_key_release_at`/`s_inj_until_us` 这类"必须用最新时刻"的判断 |
| **验证** | `PERF` busy；按键长按/连击回归 |
| **文件** | `digimon_app.c` 的 `dg_task`（4198-4848）内 34 个 `esp_timer_get_time()` 调用点 |

### P3-2　LVGL 组件裁剪 + 死变量清理

| 项 | 内容 |
|---|---|
| **改什么** | 关掉 `LV_USE_CHART/CALENDAR/KEYBOARD/TABLE/TABVIEW/TILEVIEW/SPINBOX/SPINNER/SCALE/ARC/BAR/SLIDER/TEXTAREA/DROPDOWN/ROLLER/SWITCH/LED/LIST/MENU/MSGBOX/IMAGEBUTTON/CHECKBOX/LINE/SPAN/WIN/BUTTONMATRIX/QRCODE/ANIMIMG`；删 `s_qbox_hist`（`465/4482`）、`s_a_vram_seen`（`229/4359`）、`render_icons()`（`1539-1663`） |
| **预计收益** | flash **−56 KB**；RAM 0；功耗 **0** |
| **风险** | 中（主题可能引用 arc/bar，需逐个编译验证） |
| **验证** | 编译后 `idf.py size` 对比；菜单/图标/血量条全场景回归 |
| **文件** | `sdkconfig:2289-2342`；`digimon_app.c:465,4482,229,4359,1539-1663` |

### P3-3　圆角遮罩只在边缘区跑

| 项 | 内容 |
|---|---|
| **改什么** | `rounded_flush_event()`（`bsp_display_lvgl.c:31`）先判 `area->y1 > RADIUS && area->y2 < h-RADIUS` 就直接 return |
| **预计收益** | 每次整屏重绘 **2–4 ms**（只影响 1.87% 的帧） |
| **风险** | 极低 |
| **验证** | 圆角四角截图对比（`pt-shot`） |
| **文件** | `bsp_display_lvgl.c:18-56` |

---

## 10. 不建议做的项

| 项 | 为什么不做 |
|---|---|
| **把 `FRAME_MS` 从 20 降到 16（62.5 fps）** | 帧预算只用了 5.8%，帧率不是瓶颈。提高刷新率只会增加 LVGL 活动、SPI 流量和唤醒次数，**纯亏**。而且 ROM 时钟按 wall clock 折算（`4233-4257`），帧率不影响游戏速度 |
| **给 LVGL 上双缓冲** | C3 无 PSRAM，40 行缓冲已 25.6 KB；双缓冲要多 25.6 KB 内部 RAM，直接挤压音频/渲染余量（`bsp_display_lvgl.c:84-87` 已说明为什么单缓冲） |
| **把 `dg_task` 优先级再提高** | 已是 5（最高）。再高会饿死 IDLE → 触发 `CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0=y`（`sdkconfig:1116`）的 5 s 看门狗复位 |
| **在 ISR 里做敲击检测/峰值扫描** | 现在 CPU 成本只有 4 µs/帧，搬到 ISR 收益 ≈0，风险（栈、临界区、和 `dg_step` 竞争）很大 |
| **把 512 格扫描改成"按行增量"** | 先做 160 B `memcmp` 快路径就能拿到 95% 的收益；行级增量依赖 ROM 的 VRAM 写模式，脆且收益微乎其微 |
| **每次按键都 `nvs_commit`** | 写放大 ×100、磨损 ×100，换来"少丢 3 分钟进度"，不值 |
| **关掉 Brownout Detector 省电** | 它是常开模拟比较器，省的是 µA 级；关掉换来的是掉电时可能写坏 flash |
| **把 I2S 采样率降到 8 kHz 省电** | ES8311 的静态电流与采样率几乎无关（省的是数字域），而且敲击检测的 400 阈值、峰值判据全部要重标（`4100-4134`），风险收益比极差 |
| **用 `esp_deep_sleep` 做"关机"** | 本机电源键是硬开关，直接断电；deep sleep 还要重新初始化面板/codec/RAM 存档，开机 1–2 s，体验倒退。**真正该做的是"熄屏即低功耗"（P0-1/P0-2）** |

---

## 11. 不确定度与"省了百分之几"的算法

### 11.1 算法

- 每小时耗电 `E = I(mA) × 1 h`（mAh）
- 省掉的百分比（相对电芯） = `ΔI / 500 × 100%`
- 相对日耗 = `ΔI × 使用小时 / (I_亮×h_亮 + I_灭×h_灭)`

按 8 h 亮 + 16 h 灭：

| 状态 | 现状 | 只开 DFS | P0-1+P0-2（保守） | P0-1+P0-2（乐观） |
|---|---:|---:|---:|---:|
| 亮屏电流 | 45.7 mA | 39.1 mA | 34.2 mA | 28.5 mA |
| 熄屏电流 | 30.7 mA | 24.1 mA | 4.6 mA | 4.6 mA |
| **日耗（8h+16h）** | **858 mAh** | 698 mAh | **347 mAh** | **302 mAh** |
| **一充能用** | 14 h | 17 h | 34 h | 40 h |
| 单小时最大节省 | — | −1.3%/h（熄屏） | 熄屏 **−5.2%/h** | 熄屏 **−5.2%/h** |

（"保守"= 亮屏时只有 50% 时间片能睡；"乐观"= 亮屏也能 75% 睡。两者差 45 mAh/天，差别全在"叫声占空比"这个未测量上。）

### 11.2 不确定度

| 项 | 估计值 | 相对不确定度 | 说明 |
|---|---:|---|---|
| CPU 160 MHz Active | 23 mA | ±15% | 规格书典型值，本机未实测 |
| **背光 100%** | 15 mA | **±50%**（8–30） | **全表最大不确定项**。3 颗 LED 串/并、限流电阻未知；若实测是 30 mA，日耗从 858 → 978 mAh，续航倍数从 ×2.5–2.8 降到 ×2.3 |
| ES8311 + PA | 5.5 mA | ±40% | PA 静态电流依型号差别大 |
| 面板逻辑 | 2 mA | ±50% | |
| 熄屏后电流 | 4.6 mA | ±50% | 依赖 light sleep 实际睡占比（估 75%，可能 50–90%） |

**结论的稳健性**：绝对值（45.7 mA、10.9 h）别当承诺；**相对收益（熄屏 −85%、亮屏 −25%~−38%、续航 ×2.5–2.8）是稳的**，因为它主要由"23 mA 常驻 CPU"和"5.5 mA 常驻音频"这两个可验证的结构性事实决定，而不是由背光的具体数值决定——背光偏大只会让倍数变小，不会让结论反转。

### 11.3 下一步该实测的 5 个数（半天工作量）

1. 电池串万用表：亮屏空闲 / 熄屏 / 播放音效 三种状态电流（这一步能把上面的表全部校准）。
2. 背光电流：拆掉 LEDC，串表测 100%/50%/0%。
3. `bsp_audio_sleep()` 后的整机电流（验证 −5.5 mA）。
4. `bsp_audio_wake()` → 第一声可听的延迟（示波器看 I2S DOUT + 麦克风）。
5. 拔掉 USB 后的 `PERF`（验证 64 ms/84 ms 长尾是不是台架专属）。

---

## 附录 A：关键常量与算式

| 量 | 值 | 出处 |
|---|---|---|
| 帧周期 | 20 ms（50 fps） | `digimon_app.c:321` |
| 每帧 OSC1 tick | 32768 × 0.02 = **655.36 → 655** | `digimon_app.c:331-332` |
| `osc1_div`（1.06 MHz 时基） | 33125（= 32.3486 × 1024） | `digimon_core.c:203-206` |
| 快速模式每指令 tick | 7 × 1024 / 33125 = **0.216** | `digimon_core.c:2692-2696` |
| 每帧 `dg_step` 调用 | 655 / 0.216 ≈ **3 030（上限，慢速占空比越高越少，实测夹在 2 000–3 030）** | 【推算】 |
| 单次调用成本 | 791 µs / 3 030 = **261 ns（42 周期 @160 MHz）** | 【推算】 |
| 音频块 | 16 000 Hz × 20 ms = **320 采样 = 640 B** | `digimon_app.c:396-397` |
| 全屏 SPI 时间 | 153 600 B × 8 / 80 MHz = **15.36 ms** | `bsp_pins.h:26` |
| 点阵画布 | 193 × 97 × 2 = **37 442 B** | `digimon_app.c:99-100` |
| 存档 blob | 16 B 头 + **1 304 B 状态** = 1 320 B | 日志 `ROM P1 … 1304 state bytes`、`dg_state_size()` |
| 保存间隔 | **180 s** | `digimon_app.c:597` |
| NVS 分区 | **24 KB**（6 × 4 KB 扇区） | `partitions.csv` |
| LVGL 未用组件 | **55.9 KB** flash | `build/FoloToy-AI-Passport.map` |
| 熄屏动作 | 只有 `bsp_display_backlight(0)` | `digimon_app.c:1788-1795` |

## 附录 B：本次审计**没有**做的事

- 没有修改任何固件源码（含 `sdkconfig`）。
- 没有编译（因此 §8.2 的 flash 数字来自既有 `build/` 产物里的 map 文件，不是新构建）。
- 没有打开串口（COM5 全程未连；本文 2026-12-07 20:39 的 PERF 数据由用户提供）。
- 没有在板上量电流——所有 mA 数字都标注了【规格】/【推测】/【推算】，没有一个冒充实测。
