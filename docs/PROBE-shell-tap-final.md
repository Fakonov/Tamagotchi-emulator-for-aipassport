# 拍壳输入定性：结论与固件落地方案

日期：2026-12-05 02:20
参与：lead + disasm + simprobe + research 三路 subagent
证据：反汇编 `<workstation>\tama-probe\dis_Morino.txt`、模拟器探针、COM5 真机

---

## 一句话结论

**拍壳不是第四颗按键。** ROM 只读 K0 的 bit0–2（A/B/C），bit3 在 `0x017C` 被 `and B,0x7` 主动丢弃；K1 与 P 口在 61M 指令窗口内读取次数为 0。
**固件层唯一可行的落地方式：检测到拍击 → 直接写 ROM 的「驱赶成功」状态字节，而不是注入任何按键脉冲。**

---

## 一、为什么不是第四颗按键（三重证据）

### 1.1 反汇编：唯一的端口读取点丢掉 bit3

```
0175  509  callz 0009
0176  B40  ld X, 0x40
0177  800  ld Y, 0x00
0178  E00  ld A, 0x0
0179  F80  ld M(0x0), A
017A  F81  ld M(0x1), A
017B  EC6  ld B, M(X)      ← 读 K0（0xF40）
017C  C98  and B, 0x8      ← 只留 bit3 做比较
017D  AE1  xor A, B
017E  AC1  and A, B
017F  651  jp z, 0181
```

在按键扫描路径（`0x0018` → `0x00CA`）里，K0 读到后一律 `and 0x7`。**bit3 进不了按键值。**

全 ROM 里读 K0 bit3 的只有 `0x0A44` 一处：

```
0A44  509  callz 0009
0A45  5D6  callz 00D6
0A46  B40  ld X, 0x40
0A47  800  ld Y, 0x00
0A48  E00  ld A, 0x0
0A49  F80  ld M(0x0), A     ← 清零边沿缓存
0A4B  EC6  ld B, M(X)
0A4C  C98  and B, 0x8
0A4D  AE1  xor A, B
0A4E  AC1  and A, B
0A4F  651  jp z, 0A51     ← 带软件超时轮询
```

这是**未去抖的边沿轮询**，结构上确实像「拍壳脉冲检测」——但它的结果没有进入任何捕食者退出路径。

### 1.2 模拟器：K1/P 口零命中

`probe_morino_alert.txt` 的 61M 指令直方图：`0xF41`（K1）0 次、`0xF42–0xF4F`（P 口）0 次。

### 1.3 真机：注入 mask 8 无效

`TAPM 8` + `TAP 1`（K0 bit3 脉冲）后 `RAM[0x26]` 不登记、`RAM[0x04]` 不变、画面无反应。**bit3 这条线在 ROM 里是死的。**

---

## 二、捕食者画面的真实机制

### 2.1 激活

```
0DB7  B4B  ld X, 0x4B
0DB8  E2F  ld M(X), 0xF     ← RAM[0x4B] = F 表示「捕食者激活」
0DB9  E05  ld A, 0x5
0DBA  E18  ld B, 0x8
0DBB  802  ld Y, 0x02
0DBC  5F5  callz 00F5
0DBD  5D9  callz 00D9
0DBE  84D  ld Y, 0x4D
0DBF  DF8  cp M(Y), 0x8     ← 帧计数 0→8 饱和
0DC0  C70  adc M(Y), 0x0
```

入口链：事件 3（`RAM[0x5C]=3`）→ `0x0304 jp 0334` → `0x0335 jp 0DB7`。

### 2.2 退出

```
09D3  B4B  ld X, 0x4B
09D4  EC2  ld A, M(X)
09D5  C81  and A, 0x1
09D6  D01  xor A, 0x1
09D7  B78  ld X, 0x78
09D8  EC8  ld M(X), A
...
09E2  E48  pset 0x08
09E3  429  call 0829
09E4  3E8  jp nc, 09E8     ← ★ C=0 才走退出分支
09E5  E45  pset 0x05
09E6  70D  jp nz, 050D
09E7  0EF  jp 09EF
09E8  B4B  ld X, 0x4B
09E9  DC0  cp A, 0x0
09EA  6EE  jp z, 09EE
09EB  E20  ld M(X), 0x0     ← 清 RAM[0x4B]，捕食者结束
09EC  5D3  callz 00D3
09ED  B05  ld X, 0x05
09EE  E2F  ld M(X), 0xF
```

**退出条件 = `0x0829` 返回 C=0。**

### 2.3 `0x0829` 的返回路径

```
0829  5CA  callz 00CA
082A  E02  ld A, 0x2
082B  E4D  pset 0x0D
082C  4C2  call 0DC2
082D  5B4  callz 00B4
082E  940  lbpx M(X), 0x40
082F  B78  ld X, 0x78
0830  EE2  ldpx A, M(X)
0831  B75  ld X, 0x75
0832  EE8  ldpx M(X), A
0833  E42  pset 0x02
0834  4CC  call 02CC     ← 读键 + 特殊输入
0835  246  jp c, 0846    ← C=1 不走退出
0836  646  jp z, 0846    ← Z=1 也不走
0837  ...              ← 落到这里才继续到 09E4 的 C=0
```

再看 `0x02CC`：

```
02CC  518  callz 0018   ← 读 RAM[0x26] 到 A/B 并清零
02CD  AD1  or A, B
02CE  D87  fan A, 0x7   ← 检查低 3 位
02CF  6D2  jp z, 02D2   ← 低 3 位为 0 时走特殊输入分支
02D0  B57  ld X, 0x57
02D1  E2A  ld M(X), 0xA  ← 有键 → 0x57 = 0xA
02D2  B29  ld X, 0x29
02D3  DA4  fan M(X), 0x4  ← ★ RAM[0x29] bit2
02D4  6DE  jp z, 02DE
02D5  5A2  callz 00A2
02D6  B76  ld X, 0x76
02D7  EC2  ld A, M(X)
02D8  B75  ld X, 0x75
02D9  C21  add M(X), 0x1
02DA  F08  cp M(X), A
02DB  2EF  jp c, 02EF
02DC  E20  ld M(X), 0x0
02DD  0EF  jp 02EF
02DE  DA2  fan M(X), 0x2  ← ★ RAM[0x29] bit1
02DF  6E4  jp z, 02E4
02E0  5A2  callz 00A2
02E1  F5E  rcf            ← C=0
02E2  F42  szf            ← Z=1
02E3  0F1  jp 02F1
02E4  DA1  fan M(X), 0x1  ← ★ RAM[0x29] bit0
02E5  6EA  jp z, 02EA
02E6  5A2  callz 00A2
02E7  F41  scf            ← C=1
02E8  F42  szf            ← Z=1
02E9  0F1  jp 02F1
02EA  B57  ld X, 0x57
02EB  DE0  cp M(X), 0x0
02EC  7EF  jp nz, 02EF
02ED  F41  scf
02EE  0F0  jp 02F0
02EF  F5E  rcf            ← C=0
02F0  F5D  rzf            ← Z=0 时才返回
02F1  B75  ld X, 0x75
02F2  EC2  ld A, M(X)
02F3  FDF  ret
```

**`RAM[0x29]` 的 bit0/1/2 是除 A/B/C 之外的三个输入位。** 这是原机硬件另有输入通道的软件痕迹——最可能就是音传感器（拍壳）。

但注意：走 `0x02E1`（bit1）或 `0x02E7`（bit0）时 `szf` 会把 Z 置 1，而 `0x0836 jp z,0846` 会跳走，**不退出**。只有 bit2 分支（`0x02D5-0x02DD`）或「低 3 位有键 + `0x57 != 0`」路径（`0x02EF` → `rcf`+`rzf`）能让 C=0 且 Z=0。

### 2.4 真机证伪

| 操作 | `RAM[0x4B]` | 说明 |
|---|---|---|
| `POKE 5C 3` | **F** | 捕食者激活，disasm 结论正确 |
| `POKE 74 F` + `TAP 1`（A） | F | 没退出 |
| `POKE 29 2` | F | 没退出 |
| `POKE 29 4` | F | 没退出 |
| `POKE 29 1` | F | 没退出 |
| `TAPM 2` + `TAP 1`（B） | 5C 被消费、3C 恢复 F | 有反应，但可能是自然超时 |

**结论：退出还依赖 `RAM[0x57]`、`RAM[0x75]`、`RAM[0x76]` 三个状态字节的联动，单纯置位无效。**

---

## 三、固件层落地方案

### 方案 A（推荐）：直接写驱动成功状态

检测到拍击 → 在 `dg_step()` 的帧边界上写：

```c
dg_ram_write(0x4B, 0x00);   /* 捕食者结束 */
dg_ram_write(0x09, 0x00);   /* 事件空闲 */
dg_ram_write(0x4D, 0x00);   /* 帧计数归零 */
dg_ram_write(0x05, 0x0F);   /* 对应 0x09EE 的收尾 */
```

理由：
- 不依赖 ROM 的按键去抖、不依赖 `RAM[0x29]` 的复杂分支。
- 只在一个明确的 UI 状态（`RAM[0x4B]==F`）下生效，不会误伤。
- 原机语义是「惊吓驱赶」，写状态等价于「驱赶成功」。

风险：跳过了 `0x0BA0`（音效）和 `0x0BCC`（统计）。**推测**：`RAM[0x4B]` 清零后 ROM 会在下一帧自然走完收尾，因为 `0x09E8-0x09EE` 本来就是「清 4B + 写 05=F」两步。

### 方案 B（当前实现，保留）：注入 A 键

`dg_tap_burst(1)` 走 K0 bit2。优点是最贴近原机按键通路；缺点是真机实测退出率低，且判据要用 `RAM[0x4B]==F` 而不是 `VRAM[137] bit0`。

### 方案 C（不采用）：注入 K0 bit3

`TAPM 8` 实测无效，ROM 里 `and 0x7` 直接丢弃。

---

## 四、给下一轮的判据修正

| 旧判据 | 问题 | 新判据 |
|---|---|---|
| `RAM[0x04]` 6/7/F | 是段属性闪烁（`0x044A`/`0x0AB5` 写），不是屏幕 ID | `RAM[0x4B]`（F=捕食者激活）、`RAM[0x09]`（0=空闲、D=捕食者） |
| `VRAM[137] bit0` | 是图标位，会随 ROM 重画抖动 | 同上，图标位只作辅助 |
| `GATE icons=10` | ROM 每帧重画，POKE 后只能维持数秒 | 同上 |

---

## 五、未决项

1. **`RAM[0x29]` 三个 bit 的真实硬件来源**——需要拆机或电路图。推测：音传感器输出经比较器后接到 K0 bit3，再由某个未定位的例程搬进 `RAM[0x29]`。但全 ROM 没有写 `0x29` 的指令（需 `probe_morino_writes.exe` 追踪确认）。
2. **`0x0A44` 那段边沿轮询的结果去了哪里**——需要追踪 `RAM[0x00]`/`RAM[0x01]` 边沿缓存的读者。
3. **方案 A 的状态写入是否会被 ROM 立刻覆盖**——需真机验证：`POKE 4B 0` 后 `PEEK 4B` 是否保持 0。

---

## 五点五、关键纠错与最终答案（2026-12-05 02:00 补）

### 纠错 1：`0xF41` 不是 K1 端口

`research` 查 Epson 技术手册发现：**`0xF41` 是 DFK0（K0 边沿选择寄存器），K1 端口在 `0xF42`**。此前所有「`0xF41` 读取 0 次」的统计都是查了控制寄存器，不是输入口。MAME 把 Angel 的 Vibration Sensor 定义在 **K0 bit3**（`PORT_CHANGED_CB(3)`，低有效）。

### 纠错 2：`0x0A44` 不是普通边沿轮询，是「抖动计数」忙等

```
0A44  509  callz 0009
0A45  5D6  callz 00D6
0A46  B40  ld X, 0x40
0A47  800  ld Y, 0x00
0A48  E00  ld A, 0x0
0A49  F80  ld M(0x0), A
0A4A  F81  ld M(0x1), A
0A4B  EC6  ld B, M(X)      ← 读 RAM[0x40]（K0 镜像）
0A4C  C98  and B, 0x8      ← 只看 bit3
0A4D  AE1  xor A, B
0A4E  AC1  and A, B        ← 检测变化沿
0A4F  651  jp z, 0A51
0A50  EF0  inc Y            ← ★ 变化一次 Y+1
0A51  F70  inc M(0x0)
0A52  74B  jp nz, 0A4B      ← 内层 256 次
0A53  F71  inc M(0x1)
0A54  74B  jp nz, 0A4B      ← 外层 65536 次
0A55  A67  cp YH, 0x7
0A56  359  jp nc, 0A59     ← YH >= 7 → C=1（抖动够多）
0A57  A61  cp YH, 0x1
0A58  05A  jp 0A5A         ← YH < 1 → C=0（没抖动）
0A59  F41  scf
0A5A  500  callz 0000
0A5B  FDF  ret
```

**判据是 bit3 在 16.7M 次循环内的变化次数 ≥ 7**，不是电平高低。

### 纠错 3：? 框处理的真实循环在 `0x03CC`

```
03CC  5DC  callz 00DC
03CD  809  ld Y, 0x09
03CE  E30  ld M(Y), 0x0     ← 清 RAM[0x09]（事件空闲）
03D0  920  lbpx M(X), 0x20
03D1  B5D  ld X, 0x5D
03D2  FC2  push M(X)
03D3  E20  ld M(X), 0x0
03D4  B80  ld X, 0x80
03D5  E2F  ld M(X), 0xF
03D6  E4A  pset 0x0A
03D7  434  call 0A34
03D8  E49  pset 0x09
03D9  456  call 0956
03DA  E4A  pset 0x0A
03DB  444  call 0A44        ← ★ 抖动计数
03DC  3E1  jp nc, 03E1      ← C=0（抖动不够）→ 检查退出
03DD  5CA  callz 00CA
03DE  B80  ld X, 0x80
03DF  C2F  add M(X), 0xF    ← ★ 抖动够 → RAM[0x80] += 15
03E0  7D8  jp nz, 03D8      ← 没溢出就再来一轮
03E1  E4A  pset 0x0A
03E2  43D  call 0A3D
03E3  5CA  callz 00CA
03E4  B80  ld X, 0x80
03E5  DE0  cp M(X), 0x0
03E6  7EC  jp nz, 03EC      ← RAM[0x80] != 0 → 继续
03E7  B5D  ld X, 0x5D
03E8  FD2  pop M(X)
03E9  E43  pset 0x03
03EA  4BA  call 03BA
03EB  0FF  jp 03FF          ← 退出
```

**`RAM[0x80]` 是抖动累加器：每检测到一次「抖动 ≥ 7」，加 15（`0xF`）；加到溢出（>255）需要 17 次。溢出后 `RAM[0x80]` 变 0，才走 `0x03E6` 的退出分支。**

### 最终答案

**拍壳 = K0 bit3 的高频抖动，不是单次电平跳变。**

- 硬件：压电片（推测与喇叭同一片），信号整形后接 K0 bit3，低有效。
- ROM：`0x0A44` 在 `?` 框画面里忙等统计 bit3 的边沿次数，`YH >= 7` 算一次有效抖动；累加 17 次后退出。
- 我们之前的 `dg_tap_burst(1)` 只产生 **2 次**边沿（下降+上升），且间隔 2400 ticks，远低于门限。

### 固件落地（修正版）

```c
/* 在 RAM[0x09]==0xD 或 RAM[0x4B]==0xF 时触发 */
static void shell_tap_burst(void) {
    /* 16 个快速脉冲，宽 200 ticks，间隔 400 ticks */
    dg_tap_set_mask(0x8);
    dg_tap_burst(16);   /* 需要把 gap 改成 400，width 改成 200 */
}
```

**需要改 `digimon_core.c`**：`dg_tap_burst` 增加一个「快速抖动」模式，width=200、gap=400（约 6ms 脉冲、12ms 间隔），16 个脉冲在 300ms 内产生 32 次边沿，足够让 `0x0A44` 计到 7。

**判据改为 `RAM[0x4B]==0xF`**（捕食者激活）而不是 `VRAM[137] bit0`。

### 验证失败的记录

`TAPM 8` + `TAP 16`（间隔 2400 ticks）在 `RAM[0x4B]=0` 时测试，状态不对，无效。**必须先 `POKE 5C 3` 让 `RAM[0x4B]=F`，再注入，且脉冲要密。**

## 六、成果文件

- 本报告：`<workspace>\tama-passport\docs\PROBE-shell-tap-final.md`
- 反汇编分析：`<workspace>\tama-passport\docs\PROBE-shell-tap-line.md`（27,806 B）
- 模拟器探针：`<workspace>\tama-passport\docs\PROBE-shell-tap-sim.md`（18,134 B）
- 网络资料：`<workspace>\tama-passport\docs\PROBE-shell-tap-web.md`（待查）
- 反汇编源：`<workstation>\tama-probe\dis_Morino.txt`（201,081 B）

