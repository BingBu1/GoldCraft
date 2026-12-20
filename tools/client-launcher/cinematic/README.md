# 冰桑启动器 · 二维动态主视觉

2026.12.20.4 回到第二版原画的暖色闸门和近景防线。标题利用左侧暗部，警笛头与左右两侧特感留在主画面，选服和启动键靠右下。布局参考[《绝区零》官方 PC 安装指南第 4 页](https://act.hoyoverse.com/zzz/e20240416-pdf/OS/PC/RU.pdf)。画面和图标沿用冰桑启动器本地画稿。

## 动作与播放

- 领头感染者和警笛头的喇叭从静帧单独分层。近处尸群有错开的探身与起伏，警笛头俯身摆臂，SCP-096 从抱头姿势抬起上身，SCP-682 探头张颚，暗处笑魇有头部和嘴部运动。
- 前景 GIGN 的轮廓与补底分离。枪口闪光跟随瞄准和后坐位置，曳光沿当时的方向分四帧飞离枪口。后排守卫有压低身体的动作。本版没有为后排设计独立射击。
- 当前画幅为 1440×810。288 帧以每秒 24 帧循环，共 12 秒，无声。暂停显示无闪光静帧，恢复时从原播放位置继续。用户可以在程序内覆盖 Windows 的动画设置。切换页面、失焦、最小化、安装或准备启动时暂停。

这些动作用于启动器。源码发布仅包含渲染器、打包器和说明。画稿、图标、视频和 EXE 单独保存在工作区。

## 复现 2026.12.20.4

需要 Python 3.11+、Pillow、NumPy 和支持 `cv2` 的 OpenCV。三张同构图画稿分别提供常态、枪口火光和前景守卫移除后的背景。按文件名对应，不适用于新版构图或其他绘画。

```bash
art=build/client-launcher-2d/art
stage=build/client-launcher-next

python tools/client-launcher/cinematic/living_poster.py \
  --master "$art/native-053424-e38bc198.png" \
  --firing "$art/native-052408-cf8bd9a2.png" \
  --clean "$art/native-053518-b843262e.png" \
  --output "$stage/frames"

python tools/client-launcher/cinematic/pack.py \
  --frames "$stage/frames" --output "$stage/artwork" \
  --icon build/client-launcher-2d/icon/launcher.ico --poster-frame 0
```

仅查动作时，可用 `--frames 0,12-15,70,96,140,166,194,218,270,287`，完整打包需渲染全部帧。`composition.json` 记录画稿哈希、单帧各部位位置和曳光坐标。`assets-report.json` 记录嵌入资产的尺寸和哈希。将 `artwork` 交给 `Build.sh`。重新生成图标时，使用 `icon.py --source <透明裂骨画稿> --output <输出ICO>`。工具输出 16～256 像素的九个图标尺寸。

此前采用多个独立角色画稿的 `painted_scene.py` 保留用于复现旧版，其素材布局与本版不同。
