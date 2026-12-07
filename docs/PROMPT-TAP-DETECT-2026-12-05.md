# 提示词：MORINO 拍击机身玩法的两种实现方案（待重新分析检测）

把下面「=== 开始 ===」到「=== 结束 ===」之间的内容整段复制给新对话。

=== 开始 ===

## 任务

分析 FoloToy AI Passport 上 Tamagotchi MORINO（E0C6200 ROM 模拟器）移植版的「拍击机身」玩法，现有两种实现路线，需要你重新评估**检测环节**是否可靠、两条路线各自的成败点在哪、下一步该选哪条。

不要重新逆向整个 ROM。下面的结论已经用真机验证过，你只需要在它们之上做判断。

## 环境

- 项目根 `<workspace>\tama-passport`
- 设备 COM5（ESP32-C3 8MB），**COM6 绝对不要碰**
- 构建 `powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\build_local.ps1`
- 刷机 `& '<workstation>\.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' -m esptool --chip esp32c3 -p COM5 -b 460800 write_flash 0x10000 <workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin`
- 串口 `powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\tools\tama_con.ps1 -Port COM5 -Send "GATE;KNOCK" -Seconds 5 -Out "$env:TEMP\x.log"`
- 硬件：ESP32-C3 + 320×240 横屏 + 三个按键（A/B/C）+ 麦克风 + 喇叭，共用 ES8311 codec 全双工

## 背景：MORINO 原版玩法

说明书原文：「敌人来袭！虫っち求救！先按 A，再轻敲设备侧面，敌人逃跑！别用力敲！」

流程：捕食者靠近 → `?` 框亮 → 按 A 选中 → 屏幕显示捕食者 → **拍机壳侧面** → 捕食者退场。

ROM 里对应的代码：

- `0x017C C97 and B,0x7`：读 K0 时把 bit3 掩掉，所以拍壳信号进不了键值
- `0x0A44`：独立轮询器，65536×256 次迭代数 K0 bit3 边沿，`0x0A55 cp YH,0x7 / jp nc` 判 ≥7 次
- `0x03CC`：按键打开的拍壳小游戏，`0x03D5 RAM[0x80]=0xF`，`0x03DF add M(X),0xF` 递减，15 次归零退出
- `0x03E7-0x03EB`：成功分支，只恢复 `RAM[0x5D]`、换造型、`ret`，**不改任何状态字节**
- `0x0DB7`：事件 3，设 `RAM[0x4B]=0xF`（捕食者激活标志）
- `0x09EB`：理论上清 `RAM[0x4B]`，但 `0x09E9 cp A,0x0` 恒假（`0x0128 lbpx M(X),0x01` 每拍写 1），是死代码
- `RAM[0x49]` 恒 0：唯一递增点在事件 8 里，事件 8 要求 `RAM[0x09]==0xF`，而 `0x09` 的六个写点没有 inc/add，永远到不了 F → **自然捕食者是死代码，SKIP 再久也不会出现**

## 检测层（两条路线共用）

`<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c` 的 `knock_task`：

```c
#define KNOCK_BLOCK_SAMPLES (AUDIO_HZ / 50)   /* 320 samples = 20 ms */
#define KNOCK_DEBOUNCE_US 350000

static void knock_task(void *arg)
{
    while (1) {
        bsp_audio_read(s_tap_pcm, sizeof s_tap_pcm);   /* 阻塞读 20 ms */
        int peak = 0;
        for (int i = 0; i < KNOCK_BLOCK_SAMPLES; i++) {
            int v = s_tap_pcm[i]; if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        int floor = s_knock_floor;
        if (peak < floor) {                            /* floor 只降不升 */
            int f = floor + (peak - floor) / 16;
            if (f < 40) f = 40;
            floor = f;
        }
        s_knock_floor = floor;
        s_knock_peak = peak;
        s_knock_blocks++;
        int64_t now = esp_timer_get_time();
        if (now < s_audio_busy_us) { s_knock_self++; s_knock_floor = floor; continue; }
        if (peak >= s_knock_min && peak >= floor * 3 &&
            now - s_knock_last_us >= KNOCK_DEBOUNCE_US) {
            s_knock_last_us = now;
            s_knock_floor = floor;
            if (s_knock_evt < 4) s_knock_evt++;
            con_printf("KTAP peak=%d floor=%d\n", peak, floor);
        }
        s_knock_floor = floor;
    }
}
```

参数：`s_knock_min` 默认 900（可 `KTH <peak>` 运行时改），floor 初值 150、下限 40，去抖 350 ms。

自激抑制：`audio_task` 收到 PCM 块后先扫峰值，`if (peak >= 200) s_audio_busy_us = esp_timer_get_time() + 30000;`。**必须按块峰值判断**——无条件设 30 ms 窗会让 `self` 暴涨到 273/273，麦克风被永久捂死。

### 检测层实测数据

| 场景 | peak |
|---|---|
| 静音 | 60–130（floor 57–62） |
| 键盘/鼠标/椅子传导 | 420–2644 |
| 用户手拍机壳 | 610 / 1051 / 920 / 925 / 1006 / 1234 |
| 用户碰设备 | 992 / 1085 / 1529 / 1557 / 1804 / 2312 |
| 重物碰撞 | 8276 / 18409 / 32768（饱和） |

**三档重叠**：键盘档（420–850）与手拍档（610–1234）几乎分不开。阈值 900 是权衡，不是证据——用户从未在「已知是手」的条件下给出稳定采样。

### 检测之后的门控

```c
const bool qbox = s_pred_on || ((dg_vram_len() > 137) && (dg_vram()[137] & 1));
const bool pred = (dg_ram(0x4B) == 0x0F);
const bool a_busy = s_a_deferred || s_ac_active || s_inj_mask == 4 ||
                    s_key_mask == 4 || s_key_pending == 4 ||
                    s_drive_step >= 0 || dg_tap_active();
if (!s_have_rom || s_screen_off || s_menu_open) s_knock_evt = 0;
else if (s_knock_gate && !qbox && !pred) { s_knock_evt--; s_knock_drop++; }
else if (a_busy) { s_knock_evt--; s_knock_drop++; }
else { /* 见方案 A / B */ }
```

`s_knock_gate` 只在 MORINO 打开（`rom_load` 里 `s_knock_gate = (idx == 4) ? 1 : 0;`）。

## 方案 A：固件直接写 ROM 状态（推荐路线）

检测到拍壳后，在 `dg_step()` 的帧边界上直接改 RAM：

```c
dg_ram_write(0x4B, 0x00);   /* 捕食者结束 */
dg_ram_write(0x09, 0x00);   /* 事件空闲 */
dg_ram_write(0x4D, 0x00);   /* 帧计数归零 */
dg_ram_write(0x05, 0x0F);   /* 对应 0x09EE 的收尾 */
```

理由：
- 不依赖 ROM 的按键去抖、不依赖 `RAM[0x29]` 的复杂分支
- 只在一个明确 UI 状态（`RAM[0x4B]==0xF`）下生效，不会误伤
- 原机语义是「惊吓驱赶」，写状态等价于「驱赶成功」

风险：跳过 `0x0BA0`（音效）和 `0x0BCC`（统计）。**推测**：`RAM[0x4B]` 清零后 ROM 会在下一帧自然走完收尾，因为 `0x09E8-0x09EE` 本来就是「清 4B + 写 05=F」两步。

### 方案 A 的真机验证

- `POKE 4B 0` + `POKE 09 0` + `POKE 4D 0` + `POKE 05 F` → `PEEK 4B` **连续三次读 0，ROM 不覆盖**（4B 的清零是死代码，写 0 不会被写回 F）
- 但前提是 `RAM[0x4B]` **原本就是 0xF**。而自然捕食者是死代码，`4B` 永远不会自己变成 F → **方案 A 在当前 ROM 上永远触发不了**

## 方案 B：固件注入按键脉冲（当前实现）

让 ROM 自己走 `0x03CC` 拍壳小游戏：

```c
dg_tap_set_mask(0x4);   /* A 线选中 ? 框 */
dg_tap_burst(1);
/* 300 ms 后 */
dg_tap_set_mask(0x8);   /* K0 bit3，模拟拍壳边沿 */
dg_tap_burst(16);
```

脉冲参数：`DG_TAP_WIDTH_DEF 400`（低电平约 12 ms 游戏时间）、`DG_TAP_GAP_DEF 800`。时序在 `dg_step()` 里按 `dg_osc1_ticks()` 推进，**不能 `vTaskDelay`**（会让 `dg_step` 停摆，ROM 根本没执行）。

### 方案 B 的真机验证

- `TAP 1` → `RAM[0x26]=4`（A 线提交成功）
- `TAPM 2` → 2、`TAPM 1` → 1
- **`TAPM 8` 不产生键值**（`0x017C and B,0x7` 掩掉了 bit3）
- `POKE 5C 3` + `TAPM 8` + `TAP 16` → `PEEK 80` = 0，`PEEK 4B` 不变（拍壳计数被打满，但没进 `0x03CC`）
- 600 ticks（18 ms）时 B 线三次全漏，改 1200 ticks 才全中——**这是后来降到 400 ticks，可能又回到边界**

### 方案 B 的卡点

`0x032B fan B,0x6` 要求键值含 bit1 或 bit2（B 或 C 键），`0x032D jp nz,03CC` 才进拍壳小游戏。而 `0x03CC` 里的 `0x0A44` 又要求 K0 bit3 边沿 ≥7 次/65536 次迭代。**两层门叠加，真机从未稳定走进 `0x03CC`。**

## 请你分析

1. **检测层**：peak ≥ max(900, floor×3) + 350 ms 去抖，在「键盘 420–850 与手拍 610–1234 重叠」的现实下，这套参数能不能用？有没有更好的特征（过零率、频谱带通、双峰检测、上升沿斜率）能在 ESP32-C3 的算力下实时跑？
2. **floor 只降不升**的跟踪方式在空调/风扇持续噪声下会不会失效？要不要加缓慢回升？
3. **方案 A 的四个 `dg_ram_write`** 是否足够？`0x4B` 写 0 后 ROM 会不会在下一帧把它写回 F？需要看 `0x0DB7` 和 `0x09EE` 的调用条件。
4. **方案 B 的 16 次脉冲**是否太多/太少？`0x0A44` 判据是「≥7 次边沿/65536 次迭代」，16 次脉冲能覆盖几轮迭代？
5. **两条路线能不能合并**：检测到拍壳 → 先尝试方案 B 注入，300 ms 后若 `RAM[0x4B]` 仍是 F → 方案 A 兜底写 0。
6. **`s_pred_on` 固件时钟为什么没生效**：`PRED_PERIOD_US = 180 秒`，`icons_sample()` 里 `if (s_pred_on) bits |= (1u << 4);`，但真机 `GATE icons=80`（bit4 没置）、`KNOCK fire=1`（时钟从未触发）。可疑点：`s_screen_off` 在待机界面为 true、`s_have_rom` false、`s_pred_next_us` 初值问题。

## 关键文件

- `<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c`（217,563 B）
- `<workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c`（133,020 B）
- `<workspace>\tama-passport\docs\PROBE-shell-tap-final.md`（11,204 B，方案 A/B/C 原文）
- `<workspace>\tama-passport\docs\HANDOFF.md`（47,206 B，第 10 节有完整落地记录）
- `<workstation>\tama-probe\dis_Morino.txt`（反汇编，201,081 B，12 位打包格式，行号 ≠ 地址偏移）

## 红线

- COM5 只，COM6 不碰
- 只刷 `0x10000` app 分区
- 串口打开 `DtrEnable=$false; RtsEnable=$false`，否则复位设备
- 后台串口 job 必须先 `job_kill` + 杀 `powershell.exe` 进程
- `console_poll()` 的 dispatch 分支不许 `return`
- 命令里不要 `vTaskDelay` 轮询 RAM
- 不要用 `Set-Content -Encoding utf8` 写 `HANDOFF.md`

=== 结束 ===

