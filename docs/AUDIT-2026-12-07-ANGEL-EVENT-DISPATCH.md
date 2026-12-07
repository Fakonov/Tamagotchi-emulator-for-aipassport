# Angel 敲击通道：从事件调度侧倒推（2026-12-07 02:0x）

> 对上一轮 `AUDIT-2026-12-06-KNOCK-REACHABILITY.md` 的**结论修正**。
> 上一轮说「0x0A42 不可达 / 死代码」是**错的**：采样器是活的，只是从没被玩家动作唤醒过。

---

## 结论先行

**0x0A42 是活的。主机核心实测命中 7 次。**

```
-- round 4 @ 14000ms  icon=5 57=4 209=1 218=C | dispatch+1 geticon+2 T5@070A+1 h0E84+1 0A42+2 0A53+2
-- round 5 @ 17000ms  icon=5 57=1 209=1 218=C | 0A42+5 0A53+4
```

触发链只有一条，唯一且清晰：

```
玩家按 A 把图标切到 5  →  按 B
  → RAM[0x75] = 5
  → 0x0544 jpba 分发，索引 = RAM[0x75]×2 = 10
  → 表项 0x070A = "pset 0x0E; jp 0x84"  → 0x0E84
  → 0x0E85 测 RAM[0x04A] bit3 == 0
  → 0x0E89 测 RAM[0x209] != 0
  → 0x0E8D 测 RAM[0x218] bit3 != 0
  → 0x0A11 → 0x0A17 call 0A42   ← 采样器
```

上一轮 60 分钟 0 命中的原因不是代码死了，是**探针从没按过键**：ROM 停在待机画面，
图标永远停在 0，`0x0544` 的分发从来没被触发，`0x0E84` 自然一次都进不去。

---

## Q1. 0x0700 那张表是什么，谁在用它

### 1.1 表本身：8 项「跨页跳转」表

`pset n` 不是「设 RAM 位」，是**设下一条 `jp` 的页**。core 原文（`digimon_core.c:1982`）：

```c
DG_OP(pset_p)
{
    c->if_delay = 1;
    c->NPC = (uint16_t)((op << 8) & 0x1F00);      // 跳转页 = n
    c->PC  = (uint16_t)((c->PC & 0x1000) | ((c->PC + 1) & 0xFFF));
    return 5;
}
```

`jp n` 只取低 8 位（`JP_OP: PC = (NPC & 0x1F00) | (op & 0xFF)`）。
所以 `pset 0x0E; jp 0x84` 等价于 **`jp 0x0E84`** —— 这是 E0C6200 跨页跳转的唯一写法。

表（`dis_ANGEL.txt` 1794-1809 行）：

```
0700  E4B pset 0x0B   0701  049 jp 0B49     项0
0702  E48 pset 0x08   0703  031 jp 0831     项1
0704  E47 pset 0x07   0705  021 jp 0721     项2
0706  E46 pset 0x06   0707  04C jp 064C     项3
0708  E4B pset 0x0B   0709  05F jp 0B5F     项4
070A  E4E pset 0x0E   070B  084 jp 0E84     项5  ← 敲击事件
070C  E4C pset 0x0C   070D  07E jp 0C7E     项6
070E  E49 pset 0x09   070F  0CE jp 09CE     项7
```

### 1.2 分发代码：0x0544-0x054A

```
052E  4D5  call 02D5        ; 返回 A = RAM[0x75]（图标号），F 表示状态
052F  FCA  push F
0530  FD1  pop B            ; B = F
0538  D91  fan B, 0x1       ; F.bit0
0539  716  jp nz, 0516      ; → 不是事件，回主循环
053A  D92  fan B, 0x2       ; F.bit1  ← 事件有效位
053B  744  jp nz, 0544      ; → 进分发
...
0544  5CB  callz 00CB       ; XP = 0
0545  BA0  ld X, 0xA0
0546  EC8  ld M(X), A       ; RAM[0x0A0] = 事件号（留档）
0547  A80  add A, A         ; A = 图标号 × 2
0548  A95  adc B, B         ; B = 0
0549  E47  pset 0x07        ; 跳转页 = 0x07
054A  FE8  jpba             ; PC = (0x0700) | (B<<4) | A = 0x0700 + 图标号×2
```

`jpba` 语义（`digimon_core.c:2528`）：

```c
DG_OP(jpba) { c->PC = (uint16_t)((c->NPC & 0x1F00) | (c->B << 4) | c->A); return 5; }
```

**索引字节 = `RAM[0x75]`（当前图标号），索引算法 = ×2。**
走到「第 6 项」= 表项 5 = 需要 **`RAM[0x75] == 5`**。

### 1.3 动态验证

```
probe_icons.exe TamagotchiAngel.bin angel_save.bin 8 6200 150 4 0
-- round 0  icon=1 57=9 | dispatch+1 geticon+8 T1@0702+1 h0831+1
-- round 1  icon=2 57=9 | dispatch+1 geticon+12 T2@0704+1 h0721+1
-- round 2  icon=3 57=4 | dispatch+1 geticon+2 T3@0706+1 h064C+1
```

`0x0544` 命中 3 次，T1/T2/T3 各 1 次，**表是活的**。

### 1.4 0x0E55-0x0E61 那串 `retd` 不是跳转表

`retd` 的 core 实现（`digimon_core.c:1576`）：

```c
DG_OP(retd_l)
{
    c->PC = c->NPC = (PC & 0x1000) | (ram[SP+2]<<8) | (ram[SP+1]<<4) | ram[SP];  // 弹栈
    c->SP += 3;
    dg_set_mem(c, IX,     op & 0x00F);        // 把操作数存进 (IX)
    dg_set_mem(c, IX + 1, (op >> 4) & 0x00F);
    IX += 2;
    return 12;
}
```

**它是「返回并把一个 nibble 写进 (IX)」**，不是跳转。0x0E55 那串是**常量表**
（`retd 0xA8` / `0x5F` / `0xDF` / `0xBF` / `0xCF` / `0x2B` / `0x32`），
被 `0x0E62-0x0E66` 的 `add A,7 / adc B,6 / jpba` 按索引取用，用途是显示/动画参数，与事件分发无关。

---

## Q2. 蝙蝠事件在哪一段

### 2.1 事件入口只有一个

全表搜索 `0x0E84` / `0x0E9E` / `0x0A11` 的引用，各只有一个：

```
0E84: 唯一入口 0x070B（表项 5）
0A11: 唯一入口 0x0E8D jp nz, 0A11
0E9E: 唯一入口 0x0740 jp nz, 0E9E
```

### 2.2 图标 5 的完整判定链

```
0E84  59A  callz 009A      ; XP→0，测 RAM[0x04A] bit3
0E85  7A0  jp nz, 0E97     ; bit3=1 → 直接退出（事件正在播放）
0E86  5DA  callz 00DA      ; YP ← 2
0E87  809  ld Y, 0x09
0E88  DE0  cp M(Y), 0x0    ; RAM[0x209] == 0 ?
0E89  690  jp z, 0E90      ; ==0 → 走「普通动作」分支
0E8A  818  ld Y, 0x18
0E8B  DA8  fan M(Y), 0x8   ; RAM[0x218] bit3
0E8C  E4A  pset 0x0A
0E8D  711  jp nz, 0A11     ; bit3=1 → 进敲击
0E8E  E4B  pset 0x0B
0E8F  01E  jp 0B1E
```

`0x0E90` 是「没有事件」分支：

```
0E90  B41  ld X, 0x41
0E91  C2C  add M(X), 0xC    ; RAM[0x41] += 12（溢出回 1）
0E92  694  jp z, 0E94
0E93  295  jp c, 0E95
0E94  E21  ld M(X), 0x1
0E95  E46  pset 0x06
0E96  4ED  call 06ED
0E97  E45  pset 0x05
0E98  019  jp 0519
```

`0x0A11` 是敲击分支：

```
0A11  CF4  or M(Y), 0x4      ; RAM[0x18] |= 4
0A12  B57  ld X, 0x57
0A13  E25  ld M(X), 0x5      ; RAM[0x57] = 5（倒计时）
0A14  432  call 0A32
0A15  530  callz 0030
0A16  53F  callz 003F
0A17  442  call 0A42         ; ★ 采样器
0A18  322  jp nc, 0A22       ; 失败
0A19  5C8  callz 00C8
0A1A  B57  ld X, 0x57
0A1B  DE0  cp M(X), 0x0
0A1C  715  jp nz, 0A15       ; RAM[0x57] != 0 → 再采一轮
0A1D  43B  call 0A3B         ; 成功收尾
```

**注意 0x0A15-0x0A1C 是循环：每轮 `call 0A42` 采一次（256 读，约 410 ms），
最多 6 轮（RAM[0x57] 从 5 递减）。任一轮失败立刻跳 0x0A22。**

### 2.3 动态验证：整条链能跑通

```
# 图标 5 + 按 B + poke RAM[0x209]=1、RAM[0x218]|=8
probe_icons.exe TamagotchiAngel.bin angel_save.bin 7 3000 150 4 0 4 1
-- round 4  icon=5 57=4 209=1 218=C | dispatch+1 T5@070A+1 h0E84+1 0A42+2 0A53+2
-- round 5  icon=5 57=1 209=1 218=C | 0A42+5 0A53+4
```

**0x0A42 命中 7 次，0x0A53（判据 `cp YH,0x7`）命中 7 次。**

### 2.4 图标 2 那条路是死的

`0x0721`（表项 2）里有一条通往 `0x0E9E` 的跳转：

```
0735  E48  pset 0x08
0736  400  call 0800
0737  33C  jp nc, 073C     ; ← 必须 C=0 才继续
0738  E45  pset 0x05
0739  716  jp nz, 0516
073A  E45  pset 0x05
073B  019  jp 0519
073C  B73  ld X, 0x73
073D  EE8  ldpx M(X), A
073E  DC0  cp A, 0x0
073F  E4E  pset 0x0E
0740  79E  jp nz, 0E9E     ; ← 进 0x0E9E
```

`0x0800` 的出口只有两处（`0x081F`）：

```
080C  21F  jp c, 081F      ; 02D5 返回 C=1（RAM[0x57]==0）→ 直接 ret，C=1
080D  61F  jp z, 081F      ; 永不成立：0x02F9 rzf 把 Z 清 0
...
081B  400  call 0F00
081C  60A  jp z, 080A      ; RAM[0x5C]==0 → 回循环（0x080A 再跑一轮）
081D  5C8  callz 00C8
081E  F41  scf             ; ★ C = 1
081F  B78  ld X, 0x78
0820  EE8  ldpx M(X), A
0821  FDF  ret
```

`rzf`（0xF5D）在 core 里是 `ZF &= (op >> 1) & 0xFF` → `0xF5D>>1 = 0x7AE` → `&0xFF=0xAE` → bit0=0 → **ZF 恒清 0**，所以 `0x080D` 那条捷径永不成立。

**所有出口 C 都是 1 → `0x0737 jp nc` 永不跳 → 0x073C-0x0740 不可达 → 0x0E9E 从唯一入口进不去。**

动态佐证：图标 2 + B 跑了两轮（poke/不 poke `RAM[0x73]`），
**`0x0737` 命中 0 次**，`0x0721` 命中 1 次，`0x0E9E` 命中 0 次。

> 附带说明：`call 0800` 内部 `0x080A→0x081B→0x081C→0x080A` 是循环，
> 每轮等 `RAM[0x57]` 递减，从 8 到 0 要 8 秒 ROM 时间。period 设小于 10 秒时
> 连 `call 0800` 都收不回来 —— 这也解释了为什么第一版探针在 0x0737 上没有命中。

### 2.5 事件号清单

`RAM[0x5C]` 是事件号，派发器在 `0x0309`：

```
0309  5D1  callz 00D1     ; XP = 2
030A  E90  ld YP, A       ; YP = 事件号（让事件函数能用 0x2xx 页数据）
030B  B09  ld X, 0x09
030C  E20  ld M(X), 0x0   ; RAM[0x209] = 0（清「事件进行中」）
030D  5CB  callz 00CB     ; XP = 0
030E  B21  ld X, 0x21
030F  E20  ld M(X), 0x0   ; RAM[0x021] = 0
0310  B5B  ld X, 0x5B
0311  E20  ld M(X), 0x0
0312  B5C  ld X, 0x5C
0313  EC2  ld A, M(X)     ; A = RAM[0x5C] = 事件号
0314  E20  ld M(X), 0x0   ; RAM[0x5C] = 0
0315  FE8  jpba           ; → 0x0300 + 事件号
```

事件表（8 项，`pset 0x03` 由 0x02D2 设）：

```
0300  FDF  ret           事件0：空操作
0301  016  jp 0316       事件1
0302  023  jp 0323       事件2
0303  02A  jp 032A       事件3
0304  04E  jp 034E       事件4
0305  05A  jp 035A       事件5
0306  082  jp 0382       事件6
0307  0FE  jp 03FE       事件7
0308  04C  jp 034C       事件8
```

**事件号由 `0x0F00` 的 `0x0FE2-0x0FE3` 写入**：`ld X,0x5C; ld M(X),A`。
调用点 `0x0F50-0x0F51` 写 1、`0x0F60-0x0F61` 写 6。

「计时器自动」还是「玩家动作」，判断依据是 `RAM[0x4A] bit3`：
- bit3 = 0：正常游玩态，`0x0F00` 走 `0x0F45` 分支
- bit3 = 1：事件播放中，`0x0F00` 走 `0x0F10` 分支

**喂糖果出蝙蝠那段（0x0E9E）里确实有 `call 0A42`（`0x0EBE` / `0x0EC3`），
但它从 `0x0740` 进不来；而 `0x0E84` 这条进得来的路径里，
`call 0A42` 在 `0x0A17`，属于「图标 5 的动作」。**

> 未定：图标 5 到底是哪个功能（表扬 / 喂食 / 其他），本次没做完图标语义映射。
> 已知 `0x0E90` 分支会 `RAM[0x41] += 12`，`RAM[0x41]` 疑似「奖励计数」。

---

## Q3. poke 的地址对不对 —— 对的，但漏了按键

### 3.1 XP 和 YP 都不是独立寄存器

```c
DG_OP(ld_xp_r) { int r = op & 0x3; c->IX = (dg_reg_get(c,r) << 8) | (c->IX & 0x0FF); }  // 2006
DG_OP(ld_yp_r) { ...             c->IY = (dg_reg_get(c,r) << 8) | (c->IY & 0x0FF); }  // 同类
```

**XP = IX 的高 4 位页，YP = IY 的高 4 位页。** `ld X,n` 只设低 8 位，页沿用当前 XP。

### 3.2 常用「页切换子程序」

```
00C8  E00 ld A,0x0  00C9  E80 ld XP,A  00CA  FDF ret      → XP ← 0
00CB  E10 ld B,0x0  00CC  E81 ld XP,B  00CD  FDF ret      → XP ← 0
00CE  E01 ld A,0x1  00CF  E80 ld XP,A  00D0  FDF ret      → XP ← 1
00D1  E02 ld A,0x2  00D2  E80 ld XP,A  00D3  FDF ret      → XP ← 2
00D4  E0F ld A,0xF  00D5  E80 ld XP,A  00D6  FDF ret      → XP ← 0xF（IO 口）
00D7  E00 ld A,0x0  00D8  E90 ld YP,A  00D9  FDF ret      → YP ← 0
00DA  E02 ld A,0x2  00DB  E90 ld YP,A  00DC  FDF ret      → YP ← 2   ★
```

**`0x0E86 callz 00DA` 设的是 YP ← 2，不是 XP。** 所以：

```
0E87  809  ld Y, 0x09   →  IY = 0x209
0E8A  818  ld Y, 0x18   →  IY = 0x218   ★
```

**上一轮 poke `RAM[0x209]=1` / `RAM[0x218] |= 8` 地址完全正确。**

### 3.3 但 0x0E84 前面还有两个条件

```
0E84  callz 009A     ; ← callz，Z=1 才执行
009A  5C8  callz 00C8 ; ← 又是 callz，Z=1 才把 XP 归 0
009B  B4A  ld X, 0x4A
009C  DA8  fan M(X), 0x8
```

**`0x009A` 依赖进入时的 Z 标志来切 XP。** 从 `0x070B` 跳进来时 Z 来自
`0x0547 add A,A`（图标 5 → A=0xA → Z=0），所以 `callz 009A` **不执行**，
XP 保持 0x0544 处的值（`callz 00CB` 同样受 Z 影响，Z=0 也不执行）。

这不会让链条断，但意味着 **`RAM[0x4A]` / `RAM[0x209]` 的实际地址依赖 XP**，
静态追不稳。实测已证明整链能跑通（0x0A42 命中 7 次），所以以动态为准。

---

## Q4. bit3 的其他作用

### 4.1 会因 bit3 翻转而改变走向的分支

全表搜 `ld X,0x40` 后面跟整字节比较的点（K0 = 0xF40，低有效，无按键时读 0xF）：

| 地址 | 上下文 | bit3 翻动后的后果 |
|---|---|---|
| `0x0745` | `cp M(X),0xF; jp z,0750`（图标 2 内） | 永不等于 0xF → 判「有键按着」。**但 0x073C 不可达，实际影响为 0** |
| `0x0B4A` | `ld A,0x0` 后 | 需看上下文 |
| `0x0CC9` | `cp M(X),0x0; jp z,0CD3` | 恒不为 0 → 分支反转 |
| `0x0FA2` | `cp M(X),0x0; jp z,0FA9` | 同上 |
| `0x0F8D` | `add M(X),0xC; jp c,0F94` | 加 0xC 后判断进位，bit3 影响结果 |
| `0x0B49` (T0) | `ld A,0x0; pset 0x01; call 01EC` | 需看上下文 |

### 4.2 采样器本身

`0x0A49-0x0A52` 是**唯一**把它当输入用的地方：

```
0A49  EC6  ld B, M(X)
0A4A  C98  and B, 0x8
0A4B  AE1  xor A, B
0A4C  AC1  and A, B        ; 上升沿
0A4D  64F  jp z, 0A4F
0A4E  EF0  inc Y
0A4F  F70  inc M(0x0)      ; 内层 16 次
0A50  749  jp nz, 0A49
0A51  F71  inc M(0x1)      ; 外层 16 次
0A52  749  jp nz, 0A49
0A53  A67  cp YH, 0x7
```

256 次采样，上升沿计数 Y。判据（实测 Morino 对齐）：

| 边沿数 | YH | 结果 |
|---|---|---|
| 0 | 0 | **通过**（0x0A55 `cp YH,0x1` 借位 → C=1） |
| 16–111 | 1–6 | **失败**（C=0） |
| 112+ | 7+ | **通过**（`0x0A57 scf`） |

### 4.3 其他可能

- **开机自检**：`0x0178` 的 K0 ISR 里 `and B,0x7` 明确丢掉 bit3，不是自检路径。
- **测试模式**：ROM 尾部 `0x1F00+` 有测试代码，本次没查。
- **改变整字节**：见 4.1，确实存在，但落在不可达分支或影响尚未标定的状态字节。

---

## 复现命令

```powershell
$core = "<workspace>\tama-passport\firmware\tama-passport\main\core"
cd <workspace>\tama-passport\tools\probe
gcc -O2 -std=c99 -I $core -o probe_icons.exe probe_icons.c $core\digimon_core.c

$angel = "<workstation>\Desktop\dsh sth\aip-tama\roms\S1\TamagotchiAngel.bin"

# 图标穷举（只按 A）
probe_icons.exe $angel angel_save.bin 12 3000 150 4 1
# → icon 0..8 完整循环，geticon 命中

# 每轮都按 A 再按 B：T1/T2/T3 各命中一次
probe_icons.exe $angel angel_save.bin 8 6200 150 4 0

# ★ 第 4 轮按 B（此时图标=5），并 poke 事件字节 → 0x0A42 命中 7 次
probe_icons.exe $angel angel_save.bin 7 3000 150 4 0 4 1

# 图标 2 + B（验证 0x0737 不可达）
probe_icons.exe $angel angel_save.bin 4 3000 150 4 0 1 0 0
```

参数顺序：`<rom> <save> <rounds> <period_ms> <tap_ms> <speed> <only_a> <b_at> <poke209> <poke73>`

---

## 对上一轮结论的修正

| 上一轮写 | 实际 |
|---|---|
| `0x0A42` 不可达、疑似死代码 | **可达**，入口是「图标 5 + 按 B + 事件字节」，实测命中 7 次 |
| poke `RAM[0x209]/[0x218]` 打偏 | **地址是对的**（YP=2 由 `0x00DA` 设），缺的是按键进 0x0E84 |
| Umino `0x0AB5` 0 命中＝死代码 | **同样不能这么判**，探针从头到尾没按过 A/B |
| 给 Angel/Umino 开 gate 无效 | **有效但需要玩家动作配合**；副作用仍在（`cp M(X),0xF` 那类整字节判断） |

## 未完成

1. **图标 5 的语义**：是「表扬」「喂食」还是别的，没做完映射。
   已知它走 `0x0E90` 时给 `RAM[0x41] += 12`。
2. **`RAM[0x209]` / `RAM[0x218]` 的真实来源**：谁在正常游戏里把它们设起来，
   本次只验证了「poke 之后链条通」，没验证「游戏自己会不会设」。
3. **0x0E9E 段是否真的完全不可达**：静态与动态（0x0737 零命中）都指向不可达，
   但如果 `0x0800` 有我没找到的提前 `ret`，结论要改。建议用 PC 全轨迹确认。
4. **Umino 同款流程**：需要「按 A 选しつけ图标 + B + 敲」的等价探针，本次没跑。

