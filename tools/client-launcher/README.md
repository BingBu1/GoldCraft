# 冰桑启动器

Windows 10/11 x64 启动器。WPF 界面、背景短片、MetaHook 安装资源和 .NET 运行时都在一个 `冰桑启动器.exe` 中。电脑无需另装视频解码器、Python 或 .NET。

2026.11.08.2 起支持长期更新协议：同一个启动器自动获取核心 DLL、配套符号目录和 shader，以及新增插件的加载顺序。35 项协议/最终 EXE/旧记录迁移检查、15 项 WinPS 安装器、9 项发布预检及52项原回归通过；正式服入服仍单独验收。原游戏资产由服务器既有 FastDL 提供，Minecraft 整合包独立管理。

2026.12.26.10 使用血雨中的异色瞳黑猫图标。窗口、侧栏、设置页与 EXE 共用九种尺寸的图稿。动态首页近距离跟拍穿过尸群的黑猫。它边走边回眸，眨眼后避开一只踏进水坑的靴子。8 秒循环，1440×810，每秒 60 帧。超宽窗口在标题侧延展雨巷，保留原画全高。

动态首页默认播放录制的脚步与夜雨。右侧扬声器按钮和设置页的「环境音」开关同步。左侧「特感海报」保留静态插画。两页共用右下角的服务器选择和启动按钮。右侧可隐藏标题，按 Esc 恢复。

旧版会在初检后保存默认静音值，无法区分用户选择。首次迁移旧记录时开启一次声音，此后主动静音会一直保留。播放失败时首页会提示检查输出设备。

首次打开遵循 Windows 动画偏好。关闭系统动画时可在动态首页点播放，或在设置中打开「首页动画」。失焦、最小化、切页、安装或准备启动时暂停画面和环境音。

## 启动器自身更新

玩家首次从旧渠道迁移时，关闭原启动器，将新版 EXE 放到可写目录，沿用原游戏目录。支持自更新的版本在启动时检查程序版本，设置页可手动重试。新版下载并验证成功后自动重启。检查失败或下载取消时保留当前程序。初检和更新时锁定游戏入口。

程序更新使用独立的 `app.json`。当这个入口返回 404 时，设置页提示服务器未发布程序版本，游戏组件仍走原有的 `manifest.json`。

服主先部署支持程序更新路由的房间服务。在已有签名渠道使用同一安装基线与本地签名密钥，每次更换程序内容都提高四段版本号。以下命令只生成本地发布目录。

```bash
python tools/client-launcher/publish_app.py --exe "$RELEASE_EXE" --bundle "$BASELINE_JSON" \
  --private "$SIGNING_KEY_PATH" --output build/launcher-channel/cs/launcher-public
```

将输出的 `parts` 合入服务端的 `cs/launcher-public/parts`，确认所有块可读后再原子替换 `app.json`。保留游戏组件清单、旧块和其他发布文件。仅服务端需要这两项更新数据。密钥文件始终留在签名机。旧入口失效时，先通过可达渠道交付一次新版。

### 在已有房间服启用更新

[R14b 累计包](../../docs/release-20261226-r14b.md) 自带 2026.12.26.9。已安装该包的房间服可以直接用 2026.12.26.10 的发布工具在线更新启动器，保留游戏清单 2026122601。使用上一版发布工具会发放它内置的版本，后续发版要使用新版本配套工具。

在服务器电脑运行 `冰桑启动器发布工具.exe`，选择包含 `RoomHost.exe` 和 `Start-Rooms.cmd` 的目录。预检会显示目标目录、四段启动器版本、待补分块和保留的游戏序列。确认后开始发布。该工具不需要安装签名私钥。玩家只拿 `冰桑启动器.exe`。

首次启用只接受核对过的 R14 宿主和启动脚本。**已有对局会结束**，请选维护时段。程序先检查签名、游戏清单、全部程序分块和整包哈希，并验证房间服务身份。运行中的大厅按项目的 `Lifecycle.ps1` 正常停止，用 `Start-Rooms.cmd` 恢复。原来停服则保持停止。如果替换失败，只有原宿主和清单都恢复并通过自检后才重启。恢复不完整时保持停服，原文件留在 `.bingsang-current-update/launcher-http-v1`。不识别的宿主、其他渠道和较低版本会被拒绝。

已支持独立更新的大厅可以在运行中发布。先写入并验证缺少的 `parts`，最后原子替换 `app.json`。原清单和各版分块保留给正在下载的玩家。发布不改变 `manifest.json`、`blobs`、游戏 DLL、房间配置、端口或数据库。若程序更新入口经过另一个 HTTP 转发服务，还须确认该服务转发程序清单与分块。

操作机可以在 Git Bash 使用以下参数。无参数双击时会先显示确认窗口。预检不停止服务，不写目标目录。

```bash
"$ROOM_PUBLISHER" --plan "$SERVER_ROOT"
"$ROOM_PUBLISHER" --apply "$SERVER_ROOT"
# 首次更换宿主后需要继续停服时使用
"$ROOM_PUBLISHER" --apply "$SERVER_ROOT" --no-restart
```

签名机先按上节执行 `publish_app.py`，再将新签发的目录、同一 EXE 和已核实的宿主交给打包器。构建仅访问旧 R14 归档中的文件操作助手和许可声明。用独立新目录保存每次成品，不把任何签名凭据带到服务器。

```bash
python tools/client-launcher/server/build.py --exe "$RELEASE_EXE" --bundle "$BASELINE_JSON" \
  --channel build/launcher-channel/cs/launcher-public --host "$ROOM_HOST" \
  --r14 "$R14_ARCHIVE" --output build/launcher-operator-next
```

## R14 房间版

启动器 2026.12.25.1 搭配签名清单 2026.12.25.2。旧启动器会尝试直连单服，进入房间需要换用本次的单文件 EXE。已安装的玩家仍然选择原游戏目录，不清空按键或账号。详见[房间运行说明](../../docs/rooms.md)和[累计包说明](../../docs/release-20261225-r14.md)。

## 玩家使用

1. 正常打开 Steam 并登录。
2. 打开启动器等待 MetaHook 初检。未找到游戏时，进入设置并选择含有 `hl.exe`、`hw.dll`、`cstrike` 的目录，也可选择其 `cstrike` 子目录。
3. 首次使用时在设置中安装 MetaHook。在初检、手动校验、安装、修复和启动前更新期间，启动入口全部锁定。
4. 从服务器页选中目标，再点「启动游戏」。最多可收藏 24 个地址，支持编辑或移除收藏。启动器校验签名并安装必要文件，使用 `-bsrooms` 把解析后的 IPv4 入口交给游戏，先打开房间大厅。
5. 选房或创建房间。非房主点击准备，房主点击开始。单人可直接开始。专服确认开局后才连接。游戏内断开会回大厅，点「返回主菜单」可返回 CS，再从「房间大厅」进入。

现有组件仍沿用 2026.11.08.2 引入的更新协议。此后本协议下的 DLL、目录、shader 和新增插件更新继续通过同一个 EXE 获取。
已安装且完整的 2026.11.08.1 组件可直接点击启动；更旧或缺文件的安装先点击“安装 MetaHook”修复。

默认服每 20 秒刷新名称、地图和人数，也可手动刷新。收藏的地址用于进入目标大厅，需支持本版房间协议。深色窗体只显示玩家需要的状态；不提供下载地址设置，也不在错误信息或用户偏好文件中显示、保存下载地址。服务器更换下载入口时，由服主重新生成启动器。网络请求的目的地址仍可通过抓包发现，界面隐藏不等于地址保密；更新真实性依靠签名和文件白名单。

安装保留原有 `config.cfg`、账号、按键和无关插件，合并 MetaHook 插件顺序及库搜索路径。旧 CPU 别名可能优先于新 DLL 加载，因此会备份并移除本包管理的过时别名。安装与更新最多保留两份完整备份；写入使用独立临时文件和原子替换，不原地修改硬链接。

| 提示 | 处理 |
| --- | --- |
| 选择兼容的 CS 版本 | 本包校验原始 `hw.dll` 和 `client.dll`，不适配未知第三方游戏版本 |
| 尚未安装或需要修复 | 点击安装；完整校验通过前不会启用启动 |
| 服务器尚未发布启动器更新 | 服主需部署配套引擎和 `launcher-public`，旧 FastDL 可用不代表新接口已启用 |
| 更新基线不兼容 | 检查服主是否使用同一安装基线和更新协议；普通 DLL/符号目录/shader 变化不应重新生成 EXE |
| 目录没有写入权限 | 选择可写游戏目录，或由玩家自行以管理员身份运行启动器 |
| 请先退出 CS | 当前目录的游戏仍在运行，先正常退出再更新 |

网络失败、签名错误、文件损坏或版本倒退都会停止本次启动。不会悄悄绕过检查启动旧插件。无有效 Authenticode 证书的发行包可能显示 Windows 未知发布者提示；更新清单采用独立的 RSA 签名验证。

默认服地址来自已验证的签名清单。选择收藏时使用收藏地址。每次启动都重新解析 IPv4，再将数值 IP 和原游戏端口交给 MetaHook。不会把 HTTP 地址、状态接口地址或查询端口用作游戏目标，也不固定某次解析出的 IP。解析失败、没有 IPv4 或用户取消时停止启动。

如果整文件响应长度正确而内容校验失败，启动器自动用 512 KiB 分段重试一次；每段必须返回正确的 206、范围和总长度，完成后再次校验完整文件 SHA-256。错误分段或仍然不匹配的文件不会安装，也不写入新的版本记录。这适用于核心白名单中的所有 DLL。

## 服主启用共用 HTTP

不增加监听端口或穿透隧道。在包含新路由的 ReHLDS 引擎上，`launcher-public` 放在 **`cstrike` 的同级目录**。对于现有双服包就是 `GoldCraft-Servers/cs/launcher-public`，不是 `cstrike/launcher-public`。

如其他管理工具需要状态 JSON 中的游戏地址，可在现有 `server.cfg` 中设置实际公网游戏地址（以下为格式示例，启动器通过签名清单取得连接地址，此项并非启用的必要条件）：

```text
gc_launcher_game_address "游戏服务器的公网域名:端口"
```

沿用原来的 `mc_http_download`、`mc_http_bind`、`mc_http_port`、`mc_http_public_url`；公网 TCP 隧道仍指向现有 HTTP 监听端口。首次替换引擎要正常停服、备份、再启动。协议2复用已有路由，发布 DLL 和配套资源签名清单时不需重编或重启引擎。

| GET 路径 | 内容 |
| --- | --- |
| `/goldcraft/launcher/v1/status.json` | 引擎主线程每秒更新的服务器在线状态、名称、地图、人数和游戏地址 |
| `/goldcraft/launcher/v1/app.json` | 带签名的启动器版本、总长度、程序摘要和分块目录，最大 32 KiB |
| `/goldcraft/launcher/v1/parts/<sha256>.bin` | 单个程序分块，最大 4 MiB |
| `/goldcraft/launcher/v1/manifest.json` | 签名 DLL 清单、加载顺序和压缩配套资源 |
| `/goldcraft/launcher/v1/blobs/<sha256>/<文件名>.dll` | 按内容哈希命名的不可变 DLL |

普通地图下载沿用原有资源白名单。单服保留原有喷漆下载路由。房间服务在共用 TCP 入口提供更新和活动地图下载，个人喷漆通过游戏内通道传输。两个入口都不提供目录浏览。

可用环境变量 `GOLDCRAFT_LAUNCHER_ROOT` 在进程初始化前指定发布目录，用 `GOLDCRAFT_LAUNCHER_GAME_ADDRESS` 设置游戏地址。相对目录以服务进程工作目录为基准。禁用原 HTTP 下载策略也会关闭启动器端点。

## 制作和发布下一次核心更新

以下命令在开发工作站的 PowerShell 7 执行。服主提前在本机设置 `BINGSANG_GAME_ADDRESS`（游戏连接地址）与 `BINGSANG_DOWNLOAD_URL`（既有下载入口，路径以 `/goldcraft/` 结尾），不要将真实入口写入面向玩家的说明。签名私钥仅保留在工作站并另行安全备份，不能复制到发布目录、服务器包或 Git。

```powershell
./tools/client-launcher/Publish-Update.ps1 `
  -Bundle ./build/client-launcher-20261101/assets-01/bundle.json `
  -Runtime ./sandbox/cs-client-b/Half-Life `
  -Output ./build/client-launcher-next/launcher-public `
  -PrivateKey ./.tools/launcher-signing/release-private.pem `
  -Sequence 2026110102 -Version '2026.11.01.2' `
  -GameAddress $env:BINGSANG_GAME_ADDRESS
```

将生成目录中的新 `blobs` 先上传，再原子替换 `manifest.json`。保留旧哈希文件，避免正在更新的玩家下载到一半失效。发布脚本检查静态资源合同和基础游戏哈希、DLL x86 架构、精确核心白名单、文件长度及递增版本号。不能给需要新 shader、EXE 或其他新资源的 DLL 沿用旧资源合同；这类更新需重新制作启动器。

R14 签名清单管理 21 个插件和库 DLL、266 个配套资源以及 12 个插件的加载顺序。`CSOLSupport.dll` 位于插件目录，`RoomLink.dll` 只作为动态库由前者加载。R13g 完整安装升级至房间版时仅这两个 DLL 有变化。`MetaHook.exe`、Steam、基础 `hw.dll`/`client.dll`、SDL、账号、配置、模型及 Minecraft JAR 均不属于在线 DLL 更新范围。MetaHook 核心位于初装内置的 `MetaHook.exe`，现有运行包没有独立 `MetaHook.dll`。

更新包采用 RSA-3072/SHA-256/PKCS#1 签名，公钥内置 EXE。清单只包含受允许的相对路径、长度和哈希；下载 URL 由客户端推导，服务器清单不能指定任意外部地址。HTTP 可以配合 TCP 隧道使用，完整性和真实性由签名及文件 SHA-256 校验保障。

## 从源码构建

使用 Windows Git Bash、.NET 10 SDK 和 Python 3.11+。制作雨巷短片需要 Pillow、NumPy、OpenCV、skia-python 与已核对的画稿。重建校时表还需要 SciPy。动画复现和鸣谢见 [短片制作说明](cinematic/README.md)。

仅改界面时，优先用 `dotnet "$MANAGED_TESTS_DLL" --extract-bundle "$PREVIOUS_LAUNCHER" build/client-launcher-next/assets` 从已核对的发行版提取 `bundle.json` 和 `payload.zip`。测试工具见 [ManagedTests](../../tests/client-launcher-managed/README.md)。输出必须是新目录。复用原安装基线时直接运行下方第二段构建命令。

只有重做安装基线才运行第一段。使用与待发布 DLL 匹配的隔离 CS 目录、资源包和同一签名体系的公钥。以下命令使用本机已设置的路径和连接变量。

```bash
python tools/client-launcher/package.py \
  --runtime "$ISOLATED_CS_ROOT" \
  --inventory-zip "$CLIENT_INVENTORY_ZIP" \
  --deployed-resource-zip "$DEPLOYED_RESOURCE_ZIP" \
  --public-key "$LAUNCHER_PUBLIC_KEY" \
  --output build/client-launcher-next/assets \
  --server-url "$BINGSANG_DOWNLOAD_URL" --game-address "$BINGSANG_GAME_ADDRESS" --version 2026.11.19.1
```

准备好安装基线和[雨巷画面](cinematic/README.md)后，在 Git Bash 运行以下命令。

```bash
bash tools/client-launcher/Build.sh \
  --bundle build/client-launcher-next/assets \
  --artwork build/client-launcher-next/artwork \
  --intermediate build/client-launcher-next/compile \
  --output build/client-launcher-next/publish --version 2026.12.26.10
```

交付目录只放 `冰桑启动器.exe`。渲染帧、程序及组件构建输入、完整发布记录均保留在内部工作区。

## 实现与验证位置

| 功能 | 源码 | 验证方式 |
| --- | --- | --- |
| 窗口、服务器和启动锁 | `LauncherWindow.xaml.cs`、`LauncherState.cs` | WPF 控件回归，启动调用由测试替身记录 |
| 两幅首页 | `OutbreakScene.cs`、`cinematic/downpour.py`、`cinematic/lettering.py` | [WPF 窗口和逐帧回归](../../tests/client-launcher-ui/README.md)、独立海报与隔离桌面播放 |
| 安装检查和游戏识别 | `Bundle.cs`、`SteamDiscovery.cs` | 安装资源 SHA-256、组件完整性、旧 CPU 别名和 DLL 搜索路径 |
| 签名更新与回滚 | `Updates.cs`、`SafeFiles.cs` | 回环 HTTP、实际签名发行、路径与事务回归 |
| 同端口服务 | `native/engine/launcher_http.cpp` | 原生 socket、路径限制及既有下载隔离回归 |

完整流程为验证本地安装、检查签名更新、只下载变化文件、事务替换和最后复核，再调用 MetaHook。静态画面或背景播放状态均与启动许可无关。

## 2026.11.08.1 静态资源配套修复（历史协议1）

符号目录、shader 等固定资源有变化时，必须同时发布新单文件启动器和新 bundleId 的签名清单。
旧启动器只允许在线更新核心 DLL，不能用 DLL 更新代替固定资源安装。
玩家退出 CS 后，换用新 EXE，选择原目录并点击“安装 MetaHook”修复，再启动游戏。

`refresh_bundle.py` 从实际旧 EXE 提取的完整库存重新准备资源，验证旧 ZIP 全 SHA、
当前核心发布清单、所有符号目录审计、基础游戏身份和插件顺序，并拒绝未审新增资源。
保留原签名公钥和连接配置。旧版构建脚本曾支持指定中间目录和版本，
编译缓存直接复用工作区目录，不复制源码。

服务器配套工具位于 `tools/launcher-contract-hotfix`，包含完整 19 DLL 与签名清单，
只更新启动器下载目录。真实旧载荷到新 EXE 的安装/HTTP 升级回归在
`tests/client-launcher-upgrade`；其中包括 Windows 临时文件占用重试和等待期间外部修改拒绝。
短暂占用仅对 32/33/1175 错误重试，每次尝试前重新验证事务字节，仍使用原子替换与回滚。

## 长期更新发布（协议2，当前默认）

保留 2026.11.08.2 使用的 `bundle.json` 作为稳定安装基线。以后更新运行目录中的 DLL、
专用 gamedata 或 shader 后，运行 `Publish-Update.ps1` 并递增 `-Sequence`；默认协议已为2。
不要重新运行 refresh_bundle 来生成新的 bundleId。发布器从实际 plugins.lst 收集插件 DLL、
从 metahook/dlls 收集依赖；基础19项必须保留，新增插件不受19项数量限制。
新插件的加载顺序及 gamedata 与 DLL 一起签名。普通未管理的玩家插件、按键与账号配置保持。

```powershell
./tools/client-launcher/Publish-Update.ps1 `
  -Bundle ./build/launcher-managed-20261108/assets/bundle.json `
  -Runtime ./sandbox/cs-client-b/Half-Life -Output ./build/client-release/launcher-public `
  -PrivateKey $env:BINGSANG_SIGNING_KEY -Sequence 2026110803 -Version 'next' `
  -GameAddress $env:BINGSANG_GAME_ADDRESS
python ./tools/client-launcher/managed_package.py `
  --publication ./build/client-release/launcher-public --output ./server-packages/client-release-next
```

服务器运行生成包中的 Update-Server.cmd。它验证全部签名和DLL，先放完整blob，最后原子更换清单；
已有更高版本或同序号不同内容拒绝覆盖。恢复只用于管理员恢复服务状态，
已升级客户端仍拒绝较低序号，正式修复应发布新序号。

配套资源范围是 `cstrike/metahook/gamedata/*.json`（递归）、`cstrike/metahook/shaders` 和
`cstrike/renderer/shader` 的 glsl/fsh/vsh/h。发布完整集合，因此可移除已管理且未被外部修改的旧资源。
每个 gzip 解压受长度限制并校验 SHA；签名清单总大小不得超过现有 HTTP 的1MiB，
当前264项原始约2MiB、整份签名清单690489字节。超限发布会明确拒绝，不能静默漏文件。
地图、模型、字体、大纹理、MetaHook.exe/SDL 等 bootstrap 文件及引擎 ABI 更换不属于此配套更新范围。

安装记录保存并重新验签完整在线合同，启动校验使用新合同而非旧内置资源SHA。
DLL、配套文件、加载顺序、移除项和签名记录在同一事务内提交；失败或取消不启动游戏。
修复在线版本不重置已安装序号，也不把新DLL覆盖回内置旧版。
实现 `ReleasePolicy.cs` / `Updates.cs` / `Bundle.cs`；回归在 `tests/client-launcher-managed`。
历史协议1可显式使用 `-ProtocolVersion 1`，它仍严格拒绝静态资源改变。

## 只打包变化的 DLL

`managed_package.py` 可附加 `--baseline <上一版签名manifest.json>` 生成增量包。
它只省略路径、SHA和长度均与该基线一致的DLL；完整新资源合同和旧基线签名仍在包内。
服务器必须已有对应基线发布，更新器先验基线签名、全部复用blob的SHA和长度，
缺失/损坏或版本不符时在任何载荷写入前停止。当前版本重复安装可修复包中提供的新blob；
若缺少被省略的旧blob，须先补齐基线包。省略 `--baseline` 仍生成完整包。

例如0802→0803的ParallelDownload增量包只含1个201216字节DLL，复用19个旧核心；
266项符号目录/shader全部在新签名清单中，玩家已有2026.11.08.2启动器无需更换EXE。

## HTTP 入口迁移

状态查询和签名更新共用内置 HTTP 入口；游戏服在线不代表旧入口仍然可用。
管理员可通过私有 RCON 只读查询 `sv_downloadurl`、`mc_http_public_url` 核对当前入口，
再分别验证 `launcher/v1/status.json` 和签名 `manifest.json`。RCON 密码不进入启动器。

`retarget.py --previous <原assets目录> --output <新assets目录> --server-url <新入口> --version <显示版本>`
可生成仅更换入口及显示版本的构建输入。它先核验完整嵌入资源，保留 bundleId、公钥、
原安装记录及文件清单，并以硬链接复用不可变 ZIP。随后用现有项目构建新的单 EXE。
入口不会显示在窗体或错误提示中。

当旧入口彻底失效时，已有 EXE 无法从该入口取得迁移信息，需要分发一次新 EXE；
这与普通 DLL／目录更新不同。后续 DLL 仍由同一个签名更新协议自动获取，无需重装组件。
回归 `tests/client-launcher-retarget` 检查打包边界；受管测试的 `--live-endpoint` 模式
从实际交付 EXE 读取资源，在隔离目录验证旧安装、正式 HTTP 下载、签名及游戏地址解析，
不启动游戏、不修改正式服或原版安装。

## 组件校验通过后启动失败

从启动器 2026.11.19.1 起，红字会显示发生错误的阶段以及 Windows 或 HTTP 错误码。玩家可以把这条提示截图发给服主。最近一次错误的版本、阶段、异常代码和方法名也会保存在 `%LOCALAPPDATA%\BingSangLauncher\last-error.txt`。

Windows 返回 740 时，启动器会用同一个 MetaHook.exe、游戏目录和参数交给系统打开。玩家可以在 Windows 确认框中继续或取消。普通启动直接运行游戏。

启动器兼容带 UTF-8 BOM 的 JSON 更新清单和本机备份记录。损坏的备份记录会保留，错误提示会点明 `transaction.json`，便于服主定位。
