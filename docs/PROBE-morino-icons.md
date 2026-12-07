# MORINO 图标段探针报告：下排第一个图标到底是哪一位

> 对象：`<workstation>\Desktop\dsh sth\tama dg roms\tama roms\TamagotchiMorino.bin`（16384 B，clock 1 060 000 Hz）
> 核心：`firmware\tama-passport\main\core\digimon_core.c` 的**副本**（`<workstation>\tama-probe\probe_core\digimon_core_trace.c`，仅加了写钩子与 PC 直方图，正式代码未改）
> 日期：2026-12-03　方式：离线编译 + 本地模拟，未接触 COM5/COM6

---

## 1. 结论速览

| 问题 | 答案 |
|---|---|
| 下排第一个功能图标在 VRAM 的哪一位 | **byte 137, bit 0**（`0xEB9`，bit0）——固件 `TAMA_ICONS_MORINO[4]` 就是这么映射的，强制置位可点亮该格（见 §2） |
| ROM 会不会置它 | **不会。** 128 911 748 条指令、8499 帧内 `ram[0x2D]` 只取过 `0` 和 `8` 两个值；bit0/1/2 一次都没置过 |
| ROM 唯一会点亮的下排图标位 | **(137, 3)**，即 `ram[0x2D] bit3`，写进 VRAM 是 `v[137]=8` |
| 上排 4 格 | 同样不亮。`ram[0x2C]` 在整段运行里恒为 0，`v[16/34/36/38]` 恒为 0 |
| 判定 | **不是缺外设，也不是模拟器 bug**：ROM 里能置 `ram[0x2D]` 的指令全 ROM 只有一条 `or M(X),0x8`，能置 `ram[0x2C]` 的位操作一条都没有（§3.3） |
| 对固件的含义 | MORINO 这 8 格里的 7 格是「面板画了但 ROM 不驱动」；按可点亮的图标做交互（选中/点亮）必然有一格永远没反应 |

---

## 2. 固件侧映射与反证

固件 `main/digimon_app.c` 的 `icons_sample()` 按 `TAMA_ICONS[s_model->skin & 7]` 取表，MORINO（skin 4）在 `main\tama_icons.h` 里是：

```
slot 1..4 (上排): (16,0) (16,1) (16,2) (16,3)
slot 5..8 (下排): (137,0) (137,1) (137,2) (137,3)
```

**slot 5 = (137,0) 就是用户点不亮的那一格。**

反证（不改固件，只把 `icons_sample()` 的判据照抄成脚本，读真实快照）：`probe_morino_iconmap.py`

```
snapshot: morino_pc_s2.vram  v[16]=0 v[137]=8 v[155]=0 v[157]=1 v[159]=2
as emulated   0b10000000  slots_lit=[7]
force v[137] |= 1<<0 -> v[137]=9
after force   0b10010000  slots_lit=[4, 7]      <-- slot 5 点亮

snapshot: morino_pc_s4.vram（待机，"两棵树+一个点"）
as emulated   0b00000000  slots_lit=-
force v[137] |= 1<<0
after force   0b00010000  slots_lit=[4]
```

即：**只要 `v[137].bit0` 为 1，固件就会点亮第 5 格**。映射本身没问题，问题在 ROM 不给这一位。

---

## 3. ROM 侧证据

### 3.1 图标行是每帧从 RAM 搬过去的（反汇编）

`probe_morino_morino.dis.txt` L1990–L2010：

```
07C4  B2C  ld X, 0x2C
07C5  4D8  call 07D8          ; A/B = 0,0 -> jpba 落进 0x7DB 的 retd 表，返回掩码 0
07C6  5DF  callz 00DF         ; 检查 [0x5D] == 0xD
07C7  6E4  jp z, 07E4
07C8  59C  callz 009C
07C9  5DC  callz 00DC
07CA  6CF  jp z, 07CF
07CB  805  ld Y, 0x05
07CC  DF4  cp M(Y), 0x4
07CD  2D5  jp c, 07D5         ; [5] < 4  -> 点亮
07CE  0E4  jp 07E4
07CF  808  ld Y, 0x08
07D0  DF0  cp M(Y), 0x0
07D1  7D5  jp nz, 07D5        ; [8] != 0 -> 点亮
07D2  809  ld Y, 0x09
07D3  DF0  cp M(Y), 0x0
07D4  6E4  jp z, 07E4          ; [9] == 0 -> 不点亮
07D5  B2D  ld X, 0x2D
07D6  CE8  or M(X), 0x8       ; <<< 唯一的置位点
07D7  0E4  jp 07E4

07E4  E0E  ld A, 0xE
07E5  E80  ld XP, A
07E7  82C  ld Y, 0x2C
07E8  EF3  ldpy A, M(Y)       ; A = ram[0x2C]（上排 4 位）
07E9  EC7  ld B, M(Y)         ; B = ram[0x2D]（下排 4 位）
07EA  B10  ld X, 0x10
07EB  EC8  ld M(X), A         ; v[16]  = A
07EC  E8C  rrc A
07ED  B22  ld X, 0x22
07EE  EC8  ld M(X), A         ; v[34]
07EF  E8C  rrc A
07F1  EC8  ld M(X), A         ; v[36]
07F2  E8C  rrc A
07F4  EC8  ld M(X), A         ; v[38]
07F5  BB9  ld X, 0xB9
07F6  4FC  call 07FC
07F7  BCB  ld X, 0xCB
07F8  4FC  call 07FC
07F9  BCD  ld X, 0xCD
07FA  4FC  call 07FC
07FB  BCF  ld X, 0xCF
07FC  EC9  ld M(X), B         ; v[137]
07FD  AF5  rlc B
07FE  FDF  ret                ; 依次 v[155] v[157] v[159]
```

要点：

* 图标状态**只存在 RAM 里**：`ram[0x2C]`（上排 4 位）、`ram[0x2D]`（下排 4 位）。
* VRAM 只是每帧整块拷贝：`v[16]/v[34]/v[36]/v[38]` 是 A 的 4 次右旋副本，`v[137]/v[155]/v[157]/v[159]` 是 B 的 4 次左旋副本。
* 因此 **`v[137]` 的 bit k 直接等于 `ram[0x2D]` 的 bit k**。下排第一个图标 = `ram[0x2D] bit0`。
* 四个旋转副本说明这颗玻璃在不同机型上把下排 4 盏灯接到不同 SEG：MOTHRA/UMINO/GENJINTCH 族是 `159_3/157_3/155_3/137_3`，MORINO 面板（SVG 图层 `16_0..16_3`、`137_0..137_3`）是 `137` 的 bit0..3。

### 3.2 实测：169 字节 VRAM + 768 字节 RAM 全扫

`probe_morino_writes.c` 每 1024 步采样，`snap` 时同时导出 `dg_vram()` 的 169 字节与 `dg_ram(0..0x2FF)` 的 768 字节，并对**每一次内存写**记录 (地址, 值, PC)。

脚本 `probe_morino_hatch.scr`：run 2M → 按 B 3M → A 三连点 → 按 C 2M → run 40M → 按 B 3M → 按 C 2M → run 40M → run 40M。总计 **128 911 748 条指令 / 8499 帧**。

图标相关 8 字节的全部写入来源（`probe_morino_pc.txt` 的去重三元组段）：

| VRAM | 字节 | 值 | 来源 PC | 次数 | 首次指令数 |
|---|---|---|---|---|---|
| 0xE10 | 16 | 0 | 0x7EB | 8499 | 2021 |
| 0xE22 | 34 | 0 | 0x7EE | 8499 | 2024 |
| 0xE24 | 36 | 0 | 0x7F1 | 8499 | 2027 |
| 0xE26 | 38 | 0 | 0x7F4 | 8499 | 2030 |
| 0xEB9 | 137 | 0 | 0x7FC | 5487 | 2033 |
| 0xEB9 | 137 | **8** | 0x7FC | **3012** | **45 961 239** |
| 0xECB | 155 | 0 | 0x7FC | 8499 | 2038 |
| 0xECD | 157 | 0 | 0x7FC | 5487 | 2160 |
| 0xECD | 157 | 1 | 0x7FC | 3012 | 45 961 249 |
| 0xECF | 159 | 0 | 0x7FC | 5487 | 2164 |
| 0xECF | 159 | 2 | 0x7FC | 3012 | 45 961 253 |

注：`157=1`、`159=2` 不是第二套图标，而是 `B=8` 左旋后的副本值（`rlc(8)=0 → 1 → 2`），三处同源。

RAM 侧（768 字节全扫，`probe_morino_pc.txt` 的 RAM 直方图段）：

```
0x02C n=8500   or=0   last=0@pc7C6@85028377     <- 上排状态，从来没有过 1
0x02D n=11512  or=8   last=0@pc7C6@85028377     <- 下排状态，只有 bit3
```

即：`ram[0x2C]` 被写过 8500 次、**值恒为 0**；`ram[0x2D]` 被写 11512 次，其中 3012 次写入 `8`（其余为 0）。**没有任何一个 RAM 字节承担「第二套图标状态」的角色**（若存在，它必然在这 768 字节里出现非零值，并与图标帧同步变化）。

### 3.3 静态：全 ROM 只有一条指令能置掉这 4 位

`probe_morino_morino.dis.txt`（8192 words 全量反汇编）里，所有可能写 `0x2C`/`0x2D` 的位操作：

* `or/and M(X),imm` 站点全表 26 条，其中命中 `X=0x2D` 的只有 `07D6 CE8 or M(X),0x8`（L2008）;**没有任何 `or M(X),0x1/0x2/0x4`**。
* `or M(X),A` / `or M(X),B` 只有 `0189`、`0198`、`0BAC` 三处，X 都不是 `0x2C/0x2D`。
* `ld X,0x2C` 只有 `07C4` 一处、`ld X,0x2D` 只有 `07D5` 一处（其余 `0x2C/0x2D` 命中都是 `lbpx M(X),0x2C` 这类 **ROM 表读**，不是 RAM 操作）。
* 整段 ROM 进入图标例程的入口只有一个：`00C9 0C3 jp 07C3`（`pset 0x07` 之后）。

结论：**从代码结构上就不存在「把下排 bit0/1/2 置 1」的路径**，与按了多少次键、养到第几阶段无关。

### 3.4 触发条件、指令数与快照

唯一会亮的下排图标 (137,3) 的触发链：

```
07CF ld Y,0x08 / cp M(Y),0 / jp nz,07D5   ->   ram[0x08] != 0
07D5 ld X,0x2D / or M(X),0x8              ->   ram[0x2D] |= 8
```

* `ram[0x08]` 在整段运行里被写 241 次（`or=F`），是内部计数/标志字节，**不来自任何外设寄存器**（K0 按键口只在按键时被读）。
* 首次点亮：**指令 45 961 239**（`v[137]=8`；RAM 变更早 125 条，`instr=45 961 114`）。
* 点亮帧数：**3012 / 8499 帧**（约 35%，分多段出现，不是一次性常亮）。
* 点亮时的现场（RAM watch，`probe_morino_pc.txt`）：

```
ram[0x2D] 0>8  pc=7D6  A=2  B=D  IX=02D  SP=0F9  F=8
```

* 同一时刻的 VRAM 快照（`morino_pc_s2.vram`，instr=47 943 271）：

```
v[16]=0  v[137]=8  v[155]=0  v[157]=1  v[159]=2
ram[0x2C]=0  ram[0x2D]=8   （全 768 B 落在 morino_pc_s2.ram）
```

* 待机快照（`morino_pc_s4.vram`，instr=128 911 748，就是用户看到的「两棵树 + 一个点」）：

```
v[16]=0  v[137]=0  v[155]=0  v[157]=0  v[159]=0   ram[0x2C]=0  ram[0x2D]=0
```

### 3.5 按键穷举（孵出之后）

共同前缀（`probe_morino_need_*.scr`，全部在孵出之后、宠物态执行）：run 2M → 长按 B 3M → A 三连点 → 长按 C 2M → run 40M，然后分别：

| 脚本 | 尾部动作 | 总指令数 | `ram[0x2D]` | `v[137]` |
|---|---|---|---|---|
| `probe_morino_need_none.scr` | run 4M，不按键 | 48 404 626 | 0 | 0 |
| `probe_morino_need_A.scr` | 长按 A 2M + run 2M | 48 403 556 | 0 | 0 |
| `probe_morino_need_C.scr` | 长按 C 2M + run 2M | 48 403 556 | 0 | 0 |
| `probe_morino_need_B.scr` | 长按 B 2M + run 2M | 48 625 008 | 8（1091 次翻转） | 8 |

同一脚本连跑两次 md5 一致（`6E6B9F6FB0514FFFC846264349602B01`）→ 模拟确定，不是随机。

`B` 组出现的 1091 次翻转（含 `instr=45 961 114` 那次）说明的是「这一路按键让 ROM 更早进入唤醒/计时推进的路径」，**不是「B 键点亮图标」**：`ram[0x2D]` 的值域仍然只有 `{0,8}`。

### 3.6 交叉验证：同核心的 P1 ROM

用同一脚本跑 `tamagotchiP1.bin`（134 150 000 指令，`probe_p1_hatch.txt`）：

```
v[16]  = 0        (15373 写，全 0)
v[34]  = 8  (7790 次)   v[36] = 4  (7790)   v[38] = 2  (7790)
v[137] = 8  (14102 次)  v[155] = 0          v[157] = 1  v[159] = 2
```

P1 的 blit 与 MORINO **逐条指令同构**（0x7E1–0x7FE），写入字节集合完全一致。即「8 个字节 + 旋转副本」是这一代 ROM 的通用画法，不是 MORINO 特有；差别只在状态值。

---

## 4. 判断：原版玩法，还是模拟器缺外设？

**判定：ROM 本身不驱动这 7 格，既不是缺外设，也不是 core 的 bug。**

依据：

1. **没有任何外设参与判定。** 置位条件只读 RAM `[5]`/`[8]`/`[9]`，三个都是内部字节；按键口 K0 只在按键瞬间被读。就算接上真机的全部外设（声音、震动、红外），也不会多出一条置位路径。
2. **代码里没有那条指令。** 全 ROM 扫描：能改 `ram[0x2D]` 的位操作只有 `07D6 or M(X),0x8`；`ram[0x2C]` 一条位操作都没有。这是**静态可证**的死路，与跑到第几阶段无关。
3. **模拟器保真度有旁证。** 主控真机 MORINO 在「两棵树 + 一个点」待机时 `VREG byte 16 = 00、byte 137 = 00`，与本报告 `morino_pc_s4.vram` **逐字节一致**；GENJINTCH 真机 `137=0F` 也与模拟器里该族会出现的 `F` 一致。
4. **P1 交叉验证** 显示同一套 blit 在另一颗 ROM 上同样只落在这 8 个字节，没有「第二套图标段」。

那面板上另外 7 个图形是什么？——**原版就是这样**：Morino 的图标行是**状态灯**，ROM 只把「当前有效的那一盏」写进对应位；本 ROM 可达状态里唯一被点亮的是下排第 4 位（`137_3`）。MOTHRA/UMINO/GENJINTCH 族则是按下排 4 盏各占一个 SEG 的 bit3（所以它们的 `137` 会整字节变成 `0F`），Morino 面板把 4 盏画在同一个 SEG 的 4 个 COM 上，于是只有被置位的那一位会亮。

**对固件的落地建议**（只需改图标层，不动 core）：

* MORINO 的 8 格应视为「装饰」，不要参与选中/点亮交互；或在 MORINO 下只保留 `(137,3)` 一格可交互。
* 若要保留 8 格外观，点亮判据应改成「`v[137] != 0` → 高亮当前格」，而不是「`v[137] bit k` 决定第 k 格」。
* 若坚持「第 k 格 = `v[137] bit k`」，则当前实现里第 5/6/7 格永远暗、第 8 格偶尔闪，这是 ROM 行为，不是固件 bug。

---

## 5. 未证实 / 仍需一次真机确认

1. **bit 顺序（左起还是右起）。** 面板 SVG 只给了 `137_0..137_3` 四个独立图形，没给左右顺序。本报告能确定「ROM 只驱动 bit3」，但「bit3 是下排最左还是最右」需要真机看一眼：在 ROM 点亮时（`VREG 137=08`）观察 4 格里哪一格亮。
   * 如果亮的是最左那格 → 固件表的 bit 顺序反了（应把 `(137,3)` 放 slot 5），用户的「第一格点不亮」就是**图标表 bit 顺序**问题，改表即可。
   * 如果亮的是最右那格 → ROM 只驱动第 4 格，其余三格是装饰，按 §4 建议处理。
2. **更后期的形态（成体/特殊状态）** 未覆盖。本次跑到约 730–850 秒游戏时间（8499 帧，约 11 fps）、儿童期。若后续某阶段 ROM 会置 bit0，也只可能通过同一条 `07D6`——而它是硬编码 `0x8`，所以概率极低，但未做「养到成体」的实证。
3. **双击 / 3 秒长按矩阵** 未逐项穷举（只做了单击与 2–3 秒长按）。鉴于 §3.3 的静态结论，按键组合不改变可达位集合。

---

## 6. 脚本与产物清单（全部在 `<workstation>\tama-probe\`）

| 文件 | 作用 |
|---|---|
| `probe_core\digimon_core_trace.c` | core 副本：`dg_mem_trace_write(addr,value,pc)` 三参钩子 + `dg_pc_hist[]` / `dg_pc_count()` / `g_tramp[4000]` 跳板记录。**正式 core 未改** |
| `probe_morino_writes.c` | 脚本驱动探针：`run/press/tap/snap`；169 B VRAM + 768 B RAM 全量写追踪、每 bit 首次置 1、去重三元组、watch 翻转、PC 直方图、跳板现场 |
| `probe_morino_hatch.scr` | 孵化 + 三轮长跑主脚本（128.9M 指令） |
| `probe_morino_need_{none,A,B,C}.scr` | 孵出后按 A/B/C 的对照实验 |
| `probe_morino_alert.scr` | 长待机观察脚本（60M） |
| `probe_morino_dis.py` | 单窗口反汇编（BrickEmuPy `E0C6200dasm.py`） |
| `probe_morino_disall.py` | 全量 8192 words 反汇编 → `probe_morino_morino.dis.txt`（201 081 B） |
| `probe_morino_iconmap.py` | 照抄 `icons_sample()` 判据 + 强制置位反证 |
| 产物 | `probe_morino_pc.txt`（本轮全量报告）、`probe_morino_hatch.txt`、`probe_morino_alert.txt`、`probe_p1_hatch.txt`、`morino_pc_s{1..4}.vram/.ram`、`morino_need*.vram/.ram` |

### 复现命令

```powershell
cd <workstation>\tama-probe
<workstation>\w64devkit\bin\gcc.exe -O2 -std=c99 -Wall -DDG_MEM_TRACE=1 -I probe_core `
  -o probe_morino_writes.exe probe_morino_writes.c probe_core\digimon_core_trace.c

.\probe_morino_writes.exe "<workstation>\Desktop\dsh sth\tama dg roms\tama roms\TamagotchiMorino.bin" `
  1060000 probe_morino_hatch.scr probe_morino_pc.txt morino_pc

<workstation>\py311\python.exe probe_morino_iconmap.py <workstation>\tama-probe\morino_pc_s2.vram 137 0
<workstation>\py311\python.exe probe_morino_disall.py <morino.bin> probe_morino_morino.dis.txt
```

---

## 附：一条容易踩的坑

`dg_step()` 里 `op = dg_rom_get_word(...) & 0x0FFF` 的掩码只用于查表，**核对机器码时不要跟着掩码**：`0xEC9`（`ld M(X),B`）掩成 `0x0C9` 会被读成 `jp`，两条指令差一个 nibble 就能把 blit 看成死循环。本报告的机器码均按原始 12 位记录。

