using System.Buffers.Binary;
using System.Runtime.InteropServices;

namespace GoldCraft.Launcher;

internal sealed class SceneAudio
{
    private const int Header = 44, Rate = 44100, Align = 4;
    private const uint AsyncMemoryLoop = 1 | 2 | 4 | 8;
    private const string Resource = "outbreak/rain.wav";
    internal static readonly bool Available =
        typeof(SceneAudio).Assembly.GetManifestResourceInfo(Resource) != null;
    private static readonly Lazy<byte[]> Original = new(Read);
    private byte[]? rotated;
    private GCHandle playback;
    internal bool Playing => playback.IsAllocated;

    [DllImport("winmm.dll", ExactSpelling = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool PlaySoundW(nint sound, nint module, uint flags);

    private static byte[] Read()
    {
        using var source = typeof(SceneAudio).Assembly.GetManifestResourceStream(Resource)!;
        var length = checked((int)Math.Round(OutbreakMovie.Embedded.Value.Duration * Rate)) * Align;
        if (source.Length != Header + length) throw new InvalidDataException();
        var bytes = new byte[Header + length];
        source.ReadExactly(bytes);
        if (!bytes.AsSpan(0, 4).SequenceEqual("RIFF"u8) ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(4)) != bytes.Length - 8 ||
            !bytes.AsSpan(8, 8).SequenceEqual("WAVEfmt "u8) ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(16)) != 16 ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(20)) != 0x20001 ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(24)) != Rate ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(28)) != Rate * Align ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(32)) != 0x100004 ||
            !bytes.AsSpan(36, 4).SequenceEqual("data"u8) ||
            BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(40)) != length)
            throw new InvalidDataException();
        return bytes;
    }

    internal static void Cue(double seconds, Span<byte> result)
    {
        byte[] bytes = Original.Value;
        int length = bytes.Length - Header;
        int offset = (int)(seconds * Rate % (length / Align)) * Align;
        bytes.AsSpan(0, Header).CopyTo(result);
        bytes.AsSpan(Header + offset).CopyTo(result[Header..]);
        bytes.AsSpan(Header, offset).CopyTo(result[(bytes.Length - offset)..]);
    }

    internal void Start(double seconds)
    {
        if (playback.IsAllocated || !Available) return;
        try
        {
            // PlaySound retains the memory until stopped. Rotate whole stereo
            // samples only on resume so the first splash follows the movie clock.
            rotated ??= new byte[Original.Value.Length];
            Cue(seconds, rotated);
            playback = GCHandle.Alloc(rotated, GCHandleType.Pinned);
            if (!PlaySoundW(playback.AddrOfPinnedObject(), 0, AsyncMemoryLoop)) playback.Free();
        }
        catch (Exception e) when (e is IOException or InvalidDataException or DllNotFoundException or EntryPointNotFoundException)
        {
            if (playback.IsAllocated) playback.Free();
        }
    }

    internal void Stop()
    {
        if (!playback.IsAllocated) return;
        PlaySoundW(0, 0, 0);
        playback.Free();
    }
}
