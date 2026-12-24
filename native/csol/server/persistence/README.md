# 大灾变战利品金币持久化

战利品拾取已接入异步 PostgreSQL 账本，M 首页显示当前 Steam 账号的已入账余额。没有配置持久化的本地服使用当图余额。配置启用时，箱子等后台持久化待办文件落盘后消失，数据库确认后更新余额。金币兑换、购买和账号仓库不在本次接线内。

## R13d 本机安装

在专服电脑解压到服根以外的独立目录。用平时启动服务器的 Windows 账号运行包内的 `Install-Coins.cmd`，指向有 Start.cmd 的服根。默认连接同机 PostgreSQL 18 的回环端口 5432，首次在本机隐藏输入管理员密码。不要在聊天或命令行填写密码。

建库工具只创建专用数据库、无登录权限的所有者和仅能调用金币接口的运行账号。迁移来自 [基础表](sql/001_inventory.sql) 和 [受限接口](sql/003_loot_coins.sql)。正式运行配置放在服根的私有目录 `.bingsang-coins`。该目录和数据库必须同时备份，禁止放进下载目录、同步到玩家端或纳入源码。重跑时核对原有账本，保留原账号与余额。未知同名库或角色会被拒绝。

开服后在服务端输入 `csol_coin_status`。正常状态含 `last=verified pending=0 engine=present`。命令显示最近一次检查并触发下一次异步核验。只有当前引擎批准的在线 Steam 账号才可领取。局内购买现金独立。升级前已清空的临时余额没有历史账本可恢复。

## 已有外部服务的手动配置

1. 准备 PostgreSQL 18 数据库及受限运行账号。迁移账号执行 [001_inventory.sql](sql/001_inventory.sql)，按文件末尾授予运行账号 schema USAGE 和函数 EXECUTE。用迁移账号查询 `SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton;`，记录本库账本 UUID。
2. 在游戏和下载目录之外创建独立私有目录。把 [配置样例](config.example.json) 复制为 `config.json`，设 `enabled` 为 true，填数字 `hostAddress`、账本 UUID、libpq 的服务名及相对 outbox 路径。金币配置使用空的 `itemBindings`。保存 [服务样例](pg_service.example.conf) 为 `pg_service.conf`，把密码保存到同目录 `pgpass.conf`。服务定义的地址与配置一致，远端使用证书验证。三个文件只向服务账号及运维开放。
3. 在该服启动环境中设置绝对路径 `GOLDCRAFT_CSO_PERSISTENCE_ROOT`、`PGSERVICEFILE`、`PGPASSFILE`。正式服使用启用 `GoldCraftSteamApproval=true` 的 x86 `swds.dll` 和静态链接 PostgreSQL 的 x86 `mp.dll`。用户需通过引擎的 Steam 在线认证。显式服务设置优先。本机配置只在发行目录结构下自动发现，未配置时保留原当图模式。
4. 配套更新 `goldcraft_amxx.dll` 和管理插件并保留服务器现有 `gameplay.json` 的自定义参数。重启后用真实 Steam 玩家验证拾取和 M 余额，再退出重连并重启专服核对同一账号的余额。保持 outbox、账本 UUID 和服务配置指向同一个库。


## 身份

`Identities::Approve` 只允许从服务端 Steam 认证成功通知调用。入参是原生服务器已批准的 SteamID64、槽位、userid 和每次连接递增的代次；拒绝 LAN、BOT、代理与非公开宇宙个人账号。`Life` 在实际生命或玩法使用上下文变化时更新，角色/死亡/重生不更改账户。所有数据库结果在主线程用完整 `Owner` 检查；断开槽位只撤销对应连接代次，不能影响后来进入该槽位的玩家。

不能用名称、userinfo、客户端报来的 SteamID、`ClientConnect` 或对 `GETPLAYERAUTHID` 字符串的解析代替认证成功通知。实际仓库依据：

- `external/ReHLDS/rehlds/engine/pr_cmds.cpp::PF_GetPlayerAuthId` 读取客户端网络身份并格式化；没有确认 Steam approve 回调已经通过。
- `external/ReHLDS/rehlds/engine/sv_main.cpp::SV_GetIDString_internal` 会产生 LAN/PENDING 标记；仅非空字符串仍不构成认证证据。
- `external/ReHLDS/rehlds/engine/sv_steam3.cpp::CSteam3Server::OnGSClientApprove` 在账号和重复 ID 检查通过后记录批准。
- 对应 deny/kick/disconnect 必须撤销批准。`IGameClient::IsFullyConnected` 是网络连接状态，不是 Steam 认证成功证明。

引擎的 `GoldCraft.SteamApproval001` 接口向 GameDLL 提供当前槽位、userid 和连接代次的批准证明。GameDLL 验证接口版本和批准状态，再查询账号。开启持久化但缺少该接口或真实认证时，金币余额与拾取处于不可用状态。

## 主线程与后台

一个进程只创建一个 `Worker`。它跨换图、断开、角色切换和死亡重生存活；仅退出进程时析构和 join。所有 libpq、文件读写和重试在这个后台线程。`Submit/Poll/Acknowledge` 只尝试获取短队列锁，不等待锁或数据库；满队列返回 Busy。主线程每帧限量 Poll，不在后台使用任何 edict、CBasePlayer、引擎 API 或游戏回调。

创建时传入私密配置解析后的数字 `hostAddress`、libpq `service`、本库独立 `ledger UUID` 和绝对 outbox 目录。`enabled` 默认为 false，地址/ledger 为空时不开启。后台使用固定的参数化查询；不拼接玩家输入 SQL，也不打印 libpq 原始错误文本。连接和查询有独立时限/停止标志，SQL 另设 statement/lock timeout。凭据在操作员私有 service/passfile 中；不增加密码 cvar，不把密码放命令参数、日志、报告或源码。

### 拾取

服务器给同一拾取源生成一次随机 `EventId`，重复 Touch 必须复用，不能每次 Touch 都换 ID。以当前批准身份创建 `CreditCoins` 或已经核实的 `CreditItem` 请求。`Queued` 只是内存排队，不是拾取成功；拾取物应被当前交易锁定，直到收到该事件的 `Durable`。

`Durable` 表示独立文件完成写入、`FlushFileBuffers` 与原子 rename，才可移除对应拾取物并显示“奖励已保存，等待结算”。`Finished/Applied` 才是数据库已确认金额；它与“已进入待办”提示不能混淆。数据库离线时文件继续保留并重试，重启后读取。磁盘失败、Busy 或身份未批准时不能删除拾取物或显示已入账。未到 Durable 的进程崩溃不算已确认拾取，无法承诺将纯内存事件跨断电保存。

同一源的跨用户 Touch 也必须锁定为一个服务器事件；SQL 的全局事件键会拒绝更换 SteamID 或金额后的重放。账户状态使用数据库 revision 排序，旧异步快照不应覆盖较新 HUD 数量。

### 道具使用（不授予 R13d 游戏账号）

只有实际原版扣道具时点才提交 `DebitItem`。先核玩法条件并锁定本次使用上下文。数据库 `Applied`、`effectEligible` 和 `EffectClaims::Claim==Granted` 同时成立才允许在主线程同步执行一次玩法；DB 不可用、余额不足、旧生命或旧连接均不能生效。Claim 明确区分 Duplicate、Stale、Invalid 和 Capacity，重复已应用结果不可当作取消而退款。Claim 成功后不要在执行前再次把控制权交给可改变玩家状态的回调。原版具体时点尚未接线。

如果扣除成功但条件已不成立，使用新的服务器事件提交 `RefundDebit`，reference 为原扣除事件，资产、账号和数量必须完全相同；SQL 限制每次成功扣除最多补回一次。补回确认或玩法已经应用后才调用 `Acknowledge` 清理原扣除待办。绝不能对已 Claim/应用的事件再补回。

进程崩溃窗口不能在 PostgreSQL 事务与 GoldSrc 的内存玩法之间做到同一个原子提交。因此重启读取的未确认扣除只用于对账，永远不授予玩法，也不自动退款（否则“已复活但来不及确认”会变成免费使用）。它保留原事件和数据库结果供明确补偿。此边界必须在最终用户提示和运维流程中保留，不能声称跨崩溃的游戏效果恰好一次。正常连接丢失、回执丢失和重连会用相同事件查询，数据库不重复扣除。

## 使用外部服务的通用数据库

操作员确认目标数据库后，用独立迁移身份执行 `sql/001_inventory.sql`。运行账号仅获 schema USAGE 与 apply 函数 EXECUTE；不可拥有表或拥有超级权限。schema 私有，安全定义函数固定 search_path。运行进程不会创建数据库、角色、变更监听地址或开放端口。

SQL 同一事务完成事件去重、账户行锁、数量检查、扣除/增加和结果保存。不同服务器同时消费也会按账户序列化；成功扣除不低于 0。币和物品是 bigint，并限制到可检查的上限。账本 UUID 保证误连接另一数据库时不能重放旧待办。资产名称只接受服务端登记值，空表时不支持道具消费；金币不需要资产条目。

outbox 是独立私有运行目录，不在 FastDL 下，不做硬链接复用。拒绝 reparse 路径、共享文件、损坏记录和同时拥有者；失败不删除记录。它不是可让玩家写入的目录；操作员需按服务账号限制 ACL。最终配置加载器需检查它位于批准的运行根目录。

## 构建与验证

实际 ReGameDLL 构建通过 `native/server/GoldCraft.targets` 接线，使用 `tools/Build-CSOLServerCheckpoint.py --postgres-root <工作区 x86 静态依赖前缀>` 时编译 PostgreSQL 消费者及其依赖。工作区存在标准静态依赖前缀时，检查点构建自动启用 PostgreSQL 并检查成品。无数据库依赖的开发构建可显式传入 `--map-coins-only`，不能作为永久金币发行版。完整 x86 DLL 静态链接已通过。R13d 在独立 ReHLDS 进程检查加载、认证接口和 PostgreSQL 状态，拾箱使用实际游戏逻辑和受控引擎身份，数据库为独立 PostgreSQL 18.4。正式服的真实登录与拾箱另行验收。

回归测试

1. `tests/csol-persistence/main.cpp`：真实身份表、Win32 outbox、后台线程，Store 是受控边界；检查离线奖励跨重启、丢 ACK 后同事件结算、余额不足、重复 effect claim、生命/连接隔离、损坏日志和主线程非阻塞。
2. `tests/csol-persistence/transactions.sql`：明确的 `goldcraft_persistence_test` 数据库，事务最后回滚；验证真实 PL/pgSQL 幂等、冲突、扣除、补偿、金币无消费接口、上限与错误库。
3. `tests/csol-persistence/concurrency.py`：独立 PG18 测试库的 16 并发扣除与 16 重放，使用 workspace psql、私有 service，清理其专用测试记录；不连接未知/正式库。
4. 完整 SDK/认证桥及真实断线、重连、切角、死亡/复活、换图、多人同时拾取，最后验证真实服务端玩法与 HUD。

上述真实数据库用例需要独立测试库。金币以外的道具操作属于后续账号仓库范围。
