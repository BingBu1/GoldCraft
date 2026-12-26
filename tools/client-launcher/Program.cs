using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Windows;

namespace GoldCraft.Launcher;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        string? Option(string name)
        {
            int index = Array.IndexOf(args, name);
            return index >= 0 && index + 1 < args.Length ? args[index + 1] : null;
        }

        if (args is ["--replace-launcher", var ticket, var parent])
        {
            try { return AppUpdate.Replace(Guid.ParseExact(ticket, "N"), int.Parse(parent)); }
            catch { return 2; }
        }
        string? preview = Option("--render-preview");
        try
        {
            string data = SafeFiles.Plain(Option("--data-root") ??
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BingSangLauncher"));
            Directory.CreateDirectory(data);
            using var single = new Mutex(true, @"Local\BingSangLauncher-" +
                Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(data.ToUpperInvariant())))[..16], out bool first);
            if (!first)
            {
                if (preview == null) MessageBox.Show("启动器已经打开。", "冰桑启动器", MessageBoxButton.OK, MessageBoxImage.Information);
                return 1;
            }
            var app = new Application();
            var window = new LauncherWindow(Bundle.Embedded(), data, Option("--game-directory"));
            if (preview != null)
            {
                double seconds = double.TryParse(Option("--preview-time"), CultureInfo.InvariantCulture, out double parsed) && double.IsFinite(parsed)
                    ? Math.Clamp(parsed, 0, 3600) : 0;
                int width = int.TryParse(Option("--preview-width"), out int w) ? Math.Clamp(w, 956, 3840) : 1248;
                int height = int.TryParse(Option("--preview-height"), out int h) ? Math.Clamp(h, 634, 2160) : 720;
                window.RenderPreview(SafeFiles.Plain(preview), Option("--preview-page") ?? "play", seconds, width, height);
                return 0;
            }
            if (Guid.TryParseExact(Option("--updated") ?? Option("--rolled-back"), "N", out var ticketId))
            {
                window.Restarted(Option("--rolled-back") != null);
                _ = Task.Run(() => AppUpdate.Cleanup(data, ticketId));
            }
            return app.Run(window);
        }
        catch (Exception e)
        {
            if (preview == null) MessageBox.Show("启动器暂时无法打开，请确认文件完整且运行目录可写。", "冰桑启动器", MessageBoxButton.OK, MessageBoxImage.Error);
            else Console.Error.WriteLine(e);
            return 1;
        }
    }
}
