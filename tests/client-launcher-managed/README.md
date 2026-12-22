# 长期更新协议验证

只更换界面和画面时，可用 `ManagedTests --extract-bundle <已核对的发行 EXE> <新目录>` 提取内嵌的 `bundle.json` 和 `payload.zip`。该模式使用 `ShippedBundle.Read` 读取单文件，要求输出目录尚不存在。重新打包后再提取一次，逐字节比较两个文件以确认安装基线未变。内部资源和连接配置留在本地，不随源码发布。

ManagedTests 直接编译产品安装、下载、签名验证和事务代码。使用同一 bootstrap/bundle，
在真实 loopback HTTP 上连续更新两轮 DLL、符号目录及 shader，新增和撤销一个插件；
验证重复更新、腐坏修复、不退回内置旧 DLL、签名与路径限制、失败下载和事务中途失败回滚。

参数：新 build 输出目录；可选随后四项为最终启动器 EXE、隔离基础游戏目录、
实际签名发布目录、构建 assets 目录。此模式只读解析最终 EXE 内嵌资源，
完整安装后使用真实签名发布，并记录 EXE 更新前后同 SHA。不会执行任何游戏。
最后还可追加旧协议1发布目录，先应用真实旧签名记录，再升级协议2，验证无需重新安装。
obj/bin 必须用 MSBuild 参数放在工作区 build。

`test_publisher.py --output <新build目录>` 检查新 DLL/目录仍用同一基线、新插件集合、
符号索引不配套、静态 bootstrap 改动、错误引擎/x64、shader 名称和生成缓存排除。
Windows 服务器更新器复用 `tests/client-launcher-upgrade/test_server_update.py --managed` 的实际 WinPS5.1 测试。

真实签名发布之间的窄升级检查：`ManagedTests --publication-upgrade <新输出> <已交付EXE> <隔离运行目录> <旧发布目录> <新发布目录> <预期DLL下载数>`。
它安装原内嵌资源，经过真实旧/新签名HTTP更新，核对所有DLL和资源、插件顺序与EXE身份，
不会执行游戏；用于验证新增插件无需更换启动器。

`test_incremental_server.py --package <增量包目录> --baseline <旧完整发布目录> --output <新输出>`
以真实WinPS5.1验证增量包，包含基线缺失/损坏前置拒绝，以及完整发布后的回滚和幂等边界。
