# 冰桑启动器窗口与启动锁验证

`Program.cs` 操作启动器实际 WPF 控件、窗口和更新代码。测试游戏目录中使用占位文件，进程回调只记录目标地址。HTTP 服务绑定回环地址，用临时签名和受控响应验证取消、错误签名、损坏下载、修复及重复启动。测试不执行 CS。

先用 [Build.sh](../../tools/client-launcher/README.md#从源码构建) 构建。将 `COMPILED_LAUNCHER_DLL` 指向中间目录 `bin/Release/net10.0-windows/win-x64/冰桑启动器.dll`，不要把发行 EXE 当作程序集。每项运行使用一个全新的工作区测试目录。

```bash
out="$(cygpath -am build/client-launcher-next/ui-tests)"
dotnet build tests/client-launcher-ui/LauncherUiTests.csproj -c Release -r win-x64 \n  "-p:LauncherAssembly=$COMPILED_LAUNCHER_DLL" \n  "-p:BaseIntermediateOutputPath=$out/obj/" "-p:BaseOutputPath=$out/bin/"
ui="$out/bin/Release/net10.0-windows/win-x64/LauncherUiTests.dll"
dotnet "$ui" "$out/layout" --design-screens
```

## 街区画面回归

用 NumPy 和 OpenCV 对照绘制时的 `composition.json` 和最终 `scene.frames`。该检查面向街区版的镜头时序。它逐帧解码 JPEG，校验 21 发曳光从发射姿态出发、连续五帧向前飞行，并检查对应位置的亮度、16 帧抛壳轨迹以及首尾帧亮度变化。梳理画面时若刻意改动射击编排，应同步更新这项镜头测试。

```bash
stage=build/client-launcher-next
python tests/client-launcher-ui/verify_street.py \n  "$stage/frames/composition.json" "$stage/artwork/scene.frames"
```

## 窗口与启动检查

- 默认模式覆盖初检、复检、安装、修复、签名更新与取消复核。检查启动按钮和实际调用入口，确认通过后只按选中目标启动一次。检查收藏的添加、编辑、去重、移除和跨重启恢复，以及首页和动画偏好的保存。
- 对动态首页和静态海报分别检查 956×634、1248×720、1366×768、1536×864、1920×790、1920×1080、3440×1440、3840×2160。核对画面覆盖、标题留白、角色位置、状态与按钮边界。再解码全部 288 帧，比较重型感染者头部与手套、前排冲锋者、守卫和枪口附近的像素。
- `--design-screens` 额外输出开火、弹道、隐藏标题、海报、选服、编辑和设置等截图。服务器页的测试地址为示例，未连接到该地址。
- `--raw-preview` 将 1248×720 的 WPF 合成帧以每秒 24 帧、BGRA、无声格式写到标准输出，诊断写到标准错误。出现重复帧会失败。可用下方命令生成便于查看的 MP4。
- `--real-time` 必须在名称以 `BingSangUiTest-` 开头且不是输入桌面的 Windows 隔离桌面启动。临时偏好开启动画，阻塞组件初检并记录 12.7 秒内的帧号、时间、CPU 时间和托管分配量。核对实际窗口跨过循环首尾且保持启动锁，再验证快速切页、静止海报、隐藏与恢复标题、暂停、失焦和最小化。用 `real-time-receipt.json` 评估提交节奏，离线 MP4 不代表窗口帧率。

```bash
set -o pipefail
dotnet "$ui" "$out/film" --raw-preview | \n  ffmpeg -f rawvideo -pix_fmt bgra -s 1248x720 -r 24 -i - \n    -an -c:v libx264 -pix_fmt yuv420p -movflags +faststart "$out/preview.mp4"
```

发行 EXE 的 `--render-preview <新 PNG 路径>` 可在无窗口模式直接复核嵌入画面。搭配全新的 `--data-root`，`--preview-page` 可选 `play`、`play-expanded`、`poster`、`servers` 和 `settings`。`--preview-time` 以秒为单位，只控制动态页。可另传 `--preview-width` 和 `--preview-height`。预览模式不触发 Steam 自动查找和在线检查，按钮显示初始锁定状态。
