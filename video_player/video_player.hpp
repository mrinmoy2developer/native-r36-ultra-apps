#pragma once

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/time.h>
}

#include <SDL2/SDL.h>
#include <string>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>

struct PktQ {
    std::queue<AVPacket*> q;
    std::mutex m;
    std::condition_variable cv_push, cv_pop;
    int cap;
    std::atomic<bool> flushing{false};
    explicit PktQ(int c = 48) : cap(c) {}

    bool push(AVPacket* p) {
        std::unique_lock<std::mutex> lk(m);
        cv_push.wait(lk, [&]{ return (int)q.size() < cap || flushing.load(); });
        if (flushing) return false;
        q.push(p); cv_pop.notify_one(); return true;
    }
    AVPacket* pop(int ms = 50) {
        std::unique_lock<std::mutex> lk(m);
        cv_pop.wait_for(lk, std::chrono::milliseconds(ms),
                        [&]{ return !q.empty() || flushing.load(); });
        if (q.empty()) return nullptr;
        auto* p = q.front(); q.pop(); cv_push.notify_one(); return p;
    }
    void flush() {
        flushing = true; cv_push.notify_all(); cv_pop.notify_all();
        std::unique_lock<std::mutex> lk(m);
        while (!q.empty()) { av_packet_free(&q.front()); q.pop(); }
        flushing = false;
    }
    int size() { std::unique_lock<std::mutex> lk(m); return (int)q.size(); }
};

struct SubEntry  { std::string text; double start, end; };
struct YUVFrame  { std::vector<uint8_t> data; int w=0,h=0,y_pitch=0,uv_pitch=0; double pts=0; bool valid=false; };

struct StreamInfo {
    std::string title, source, container, video_codec, audio_codec;
    int     width=0, height=0, audio_ch=0, audio_hz=0, sub_count=0;
    double  fps=0.0, duration=0.0;
    int64_t bitrate=0;
    bool    hw_decode=false;
};

struct YTResult { std::string id, title, uploader, dur_str; int duration=0; };

// ─────────────────────────────────────────────────────────────────────────────
class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();

    // For local files: single synchronous call (fast — no network probe delay)
    bool open(const std::string& url, SDL_Renderer* ren);

    // For network streams: split into bg-safe probe then main-thread attach.
    //   1. Call probe() on a background thread.
    //   2. Poll isProbed() from main thread.
    //   3. Call attach(ren) from main thread once isProbed() is true.
    bool probe(const std::string& url);   // bg-thread safe (no SDL)
    bool attach(SDL_Renderer* ren);        // main thread only
    bool isProbed()     const { return probed_.load(); }
    bool probeFailed()  const { return probe_failed_.load(); }

    void close();
    void togglePause();
    void seek(double delta_sec);
    void addVolume(float dv);

    bool   isOpen()   const { return open_.load(); }
    bool   isPaused() const { return paused_.load(); }
    bool   isEOF()    const { return eof_.load(); }
    double duration() const { return info_.duration; }
    double position() const { return aclock_.load(); }
    float  volume()   const { return vol_.load(); }
    const  StreamInfo& info() const { return info_; }

    std::string currentSub(double pts) const;
    bool render(SDL_Renderer* ren, SDL_Rect dst); // main thread only

private:
    // FFmpeg
    AVFormatContext* fmt_  = nullptr;
    AVCodecContext*  vctx_ = nullptr, *actx_ = nullptr, *sctx_ = nullptr;
    int vi_=-1, ai_=-1, si_=-1;
    SwsContext* sws_ = nullptr;
    SwrContext* swr_ = nullptr;
    // SDL (only valid after attach())
    SDL_Texture*      tex_  = nullptr;
    SDL_AudioDeviceID adev_ = 0;
    int vw_=0, vh_=0;

    std::atomic<bool>   open_       {false};
    std::atomic<bool>   paused_     {false};
    std::atomic<bool>   eof_        {false};
    std::atomic<bool>   quit_       {false};
    std::atomic<bool>   seek_req_   {false};
    std::atomic<bool>   seek_flush_ {false};
    std::atomic<double> seek_to_    {0.0};
    std::atomic<float>  vol_        {0.75f};
    std::atomic<bool>   probed_     {false};
    std::atomic<bool>   probe_failed_{false};
    StreamInfo info_;

    std::mutex           abuf_m_;
    std::vector<uint8_t> abuf_;
    size_t               abuf_rd_ = 0;
    std::atomic<double>  aclock_  {0.0};

    std::mutex yuv_m_;
    YUVFrame   yuv_pending_;
    bool       yuv_fresh_ = false;

    mutable std::mutex    sub_m_;
    std::vector<SubEntry> subs_;

    PktQ vpq_{32}, apq_{64}, spq_{16};
    std::thread dthr_, vthr_, athr_, sthr_;

    void demuxLoop();
    void vdecLoop();
    void adecLoop();
    void subdecLoop();
    static void audioCB(void* ud, Uint8* stream, int len);

    void resetState();
};

bool load_srt(const std::string& path, std::vector<SubEntry>& out);
std::string ytdlp_get_url(const std::string& url,
    const std::string& quality = "best[height<=480][ext=mp4]/best[height<=480]/worst");
std::vector<YTResult> yt_search(const std::string& query, int n = 12);
