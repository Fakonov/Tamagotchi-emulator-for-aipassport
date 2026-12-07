# PROBE-morino-seq — Morino 图标带"第 5 格选不中"判定

日期：2026-12-04
样本：`<workstation>\tama-probe\morino_slot4.bin`（16384 B，CRC32 `647ea772`，与固件 ROMINFO 一致）
核心：`<workspace>\tama-passport\firmware\tama-passport\main\core\digimon_core.c`（只读）
固件：`<workspace>\tama-passport\firmware\tama-passport\main\digimon_app.c`（只读）

---

## §0 结论

**原版玩法——更准确地说，Morino 原版 ROM 根本没有"八格循环选择"这回事，它的图标带是一条状态指示带，八格里只有下排最右一格（`VRAM[137].bit3`）会被 ROM 点亮；移植层没有丢位，`icons_sample()` 忠实搬了 ROM 写进 RAM 的每一个 bit。**

一句话机理：ROM 在 `07C5` 调 `call 07D8` 查那张九项掩码表，但唯一入口 `00C7` 的第一条指令就是 `ld A,0x0`，而查表索引正是 A —— 所以索引恒为 0，表恒返回第 0 项 `retd 0x00`（空掩码），把 `RAM[0x2C]`/`RAM[0x2D]` 清成 0。真正能点亮图标的只有另一条支路 `07D6 or M(X),0x8`，它只动 `RAM[0x2D]` 的 bit3。表里那八项 `0x01..0x80` 在本 ROM 运行路径上一次都没执行过。

---

## §1 证据链

### 1.1 静态：从按键到查表，A 只能等于 0

入口 `00C7`（`probe_morino_morino.dis.txt`）：

```
00C7  E00  ld A, 0x0        <-- 索引被硬编成 0
00C8  E07  pset 0x07        <-- 页 = 0x700，后面 jpba 的基址
00C9  0C3  jp 07C3
```

`callz 00C7` 出现在 `01F7 / 029D / 0379 / 0501 / 0610` 五处；全 ROM 里 `jp 07C3` 只有 `00C9` 一条，`call 07D8` 只有 `07C5` 一条（`grep "07C3\|07D8"` 全表只有这两处引用）。也就是说 `07C3` 段只有一条进入路径，而这条路径上 A 先被清零。

查表跳板：

```
07C4  B2C  ld X, 0x2C       <-- IX = 0x2C，retd 的写入目标
07C5  4D8  call 07D8
07D8  C0B  add A, 0xB       <-- A = 0 + 0xB = 0xB
07D9  C5D  adc B, 0xD       <-- B = 0 + 0xD = 0xD
07DA  FE8  jpba             <-- PC = (NPC & 0x1F00) | (B<<4) | A = 0x7DB
07DB  100  retd 0x00        <-- 命中这一条
```

`jpba` 的语义见 `digimon_core.c:2374`：`c->PC = (uint16_t)((c->NPC & 0x1F00) | (c->B << 4) | c->A);`，B 是高 8 位、A 是低 4 位。

`retd` 的语义是这次判定的关键，`digimon_core.c:1419` 的 `DG_OP(retd_l)`：

```c
/* 先从栈恢复 PC/NPC */
dg_set_mem(c, (int)c->IX, op & 0x00F);
dg_set_mem(c, (int)((c->IX & 0xF00) | ((c->IX + 1) & 0xFF)), (op >> 4) & 0x00F);
c->IX = (c->IX & 0xF00) | ((c->IX + 2) & 0xFF);
```

**`retd` 不是"把立即数返回给 A"，而是"把 8 位立即数拆成低/高两个 nibble，写进 `M(IX)` 和 `M(IX+1)`，然后 IX += 2"。** 配上 `07C4 ld X,0x2C`，每条 `retd 0xNN` 就是在写 `RAM[0x2C] = NN & 0xF`、`RAM[0x2D] = NN >> 4`。九项表就是八格图标的位掩码表，索引 1..8 对应八个格子。

### 1.2 动态：1892 次查表，索引全是 0（`probe_tbl.c`）

探针在每个指令前检查 `dg_pc()`，落在 `0x7C0..0x7FF` 就用 `dg_dbg_state()` 抓 A/B/IX/IY/flags。跑完孵化流程 + 10 次 A + 长 B + C + 20M 空转 + 10 次 A（约 70M 指令），统计：

```
7C3 n=1892  first=40597638 A=0 B=F      <-- 入口
7C4 n=1892  A=0 B=0                     <-- callz 00CD 先把 B 清 0
7C5 n=1892  A=0 B=0
7D8 n=1892  first=40597942 A=0 B=0      <-- 查表跳板，1892 次
7D9 n=1892  A=B B=0                     <-- add A,0xB
7DA n=1892  A=B B=D                     <-- adc B,0xD，进位为 0
7DB n=1891  A=B B=D                     <-- 全落在 07DB = retd 0x00
7DC..7E3    （无记录）                   <-- 后八项掩码一次都没执行
7D5 n=1588  A=2 B=D                     <-- or M(X),0x8 支路
7D6 n=1588                              <-- 唯一置位指令
```

同一次运行里 `0x7D8` 入口的索引直方图：

```
== retd-table entry index at 0x7D8 (A=nibble) ==
  A=0  n=1892
== B at 0x7D8 ==
  B=0  n=1892
```

**1892 次调用，A 无一例外是 0，B 也恒为 0。** 索引 1..8 从未出现，`07DC`–`07E3` 八个表项零执行。

`0x7CF` 处采样 RAM 条件字节：

```
idx=0  ram08=1  ram09=0
idx=1  ram08=1890  ram09=1891
```

即运行期间 `RAM[0x08] = 1`（1890/1891 次），`RAM[0x09] = 0`（1891/1891 次）。所以每帧走的是 `07D0 cp M(Y),0x0 → jp nz,07D5` 这条，落到 `07D6 or M(X),0x8`；`07D2/07D3/07D4` 只走了 303 次且全部 `jp z,07E4` 跳过置位。1588 + 303 = 1891，与 `07DB` 的次数对得上。

结论：**每帧先把 `RAM[0x2C]`/`RAM[0x2D]` 清 0（`retd 0x00`），再按条件把 `RAM[0x2D]` 的 bit3 置 1。八个格子里只有第 8 格受 ROM 控制。**

### 1.3 搬运段：RAM 的字节确实变成固件读的 VRAM 字节

`07E4` 起（`probe_tbl.c` 逐条采样）：

```
07E4 E0E  ld A, 0xE
07E5 E80  ld XP, A          <-- IX 高 4 位 = E，从此 IX 指向 LCD RAM
07E6 5D9  callz 00D9        <-- 00D9 = ld A,0; ld YP,A，IY 钉在普通 RAM
07E7 82C  ld Y, 0x2C        <-- IY = 0x2C
07E8 EF3  ldpy A, M(Y)      <-- A = RAM[0x2C]
07E9 EC7  ld B, M(Y)        <-- B = RAM[0x2D]
07EA B10  ld X, 0x10
07EB EC8  ld M(X), A        <-- VRAM[0x10] = A
07EC E8C  rrc A
07ED B22  ld X, 0x22 ; 07EE ld M(X),A
07EF E8C  rrc A
07F0 B24  ld X, 0x24 ; 07F1 ld M(X),A
07F2 E8C  rrc A
07F3 B26  ld X, 0x26 ; 07F4 ld M(X),A
07F5 BB9  ld X, 0xB9
07F6 4FC  call 07FC        <-- 子程序：07FC ld M(X),B / 07FD rlc B / 07FE ret
07F7 BCB  ld X, 0xCB ; 07F8 call 07FC
07F9 BCD  ld X, 0xCD ; 07FA call 07FC
07FB BCF  ld X, 0xCF ; 07FC ld M(X),B / rlc B / ret
```

`VRAM[0x10] = v[16]`、`VRAM[0xB9] = v[137]`（part2 索引 `0xB9 - 0x80 + 0x50 = 0x89 = 137`）。这两字节正是 `TAMA_ICONS_MORINO` 的两个 `byte` 字段，且写进去的就是 `RAM[0x2C]`/`RAM[0x2D]` 的原始 4 位值（`ld M(X),A` 整字节写入）。**固件读的位置与 ROM 写的位置一一对应，没有位移、没有截断。**

ROM 另外还写了 `VRAM[0x22]/[0x24]/[0x26]`（A 的 rrc 旋转副本）和 `VRAM[0xCB]/[0xCD]/[0xCF]`（B 的 rlc 旋转副本），固件一处都没读。**推测：** 这四组旋转副本是同一批图标在 LCD 上另外几段（每个图标由多段拼成）用的，固件只取了每组的第一个字节；这不影响"哪一格亮"的判定，因为八个段全部源自 `RAM[0x2C]/[0x2D]` 的同 8 个位，但**图标在真机上可能是多段合成的，固件只画了其中一段**——这是另一个话题，本次未验证。

### 1.4 强制索引扫描：表项与格子的对应关系（修改 ROM 副本的人为实验）

把 `0x00C7` 的 `E00`（`ld A,0x0`，12 位指令存在字节 `0x18E/0x18F`，见 `digimon_core.c:2507` 的 `dg_rom_get_word(c, PC*2)`）改成 `E0n`，强制索引为 n，在 `PC == 0x7C6` 采样（`retd` 刚写完、`07D6` 还没 OR）：

```
[n=1] first (2C,2D)=(1,0)
[n=2] (2,0)
[n=3] (4,0)
[n=4] (8,0)
[n=5] (0,2)
[n=6] (0,4)
[n=7] (0,1)
[n=8] (0,8)
```

八项与静态推导逐项吻合。**这是一次性、只读原 ROM 的副本实验，产物不参与任何固件构建，仅为坐实 §2 的表格。**

### 1.5 真机侧

`GATE` 打印的 `icons=` 就是 `icons_sample()` 的结果。合理解释现在完全闭合：

- `icons=80` = bit7 = `TAMA_ICONS_MORINO[7]` = `(VRAM 137, bit 3)` = 下排最右一格
- 与 `07D6 or M(X),0x8` 唯一能置的位完全一致
- 九次按 A 恒 `80`，因为 A 键不参与这条链路（`00C7` 只在五个模式切换点被 `callz`，与按键采样无关；见 §1.2 的 `RAM[0x08]` 恒 1）
- 上排四格与下排前三格从未置位，因为能写 `RAM[0x2C]`/`RAM[0x2D]` 的只有 `retd`（恒写 0）和 `07D6`（只写 bit3），全 ROM 没有其它绝对地址写指令（`ld X,0x2C` 仅 `0250/0282/07C4`，`ld Y,0x2C` 仅 `07E7`，`ld X,0x2D` 仅 `07D5`，其余 `lbpx M(X),0x2C/0x2D` 都是"X += 0x2C 后读"的相对访问）

### 1.6 P1 对照（12 KB）

P1 的同构段（`dis_P1.txt`）：

```
07C0  ld X,0x2C
07C1  call 07D5
07D5  add A,0x8
07D6  adc B,0xD
07D7  jpba
07D8..07E0  retd 0x00,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80   <-- 单调
```

**P1 的表是单调的 1/2/4/8/10/20/40/80，索引 1..8 恰好对应八个格子的物理顺序，不会跳格。**（P1 ROM 不在本机可读路径，本条只做了静态比对，未跑动态验证。）而 Morino 的同一张表下排三项是 `0x20, 0x40, 0x10` —— 顺序被打乱了。这是本判定里唯一"看着像 bug"的地方，但它是 **ROM 里的数据**，不是模拟器的行为：

> 如果哪天 Morino 真的用索引 1..8 循环，视觉顺序会是 上1→上2→上3→上4→**下2→下3→下1**→下4，第 5 格被排到了第 7 位。用户描述的"从上排右一直接跳到下排左二"正是索引 4→5 的视觉结果。
> **推测：** 这套绘制例程大概率是几个型号共用的（P1 与 Morino 的 `07C3`/`07D5` 段逐条同构，只差表址和表内容），Morino 的调用点把索引写死成 0 让它退化，而表本身沿用了另一个型号的下排编号，才留下这个乱序。没有 ROM 源码，无法进一步证实。

### 1.7 外部资料

未采信外部资料。判定完全由本机 ROM 的静态反汇编 + 动态追踪闭合，无需依赖说明书；网上关于 Morino 的玩法描述无法证明"图标带是菜单"，反而是 `07D6` 只置一位这个事实排除了菜单的存在。

---

## §2 八格与掩码表的对应关系

`TAMA_ICONS_MORINO`（`tama_icons.h:3090-3101`）：slot1..4 = `(16, bit0..3)`，x 坐标 83/128/165/208；slot5..8 = `(137, bit0..3)`，x 坐标 85/125/166/207 —— **x 升序即从左到右，slot5 是下排最左、slot8 是下排最右，没有歧义。** 固件 `bits |= 1<<i`，`i` 是 0-based 表索引，故 `bit0 = slot1`、`bit7 = slot8`。

| 表索引 n（A） | `retd` 立即数 | 写入 `M(0x2C)` | 写入 `M(0x2D)` | 对应固件 bit | 物理格 | 原版可达 |
|---|---|---|---|---|---|---|
| 0 | `0x00` | 0 | 0 | —（全清） | — | **是**（唯一可达项） |
| 1 | `0x01` | 1 | 0 | bit0 | slot1（上排左一） | 否 |
| 2 | `0x02` | 2 | 0 | bit1 | slot2（上排左二） | 否 |
| 3 | `0x04` | 4 | 0 | bit2 | slot3（上排右二） | 否 |
| 4 | `0x08` | 8 | 0 | bit3 | slot4（上排右一） | 否 |
| 5 | `0x20` | 0 | 2 | bit5 | **slot6（下排左二）** | 否 |
| 6 | `0x40` | 0 | 4 | bit6 | slot7（下排右二） | 否 |
| 7 | `0x10` | 0 | 1 | bit4 | **slot5（下排左一）** | 否 |
| 8 | `0x80` | 0 | 8 | bit7 | slot8（下排右一） | 否 |

另有一条与表无关的置位路径：

| 指令 | 目标 | 效果 | 原版可达 |
|---|---|---|---|
| `07D5 ld X,0x2D` / `07D6 or M(X),0x8` | `RAM[0x2D].bit3` | bit7 = slot8（下排右一） | **是**（`RAM[0x08] != 0` 时，实测 1588/1891 帧） |

**读表方式：`retd 0xNN` 的低 nibble 写 `RAM[0x2C]`（上排），高 nibble 写 `RAM[0x2D]`（下排）。** 所以 `0x20` 点亮的是下排 bit1，`0x10` 点亮的是下排 bit0 —— 这就是"第 5 格看着选不中"的全部来源：**它的掩码被排在了索引 7，不是索引 5。**

---

## §3 判断与固件层的选择

### 3.1 为什么不是移植 bug

模拟器要负责的只有三件事，逐条对过：

1. **`retd` 写内存的语义** —— `digimon_core.c:1419` 把立即数拆 nibble 写 `M(IX)/M(IX+1)` 并 `IX += 2`，与真机一致（强制索引扫描八项全中，§1.4）。
2. **`jpba` 的基址合成** —— `digimon_core.c:2374`，页来自 `NPC & 0x1F00`，`pset 0x07` 设页见 `digimon_core.c:1828`；跳转落点 `0x7DB` 实测正确。
3. **VRAM 映射** —— `RAM[0x10] → v[16]`、`RAM[0xB9] → v[137]`，实测搬运到位，`dg_vram_len()` 返回 160 ≥ 138，没有截断。

三件事全对，`icons=` 的值就只能由 ROM 决定。ROM 决定只点亮一格。

**补一条边界条件：** 若有人在真机上确实肉眼看到了"格与格之间的切换"，那现象不可能来自这份 ROM 的这条链路（1892 次查表 A 全为 0，`RAM[0x2C]`/`RAM[0x2D]` 除 bit3 外无任何写入机会）。**推测：** 那种切换要么来自另一份 ROM/另一个皮肤（`TAMA_ICONS[s_model->skin & 7]` 由 skin 号选表，与 ROM 是否匹配由用户负责），要么是把宠物动画帧当成了光标。要坐实只需在真机按下 A 的同时抓 `GATE` 的 `icons=`：本 ROM 下它不会变。

### 3.2 固件层能做的视觉补偿（都不是修 bug）

| 方案 | 做法 | 代价 |
|---|---|---|
| **A. 什么都不做**（推荐） | 保持现状 | 与真机 1:1；用户仍会觉得"八格里七格是死的"，因为真机就是这样 |
| **B. 把唯一那格挪到左下角** | 在 `icons_apply()` 里把 bit7 映射到 slot5 的显示对象 | 纯视觉魔改：图标位置与玻璃丝印对不上；仍只有一格亮；用户下次会问"为什么别的格还是死的" |
| **C. 固件自造八格光标** | 忽略 `icons_sample()`，用 A 键在固件里维护一个 0..7 的游标，自己点亮对应格 | 伪造了 ROM 没有的交互；A 键在 ROM 里是喂食/确认，固件再叠一层会让同一次按键既喂食又移光标；且与真机行为分叉，以后任何真机对照都失效 |
| **D. 换 ROM/皮肤** | 若目标是"八格菜单"，用 P1 的 ROM + P1 皮肤 | 等于换游戏，不是补偿 |

**结论：A。** 如果用户要的是"看得见的选中反馈"，正确做法是承认 Morino 没有这个功能，而不是在固件里补一个 ROM 不存在的菜单。

---

## §4 复现命令

全部在 `<workstation>\tama-probe` 下执行，工具链 `<workstation>\w64devkit\bin\gcc.exe`。

**4.1 查表索引与表项执行次数（核心证据）**

```powershell
cd <workstation>\tama-probe
gcc -O2 -std=c99 -I probe_core -o probe_tbl.exe probe_tbl.c probe_core\digimon_core_trace.c
.\probe_tbl.exe morino_slot4.bin > tbl_out.txt
Select-String -Path tbl_out.txt -Pattern "retd-table entry|A=0  n=|7D8 n=|7DB n=|7D5 n="
```

期望输出（节选）：

```
== retd-table entry index at 0x7D8 (A=nibble) ==
  A=0  n=1892
  7D8 n=1892 first=40597942 A=0 B=0
  7DB n=1891 first=40597945 A=B B=D
  7D5 n=1588 first=41716097 A=2 B=D
```

`7DC`–`7E3` 在 `tbl_out.txt` 的访问统计里完全不存在，即八个掩码项零执行。

**4.2 强制索引扫描（表项 ↔ 格子对应）**

```powershell
gcc -O2 -std=c99 -I probe_core -o probe_idx.exe probe_idx.c probe_core\digimon_core_trace.c
.\probe_idx.exe morino_slot4.bin      # 未改 ROM：first (2C,2D)=(0,0)
foreach ($n in 1..8) { .\probe_idx.exe morino_slot4.bin $n }
```

期望：n=1..4 给出 `(1,0) (2,0) (4,0) (8,0)`；n=5..8 给出 `(0,2) (0,4) (0,1) (0,8)`。

**4.3 静态核对**

```powershell
Select-String -Path probe_morino_morino.dis.txt -Pattern "^00C[789] |^07C[345] |^07D[5-9A-F] |^07E[0-3] " -Encoding utf8
Select-String -Path probe_morino_morino.dis.txt -Pattern "07C3|07D8" -Encoding utf8   # 只应有 00C9 与 07C5 两条引用
```

**4.4 真机对照（已有结论，无需重跑）**

串口 `GATE`：待机与运行中 `icons=00` 或 `icons=80`，九次按 A 恒 `80`。

---

## §5 外部资料核对（2026-12-04 补，用户追问之后）

原版 Morino 的图标带**不是菜单，是状态指示带**。官方玩法资料对八格的解释：

| 位置 | 图标 | 含义 | 来源 |
|---|---|---|---|
| 上排 1 | 半个苹果 | Feed，喂食 | [tamagotchipet](https://tamagotchipet.com/morino-tamagotchi/) |
| 上排 2~4 | 灯泡 / 药 / 奶瓶 | Attention、Medicine 等 | 同上 |
| 下排 1 | 骰子（`?` 框） | **捕食者事件**：只在捕食者靠近时亮，且与 Attention 同时亮 | [Fandom: Mori de Hakken!](https://tamagotchi.fandom.com/wiki/Mori_de_Hakken!_Tamagotchi) |
| 下排 2 | 叶子 | Medicine，受伤/生病时用 | 同上 |
| 下排 3 | 太阳月亮 | 睡眠 | 同上 |
| 下排 4 | 小鸡 | Attention，饿了/脏了/要玩/要睡时亮 | 同上 |

Fandom 原文：*"In this case, both the Attention and '? Box' icon will be lit up....After selecting the '? Icon' box, the user must tap the shell or screen to drive the predator away."*

**这解释了全部观察**：
- 「下排左一选不中」= `?` 框平时**根本不该亮**，它只对应捕食者事件；
- 平时点亮的下排最右那一格（`VRAM[137].bit3`）= Attention，是出现频率最高的状态灯；
- 按 A 不是「移动光标」，而是**执行当前亮着的那个图标对应的动作**——所以 `icons` 在按 A 前后不变，这是设计而非故障。

**仍未坐实的一点**：捕食者事件时 `?` 框由哪条代码路径置位。主路径 `07C3`（索引恒 0）到不了 `RAM[0x2D]` 的 bit0，所以置位必然发生在别处。验证方法：看到 `?` 框自己亮的瞬间发一次 `GATE`，若 `icons` 出现 `0x01`（bit0），说明另有写入路径；若仍是 `80`，说明该格在 ROM 里始终没被驱动。

---

## 附：本次新增的探针文件

| 文件 | 作用 |
|---|---|
| `<workstation>\tama-probe\probe_tbl.c` | 逐指令采样 `0x7C0..0x7FF`，输出 A/B/IX/IY/flags + 各 PC 访问次数 + 查表索引直方图 |
| `<workstation>\tama-probe\probe_idx.c` | 改 ROM 副本的 `0x00C7` 立即数，强制索引 1..8，在 `0x7C6` 采样 `RAM[0x2C]/[0x2D]` |
| `<workstation>\tama-probe\scan_slots.py` | 扫 8 MB 备份里的 ROM 槽（本次未用到结论，留作工具） |

原项目文件未做任何修改。

