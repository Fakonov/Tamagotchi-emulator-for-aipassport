# 敲击通道可达性审计（Angel / Umino / Morino）

> 2026-12-06 23:5x · 对应固件 V1.2.3（V1.2.2 的 gate 扩三台已撤回）
> 上一轮交接单：`HANDOFF-2026-12-06-KNOCK-3MODELS.md`
> 这一轮只做一件事：**证明 ROM 到底读不读 K0 bit3**。

---

## 0. 一句话结论

**V1.2.2 把敲击 gate 从 Morino 扩到 Angel / Umino 是无效改动。**

- Angel 的采样器 `0x0A42` 和它的 4 个调用点在 **60 分钟 ROM 时间**里命中 **0 次**；
- Umino 的上游判断 `0x0A61 jp nz,0AA9` 执行了 **21 943 次**，**一次都没跳进去**；
- 三台的 K0 输入中断处理函数都用 `and B,0x7` 把 bit3 **主动丢掉**，所以这一位也不走中断；
- 结论：**只有 Morino 真的在运行时读 K0 bit3。** 给 Angel / Umino 开 gate 不但没用，还会干扰它们「没有按键按下」的判断。

V1.2.3 已把 gate 收回 Morino 一台。

---

## 1. 三条独立证据

### 1.1 静态：bit3 的消费者只有一个，而且都在调用不到的路径上

三份 ROM 里读 `0x0F40` 的地方，逐一过了一遍：

| 机型 | 读 `0x0F40` 的点 | 谁看 bit3 |
|---|---|---|
| **Angel** | `0x0177` ISR、`0x0744`、`0x0763`、`0x090F`、`0x0A44`、`0x0B49`、`0x0B66`、`0x0CC8`、`0x0F8C`、`0x0FA1` | **只有 `0x0A44`（即 `0x0A42` 采样器内）** |
| **Umino** | `0x0122`、`0x0179`、`0x039B`、`0x0658`、`0x0AB4`、`0x0DAA`、`0x0DEF` | **只有 `0x0AB5`** |
| **Morino** | `0x0179` ISR、`0x073F`、`0x0781`、`0x092F`、`0x0A46`、`0x0B56`、`0x0B73`、`0x0F0B`、`0x0F80`、`0x0FB0` | **只有 `0x0A49`（即 `0x0A44` 采样器内）** |

采样器本身没问题，问题在**谁能走到它**。

Angel `0x0A42` 的 4 个调用点：

```
0x0253  call 0A42     在 0x024F-0x0255 的等待循环里
0x0A17  call 0A42     只从 0x0E8D jp nz,0A11 进来，而 0x0E84 整段不可达
0x0EBE  call 0A42     散步事件，函数入口 0x0E9E
0x0EC3  call 0A42     同上，第二次采样
```

`0x0E84` / `0x0E9E` 在动态里都是 0 命中（见 §1.2）。

### 1.2 动态：主机核心跑 60 分钟 ROM 时间，一个都没跑到

用项目 core 原样编译的探针（`<workspace>\tama-passport\tools\probe\probe_pc.exe`），
载入从真机导出的存档，8 倍时钟推进：

```
=== ANGEL 10 min ===
steps=6492944  rom_ms=600000
  PC 0A17 hits=0
  PC 0A42 hits=0
  PC 0A53 hits=0
  PC 0EBE hits=0
  PC 0EC3 hits=0
  PC 0E9E hits=0
```

拉到 **60 分钟**同样全 0（`ang_obs_3600.txt`）。

再试强制：按 ROM 自己的入口条件 poke `RAM[0x209]=1`、`RAM[0x218] |= 8`、`RAM[0x57]=5`，
`0x0E84` / `0x0A17` / `0x0A42` 依然 **0 命中**。说明这不是「尚未等到事件」，是**入口本身不可达**。

Umino：

```
=== UMINO 10 min ===
  PC 0AA9 hits=0      <- 敲击例程入口
  PC 0AB4 hits=0
  PC 0AB5 hits=0      <- and A,0x8
  PC 0ABA hits=0      <- RAM[0xC7] += 1
  PC 0A61 hits=21943  <- jp nz,0AA9，执行了两万多次
  PC 0A5F hits=21943
```

`0x0A61` 反复执行却从不跳 —— 条件始终不成立。北极熊事件的入口同样没打开。

### 1.3 中断：三台的 ISR 都主动丢掉 bit3

MAME 把 Angel 的 K0 bit3 接成了 `Vibration Sensor`：

```c
static INPUT_PORTS_START( tamaang )
	PORT_INCLUDE( tama )
	PORT_MODIFY("K0")
	PORT_BIT( 0x08, IP_ACTIVE_LOW, IPT_BUTTON4 ) PORT_CHANGED_CB(3) PORT_NAME("Vibration Sensor")
```

(`src/mame/handheld/hh_e0c6200.cpp`)

但「MAME 把线接出来了」不等于「ROM 用这条线」。看 ANGEL 的 K0 中断处理函数：

```
0177  B40  ld X, 0x40      ; K0
0178  EC6  ld B, M(X)
0179  D1F  xor B, 0xF       ; 低有效取反
017A  C97  and B, 0x7       ; ← bit3 在这里被丢掉
```

Umino 的 ISR（`0x0DF1`）是 `xor A,0xF; and A,0x7`，Morino（`0x017C`）是 `and B,0x7`。
**三台一模一样：K0 中断只传三颗键，bit3 不进 RAM[0x26]。**

所以敲击这一位**不可能**通过输入中断进入游戏逻辑。

另外做了个对照实验：用 `dg_set_button(8,1/0)` 制造真实引脚边沿，K0 中断 ISR（`0x016B/0x0170/0x0178`）跑了 **292 次**——
中断通路本身是通的，但 `RAM[0x26]` 始终是 0，因为 ISR 把 bit3 掩掉了。

---

## 2. 顺带查清：`dg_knock_jitter` 根本不产生中断

这条与上面的结论独立，但对以后有影响。

core 里 bit3 的注入有两套路径，行为完全不同：

| 路径 | 实现位置 | 会不会置 IK0 |
|---|---|---|
| `dg_set_button(8, n)` | `dg_pin_handler()` → `IK0 |= IO_IK0` | **会** |
| `dg_knock_jitter(mode)` | `dg_io_get()` 的 `case 0xF40` 里合成读值 | **不会** |

`dg_knock_jitter` 只改「读回来什么」，不经过引脚处理函数。对 Morino 够用，因为 Morino 的事件 3
是由它自己的调度器拉起来的，采样器在 `0x03CC` 里**轮询**读端口。但对任何依赖中断的路径都不够。

这不是本次的 bug，是模型简化，记在这里免得下次又当成「已经接好了」。

---

## 3. 副作用的实证：bit3 一直在翻会污染「无按键」判断

Angel 有 5 处用整字节判断「现在有没有按键」：

```
0x0745  cp M(X), 0xF ; jp z, 0750     ; K0 == 0xF 才算「没人按键」
0x0910  cp M(X), 0x0 ; jp z, 0919
0x0CC9  cp M(X), 0x0 ; jp z, 0CD3
0x0FA2  cp M(X), 0x0 ; jp z, 0FA9
0x0F8D  add M(X), 0xC ; jp c, 0F94
```

mode 1（每 3 读翻）和 mode 2（每读翻）会让 K0 **永远不等于 0xF**，
于是 `0x0745` 那条「没有输入就跳过」的分支永远不成立。这是真实的回归面：
**给 Angel 开 gate，等于让它的按键判空逻辑一直认为「有键按着」。**

---

## 4. 决策

| 项 | 处理 |
|---|---|
| Angel gate | **关闭**（`idx == 4` 才开） |
| Umino gate | **关闭** |
| Morino gate | 保留，波形 mode 1 / mode 2 不变 |
| 分机型波形变量 | 保留（`s_knock_knock_mode` / `s_knock_idle_mode`），以后要开只需改 gate |
| 代码注释 | 已写入不可达证据与副作用，避免下一轮重开 |

版本 V1.2.3（`dist/tama-passport1.2.3.bin`，909,088 B，
SHA256 `11E17E2138006AD9E77A399B5CE16740DFA8C2629D67A7C6158E80454F8E1004`，
已刷 COM5）。V1.2.2 的「三机型 gate」判定为无效改动并撤回。

真机复核：

```
slot 3 ANGEL   gate=0
slot 6 UMINO   gate=0
slot 4 MORINO  gate=1
```

---

## 5. 复现命令

```powershell
cd <workspace>\tama-passport\tools\probe
# 项目 core 原样编译的通用 PC 命中探针
$core = "<workspace>\tama-passport\firmware\tama-passport\main\core"
gcc -O2 -std=c99 -I $core -o probe_pc.exe probe_pc.c $core\digimon_core.c

# 存档从真机导出（SAVEOUT → 日志 → log2bin.py）
python log2bin.py angel-save.log angel_save.bin

# Angel：60 分钟 ROM 时间，8 倍时钟
probe_pc.exe TamagotchiAngel.bin angel_save.bin 3600 0A17,0A42,0EBE,0EC3,0E9E,0E84 8 "ram:9,26,27,57"

# Umino
probe_pc.exe TamagotchiUmino.bin umino_save.bin 600 0AA9,0AB4,0AB5,0A61 8 "ram:3E,C7"
```

工具位置：`<workspace>\tama-passport\tools\probe\`
（`probe_pc.c/.exe`、`log2bin.py`、`probe_tap_irq.c/.exe`、`probe_knock_ang.c/.exe`，
外加两份导出的存档和原始运行日志 `ang_obs_3600.txt`）。

---

## 6. 遗留问题

| # | 问题 | 说明 |
|---|---|---|
| 1 | 官方说明书确有「音反応機能」 | 但这份 ROM（`87bcb59f`，与 MAME tamaang 一致）里没有活的消费者。可能是日本版/海外版差异，也可能该功能由别的机制实现，尚未找到 |
| 2 | 要证明「真机能做到」需要实机 | 目前只有 ROM 层面证据；拿真机敲外壳、看蝙蝠事件是否退场，是最直接的判据 |
| 3 | 将来若要重开 | 先解决 §2 的中断问题，再谈 gate；光开 gate 不会有任何效果 |

