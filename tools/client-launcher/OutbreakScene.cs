using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32.SafeHandles;

namespace GoldCraft.Launcher;

public sealed class OutbreakScene : FrameworkElement
{
    private readonly Stopwatch clock = new();
    private readonly BitmapSource poster = OutbreakMovie.ReadArtwork("poster.jpg");
    private BitmapSource? streetPrint;
    private bool showPrint;
    private readonly WriteableBitmap?[] playback = new WriteableBitmap?[3];
    private int writeSlot;
    private BitmapSource? source;
    private OutbreakMovie? movie;
    private bool producerRunning;
    private volatile int session;
    private byte[]? pixels;
    private double position;
    private bool playing, subscribed, failed;

    public OutbreakScene()
    {
        ClipToBounds = true;
        IsHitTestVisible = false;
        IsVisibleChanged += (_, _) => SynchronizeClock();
        Loaded += (_, _) => SynchronizeClock();
        Unloaded += (_, _) => SynchronizeClock(loaded: false);
    }

    public bool Playing
    {
        get => playing;
        set
        {
            if (playing == value) return;
            playing = value;
            SynchronizeClock();
        }
    }

    internal bool ShowPrint
    {
        get => showPrint;
        set
        {
            if (showPrint == value) return;
            if (value) streetPrint ??= OutbreakMovie.ReadArtwork("street.jpg");
            showPrint = value;
            SynchronizeClock();
            ShowPoster();
            InvalidateVisual();
        }
    }

    internal int PresentedFrame { get; private set; } = -1;
    internal event Action<int>? FramePresented;
    internal bool IsAnimating => subscribed;

    protected override void OnRender(DrawingContext context)
    {
        base.OnRender(context);
        if (RenderSize.Width <= 0 || RenderSize.Height <= 0) return;
        if (showPrint)
        {
            context.DrawImage(streetPrint, GetPrintBounds(RenderSize));
            return;
        }
        var picture = source ?? poster;
        context.DrawImage(picture, GetFilmBounds(RenderSize, picture.PixelWidth, picture.PixelHeight));
    }

    internal static Rect GetFilmBounds(Size viewport, double sourceWidth, double sourceHeight)
    {
        // Preserve the charging crowd and the guard's eye line on compact monitors.
        double scale = Math.Max(viewport.Width / sourceWidth, viewport.Height / sourceHeight);
        double width = sourceWidth * scale, height = sourceHeight * scale;
        double top = Math.Max((viewport.Height - height) * .21, -height * .052);
        return new Rect((viewport.Width - width) * .58, top, width, height);
    }

    internal static Rect GetPrintBounds(Size viewport)
    {
        // Coordinates are expressed on the 1536 x 1024 composition guide.
        // More room on the left is available as the window grows wider.
        double scale = Math.Max(Math.Min(viewport.Width / 1040, viewport.Height / 688),
                                Math.Max(viewport.Width / 1536, viewport.Height / 1024));
        double width = scale * 1536, height = scale * 1024;
        double left = Math.Clamp(viewport.Width - 1474 * scale, viewport.Width - width, 0);
        double top = Math.Clamp(viewport.Height * .09 - 218 * scale, viewport.Height - height, 0);
        return new Rect(left, top, width, height);
    }

    internal void SetPreviewTime(double seconds)
    {
        if (showPrint) throw new InvalidOperationException("A still print has no timeline.");
        Playing = false;
        var film = movie ??= OutbreakMovie.Embedded.Value;
        int frame = film.FrameAt(seconds);
        byte[] buffer = System.Buffers.ArrayPool<byte>.Shared.Rent(film.BufferLength);
        try
        {
            film.Decode(frame, buffer);
            // An offscreen capture has no HWND to publish WriteableBitmap updates.
            var snapshot = BitmapSource.Create(film.Width, film.Height, 96, 96, PixelFormats.Bgr32,
                null, buffer, film.Stride);
            snapshot.Freeze();
            PublishFrame(frame, snapshot);
        }
        finally { System.Buffers.ArrayPool<byte>.Shared.Return(buffer); }
    }

    internal void UseStillFrame()
    {
        Playing = false;
        ShowPoster();
    }

    private void ShowPoster()
    {
        if (ReferenceEquals(source, poster)) return;
        source = poster;
        PresentedFrame = -1;
        InvalidateVisual();
    }

    private void SynchronizeClock(bool loaded = true)
    {
        bool active = playing && !showPrint && loaded && !failed && IsLoaded && IsVisible;
        if (active == subscribed) return;
        subscribed = active;
        session++;
        if (active)
        {
            clock.Restart();
            if (!producerRunning) StartPlayback();
        }
        else
        {
            position += clock.Elapsed.TotalSeconds;
            if (movie != null) position %= movie.Duration;
            clock.Reset();
            // Pausing or losing focus cannot leave a flash on the screen.
            ShowPoster();
        }
    }

    private async void StartPlayback()
    {
        producerRunning = true;
        try
        {
            // A rapid pause/resume can invalidate the previous worker before its
            // pending frame is presented. Wait asynchronously before reusing its buffer.
            while (subscribed)
            {
                int current = session;
                double start = position + clock.Elapsed.TotalSeconds;
                long origin = Stopwatch.GetTimestamp();
                await Task.Factory.StartNew(() => PlayFrames(current, start, origin),
                    CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default);
            }
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            Debug.WriteLine(ex);
            failed = true;
            SynchronizeClock();
        }
        finally { producerRunning = false; }
    }

    private void PlayFrames(int current, double start, long origin)
    {
        var film = OutbreakMovie.Embedded.Value;
        var buffer = pixels ??= GC.AllocateUninitializedArray<byte>(film.BufferLength);
        using var timer = new FrameTimer();
        long number = (long)(start * film.Fps);
        int frame = 0;
        double Time() => start + Stopwatch.GetElapsedTime(origin).TotalSeconds;
        void Present()
        {
            if (session != current) return;
            movie = film;
            PresentPlaybackFrame(film, frame, buffer);
        }
        Action publish = Present;
        while (current == session && !Dispatcher.HasShutdownStarted)
        {
            // Skip work only if a full frame has already passed. Decode one frame
            // ahead, then sleep to its absolute position on the looping timeline.
            number = Math.Max(number, (long)(Time() * film.Fps));
            frame = (int)(number % film.FrameCount);
            film.Decode(frame, buffer);
            if (current != session) return;
            double due = number / (double)film.Fps;
            timer.Delay(due - Time());
            if (current != session) return;
            // Only the decoder waits for the UI. At most one presentation is queued.
            // Never write the next frame over pixels still in use by the compositor.
            Dispatcher.Invoke(publish, DispatcherPriority.Background);
            number++;
        }
    }

    private sealed class FrameTimer : WaitHandle
    {
        private const uint HighResolution = 2, SynchronizeAndModify = 0x00100002;

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern SafeWaitHandle CreateWaitableTimerExW(nint attributes, nint name,
            uint flags, uint access);

        [DllImport("kernel32.dll", ExactSpelling = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool SetWaitableTimer(SafeWaitHandle timer, in long due, int period,
            nint callback, nint context, [MarshalAs(UnmanagedType.Bool)] bool resume);

        internal FrameTimer()
        {
            SafeWaitHandle = CreateWaitableTimerExW(0, 0, HighResolution, SynchronizeAndModify);
        }

        internal void Delay(double seconds)
        {
            if (seconds <= 0) return;
            long due = -Math.Max(1L, (long)(seconds * TimeSpan.TicksPerSecond));
            // Fallback keeps older Windows releases playable without changing any
            // global timer resolution or spinning while waiting for the next frame.
            if (!SafeWaitHandle.IsInvalid && SetWaitableTimer(SafeWaitHandle, in due, 0, 0, 0, false))
                WaitOne();
            else
                Thread.Sleep(TimeSpan.FromSeconds(seconds));
        }
    }

    private void PresentPlaybackFrame(OutbreakMovie film, int frame, byte[] buffer)
    {
        var bounds = new Int32Rect(0, 0, film.Width, film.Height);
        for (int attempt = 0; attempt < playback.Length; ++attempt)
        {
            int slot = (writeSlot + attempt) % playback.Length;
            var image = playback[slot] ??=
                new WriteableBitmap(film.Width, film.Height, 96, 96, PixelFormats.Bgr32, null);
            // Use a spare bitmap if WPF is still consuming the previous
            // composition. Never wait for the compositor on the UI thread.
            if (!image.TryLock(new Duration(TimeSpan.Zero))) continue;
            try
            {
                if (image.BackBufferStride == film.Stride)
                    Marshal.Copy(buffer, 0, image.BackBuffer, film.BufferLength);
                else
                    for (int row = 0; row < film.Height; row++)
                        Marshal.Copy(buffer, row * film.Stride, image.BackBuffer + row * image.BackBufferStride, film.Stride);
                image.AddDirtyRect(bounds);
            }
            finally { image.Unlock(); }
            writeSlot = (slot + 1) % playback.Length;
            PublishFrame(frame, image);
            return;
        }
    }

    private void PublishFrame(int frame, BitmapSource image)
    {
        PresentedFrame = frame;
        if (!ReferenceEquals(source, image))
        {
            source = image;
            InvalidateVisual();
        }
        FramePresented?.Invoke(frame);
    }

}

internal sealed class OutbreakMovie
{
    private readonly Func<Stream> open;
    private readonly (int Offset, int Length)[] frames;

    internal static readonly Lazy<OutbreakMovie> Embedded = new(() =>
        new OutbreakMovie(() => ReadResource("scene.frames")));

    internal OutbreakMovie(Func<Stream> open)
    {
        this.open = open;
        using var stream = open();
        using var reader = new BinaryReader(stream, System.Text.Encoding.ASCII, leaveOpen: true);
        Span<byte> signature = stackalloc byte[8];
        stream.ReadExactly(signature);
        if (!signature.SequenceEqual("BSCENE01"u8)) throw new InvalidDataException("Invalid background sequence header.");
        Width = reader.ReadInt32();
        Height = reader.ReadInt32();
        Fps = reader.ReadInt32();
        int count = reader.ReadInt32();
        if (Width is < 320 or > 1920 || Height is < 180 or > 1080 ||
            Fps is < 12 or > 60 || count < Fps || count > 30 * Fps)
            throw new InvalidDataException("Invalid background sequence dimensions.");
        frames = new (int, int)[count];
        int size = 0;
        for (int i = 0; i < frames.Length; ++i)
        {
            int length = reader.ReadInt32();
            if (length < 4 || length > 512 * 1024 || size + length > 64 * 1024 * 1024)
                throw new InvalidDataException("Invalid background frame size.");
            frames[i] = (24 + count * sizeof(int) + size, length);
            size += length;
        }
        if (stream.Length != stream.Position + size)
            throw new InvalidDataException("Background sequence length does not match its frame table.");
    }

    internal int Width { get; }
    internal int Height { get; }
    internal int Fps { get; }
    internal int FrameCount => frames.Length;
    internal int Stride => Width * 4;
    internal int BufferLength => Stride * Height;
    internal double Duration => FrameCount / (double)Fps;

    internal int FrameAt(double seconds)
    {
        if (!double.IsFinite(seconds) || seconds <= 0) return 0;
        // The epsilon handles the exact frame boundaries used by the offline verifier.
        return (int)(((seconds % Duration) * Fps + 1e-8) % FrameCount);
    }

    private static Stream ReadResource(string name) =>
        typeof(OutbreakScene).Assembly.GetManifestResourceStream("outbreak/" + name) ??
        throw new FileNotFoundException("Launcher background is incomplete.", name);

    internal static BitmapSource ReadArtwork(string name)
    {
        using var stream = ReadResource(name);
        var bitmap = BitmapFrame.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        bitmap.Freeze();
        return bitmap;
    }

    internal void Decode(int frame, byte[] buffer)
    {
        var (offset, length) = frames[frame];
        var pool = System.Buffers.ArrayPool<byte>.Shared;
        var compressed = pool.Rent(length);
        try
        {
            using var resource = open();
            resource.Position = offset;
            resource.ReadExactly(compressed.AsSpan(0, length));
            using var stream = new MemoryStream(compressed, 0, length, writable: false);
            var decoder = new JpegBitmapDecoder(stream, BitmapCreateOptions.PreservePixelFormat |
                BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.OnLoad);
            var jpeg = decoder.Frames[0];
            if (jpeg.PixelWidth != Width || jpeg.PixelHeight != Height)
                throw new InvalidDataException("Incorrect background frame dimensions.");
            var pixels = new FormatConvertedBitmap(jpeg, PixelFormats.Bgr32, null, 0);
            pixels.CopyPixels(buffer, Stride, 0);
        }
        finally { pool.Return(compressed); }
    }
}
