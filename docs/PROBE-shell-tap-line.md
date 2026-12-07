# PROBE · MORINO 拍壳输入线与捕食者画面退出条件

> 目标 ROM：`morino_slot4.bin`（16,384 B / 8,192 words）
> 反汇编：`<workstation>\tama-probe\dis_Morino.txt`（8,193 行，**行号 = 地址 + 2**）
> 采样日志：`<workstation>\tama-probe\trace_alert.txt`（63,109,494 指令的 RAM 写直方图）、`probe_morino_alert.txt`（VRAM 位写报告）
> 本文所有地址均可用 `Select-String -Path dis_Morino.txt -Pattern '^0F16'` 复现。

---

## 1. 结论摘要

1. **拍壳没有第 4 条输入线。** ROM 全篇只从 `0xF40`（K0）取键，且 `0x017C` 一句 `and B, 0x7` 把 bit3 硬丢掉；`0xF41`（K1）与 `0xF42`–`0xF4F`（P 口）在 61M 指令窗口内读取次数为 **0**。
2. **捕食者画面是「事件（event）」而不是「场景」**：`RAM[0x5C]=3` → `0x0304` 表项 → `0x0DB7` 启动，`RAM[0x4B]=0xF` 点亮状态；结束由 `0x09E3 call 0829` 返回的**进位标志 C=0** 触发 `0x09E8` 清 `RAM[0x4B]`。
3. **按键退出有两条路径，都被堵住**：`0x0820` / `0x0827` 的 `callz 00A2` 因紧邻的 `fan B,0x5` / `fan B,0x2` 把 Z 清 0 而永不执行（死代码）；另一条 `0x0E2E`→`0x0EB4 and B,RAM[0x74]` 需要 `RAM[0x74]` 非零，而该字节只有 `0x0A2E`（事件激活）与 `0x1B6C`（开机）两个写者，本机模拟器里只跑过后者。

---

## 2. Q1 · 拍壳信号的读取点在哪里

### 2.1 全 ROM 的 K0 读点：只有两处

**主读点 `0x0176`–`0x0186`**（`dis_Morino.txt:377-387`）：

```
0176  5D6  callz 00D6    ; XP ← 0xF（切到 I/O 页）
0177  B02  ld X, 0x02
0178  EC2  ld A, M(X)    ; A = 0xF02（IPT，中断优先级）
0179  B40  ld X, 0x40
017A  EC6  ld B, M(X)    ; ★ B = 0xF40 = K0
017B  D1F  xor B, 0xF    ; 反相（端口上拉，按下=0）
017C  C97  and B, 0x7    ; ★★★ 只保留 bit0-2，bit3 丢弃 ★★★
017D  5CA  callz 00CA    ; XP ← 0（切回 RAM 页）
017E  B10  ld X, 0x10
017F  EC2  ld A, M(X)    ; A = RAM[0x010]
0180  B5A  ld X, 0x5A
0181  A88  add M(X), A   ; RAM[0x5A] += RAM[0x010]（按键增量累加）
0182  B22  ld X, 0x22
0183  5E6  callz 00E6    ; 16 位减法工具
0184  B26  ld X, 0x26
0185  EC2  ld A, M(X)    ; A = RAM[0x26]（旧键值）
0186  EE9  ldpx M(X), B  ; ★ RAM[0x26] ← B（键值提交），X → 0x27
0187  AE1  xor A, B      ; A = old ^ new
0188  AC1  and A, B      ; A = (old ^ new) & new = 上升沿
```

`0x017C` 的 `and B, 0x7` 是决定性的一句：**K0 bit3 在进入任何逻辑之前就被抹掉**。这直接解释了实测事实 4（注入 mask 8 连 `?` 框都点不亮）。

**次读点 `0x023B`–`0x024A`**（`dis_Morino.txt:573-588`）：

```
023B  840  ld Y, 0x40
023E  ECB  ld M(X), M(Y)   ; ★ RAM[0x70] ← K0 原值（未反相、未掩码，含 bit3）
023F  CA7  and M(X), 0x7   ; ★ 紧接着又抹掉 bit3
0249  DE3  cp M(X), 0x3    ; 判 K0&7 == 3（双键同按）
024A  64F  jp z, 024F
```

这条路径把原始 K0 暂存到 `RAM[0x70]`，但**下一条指令立刻 `and 0x7`**，bit3 依然进不了任何判定。

### 2.2 动态核对：读次数

`probe_morino_alert.txt` 头部记录（`probe_tap.exe`，61,101,722 指令）：

| 端口 | 地址 | 读取次数 | 热点 PC |
|---|---|---|---|
| K0 bit0-3 | `0xF40` | **385,499** | `0x17A` : 385,498 / `0x23E` : 1 |
| K1 bit0-3 | `0xF41` | **0** | — |
| P0-P3 | `0xF42`-`0xF45` | **0** | — |
| IK0（中断键） | `0xF04` | **0** | — |

`0x0F0C` 处静态看起来像读 K0（`B40 ld X,0x40` + `DE0 cp M(X),0`），但那时 XP=0，读到的是 `RAM[0x040]`，**动态命中数为 0**，是反汇编阅读陷阱。

### 2.3 读到的值的去向

```
K0 ──(xor 0xF)──(and 0x7)──► B
                              ├─► RAM[0x26]  （0x0186 提交，447,051 次/分钟级）
                              └─► RAM[0x27]  （0x0189 or M(X),A，边沿锁存）
RAM[0x26] ──0x0016──► RAM[0x28]（本帧键值）, RAM[0x29]（本帧边沿），并清 RAM[0x27]
RAM[0x26] ──0x07F3──► 图标带位图（0x07E4-0x07FD 段，A 来自 RAM[0x2C] 右移）
```

`0x0016` 的取键实现（`dis_Morino.txt:21-26`）：

```
0016  B02  ld X, 0x02
0017  522  callz 0022    ; 保存 X 并 halt 到下一帧
0018  5CA  callz 00CA    ; XP ← 0
0019  B26  ld X, 0x26
001A  509  callz 0009    ; ei（临界区）
001B  EE2  ldpx A, M(X)  ; A = RAM[0x26]，X → 0x27
001C  EC6  ld B, M(X)    ; B = RAM[0x27]（边沿锁存）
001D  E60  ldpx M(X),0x0 ; RAM[0x27] = 0，X → 0x28
001E  500  callz 0000    ; di
001F  EE8  ldpx M(X),A   ; RAM[0x28] = A，X → 0x29
0020  EC9  ld M(X),B     ; RAM[0x29] = B
```

### 2.4 「只在特定 RAM 状态下才执行」的读

`0x023B` 那条受 `0x0227`–`0x0237` 的条件链保护，只在 `RAM[0x7B] != 0` 且走双键检测路径时执行；61M 指令里只命中 1 次，等于实际不参与常规输入。

**Q1 结论：拍壳信号没有专用读取点。它的物理信号若走 K0 bit3，会在 `0x017C` 被丢弃；若走 K1/P 口，则根本没有代码去读。**

---

## 3. Q2 · 捕食者画面的退出条件

### 3.1 先厘清一个关键误解：`0x0F16` 不是捕食者画面的主体

`0x0F16` 是**每帧场景调度器**，9 个调用点（`416 call 0F16`）：`0x02B8 / 0x0328 / 0x0430 / 0x0523 / 0x0607 / 0x06F0 / 0x0842 / 0x086B / 0x08FB`。

它开头两条就把寻址页定死：

```
0F16  5DC  callz 00DC   ; YP ← 2
0F17  5CA  callz 00CA   ; XP ← 0
0F18  B7C  ld X, 0x7C
0F19  DEF  cp M(X), 0xF
0F1A  7F1  jp nz, 0FF1  ; RAM[0x7C] != 0xF → 直接返回
0F1B  B5C  ld X, 0x5C
0F1C  DE0  cp M(X), 0x0
0F1D  7F1  jp nz, 0FF1  ; 已有场景请求 → 不覆盖
```

所以函数体内 `Y=nn` 指 `RAM[0x2nn]`，`X=nn` 指 `RAM[0x0nn]`——这一点会让纯静态阅读全面跑偏（例如 `0x0F42` 的 `X=0x14` 是 `RAM[0x014]`，`0x0F7C` 的 `Y=0x15` 是 `RAM[0x215]`）。

**重要矛盾（必须两边都写）：**
- 任务给的实测事实 5：`RAM[0x7C]` 恒 `0xF`。
- 本机模拟器 63M 指令直方图：`0x07C n=135637 or=3 last=3@pc81D@63109346`——**全程只写过值 3，从未到 0xF**，因此 `0x0F16` 在整个模拟器运行里一次都没执行过（`probe_morino_alert.txt` 中 `0F16` 命中 0 次）。

两边对不上，说明模拟器停留在「非游戏画面」（`0x1B6B` 开机初始化把 `RAM[0x7C]` 设成 3，见 `0x1B6C`-`0x1B6E`）。**本节后续结论以静态代码为准，模拟器数据仅作旁证。**

### 3.2 `0x0F16` 内部四个子程序在干什么

**`0x0FF6` — 16 位阈值比较器**（`dis_Morino.txt:3985-3999`）：

```
0FF6  831  ld Y, 0x31
0FF7  4FA  call 0FFA
0FF8  2F4  jp c, 0FF4     ; 未到阈值 → 0FF4（rcf，强制 C=0 返回）
0FF9  833  ld Y, 0x33     ; 第二阈值
0FFA  F07  cp B, M(Y)     ; B vs RAM[0x231]
0FFB  7FE  jp nz, 0FFE    ; 不等 → 直接返回（C 由 cp 决定）
0FFC  A3F  adc YL, 0xF    ; YL ← 0x30（E0C6200 的 4 位立即数 0xF = -1）
0FFD  F03  cp A, M(Y)     ; A vs RAM[0x230]
0FFE  FDF  ret
0FF4  F5E  rcf
0FF5  FDF  ret            ; C=0 返回
```

因 YP=2，实际比较 `(RAM[0x15]:RAM[0x14])` 与 `(RAM[0x231]:RAM[0x230])`、`(RAM[0x233]:RAM[0x232])`。**C=0 表示「还没到阈值」，C=1 表示「到了」**——这与 `0x0F49 jp nc, 0F60`（未到 → 走上限保护分支）对得上。这是全 ROM 唯一的 16 位比较器，事件时长、生长阶段全靠它。

**`0x0F45` 起的事件分支**：

```
0F45  B4A  ld X, 0x4A
0F46  DA8  fan M(X), 0x8   ; ★ RAM[0x4A] bit3 = 事件进行中
0F47  678  jp z, 0F78      ; bit3=0 → 走普通场景判定
0F48  4F6  call 0FF6
0F49  360  jp nc, 0F60     ; 未到阈值 → 0F60
0F4A  B4A  ld X, 0x4A
0F4B  9F0  lbpx M(X), 0xF0 ; ★ RAM[0x4A] = 0xF0（清 bit3，事件结束）
0F4C  F44  sdf
0F4D  B54  ld X, 0x54
0F4E  C21  add M(X), 0x1   ; RAM[0x54] BCD +1
0F4F  EE0  inc X
0F50  C60  adc M(X), 0x0   ; RAM[0x55] += carry
0F51  F5B  rdf
0F52  355  jp nc, 0F55
0F53  B54  ld X, 0x54
0F54  999  lbpx M(X), 0x99 ; 饱和 0x99
0F55  B50  ld X, 0x50
0F56  DEF  cp M(X), 0xF    ; RAM[0x50] == 0xF ?
0F57  7F1  jp nz, 0FF1
0F58  810  ld Y, 0x10
0F59  5BC  callz 00BC      ; RAM[0x210] | RAM[0x211]
0F5A  7F1  jp nz, 0FF1
0F5B  834  ld Y, 0x34
0F5C  46B  call 0F6B      ; ★ 结算 1（对 RAM[0x234]）
0F5D  836  ld Y, 0x36
0F5E  46B  call 0F6B      ; ★ 结算 2（对 RAM[0x236]）
0F5F  0F1  jp 0FF1
0F60  805  ld Y, 0x05      ; ★ RAM[0x205]（事件计时器高半字节）
0F61  DFF  cp M(Y), 0xF
0F62  66A  jp z, 0F6A
0F63  DF4  cp M(Y), 0x4
0F64  26A  jp c, 0F6A      ; < 4 → 跳过
0F65  E3F  ld M(Y), 0xF    ; ★ 强制饱和到 0xF
0F66  B41  ld X, 0x41
0F67  C2C  add M(X), 0xC   ; RAM[0x041] += 0xC
0F68  26A  jp c, 0F6A      ; 进位 → 跳过清零
0F69  E20  ld M(X), 0x0    ; 否则 RAM[0x041] = 0
0F6A  0F1  jp 0FF1         ; 统一返回
```

**`0x0F78`（无事件时的场景判定）**：

```
0F78  4F6  call 0FF6
0F79  27C  jp c, 0F7C      ; 未到第一阈值 → 0F7C
0F7A  E01  ld A, 0x1       ; 到阈值 → 场景 1（"?" 框第一次亮）
0F7B  0EF  jp 0FEF
0F7C  815  ld Y, 0x15
0F7D  DF3  cp M(Y), 0x3    ; RAM[0x215] vs 3
0F7E  28A  jp c, 0F8A
0F7F  E30  ld M(Y), 0x0    ; RAM[0x215] = 0
0F80  B40  ld X, 0x40
0F81  DEC  cp M(X), 0xC    ; ★ RAM[0x040] vs 0xC（不是端口！）
0F82  28A  jp c, 0F8A
0F83  B41  ld X, 0x41
0F84  DEC  cp M(X), 0xC    ; RAM[0x041] vs 0xC
0F85  28A  jp c, 0F8A
0F86  B42  ld X, 0x42
0F87  DEF  cp M(X), 0xF    ; RAM[0x042] vs 0xF
0F88  C60  adc M(X), 0x0
0F89  08A  jp 0F8A
0F8A  B49  ld X, 0x49
0F8B  83C  ld Y, 0x3C
0F8C  F0B  cp M(X), M(Y)   ; RAM[0x049] vs RAM[0x23C]
0F8D  290  jp c, 0F90
0F8E  E06  ld A, 0x6       ; 场景 6
0F8F  0EF  jp 0FEF
```

**`0x0F96`（场景 5 入口）**：

```
0F90  810  ld Y, 0x10
0F91  5BC  callz 00BC
0F92  79E  jp nz, 0F9E
0F93  B50  ld X, 0x50
0F94  DEF  cp M(X), 0xF
0F95  398  jp nc, 0F98
0F96  E05  ld A, 0x5       ; 场景 5
0F97  0EF  jp 0FEF
0F98  B4E  ld X, 0x4E
0F99  E2F  ld M(X), 0xF    ; RAM[0x4E] = 0xF
0F9A  83C  ld Y, 0x3C
0F9B  E31  ld M(Y), 0x1    ; RAM[0x23C] = 1
0F9C  83D  ld Y, 0x3D
0F9D  E31  ld M(Y), 0x1    ; RAM[0x23D] = 1
0F9E  B21  ld X, 0x21
0F9F  DE0  cp M(X), 0x0    ; RAM[0x021] vs 0
0FA0  6A4  jp z, 0FA4
0FA1  E20  ld M(X), 0x0
0FA2  E04  ld A, 0x4       ; 场景 4
```

**`0x0FE9`（场景 7 入口）**：

```
0FE9  B18  ld X, 0x18
0FEA  DA8  fan M(X), 0x8  ; RAM[0x018] bit3
0FEB  6EE  jp z, 0FEE
0FEC  E07  ld A, 0x7       ; 场景 7（进化/死亡）
```

场景号统一在 `0x0FEF` 写入：`B5C ld X, 0x5C; EC8 ld M(X), A`。

### 3.3 `RAM[0x4A] bit3` 的消费者

| 地址 | 指令 | 作用 |
|---|---|---|
| `0x0F46` | `fan M(X), 0x8` | 场景调度器里分流事件/普通 |
| `0x0CC8` | `fan M(X), 8` | 事件计时器递增开关 |
| `0x030F` | `ld M(X), 0xF` | 场景 0 启动时点亮 bit3 |

计时器递增（`0x0CC4`–`0x0CCE`，`dis_Morino.txt:3270-3279`）：

```
0CC4  B4A  ld X, 0x4A
0CC5  DA8  fan M(X), 0x8
0CC6  6D0  jp z, 0CD0      ; 无事件 → 跳过
0CC7  5D3  callz 00D3      ; XP ← 2
0CC8  B04  ld X, 0x04
0CC9  C21  add M(X), 0x1   ; ★ RAM[0x204] += 1
0CCA  EE0  inc X
0CCB  C60  adc M(X), 0x0   ; ★ RAM[0x205] += carry
0CCC  3CF  jp nc, 0CCF
0CCD  B04  ld X, 0x04
0CCE  9FF  lbpx M(X), 0xFF ; 溢出 → RAM[0x204] = 0xFF
0CCF  FDF  ret
```

**`RAM[0x204:0x205]` 就是事件计时器，`RAM[0x4A] bit3` 是它唯一的开关。** 这条链完整、自洽。

### 3.4 捕食者画面的真正主体：`0x09D3`

场景 3（`RAM[0x5C]=3`）由 `0x0304 jp 0334` → `0x0334 jp 0DB7` 进入。`0x0DB7` 做三件事：

```
0DB7  B4B  ld X, 0x4B
0DB8  E2F  ld M(X), 0xF    ; ★ RAM[0x4B] = 0xF（"?" 框激活标志）
0DB9  E05  ld A, 0x5
0DBA  E18  ld B, 0x8
0DBB  802  ld Y, 0x02
0DBC  5F5  callz 00F5      ; → 0x00F5 = pset 0x0E; jp 0E2E
0DBD  5D9  callz 00D9      ; YP ← 0
0DBE  84D  ld Y, 0x4D
0DBF  DF8  cp M(Y), 0x8
0DC0  C70  adc M(Y), 0x0   ; ★ RAM[0x4D] 递增到 8 饱和
```

**这才是画面本体**：`0x0E2E`–`0x0EB8` 是「?" 框 + 双精灵」的逐帧渲染与判定循环，`0x09D3` 是它的外层调用者。

`0x09D3` 的退出逻辑（`dis_Morino.txt:2517-2531`）：

```
09D3  B4B  ld X, 0x4B
09D4  EC2  ld A, M(X)
09D5  C81  and A, 0x1
09D6  D01  xor A, 0x1
09D7  B78  ld X, 0x78
09D8  EC8  ld M(X), A      ; RAM[0x78] = ~RAM[0x4B] bit0
09D9  B90  ld X, 0x90
09DA  9FF  lbpx M(X), 0xFF ; 写 VRAM 0x90-0x97 字模（8 字节）
...
09E2  E48  pset 0x08
09E3  429  call 0829       ; ★★★ 每帧调用的画面+判定函数
09E4  3E8  jp nc, 09E8     ; ★ C=0 → 结束事件
09E5  E45  pset 0x05
09E6  70D  jp nz, 050D
09E7  0EF  jp 09EF
09E8  B4B  ld X, 0x4B
09E9  DC0  cp A, 0x0
09EA  6EE  jp z, 09EE
09EB  E20  ld M(X), 0x0    ; ★★★ RAM[0x4B] = 0（事件结束）
09EC  5D3  callz 00D3
09ED  B05  ld X, 0x05
09EE  E2F  ld M(X), 0xF    ; RAM[0x205] = 0xF（计时器饱和）
09EF  E45  pset 0x05
09F0  010  jp 0510
```

### 3.5 `0x0829`：退出分支是死代码

```
080A  531  callz 0031
080B  E45  pset 0x05
080C  486  call 0586
080D  E44  pset 0x04
080E  4A8  call 04A8
080F  5D0  callz 00D0      ; XP ← 1
0810  B80  ld X, 0x80
0811  E06  ld A, 0x6
0812  E14  ld B, 0x4
0813  E47  pset 0x07
0814  4B9  call 07B9        ; 画精灵 6
0815  BB0  ld X, 0xB0
0816  E07  ld A, 0x7
0817  E14  ld B, 0x4
0818  E47  pset 0x07
0819  4B9  call 07B9        ; 画精灵 7
081A  546  callz 0046
081B  516  callz 0016      ; 取键 → B = RAM[0x27] 边沿
081C  B7C  ld X, 0x7C
081D  E23  ld M(X), 0x3    ; RAM[0x7C] = 3（"忙"）
081E  D95  fan B, 0x5      ; ★ 测 A(bit2)|C(bit0)，一旦为真 Z=0
081F  625  jp z, 0825      ; 无键 → 0825
0820  5A2  callz 00A2      ; ★★★ Z=0，callz 不执行 → 死代码 ★★★
0821  5D3  callz 00D3
0822  B22  ld X, 0x22
0823  D21  xor M(X), 0x1
0824  00A  jp 080A
0825  D92  fan B, 0x2      ; ★ 测 B 键，为真 Z=0
0826  61B  jp z, 081B
0827  5A2  callz 00A2      ; ★★★ 同样 Z=0，永不执行 ★★★
0828  FDF  ret
```

`fan`（AND）在结果为真时清 Z。所以：

- `0x081E` 判定「有 A 或 C 键」成立 → Z=0 → `0x0820 callz 00A2` **跳过**
- `0x0825` 判定「有 B 键」成立 → Z=0 → `0x0827 callz 00A2` **跳过**

**两条按键退出路径都不执行。** 这与实测事实 3（A 单发、A 五连发、B、C、A+C、ABC 全按都退不出）**完全一致**。

### 3.6 `RAM[0x74]`：退出掩码的两个写者（重要修正）

`0x0EB4` 用 `RAM[0x74]` 当退出掩码。这个字节有**两个**写者，不是只有一个：

```
0A2B  B50  ld X, 0x50
0A2C  E65  ldpx M(X), 0x5   ; RAM[0x50] = 5
0A2D  B74  ld X, 0x74
0A2E  E6F  ldpx M(X), 0xF   ; ★★ RAM[0x74] = 0xF（事件激活路径）
0A2F  E49  pset 0x09
0A30  46D  call 096D
0A31  5F7  callz 00F7
0A32  E4D  pset 0x0D
0A33  0E3  jp 0DE3           ; → 事件激活入口
```

```
1B6B  B74  ld X, 0x74
1B6C  E60  ldpx M(X), 0x0   ; ★ RAM[0x74] = 0（开机初始化）
1B6D  B7C  ld X, 0x7C
1B6E  E23  ld M(X), 0x3
```

**所以正确表述是：`RAM[0x74]` 开机为 0，走 `0x0A2D` 事件激活路径时被置 0xF。**

动态核对：`trace_alert.txt` 记 `0x074 n=2 or=0 last=0@pc1B6C@764`——两次写都发生在开机（OR 值为 0，说明 0x0A2E 那条 `0xF` 从来没执行）。**本机模拟器里事件激活路径没走过，所以掩码一直是 0。**

这解释了为什么实测里按键退不出，但**不能推广成「ROM 设计上就锁死按键」**：在事件由 `0x0A2D` 正常激活的机器上，`RAM[0x74]=0xF`，`0x0EB4 and B,M(X)` 就会放行任意键的低 3 位。

**那实测为何仍退不出？** 推测原因在 `0x0EAE`/`0x0EAF` 两个 `callz` 的前置条件：`0x0EAF callz 0016` 只有在上一条 `0x0EAE callz 0044` 返回 Z=1 时才执行；若 Z=0，B 保持 `0x0EB7 call 07B7` 的残值，按键根本没被读进来。这一点未在运行时证实。

### 3.7 为什么最终会自己恢复（6-8 秒）

唯一生效的出口是 `0x09E4 jp nc, 09E8`——需要 `0x0829` 返回时 **C=0**。

`0x0829` 返回前最后一次改 C 的是 `0x0819 call 07B9`（精灵绘制，`0x07B9` 内 `cp B, 0x6` 会定 C），之后 `0x081A`–`0x0828` 全是 `ld` / `fan` / `jp` / `callz`，**不改 C**。

- `B=4 < 6` → `cp B,0x6` 产生借位 C=1 → `0x09E4` **不跳**，继续事件。
- 要让 C=0，只能是 `0x081A callz 0046` 的绘图链（`0x0049` 内大量 `scf`/`rcf`/`adc`）在某个帧把它翻成 0。

```
0046  449  call 0049
0047  B02  ld X, 0x02
0048  022  jp 0022        ; halt 到下一帧
0049  5F9  callz 00F9
004A  5CA  callz 00CA
...
0055  F5E  rcf             ; ★ 明确清 C
0056  A27  adc YH, 0x7
0064  F41  scf             ; ★ 明确置 C
0065  48F  call 008F
```

**推测：** `0x0049` 的绘制链在「精灵已画完 / 帧计数到界」时返回 C=0，触发 `0x09E8`。这条链每一帧都跑，所以恢复时间由帧节拍（`0x0022` 的 `halt` + 定时器中断）决定，实测 6-8 秒 ≈ `RAM[0x4D]` 从 0 涨到 8 的时间。

### 3.8 结算：成功驱赶 vs 被攻击

| 结果 | 触发点 | 写哪些 RAM |
|---|---|---|
| **超时自愈** | `0x09E4 jp nc` → `0x09E8` | `RAM[0x4B]=0`、`RAM[0x205]=0xF` |
| **成功驱赶**（按键） | `0x0820` / `0x0827` → `0x00A2` | **不可达（死代码）** |
| **被攻击** | 未找到独立分支 | 推测复用超时路径 |

`0x00A2` 是「请求关闭场景」的通道（`0x00A2 ld Y,0x93; ld B,0xF; ...`）。它被 `0x0820`/`0x0827` 调用是设计意图，但条件写错导致永不执行。

### 3.9 `RAM[0x003]` / `RAM[0x004]` 的真实语义

实测事实 2 的「`RAM[0x004]` 6/7→0xF、`RAM[0x003]` F→0」在 `0x0435`–`0x0450` 找到源头（`dis_Morino.txt:1078-1091`）：

```
0435  5F9  callz 00F9
0436  5CA  callz 00CA      ; XP ← 0
0437  B4B  ld X, 0x4B
0438  DE0  cp M(X), 0x0
0439  740  jp nz, 0440     ; RAM[0x4B] != 0（事件中）→ 闪烁分支
043A  E4A  pset 0x0A
043B  4F5  call 0AF5       ; 清屏填充（见下，不是"图标绘制"）
043C  E00  ld A, 0x0
043D  E12  ld B, 0x2
043E  473  call 0473       ; 设 VRAM 段 0 参数 2
043F  070  jp 0470
0440  E0A  ld A, 0xA
0441  E13  ld B, 0x3
0442  473  call 0473       ; 设 VRAM 段 0xA 参数 3
0443  5CA  callz 00CA
0444  B7E  ld X, 0x7E
0445  C21  add M(X), 0x1   ; RAM[0x7E] += 1（帧计数）
0446  EC2  ld A, M(X)
0447  E8C  rrc A           ; A >>= 1
0448  C81  and A, 0x1       ; 取 bit1
0449  C06  add A, 0x6       ; → 6 或 7
044A  F84  ld M(0x4), A    ; ★ RAM[0x004] = 6 或 7（交替闪烁）
044B  B4D  ld X, 0x4D
044C  EC2  ld A, M(X)
044D  DC8  cp A, 0x8
044E  250  jp c, 0450
044F  E08  ld A, 0x8
0450  F83  ld M(0x3), A    ; ★ RAM[0x003] = min(RAM[0x4D], 8)
```

**完美对上实测：**
- `RAM[0x4B] != 0`（事件中）→ `RAM[0x004]` = 6/7 交替闪烁（`RAM[0x7E]` 每帧 +1，bit1 翻转）
- `RAM[0x4B] == 0`（无事件）→ 走 `0x0AF5` 清屏填充：`ld B,0xF`，然后 `0x0AFA/0x0AFB` 以 `XH < 4` 为界把 `RAM[0x100..0x3FF]` 全部填 `0xF`（`XP=1` 与 `YP` 都落在同一段）。**这一步不改 `RAM[0x004]`，0xF 是上一次普通绘制留下的残值。**
- `RAM[0x003]` = `RAM[0x4D]` 饱和到 8，而 `RAM[0x4D]` 正是 `0x0DBF-0x0DC0` 每帧递增到 8 的计数器

`RAM[0x004]` 真正的「常态 0xF」来自 `0x0AB5 F84 ld M(0x4),A`，所在函数为 `0x0A8A`，入口链是 `0x0A5C call 0A84` → `0x0A84 pset 0x0C; call 0CEA` → `jmp 1CBE` →（`0x1CC3 jp 0A89`）→ `0x0A89 callz 0000` fall-through → `0x0A8A`（`0x0A8A 5D3 callz 00D3` 把 XP 切到 2，`0x0A8C` 起按段拷贝字模）。

**所以「`RAM[0x004]` 6/7→0xF」不是画面 ID，而是「闪烁态 → 常亮态」；`RAM[0x003]` 是同一事件的进度计数值。** 实测描述与代码一致，只是语义解释需要修正。

---

## 4. Q3 · `RAM[0x26]` 的所有读者

`B26 ld X, 0x26` 全 ROM 只有 4 处（`Select-String -Pattern '\sB26\s'`）：

| 地址 | 指令 | 语义 | 动态次数 |
|---|---|---|---|
| `0x0019` | `B26 ld X, 0x26` | 取键临界区读改写（`0x0016`） | 447,051 |
| `0x0184` | `B26 ld X, 0x26` | 提交前读旧值比对（`cp M(X),B`） | 高频 |
| `0x07F3` | `B26 ld X, 0x26` | **把 `RAM[0x2C]` 右移后的位图写进 `RAM[0x26]`**，属 `0x07E4`–`0x07FD` 图标带绘制 | 低频 |
| `0x1FD3` | `B26 ld X, 0x26` | **不是 RAM 读**：`0x1FCD-0x1FCE` 已设 `XP=0xF`，所以 `0x1FD4 907 lbpx M(X),0x07` 写的是 **I/O 端口 `0xF26`** | 一次性 |

### 计数型消费者：三种，都不数「敲了几下」

```
0187  AE1  xor A, B      ; A = old ^ new
0188  AC1  and A, B      ; A = 上升沿
0189  AD8  or M(X), A     ; ★ ① RAM[0x27] |= 边沿
018A  B3D  ld X, 0x3D
018B  F09  cp M(X), B     ; RAM[0x3D] == 新键值 ?
018C  691  jp z, 0191
018D  EC9  ld M(X), B     ; 不同 → RAM[0x3D] = 新键值
018E  B3E  ld X, 0x3E
018F  E20  ld M(X), 0x0   ; RAM[0x3E] = 0
0190  099  jp 0199
0191  B3E  ld X, 0x3E
0192  C21  add M(X), 0x1  ; ★ ② 相同键连续 N 次：RAM[0x3E] += 1
0193  799  jp nz, 0199
0194  E28  ld M(X), 0x8   ; 刚归零 → 重置为 8
0195  B3F  ld X, 0x3F
0196  AC6  and B, M(X)    ; B &= RAM[0x3F]（自动重复的键掩码）
0197  B27  ld X, 0x27
0198  AD9  or M(X), B     ; ★ ③ 重新注入边沿 → 长按连发
```

1. **边沿锁存** `RAM[0x27]`：写 647,706 次，`or=0xF`。
2. **长按连发计数器** `RAM[0x3E]`：同一键值连续出现就 +1，归零后重置为 8，再用 `RAM[0x3F]` 的掩码把按键重新注入 `RAM[0x27]`。写 502,915 次，`or=0xF`。**这不是去抖，是 auto-repeat：按住不放每 8 个采样周期自动产生一次"新按下"。**
3. **按键增量累加** `RAM[0x5A]`：`0x0181 A88 add M(X),A`，把 `RAM[0x010]` 累加进去（`0x017E`–`0x0181`）。

**没有任何「N 次采样内数够 M 次」的拍壳判定。** 三条路径全部基于单键电平/边沿，不存在多键击打频率的统计。

**【推测】`RAM[0x010]` 的含义。** 它是 16 位计时器 `RAM[0x010:0x011]` 的低字节（`0x0F58`–`0x0F59` 用 `callz 00BC` 读 `RAM[0x210]|RAM[0x211]` 做非零判断）。累加到 `RAM[0x5A]` 更可能是「按键持续时长累计」，不是「按键次数」。

---

## 5. Q4 · 是否存在第 4 条输入线

### 5.1 第三方实现的说法

`<workstation>\Desktop\dsh sth\tama dg roms\tama roms\TamagotchiMorino.brick` 的 `peripherals.direct_input` 写死：

```
screenFrame → port K0, mask 8, level 0   （"屏幕框/拍壳"）
btnLeft     → port K0, mask 4            （A）
btnCenter   → port K0, mask 2            （B）
btnRight    → port K0, mask 1            （C）
```

### 5.2 结论：第 4 条线在固件里不存在

证据链：

1. **唯一的 K0 读点做掩码**：`0x017C C97 and B, 0x7`，bit3 在任何逻辑之前消失。
2. **没有第二个读者**：`0xF40` 全 ROM 只被 `0x017A` 和 `0x023E` 读，后者也马上 `and 0x7`。
3. **K1/P 口零读取**：`0xF41`、`0xF42`–`0xF4F` 在 61M 指令里读取次数为 0。
4. **`RAM[0x70]` 存了原始 K0 也没人用 bit3**：`0x023E` 写入后，全体读者只有 `0x0BAE` 段的 `and A,0x3` 和 `cp A,0x1`。

**所以第三方模拟器把 `screenFrame` 接到 K0 bit3 是「硬件层面合理、固件层面无效」的设计**——这正是实测事实 4 的根因。

### 5.3 ROM 靠什么区分拍壳与按键

**它不区分。** ROM 只有一套键处理，区别只体现在**采样时机**：

- `0x0016` 每帧调用一次（`0x080A` 循环体、`0x0EAF`、`0x0857` 等处），取走后立刻清 `RAM[0x27]`。
- 两次采样之间的边沿全部合并成一个。

**推测：** 单次短脉冲若宽度 < 一帧，可能落在 `0x0016` 之外被其他代码（如 `0x0184` 的比对路径）消费掉；高频抖动则必然在某个采样窗口留下边沿——这可以解释「单发无效、连打可能有效」的差异。**但本机没有能做到这一点的运行时数据，属未证实推断。**

---

## 6. 可执行的下一步建议

1. **注入方式改为高频抖动**：不要单脉冲，用 `K0 mask 4` 以 8-15 Hz 连续 2 秒（`pin_handler` 每 60-100 ms 翻转一次），观察 `RAM[0x4B]` 是否归零。这是验证「拍壳=高频边沿」假设的最短路径。
2. **断点 `0x09E3`**，在 `call 0829` 前后 dump `RAM[0x4B]`、`RAM[0x205]`、`RAM[0x4D]`、`RAM[0x57]`、标志寄存器 C。C 的翻转时刻就是自动恢复的起点。
3. **断点 `0x0820` 与 `0x0827`**，在 `callz 00A2` 处断言 Z==0。若 Z 恒 0，死代码结论坐实；若偶发 Z=1，说明 `callz 0046` 会翻标志，需重查。
4. **绕开 `RAM[0x7C]` 门槛**：模拟器里 `RAM[0x7C]` 恒 3，`0x0F16` 是死代码。要研究场景调度，必须在 `0x0602` 前手动把 `RAM[0x7C]` 写成 `0xF`，或直接在 `0x1B6E` 后 patch。
5. **给 `RAM[0x74]` 写非零值**：`0x0EB4 and B, M(X)` 用 `RAM[0x74]` 做退出掩码。正常流程下 `0x0A2E` 会写 `0xF`，但本机模拟器只跑过 `0x1B6C` 的 `0x0`。手动设 `RAM[0x74]=0xF` 后重跑 `0x0E2E` 循环，看按键能否退出——这能直接判定「掩码路径」是活的还是死的。

---

## 7. 不确定性标注

**【推测】`0x0F60` 的语义。** `RAM[0x205] >= 4` 时强制置 0xF 并推进 `RAM[0x041]`，我判断是「事件时长上限保护」，但也可能是「玩家干预加速结束」。缺少 `RAM[0x230]`/`RAM[0x231]` 的实际阈值数据（模拟器里这两个字节从未被写成非零），无法定论。

**【矛盾】`RAM[0x74]` 的初值。** `0x0A2E` 写 `0xF`（事件激活路径），`0x1B6C` 写 `0`（开机）。63M 指令直方图 `0x074 n=2 or=0` 说明两次写都是 0，即 `0x0A2E` 从未执行。**静态上「事件激活时掩码=0xF」成立，动态上从未观察到**——两者只能靠「模拟器没走到事件激活」来调和，未验证。

**【矛盾】`RAM[0x7C]` 的真实取值。** 实测事实 5 说恒 `0xF`；本机 63M 指令直方图显示恒 `3`（`last=3@pc81D@63109346`，`or=3`）。两者不可能同时对同一份固件成立。可能是真机试验用了不同 ROM 版本，或模拟器停在开机画面。**本文所有 `0x0F16` 相关结论以静态代码为准。**

**【矛盾】`RAM[0x004]` 的双语义。** `0x0AB5 F84 ld M(0x4),A` 是零页直接寻址写，来自 `0x0A8A` 的段绘制函数（A = 段属性字节）；`0x044A F84 ld M(0x4),A` 写的是 6/7 闪烁值。**同一个字节被两套绘制路径复用**，所以「`RAM[0x004]` 是画面 ID」的说法只在「6/7 vs 0xF」这个观察层面成立，底层是「VRAM 段属性」。

**【未证实】`0x09E4` 的 C 从哪来。** 静态追踪指向 `0x0049` 的绘图链（含 `scf`/`rcf`/`adc`），但 `0x0049` 顺序执行到 `0x0051` 之后的代码在 `XP=0xE` 页操作，涉及 `0xE00`–`0xEFF` 的 VRAM/IO 区，未逐条验证。

**【未证实】「拍壳=高频抖动」的物理层假设。** ROM 没有抖动计数器（Q3 已证），所以唯一可能的差异是采样时机。这条只能在真机上用不同脉冲宽度做扫频实验才能定论。

---

## 8. 复现命令

```powershell
$p='<workstation>\tama-probe\dis_Morino.txt'

# Q1：K0 读点
Select-String -Path $p -Pattern '\sB40\s|\s840\s'        # ld X,0x40
Select-String -Path $p -Pattern 'and B, 0x7'             # 0x017C 掩码

# Q2：事件位与计时器
Select-String -Path $p -Pattern '\sB4A\s|\sDA8\s'        # RAM[0x4A]
Select-String -Path $p -Pattern '^0F16|^0FF6|^0F78|^0F96|^0FE9'
Select-String -Path $p -Pattern '^09E3|^09E8|^0829|^0820|^0827'

# Q3：RAM[0x26] 读者
Select-String -Path $p -Pattern '\sB26\s'

# Q4：掩码常量
Select-String -Path $p -Pattern '\sB74\s|\sF74\s'
```

---

*报告生成时间：2026-12-05 · 分析者：disasm（E0C6200 逆向）*

