using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace GoldCraft.Launcher;

public sealed class OutbreakScene : FrameworkElement
{
    private static readonly Brush LeftEdgeFade = MakeLeftEdgeFade();
    private readonly Stopwatch clock = new();
    private readonly DispatcherTimer timer = new(DispatcherPriority.Background);
    private BitmapSource? poster;
    private readonly WriteableBitmap?[] playback = new WriteableBitmap?[3];
    private int writeSlot;
    private BitmapSource? source;
    private OutbreakMovie? movie;
    private Task<DecodedFrame>? pending;
    private byte[]? pixels;
    private double position;
    private bool playing, subscribed, failed;

    public OutbreakScene()
    {
        ClipToBounds = true;
        IsHitTestVisible = false;
        timer.Tick += OnTick;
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

    internal int PresentedFrame { get; private set; } = -1;
    internal event Action<int>? FramePresented;
    internal bool IsAnimating => subscribed;

    protected override void OnRender(DrawingContext context)
    {
        base.OnRender(context);
        poster ??= OutbreakMovie.ReadPoster();
        source ??= poster;
        if (RenderSize.Width <= 0 || RenderSize.Height <= 0) return;
        Rect draw = GetFilmBounds(RenderSize, source.PixelWidth, source.PixelHeight);
        if (draw.X > 0.5)
            context.PushOpacityMask(LeftEdgeFade);
        context.DrawImage(source, draw);
        if (draw.X > 0.5)
            context.Pop();
    }

    internal static Rect GetFilmBounds(Size viewport, double sourceWidth, double sourceHeight)
    {
        // Anchor the actors to the right. On unusually wide windows reserve some
        // horizontal room on the title side before cutting off the monster or foreground.
        double widthScale = viewport.Width / sourceWidth;
        double heightScale = viewport.Height / sourceHeight;
        double scale = Math.Clamp(widthScale, heightScale, heightScale * 1.19);
        double w = sourceWidth * scale, h = sourceHeight * scale;
        double x = viewport.Width - w;
        if (x < 0)
            x *= .73;
        return new Rect(x, (viewport.Height - h) * .22, w, h);
    }

    private static Brush MakeLeftEdgeFade()
    {
        var fade = new LinearGradientBrush
        {
            StartPoint = new Point(0, .5), EndPoint = new Point(.09, .5),
            GradientStops = [new(Colors.Transparent, 0), new(Colors.White, 1)]
        };
        fade.Freeze();
        return fade;
    }

    internal void SetPreviewTime(double seconds)
    {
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
        bool active = playing && loaded && !failed && IsLoaded && IsVisible;
        if (active == subscribed) return;
        subscribed = active;
        if (active)
        {
            clock.Restart();
            Queue(movie?.FrameAt(position) ?? 0);
            timer.Interval = TimeSpan.FromMilliseconds(9);
            timer.Start();
        }
        else
        {
            timer.Stop();
            position += clock.Elapsed.TotalSeconds;
            if (movie != null) position %= movie.Duration;
            clock.Reset();
            // Showing the poster ensures a paused launcher cannot hold a bright flash.
            ShowPoster();
        }
    }

    private void OnTick(object? sender, EventArgs args)
    {
        double timeline = position + clock.Elapsed.TotalSeconds;
        if (pending?.IsCompleted == true)
        {
            if (!pending.IsCompletedSuccessfully)
            {
                Debug.WriteLine(pending.Exception);
                pending = null;
                failed = true;
                SynchronizeClock();
                return;
            }

            var ready = pending.Result;
            movie = ready.Movie;
            int target = movie.FrameAt(timeline);
            int elapsedFrames = (target + movie.FrameCount - ready.Number) % movie.FrameCount;
            // A ready frame can stay in the staging buffer until its scheduled time.
            if (elapsedFrames != movie.FrameCount - 1)
            {
                pending = null;
                if (elapsedFrames <= 1) PresentPlaybackFrame(movie, ready.Number, ready.Pixels);
            }
        }
        if (movie != null)
        {
            int target = movie.FrameAt(timeline);
            if (pending == null)
                Queue(PresentedFrame < 0 ? target : (target + 1) % movie.FrameCount);
            double at = (position + clock.Elapsed.TotalSeconds) * movie.Fps;
            double untilNext = (Math.Floor(at) + 1 - at) / movie.Fps;
            timer.Interval = TimeSpan.FromSeconds(Math.Max(.007, untilNext));
        }
    }

    private void Queue(int frame)
    {
        if (pending != null) return;
        pending = Task.Run(() =>
        {
            var film = OutbreakMovie.Embedded.Value;
            // At most one decoder task owns the staging array. The UI copies it before
            // scheduling the next task, so the film costs one persistent pixel buffer.
            var buffer = pixels ??= GC.AllocateUninitializedArray<byte>(film.BufferLength);
            film.Decode(frame, buffer);
            return new DecodedFrame(film, frame, buffer);
        });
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

    private readonly record struct DecodedFrame(OutbreakMovie Movie, int Number, byte[] Pixels);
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

    internal static BitmapSource ReadPoster()
    {
        using var stream = ReadResource("poster.jpg");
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
            var decoder = new JpegBitmapDecoder(stream, BitmapCreateOptions.PreservePixelFormat,
                BitmapCacheOption.OnLoad);
            var jpeg = decoder.Frames[0];
            if (jpeg.PixelWidth != Width || jpeg.PixelHeight != Height)
                throw new InvalidDataException("Incorrect background frame dimensions.");
            var pixels = new FormatConvertedBitmap(jpeg, PixelFormats.Bgr32, null, 0);
            pixels.CopyPixels(buffer, Stride, 0);
        }
        finally { pool.Return(compressed); }
    }
}
