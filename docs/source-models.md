# 房间服导入 Source 模型

将与当前服务器配套的 RoomHost.exe 和 ModelTools 目录放在 server-settings.json 同级。Windows x64 运行转换器。每个要替换的槽位在同级 SourceModels 下建一个小写目录。以现有角色、感染者、AK 为例。

```text
SourceModels/
  csol1/
    models/player/ct_gign.mdl
    models/player/ct_gign.vvd
    models/player/ct_gign.dx90.vtx
    materials/models/player/...
  speed_zombi_host/
    models/infected/common_male_clown.mdl
    models/infected/common_male_clown.vvd
    models/infected/common_male_clown.dx90.vtx
    materials/models/infected/...
  v_ak47/
    models/weapons/...
    materials/...
  p_ak47/...
  w_ak47/...
```

每个目录放一套原文件并保留相对路径。v、p、w 对应第一人称、他人手持和掉落。Source 1 读取 MDL 44–49、配套 VVD、DX90.VTX 或 VTX、VMT 和 VTF。Source 2 读取展开的 VMDL_C 及 VMAT_C、VTEX_C 等编译依赖。多模型或 Source 1 VPK 需要在该槽位添加 model.json 指定入口，VPK 目录卷和分卷放在槽位根。已知单张替代色图可指定 diffuse。

```json
{"source":"models/weapons/example.mdl","diffuse":"custom.png"}
```

可选 meshes 数组指定 Source 2 网格名。body 指定要替换的目标身体组，从 0 开始。方向判断不正确时设置 sourceAxes 和 targetAxes，两者各用两个带符号的轴号表示枪口方向和上方，1、2、3 对应 X、Y、Z。例 [3,1] 和 [-2,3]。

正常启动房间大厅后先完成转换，再准备各房间和 HTTP 清单。玩家直接进服。查看 .bingsang-rooms/source-models/report.txt，首次失败查看 .bingsang-rooms/model-error.txt。有匹配的已验证旧版本时，转换失败沿用旧结果。移除相应槽位目录、重启大厅可恢复原模型。原文件与缓存位于下载根目录外。

当前使用游戏已有的内嵌 Studio v10 目标槽位，按同名或对应骨骼重绑默认外形，沿用目标动作、事件、挂点和武器手模。人物命中盒按骨骼局部顶点重算，保留部位及盾盒顺序。限制包括单骨指派、基础色调色板、每块最多 2048 顶点及总共 32 个身体组。复杂着色器、源游戏的动画图及自定义动画集需要另行适配。选用具有完整匹配关节的双足角色和兼容枪型。

构建工具时按 tools/source_models/bundle.py 中的名称和 SHA-256 准备五个压缩包，运行 python tools/source_models/bundle.py <归档目录> <新建的ModelTools目录>。社区测试来源包括 H-H JuiCeMaN — HEAD HUNTERS 的 CS:S Russian SSO、zazish 的 CS:GO Bare Hands 和 sponxy 基于 ThreadedMetal 制作的 CS2 Laser Mine。测试资产仅供本地验证。
