using System.Text.Json;

namespace GoldCraft.Launcher;

public record Asset(string Path, long Bytes, string Sha256);
public sealed record BundleConfig(int Schema, string BundleId, string Version, string UpdateBase,
    string GameAddress, string PublicKeyPem, string EngineSha256, string ClientSha256,
    string[] Plugins, string[] DllPaths, string[] CorePaths, Asset[] Files);
public sealed record SignedEnvelope(string Payload, string Signature);
public sealed record Release(int Schema, string BundleId, long Sequence, string Version,
    string GameAddress, Asset[] Files, InlineResource[]? Resources = null, string[]? Plugins = null,
    string? EngineSha256 = null, string? ClientSha256 = null);
public sealed record InlineResource(string Path, long Bytes, string Sha256, string Gzip);
public sealed record ServerStatus(int Schema, bool Online, string Name, string Map,
    int Players, int MaxPlayers, string GameAddress);
public sealed record InstallState(string BundleId, long Sequence, string Version, Asset[] CoreFiles,
    SignedEnvelope? Publication = null);
public sealed record SavedServer(string Name, string Address);
public sealed record Preferences(string GameDirectory = "", SavedServer[]? Servers = null,
    string? SelectedServer = null, bool? AnimateBackground = null, bool? ShowStreetPoster = null,
    bool BackgroundSound = true, bool SoundPreferenceSet = false);
public static class JsonData
{
    public static readonly JsonSerializerOptions Options = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
    public static T Read<T>(byte[] data)
    {
        ReadOnlySpan<byte> json = data;
        var bom = System.Text.Encoding.UTF8.Preamble;
        if (json.StartsWith(bom)) json = json[bom.Length..];
        return JsonSerializer.Deserialize<T>(json, Options) ?? throw new InvalidDataException("文件内容为空。");
    }
    public static byte[] Write<T>(T value) => JsonSerializer.SerializeToUtf8Bytes(value, Options);
}
