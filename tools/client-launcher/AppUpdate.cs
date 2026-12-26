using System.Diagnostics;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;

namespace GoldCraft.Launcher;

internal sealed record AppRelease(string Product, string BundleId, string Version, long Bytes,
    string Sha256, string[] Parts);

internal sealed class AppUpdate(BundleConfig config) : IDisposable
{
    private const int Block = 4 << 20;
    private const int Limit = 32 << 10;
    private readonly Uri endpoint = Updates.BaseUri(config.UpdateBase);
    private readonly HttpClient http = new(new HttpClientHandler
    {
        AllowAutoRedirect = false, UseCookies = false, AutomaticDecompression = DecompressionMethods.None
    }) { Timeout = TimeSpan.FromSeconds(65) };

    internal static readonly Version Current = typeof(AppUpdate).Assembly.GetName().Version!;
    internal const string Product = "BingSang.Launcher.win-x64.v1";
    private static bool Digest(string? value) => value is { Length: 64 } &&
        value.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f');

    internal AppRelease Verify(byte[] bytes)
    {
        if (bytes.Length > Limit) throw new InvalidDataException();
        var envelope = JsonData.Read<SignedEnvelope>(bytes);
        byte[] body = Convert.FromBase64String(envelope.Payload);
        using var rsa = RSA.Create();
        rsa.ImportFromPem(config.PublicKeyPem);
        if (!rsa.VerifyData(body, Convert.FromBase64String(envelope.Signature),
                HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))
            throw new InvalidDataException("启动器更新签名无效。");
        var app = JsonData.Read<AppRelease>(body);
        if (app.Product != Product || app.BundleId != config.BundleId ||
            !Version.TryParse(app.Version, out var v) || v.Revision < 0 || v.ToString(4) != app.Version ||
            app.Bytes is <= 0 or > (256 << 20) || !Digest(app.Sha256) || app.Parts == null ||
            app.Parts.Length != (app.Bytes+Block-1)/Block || !app.Parts.All(Digest))
            throw new InvalidDataException("启动器更新清单不兼容。");
        return app;
    }

    internal async Task<AppRelease?> Check(CancellationToken cancel)
    {
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        deadline.CancelAfter(TimeSpan.FromSeconds(6));
        using var req = new HttpRequestMessage(HttpMethod.Get, new Uri(endpoint, "app.json"));
        req.Headers.CacheControl = new CacheControlHeaderValue { NoCache = true };
        using var response = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, deadline.Token);
        if (response.StatusCode == HttpStatusCode.NotFound) return null;
        if (response.StatusCode != HttpStatusCode.OK || response.Content.Headers.ContentLength > Limit)
            throw new InvalidDataException();
        await response.Content.LoadIntoBufferAsync(Limit, deadline.Token);
        return Verify(await response.Content.ReadAsByteArrayAsync(deadline.Token));
    }

    internal async Task Download(AppRelease release, string output, IProgress<int> progress, CancellationToken cancel)
    {
        // One bounded buffer per part. No download URLs or file names are taken from the network.
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        using var dest = new FileStream(SafeFiles.Plain(output), FileMode.CreateNew, FileAccess.Write, FileShare.None,
            65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
        byte[] part = new byte[Block+1];
        long received = 0;
        foreach (string sha in release.Parts)
        {
            int count = (int)Math.Min(Block, release.Bytes-received);
            using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancel);
            deadline.CancelAfter(TimeSpan.FromMinutes(2));
            using var response = await http.GetAsync(new Uri(endpoint, $"parts/{sha}.bin"),
                HttpCompletionOption.ResponseHeadersRead, deadline.Token);
            if (response.StatusCode != HttpStatusCode.OK ||
                (response.Content.Headers.ContentLength is long length && length != count)) throw new InvalidDataException();
            await using var stream = await response.Content.ReadAsStreamAsync(deadline.Token);
            int got = await stream.ReadAtLeastAsync(part.AsMemory(0, count+1), count+1, false, deadline.Token);
            if (got != count || Convert.ToHexStringLower(SHA256.HashData(part.AsSpan(0, got))) != sha)
                throw new InvalidDataException();
            hash.AppendData(part, 0, got);
            await dest.WriteAsync(part.AsMemory(0, got), cancel);
            received += got;
            progress.Report((int)(received*100/release.Bytes));
        }
        if (received != release.Bytes || Convert.ToHexStringLower(hash.GetHashAndReset()) != release.Sha256)
            throw new InvalidDataException();
        dest.Flush(true);
    }

    internal static Version FileBuild(string path)
    {
        var info = FileVersionInfo.GetVersionInfo(SafeFiles.Plain(path));
        if (info.ProductName != "冰桑启动器" || info.OriginalFilename != "冰桑启动器.dll")
            throw new InvalidDataException("启动器版本信息不匹配。");
        return new(info.FileMajorPart, info.FileMinorPart, info.FileBuildPart, info.FilePrivatePart);
    }

    private static string Executable => SafeFiles.Plain(Environment.ProcessPath!);
    private static string DirectoryOf(string exe) => Path.GetDirectoryName(exe)!;
    private static string Staging(string data, Guid id) => SafeFiles.Under(data, $"app-{id:N}.exe");
    private static string Signal(Guid id) => $@"Local\BingSangLauncherUpdate-{id:N}";
    private static Process Start(string exe, params string[] args)
    {
        var start = new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = DirectoryOf(exe) };
        foreach (string arg in args) start.ArgumentList.Add(arg);
        return Process.Start(start) ?? throw new IOException();
    }

    internal async Task Prepare(AppRelease app, string data, IProgress<int> progress, CancellationToken cancel)
    {
        if (new Version(app.Version) <= Current || FileBuild(Executable) != Current) throw new InvalidDataException();
        var id = Guid.NewGuid();
        string temp = Staging(data, id);
        bool launched = false;
        try
        {
            await Download(app, temp, progress, cancel);
            using var input = File.OpenRead(SafeFiles.Plain(temp));
            if (Convert.ToHexStringLower(SHA256.HashData(input)) != app.Sha256 || FileBuild(temp).ToString(4) != app.Version)
                throw new InvalidDataException();
            using var ready = new EventWaitHandle(false, EventResetMode.ManualReset, Signal(id), out bool created);
            if (!created) throw new IOException();
            cancel.ThrowIfCancellationRequested();
            using var commit = new EventWaitHandle(false, EventResetMode.ManualReset, Signal(id)+"-commit", out bool ownCommit);
            if (!ownCommit) throw new IOException();
            using var worker = Start(temp, "--replace-launcher", id.ToString("N"), Environment.ProcessId.ToString());
            try
            {
                for (int i = 0; ; ++i)
                {
                    cancel.ThrowIfCancellationRequested();
                    if (worker.HasExited || i == 350) throw new IOException("启动器未能准备替换。");
                    if (ready.WaitOne(100)) break;
                }
                cancel.ThrowIfCancellationRequested();
                commit.Set();
            }
            catch
            {
                worker.WaitForExit(5500);
                throw;
            }
            launched = true;
        }
        finally
        {
            if (!launched) await Cleanup(data, id);
        }
    }

    // The verified new launcher is also the short-lived swap worker. Resolve
    // the destination from the live older process, never from an HTTP field.
    internal static int Replace(Guid id, int pid)
    {
        string data = DirectoryOf(Executable);
        if (!Executable.Equals(Staging(data, id), StringComparison.OrdinalIgnoreCase)) return 2;
        using var ready = EventWaitHandle.OpenExisting(Signal(id));
        using var commit = EventWaitHandle.OpenExisting(Signal(id)+"-commit");
        using var parent = Process.GetProcessById(pid);
        string target = SafeFiles.Plain(parent.MainModule!.FileName);
        if (FileBuild(target) >= Current || !target.EndsWith(".exe", StringComparison.OrdinalIgnoreCase))
            return 2;
        string old = SafeFiles.Hash(target);
        string next = SafeFiles.Plain(target+"."+id.ToString("N")+".new");
        string backup = SafeFiles.Plain(target+"."+id.ToString("N")+".old");
        if (File.Exists(backup)) return 2;
        File.Copy(Executable, next, false);
        try
        {
            string expected = SafeFiles.Hash(Executable);
            if (SafeFiles.Hash(next) != expected) return 2;
            ready.Set();
            if (!commit.WaitOne(5000) || !parent.WaitForExit(45000) || SafeFiles.Hash(target) != old ||
                SafeFiles.Hash(next) != expected) return 2;
            bool replaced = false;
            try
            {
                for (int attempt = 0; ; attempt++)
                {
                    try { File.Replace(next, target, backup); break; }
                    catch (IOException) when (attempt < 5 && File.Exists(next) && !File.Exists(backup))
                    {
                        Thread.Sleep(125 << attempt);
                        if (SafeFiles.Hash(target) != old || SafeFiles.Hash(next) != expected) throw;
                    }
                }
                replaced = true;
                if (SafeFiles.Hash(target) != expected) throw new IOException();
                using var current = Start(target, "--data-root", data, "--updated", id.ToString("N"));
                if (current.WaitForExit(4500) && current.ExitCode != 0) throw new IOException();
                TryDelete(backup);
                return 0;
            }
            catch
            {
                if (File.Exists(backup) && SafeFiles.Hash(backup) == old)
                {
                    if (!File.Exists(target)) File.Move(backup, target);
                    else if (replaced && SafeFiles.Hash(target) == expected) File.Replace(backup, target, null);
                }
                if (SafeFiles.Hash(target) == old)
                    Start(target, "--data-root", data, "--rolled-back", id.ToString("N")).Dispose();
                return 1;
            }
        }
        finally { TryDelete(next); }
    }

    internal static async Task Cleanup(string data, Guid id)
    {
        string worker = Staging(data, id);
        for (int i = 0; i < 30 && File.Exists(worker); i++)
        {
            TryDelete(worker);
            if (File.Exists(worker)) await Task.Delay(500);
        }
    }

    private static void TryDelete(string file)
    {
        try { File.Delete(SafeFiles.Plain(file)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    public void Dispose() => http.Dispose();
}
