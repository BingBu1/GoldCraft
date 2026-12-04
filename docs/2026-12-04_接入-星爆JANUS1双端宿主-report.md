# 星爆 JANUS-1 双端接入

星爆 JANUS-1 已在本地专服验收。五次有效命中后右键进入强化，零弹可连续射击，切枪后在飞弹体继续运动至碰撞。服主批准的项目适配负责发射入口。

## 原件和实现对应

复用原版 x86 canonical 数据库。MP SHA-256：39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2；client：f4145136edbd229c219ea793bb3a6dcacea0b406ccc1e610138abbb8063bcbfd；hw：c7bddfda93c2e0877ea126a15a318b83cce74c59bb95e38a7301b08033ac7783。下列地址均为 VA，私有证据存于 analysis/csol-weapons-next-20261203。

| 证据 | 已证行为 | 实现 |
| --- | --- | --- |
| MP11092780、1108F9E0、11092A30、1108FBD0、1108FA70 | 普通1、信号12、强化7，五次命中触发信号；三态动作及严格超时 | native/csol/weapons/janus1_state.hpp |
| HW38313A98、380E94E4；MP10A921F0/1140C954 | 武器228、物品598、类别1、弹仓5、备弹上限5、价格2200；补弹400/1 | janus1.hpp、目录、注册与交易接线 |
| MP110929D0；Reload10611B70 | onehanded 拿枪、0.75/1.5时钟，空 Reload；按原接口直接补仓 | wpn_janus1.cpp、wpn_cannon.cpp |
| MP110932C0、11092CD0、11092C70 | 原物理类型、重力0.5、点包围盒、拖尾10/5/224/224/255/255与0.1秒跟随 | CJanus1Rocket |
| MP11092E60 →114A7BC0 →114A5540(kind12) →1141DDC0 →11425EC0 | 两个爆炸、原音效、半径 int(factor*39.37)、正常/灾变分支的线性距离衰减 | Impact；宿主的射线与实体接口适配 |
| MP11093148..110931CB →11533370/11533410 | 爆炸后给直接命中对象2点伤害；根据实际血量/护甲损失决定计数 | Impact 的直接结算和一次命中累计 |
| client03053B74+218→02282970；02592CA0 | 单计数弹药、本地枪口标志和事件动作 | client/weapons/janus1.cpp |
| weapon_janus1.txt 及实际客户端资源消费者 | 榴弹图标640hud7@192/124/24/24和原 scope_vip_grenade 准星 | 独立 sprites/csol/640hud7.spr、原准星及现代 HUD |

原版三态的参数保留：普通2.83秒、末发1.03秒、强化0.33秒；进入强化2.03秒、退出1.7秒；信号时限和强化时限按原加法顺序计算。原右键在信号态启动强化；客户端原右键空叶等待服务端状态。用户确认的五次命中并不等同于按五次左键。

## 用户授权的发射适配

原自然创建火箭、初速度写入和安装碰撞回调的生产链仍未闭合。服主在明确知悉这一边界后授权项目适配：眼部前方短射线取起点、前向 ShootPower500 加玩家当前速度，交宿主 MOVETYPE_BOUNCE/重力0.5，实际 Touch 立即爆炸，不做弹跳后延时爆炸。切枪保留在飞弹体。

每个武器固定20个在飞句柄，不逐帧分配容器；引擎销毁后释放槽位，待删除对象也可回收槽位。不添加没有证据的自毁计时。弹体固定伤害来源228，以原发射器/玩家句柄和玩家生命代次完成归属；地图访问、回合、怪物池代次/租约在回调后复核，防止访问或伤害回收后的另一实例。失去发射器仍可结算固定来源，不能把计数写到新发射器。

发射声音由适配层使用原 janus1-1/-2 资源，原事件本身没有声音调用；这一点不冒充原客户端事件的原行为。当前范围为项目普通/僵尸/灾变属性，未声称原版其他模式的全部伤害特判已移植。

## Evidence → Finding → Path

- **E-01** / `analysis/csol-weapons-next-20261203/janus1-fire-entire-20261204.json`, `janus1-sprite-global-writers.json`, `janus1-direct-utility-entire.json` / IDA canonical MP 39f962f3；复核地址 11092A30、11092E60、11093148..110931CB、11551B17/1E、11551C94/9B。
- **E-02** / `build/csol-janus1-20261204/server-sdk/receipt.json`, `combat-sdk/receipt.json`, `client-sdk/receipt.json`, `supply-sdk/receipt.json` / Git Bash SDK commands recorded in each receipt; current source and dependency hashes are sealed.
- **E-03** / `analysis/csol-weapons-next-20261203/janus1-launch-adapter-human-authorization-20261204.json` / explicit owner authorization for the project projectile producer adapter.
- **F-01** / E-01 / high confidence / state, damage parameters, sprite registration and direct-hit ordering are IDA-backed / implemented in `native/csol/weapons/janus1_state.hpp`, `wpn_janus1.cpp`, and resource wiring.
- **F-02** / E-03 plus E-02 / high confidence for the approved adapter behavior / producer uses fixed handle pool, host physics and guarded impact lifecycle / implemented in `CJanus1::Launch` and `CJanus1Rocket`.
- **F-03** / E-02 / high confidence offline only / 26 server, 25 combat, 60 client and 20 supply checks pass; latest exact-source rebuild boundary is recorded below; no full DLL or live-game claim.
- **P-01** / `CJanus1::PrimaryAttack` → `Launch` → `CJanus1Rocket::Spawn/Ignite/Follow/Impact` → scenario damage source and hit counter / solve path for the authorized adapter.
- **P-02** / catalog → delivery adapter → `GetWeaponData` → client module / solve path for purchase, direct clip supply, prediction and reconnect state.

## 当前验证

- 原状态432组输入、x86 C++5,689项逐位检查通过：build/csol-janus1-20261204/state/cpp/receipt.json。
- 最终实际服务端 SDK26项通过；覆盖原版部署时序、随机源、发射字段、短阻挡立即碰撞、回合/玩家代次保护和回调后活动武器检查。
- 实际客户端预测、事件、准星、HUD、cl_lw与重模拟60项通过：client-sdk/receipt.json。
- 当前实际灾变怪物22项通过，包含原场景120/160伤害属性、两种半径、五次有效命中、信号强化、无限弹药、切枪在飞、重生代次拒绝旧弹体、发射器移除后仍有固定来源：combat-sdk/receipt.json。
- 实际模型扫描14项依赖；星爆与雷神合并后的协调方 HUD 目录已包含 `janus1_ammo`、`janus1_ammo2`、两套武器卡及独立 `sprites/csol/640hud7.spr`/`640hud12.spr`；最终资源图集名称以 IDA 注册的 `fexplo.spr`、`eexplo.spr` 为准，完整路径/SHA见协调方最新 resource-plan.json。现代 HUD 在雷神候选基础上追加，保留其他武器；原1.6同名图集未改。

交易、完整累计构建及实机的后续回执将在完成后追加。当前未部署，不算游戏实测或实机性能通过。服务端/客户端生产接线尚未由本域生成完整 DLL；累计构建、安装和 27045/B 只能由主调在合并该交接后执行。冷资源准备位于预缓存/VidInit，实体热路径仅使用固定句柄和宿主广相查询；实际 CPU、帧耗与效果仍留在三武器联合场次验收。

## 2026-12-04 源码冻结审计

已交回主调累计构建工位；`final-handoff.json` 封存生产路径 SHA。服务端26、客户端60、交易20的所有依赖与冻结源码一致。原状态5,689项因状态头注释修改，真实怪物25项因最终爆炸图集注册修改，原回执依赖哈希各有一项变化；这些结果保留为上轮验证，须在累计工位复跑后才能称最新闭包通过。没有掩盖失效哈希或改写原回执。

## 配套资源与成品构建复核

协调方最终资源清单为57项、11,243,617字节。原74行现代武器HUD保留，新增后76行，完整HUD资源闭包365项；仅现有 `models/csol/hud_v7.json` 需要更新，CS1.6同名图集仍不覆盖。`sprites/csol/640hud12.spr` 与 JANUS专用muzzleflash别名由协调方接入，最终爆炸资源为 `fexplo.spr`/`eexplo.spr`。回执为 `build/csol-janus1-20261204/full/final-resources.json`。

完整客户端构建发现雷神与星爆使用的动画接口缺直接头文件，原SDK夹具提前定义该接口掩盖了这一依赖；已由主调补入实际声明所在 `../scenario/core/human_kick.hpp`，两份独立TU编译通过，成品客户端正在链接。此前SDK结果不代替该成品构建。

## 冻结源码累计构建与部署

主调已在冻结生产输入上重新通过状态5,689项、真实怪物25项检查：`full/frozen-sdk.json`，没有用修改前回执代替。累计 GameDLL SHA-256为2199f8c68f8ebc7211ca58ea9e1a2f216219355beb76563f60caecf5c480b4ce（513对象），客户端为9db3a6d26111cd5c954426ee61ae0cda8e13edfbe1767db77eb3658ab1e15766（179对象），配套PDB已封存；`full/receipt.json`。已由主调安装到本地测试专服与唯一 B，安装后完整365项HUD预检通过，联合实机正在进行；尚未把游戏验收标为完成。

## 首次实机入服失败

首个隔离B进程31096没有到达可玩状态。主调读取真实原生sprite句柄表，发现 `sprites/scope_vip_grenade.spr`（handle36）为有名称/无模型；另一既有 `zp_infection.spr`（handle14）也缺模型。`full/field/cold-sprite-failure.json` 保存现场。JANUS草稿在VidInit尝试加载新准星，当时连接下载/VFS挂载尚未完成，会在引擎留下无模型条目。已通知主调将VidInit改为只清理状态，首次实际228装备后才加载并缓存；保留原生句柄校验。该轮不能算实机通过，后续修正版须重启B并复验首次入服。

## 联测中的独立视觉复核

本域直接目视首轮最终帧001、003、004：链锯实物、武器卡与200燃料显示可见；雷神弹药20与口径图标可见，服务端detail为FOV35/15，但003/004未出现动态镜面与四边遮罩。已将镜面可见性列为实机失败交给主调，不能由服务端FOV正确推断画面正确。链锯实际primary消耗18燃料并产生伤害，secondary另有伤害，补仓/换弹及丢拾回到200；雷神实射clip20→19并扣血，记录在 `full/field/chainsaw-live.json` 和 `rail-live.json`。星爆首次菜单发放失败的记录保留在 `field-issue-janus.json`；后续实际库存已含228，应以重跑回执判定。

## 修正版星爆实机

`final/field/janus-impacts.json` 记录五次实际命中，弹量5→4→3→2→1→0，最后服务端进入state12；右键变state7。强化连发前后均clip0，累计伤害729.505→2042.124。独立目视 `final/field/frames/006-janus-signal.png`、`007-janus-enhanced.png` 确认模型、原蓝色榴弹准星、武器卡/0发和强化爆炸可见；`domain-visual-review.json` 保存复核。

`final/field/janus-switch.json` 第二次有效试验记录100个样本：前十个样本活动武器228，之后活动181；原弹体继续上升到z579.63后下降，最终在活动181时接触worldspawn。第一次未成功发射的零样本记录保留，不混作成功轨迹。

M管理员菜单实际发放CSOL和CoF，余额保持；撤权后的已打开旧菜单被拒，库存保持，普通M菜单移除管理员入口：`final/field/stale-admin.json`。旧菜单脚本失败记录保留。远端听感和性能尚未完成；强化爆炸最终帧显示13fps，不能凭99fps静止帧宣称性能通过。

## 性能采样边界

Renderer 采集到待机 119 帧、强化 95 帧。剔除首个零间隔，对 118 和 94 个有效间隔按最近秩计算，帧间隔中位数为 19.12 和 19.20 ms，P95 为 40.10 和 72.22 ms。两段均失焦，视角不同，强化爆炸对长帧的影响仍需同视角复测。逐帧数据及统计方法保存在 `final/audio-field/frame-summary.json`。

## 单B收尾与仍待验边界

CoF M16在后续实际入服复测中已成功持有，clip35、备弹393：`final/audio-field/verify-retry.log` 的 m16 passed。隔离B两次正式退出码均0；最后 `final/audio-field/exit-state.json` 核对ownerAndProtected=true、probesRemoved=true、servers/clients空，基线未破坏。

实际cl_lw0切换脚本断言仍见pred1，没有把此失败算作cl_lw0实机通过；引擎网络往返的离线覆盖仍有效。远端听感和有效同机位性能未验，已交主调保留在未完成项。用户要求的常用测试服由主调在累计交付完成后启动，本域没有自行占用或启动另一个客户端。

## 供服主实操的测试服

2026-12-04 14:55:40（北京时间），主调已恢复常用服 `127.0.0.1:27045`、PID32956、地图zs_lostcity、在线0。最终GameDLL df0cf7a63eec3afb4366da976ad38e9fd119bef57a916e229dc86b6b080838bd在三武器累计版上合入同轮经济规则，CSOL补给价格16000；客户端7a2b7582。`build/kill-money-difficulty-20261204/field/final-server.json` 核对真实加载路径、无B游戏进程、ownerAndProtected=true。服主可从M→管理员菜单→给予武器领取228/193/181。源码发布仍由主调按精确索引协调；本文不替尚未完成的预测0、远端听感与有效性能验收作完成声明。
