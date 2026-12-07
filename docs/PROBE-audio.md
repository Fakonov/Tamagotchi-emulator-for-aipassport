# PROBE-audio：ANGEL / MORINO 真机无声排查

日期 2026-12-03 · 探针 `<workstation>\tama-probe\probe_audio\` · 结论一句话：

> **core 的蜂鸣器模型没有 bug，ANGEL / MORINO 的 ROM 确实驱动了蜂鸣器。**
> P1 / ANGEL / MORINO 三台在 core 里的音频读数完全同构（同频点、同幅度、同事件形态）。
> 「ROM 压根没让蜂鸣器响」和「响了但 core 算成 0 / 超范围」两个假设都**排除**；
> 剩下的机型差异只有时钟与 CLKCHG 写次数，两条都已实测排除对声音的作用。
> 真机无声的原因在 core 之外（见 §6 的三个候选与 §7 的真机判定法）。

---

## 1. core 里音频相关的实现（`main/core/digimon_core.c`，2747 行，未改动）

E0C6200 的蜂鸣器是 **R4 端口 bit3**（低有效）+ **BZ1/BZ2 两个控制寄存器**，全部落在 I/O RAM `0xF00..0xF7F`。
core 没有单独的声音定时器，蜂鸣状态挂在 `dg_cpu.sound`（`dg_sound`，122-131 行），由 **OSC1 每个 tick** 推进。

### 1.1 寄存器映射

| 地址 | 名称 | core 处理 | 行号 |
|---|---|---|---|
| `0xF54` | R4 端口 | `PLATCH[PORT_R4]=value`；`value & 0x08` → `dg_sound_set_buzzer_off()`，否则 `..._on()`（**bit3 低 = 响**） | 1039-1046 |
| `0xF74` | BZ1 | `CTRL_BZ1=value`；`dg_sound_set_freq(value & 0x07)`（**低 3 位选分频**）；bit3 是 one-shot 的脉宽选择 | 1056-1059 |
| `0xF75` | BZ2 | `CTRL_BZ2 = value & (ENVRT｜ENVON)`；bit3=`BZSHOT` 触发 one-shot；bit2=`ENVRST` 复位包络；bit1=`ENVRT` 选包络周期；bit0=`ENVON` 开/关包络 | 1060-1074 |

位定义（93、101-106 行）：`IO_R33=0x08`、`IO_BZFQ=0x07`、`IO_SHOTPW=0x08`、`IO_BZSHOT=0x08`、`IO_ENVRST=0x04`、`IO_ENVRT=0x02`、`IO_ENVON=0x01`。

### 1.2 频率公式

```c
static const int dg_buzzer_freq_div[8] = { 8, 10, 12, 14, 16, 20, 24, 28 };   /* 132 行 */

static void dg_sound_set_freq(dg_cpu *c, int value) {                        /* 885-888 行 */
    c->sound.buzzer_freq = (double)OSC1_CLOCK / (double)dg_buzzer_freq_div[value];
}
```

`OSC1_CLOCK = 32768`（54 行）。即 `f = 32768 / div[BZ1 & 7]`：

| BZ1&7 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| div | 8 | 10 | 12 | 14 | 16 | 20 | 24 | 28 |
| Hz | 4096 | 3276.8 | 2730.7 | **2340.6** | **2048** | 1638.4 | 1365.3 | 1170.3 |

**关键点：蜂鸣频率只由 OSC1 = 32768 Hz 派生，与 CPU 跑 OSC1 慢速还是 OSC3 快速、与 `dg_set_clock_hz()` 传的是 1.6 MHz 还是 1.06 MHz 都无关。** 所以「某些 clock 配置把频率算错」在代码结构上不成立——`dg_set_clock_hz()` 只改 `osc1_div`（`osc1_div = hz/32`，2663-2669 行），进的是 `dg_step()` 的 tick 换算，不碰 `sound`。

### 1.3 幅度与 active

```c
double dg_sound_freq(void)  { if (!(sound_on || one_shot_counter > 0)) return 0.0; return buzzer_freq; }
int    dg_sound_active(void){ return (sound_on || one_shot_counter > 0) ? 1 : 0; }
double dg_sound_amp(void)   { return (double)envelope_step / 7.0; }
```

`envelope_step` 初值 7（`dg_init`，2439-2445 行）→ `amp = 1.00`。包络关闭时不衰减。`dg_sound_clock()`（866-883 行）每个 OSC1 tick 递减 one-shot 计数与包络计数，`envelope_step` 有 `>0` 保护，不会变负。

### 1.4 固件侧消费（`main/digimon_app.c`）

- `fill_audio()` 3212-3231 行：`f<20 || amp<=0` → 静音；`f>8000` 钳到 8000（Nyquist）；`level=(int16_t)(9000.0*amp)`；`step=(uint32_t)(f/16000*2^32)`。
- 每帧 `s_have_rom ? fill_audio() : memset`，`xQueueSend(...,0)`（3576-3584 行）——**没有任何按机型分支**。
- 主循环按**墙钟**折算 OSC1 tick 目标（3271-3295 行），`STEP_GUARD=40000`，与机型无关。

---

## 2. 探针

`<workstation>\tama-probe\probe_audio\`

| 文件 | 作用 |
|---|---|
| `digimon_core.c` / `.h` | **原件的逐字副本**（123642 B），只为能在同一编译单元里读 `g_cpu` 私有字段 |
| `probe_audio.c` → `probe_audio.exe` | 主探针：逐指令采样 audio 状态 + I/O 写计数 + 事件时间线 |
| `probe_toggle.c` → `probe_toggle.exe` | 6 种「C+A 声音开关」按法扫描，找 ROM 的静音开关 |
| `probe_taps.c` → `probe_taps.exe` | 7 台 ROM × (开机 5 s + A×10 + C×10) 的蜂鸣命中率 |

编译（无 warning）：

```powershell
<workstation>\w64devkit\bin\gcc.exe -O2 -Wall -o probe_audio.exe probe_audio.c
```

用法：`probe_audio.exe <rom.bin> <clock_hz> [idle_loops]`。
采样方式：**每条指令执行后**读 `dg_sound_active/freq/amp` 与 `g_cpu.CTRL_BZ1/CTRL_BZ2/PLATCH[PORT_R4]`，记录 0→1 / 1→0 跳变、buzzer-on 步数、取值直方图；同时用 `DG_MEM_TRACE` 钩子统计 `0xF00..0xF7F` 每个地址的写入次数。时间轴用 `dg_osc1_ticks()/32768` 换算成毫秒。

`digimon_core.c` 原件**一个字节都没改**（`git status` 干净可验）。

---

## 3. P1 / ANGEL / MORINO 实测读数（同一脚本，各约 1428 s 模拟时间）

| 指标 | **TamagotchiP1** (1600000 Hz) | **TamagotchiAngel** (1060000 Hz) | **TamagotchiMorino** (1060000 Hz) |
|---|---|---|---|
| 执行指令数 | 8,262,889 | 13,678,434 | 12,495,924 |
| buzzer-on 步数 | 14,097 | 31,268 | 25,865 |
| buzzer-on 时长 | 2439.2 ms（0.17 %） | 2495.1 ms（0.17 %） | 2511.0 ms（0.18 %） |
| ON 事件数 | **22** | **22** | **22** |
| freq 范围 | 2048.00 – 2340.57 Hz | 2048.00 – 2340.57 Hz | 2048.00 – 2340.57 Hz |
| amp 范围 | 1.00 – 1.00 | 1.00 – 1.00 | 1.00 – 1.00 |
| one-shot 步数 | 0 | 0 | 0 |
| 包络（BZ2）取值 | 恒 0 | 恒 0 | 恒 0 |
| R4 latch 取值 | `0`:44 `7`:14,097 `F`:8,248,748 | `0`:122 `6`:31,268 `F`:14,108,477 | `0`:121 `6`:25,865 `F`:12,469,938 |
| BZ1 取值 | `0`:763 `3`:27,896 `4`:8,234,230 | `0`:1,311 `3`:70,223 `4`:14,068,333 | `0`:1,157 `3`:58,573 `4`:12,436,194 |
| 写 `0xF54` | 52,164 | 52,216 | 52,216 |
| 写 `0xF74` / `0xF75` | 22 / 22 | 90 / 90 | 90 / 90 |
| 写 `0xF70`(CTRL_OSC) | **1** | **18,938** | **19,058** |

### 3.1 事件形态（三台完全同构）

| | 开机长鸣 | 之后的短鸣 |
|---|---|---|
| P1 | ON `t=123.7ms pc=1D6` → OFF `t=1462.3ms pc=1E2`，2340.6 Hz（BZ1=3），**1.34 s** | 49–57 ms，2048 Hz（BZ1=4） |
| ANGEL | ON `t=245.2ms pc=1C8` → OFF `t=1577.4ms pc=1D2`，2340.6 Hz，**1.33 s** | 49–62 ms，2048 Hz |
| MORINO | ON `t=217.7ms pc=1CC` → OFF `t=1564.0ms pc=1D6`，2340.6 Hz（BZ1=3），**1.35 s** | 49–57 ms，2048 Hz |

三台的 ON 事件数都是 22，与脚本里的按键次数一致；`amp` 恒 1.00，说明 `envelope_step` 从未被衰减（BZ2 恒 0 → 包络没启用）。
换言之：**ROM 一上电就拉响了 1.3 s 的开机长鸣，之后每次状态变化的按键再响 50 ms**，P1 与 16 KiB 机型在 core 里没有任何区别。

### 3.2 七台 ROM 的按键命中率（`probe_taps`：开机 5 s 后 A×10、C×10，间隔 3 s）

| ROM | 开机 5 s 内蜂鸣 | A 键 | C 键 |
|---|---|---|---|
| TamagotchiP1 | 1 | 0/10 | 0/10 |
| TamagotchiP2 | 1 | 0/10 | 0/10 |
| **TamagotchiAngel** | **1** | 0/10 | 0/10 |
| **TamagotchiMorino** | **1** | 0/10 | 0/10 |
| TamagotchiMothra | 1 | 0/10 | 0/10 |
| TamagotchiUmino | 1 | 0/10 | **10/10** |
| TamagotchiGenjintch | 1 | 0/10 | 0/10 |

读法：设时画面（开机 5 s，时/分/日/月未设完）上按键**本来就不响**——这是 ROM 的行为，P1 也一样；UMINO 的 C 在该画面每次都响，进一步说明「响不响」由 ROM 的**状态机**决定，与 12 KiB / 16 KiB 代数无关。

---

## 4. 差异分析：两个机型级差异都被排除

1. **时钟 1.6 MHz vs 1.06 MHz**：只影响 `osc1_div`（50000 vs 33125）与指令速率（P1 5785 instr/s，ANGEL 9576 instr/s，都远低于 ESP32-C3 的能力），蜂鸣频率恒由 `OSC1_CLOCK=32768` 派生。**与声音无关。**
2. **`0xF70`(CTRL_OSC/CLKCHG) 写次数 1 vs ~1.9 万**：P1 开机切一次 OSC3 就常驻快速模式；ANGEL/MORINO 每秒来回切 ~13 次（省电/刷新节拍）。core 里这个写只改 `dg_step()` 里 `ec` 的分支（慢速 7 tick/指令、快速 ≈0.216 tick/指令），**不触碰 `sound` 结构**，探针里两种模式下蜂鸣都正常。**与声音无关。**

其余可能被怀疑的点，逐条排除：

| 怀疑点 | 实测 | 结论 |
|---|---|---|
| `dg_sound_freq()` 返回 0 | 从未出现（active 期间恒 2048 / 2340） | 排除 |
| 超出 Nyquist 被钳 | 2048 / 2340 < 8000 | 排除 |
| `amp <= 0` 被判静音 | amp 恒 1.00（BZ2 恒 0，包络未启用） | 排除 |
| one-shot 路径（BZ2 bit3） | 三台 one-shot 步数 = 0 | 未走这条路 |
| ROM 根本没写 `0xF54` bit3 | `0xF54` 各写 5.2 万次，R4 latch 出现 `7` / `6`（bit3=0） | 排除 |
| 按键被静音开关关掉 | `probe_toggle` 试了 6 种 C+A 按法，**没有一种能让它不响**；每次仍产生 1 次蜂鸣 | 排除 |

---

## 5. 根因判断

**core 无 bug。** ANGEL / MORINO 的 ROM 在 core 里正常驱动 R4 bit3，`dg_sound_freq/amp/active` 给出的是可听范围内的 2048–2340 Hz、amp 1.0、active 1，时长与 P1 同量级。因此「真机完全没声音」不可能由 `digimon_core.c` 的蜂鸣器状态机解释，也不需要给它打补丁。

真机读数与桌面读数不一致，只可能出在 core 之外，按可能性排序：

1. **槽里的 ROM 不是这里测的那两个文件。** 判据：`ROMINFO` 的 CRC32 应为 ANGEL `0x87BCB59F`、MORINO `0x647EA772`（`tama_models.h`）。不符则 `tama_model_unknown()` 兜底，玻璃图可能仍像样，但行为不是我们验证过的那个 ROM。
2. **存档 RAM 让 ROM 停在「不该响」的状态。** 固件按槽自动存档，`SAVEIN` 恢复的 RAM 会让 ROM 跳过冷启动（开机长鸣只发生在 RAM 为空的冷启动）。判据见 §7 的 `SOUND` 命令 + `SAVEOUT` 对比。
3. **音频通路丢块。** `xQueueSend(...,0)` 在队列满时静默丢弃；若某台 ROM 的帧节奏把队列顶满，PCM 就到不了 DAC。这一条与机型无关但可用 §7 的计数直接分辨。

---

## 6. 建议的补丁（都不动 core）

### 6.1 加一条 `SOUND` 控制台命令（改 `digimon_app.c`，只读状态、不改行为）

在帧循环里加一次采样（放在 3288-3290 那段 `while (dg_step...)` 之后、`if (s_have_rom)` 块内）：

```c
/* ---- sound probe counters (console: SOUND) ------------------------------ */
static uint32_t s_snd_on_events, s_snd_on_frames;
static int      s_snd_prev_active;

static void sound_probe_sample(void)
{
    int a = dg_sound_active();
    if (a && !s_snd_prev_active) s_snd_on_events++;
    if (a) s_snd_on_frames++;
    s_snd_prev_active = a;
}
```

命令（加进控制台 if-else 链，非阻塞、不冻结画面）：

```c
else if (strncmp(line, "SOUND", 5) == 0) {
    con_printf("SOUND events=%u on_frames=%u active=%d freq=%.1f amp=%.2f\n",
               (unsigned)s_snd_on_events, (unsigned)s_snd_on_frames,
               dg_sound_active(), dg_sound_freq(), dg_sound_amp());
    s_snd_on_events = 0; s_snd_on_frames = 0;   /* 读一次清一次，当窗口用 */
    fflush(stdout);
}
```

### 6.2 真机判定流程（30 秒出结论）

```
SOUND                 # 清零
ROMBOOT 3             # 切到 ANGEL，2 s 内再敲一次
SOUND                 # 期望 events>=1（开机长鸣）
KEY 4 200             # 按一次 A
SOUND                 # 期望 events 再 +1
```

- `events` 涨、喇叭没声 → 音频通路（队列/音量/DAC），与 ROM 无关。
- `events` 恒 0 → ROM 没跑到发声那段：先 `ROMINFO` 核 CRC，再 `SAVEOUT` 清存档冷启动复测。
- 想排除音量：P1 有声即证明 `s_vol` 正常（音量是全局设置，不分机型）。

### 6.3 core 本身

不需要改。若以后要动，唯一值得加的也只是把 `g_cpu.sound` 暴露成 `dg_sound_state()`（one_shot/包络/CTRL_BZ1 快照），属于调试便利，不是修 bug。

---

## 7. 复现

```powershell
cd <workstation>\tama-probe\probe_audio
$env:P="<workstation>\Desktop\dsh sth\tama dg roms\tama roms"
.\probe_audio.exe  "$env:P\TamagotchiP1.bin"     1600000 10 > out_P1.txt
.\probe_audio.exe  "$env:P\TamagotchiAngel.bin"  1060000 10 > out_Angel.txt
.\probe_audio.exe  "$env:P\TamagotchiMorino.bin" 1060000 10 > out_Morino.txt
.\probe_taps.exe   "$env:P\TamagotchiAngel.bin"  1060000        # 7 台批量见 §3.2
.\probe_toggle.exe "$env:P\TamagotchiP1.bin"     1600000
```

产物：`out_P1.txt` / `out_Angel.txt` / `out_Morino.txt`、`probe_audio.c` / `probe_toggle.c` / `probe_taps.c` 与三个 exe。

---

## 8. 附：core 里几个容易误判的实现细节

- `dg_sound_freq()` 在 `sound_on=0` 且 `one_shot_counter=0` 时返回 **0.0**，不是"上一声的频率"——`fill_audio` 的 `f<20` 分支就是吃这个 0。
- `0xF54` 的判定是 **bit3 低有效**（`if (value & 0x08) off else on`），P1 写 `7`、ANGEL/MORINO 写 `6`，都表示"响"。
- `dg_sound_set_buzzer_on()` 会把 `one_shot_counter` 清零，所以 R4 拉低会打断 one-shot。
- `dg_sound_clock()` 的包络只在 `envelope_on` 时才有计数（`set_buzzer_on` 里 reload），BZ2 恒 0 的 ROM 永远不会衰减到 0。

