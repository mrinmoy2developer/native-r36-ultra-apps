# ark_video — Video Player for ArkOS / R36 Ultra
## Dependencies

```bash
# Install FFmpeg dev headers (the package may exist but headers be missing — use reinstall trick)
sudo apt-get install --reinstall libavformat-dev libavcodec-dev \
    libswscale-dev libswresample-dev libavutil-dev

# If headers still missing after reinstall, extract manually:
for pkg in libavformat-dev libavcodec-dev libswscale-dev libswresample-dev libavutil-dev; do
    cd /tmp && dpkg -x /var/cache/apt/archives/${pkg}*.deb ./out 2>/dev/null || \
    apt-get download $pkg && dpkg -x ${pkg}*.deb ./out
    sudo cp -r ./out/usr/include/* /usr/include/
done

# yt-dlp (standalone binary, no Python version constraint)
# Option A: pip (needs Python ≥ 3.8 — if you only have 3.7, use Option B)
pip3 install yt-dlp

# Option B: standalone binary (prebuilt, no Python needed)
wget https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp -O /usr/local/bin/yt-dlp
chmod +x /usr/local/bin/yt-dlp

# Verify
yt-dlp --version
```

## Compile

```bash
g++ -std=c++17 -O2 \
    ark_engine.cpp video_player.cpp ark_video.cpp \
    -o ark_video \
    -lSDL2 -lSDL2_ttf -lSDL2_mixer \
    -lavformat -lavcodec -lavutil -lswscale -lswresample \
    -lm -lpthread
```

## Run

```bash
sudo systemctl stop emulationstation
SDL_VIDEODRIVER=kmsdrm ./ark_video
```

## Controls

| Button | Action |
|--------|--------|
| DU/DD or L-stick | Navigate file browser |
| A | Open file / enter dir / load YT stream |
| B | Go up directory / back / stop playback |
| X | Refresh directory listing |
| — Playback — | |
| A | Pause / Resume |
| L1 / R1 | Seek −10s / +10s |
| DL / DR | Seek −60s / +60s |
| L2 / R2 | Volume −5% / +5% |
| B or SEL | Stop, return to browser |

## YouTube setup

1. Open terminal app → `echo 'https://youtube.com/watch?v=...' > /roms/yt_url.txt`
2. Launch ark_video → select **YouTube** row → press **A**
3. yt-dlp resolves the stream URL in the background; playback starts automatically

**Format selection note**: the default format `best[height<=480][ext=mp4]` requests a
pre-merged progressive stream. This avoids the two-URL DASH problem (separate video +
audio lines from yt-dlp) which would require on-the-fly muxing. If a video is only
available as DASH, yt-dlp will fall back to `best[height<=480]` then `worst`.

For live streams, yt-dlp returns an HLS (.m3u8) URL which avformat handles natively —
no special code needed.

## Hardware decode (RK3326 VPU)

The player tries `h264_rkmpp` → `h264_v4l2m2m` → software in that order.
`h264_rkmpp` requires the `rockchip-mpp` library and a kernel with rkvdec support.
Check availability:

```bash
ffmpeg -decoders 2>/dev/null | grep -E 'rkmpp|v4l2m2m'
```

If neither shows up, software decode runs at ~30fps on 480p content (adequate on RK3326).
For 1080p software decoding will likely drop frames — stick to ≤480p streams.

## Notes on thread model

- **demuxLoop**: reads packets, pushes to `vpq_` / `apq_` (bounded queues with backpressure)
- **vdecLoop**: decodes video, converts to YUV420P if needed, writes to `yuv_pending_`
- **adecLoop**: decodes audio, resamples to S16 stereo 44100, appends to `abuf_`
- **Main thread**: uploads `yuv_pending_` to SDL texture, calls `SDL_RenderCopy` (SDL texture
  ops must stay on the render thread — that's why we buffer YUV rather than touch the texture
  from vdecLoop)
- **SDL audio callback**: drains `abuf_`, updates `aclock_` (master clock for A/V sync)
