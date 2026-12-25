using System.ComponentModel;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;

namespace GoldCraft.Launcher;

public static class GameLaunch
{
    // Only a verified publication may opt in. A previous installation can
    // still contain a room DLL after the server has rolled its files back.
    internal static void RequireLobby(Release release)
    {
        if (release.Schema != 2 || release.Plugins == null ||
            !release.Plugins.Contains("CSOLSupport.dll", StringComparer.Ordinal) ||
            !release.Files.Any(f => f.Path == "cstrike/metahook/plugins/CSOLSupport.dll") ||
            !release.Files.Any(f => f.Path == "cstrike/metahook/dlls/RoomLink.dll"))
            throw new InvalidDataException("服务器还没有发布房间组件，请服主先更新并开启房间服务。");
    }

    public static Task<string> ResolveAddress(string address,CancellationToken cancel) =>
        ResolveAddress(address,(host,token)=>Dns.GetHostAddressesAsync(host,AddressFamily.InterNetwork,token),cancel);

    internal static async Task<string> ResolveAddress(string address,
        Func<string,CancellationToken,Task<IPAddress[]>> resolve,CancellationToken cancel)
    {
        Updates.GameAddress(address);
        cancel.ThrowIfCancellationRequested();
        int separator=address.LastIndexOf(':');
        string host=address[..separator],port=address[(separator+1)..];
        if(IPAddress.TryParse(host,out var numeric)&&numeric.AddressFamily==AddressFamily.InterNetwork)
            return numeric+":"+port;
        using var timeout=CancellationTokenSource.CreateLinkedTokenSource(cancel);
        timeout.CancelAfter(TimeSpan.FromSeconds(8));
        try
        {
            var addresses=await resolve(host,timeout.Token).WaitAsync(timeout.Token);
            var ipv4=addresses.FirstOrDefault(ip=>ip.AddressFamily==AddressFamily.InterNetwork);
            if(ipv4==null)throw new IOException("游戏服务器没有可用的 IPv4 地址，请稍后重试。");
            return ipv4+":"+port;
        }
        catch(SocketException)
        {
            throw new IOException("暂时无法解析游戏服务器地址，请检查网络后重试。");
        }
    }

    public static ProcessStartInfo StartInfo(string game,string resolvedAddress)
    {
        Updates.GameAddress(resolvedAddress);
        string host=resolvedAddress[..resolvedAddress.LastIndexOf(':')];
        if(!IPAddress.TryParse(host,out var ip)||ip.AddressFamily!=AddressFamily.InterNetwork)
            throw new InvalidDataException("启动前需要解析游戏服务器地址。");
        var info=new ProcessStartInfo(SafeFiles.Under(game,"MetaHook.exe")){WorkingDirectory=game,UseShellExecute=false};
        // The game opens its lobby first. Only a confirmed selection issues connect.
        // Resolve every launch so tunnel DNS changes do not pin an obsolete IP.
        foreach(string arg in new[]{"-game","cstrike","-insecure","-bsrooms",resolvedAddress})info.ArgumentList.Add(arg);
        return info;
    }

    public static void Start(string game, string resolvedAddress) =>
        Start(game, resolvedAddress, info =>
        {
            using var process = Process.Start(info) ?? throw new IOException("Windows 没有返回游戏进程，请重新启动。");
        });

    internal static void Start(string game, string resolvedAddress, Action<ProcessStartInfo> start)
    {
        var info = StartInfo(game, resolvedAddress);
        try
        {
            start(info);
        }
        catch (Win32Exception error) when (error.NativeErrorCode == 740) // ERROR_ELEVATION_REQUIRED
        {
            // Windows may require consent because of the player's compatibility settings.
            // Open the same executable with the same argument list via the normal Windows verb.
            info.UseShellExecute = true;
            info.Verb = "open";
            start(info);
        }
    }
}
