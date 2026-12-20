# 冰桑启动器 · 二维动态主视觉

首页继承第二版暖色闸门、左侧留白和前景防线的构图。素材是一张清理过人物的二维写实环境画和独立角色画稿。画稿由原生图像生成工具按场景参考制作，然后分别裁切、对位、调色和编排。运行时使用内置的 1440×810、24 FPS、12 秒无声循环。关闭动态背景时显示无枪口闪光的海报静帧。

## 画面和动作

- 尸群分成不同深度的连续队列，五类画稿有不同迈腿和伸手姿势。每个角色按各自路径向镜头推进，水迹和接触阴影随角色移动。
- 警笛头跨步并低身逼近。左侧 SCP-096 从蹲伏抱头转为起身奔跑，右侧 SCP-682 压低身体再张口前扑。笑魇保持在暗处，张嘴并伸手。
- 前景使用 CS 1.6 的 GIGN 和 SAS 角色形象。两人错开开火与压低身体的时机。开火后切入单独画出的抬枪、肩部与持枪手姿势，随后回落。闪光贴在枪口，曳光以开火瞬间的枪口为原点飞离，随后出现抛壳效果。
- 近景与背景由栏杆、建筑、烟雾和遮挡分层。镜头有轻微推拉，角色姿势独立改变。远处密集队列先穿过闸门，暖色逆光沿地面扩散，前景守卫保留冷色轮廓。

这些动作只用于启动器视觉。游戏内的模型、命中和组件更新保持原逻辑。源码发布不包含图片、逐帧输出、图标、游戏二进制或成品 EXE。

## 复现

本机需要 Python、Pillow、NumPy 和 opencv-python-headless。制作使用已有画稿和角色在画幅中的锚点。将已核对的画稿放到 `plates`，其文件名为 `tunnel.png`、`siren.png`、`scp682.png`、`scp096.png`、`smiler.png`、`gign.png`、`sas.png`、`leader.png`、`horde.png`、`workers.png`。素材画幅、裁切和锚点在 `painted_scene.py` 的数据中定义。替换画稿时需重新核对所有锚点。

```bash
python tools/client-launcher/cinematic/painted_scene.py \
  --plates "$ART_INPUTS" --output build/client-launcher-next/frames

python tools/client-launcher/icon.py \
  --source "$TRANSPARENT_SKULL" --output build/client-launcher-next/icon/launcher.ico

python tools/client-launcher/cinematic/pack.py \
  --frames build/client-launcher-next/frames --output build/client-launcher-next/artwork \
  --icon build/client-launcher-next/icon/launcher.ico --poster-frame 164
```

前期检视可以用 `--frames 0,8-11,82,145,164,204,287`。完成后省略选帧参数以取得完整编号。渲染器记录画稿 SHA-256、每帧位置和曳光锚点。打包器核对帧尺寸、连续性和资源体积，并输出文件散列。将打包后的 `artwork` 目录交给 `Build.sh` 即可内嵌。图标覆盖 Windows 的 16～256 像素共 9 个尺寸。
