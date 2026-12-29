# 大灾变金币与四种永久道具

同一个 PostgreSQL 账本保存已认证 Steam 账号的拾箱金币和四种道具。M 首页显示已入账余额。局内购买现金独立计算。未配置持久化的服沿用当图金币，先前换图时已经丢失的余额无法追溯恢复。

## 同机 PostgreSQL 18

已安装 R15 的服主请使用 [R15a 增量包及旧库升级说明](../../../../docs/release-20261229-r15a.md)。历史 ZIP 部署见 [R13g 的首次授权、版本选择和回滚说明](../../../../docs/release-20261225-r13g.md)。

部署旧版完整 ZIP 时，将它解压至服根以外，使用开服账号运行 `Install-Coins.cmd` 并选择包含 `Start.cmd` 的服根。默认使用回环端口 5432。初次建库或首次接入自动补字段时，按提示在本机隐藏输入管理员密码。以后普通补列随服务端更新，使用 `Update-Server.cmd` 即可。游戏进程始终只用受限账号。

新库由工具建立专用数据库、无登录权的所有者和受限游戏账号。R13d 旧币库先核验集群、角色、账本标识及登录，再在一个事务中补齐道具和字段接口。R13e 和 [R13f](../../../../docs/release-20261224-r13f.md) 保留已安装的记账函数，只添加字段接口。已有来源不明的同名库或角色时中止。

[生成器](../../../../tools/coin-store/schema.py) 按以下顺序组合迁移，由[安装器](../../../../tools/coin-store/setup.cpp) 在专用所有者身份下一次执行。

1. [001_inventory.sql](sql/001_inventory.sql) 建立账本、账号、库存和事件，安装通用事务函数。
2. [002_scenario_consumables.sql](sql/002_scenario_consumables.sql) 登记道具 258、259、260、300，若原映射冲突则中止。
3. [003_loot_coins.sql](sql/003_loot_coins.sql) 保留旧金币接口，兼容回滚。
4. [004_scenario_store.sql](sql/004_scenario_store.sql) 增加 `scenario_ledger` 与 `scenario_apply`，限定金币、四种道具、单次扣减与关联退款。
5. [005_scenario_fields.sql](sql/005_scenario_fields.sql) 安装受限的 `scenario_fields` 函数，撤销公共执行权限。安装器仅预览字段清单，服务端首次连接时才登记版本。
6. R15a 的本机新库在上述步骤后执行 [002_coin_debit.sql](sql/002_coin_debit.sql)，使金币支持扣款与关联退款。已安装的旧库按下述流程原地升级。

本机游戏账号 `bingsang_coins_game` 可连接目标库、使用专用 schema、执行上述受限接口。它不能直接读写账户、库存、事件和版本表，不能直接改表或执行通用 `apply`。游戏进程不创建角色，不修改监听、认证和防火墙。

开服后运行 `csol_coin_status`，正常空闲时包含 `last=verified pending=0 engine=present`。命令报告最近一次结果并触发下一次异步检查。若账本标识不符，保留原配置和待办，核实原库。备份数据库、角色及服根的 `.bingsang-coins`，只允许服务账号和运维访问。中断时保留 `.bingsang-coins.installing`。不要把这些目录放到下载站、玩家端或源码仓库。

## 弹药附魔支付

R15 的累计包和增量包都只包含原来的本机安装流程。旧账本可继续入账，购买附魔还需要开通操作 5 和 6。**R15a 一键更新器已包含这项迁移。** 用原服根运行 `--plan`。同机账本若返回 `coinUpgradeRequired=true`，先备份数据库、角色、`.bingsang-coins` 和各实例的待办，停止其他共用账本的实例。双击 R15a 更新器，核对服根，确认备份后按 Y 回车。已授权的本机安装在托管服务停止后升级。已就绪的账本只做检查。即使游戏文件全部为最新版，更新器仍会核验本机账本。

游戏启动、自动补字段和原 R15 安装器均不会安装扣款。如果使用外置库或管理员手工维护，需在原安装完成后单独执行 [002_coin_debit.sql](sql/002_coin_debit.sql)。序号仅标识功能，同机库必须在 001 至 005 之后执行。若重新安装了旧版 `apply` 或 `scenario_apply`，开服前重新核验并补齐支付接口。保留原账本 UUID、角色和各服的独立待办目录。

手工维护同机库时，先停用共用账本的所有实例，核实备份和目标库。使用可切换到 `bingsang_coins_owner` 的运维身份，在连接到 `bingsang_coins` 的 psql 会话中执行下列命令。示例假设 psql 工作目录是迁移脚本目录。脚本自行开启并提交事务，不要再外套事务。

```sql
\set ON_ERROR_STOP on
SET ROLE bingsang_coins_owner;
\i 002_coin_debit.sql
RESET ROLE;
```

外部库使用本库实际所有者身份，在现有通用库存及所需道具映射安装完成后执行相同文件。脚本仅更新已存在的受限入口，保留现有授权。不要向游戏角色授予所有者身份、表访问权或额外的通用函数权限。升级后运行 `csol_coin_status` 触发异步检查，稍后再次查看 `last=verified` 与 `debit=ready`。检查在后台执行，`debit=unavailable` 时禁止金币支付。未迁移的旧库仍可领取原有单箱至多 1000 金币和可选道具。迁移后单箱含点金加成最高 1150 金币。

- 同图临时余额沿用拾箱记账。每次支付同步核对本人、关卡、回合和余额。业务拒绝即原额返还，保留期间产生的新拾箱收入。
- 持久模式在账号行锁内执行扣款。每笔在途购买只允许一次游戏效果。收到成功回执时重新核验认证、生命、地图、回合与报价，任意条件失效或发放失败都按原事件原额退款。断线导致结果未知时，玩家当次操作结束，后台继续核对原事件。每次重试使用同一退款编号。
- 游戏进程重启会清除内存中的附魔。未确认发放的持久金币扣款在下次启动后重放原事件，已扣成功则自动按原额退回，收到退款确认才清理原待办。普通道具仍按原有人工核账流程处理。待办目录必须跨重启保存。若出现 `compensation unconfirmed` 或持续 `pending`，保留原待办并核查账本、迁移版本及权限。
- 回退旧服务端前暂停新的支付，待所有实例的扣退待办完成并备份。旧进程无法读取操作 5、6 的待办。迁移保留原拾箱与道具接口，回退程序无需删除已有交易或倒退事件约束。

[安装器回归](../../../../tests/csol-coin-store/upgrade.py) 使用原 R15 工具在隔离库建账，比较迁移前后的原始记录与私有文件，并检查占用拒绝、全新安装、重复执行及已知的部分升级状态。[隔离库测试](../../../../tests/csol-persistence/coin_debit.py) 使用工作区内 PostgreSQL 18 工具，在新建的 `build` 子目录内验证迁移、受限权限、16 并发扣退及重启重放。[SDK 场景](../../../../tests/csol-coin-store/wallet_sdk.py) 另需使用当前版本的 `drop_sdk.cpp` 测试程序及只读资源目录。这些测试均使用随机回环端口和临时 SCRAM 身份，结束后停止并清理各自的测试实例。

## 新增普通字段

开发时在 [scenario_fields.hpp](scenario_fields.hpp) 的 `ScenarioFields` 数组末尾追加一条 `表名.字段名.类型`，随新版 `mp.dll` 和安装器一起构建。清单由二进制提供，服主无需维护 SQL。表名限 `account`、`item`、`event`。新列以 `mp_` 开头，后接一个小写字母和至多 43 个小写字母、数字或下划线。支持 `int4`、`int8`、`bool`、`text`、`uuid`、`timestamptz`。新增列允许空值且无默认表达式，读取方须兼容旧行的空值。首项固定为原有的 `account.scenario_started.bool`，含首项共最多 64 项。

[后台连接](postgres.cpp) 在启动和断线重连时先验证本机账本 UUID 和四种道具映射，之后才允许[工作线程](worker.cpp)回放待办。数据库用事务级锁串行处理多个服的连接，按顺序核对 `schema_version.mp_fields` 中的已登记前缀和实际列类型。首次创建这项登记并核对旧发放标志。新字段与登记在同一事务中提交。再次开服只核对，正常交易复用已通过检查的连接。

同名冲突、清单删除或重排、已登记字段丢失、旧发放标志异常都拒绝整批更新。发生错误时保留待办及原账本。排查 `last=rejected` 时先核对包和账本版本、只读检查及权限。锁超时或临时断线由后台重试。恢复正确库及权限后可用 `csol_coin_status` 触发立即复查。回退游戏文件不删除数据库字段，优先恢复与库中清单兼容的服务端。删列、改类型、非空约束、数据回填和接口改动需单独评审迁移。

[字段回归脚本](../../../../tests/csol-persistence/scenario_fields.sql) 仅用于已安装上述五个脚本的隔离初始库。它在事务内切换到游戏角色，覆盖六种类型、只读探测、重名、错误账本、降级、权限及失败回滚。执行结束回滚测试数据。

[同步启动测试](../../../../tests/csol-persistence/field_concurrency.py) 要求单独的 `goldcraft_persistence_test` 测试库，已安装 001 至 005 且从未开服。指定工作区 `--psql`、回环测试端口 `--port` 和 `--confirm-isolated-test-database`，测试连接使用私有 passfile。它把四条游戏角色连接同时挡在事务锁之前，检查此时没有连接持有版本表读锁，再验证首次登记、追加两列、重复启动无写入。测试会在隔离库留下字段。

## 已配置的外部服务

安装包保留显式服务配置。已有外部账本由维护者单独迁移。外部路径和同机工具的授权范围有差异，见 [postgres.cpp](postgres.cpp) 与 [runtime_config.cpp](runtime_config.cpp)。

1. 由迁移身份备份并确认目标库。按 001 至 004 的顺序核对表、道具映射、接口及授权。同机专用的 005 不用于此路径。003 和 004 的授权语句引用本机运行角色，外部库须先适配现有角色。用迁移身份比较 `goldcraft_inventory.scenario_ledger()` 与原账本 UUID。四个映射不全时检查将失败。
2. 显式服务模式保持原有权限契约，不调用同机自动补列接口。它通过通用 `goldcraft_inventory.apply` 在事务内核对账本并执行操作。运行角色需要目标库 CONNECT、专用 schema USAGE 和通用函数的 EXECUTE。应单独限制和审查该角色，避免授予基础表访问权、对象所有权或超级权限。不要向本机安装器创建的角色补授通用接口。
3. 在游戏及下载目录之外建立私有目录。按[配置样例](config.example.json) 设置 `enabled`、数字 `hostAddress`、账本标识、libpq 服务名和相对 outbox 路径。四种道具使用固定资产名，`itemBindings` 保持空数组。按[服务样例](pg_service.example.conf) 配置服务，远程连接启用证书校验，凭据保存在私有文件。
4. 在开服环境中设置绝对路径 `GOLDCRAFT_CSO_PERSISTENCE_ROOT`、`PGSERVICEFILE`、`PGPASSFILE`。显式设置优先于同机自动发现。确认引擎认证接口、数据库状态、真实拾箱与道具消耗，并在重连、换图和重启后复核同一账号。

## 账号、拾箱和消费

- 认证来自引擎 `GoldCraft.SteamApproval001`。服务端核对已批准 SteamID64、槽位、userid 和连接代次。名字、客户端自报信息以及仅建立网络连接均不能证明身份。拒绝未批准、局域网、机器人和代理身份。认证撤销或断开时旧回执不能作用于下一位玩家。原生批准来源为 ReHLDS 的 `CSteam3Server::OnGSClientApprove`。
- 账本首次访问时按账号锁串行初始化。258、259、260、300 分别代表 30% 恢复、全恢复、个人复活和回合重置。每种初始 10 个。已有库存仅补缺少的种类，0 也属于已有记录。初始化完成后通过 `scenario_started` 防止重复发放。
- 个人箱保留金币，独立 10% 概率额外随机一种道具加 1。同一拾取事件把金币和可选道具放在同一个事务中，重试复用事件与抽取结果。公共箱不参与额外道具抽取。持久化金币的本人通知只在实际确认且原连接仍有效时发出。
- 单一后台工作线程负责数据库、待办文件和重试。主线程限量提交与接收结果。请求进入内存队列后仍需等待待办落盘，`Durable` 表示文件写入、刷新和原子重命名成功。此后可以移除拾取物。数据库确认后才显示入账余额。停库期间保留待办，恢复后同一事件只入账一次。尚未落盘的纯内存请求无法保证跨断电保存。
- [道具服务](../scenario/core/scenario_consumables.cpp) 在提交扣减前检查条件，收到结果时复核连接、生命、关卡、使用资格和重试阶段。确认有效后，主线程认领并同步尝试应用一次。条件失效或效果明确拒绝时，使用原扣减引用发起一次补偿。重复回执不重复使用或退款。
- 普通道具在正常停服时清理已确认扣减。效果不明、崩溃后恢复的未确认道具扣减留待人工核账。PostgreSQL 事务和游戏内存效果不能作为同一个原子事务提交。重启不会自行复活或自动退还道具。保留 outbox 与日志，避免覆盖待办或在多个实例间共享该目录。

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

一个进程只创建一个 `Worker`。它跨换图、断开、角色切换和死亡重生存活。仅退出进程时析构和 join。所有 libpq、文件读写和重试在这个后台线程。`Submit/Poll/RefundCoinDebit/Acknowledge` 只尝试获取短队列锁，不等待锁或数据库。满队列返回 Busy。主线程每帧限量 Poll，不在后台使用任何 edict、CBasePlayer、引擎 API 或游戏回调。

创建时传入私密配置解析后的数字 `hostAddress`、libpq `service`、本库独立 `ledger UUID` 和绝对 outbox 目录。`enabled` 默认为 false，地址/ledger 为空时不开启。后台使用固定的参数化查询。不拼接玩家输入 SQL，也不打印 libpq 原始错误文本。连接和查询有独立时限/停止标志，SQL 另设 statement/lock timeout。凭据在操作员私有 service/passfile 中。不增加密码 cvar，不把密码放命令参数、日志、报告或源码。

## 构建和验证

使用 `tools/Build-CSOLServerCheckpoint.py` 和工作区的 x86 静态 PostgreSQL 依赖。可用 `--postgres-root` 指定依赖前缀。仅当图模式的开发构建 `--map-coins-only` 不适合作为永久库存发行版。

隔离回归包括 `tests/csol-persistence` 的身份、并发、事件幂等、补偿和后台队列检查，以及道具、掉落和公共补给的生产逻辑测试。R13g 另已验证旧库一次授权、并发补列、重启免写、离线待办恢复和旧版拒绝未识别的字段版本。R13f 实测空库安装、旧币库升级、并发初始化、库存耗尽后重启不补、断库恢复和游戏回滚。独立空服加载了正式模块，拾取测试用受控引擎身份和真实 PostgreSQL 18。正式服的真人认证、多人及 HUD 联测另行记录。
