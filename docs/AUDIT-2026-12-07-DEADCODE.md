# tama-passport 固件冗余 / 死代码 / 拖慢项审计

- 日期：2026-12-07
- 审计对象：`<workspace>\tama-passport\firmware\tama-passport`
- 构建产物：`build\FoloToy-AI-Passport.elf`（2026-12-07 20:31，与本次 PERF 实测固件同源）
- 方法：只读静态分析 + 构建产物符号表核对；**未改源码、未编译、未接触串口**
- 实测基线（用户提供，ANGEL 槽，24 441 帧，50 Hz）：
  `busy=1227 µs/帧，sim=791，con=151，paint=457 次，miss=11，max=64011 µs，gap=84000 µs，saveavg=21563 µs`

---

## 0. 结论摘要

1. **每帧最大的可省开销是 console_poll 的 151 µs**（PERF 的 `con` 字段，占 busy 的 12.3%）。空闲时它也在付这笔钱，因为 `fgetc(stdin)` 在 USB-Serial-JTAG 上单次成本很高。改成批量读或空转降频，可省约 110–145 µs/帧。
2. **第二是 lcd_sample 的 512 格扫描**。ROM 画面约 1 Hz 才变，98.1% 的帧（1−457/24441）矩阵完全没动，却每帧都跑完 32×16 次查表。加一条 160 B `memcmp` 快路径，估省 40–45 µs/帧。
3. **qbox 采样块（`digimon_app.c:4476-4504`）是纯死代码**：每帧做一次 `dg_vram()`（160 B memcpy + 5 次端口读）和一次 `dg_ram(0x209)`，结果 `s_qbox_hist` 只写不读、`ev3_wait` 被 `(void)` 丢弃。整块可删，估省 2–3 µs/帧。
4. **LVGL 20+ widget 全部打开，界面实际只用 canvas / image / label / obj**。`nm` 统计未用 widget 约 **32–33 KB text**，可裁；但**没有运行时初始化收益**（class 是静态数据），收益只在 flash 与编译时间。
5. **源码级死代码已经被链接器删干净了**：`render_icons`、`ICON_SEG`、`digimon_icons.h` 全部 sprite（50 KB 源数据）、`rom_apply_patch`、`ui_pixel.c`、`tamago_menu_font_14.c` 在最终 ELF 里**一个符号都没有**。删它们是编译时间/可维护性收益，**帧率收益为 0**，不要抱错期待。
6. **看起来可疑但必须保留**：`tama_icons.h` 的 8 套图标表、`tama_segmaps.h` 的 6 张段表、knock 检测链路、NVS 存档/年龄计数——全部有活引用，`nm` 可证。

---

## 1. 证据边界与估算口径

### 1.1 使用的证据

| 证据 | 命令 / 文件 | 用途 |
|---|---|---|
| 最终符号表 | `riscv32-esp-elf-nm.exe --size-sort -S --radix=d build\FoloToy-AI-Passport.elf`（4 209 个符号） | 判断符号是否真的进了镜像、每个符号多大 |
| 段表 | `riscv32-esp-elf-readelf.exe -S` | `.flash.text` / `.flash.rodata` / `.dram0.bss` 真实大小 |
| 链接脚本 map | `build\FoloToy-AI-Passport.map` | 归档成员、被丢弃的 section |
| 源码引用 | `rg` / `Select-String`，范围写明 | 判断"是否被引用" |
| 实测 | 用户提供的 PERF 输出 | `con` / `busy` / `sim` 等真实数字 |

实际段大小：

```
.flash.text     0x09B2EA = 635,626 B
.flash.rodata   0x0306E8 = 198,376 B
.dram0.data     0x001B7C =   7,036 B
.dram0.bss      0x007BD0 =  31,696 B
.iram0.text     0x010880 =  67,712 B
app bin                  909,152 B
```

> 注：`size` 工具报 bss=755,560 B 是把 `.flash.rodata` 的 NOBITS 占位段也算进去了；真实 `.dram0.bss` 只有 31.7 KB，不要被那个数字吓到。

### 1.2 估算口径

- C3 主频按 160 MHz，1 cycle = 6.25 ns。
- 简单循环体（load / compare / store）按 4–8 cycles/次；随机查表按 12–20 cycles/次。
- 所有"估"字标注的数字都是这样推出来的，**不是示波器实测**；与 PERF 实测冲突时以实测为准。
- `busy` 是墙钟时间，包含被 LVGL / audio / knock 任务抢占的时间；`sim` 是纯 `dg_step()` 调用时间。因此"省 X µs/帧"只应理解为**该代码路径自身消耗的 CPU 时间**，不保证 `busy` 同幅下降。

### 1.3 一个必须先说清的事实

`nm` 里"查不到"有三种原因：**没被调用（链接器删了）**、**被内联进调用者**、**被优化成常量**。
所以本报告把两件事分开写：

- **镜像级死代码**：`nm` 无符号、且源码里确实无人调用 → 删了 flash 不变，只有源码/编译收益。
- **运行期死代码**：符号在、每帧都在跑，但结果没人用 → 删了才有 µs/帧 收益。

---

## 2. 分级总表

> 分级：**A = 确定可删**（源码死代码/死状态，或结果无人使用）；**B = 可条件化**（bench/诊断工具，产品路径不需要）；**C = 建议保留**（有活引用，删了会坏）。

| # | 项目 | 位置 | 分级 | 关键证据 | 收益 | 风险 |
|---|---|---|---|---|---|---|
| A1 | qbox 采样块 | `digimon_app.c:4476-4504` | A | `s_qbox_hist` 只写不读；`ev3_wait` 被 `(void)`；`dg_vram()` 每帧 1 次 | 2–3 µs/帧 | 极低 |
| A2 | `s_a_vram_hash` / `s_a_vram_seen` | `digimon_app.c:228-229, 4358-4359` | A | `nm` 两符号均 dropped（只写不读）；注释声称"已恢复比较"，实际没有比较 | 每次 A 按 ~1 µs | 无 |
| A3 | `s_ev3_guard_until_us` / `s_ev3_reopen_us` / `s_knock_settle_us` | `digimon_app.c:453, 459, 432` | A | 全文件引用数 = 1（只有声明） | 0 | 无 |
| A4 | `render_icons` / `ICON_SEG` / `blit_slot` / `icon_bits` / `DG_IMG_DSC` / `ICON_OUTLINE` / `ICON_FILLED` | `digimon_app.c:107-136, 157-160, 1511-1569` | A | 函数带 `__attribute__((unused))` 且首行 `return`；`nm` 全部 dropped | flash 0（已删）；源码约 −90 行 | 低 |
| A5 | `main/core/digimon_icons.h`（198.8 KB / 529 行，16 个 56×28 sprite） | `digimon_app.c:36` include | A | `nm` 无 `dg_slot_*` / `dg_img_*`；唯一引用链是 A4 | flash 0；源码 −199 KB；编译更快 | 低 |
| A6 | `rom_apply_patch()` + `s_rom_patched` + `if (0 && ...)` | `digimon_app.c:866-900, 924-930` | A | 条件恒假；`nm` 两符号均 dropped | flash 0；源码 −35 行 | 低（git 留底） |
| A7 | `main/ui_pixel.c`（150 行）/ `main/ui_pixel_math.c`（11 行） | 未进 `main/CMakeLists.txt` | A | 全仓 grep：main 代码 0 处 include；只有自身与 `tests/` 引用 | flash 0 | 低（需同步删测试或移桩） |
| A8 | `assets/fonts/tamago_menu_font_14.c`（104 418 B / 1755 行） | 未进任何 CMakeLists | A | 全仓 grep `tamago_menu_font` 仅命中定义本身；`nm` dropped | flash 0；源码 −102 KB | 无 |
| A9 | core 里 14 个只定义未调用的 API | `digimon_core.c:1184-1185, 2836, 2925-2943, 2951, 2962-2973, 2991` | A | 引用计数 = 1；`nm` 已 dropped | flash 0；API 面收窄 | 低 |
| B1 | `AUTOH` / `AUTOHR`（`dg_tap_auto*` + `g_auto_snap` 1 304 B） | `digimon_core.c:2804-2903`；`dg_step` 每步调用 | B | 产品路径从不设置 `g_tap_auto`；每步一次 load+branch | 5–10 µs/帧 + 1.3 KB RAM | 中（失去现场调试） |
| B2 | `EVLOG` / `ev_add`（`s_evlog` 3 584 B + 512 B） | `digimon_app.c:476-492` | B | 只有 `EVLOG` 命令读；写点在 knock/PRED | 4 KB RAM；knock 时省一次 `vsnprintf` | 中（失去取证） |
| B3 | `PRED` / `QFORCE` / `DRIVE` / `WATCH` / `BENCH` / `PEEK` / `POKE` / `KJT` / `TAPM` / `TAPG` / `KTH` | `digimon_app.c:2503-2778` | B | 全是 console bench 命令；产品运行不进入 | console_poll 体积（13 KB 的一部分） | 中 |
| B4 | `MIC` 命令 + `s_mic_buf`（8 000 B） | `digimon_app.c:403, 2507-2547` | B | 只被 MIC 命令使用 | 8 KB RAM | 低 |
| B5 | `s_pf_*` 帧统计 | `digimon_app.c:293-304, 4225, 4810-4821` | B | 只有 `PERF` 命令读 | 1–2 µs/帧 + 少量 flash | 低（失去 PERF） |
| C1 | `tama_icons.h` 8 套图标（288 KB） | `tama_icons.h:3149` 表 | C | `TAMA_ICONS[8]` 被 `icons_setup` / `icons_sample` 使用；`nm` 8 张表全部 linked | — | 删了 8 模型里 7 个没图标 |
| C2 | `tama_segmaps.h` 6 张段表（22 KB） | `tama_segmaps.h:11-124` | C | `tama_models.h:26-33` 8 个模型全引用；`nm` 6 张表全部 linked | — | 删了部分模型显示错乱 |
| C3 | knock 检测链路（`knock_task` / `dg_tap_service`） | `digimon_app.c:4092-4143`；`digimon_core.c:2905-2922` | C | 产品功能（敲壳驱赶 predator），ANGEL 槽 `s_knock_gate=1` | — | 删了功能消失 |
| C4 | `save_task` / `save_snapshot` | `digimon_app.c:1206-1270` | C | 把 35–75 ms NVS 冻结移出帧循环 | — | 删了回到卡顿 |
| C5 | `#ifdef DG_SIM_UART0_INPUT` 分支 | `digimon_app.c:41-50, 518-526, 1485-1496, 4832-4845, 4861-4883` | C | 设备构建不定义（`main/CMakeLists.txt:20` 默认 OFF） | 0（未编译） | — |
| C6 | `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE` | `sdkconfig` | C | 只在断言失败时执行；关掉省 1–2 KB flash | ≈0 | 失去崩溃定位 |

---

## 3. 每帧固定开销逐项

> 顺序按用户给的清单。`dg_task` 主循环在 `digimon_app.c:4224-4847`。

| 项目 | 位置 | 每帧实际动作 | 实测/估算成本 | 结论 |
|---|---|---|---|---|
| `console_poll` | `2473-3112`，循环在 `2477` | 空闲时 1 次 `fgetc(stdin)`；有数据时最多 32 次 | **实测 151 µs/帧**（`con`） | **最大可省项**，见 3.1 |
| `vram_hash` | `3925-3933`，调用点 `2463/4358/4617` | 常态不调用；A 按下、A+C 活动期才跑 | 160 B FNV ≈ 1 µs/次 | 4358 那次结果没人读，见 A2 |
| `icons_sample` | `3939-3955`，调用 `4777` | 1 次 `dg_vram()` + 最多 10 次查表 | 估 1–2 µs | 可与 lcd_sample 合并 |
| `lcd_sample` | `1351-1385`，调用 `4775` | 1 次 `dg_vram()` + 512 格逐格比较 | 估 **45–50 µs** | **第二大可省项**，见 3.2 |
| `toast_tick` | `2446-2454`，调用 `4801` | 一次指针/时间比较，常态直接 return | <0.1 µs | 保留 |
| `boot_assist_tick` | `2362-2404`，调用 `4668` | 首行 `if (!s_bootassist_armed) return;` | <0.1 µs | 保留（bench 用） |
| qbox 采样 | `4476-4504` | 1 次 `dg_vram_len()` + 1 次 `dg_vram()` + 1 次 `dg_ram()` | 估 2–3 µs | **纯死，删** |
| `s_pf` 统计累积 | `4225/4267/4810-4821` | 2 次 `esp_timer_get_time()` + 约 8 次加法/比较 | 估 1–2 µs | 可条件化 |
| predator 分支 | `4430-4468` | `s_pred_period_us == 0`，一次比较跳过 | ≈0 | 保留 |
| knock 分支 | `4505`、`4555-4561` | 一次 volatile load；ANGEL 下 `s_knock_jit_state != knock_mode` 短路 | <0.5 µs | 保留（产品功能） |
| audio fill | `fill_audio 4167-4193`、`audio_task 4145-4165`、`knock_task 4092-4143` | 320 采样生成 + 320 采样峰值扫描 + 320 采样麦克风扫描 | 估 16 + 16 + 16 = **约 48 µs CPU/帧**（分散在 3 个任务） | 可优化峰值传递，见 3.3 |
| LVGL 调用 | `4775-4795` | 只有 `lcd_dirty` / `icon_dirty` / `batt_due` 才上锁；457/24441 帧重绘 | 平均 <10 µs；单次全屏重绘可达 64 ms | 保留；`max=64011` 是低频尖峰，不是每帧成本 |

### 3.1 console_poll：151 µs/帧

**代码**（`2473-2480`）：

```c
static void console_poll(void)
{
    static char line[64];
    static size_t n;
    for (int i = 0; i < 32; i++) {
        int c = con_getc();          // con_getc() = fgetc(stdin)
        if (c < 0) break;
        ...
```

**关键事实**：空闲时循环第一次 `fgetc` 就返回 EOF 并 `break`，也就是说 **151 µs 是"一次空读 fgetc"的成本**，不是 32 次。`fgetc` 走 newlib 锁 + VFS + USB-Serial-JTAG 驱动，在无数据时会做一次 FIFO/状态轮询，单次 150 µs 量级是合理的（推测，未反汇编核实）。

**方案 A（低风险，推荐先做）**：连续 4 帧 EOF 后，改为每 4 帧才 poll 一次。

```c
static int s_con_idle;   /* 连续空帧数 */
static int s_con_skip;   /* 降频计数器 */

static void console_poll(void)
{
    if (s_con_idle >= 4 && (++s_con_skip & 3)) return;   // 空闲：每 4 帧才试一次
    for (int i = 0; i < 32; i++) {
        int c = con_getc();
        if (c < 0) { s_con_idle++; break; }              // 空读只付 1 次
        s_con_idle = 0;
        ...
    }
}
```

空闲时稳态是每 4 帧 1 次 `fgetc`（151/4 ≈ 38 µs/帧）；一旦读到第一个字节，`s_con_idle` 归零，本帧继续按 32 次读，ROMIN 上传不受影响。`s_con_idle` 是 `static`，需要放在函数外的文件作用域（或 `static` 局部也可以，但 `s_con_skip` 同理）。

- 收益：**约 113 µs/帧**（151 → 38），占 busy 9.2%。
- 风险：ROM 上传（`ROMIN`）时若恰好落在"跳过帧"，最多多等 4 帧（80 ms）；USB FIFO 64 B，主机端 `stdio` 写会自然流控，不会丢字节。**需真机跑一次 ROMIN 回归**。

**方案 B（更彻底）**：绕开 stdio，直接批量读驱动。

```c
#include "driver/usb_serial_jtag.h"
uint8_t buf[64];
int n = usb_serial_jtag_read_bytes(buf, sizeof buf, 0);  // 非阻塞
```

一次驱动调用拿最多 64 B，151 µs → 约 5 µs，且上传吞吐提高 32 倍。风险：stdout 与 stdin 共用同一驱动但读写 FIFO 独立；需要确认 `usb_serial_jtag` 驱动已安装（当前用 `fgetc` 说明 VFS 已挂）。改动比 A 大，建议第二批。

### 3.2 lcd_sample：512 格扫描

**代码**（`1351-1371`）：每帧对 32×16 个格点做 `s_seg[r][c]` 查表、从 `v[byte]` 取位、与 `s_last_pic` 比较。

**证据**：`paint=457` / 24 441 帧 = 1.87%，即 **98.1% 的帧画面完全没变**，但每帧仍跑满 512 次。

**方案：160 B `memcmp` 快路径**

```c
static uint8_t s_vram_shadow[DG_VRAM_TOTAL];
static uint32_t s_vram_shadow_len;

static bool lcd_sample(void)
{
    const uint8_t *v = dg_vram();
    const uint32_t vlen = dg_vram_len();
    if (s_pic_valid && vlen == s_vram_shadow_len &&
        memcmp(v, s_vram_shadow, vlen) == 0) {
        return false;                       // 矩阵没动，512 格全部跳过
    }
    memcpy(s_vram_shadow, v, vlen);
    s_vram_shadow_len = vlen;
    ...原有 512 格逻辑...
}
```

- 收益：静止帧从 512 次查表（估 48 µs）降到 160 B `memcmp`（约 0.3 µs），**平均约 45 µs/帧**。
- 风险：低。必须保留 `s_pic_valid == false` 时禁用快路径（模型切换/玻璃清空）；`vlen` 变化（LCD 全亮/全灭）时也要失效。`s_icon_stale` / `s_icon_state` 的现有逻辑不受影响。

### 3.3 audio：三处 320 采样扫描

| 位置 | 任务 | 动作 | 估成本 |
|---|---|---|---|
| `fill_audio` `4167-4193` | `dg_task`（优先级 5） | 320 次相位累加生成方波；静音时 `memset` 640 B | 16 µs（有声）/2 µs（静音） |
| `audio_task` `4145-4165` | `dg_audio`（4） | 320 次取绝对值求峰值，决定是否 mute 麦克风 | 16 µs |
| `knock_task` `4092-4143` | `dg_knock`（3） | 320 次取绝对值 + 过阈值计数 | 16 µs |

**可做的合并**：`fill_audio` 生成时就知道 `level`，峰值必然是 `|level|`（方波）或 0，可直接把峰值随 block 传给 `audio_task`，省掉第二遍 320 次扫描：

```c
typedef struct { int16_t pcm[AUDIO_SAMPLES]; uint16_t peak; } audio_block_t;
```

- 收益：约 16 µs/帧 CPU。
- 风险：低。`audio_task` 里 `peak >= 200` 的阈值判断逻辑不变。

另外 `fill_audio` 每帧做 4 次 `double` 运算（`dg_sound_freq()` / `dg_sound_amp()` / `amp*100.0` / `f/AUDIO_HZ*2^32`）。C3 无 FPU，double 是软件浮点，估 3–5 µs/帧。可把 `dg_sound_freq/amp` 加一对整数访问器（`dg_sound_freq_mhz()` 之类），收益 3–5 µs，风险低但改动跨 core/app 两个文件。

### 3.4 每帧 `dg_vram()` 次数

`dg_vram()` 每次做 `memcpy(vram_out, vram, 160)` + 5 次 `dg_port_read()`（`digimon_core.c:2741-2751`）。

| 调用点 | 频率 | 结果用途 |
|---|---|---|
| `lcd_sample` `1353` | 每帧 | 脏检测（必需） |
| `icons_sample` `3945` | 每帧 | 图标位（必需） |
| qbox 块 `4480` | 每帧 | **只写 `s_qbox_hist`，无人读** |
| `QFORCE` `4264` | 仅 `s_qforce` 时 | bench |
| `vram_hash` `3927` | A 按下 / A+C 活动 | 和弦判定 |

- 删 qbox 那次：−1 次 memcpy + 5 次 port read ≈ **1.2 µs/帧**。
- 合并 lcd_sample 与 icons_sample：把 `v`/`vlen` 作为参数传进去，−1 次 memcpy ≈ **0.5 µs/帧**。
- 两项合计约 **1.7 µs/帧**，收益不大，但改动很小。

---

## 4. 未使用 / 只在调试路径使用的代码

### 4.1 已确认不在镜像里的源码死代码

判定方法：`nm` 无符号 + 源码引用链闭合。

| 符号 | 源码位置 | 引用链 | `nm` |
|---|---|---|---|
| `render_icons` | `1539-1569` | 无人调用；函数体首行 `return` | dropped |
| `ICON_SEG[8][2]` | `157-160` | 只被 `render_icons` 用 | dropped |
| `blit_slot` | `1524-1537` | 只被 `render_icons` 用 | dropped |
| `icon_bits` | `1511-1522` | 只被 `render_icons` 用 | dropped |
| `DG_IMG_DSC` / `dg_img_*` / `ICON_OUTLINE` / `ICON_FILLED` | `107-136` | 只被 `render_icons` 用 | dropped |
| `dg_slot_*`（16 个 56×28 RGB565 sprite，约 50 KB 源数据） | `main/core/digimon_icons.h` | 只被上面的宏引用 | dropped |
| `rom_apply_patch` / `s_rom_patched` | `866-900` | 调用点被 `if (0 && ...)` 关掉（`924`） | dropped |
| `ui_pixel_*` | `main/ui_pixel.c` | 不在 `main/CMakeLists.txt`，main 代码 0 处 include | dropped |
| `tamago_menu_font_14` | `assets/fonts/tamago_menu_font_14.c` | 全仓 0 处引用，不在任何 CMakeLists | dropped |
| `dg_event3_guard` / `dg_event3_guard_on` | `digimon_core.c:1184-1185` | 引用数 = 1 | dropped |
| `dg_tap_knock` | `digimon_core.c:2836` | 引用数 = 1 | dropped |
| `dg_npc` / `dg_sp` / `dg_flags` / `dg_dbg_state` | `digimon_core.c:2925-2943` | 引用数 = 1 | dropped |
| `dg_sound_active` / `dg_ik0_pending` | `digimon_core.c:2951, 2991` | 引用数 = 1 | dropped |
| `dg_set_osc1_speed` / `dg_get_osc1_speed` | `digimon_core.c:2962-2973` | 引用数 = 1 | dropped |
| `dg_set_rom_ptr` / `dg_set_rom_len` | `digimon_core.c:2637-2645` | 引用数 = 1 | dropped |
| `dg_tap_cancel` / `dg_tap_snap_clear` | `digimon_core.c:2847, 2876` | 引用数 = 1 | dropped |
| `dg_rom_store_next` / `dg_rom_store_slots` | `dg_rom_store.c` | 引用数 = 1 | dropped |

**收益说明**：这些删掉**不会减小固件**（链接器已经删了）。收益是：
- `digimon_icons.h` 199 KB + `tamago_menu_font_14.c` 102 KB + `ui_pixel*.c` 5 KB 从编译输入里消失 → 全量编译更快、grep 更干净；
- `render_icons` 的注释与 `ICON_SEG` 会误导后来的人以为"图标带还在用"（`4479` 的注释就明确说它属于 retired 路径）。

### 4.2 运行期死状态（符号在，每帧在写，没人读）

| 状态 | 位置 | 引用 | `nm` | 说明 |
|---|---|---|---|---|
| `s_qbox_hist` | `465`，写于 `4482` | 只写 | linked（2 B） | 8 位移位历史，从未参与判断 |
| `ev3_wait` | `4495`，`(void)ev3_wait` 在 `4503` | 计算后丢弃 | 局部变量 | 每帧一次 `dg_ram(0x209)`，纯浪费 |
| `s_a_vram_hash` / `s_a_vram_seen` | `228-229`，写于 `4358-4359` | 只写 | **dropped**（被优化器整体消除） | 注释 `4585` 说"已恢复比较"，实际没有比较；A 按下时算的 160 B FNV 白算（优化器已删，所以真实成本也为 0，但源码逻辑是假的） |
| `s_ev3_guard_until_us` / `s_ev3_reopen_us` / `s_knock_settle_us` | `432/453/459` | 引用数 = 1 | dropped | event-3 guard 删除后的残留 |
| `s_icon_state` | `161` | 写于 reset / `render_icons`（死） | **dropped** | 只被死函数读 |
| `s_icon_stale` | `162` | 写于 `1475/3197/4038/4083`，读它的只有 `render_icons` | **dropped** | 每次 `lcd_paint` 写一个没人读的 flag |

### 4.3 历史符号核对

| 用户提到的符号 | 结论 |
|---|---|
| `activity_sample` | **源码中已不存在**。全仓 grep 只命中 `digimon_core.c:2759` 的一句注释。无需处理。 |
| `ram_match` | **源码中已不存在**。全仓 0 命中。无需处理。 |
| `render_icons` | 存在，死代码，见 4.1。 |
| `ICON_SEG` | 存在，死代码，见 4.1。 |
| predator 死路径 | `rom_apply_patch` 死（4.1）；`s_ev3_guard/reopen` 死（4.2）；`PRED` 时钟默认关闭（`s_pred_period_us=0`，`191`），每帧只花一次比较；knock 链路是活的，不要删。 |

### 4.4 只在调试路径使用、但仍在镜像里跑的代码

| 功能 | 入口 | 每帧/每步成本 | 建议 |
|---|---|---|---|
| `AUTOH` / `AUTOHR`（冻结/回放 predator 瞬间） | `console_poll 2556-2573`；core `dg_tap_auto*` | `dg_step` 每步一次 `if (!g_tap_auto)`；约 5–10 µs/帧 + `g_auto_snap` 1 304 B | 条件化到 `DG_BENCH_HOOKS`；产品固件不编 |
| `EVLOG` 环形日志 | `476-492`；`ev_add` 调用点 `4138/4462/4523` | 只在 knock/PRED 时一次 `vsnprintf`；常态 0 | 条件化；省 4 KB RAM |
| `PRED` 时钟 | `4430-4468` | 默认 0，一次比较 | 保留（bench 需要） |
| `QFORCE` | `4263-4265` | 默认 0，一次比较 | 保留 |
| `DRIVE` 状态机 | `4705-4750` | 默认 `s_drive_step=-1`，一次比较 | 保留 |
| `WATCH` 采样 | `4691-4701` | 默认 `-1`，一次比较 | 保留 |
| `BENCH` / `PEEK` / `POKE` / `GATE` / `KJT` / `TAPM` / `TAPG` / `KTH` | `console_poll` 内 | 只在命令执行时 | 保留（PC 工具/现场调试） |
| `MIC` 命令 | `2507-2547` | 只在命令执行时；占 8 KB RAM | 可条件化省 RAM |

> 说明：这些不是"每帧拖慢项"，除 `AUTOH` 的每步检查外，常态成本都是 1 次比较。把它们列为 B 级是为了**减 RAM/减 flash/减每步分支**，不是为了帧率。

---

## 5. 数据结构与内存

### 5.1 LVGL 组件：开了 20+，用了 4 个

**实际使用的 LVGL API 全集**（从 `digimon_app.c` 提取，去重）：

```
lv_canvas_create / lv_canvas_set_buffer
lv_image_create / lv_image_set_src / lv_image_set_scale / lv_image_set_antialias
lv_label_create / lv_label_set_text / lv_label_set_text_fmt
lv_obj_create / lv_obj_align / lv_obj_align_to / lv_obj_set_pos / lv_obj_set_size
lv_obj_set_style_* / lv_obj_add_flag / lv_obj_remove_flag / lv_obj_invalidate*
lv_mem_monitor / lv_screen_active / lv_display_*
```

**没有**任何 `lv_chart_*`、`lv_calendar_*`、`lv_scale_*`、`lv_spinbox_*`、`lv_textarea_*`、`lv_table_*`、`lv_arc_*`、`lv_bar_*`、`lv_slider_*`、`lv_switch_*`、`lv_checkbox_*`、`lv_dropdown_*`、`lv_roller_*`、`lv_keyboard_*`、`lv_list_*`、`lv_menu_*`、`lv_msgbox_*`、`lv_tabview_*`、`lv_led_*`、`lv_line_*`、`lv_spinner_*`。

**但它们在镜像里**：`nm` 能查到 `lv_chart_class`、`lv_bar_anim`、`lv_textarea_add_text`、`lv_calendar_*` 等符号。原因是 `lv_theme_default` 引用了每个 widget 的 class 对象，class 里的构造/析构/事件回调又把对应 `.o` 的部分代码拉进来。所以"只用 4 个 widget"不等于"其它 widget 不占空间"。

**未用 widget 的 text 占用**（`nm` 前缀求和，上限值）：

| 前缀 | text | 前缀 | text |
|---|---:|---|---:|
| `lv_chart*` | 4 828 B | `lv_arc*` | 2 948 B |
| `lv_buttonmatrix*` | 2 840 B | `lv_dropdown*` | 2 682 B |
| `lv_roller*` | 2 222 B | `lv_slider*` | 1 834 B |
| `lv_spinbox*` | 1 270 B | `lv_checkbox*` | 1 112 B |
| `lv_table*` | 1 106 B | `lv_led*` | 1 098 B |
| `lv_scale*` | 1 092 B | `lv_bar*` | 1 082 B |
| `lv_calendar*` | 868 B | `lv_line*` | 878 B |
| `lv_tabview*` | 922 B | `lv_keyboard*` | 794 B |
| `lv_switch*` | 572 B | `lv_spinner*` | 228 B |
| `lv_tileview*` | 110 B | `lv_win*` | 148 B |
| **合计** | | | **约 32–33 KB** |

参考：LVGL 全部 text 为 252 632 B，其中 `lv_draw*` 131 356 B、`lv_obj*` 28 270 B、`lv_theme*` 10 600 B、`lv_label*` 5 308 B、`lv_image*` 4 720 B。所以裁掉未用 widget 大约能减 **32 KB / 909 KB = 3.5%** 的 app 体积。

**必须诚实说明的两点**：
1. **没有运行时初始化收益**。LVGL 的 widget class 是静态数据，`lv_init()` 不会"初始化 chart/calendar"。关掉它们只省 flash 和编译时间；`lv_theme_default_init`（10 KB）仍要保留，因为 label/obj 的样式来自它。
2. **RAM 收益为 0**。当前 `CONFIG_LV_USE_CLIB_MALLOC=y`，widget 走 heap，`LV_MEM_SIZE_KILOBYTES=64` 只是 hint（`sdkconfig.defaults:38` 已注明）。关 widget 不减 `.bss`。

### 5.2 RAM 里的大块

| 符号 | 大小 | 用户 | 建议 |
|---|---:|---|---|
| `s_mic_buf` | 8 000 B | 仅 `MIC` 命令（`2507`） | 条件化到 `DG_BENCH_HOOKS`，省 8 KB |
| `s_save_buf` | 4 096 B | `save_slot` / `load_slot` / 导入导出 | 保留 |
| `s_save_snap` | 4 096 B | off-loop 快照 | 保留 |
| `s_evlog` + `s_evlog_us` | 3 584 + 512 B | 仅 `EVLOG` | 条件化，省 4 KB |
| `xIsrStack` | 1 536 B | FreeRTOS | 保留 |
| `g_auto_snap` | 1 304 B | `AUTOH` 快照 | 条件化，省 1.3 KB |
| `s_tap_pcm` | 640 B | knock | 保留（产品功能） |
| `s_last_pic` | 512 B | lcd 脏检测 | 保留 |

`.dram0.bss` 总计 31 696 B。若把 MIC + EVLOG + AUTOH 都条件化，可省约 **13.3 KB（42%）**，对 C3 的 400 KB SRAM 是实打实的余量。

---

## 6. 编译与启动开销

### 6.1 编译选项

| 项 | 当前 | 评价 |
|---|---|---|
| `CONFIG_COMPILER_OPTIMIZATION_PERF=y` | 已开 | 正确。`sdkconfig.defaults:46` 的注释解释了 -O0 陷阱 |
| `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE=y` | 已开 | **建议保留**。断言只在失败时执行，帧率收益 ≈ 0；关掉省 1–2 KB flash，但 crash 时少一层信息 |
| `CONFIG_COMPILER_ASSERT_NDEBUG_EVALUATE=y` | 已开 | 保留 |
| `CONFIG_COMPILER_STACK_CHECK_MODE_NONE=y` | 已关 | 保留（开了每函数入口多几条指令） |
| `CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY=y` | 已开 | 保留（诊断价值） |

### 6.2 日志

| 项 | 位置 | 成本 | 建议 |
|---|---|---|---|
| `CONFIG_LOG_DEFAULT_LEVEL=3`（INFO） | `sdkconfig` | 每 5 s 一行 alive（`4825-4831`）；启动 16 行 `lcd` 图（`4216-4221`）；`lcd_sample` 变化时无日志 | **保留 INFO**。每 5 s 一行约 60 B，12 B/s，格式化成本 <50 µs/5 s，不是拖慢项 |
| first frame 16 行 LCD 日志 | `4216-4221` | 启动一次，约 16 次 `ESP_LOGI` → 串口 ~1 KB | 可降到 DEBUG，收益 <10 ms 启动时间；不影响帧率 |
| `alive` 每 5 s | `4825` | `s_frames % 250`，一次取模 + 分支 | 可条件化到 `DG_PERF`，收益 ≈0 |

**结论**：日志不是拖慢项。用户怀疑的"每 5s alive 日志"和"first frame 16 行 lcd 日志"都只在低频/启动发生。真正该动的是 console 的读，不是 log 的写。

### 6.3 启动路径

| 项 | 位置 | 成本 | 建议 |
|---|---|---|---|
| `bsp_i2c_scan()` | `main.c:22` | 0x08–0x77 共 112 个地址 × `i2c_master_probe(..., 50 ms)`；NACK 通常快，最坏 5.6 s | 生产固件可去掉，省数毫秒到数十毫秒启动 + 一串日志。风险：现场排障少一个手段 |
| CW2017 profile 写入 | `bsp_battery.c:93-116` | 首次（UPDATE_FLAG 未置）约 200 次 I2C 事务 + 2 次 20 ms 延时 ≈ 200 ms | 保留（电芯校准必需） |
| `tama_skin` mmap | `tama_skin.c:46` | 一次 153.6 KB mmap | 保留 |
| `LVGL` 初始化 | `bsp_display_lvgl.c:72-125` | 一次 port init + 25.6 KB DMA buffer | 保留 |

---

## 7. 重复 / 低效实现

| 项 | 位置 | 现状 | 优化 | 收益 | 风险 |
|---|---|---|---|---|---|
| 每帧 3 次 `dg_vram()` | `1353`、`3945`、`4480` | 每次 160 B memcpy + 5 次 port read | 删 qbox 那次；lcd/icons 共用一次 | 约 1.7 µs/帧 | 低 |
| `lcd_sample` 与 `icons_sample` 重复遍历 | `1358-1371`、`3948-3952` | 两个函数各扫一遍 | 图标位可在 lcd 循环里顺带取（`tbl[i].byte < 160`） | 约 1 µs/帧 | 低 |
| `vram_hash` 与 `lcd_sample` 重复扫描 | `3925-3933` | 和弦期间每帧 160 B FNV | 和弦期间直接复用 `lcd_sample` 的 shadow 比较结果（`memcmp != 0` 即画面变了） | 和弦期 1 µs/帧 | 低 |
| `battery_sample` 每 30 s I2C | `3645`、`4781` | 在帧循环里调 `bsp_battery_soc()`（锁外），单次 1–2 ms | 可移到 `save_task` 同类的低优先级任务；或接受 | 30 s 一次的 1–2 ms 尖峰 | 低 |
| `save_snapshot` 每 180 s CRC | `1206-1226` | 1 304 B memcpy + CRC32 | 可忽略：约 10 µs / 180 s = 0.00006 µs/帧 | ≈0 | — |
| `fill_audio` 峰值二次扫描 | `4151-4156` | `audio_task` 再扫 320 次 | 生成时把 peak 随 block 传过去 | 16 µs/帧 | 低 |
| 每帧 7 次 `esp_timer_get_time()` | `4233/4664/4672/4683/4779/4797/4810` | 每次约 0.2 µs | 可合并取一次 `now` 传给各判断 | 约 1 µs/帧 | 低 |
| `xQueueReceive` 每帧一次空检查 | `4275` | FreeRTOS 队列空检查有临界区 | 可用 `uxQueueMessagesWaiting` 先判空（收益有限） | <1 µs | 低 |

---

## 8. 文件级冗余

> 搜索范围：`firmware/tama-passport/{main,components/bsp/src,CMakeLists.txt,main/CMakeLists.txt,sdkconfig,sdkconfig.defaults,dependencies.lock}`；排除 `docs/`、`tools/`、`tests/`（按要求不算固件）。

| 文件 | 大小 / 行数 | 是否进 CMakeLists | 引用证据 | 结论 |
|---|---|---|---|---|
| `main/ui_pixel.c` | 4.9 KB / 150 行 | **否**（`main/CMakeLists.txt:6` 的 SRCS 只有 5 个 .c） | 全仓 grep `ui_pixel`：main 代码 0 处 include；仅自身 + `tests/test_ui_pixel_math.c` / `tests/demo_stubs` | 死文件，可删（或移到 tests） |
| `main/ui_pixel_math.c` | 0.3 KB / 11 行 | **否** | 同上；`tests/test_ui_pixel_math.c` 引用 | 死文件，可删 |
| `assets/fonts/tamago_menu_font_14.c` | 104 418 B / 1755 行 | **否**（根 CMakeLists 无 `add_subdirectory(assets)`） | 全仓 grep `tamago_menu_font`：仅命中定义 `assets/fonts/tamago_menu_font_14.c:1749`；`nm` dropped | 死文件，可删 |
| `main/core/digimon_icons.h` | 198.8 KB / 529 行 | 被 `digimon_app.c:36` include | `nm` 无 `dg_slot_*` / `dg_img_*` / `ICON_*` | 随 4.1 一起删；删后同时删 `DG_IMG_DSC`/`ICON_OUTLINE`/`ICON_FILLED`/`render_icons`/`ICON_SEG` |
| `main/tama_icons.h` | 288.2 KB / 3 149 行 | 被 `digimon_app.c:39` include | `TAMA_ICONS[8]` 被 `icons_setup:3888` / `icons_sample:3944` 使用；`nm` 8 张表全部 linked | **保留**（8 个模型都要用） |
| `main/tama_segmaps.h` | 22.4 KB / 124 行 | 被 `tama_models.h` include | `tama_models.h:26-33` 8 个模型全引用；`nm` 6 张表全部 linked | **保留** |
| `main/tama_skin.c` | 2.5 KB / 82 行 | 是 | `tama_skin_load/dsc/pixel` 均有调用 | 保留 |
| `main/dg_rom_store.c` | 10.8 KB / 355 行 | 是 | 大部分 API 在用；`dg_rom_store_next` / `_slots` 引用数 = 1 | 保留文件，删 2 个未用函数 |
| `components/bsp/src/bsp_display_rounding.c` | 2.0 KB / 57 行 | 是 | `bsp_display_lvgl.c:4` include + `rounded_flush_event` 调用 | 保留 |
| `components/bsp/src/bsp_es8311_sleep_check.c` | 0.7 KB / 14 行 | 是 | `bsp_audio.c:193-198` 使用 | 保留 |
| `main/roms/*.bin` | — | 不进固件 | `main/CMakeLists.txt:1-4` 注释明确 | 与固件冗余无关（是上传源） |

**没有发现"某个 .c 根本没进 CMakeLists"的其他情况**：`main` 下 5 个 .c 全在；`components/bsp` 下 8 个 .c 全在。

---

## 9. sdkconfig 具体改动

> 重要：`sdkconfig.defaults` 里没有这些 `LV_USE_*` 项，当前值是 LVGL Kconfig 的默认（全开）。**只改 `sdkconfig` 不够**——删掉 sdkconfig 重新生成会全部回来。必须同时写进 `sdkconfig.defaults`。

### 9.1 建议关闭（界面未使用，`nm` 已证明只有 class/事件回调被 theme 拉进来）

```ini
# --- LVGL widgets: 界面只用 canvas / image / label / obj ---
CONFIG_LV_USE_ARC=n
CONFIG_LV_USE_ARCLABEL=n
CONFIG_LV_USE_BAR=n
CONFIG_LV_USE_BUTTON=n
CONFIG_LV_USE_BUTTONMATRIX=n
CONFIG_LV_USE_CALENDAR=n
CONFIG_LV_USE_CALENDAR_HEADER_ARROW=n
CONFIG_LV_USE_CALENDAR_HEADER_DROPDOWN=n
CONFIG_LV_USE_CHART=n
CONFIG_LV_USE_CHECKBOX=n
CONFIG_LV_USE_DROPDOWN=n
CONFIG_LV_USE_IMAGEBUTTON=n
CONFIG_LV_USE_KEYBOARD=n
CONFIG_LV_USE_LED=n
CONFIG_LV_USE_LINE=n
CONFIG_LV_USE_LIST=n
CONFIG_LV_USE_MENU=n
CONFIG_LV_USE_MSGBOX=n
CONFIG_LV_USE_ROLLER=n
CONFIG_LV_USE_SCALE=n
CONFIG_LV_USE_SLIDER=n
CONFIG_LV_USE_SPAN=n
CONFIG_LV_USE_SPINBOX=n
CONFIG_LV_USE_SPINNER=n
CONFIG_LV_USE_SWITCH=n
CONFIG_LV_USE_TEXTAREA=n
CONFIG_LV_USE_TABLE=n
CONFIG_LV_USE_TABVIEW=n
CONFIG_LV_USE_TILEVIEW=n
CONFIG_LV_USE_WIN=n
CONFIG_LV_USE_QRCODE=n
CONFIG_LV_USE_OBSERVER=n
CONFIG_LV_USE_ANIMIMG=n
CONFIG_LV_USE_THEME_SIMPLE=n
```

### 9.2 必须保留

```ini
CONFIG_LV_USE_CANVAS=y        # 玻璃矩阵
CONFIG_LV_USE_IMAGE=y         # 皮肤 / 图标
CONFIG_LV_USE_LABEL=y         # 菜单 / HUD / NO ROM
CONFIG_LV_USE_THEME_DEFAULT=y # label/obj 的默认样式
CONFIG_LV_USE_FLEX=y          # 当前没用 layout，但关掉收益小、风险不必要
CONFIG_LV_USE_GRID=y
CONFIG_LV_USE_FONT_PLACEHOLDER=y
CONFIG_LV_FONT_MONTSERRAT_14=y
CONFIG_LV_FONT_MONTSERRAT_20=y
```

### 9.3 预计效果

| 指标 | 当前 | 改动后（估） |
|---|---:|---:|
| `.flash.text` | 635 626 B | 约 603 KB（−32 KB） |
| app bin | 909 152 B | 约 877 KB |
| 运行时初始化 | — | 不变（class 是静态数据） |
| RAM | — | 不变（clib malloc） |
| 编译时间 | — | 略降 |

> 验证方式：改动后 `idf.py size` 对比 `.flash.text`，再真机回归：菜单 7 行、ROM 子列表 9 行、图标 8 个、HUD 电量、NO ROM 提示、SHOT 截图。这些全部只依赖 obj/label/image/canvas，理论上不受影响；但 LVGL 的 theme 在缺少某些 class 时行为可能有边缘差异，必须上机看一眼。

---

## 10. 低风险第一批（≤10 项，可直接实施）

按"收益/风险"排序。每项都给了验收方法。

| # | 改动 | 位置 | 预计收益 | 验收 |
|---|---|---|---|---|
| 1 | 删 qbox 采样块 + `s_qbox_hist` 声明 | `digimon_app.c:465, 4476-4504` | 2–3 µs/帧 | 编译通过；`PERF` busy 略降；knock/predator 行为不变 |
| 2 | 删三个死变量 `s_ev3_guard_until_us` / `s_ev3_reopen_us` / `s_knock_settle_us` | `453, 459, 432` | 0（清洁源码） | 编译无 warning |
| 3 | 删 `s_a_vram_hash` / `s_a_vram_seen` 及 `4358-4359` 的赋值 | `228-229, 4358-4359` | 0（`nm` 已证明被优化掉） | A 键单击/长按行为不变 |
| 4 | `lcd_sample` 加 160 B `memcmp` 快路径 | `1351-1385` | **约 45 µs/帧** | 静止画面 `PERF paint` 次数不变；切模型/NO ROM 后首帧能重绘 |
| 5 | `console_poll` 空转降频（连续 4 帧 EOF 后每 4 帧 poll） | `2473-2479` | **约 110 µs/帧** | 真机 `ROMIN` 上传 32 KB 成功、耗时不超过原来的 1.5 倍；`PERF con` 下降 |
| 6 | 合并 `lcd_sample`/`icons_sample` 的 `dg_vram()` 调用 | `1353, 3945, 4775-4777` | 约 1 µs/帧 | 图标随画面变化正常 |
| 7 | 删 `render_icons` / `ICON_SEG` / `blit_slot` / `icon_bits` / `DG_IMG_DSC` / `ICON_OUTLINE` / `ICON_FILLED` + `#include "digimon_icons.h"` + 删 `main/core/digimon_icons.h` | `36, 107-136, 157-160, 1511-1569` | flash 0；源码 −199 KB；编译更快 | 编译通过；界面无变化（这些本来就没画） |
| 8 | 删 `ui_pixel.c` / `ui_pixel_math.c`，同步删 `tests/test_ui_pixel_math.c` 或改成 stub | `main/`、`tests/` | flash 0 | `idf.py build` + 测试构建通过 |
| 9 | 删 `assets/fonts/tamago_menu_font_14.c` | `assets/fonts/` | flash 0；源码 −102 KB | 编译通过；字体仍来自 `LV_FONT_MONTSERRAT_14/20` |
| 10 | sdkconfig 关未用 LVGL widget + 同步 `sdkconfig.defaults` | `sdkconfig:2290-2407` | **约 32 KB flash** | `idf.py size` 对比；真机回归菜单/图标/HUD/NO ROM |

**不建议放进第一批的**：
- `console_poll` 改 `usb_serial_jtag_read_bytes`（收益更大但改动跨 VFS，需单独一轮验证）；
- `AUTOH`/`EVLOG`/`MIC` 条件化（会改变 bench 工作流，先和现场用法确认）；
- 断言/日志等级（收益接近 0，别浪费一轮刷机）。

---

## 11. 附录：证据命令与输出摘录

### 11.1 符号表

```powershell
$nm = "<workstation>\.espressif\tools\riscv32-esp-elf\esp-14.2.0_20251107\riscv32-esp-elf\bin\riscv32-esp-elf-nm.exe"
& $nm --size-sort -S --radix=d build\FoloToy-AI-Passport.elf > _tmp\nm-size.txt
```

关键命中：

```
1070177876 00000004 b s_evlog_cnt
1070177884 00000002 b s_qbox_hist
1107329732 00000798 t lcd_paint
1107340682 00013226 t console_poll
1107353908 00007770 t dg_task
1070164136 00008000 b s_mic_buf
1007414004 00001024 d TAMA_SEG_P1
1007362480 00000120 d TAMA_ICONS_P1
```

关键缺失（`nm` 中不存在）：

```
render_icons / dg_slot_stat_off / dg_slot_virus_off / dg_img_stat_o
ICON_OUTLINE / ICON_FILLED / ICON_SEG
rom_apply_patch / s_rom_patched
ui_pixel_label / tamago_menu_font_14
dg_event3_guard / dg_event3_guard_on
dg_rom_store_next / dg_rom_store_slots
s_a_vram_hash / s_a_vram_seen / s_icon_state
```

### 11.2 引用计数（core API）

扫描范围：`main/digimon_app.c`、`main/main.c`、`main/dg_rom_store.c`、`main/tama_skin.c`、`main/core/digimon_core.c`。

引用数 = 1（只有定义）的 API：

```
dg_dbg_state, dg_event3_guard, dg_event3_guard_on, dg_get_osc1_speed,
dg_ik0_pending, dg_npc, dg_set_osc1_speed, dg_set_rom_len, dg_set_rom_ptr,
dg_sound_active, dg_sp, dg_tap_cancel, dg_tap_knock, dg_tap_snap_clear
```

### 11.3 文件引用（文件级冗余）

```powershell
# 搜索范围：main/*.c、main/*.h、main/core/*.c、main/core/*.h、
#           components/bsp/src/*.c、三份 CMakeLists.txt、sdkconfig、sdkconfig.defaults
Select-String -Path ... -Pattern 'ui_pixel'
Select-String -Path ... -Pattern 'tamago_menu_font'
Select-String -Path ... -Pattern 'digimon_icons'
```

结果：
- `ui_pixel`：只命中 `ui_pixel.c` / `ui_pixel.h` / `ui_pixel_math.c` / `ui_pixel_math.h` 自身与 `tests/`；main 代码 0 处 include。
- `tamago_menu_font`：只命中 `assets/fonts/tamago_menu_font_14.c:1749` 的定义本身。
- `digimon_icons.h`：只被 `digimon_app.c:36` include；其符号全部未链接。

### 11.4 实测量与估算的对应

| 数字 | 来源 | 说明 |
|---|---|---|
| `con=151 µs/帧` | 用户 PERF | `console_poll()` 实测；空闲时 1 次 `fgetc` |
| `sim=791 µs/帧` | 用户 PERF | `dg_step()` 累计；不在本次优化范围（模拟器本体） |
| `busy=1227 µs/帧` | 用户 PERF | 含任务抢占的墙钟 |
| `lcd_sample ≈ 45–50 µs` | 估算 | 512 格 × 12–20 cycles @160 MHz |
| `audio 三处 ≈ 48 µs` | 估算 | 3 × 320 采样 × 4–8 cycles |
| `qbox ≈ 2–3 µs` | 估算 | 1 次 `dg_vram()` + 1 次 `dg_ram()` |
| `LVGL 未用 widget ≈ 32–33 KB` | `nm` 前缀求和 | 上限值；共享的 buttonmatrix 等会一起消失 |
| `app bin 909 152 B` | 文件大小 | `build\FoloToy-AI-Passport.bin` |

---

## 12. 未验证 / 推测标记

以下内容属于**推测**，需要真机或反汇编确认，实施前请单独验证：

1. **`fgetc` 单次 151 µs 的具体构成**（newlib 锁 / VFS / USB-JTAG 轮询的占比）——未反汇编核实；方案 A 的 113 µs 收益按"每次空读固定成本"线性推导。
2. **lcd_sample 45–50 µs** 按 512 格 × 12–20 cycles 估算；若 `s_seg` 查表命中 flash cache，实际可能更低；若 cache miss 多，可能更高。建议先用 `esp_timer_get_time()` 在 `lcd_sample` 前后夹一次（临时诊断，不入库）实测。
3. **关掉 LVGL widget 后的实际 flash 减少量**：`nm` 前缀求和是上限；`lv_theme_default` 可能仍引用部分共享代码（如 `lv_buttonmatrix` 被 calendar/keyboard 共用，全部关闭才会消失）。以 `idf.py size` 为准。
4. **`console_poll` 降频对 ROMIN 的影响**：USB FIFO 64 B 的流控行为需要真机跑一次 32 KB 上传确认；若主机端不流控，可能丢字节。
5. **`bsp_i2c_scan` 的启动耗时**：按 NACK 快速返回估算为 10 ms 量级，未实测；最坏 5.6 s 是 112 × 50 ms 的上限。

---

## 13. 一句话总结

**先做 4 件事就能拿回约 150 µs/帧（console 降频 + lcd memcmp 快路径 + 删 qbox + 合并 dg_vram），再花 32 KB flash 关掉没用的 LVGL widget；源码里那 300 KB 死文件删了很爽，但别指望它提升帧率——链接器早就替你删过了。**

