# MORINO 第四种输入 · 交接单（2026-12-06 18:50）

> 新对话从这份文件接手。先读它，再读 `docs/AUDIT-2026-12-06.md` 和 `docs/VERIFY-2026-12-06.md`。
> 不要从 `PROGRESS.md` 或旧 HANDOFF 里找拍壳结论，那些建立在错误前提上。

---

## 0. 一句话现状

判定链（`0x03CC` + `0x0A44`）已验证可用；**但当前固件用 guard/reopen/补按 B 干预 ROM，违反“模拟器只做传感器”的原则，需要整体回滚重写。**

---

## 1. 目标与原则（用户 2026-12-06 18:38 明确）

- 目标：软件模拟硬件，实现原机玩法；MORINO 有 ABC 之外的第四种输入（敲击外壳 / sound sensor）。
- **模拟器只负责把“敲击”翻译成 K0 bit3 上的电信号，不替玩家按键、不改 RAM、不拦事件。**
- 条件未满足时敲击产生的信号，ROM 自己会忽略——这不需要固件判断。
- 当前固件里的 `dg_event3_guard`、`REOPEN 5C=3`、敲击时补按 B 2000 ms、每帧清 `0x20/0x21` **全部要删掉**。

---

## 2. 已钉死的事实（带证据）

| # | 事实 | 证据 |
|---|---|---|
| 1 | 原机 ROM 与样本完全一致 | `TamagotchiMorino.bin` 与 `morino_slot4.bin` 同为 SHA256 `A956DCF2…9D0D7E`、CRC32 `647EA772` |
| 2 | `?` 框 = 下排左一 = icon 4 = `VRAM[137] bit0` | `TAMA_ICONS_MORINO[4] = {137,0,85,178,…}`，坐标就是下排左一 |
| 3 | `0x0A44` 真值表 | `YH=1..6` 失败；`YH=0` 或 `YH>=7` 成功；15 轮连续非 1..6 才走 `0x03E7` |
| 4 | `0x03CC` 每轮 546 ms，共 15 轮（8.2 秒） | `0x03D8 call 0x0956`、`0x03DF add 80,F`、`0x03E0 jp nz` |
| 5 | 事件 4 先、事件 3 后 | 真机：约 2.5 分钟 `4D=1`，约 4.3 分钟 `209=D`；模拟器 145 s / 265 s，一致 |
| 6 | 事件 4 是纯演出，不改宠物状态 | 模拟器 400 s：`4D=1`、`5D=2`、`41=4` |
| 7 | 敲击时 `dg_ram(0x209)==0xD` 判据可用 | 真机 18:11 日志 `B 209=D -> press B` + `PEDAL 80=F→…→0` |
| 8 | 说明书：`?` 框亮起后约 2 分钟窗口，敲击/大喊，成功则幸福心填满、捕食者退走；失败则受伤（绷带+拐杖），治疗可恢复 | `docs/MANUALS-5-MODELS.md` §2.2 |
| 9 | 用户确认：塑料外壳没有长余振，“敲一下”不可能覆盖 8 秒 | 用户 2026-12-06 18:45 |
| 10 | `0x0A44` 只有两个调用点：`0x0266`（`0x024F` 循环）与 `0x03DB`（`0x03CC`） | 全 ROM 搜索 |

---

## 3. 正确的输入模型（待模拟器验证）

```
静默：bit3 恒高（上拉，无振动）      → YH=1 → 失败（所以必须敲）
敲击：一段 2 kHz 左右的振铃，持续 50–100 ms → 9 ms 窗口内 YH>=7 → 成功
```

- 一次短振铃只能过一轮，15 轮需要**连续敲 15 下**（每 546 ms 一下，共约 8 秒）。
- 说明书“敲一下”是简化描述；用户已否定“余振覆盖”的解释。
- 现有的 `dg_tap_knock()` 脉冲是 12 ms 低 + 24 ms 高（约 28 Hz），**9 ms 窗口内边沿不够，不能直接用**；需要新的高频脉冲发生器（周期约 500 µs）。

---

## 4. 下一步任务（按顺序）

1. **模拟器验证模型**（不碰设备）
   - 用 `probe_verify.exe` 加载 0110 存档，`POKE 5C=3`，模拟玩家按 B 进 `0x03CC`。
   - 静默 bit3 恒高；每 546 ms 注入一次 2 kHz、50 ms 脉冲，共 15 次。
   - 判据：`80` 从 F 走到 0、`41=4`、`0x03E7` 命中 1 次、`0x03EC` 0 次。
   - 若失败，改静默为恒低（YH=0）再试，确认哪种静默态能复现“必须敲”。

2. **重写固件输入层**
   - 删掉 `dg_event3_guard` / `REOPEN` / 补按 B / 清 `0x20/0x21` 的全部逻辑。
   - core 加 `dg_knock_pulse()`：在 `dg_io_get(0xF40)` 里按 osc1 tick 生成 2 kHz 方波，持续可配。
   - `knock_task` 检测到敲击 → 调用 `dg_knock_pulse()`，不再看 `209/80/?` 框。

3. **编译、刷机、真机验证**
   - 玩家操作：等 `?` 框亮（事件 3，约 4 分钟）→ 按 B → 连续敲。
   - 判据：`80` 递减、`41=4`、`5D=2`、`4D=0`（事件 4 不该播，如果播了说明时序仍需处理）。

4. **处理事件 4 先于事件 3 的问题**（若第 3 步仍被抓）
   - 事件 4 是纯演出，不改状态；用户看到“被抓”是画面。先确认状态（`5D/41`），再决定是否要拦。

---

## 5. 设备与固件状态

- COM5，当前刷的是 **guard/reopen/B 2000 ms 版**（违反原则，第 2 步会整体替换）。
- 存档：`<workspace>\tama-passport\docs\backup\morino-save-2026-12-06-0110.txt`（`SAVEIN` 可恢复，`IMPORTOK MORINO` seq 36）。
- 设备当前状态：`5D=2`、`41=4`、`80=0`、`209=0`、`4D=1`、`50=5`（50 的 5 是存档自带，不是死亡）。

---

## 6. 工具与路径

| 工具 | 路径 | 用途 |
|---|---|---|
| 存档回放探针 | `<workstation>\tama-probe\probe_verify.exe`（源码 `probe_verify.c`） | 加载 1324 B 存档、复刻固件逻辑、PC 命中统计 |
| 结构体偏移表 | `<workstation>\tama-probe\probe_layout.c` | host/32 位布局差异 |
| 全反汇编 | `<workstation>\tama-probe\dis_morino_slot4.txt` | 行号 = PC + 1 |
| ROM | `<workstation>\tama-probe\morino_slot4.bin`（= 原机 `TamagotchiMorino.bin`） | |
| 固件源码 | `<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c`、`...\main\core\digimon_core.c/.h` | |
| 构建 | `<workspace>\tama-passport\build_local.ps1` | |
| 刷机 | `python -m esptool --chip esp32c3 -p COM5 -b 460800 write_flash 0x10000 build/FoloToy-AI-Passport.bin` | |
| 串口 | `tools\tama_con.ps1`、`tools\tama_savein.ps1`、`tools\tama_shot.ps1` + `tools\tama_shot.py` | |

### 6.1 存档加载的布局映射（重要）

真机 32 位布局 state = 1304 B；host x86_64 = 1312 B。按两段拼接：

```
blob[0x008..0x448] → host[0x00C..0x44C]
blob[0x448..0x518] → host[0x450..0x520]
```

---

## 7. 不要再做的事

- 不要再拿 `?` 框当“事件 3 等待”的判据（事件 4 期间也亮）。
- 不要再用 `0x4B`/`0x4D`/`0x80` 当状态闸门（每帧覆写 / 封顶 / 页漂移）。
- 不要再替玩家按 B（`dg_set_button(2,…)`）——第四种输入只走 bit3。
- 不要再清 `0x20/0x21`——那是改 ROM 的调度。
- 不要用照片时间戳推断时长（用户手工拍照，时间不对应）。

---

## 8. 相关文档

- `<workspace>\tama-passport\docs\AUDIT-2026-12-06.md` —— 静态审核，找出 09 页错误、0x0A44 真值表等。
- `<workspace>\tama-passport\docs\VERIFY-2026-12-06.md` —— 模拟器与真机验证，含 ROM 核对、事件时序、真机 10 分钟观察。
- `<workspace>\tama-passport\docs\MANUALS-5-MODELS.md` §2 —— 说明书原文（`?` 框、窗口、成功/失败）。

---

**一句话：把固件里所有“帮 ROM 做决定”的代码删掉，只留“敲击 → bit3 高频脉冲”，然后连续敲 15 下。**

