// SPDX-License-Identifier: GPL-3.0-or-later
// Windows operator entry for a verified room update. Uses the inbox .NET Framework.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;

[assembly: AssemblyTitle("冰桑一键更新开服")]
[assembly: AssemblyProduct("冰桑大灾变 · 房间服务")]
[assembly: AssemblyVersion("2026.12.25.1")]

namespace BingSang
{
    internal static class OneClick
    {
        static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 1048576, RecursionLimit = 24 };
        static readonly Assembly Self = Assembly.GetExecutingAssembly();
        static Dictionary<string, string> release;
        static bool Interactive { get { return !Console.IsInputRedirected && !Console.IsOutputRedirected; } }
        static void Check(bool condition, string message)
        {
            if (!condition) throw new InvalidDataException(message);
        }

        static string Hash(Stream input)
        {
            using (var hash = SHA256.Create())
                return BitConverter.ToString(hash.ComputeHash(input)).Replace("-", "").ToLowerInvariant();
        }

        static string FileHash(string name)
        {
            using (var stream = File.OpenRead(name)) return Hash(stream);
        }

        static string Plain(string path)
        {
            string full = Path.GetFullPath(path).TrimEnd('\\');
            Check(Regex.IsMatch(full, @"^[A-Za-z]:\\") && full.IndexOfAny(new [] {'"', '\r', '\n'}) < 0,
                "请选择本机磁盘上的原服目录。");
            for (var dir = new DirectoryInfo(full); dir != null; dir = dir.Parent)
                Check(dir.Exists && (dir.Attributes & FileAttributes.ReparsePoint) == 0, "请使用现有真实目录，不能经过目录链接。");
            return full;
        }

        static bool IsServer(string root)
        {
            return new [] { "server-settings.json", "Start.cmd", @"cs\hlds.exe", @"scripts\Start-Servers.ps1" }
                .All(name => File.Exists(Path.Combine(root, name)));
        }

        static string ChooseRoot(string specified)
        {
            if (specified == null)
            {
                var here = Path.GetDirectoryName(Self.Location);
                var choices = new [] { here, Path.Combine(here, "GoldCraft-Servers"), release["default"] }
                    .Where(IsServer).Select(Plain).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
                if (choices.Length == 1) return choices[0];
                Check(Interactive, "请用 --root 指定有 Start.cmd 和 server-settings.json 的服务器根目录。");
                foreach (var p in choices) Console.WriteLine("  " + p);
                Console.Write("请输入原服务器根目录，或将文件夹拖到此处后回车  ");
                specified = Console.ReadLine();
            }
            Check(!String.IsNullOrWhiteSpace(specified), "未选择服务器。");
            string name = specified.Trim().Trim('"');
            Check(Regex.IsMatch(name, @"^[A-Za-z]:[\\/]"), "请填写完整的本机服务器目录。");
            string path = Plain(name);
            Check(IsServer(path), "找不到原服文件，请选包含 Start.cmd、server-settings.json 和 cs 的目录。");
            return path;
        }

        static string Setting(IDictionary<string, object> cfg, string key, string fallback)
        {
            object value;
            return cfg.TryGetValue(key, out value) ? Convert.ToString(value, System.Globalization.CultureInfo.InvariantCulture) : fallback;
        }

        static Uri LocalEndpoint(string root)
        {
            var file = Path.Combine(root, "server-settings.json");
            Check((File.GetAttributes(file) & FileAttributes.ReparsePoint) == 0 &&
                  new FileInfo(file).Length <= 1048576, "服务器配置文件无效。");
            var cfg = Json.Deserialize<Dictionary<string,object>>(File.ReadAllText(file));
            object enabled;
            Check(!cfg.TryGetValue("httpDownload", out enabled) || Object.Equals(enabled, true),
                "服务器已关闭 HTTP 下载。启用 httpDownload 后再开房，原服务仍保留。");
            IPAddress ip;
            int tcp, udp;
            Check(IPAddress.TryParse(Setting(cfg, "bindAddress", "0.0.0.0"), out ip) &&
                ip.AddressFamily == AddressFamily.InterNetwork, "请检查服务器 IPv4 监听地址。");
            if (ip.Equals(IPAddress.Any)) ip = IPAddress.Loopback;
            Check(IPAddress.IsLoopback(ip) || NetworkInterface.GetAllNetworkInterfaces().Any(n =>
                n.GetIPProperties().UnicastAddresses.Any(u => u.Address.Equals(ip))), "服务器监听地址不在本机。");
            Check(Int32.TryParse(Setting(cfg, "httpPort", "27080"), out tcp) && tcp > 0 && tcp <= 65535, "请检查 httpPort。");
            Check(Int32.TryParse(Setting(cfg, "csPort", "27015"), out udp) && udp > 0 && udp <= 65535, "请检查 csPort。");
            Console.WriteLine("沿用原穿透设置    游戏 UDP {0}    下载 TCP {1}", udp, tcp);
            return new Uri("http://" + ip + ":" + tcp + "/goldcraft/launcher/v1/");
        }

        static byte[] Get(Uri endpoint, string path, int limit)
        {
            var req = (HttpWebRequest)WebRequest.Create(new Uri(endpoint, path));
            req.Proxy = null;
            req.AllowAutoRedirect = false;
            req.KeepAlive = false;
            req.UseDefaultCredentials = false;
            req.Timeout = req.ReadWriteTimeout = 8000;
            using (var response = (HttpWebResponse)req.GetResponse())
            {
                Check(response.StatusCode == HttpStatusCode.OK && response.ContentLength > 0 &&
                    response.ContentLength <= limit, "本机更新服务返回的内容无效。");
                byte[] result = new byte[(int)response.ContentLength];
                using (var source = response.GetResponseStream())
                {
                    int pos = 0;
                    while (pos < result.Length)
                    {
                        int n = source.Read(result, pos, result.Length - pos);
                        Check(n != 0, "本机更新服务未返回完整内容。");
                        pos += n;
                    }
                }
                return result;
            }
        }

        static void VerifyOnline(Uri endpoint, string root)
        {
            var status = Json.Deserialize<Dictionary<string, object>>(Encoding.UTF8.GetString(Get(endpoint, "status.json", 16384)));
            Check(Object.Equals(status["online"], true) && Object.Equals(status["schema"], 1), "大厅尚未上线。");
            using (var data = new MemoryStream(Get(endpoint, "manifest.json", 1048576)))
                Check(Hash(data) == release["manifest"], "本机在线更新清单与本次签名版本不一致。");
            using (var data = new MemoryStream(Get(endpoint, "blobs/" + release["link"] + "/RoomLink.dll", 16777216)))
                Check(Hash(data) == release["link"], "房间组件下载校验失败。");
            if (release.ContainsKey("launcher") ||
                (release.ContainsKey("launcherPolicy") && release["launcherPolicy"] == "preserve" &&
                 File.Exists(Path.Combine(root, "cs", "launcher-public", "app.json"))))
            {
                // The updater verified the active signature and every part on disk.
                // It may have retained a later independently published launcher.
                var bytes = Get(endpoint, "app.json", 32768);
                using (var data = new MemoryStream(bytes))
                    Check(Hash(data) == FileHash(Path.Combine(root, "cs", "launcher-public", "app.json")),
                        "启动器在线清单与已验签的本机文件不一致。");
                var envelope = Json.Deserialize<Dictionary<string, string>>(Encoding.UTF8.GetString(bytes));
                var doc = Json.Deserialize<Dictionary<string, object>>(
                    Encoding.UTF8.GetString(Convert.FromBase64String(envelope["payload"])));
                var parts = (System.Collections.IList)doc["parts"];
                string first = (string)parts[0];
                Check(Regex.IsMatch(first, "^[a-f0-9]{64}$"), "启动器分块名称无效。");
                using (var data = new MemoryStream(Get(endpoint, "parts/" + first + ".bin", 4 << 20)))
                    Check(Hash(data) == first, "启动器分块下载校验失败。");
                Console.WriteLine("玩家启动器    " + doc["version"]);
            }
            if (release.ContainsKey("resourceClient"))
            {
                using (var data = new MemoryStream(Get(endpoint, "blobs/" + release["resourceClient"] + "/GoldCraft.dll", 16777216)))
                    Check(Hash(data) == release["resourceClient"], "客户端资源校验组件下载失败。");
            }
            if (release.ContainsKey("ui"))
            {
                using (var data = new MemoryStream(Get(endpoint, "blobs/" + release["ui"] + "/CSOLSupport.dll", 16777216)))
                    Check(Hash(data) == release["ui"], "武器和界面组件下载校验失败。");
            }
        }

        sealed class Package : IDisposable
        {
            readonly List<string> files = new List<string>();
            internal readonly string Folder;
            internal Package()
            {
                string parent = Plain(Path.GetTempPath());
                Folder = Path.Combine(parent, "BS-Rooms-" + Guid.NewGuid().ToString("N"));
                var acl = new DirectorySecurity();
                acl.SetAccessRuleProtection(true, false);
                acl.AddAccessRule(new FileSystemAccessRule(WindowsIdentity.GetCurrent().User,
                    FileSystemRights.FullControl, InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                    PropagationFlags.None, AccessControlType.Allow));
                Check(!Directory.Exists(Folder) && !File.Exists(Folder), "临时目录冲突。");
                Directory.CreateDirectory(Folder, acl);
                Plain(Folder);
            }

            internal void Unpack()
            {
                using (var source = Self.GetManifestResourceStream("installer"))
                {
                    Check(Hash(source) == release["package"], "内嵌的安装文件损坏，请重新下载。");
                    source.Position = 0;
                    using (var zip = new ZipArchive(source, ZipArchiveMode.Read))
                    {
                        foreach (var item in zip.Entries)
                        {
                            Check(item.FullName == item.Name &&
                                  Regex.IsMatch(item.Name, @"\A[A-Za-z0-9_-]+\.[A-Za-z0-9]+\z") &&
                                  item.Length > 0 && item.Length < 134217728, "安装文件名或长度异常。");
                            string path = Path.Combine(Folder, item.Name);
                            using (var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                            {
                                files.Add(path);
                                using (var input = item.Open()) input.CopyTo(output);
                                Check(output.Length == item.Length, "安装文件不完整。");
                            }
                        }
                    }
                }
            }

            public void Dispose()
            {
                try
                {
                    Plain(Folder);
                    foreach (var file in files)
                        if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) == 0) File.Delete(file);
                    Directory.Delete(Folder, false);
                }
                catch (Exception) { Console.Error.WriteLine("临时安装目录未完全释放，已保留在 " + Folder); }
            }
        }

        static int Run(string[] args)
        {
            string root = null, port = "5432", admin = "postgres";
            bool plan = false, restore = false, only = false, leaveStopped = false;
            bool mapCoins = false, pgOptions = false, upgradeCoins = false, passfile = false;
            for (int i = 0; i < args.Length; ++i)
            {
                switch (args[i])
                {
                    case "--root": root = args[++i]; break;
                    case "--pg-port": pgOptions = true; port = args[++i]; break;
                    case "--pg-user": pgOptions = true; admin = args[++i]; break;
                    case "--map-coins": mapCoins = true; break;
                    case "--upgrade-coins": upgradeCoins = true; break;
                    case "--pg-admin-passfile": pgOptions = passfile = true; break;
                    case "--plan": plan = true; break;
                    case "--restore": restore = true; break;
                    case "--update-only": only = true; break;
                    case "--no-restart": leaveStopped = true; break;
                    default: throw new ArgumentException("参数无效。支持 --root、--plan、--restore、--update-only、--no-restart、--map-coins、--upgrade-coins、--pg-port、--pg-user 和 --pg-admin-passfile。");
                }
            }
            Check(!restore || (!plan && !only), "还原不能与检查或更新同时进行。");
            Check(Regex.IsMatch(port, @"\A[1-9][0-9]{0,4}\z") && Int32.Parse(port) <= 65535 &&
                Regex.IsMatch(admin, @"\A[A-Za-z0-9_][A-Za-z0-9_-]{0,62}\z"), "数据库端口或管理员名称无效。");
            using (var reader = new StreamReader(Self.GetManifestResourceStream("release")))
                release = Json.Deserialize<Dictionary<string, string>>(reader.ReadToEnd());
            bool supportsUpgrade = release.ContainsKey("resourceClient");
            bool external = !String.IsNullOrEmpty(Environment.GetEnvironmentVariable("GOLDCRAFT_CSO_PERSISTENCE_ROOT"));
            Check(!mapCoins || ((release["version"] == "R15" || supportsUpgrade) && !restore && !pgOptions),
                "--map-coins 仅适用于支持地图金币的更新或预检，不能与还原或数据库参数同用。");
            Check(!(upgradeCoins || passfile) || (supportsUpgrade && !mapCoins && !external && !restore && !plan),
                "升级授权仅用于本机永久金币库，不能与地图金币、外置库、预检或还原同用。");
            Check(!passfile || !String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("PGPASSFILE")),
                "指定 --pg-admin-passfile 时必须通过 PGPASSFILE 提供本机管理员专用文件。");
            root = ChooseRoot(root);
            bool start = !plan && !restore && !only && !leaveStopped;
            Console.WriteLine("冰桑大灾变    " + release["version"] + "    " + (plan ? "仅检查" : restore ? "还原游戏文件" : start ? "更新并开启房间" : "更新服务端"));
            Console.WriteLine("服务器    " + root);
            Uri endpoint = start ? LocalEndpoint(root) : null;
            string flags = "";
            if (plan) flags += " -Plan";
            if (restore) flags += " -Restore";
            if (start) flags += " -OpenRooms";
            if (leaveStopped) flags += " -NoRestart";
            if (mapCoins) flags += " -MapCoins";
            else if (!restore && !external)
                flags += " -EnableCoins -CoinPort " + port + " -CoinAdmin " + admin;
            if (upgradeCoins) flags += " -UpgradeCoins";
            if (passfile) flags += " -CoinAdminPassfile";
            if (mapCoins) Console.WriteLine("已选择地图金币，换图清零。已有永久账本时将中止更新。");
            else if (start) Console.WriteLine("自动核验账本。需要切换时正常关闭原单服，房间大厅和更新下载一起启动。");
            using (var files = new Package())
            {
                files.Unpack();
                var psi = new ProcessStartInfo
                {
                    FileName = Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe"),
                    Arguments = "-NoLogo -NoProfile -ExecutionPolicy Bypass -File \"" +
                        Path.Combine(files.Folder, "Update-Server.ps1") + "\" -TargetDirectory \"" + root + "\"" + flags,
                    WorkingDirectory = files.Folder,
                    UseShellExecute = false
                };
                psi.EnvironmentVariables["PSModulePath"] = "";
                using (var p = Process.Start(psi))
                {
                    var clock = Stopwatch.StartNew();
                    while (!p.WaitForExit(15000))
                        Console.WriteLine("正在处理，请保留本窗口。已用 {0} 秒。", (int)clock.Elapsed.TotalSeconds);
                    if (p.ExitCode != 0) return p.ExitCode;
                }
            }
            if (start)
            {
                Console.WriteLine("正在从本机大厅读取玩家更新清单和房间组件…");
                Check(FileHash(Path.Combine(root, "RoomHost.exe")) == release["room"], "大厅程序校验失败。");
                VerifyOnline(endpoint, root);
                Console.WriteLine("Lobby ready.    房间大厅和启动器更新均已就绪。");
                Console.WriteLine("大厅在后台运行，关闭本窗口不会停服。请保留穿透，不要再开 Start.cmd。");
                if (mapCoins) Console.WriteLine("以后请用 Start-Rooms.cmd 开服，或继续带 --map-coins 运行本程序。关服用 Stop-Rooms.cmd。");
                else Console.WriteLine("以后只需再双击本程序开服。正常关服用服根的 Stop-Rooms.cmd。");
            }
            return 0;
        }

        static int Main(string[] args)
        {
            int result = 1;
            try { result = Run(args); }
            catch (WebException) { Console.Error.WriteLine("本机下载检查失败，请核对 HTTP 端口和服务状态。无需重开旧单服。"); }
            catch (Exception e) { Console.Error.WriteLine("操作中止    " + e.Message); }
            if (result != 0) Console.Error.WriteLine("本次操作未确认成功。请保留原服、数据库和回滚目录。");
            if (Interactive)
            {
                if (result == 0) System.Threading.Thread.Sleep(7000);
                else { Console.WriteLine("按回车关闭窗口。"); Console.ReadLine(); }
            }
            return result;
        }
    }
}
