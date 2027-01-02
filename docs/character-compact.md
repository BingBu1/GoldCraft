# R17e 人物资源精简

本次为可选资源更新，适用于服端 20270101-R17e。与原发布共用游戏程序。150 个编号模型的文件布局改变，服务器按新摘要下发。里昂沿用原件。安装、回退和切换外置下载站时，应让玩家使用相应的预装包。

| 项目 | 原版 | 精简版 |
| --- | ---: | ---: |
| 150 个编号人物 | 1,231,206,336 B | 800,174,264 B |
| 含里昂的 151 个模型 | 1,234,974,384 B | 803,942,312 B |
| 151 个模型的固实 7z | 129,872,961 B | 103,621,841 B |

预装包大小是可选的整包下载量。直接进服仍按缺少的单文件下载。老玩家可在本机生成同样的文件，省去已持有模型的网络传输。模型实际安装空间与压缩包大小分开统计。服务端还会保留原始模型作为回退资料。

## 安装

将服主 ZIP 单独解压到服根外，运行 Check.cmd 并输入服根的绝对路径。使用内置下载时运行 Install.cmd。程序校验原版身份，生成并复核全部输出后按原管理脚本停服、备份、替换和恢复运行状态。重复安装复用现有文件。回退可运行 Restore.cmd。保留同版工具和原服的事务目录。

外置下载站用 Install-Stopped.cmd 或 Restore-Stopped.cmd 保持停服。将角色清单中对应的 150 个文件从服根的 cs/cstrike 同步到下载站，更新缓存后再按原方式开服。恢复原版时同步原件。

玩家退出游戏，在含 hl.exe 的游戏根目录使用 CharacterCache.exe。默认界面允许选择保留旧模型或在新模型校验成功后清理匹配的旧缓存。命令行接受 --plan、--copy、--upgrade 和游戏根目录。只清理单链接的旧 gcr 文件或 cstrike_downloads 中完全匹配的编号人物文件。老式分层缓存只读。缺失资源可由游戏正常补齐。新玩家直接将匹配的 7z 解压到游戏根目录即可。

## 生成与校验

1. 将已转换的、具有 CSEQDTA1 标记的单组人物用 csol_character_pack --extended --allow-unsupported-tracks --compact-tagged OUTPUT INPUT 处理。生成到新目录，保持 models/player 下的相对路径。
2. 用 tests/character-compact/check.cpp 编译 x86 比对器，传入原版和精简版的 models/player 目录。检查真实驻留前缀、每个动作采样通道和末端额外四字节、事件、贴图、蒙皮、骨骼、命中盒、顶点、法线和三角命令。旧版已标记为不支持的 45 条轨道逐字节保留。
3. 用 tools/fastdl/character_catalog.py 依次传入两个 models/player 目录和新建的 character_catalog.inc 路径。按 C++20 编译 tools/fastdl/character_cache.cpp，包含目录使用 native/csol 和生成文件所在目录。Windows x86 使用静态运行库。只有本地验证通过的模型摘要进入转换表。
4. tools/fastdl/character_patch.py 以 --manifest 指定 R17e 累计清单，--original 和 --compact 指定两个 models/player 目录，--packer 指定上面的打包程序，--output 指定新的构建目录。生成的 ZIP 带有独立恢复记录，沿用仓库内的服务启停和原子写入工具。

仅清除没有引用的旧动画区间，在同一轨道内对完全相同的通道复用原始字节。模型数据、归档和编译产物留在本地。运行时继续使用原有文件校验和采样保护。
