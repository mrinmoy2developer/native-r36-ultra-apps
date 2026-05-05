#include "video_player.hpp"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <filesystem>

namespace fs = std::filesystem;

// ─── SRT loader ───────────────────────────────────────────────────────────────
static double parse_srt_ts(const std::string& s) {
    int h=0,m=0,sec=0,ms=0;
    sscanf(s.c_str(), "%d:%d:%d,%d", &h, &m, &sec, &ms);
    return h*3600.0 + m*60.0 + sec + ms/1000.0;
}

bool load_srt(const std::string& path, std::vector<SubEntry>& out) {
    std::ifstream f(path);
    if (!f.is_open()) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (line.empty()) continue;
        if (std::all_of(line.begin(),line.end(),[](char c){ return isdigit(c); })) continue;
        size_t arr = line.find(" --> ");
        if (arr == std::string::npos) continue;
        double start = parse_srt_ts(line.substr(0, arr));
        double end   = parse_srt_ts(line.substr(arr+5, 12));
        std::string text;
        while (std::getline(f, line)) {
            if (!line.empty()&&line.back()=='\r') line.pop_back();
            if (line.empty()) break;
            std::string clean; bool in_tag=false;
            for (char c:line) {
                if (c=='<') in_tag=true;
                else if (c=='>') in_tag=false;
                else if (!in_tag) clean+=c;
            }
            if (!text.empty()) text+='\n';
            text+=clean;
        }
        if (!text.empty()) out.push_back({text,start,end});
    }
    return !out.empty();
}

// ─── ASS text stripper ────────────────────────────────────────────────────────
static std::string strip_ass(const char* ass) {
    if (!ass) return "";
    int commas=0; const char* p=ass;
    while (*p && commas<9) { if (*p++==',') commas++; }
    std::string out; bool in_tag=false;
    for (; *p; p++) {
        if      (*p=='{') { in_tag=true; continue; }
        else if (*p=='}') { in_tag=false; continue; }
        else if (in_tag)  { continue; }
        else if (*p=='\\' && *(p+1)) {
            char n=*(p+1);
            if (n=='N'||n=='n') { out+='\n'; p++; continue; }
            if (n=='h')         { out+=' ';  p++; continue; }
        }
        out+=*p;
    }
    return out;
}

// ─── yt-dlp helpers ───────────────────────────────────────────────────────────
std::string ytdlp_get_url(const std::string& url, const std::string& quality) {
    std::string safe;
    for (char c:url) { if (c=='\'') safe+="'\\''"; else safe+=c; }
    for (const char* bin:{"yt-dlp","youtube-dl"}) {
        std::string cmd=std::string(bin)+" -g -f '"+quality+"' '"+safe+"' 2>/dev/null";
        FILE* fp=popen(cmd.c_str(),"r"); if (!fp) continue;
        char buf[4096]; std::string out;
        while (fgets(buf,sizeof(buf),fp)) out+=buf;
        int rc=pclose(fp);
        while (!out.empty()&&(out.back()=='\n'||out.back()=='\r')) out.pop_back();
        size_t nl=out.find('\n'); if (nl!=std::string::npos) out=out.substr(0,nl);
        if (rc==0&&!out.empty()) return out;
    }
    return "";
}

static std::string jstr(const std::string& j, const std::string& k) {
    std::string needle="\""+k+"\": \"";
    size_t p=j.find(needle); if (p==std::string::npos) return "";
    p+=needle.size();
    std::string out; bool esc=false;
    for (size_t i=p; i<j.size(); i++) {
        if (esc) { out+=(j[i]=='n'?'\n':j[i]); esc=false; }
        else if (j[i]=='\\') esc=true;
        else if (j[i]=='"')  break;
        else out+=j[i];
    }
    return out;
}
static int jint(const std::string& j, const std::string& k) {
    std::string needle="\""+k+"\": ";
    size_t p=j.find(needle); if (p==std::string::npos) return 0;
    p+=needle.size();
    if (p>=j.size()||(!isdigit(j[p])&&j[p]!='-')) return 0;
    return atoi(j.c_str()+p);
}

std::vector<YTResult> yt_search(const std::string& query, int n) {
    std::vector<YTResult> results;
    std::string safe;
    for (char c:query) { if (c=='\'') safe+="'\\''"; else safe+=c; }
    std::string cmd="yt-dlp --flat-playlist --dump-json 'ytsearch"+
                    std::to_string(n)+":"+safe+"' 2>/dev/null";
    FILE* fp=popen(cmd.c_str(),"r"); if (!fp) return results;
    char buf[8192]; std::string accum;
    while (fgets(buf,sizeof(buf),fp)) {
        accum+=buf;
        for (size_t nl; (nl=accum.find('\n'))!=std::string::npos; accum=accum.substr(nl+1)) {
            std::string obj=accum.substr(0,nl);
            if (obj.empty()||obj[0]!='{') continue;
            YTResult r;
            r.id       = jstr(obj,"id");
            r.title    = jstr(obj,"title");
            r.uploader = jstr(obj,"uploader");
            r.duration = jint(obj,"duration");
            if (r.id.empty()||r.title.empty()) continue;
            int d=r.duration;
            std::ostringstream ss;
            if (d>=3600) ss<<d/3600<<":";
            ss<<std::setfill('0')<<std::setw(d>=3600?2:1)<<(d%3600)/60<<":"
              <<std::setfill('0')<<std::setw(2)<<d%60;
            r.dur_str=ss.str();
            results.push_back(r);
        }
    }
    pclose(fp);
    return results;
}

// ─── Codec helper ─────────────────────────────────────────────────────────────
static AVCodecContext* open_codec(AVFormatContext* fmt, int idx, bool* hw_out=nullptr) {
    auto* par=fmt->streams[idx]->codecpar;
    const AVCodec* codec=nullptr; bool hw=false;
    if (par->codec_id==AV_CODEC_ID_H264) {
        if (!codec&&(codec=avcodec_find_decoder_by_name("h264_rkmpp"))) hw=true;
        if (!codec&&(codec=avcodec_find_decoder_by_name("h264_v4l2m2m"))) hw=true;
    } else if (par->codec_id==AV_CODEC_ID_HEVC) {
        if (!codec&&(codec=avcodec_find_decoder_by_name("hevc_rkmpp"))) hw=true;
        if (!codec&&(codec=avcodec_find_decoder_by_name("hevc_v4l2m2m"))) hw=true;
    }
    if (!codec) codec=avcodec_find_decoder(par->codec_id);
    if (!codec) return nullptr;
    for (int att=0; att<2; att++) {
        if (att==1) { codec=avcodec_find_decoder(par->codec_id); hw=false; }
        if (!codec) return nullptr;
        auto* ctx=avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(ctx, par);
        // Use all 4 cores for software video decode
        ctx->thread_count=(par->codec_type==AVMEDIA_TYPE_VIDEO)?4:2;
        ctx->thread_type=FF_THREAD_FRAME|FF_THREAD_SLICE;
        if (avcodec_open2(ctx,codec,nullptr)==0) {
            if (hw_out) *hw_out=hw;
            return ctx;
        }
        avcodec_free_context(&ctx);
    }
    return nullptr;
}

// ─── VideoPlayer ─────────────────────────────────────────────────────────────
VideoPlayer::VideoPlayer() {}
VideoPlayer::~VideoPlayer() { close(); }

void VideoPlayer::resetState() {
    vi_=ai_=si_=-1; vw_=vh_=0;
    aclock_=0.0; yuv_fresh_=false; eof_=false;
    seek_flush_=false; probed_=false; probe_failed_=false;
    { std::lock_guard<std::mutex> lk(abuf_m_); abuf_.clear(); abuf_rd_=0; }
    { std::lock_guard<std::mutex> lk(sub_m_);  subs_.clear(); }
    info_={};
}

// probe() — bg-thread safe. Opens container, finds streams, opens codecs, sets up SWR.
bool VideoPlayer::probe(const std::string& url) {
    probed_=false; probe_failed_=false;
    quit_=false; eof_=false; seek_flush_=false;

    AVDictionary* opts=nullptr;
    av_dict_set(&opts,"reconnect","1",0);
    av_dict_set(&opts,"reconnect_streamed","1",0);
    av_dict_set(&opts,"reconnect_delay_max","5",0);
    av_dict_set(&opts,"rtsp_transport","tcp",0);
    // Reduce probe time for network streams (default probesize=5MB, analyzeduration=5s)
    av_dict_set(&opts,"probesize","524288",0);       // 512KB
    av_dict_set(&opts,"analyzeduration","2000000",0);// 2 seconds

    if (avformat_open_input(&fmt_,url.c_str(),nullptr,&opts)<0) {
        av_dict_free(&opts); probe_failed_=true; return false;
    }
    av_dict_free(&opts);
    if (avformat_find_stream_info(fmt_,nullptr)<0) {
        avformat_close_input(&fmt_); probe_failed_=true; return false;
    }

    vi_=av_find_best_stream(fmt_,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);
    ai_=av_find_best_stream(fmt_,AVMEDIA_TYPE_AUDIO,-1,-1,nullptr,0);
    si_=av_find_best_stream(fmt_,AVMEDIA_TYPE_SUBTITLE,-1,-1,nullptr,0);
    if (vi_<0&&ai_<0) { avformat_close_input(&fmt_); probe_failed_=true; return false; }

    // StreamInfo
    info_={};
    info_.source   = url;
    info_.duration = (fmt_->duration!=AV_NOPTS_VALUE)?(double)fmt_->duration/AV_TIME_BASE:0.0;
    info_.bitrate  = fmt_->bit_rate;
    info_.container= fmt_->iformat?fmt_->iformat->name:"?";
    { auto& c=info_.container; size_t cm=c.find(','); if(cm!=std::string::npos) c=c.substr(0,cm); }

    AVDictionaryEntry* tag=av_dict_get(fmt_->metadata,"title",nullptr,0);
    if (tag) {
        info_.title=tag->value;
    } else {
        size_t sl=url.rfind('/');
        std::string base=(sl!=std::string::npos)?url.substr(sl+1):url;
        size_t q=base.find('?'); if(q!=std::string::npos) base=base.substr(0,q);
        info_.title=base;
    }

    for (unsigned i=0;i<fmt_->nb_streams;i++)
        if (fmt_->streams[i]->codecpar->codec_type==AVMEDIA_TYPE_SUBTITLE)
            info_.sub_count++;

    // Video codec
    if (vi_>=0) {
        bool hw=false;
        vctx_=open_codec(fmt_,vi_,&hw);
        if (!vctx_) { vi_=-1; }
        else {
            vw_=vctx_->width; vh_=vctx_->height;
            info_.video_codec=vctx_->codec->name;
            info_.width=vw_; info_.height=vh_; info_.hw_decode=hw;
            AVRational fr=fmt_->streams[vi_]->avg_frame_rate;
            info_.fps=(fr.den>0)?av_q2d(fr):0.0;
            // Pre-allocate YUV frame buffer
            size_t ysz=(size_t)vw_*vh_, uvsz=(size_t)(vw_/2)*(vh_/2);
            yuv_pending_.data.resize(ysz+uvsz*2);
            yuv_pending_.w=vw_; yuv_pending_.h=vh_;
            yuv_pending_.y_pitch=vw_; yuv_pending_.uv_pitch=vw_/2;
        }
    }

    // Audio codec + resampler
    if (ai_>=0) {
        actx_=open_codec(fmt_,ai_);
        if (!actx_) { ai_=-1; }
        else {
            info_.audio_codec=actx_->codec->name;
            info_.audio_ch=actx_->channels;
            info_.audio_hz=actx_->sample_rate;
            int64_t in_lay=actx_->channel_layout?actx_->channel_layout:AV_CH_LAYOUT_STEREO;
            swr_=swr_alloc_set_opts(nullptr,
                AV_CH_LAYOUT_STEREO,AV_SAMPLE_FMT_S16,44100,
                in_lay,actx_->sample_fmt,actx_->sample_rate,0,nullptr);
            swr_init(swr_);
        }
    }

    // Subtitle codec
    if (si_>=0) {
        const AVCodec* sc=avcodec_find_decoder(fmt_->streams[si_]->codecpar->codec_id);
        if (sc) {
            sctx_=avcodec_alloc_context3(sc);
            avcodec_parameters_to_context(sctx_,fmt_->streams[si_]->codecpar);
            if (avcodec_open2(sctx_,sc,nullptr)<0) { avcodec_free_context(&sctx_); si_=-1; }
        } else si_=-1;
    }
    // External .srt sidecar for local files
    if (si_<0 && url.find("://")==std::string::npos) {
        fs::path srt=fs::path(url).replace_extension(".srt");
        std::lock_guard<std::mutex> lk(sub_m_);
        load_srt(srt.string(),subs_);
    }

    if (vi_<0&&ai_<0) {
        avformat_close_input(&fmt_); probe_failed_=true; return false;
    }
    probed_=true;
    return true;
}

// attach() — main thread only. Creates SDL texture + audio device, starts threads.
bool VideoPlayer::attach(SDL_Renderer* ren) {
    if (!probed_||probe_failed_) return false;

    if (vi_>=0) {
        tex_=SDL_CreateTexture(ren,SDL_PIXELFORMAT_IYUV,
                               SDL_TEXTUREACCESS_STREAMING,vw_,vh_);
        if (!tex_) { vi_=-1; } // fallback to audio-only
    }

    if (ai_>=0) {
        SDL_AudioSpec want{},got{};
        want.freq=44100; want.format=AUDIO_S16LSB;
        want.channels=2; want.samples=2048;
        want.callback=audioCB; want.userdata=this;
        adev_=SDL_OpenAudioDevice(nullptr,0,&want,&got,0);
        if (adev_) SDL_PauseAudioDevice(adev_,0);
    }

    if (vi_<0&&ai_<0) return false;

    open_=true;
    dthr_=std::thread(&VideoPlayer::demuxLoop,this);
    if (vi_>=0) vthr_=std::thread(&VideoPlayer::vdecLoop,this);
    if (ai_>=0) athr_=std::thread(&VideoPlayer::adecLoop,this);
    if (si_>=0) sthr_=std::thread(&VideoPlayer::subdecLoop,this);
    return true;
}

// open() = probe() + attach() — for local files where blocking is acceptable
bool VideoPlayer::open(const std::string& url, SDL_Renderer* ren) {
    close();
    return probe(url) && attach(ren);
}

void VideoPlayer::close() {
    if (!fmt_&&!open_&&!probed_) return;
    quit_=true; open_=false; seek_flush_=true;
    vpq_.flush(); apq_.flush(); spq_.flush();
    if (dthr_.joinable()) dthr_.join();
    if (vthr_.joinable()) vthr_.join();
    if (athr_.joinable()) athr_.join();
    if (sthr_.joinable()) sthr_.join();
    if (adev_) { SDL_CloseAudioDevice(adev_); adev_=0; }
    if (tex_)  { SDL_DestroyTexture(tex_);    tex_=nullptr; }
    if (sws_)  { sws_freeContext(sws_);        sws_=nullptr; }
    if (swr_)  { swr_free(&swr_); }
    if (vctx_) { avcodec_free_context(&vctx_); }
    if (actx_) { avcodec_free_context(&actx_); }
    if (sctx_) { avcodec_free_context(&sctx_); }
    if (fmt_)  { avformat_close_input(&fmt_); }
    resetState();
}

void VideoPlayer::togglePause() {
    bool p=!paused_.load(); paused_=p;
    if (adev_) SDL_PauseAudioDevice(adev_,p?1:0);
}

void VideoPlayer::seek(double delta) {
    if (!fmt_) return;
    double pos=std::clamp(position()+delta,0.0,info_.duration>0?info_.duration:1e9);
    seek_to_=pos; seek_req_=true;
}

void VideoPlayer::addVolume(float dv) {
    vol_=std::clamp(vol_.load()+dv,0.0f,1.0f);
}

std::string VideoPlayer::currentSub(double pts) const {
    std::lock_guard<std::mutex> lk(sub_m_);
    for (auto it=subs_.rbegin();it!=subs_.rend();++it)
        if (pts>=it->start&&pts<it->end) return it->text;
    return "";
}

// ─── Demux loop ───────────────────────────────────────────────────────────────
void VideoPlayer::demuxLoop() {
    while (!quit_) {
        if (seek_req_.exchange(false)) {
            double target=seek_to_.load();
            seek_flush_=true;
            vpq_.flush(); apq_.flush(); spq_.flush();
            av_seek_frame(fmt_,-1,(int64_t)(target*AV_TIME_BASE),AVSEEK_FLAG_BACKWARD);
            if (vctx_) avcodec_flush_buffers(vctx_);
            if (actx_) avcodec_flush_buffers(actx_);
            if (sctx_) avcodec_flush_buffers(sctx_);
            { std::lock_guard<std::mutex> lk(abuf_m_); abuf_.clear(); abuf_rd_=0; }
            aclock_=target;
            seek_flush_=false;
            eof_=false;
        }

        if (paused_||vpq_.size()>=28||apq_.size()>=60) { SDL_Delay(5); continue; }

        AVPacket* pkt=av_packet_alloc();
        int ret=av_read_frame(fmt_,pkt);
        if (ret<0) {
            av_packet_free(&pkt);
            if (ret==AVERROR_EOF||avio_feof(fmt_->pb)) eof_=true;
            SDL_Delay(10); continue;
        }
        if      (pkt->stream_index==vi_) { if (!vpq_.push(pkt)) av_packet_free(&pkt); }
        else if (pkt->stream_index==ai_) { if (!apq_.push(pkt)) av_packet_free(&pkt); }
        else if (pkt->stream_index==si_) { if (!spq_.push(pkt)) av_packet_free(&pkt); }
        else av_packet_free(&pkt);
    }
}

// ─── Video decode loop ────────────────────────────────────────────────────────
void VideoPlayer::vdecLoop() {
    AVFrame* frame=av_frame_alloc();
    AVFrame* yuv  =av_frame_alloc();
    auto* vs=fmt_->streams[vi_];

    while (!quit_) {
        if (paused_) { SDL_Delay(10); continue; }
        AVPacket* pkt=vpq_.pop(50); if (!pkt) continue;
        int ret=avcodec_send_packet(vctx_,pkt); av_packet_free(&pkt);
        if (ret<0) continue;

        while (avcodec_receive_frame(vctx_,frame)==0) {
            double pts=0.0;
            if (frame->pts!=AV_NOPTS_VALUE) pts=frame->pts*av_q2d(vs->time_base);

            double diff=pts-aclock_.load();

            // DROP frames that are more than 150ms behind the audio clock
            // (catches up after seek or on underpowered hardware at 720p)
            if (diff < -0.150) {
                av_frame_unref(frame);
                continue;
            }

            // WAIT if video is ahead of audio, with 500ms hard timeout
            // (prevents freeze when audio buffer drains after seek)
            Uint32 t0=SDL_GetTicks();
            while (!quit_&&!paused_) {
                diff=pts-aclock_.load();
                if (diff<=0.080) break;
                if (SDL_GetTicks()-t0>500) break;
                SDL_Delay((int)std::min(diff*900.0,30.0));
            }
            if (quit_) { av_frame_unref(frame); break; }

            // Convert to YUV420P if codec outputs something else
            AVFrame* src=frame;
            if ((AVPixelFormat)frame->format!=AV_PIX_FMT_YUV420P) {
                if (!sws_) {
                    sws_=sws_getContext(vw_,vh_,(AVPixelFormat)frame->format,
                        vw_,vh_,AV_PIX_FMT_YUV420P,
                        SWS_FAST_BILINEAR,nullptr,nullptr,nullptr);
                }
                yuv->format=AV_PIX_FMT_YUV420P; yuv->width=vw_; yuv->height=vh_;
                av_image_alloc(yuv->data,yuv->linesize,vw_,vh_,AV_PIX_FMT_YUV420P,32);
                sws_scale(sws_,frame->data,frame->linesize,0,vh_,yuv->data,yuv->linesize);
                src=yuv;
            }

            // Copy into yuv_pending_ (reuse pre-allocated buffer)
            {
                std::lock_guard<std::mutex> lk(yuv_m_);
                YUVFrame& yf=yuv_pending_;
                yf.y_pitch =src->linesize[0];
                yf.uv_pitch=src->linesize[1];
                yf.pts=pts;
                size_t ysz =(size_t)src->linesize[0]*vh_;
                size_t uvsz=(size_t)src->linesize[1]*(vh_/2);
                size_t needed=ysz+uvsz*2;
                if (yf.data.size()<needed) yf.data.resize(needed);
                memcpy(yf.data.data(),             src->data[0],ysz);
                memcpy(yf.data.data()+ysz,         src->data[1],uvsz);
                memcpy(yf.data.data()+ysz+uvsz,    src->data[2],uvsz);
                yf.valid=true; yuv_fresh_=true;
            }
            if (src==yuv) av_freep(&yuv->data[0]);
            av_frame_unref(frame);
        }
    }
    av_frame_free(&frame); av_frame_free(&yuv);
}

// ─── Audio decode loop ────────────────────────────────────────────────────────
void VideoPlayer::adecLoop() {
    AVFrame* frame=av_frame_alloc();
    while (!quit_) {
        if (paused_) { SDL_Delay(10); continue; }
        { std::lock_guard<std::mutex> lk(abuf_m_);
          if (abuf_.size()-abuf_rd_>44100*4*2) { SDL_Delay(20); continue; } }
        AVPacket* pkt=apq_.pop(50); if (!pkt) continue;
        int ret=avcodec_send_packet(actx_,pkt); av_packet_free(&pkt);
        if (ret<0) continue;
        while (avcodec_receive_frame(actx_,frame)==0) {
            int out_n=(int)av_rescale_rnd(
                swr_get_delay(swr_,actx_->sample_rate)+frame->nb_samples,
                44100,actx_->sample_rate,AV_ROUND_UP);
            uint8_t* out=nullptr; int ls=0;
            av_samples_alloc(&out,&ls,2,out_n,AV_SAMPLE_FMT_S16,0);
            int got=swr_convert(swr_,&out,out_n,(const uint8_t**)frame->data,frame->nb_samples);
            if (got>0) {
                int nb=got*4;
                std::lock_guard<std::mutex> lk(abuf_m_);
                if (abuf_rd_>262144) {
                    abuf_.erase(abuf_.begin(),abuf_.begin()+(ptrdiff_t)abuf_rd_);
                    abuf_rd_=0;
                }
                abuf_.insert(abuf_.end(),out,out+nb);
            }
            av_freep(&out); av_frame_unref(frame);
        }
    }
    av_frame_free(&frame);
}

// ─── Subtitle decode loop ─────────────────────────────────────────────────────
void VideoPlayer::subdecLoop() {
    auto* ss=fmt_->streams[si_];
    while (!quit_) {
        AVPacket* pkt=spq_.pop(100); if (!pkt) continue;
        double pkt_pts=(pkt->pts!=AV_NOPTS_VALUE)?pkt->pts*av_q2d(ss->time_base):-1.0;
        AVSubtitle sub; int got=0;
        avcodec_decode_subtitle2(sctx_,&sub,&got,pkt);
        av_packet_free(&pkt);
        if (!got||pkt_pts<0) continue;
        for (unsigned r=0;r<sub.num_rects;r++) {
            AVSubtitleRect* rect=sub.rects[r];
            std::string text;
            if      (rect->type==SUBTITLE_ASS)              text=strip_ass(rect->ass);
            else if (rect->type==SUBTITLE_TEXT&&rect->text)  text=rect->text;
            if (text.empty()) continue;
            double start=pkt_pts+sub.start_display_time/1000.0;
            double end  =pkt_pts+sub.end_display_time/1000.0;
            if (end<=start) end=start+3.0;
            std::lock_guard<std::mutex> lk(sub_m_);
            subs_.push_back({text,start,end});
            if (subs_.size()>2000) subs_.erase(subs_.begin(),subs_.begin()+500);
        }
        avsubtitle_free(&sub);
    }
}

// ─── Audio callback ───────────────────────────────────────────────────────────
void VideoPlayer::audioCB(void* ud, Uint8* stream, int len) {
    auto* vp=static_cast<VideoPlayer*>(ud);
    SDL_memset(stream,0,len);
    if (vp->seek_flush_.load()||vp->paused_.load()) return;
    if (!vp->abuf_m_.try_lock()) return;
    auto& buf=vp->abuf_; size_t& rd=vp->abuf_rd_;
    size_t avail=buf.size()-rd, take=std::min(avail,(size_t)len);
    if (take>0) {
        SDL_MixAudioFormat(stream,buf.data()+rd,AUDIO_S16LSB,(Uint32)take,
                           (int)(vp->vol_.load()*SDL_MIX_MAXVOLUME));
        rd+=take;
        vp->aclock_=vp->aclock_.load()+(double)take/(44100.0*4.0);
    }
    vp->abuf_m_.unlock();
}

// ─── Render (main thread) ─────────────────────────────────────────────────────
bool VideoPlayer::render(SDL_Renderer* ren, SDL_Rect dst) {
    if (!tex_) return false;
    {
        std::lock_guard<std::mutex> lk(yuv_m_);
        if (yuv_fresh_&&yuv_pending_.valid) {
            auto& yf=yuv_pending_;
            size_t ysz=(size_t)yf.y_pitch*yf.h, uvsz=(size_t)yf.uv_pitch*(yf.h/2);
            SDL_UpdateYUVTexture(tex_,nullptr,
                yf.data.data(),           yf.y_pitch,
                yf.data.data()+ysz,       yf.uv_pitch,
                yf.data.data()+ysz+uvsz,  yf.uv_pitch);
            yuv_fresh_=false;
        }
    }
    float ar=(float)vw_/(float)std::max(vh_,1);
    float dar=(float)dst.w/(float)std::max(dst.h,1);
    SDL_Rect r=dst;
    if (ar>dar) { int nh=(int)(dst.w/ar); r.y=dst.y+(dst.h-nh)/2; r.h=nh; }
    else        { int nw=(int)(dst.h*ar); r.x=dst.x+(dst.w-nw)/2; r.w=nw; }
    SDL_RenderCopy(ren,tex_,nullptr,&r);
    return true;
}
