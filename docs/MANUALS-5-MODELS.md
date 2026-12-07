# 五款经典 Tamagotchi 官方玩法与说明书考据

> 用途：tama-passport（ESP32-C3，3 键）移植层需求判定。
> 目标机型：Angel / Morino / Mothra / Ocean(Umino) / Genjintch。
> 编写日期：2026-12-04。所有结论附出处编号，编号对应 §7 清单。
> 凡标「推断」的句子是本文基于多点证据的推理，不是原文直述；标「冲突」的是两个来源说法不一致，已并列。

---

## §0 一页速查表

| 机型（日文原名） | 发售 | 按键之外的物理交互 | 触发时机 | 核心机制 | 移植层结论 |
|---|---|---|---|---|---|
| **Angel**<br>てんしっちのたまごっち | 日 1997-08<br>海外 1998-02 | **有：敲击（tap）外壳**；同时能感知摇晃与大声响（motion sensor） | ① 蝙蝠来偷糖时；② 天使外出散步、要走丢时 | AP（Angel Power）代替体重；善行/祈祷计数；三档成年分支（≥40 / 30–39 / 0–29 AP）；好/坏双结局 | **必须加 tap 输入**，否则丢 AP、丢善行、散步回不来 |
| **Morino**<br>森で発見!!たまごっち | 日 1998-02（仅日版） | **有：敲击外壳 / 出声**（sound sensor） | `?` 框亮起（捕食者靠近）后约 2 分钟窗口内 | 捕食者系统；体重（mg）决定蛹期；蛹期调温决定成虫；秘密双胞胎/头盔 | **必须加 tap 输入**，否则每次捕食必受伤→死 |
| **Mothra**<br>モスラのたまごっち | 日 1997-12（限定） | **无**。纯 3 键 | — | 正义值（Justice）0–100%，训斥 +25%；影响进化与游戏胜率；东京塔结茧；寿终产卵出隐藏角色 | 纯按键可玩；ROM 另读第 4 位输入，是主板跳线的快进调试脚，不是玩法 |
| **Ocean**<br>海で発見!!たまごっち | 日 1998-03<br>美 1998-08 | **有：敲击外壳 / 拍屏幕**（motion sensor） | 北极熊趁白天小睡靠近、报警音响起后约 15 分钟内 | 水质（4 骷髅）与冲水；北极熊捕食；纪律值决定进化；光照时段 | **必须加 tap 输入**，否则北极熊必咬 |
| **Genjintch**<br>原人っちのたまごっち | 日 1997-11（影院限定） | **无**。纯 3 键 | — | 进化计量（%）靠「做陶艺时表扬」累积；会退化；不会死，寿终坐火箭飞走显示「完」 | 纯按键可玩；唯一需要「看准时机按 praise」的判定 |

三条横向结论：

1. **只有 Angel / Morino / Ocean 三款有物理交互输入**，且都是同一种东西——外壳上的振动/声音拾取，玩家动作是「敲一下」或「大声喊」。Mothra 与 Genjintch 纯按键 [S3][S8][S11][S15][S22]。
2. **没有任何一款有光照传感器或温度传感器**。Angel/Ocean 的日夜是 ROM 内部时钟逻辑，Morino 的「温度」是蛹期菜单里的一个设定值（C↔H），不是环境测量 [S4][S9][S12]。
3. **没有吹气机制**。Morino 的 sound sensor 对「大声响」有反应，喊叫也算，但设计意图是拍/敲 [S8][S9]。

---

## §1 Angel（てんしっちのたまごっち / Tamagotchi Angel / Angelgotch）

### 1.1 ROM 名称

| 项 | 值 |
|---|---|
| 日文原名 | **てんしっちのたまごっち**（Tenshitchi no Tamagotchi） |
| 海外名 | Tamagotchi Angel；玩家通称 **Angelgotch** |
| 发售 | 日本 **1997-08**（骏河屋记为 1997/08/01，定价 2178 円）；海外 **1998-02** |

出处：官方年表 1997.08「てんしっちの たまごっち」、1998.02「Tamagotchi Angel」[S1]；骏河屋商品页发售日 1997/08/01、定价 2,178 円 [S2]；粉丝站记为 1997 年 8 月日本首发 [S3]。

> **名称纠正**：任务书里写的「エンジェル はっけん！たまごっち」不是官方名，是把英文 Tamagotchi Angel 逐词回译的产物。官方日文名只有「てんしっちのたまごっち」一种 [S1][S2]。

### 1.2 按键之外的物理交互

**有。敲击外壳（tap the shell）。** 这是 Angel 的核心交互，官方重制版商品文案写得很直白：

> "A tapping feature is also included! Tap the shell to bring your Angel Tamagotchi character back from a stroll. Or use the tap feature to scare off a bat that tries to steal candy" [S5]

两个触发场景：

1. **蝙蝠偷糖**：蝙蝠出现、准备偷走糖果时，敲外壳（或制造足够大的声响）把它吓走。赶失败 → 掉 AP，并打断善行进度 [S3][S4]。
2. **天使散步走丢**：天使会自己出门散步（日版显示门图标，海外版显示空白屏 + 一个小灯），此时要先用表扬（praise）图标，再轻拍屏幕把它叫回来；不叫会在外面走失、扣状态 [S3][S4]。

感知方式：法文攻略站描述为「对敲击外壳、摇晃、以及大声响都有反应」（réagit aux tapotements sur la coque, aux secousses et aux bruits forts）[S4]；英文站描述为「第一批装有能感知移动、能听声音的传感器的 Tamagotchi」[S3]。**即：物理层是振动+声音，动作层是「敲一下」。**

### 1.3 特殊玩法机制

- **AP（Angel Power / 天使パワー）代替体重**。吃糖涨 AP，喂太多会胖。AP 是成年分支的判据 [S3][S4]。
- **善行 / 祈祷（Deeds）**。天使会停在屏幕中央（有时站在星星上）祈祷，此时按表扬图标 → 善行计数上升；不理它 → 会便便。青少年与成年的祈祷背景里会出现流星 [S3][S4]。
- **三档成年分支（以 AP 判定）**：
  - AP ≥ 40 → **Chubby Angel（Pukuten）**
  - AP 30–39 → **Tarakotchi Angel（Taraten）**
  - AP 0–29 → **Oyajitchi Angel（Oyajitenshi）**
  
  出处：法文攻略站的分支表 [S4]；fandom 角色表给出 Chubby Angel 的 Max TP/AP = 60、Oyajitchi Angel = 40 [S7]。
- **冲突点**：tamagotchipet 认为真正决定分支的是「善行（Deeds）」而不是 AP，并且说 Deeds 在成品里「似乎没有实际作用」[S3]；法文站与 fandom 的数值表都指向 AP [S4][S7]。**移植时按 AP 实现，把 Deeds 当纯展示计数即可。**
- **唯一游戏：Shooting Star（躲流星）**，是升 Effort 的唯一途径。判定次数两站不一致：法文站说「至少躲过 3 次」[S4]，英文站说「至少 5 次」[S3]。**冲突，未找到官方说明书原文裁定。**
- **不会自然生病**。唯一的病源是「醒着的时候把灯关了」——会出现 Gaikotchi（骷髅/死神状），要用治疗（Treatment）图标赶走；反复关灯会直接变成恶魔（Deviltchi）[S3][S4]。

### 1.4 成长与死亡规则

- 进化链（法文站完整表）[S4]：
  Obaketchi2 → Maruten →（0–2 次疏忽）Kodoten /（3 次以上）Takoten → Kuriten（0–2）/ Ginjirotenshi（3+）/ Pukuten / Taraten / Oyajitenshi → Futagotenshi（Kuriten 0–3 或 Pukuten 0–2）/ Sabotenshi（日版，Taraten 0–3）/ Kitsutenshi（国际版，Taraten 0–3）/ Otonoten（Oyajitenshi 0–4）。Lucky Unchi-Kun 为多代流程的秘密角色。疏忽计数每次进化清零。
- 死亡：日版同阶段生病 3 次 → 变 Deviltchi；心空 12 小时 → 死 [S4]。
- 结局：好结局是成年后按 B 升天；日版坏结局变 Deviltchi，国际版是黑蛋 + "Bye bye!" [S3][S4]。这是全系列第一个有多结局的机型 [S3]。

### 1.5 出处

[S1][S2][S3][S4][S5][S7]，见 §7。

---

## §2 Morino（森で発見!!たまごっち / Mori de Hakken! Tamagotchi / Forestgotchi）

### 2.1 ROM 名称

| 项 | 值 |
|---|---|
| 日文原名 | **森で発見!!たまごっち** |
| 通称 | Morino、Forestgotchi；海外版原名 Tamagotchi Garden，**计划取消，从未发售** |
| 发售 | 日本 **1998-02**，仅日版 |

出处：官方年表 1998.02「森で発見!!たまごっち」[S1]；海外版取消一事见粉丝站与 fandom [S8][S10]。

### 2.2 按键之外的物理交互

**有。敲击外壳 / 出声（sound sensor）。**

- 传感器描述：「能听见周围的声音，比如敲击或喊叫」，用来吓走伤害宠物的动物 [S8][S9]。
- 触发时机：**`?` 框（捕食者图标，下排左一）亮起时**。它只在捕食者靠近时亮，并且与关注灯同时亮；窗口约 **2 分钟** [S9][S10]。
- 动作：敲击屏幕/外壳侧面，或对着机器大喊 [S8][S9]。
- 成功：屏幕上的幸福心被填满，捕食者退走 [S9]。
- 失败：宠物受伤（绷带 + 拐杖的立绘），不治疗会缩短寿命；同一成长阶段多次受伤会死 [S9][S10]（与任务书给定的结论一致）。

### 2.3 特殊玩法机制

- **捕食者系统**是这款机型的主题。受伤概率与幸福度负相关（心越少越容易被咬），且年龄越大、捕食者攻击越危险 [S9]。
- **体重（mg）决定蛹期**：白蛋长到 40mg 结茧；12 / 24 / 36 小时三个检查点，48 小时强制结茧，未达 40mg 则出 Funkorogatchi [S9]。
- **蛹期只能调温**：蛹期不能喂食、不能玩，只能用计（Meter）图标调温度——C 往冷、H 往热，A 选箭头、B 确认。温度极端持续数小时会死 [S9]。
- **镜头缩放**：10 秒无操作，画面会缩成一个小黑点，在树林间移动；按任意键放大回近景 [S9]。这是 ROM 内部逻辑，与传感器无关（**移植时不要误当成需要额外输入**）。
- **食物三档**：叶子 +1 心 +1mg；特殊零食（早上樱桃 / 中午冰 / 晚上种子）+1 心 +2mg；成虫专属食物 +1 心 +1 幸福 +1mg [S9]。
- **游戏**：4 顶帽子猜叶子，4 局里赢 2 局算过关 [S8][S9]。

### 2.4 成长与死亡规则

- 白蛋线：Babymotchi → Imotchi →（40mg）Mayutchi 蛹 → 按蛹期温度与照顾质量分成 Koganetchi / Tentotchi（36h 好照顾，热/冷）、Chobitamatchi / Minotchi（36h 差或 24h 好）、Mushibatchi / Gejitchi（24h 差或 12h）[S9]。
- 黑点蛋线：直接是 Imotchi，1–4 天长成 Mayutchi，温度合适一天后出 **Kabutotchi**（唯一按毫米记长度的角色）[S9]。
- 秘密：**Twinaritchi**（只喂特殊零食、24 小时内到 40mg、体重 40–49mg、蛹期偏热）、**Helmetchi**（蛹期中温 → 退回幼虫 → 体重降到 40mg 以下再结茧）[S9]。
- 睡眠：必须在关注灯灭之前关灯；呼叫后 15 分钟内响应；便便不触发报警 [S9]。
- 死亡表现：灌木 + 十字架，按 A+C 重新开始 [S9]。

### 2.5 出处

[S1][S8][S9][S10]，见 §7。

---

## §3 Mothra（モスラのたまごっち / Mothra Tamagotchi）

### 3.1 ROM 名称

| 项 | 值 |
|---|---|
| 日文原名 | **モスラのたまごっち** |
| 通称 | Mothra Tamagotchi |
| 发售 | 日本 **1997-12**，限定生产；电影《モスラ2 海底の大決戦》联动 |
| 限定版 | 透明蓝壳，1997-07 起预售抽奖，1997-12 发放，仅 5,000 台 |
| 定价 / 尺寸 | 1,980 円；60×50×18mm；LR44×2 |

出处：BEEP 店铺博客「1997年12月に発売した、映画『モスラ2 海底の大決戦』とのコラボレーション」[S24]；日文维基条目「モスラのたまごっち（1997年12月）……前売り券購入者5000名に配布された限定版」[S25]；fandom 壳型表「5,000 units produced」[S26]；官方镜像本体介绍页给出价格、尺寸、电池 [S15]。**官方年表（[S1]）没有收录 Mothra 与 Genjintch**——它们是限定/授权机型，不在主线编号里。

### 3.2 按键之外的物理交互

**没有。** 官方本体介绍页只列了外形尺寸、电池、按键操作，没有任何传感器描述 [S15]；说明书 8 页（how01–how08）全部是按键操作：状态、食物、游戏、厕所、训斥、药、灯、呼叫 [S17]。

有一个例外，但它不是玩法：ROM 分析发现 Mothra 的代码**读取 4 个输入位**，比 3 键多 1 个。第 4 位对应主板上一对可短接的方形焊盘，短接后进入「快进模式」——按 C 让角色高速推进，只在呼叫、便便等事件时减速。作者是焊上跳线后验证的 [S19]。**这是工厂/维修用的调试脚，不是玩家交互，移植时不需要模拟。**

### 3.3 特殊玩法机制

- **正义值（Justice / 正義のパワー），0–100%**。角色暴走、破坏东京塔时，用训斥（しつけ）图标纠正，每次 +25%；到 100% 后不再暴走 [S15][S17][S20]。
- **Justice 决定进化**：所有角色的呼叫次数刚好够把 Justice 填满，而幼虫（Mothra Larva）只有 3 次呼叫，所以漏一次就填不满 [S20]。
- **Justice 反过来影响游戏胜率**：0% 时猜中概率最高（68.75%），25–50% 最低（43.75%），75–100% 略高于平均（56.25%）。也就是说「越听话越难赢游戏」——这是 ROM 里的实际数值 [S19]。
- **游戏「モスラ探し」**：4 个洞选 1 个，每局 5 回；结果在按键那一刻就已决定，与选哪个洞无关 [S17][S19]。
- **东京塔结茧**：幼虫（第 3 世代）长成成虫（第 4 世代）时会在东京塔结茧，**约 1 小时内不能照顾** [S15][S17]。
- **食物按角色不同**：叶子（米饭）/ 苹果 / 肉；零食是蛋糕，更容易胖。体重以「吨」计，出生 5t [S15][S17]。
- **寿终产卵**：第 4 世代之后的角色在寿命将尽、濒死时拼最后力量产卵；病死则**不会**产卵。勤养这枚蛋可以孵出超隐藏角色 [S16]。
- **隐藏角色 Moll & Lora（ twins ）**：从 Mothra Leo 进化，条件是「零疏忽 + 抓住所有 Justice 呼叫 + 体重保持 70 吨段 + 约 80 个清醒小时」，之后内部标志置位，同时允许 Mothra Leo 死亡时产卵；要把这枚蛋重新养到 Mothra Leo 并再次满足条件，才会变成双子 [S19]。这是 2024 年 5 月 ROM dump 后靠读代码破解的 [S19]。
- **更深的隐藏角色 Lucky Haka-Kun（会走动的墓碑）**：连续 5 次满足 Moll & Lora 条件，第 5 次不进化成双子而是变成它；数值与双子完全一致 [S19]。

### 3.4 成长与死亡规则

- 死亡条件（ROM 级）[S19]：
  1. 生病持续 6 小时；
  2. 心（饥饿/心情）空置 12 小时；
  3. 累计生病 4 次（进化后清零）；
  4. 成年后到达进化时限起，累计 5 次疏忽（15 分钟不响应）。
- 便便每 3 个清醒小时一次，完全固定不随机；屏幕上堆到 7 个再拉一次，立即生病 [S19]。
- 训斥呼叫：每小时 25% 概率触发，持续 15 分钟 [S19]。
- 生病判定：每次唤醒或进化时，在接下来 10 小时内随机抽一个时间点判定 [S19]。
- 特殊「不死流」（immortality strat）：按角色喂到特定糖果数（Mothra Leo = 39 颗），进入免疫区间，之后不再生病、也不再随年龄变本加厉地索求，只要不犯疏忽就能一直活着。这个计数器跨进化不清零，所以早期误喂糖果会打乱数值 [S19]。

### 3.5 出处

[S15][S16][S17][S19][S20][S24][S25][S26]，见 §7。

---

## §4 Ocean（海で発見!!たまごっち / Tamagotchi Ocean / Umino）

### 4.1 ROM 名称

| 项 | 值 |
|---|---|
| 日文原名 | **海で発見!!たまごっち**（Umi de Hakken!! Tamagotchi） |
| 通称 | Tamagotchi Ocean、Umino；日文系列第六弹 |
| 发售 | 日本 **1998-03**；北美 **1998-08**（最后一个有英文版的经典机型） |

出处：官方年表 1998.03「海で発見!!たまごっち」、1998.08「Tamagotchi Ocean」[S1]；pixiv 百科「1998年3月に発売された携帯型「たまごっち」シリーズ第六弾」（仅搜索摘要，原页不可直连）[S28]；粉丝站记 1998-03 日本 / 1998-08 美国 [S11]。

### 4.2 按键之外的物理交互

**有。motion sensor，敲击外壳 / 拍屏幕。**

- 硬件描述：「搭载运动传感器，与 Tamagotchi Angel 类似，用来吓走水下捕食者」[S13]。
- 触发时机：**白天小睡时**北极熊靠近，报警音响起 [S13][S14]。从幼年期（child）开始出现，大约每 50 分钟一次 [S11]。
- 动作：**按 A 选中第六个图标（两只手/鼓掌），然后敲外壳**把熊吓走，宠物随即醒来 [S13]；tamagotchipet 的说法是报警后按 A 会自动落到纪律图标上，然后快速连续敲壳直到熊离开 [S11]。
- **冲突点**：fandom 说必须手动按 A 选到第六个图标 [S13]，法文站与 tamagotchipet 说按 A 会自动选中纪律图标 [S11][S12]。这关系到「Ocean 的图标带到底是可选菜单还是状态指示带」——**未找到官方说明书原文可以裁定**，移植时建议按「按 A 自动落到纪律图标」实现（容错更高）。
- 不处理的后果：北极熊会停留约 15 分钟，可能自行离开，也可能发动攻击导致受伤甚至死亡 [S11][S12]。

### 4.3 特殊玩法机制

- **水质系统**：屏幕上有 4 个骷髅指示水质，越脏越多；全黑时水会变黑，要连续冲水 4 次才恢复 [S11][S12]。
- **纪律值决定进化**：Kuragetchi / Otototchi / Kingyotchi 进化时必须达到 ≥6/7，否则会死 [S11]。
- **光照时段**：6:00–19:00 屏幕自然亮；19 点之后才睡的青少年/成人需要手动开灯，否则算疏忽 [S11][S12]。
- **游戏**：两个宝箱选一个，5 次里赢 3 次；输了章鱼会喷墨，把水质全弄脏并清空幸福 [S11]。
- **食物**：日版是 oden（关东煮），美版是鱼食；零食是冰激凌，喂太多会死 [S11][S12]。
- **秘密角色 Ningyotchi**：英文版包装宣传「3 个秘密」是营销话术，实际只有这一个 [S11]。
- **5:05 鱼动画**：日版在 5:05 会出现 Koinoboritchi 鲤鱼旗动画，玩具暂停 1 分钟 [S11]。

### 4.4 成长与死亡规则

- 进化链：Planktontchi → Kuragetchi → Otototchi / Kingyotchi → Keropyontchi / Taiyakitchi / Kaitchi / Kujiratchi / Ashigyotchi；秘密 Ningyotchi [S11][S12]。
- 死亡：同一阶段内累计 4 次疏忽导致生病，且距下次进化还有 6 小时以上 → 死；零食过量也会死 [S11]。
- 捕食者攻击成功可致病甚至致死 [S14]。

### 4.5 出处

[S1][S11][S12][S13][S14]，见 §7。

---

## §5 Genjintch（原人っちのたまごっち / Genjintch Tamagotchi）

### 5.1 ROM 名称

| 项 | 值 |
|---|---|
| 日文原名 | **原人っちのたまごっち** |
| 通称 | Genjintch、Genjintchi；中文资料常误写作「ゲンジンチ」 |
| 发售 | 日本 **1997-11**，限定版，只在放映电影《北京原人 Who are you?》的影院售卖 |
| 定价 | 2,079 円 |

出处：fandom 机型页「Genjintch Tamagotchi (原人っちのたまごっち) / Japan: November 1997 / 2079円 / limited edition released in Japan during November 1997 in theatres that were showing the film "Peking Man"」[S23]；日文维基「本作とたまごっちのコラボ商品として「原人っちのたまごっち」が発売された」[S25 旁证]；粉丝站同样记为 1997-11、影院限定 [S22]。

> **名称纠正**：任务书写的「たまごっち ゲンジンチ」不是官方名。官方名是「原人っちのたまごっち」，英文通称 Genjintch [S23]。

### 5.2 按键之外的物理交互

**没有。纯 3 键。** 粉丝站的完整图标说明里，所有操作都是「按 A / 按 B」，没有任何敲击、摇晃、光照、温度的描写 [S22]；fandom 机型页也只列按键操作 [S23]。

### 5.3 特殊玩法机制

- **进化计量（Evolution meter，%）**：状态页最后一项，显示当前进化进度百分比。**只有在角色做陶艺（pottery）时按对表扬（praise）才会上升**——角色会先叫两声以上作为信号，此时按表扬图标才算「夸对了」；夸错或没反应则不加 [S22]。
- **会退化（de-evolve）**：长时间忽视会退回更年轻的形态，年龄不变，重新养回来要花同样的时间。**只有 Genjintchi 会退化** [S22]。
- **不会死**：寿命到了会坐上火箭飞走，屏幕显示「完」字，而不是死亡演出 [S22]。
- **游戏**：骨头藏在 4 个洞里选一个，5 次里赢 3 次以上减 1kg，5 次全对减 2kg [S22]。
- **食物**：鸡腿骨（鸡肉）+1kg +1 心；蘑菇 +2kg +1 幸福 [S22]。
- **图标顺序**：健康计（年龄 / 体重 kg / 饥饿 / 幸福 / 进化 %）、食物、游戏、厕所、表扬、药（草药）、灯（漩涡太阳）、关注（愤怒脸，不可选，饿 / 不开心 / 睡觉 / 做陶艺时亮）[S22]。

### 5.4 成长与死亡规则

- 进化链 [S22]：
  DNAtchi → Kuromarutchi → Dotetchi（75–100%）/ Ukitchi（0–50%）→ Genjintchi（75–100%）/ GenjinGaltchi（50%）/ Hanitchi（0–25%，或由 Ukitchi 带 0–75% + 3 次疏忽）/ Manmotchi（Ukitchi 带 1–2 次疏忽 + 100%）→ Ibatchi（Genjintchi 100%）/ Gaikotchi（Genjintchi 0%）/ Dogutchi（Hanitchi 100%）。共 8 个普通 + 3 个隐藏。
- 无限循环：Ukitchi 可以退回 Dotetchi 再养一次；只要从不表扬陶艺，就会一直卡在 Ukitchi 分支 [S22]。
- 寿命终结 = 飞走，不是死亡 [S22]。

### 5.5 出处

[S22][S23][S25]，见 §7。

---

## §6 对移植层的影响

### 6.1 需要额外输入通道的机型（3 款）

| 机型 | 需要的输入 | 建议映射 | 不做会怎样 |
|---|---|---|---|
| Angel | 敲击 / 振动（tap） | 一个「敲」动作（触摸板、加速度计敲击检测，或专用虚拟键） | 蝙蝠偷糖无法阻止（掉 AP），散步的天使叫不回来（丢状态、丢善行） |
| Morino | 敲击 / 声音（sound sensor） | 同上；也可复用麦克风做「大声响」判定 | 捕食者 100% 得手，每次受伤；同阶段多次受伤直接死 |
| Ocean | 敲击 / 拍屏幕（motion sensor） | 同上 | 北极熊每次必咬，轻则生病重则死 |

三款的判定窗口差别很大，实现时给宽一点：

- Angel 蝙蝠：事件触发即敲，窗口短（需在偷糖动作完成前）。
- Morino：约 2 分钟窗口，相对宽松 [S9][S10]。
- Ocean：约 15 分钟窗口，最宽松 [S11][S12]。

### 6.2 纯按键即可完整通关的机型（2 款）

- **Mothra**：全部操作是 状态 / 食物 / 游戏 / 厕所 / 训斥 / 药 / 灯 [S17]。唯一「隐形」的东西是 ROM 读的第 4 个输入位，那是快进调试脚，不接也不影响玩法 [S19]。
- **Genjintch**：全部操作是 健康计 / 食物 / 游戏 / 厕所 / 表扬 / 药 / 灯 [S22]。它的难点是**时机**（做陶艺时按表扬），不是额外硬件。

### 6.3 容易被误判为「需要传感器」的三处

1. **Morino 的「温度」**：是蛹期菜单里的一个档位（C ↔ H），用 A/B 调，不是环境测温 [S9]。移植层实现成两个按键操作即可。
2. **Ocean / Angel 的「日夜」**：ROM 内部按时钟切白天黑夜（Ocean 是 6:00–19:00 自然亮）[S11]，不需要光照传感器。
3. **Morino 的「镜头缩放」**：10 秒无操作自动缩成黑点、按任意键放大，是 ROM 自己的待机演出 [S9]。

### 6.4 输入位层面的旁证（推断）

Mothra 的 ROM 读 4 个输入位，第 4 位接主板跳线做快进 [S19]。而 Angel / Morino / Ocean 的传感器在 ROM 里同样只需要「一位」布尔输入（按下/未按下）。**推断**：这三款的传感器很可能就是接在同一个第 4 位，ROM 层面只是多一个按键。若成立，移植层不必改模拟器核心，只需把 GPIO 事件（触摸/加速度计/麦克风阈值）映射成这个虚拟按键即可——这是本报告对移植工作量最重要的判断，但需要拿 Angel/Morino/Ocean 的 ROM 反汇编确认输入端口掩码后才能定论。

### 6.5 建议的最小改动

1. 在按键层加一个 `TAP` 虚拟键（不占 A/B/C 三键），映射到 E0C6200 输入口的第 4 位。
2. 三款机型里，`TAP` 在对应事件窗口内等价于「敲外壳」；其余时候无副作用。
3. 若硬件没有触摸/加速度计，退化方案：长按 C 或双击 C 触发 `TAP`——可玩，但会牺牲原版「拍一下」的手感。
4. Morino / Ocean 的窗口计时用 ROM 自己的事件计时器，不要在移植层另做一套，否则会和 ROM 的受伤判定打架。

---

## §7 参考资料清单

> 抓取时间：2026-12-04。标注「不可直连」的页面，本机网络无法直接取正文，仅能引用搜索引擎返回的页面摘要/镜像文本；引用时已注明。

**官方 / 官方存档**

- [S1] たまごっち公式サイト HISTORY（发售年表）— https://tamagotchi-official.com/jp/history/
- [S15] モスラのたまごっち 本体介绍（Bandai 旧站镜像）— https://dk.toastednet.org/tamagotch.channel.or.jp/mothra/mothhon/mothhon.htm
- [S16] モスラのたまごっち 角色介绍（同上镜像）— https://dk.toastednet.org/tamagotch.channel.or.jp/mothra/mothcya/mothcya.html
- [S17] モスラのたまごっち 说明书 how01–how08（同上镜像）— https://dk.toastednet.org/tamagotch.channel.or.jp/mothra/mothhow/how01.html （同目录 how02…how08）
- [S5] 官方重制版 Tamagotchi Angel 商品文案（tapping feature 原文）— https://www.walmart.com/ip/Original-Tamagotchi-Angel-Tiara/17157918196

**Wiki / 百科**

- [S6] Tamagotchi Wiki: Tamagotchi Angel — https://tamagotchi.fandom.com/wiki/Tamagotchi_Angel （不可直连）
- [S7] Tamagotchi Wiki: Tamagotchi Angel/Character list — https://tamagotchi.fandom.com/wiki/Tamagotchi_Angel/Character_list （不可直连，引用搜索摘要）
- [S10] Tamagotchi Wiki: Mori de Hakken! Tamagotchi — https://tamagotchi.fandom.com/wiki/Mori_de_Hakken!_Tamagotchi （不可直连）
- [S13] Tamagotchi Wiki: Tamagotchi Ocean — https://tamagotchi.fandom.com/wiki/Tamagotchi_Ocean （不可直连，引用搜索摘要）
- [S20] Tamagotchi Wiki: Mothra Tamagotchi — https://tamagotchi.fandom.com/wiki/Mothra_Tamagotchi （不可直连，引用搜索摘要）
- [S23] Tamagotchi Wiki: Genjintch Tamagotchi — https://tamagotchi.fandom.com/wiki/Genjintch_Tamagotchi （不可直连，引用搜索摘要）
- [S26] Tamagotchi Wiki: Mothra Tamagotchi/Shell list — https://tamagotchi.fandom.com/wiki/Mothra_Tamagotchi/Shell_list （不可直连，引用搜索摘要）
- [S18] Wikizilla: Mothra Tamagotchi — https://wikizilla.org/wiki/Mothra_Tamagotchi
- [S14] Wikipedia: Tamagotchi（旧版本 diff oldid=63908057 的「Types of Tamagotchi」段，含 Ocean 的 touch-sensitive 描述）— https://en.wikipedia.org/w/index.php?title=Tamagotchi&diff=prev&oldid=63908057
- [S28] pixiv 百科「海で発見!!たまごっち」（仅搜索摘要，原页不可直连）— https://dic.pixiv.net/a/海で発見!!たまごっち

**攻略 / 玩家研究**

- [S3] Tamagotchi Pet: Tamagotchi Angel 完整指南 — https://tamagotchipet.com/tamagotchi-angel/
- [S8] Tamagotchi Pet: Morino Tamagotchi 完整指南 — https://tamagotchipet.com/morino-tamagotchi/
- [S11] Tamagotchi Pet: Tamagotchi Ocean 完整指南 — https://tamagotchipet.com/tamagotchi-ocean/
- [S22] Tamagotchi Pet: Genjintch Tamagotchi 完整指南 — https://tamagotchipet.com/genjintch-tamagotchi/
- [S4] Boutique Tamagotchis: Guide Tamagotchi Angel（法文）— https://boutique-tamagotchis.fr/guide-tamagotchi-angel/
- [S9] Boutique Tamagotchis: Guide Tamagotchi Morino（法文）— https://boutique-tamagotchis.fr/guide-tamagotchi-morino/
- [S12] Boutique Tamagotchis: Guide Tamagotchi Ocean（法文）— https://boutique-tamagotchis.fr/guide-tamagotchi-ocean/
- [S19] Rhubarb Tart: Mothra Moll & Lora Guide（2024 ROM 分析，含输入位数、疾病/死亡判定、Justice 与游戏胜率、隐藏角色）— https://rhubarbtart.neocities.org/mothra

**发售信息 / 二手市场记录**

- [S2] 駿河屋: てんしっちのたまごっち（パールホワイト）発売日 1997/08/01、2,178 円 — https://www.suruga-ya.jp/product/detail/148008243
- [S24] BEEP 买取博客: 第 1 世代派生机回顾（モスラのたまごっち 1997 年 12 月）— https://www.beep-shop.com/blog/29647/
- [S25] 日文维基「たまごっち」条目（经 cue.im.dendai.ac.jp 的 MediaWiki 镜像检索到的文本摘要，未直接打开原条目）— http://www.cue.im.dendai.ac.jp/mediawiki/index.php/たまごっち
- [S27] Tamaconservatory: Tamagotchi Genjitchi Instructions（不可直连；仅搜索引擎摘要提到「evolution meter rises when you correctly praise your caveperson while they are making pottery」）— https://tamaconservatory.blogspot.com/2026/02/tamagotchi-genjitchi-instructions.html

---

## 附：未能核实的条目

| 条目 | 状态 |
|---|---|
| Angel 躲流星游戏的过关次数（3 次 vs 5 次） | 两站冲突，未找到官方说明书原文 |
| Angel 的分支判据是 AP 还是 Deeds | 三处来源两种说法，已按 AP 采用并标注 |
| Ocean 的纪律图标是「按 A 自动选中」还是「按 A 手动选到」 | 两种说法，未找到官方说明书原文 |
| Morino 海外版 Tamagotchi Garden 的取消原因 | 只找到「计划取消」的结论，无一手材料 |
| 五款的官方说明书 PDF 原件 | Bandai 官网仅有 Tamagotchi Angel 重制版的 PDF（application/pdf，本次未能解析），其余四款只有 dk.toastednet.org 的 HTML 镜像（仅 Mothra 齐全） |
