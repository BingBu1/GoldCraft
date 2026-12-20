namespace GoldCraft.Launcher;

internal enum LauncherPhase { Checking, Idle, Maintaining, Launching }

// UI-thread owner. A check always invalidates the previous ready state.
internal sealed class LaunchGate
{
    private bool updateVerified;
    public LauncherPhase Phase { get; private set; } = LauncherPhase.Checking;
    public InstallState? Installed { get; private set; }
    public bool CanLaunch => Phase == LauncherPhase.Idle && Installed != null;

    public bool TryCheck() => TryEnter(LauncherPhase.Checking);
    public bool TryMaintain() => TryEnter(LauncherPhase.Maintaining);
    public bool TryLaunch() => CanLaunch && TryEnter(LauncherPhase.Launching);

    private bool TryEnter(LauncherPhase phase)
    {
        if (Phase != LauncherPhase.Idle) return false;
        Installed = null;
        updateVerified = false;
        Phase = phase;
        return true;
    }

    public void RecheckAfterOperation()
    {
        if (Phase is not (LauncherPhase.Maintaining or LauncherPhase.Launching))
            throw new InvalidOperationException("No component operation to complete.");
        Installed = null;
        updateVerified = false;
        Phase = LauncherPhase.Checking;
    }

    public void FinishCheck(InstallState? result)
    {
        if (Phase != LauncherPhase.Checking) throw new InvalidOperationException("No component check to complete.");
        Installed = result;
        Phase = LauncherPhase.Idle;
    }

    public void MarkUpdateVerified()
    {
        if (Phase != LauncherPhase.Launching) throw new InvalidOperationException("A launch was not admitted.");
        updateVerified = true;
    }

    // Only called after Updates.Apply has completed its final file verification.
    public void StartAfterUpdate(CancellationToken token, Action start)
    {
        if (Phase != LauncherPhase.Launching || !updateVerified)
            throw new InvalidOperationException("A verified launch was not admitted.");
        updateVerified = false;
        token.ThrowIfCancellationRequested();
        start();
    }
}

internal static class ServerBookmarks
{
    public const int Limit = 24;

    public static SavedServer Parse(string? name, string? address)
    {
        string endpoint = address?.Trim() ?? "";
        if (endpoint.Length > 259) throw new InvalidDataException("服务器地址过长。");
        Updates.GameAddress(endpoint);
        int separator = endpoint.LastIndexOf(':');
        string host = endpoint[..separator].ToLowerInvariant();
        var hostType = Uri.CheckHostName(host);
        if (hostType is not (UriHostNameType.Dns or UriHostNameType.IPv4) ||
            (host.All(c => char.IsAsciiDigit(c) || c == '.') && hostType != UriHostNameType.IPv4))
            throw new InvalidDataException("请输入有效的 IPv4 或域名，再加上英文冒号和端口。");
        endpoint = $"{host}:{int.Parse(endpoint.AsSpan(separator + 1), System.Globalization.CultureInfo.InvariantCulture)}";
        string label = name?.Trim() ?? "";
        if (label.Length > 48 || label.Any(char.IsControl)) throw new InvalidDataException("服务器名称应在 48 字以内，且不能包含换行。");
        return new(label.Length == 0 ? endpoint : label, endpoint);
    }

    public static List<SavedServer> FromPreferences(SavedServer[]? entries)
    {
        var list = new List<SavedServer>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var entry in entries ?? [])
        {
            if (entry == null) continue;
            try
            {
                var server = Parse(entry.Name, entry.Address);
                if (seen.Add(server.Address)) list.Add(server);
                if (list.Count == Limit) break;
            }
            catch (InvalidDataException) { }
        }
        return list;
    }
}
