# 冰桑启动器 · 街区交火与特感海报

2026.12.22.2 的两个首页共享独立的黑红字标、选服和启动控件。构图参考[《绝区零》官方 PC 安装指南第 4 页](https://act.hoyoverse.com/zzz/e20240416-pdf/OS/PC/RU.pdf)。启动器自身的版式与画稿分别制作。

## 两套画面

- `breakwater.py` 和 `ink.py` 离线合成街区交火。重型消防员感染者转头、张口和挥臂，近景感染者分批冲近，后排人群和烟尘独立移动。守卫的枪口、后坐和瞄准共用同一姿态。每次开火都按当帧的枪口位置与方向绘制焰光，曳光用五帧飞至落点，随后有碎屑和烟气。弹壳有独立的抛物线和旋转。成片 1440×810，每秒 24 帧，12 秒内共 21 发。
- `lettering.py` 处理独立静态海报。把扩图画稿与中央细节稿对齐，保留左右裁切余量，输出 2560×1706 的 `street.jpg`。警笛头、后室笑魇、SCP-682 和 SCP-096 均在这张画上。`section.jpg` 是服务器和设置页的暗色背景。单独绘制的 `masthead.png` 随窗口大小和当前画面调整位置。
- `pack.py` 将动态帧写成 `scene.frames`，并从第 0 帧导出无枪焰的 `poster.jpg` 供暂停和首屏使用。两张静图用途不同，不能用 `poster.jpg` 替代 `street.jpg`。

实际播放由 `OutbreakScene.cs` 在首屏可见后启动。后台线程通过 WIC 逐帧解码，单次等待计时器对齐播放时刻，UI 轮换使用三个可写位图。在海报页、其他页面、失焦、最小化、安装或准备启动时暂停，返回时从原进度继续。启动锁与动画计时互相独立。

## 画稿与依赖

使用 Python 3.11+、Pillow、NumPy、OpenCV 和本机可用的 Impact 字体。原画、纹理、字体、图标、逐帧图像、视频和 EXE 均不随源码分发。下面路径以内部工作区的 `build/client-launcher-edition` 为基准。角色分块和坐标对应本版画稿，替换构图需要重新标定。

| 目录 | 文件 | 用途 |
| --- | --- | --- |
| `art/plates` | `gign.png`、`leader.png`、`workers.png`、`horde.png` | 守卫和前后排尸群分层 |
| `exhibition` | `avenue.png`、`rescue.png` | 动态首页的住宅街区和重型感染者 |
| `exhibition` | `panorama.png`、`cover-defense.png` | 海报扩图和中央细节原画，均为 1536×1024 |
| `exhibition` | `scream.png` | 1024×1024 红眼尖牙骷髅原图 |
| `art/paper` | `rough_plaster_broken.jpg`、`concrete_wall_003.jpg`、`concrete_floor_worn_001.jpg` | 表面纹理和字标磨损 |

纹理来自 Poly Haven 的 [Rough Plaster Broken](https://polyhaven.com/a/rough_plaster_broken)、[Concrete Wall 003](https://polyhaven.com/a/concrete_wall_003) 和 [Concrete Floor Worn 001](https://polyhaven.com/a/concrete_floor_worn_001)。字标使用最后一张。确切输入哈希保存在内部 `verify/render-street-inputs.sha256`。

## 从已准备的画稿重建

在项目根目录用 Git Bash 执行。使用新的输出目录，保留验收所用的母版和收据。

```bash
art=build/client-launcher-edition
stage=build/client-launcher-next
renderer=tools/client-launcher/cinematic

python "$renderer/breakwater.py" \n  --art "$art" --plates "$art/art/plates" --output "$stage/frames"

python tools/client-launcher/icon.py --scream \n  --source "$art/exhibition/scream.png" --output "$stage/icon/launcher.ico"

python "$renderer/pack.py" --frames "$stage/frames" --output "$stage/artwork" \n  --icon "$stage/icon/launcher.ico" --fps 24 --quality 85 --poster-frame 0

python "$renderer/lettering.py" --art "$art/exhibition" \n  --paper "$art/art/paper/concrete_floor_worn_001.jpg" --output "$stage/artwork"
```

只看分镜时，可给 `breakwater.py` 加 `--frames 0,8,9,10,11,12,27,62,96,131,287` 并指定单独输出目录。完整打包需要编号 0～287 的连续帧。`composition.json` 记录绘制输入、枪口、角色关键点和弹道，`assets-report.json` 记录动图序列、首帧和图标的哈希。图标含 16、20、24、32、40、48、64、128、256 像素九档。

将 `$stage/artwork` 和安装基线交给 [Build.sh](../README.md#从源码构建)。[WPF 窗口回归](../../../tests/client-launcher-ui/README.md)分别检查离线逐帧输出和真实桌面播放。旧脚本 `living_poster.py` 和 `painted_scene.py` 不参与本版构建。
