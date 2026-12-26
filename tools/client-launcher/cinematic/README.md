# 冰桑启动器 · 雨巷

动态首页与特感海报独立。保留原有字标和静态海报。动态首页与九尺寸图标共用同一只黑猫的形象。新片采用近距离斜后方跟拍，画稿和音频均在制作阶段离线处理。

## 雨中的黑猫图标

使用回眸原画的近景重绘。输入为透明的正方形 RGBA 图，当前原稿 1254×1254。眼睛、双耳与下颌水珠的坐标固定在这张原稿上。更换构图时需要先调整 `portrait_size` 和 `tiny_eyes`。Windows 资源和 WPF 窗口使用同一个 `launcher.ico`。边长 64 像素及以下加强眼睛与红色水珠，16、20、24 像素另有逐像素的瞳孔和高光。打包会逐档回读比对。

```bash
python tools/client-launcher/icon.py --cat --source "$ART_ROOT/art10/coraleye.png" --output "$stage/icon/launcher.ico"
python tests/client-launcher-ui/verify_rain.py --icon "$stage/icon/launcher.ico"
LAUNCHER_ICON="$stage/icon/launcher.ico"
```

## 原画和动画

- `stage.py` 在 Blender 中记录 480 帧的正交机位、四肢、肩、髋、尾和头部朝向。它导出动作参考和时间表。最终画面由二维绘制器生成。
- `kitten.py` 选取 36 张转头补绘，连同原画的两个端点共 38 个头部角度。用耳尖、下颌和面颊的实际位置对位。停步时使用完整回望原画，眨眼局部替换七档眼睑。前腿用 12 张画稿，后腿用 18 张。每张腿稿以实际趾尖和肢体轴为锚点，沿动作表逐帧摆放。部分画稿会连续使用几帧，躯干和尾巴保留原画图层。480 帧均为独立合成的画面。
- `rainwalk.py` 合成跟拍、水面倒影、远近雨丝、落水和行尸的脚步。原画放在输出目录同级的 `art`，需要 `alley.png`、`alleyrear.png`、`eyelid.png`、`cleanstreet.png` 和 `alleyplate.png`。`eyelid.png` 按四列两行切格。
- 新补绘在同级 `art9` 目录。三列两行的转头稿文件名为 `turn01`、`turn23`、`turn34`、`bridge01`、`bridgenape`、`bridge12`、`bridgeprofile`、`bridge23`、`bridge34`。单行六张的腿稿为 `front9`、`reach9`、`hind9`、`roll9`、`swing9`、`extend9`。全部使用 PNG。各格的确切选取顺序和对位在 `TURN`、`FORE` 和 `HIND` 中。
- `foley.py` 按同一动作表剪辑实录。猫爪用湿地触水拟音，靴底叠加涉水与踩石声。动态首页默认开启环境音，右侧扬声器按钮和设置页可保存静音选择。播放器在恢复播放时按当前时间点旋转立体声采样。
- `pack.py` 生成 `scene.frames` 和 `poster.jpg`。WPF 在后台用 WIC 解码并提交冻结的图像。游戏初检锁与播放独立。

## 按成片配音

整镜头动画用剪辑确定的落脚表。逐帧查看足掌触及水面的时刻，记录在按播放顺序排列的 JSON 数组中。每行依次为从 0 开始的画格序号、脚名、画面中的 x 和 y 像素坐标、音量倍率。坐标原点在 1440×810 画面的左上角，左右按观察者所见标记。前爪用 `front-L`、`front-R`，后爪用 `hind-L`、`hind-R`，靴子用 `boot-L`、`boot-R`。范围为 0 至 479 帧，增益大于 0 且不超过 2。

```bash
python tools/client-launcher/cinematic/foley.py "$stage" "$ART_ROOT/field" --contacts "$stage/contacts.json"
python tests/client-launcher-ui/verify_rain.py --foley-only
```

新版只剪取实际涉水的靴声，用较轻的湿砾石声表现猫爪，左右声像跟随接触点。雨声在片尾以等功率交叉淡化接回开头。跨过接缝的脚步保留完整声尾。剪辑结果写入 `artwork/rain.wav`，`cues.json` 另记各次剪辑在实录中的起始标记。未指定 `--contacts` 时仍按旧动作表还原原有版本。

## 录音来源

以下 Freesound 录音页面均标为 CC0。制作时使用公开的高质量 MP3 试听文件，先转为 44100 Hz、双声道、16 位小端 PCM WAV，以录音编号命名。录音和生成物不随源码分发。

| 编号 | 录音 | 用途 |
| --- | --- | --- |
| 81731 | [silencyo](https://freesound.org/people/silencyo/sounds/81731/) | 村庄石板路夜雨 |
| 583756 | [Bia12](https://freesound.org/people/Bia12/sounds/583756/) | 雨靴涉水 |
| 816017 | [qubodup](https://freesound.org/people/qubodup/sounds/816017/) 剪辑自 [Fission9](https://freesound.org/people/Fission9/sounds/521590/) | 登山靴踩石板 |
| 149245 | [conleec](https://freesound.org/people/conleec/sounds/149245/) | 湿砾石表面的轻触声 |

## 从内部制作材料构建

需要 Blender Python 模块、Pillow、NumPy、OpenCV、skia-python 和准备好的画稿。先将对应的 `street.jpg`、`masthead.png`、`night.png`、`section.jpg` 放入新建的 `$stage/artwork`。以下命令在 Git Bash 中执行。

```bash
renderer=tools/client-launcher/cinematic
stage="$ART_ROOT/take"
"$BLENDER_PYTHON" "$renderer/stage.py" "$stage"
python "$renderer/rainwalk.py" "$stage"
python "$renderer/foley.py" "$stage" "$ART_ROOT/field"
python "$renderer/pack.py" --frames "$stage/exposures" --output "$stage/artwork" \
  --icon "$LAUNCHER_ICON" --fps 60 --quality 77 --poster-frame 190
python tests/client-launcher-ui/verify_rain.py "$stage"
```

将成品目录交给 [Build.sh](../README.md#从源码构建)。逐帧检查和真实窗口测试见 [WPF 验证说明](../../../tests/client-launcher-ui/README.md)。

## 历史街区版和静态海报素材

使用 Python 3.11+、Pillow、NumPy、OpenCV 和本机可用的 Impact 字体。原画、纹理、字体、图标、逐帧图像、视频和 EXE 均不随源码分发。下面路径以内部工作区的 `build/client-launcher-edition` 为基准。角色分块和坐标对应本版画稿，替换构图需要重新标定。

| 目录 | 文件 | 用途 |
| --- | --- | --- |
| `art/plates` | `gign.png`、`leader.png`、`workers.png`、`horde.png` | 守卫和前后排尸群分层 |
| `exhibition` | `avenue.png`、`rescue.png` | 动态首页的住宅街区和重型感染者 |
| `exhibition` | `panorama.png`、`cover-defense.png` | 海报扩图和中央细节原画，均为 1536×1024 |
| `exhibition` | `scream.png` | 1024×1024 红眼尖牙骷髅原图 |
| `art/paper` | `rough_plaster_broken.jpg`、`concrete_wall_003.jpg`、`concrete_floor_worn_001.jpg` | 表面纹理和字标磨损 |

纹理来自 Poly Haven 的 [Rough Plaster Broken](https://polyhaven.com/a/rough_plaster_broken)、[Concrete Wall 003](https://polyhaven.com/a/concrete_wall_003) 和 [Concrete Floor Worn 001](https://polyhaven.com/a/concrete_floor_worn_001)。字标使用最后一张。确切输入哈希保存在内部 `verify/render-street-inputs.sha256`。
