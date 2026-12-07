# 敲击机制第二次审计：从官方说明书倒推 ROM（2026-12-07）

> 对应固件 V1.2.4
> 上一份：`AUDIT-2026-12-06-KNOCK-REACHABILITY.md`（结论已部分作废，见 §1）
> 这一轮换了思路：先查官方说明书与玩家攻略，再回 ROM 对号。

---

## 1. 先认错：上一轮的主结论是错的

| 上一轮写的 | 实际 |
|---|---|
| Angel 的 `0x0A42` 是死代码，60 分钟零命中 | **可达**。入口是「图标 5 + B + 事件字节」，实测跑了 7 次 |
| 给 Angel/Umino 开 gate 无效 | **有效**，但必须配合玩家的按键动作 |
| poke `RAM[0x209]/[0x218]` 打偏了 | 地址是对的（`YP=2` 由 `0x00DA` 设），缺的只是按键 |

**错因一句话：我的探针从头到尾没按过键。** ROM 停在待机，图标永远是 0，
分发器没被触发，自然进不去。把「没跑到」当成了「不存在」——和项目此前在
`PROBE-tap-input.md` 里犯的是同一个错，只不过这次是我犯的。

---

## 2. 官方说明书怎么规定（一手）

来源：万代 1998 官方站存档 `dk.toastednet.org/tamagotch.channel.or.jp/`。

### 2.1 功能名与操作部位

> 「ＨＯＵＳＥの側面を軽く指でトントンとたたくと、てんしっちが反応するヨ！（音反応機能）
> コウモリがてんしっちをじゃましにきたときは、指でたたいて追い払ってあげましょう。」
> —— `tensi/tenhon/tenhon.htm`

**敲侧面，不是敲屏幕。** 英文版说明书写的 "tapping on the screen" 是本地化笔误，
玩家 FAQ 也专门提醒「DO NOT TAP THE SCREEN it will break it」。

### 2.2 场景 A：蝙蝠偷巧克力（不按任何键）

> 「ときどきコウモリがよこどりしにくるので、そのときはてんしっちＨＯＵＳＥ（本体）の
> 側面を軽く指先でたたいて追い払ってあげよう！」
> —— `tensi/tenhow/tenh02/tenh02.htm`

对应 ROM：**图标 6（`0x0C7E`）** 检查 `RAM[0x209]`，事件进行中才走特殊路径。

### 2.3 场景 B：散步走丢（先按键、再敲）

> 「この扉が表示されているときは、てんしっちがおでかけしているサインだよ。
> そんなときは、『ほめる』を選んで実行してから、てんしっちＨＯＵＳＥを
> 軽く指先でたたいて呼んでみてね。」
> —— `tensi/tenhow/tenh05/tenh05.htm`

**第 5 个图标 = ほめる（表扬）**，这与 ROM 的分发表完全对上：
图标号 5 → 表项 `0x070A` → `0x0E84`。

### 2.4 Umino（Ocean）

> 「おひるね中のさかなっちを、白クマがかげからねらっている時は『よびかけ』をしてから、
> さかなっちHOUSE(本体）の側面をかるくたたいて助けてあげてね。」
> —— `umi/umihow/uh05/uh05.htm`

英文官方手册还多一句关键提示：

> 「Tap the screen gently and hopefully you will be able to wake it up.
> **(There will be times when it will wake up right after you call it and before you tap the screen.)**」
> —— mimicthi.com/html/toinst.htm

**这句说明「按键」和「敲击」是两个可以独立满足的条件**，不是必须凑齐——
正好对应 ROM 里 `0x0E8B fan M(Y),0x8` 判 bit3、不满足时走另一条路的分支。

---

## 3. ROM 侧对号：两条入口，同一套采样器

### 3.1 图标 5（ほめる / よびかけ）：`0x0E84`

```
0E84  59A  callz 009A      ; 前置状态检查
0E85  7A0  jp nz, 0E97     ; 事件播放中 → 退出
0E87  809  ld Y, 0x09      ; YP=2 → RAM[0x209]
0E88  DE0  cp M(Y), 0x0
0E89  690  jp z, 0E90      ; 没有事件 → 普通动作（RAM[0x41] += 12）
0E8A  818  ld Y, 0x18      ; → RAM[0x218]
0E8B  DA8  fan M(Y), 0x8   ; ★ 敲击位
0E8D  711  jp nz, 0A11     ; 有敲击 → 进采样
0E8F  01E  jp 0B1E         ; 没有敲击 → 另一条路（"只按键也够"）
```

`0x0A11` 之后：

```
0A11  CF4  or M(Y), 0x4    ; RAM[0x18] |= 4（处理中标志）
0A12  B57  ld X, 0x57
0A13  E25  ld M(X), 0x5    ; 循环 5 次
0A17  442  call 0A42       ; ★ 采样（256 读，约 410 ms）
0A18  322  jp nc, 0A22     ; 失败 → 退出
0A1C  715  jp nz, 0A15     ; 未到 0 → 再采一轮
```

### 3.2 图标 6（喂食/糖果）：`0x0C7E`

```
0C80  callz 00D1
0C81  ld X, 0x09           ; XP=2 → RAM[0x209]
0C82  cp M(X), 0x0
0C83  jp nz, 0C92          ; 事件中 → 走特殊分支
```

**两处都用 `RAM[0x209]` 当「事件进行中」的全局标志。** 这就是本轮实现方案的基础。

### 3.3 采样判据（实测，Morino 与 Angel 同构）

| 上升沿数 | YH | 结果 |
|---|---|---|
| 0 | 0 | **通过** |
| 16–111 | 1–6 | **失败** |
| 112+ | 7+ | **通过** |

「零边沿也通过」意味着**传感器悬空时玩法会被静默跳过**——这就是为什么固件
必须真的往这一位灌翻转，而不能让它保持一个电平。

### 3.4 已确认走不通的两条

- **`0x0E9E`（含两处 `call 0A42`）不可达**：唯一入口 `0x0740` 要先过 `0x0737 jp nc,073C`，
  而 `0x0800` 的出口恒为 `C=1`。动态验证 `0x0737` 0 命中。
- **开机按 A 那条（`0x023C`→`0x024F`→`0x0253`）是工厂自检**：`0x025A` 会用 `0xFF`
  重填整片 RAM，跑完直接卡死（实测 `pc=0x0024`）。不是游戏功能。

---

## 4. 实现方案：事件门控（V1.2.4）

上一轮把 gate 收回 Morino，是因为「开着没用还有副作用」。现在证明它有用，
但**不能无条件开**——Angel 有 5 处 `cp M(X),0xF` 用整字节判「有没有按键」，
bit3 一直在翻会让这些判断永远为真。

V1.2.4 的做法：

```c
s_knock_gate = (idx == 3 || idx == 4 || idx == 6) ? 1 : 0;   /* 三台都开 */
s_knock_gate_model = idx;

/* 注入前多一道门：Angel / Umino 只在事件进行中才灌翻转 */
const bool ev_live = (dg_ram(0x209) != 0);
if (s_knock_gate && (s_knock_gate_model == 4 || ev_live)) { ... }
```

- **Morino**：保持原样（`s_knock_gate_model == 4` 直接放行），不破坏已验证的 15 轮。
- **Angel / Umino**：`RAM[0x209] != 0` 时才注入。平时这条线一动不动，
  `cp M(X),0xF` 那类判断不受影响。
- 副作用面从「一直存在」缩到「只在事件窗口内存在」，而事件窗口内本来就应该有信号。

---

## 5. 待验证

| # | 项 | 怎么验 |
|---|---|---|
| 1 | Angel 散步事件：门出现 → 按 A 到第 5 格 → B → 敲 | 真机等门，或探针 poke `RAM[0x209]` 模拟 |
| 2 | Angel 蝙蝠事件：喂糖果时随机出现 → 直接敲 | 真机反复喂糖（攻略说约 10–20 次一次） |
| 3 | Umino 北极熊：按 A 到第 5 格 → B → 敲 | 真机等（约每小时一次，白天小睡时） |
| 4 | `RAM[0x209]` 在 Angel 上的语义是否与 Morino 相同 | 事件发生时读它，看是否非零 |

---

## 6. 来源

- 万代 1998 官方站（存档镜像）：
  [本体介绍](https://dk.toastednet.org/tamagotch.channel.or.jp/tensi/tenhon/tenhon.htm) ·
  [食事（蝙蝠）](https://dk.toastednet.org/tamagotch.channel.or.jp/tensi/tenhow/tenh02/tenh02.htm) ·
  [ほめる（散步）](https://dk.toastednet.org/tamagotch.channel.or.jp/tensi/tenhow/tenh05/tenh05.htm) ·
  [海っち よびかけ](https://dk.toastednet.org/tamagotch.channel.or.jp/umi/umihow/uh05/uh05.htm)
- 英文官方手册转录：[Tamagotchi Ocean Instruction Manual](https://mimitchi.com/html/toinst.htm)
- MAME 驱动（硬件接线）：[hh_e0c6200.cpp](https://raw.githubusercontent.com/mamedev/mame/master/src/mame/handheld/hh_e0c6200.cpp)
- 主控型号：[TamaLIB README](https://github.com/jcrona/tamalib/blob/master/README.md)（Angel/Ocean 为 E0C6S48）

---

## 7. 工具

`<workspace>\tama-passport\tools\probe\`

| 文件 | 用途 |
|---|---|
| `probe_pc.c/.exe` | 通用 PC 命中计数 |
| `probe_script.c/.exe` | 脚本驱动：按键 / 敲击 / poke / RAM 差分 |
| `probe_watch.c/.exe` | 内存写监视（变化时打印 PC） |
| `probe_hist.c/.exe` | PC 热点直方图 |
| `probe_boot_hold.c/.exe` | 开机按住某键的流程 |
| `log2bin.py` | SAVEOUT 日志转存档 |
| `probe_icons.c/.exe` | 图标循环 + 事件分发（rom-static 提供） |

