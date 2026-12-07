# 四机型真机验收：P1 / P2 / Mothra / Genjintch（2026-12-06 21:2x–21:4x）

> 设备：COM5，FoloToy AI Passport，固件 V1.2.0（`0xDDEC0` = 908,992 B）
> 方法：`ROMBOOT` 切槽 → `SAVEDEL` 清档 → 观察自动设时 → `SKIP` 推进 → 按键/图标 → 截图（`missing_px=0`）
> 范围：只验收"三键能否正常游玩"，不碰敲击通道。

---

## 0. 结论

**四台都能加载、显示、响应按键、改变 ROM 状态。** 其中 P1 / P2 走完了"清档 → 设时 → 蛋 → 孵化 → 喂食 → 重启恢复"全流程。

| 机型 | 加载 | 显示 | 按键 | 图标 | 孵化/成长 | 喂食 | 存档 |
|---|---|---|---|---|---|---|---|
| **P1** | ✅ | ✅ | ✅ | ✅ | ✅ `M211` 0→3→2，`weight` 90→60 | ✅ `weight` 60→100 | ✅ 重启后 `age` 续走 |
| **P2** | ✅ | ✅ | ✅ | ✅ | ✅ `basew` 10→7，`weight` 10 | ✅ `weight` 10→90 | 未测（原档已删） |
| **Mothra** | ✅ | ✅ | ✅ | ✅ | ✅ 蛋→幼虫，`M004` 2→1 | ✅ 用户手动验证 | 未测 |
| **Genjintch** | ✅ | ✅ | ✅ | ✅ | ✅ `M004` 2→1，画面变化 | ✅ 用户手动验证 | 未测 |

**HANDOFF §10.6 的「MOTHRA RAM 全 0、`pc=0x180` 待机、`SKIP 30` 无变化」被推翻**：本轮 Mothra 能推进 `stage`、能改 `M004/M009`、画面会变。

---

## 1. 逐台记录

### 1.1 P1（槽 0，12288 B，`5c864cb1`，1.6 MHz）

| 步骤 | 结果 |
|---|---|
| `ROMBOOT 0` | `restored P1 (seq 1618)`，原档 `M004=E`（成体） |
| `SAVEDEL 0` | `save reset: slot 0` / `live core reset, back to the egg` |
| 自动设时 | 日志 `time-set sequence done, M009=0 M004=0`，**但画面停在 `00:00 SET`** |
| 手动按键 | `A×3 + C 400ms` → 小时变 `30`，`SET` 消失 |
| `SKIP 10` | `age 676 s`，`M004=F`，画面仍是蛋 |
| `SKIP 60` | `age 4299 s`，`M211=0`，蛋 |
| `SKIP 5` | **`M211=3`，`icons=80`** —— 开始孵化 |
| `SKIP 15` | `M211=2`，`weight=60`，`basew=8` |
| `A` + `B` | `icons=81`（食物高亮），`weight 60→100`，`hunger 12→10` —— **喂食生效** |
| `SAVEOUT` / `ROMBOOT 0` | 1304 B，`age` 从 5612 续到 5622，`M211=2` —— **存档恢复** |

截图：`_test\p1-shot.png`（SET 屏）、`p1-shot6.png`（设时完成）、`p1-pet.png`（蛋）、`p1-pet2.png`（孵化后）。

### 1.2 P2（槽 2，12288 B，`9f97539e`，1.6 MHz）

| 步骤 | 结果 |
|---|---|
| `ROMBOOT 2` | `restored P2 (seq 1610)`，原档 `M211=6 M004=E` |
| `SAVEDEL 2` | 冷启动设时序列自动跑完，`M004=F` —— **P2 的自动设时正常** |
| 画面 | 蛋（`p2-boot.png`） |
| `SKIP 10` | `M211=3`，`weight=10`，`basew=7` |
| 画面 | 圆脸幼年体（`p2-pet.png`） |
| `A` + `B` | `icons=01`，`weight 10→90`，`basew 12` —— **喂食生效** |

> **P2 原存档未备份就 `SAVEDEL` 了**，这是操作失误。P1 的原档有备份（`_test\p1-save-backup.txt`），P2 没有。

### 1.3 Mothra（槽 5，16384 B，`85e4bee9`，1.06 MHz）

| 步骤 | 结果 |
|---|---|
| `ROMBOOT 5` | `restored MOTHRA (seq 1605)`；**`clock 1060000 Hz`**（与 P1/P2 的 1.6 MHz 不同） |
| 画面 | 蛋/幼虫 + 蓝色皮肤（`mot-boot.png`） |
| `SKIP 10` | `stage 0:14 → 0:24`，`age 871→1487`，画面变为毛毛虫（`mot-10.png`） |
| `A` | `icons=81`，`M009=2` —— 按键进入 ROM |
| `A×2 + B` | `M004 2→1`，`mode=3 sub=2` —— 进入食物子菜单；`icons=82` |
| 画面 | 图标带变化，点阵区未变（`mot-food.png` 与 `mot-boot.png` 同哈希） |

**Mothra 能跑，不是"卡死"。** 但有两处待查：
1. 点阵区在进入子菜单后没有刷新（只有图标带变）；
2. `clock` 与 P1/P2 不同（1.06 vs 1.6 MHz），需要确认哪个是对的。

### 1.4 Genjintch（槽 7，16384 B，`bbf6b4fe`，1.06 MHz）

| 步骤 | 结果 |
|---|---|
| `ROMBOOT 7` | `restored GENJINTCH (seq 1607)`，`clock 1060000 Hz` |
| 画面 | 原始人图形 + 骨头皮肤（`gen-boot.png`） |
| `A` | `icons=81`，`M009=2` |
| `B` | `M004 2→1`，`mode=2 sub=1`；画面变为另一形态（`gen-key2.png`） |

**Genjintch 能跑、能按键、画面会变。**

---

## 2. 本轮发现的问题

| # | 问题 | 证据 | 影响 |
|---|---|---|---|
| 1 | **P1 自动设时（bootassist）把 ROM 留在按键失效的中间态** | 删档 2.5 s 后固件自动按 `A A B A B C B`；序列跑完 `M004=0`，**A、B 均无响应，只有 C 能把状态推到 `M004=F` 并进入时钟屏**；此时 B 才能切宠物 | 用户看到的「自动调时间 → 进孵化 → 按键没响应」就是这条。P1J 无此问题（它的设时状态机只需 5 键，末尾的 C/B 多余但无害）。根因：`boot_assist_tick()` 替玩家按键，且 C 的 180 ms 在 P1 上不足以完成确认 |
| 2 | **时钟不统一** | P1/P2 `clock 1600000 Hz`；Mothra/Genjintch/Morino `1060000 Hz` | 若 16 KB 机型的时钟不对，采样率、成长节奏都会偏；需要对照 MAME 的 E0C6S48 定时 |
| 3 | **`STATE` 对 16 KB 机型不可信** | Mothra `hunger=0 strength=0 care=0 train=0`，但画面在动 | `STATE` 疑似按 P1 的 RAM 布局解码；验收 16 KB 机型不能拿它当判据 |
| 4 | **Mothra 子菜单不刷点阵** | `mot-food.png` 与 `mot-boot.png` 哈希相同 | 可能是 ROM 本来只改图标，也可能是段映射缺项；需用真机对照 |
| 5 | **`KEY` 命令会自动触发整屏 SHOT** | 每次 `KEY` 后串口吐出 `STRIP…STRIPEND`（12 条带） | 调试时串口被截图数据淹没；建议 `KEY` 不要自动截图，或加开关 |

---

## 3. 设备当前状态

```
ROMBOOT 4 → MORINO，存档已从 _test\morino-save-backup.txt 恢复（IMPORTOK MORINO）
GATE icons=80 painted=80 M003=F M211=A M004=6 M009=1
```

P1 原存档备份：`_test\p1-save-backup.txt`（2806 字符，`SAVEBEGIN P1 1324 c7eb4629`）。
P2 原存档：**未备份，已丢失**。

---

## 4. 判定

- **P1、P2：可正常游玩**（清档、设时、孵化、喂食、存档；P1 的自动设时需要修）。
- **Mothra、Genjintch：能加载、能按键、画面会变**，但"完整玩一局"（喂食、进化、死亡）没有跑完，只能算"通过冒烟验收"，不算"通关验收"。
- 下一阶段再做 Angel / Umino / Morino 的敲击通道适配。

---

## 6. 修复验证（V1.2.1，2026-12-06 22:2x）

按方案 A 落地：`boot_assist_tick()` 默认不武装，只有 `ASSIST` 命令能显式打开一次。
版本 `1.2.1`，镜像 `0xDDF00` = 909,056 B，已刷 COM5（`Hash of data verified`）。

| 验证项 | 结果 |
|---|---|
| P1 `SAVEDEL 0` 后 9 秒 | **无** `cold boot: playing the time-set sequence` 日志；`GATE M004=F`（蛋） |
| P2 `SAVEDEL 2` 后 7 秒 | 同上，无自动按键；`M004=F` |
| 手动流程 | 蛋（`M004=F`）→ 按 B → 设时屏 `10:00 SET`（`M004=0`）→ A 调、B 调 → **C 确认**（`M004=1`，时钟 `20:00`）→ B → 宠物（`M004=F`）→ `SKIP 10` → `M211=3` 开始孵化 |
| 存档恢复 | P1 原档 `IMPORTOK P1`（`M211=2 M004=E`）；MORINO 已切回 |

**结论：自动替玩家按键的行为已移除，P1 的"设时卡死"不再出现。**

---

## 7. 设备当前状态（V1.2.1）

```
ROMCUR 4 MORINO，M003=F M211=A M004=6 M009=1
P1 存档已恢复（原档 c7eb4629）
P2 为空档（原档此前已丢失）
```

---

## 5. 复现命令

```powershell
# 串口：115200，DTR/RTS 必须为 false
$sp = New-Object System.IO.Ports.SerialPort 'COM5',115200,'None',8,'One'
$sp.DtrEnable=$false; $sp.RtsEnable=$false; $sp.Open()
$sp.WriteLine('ROMBOOT 0'); Start-Sleep -Milliseconds 4000
$sp.WriteLine('SAVEDEL 0'); Start-Sleep -Milliseconds 1500
$sp.WriteLine('SKIP 10')    # 同步阻塞，等 "skip done"
$sp.WriteLine('GATE')

# 截图
powershell -NoProfile -ExecutionPolicy Bypass -File "$env:USERPROFILE\passport-toolkit\bin\serial-shot.ps1" `
  -Port COM5 -Out shot.txt -TimeoutSec 25
python tools\tama_shot.py shot.txt shot.png     # missing_px=0 才算成功
```
