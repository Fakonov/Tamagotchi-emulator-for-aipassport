# PROBE — 五台 Tamagotchi ROM 的「敲击 / 拍打」输入取证

**结论先行**：这五台 ROM 在 CPU 侧**只有一个 4 位键口 K0（`0xF40`）**在用，外加 MOTHRA/GENJINTCH 两台
多轮询的 `K1`（`0xF42`）的 bit3；没有任何「传感器专用口」——`P0~P3` 一次都没被读过，`K2/K3` 在核心实现里
根本不存在（`0xF43` 落到 `default: return 0`）。

MORINO / ANGEL 的「敲击」在原机上由**音センサー（压电片/麦克风）**产生一个电平脉冲，硬件上**并联到某条
按键线**上；ROM 这一侧只能看到「按键被按下」，**没有任何敲击计数逻辑**（把「一次长按」和「8 次短脉冲」
对照跑，画面 VRAM 169 字节完全一致）。所以移植要复刻玩法，**不需要新传感器**，需要的是「在某条键线上
打一串短脉冲」的 API。

分类：**输入通道取证完成；「敲击→哪条键线」未定（推测 A，给出真机 4 组对照验收法）；捕食者事件在当前
模拟器里不可达，敲击驱赶捕食者这条链路未能在动态上坐实。**

---

## 0. 结论（每机型一句话）

| 机型 | 除三键外还读什么 | 动态证据（61M/29M 指令窗口） | 有敲击玩法吗 | 原机怎么实现 | 复刻建议 |
|---|---|---|---|---|---|
| **ANGEL**（`rom_slot3_angel.bin`） | 无。只有 K0 低 3 位，两处读点 `0x0178` / `0x0228` | `F42`、`F60-F63` 读次数 **0** | **有**（说明书明写音センサー） | 音センサー → 硬件 OR 到按键线 | 脉冲打 A 线 |
| **MORINO**（`morino_slot4.bin`） | 无。只有 K0，两处读点 `0x017A`（385,498 次）/ `0x023E`（1 次） | `F42` 读 **0**；`F60-F63` 读 **0** | **有**（`?` 框 + Attention 同亮，敲机身驱赶捕食者） | 同上 | 脉冲打 A 线 |
| **MOTHRA**（`rom_slot5_mothra.bin`） | **K1 bit3**（`0x0708`），4 次同值才提交，写进 `RAM[0x14]` 后**全 ROM 无人消费** | `F42 r=18279`（与 `0x0704` 的 K0 读严格同频） | 无证据 | 平台遗留的第 4 位 / 未接 | 不占用 |
| **GENJINTCH**（`rom_slot7_genjintch.bin`） | 同 MOTHRA（`0x0704` / `0x0708`） | `F42 r=18499` | 无证据 | 同上 | 不占用 |
| **UMINO**（`rom_slot6_umino.bin`） | 无。全部经 `0x0000` 小工具读 K0，调用点 `0x0123`（`cp A,0xB` 只认 C）与 `0x0DF0` | `F42` 读 **0** | 无证据 | — | 不占用 |

一句话记住三个数：**一台最多 8 条输入线（K0/K1 各 4 位），项目只接了 3 条（K0 低 3 位）；要加「敲」，
不要加第 4 条线——加一串脉冲到已有键线上。**

---

## 1. E0C6200 输入通道清单（core 侧事实）

以下全部指 `<workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c`。

### 1.1 真的有「两个 4 位口」

| 项 | 位置 | 说明 |
|---|---|---|
| 端口枚举 | `digimon_core.c:59-60` | `PORT_K0, PORT_K1, PORT_R0..R4, PORT_P0..P3`——**没有 K2/K3** |
| 引脚状态存储 | `digimon_core.c:158` / `:1291-1294` | `port_input[port][0]`=被外部拉低的位，`[1]`=被外部拉高的位，其余靠上拉 |
| 口电平合成 | `digimon_core.c:958-966` | `pullup = pullup_ext \| PULLUP`；`(port_input[0] & pullup)` 为 0，`\| 0xF` 后与 `port_input[1]` 相或，再按 PDIR/PUSHPULL 决定读回什么 |
| 外部上拉底座 | `digimon_core.c:2429-2430` | `pullup_ext[PORT_K0] = 0xF`、`pullup_ext[PORT_K1] = 0xF` → **空闲时两口都读 `0xF`** |
| 复位默认 | `digimon_core.c:1351-1352`、`:1365-1366` | `PUSHPULL[K0]=PUSHPULL[K1]=0`、`PULLUP[K0]=PULLUP[K1]=0` |

### 1.2 读侧：`dg_io_get()` 里跟输入有关的寄存器

| IO 地址 | 语义 | 行号 | 五台 ROM 有没有读 |
|---|---|---|---|
| `0xF00` | IT（定时器中断请求） | `:973` | 有（MORINO 10543、ANGEL 7552、MOTHRA 16241、UMINO 1479） |
| `0xF02` | IPT（定时器中断位图，主循环的时间基准） | `:975` | 有（都是每秒万级） |
| `0xF04` | **IK0**（K0 边沿中断标志，读后立即清零） | `:977`（`ret = c->IK0; c->IK0 = 0;`） | MOTHRA/GENJINTCH 有（16832 / 16643） |
| `0xF05` | IK1 | `:978` | 无 |
| `0xF40` | **K0 口**（`dg_port_read(PORT_K0)`） | `:999` | **全部有** |
| `0xF41` | DFK0（K0 中断比较寄存器） | `:1000` | 只有 MOTHRA/GENJINTCH 写（16812 / 16625） |
| `0xF42` | **K1 口** | `:1001` | **只有 MOTHRA（18279）/ GENJINTCH（18499）** |
| `0xF43` | — | 落到 `:1029 default: return 0` | 无（核心不实现 K2） |
| `0xF50-F54` | R0-R4：**输出锁存回读**，不是输入 | `:1003-1007` | 有（`F54` 被当通用输出用，MORINO 就靠它写外设） |
| `0xF60-F63` | P0-P3 口 | `:1009-1012` | **五台一律 0 次** |
| `0xF7D` / `0xF7E` | IOC（方向）/ PUP（内部上拉），写侧 | `:1110` / `:1117` | 只动 K1 相关位 |
| `0xF14` / `0xF15` | EIK0 / EIK1（中断使能） | `:980-985` | `0xF15` **只写过 1 次**（初始化清零），即**没有任何 ROM 使能 K1 中断** |

### 1.3 中断路径

`dg_pin_handler()`（`digimon_core.c:1276-1316`）：

- K0：`if ((prev & EIK0) != (new & EIK0))` 且 `(DFK0 & mask) != new` → 置 `IK0`；
  当 `mask & 0x8` 时还顺带跑一次 PTIMER（`:1302-1304`）。
  换句话说 **K0 bit3 被当作「有特殊计时意义」的位**，这是核心从 MAME 继承的行为，跟本任务无关但要注意：
  从 bit3 注入会顺带推进 PTIMER，从 bit0-2 注入不会。
- K1：条件更松，只要电平变就置 `IK1`（`:1310-1312`）。

### 1.4 对外唯一的注入入口

```c
void dg_set_button(uint8_t mask, int pressed)      /* digimon_core.c:2613-2621 */
{
    dg_pin_handler(&g_cpu, PORT_K0, mask, pressed ? 0 : -1);
}
```

- **只写 K0，没有 K1/P 口的 API**；`pressed?0:-1` 表示「按下=拉低，松开=交回上拉」。
- 固件侧映射见 `digimon_app.c:1073`：`UP→mask 4(A)`、`DOWN→mask 2(B)`、`OK→mask 1(C)`；
  控制台 `KEY <mask> <ms>` 在 `digimon_app.c:2292-2306`。
- 单步执行是 `dg_step()`（`digimon_core.c:2490`），固件按 OSC1 tick 追赶调用（`digimon_app.c:3681-3685`）。

**所以「第 4 种物理输入」在核心里的正确做法不是新开端口，而是在 `PORT_K0` 上加时序脉冲。**

---

## 2. 每个 ROM 的读取点

反汇编文本在 `<workstation>\tama-probe\`，行号 = 指令地址 + 1（`0x017A` 在 `dis_Morino.txt:380`）。

### 2.1 MORINO（`dis_Morino.txt`）

主键扫描（`:376-400`，动态命中 385,498 次，是全 ROM 唯一的每圈读点）：

```
:376  0176  5D6  callz 00D6      ; XP ← F（切进 IO 页）
:377  0177  B02  ld X, 0x02
:378  0178  EC2  ld A, M(X)      ; A ← IPT (0xF02)
:379  0179  B40  ld X, 0x40
:380  017A  EC6  ld B, M(X)      ; B ← K0 (0xF40)   ← 唯一的高频 K0 读点
:381  017B  D1F  xor B, 0xF      ; 取反：按下位 = 1
:382  017C  C97  and B, 0x7      ; ★ 只保留 3 键，bit3 被丢弃
:383  017D  5CA  callz 00CA      ; XP ← 0
:384  017E  B10  ld X, 0x10
:385  017F  EC2  ld A, M(X)      ; A ← RAM[0x10]（键盘镜像）
:386  0180  B5A  ld X, 0x5A
:387  0181  A88  add M(X), A     ; RAM[0x5A] += 键盘镜像（每圈累加一次）
:390  0184  B26  ld X, 0x26
:391  0185  EC2  ld A, M(X)      ; A ← 旧键值
:392  0186  EE9  ldpx M(X), B    ; RAM[0x26] ← 新键值，X→0x27
:393  0187  AE1  xor A, B
:394  0188  AC1  and A, B        ; (old ^ new) & new = 新按下的位
:395  0189  AD8  or M(X), A      ; RAM[0x27] |= 边沿锁存（掉电前不清）
:396-398  018A-B3D / F09 / 691   ; RAM[0x3D] 与本次相同 → 跳到 0x0191（去抖计时）
```

第二处 K0 读（`:573-590`，整个 61M 指令窗口只命中 **1 次**，属于另一条罕见路径）：

```
:571  0239  E0F  ld A, 0xF
:572  023A  E90  ld YP, A        ; YP ← F
:573  023B  840  ld Y, 0x40
:575  023D  B70  ld X, 0x70
:576  023E  ECB  ld M(X), M(Y)   ; RAM[0x70] ← K0 原始值（不取反）
:577  023F  CA7  and M(X), 0x7   ; 只留 3 位
:587  0249  DE3  cp M(X), 0x3    ; ★ 判据：K0&7 == 3（双键同按）
:588  024A  64F  jp z, 024F      ; 命中则跳走
```

去抖结构（这台是 3 键里最完整的一套）：`RAM[0x26]`=当前键值、`RAM[0x27]`=新按下边沿、
`RAM[0x3D]`=上次采样、`RAM[0x3E]`=「连续相同」计数器（相同 +1，不同清零）。
**没有「N 次采样内数够 M 次」这种敲击判定**——去抖只用来滤抖。

**一个静态分析的坑（值得单独记）**：`dis_Morino.txt:3853-3854` 的

```
0F0B  B40  ld X, 0x40
0F0C  DE0  cp M(X), 0x0
```

看起来像「读 K0 判全按」，但 `ld X,imm` **不会切换 XP**，而这里 XP=0，所以读的是
**RAM 0x040**。动态反证：`0xF40` 的读点清单里只有 `0x17A`（385,498 次）和 `0x23E`（1 次），
`0x0F0C` 一次都没有。**静态当成键读、动态证伪——以动态为准。**

### 2.2 ANGEL（`dis_Angel.txt`）

同一套平台库，地址平移 6 字节。高频读点 `:378-380`：

```
:375  0175  B02  ld X, 0x02
:378  0178  EC6  ld B, M(X)      ; B ← K0 (0xF40)，276,054 次
:380  017A  C97  and B, 0x7      ; ★ 同样只留 3 键
```

罕见路径（`:551-555`，只命中 1 次），写法比 MORINO 更省事——**掩码直接落在提交字节上**：

```
:551  0225  840  ld Y, 0x40
:552  0226  5D3  callz 00D3
:554  0228  ECB  ld M(X), M(Y)   ; RAM[0x70] ← K0 原始值
:555  0229  CA7  and M(X), 0x7   ; ★ and 落在 M(X) 上
```

### 2.3 MOTHRA（`dis_Mothra.txt:1795-1830`）—— 唯一读 K1 的两台之一

```
:1795  0701  E0F  ld A, 0xF              ; 手工切 IO 页
:1796  0702  E80  ld XP, A
:1797  0703  840  ld Y, 0x40
:1798  0704  EC3  ld A, M(Y)             ; A ← K0 (0xF40)，18,279 次
:1799  0705  D1F  xor A, 0xF             ; 取反：按下=1
:1800  0706  C03  and A, 0x3             ; 这条子路径只关心低两位（键解码在 0x0140 起的派发里）
:1801  0707  842  ld Y, 0x42
:1802  0708  EC7  ld B, M(Y)             ; B ← K1 (0xF42)，18,279 次 ★第 4 输入位
:1803  0709  D1E  xor B, 0xF             ; 取反
:1804  070A  C98  and B, 0x8             ; ★★ 只留 bit3
:1805  070B  DB7  cp M(X), 0xB
:1806  070C  6AE  jp z, 07C3
:1807  070D  B01  ld X, 0x01
:1808  070E  EC6  ld B, M(X)
:1809  070F  CEC  or B, 0xC
:1810  0710  EE1  ldpx M(X), B           ; RAM[0x01] ← B|0xC，X→0x02
:1811  0711  E02  ld A, 0x2
:1812  0712  AE8  xor A, B
:1813  0713  618  jp z, 071B
:1814  0714  FD8  push X
:1815  0715  B03  ld X, 0x03
:1816  0716  EC2  ld A, M(X)
:1817  0717  E80  ld XP, A
:1818  0718  4CC  call 0BCC
:1819  0719  FA8  pop X
:1820  071A  B01  ld X, 0x01
:1821  071B  DE4  cp M(X), 0x4     ; ★ 连续第 4 次相同才提交
:1822  071C  61F  jp z, 0720
:1828  0722  AD8  or M(X), B            ; RAM[0x14] |= K1 的 bit3
```

- `RAM[0x14]` 从此**没有任何代码再读它**（全 ROM 只在 `0x071B-0x0722` 出现），
  等于「第 4 个键被登记进一个死信箱」。
- 补充：MOTHRA 是**中断驱动**的取键（`0x0177` 读 `IK0`，16,812 次；`0x017A-0x017C`
  是中断尾部的 `ld Y,0x40; ldpy A,M(Y); ld M(Y),A`——读 K0 再把当前值写回 DFK0，然后 `ei; halt`），
  真正的键解码在 `0x0140` 起的 page-dispatch（`0x06CA`/`0x0A97`/`0x0700`/`0x0A00` 等）。
  所以 `0x0704` 的 `and A,0x3` 只是一条子路径的判据，不代表整机只用两个键。
- `0xF15`（EIK1）**只写过 1 次**且是清零 → 没有中断依赖它。
- 0x0704 与 0x0708 的读次数完全相等（18,279），说明两口在同一个键扫描里**同步采样**。
- 另有一处开机检查：`dis_Mothra.txt:305-309`（PC `0x012F-0x0133`）是
  `ld X,0x40; ld A,M(X); and A,0x7; cp A,0x3; jp z,0x0181`——**开机瞬间按双键进隐藏路径**
  （动态里 `0xF40` 在 PC `0x130` 只读 1 次，坐实此处 XP=F，真读 K0）。

### 2.4 GENJINTCH（`dis_Genjintch.txt:1797-1828`）

与 MOTHRA 逐指令同构（`0x0703/0x0704/0x0707/0x0708/0x071B/0x0720/0x0722` 全同），
`RAM[0x14]` 同样是死信箱。差别只在开机双键检查的位置：`0x012A-0x012E`（`dis_Genjintch.txt:300-304`）。

### 2.5 UMINO（`dis_Umino.txt`）

这台把读口封装成小工具，全 ROM 唯一的读 K0 动作发生在函数 `0x0000` 里：

```
:2   0000  E0F  ld A, 0xF
:3   0001  E80  ld XP, A      ; XP ← F
:4   0002  EC2  ld A, M(X)    ; A ← M(X)，X 由调用者指定（0x40 → K0）
```

动态印证：`0xF40` 的读点 top1 是 **PC `0x002`（43,610 次）**，全部来自这个小工具。
真正的业务判据在调用点：

```
:292  0122  B40  ld X, 0x40
:293  0123  500  callz 0000
:294  0124  DCB  cp A, 0xB    ; ★ 只认「仅 C 按下」（0xB = 1011）
```

```
:3569 0DEF  B40  ld X, 0x40
:3570 0DF0  500  callz 0000
:3571 0DF1  D0F  xor A, 0xF
:3572 0DF2  C87  and A, 0x7   ; ★ 标准 3 键掩码
```

### 2.6 P1（12 KB 对照，`dis_P1.txt:379-384`）

```
:379  0179  B02  ld X, 0x02
:380  017A  EC2  ld A, M(X)   ; IPT
:381  017B  B40  ld X, 0x40
:382  017C  EC6  ld B, M(X)   ; K0
:383  017D  D1F  xor B, 0xF
:384  017E  C97  and B, 0x7   ; 同一套 3 键掩码
```

家族级结论：**`xor 0xF` + `and 0x7` 是这个平台的标准键读取法，五台加一期对照都遵守**——
ROM 作者眼里这颗 CPU 就只有 3 个键。MOTHRA 的 `and 0x8` 是唯一的例外。

---

## 3. 动态验证数据

探针：`<workstation>\tama-probe\probe_tap.exe`（源码 `probe_tap.c` + 插桩核心
`probe_core_tap\digimon_core_tap.c`，**未改项目源码**）。时钟统一 `32768`（= `dg_set_clock_hz(32768)`）。

### 3.1 五台的 0xFxx 全量访问图（`script_io.txt`）

| ROM | 指令数 | K0(`F40`) | K1(`F42`) | P0-P3 | IK0(`F04`) |
|---|---|---|---|---|---|
| MORINO | 61,101,722 | r=385,499 `top=17A:385498, 23E:1` | **0** | 0 | 0 |
| ANGEL | 62,567,964 | r=276,055 `top=178:276054, 228:1` | **0** | 0 | 0 |
| MOTHRA | 29,377,421 | r=35,092 `top=704:18279, 17B:16812, 130:1` | **r=18,279 `top=708`** | 0 | r=16,832 |
| GENJINTCH | 29,677,363 | r=35,125 `top=704:18499, 179:16625, 130:1` | **r=18,499 `top=708`** | 0 | r=16,643 |
| UMINO | 62,218,328 | r=43,610 `top=002:43610` | **0** | 0 | 0 |

这张表的用法：**任何「新输入」如果存在，一定会在这张图里留下一条读数不为 0 的地址**。
`F60-F63`（P 口）五台全是 0，`F42` 只有两台非 0 且只读 bit3 → 没有第三条传感器通道。

### 3.2 决定性对照：把 K0 bit3 拉低 3000 万条指令，游戏状态一个 bit 都不变

`script_ab_base.txt` / `script_ab_b0.txt` / `script_ab_b3.txt` 三份脚本，前 7,180,000 条指令完全一样
（C/B/A 各按 60,000 条指令让游戏进入稳定态），**只差最后一步**：

| 组 | 最后 30,000,000 条指令做什么 | K0 直方图（读到的值:次数） | RAM 哈希 | VRAM 哈希 |
|---|---|---|---|---|
| base | 什么都不做 | `F:227196 B:273 D:393 E:228` | `CFFCD5534E7A4623…` | `7A0958D1F6514D70…` |
| b0 | `port 0 1 0`（bit0 拉低 = C 按住） | `E:199400 F:27619 B:273 D:393` | `BF4C74B27FB70F32…` | `945E9E1920A75068…` |
| b3 | `port 0 8 0`（bit3 拉低） | **`7:199577`** `F:27619 B:273 D:393 E:228` | **`CFFCD5534E7A4623…`** | **`7A0958D1F6514D70…`** |

三条无可辩驳的事实：

1. **b3 与 base 的 RAM(768 B)、VRAM(169 B) 哈希完全相同**——bit3 拉低 3000 万条指令，游戏状态一个位都没动。
2. **b3 的读直方图出现 `7:199577`**——ROM 确实读到了「bit3 低、三个键都松」的 `0x7`，然后被
   `xor B,0xF` + `and B,0x7` 抹掉。这是「ROM 看见了这个位、但明确不要它」的直接证据，不是没读到。
3. 对照 b0：C 按住时直方图变成 `E:199400`（`1110`），状态哈希立刻偏离 base——同一个注入机制，换个位就有效。

**所以：任何想把「敲击」接到第 4 条线（K0 bit3）上的方案，在这五台上都是死路**，因为 ROM 的掩码位宽写死了 3 位。

### 3.3 MOTHRA/GENJINTCH 的 K1 bit3：能登记，没人看

`script_k1_base.txt`（基线）与 `script_k1_low.txt`（把 K1 bit3 拉低 20 万指令）：

```
基线 0x14=0 0x15=0 ；注入后 ram 014: 0 -> 8（去抖 4 次通过）
松开后 0x14/0x15 回到注入前的组合值 —— 说明 ROM 把它当按键处理了
```

但 3.1 的读图证明 `RAM[0x14]` 之后再无任何读取点 → **功能上是死的**。结论：这一位是平台遗留，
MOTHRA/GENJINTCH 的硬件上没有接任何东西。

### 3.4 MORINO/ANGEL 能采到的最短脉冲

主循环 K0 读间隔实测：**平均 158 条指令，最小 99 条**（`5,708,053` 指令 / `36,144` 次读）。
逐档注入单脉冲后看 `RAM[0x26]`（提交值）与 `RAM[0x27]`（边沿锁存）：

| 脉冲宽度（指令） | 是否被提交 | 备注 |
|---|---|---|
| 300 | ✅ `0x26` 0→1、`0x27` 0→1 | 跨约 2 个轮询周期 |
| 600 / 1200 / 2400 / 4800 | ✅ | 全部命中 |
| 20 / 40 | ❌ 漏采（5 次里只登记 3 次） | 短于一个轮询周期 |

→ 经验下限：**脉冲宽度 ≥ 2 个主循环（≈300 条指令 ≈ 9 ms 的模拟时间）**，实际实现留 3~5 倍余量。

### 3.5 「敲击」在 ROM 里等同普通按键（对照实验）

ANGEL，总按下时长相同（4000 条指令）、总指令数相同（404,000）：

| 组 | 注入方式 | VRAM(169 B) | RAM 差异 |
|---|---|---|---|
| A | 一次长按 4000 条 | `54807D03E1D471FC` | 基准 |
| B | 8 次脉冲 × 500 条 | **`54807D03E1D471FC`（完全一致）** | 22 个 nibble |

差异字节：`0x000`、`0x032`、`0x038`、`0x03E`（去抖计数）、`0x05A`（每圈累加器）、
`0x0DF`、`0x0EE`~`0x0F4`，以及它们在 `0x1xx` 镜像页的副本。
**画面零差异 + 差异全落在计数器/计时器残留 → 没有「敲击次数」这种状态。**

### 3.6 局限（诚实标注）

- **捕食者事件在当前模拟器里不可达**：`?` 框由哪条代码路径置位仍未确定
  （既有结论见 `docs/PROBE-morino-seq.md:283-296`：主绘制路径 `0x07C3` 索引恒 0，够不到
  `RAM[0x2D]` 的 bit0；`RAM[0x2D]` 全 ROM 只有 `dis_Morino.txt:2007-2009` 一处 `or M(X),0x8`）。
  没有真实存档/存档点，无法让捕食者出现，因此「敲击驱赶」这一步**只在静态与对照实验层面论证**。
- 3.5 的结论只覆盖 IDLE 画面；理论上某个特殊界面可能对「连击」有别的解读，但五台的读点清单里
  只有 MORINO `0x017A`/`0x023E`、ANGEL `0x0178`/`0x0228` 这几处，**没有任何一处做计数比较**，
  所以这个风险可以排除。

---

## 4. 移植实现方案

### 4.1 核心要改的地方：`digimon_core.c` 加一个「敲击脉冲发生器」

不改端口模型、不加新端口。新增一个由 `dg_step()` 驱动的非阻塞状态机，往 `PORT_K0` 上打脉冲。

建议接口（实现放 `dg_set_button` 后面，即 `digimon_core.c:2621` 之后；**原型要提前加到 `:234` 那批
static 原型里**，因为 `dg_step()` 在 `:2490`，比它早）：

```c
/* ---- tap / knock input ------------------------------------------------ */
#define DG_TAP_MASK   0x4      /* 打在哪条键线上：4=A(bit2) 2=B(bit1) 1=C(bit0) */
#define DG_TAP_WIDTH  600      /* 每个脉冲的宽度（指令数；≈18 ms @32768） */
#define DG_TAP_GAP    2400     /* 脉冲间隔（≈73 ms，肉眼看就是「敲」） */

static uint16_t g_tap_left;    /* 还要打几个脉冲 */
static uint32_t g_tap_timer;   /* 距离下一次翻转还有多少条指令 */
static int      g_tap_down;    /* 当前是否处于「按下」半周期 */

/* 排入一次敲击：5 个短脉冲 ≈ 连续敲 5 下 */
void dg_tap_burst(int pulses)
{
    g_tap_left  = (uint16_t)(pulses > 0 ? pulses : 5);
    g_tap_timer = 0;
    g_tap_down  = 0;
}

int dg_tap_active(void) { return g_tap_left != 0 || g_tap_down; }

/* 由 dg_step() 每指令调用一次 */
DG_IRAM static void dg_tap_service(void)
{
    if (!g_tap_left && !g_tap_down) return;
    if (g_tap_timer) { g_tap_timer--; return; }

    if (g_tap_down) {                       /* 松开 */
        g_tap_down  = 0;
        g_tap_timer = DG_TAP_GAP;
        g_tap_left--;
        if (!g_tap_left) {                  /* 收尾：确保线回到上拉 */
            g_tap_timer = 0;
        }
    } else {                                /* 按下 */
        g_tap_down  = 1;
        g_tap_timer = DG_TAP_WIDTH;
    }
    dg_pin_handler(&g_cpu, PORT_K0, DG_TAP_MASK, g_tap_down ? 0 : -1);
}
```

挂载点：`dg_step()`（`digimon_core.c:2490`）函数体开头加 `dg_tap_service();` 一句即可。

要点：

1. **必须走 `dg_pin_handler` 而不是直接改 `port_input`**，否则 K0 的 `IK0` 边沿中断不会置位。
   MOTHRA/GENJINTCH 每圈都要读一次 `IK0`（`0xF04`，16,832 / 16,643 次），靠中断取键的路径就废了。
2. **脉冲串比长按重要**：3.5 已经证明 ROM 不区分「敲」和「按键」，但 4.1 的连发能保证
   至少一次完整「按下→松开」被采到（3.4 的下限是 2 个主循环）。
3. **和真实按键的冲突**：`dg_set_button(mask,0)` 会把整个 mask 一起改，敲击期间若用户真按着 A
   会互相打断。约定「敲击触发键 ≠ 被敲的线」即可（见 4.2：长按 C 触发，敲的是 A 线）。
4. 若以后要「敲击感」更好的实现，把 `DG_TAP_MASK` 换成一条**独立虚拟线**（例如 K0 bit3）也可以，
   但 3.2 已经证明那条线在 MORINO/ANGEL 上毫无作用——所以要玩「敲」，**必须占用 3 条键线之一**。

### 4.2 固件怎么映射到三键

`digimon_app.c:1064` 的 `on_button()` 是唯一入口（BSP 会同时上报 CLICK/DOUBLE/LONG，见 `:1075` 注释）：

```c
/* 长按 C（≥600 ms）→ 模拟「敲机身」；不发 C 的按下，只发 A 线上的脉冲串 */
if (ev == BSP_BTN_LONG && btn == BSP_BTN_OK) {   /* 长按事件枚举名以 bsp_button.h 为准 */
    dg_tap_burst(5);
    return;                 /* 不要再走下面的 mask 转发 */
}
uint8_t mask = btn == BSP_BTN_UP ? 4 : (btn == BSP_BTN_DOWN ? 2 : 1);
```

为什么不选「三键同按」：`A+B+C` 里含 A，会和被敲的线打架（见 4.1 要点 3）。
**长按 C 是最稳的**——C 是「取消/返回」，长按语义本来就空着。

顺带把调试口也加上（`digimon_app.c:2292` 的 `KEY` 命令旁边）：

```c
} else if (strncmp(line, "TAP", 3) == 0) {
    int n = atoi(line + 3);
    dg_tap_burst(n > 0 ? n : 5);
    con_printf("TAP %d\n", n > 0 ? n : 5);
}
```

这样真机验收不用重新烧固件，串口敲 `TAP` 就能试。

### 4.3 验收步骤（真机 / 真存档）

「敲击打哪条线」目前是**推测 A（mask 4）**，依据是 MORINO 的 `?` 框要先「选中」再敲
（选中用 A/B，敲击语义在这块界面上必然是模态的），以及 iFixit 攻略里「先按 A 再敲」的动作顺序。
坐实方法（拿到一台能进捕食者事件的真机，或一份该状态的 RAM dump）：

1. 进捕食者事件（`?` 框 + Attention 同亮）；
2. 串口依次发 `TAP 5`（A 线）、`KEY 2 100`（B 线）、`KEY 1 100`（C 线），每次之间用 `GATE` 看状态；
3. 哪一条让 `?` 框灭掉 / 捕食者消失，哪一条就是原机的传感器线；
4. 把结论写回 `DG_TAP_MASK`（一行改动）。

### 4.4 如果板子以后加了加速度计

`dg_tap_burst()` 就是天然的解耦点：MPU6050/LIS3DH 的 tap 中断（INT 脚）触发一次
`dg_tap_burst(1)` 即可，核心与 ROM 侧完全不用再改。这比「模拟器里造一个假传感器寄存器」划算得多——
因为 3.1 已经证明：**ROM 里根本没有地方读传感器寄存器**。

---

## 5. 复现命令

```powershell
# 0) 编译探针（w64devkit gcc；源码与插桩核心都在 tama-probe 下）
cd <workstation>\tama-probe
& <workstation>\w64devkit\bin\gcc.exe -O2 -std=c99 -Wall -Wno-unused-function `
  -I probe_core_tap -o probe_tap.exe probe_tap.c probe_core_tap\digimon_core_tap.c

# 1) 全量 IO 图（§3.1）：脚本 script_io.txt 里是 60M+ 指令的按键编排
.\probe_tap.exe morino_slot4.bin 32768 script_io.txt ex_map_morino
.\probe_tap.exe rom_slot3_angel.bin 32768 script_io.txt ex_map_angel
.\probe_tap.exe rom_slot5_mothra.bin 32768 script_io.txt ex_map_mothra
.\probe_tap.exe rom_slot7_genjintch.bin 32768 script_io.txt ex_map_genjintch
.\probe_tap.exe rom_slot6_umino.bin 32768 script_io.txt ex_map_umino
#   看输出尾部 == whole 0xFxx access map 一节

# 2) K0 bit3 vs C 线对照（§3.2）：三份脚本前 7.18M 指令相同，只差最后一步
.\probe_tap.exe morino_slot4.bin 32768 script_ab_base.txt ex_xbase   # 什么都不注入
.\probe_tap.exe morino_slot4.bin 32768 script_ab_b0.txt   ex_xb0     # port 0 1 0 = C 按住 30M
.\probe_tap.exe morino_slot4.bin 32768 script_ab_b3.txt   ex_xb3     # port 0 8 0 = bit3 拉低 30M
#   比对 ex_x*_end.ram / _end.vram 的 Get-FileHash：b3 必须与 base 完全相同

# 3) K1 bit3 登记（§3.3）
.\probe_tap.exe rom_slot5_mothra.bin 32768 script_k1_base.txt ex_k1_base
.\probe_tap.exe rom_slot5_mothra.bin 32768 script_k1_low.txt  ex_k1_low

# 4) 脉冲宽度下限（§3.4）
.\probe_tap.exe morino_slot4.bin 32768 script_pulse2.txt ex_pulse2   # 300/600/1200/2400/4800
.\probe_tap.exe morino_slot4.bin 32768 script_pulse3.txt ex_pulse3   # 20/40/80/160/320

# 5) 敲击 vs 长按（§3.5），再逐字节对比落盘快照
.\probe_tap.exe rom_slot3_angel.bin 32768 script_abA.txt ex_abA
.\probe_tap.exe rom_slot3_angel.bin 32768 script_abB.txt ex_abB
```

重新生成 ANGEL 的反汇编（本项目没有现成版本；脚本已支持两个参数）：

```powershell
cd <workstation>\tama-probe
<workstation>\py311\python.exe probe_morino_disall.py rom_slot3_angel.bin dis_Angel.txt
# 产物：dis_Angel.txt（8193 行，首行是 "# rom  (8192 words)"，行号 = 指令地址 + 2）
```

---

## 6. 未决

1. **捕食者事件的代码路径**：`?` 框的置位点仍未定位（`RAM[0x2D]` bit0 的唯一候选不够）。
   需要一份「捕食者靠近」状态的真机 RAM dump 才能反推，否则只能靠 `GATE` 在真机上抓。
2. **敲击落在哪条键线**：推测 A（`DG_TAP_MASK=0x4`），验收步骤见 4.3。
3. MOTHRA/GENJINTCH 的 `RAM[0x14]` 死信箱：是不是原计划接第 4 个按键（比如后来的红外/联机）？
   无证据，不做结论。

---

## 7. 外部出处

- **MORINO 敲机身的官方说法**：*"the user must tap the shell or screen to drive the predator away"*
  —— <https://tamagotchi.fandom.com/wiki/Mori_de_Hakken!_Tamagotchi>
- **音センサー（原机靠声音/敲击触发）**：
  - ピクシブ百科事典「たまごっち」：初代 / 天使 / 森で発見！各有「音センサー」条目
    <https://dic.pixiv.net/a/%E3%81%9F%E3%81%BE%E3%81%94%E3%81%A3%E3%81%A1>
  - iFixit *Tamagotchi* 拆解与玩法说明（「先按 A 再敲击」的动作顺序即出自此类攻略）
    <https://www.ifixit.com/Wiki/Tamagotchi>
- **E0C6200 架构与 IO 寄存器语义**：MAME `src/devices/cpu/e0c6200/`（本项目核心即按它实现，
  见 `digimon_core.c` 里 `0xF00`-`0xF7E` 的分支）


