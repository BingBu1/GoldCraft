// Offline operator entry. The public channel contains only app.json and its named parts.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using System.Collections.Generic;

namespace BingSang.Publisher
{
    // Populated by JavaScriptSerializer after reading the embedded or signed data.
#pragma warning disable 0649
    internal sealed class Metadata
    {
        public string product, bundle, version, oldHost, start, modulus, exponent;
        public Dictionary<string,string> hashes;
    }
    internal sealed class Envelope { public string payload, signature; }
    internal sealed class Release
    {
        public string product, bundleId, version, sha256;
        public long bytes;
        public string[] parts;
    }
    internal sealed class Game { public string bundleId; public int schema; public long sequence; }

#pragma warning restore 0649
    internal sealed class Install
    {
        const int Block = 4 << 20, Limit = 32 << 10;
        const string Title = "冰桑 · 启动器发布";
        static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);
        static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 8 << 20 };
        static readonly Regex Digest = new Regex(@"\A[0-9a-f]{64}\z", RegexOptions.CultureInvariant);
        static readonly string[] Helpers = { "Files.ps1", "Lifecycle.ps1", "Update-Server.ps1", "RoomHost.exe", "app.json" };
        readonly Metadata meta;
        readonly string root, host, channel, cache, appPath, partsPath, gamePath;
        readonly byte[] app;
        readonly Release release;
        readonly RSA key;
        string previous, gameHash;
        long sequence;
        bool first;
        int missing;

        static void Require(bool ok, string message)
        {
            if (!ok) throw new InvalidDataException(message);
        }
        static string Hex(byte[] b) { return BitConverter.ToString(b).Replace("-", "").ToLowerInvariant(); }
        static string Hash(byte[] b)
        {
            using (var sha = SHA256.Create()) return Hex(sha.ComputeHash(b));
        }
        static string FileHash(string path)
        {
            using (var f = File.OpenRead(Plain(path)))
            using (var sha = SHA256.Create()) return Hex(sha.ComputeHash(f));
        }
        static string Plain(string path)
        {
            string full = Path.GetFullPath(path);
            for (string p = full; p != null; p = Path.GetDirectoryName(p))
            {
                try { Require((File.GetAttributes(p) & FileAttributes.ReparsePoint) == 0, "不支持链接或重定向目录。"); }
                catch (FileNotFoundException) { }
                catch (DirectoryNotFoundException) { }
            }
            return full;
        }
        static string Under(string root, string path)
        {
            string prefix = root.TrimEnd('\\') + "\\";
            string full = Plain(Path.Combine(prefix, path));
            Require(full.StartsWith(prefix, StringComparison.OrdinalIgnoreCase), "路径超出服务器目录。");
            return full;
        }
        static byte[] Read(Stream stream, int max)
        {
            using (stream)
            {
                Require(stream.Length > 0 && stream.Length <= max, "文件大小异常。");
                byte[] bytes = new BinaryReader(stream).ReadBytes((int)stream.Length);
                Require(bytes.Length == stream.Length, "文件不完整。");
                return bytes;
            }
        }
        static Stream Embedded(string name)
        {
            Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name);
            Require(s != null, "发布工具缺少内置文件。");
            return s;
        }
        byte[] Resource(string name)
        {
            byte[] data = Read(Embedded(name), 16 << 20);
            Require(Hash(data) == meta.hashes[name], "发布工具损坏，请重新获取完整文件。");
            return data;
        }
        static T Parse<T>(byte[] b) where T : class
        {
            // The framework includes the entire failing document in some
            // exceptions. Do not put a manifest or server settings in a dialog.
            try
            {
                T value = Json.Deserialize<T>(Utf8.GetString(b).TrimStart('\ufeff'));
                if (value == null) throw new InvalidDataException("服务器配置或更新清单为空，已取消发布。");
                return value;
            }
            catch (ArgumentException) { }
            catch (FormatException) { }
            catch (InvalidOperationException) { }
            catch (OverflowException) { }
            throw new InvalidDataException("服务器配置或更新清单格式无效，请核对原文件。");
        }
        T Verify<T>(byte[] b) where T : class
        {
            Envelope envelope = Parse<Envelope>(b);
            Require(!String.IsNullOrEmpty(envelope.payload) && !String.IsNullOrEmpty(envelope.signature),
                "更新清单缺少正文或签名，已取消发布。");
            byte[] body, signature;
            try
            {
                body = Convert.FromBase64String(envelope.payload);
                signature = Convert.FromBase64String(envelope.signature);
            }
            catch (FormatException) { throw new InvalidDataException("更新清单编码错误，已取消发布。"); }
            Require(key.VerifyData(body, signature, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1),
                "更新清单签名无效，已取消发布。");
            return Parse<T>(body);
        }
        Release VerifyApp(byte[] data)
        {
            Release r = Verify<Release>(data);
            Version v;
            Require(r.product == meta.product && r.bundleId == meta.bundle &&
                Version.TryParse(r.version, out v) && v.Revision >= 0 && v.ToString(4) == r.version &&
                r.bytes > 0 && r.bytes <= 256 << 20 && r.sha256 != null && Digest.IsMatch(r.sha256) && r.parts != null &&
                r.parts.Length == (r.bytes + Block - 1) / Block && Array.TrueForAll(r.parts, part => part != null && Digest.IsMatch(part)),
                "启动器清单和当前渠道不匹配。");
            return r;
        }
        Install(string folder, RSA publicKey)
        {
            root = Plain(folder).TrimEnd('\\');
            Require(root.Length > 3 && Directory.Exists(root), "请选择实际的房间服务器根目录。");
            host = Under(root, "RoomHost.exe");
            channel = Under(root, @"cs\launcher-public");
            cache = Under(root, ".bingsang-current-update");
            partsPath = Under(channel, "parts");
            gamePath = Under(channel, "manifest.json");
            appPath = Under(channel, "app.json");
            meta = Parse<Metadata>(Read(Embedded("release"), 16384));
            key = publicKey;
            key.ImportParameters(new RSAParameters { Modulus = Convert.FromBase64String(meta.modulus),
                Exponent = Convert.FromBase64String(meta.exponent) });
            app = Resource("app.json");
            release = VerifyApp(app);
            Require(release.version == meta.version && release.sha256 == meta.hashes["launcher"],
                "程序版本与内置签名不一致。");
        }

        static string Quote(string value)
        {
            Require(!value.Contains("\""), "路径含有无效字符。");
            return "\"" + value + "\"";
        }
        // RoomHost checks settings, catalog and the signed core DLLs before
        // its exclusive port probe. A live lobby already owns that UDP socket.
        // Accept that one result only for an exact root, path and ready PID.
        static bool Serving(string folder, string error)
        {
            var properties = Parse<Dictionary<string,object>>(Read(
                File.OpenRead(Under(folder, "server-settings.json")), 1 << 20));
            int port = properties.ContainsKey("csPort") ? Convert.ToInt32(properties["csPort"]) : 27015;
            if (error.Trim() != "RoomHost: UDP " + port + " unavailable, stop the conflicting service first") return false;
            string runtime = Under(folder, "RoomHost.exe");
            foreach (Process p in Process.GetProcessesByName("RoomHost"))
            using (p)
            {
                try
                {
                    if (!String.Equals(p.MainModule.FileName, runtime, StringComparison.OrdinalIgnoreCase)) continue;
                    var info = new ProcessStartInfo(runtime, "--status " + Quote(folder) + " " + p.Id) {
                        UseShellExecute = false, WorkingDirectory = folder, CreateNoWindow = true
                    };
                    using (Process check = Process.Start(info))
                    {
                        check.WaitForExit();
                        if (check.ExitCode == 0 && !p.HasExited) return true;
                    }
                }
                catch (InvalidOperationException) { }
                catch (System.ComponentModel.Win32Exception) { }
            }
            return false;
        }
        static void Run(string program, string args, string folder, string failure, bool checking = false)
        {
            var config = new ProcessStartInfo(Plain(program), args) {
                WorkingDirectory = folder, UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardOutput = true, RedirectStandardError = true
            };
            using (Process child = Process.Start(config))
            {
                var stdout = child.StandardOutput.ReadToEndAsync();
                var stderr = child.StandardError.ReadToEndAsync();
                child.WaitForExit();
                string output = stdout.Result, error = stderr.Result;
                if (child.ExitCode != 0)
                {
                    if (checking && child.ExitCode == 1 && output.Contains("core files verified.") &&
                        Serving(folder, error)) return;
                    // Only show diagnostics to the operator. Never package server logs.
                    if (Console.IsErrorRedirected) Console.Error.WriteLine(output + error);
                    throw new InvalidOperationException(failure);
                }
            }
        }
        string CurrentApp()
        {
            Require(!Directory.Exists(Plain(appPath)), "app.json 被目录占用。");
            if (!File.Exists(appPath)) return "none";
            byte[] old = Read(File.OpenRead(appPath), Limit);
            Release current = VerifyApp(old);
            Require(new Version(current.version) <= new Version(release.version), "服务器上的启动器版本更高，已阻止回退。");
            Require(current.version != release.version || Hash(old) == Hash(app), "同一版本存在两份不同的发布内容。");
            return Hash(old);
        }
        void CheckServer()
        {
            Require(File.Exists(host) && File.Exists(gamePath) && File.Exists(Under(root, "Start-Rooms.cmd")),
                "没有找到 RoomHost.exe、Start-Rooms.cmd 和游戏清单。请选择房间服根目录。");
            string installed = FileHash(host);
            first = installed == meta.oldHost;
            Require((first || installed == meta.hashes["RoomHost.exe"]) &&
                FileHash(Under(root, "Start-Rooms.cmd")) == meta.start, "当前大厅程序或启动脚本不在已验证范围，未覆盖。");
            byte[] data = Read(File.OpenRead(Plain(gamePath)), 8 << 20);
            gameHash = Hash(data);
            Game game = Verify<Game>(data);
            Require(game.schema == 2 && game.bundleId == meta.bundle && game.sequence > 0, "房间服使用其他游戏渠道。");
            sequence = game.sequence;
            previous = CurrentApp();
            if (first) foreach (string name in Helpers) Resource(name);
            Run(host, "--check " + Quote(root), root, "大厅自检失败，请先在服务端运行 Check-Rooms.cmd。", true);
        }

        // Write to a private sibling first. Only this verified temporary file
        // can replace a live manifest. Never truncate an existing shared file.
        static void NewFile(string path, byte[] data, string expected)
        {
            using (var file = new FileStream(Plain(path), FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                file.Write(data, 0, data.Length);
                file.Flush(true);
            }
            Require(FileHash(path) == expected, "磁盘写入后校验失败。");
        }
        static void Put(string path, byte[] data, string expected, string before)
        {
            string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                NewFile(temp, data, expected);
                if (before == "none") File.Move(temp, Plain(path));
                else
                {
                    Require(FileHash(path) == before, "发布文件在检查后被修改，已停止。");
                    File.Replace(temp, Plain(path), null);
                }
            }
            finally { if (File.Exists(Plain(temp))) File.Delete(temp); }
        }
        void Parts(bool install)
        {
            if (install) Directory.CreateDirectory(Plain(partsPath));
            Require(!File.Exists(Plain(partsPath)), "parts 路径被普通文件占用。");
            int count = 0;
            using (var reader = new BinaryReader(Embedded("launcher")))
            using (var sha = SHA256.Create())
            {
                Require(reader.BaseStream.Length == release.bytes, "内置启动器长度错误。");
                foreach (string id in release.parts)
                {
                    int n = (int)Math.Min(Block, release.bytes - reader.BaseStream.Position);
                    byte[] part = reader.ReadBytes(n);
                    Require(part.Length == n && Hash(part) == id, "启动器分块校验失败。");
                    sha.TransformBlock(part, 0, n, null, 0);
                    string path = Under(partsPath, id + ".bin");
                    Require(!Directory.Exists(path), "更新块被目录占用。");
                    if (!File.Exists(path))
                    {
                        count++;
                        if (install) Put(path, part, id, "none");
                        else continue;
                    }
                    Require(new FileInfo(path).Length == n && FileHash(path) == id, "现有同名分块已损坏，未切换版本。");
                }
                sha.TransformFinalBlock(new byte[0], 0, 0);
                Require(Hex(sha.Hash) == release.sha256, "启动器整体校验失败。");
            }
            if (!install) missing = count;
        }
        void Unchanged(string expectHost)
        {
            Require(FileHash(host) == expectHost && FileHash(gamePath) == gameHash &&
                FileHash(Under(root, "Start-Rooms.cmd")) == meta.start && CurrentApp() == previous,
                "服务器文件在预检后发生变化，请重新检查。");
        }
        void Activate(bool leaveStopped)
        {
            string stage = Under(cache, "launcher-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage);
            try
            {
                foreach (string file in Helpers)
                    NewFile(Under(stage, file), Resource(file), meta.hashes[file]);
                Run(Under(stage, "RoomHost.exe"), "--check " + Quote(root), root,
                    "新大厅与原游戏清单或当前设置不兼容，已取消启用。", true);
                // Use the project's guarded Windows lifecycle only for the old
                // signed-inventory host. Ordinary content releases need no stop.
                string system = Environment.GetFolderPath(Environment.SpecialFolder.System);
                string script = Under(stage, "Update-Server.ps1");
                string args = "-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
                    Quote(script) + " -TargetDirectory " + Quote(root) + " -GameHash " + gameHash +
                    " -Before " + previous + (leaveStopped ? " -NoRestart" : "");
                Run(Under(system, @"WindowsPowerShell\v1.0\powershell.exe"), args, stage,
                    "大厅启用或自动恢复启动未完成。请检查服务状态和 .bingsang-current-update 下的备份。");
            }
            finally
            {
                foreach (string file in Helpers)
                {
                    string path = Under(stage, file);
                    if (File.Exists(path) && FileHash(path) == meta.hashes[file]) File.Delete(path);
                }
                Directory.Delete(Plain(stage), false);
            }
        }
        static FileStream Lock(string folder, string name)
        {
            return File.Open(Under(folder, name), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        }
        void Publish(bool leaveStopped)
        {
            Directory.CreateDirectory(Plain(cache));
            using (Lock(cache, "launcher-publish.lock"))
            using (first ? null : Lock(cache, "automatic-operation.lock"))
            {
                Unchanged(first ? meta.oldHost : meta.hashes["RoomHost.exe"]);
                Parts(true);
                if (first) Activate(leaveStopped);
                else if (previous != Hash(app))
                {
                    Unchanged(meta.hashes["RoomHost.exe"]);
                    if (previous != "none")
                    {
                        string backup = Under(cache, "app-" + previous + ".bak");
                        if (!File.Exists(backup)) Put(backup, File.ReadAllBytes(Plain(appPath)), previous, "none");
                        Require(FileHash(backup) == previous, "上个启动器清单未能安全备份。");
                    }
                    Put(appPath, app, Hash(app), previous);
                }
                Require(FileHash(host) == meta.hashes["RoomHost.exe"] && FileHash(gamePath) == gameHash &&
                    CurrentApp() == Hash(app), "未能确认发布结果。请检查服务端。");
            }
        }
        string Description(bool leaveStopped)
        {
            string operation = first ? "首次启用会更换大厅程序。若大厅正在运行，当前对局会结束。"
                + (leaveStopped ? "本次启用后保持停服。" : "原先运行的大厅按原脚本重启，原先停服则保持停止。")
                : "大厅已支持自更新。本次发布无需重启。";
            return String.Format(CultureInfo.InvariantCulture,
                "启动器 {0}   ·   {1} 个分块待添加\r\n保留游戏清单 {2}、服务器设置和全部旧分块。\r\n\r\n{3}\r\n\r\n{4}",
                release.version, missing, sequence, operation, root);
        }
        // The two large verification passes must not make the operator think
        // double-click failed. Closing the progress UI cannot interrupt a swap.
        static void Busy(string message, Action work)
        {
            Exception failure = null;
            using (var form = new Form())
            using (var bar = new ProgressBar())
            using (var label = new Label())
            {
                form.Text = Title;
                form.FormBorderStyle = FormBorderStyle.FixedDialog;
                form.StartPosition = FormStartPosition.CenterScreen;
                form.ClientSize = new System.Drawing.Size(450, 114);
                form.AutoScaleMode = AutoScaleMode.Dpi;
                form.ControlBox = false;
                form.Font = System.Drawing.SystemFonts.MessageBoxFont;
                label.Text = message;
                label.SetBounds(22, 18, 406, 42);
                bar.SetBounds(22, 70, 406, 12);
                bar.Style = ProgressBarStyle.Marquee;
                bar.MarqueeAnimationSpeed = 35;
                form.Controls.Add(label);
                form.Controls.Add(bar);
                bool complete = false;
                form.FormClosing += delegate(object sender, FormClosingEventArgs e)
                {
                    if (!complete && e.CloseReason == CloseReason.UserClosing) e.Cancel = true;
                };
                form.Shown += async delegate
                {
                    try { await System.Threading.Tasks.Task.Run(work); }
                    catch (Exception error) { failure = error; }
                    finally
                    {
                        complete = true;
                        form.Close();
                    }
                };
                form.ShowDialog();
            }
            if (failure != null) throw new InvalidOperationException(failure.Message, failure);
        }

        static string ServerFolder()
        {
            string here = AppDomain.CurrentDomain.BaseDirectory;
            if (File.Exists(Path.Combine(here, "RoomHost.exe"))) return here;
            using (var dialog = new FolderBrowserDialog())
            {
                dialog.ShowNewFolderButton = false;
                dialog.Description = "选择含 RoomHost.exe 和 Start-Rooms.cmd 的房间服务器目录";
                return dialog.ShowDialog() == DialogResult.OK ? dialog.SelectedPath : null;
            }
        }
        [STAThread]
        static int Main(string[] args)
        {
            bool gui = args.Length == 0;
            try
            {
                if (!gui)
                {
                    // A WinExe may have redirected pipes but no console handle.
                    Console.SetOut(new StreamWriter(Console.OpenStandardOutput(), Utf8) { AutoFlush = true });
                    Console.SetError(new StreamWriter(Console.OpenStandardError(), Utf8) { AutoFlush = true });
                }
                if (gui) Application.EnableVisualStyles();
                else Require((args.Length == 2 && (args[0] == "--plan" || args[0] == "--apply")) ||
                    (args.Length == 3 && args[0] == "--apply" && args[2] == "--no-restart"),
                    "用法  --plan 服务器目录  或  --apply 服务器目录 [--no-restart]");
                string folder = gui ? ServerFolder() : args[1];
                if (String.IsNullOrEmpty(folder)) return 2;
                using (var rsa = RSA.Create())
                {
                    var setup = new Install(folder, rsa);
                    Action inspect = delegate { setup.CheckServer(); setup.Parts(false); };
                    if (gui) Busy("正在核对大厅程序、签名清单和启动器分块…", inspect);
                    else inspect();
                    string notice = setup.Description(args.Length == 3);
                    if (!gui)
                    {
                        Console.WriteLine(notice);
                        if (args[0] == "--plan") return 0;
                    }
                    else if (MessageBox.Show(notice + "\r\n\r\n确认发布？", Title, MessageBoxButtons.OKCancel,
                                 MessageBoxIcon.Information, MessageBoxDefaultButton.Button2) != DialogResult.OK) return 2;
                    if (gui) Busy(setup.first ? "正在启用启动器更新并恢复大厅状态，请勿关闭…" :
                        "正在写入分块并切换版本，大厅继续在线…", delegate { setup.Publish(false); });
                    else setup.Publish(args.Length == 3);
                    string result = "启动器 " + setup.release.version + " 已写入发布目录。大厅在线时，支持自更新的玩家下次打开会检查新版。";
                    if (gui) MessageBox.Show(result, Title, MessageBoxButtons.OK, MessageBoxIcon.Information);
                    else Console.WriteLine(result);
                }
                return 0;
            }
            catch (Exception error)
            {
                if (gui) MessageBox.Show(error.Message, Title, MessageBoxButtons.OK, MessageBoxIcon.Error);
                else Console.Error.WriteLine(error.Message);
                return 1;
            }
        }
    }
}
