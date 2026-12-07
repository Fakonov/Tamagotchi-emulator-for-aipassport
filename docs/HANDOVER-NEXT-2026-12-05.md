# 交接：tama-passport 敲击外壳玩法（2026-12-05 15:55）

复制下面「=== 提示词开始 ===」到「=== 提示词结束 ===」之间的全部内容，粘给新对话。

=== 提示词开始 ===

接手 tama-passport（Tamagotchi E0C6200 ROM 移植到 FoloToy AI Passport）。
项目根 `<workspace>\tama-passport`，设备 COM5（ESP32-C3 8MB），**COM6 绝对不要碰**。

## 先读这三份，再动手

1. `<workspace>\tama-passport\docs\HANDOFF.md` —— 第 7 节命令表、第 10 节「待办 0：敲击外壳」有完整落地记录。
2. `<workspace>\tama-passport\docs\PROBE-shell-tap-final.md` —— 拍壳链路的三重证据与 ROM 控制流。
3. `<workspace>\tama-passport\docs\ANGEL-PLAYBOOK.md` —— 可复用手册，将来做 ANGEL 直接照做。

不要通读 `docs\PROBE-*.md`，用 grep 查关键词。

## 目标（用户原话，2026-12-05）

「目标是实现敲击外壳的玩法。」

不是逆向完 ROM、不是画满图表。**玩家拍一下机壳，屏幕上正在攻击宠物的捕食者退场**，这就是验收标准。

## 当前真实状态

**固件**：`<workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin`，906,240 B（0xdd400），已刷 COM5，`Hash of data verified`，`PERF over=0 miss=0`。

**已实现的链路（全部在真机跑通）**：

1. **拍壳检测**：`digimon_app.c` 的 `knock_task` 阻塞读 20 ms PCM 块，peak ≥ max(900, floor×3) 且距上次 ≥350 ms 算一次拍壳。floor 只降不升（初值 150，下限 40）。播放音频期间用 `s_audio_busy_us` 抑制自激（按块峰值 ≥200 才开 30 ms 窗，无条件开会把麦克风永久捂死，实测 `self=273/273`）。
2. **非阻塞注入**：`digimon_core.c` 的 `dg_tap_burst/set_mask/knock/service`，按 `dg_osc1_ticks()` 在 `dg_step()` 内推进，不碰 `vTaskDelay`。脉冲 400 ticks（约 12 ms 游戏时间）、间隔 800 ticks。
3. **两段式拍壳**：`digimon_app.c` 消费块先 `dg_tap_set_mask(0x4); dg_tap_burst(1)` 选中 ? 框，300 ms 后结算，若 `RAM[0x4B] == 0x0F` 就 `dg_tap_set_mask(0x8); dg_tap_burst(16)` 喂拍壳小游戏。
4. **固件捕食者时钟**：`PRED_PERIOD_US = 180 秒`，帧循环到点把 `s_pred_on` 置 1；`icons_sample()` 末尾 `if (s_pred_on) bits |= (1u << 4);` 强制 ? 框亮；拍壳清 `s_pred_on`。这是为了绕开 ROM 自己的死代码（见下）。

**真机实测**：`KTAP peak=920 floor=61`、`KNOCK fire=3 drop=2 clear=3`、`TAP 1` 后 `RAM[0x26]=4`、`TAPM 2`→2、`TAPM 1`→1、`TAPM 8` 不产生键值。

**没验证的**：180 秒后 ? 框是否真的亮。**已跑过一次，结果是否定的**——`GATE icons=80`（只有 bit7，bit4 没置），`KNOCK evt=0 fire=1 drop=50 self=0 clear=1`，`fire` 没涨说明 `s_pred_on` 从未置 1，时钟那段没生效。三个可疑点：`s_screen_off` 在待机界面是否为 true（固件自己的自动熄屏，与 ROM 无关）、`s_have_rom` 是否为 true、`s_pred_next_us` 是否被初值覆盖。**新对话第一件事：给 `KNOCK` 加 `pred=`/`events=` 输出，或者把 `PRED_PERIOD_US` 临时改成 20 秒，加一条 `PRED <sec>` 命令动态调，再验证。**

## ROM 侧硬结论（别再重复查）

- **拍壳信号 = K0 bit3**，但 `0x017C C97 and B,0x7` 把 bit3 掩掉，进不了键值。`0x0A44` 是独立轮询器：65536×256 次迭代，数 bit3 边沿，`0x0A55-0x0A56 cp YH,0x7 / jp nc` 判 ≥7 次。
- **`0x03CC` 是「按键打开的拍壳小游戏」**：`0x032A callz 0018` 读键 → `0x032B fan B,0x6` → `0x032D jp nz,03CC`。`0x03D5 RAM[0x80]=0xF`，`0x03DF add M(X),0xF` 递减，**15 次**归零退出（不是 17）。
- **成功分支 `0x03E7-0x03EB` 不改任何状态字节**，只恢复 `RAM[0x5D]`、换造型、`ret`。原机靠 `RAM[0xA0]` 切帧回宠物画面。
- **自然捕食者是死代码**：`RAM[0x49]` 恒 0，唯一递增点在事件 8 里，事件 8 要求 `RAM[0x09]==0xF`，而 `0x09` 的六个写点全是赋值或 `and`，**没有一个 inc/add**，永远到不了 F。所以 `SKIP` 再久也不会出现捕食者。
- **`RAM[0x4B]` 的清零是死代码**：`0x09E3 call 0829` 返回帧号恒为 1（`0x0128 lbpx M(X),0x01` 每拍写 1），`0x09E9 cp A,0x0` 恒假，直接跳 `0x09EE ld M(X),0xF` 写回 F。
- **`pset` 会改页**：`0x0334 pset 0x0D` 紧接 `0x0DB8 ld X,0x4B`，`RAM_SIZE=0x300`，`0xD4B & 0x2FF = 0x14B`。推测事件 3 实际写 `RAM[0x14B]`，真机 `PEEK 14B` 实测 0，未坐实。
- **事件分发器 `0x0309`** 只在 `0x02CA` 和 `0x0547` 被调。前者被 `RAM[0x7C]==0` 且 `RAM[0x2E]==0` 门控，真机 `0x7C=F`、`0x2E=1` 双否。唯一活路是 `0x02B9 jp nz,02C9`（`0x0F16` 返回非零时跳）。
- **事件 6** = `0x03B6 jp 0BE4`，`0x0BEF cp B,0x2` 等 B 键。

## 已排除的死路（不要再试）

| 尝试 | 结果 |
|---|---|
| `POKE 5C 3/6` 注入事件 | 有时消费有时不消费，`4B` 不变 |
| `POKE 2E 0` / `49 F` / `3C 0` / `3D 5` / `40 C` / `50 F` / `5D D` | 全组合无效 |
| `SKIP` 加速等捕食者 | `0x49` 是数据依赖不是时间依赖，永远不会来 |
| 模拟器探针 `probe_pred.exe` | 冷启动 10.7 亿条指令没进宠物屏，`0x0F16` 命中 0 |
| 直接 `POKE 4B 0` | 被 `0x09EE` 写回 F |
| 纯 K0 bit3 注入 | `0x032B fan B,0x6` 不满足，进不了 `0x03CC` |

## 下一步（按优先级）

**P0 验证固件捕食者时钟**：刷机后等 180 秒，`GATE` 看 `icons` 是否 bit4 置位（`icons=10` 或 `90`），同时 `KNOCK` 看 `clear` 是否增加、`fire` 是否触发。

**P1 让拍壳真的结束事件**：现在拍壳只是清 `s_pred_on`（? 框灭），ROM 内部的捕食者画面（大脚印/Keropyontchi）没出现过。两条路可选：
- **A. 接受现状**：? 框亮 → 拍壳 → 灭，作为固件层仿制玩法。工作量 0，但不是原版画面。
- **B. 改 ROM 补丁**：在 `0x0DB7` 之后插一段，或把 `0x0334` 的 `pset 0x0D` 改成 `pset 0x00`，让 `RAM[0x4B]` 真的被写。需要 12 位 E0C6200 汇编、手算 opcode、改 `morino_slot4.bin`、通过 `ROMIN` 灌进设备。风险：ROM 是只读数据，改错会崩。

**P2 摘调试命令**：`POKE/PEEK/WATCH/DRIVE/BENCH/MIC/TAP/TAPM/TAPG/KTH/KNOCK/AUTOH/AUTOHR/SAVE/QFORCE` 十四个命令，发版前必须移除，镜像会从 906,240 B 回到约 897,632 B。

**P3 八台长跑等价性**：`dg_clock_osc1_batch()` 只在 BENCH 验过（504,409→687,860 steps/s），八台 ROM 各跑 30 分钟比对 RAM/VRAM 哈希。

**P4 捕食者自然链路**：已证明是死代码，除非改 ROM，否则不会再出现。

## 红线

- 只刷 COM5 的 `0x10000` app 分区，`esptool` 命令模板见下。
- 刷机前必须先 `job_kill` 所有后台串口 job，再 `Get-CimInstance Win32_Process -Filter "Name='powershell.exe'"` 杀掉残留进程，否则报 `对端口"COM5"的访问被拒绝`。
- 内联串口脚本必须设 `$p.WriteTimeout=3000..5000`，否则设备 printf 阻塞会让 `console_poll` 停摆，之后所有写入报 `The semaphore timeout period has expired`。
- 串口打开必须 `DtrEnable=$false; RtsEnable=$false`（否则复位设备）；需要复位时脉冲 RTS 120 ms。
- `console_poll()` 的 dispatch 分支里**不许 return**，否则后面的命令全部失联。
- 命令里**不要用 `vTaskDelay` 轮询 RAM**，会让 `dg_step` 停摆。
- 不要用 `Set-Content -Encoding utf8` 写 `HANDOFF.md`（PS 5.1 会双重编码成乱码），用 `edit` 工具。
- `pset` 指令改页，读 `RAM[0x4B]` 前确认 X 页是 0。

## 工具命令

```powershell
# 构建（末尾打印 BUILD_EXIT=0 才算成功）
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\build_local.ps1

# 刷机
& '<workstation>\.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' -m esptool `
  --chip esp32c3 -p COM5 -b 460800 write_flash 0x10000 `
  <workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin

# 串口（-Send 用 ; 分多条）
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\tools\tama_con.ps1 `
  -Port COM5 -Send "GATE;KNOCK" -Seconds 5 -Out "$env:TEMP\x.log"

# 截图（两步，dump 不是 PNG）
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\tools\tama_shot.ps1 -Port COM5 -Out <workspace>\tama-passport\docs\shots\x.txt
python <workspace>\tama-passport\tools\tama_shot.py <workspace>\tama-passport\docs\shots\x.txt <workspace>\tama-passport\docs\shots\x.png
```

ROM 探针在 `<workstation>\tama-probe\`：`probe_tbl.exe`、`probe_morino_writes.exe`、`probe_tap.exe`、`morino_slot4.bin`、`dis_Morino.txt`（12 位打包格式，行号 ≠ 地址偏移）。

## 文件清单

- 固件：`<workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin`（906,240 B）
- 源码：`<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c`（217,563 B）
- 源码：`<workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c`（133,020 B）
- 文档：`<workspace>\tama-passport\docs\HANDOFF.md`（47,206 B）
- 文档：`<workspace>\tama-passport\docs\PROBE-shell-tap-final.md`
- 文档：`<workspace>\tama-passport\docs\ANGEL-PLAYBOOK.md`

## 工作风格

先出效果再解释。改完立刻编译刷机，截图给绝对路径。不确定的标「推测：」。用户要的是能玩的玩法，不是分析报告。

=== 提示词结束 ===

