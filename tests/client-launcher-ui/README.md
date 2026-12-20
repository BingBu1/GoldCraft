# Windows 启动器检查

`Program.cs` 调用实际 WPF 控件、窗口和更新入口。测试启动回调只记录参数。临时游戏目录含文本文件，不会启动 CS。更新端点绑定回环，用临时签名测试暂停、取消、错误签名、破坏下载和修复。正式服和 Steam 安装不参与测试。

用 `Build.sh` 生成最终编译程序集，再把 DLL 完整路径传给测试工程。

```bash
dotnet build tests/client-launcher-ui/LauncherUiTests.csproj -c Release \
  "-p:LauncherAssembly=$COMPILED_LAUNCHER_DLL"
dotnet tests/client-launcher-ui/bin/Release/net10.0-windows/LauncherUiTests.dll "$NEW_TEST_ROOT"
```

测试目录必须是新目录。默认模式覆盖配置、控件、服务器收藏和启动锁，以及全部内置画面的 WIC 解码。首页在最小、默认、超宽和全高清窗口核对标题、画幅、选服和启动的实际边界。使用 `--real-time` 时，测试进程必须由名称以前缀 `BingSangUiTest-` 开头的独立 Windows 桌面启动，且该桌面不可成为输入桌面。测试记录窗口每次提交的帧号和时间，阻塞组件检查直至背景播放完一轮并回到循环开头，验证画面仍在变化、启动仍锁定，再核对放大、Esc 恢复、手动暂停，以及切页、失去焦点和最小化三种自动暂停条件。

`--raw-preview` 使用实际首页合成逐帧输出 1248×776 BGRA，可直接传给 FFmpeg。遇到重复的合成帧会返回失败。`--design-screens` 通过真实控件导出就绪、放大、服务器及设置等测试截图。另可运行发布 EXE 的 `--render-preview` 无窗口模式检查特定尺寸的排版。
