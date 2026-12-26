# 冰桑启动器窗口与启动锁验证

`Program.cs` 操作启动器实际 WPF 控件、窗口和更新代码。测试游戏目录中使用占位文件，进程回调只记录目标地址。HTTP 服务绑定回环地址，用临时签名和受控响应验证取消、错误签名、损坏下载、修复及重复启动。测试不执行 CS。

先用 [Build.sh](../../tools/client-launcher/README.md#从源码构建) 构建。将 `COMPILED_LAUNCHER_DLL` 指向中间目录 `bin/Release/net10.0-windows/win-x64/冰桑启动器.dll`，不要把发行 EXE 当作程序集。每项运行使用一个全新的工作区测试目录。

```bash
out="$(cygpath -am build/client-launcher-next/ui-tests)"
dotnet build tests/client-launcher-ui/LauncherUiTests.csproj -c Release -r win-x64 \
  "-p:LauncherAssembly=$COMPILED_LAUNCHER_DLL" \
  "-p:BaseIntermediateOutputPath=$out/obj/" "-p:BaseOutputPath=$out/bin/"
ui="$out/bin/Release/net10.0-windows/win-x64/LauncherUiTests.dll"
dotnet "$ui" "$out/layout" --design-screens
```

## 雨巷离线回归

运行 `python tests/client-launcher-ui/verify_rain.py "$stage"`，检查全部 480 帧、四足落地顺序、停步、支撑期间相对滑移、声道方向和循环接缝。对照同级目录下的 `art/alley.png`，检查打包后第 190 帧的脸、背、掌垫、后腿和尾尖。该检查只覆盖指定区域的暗色笔触，动作自然度需要观看成片。

画稿检查还会从制作目录读取 `art9`，验证转头顺序、面颊对位、前后肢画稿覆盖和底色遮罩。对位数值只用于筛查异常，不能替代动作观感验收。

## 真实大厅下载

在隔离大厅正常启动后使用下面的命令。使用装有 `cryptography` 的 Windows Python，端口仅指向回环地址。`GAME_MANIFEST` 使用启用前留存的签名游戏清单。工具先后读取两次游戏清单，校验程序签名、每一块的内容和拼接后的 EXE，并确认大厅在线。它不会安装或启动游戏。

```bash
python tests/client-launcher-ui/verify_room_release.py --port "$LAB_PORT" \
  --bundle "$BASELINE_JSON" --game "$GAME_MANIFEST" --exe "$RELEASE_EXE"
```

## 窗口与启动检查

- 默认模式覆盖初检、复检、安装、修复、签名更新与取消复核。检查启动按钮和实际调用入口，确认通过后只按选中目标启动一次。检查收藏的添加、编辑、去重、移除和跨重启恢复，以及首页和动画偏好的保存。
- 对动态首页和静态海报分别检查 956×634、1248×720、1366×768、1536×864、1920×790、1920×1080、3440×1440、3840×2160。核对画面覆盖、标题留白、角色位置、状态与按钮边界。再解码全部 480 帧，比较两侧靴子、后爪和异色瞳区域的变化。另检查左右虹膜在眨眼时消失，睁眼后恢复原色。
- `--design-screens` 额外输出猫步、回头、隐藏标题、海报、选服、编辑和设置等截图。服务器页的测试地址为示例，未连接到该地址。
- `--raw-preview` 将 1248×720 的 WPF 合成帧以每秒 60 帧、BGRA、无声格式写到标准输出，诊断写到标准错误。出现重复帧会失败。使用下面的命令配上同一版 `rain.wav`，生成有声 MP4。这个步骤不验证 Windows 音频会话，实机还需要检查实际进程的输出电平。
- `--real-time` 必须在名称以 `BingSangUiTest-` 开头且不是输入桌面的 Windows 隔离桌面启动。临时偏好开启动画，阻塞组件初检并记录 9.4 秒内的帧号和提交时间。核对实际窗口跨过循环首尾且保持启动锁，再验证快速切页、静止海报、隐藏与恢复标题、暂停、失焦和最小化。用 `real-time-receipt.json` 评估提交节奏，离线 MP4 不代表窗口帧率。

```bash
set -o pipefail
dotnet "$ui" "$out/film" --raw-preview | \
  ffmpeg -f rawvideo -pixel_format bgra -video_size 1248x720 -framerate 60 -i pipe:0 \
    -i "$stage/artwork/rain.wav" -map 0:v:0 -map 1:a:0 -c:v libx264 -crf 15 \
    -pix_fmt yuv420p -c:a aac -b:a 224k -movflags +faststart "$out/preview.mp4"
```

发行 EXE 的 `--render-preview <新 PNG 路径>` 可在无窗口模式直接复核嵌入画面。搭配全新的 `--data-root`，`--preview-page` 可选 `play`、`play-expanded`、`poster`、`servers` 和 `settings`。`--preview-time` 以秒为单位，只控制动态页。可另传 `--preview-width` 和 `--preview-height`。预览模式不触发 Steam 自动查找和在线检查，按钮显示初始锁定状态。
