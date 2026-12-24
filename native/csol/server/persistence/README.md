# 大灾变金币与四种永久道具

[R13f 累计更新](../../../../docs/release-20261224-r13f.md) 使用同一 PostgreSQL 账本保存已认证 Steam 账号的拾箱金币和道具。M 首页显示已入账余额。局内购买现金独立计算。未配置持久化的服沿用当图金币，先前换图时已经丢失的余额无法追溯恢复。

## 同机 PostgreSQL 18

将完整 ZIP 解压至服根以外，使用开服账号运行 `CS-R13f/Install-Coins.cmd` 并选择包含 `Start.cmd` 的服根。默认使用回环端口 5432。按提示在本机隐藏输入管理员密码，避免写入聊天、命令行或游戏配置。工具建立专用数据库、无登录权的所有者和受限游戏账号。已有本工具创建的 R13d 账本会先核验集群、角色、账本标识及登录，再在一个事务里升级。已有未知同名库或角色时中止。

[生成器](../../../../tools/coin-store/schema.py) 按以下顺序组合迁移，由[安装器](../../../../tools/coin-store/setup.cpp) 在专用所有者身份下一次执行。

1. [001_inventory.sql](sql/001_inventory.sql) 建立账本、账号、库存和事件，安装通用事务函数。
2. [002_scenario_consumables.sql](sql/002_scenario_consumables.sql) 登记道具 258、259、260、300，若原映射冲突则中止。
3. [003_loot_coins.sql](sql/003_loot_coins.sql) 保留旧金币接口，兼容回滚。
4. [004_scenario_store.sql](sql/004_scenario_store.sql) 增加 `scenario_ledger` 与 `scenario_apply`，限定金币、四种道具、单次扣减与关联退款。

本机游戏账号 `bingsang_coins_game` 可连接目标库、使用专用 schema、执行上述受限接口。它不能直接读写账户、库存、事件表，不能执行通用 `apply`。游戏进程不负责创建角色、执行迁移或修改监听、认证和防火墙。

开服后运行 `csol_coin_status`，正常空闲时包含 `last=verified pending=0 engine=present`。命令报告最近一次结果并触发下一次异步检查。若账本标识不符，保留原配置和待办，核实原库。备份数据库、角色及服根的 `.bingsang-coins`，只允许服务账号和运维访问。中断时保留 `.bingsang-coins.installing`。不要把这些目录放到下载站、玩家端或源码仓库。

## 已配置的外部服务

安装包保留显式服务配置。已有外部账本由维护者单独迁移。外部路径和同机工具的授权范围有差异，见 [postgres.cpp](postgres.cpp) 与 [runtime_config.cpp](runtime_config.cpp)。

1. 由迁移身份备份并确认目标库。按上面四个脚本的顺序核对表、道具映射、接口及授权。003 和 004 的授权语句引用本机运行角色，外部库须先适配现有角色。用迁移身份比较 `goldcraft_inventory.scenario_ledger()` 与原账本 UUID。四个映射不全时检查将失败。
2. 显式服务模式通过 `scenario_ledger()` 检查账本，执行操作时仍调用通用 `goldcraft_inventory.apply`。运行角色需要目标库 CONNECT、专用 schema USAGE 和上述两个函数的 EXECUTE。应单独限制和审查该角色，避免授予基础表访问权、对象所有权或超级权限。不要向本机安装器创建的角色补授通用接口。
3. 在游戏及下载目录之外建立私有目录。按[配置样例](config.example.json) 设置 `enabled`、数字 `hostAddress`、账本标识、libpq 服务名和相对 outbox 路径。四种道具使用固定资产名，`itemBindings` 保持空数组。按[服务样例](pg_service.example.conf) 配置服务，远程连接启用证书校验，凭据保存在私有文件。
4. 在开服环境中设置绝对路径 `GOLDCRAFT_CSO_PERSISTENCE_ROOT`、`PGSERVICEFILE`、`PGPASSFILE`。显式设置优先于同机自动发现。确认引擎认证接口、数据库状态、真实拾箱与道具消耗，并在重连、换图和重启后复核同一账号。

## 账号、拾箱和消费

- 认证来自引擎 `GoldCraft.SteamApproval001`。服务端核对已批准 SteamID64、槽位、userid 和连接代次。名字、客户端自报信息以及仅建立网络连接均不能证明身份。拒绝未批准、局域网、机器人和代理身份。认证撤销或断开时旧回执不能作用于下一位玩家。原生批准来源为 ReHLDS 的 `CSteam3Server::OnGSClientApprove`。
- 账本首次访问时按账号锁串行初始化。258、259、260、300 分别代表 30% 恢复、全恢复、个人复活和回合重置。每种初始 10 个。已有库存仅补缺少的种类，0 也属于已有记录。初始化完成后通过 `scenario_started` 防止重复发放。
- 个人箱保留金币，独立 10% 概率额外随机一种道具加 1。同一拾取事件把金币和可选道具放在同一个事务中，重试复用事件与抽取结果。公共箱不参与额外道具抽取。持久化金币的本人通知只在实际确认且原连接仍有效时发出。
- 单一后台工作线程负责数据库、待办文件和重试。主线程限量提交与接收结果。请求进入内存队列后仍需等待待办落盘，`Durable` 表示文件写入、刷新和原子重命名成功。此后可以移除拾取物。数据库确认后才显示入账余额。停库期间保留待办，恢复后同一事件只入账一次。尚未落盘的纯内存请求无法保证跨断电保存。
- [道具服务](../scenario/core/scenario_consumables.cpp) 在提交扣减前检查条件，收到结果时复核连接、生命、关卡、使用资格和重试阶段。确认有效后，主线程认领并同步尝试应用一次。条件失效或效果明确拒绝时，使用原扣减引用发起一次补偿。重复回执不重复使用或退款。
- 正常停服时清理已确认扣减。效果不明、崩溃后恢复的未确认扣减留待人工核账。PostgreSQL 事务和游戏内存效果不能作为同一个原子事务提交。重启不会自行复活或擅自退还。保留 outbox 与日志，避免覆盖待办或在多个实例间共享该目录。

## 实现细节

### 引擎身份

`Identities::Approve` 只允许从服务端 Steam 认证成功通知调用。入参是原生服务器已批准的 SteamID64、槽位、userid 和每次连接递增的代次。拒绝 LAN、BOT、代理与非公开宇宙个人账号。`Life` 在实际生命或玩法使用上下文变化时更新，角色/死亡/重生不更改账户。所有数据库结果在主线程用完整 `Owner` 检查。断开槽位只撤销对应连接代次，不能影响后来进入该槽位的玩家。

不能用名称、userinfo、客户端报来的 SteamID、`ClientConnect` 或对 `GETPLAYERAUTHID` 字符串的解析代替认证成功通知。代码对应关系如下。

- `external/ReHLDS/rehlds/engine/pr_cmds.cpp::PF_GetPlayerAuthId` 读取客户端网络身份并格式化。没有确认 Steam approve 回调已经通过。
- `external/ReHLDS/rehlds/engine/sv_main.cpp::SV_GetIDString_internal` 会产生 LAN/PENDING 标记。仅非空字符串仍不构成认证证据。
- `external/ReHLDS/rehlds/engine/sv_steam3.cpp::CSteam3Server::OnGSClientApprove` 在账号和重复 ID 检查通过后记录批准。
- 对应 deny/kick/disconnect 必须撤销批准。`IGameClient::IsFullyConnected` 是网络连接状态，不是 Steam 认证成功证明。

引擎的 `GoldCraft.SteamApproval001` 接口向 GameDLL 提供当前槽位、userid 和连接代次的批准证明。GameDLL 验证接口版本和批准状态，再查询账号。开启持久化但缺少该接口或真实认证时，金币余额与拾取处于不可用状态。

### 主线程与后台

一个进程只创建一个 `Worker`。它跨换图、断开、角色切换和死亡重生存活。仅退出进程时析构和 join。所有 libpq、文件读写和重试在这个后台线程。`Submit/Poll/Acknowledge` 只尝试获取短队列锁，不等待锁或数据库。满队列返回 Busy。主线程每帧限量 Poll，不在后台使用任何 edict、CBasePlayer、引擎 API 或游戏回调。

创建时传入私密配置解析后的数字 `hostAddress`、libpq `service`、本库独立 `ledger UUID` 和绝对 outbox 目录。`enabled` 默认为 false，地址/ledger 为空时不开启。后台使用固定的参数化查询。不拼接玩家输入 SQL，也不打印 libpq 原始错误文本。连接和查询有独立时限/停止标志，SQL 另设 statement/lock timeout。凭据在操作员私有 service/passfile 中。不增加密码 cvar，不把密码放命令参数、日志、报告或源码。

## 构建和验证

使用 `tools/Build-CSOLServerCheckpoint.py` 和工作区的 x86 静态 PostgreSQL 依赖。可用 `--postgres-root` 指定依赖前缀。仅当图模式的开发构建 `--map-coins-only` 不适合作为永久库存发行版。

隔离回归包括 `tests/csol-persistence` 的身份、并发、事件幂等、补偿和后台队列检查，以及道具、掉落和公共补给的生产逻辑测试。R13f 实测空库安装、旧币库升级、并发初始化、库存耗尽后重启不补、断库恢复和游戏回滚。独立空服加载了正式模块，拾取测试用受控引擎身份和真实 PostgreSQL 18。正式服的真人认证、多人及 HUD 联测另行记录。
