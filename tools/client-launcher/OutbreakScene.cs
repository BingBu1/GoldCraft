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
    private BitmapSource? source;
    private OutbreakMovie? movie;
    private bool producerRunning;
    private volatile int session;
    private double position;
    private bool playing, subscribed, failed, soundEnabled;
    private readonly SceneAudio sound = new();

    internal bool SoundPlaying => sound.Playing;

    internal bool SoundEnabled
    {
        get => soundEnabled;
        set
        {
            if (soundEnabled == value) return;
            soundEnabled = value;
            SyncSound();
        }
    }

    private void SyncSound()
    {
        if (subscribed && soundEnabled)
            sound.Start(position + clock.Elapsed.TotalSeconds);
        else
            sound.Stop();
    }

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
        var bounds = GetFilmBounds(RenderSize, picture.PixelWidth, picture.PixelHeight);
        if (bounds.Left > 0)
        {
            // Extend only the alley behind the title. Draw from the same
            // frozen frame so rain runs continuously across the wide layout.
            context.DrawImage(picture, GetBackdropBounds(bounds));
            context.DrawRectangle(ShadeLeft, null, new Rect(0, 0, bounds.Left + 1, RenderSize.Height));
        }
        context.DrawImage(picture, bounds);
        if (bounds.Left > 0)
            context.DrawRectangle(ShadeRight, null, new Rect(bounds.Left, 0,
                Math.Min(bounds.Width * .24, bounds.Left * 2), RenderSize.Height));
    }

    private static LinearGradientBrush MakeShade(byte start, byte end)
    {
        var shade = new LinearGradientBrush(Color.FromArgb(start, 37, 26, 42),
                                             Color.FromArgb(end, 37, 26, 42), 0);
        shade.Freeze();
        return shade;
    }

    private static readonly Brush ShadeLeft = MakeShade(124, 255);
    private static readonly Brush ShadeRight = MakeShade(255, 0);

    internal static Rect GetBackdropBounds(Rect film)
    {
        // Magnify the distant silhouettes on the left side of the lane.
        // Keep the cat outside this strip, even on a 32:9 monitor.
        double scale = Math.Max(film.Width * 1.6, film.Left / .38);
        double height = film.Height * scale / film.Width;
        return new Rect(film.Left - scale * .38, film.Y - (height - film.Height) * .28,
                        scale, height);
    }

    internal static Rect GetFilmBounds(Size viewport, double sourceWidth, double sourceHeight)
    {
        // The painted ear and rear toes are only 14 and 40 pixels from
        // the edges. Fit the height and extend the title side on wide panes.
        double width = viewport.Height * sourceWidth / sourceHeight;
        double spare = viewport.Width - width;
        return new Rect(spare > 0 ? spare : spare * .58, 0, width, viewport.Height);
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
        SyncSound();
    }

    private async void StartPlayback()
    {
        producerRunning = true;
        try
        {
            // A rapid pause/resume can invalidate the previous worker before its
            // pending frame is presented. Wait for that decoder to retire.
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
        BitmapSource? pending = null;
        using var timer = new FrameTimer();
        long number = (long)(start * film.Fps);
        int frame = 0;
        double Time() => start + Stopwatch.GetElapsedTime(origin).TotalSeconds;
        void Present()
        {
            if (session != current) return;
            movie = film;
            PublishFrame(frame, pending!);
        }
        Action publish = Present;
        while (current == session && !Dispatcher.HasShutdownStarted)
        {
            // Skip work only if a full frame has already passed. Decode one frame
            // ahead, then sleep to its absolute position on the looping timeline.
            number = Math.Max(number, (long)(Time() * film.Fps));
            frame = (int)(number % film.FrameCount);
            pending = film.ReadFrame(frame);
            if (current != session) return;
            double due = number / (double)film.Fps;
            timer.Delay(due - Time());
            if (current != session) return;
            // Only the decoder waits for the UI. At most one presentation is queued.
            // The frame is frozen so WPF can finish rendering without blocking the decoder.
            Dispatcher.Invoke(publish, DispatcherPriority.Render);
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
        var pixels = new FormatConvertedBitmap(ReadFrame(frame), PixelFormats.Bgr32, null, 0);
        pixels.CopyPixels(buffer, Stride, 0);
    }

    internal BitmapSource ReadFrame(int frame)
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
            jpeg.Freeze();
            return jpeg;
        }
        finally { pool.Return(compressed); }
    }
}
