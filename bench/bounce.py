"""Draw bouncing balls: the marks, the labels, the balls and the encoders of the video and the GIF.

A ball crosses the track once in the time of one list, multiplied by the slow motion factor of the race.
"""

import math
import subprocess

import cairo

WIDTH = 1400
MARGIN, RADIUS = 44, 32
LABEL_END = 538
LEFT, RIGHT = LABEL_END + RADIUS + 12, WIDTH - MARGIN - RADIUS - 12
FPS = 60
SECONDS = 16
FONT = "Courier Prime"


def rgb(fill):
    return tuple(int(fill[i:i + 2], 16) / 255 for i in (0, 2, 4))


def box(ctx, x, y, w, h, fill):
    ctx.set_source_rgb(*rgb(fill))
    ctx.rectangle(x, y, w, h)
    ctx.fill()


def select(ctx, size, bold):
    ctx.select_font_face(FONT, cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD if bold else cairo.FONT_WEIGHT_NORMAL)
    ctx.set_font_size(size)


def width(ctx, text, size, *, bold=False):
    select(ctx, size, bold)
    return ctx.text_extents(text).x_advance


def label(ctx, x, y, text, size, fill, *, bold=False, align=0):
    """Write text with its baseline at y. align = 0 puts its start at x, 1 its end, 0.5 its center."""
    select(ctx, size, bold)
    ctx.set_source_rgb(*rgb(fill))
    ctx.move_to(x - align * ctx.text_extents(text).x_advance, y)
    ctx.show_text(text)
    ctx.new_path()


def badge(ctx, x, y, mark, fill, icons):
    """Draw an icon of bench/icons.sh, or a chip with a short text for a mark without an icon."""
    ctx.save()
    ctx.translate(x, y)
    if mark in ("GPU", "ASM"):
        for offset in range(-16, 17, 8):
            box(ctx, offset - 2, -27, 4, 54, "6C737D")
            box(ctx, -27, offset - 2, 54, 4, "6C737D")
        box(ctx, -23, -23, 46, 46, "242834")
        box(ctx, -20, -20, 40, 40, fill)
        box(ctx, -18, -18, 36, 36, "242834")
        label(ctx, 0, 6, mark, 18, "FFFFFF", bold=True, align=.5)
    else:
        source = cairo.ImageSurface.create_from_png(str(icons / f"{mark}.png"))
        ctx.scale(54 / source.get_width(), 54 / source.get_height())
        ctx.set_source_surface(source, -source.get_width() / 2, -source.get_height() / 2)
        ctx.paint()
    ctx.restore()


def position(seconds, duration):
    fraction = 1 - abs((seconds / duration) % 2 - 1)
    return LEFT + fraction * (RIGHT - LEFT)


def ball(ctx, seconds, y, duration, channels):
    # Sample the past 80 ms of screen time. The trail follows the ball through a reversal.
    exposure = min(seconds, .08)
    travel = (RIGHT - LEFT) * exposure / duration
    samples = math.ceil(travel / 7)
    for i in range(1, samples + 1):
        age = i / samples
        x = position(seconds - age * exposure, duration)
        blur = cairo.RadialGradient(x, y, 0, x, y, RADIUS + 5)
        alpha = .12 * (1 - .9 * age)
        blur.add_color_stop_rgba(0, *channels, alpha)
        blur.add_color_stop_rgba(.55, *channels, .85 * alpha)
        blur.add_color_stop_rgba(1, *channels, 0)
        ctx.set_source(blur)
        ctx.rectangle(x - RADIUS - 5, y - RADIUS - 5, 2 * RADIUS + 10, 2 * RADIUS + 10)
        ctx.fill()
    ctx.set_source_rgb(*channels)
    ctx.arc(position(seconds, duration), y, RADIUS, 0, math.tau)
    ctx.fill()


def encode(output, base, balls):
    """Write the video. balls holds (y, seconds per crossing, color) for each ball."""
    height = base.get_height()
    frame = cairo.ImageSurface(cairo.FORMAT_RGB24, WIDTH, height)
    ctx = cairo.Context(frame)
    command = ["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pixel_format", "bgr0",
               "-video_size", f"{WIDTH}x{height}", "-framerate", str(FPS), "-i", "-",
               "-c:v", "libx264", "-threads", "4", "-preset", "veryfast", "-crf", "16",
               "-pix_fmt", "yuv420p", "-movflags", "+faststart", str(output)]
    with subprocess.Popen(command, stdin=subprocess.PIPE) as encoder:
        for index in range(SECONDS * FPS):
            ctx.set_source_surface(base)
            ctx.paint()
            for y, duration, channels in balls:
                ball(ctx, index / FPS, y, duration, channels)
            encoder.stdin.write(frame.get_data())
    if encoder.returncode:
        raise RuntimeError("The video encoder failed.")


def animate(video, output, palette, *, width=800, fps=25):
    """Convert the video to a GIF that loops.

    A GIF states each frame delay in units of 10 ms, so the frame rate must divide 100 to keep the time scale exact.
    """
    if 100 % fps:
        raise ValueError("A GIF frame rate must divide 100.")
    scale = f"fps={fps},scale={width}:-1:flags=lanczos"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(video),
                    "-vf", f"{scale},palettegen=max_colors=192:stats_mode=full", str(palette)], check=True)
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(video), "-i", str(palette),
                    "-lavfi", f"{scale}[frames];[frames][1:v]paletteuse=dither=none:diff_mode=rectangle",
                    "-loop", "0", str(output)], check=True)
