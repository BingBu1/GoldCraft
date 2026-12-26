using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Security.Cryptography;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using GoldCraft.Launcher;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length is < 1 or > 2 || (args.Length == 2 && args[1] is not ("--raw-preview" or "--real-time" or "--design-screens"))) return 2;
        _ = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var dispatcher = Dispatcher.CurrentDispatcher;
        Exception? failure = null;
        dispatcher.BeginInvoke(DispatcherPriority.Normal, new Action(async () =>
        {
            try { await Run(SafeFiles.Plain(args[0]), args.Skip(1).FirstOrDefault()); }
            catch (Exception ex) { failure = ex; }
            finally { dispatcher.BeginInvokeShutdown(DispatcherPriority.Background); }
        }));
        Dispatcher.Run();
        if (failure == null) return 0;
        if (args is [_, "--real-time"])
            File.WriteAllText(SafeFiles.Plain(args[0]) + "-error.txt", failure.ToString());
        Console.Error.WriteLine(failure);
        return 1;
    }

    private static async Task Run(string root, string? mode)
    {
        if (Directory.Exists(root)) throw new IOException("Use a fresh isolated test directory.");
        Directory.CreateDirectory(root);
        var checks = new List<string>();
        void Check(bool ok, string name)
        {
            if (!ok) throw new InvalidOperationException(name);
            checks.Add(name);
        }
        var state = new LaunchGate();
        Check(!state.CanLaunch && !state.TryLaunch(), "new launch gate is closed before any work");
        const string core = "cstrike/metahook/plugins/GoldCraft.dll";
        string game = Path.Combine(root, "not-a-game"), profile = Path.Combine(root, "profile");
        byte[] initial = "fixture core"u8.ToArray(), final = "fixture update"u8.ToArray();
        static Asset Entry(string path, byte[] data) =>
            new(path, data.Length, Convert.ToHexStringLower(SHA256.HashData(data)));
        static void FixtureFile(string root, string rel, string body)
        {
            string target = SafeFiles.Under(root, rel);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.WriteAllText(target, body);
        }
        Directory.CreateDirectory(Path.Combine(game, "cstrike", "cl_dlls"));
        Directory.CreateDirectory(profile);
        FixtureFile(game, "hl.exe", "DO NOT EXECUTE; this is a text fixture");
        FixtureFile(game, "hw.dll", "fixture engine");
        FixtureFile(game, "cstrike/cl_dlls/client.dll", "fixture client");
        FixtureFile(game, "cstrike/config.cfg", "fixture bindings");
        using var endpoint = new Endpoint();
        using var key = RSA.Create(3072);
        var files = new Dictionary<string, byte[]> { ["MetaHook.exe"] = "text only"u8.ToArray(), [core] = initial };
        var config = new BundleConfig(1, "launcher-ui-fixture", "base", endpoint.Root, "127.0.0.1:27015",
            key.ExportSubjectPublicKeyInfoPem(), SafeFiles.Hash(SafeFiles.Under(game, "hw.dll")),
            SafeFiles.Hash(SafeFiles.Under(game, "cstrike/cl_dlls/client.dll")),
            ["GoldCraft.dll"], ["FreeImage"], [core], files.Select(kv => Entry(kv.Key, kv.Value)).ToArray());
        using var zip = new MemoryStream();
        using (var archive = new ZipArchive(zip, ZipArchiveMode.Create, true))
            foreach (var (name, bytes) in files)
            {
                using var stream = archive.CreateEntry(name).Open();
                stream.Write(bytes);
            }
        byte[] compressed = zip.ToArray();
        var opened = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        using var continueInstall = new ManualResetEventSlim();
        var bundle = new Bundle(config, () =>
        {
            opened.TrySetResult();
            if (!continueInstall.Wait(TimeSpan.FromSeconds(10))) throw new TimeoutException("Test installer never resumed.");
            return new MemoryStream(compressed);
        });
        var launchArgs = new List<(string Game, string Address)>();
        var window = new LauncherWindow(bundle, profile, game, () => true, (g, a) => launchArgs.Add((g, a)));
        T Find<T>(string name) where T : class => (T)window.FindName(name);
        Button start = Find<Button>("LaunchButton"), maintain = Find<Button>("InstallButton");
        bool Enabled() => start.IsEnabled;
        void Click(string buttonName) => Find<Button>(buttonName).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        void Visit(string tab) => Find<RadioButton>(tab).RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
        Check(!Enabled(), "actual start button is disabled at construction");
        Check(Find<OutbreakScene>("Scene").ShowPrint == !SystemParameters.ClientAreaAnimation,
            "the first visit respects the Windows motion preference");
        Visit("PrintNav");
        await window.LaunchSelectedAsync();
        Check(Find<OutbreakScene>("Scene").ShowPrint && !Enabled() && launchArgs.Count == 0,
            "opening the static cover before initial verification never opens the gate");
        Visit("PlayNav");
        await window.LaunchSelectedAsync();
        static byte[] ManifestFor(RSA key, AppRelease release)
        {
            var body = JsonData.Write(release);
            return JsonData.Write(new SignedEnvelope(Convert.ToBase64String(body),
                Convert.ToBase64String(key.SignData(body, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))));
        }
        var digest = Convert.ToHexStringLower(SHA256.HashData(initial));
        var app = new AppRelease(AppUpdate.Product, config.BundleId, AppUpdate.Current.ToString(4),
            initial.Length, digest, [digest]);
        endpoint.App = ManifestFor(key, app);
        var appProbe = window.CheckAppAsync();
        await window.LaunchSelectedAsync();
        Check(!Enabled() && !await appProbe && !Enabled() && launchArgs.Count == 0 &&
            Find<TextBlock>("AppStatus").Text.Contains("最新"), "same build keeps launch blocked for the MetaHook probe");
        using (var updater = new AppUpdate(config))
        {
            bool Refused(byte[] body)
            {
                try { updater.Verify(body); return false; }
                catch (InvalidDataException) { return true; }
            }
            using var other = RSA.Create(2048);
            Check(Refused(ManifestFor(other, app)) && Refused(ManifestFor(key, app with { BundleId = "wrong" })) &&
                Refused(ManifestFor(key, app with { Product = "wrong" })) &&
                Refused(ManifestFor(key, app with { Parts = [] })) &&
                Refused(ManifestFor(key, app with { Version = "1.2" })),
                "launcher rejects foreign signatures, channels, products, part counts and invalid versions");
            var progress = new Progress<int>();
            endpoint.Part = initial;
            string copy = Path.Combine(profile, "app.bin");
            await updater.Download(app, copy, progress, CancellationToken.None);
            Check(File.ReadAllBytes(copy).SequenceEqual(initial), "verified launcher data round trip");
            endpoint.Part = final;
            bool refused = false;
            try { await updater.Download(app, copy+"-corrupt", progress, CancellationToken.None); }
            catch (InvalidDataException) { refused = true; }
            Check(refused, "bad launcher part refused before replacement");
            using var cancelled = new CancellationTokenSource();
            cancelled.Cancel();
            try { await updater.Check(cancelled.Token); throw new Exception("Update ignored cancellation"); }
            catch (OperationCanceledException) { Check(true, "version check honors cancellation"); }
            endpoint.App = [];
            Check(await updater.Check(CancellationToken.None) == null, "previous server without app endpoint");
        }
        Check(!await window.CheckAppAsync() && !Enabled() && Find<TextBlock>("AppStatus").Text.Contains("尚未发布"),
            "a missing application channel is distinct from a current launcher and cannot open the gate");
        endpoint.App = ManifestFor(key, app with { Version = "1.0.0.0" });
        Check(!await window.CheckAppAsync() && !Enabled() && Find<TextBlock>("AppStatus").Text.Contains("较早"),
            "an older signed announcement cannot downgrade the launcher or mark the gate ready");
        endpoint.App = [];
        var probe = window.CheckComponentsAsync();
        await window.LaunchSelectedAsync();
        Check(!Enabled() && launchArgs.Count == 0 && endpoint.ManifestRequests == 0,
            "clicks during real initial check never request a manifest or process");
        await probe;
        Check(!Enabled() && maintain.IsEnabled, "completed check with missing components offers install only");

        var installation = window.MaintainSelectedAsync();
        await opened.Task.WaitAsync(TimeSpan.FromSeconds(10));
        await window.LaunchSelectedAsync();
        await window.MaintainSelectedAsync();
        Check(!Enabled() && !maintain.IsEnabled && launchArgs.Count == 0 && endpoint.ManifestRequests == 0,
            "actual install holds off launch and duplicate maintenance");
        continueInstall.Set();
        await installation;
        Check(Enabled() && bundle.Installed(game) != null, "fresh install opens start only after verified recheck");

        var recheck = window.MaintainSelectedAsync();
        await window.LaunchSelectedAsync();
        Check(!Enabled() && endpoint.ManifestRequests == 0, "manual component recheck also closes every start attempt");
        await recheck;
        Check(Enabled(), "passing manual recheck restores readiness");

        // Exercise the actual server controls without showing or focusing a window.
        void ServerPage()
        {
            var nav = Find<RadioButton>("ServersNav");
            nav.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
        }
        ServerPage();
        Click("AddServerButton");
        Check(!Enabled(), "editing a destination closes the UI launch button");
        Find<TextBox>("ServerNameInput").Text = "测试服";
        Find<TextBox>("ServerAddressInput").Text = "127.0.0.1:27016";
        Click("SaveServerButton");
        var prefsPath = SafeFiles.Under(profile, "preferences.json");
        var prefs = JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath));
        Check(prefs.Servers is [{ Name: "测试服" }] && prefs.SelectedServer == "127.0.0.1:27016",
            "new bookmark and selection persist");
        Click("EditServerButton");
        Find<TextBox>("ServerNameInput").Text = "测试服改名";
        Find<TextBox>("ServerAddressInput").Text = "127.0.0.1:27017";
        Click("SaveServerButton");
        Click("AddServerButton");
        Find<TextBox>("ServerAddressInput").Text = "127.0.0.1:27017";
        Click("SaveServerButton");
        Check(Find<TextBlock>("ServerEditorError").Visibility == Visibility.Visible && !Enabled(),
            "duplicate bookmark is refused without enabling launch");
        Click("CancelServerButton");
        Visit("PrintNav");
        var reopened = new LauncherWindow(bundle, profile, game, () => true, (_, _) => throw new Exception("Unexpected process."));
        Check(((TextBlock)reopened.FindName("FooterServer")).Text == "测试服改名", "selected edited bookmark survives restart");
        Check(((RadioButton)reopened.FindName("PrintNav")).IsChecked == true &&
            ((OutbreakScene)reopened.FindName("Scene")).ShowPrint &&
            ((Button)reopened.FindName("SceneToggle")).Visibility == Visibility.Collapsed &&
            !((Button)reopened.FindName("LaunchButton")).IsEnabled,
            "the saved print is restored with its own controls and a locked initial gate");
        reopened.Close();
        Visit("PlayNav");
        Check(!Find<OutbreakScene>("Scene").ShowPrint &&
              JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)).ShowStreetPoster == false,
            "returning to the film persists without overwriting the bookmark");
        ServerPage();
        Check(ServerBookmarks.Parse(" 测试 ", " LOCALHOST:02108 ").Address == "localhost:2108",
            "bookmark normalizes whitespace, case and port");
        bool bad = false;
        try { ServerBookmarks.Parse("", "http://127.0.0.1:27019/"); }
        catch (InvalidDataException) { bad = true; }
        Check(bad, "URL cannot be used as a game connection address");

        var released = Entry(core, final);
        var release = new Release(2, config.BundleId, 1, "fixture-v2", "127.0.0.1:27025",
            [released, Entry("cstrike/metahook/plugins/CSOLSupport.dll", final),
             Entry("cstrike/metahook/dlls/RoomLink.dll", final)], [], ["GoldCraft.dll","CSOLSupport.dll"],
            config.EngineSha256, config.ClientSha256);
        var signed = JsonData.Write(release);
        var envelope = JsonData.Write(new SignedEnvelope(Convert.ToBase64String(signed),
            Convert.ToBase64String(key.SignData(signed, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))));
        endpoint.Manifest = envelope;
        endpoint.Blob = final;
        var allowManifest = endpoint.PauseNextManifest();
        var attempt = window.LaunchSelectedAsync();
        await allowManifest.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
        Visit("PrintNav");
        await window.LaunchSelectedAsync();
        Check(!Enabled() && !Find<ListBox>("ServerList").IsEnabled &&
              launchArgs.Count == 0 && endpoint.ManifestRequests == 1,
            "the print cannot start or change targets while the signed request is outstanding");
        Visit("ServersNav");
        await window.LaunchSelectedAsync();
        Check(!Enabled() && launchArgs.Count == 0 && endpoint.ManifestRequests == 1,
            "real delayed update keeps launch disabled and ignores repeat requests");
        window.CancelWork();
        allowManifest.Resume.TrySetResult();
        await attempt;
        Check(bundle.Installed(game)?.Version == "base" && launchArgs.Count == 0 && Enabled(),
            "canceled HTTP update cannot start or commit and rechecks the still-valid install");

        byte[] old = JsonData.Write(release with { Files = [released], Plugins = ["GoldCraft.dll"] });
        endpoint.Manifest = JsonData.Write(new SignedEnvelope(Convert.ToBase64String(old),
            Convert.ToBase64String(key.SignData(old, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))));
        await window.LaunchSelectedAsync();
        Check(launchArgs.Count == 0 && bundle.Installed(game)?.Version == "base" && Enabled(),
            "a valid old publication cannot silently start without a lobby or change the installation");
        endpoint.Manifest = "broken signature fixture"u8.ToArray();
        await window.LaunchSelectedAsync();
        Check(launchArgs.Count == 0 && bundle.Installed(game)?.Version == "base" && Enabled(),
            "bad signed-manifest response cannot start the game");
        endpoint.Manifest = envelope;
        endpoint.Blob = "wrong bytes"u8.ToArray();
        await window.LaunchSelectedAsync();
        Check(launchArgs.Count == 0 && bundle.Installed(game)?.Version == "base",
            "bad plugin response cannot start the game");
        endpoint.Blob = final;

        await window.LaunchSelectedAsync();
        Check(launchArgs.Count == 1 && launchArgs[0].Address == "127.0.0.1:27017" &&
            launchArgs[0].Game == game && bundle.Installed(game)?.Sequence == 1,
            "verified update starts exactly once with the selected bookmark address");
        Click("RemoveServerButton");
        prefs = JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath));
        Check(prefs.Servers is [] && prefs.SelectedServer == null, "removing selected bookmark falls back to official");
        await window.LaunchSelectedAsync();
        Check(launchArgs.Count == 2 && launchArgs[1].Address == "127.0.0.1:27025",
            "official connection uses the verified signed address");
        Check(File.ReadAllText(Path.Combine(game, "cstrike/config.cfg")) == "fixture bindings",
            "verified install and update preserve real config path");

        string installedCore = SafeFiles.Under(game, core);
        File.WriteAllText(installedCore, "deliberate fixture corruption");
        await window.MaintainSelectedAsync();
        await window.LaunchSelectedAsync();
        Check(!Enabled() && launchArgs.Count == 2, "completed failed local recheck remains locked");
        await window.MaintainSelectedAsync();
        Check(Enabled() && bundle.Installed(game)?.Sequence == 1,
            "repair applies the signed release and restores readiness only after recheck");

        Click("FooterServerButton");
        Check(Find<RadioButton>("ServersNav").IsChecked == true && Find<ListBox>("ServerList").IsEnabled,
            "the bottom server control opens the real selection page");
        Find<RadioButton>("PlayNav").RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
        foreach ((int w, int h) in new[] { (956, 634), (1248, 720), (1366, 768), (1536, 864), (1920, 790), (1920, 1080), (3440, 1440), (3840, 2160) })
        {
            var size = new Size(w, h);
            var surface = Arrange(window, size);
            Rect At(string name) => Bounds(surface, Find<FrameworkElement>(name));
            var picture = At("FilmViewport");
            var mainTitle = At("MainTitle");
            var launch = At("LaunchButton");
            var choice = At("FooterServerButton");
            var status = At("LauncherStatus");
            var home = At("PlayPage");
            var filmArea = OutbreakScene.GetFilmBounds(picture.Size, 1440, 810);
            Point Stage(double x, double y) =>
                new(picture.Left + filmArea.X + filmArea.Width * x / 1440,
                    picture.Top + filmArea.Y + filmArea.Height * y / 810);
            var coverage = filmArea;
            if (filmArea.Left > 0)
                coverage.Union(OutbreakScene.GetBackdropBounds(filmArea));
            Check(picture == home && picture.Left == 76 && picture.Right == w &&
                  picture.Top == 0 && picture.Bottom == h &&
                  filmArea.Top <= .05 && filmArea.Bottom >= picture.Height - .05 &&
                  coverage.Left <= .05 && filmArea.Right >= picture.Width - .05,
                $"{w}x{h}: the scene covers the right pane from the rail to all three outer edges");
            Check(picture.Contains(mainTitle) && mainTitle.Width >= 263 &&
                  mainTitle.Right < Stage(621, 0).X && mainTitle.Bottom < Stage(0, 336).Y,
                $"{w}x{h}: the wordmark stays on the empty sky, separate from the cat");
            foreach (var (actor, x, y) in new[] {
                    ("amber eye", 1072, 157), ("blue eye", 988, 164), ("ear tip", 1035, 29), ("rear toe", 674, 743),
                    ("walker", 328, 445) })
            {
                var face = Stage(x, y);
                Check(picture.Contains(face) && !mainTitle.Contains(face) && !launch.Contains(face) &&
                      !choice.Contains(face) && !At("FilmControls").Contains(face) && !status.Contains(face),
                      $"{w}x{h}: {actor} keeps its own visible part of the stage");
            }
            Check(picture.Contains(launch) && picture.Contains(choice) && status.Right <= choice.Left &&
                  choice.Bottom <= launch.Top && choice.Left >= launch.Left - 1 &&
                  choice.Right <= launch.Right + 1 && launch.Bottom <= h - 18 && w - launch.Right <= 44,
                $"{w}x{h}: status stays beside the vertical destination and launch stack");

            Visit("PrintNav");
            Arrange(window, size);
            Rect paper = OutbreakScene.GetPrintBounds(picture.Size);
            Point Cover(double x, double y) =>
                new(picture.Left + paper.Left + x * paper.Width / 1536,
                    picture.Top + paper.Top + y * paper.Height / 1024);
            Check(paper.Left <= .05 && paper.Top <= .05 && paper.Right >= picture.Width - .05 &&
                paper.Bottom >= picture.Height - .05 && Find<OutbreakScene>("Scene").ShowPrint &&
                !Find<OutbreakScene>("Scene").IsAnimating && Enabled(),
                $"{w}x{h}: the independent still fills the viewport and keeps launch available");
            foreach (var (detail, left, top, right, bottom) in new[] {
                    ("two speakers", 991, 218, 1141, 320),
                    ("window", 1334, 331, 1379, 377),
                    ("covered face", 1276, 445, 1360, 514),
                    ("reptile jaws", 824, 577, 994, 681),
                    ("soldier", 528, 584, 646, 654) })
            {
                Rect subject = new(Cover(left, top), Cover(right, bottom));
                Check(picture.Contains(subject) && !At("MainTitle").IntersectsWith(subject) &&
                    !At("FooterServerButton").IntersectsWith(subject) && !At("LaunchButton").IntersectsWith(subject) &&
                    !At("FilmControls").IntersectsWith(subject) && !At("LauncherStatus").IntersectsWith(subject),
                    $"{w}x{h}: the printed {detail} stays clear of lettering, status and controls");
            }
            Visit("PlayNav");
            Arrange(window, size);
        }
        var defaultSize = new Size(1248, 720);
        var sceneSurface = Arrange(window, defaultSize);
        var filmElement = Find<FrameworkElement>("FilmViewport");
        Rect originalFilm = Bounds(sceneSurface, filmElement);
        Click("SceneExpandButton");
        Arrange(window, defaultSize);
        Check(Find<StackPanel>("HeroCopy").Visibility == Visibility.Collapsed &&
              Bounds(sceneSurface, filmElement) == originalFilm && Enabled(),
            "clean scene view hides only the headline and preserves the launch gate");
        Click("SceneExpandButton");
        Arrange(window, defaultSize);
        Check(Find<StackPanel>("HeroCopy").Visibility == Visibility.Visible &&
              Bounds(sceneSurface, filmElement) == originalFilm,
            "restoring the headline keeps the same full-bleed image bounds");

        // WPF requests different optical sizes of the same rain portrait.
        using (var mark = typeof(LauncherWindow).Assembly.GetManifestResourceStream("launcher.ico")!)
        {
            var icons = new IconBitmapDecoder(mark, BitmapCreateOptions.None, BitmapCacheOption.OnLoad).Frames;
            Check(icons.Count == 9 && icons.All(i => i.PixelWidth == i.PixelHeight) &&
                  icons.Select(i => i.PixelWidth).Order().SequenceEqual(new[] {16, 20, 24, 32, 40, 48, 64, 128, 256}),
                "all nine authored Windows icon sizes decode through WIC");

            static byte[] Bgra(BitmapSource icon)
            {
                var bmp = new FormatConvertedBitmap(icon, PixelFormats.Bgra32, null, 0);
                byte[] buffer = new byte[bmp.PixelWidth * bmp.PixelHeight * 4];
                bmp.CopyPixels(buffer, bmp.PixelWidth * 4, 0);
                return buffer;
            }
            foreach (var (slot, size, source) in new[] {
                ("caption", 16, Find<Image>("TitleIcon").Source),
                ("navigation", 64, Find<Image>("BrandIcon").Source),
                ("window", 256, window.Icon)
            })
            {
                byte[] markPixels = Bgra(icons.Single(i => i.PixelWidth == size));
                Check(source is BitmapSource chosen && chosen.PixelWidth == size &&
                      Bgra(chosen).AsSpan().SequenceEqual(markPixels),
                    $"{slot} uses the {size}px drawing in the executable");
                int blue = 0, gold = 0, red = 0;
                for (int y = 0; y < size; y++)
                    for (int x = 0; x < size; x++)
                    {
                        int k = (y * size + x) * 4;
                        if (markPixels[k+3] < 100) continue;
                        int b = markPixels[k], g = markPixels[k+1], r = markPixels[k+2];
                        if (y > size*.87 && r-g > 53 && r-b > 30) ++red;
                        if (y < size*.33 || y > size*.64) continue;
                        if (x < size*.63 && b-r > 25 && b > 114) ++blue;
                        if (x > size*.63 && r-g > 23 && g-b > 25 && r > 138) ++gold;
                    }
                Check(markPixels[3] == 0 && markPixels[^1] == 0 && blue >= 4 && gold >= 2 && red > 0,
                    $"{slot} shows two differently colored eyes and a red drop on a transparent field");
            }
        }

        var film = OutbreakMovie.Embedded.Value;
        Check(film.Width == 1440 && film.Height == 810 && film.Fps == 60 && film.FrameCount == 480 && film.Duration == 8,
            "the single EXE carries the entire eight-second 60-FPS sequence");
        Check(film.FrameAt(0) == 0 && film.FrameAt(film.Duration) == 0 &&
            film.FrameAt(14.0/film.Fps) == 14 && film.FrameAt(25.25) == 75,
            "frame selection wraps and lands on exact times");
        byte[] pixels = new byte[film.BufferLength];
        var hashes = new HashSet<string>();
        var decodeElapsed = new List<double>(film.FrameCount);
        for (int f = 0; f < film.FrameCount; ++f)
        {
            long startTime = System.Diagnostics.Stopwatch.GetTimestamp();
            film.Decode(f, pixels);
            decodeElapsed.Add(System.Diagnostics.Stopwatch.GetElapsedTime(startTime).TotalMilliseconds);
            hashes.Add(Convert.ToHexString(SHA256.HashData(pixels)));
        }
        Check(hashes.Count == film.FrameCount, "every embedded frame decodes and is unique");
        // Compare decoded content, independent of runtime timing or rendering metadata.
        // Measure the glance, body contour and two independent lanes of walkers.
        foreach (var (actor, x, y, width, height, poseA, poseB) in new[]
        {
            ("blue iris", 968, 147, 45, 33, 128, 202),
            ("amber iris", 1057, 138, 29, 32, 128, 202),
            ("hind paw", 645, 551, 179, 176, 189, 212),
            ("left boot", 58, 380, 274, 252, 322, 369),
            ("right boot", 1195, 349, 236, 243, 73, 98),
            ("raised tail", 420, 98, 306, 337, 310, 369),
            ("splash", 257, 437, 273, 234, 338, 369)
        })
        {
            film.Decode(poseA, pixels);
            byte[] prior = pixels.ToArray();
            film.Decode(poseB, pixels);
            int changed = 0;
            for (int py = y; py < y + height; ++py)
                for (int px = x; px < x + width; ++px)
                {
                    int offset = py * film.Stride + px * 4;
                    int delta = 0;
                    for (int channel = 0; channel < 3; ++channel)
                        delta += Math.Abs(prior[offset + channel] - pixels[offset + channel]);
                    if (delta > 98) ++changed;
                }
            Check(changed > width * height / 9,
                $"embedded {actor} changes substantially between poses {poseA} and {poseB} ({changed} pixels)");
        }
        int IrisArea(int frame, int left, bool amber, int top = 134)
        {
            film.Decode(frame, pixels);
            int hits = 0;
            for (int y = top; y < top + 60; ++y)
                for (int x = left; x < left + 78; ++x)
                {
                    int i = y * film.Stride + x * 4;
                    int b = pixels[i], g = pixels[i+1], r = pixels[i+2];
                    if (amber ? r > 150 && r-g > 36 && g-b > 42 : b > 120 && b-r > 20 && g > 80)
                        ++hits;
                }
            return hits;
        }
        Check(IrisArea(202, 956, false) > 300 && IrisArea(202, 1044, true) > 115 &&
              IrisArea(128, 956, false) < 30 && IrisArea(128, 1044, true) < 30,
            "the full turn reveals the blue near eye and the amber far eye together");
        Check(IrisArea(228, 956, false) > 300 && IrisArea(228, 1044, true) > 115 &&
              IrisArea(234, 956, false) is > 40 and < 190 &&
              Enumerable.Range(237, 6).All(f => IrisArea(f, 956, false) < 12 && IrisArea(f, 1044, true) < 12),
            "the lids narrow and meet over both irises during the blink");
        Check(IrisArea(246, 975, false, 155) > 25 && IrisArea(246, 1065, true, 155) > 25 &&
              IrisArea(251, 1030, false, 155) > 60 && IrisArea(251, 1030, true, 155) < 12 &&
              IrisArea(270, 1030, false, 155) < 12,
            "the reopened near eye stays blue as the cat turns away and leaves the profile");
        Find<RadioButton>("PlayNav").RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
        var playbackScene = Find<OutbreakScene>("Scene");
        playbackScene.SetPreviewTime(14.0/film.Fps);
        Check(playbackScene.PresentedFrame == 14, "the real WPF scene selects the requested composited frame");
        byte[] firstPreview = WindowPixels(window, 1248, 720);
        playbackScene.SetPreviewTime(15.0/film.Fps);
        Check(!firstPreview.AsSpan().SequenceEqual(WindowPixels(window, 1248, 720)),
            "offscreen WPF capture flushes the next frame to distinct pixels");
        playbackScene.UseStillFrame();
        Check(playbackScene.PresentedFrame == -1, "pausing replaces the current frame with the non-flashing poster");
        Click("SceneToggle");
        var original = new byte[44 + 44100 * 4 * 8];
        var resumed = new byte[original.Length];
        SceneAudio.Cue(0, original);
        SceneAudio.Cue(2.5, resumed);
        const int cut = 44100 * 10;
        Check(original.AsSpan(44 + cut).SequenceEqual(resumed.AsSpan(44, resumed.Length - cut - 44)) &&
              original.AsSpan(44, cut).SequenceEqual(resumed.AsSpan(resumed.Length - cut)),
            "stereo samples rotate at the correct resume instant and preserve the loop tail");
        Check(SceneAudio.Available && playbackScene.SoundEnabled && !playbackScene.SoundPlaying,
            "ambience is enabled by default but an offscreen preview stays silent");
        if (SystemParameters.ClientAreaAnimation) Click("SceneToggle");
        Check(Find<CheckBox>("AmbienceToggle").IsChecked == true && !JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)).SoundPreferenceSet,
            "saving other settings never records an explicit sound choice");
        Click("SoundToggle");
        Check(!playbackScene.SoundEnabled && Find<CheckBox>("AmbienceToggle").IsChecked == false &&
              JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)) is { BackgroundSound: false, SoundPreferenceSet: true },
            "home mute is explicit and reflected in settings");
        LauncherWindow Reopen(string path) => new(bundle, path, game, () => true, (_, _) => throw new Exception("Unexpected launch."));
        var muted = Reopen(profile);
        await muted.CheckComponentsAsync();
        Check(!((OutbreakScene)muted.FindName("Scene")).SoundEnabled &&
              JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)) is { BackgroundSound: false, SoundPreferenceSet: true },
            "a deliberate mute survives restart and automatic component verification");
        muted.Close();
        var legacyProfile = Path.Combine(root, "legacy-profile");
        Directory.CreateDirectory(legacyProfile);
        string legacyFile = SafeFiles.Under(legacyProfile, "preferences.json");
        File.WriteAllText(legacyFile, """{"animateBackground":true,"showStreetPoster":false,"backgroundSound":false,"servers":[{"name":"旧收藏","address":"localhost:27035"}],"selectedServer":"localhost:27035"}""");
        var migrated = Reopen(legacyProfile);
        await migrated.CheckComponentsAsync();
        Check(((OutbreakScene)migrated.FindName("Scene")).SoundEnabled &&
              JsonData.Read<Preferences>(File.ReadAllBytes(legacyFile)) is { BackgroundSound: true, AnimateBackground: true,
                ShowStreetPoster: false, SelectedServer: "localhost:27035", Servers: [{ Name: "旧收藏" }] },
            "an old implicit false migrates to audible without resetting server bookmarks or the chosen page");
        migrated.Close();
        Visit("SettingsNav");
        var ambience = Find<CheckBox>("AmbienceToggle");
        ambience.IsChecked = true;
        ambience.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
        Check(playbackScene.SoundEnabled && !playbackScene.SoundPlaying &&
              JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)) is { BackgroundSound: true, SoundPreferenceSet: true },
            "settings unmute restores the next home playback without starting audio in settings");
        Visit("PlayNav");
        if (SystemParameters.ClientAreaAnimation) Click("SceneToggle");
        var newPrefs = JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath));
        Check(newPrefs.AnimateBackground == !SystemParameters.ClientAreaAnimation,
            "home motion control persists an explicit override of the Windows default");
        Click("SceneToggle");
        Check(JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)).AnimateBackground == SystemParameters.ClientAreaAnimation,
            "the same motion button can restore playback");
        decodeElapsed.Sort();
        File.WriteAllBytes(Path.Combine(root, "film-receipt.json"), JsonData.Write(new
        {
            film.Width, film.Height, film.Fps, film.FrameCount, film.Duration,
            jpegDecodeMillisecondsMedian = decodeElapsed[decodeElapsed.Count/2],
            jpegDecodeMillisecondsP95 = decodeElapsed[(int)(decodeElapsed.Count*.95)]
        }));
        if (mode == "--design-screens")
        {
            var pictures = Path.Combine(root, "screens");
            Directory.CreateDirectory(pictures);
            playbackScene.SetPreviewTime(0.0 / film.Fps);
            WritePicture(window, Path.Combine(pictures, "ready.png"), 1248, 720);
            WritePicture(window, Path.Combine(pictures, "ready-compact.png"), 956, 634);
            WritePicture(window, Path.Combine(pictures, "ready-wide.png"), 1920, 790);
            WritePicture(window, Path.Combine(pictures, "native-wide.png"), 3440, 1440);
            playbackScene.SetPreviewTime(165.0 / film.Fps);
            WritePicture(window, Path.Combine(pictures, "profile.png"), 1248, 720);
            playbackScene.SetPreviewTime(202.0 / film.Fps);
            WritePicture(window, Path.Combine(pictures, "glance.png"), 1248, 720);
            Click("SceneExpandButton");
            WritePicture(window, Path.Combine(pictures, "expanded.png"), 1248, 720);
            Click("SceneExpandButton");
            Visit("PrintNav");
            WritePicture(window, Path.Combine(pictures, "poster.png"), 1248, 720);
            WritePicture(window, Path.Combine(pictures, "poster-compact.png"), 956, 634);
            WritePicture(window, Path.Combine(pictures, "poster-wide.png"), 1920, 790);
            WritePicture(window, Path.Combine(pictures, "native-poster.png"), 3440, 1440);
            Visit("PlayNav");
            Click("FooterServerButton");
            Click("AddServerButton");
            Find<TextBox>("ServerNameInput").Text = "测试服";
            Find<TextBox>("ServerAddressInput").Text = "192.0.2.16:27015";
            Click("SaveServerButton");
            WritePicture(window, Path.Combine(pictures, "servers.png"), 1248, 720);
            Click("EditServerButton");
            WritePicture(window, Path.Combine(pictures, "server-editor-compact.png"), 956, 634);
            Click("CancelServerButton");
            Find<RadioButton>("SettingsNav").RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            WritePicture(window, Path.Combine(pictures, "settings-compact.png"), 956, 634);
            Check(Find<ScrollViewer>("SettingsPage").ScrollableHeight < 1,
                "compact settings show the audio choice, update status and versions together");
        }
        if (mode == "--raw-preview") RenderFrames(window);
        if (mode == "--real-time") await RealTime(root, profile, game, bundle, Check);
        window.Close();
        File.WriteAllBytes(Path.Combine(root, "window-receipt.json"), JsonData.Write(new { passed = true, checks, gameExecuted = false }));
        Console.Error.WriteLine($"{checks.Count} real WPF and launch gate checks passed, with two intercepted process attempts.");
    }

    [DllImport("user32.dll")] private static extern nint SetActiveWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern nint GetActiveWindow();
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint GetThreadDesktop(uint threadId);
    [DllImport("user32.dll")] private static extern nint OpenInputDesktop(uint flags, bool inherit, uint desiredAccess);
    [DllImport("user32.dll")] private static extern bool CloseDesktop(nint desktop);
    [DllImport("user32.dll", ExactSpelling = true, CharSet = CharSet.Unicode)]
    private static extern bool GetUserObjectInformationW(nint objectHandle,
        int index, [Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder buffer, int bytes, out int needed);
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();

    private static string DesktopName(nint handle)
    {
        var name = new StringBuilder(128);
        if (handle == 0 || !GetUserObjectInformationW(handle, 2, name, name.Capacity * sizeof(char), out _))
            throw new InvalidOperationException("Could not verify the isolated Windows desktop.");
        return name.ToString();
    }

    private static void RequireIsolatedDesktop()
    {
        const uint readObjects = 1;
        string host = DesktopName(GetThreadDesktop(GetCurrentThreadId()));
        nint input = OpenInputDesktop(0, false, readObjects);
        try
        {
            if (!host.StartsWith("BingSangUiTest-", StringComparison.Ordinal) ||
                string.Equals(host, DesktopName(input), StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Real-time playback tests require an isolated desktop.");
        }
        finally { if (input != 0) CloseDesktop(input); }
    }

    private static async Task RealTime(string root, string profile, string game, Bundle bundle, Action<bool, string> check)
    {
        RequireIsolatedDesktop();
        string prefsPath = SafeFiles.Under(profile, "preferences.json");
        var prefs = JsonData.Read<Preferences>(File.ReadAllBytes(prefsPath)) with { AnimateBackground = true, ShowStreetPoster = false };
        File.WriteAllBytes(prefsPath, JsonData.Write(prefs));
        using var releaseCheck = new ManualResetEventSlim();
        var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var window = new LauncherWindow(bundle, profile, game, () => true,
            (_, _) => throw new InvalidOperationException("A process escaped the test gate."),
            path =>
            {
                entered.TrySetResult();
                if (!releaseCheck.Wait(TimeSpan.FromSeconds(35)))
                    throw new TimeoutException("Test never released component verification.");
                return bundle.Installed(path);
            });
        Window? cover = null;
        var scene = (OutbreakScene)window.FindName("Scene");
        var button = (Button)window.FindName("LaunchButton");
        var timestamps = new List<(int frame, double seconds)>(320);
        var clock = System.Diagnostics.Stopwatch.StartNew();
        void Capture(int frame)
        {
            if (frame >= 0 && (timestamps.Count == 0 || timestamps[^1].frame != frame))
                timestamps.Add((frame, clock.Elapsed.TotalSeconds));
        }
        try
        {
            window.Show();
            nint hwnd = new WindowInteropHelper(window).Handle;
            _ = SetActiveWindow(hwnd);
            await entered.Task.WaitAsync(TimeSpan.FromSeconds(12));
            scene.FramePresented += Capture;
            await WaitFor(() => timestamps.Count > 0);
            check(timestamps[0].frame == 0, "the first visible frame is the start of the tracking shot");
            using var process = System.Diagnostics.Process.GetCurrentProcess();
            var cpuStart = process.TotalProcessorTime;
            var allocated = GC.GetTotalAllocatedBytes();
            try { await Task.Delay(TimeSpan.FromSeconds(9.4)); }
            finally { scene.FramePresented -= Capture; }
            var cpuSeconds = (process.TotalProcessorTime - cpuStart).TotalSeconds;
            long managedBytes = GC.GetTotalAllocatedBytes() - allocated;
            File.WriteAllBytes(Path.Combine(root, "isolated-window-state.json"), JsonData.Write(new
            {
                window.IsActive, window.IsLoaded, window.IsVisible, state = window.WindowState.ToString(),
                cpuSeconds, managedBytes, presentedCount = timestamps.Count,
                scene.IsAnimating, scene.PresentedFrame, scenePlaying = scene.Playing, animations = SystemParameters.ClientAreaAnimation,
                activeHwnd = GetActiveWindow().ToInt64(), foregroundHwnd = GetForegroundWindow().ToInt64(), hwnd = hwnd.ToInt64(),
                frames = timestamps.Select(row => new { frame = row.frame, time = row.seconds }).ToArray()
            }));
            check(window.IsActive && scene.IsAnimating && timestamps.Count >= 460,
                "the active WPF window presents across a full loop during the blocked MetaHook check");
            int wraps = 0;
            double maximumGapSeconds = 0;
            for (int i = 1; i < timestamps.Count; ++i)
            {
                var last = timestamps[i - 1];
                var next = timestamps[i];
                if (last.frame >= 472 && next.frame <= 7) wraps++;
                maximumGapSeconds = Math.Max(maximumGapSeconds, next.seconds - last.seconds);
            }
            check(wraps == 1 && timestamps.Any(row => row.frame is >= 197 and <= 206),
                "the real WPF scene passes the glance and loops back through frame zero");
            check(maximumGapSeconds < .4, "the isolated WPF playback did not stall for 400 milliseconds");
            check(!button.IsEnabled, "the real game button stays disabled while the film plays during MetaHook verification");
            var soundButton = (Button)window.FindName("SoundToggle");
            check(scene.SoundPlaying && ((Border)window.FindName("SoundWarning")).Visibility == Visibility.Collapsed,
                "Windows accepts playback through a complete movie loop");
            soundButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            check(!scene.SoundPlaying && scene.IsAnimating && !button.IsEnabled, "muting live audio keeps animation and the initial launch lock");
            soundButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            check(scene.SoundPlaying && scene.IsAnimating && !button.IsEnabled, "live unmute resumes the film sound while checking");
            byte[] activeBefore = WindowPixels(window, 1248, 720);
            await Task.Delay(240);
            byte[] activeAfter = WindowPixels(window, 1248, 720);
            check(!activeBefore.SequenceEqual(activeAfter),
                "WPF renders distinct pixels while the real MetaHook check is still pending");
            check(!button.IsEnabled, "drawing multiple film frames does not admit a game launch");
            var print = (RadioButton)window.FindName("PrintNav");
            print.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            await window.LaunchSelectedAsync();
            byte[] still = WindowPixels(window, 1248, 720);
            await Task.Delay(210);
            check(scene.ShowPrint && !button.IsEnabled && !scene.IsAnimating && !scene.SoundPlaying && scene.PresentedFrame == -1 &&
                still.SequenceEqual(WindowPixels(window, 1248, 720)),
                "switching to the independent static print stops the decoder without admitting launch");
            ((RadioButton)window.FindName("PlayNav")).RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            await WaitFor(() => scene.PresentedFrame >= 0);
            check(!scene.ShowPrint && scene.IsAnimating && scene.SoundPlaying && !button.IsEnabled,
                "resuming the tracking shot during verification still blocks launch");
            for (int cycle = 0; cycle < 8; cycle++)
            {
                print.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
                ((RadioButton)window.FindName("PlayNav")).RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            }
            await WaitFor(() => scene.PresentedFrame >= 0);
            check(scene.IsAnimating && scene.SoundPlaying && !scene.ShowPrint && !button.IsEnabled,
                "rapid switching resumes one decoder, still blocked by component inspection");
            var expansion = (Button)window.FindName("SceneExpandButton");
            var title = (StackPanel)window.FindName("HeroCopy");
            var viewport = (FrameworkElement)window.FindName("FilmViewport");
            double oldWidth = viewport.ActualWidth;
            expansion.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await WaitFor(() => title.Visibility == Visibility.Collapsed);
            int before = scene.PresentedFrame;
            await WaitFor(() => scene.PresentedFrame >= 0 && scene.PresentedFrame != before);
            check(scene.IsAnimating && viewport.ActualWidth == oldWidth && title.Visibility == Visibility.Collapsed && !button.IsEnabled,
                "hiding the headline during initial verification preserves live motion and the disabled start");
            var escape = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(window)!, 0, Key.Escape)
            { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            window.RaiseEvent(escape);
            await WaitFor(() => title.Visibility == Visibility.Visible);
            check(escape.Handled && title.Visibility == Visibility.Visible && !button.IsEnabled,
                "Escape restores the overview while the initial verification still blocks starting");
            var motion = (Button)window.FindName("SceneToggle");
            motion.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            check(!scene.IsAnimating && !scene.SoundPlaying && scene.PresentedFrame == -1 && !button.IsEnabled,
                "the overlay control pauses to the poster without changing launch permission");
            motion.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await WaitFor(() => scene.PresentedFrame >= 0);
            await window.LaunchSelectedAsync();
            releaseCheck.Set();
            await WaitFor(() => button.IsEnabled);
            var servers = (RadioButton)window.FindName("ServersNav");
            servers.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            check(!scene.IsAnimating && !scene.SoundPlaying && scene.PresentedFrame == -1, "navigating away pauses the actual background and audio");
            var home = (RadioButton)window.FindName("PlayNav");
            home.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
            await WaitFor(() => scene.PresentedFrame >= 0);
            cover = new Window { Width = 260, Height = 180, ShowInTaskbar = false, Content = "isolated test" };
            cover.Show();
            _ = SetActiveWindow(new WindowInteropHelper(cover).Handle);
            await WaitFor(() => !window.IsActive);
            check(!scene.IsAnimating && !scene.SoundPlaying && scene.PresentedFrame == -1, "losing focus stops composited playback and audio");
            cover.Close();
            cover = null;
            _ = SetActiveWindow(hwnd);
            await WaitFor(() => scene.PresentedFrame >= 0);
            window.WindowState = WindowState.Minimized;
            await WaitFor(() => scene.PresentedFrame < 0);
            check(!scene.IsAnimating && !scene.SoundPlaying, "minimizing stops composited playback and audio");
            var observed = timestamps.Select(row => new { frame = row.frame, time = row.seconds }).ToArray();
            File.WriteAllBytes(Path.Combine(root, "real-time-receipt.json"), JsonData.Write(new
            {
                passed = true, windowsAnimations = SystemParameters.ClientAreaAnimation,
                isolated = true, wraps, maximumGapSeconds, frames = observed
            }));
        }
        finally
        {
            releaseCheck.Set();
            cover?.Close();
            window.Close();
        }
    }

    private static async Task WaitFor(Func<bool> predicate)
    {
        for (int i = 0; i < 80; ++i)
        {
            if (predicate()) return;
            await Task.Delay(25);
        }
        throw new TimeoutException("Timed out waiting for the real launcher window state.");
    }

    private static FrameworkElement Arrange(LauncherWindow window, Size size)
    {
        var surface = (FrameworkElement)window.Content;
        surface.Measure(size);
        surface.Arrange(new Rect(size));
        surface.UpdateLayout();
        return surface;
    }

    private static Rect Bounds(FrameworkElement surface, FrameworkElement element) =>
        element.TransformToAncestor(surface).TransformBounds(new Rect(element.RenderSize));

    private static void WritePicture(LauncherWindow window, string file, int width, int height)
    {
        var surface = Arrange(window, new Size(width, height));
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(surface);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var target = File.Open(file, FileMode.CreateNew);
        encoder.Save(target);
    }

    private static byte[] WindowPixels(LauncherWindow window, int width, int height)
    {
        var surface = Arrange(window, new Size(width, height));
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(surface);
        var pixels = new byte[width * height * 4];
        bitmap.CopyPixels(pixels, width * 4, 0);
        return pixels;
    }

    private static void RenderFrames(LauncherWindow window)
    {
        const int width = 1248, height = 720;
        var film = OutbreakMovie.Embedded.Value;
        using var output = Console.OpenStandardOutput();
        var home = (RadioButton)window.FindName("PlayNav");
        home.RaiseEvent(new RoutedEventArgs(RadioButton.ClickEvent));
        var scene = (OutbreakScene)window.FindName("Scene");
        var surface = (FrameworkElement)window.Content;
        var size = new Size(width, height);
        surface.Measure(size);
        surface.Arrange(new Rect(size));
        surface.UpdateLayout();
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        var pixels = new byte[width * height * 4];
        var frameHashes = new HashSet<string>();
        for (int number = 0; number < film.FrameCount; number++)
        {
            scene.SetPreviewTime(number / (double)film.Fps);
            surface.UpdateLayout();
            bitmap.Clear();
            bitmap.Render(surface);
            bitmap.CopyPixels(pixels, width * 4, 0);
            if (!frameHashes.Add(Convert.ToHexString(SHA256.HashData(pixels))))
                throw new InvalidOperationException($"Repeated pixels in offscreen WPF frame {number}.");
            output.Write(pixels);
        }
        Console.Error.WriteLine($"{frameHashes.Count} distinct WPF composite frames at {film.Fps} FPS.");
    }

    private sealed class Endpoint : IDisposable
    {
        private readonly TcpListener listener = new(IPAddress.Loopback, 0);
        private readonly CancellationTokenSource stopping = new();
        private readonly Task server;
        private Gate? gate;
        public byte[] Manifest = [];
        public byte[] App = [], Part = [];
        public byte[] Blob = [];
        public int ManifestRequests;
        public string Root { get; }

        public sealed record Gate(TaskCompletionSource Entered, TaskCompletionSource Resume);
        public Endpoint()
        {
            listener.Start();
            Root = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}/goldcraft/";
            server = Task.Run(Serve);
        }
        public Gate PauseNextManifest() => gate = new(new(TaskCreationOptions.RunContinuationsAsynchronously),
            new(TaskCreationOptions.RunContinuationsAsynchronously));

        private async Task Serve()
        {
            var stop = stopping.Token;
            while (!stop.IsCancellationRequested)
            {
                try
                {
                    using var client = await listener.AcceptTcpClientAsync(stop);
                    await using var stream = client.GetStream();
                    using var reader = new StreamReader(stream, Encoding.ASCII, leaveOpen: true);
                    string first = await reader.ReadLineAsync(stop) ?? "";
                    while (!string.IsNullOrEmpty(await reader.ReadLineAsync(stop))) { }
                    byte[] bytes;
                    if (first.Contains("/app.json ", StringComparison.Ordinal)) bytes = App;
                    else if (first.Contains("/parts/", StringComparison.Ordinal)) bytes = Part;
                    else if (first.Contains("/manifest.json ", StringComparison.Ordinal))
                    {
                        Interlocked.Increment(ref ManifestRequests);
                        if (Interlocked.Exchange(ref gate, null) is Gate pending)
                        {
                            pending.Entered.TrySetResult();
                            await pending.Resume.Task.WaitAsync(stop);
                        }
                        bytes = Manifest;
                    }
                    else if (first.Contains("/blobs/", StringComparison.Ordinal)) bytes = Blob;
                    else bytes = [];
                    string status = bytes.Length == 0 ? "404 Not Found" : "200 OK";
                    await stream.WriteAsync(Encoding.ASCII.GetBytes(
                        $"HTTP/1.1 {status}\r\nContent-Length: {bytes.Length}\r\nConnection: close\r\n\r\n"), stop);
                    await stream.WriteAsync(bytes, stop);
                }
                catch (OperationCanceledException) { return; }
                catch (IOException) when (!stop.IsCancellationRequested) { }
            }
        }

        public void Dispose()
        {
            stopping.Cancel();
            listener.Stop();
            try { server.GetAwaiter().GetResult(); }
            catch (SocketException) when (stopping.IsCancellationRequested) { }
            stopping.Dispose();
        }
    }
}
