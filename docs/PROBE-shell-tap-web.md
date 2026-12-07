# MORINO「拍壳」硬件考古报告（外部资料检索版）

- 日期：2026-12-05
- 范围：森で発見!!たまごっち（MORINO，1998-02，Epson E0C6200 核）的敲壳/拍壳输入在原机硬件上的实现
- 方法：中/日/英/法/德多语种检索 + Epson 官方数据手册/技术手册查证 + MAME/TamaLIB 源码核对 + 与本项目 ROM 取证结论交叉比对
- 可信度标注：**【有来源】**＝有可点击出处；**【推测】**＝由已知事实推出但无一手证据；**【未找到】**＝检索无果，不做脑补

---

## 1. 结论摘要（3 句）

1. **拍壳在原机上是一条独立于 A/B/C 的传感器输入，不是"复用某颗按键"的营销说法**——说明书把动作拆成"先按 A，再敲侧面"两步，同代 Ocean 更明确要求"先按呼叫键再敲"，若敲＝按键，这两步会退化成"连按两次同键"，官方没必要这么写。
2. **但它不可能绕过 K 口**：E0C6S48 的输入只有 K00–K03 与 K10–K13 两组 8 位（F40H/F42H），没有 A/D、没有比较器，所以传感器无论是什么器件，最终都必须整形后落在这 8 位中的某一位上。
3. **具体接哪一位：一手证据未找到。** 目前最强的三条线索互相冲突又互相咬合——MAME 把 Angel 的振动传感器定义在 **K0 bit3**；Mothra/Genjintch 引擎在 **0xF41 bit3** 上做边沿配置（而 Epson 手册确认 0xF41H 是 **DFK0 边沿选择寄存器**，不是 K1！）；本项目实测 Angel/Morino 的 ROM 读 K0 后 `and 0x7` 把 bit3 丢掉。**这三条指向同一个待验证假设：传感器在 K0 bit3，ROM 通过中断标志 F04H 而不是端口读取来感知敲击。**

---

## 2. Q1 硬件层：器件与引脚

### 2.1 MCU 与端口资源【有来源】

| 项目 | 事实 | 出处 |
|---|---|---|
| 机型 MCU | Angel（1997）、Ocean（海で発見）、Morino（森で発見）、Mothra、Tamaotch、Genjintch 全部是 **E0C6S48**，32.768 kHz + 1 MHz | TamaLIB README：https://github.com/jcrona/tamalib |
| 输入口 | **Input port 8 bit：K00–K03 + K10–K13**，上拉电阻由 mask option 决定 | E0C6S48 技术手册：https://download.epson-europe.com/pub/electronics-de/asmic/4bit/62family/technicalmanual/tm_6s48.pdf |
| 寄存器地址 | K00–K03 / K10–K13 = **F40H / F42H（只读）**；DFK00–DFK03 = **F41H（读写，边沿极性选择）**；EIK00–EIK03/EIK10–EIK13 = **F14H/F15H**；中断标志 = **F04H/F05H** | 同上（手册 I/O 表，p. 约 3467–3590 行文本区） |
| I/O 口 | P00–P03 / P10–P13 / P20–P23 / P30–P33，双向 | 同上 |
| 外部中断 | 只有 **2 路输入端口中断**（K0 一组、K1 一组），无独立 INT 引脚、无模拟前端 | E0C6S46 数据手册（同族）：https://download.epson-europe.com/pub/electronics-de/asmic/4bit/62family/datasheet/ds_6s46.pdf |
| 模拟部分 | 只有 SVD（电源电压检测）与 sound generator；**无 A/D、无比较器** | 同上 |

**直接推论（硬约束）**：任何"音传感器/振动传感器"都必须被外部电路整形成数字电平，接到 K0 或 K1 的某一位，或者干脆用压电片直接驱动高阻输入。这颗 MCU 没有任何办法直接采模拟波形。

### 2.2 器件类型【有来源，但均为二手】

- 日文百科：「本体には『てんしっちのたまごっち』と同じように本体を叩くと反応する機能（**音センサー**）が搭載されており、天敵に襲われている際に？ボックスのアイコンを選び、本体を叩いて追い払う必要がある」——https://dic.pixiv.net/a/%E6%A3%AE%E3%81%A7%E7%99%BA%E8%A6%8B%21%21%E3%81%9F%E3%81%BE%E3%81%94%E3%81%A3%E3%81%A1
- 德文 Fandom：Angel 有 **Druck- & Geräuschsensor**（压力传感器 + 声音传感器），轻敲时压力传感器响应、大声时声音传感器响应——https://tamagotchi.fandom.com/de/wiki/Tamagotchi_Angel
- 英文 Fandom：Angel 是首个带 **vibration sensor**（可来自运动或声音）的机型，敲屏幕、敲壳侧面、或近距离大声都能触发——https://tamagotchi.fandom.com/wiki/Tamagotchi_Angel
- 日文攻略站（SEO 站，**低可信**）：「**音センサー（振動圧電素子）**」「内部の圧電素子がシェルへの打撃振動を拾う」——https://awards.finance-monthly.com/geopro/4239480/
- 另一家 SEO 站（**低可信，且与官方说法冲突**）：「圧電振動センサーであるため、大声を出しても空気の振動だけでは反応せず、本体へ物理的な衝撃を与えることで初めてトリガーされます」——https://search.minakoe.jp/rsss/rsss.asp?sd=2026/10/07&uid=5957&qry=%A4%E4%A4%DE
- 拆机者一手观察（tamatalk，页面 403 无法直读，仅搜索摘要）：「**has anyone actually found what in an angel senses the tapping? I don't see anything that looks like a motion sensor, except maybe the speaker, but that's the speaker.**」——https://www.tamatalk.com/threads/angelgotchi-emergency-room.195024/
- 玩具医院（403，仅摘要）：Angel 维修记录反复出现「**圧電素子**が綺麗に剥がれていますね」「この圧電素子は本体が剥き出しだと震えるだけで音量がとても小さいです」——指发声用压电片——http://www.takishita.jp/toy_hospital/tamagotch_archive/tamagotch-26

**【推测】**：器件是**压电片/压电膜**，且很可能与发声用压电片是同一片或紧贴同一位置（拆机者"除了喇叭看不到别的传感器"的观察支持这点；压电片天然同时是压力传感器和声音传感器，正好解释"敲壳"与"喊叫"都能触发）。**没有找到任何带型号、带丝印、带接线照片的一手拆机资料，此结论标为推测。**

### 2.3 接线引脚

**【未找到】**：没有找到 MORINO 或 Angel 的原理图、飞线图、示波器实测记录、维修手册。所有二手资料都停在"机壳里有个传感器"这一层，没有到"接到第几脚"。

---

## 3. Q2 固件层：同族机型怎么接

### 3.1 家族硬件同源【有来源】

Angel / Ocean / Morino / Mothra / Tamaotch / Genjintch 共用 E0C6S48（TamaLIB README，见上）。MAME 驱动里 Angel 的 PCB 标注为 **TAL-1 / 00-83520-001，E0C6S48**，且 Mothra 直接复用同一 machine 定义——https://adb.arcadeitalia.net/download_file.php?tipo=sourcefile&codice=digimonv3&emulator=1034&oper=download

### 3.2 MAME 的定义：K0 bit3 = 振动传感器【有来源】

MAME `hh_e0c6200.cpp` 原文：

```cpp
PORT_START("K0")
PORT_BIT( 0x01, IP_ACTIVE_LOW, IPT_BUTTON1 )   // A
PORT_BIT( 0x02, IP_ACTIVE_LOW, IPT_BUTTON2 )   // B
PORT_BIT( 0x04, IP_ACTIVE_LOW, IPT_BUTTON3 )   // C
PORT_BIT( 0x08, IP_ACTIVE_LOW, IPT_UNUSED )    // 初代：未用

// Angel (tamaang)
PORT_MODIFY("K0")
PORT_BIT( 0x08, IP_ACTIVE_LOW, IPT_BUTTON4 )
PORT_CHANGED_CB(3)
PORT_NAME("Vibration Sensor")
```

即：**MAME 认为 Angel 的振动传感器就是初代空着的那一位——K0 bit3，低有效，且用 changed 回调触发（边沿语义）。**

### 3.3 但 ROM 侧对不上【有来源：本项目取证】

- `<workspace>\tama-passport\docs\PROBE-tap-input.md`：Angel 与 Morino 的 ROM 在唯一高频读点都是 `ld B,M(X)` 读 K0 → `xor B,0xF` → **`and B,0x7`**，bit3 被丢弃；注入 K0 bit3 低电平 30,000,000 条指令，RAM(768B)/VRAM(169B) 哈希与基线完全一致。
- 同一文档记录 Mothra/Genjintch 在 `0x0704/0x0708` 读 K0/K1、`and B,0x8` 只留 bit3、连续 4 次相同才写 `RAM[0x14]`，而 `RAM[0x14]` 全 ROM 无消费者。

### 3.4 关键纠错：0xF41H 不是 K1，是 DFK0【有来源，本报告新增】

E0C6S48 技术手册的 I/O 表明确写着：

- `K00–K03, K10–K13 (F40H, F42H, R)`
- `DFK00–DFK03 (F41H, R/W)` —— **输入关系寄存器，决定该位是下降沿还是上升沿触发中断**
- `EIK00–EIK03, EIK10–EIK13 (F14H, F15H, R/W)`

手册原文（第 5190–5191 行）：「When DFK0x is set to "1", the **falling edge** of the input becomes an interrupt generating condition, the **rising edge** when set to "0".」

**这意味着**：社区/本项目此前流传的「MOTHRA 和 GENJINTCH 读 K1 bit3（0xF41 bit3）」这句话，地址和端口名至少有一个是错的——0xF41H 是 **K0 那组的边沿选择寄存器**，不是 K1 端口。如果那两台机器实际动的是 0xF41H，那么它们操作的传感器在 **K0 bit3**，与 MAME 对 Angel 的定义**完全一致**。

**【推测】**：Mothra/Genjintch 那段代码的真实语义是「把 K0 bit3 设成某个边沿触发、清中断标志、把事件记进 RAM[0x14]」，即**传感器走 K0 bit3 + 输入端口中断**这条路。Mothra 本身没有运动传感器（西语资料明确写「No posee el sensor de movimiento」——https://mascotasvirtualesdebabyblue.blogspot.com/2019/08/tamagotchi-mothra.html），所以 RAM[0x14] 在那台机器上是死信箱——这正好解释了"写了没人读"的现象。

### 3.5 由此得到的最重要假设【推测，但可验证】

> **MORINO 的拍壳信号 = K0 bit3，进 CPU 的路径不是"轮询端口"，而是"输入端口中断"：传感器脉冲 → K0 bit3 电平跳变 → 按 DFK0 bit3 设定的边沿置位 IK0（F04H bit0）→ ROM 查询/响应中断标志。**

这条假设能同时解释三件事：
1. 为什么 ROM 里读 K0 的地方都 `and 0x7`（按钮路径当然只要三位）；
2. 为什么 MAME 把传感器放在 bit3；
3. 为什么之前"注入 K0 bit3 无效"——**只改了端口电平，没有让中断标志 IK0 按 ROM 期望的边沿置位，也没有确认 ROM 到底读不读 F04H。**

---

## 4. Q3 说明书/攻略层：到底怎么敲

### 4.1 中文扫描说明书（最关键的一手文本）【有来源】

小红书上的官方中文说明书扫描 + 翻译：

> 「箱子：**敌人来袭！虫っち求救！先A，再轻敲设备侧面，敌人逃跑！别用力敲！** 急救：没赶走敌人，虫っち受伤！」

出处：https://www.xiaohongshu.com/discovery/item/681b1567000000002202c711 （原帖为说明书扫描图，正文含逐条翻译）

同站另有日文原版说明书扫描：https://www.xiaohongshu.com/discovery/item/6935137c000000001e0211d4 （OCR 质量差，仅能辨认「A押」「本体」「逃」等字样，不能作为逐字引用）

**三个可直接用于移植的事实**：
1. 动作是**两段式**：先按 A（选中 ? 箱），再敲；
2. 敲的位置是**设备侧面（側面）**，不是屏幕正中；
3. 有**力度上限**：「别用力敲」——说明传感器量程窄，重击会饱和/误判，反过来也说明它不是简单开关（开关不怕你用力）。

### 4.2 日文/法文/英文资料【有来源】

| 来源 | 关键描述 |
|---|---|
| pixiv 百科（森） | 与天使っち同样搭载音センサー；天敌来袭时**选 ? 框**，再敲本体驱赶 | 
| 法文指南（Morino） | 选 ? 框后屏幕显示捕食者；**「Tapotez le côté de la coque」**（敲壳侧面）；**约 2 分钟**内没反应攻击成功，虫会受伤拄拐——https://boutique-tamagotchis.fr/guide-tamagotchi-morino/ |
| 法文指南（Angel） | 「Capteur : il réagit aux tapotements sur la coque, aux secousses et aux bruits forts」——https://boutique-tamagotchis.fr/guide-tamagotchi-angel/ |
| 法文指南（Ocean） | 「Capteur : il réagit aux tapotements et aux bruits forts, pour chasser les prédateurs」——https://boutique-tamagotchis.fr/guide-tamagotchi-ocean/ |
| 英文 Fandom（Morino） | 「After selecting the "? Icon" box, the user must **tap the shell or screen** to drive the predator away. Failing to respond adequately or **too late** will result in the Morino being attacked.」——https://tamagotchi.fandom.com/wiki/Mori_de_Hakken!_Tamagotchi |
| 英文攻略（Angel） | 「Sensor: it reacts to tapping the shell, shaking it and loud noises.」——https://buy-tamagotchis.com/tamagotchi-angel-guide/ |
| tamatalk 攻略 | 「Motion & Sound Sensors ... reacts when it senses taps on the case ... or when being shaken ... also reacts to loud noises」——https://www.tamatalk.com/threads/tamagotchi-angel-guide-version-1.180924/ |
| t-machine（日） | Angel：「おやつを横取りにくるコウモリを、**側面を軽く叩く**ことで追い払う」；Ocean：「**一旦呼びかけボタンを押してから叩く**仕様」「普段の何もない時でもセンサーが反応する現象を改善」——https://t-machine.jp/106377/ |
| 日亚/二手商 | 「何気にタッチセンサーがついており、**左右のウィングを叩く**と悪魔が逃げる」——https://www.sara-net.jp/?p=935471 |

### 4.3 逐条回答提问

- **敲哪？** 侧面/外壳（中文、法文、日文一致）；英文资料多写"shell or screen"——**【推测】**因为压电片贴在屏后方，敲屏和敲壳都会传导到同一片，所以两种说法都成立。
- **敲几下？** **【未找到】**官方数量要求。所有资料都是"敲一下/敲到有反应为止"。
- **多快？** **【未找到】**官方节奏要求。
- **力度？** 只有中文说明书一句「**别用力敲**」。反向证据：SEO 站说"轻敲"。
- **时限？** 中文/日文说明书**没写秒数**；法文指南写捕食者动画持续约 **2 分钟**（二手）；英文 Fandom 只说"too late"。**【未找到】**"按 A 后必须 X 秒内敲"这类硬性时限。
- **"先 A 再敲"的完整上下文**：见 4.1，属于「箱子」条目下的完整操作句，后接「急救：没赶走敌人，虫っち受伤！」——即失败分支是受伤，不是死亡。

---

## 5. Q4 社区改机层

| 项目 | 是否处理传感器 | 依据 |
|---|---|---|
| **MAME**（`hh_e0c6200.cpp`，hap，thanks digshadow/Segher/azya） | 处理了，映射为 **K0 bit3 + IPT_BUTTON4 + PORT_CHANGED_CB(3)**，名字 "Vibration Sensor"；仅用于 Angel machine（tamaang） | 驱动源码，见 3.2 |
| **TamaLIB**（jcrona，最主流的 E0C6S46/48 模拟库） | **不处理**。`hal.h` 里只有 malloc/free/halt/log/sleep/screen/sound/handler，按键由上层 `tamalib_set_button()` 传三颗键，没有传感器抽象 | https://raw.githubusercontent.com/jcrona/tamalib/master/hal.h |
| TamaTool / MCUGotchi / ArduinoGotchi / Pygotchi / Tamaputer（TamaLIB 各移植） | 同样只有三键 | TamaLIB README 的移植列表 |
| GitHub 上的 Morino/Angel 专用复刻 | **【未找到】**。`api.github.com` 搜 `morino+tamagotchi` 命中 0，`tamagotchi+angel+e0c6` 命中 0 | GitHub Search API |
| "传感器在 ROM 里是哪个寄存器位"的公开讨论 | **【未找到】**。除 MAME 那一行代码外，没有任何人公开分析过 Angel/Ocean/Morino 的传感器寄存器语义 | 多轮检索 |

**结论**：**没有任何现成的复刻项目解决过这个问题**——我们要做的判定在原机逆向圈里属于空白。

---

## 6. Q5 关键判定

### 6.1 是不是"第四输入"？

**是，但不是"第四根独立的 K 位"那么简单——这是本报告最需要说清的一点。**

- 【有来源】动作层面独立：说明书两段式（先 A 再敲）、Ocean 的"先按呼叫键再敲"、Angel 的"随时可敲导致误触发"，都说明"敲"和"A/B/C"是两个不同的输入事件。
- 【有来源】电气层面不可能独立于 K 口：E0C6S48 只有 K0/K1 两组输入。
- 【推测】最可能的落点：**K0 bit3**（MAME 的 Angel 定义 + 初代该位空置 + 0xF41H=DFK0 的边沿寄存器语义三者吻合）。

### 6.2 电气形式

- 【推测】压电片受机械冲击 → 电压尖峰 → （可能经三极管/施密特整形）→ **K0 bit3 上的低有效数字脉冲**，宽度毫秒级。
- 【推测】边沿语义由 **DFK0 bit3（F41H）** 配置：置 1 = 下降沿触发，清 0 = 上升沿触发。
- 【推测】CPU 侧通过 **IK0 中断标志（F04H bit0）** 或 **EIK0（F14H）使能** 感知，而不是轮询端口。
- 【有来源】K 口有 mask option 上拉，所以"低有效"是默认极性。

### 6.3 如果 ROM 真的只读 K0[2:0]，那它靠什么区分"敲"和"按键"？

三种可能，按可信度排序：

1. **【推测，最可能】ROM 根本不通过端口区分**——它读的是**中断标志 F04H**，敲击 = K0 bit3 的边沿事件，按键 = K0[2:0] 的电平。两条路径完全分开，所以 `and 0x7` 的端口读法里当然看不到敲击。
2. **【推测】**传感器与某颗按键共线，ROM 靠脉宽区分（按键是长按，敲击是 <10 ms 的窄脉冲）。但本项目已做"一次长按 vs 8×500 指令脉冲"的对照，VRAM 完全一致，此路证据偏弱。
3. **【推测】**传感器接在 K1，ROM 用 EIK1 中断（F15H）+ 标志 F05H，静态扫描没抓到间接寻址。本项目动态跑 61M 指令 K1 读=0、IK0=0，但**没有单独验证 EIK1 与 F05H**。

---

## 7. 对我们移植的可执行建议

### 7.1 先做一次 5 分钟的静态复核（最高优先级）

在改任何固件之前，先把这三个寄存器在 Morino ROM 里的**写入点**找出来：

| 地址 | 名称 | 要找什么 |
|---|---|---|
| `0xF41H` | DFK0（边沿选择） | 是否写 bit3？写 1 还是 0？（决定我们该给下降沿还是上升沿） |
| `0xF14H` | EIK0（中断使能） | 是否置 bit3？ |
| `0xF04H` | IK0（中断标志） | 是否有读点？（有读点＝ROM 用标志轮询，假设 1 成立） |
| `0xF15H` / `0xF05H` | EIK1 / IK1 | 排除 K1 路线 |

本项目现有静态扫描只统计了"K0/K1/P 的读点"，**没有覆盖 DFK/EIK/IK 这些控制与标志寄存器**，所以"ROM 不读 K1"这个结论目前**不能排除中断路线**。这是当前最大的取证缺口。

### 7.2 注入方案（按优先级）

**方案 A（首选）：K0 bit3 + 中断标志**

```
tap():
  1) 按 ROM 写进 DFK0 的极性，选边沿：
     - 若 DFK0 bit3 = 1 → 制造下降沿：先置高 ≥1 个主循环，再拉低
     - 若 DFK0 bit3 = 0 → 制造上升沿：先拉低，再置高
  2) 拉低后保持 W 条指令（建议 300–600，≈9–18 ms 模拟时间），再回高
  3) 关键：在电平翻转的同一拍，按 dg_pin_handler 的逻辑置 IK0 |= 1（若 EIK0 bit3 已使能）
  4) 间隔 G ≥ 2400 条指令（≈72 ms）后再来第二次；一次敲击发 1–3 个脉冲
```

- 端口：**K0 bit3**（不是 K1，也不是 A/B/C 所在的 bit0-2）
- 波形：**低有效、窄脉冲、边沿触发**，不要长按（长按会被当成"电平一直低"，反而错过边沿）
- 若方案 A 无效，再试：把 IK0 直接置位但不动端口（纯标志注入），用于区分"ROM 读标志"与"ROM 读端口"

**方案 B（备选）：K0 bit0/1/2 短脉冲**

- 若静态复核发现 ROM 确实只走端口、且对 bit3 无任何读/标志操作，则传感器必然与某颗键共线。
- 此时注入的不是"按键"，而是"**窄脉冲**"：宽度 100–300 条指令（比人手按键短一个数量级），间隔 2400+。
- 顺序建议：先 A → B → C 各发一次窄脉冲；再试"A 键按下 → 松开 → 200 条指令后同线窄脉冲"（对应说明书的"先 A 再敲"）。

**方案 C（兜底）：K1 bit3**

- 只有当静态复核在 F15H/F05H 上找到写入/读取时才启用。

### 7.3 上机验证矩阵（每次改动只动一个变量）

| # | 前置状态 | 注入 | 期望 |
|---|---|---|---|
| 1 | 进入捕食者事件、? 框已选中 | K0 bit3 下降沿 + IK0 | ? 框消失 / 捕食者退场 |
| 2 | 同上 | 仅 IK0 置位（不动端口） | 若成功 → ROM 读标志，方案 A 确认 |
| 3 | 同上 | K0 bit3 上升沿 | 用于确定 DFK0 极性 |
| 4 | 同上 | A/B/C 窄脉冲（100–300 指令） | 若某个成功 → 方案 B，且能定位到具体键线 |
| 5 | 同上 | A 按下 + 200 指令后同线窄脉冲 | 复现"先 A 再敲" |
| 6 | 同上 | K1 bit3 脉冲 | 排除 C |

判定标准：**画面是否退出捕食者状态**（不是"图标是否闪"）。每次实验前存 RAM/VRAM 快照，成功后做最小差分。

### 7.4 硬件侧（若最终要在 FoloToy 上做真"拍壳"）

- 器件：Φ15–20 mm 压电陶瓷片（如 FT-20T），用硅胶/双面胶贴在壳内侧
- 整形：压电片 → 1N4148 限幅 + 1 MΩ 下拉 → 74HC14 施密特 → 3.3 V 数字脉冲（脉宽 1–5 ms）
- 接法：任意 GPIO（上升沿中断计数），固件里把中断翻译成 7.2 的注入序列
- 参数起点：灵敏度用 1 MΩ 可调，触发阈值以"轻敲能触发、说话不触发"为准（对应说明书的"别用力敲"）

---

## 8. 未找到 & 下一步取证清单

**未找到（明确缺口）**
1. MORINO / Angel 的一手拆机照片或原理图，能看清传感器接线到哪一脚
2. 传感器的具体型号、丝印、封装
3. 官方说明书中关于"敲几下""多久内敲"的量化要求
4. 任何做过 MORINO/Angel 传感器复刻的公开项目
5. Morino ROM 对 F04H / F14H / F15H / F41H 的访问记录（本项目静态扫描未覆盖）

**下一步（按性价比排序）**
1. 扩展现有静态扫描，覆盖 0xF04/F05/F14/F15/F41 的读写点 —— 约 30 分钟，能一锤定音地区分"端口路线"与"中断标志路线"
2. 在模拟器里把 EIK0/EIK1/IK0/IK1/DFK0 的变化打成 trace，跑一次完整捕食者事件
3. 若能买到/借到一台 Angel 或 Morino，用示波器量 K 口 8 根线在敲壳时的波形（这是唯一能终结争议的证据）
4. 委托日淘/煤炉找带高清 PCB 图的二手挂单

---

## 9. 来源清单

**官方/技术文档**
- E0C6S48 技术手册（端口、DFK、EIK、中断标志地址）：https://download.epson-europe.com/pub/electronics-de/asmic/4bit/62family/technicalmanual/tm_6s48.pdf
- E0C6S46 数据手册（无 A/D、无比较器，仅 SVD）：https://download.epson-europe.com/pub/electronics-de/asmic/4bit/62family/datasheet/ds_6s46.pdf
- TamaLIB README（机型与 MCU 对应）：https://github.com/jcrona/tamalib
- TamaLIB hal.h（无传感器抽象）：https://raw.githubusercontent.com/jcrona/tamalib/master/hal.h
- MAME hh_e0c6200.cpp（Angel = K0 bit3 Vibration Sensor）：https://adb.arcadeitalia.net/download_file.php?tipo=sourcefile&codice=digimonv3&emulator=1034&oper=download
- Bandai 专利 JP2005000680A（后期机型改用面板按压开关 SW4，可作技术路线对照）：https://patentimages.storage.googleapis.com/dc/f1/a0/4a03dfcbcd915c/JP2005000680A.pdf

**说明书/攻略**
- 中文说明书扫描（先A再轻敲侧面）：https://www.xiaohongshu.com/discovery/item/681b1567000000002202c711
- 日文说明书扫描：https://www.xiaohongshu.com/discovery/item/6935137c000000001e0211d4
- pixiv 百科・森で発見!!たまごっち：https://dic.pixiv.net/a/%E6%A3%AE%E3%81%A7%E7%99%BA%E8%A6%8B%21%21%E3%81%9F%E3%81%BE%E3%81%94%E3%81%A3%E3%81%A1
- pixiv 百科・海で発見!!たまごっち：https://dic.pixiv.net/a/%E6%B5%B7%E3%81%A7%E7%99%BA%E8%A6%8B!!%E3%81%9F%E3%81%BE%E3%81%94%E3%81%A3%E3%81%A1
- 法文指南・Morino：https://boutique-tamagotchis.fr/guide-tamagotchi-morino/
- 法文指南・Angel：https://boutique-tamagotchis.fr/guide-tamagotchi-angel/
- 法文指南・Ocean：https://boutique-tamagotchis.fr/guide-tamagotchi-ocean/
- 英文 Fandom・Morino：https://tamagotchi.fandom.com/wiki/Mori_de_Hakken!_Tamagotchi
- 英文 Fandom・Angel：https://tamagotchi.fandom.com/wiki/Tamagotchi_Angel
- 德文 Fandom・Angel（Druck- & Geräuschsensor）：https://tamagotchi.fandom.com/de/wiki/Tamagotchi_Angel
- t-machine（Angel 轻敲侧面 / Ocean 先按呼叫键）：https://t-machine.jp/106377/
- buy-tamagotchis・Angel 指南：https://buy-tamagotchis.com/tamagotchi-angel-guide/
- tamatalk・Angel 指南 v1：https://www.tamatalk.com/threads/tamagotchi-angel-guide-version-1.180924/
- tamatalk・Angel 急诊室（拆机者称"只看到喇叭"）：https://www.tamatalk.com/threads/angelgotchi-emergency-room.195024/
- sara-net 商品页（敲左右翅膀）：https://www.sara-net.jp/?p=935471
- 西语资料（Mothra 无传感器）：https://mascotasvirtualesdebabyblue.blogspot.com/2019/08/tamagotchi-mothra.html
- Sensagent（"tap 产生的噪声被 sound sensor 拾取"）：https://diccionario.sensagent.com/wiki/List_of_tamagotchi_releases/en-en/

**低可信（仅作线索，未采信为结论）**
- https://awards.finance-monthly.com/geopro/4239480/
- https://search.minakoe.jp/rsss/rsss.asp?sd=2026/10/07&uid=5957&qry=%A4%E4%A4%DE
- http://www.takishita.jp/toy_hospital/tamagotch_archive/tamagotch-26 （403，仅搜索摘要）

**本项目内部取证**
- `<workspace>\tama-passport\docs\PROBE-tap-input.md`
- `<workstation>\tama-probe\dis_Morino.txt`、`dis_Angel.txt`

