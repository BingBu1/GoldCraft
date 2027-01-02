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

每个目录放一套原文件并保留相对路径。v、p、w 对应第一人称、他人手持和掉落。Source 1 读取 MDL 44–49、配套 VVD、DX90.VTX 或 VTX、VMT 和 VTF。Source 2 读取展开的 VMDL_C 及 VMAT_C、VTEX_C 等编译依赖。VPK 目录卷和分卷放在槽位根。单一入口自动识别，多入口按 v_、w_、p_ 槽位匹配唯一同前缀模型。匹配有歧义时用 model.json 指定入口。已知单张替代色图可指定 diffuse。

```json
{"source":"models/weapons/example.mdl","diffuse":"custom.png"}
```

可选 meshes 数组指定 Source 2 网格名。body 指定要替换的目标身体组，从 0 开始。方向判断不正确时设置 sourceAxes 和 targetAxes，两者各用两个带符号的轴号表示枪口方向和上方，1、2、3 对应 X、Y、Z。例 [3,1] 和 [-2,3]。

正常启动房间大厅后先完成转换，再准备各房间和 HTTP 清单。玩家直接进服。查看 .bingsang-rooms/source-models/report.txt，首次失败查看 .bingsang-rooms/model-error.txt。有匹配的已验证旧版本时，转换失败沿用旧结果。移除相应槽位目录、重启大厅可恢复原模型。原文件与缓存位于下载根目录外。

更新客户端 CSOLSupport 和服务端 ModelTools 后，新生成的模型带有独立绘制数据。服务器保留既有动作、事件和判伤。客户端直接读取支持的 Source 1 单刚性网格，其他网格使用服务器整理的浮点坐标、UV 和最多四个骨骼权重。适配的 VTF 7.2+ 二维 DXT1、DXT3、DXT5 使用原始压缩块及 mip 层，其余基础色使用 RGB。普通角色和感染者沿用目标动作，命中盒按主导骨骼的局部顶点重算。兼容几何仍受 Studio 的身体组、顶点和调色板限制。

## 第一人称原动画

在 SourceModels/v_skullaxe/model.json 中可指定 L4D2 消防斧和手臂。示例使用 51° 视角。填写本机原文件的相对路径，模型和两套配套资源均由服主提供。

```json
{
  "source": "models/weapons/melee/v_fireaxe.mdl",
  "view": {
    "arms": "models/weapons/arms/v_arms_mechanic_new.mdl",
    "fov": 51,
    "sequences": {
      "idle": "a_idle_01",
      "draw": "@deploy",
      "slash_start": "@swing_e_w",
      "slash2": "@swinghard_n_s"
    }
  }
}
```

view 路径直接读取两套原 MDL、VVD 和 VTX。按同名骨骼绑定手臂，按原始帧率插值播放服务器从 MDL 解出的绝对动作轨道。sequences 左边是目标模型序列名，右边是原模型的动画轨道名。未绑定和已结束的动作回到 idle。支持 v49 单身体单模型下的多个网格和条带组、至多 128 骨的内嵌绝对动作，要求 VVD 无顶点修正表。arms 可省略。此方式沿用槽位的 HUD、武器音效、判伤与攻击冷却。光照来自当前地图。多帧 VTF 按 VMT 中 AnimatedTexture 的帧率播放。支持半透明、加色、颜色乘数、法线与基础自发光。每个分发文件上限 64 MiB。

## Source 1 材质光照

先更新玩家的 CSOLSupport.dll，再更新 ModelTools 中的 source1.py、draw.py 和 viewmodel.py。重启房间大厅，导入器根据脚本摘要重建缓存。新版可读 V1、V2 和 V3 绘制段。旧绘制段沿用原有高光，使用 VMT 光照需要重新导入。

V3 按材质读取 Phong 指数和遮罩、菲涅耳、边缘光、明暗渐变、漫反射指数和自发光色。env_cubemap 使用当前 BSP 的 skyname 六面贴图，支持单独的环境菲涅耳范围与指数。第一人称按相机朝向把反射向量转回世界坐标。天空盒缺面时跳过环境反射。地图局部反射探针、原生动作图和动态血迹仍待适配。

本机实测使用 L4D2 基础包的消防斧和 mechanic 手臂。上例要求 @deploy 与 @swinghard_n_s 为绝对轨道，遇到更新包的增量轨道会拒绝该绑定。

构建工具时按 tools/source_models/bundle.py 中的名称和 SHA-256 准备五个压缩包，运行 python tools/source_models/bundle.py <归档目录> <新建的ModelTools目录>。社区测试来源包括 H-H JuiCeMaN — HEAD HUNTERS 的 CS:S Russian SSO、zazish 的 CS:GO Bare Hands 和 sponxy 基于 ThreadedMetal 制作的 CS2 Laser Mine。测试资产仅供本地验证。
