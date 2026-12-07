# 接手 tama-passport（Tamagotchi E0C6200 ROM → FoloToy AI Passport）

项目根 `<workspace>\tama-passport`，设备 **COM5**（ESP32-C3 8MB）。**COM6 绝对不要碰**（那是 Cardputer ADV，别的项目）。

---

## 一、用户的目标（原话，别改）

> 「我要的是真正的捕食者玩法，不是你先画靶子后射箭。」

拍一下机壳，**ROM 自己**的捕食者退场。不是固件画个精灵盖上去。

---

## 二、当前真实状态（2026-12-05 22:00）

| 项 | 值 |
|---|---|
| 版本 | **V1.1.1** |
| 固件 | `<workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin`，906,608 B（`0xDD570`） |
| 已刷 | COM5，`Hash of data verified` |
| 里程碑 | `<workspace>\tama-passport\milestones\2026-12-05_v1.1.1-clean-tap\` |
| 分发副本 | `<workspace>\tama-passport\dist\tama-passport1.1.1.bin` |

**V1.1.1 里有什么**：
- 敲击链路（麦克风 → `s_knock_evt` → `s_pred_on = 0`）**完整可用，真机验收过**；
- **固件自绘捕食者已全部删除**（`s_pred_art[]`、`pred_dot()`、`lcd_sample()` 里那行叠加都没了），点阵上一个自绘像素都不剩；
- 观察敲击是否生效只有三个口子：`?` 框（icons bit4）亮灭、`GATE pred= pev=`、`KNOCK fire= clear= drop= self=`；
- `rom_apply_patch()` 保留但用 `if (0 && ...)` 关闭。

**里程碑目录已清干净**：只有 V1.0-rc5 和 V1.1.1 两份，V1.1.0（带自绘）已删。

---

## 三、已跑通的链路（全部真机验证，别再重新验证）

1. **拍壳检测**：`knock_task` 阻塞读 20 ms PCM 块，`peak >= max(900, floor*3)` 且 `loud >= 3`（块内 `|v| > 400` 的样本数）且距上次 ≥ 500 ms 算一次。`floor` 只降不升（初值 150，下限 40）。播放音频时用 `s_audio_busy_us` 抑制自激（块峰值 ≥ 200 才开 30 ms 窗）。
2. **消费**：主循环 `s_knock_evt--; s_knock_fire++; s_knock_clear++; s_pred_on = 0;`
3. **提示**：`icons_sample()` 末尾 `if (s_pred_on) bits |= 1u << 4;` 把 ROM 的 `?` 框点亮。
4. **周期**：`PRED <秒>` 命令可调，`PRED 0` 关闭；冷启动首发是 `min(period, 30s)`。

**真机读数**（可对照）：`GATE icons=10 pred=1 pev=1` → `KNOCK 1` → `GATE icons=00 pred=0`、`KNOCK fire=14→16 clear=14→16 drop=0`。

**环境噪声基线**：`MIC 2000ms peak=125 mean=31`；真敲峰值 920。`KTH 700` 是现场调过的门限。

---

## 四、ROM 侧硬结论（别再重复查，查了也是这些）

### 4.1 事件系统

- **跳转表** `0x0300-0x0308`：`0300 ret`(事件0) / `0301 jp 030F` / `0302 jp 0318` / `0303 jp 031B` / `0304 jp 0334` / `0305 jp 0336` / `0306 jp 0379` / `0307 jp 03B6` / `0308 jp 03B8`。
- **分发器** `0x0309`：`callz 00DC / callz 00CD / ld X,0x5C / ld A,M(X) / ld M(X),0x0 / jpba`。
- **调用点**：`0x02B8 call 0F16` → `0x02B9 jp nz,02C9` → `0x02C9 pset 0x03` / `0x02CA call 0309` / `0x02CB jp 029D`。
- **探测函数** `0x0F16`：`callz 00DC / callz 00CA / ld X,0x7C / cp M(X),0xF / jp nz,0FF1 / ld X,0x5C / cp M(X),0x0 / jp nz,0FF1 / ld Y,0x09 / cp M(Y),0x0 / jp z,0F25 / cp M(Y),0xF / jp nz,0FF1 / ld A,0x8 / jp 0FEF`。
- **公共出口** `0x0FEF`：`ld X,0x5C / ld M(X),A / ld X,0x5C / cp M(X),0x0 / ret` —— 把 A 写进 `RAM[0x5C]`，返回 ZF。

### 4.2 事件 8 = 捕食者处理器（`0x03B8`）

```
809 ld Y,0x09      E30 ld M(Y),0x0     ; RAM[0x09] = 0
B48 ld X,0x48      E6F ldpx M(X),0xF   ; RAM[0x48] 相关
C21 add M(X),0x1                        ; 捕食者计数自增
89D ld Y,0x9D      5A3 callz 00A3      ; 音效
E09 ld A,0x9       B1E ld X,0x1E       ; DA1 fan M(X),0x1
7C4 jp nz,03C4     E0A ld A,0xA        ; 依 RAM[0x1E] bit0 选 9 或 0xA
B5D ld X,0x5D      FC2 push M(X)
E20 ld M(X),0x0    5F3 callz 00F3      ; ← 绘制
B5D ld X,0x5D      FD2 pop M(X)        5F7 callz 00F7
FDF ret
```

**这是货真价实的原生捕食者**：计数、音效、调 ROM 自己的绘制函数 `0x00F3`、恢复 `RAM[0x5D]`。

### 4.3 页映射（极重要）

`0x02B7 pset 0x0F` 之后所有 `ld X,imm` 都跑 `0xFxx & 0x2FF`：

| 写 | 实际 |
|---|---|
| `0x7C` | `0x17C` |
| `0x5C` | `0x15C` |
| `0x09` | `0x109` |
| `0x48` | `0x148` |
| `0x49` | `0x149` |
| `0x4A` | `0x14A` |
| `0x14` | `0x114` |
| `0x15` | `0x115` |
| `0x3C` | `0x13C` |
| `0x40/41/42` | `0x140/141/142` |
| `0x31` | `0x131` |

页 3 的 `0x35C & 0x2FF = 0x15C`，与页 `0x0F` 重合，所以 `0x5C` 传递一致。

### 4.4 生长计数（旧分析在这里错得最离谱）

- `0x0CD0` 段的 `ld X,0x08 / call 0CE4` 和 `ld X,0x09 / call 0CE4` —— **因为前一句 `callz 00D3` 把 XP 设成 2，这两条改的是 VRAM `0x208/0x209`，不是 `RAM[0x08]/[0x09]`**。
- 所以旧文档说「0x09 是生长计数，靠时间自增」**是错的**。真机实测 `POKE 4A 4` + `POKE 09 1` 后等 20 秒，`RAM[0x09]` 纹丝不动。
- `0x0CE4` 自增器：`cp M(X),0x0 / jp z,0CE9 / add M(X),0x1 / jp nc,0CE9 / ld M(X),0xF / ret` —— **值为 0 不增，F+1 溢出锁死 F**。

### 4.5 捕食者的四道状态门槛（回答「宠物啥状态才出捕食者」）

全部满足才走 `0x0F8A` 产生事件 6：

1. **帧计时**：`RAM[0x13:0x14] >= RAM[0x30:0x31]`（`0x0FF6` 十六位比较）；
2. **互动次数**：`RAM[0x115] >= 3`；
3. **状态满**：`RAM[0x140] >= 0xC` 且 `RAM[0x141] >= 0xC`（饥饿/能量）；
4. **未回应需求累积**：`RAM[0x149] >= RAM[0x13C]`。

**外加前置**：`RAM[0x14A]` bit3 必须为 0（`0x0F47 fan M(X),0x8 / jp z,0F78`）。

**而 `RAM[0x14A]` 被事件 1 每帧写死**：`0x030F ld X,0x4A` / `0x0310 ld M(X),0xF`。所以 bit3 恒 1，永远走 `0x0F48` 防御分支，**到不了 `0x0F78`**。这是最深的那道锁。

### 4.6 0x0F8A 是死代码

`RAM[0x09]==0` 走 `0x0F25` → `0x0F3C` → `0x0F96`（事件 5）；
`RAM[0x09]==0xF` 走 `0x0F23` → 事件 8。
两条互斥，`0x0F8A`（事件 6）根本到不了。

---

## 五、已排除的死路（**不要再试**）

| 尝试 | 结果 |
|---|---|
| `POKE 4B 0` | 被 `0x09EE` 写回，且 4B 不是捕食者标志 |
| `POKE 5C 3/6/8` | 有时消费有时不消费 |
| `POKE 2E 0 / 49 F / 3C 0 / 3D 5 / 40 C / 50 F / 5D D` | 全组合无效 |
| `POKE 09 F` | 0.7 秒后 `RAM[0x48]` 仍 0、`RAM[0x5C]` 仍 0，事件 8 没触发 |
| `POKE 4A 2` | 被事件 1 每帧覆盖成 9/A |
| 改 `0x0F47` 为无条件 `jp 0F78` | 仍不触发，`0x0FF6` 的十六位比较几乎总返回 carry=0，落到事件 1 |
| 用 patch 强推 `0x0F16` 产生事件 8 | **事件 8 真的跑了**（`RAM[0x148]` 0→F、`RAM[0x14B]` 被消费回 0），但 ROM 的 `0x00F3` 绘制在空闲帧循环里把 VRAM 画成全黑 |
| 固件自绘 8×8 骷髅脸 | 能玩，但用户明确否决：「不是你先画靶子后射箭」 |
| SKIP 加速等捕食者 | `0x49` 是数据依赖不是时间依赖 |

---

## 六、下一步（按优先级）

**P0 · 解开 `RAM[0x14A]` bit3 自锁。**
事件 1（`0x030F`）每帧把它写成 `0xF`。要让它为 0，只能改 ROM 代码或让事件 1 不执行。先搞清楚 `0x030F` 是被谁调的（`0x0309` 分发器 → 跳转表 `0x0301 jp 030F`），再看能不能让事件 1 在特定状态下跳过。**这是通向原生捕食者的唯一门。**

**P1 · 搞清 `0x00F3` 为什么把 VRAM 画全黑。**
它被事件 8 调用时，`RAM[0x5D]` 先被 push 再清 0（`E20 ld M(X),0x0`），绘制完再 pop 回来。全黑可能是 `RAM[0x5D]` 为 0 时 `0x00F3` 走了清屏分支。**要找到让 `0x00F3` 画出正常精灵的子状态。**

**P2 · 四道门槛的满足方式。**
门槛本身是 ROM 的逻辑，不需要改；需要的是让宠物真的活到那个状态（喂饱、互动够、等帧计时）。**但门槛满足了也过不了 `0x14A` bit3 那关，所以 P0 是前提。**

**P3 · 若 P0-P2 全通，把 `rom_apply_patch()` 重新打开并验证。**
现在它是 `if (0 && ...)` 关闭状态，函数本体和注释都留着。

---

## 七、红线

- **只刷 COM5 的 0x10000 app 分区**。COM6 是 Cardputer ADV，刷错就废。
- 刷机前先 `job_kill` 所有后台串口 job，再 `Get-CimInstance Win32_Process -Filter "Name='powershell.exe'"` 杀残留，否则报「对端口 COM5 的访问被拒绝」。
- 内联串口脚本必须设 `$p.WriteTimeout = 3000..5000`，否则设备 printf 阻塞会让 `console_poll` 停摆，之后所有写入报 `The semaphore timeout period has expired`。
- 串口打开必须 `DtrEnable=$false; RtsEnable=$false`；需要复位时脉冲 RTS 120~150 ms。
- `console_poll()` 的 dispatch 分支里**不许 return**，否则后面命令全部失联。
- 命令里不要用 `vTaskDelay` 轮询 RAM，会让 `dg_step` 停摆。
- 不要用 `Set-Content -Encoding utf8` 写 `HANDOFF.md`，用 edit 工具。
- `pset` 指令改页，读 `RAM[0x4B]` 前确认 X 页是 0（更准确地说：先确认 `pset` 的页，再按 `& 0x2FF` 换算真实地址）。
- **麦克风的任何注入都会变成按键**：`dg_tap_set_mask(0x2)` 等于按 B 键。V1.1.1 已把这条彻底删掉，别再加回来。

---

## 八、工具命令

```powershell
# 构建
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\build_local.ps1

# 刷机（只刷 app）
& '<workstation>\.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' -m esptool `
  --chip esp32c3 -p COM5 -b 460800 write_flash 0x10000 `
  <workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin

# 串口交互
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\tools\tama_con.ps1 `
  -Port COM5 -Send "GATE;KNOCK" -Seconds 5 -Out "$env:TEMP\x.log"

# 截图两步
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\tools\tama_shot.ps1 -Port COM5 -Out x.txt
python <workspace>\tama-passport\tools\tama_shot.py x.txt x.png

# ROM 探针
# <workstation>\tama-probe\dis_Morino.txt 是 12 位打包格式，行号 ≠ 地址偏移
```

**常用命令**：`GATE` / `STATE` / `KNOCK [1]` / `KTAP` / `KTH <峰值>` / `PRED <秒>` / `POKE <addr> <val>` / `PEEK <addr> <count> <gap_ms>` / `KEY <n> <ms>` / `TAP <n>` / `MIC <ms>` / `ROMINFO` / `SAVEOUT/SAVEIN/SAVEDEL` / `SKIP` / `SHOT` / `MENU` / `SEL` / `PERF`。

---

## 九、文件清单

| 用途 | 路径 |
|---|---|
| 固件（构建产物） | `<workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin` |
| 源码（主） | `<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c` |
| 源码（核心） | `<workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c` |
| 版本号 | `<workspace>\tama-passport\firmware\tama-passport\version.txt` |
| 交接文档 | `<workspace>\tama-passport\docs\HANDOFF.md`（55,905 B，§14 捕食者玩法 / §15 V1.1.1 发版） |
| 拍壳证据 | `<workspace>\tama-passport\docs\PROBE-shell-tap-final.md` |
| 里程碑 | `<workspace>\tama-passport\milestones\2026-12-05_v1.1.1-clean-tap\` |
| 分发副本 | `<workspace>\tama-passport\dist\tama-passport1.1.1.bin` |
| 截图目录 | `<workspace>\tama-passport\docs\shots\` |

**先读 `HANDOFF.md` 的 §14 和 §15**，其余 `docs\PROBE-*.md` 用 grep 查关键词，别通读。

---

## 十、工作风格

先出效果再解释。改完立刻编译刷机，截图给绝对路径。不确定的标「推测：」。用户要的是能玩的玩法，不是分析报告。**用户会直接骂人，骂完接着干活；结论只在被新证据推翻时改，被情绪推着改口算失职。**

