# 捕食者玩法 · 交接（2026-12-05 23:00）

## 一、目标（用户原话口径）

在 FoloToy AI Passport 上完整还原 MORINO 实机玩法。当前切口：**捕食者出现 → 按 A → 拍机壳（K0 bit3 第四输入）→ 捕食者退场**。
拍壳不是按键，是独立于 A/B/C 的传感器输入（K0 bit3），已由说明书 + MAME 定义确认。

## 二、已验证的硬事实

### 2.1 ROM 侧

| 地址 | 事实 |
|---|---|
| `0x017C` | `xor B,0xF` + `and B,0x7`，按键路径主动丢弃 bit3 |
| `0x0A44` | 唯一轮询 K0 bit3 的地方；每次调用 256 次采样（内层 `inc M(0)` 16 次 × 外层 `inc M(1)` 16 次） |
| `0x0A55` | `cp YH,0x7`：YH≥7（约 112 个边沿）判有效；YH=0 因借位也返回 C=1；YH=1–6 判失败 |
| `0x0A5A` | `callz 0000` 是无条件调用（calz_s 实现），不改变 C |
| `0x031B` | 事件 3 处理：设 `RAM[0x09]=D`，进入捕食者等待循环 |
| `0x032B` | `fan B,0x6`：A 键（bit2）或 B 键（bit1）都能进 `0x03CC` |
| `0x03CC` | 拍壳小游戏：`0x80=F` 起步，每次 `0x0A44` 成功 `add M(0x80),0xF`，16 次归零 |
| `0x03E7` | 拍壳成功分支：恢复 `0x5D`、`call 0x03BA`（退场演出）、`0x06F5`、ret |
| `0x03EC` | 拍壳失败分支：重设 `0x80=F`、`add M(0x41),8`、恢复后退出 |
| `0x0478` | `or M(0x4A),0x8`：4A 是动画帧号，bit3 强制为 1，**事件 6（0x0F8A）是 ROM 设计死代码** |
| `0x0F4B` | `lbpx M(X),0xF0` 写 `RAM[0x4A]=0, RAM[0x4B]=0xF`；4B 是每帧被写的普通状态字节，**不是捕食者标志** |
| `0x0F3E` | `jp z,0F96` 需要 `RAM[0x10][0x11][0x12]` 全 0；0x10/0x11 是秒计数器，窗口只有整点一帧 |
| `0x0DB7` | 事件 4 处理（写 4B=F、4D++）；事件号 4 ≠ 事件 3，PROBE 旧文档把两者搞混过 |

### 2.2 模拟器侧（探针实测）

- 开机进游戏按键序列：800 ms 按 B（选宠物）→ 2500 ms `POKE 15 0` → 2600 ms 按 C（确认）→ 4200 ms 按 B（孵化）；约 600 秒模拟时间孵出。
- 事件 3 可用 `POKE RAM[0x5C]=3` 等价触发（走 ROM 自己的 `0x0309 jpba` 分发器）。
- 拍壳画面进入：POKE 5C=3 之后 50–350 ms 内按 A（mask=4）。
- `0x0A44` 实测：`0xA4B` 读端口 1177 次 / 5 次调用 ≈ 235 圈；`0xA51` 1176 次；`0xA53` 73 次。
- **边沿数决定成败**：静默 Y=0；噪声（每 3 步翻 bit3）Y=0x56=86 → 失败；抖动可到 Y=0 回绕 → 成功。
- `0x03DF` 实测连续成功 4 轮后，第 5 次 `0x0A44` 提前返回（`0xA55` 只命中 4 次），探针在指令边界注入电平不可靠。

## 三、当前卡点

探针在 `dg_step()` 之间调用 `dg_set_button(8, ...)` 改 bit3，无法保证 `0x0A4B` 每次读端口都看到稳定边沿，导致 16 轮里只能稳定过 4 轮。

## 四、下一步（按顺序）

1. **改 core（`digimon_core.c`）**：加一个「K0 bit3 抖动源」，在 `dg_io_get(0xF40)` 被读时按可配置周期翻转 bit3，而不是从外部注入。这样 0x0A44 每次 `ld B,M(X)` 都能看到确定的边沿。
   - 建议参数：`jitter_period`（每 N 次读翻转一次），默认 2（50% 边沿 → Y≈128 ≥ 112）。
   - 只在 `0x03CC` 窗口内启用，其余时间 bit3 保持静默（避免误触其他逻辑）。
2. **加静默噪声底**：真机传感器静默时不是绝对恒定，否则 Y=0 会误判成功（捕食者不用拍就跑）。core 里给 bit3 一个默认 1–6 边沿/窗口的噪声底，让「不拍就失败」成立。
3. **三组对照**：静默（应失败）／噪声（应失败）／拍壳（应成功，`0x03E7` 命中、`0x80` 归零）。
4. **固件落地**：麦克风检测改成高频过零/边沿数（与 0x0A44 同构），命中后 `dg_tap_set_mask(0x8)` + 高频 burst（width/gap 1–2 ticks，`DG_TAP_MAX` ≥ 256）。
5. **真机 COM5 验证**：拍一下，看 `RAM[0x80]` 递减、`0x03E7` 命中。

## 五、工具与命令

探针：`<workstation>\tama-probe\probe_play.c` / `.exe`
编译：
```
<workstation>\w64devkit\bin\gcc.exe -O2 -std=c99 -I <workspace>\tama-passport\firmware\tama-passport\main\core -o <workstation>\tama-probe\probe_play.exe <workstation>\tama-probe\probe_play.c <workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c -lm
```
参数：`rom seconds prefix "events" "pokes" "trace" "repeat" "watch" "jitter"`
示例（事件3+按A+抖动）：
```
.\probe_play.exe .\morino_pred.bin 603 play "800:2:120,2600:1:300,4200:2:150,600050:4:100,600200:4:100,600350:4:100" "2500:15:0;600000:5C:3" "-" "-" "-" 2
```
ROM：`<workstation>\tama-probe\morino_pred.bin`（原件 `morino_slot4.bin`）
反汇编：`<workstation>\tama-probe\dis_Morino.txt`
日志：`q1.txt`（静默圈数）、`n7.txt`（失败路径）、`ii.txt`（成功链路）

## 六、红线

- COM5 只，COM6 不碰；只刷 0x10000 app 分区。
- 串口 DtrEnable/RtsEnable=$false；后台 job 先 job_kill 再杀 powershell.exe。
- `console_poll()` dispatch 分支不许 return；命令里不用 vTaskDelay 轮询。
- 不用 `Set-Content -Encoding utf8` 写 HANDOFF.md。
- 结论只在被新证据推翻时改；改动固件后同步 `PROGRESS.md` 与 `docs/HANDOFF.md`。

