# 冰桑启动器 · 雨巷

动态首页与特感海报独立。保留原有字标和静态海报。动态首页与九尺寸图标共用同一只黑猫的形象。新片采用近距离斜后方跟拍，画稿和音频均在制作阶段离线处理。

## 雨中的黑猫图标

使用回眸原画的近景重绘。输入为透明的正方形 RGBA 图，当前原稿 1254×1254。眼睛、双耳与下颌水珠的坐标固定在这张原稿上。更换构图时需要先调整 `portrait_size` 和 `tiny_eyes`。Windows 资源和 WPF 窗口使用同一个 `launcher.ico`。边长 64 像素及以下加强眼睛与红色水珠，16、20、24 像素另有逐像素的瞳孔和高光。打包会逐档回读比对。

```bash
python tools/client-launcher/icon.py --cat --source "$ART_ROOT/art10/coraleye.png" --output "$stage/icon/launcher.ico"
python tests/client-launcher-ui/verify_rain.py --icon "$stage/icon/launcher.ico"
LAUNCHER_ICON="$stage/icon/launcher.ico"
```

## 2026.12.26.10 连续跟拍

本片使用绘制的起止原画和三个生成的连续动作片段。剪辑时去掉片段交界处重复的端点，共保留 232 张源画格。调整转头时近眼的颜色，补绘闭合眼睑，再按实际运动重新安排中间帧并修整线稿。画格从 0 起算。第 202 帧对齐回眸原画，237 至 242 帧闭眼。左侧靴子在第 338 帧踏水，猫向右避开，尾巴扬起。完整片长 8 秒，输出 480 帧，含生成和插值画面。

### 还原剪辑时序

`shot_timing.py` 接收制作目录内的剪辑单。每段在 `range` 中写第一张与最后一张源画格编号，`duration` 为分配的播放帧数，`keys` 是该段的相对播放帧和相对源图编号。两列都要递增。计时表将下一段首张作为插值终点，避免接点重复停顿。定稿三段各自占 178、167 和 135 帧，偏移量为 −24，原画时间固定为 24、202、369。

使用 NumPy 和 SciPy 执行以下命令，输出文件应为新路径。源画格按四位数 PNG 命名。`spacing.json` 的 `grid` 按画格顺序记录每张的相对时刻并附结束时刻。若剪辑单设有 `observed`，该文件为上一次制作测出的 480 行数据，依次为中间帧的行程比例、可靠点数、四分位距和中位位移。校时器保留指定原画，按跟踪可信度修正其余时间。

```bash
renderer=tools/client-launcher/cinematic
python "$renderer/shot_timing.py" "$stage/cutD.json" "$stage/rebuilt-timing.json"
```

结果中的 `src` 和 `next` 指定两张源画格，`t` 为它们之间的时间比例。该工具只生成时序表。源素材、生成与补帧模型和修线画稿保留在内部工作区。制作完成的画面可直接从下面的定稿步骤开始。

### 完成画面与打包

使用 Python 3.11+，安装 Pillow、NumPy、OpenCV 和 skia-python。准备 `$stage/cutD/clean/0000.png` 至 `0479.png` 的 1440×810 完整连续画面，在 `$stage/artwork` 准备静态页、字标和配图 `street.jpg`、`masthead.png`、`night.png`、`section.jpg`。按下文准备 `contacts.json` 和录音。上文的图标产物作为 `LAUNCHER_ICON`。使用一个新的 `exposures` 目录。

```bash
renderer=tools/client-launcher/cinematic
python "$renderer/downpour.py" "$stage/cutD/clean" "$stage/contacts.json" "$stage/exposures"
python "$renderer/foley.py" "$stage" "$ART_ROOT/field" --contacts "$stage/contacts.json"
python "$renderer/pack.py" --frames "$stage/exposures" --output "$stage/artwork" \
  --icon "$LAUNCHER_ICON" --fps 60 --quality 78 --poster-frame 202
python tests/client-launcher-ui/verify_rain.py "$stage"
```

`downpour.py` 随猫背移动取样轮廓，避开翘起的尾巴，添加 48 组落在毛发上并顺势滑落的血雨。足边水花与音轨共用 45 次猫爪及 17 次靴子的接触点。所有计算均在打包前进行。运行时 WPF 只需在后台解码成片并同步播放环境音。启动器初检和启动锁独立于短片。

## 旧版 2026.12.26.9 的分层画稿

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

连续跟拍版只剪取实际涉水的靴声，用较轻的湿砾石声表现猫爪，左右声像跟随接触点。雨声在片尾以等功率交叉淡化接回开头。跨过接缝的脚步保留完整声尾。剪辑结果写入 `artwork/rain.wav`，`cues.json` 另记各次剪辑在实录中的起始标记。未指定 `--contacts` 时仍按旧动作表还原原有版本。

## 录音来源

以下 Freesound 录音页面均标为 CC0。制作时使用公开的高质量 MP3 试听文件，先转为 44100 Hz、双声道、16 位小端 PCM WAV，以录音编号命名。录音和生成物不随源码分发。

| 编号 | 录音 | 用途 |
| --- | --- | --- |
| 81731 | [silencyo](https://freesound.org/people/silencyo/sounds/81731/) | 村庄石板路夜雨 |
| 583756 | [Bia12](https://freesound.org/people/Bia12/sounds/583756/) | 雨靴涉水 |
| 816017 | [qubodup](https://freesound.org/people/qubodup/sounds/816017/) 剪辑自 [Fission9](https://freesound.org/people/Fission9/sounds/521590/) | 登山靴踩石板 |
| 149245 | [conleec](https://freesound.org/people/conleec/sounds/149245/) | 湿砾石表面的轻触声 |

## 重建旧版分层动画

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
