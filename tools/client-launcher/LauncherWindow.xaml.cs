using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32;

namespace GoldCraft.Launcher;

public partial class LauncherWindow : Window
{
    private readonly Bundle bundle;
    private readonly Func<bool> steamRunning;
    private readonly Action<string, string> startGame;
    private readonly Func<string, InstallState?> inspectComponents;
    private readonly string data, updateBase;
    private readonly LaunchGate gate = new();
    private readonly CancellationTokenSource lifetime = new();
    private readonly DispatcherTimer refreshTimer = new() { Interval = TimeSpan.FromSeconds(20) };
    private readonly ObservableCollection<ServerRow> servers = [];
    private readonly ServerRow official;
    private CancellationTokenSource? work;
    private string gameDirectory, page = "play";
    private ServerRow? editing;
    private bool initialized, started, refreshing, closeRequested, closed, replacingSelection;
    private LauncherStep currentStep;
    private bool checkingApp, skipAutomatic;
    private readonly BitmapSource filmTitle, printTitle;
    private bool? motionPreference;
    private bool sceneExpanded, preferPrint, contentReady, soundPreferenceSet;

    public LauncherWindow(Bundle bundle, string data, string? initialGame)
        : this(bundle, data, initialGame, SteamRunning, GameLaunch.Start) { }

    internal LauncherWindow(Bundle bundle, string data, string? initialGame,
        Func<bool> steamRunning, Action<string, string> startGame, Func<string, InstallState?>? inspectComponents = null)
    {
        this.bundle = bundle;
        this.steamRunning = steamRunning;
        this.startGame = startGame;
        this.inspectComponents = inspectComponents ?? bundle.Installed;
        this.data = data;
        updateBase = bundle.Config.UpdateBase;
        InitializeComponent();
        // Leave room for the taskbar on 720p desktops and on scaled displays.
        Rect workArea = SystemParameters.WorkArea;
        if (workArea.Width >= MinWidth && workArea.Height >= MinHeight)
        {
            Width = Math.Clamp(workArea.Width - 32, MinWidth, Width);
            Height = Math.Clamp(workArea.Height - 32, MinHeight, Height);
        }
        using (var image = typeof(LauncherWindow).Assembly.GetManifestResourceStream("launcher.ico"))
        {
            if (image != null)
            {
                var icons = new IconBitmapDecoder(image, BitmapCreateOptions.None, BitmapCacheOption.OnLoad).Frames;
                TitleIcon.Source = ImageAt(icons, 16);
                BrandIcon.Source = ImageAt(icons, 64);
                Icon = ImageAt(icons, 256);
            }
        }

        printTitle = OutbreakMovie.ReadArtwork("masthead.png");
        filmTitle = OutbreakMovie.ReadArtwork("night.png");
        SectionArt.Source = OutbreakMovie.ReadArtwork("section.jpg");
        var preferences = LoadPreferences();
        gameDirectory = initialGame ?? preferences.GameDirectory ?? "";
        var version = typeof(LauncherWindow).Assembly.GetName().Version;
        LauncherBuild.Text = version?.ToString(4) ?? "冰桑启动器";
        ClientVersion.Text = UserMessages.Clean(bundle.Config.Version, updateBase);
        motionPreference = preferences.AnimateBackground;
        // Builds through .7 saved false even on an unattended first scan.
        // Only an explicit choice made in the new UI overrides the audible default.
        soundPreferenceSet = preferences.SoundPreferenceSet;
        Scene.SoundEnabled = !soundPreferenceSet || preferences.BackgroundSound;
        official = new ServerRow(null, Brush("Muted"));
        servers.Add(official);
        foreach (var entry in ServerBookmarks.FromPreferences(preferences.Servers))
            servers.Add(new ServerRow(entry, Brush("Muted")));
        ServerList.ItemsSource = servers;
        ServerList.SelectedItem = servers.FirstOrDefault(row => row.Bookmark?.Address.Equals(
            preferences.SelectedServer, StringComparison.OrdinalIgnoreCase) == true) ?? official;
        initialized = true;
        preferPrint = preferences.ShowStreetPoster ?? !AllowsMotion;
        Navigate(preferPrint ? "poster" : "play");
        refreshTimer.Tick += async (_, _) => await RefreshServerAsync();
        Loaded += async (_, _) =>
        {
            if (started) return;
            started = true;
            if (!skipAutomatic && await CheckAppAsync()) return;
            if (!closed) await CheckComponentsAsync(discover: true);
            if (closed) return;
            refreshTimer.Start();
            await RefreshServerAsync();
        };
        StateChanged += (_, _) =>
        {
            bool maximized = WindowState == WindowState.Maximized;
            string label = maximized ? "还原窗口" : "最大化";
            AutomationProperties.SetName(MaximizeButton, label);
            MaximizeButton.ToolTip = label;
            MaximizeGlyph.Data = Geometry.Parse(maximized ? "M1,4 H9 V12 H1 Z M4,4 V1 H12 V9 H9" : "M1,1 H11 V11 H1 Z");
            UpdateMotion();
        };
        ContentRendered += (_, _) =>
        {
            contentReady = true;
            UpdateMotion();
        };
        Activated += (_, _) => UpdateMotion();
        Deactivated += (_, _) => UpdateMotion();
        SystemParameters.StaticPropertyChanged += AnimationPreferenceChanged;
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key != Key.Escape) return;
            if (sceneExpanded) { SetSceneExpanded(false); e.Handled = true; }
            else if (work != null) { CancelWork(); e.Handled = true; }
            else if (ServerEditor.IsVisible) { HideEditor(); e.Handled = true; }
        };
        Closing += (_, e) =>
        {
            if (work != null)
            {
                e.Cancel = true;
                closeRequested = true;
                work.Cancel();
                SetStatus("正在安全结束操作…");
            }
        };
        Closed += (_, _) =>
        {
            closed = true;
            SystemParameters.StaticPropertyChanged -= AnimationPreferenceChanged;
            Scene.Playing = false;
            refreshTimer.Stop();
            lifetime.Cancel();
            lifetime.Dispose();
        };
    }

    private static BitmapFrame ImageAt(IReadOnlyList<BitmapFrame> icons, int pixels) =>
        icons.FirstOrDefault(icon => icon.PixelWidth == pixels) ?? icons.OrderBy(icon => Math.Abs(icon.PixelWidth - pixels)).First();

    private void Minimize_Click(object sender, RoutedEventArgs e) => SystemCommands.MinimizeWindow(this);
    private void Maximize_Click(object sender, RoutedEventArgs e)
    {
        if (WindowState == WindowState.Maximized) SystemCommands.RestoreWindow(this);
        else SystemCommands.MaximizeWindow(this);
    }
    private void Close_Click(object sender, RoutedEventArgs e) => SystemCommands.CloseWindow(this);
    private void Navigate_Click(object sender, RoutedEventArgs e)
    {
        string target = (string)((RadioButton)sender).Tag;
        Navigate(target);
        if (target is "play" or "poster")
        {
            preferPrint = target == "poster";
            SavePreferences();
        }
    }
    private void ChooseServers_Click(object sender, RoutedEventArgs e)
    {
        Navigate("servers");
        ServerList.Focus();
    }
    private void OpenSettings_Click(object sender, RoutedEventArgs e)
    {
        Navigate("settings");
        (string.IsNullOrWhiteSpace(gameDirectory) ? BrowseButton : InstallButton).Focus();
    }
    private void Navigate(string target)
    {
        page = target;
        if (target != "servers" && ServerEditor.Visibility == Visibility.Visible) HideEditor();
        bool home = target is "play" or "poster";
        if (!home) SetSceneExpanded(false);
        if (home)
        {
            Scene.ShowPrint = target == "poster";
            MainTitle.Source = Scene.ShowPrint ? printTitle : filmTitle;
            TitleShade.Visibility = Visible(!Scene.ShowPrint && !sceneExpanded);
            LayoutTitle(PlayPage.RenderSize);
        }
        PrintNav.IsChecked = target == "poster";
        PlayNav.IsChecked = target == "play";
        ServersNav.IsChecked = target == "servers";
        SettingsNav.IsChecked = target == "settings";
        PlayPage.Visibility = FilmControls.Visibility = Visible(home);
        SceneToggle.Visibility = Visible(target == "play");
        SoundToggle.Visibility = Visible(target == "play" && SceneAudio.Available);
        SectionArt.Visibility = Visible(!home);
        ServersPage.Visibility = Visible(target == "servers");
        SettingsPage.Visibility = Visible(target == "settings");
        RenderState();
    }

    private void PlayPage_SizeChanged(object sender, SizeChangedEventArgs e) => LayoutTitle(e.NewSize);

    private void LayoutTitle(Size area)
    {
        double width = area.Width, height = area.Height;
        if (width <= 0 || height <= 0) return;
        // Use the same art rectangle as the compositor. The two paintings have
        // different vanishing points and independent clearances for the type.
        bool print = Scene.ShowPrint;
        Rect scene = print ? OutbreakScene.GetPrintBounds(area) : OutbreakScene.GetFilmBounds(area, 1440, 810);
        double unit = scene.Width / (print ? 1536 : 1440);
        // In the smallest windows the ear reaches under the pause glyph.
        // Put the playback buttons in the clear lane beside the face.
        bool narrow = !print && width - (scene.Left + 1100 * unit) < 275;
        FilmControls.Orientation = narrow ? Orientation.Vertical : Orientation.Horizontal;
        FilmControls.Margin = narrow ? new Thickness(0, 54, 10, 0) : new Thickness(0, 9, 127, 0);
        FilmDivider.Visibility = Visible(!narrow);
        double left = width * (print ? .055 : .046);
        double limit = scene.Left + (print ? 943 : 544) * unit - left;
        double maxWidth = Math.Min(width * (print ? .405 : .302), height * .675);
        double markWidth = Math.Clamp(limit, Math.Min(264, maxWidth), maxWidth);
        double wide = Math.Clamp((width / height - 1.85) / .48, 0, 1);
        double top = height * (print ? .102 - .04 * wide : .073);
        if (!print) top = Math.Max(34, Math.Min(top, scene.Top + 309 * unit - markWidth * 760 / 1560));
        MainTitle.Width = markWidth;
        HeroCopy.Margin = new Thickness(left, 0, 0, 0);
        double ratio = Math.Clamp(top / (height - markWidth * 760 / 1560), .05, .24);
        HeroLead.Height = new GridLength(ratio, GridUnitType.Star);
        HeroTail.Height = new GridLength(1 - ratio, GridUnitType.Star);
    }

    private static Visibility Visible(bool show) => show ? Visibility.Visible : Visibility.Collapsed;
    private Brush Brush(string key) => (Brush)FindResource(key);
    private ServerRow Selection => ServerList.SelectedItem as ServerRow ?? official;

    private void RenderState()
    {
        bool idle = gate.Phase == LauncherPhase.Idle;
        bool installed = gate.Installed != null;
        bool hasGame = !string.IsNullOrWhiteSpace(gameDirectory);
        GamePathText.Text = hasGame ? gameDirectory : idle ? "未选择 CS 1.6 游戏目录" : "正在查找 Steam 游戏目录…";
        (string label, string color) = gate.Phase switch
        {
            LauncherPhase.Checking => ("正在校验 MetaHook", "Accent"),
            LauncherPhase.Maintaining or LauncherPhase.Launching => ($"正在{UserMessages.StepName(currentStep)}", "Accent"),
            _ when installed => ("MetaHook 已就绪", "Healthy"),
            _ => ("需要安装或修复 MetaHook", "Muted")
        };
        if (checkingApp) label = "正在检查启动器更新";
        GateBadge.Text = label;
        GateBadge.ToolTip = installed ? "启动时校验签名更新，随后进入游戏内房间大厅。" : null;
        ComponentDot.Fill = Brush(color);
        ComponentText.Text = installed ? $"校验通过 · {UserMessages.Clean(gate.Installed!.Version, updateBase)}" : label;
        ComponentText.Foreground = Brush(color);
        CheckAppButton.IsEnabled = idle && !closeRequested;
        BrowseButton.IsEnabled = idle;
        InstallButton.IsEnabled = idle && hasGame;
        // Check on a healthy installation; install/repair only when a completed check marks it missing.
        InstallButton.Content = installed ? "校验组件" : "安装 MetaHook";
        SetupButton.Visibility = Visible(idle && !installed && page != "settings");
        CancelButton.Visibility = Visible(work != null && (checkingApp || gate.Phase != LauncherPhase.Checking));
        LaunchButton.IsEnabled = gate.CanLaunch && !closeRequested && ServerEditor.Visibility != Visibility.Visible;
        LaunchButton.Content = gate.Phase switch
        {
            LauncherPhase.Checking => "校验中…",
            LauncherPhase.Maintaining => currentStep == LauncherStep.Install ? "安装中…" : "更新中…",
            LauncherPhase.Launching => "准备启动…",
            _ => "启动游戏"
        };
        AutomationProperties.SetName(LaunchButton, (string)LaunchButton.Content);
        ServerList.IsEnabled = idle && ServerEditor.Visibility != Visibility.Visible;
        AddServerButton.IsEnabled = idle && servers.Count <= ServerBookmarks.Limit && ServerEditor.Visibility != Visibility.Visible;
        EditServerButton.IsEnabled = RemoveServerButton.IsEnabled = idle && Selection.Bookmark != null && ServerEditor.Visibility != Visibility.Visible;
        FooterServerButton.IsEnabled = ServerEditor.Visibility != Visibility.Visible;
        UpdateSelectedServer();
        UpdateMotion();
    }

    private void UpdateSelectedServer()
    {
        string name = Selection.Name;
        FooterServer.Text = name;
        FooterServerButton.ToolTip = name;
        AutomationProperties.SetName(FooterServerButton, $"当前服务器 {name}。切换服务器");
    }

    private void SetStatus(string text, bool error = false)
    {
        OperationText.Text = UserMessages.Clean(text, updateBase);
        OperationText.Foreground = Brush(error ? "Danger" : "Ink");
        OperationText.Visibility = Visible(OperationText.Text.Length > 0);
    }
    private bool AllowsMotion => motionPreference ?? SystemParameters.ClientAreaAnimation;
    private void UpdateMotion()
    {
        bool animate = AllowsMotion;
        MotionToggle.IsChecked = animate;
        SceneToggleGlyph.Text = animate ? "\uE769" : "\uE768";
        string label = animate ? "暂停动态背景" : "播放动态背景";
        AutomationProperties.SetName(SceneToggle, label);
        SceneToggle.ToolTip = label;
        if (!animate)
            Scene.UseStillFrame();
        else
            Scene.Playing = contentReady && page == "play" && IsActive && WindowState != WindowState.Minimized
                && gate.Phase is LauncherPhase.Checking or LauncherPhase.Idle;

        bool failed = Scene.IsAnimating && Scene.SoundEnabled && !Scene.SoundPlaying;
        AmbienceToggle.IsChecked = Scene.SoundEnabled;
        AmbienceToggle.IsEnabled = SceneAudio.Available;
        SoundToggle.IsEnabled = animate && SceneAudio.Available;
        SoundWarning.Visibility = Visible(failed);
        SoundGlyph.Text = failed ? "\uE7BA" : Scene.SoundEnabled && animate ? "\uE767" : "\uE74F";
        string audio = failed ? "环境音播放失败，点击静音后可重新开启" : !animate ? "播放动态背景后可开启环境音"
            : Scene.SoundEnabled ? "静音" : "开启环境音";
        SoundToggle.ToolTip = audio;
        AutomationProperties.SetName(SoundToggle, audio);
    }

    private void AnimationPreferenceChanged(object? sender, PropertyChangedEventArgs args)
    {
        if (args.PropertyName == nameof(SystemParameters.ClientAreaAnimation))
            _ = Dispatcher.InvokeAsync(UpdateMotion);
    }
    private void Motion_Click(object sender, RoutedEventArgs e)
    {
        SetMotionPreference(MotionToggle.IsChecked == true);
    }

    private void SoundToggle_Click(object sender, RoutedEventArgs e)
    {
        if (!SceneAudio.Available || (sender == SoundToggle && !AllowsMotion)) return;
        soundPreferenceSet = true;
        Scene.SoundEnabled = sender == AmbienceToggle ? AmbienceToggle.IsChecked == true : !Scene.SoundEnabled;
        UpdateMotion();
        SavePreferences();
    }

    private void SceneToggle_Click(object sender, RoutedEventArgs e) => SetMotionPreference(!AllowsMotion);

    private void SceneExpand_Click(object sender, RoutedEventArgs e) => SetSceneExpanded(!sceneExpanded);

    private void SetSceneExpanded(bool expanded)
    {
        if (sceneExpanded == expanded) return;
        sceneExpanded = expanded;
        HeroCopy.Visibility = Visible(!expanded);
        TitleShade.Visibility = Visible(!expanded && !Scene.ShowPrint);
        SceneExpandGlyph.Text = expanded ? "\uE73F" : "\uE740";
        string label = expanded ? "恢复主标题（Esc）" : "隐藏主标题";
        SceneExpandButton.ToolTip = label;
        AutomationProperties.SetName(SceneExpandButton, label);
    }

    private void SetMotionPreference(bool animate)
    {
        motionPreference = animate;
        UpdateMotion();
        SavePreferences();
    }

    private static string NormalizeGame(string raw)
    {
        string path = raw.Trim().Trim('"');
        if (path.Length == 0) return path;
        path = Path.TrimEndingDirectorySeparator(path);
        if (Path.GetFileName(path).Equals("cstrike", StringComparison.OrdinalIgnoreCase))
            path = Path.GetDirectoryName(path) ?? "";
        return SafeFiles.Plain(path);
    }

    internal void Restarted(bool rollback)
    {
        skipAutomatic = true;
        AppStatus.Text = rollback ? "新版打开失败，已恢复原版。请稍后重试。" : "已更新到 " + AppUpdate.Current;
    }

    private async void CheckApp_Click(object sender, RoutedEventArgs e)
    {
        if (closed || closeRequested || !gate.TryCheck()) return;
        if (!await CheckAppAsync() && !closed) await CheckComponentsAsync();
    }

    // The gate stays in Checking through both probes. No idle interval is
    // exposed between the application update and the local MetaHook scan.
    internal async Task<bool> CheckAppAsync()
    {
        if (gate.Phase != LauncherPhase.Checking || work != null) throw new InvalidOperationException();
        using var operation = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        work = operation;
        checkingApp = true;
        RenderState();
        SetStatus(AppStatus.Text = "正在检查启动器版本…");
        using var update = new AppUpdate(bundle.Config);
        bool restart = false;
        try
        {
            var app = await Task.Run(() => update.Check(operation.Token), operation.Token);
            if (app == null) AppStatus.Text = "服务器尚未发布启动器版本。游戏组件会单独检查。";
            else if (new Version(app.Version) == AppUpdate.Current) AppStatus.Text = $"当前已是最新版本 {app.Version}。";
            else if (new Version(app.Version) < AppUpdate.Current) AppStatus.Text = $"服务器版本 {app.Version} 较早，保留当前版本。";
            else
            {
                operation.Token.ThrowIfCancellationRequested();
                SavePreferences();
                var progress = new Progress<int>(n =>
                {
                    if (work == operation && !operation.IsCancellationRequested)
                        SetStatus(AppStatus.Text = n == 100 ? "正在验证新版，完成后自动重启…" :
                            $"正在获取启动器 {app.Version} · {n}%");
                });
                await Task.Run(() => update.Prepare(app, data, progress, operation.Token), operation.Token);
                restart = true;
            }
        }
        catch (OperationCanceledException) when (operation.IsCancellationRequested)
        {
            AppStatus.Text = "已取消更新，仍使用当前版本。";
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            AppStatus.Text = ex is UnauthorizedAccessException
                ? "请将启动器放到可写目录，再检查更新。"
                : "更新未完成，已保留当前版本。请稍后重试。";
            await Task.Run(() => UserMessages.SaveDiagnostic(data, AppUpdate.Current.ToString(), LauncherStep.Update, ex));
        }
        finally
        {
            work = null;
            checkingApp = false;
            if (restart || closeRequested)
            {
                closeRequested = true;
                Close();
            }
        }
        return restart || closed;
    }

    internal async Task CheckComponentsAsync(bool discover = false, bool announce = true)
    {
        RenderState();
        if (announce) SetStatus("校验完成前无法启动游戏。");
        string path = gameDirectory;
        InstallState? result = null;
        try
        {
            (path, result) = await Task.Run(() =>
            {
                string candidate = path;
                if (discover && string.IsNullOrWhiteSpace(candidate))
                    candidate = SteamDiscovery.Find().FirstOrDefault() ?? "";
                candidate = NormalizeGame(candidate);
                return (candidate, inspectComponents(candidate));
            });
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            if (closed) return;
            SetStatus(UserMessages.Error(ex, updateBase, LauncherStep.Check), true);
            announce = false;
            await Task.Run(() => UserMessages.SaveDiagnostic(data, bundle.Config.Version, LauncherStep.Check, ex));
        }
        if (closed) return;
        gameDirectory = path;
        gate.FinishCheck(result);
        if (announce)
            SetStatus(result != null ? ""
                : string.IsNullOrWhiteSpace(path) ? "请在设置中选择 CS 1.6 游戏目录。" : "请先安装或修复 MetaHook，校验通过后即可启动。");
        if (!closeRequested) SavePreferences();
        RenderState();
    }

    private async void Browse_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFolderDialog { Title = "选择 CS 1.6 游戏目录", Multiselect = false };
        if (Directory.Exists(gameDirectory)) dialog.InitialDirectory = gameDirectory;
        if (dialog.ShowDialog(this) != true || !gate.TryCheck()) return;
        gameDirectory = dialog.FolderName;
        await CheckComponentsAsync();
    }

    private async void Install_Click(object sender, RoutedEventArgs e) => await MaintainSelectedAsync();
    internal async Task MaintainSelectedAsync()
    {
        if (gate.CanLaunch)
        {
            if (gate.TryCheck()) await CheckComponentsAsync();
            return;
        }
        if (closeRequested || string.IsNullOrWhiteSpace(gameDirectory) || !gate.TryMaintain()) return;
        string path = gameDirectory;
        await RunOperationAsync(LauncherStep.Install, async (progress, token) =>
        {
            bool repair = await Task.Run(() =>
            {
                bundle.Install(path, data, progress, token);
                return bundle.ReadState(path)?.Publication != null;
            }, token);
            if (repair)
            {
                BeginStep(LauncherStep.Update);
                using var updates = new Updates(bundle.Config, updateBase);
                await Task.Run(() => updates.Apply(path, data, bundle, progress, token), token);
            }
            SetStatus("组件安装完成，正在复核。");
        });
    }

    private async void Launch_Click(object sender, RoutedEventArgs e) => await LaunchSelectedAsync();
    internal async Task LaunchSelectedAsync()
    {
        if (closeRequested || ServerEditor.Visibility == Visibility.Visible || !gate.TryLaunch()) return;
        string path = gameDirectory;
        string? destination = Selection.Bookmark?.Address;
        await RunOperationAsync(LauncherStep.Update, async (progress, token) =>
        {
            using var updates = new Updates(bundle.Config, updateBase);
            var release = await Task.Run(() => updates.Apply(path, data, bundle, progress, token, requireLobby: true), token);
            token.ThrowIfCancellationRequested();
            gate.MarkUpdateVerified();
            BeginStep(LauncherStep.Steam);
            if (!steamRunning()) throw new IOException("请先打开 Steam 并登录，再启动游戏。");
            BeginStep(LauncherStep.Resolve);
            string address = await GameLaunch.ResolveAddress(destination ?? release.GameAddress, token);
            BeginStep(LauncherStep.Start);
            gate.StartAfterUpdate(token, () =>
            {
                // No asynchronous gap between checking the game process and creating a new one.
                SafeFiles.GameStopped(path);
                startGame(path, address);
            });
            SetStatus("游戏已启动，正在打开房间大厅。");
        });
    }

    private void BeginStep(LauncherStep step)
    {
        currentStep = step;
        SetStatus($"正在{UserMessages.StepName(step)}…");
        RenderState();
    }
    private async Task RunOperationAsync(LauncherStep step, Func<IProgress<string>, CancellationToken, Task> run)
    {
        using var operation = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        work = operation;
        BeginStep(step);
        // Reports queued for the previous stage/operation cannot overwrite a later stage or cancellation.
        var progress = new Progress<string>(text =>
        {
            if (work == operation && !operation.IsCancellationRequested &&
                currentStep is LauncherStep.Install or LauncherStep.Update) SetStatus(text);
        });
        bool succeeded = false;
        try
        {
            await run(progress, operation.Token);
            succeeded = true;
        }
        catch (OperationCanceledException) when (operation.IsCancellationRequested)
        {
            SetStatus("操作已取消。");
        }
        catch (Exception ex)
        {
            SetStatus(UserMessages.Error(ex, updateBase, currentStep), true);
            await Task.Run(() => UserMessages.SaveDiagnostic(data, bundle.Config.Version, currentStep, ex));
        }
        finally
        {
            work = null;
            if (closeRequested) Close();
            else
            {
                gate.RecheckAfterOperation();
                await CheckComponentsAsync(announce: succeeded && step == LauncherStep.Install);
            }
        }
    }

    private void CancelWork_Click(object sender, RoutedEventArgs e) => CancelWork();
    private static bool SteamRunning()
    {
        var processes = Process.GetProcessesByName("steam");
        foreach (var process in processes) process.Dispose();
        return processes.Length != 0;
    }

    internal void CancelWork()
    {
        work?.Cancel();
        SetStatus("正在取消，请稍候…");
    }

    private async void Refresh_Click(object sender, RoutedEventArgs e) => await RefreshServerAsync();
    private async Task RefreshServerAsync()
    {
        if (refreshing || closed) return;
        refreshing = true;
        RefreshButton.IsEnabled = false;
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        timeout.CancelAfter(TimeSpan.FromSeconds(5));
        try
        {
            using var updates = new Updates(bundle.Config, updateBase);
            var status = await updates.Status(timeout.Token);
            if (!closed)
            {
                official.SetOfficialStatus(UserMessages.Clean(status.Name, updateBase),
                    UserMessages.Clean(status.Map, updateBase), status.Online,
                    status.Online ? $"{status.Players} / {status.MaxPlayers}" : "—",
                    status.Online ? Brush("Healthy") : Brush("Muted"));
            }
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            if (!closed) official.SetOfficialStatus("", "", null, "—", Brush("Muted"));
        }
        finally
        {
            refreshing = false;
            if (!closed)
            {
                RefreshButton.IsEnabled = true;
                if (Selection == official) UpdateSelectedServer();
            }
        }
    }

    private void ServerList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!initialized || replacingSelection || ServerList.SelectedItem == null) return;
        RenderState();
        SavePreferences();
    }
    private void AddServer_Click(object sender, RoutedEventArgs e) => ShowEditor(null);
    private void EditServer_Click(object sender, RoutedEventArgs e)
    {
        if (Selection.Bookmark != null) ShowEditor(Selection);
    }
    private void ShowEditor(ServerRow? row)
    {
        if (gate.Phase != LauncherPhase.Idle) return;
        editing = row;
        ServerNameInput.Text = row?.Bookmark?.Name ?? "";
        ServerAddressInput.Text = row?.Bookmark?.Address ?? "";
        ServerEditorError.Visibility = Visibility.Collapsed;
        ServerEditor.Visibility = Visibility.Visible;
        RenderState();
        ServerAddressInput.Focus();
    }
    private void HideEditor()
    {
        editing = null;
        ServerEditor.Visibility = Visibility.Collapsed;
        if (initialized) RenderState();
    }
    private void CancelServer_Click(object sender, RoutedEventArgs e) { HideEditor(); ServerList.Focus(); }
    private void SaveServer_Click(object sender, RoutedEventArgs e)
    {
        if (gate.Phase != LauncherPhase.Idle) return;
        try
        {
            var bookmark = ServerBookmarks.Parse(ServerNameInput.Text, ServerAddressInput.Text);
            if (servers.Any(row => row != editing && row.Bookmark?.Address == bookmark.Address))
                throw new InvalidDataException("该服务器已在收藏中。");
            if (editing == null && servers.Count > ServerBookmarks.Limit)
                throw new InvalidDataException($"最多收藏 {ServerBookmarks.Limit} 台服务器。");
            var row = new ServerRow(bookmark, Brush("Muted"));
            replacingSelection = true;
            try
            {
                if (editing == null) servers.Add(row);
                else servers[servers.IndexOf(editing)] = row;
                ServerList.SelectedItem = row;
            }
            finally { replacingSelection = false; }
            HideEditor();
            SavePreferences();
            ServerList.ScrollIntoView(row);
            ServerList.Focus();
        }
        catch (InvalidDataException ex)
        {
            ServerEditorError.Text = ex.Message;
            ServerEditorError.Visibility = Visibility.Visible;
        }
    }
    private void RemoveServer_Click(object sender, RoutedEventArgs e)
    {
        var row = Selection;
        if (row.Bookmark == null || gate.Phase != LauncherPhase.Idle) return;
        replacingSelection = true;
        try { ServerList.SelectedItem = official; servers.Remove(row); }
        finally { replacingSelection = false; }
        RenderState();
        SavePreferences();
        ServerList.Focus();
    }

    private Preferences LoadPreferences()
    {
        try
        {
            string path = SafeFiles.Under(data, "preferences.json");
            using var stream = File.OpenRead(path);
            if (stream.Length > 64 * 1024) return new();
            byte[] bytes = new byte[(int)stream.Length];
            stream.ReadExactly(bytes);
            return JsonData.Read<Preferences>(bytes);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or System.Text.Json.JsonException) { return new(); }
    }
    private void SavePreferences()
    {
        if (!initialized || closed) return;
        try
        {
            SafeFiles.WriteAtomic(SafeFiles.Under(data, "preferences.json"), JsonData.Write(new Preferences(gameDirectory,
                servers.Where(row => row.Bookmark != null).Select(row => row.Bookmark!).ToArray(),
                Selection.Bookmark?.Address, motionPreference, preferPrint, Scene.SoundEnabled, soundPreferenceSet)));
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    internal void RenderPreview(string file, string previewPage, double seconds, int width = 1248, int height = 720)
    {
        // Render the app's own content without a window handle, Steam discovery, or network access.
        Navigate(previewPage is "servers" or "settings" or "poster" ? previewPage : "play");
        RenderState();
        if (page == "play")
        {
            SetSceneExpanded(previewPage == "play-expanded");
            Scene.SetPreviewTime(seconds);
        }
        var surface = (FrameworkElement)Content;
        surface.Measure(new Size(width, height));
        surface.Arrange(new Rect(0, 0, width, height));
        surface.UpdateLayout();
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(surface);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var output = File.Open(file, FileMode.CreateNew);
        encoder.Save(output);
    }

    private sealed class ServerRow(SavedServer? bookmark, Brush muted) : INotifyPropertyChanged
    {
        public SavedServer? Bookmark { get; } = bookmark;
        public string Name { get; private set; } = bookmark?.Name ?? "冰桑大灾变";
        public string Mark => Bookmark == null ? "\uE968" : "\uE735";
        public string Detail => Bookmark?.Address ?? "默认服务器";
        public string Status { get; private set; } = bookmark == null ? "正在获取状态…" : "收藏 · 房间大厅";
        public string Map { get; private set; } = "—";
        public string Players { get; private set; } = "—";
        public Brush StatusBrush { get; private set; } = muted;
        public event PropertyChangedEventHandler? PropertyChanged;

        public void SetOfficialStatus(string name, string map, bool? online, string players, Brush brush)
        {
            if (!string.IsNullOrWhiteSpace(name)) Name = name;
            Map = online == true && !string.IsNullOrWhiteSpace(map) ? map : "—";
            Players = players;
            Status = online switch { true => "●  在线", false => "●  暂未开放", null => "●  状态暂不可用" };
            StatusBrush = brush;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(null));
        }
    }
}
