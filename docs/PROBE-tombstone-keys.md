# 墓碑界面按键判定取证（P1 / MORINO / MOTHRA / UMINO / GENJINTCH）

日期：2026-12-03
范围：纯本地静态反汇编 + 离线模拟器插桩。**未接触串口 COM5/COM6，未修改 `firmware/tama-passport/` 下任何文件。**

## 0. 结论摘要

| 机型 | ROM | 触发组合 | 判定地址 | 判定方式 | 后续动作 |
|---|---|---|---|---|---|
| P1 | `TamagotchiP1.bin` (12288 B) | **A + C** | `0x0200`–`0x0205`，主循环调用点 `0x03B0` | 电平：当前掩码 == `0x5` | `0x0206` 新游戏初始化 |
| MORINO | `TamagotchiMorino.bin` (16384 B) | **A + C** | `0x03A7`–`0x03AA` | 电平：当前掩码 == `0x5` | `0x0216` 新游戏初始化 |
| MOTHRA | `TamagotchiMothra.bin` (16384 B) | **A + C** | `0x03AB`–`0x03B8` | 电平：去抖后掩码 == `0x5` + 状态门 | `0x0239` → `0x02E4` → `0x0208` |
| UMINO | `TamagotchiUmino.bin` (16384 B) | **A + C** | `0x0DDB`–`0x0DE9`，调用点 `0x03AD` | **边沿**：`M(0x1C)==5 且 M(0x1D)!=5` | `0x03CA` 清状态 → `jp 0x017D` 回主入口 |
| GENJINTCH | `TamagotchiGenjintch.bin` (16384 B) | **A + C** | `0x03A1`–`0x03AF` | 电平：去抖后掩码 == `0x5` + 状态门 | `0x0239` → `0x023F` → `0x0208` |

**四台 16K 机型全部是 A + C，与官方 FAQ 一致。没有一台用 A + B。**

三个问题的直接回答：

1. **是不是 A + C？** 是。四台全部 `cp A, 0x5`（`0b101` = bit2 A + bit0 C）。
2. **判定在哪个地址？** 见上表，逐条附指令片段见第 2 节。**不是「两个键同时按下」的严格同刻判定，而是「两键都处于按下状态的同一采样瞬间」**——先按 A 再按 C、只要 C 落下时 A 还按着，同样命中（UMINO 甚至专门靠这个边沿）。
3. **要按多久？** 不需要秒级。判据只要求「至少有一次键盘采样读到两键同时为低」。实测 latch 延迟 5–42 ms（见第 4 节），**工程上给 100 ms 就足够，1.5 s 是极大冗余**。

## 1. 键盘语义（五台共同的地基）

按键走 K0 = I/O `0xF40`，低有效，`mask` bit2=A、bit1=B、bit0=C。ROM 把 `(~K0) & 0x7` 存成一个「当前按下掩码」字节，各机型位置不同：

| 机型 | 当前掩码 | 边沿/上次值 | 去抖 |
|---|---|---|---|
| P1 | `M(0x26)` | `M(0x27)` 新按下位 | 无 |
| MORINO | `M(0x26)` | `M(0x27)` | 无 |
| MOTHRA | `M(0x02)` | `M(0x11)` | **连续 4 次一致**才写入 |
| GENJINTCH | `M(0x02)` | `M(0x11)` | **连续 4 次一致**才写入 |
| UMINO | `M(0x1C)` | `M(0x1D)` 上一次采样 | 无 |

K0 读取点（由插桩 core 的 `case 0xF40` 钩子实测，非静态猜测）：
P1 `0x017C`；MORINO `0x017A`；MOTHRA `0x0130 / 0x017B / 0x0704`；GENJINTCH `0x0130 / 0x0179 / 0x0704`；UMINO `0x0002`（唯一入口，通用 I/O 读子程序）。

按住 A+C 时钩子读到的原始值是 `0x0A`（`0xF & ~0x5`），与 `xor 0xF; and 0x7` 之后得 `0x5` 完全吻合。

## 2. 五台判定点原文

### P1 — `0x0200`（chord 检测器），主循环 `0x03B0`

```
0200  556  callz 0056
0201  521  callz 0021      ; 读键：A = M(0x26) 当前掩码，B = M(0x27) 边沿
0202  DC5  cp A, 0x5       ; 0b101 = A(bit2) + C(bit0)
0203  606  jp z, 0206      ; 命中 → 新游戏初始化，不返回
0204  D91  fan B, 0x1      ; 否则 Z = ((M(0x27) & 1) == 0)，即 C 无新按下
0205  FDF  ret
```

调用点（全 ROM 仅两处）：

```
03B0  400  call 0200      ; 状态 5 处理体主循环，每帧一次
03B1  6A1  jp z, 03A1     ; 未命中回 0x03A1
...
03C9  400  call 0200      ; 等待 C 键的循环
03CA  6C8  jp z, 03C8
```

状态 5 = 墓碑。状态字节 `M(0x5C)`，由 `0x0FD4` 写入，`0x0F7C` 处的决策树 `ld A,0x5; jp 0x0FD4` 置位；dispatch 入口 `0x0307`（`jpba` 表 `0x0301`–`0x0306`，表项 5 → `0x0374`）。状态 5 处理体范围 `0x0374`–`0x03CF`。

### MORINO — `0x03A8`

```
03A7  516  callz 0016     ; A = M(0x26) 当前掩码
03A8  DC5  cp A, 0x5
03A9  E42  pset 0x02
03AA  616  jp z, 0216     ; 命中 → 新游戏初始化
03AB  097  jp 0397
```

第二处 A+C（`0x02BE`，另一状态上下文，跳墓碑绘制 `0x054E`）：

```
02BE  DC5  cp A, 0x5
02C0  649  jp z, 0549
```

`0x0216`–`0x0234` 新游戏初始化（与 P1 `0x0206` 同构）：

```
0216  509  callz 0009
0217  5D3  callz 00D3
0218  5D9  callz 00D9
0219  810  ld Y, 0x10
021A  B72  ld X, 0x72
021B  585  callz 0085     ; 清 0x010..0x072
021C  F50  rst F, 0x0
021D  E0F  ld A, 0xF
021E  FE0  ld SPH, A      ; SP = 0xFF
021F  FF0  ld SPL, A
0220  44D  call 024D
0221  5CA  callz 00CA
0222  5DC  callz 00DC
0223  B10  ld X, 0x10
0224  872  ld Y, 0x72
0225  585  callz 0085
0226  500  callz 0000
0227  881  ld Y, 0x81
0228  5A3  callz 00A3
0229  E47  pset 0x07
022A  47D  call 077D
022B  5F7  callz 00F7
022C  B3C  ld X, 0x3C
022D  E2F  ld M(X), 0xF
022E  516  callz 0016
022F  D87  fan A, 0x7
0230  72E  jp nz, 022E     ; 等全部松手
0231  E48  pset 0x08
0232  405  call 0805
0233  E45  pset 0x05
0234  00D  jp 050D
```

### MOTHRA — `0x03AC`（去抖后掩码）

```
03AB  FA2  ld A, M(0x2)
03AC  DC5  cp A, 0x5
03AD  7D0  jp nz, 03D0
03AE  5F7  callz 00F7     ; Z = (M(0x0B) == 0xF)
03AF  6D2  jp z, 03D2
03B0  B09  ld X, 0x09
03B1  EE2  ldpx A, M(X)   ; A = M(0x09)
03B2  DC1  cp A, 0x1
03B3  2B9  jp c, 03B9     ; M(0x09) < 1 → 0x03B9
03B4  7D0  jp nz, 03D0
03B5  DE0  cp M(X), 0x0
03B6  7D0  jp nz, 03D0
03B7  E42  pset 0x02
03B8  039  jp 0239        ; 命中 → 0x0239
03B9  B03  ld X, 0x03     ; 另一分支：M(0x09) < 1
03BA  DA1  fan M(X), 0x1
03BB  7D0  jp nz, 03D0
```

```
0239  B09  ld X, 0x09
023A  911  lbpx M(X), 0x11 ; M(0x09) = M(0x0A) = 0x11
023B  B18  ld X, 0x18
023C  CE4  or M(X), 0x4    ; M(0x18) |= 0x04
023D  B1A  ld X, 0x1A
023E  900  lbpx M(X), 0x00 ; M(0x1A) = M(0x1B) = 0
023F  0E4  jp 02E4
02E4  E4E  pset 0x0E
02E5  405  call 0E05
02E6  008  jp 0208        ; 进入初始化/主流程
```

去抖（`0x0700`–`0x0723`）——`M(0x02)` 只在连续 4 次采样一致后才更新：

```
0704  EC3  ld A, M(Y)     ; Y=0x40 → K0
0705  D0F  xor A, 0xF
0706  C87  and A, 0x7
...
071A  C21  add M(X), 0x1  ; M(0x12) 计数
071B  DE4  cp M(X), 0x4
071C  223  jp c, 0723     ; < 4 次不更新
071D  B13  ld X, 0x13
071E  CAE  and M(X), 0xE
071F  F82  ld M(0x2), A   ; 稳定掩码落 M(0x02)
```

### GENJINTCH — `0x03A2`（与 MOTHRA 同构，整体偏移 −10 字节）

```
03A1  FA2  ld A, M(0x2)
03A2  DC5  cp A, 0x5
03A3  7C7  jp nz, 03C7
03A4  5F3  callz 00F3
03A5  E49  pset 0x09
03A6  6F1  jp z, 09F1
03A7  B09  ld X, 0x09
03A8  EE2  ldpx A, M(X)
03A9  DC1  cp A, 0x1
03AA  2B0  jp c, 03B0
03AB  7C7  jp nz, 03C7
03AC  DE0  cp M(X), 0x0
03AD  7C7  jp nz, 03C7
03AE  E42  pset 0x02
03AF  039  jp 0239
```

```
0239  B09  ld X, 0x09
023A  911  lbpx M(X), 0x11
023B  B18  ld X, 0x18
023C  CE4  or M(X), 0x4
023D  B1A  ld X, 0x1A
023E  900  lbpx M(X), 0x00
023F  0E2  jp 02E2
```

### UMINO — `0x0DDB`（唯一采用边沿判定的机型）

```
0DDB  515  callz 0015     ; A = 0, XP = 0
0DDC  E90  ld YP, A
0DDD  B1C  ld X, 0x1C
0DDE  81D  ld Y, 0x1D
0DDF  DE5  cp M(X), 0x5   ; 本次采样 == A+C
0DE0  7E8  jp nz, 0DE8
0DE1  DF5  cp M(Y), 0x5   ; 上次采样 != A+C
0DE2  6E8  jp z, 0DE8
0DE3  E10  ld B, 0x0
0DE4  5F2  callz 00F2
0DE5  515  callz 0015
0DE6  F42  szf            ; Z = 1 → 命中
0DE7  FDF  ret
0DE8  F5D  rzf            ; Z = 0
0DE9  FDF  ret
```

采样与调用：

```
0DEA  81C  ld Y, 0x1C
0DEB  511  callz 0011     ; B = M(0x1C) 旧值
0DEC  B1D  ld X, 0x1D
0DED  507  callz 0007
0DEE  EC9  ld M(X), B     ; M(0x1D) = 上次
0DEF  B40  ld X, 0x40
0DF0  500  callz 0000     ; A = K0
0DF1  D0F  xor A, 0xF
0DF2  C87  and A, 0x7
0DF3  ECC  ld M(Y), A     ; M(0x1C) = 本次
```

```
03AA  54A  callz 004A
03AB  6C2  jp z, 03C2
03AC  E4D  pset 0x0D
03AD  4DB  call 0DDB
03AE  6CA  jp z, 03CA     ; 命中 → 0x03CA
...
03CA  B19  ld X, 0x19
03CB  E20  ld M(X), 0x0
03CC  B11  ld X, 0x11
03CD  900  lbpx M(X), 0x00
03CE  B1A  ld X, 0x1A
03CF  E21  ld M(X), 0x1
03D0  5F4  callz 00F4
03D1  4D8  call 03D8
03D2  4D5  call 03D5
03D3  E41  pset 0x01
03D4  07D  jp 017D        ; 回主入口 0x0133（0x017D = jp 0133）
```

另两处调用：`0x0136`（`call 0DDB` 后 `jp z, 0E9F`）、`0x0C0E`。

## 3. 判定条件：同刻 vs 先后

**全部是「掩码 == 0x5」，也就是两键必须处于同时按住的状态；但按下时刻可以不同。**

原因：`cp A, 0x5` 比较的是**当前采样值**，不是按下顺序。先按 A（掩码 `0x4`）、再按 C（掩码变 `0x5`），下一次采样就满足。

唯一有顺序语义的是 UMINO，但它要求的不是「C 先/后」，而是「**从非 5 跳到 5**」：

- 上一采样 `M(0x1D) != 5`，本次 `M(0x1C) == 5` → 命中。
- 因此 UMINO 反而**必须在两键齐按之前处于松开状态**；如果一直按住不放，只会触发一次。这也解释了为什么 UMINO 用边沿而不是电平——避免长按重复触发。

MOTHRA / GENJINTCH 的 `M(0x02)` 需要连续 4 次采样一致才更新，因此对「同时按住」的稳定性要求最高：两键必须在同一稳定窗口内保持。

## 4. 需要按多久（实测）

测量方法：`probe_tomb_holdtime.exe` 在同一瞬间注入 A+C（`dg_set_button(4,1)` + `dg_set_button(1,1)`），然后逐步 `dg_step()`，记录目标掩码字节首次变为 `0x5` 所经过的 `dg_osc1_ticks()` 差值。

`dg_osc1_ticks()` 计的是 32768 Hz 晶振周期（core 内 `dg_step()` 每步固定触发 7 次 tick，与 `dg_set_clock_hz()` 参数无关），故 **1 ms = 32.768 ticks**。

| 机型 | 监视字节 | boot=3000 步 | boot=8000 步 | boot=20000 步 |
|---|---|---|---|---|
| P1 | `M(0x26)` | 23.83 ms | 9.19 ms | 18.43 ms |
| MORINO | `M(0x26)` | 5.52 ms | 14.62 ms | 30.49 ms |
| MOTHRA | `M(0x02)` | 9.83 ms | 26.34 ms | 26.34 ms |
| GENJINTCH | `M(0x02)` | 10.10 ms | 41.78 ms | 26.06 ms |
| UMINO | `M(0x1C)` | 24.57 ms | 6.84 ms | 26.67 ms |

这些数值取决于注入时刻相对键盘采样相位的偏移，**不是固定阈值**，而是「最坏情况下要等一个采样周期」。范围 5–42 ms。

工程结论：

- **下限**：约 5 ms（恰好赶上一次采样）。
- **典型**：10–40 ms。
- **建议固件注入时长**：**100 ms**（≥3 倍余量，覆盖 Mothra/Genjintch 的 4 次去抖）。当前固件 `ac_inject()` 用 1500 ms，属于过度保守但无害。
- 唯一需要注意的是 UMINO 的边沿语义：**注入前必须先确保两键都松开至少一个采样周期**，否则不会触发。

## 5. 探针源码

全部位于 `<workstation>\tama-probe\`，文件名以 `probe_tomb_` 开头：

| 文件 | 作用 |
|---|---|
| `probe_tomb_k0read.c/.exe` | K0 读点直方图（idle / held 两阶段），证实四台都读 `0xF40` |
| `probe_tomb_holdtime.c/.exe` | 第 4 节的 latch 延迟测量 |
| `probe_tomb_clock.c/.exe` | 逐步打印 pc / osc1 / 扫描计数 / VRAM 哈希，用于判断游戏时钟是否推进 |
| `probe_tomb_setclock.c/.exe` | 逐键 press + snap，复现开机设时序列并观察 VRAM |
| `probe_tomb_raminject.c/.exe` | 写 RAM 后跑并输出 top-24 PC 直方图 |
| `probe_tomb_tombstone.c/.exe` | 尝试 poke 状态字节强制进入墓碑态，并注入 A+C |
| `probe_tomb_vramart.c/.exe` | VRAM 32×40 ASCII 打印 + raw dump |
| `probe_tomb_memtrace.c/.exe` | 基于 DG_MEM_TRACE 的全 RAM 写追踪 |
| `probe_tomb_scanram.py` | 列所有 `ld X, 0xNN` 命中及上下文 |
| `probe_tomb_show.py` | 按 PC 区间打印反汇编 |
| `probe_tomb_findac.py` | 列所有 `cp A/B, 0x5` 及上下文 |
| `probe_tomb_acchain.py` | 解析 `cp A,0x5` 之后的分支目标并展开 |
| `probe_tomb_ctx.py` | 打印 `ld X, 0x40` 前后窗口 |
| `probe_core_keys\digimon_core_keys.c/.h` | core 插桩副本：`case 0xF40` 加 `dg_key_trace_read(pc, value)` 钩子 |

反汇编产物（同目录）：`dis_P1.txt`、`dis_Morino.txt`、`dis_Mothra.txt`、`dis_Umino.txt`、`dis_Genjintch.txt`，格式 `PC  OPC  MNEMONIC`，每行一个 16-bit word。

构建：

```powershell
cd <workstation>\tama-probe
& <workstation>\w64devkit\bin\gcc.exe -O2 -std=c99 -Iprobe_core_keys `
  -o probe_tomb_holdtime.exe probe_tomb_holdtime.c probe_core_keys\digimon_core_keys.c
```

复现某一台的 latch 延迟：

```powershell
.\probe_tomb_holdtime.exe "<workstation>\Desktop\dsh sth\tama dg roms\tama roms\TamagotchiMorino.bin" 1600000 8000 26 5 600000
```

## 6. 未证实项

以下是本轮**未能**在模拟器里闭环验证的部分，如实记录。

### 6.1 墓碑状态未能在模拟器中强制复现

目标：把 `M(0x5C)` 直接写 5，让 PC 进入状态 5 处理体 `0x0374`，再注入 A+C 观察是否回到蛋画面。

实际结果：`probe_tomb_tombstone.exe` 对 P1 连续 400 次 poke `M(0x5C)=5`，PC **从未**落入 `0x0374`–`0x0400`，始终停在 `0x01E0` 附近。

原因（已定位）：`M(0x5C)` 只在 `0x0307` 的 dispatch 里被读取并清零（`ld X,0x5C; ld A,M(X); ld M(X),0x0; jpba`），而 `0x0307` 全 ROM 只有两个调用点 `0x02C1` 和 `0x054B`。poke 一个只在特定调用链里被消费的字节，不会改变主循环走向。

### 6.2 自然饿死进入墓碑不可行（纯 `dg_step` 驱动）

`probe_death.exe` 在 P1 上跑 40 个游戏小时，VRAM 与 RAM **完全静止**（ink 恒 63），蛋始终不孵化。

`probe_tomb_clock.exe` 进一步确认：CPU 与键盘扫描中断都在正常跑（5M 步 → `osc1_ticks = 28272790`，PC 持续变化，`M(0x5A)` 扫描计数在 0–F 循环），但游戏时钟不推进——`M(0x22..0x23)`（扫描累加器）恒为 `0x00`。

`M(0x009)` 在全 ROM 只有一处写（`PC=0x05B8`），且实测 5 次写入全部写 0。**ROM 自身从不把 `M(0x009)` 置 1**；HANDOVER 里记录的「`M009=1` 才正常」是外部注入的魔数，不是 ROM 的孵化条件。

结论：**本轮的 A+C 判定结论完全来自静态反汇编 + K0 读取钩子的运行时佐证，没有依赖墓碑态的动态复现。** 静态证据链是完整的（K0 钩子证实读点 → 掩码字节 → `cp A,0x5` → 跳转到初始化例程），但「在墓碑画面下按 A+C 真的会长出新蛋」这一步的**画面级**验证在本环境内未完成。

### 6.3 MOTHRA / GENJINTCH 的 `0x0239` 语义

`0x0239` 把 `M(0x09)/M(0x0A)` 置 `0x11`、`M(0x18) |= 0x04`、清 `M(0x1A)/M(0x1B)`，然后跳到 `0x02E4`（`call 0x0E05` → `jp 0x0208`）。

结构上与 P1 的 `0x0206`、MORINO 的 `0x0216` 同类（清状态 + 进初始化），但 `0x11` 这个 sentinel 值的具体含义（是「新蛋」还是「重置进度」）**未从代码确认**。判定点 `cp A,0x5` 本身是确定的。

### 6.4 UMINO `0x03D4` 的 `jp 0x017D`

`0x017D` 是 `jp 0x0133`（主入口），不是硬复位向量 `0x0110`。配合 `0x03CA`–`0x03CF` 的清状态动作，效果上等同于「重新开始」，但严格说这是**软重启到主循环**，不是 CPU 复位。是否会让蛋重新出现，未做画面级验证。

### 6.5 四台的墓碑绘制地址只确认了 MORINO 与 P1

MORINO `0x054E`（`ld X,0xE0; ld A,0xC; ld B,0x0; pset 0x07; call 0x07B9`）与 P1 `0x0558`（同构，`call 0x07A5`）已确认为 sprite 绘制调用（`0x0549`/`0x0553` 之前的 `callz` 是前置清屏）。MOTHRA / GENJINTCH / UMINO 的对应绘制例程未逐一定位——本轮聚焦在判定逻辑，绘制不是必需证据。

## 7. 对固件的建议

当前 `digimon_app.c` 的 `ac_inject(uint32_t ms)` 用 1500 ms 等待 VRAM 哈希变化。基于第 4 节实测：

- 判定阈值在 5–42 ms 量级，1500 ms 是 35 倍以上冗余，功能上没问题。
- 若要在 UMINO 上提高成功率，注入前应保证 A、C 已松开至少一个采样周期（当前代码在注入前若刚从别的按键序列切过来，可能存在边沿被吃掉的情况）。
- MOTHRA / GENJINTCH 需要 4 次一致采样，若将来缩短 `AC_HOLD_US`，**不要低于 60 ms**。

