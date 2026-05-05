#include "ark_engine.hpp"
#include "video_player.hpp"

#include <filesystem>
#include <vector>
#include <string>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <thread>
#include <atomic>
#include <cstring>

namespace fs = std::filesystem;

#undef BTN_A
#undef BTN_B
#undef BTN_X
#undef BTN_Y
#undef BTN_L1
#undef BTN_R1
#undef BTN_L2
#undef BTN_R2
#undef BTN_DU
#undef BTN_DD
#undef BTN_DL
#undef BTN_DR
#undef BTN_SEL
#undef BTN_STA
#define LB_B    0
#define LB_A    1
#define LB_X    2
#define LB_Y    3
#define LB_L1   4
#define LB_R1   5
#define LB_L2   6
#define LB_R2   7
#define LB_DU   8
#define LB_DD   9
#define LB_DL  10
#define LB_DR  11
#define LB_SEL 12
#define LB_STA 13
#define LB_L3  14

#define VIDEOS_DIR  "/roms/videos"

// ─── Quality table ────────────────────────────────────────────────────────────
static const char* QUALITY_LABELS[] = {"144p","360p","480p","720p","1080p","Best"};
static const char* QUALITY_FMTS[] = {
    "worst",
    "best[height<=360][ext=mp4]/best[height<=360]/worst",
    "best[height<=480][ext=mp4]/best[height<=480]/worst",
    "best[height<=720][ext=mp4]/best[height<=720]/worst",
    "best[height<=1080][ext=mp4]/best[height<=1080]/worst",
    "best[ext=mp4]/best/worst"
};
static const int N_QUALITY = 6;

// ─── Keyboard layouts (identical to terminal.cpp) ────────────────────────────
static const std::vector<std::vector<std::string>> KB_LAYOUT = {
    {"Esc","1","2","3","4","5","6","7","8","9","0","Bksp"},
    {"Tab","q","w","e","r","t","y","u","i","o","p","Enter"},
    {"?123","a","s","d","f","g","h","j","k","l",";","'"},
    {"Shift","z","x","c","v","b","n","m",",",".","//","?"},
    {"Ctrl","-","_","=","+","Space","Space","[","]","{","}","\\"}
};
static const std::vector<std::vector<std::string>> SYM_LAYOUT = {
    {"Esc","!","@","#","$","%","^","&","*","(",")", "Bksp"},
    {"Tab","1","2","3","4","5","6","7","8","9","0","Enter"},
    {"ABC","`","~","-","_","=","+","[","{","]","}",":"},
    {"Shift","'","\"",",","<",".",">/","?","\\","|","!",""},
    {"Ctrl","-","_","=","+","Space","Space","[","]","{","}","\\"}
};
// Note: "//" and ">/" above are just display labels — handled specially below.

// ─── Helpers ─────────────────────────────────────────────────────────────────
static const std::vector<std::string> VIDEO_EXTS = {
    ".mp4",".mkv",".avi",".mov",".flv",".webm",".m4v",".ts",".m2ts",".wmv"
};
static bool is_video(const fs::path& p) {
    std::string e=p.extension().string();
    std::transform(e.begin(),e.end(),e.begin(),::tolower);
    for (auto& x:VIDEO_EXTS) if(e==x) return true;
    return false;
}
static std::string fmt_time(double s) {
    if (s<0) s=0;
    int h=(int)s/3600, m=((int)s%3600)/60, sec=(int)s%60;
    std::ostringstream ss;
    if (h>0) ss<<h<<":";
    ss<<std::setfill('0')<<std::setw(2)<<m<<":"<<std::setfill('0')<<std::setw(2)<<sec;
    return ss.str();
}
static std::string fmt_bitrate(int64_t bps) {
    if (bps<=0) return "?";
    int kbps=(int)(bps/1000);
    if (kbps<1000) return std::to_string(kbps)+" kbps";
    std::ostringstream ss; ss<<std::fixed<<std::setprecision(1)<<kbps/1000.0f<<" Mbps";
    return ss.str();
}
static std::string source_label(const std::string& url) {
    if (url.find("youtube.com")!=std::string::npos||url.find("youtu.be")!=std::string::npos) return "YouTube";
    if (url.find("googlevideo.com")!=std::string::npos) return "YT stream";
    if (url.find("://")!=std::string::npos) return "Network";
    size_t sl=url.rfind('/');
    std::string n=(sl!=std::string::npos)?url.substr(sl+1):url;
    if (n.size()>24) n=n.substr(0,21)+"...";
    return n;
}
static std::string truncate(const std::string& s, int n) {
    if ((int)s.size()<=n) return s;
    return s.substr(0,n-3)+"...";
}

// ─── Theme colors (Dracula-ish, matching terminal.cpp) ───────────────────────
static const SDL_Color T_BG    = { 40,  42,  54, 255};
static const SDL_Color T_FG    = {248, 248, 242, 255};
static const SDL_Color T_CYN   = {139, 233, 253, 255};
static const SDL_Color T_YEL   = {241, 250, 140, 255};
static const SDL_Color T_PNK   = {255, 121, 198, 255};
static const SDL_Color T_SEL   = { 98, 114, 164, 255};

// ─── App state ────────────────────────────────────────────────────────────────
enum class Screen { BROWSER, YT_SEARCH, YT_RESULTS, QUALITY_SEL, LOADING, PLAYING };

struct App {
    SDL_Window*   win   = nullptr;
    SDL_Renderer* ren   = nullptr;
    SDL_Joystick* joy   = nullptr;
    TTF_Font*     fntBig = nullptr; // 34pt  — KB single chars
    TTF_Font*     fntMed = nullptr; // 20pt  — general UI, KB 2-char keys
    TTF_Font*     fntSm  = nullptr; // 16pt  — hints, KB long keys, stats
    VideoPlayer   player;

    Screen screen  = Screen::BROWSER;
    bool   running = true;
    bool   subs_on = true;

    // ── Browser ───────────────────────────────────────────────────────────────
    std::string           cur_dir = VIDEOS_DIR;
    std::vector<fs::path> entries;
    int sel=0, scroll=0; // sel=-1 is YouTube row

    // ── Search ────────────────────────────────────────────────────────────────
    std::string query;
    int kb_row=1, kb_col=0;
    bool kb_shift=false, kb_sym=false, kb_ctrl=false;
    std::string yt_status;
    std::atomic<bool>     yt_searching{false};
    std::vector<YTResult> yt_results;
    int yt_sel=0;

    // ── Quality + async stream open ───────────────────────────────────────────
    int  quality=2; // default 480p
    std::string pending_yt_id;     // YouTube video ID queued for streaming
    std::string probe_url;         // URL being probed (set by bg thread)
    std::atomic<bool> resolving{false}; // yt-dlp running
    std::string loading_msg;

    // ── OSD ───────────────────────────────────────────────────────────────────
    bool   osd_vis = true;
    Uint32 osd_hide_t = 0;

    // ── Input ─────────────────────────────────────────────────────────────────
    Uint32 last_input = 0;
    int joyY=0; float joyTimer=0.f;

    void showOSD(int ms=4000) { osd_vis=true; osd_hide_t=SDL_GetTicks()+ms; }
    bool cooldown(int ms=180) {
        Uint32 now=SDL_GetTicks();
        if (now-last_input<(Uint32)ms) return false;
        last_input=now; return true;
    }
    void scanDir() {
        entries.clear();
        try {
            for (auto& e:fs::directory_iterator(cur_dir)) {
                if (fs::is_directory(e))         entries.push_back(e.path());
                else if (is_video(e.path()))     entries.push_back(e.path());
            }
        } catch (...) {}
        std::sort(entries.begin(),entries.end(),[](const fs::path& a,const fs::path& b){
            bool ad=fs::is_directory(a),bd=fs::is_directory(b);
            if (ad!=bd) return ad>bd;
            return a.filename()<b.filename();
        });
        sel=0; scroll=0;
    }
};

// ─── Keyboard helper ──────────────────────────────────────────────────────────
// Map a key string to the character(s) it should type in the search field.
// Returns "" for no-op keys handled externally (Esc, Enter, Shift, ?123, etc.)
static std::string kb_char(const App& app, const std::string& k) {
    if (k=="Space")  return " ";
    if (k=="Tab")    return " ";   // treat Tab as space in search
    if (k=="Ctrl")   return "";
    if (k=="Esc"||k=="Enter"||k=="Bksp"||k=="Shift"||k=="?123"||k=="ABC") return "";
    if (k=="//"||k==">/") return "/";
    if (k.size()==1) {
        char c=k[0];
        if (app.kb_shift&&islower(c)) c=(char)toupper(c);
        return std::string(1,c);
    }
    return k; // multi-char symbols
}

// ─── Keyboard renderer (identical style to terminal.cpp) ─────────────────────
static void draw_keyboard(App& app, int kb_y_top) {
    // Background + border
    fillR(app.ren, 0, kb_y_top, W, H-kb_y_top, {20,20,25,250});
    outR(app.ren, 0, kb_y_top, W, H-kb_y_top, T_CYN, 2);

    const auto& lay = app.kb_sym ? SYM_LAYOUT : KB_LAYOUT;
    int kw = W/12, kh = (H-kb_y_top-10)/5;

    for (int row=0; row<5; row++) for (int col=0; col<12; col++) {
        std::string k = lay[row][col];
        // Apply shift to single lowercase letters
        if (app.kb_shift && k.size()==1 && islower(k[0])) k[0]=(char)toupper(k[0]);

        int x = col*kw + 2;
        int y = kb_y_top + 4 + row*kh;
        int w = kw-4, h = kh-4;

        bool isSel   = (row==app.kb_row && col==app.kb_col);
        bool isToggled = (k=="Shift"&&app.kb_shift)||(k=="Ctrl"&&app.kb_ctrl)||
                         (k=="?123"&&app.kb_sym)||(k=="ABC"&&!app.kb_sym);

        if      (isSel)     fillR(app.ren, x, y, w, h, T_SEL);
        else if (isToggled) fillR(app.ren, x, y, w, h, {80,80,90,200});

        outR(app.ren, x, y, w, h, {80,80,80,100}, 1);

        // Font size: big for single chars, medium for 2-3 chars, small for longer
        TTF_Font* kf;
        if (k=="?123"||k=="ABC")     kf=app.fntSm;
        else if (k.size()>1)         kf=app.fntSm;
        else                         kf=app.fntBig;

        SDL_Color tc = isSel ? SDL_Color{15,15,20,255} : T_FG;
        // Accent special keys
        if (!isSel) {
            if (k=="Enter")  tc=T_CYN;
            if (k=="Bksp")   tc=T_PNK;
            if (k=="Esc")    tc=T_PNK;
            if (k=="Shift"&&app.kb_shift) tc=T_YEL;
        }
        // Visible label for "//" and ">/"
        std::string label = k;
        if (k=="//") label="/";
        if (k==">/") label="/";

        txC(app.ren, kf, label, tc, x+w/2, y+h/2);
    }

    // Bottom hint
    txC(app.ren, app.fntSm,
        "[A]Type [B]Back [X]Del [Y]Shift [L2]?123 [STA]Search",
        {140,145,160,220}, W/2, H-8);
}

// ─── Subtitle renderer ────────────────────────────────────────────────────────
static void draw_subs(App& app, const std::string& text, int y_bot) {
    if (text.empty()) return;
    std::istringstream ss(text); std::string line;
    std::vector<std::string> lines;
    while (std::getline(ss,line)) if (!line.empty()) lines.push_back(line);
    int lineH=24, y=y_bot-(int)lines.size()*lineH;
    for (auto& l:lines) {
        txC(app.ren,app.fntSm,l,{0,0,0,220},W/2+1,y+1);
        txC(app.ren,app.fntSm,l,{255,255,255,245},W/2,y);
        y+=lineH;
    }
}

// ─── Stats overlay (top 60px) ────────────────────────────────────────────────
static void draw_stats(App& app) {
    const StreamInfo& inf=app.player.info();
    fillR(app.ren,0,0,W,60,{0,0,0,200});
    // Accent line
    fillR(app.ren,0,0,W,2,T_CYN);

    // Line 1: title
    txL(app.ren,app.fntMed,truncate(inf.title,52),T_FG,8,4);

    // Line 2: codecs + bitrate + source
    std::ostringstream d;
    if (!inf.video_codec.empty()) {
        d<<inf.video_codec;
        if (inf.width) d<<" "<<inf.width<<"x"<<inf.height;
        if (inf.fps>0) d<<" "<<(int)(inf.fps+0.5)<<"fps";
        if (inf.hw_decode) d<<"[HW]";
        d<<" | ";
    }
    if (!inf.audio_codec.empty())
        d<<inf.audio_codec<<" "<<inf.audio_hz/1000<<"kHz | ";
    d<<fmt_bitrate(inf.bitrate)<<" | "<<inf.container<<" | "<<source_label(inf.source);
    if (inf.sub_count>0) d<<" | SUB:"<<(app.subs_on?"ON":"OFF");
    txL(app.ren,app.fntSm,truncate(d.str(),74),{180,185,200,220},8,32);
}

// ─── OSD bottom bar ───────────────────────────────────────────────────────────
static void draw_osd(App& app) {
    double pos=app.player.position(), dur=app.player.duration();
    fillR(app.ren,0,H-80,W,80,{0,0,0,200});
    fillR(app.ren,0,H-80,W,2,T_CYN);

    const int bx=44,by=H-58,bw=W-88,bh=6;
    fillR(app.ren,bx,by,bw,bh,{60,65,80,255});
    if (dur>0) {
        int fill=(int)((double)bw*std::clamp(pos/dur,0.0,1.0));
        fillR(app.ren,bx,by,fill,bh,{20,190,255,255});
        fillCircle(app.ren,bx+fill,by+bh/2,8,{255,255,255,220});
    }
    txL(app.ren,app.fntMed,fmt_time(pos)+" / "+fmt_time(dur),T_FG,bx,by+10);
    std::string vs="VOL "+std::to_string((int)(app.player.volume()*100+0.5f))+"%";
    txL(app.ren,app.fntMed,vs,{200,205,215,255},W-100,by+10);
    if (app.player.isPaused()) {
        fillR(app.ren,W/2-18,H/2-24,11,42,{255,255,80,190});
        fillR(app.ren,W/2+ 7,H/2-24,11,42,{255,255,80,190});
    }
    txC(app.ren,app.fntSm,"[A]Pause [L1/R1]+-10s [DL/DR]+-60s [L2/R2]Vol [Y]Subs [B]Back",
        {140,145,162,200},W/2,H-10);
}

// ─── File browser ─────────────────────────────────────────────────────────────
static const int ROW_H=46, LIST_Y0=130, VISIBLE=12;

static void draw_browser(App& app) {
    fillR(app.ren,0,0,W,H,T_BG);
    fillR(app.ren,0,0,W,50,{25,27,38,255});
    fillR(app.ren,0,48,W,2,T_CYN);
    txC(app.ren,app.fntMed,"Video Player",T_FG,W/2,25);
    txC(app.ren,app.fntSm,truncate(app.cur_dir,52),{120,130,155,255},W/2,64);

    // YouTube row
    bool ytSel=(app.sel==-1);
    fillR(app.ren,8,78,W-16,42,ytSel?SDL_Color{30,50,80,255}:SDL_Color{30,32,44,255});
    outR(app.ren,8,78,W-16,42,ytSel?T_CYN:SDL_Color{60,65,80,150},ytSel?2:1);
    txL(app.ren,app.fntMed," >> YouTube Search",
        ytSel?T_CYN:SDL_Color{255,85,85,255},16,88);

    SDL_SetRenderDrawColor(app.ren,60,65,80,255);
    SDL_RenderDrawLine(app.ren,10,LIST_Y0-2,W-10,LIST_Y0-2);

    for (int i=0;i<VISIBLE;i++) {
        int idx=app.scroll+i;
        if (idx>=(int)app.entries.size()) break;
        bool isSel=(idx==app.sel);
        int ry=LIST_Y0+i*ROW_H;
        if (isSel) fillR(app.ren,6,ry+1,W-12,ROW_H-2,{44,47,64,255});
        auto& p=app.entries[idx];
        bool isDir=fs::is_directory(p);
        std::string label = (isDir?  "[D] " : "    ") + p.filename().string();
        label=truncate(label,52);
        SDL_Color col=isSel?T_CYN:isDir?T_YEL:T_FG;
        txL(app.ren,app.fntMed,label,col,16,ry+ROW_H/2-10);
        if (isSel) outR(app.ren,6,ry+1,W-12,ROW_H-2,T_SEL,1);
    }
    int total=(int)app.entries.size();
    if (total>VISIBLE) {
        int sbh=VISIBLE*ROW_H*VISIBLE/total;
        int sby=LIST_Y0+app.scroll*VISIBLE*ROW_H/total;
        fillR(app.ren,W-6,sby,5,sbh,{80,100,130,180});
    }
    if (app.entries.empty())
        txC(app.ren,app.fntMed,"No videos. Copy .mp4/.mkv to /roms/videos/",{80,85,100,255},W/2,H/2);
    txC(app.ren,app.fntSm,"[A]Open/Enter  [B]Up dir  [X]Refresh  [DU/DD]Navigate",
        {90,98,120,255},W/2,H-14);
}

// ─── YouTube search screen ────────────────────────────────────────────────────
static const int KB_TOP = 380; // keyboard starts at y=380

static void draw_yt_search(App& app) {
    fillR(app.ren,0,0,W,H,T_BG);
    fillR(app.ren,0,0,W,50,{20,8,8,255});
    fillR(app.ren,0,48,W,2,T_PNK);
    txC(app.ren,app.fntMed,"YouTube Search",T_PNK,W/2,25);

    // Search field
    fillR(app.ren,10,58,W-20,40,{25,27,38,255});
    outR(app.ren,10,58,W-20,40,T_CYN,2);
    std::string cursor=((SDL_GetTicks()/500)%2)?"_":" ";
    txL(app.ren,app.fntMed,"> "+app.query+cursor,T_FG,18,66);

    // Status / hint area
    if (app.yt_searching.load()) {
        int dots=(SDL_GetTicks()/350)%5;
        txC(app.ren,app.fntMed,"Searching"+std::string(dots,'.'),T_CYN,W/2,120);
    } else if (!app.yt_status.empty()) {
        txC(app.ren,app.fntSm,app.yt_status,T_YEL,W/2,120);
    } else {
        txC(app.ren,app.fntSm,"Type query, then press Enter or [STA]",{120,125,145,200},W/2,120);
    }

    // Recent history hint (just UI chrome)
    SDL_SetRenderDrawColor(app.ren,60,65,80,120);
    SDL_RenderDrawLine(app.ren,20,140,W-20,140);
    txL(app.ren,app.fntSm," Popular / recent (press Enter to search):",{100,108,128,200},20,148);

    draw_keyboard(app, KB_TOP);
}

// ─── YouTube results screen ───────────────────────────────────────────────────
static const int RES_ROW=56, RES_Y0=68;

static void draw_yt_results(App& app) {
    fillR(app.ren,0,0,W,H,T_BG);
    fillR(app.ren,0,0,W,50,{20,8,8,255});
    fillR(app.ren,0,48,W,2,T_PNK);
    txC(app.ren,app.fntMed,"Results: "+truncate(app.query,30),T_PNK,W/2,25);

    if (app.yt_results.empty()) {
        txC(app.ren,app.fntMed,"No results found.",{140,145,160,255},W/2,H/2);
    } else {
        int show=std::min((int)app.yt_results.size(), (H-RES_Y0-24)/RES_ROW);
        for (int i=0;i<show;i++) {
            bool isSel=(i==app.yt_sel);
            int ry=RES_Y0+i*RES_ROW;
            if (isSel) fillR(app.ren,6,ry,W-12,RES_ROW-4,{44,47,64,255});
            auto& r=app.yt_results[i];
            txL(app.ren,app.fntMed,truncate(r.title,46),isSel?T_CYN:T_FG,16,ry+4);
            // ASCII: use " - " instead of middle dot
            txL(app.ren,app.fntSm,truncate(r.uploader,28)+" - "+r.dur_str,
                {140,148,165,220},20,ry+30);
            if (isSel) outR(app.ren,6,ry,W-12,RES_ROW-4,T_SEL,1);
        }
        int total=(int)app.yt_results.size();
        if (total>show) {
            int sbh=show*RES_ROW*show/total;
            int sby=RES_Y0+app.yt_sel*RES_ROW*show/total;
            fillR(app.ren,W-6,sby,5,sbh,{80,100,130,180});
        }
    }
    txC(app.ren,app.fntSm,"[A]Stream  [B]New search  [DU/DD]Navigate",{90,98,120,255},W/2,H-14);
}

// ─── Quality selector ─────────────────────────────────────────────────────────
static void draw_quality(App& app) {
    fillR(app.ren,0,0,W,H,T_BG);
    fillR(app.ren,0,0,W,50,{20,24,36,255});
    fillR(app.ren,0,48,W,2,T_CYN);
    txC(app.ren,app.fntMed,"Select Stream Quality",T_FG,W/2,25);
    txC(app.ren,app.fntSm,"Lower = faster start, less CPU. 480p recommended for smooth play.",
        {140,148,165,255},W/2,66);
    SDL_SetRenderDrawColor(app.ren,60,65,80,255);
    SDL_RenderDrawLine(app.ren,60,82,W-60,82);

    int item_h=(H-100)/N_QUALITY;
    for (int i=0;i<N_QUALITY;i++) {
        bool sel=(i==app.quality);
        int y=90+i*item_h;
        fillR(app.ren,80,y,W-160,item_h-6,sel?SDL_Color{44,47,80,255}:SDL_Color{28,30,42,255});
        outR(app.ren,80,y,W-160,item_h-6,sel?T_CYN:SDL_Color{55,60,80,150},sel?2:1);
        if (sel) {
            // Left tick
            fillR(app.ren,88,y+item_h/2-6,12,12,T_CYN);
        }
        txC(app.ren,app.fntMed,QUALITY_LABELS[i],sel?T_CYN:T_FG,W/2,y+item_h/2-3);
    }

    // Show resolving status if applicable
    if (app.resolving.load()) {
        int dots=(SDL_GetTicks()/350)%5;
        txC(app.ren,app.fntSm,"Resolving stream URL"+std::string(dots,'.'),T_YEL,W/2,H-32);
    } else {
        txC(app.ren,app.fntSm,"[A]Confirm  [B]Back  [DU/DD]Select",{90,98,120,255},W/2,H-14);
    }
}

// ─── Loading screen ───────────────────────────────────────────────────────────
static void draw_loading(App& app) {
    fillR(app.ren,0,0,W,H,T_BG);
    fillR(app.ren,0,0,W,50,{20,24,36,255});
    fillR(app.ren,0,48,W,2,T_CYN);
    txC(app.ren,app.fntMed,"Opening Stream",T_FG,W/2,25);

    // Spinner
    int frame=(SDL_GetTicks()/80)%8;
    const char* spinner[8]={"  |  ","  /  ","  -  ","  \\  ","  |  ","  /  ","  -  ","  \\ "};
    txC(app.ren,app.fntBig,spinner[frame],T_CYN,W/2,280);

    const StreamInfo& inf=app.player.info();
    if (!inf.title.empty())
        txC(app.ren,app.fntMed,truncate(inf.title,44),T_FG,W/2,360);
    else if (!app.loading_msg.empty())
        txC(app.ren,app.fntSm,app.loading_msg,T_YEL,W/2,360);

    txC(app.ren,app.fntSm,"Buffering... please wait",{120,128,148,200},W/2,420);
    txC(app.ren,app.fntSm,"[B] Cancel",{90,98,120,255},W/2,H-30);
}

// ─── Playback screen ─────────────────────────────────────────────────────────
static void draw_playing(App& app) {
    app.player.render(app.ren,{0,0,W,H});
    if (app.subs_on) {
        int sub_y=app.osd_vis ? H-82 : H-20;
        draw_subs(app,app.player.currentSub(app.player.position()),sub_y);
    }
    if (app.osd_vis) {
        draw_stats(app);
        draw_osd(app);
    }
}

// ─── Trigger YouTube stream open ─────────────────────────────────────────────
static void launch_stream(App& app) {
    if (app.yt_sel>=(int)app.yt_results.size()) return;
    app.pending_yt_id=app.yt_results[app.yt_sel].id;
    app.loading_msg="";
    app.screen=Screen::QUALITY_SEL;
}

static void start_probe(App& app) {
    // Called from main thread after quality confirmed.
    // Step 1: yt-dlp URL resolution on bg thread.
    std::string yt_id=app.pending_yt_id;
    std::string quality=QUALITY_FMTS[app.quality];
    app.resolving=true;
    app.probe_url="";
    app.screen=Screen::QUALITY_SEL; // keep on quality screen while resolving

    std::thread([&app, yt_id, quality](){
        std::string url="https://www.youtube.com/watch?v="+yt_id;
        std::string stream=ytdlp_get_url(url,quality);
        if (stream.empty()) {
            app.loading_msg="Failed to resolve stream URL";
            app.resolving=false;
            return;
        }
        // Step 2: probe the stream URL on bg thread (avformat_open_input etc.)
        app.probe_url=stream; // signal main thread to call probe()
        app.resolving=false;
    }).detach();
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main() {
    SDL_Window*   win; SDL_Renderer* ren; SDL_Joystick* joy;
    if (!InitArkOS(&win,&ren,&joy)) return 1;

    App app;
    app.win=win; app.ren=ren; app.joy=joy;

    // Match terminal.cpp font sizes
    app.fntBig = TTF_OpenFont(FONT_PATH,34);  // single KB chars
    app.fntMed = TTF_OpenFont(FONT_PATH,20);  // UI labels + 2-char KB keys
    app.fntSm  = TTF_OpenFont(FONT_PATH,16);  // hints + long KB keys
    if (!app.fntBig||!app.fntMed||!app.fntSm) return 1;

    fs::create_directories(VIDEOS_DIR);
    app.scanDir();

    Uint32 last_tick=SDL_GetTicks();

    while (app.running) {
        Uint32 now=SDL_GetTicks();
        float  dt=(now-last_tick)/1000.f; last_tick=now;
        app.joyTimer+=dt;

        // ── Async probe pickup ─────────────────────────────────────────────────
        // Main thread: when probe_url is ready, call probe() on bg then attach() on main.
        if (!app.probe_url.empty() && !app.resolving.load()) {
            std::string url=app.probe_url;
            app.probe_url="";
            app.loading_msg="Opening stream...";
            app.screen=Screen::LOADING;

            // probe() is network-blocking — run on bg thread
            std::thread([&app, url](){
                app.player.close();
                if (!app.player.probe(url)) {
                    app.loading_msg="Stream open failed";
                    app.screen=Screen::YT_RESULTS;
                }
                // probe done — main loop picks up player.isProbed()
            }).detach();
        }
        // When probe() finishes, attach() on main thread (needs SDL renderer)
        if (app.screen==Screen::LOADING && app.player.isProbed()) {
            if (app.player.probeFailed()) {
                app.loading_msg="Failed to decode stream";
                app.screen=Screen::YT_RESULTS;
            } else {
                app.player.attach(ren);
                app.screen=Screen::PLAYING;
                app.showOSD();
            }
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type==SDL_QUIT) { app.running=false; break; }
            if (ev.type==SDL_JOYAXISMOTION && ev.jaxis.axis==1) app.joyY=ev.jaxis.value;

            if (ev.type==SDL_JOYBUTTONDOWN) {
                int b=ev.jbutton.button;

                // ── Playing ───────────────────────────────────────────────────
                if (app.screen==Screen::PLAYING) {
                    app.showOSD();
                    if      (b==LB_A)           app.player.togglePause();
                    else if (b==LB_B||b==LB_SEL){ app.player.close(); app.screen=Screen::BROWSER; }
                    else if (b==LB_L1)           app.player.seek(-10.0);
                    else if (b==LB_R1)           app.player.seek(+10.0);
                    else if (b==LB_DL)           app.player.seek(-60.0);
                    else if (b==LB_DR)           app.player.seek(+60.0);
                    else if (b==LB_L2)           app.player.addVolume(-0.05f);
                    else if (b==LB_R2)           app.player.addVolume(+0.05f);
                    else if (b==LB_Y)            app.subs_on=!app.subs_on;
                }

                // ── Loading ───────────────────────────────────────────────────
                else if (app.screen==Screen::LOADING) {
                    if (b==LB_B) { app.player.close(); app.screen=Screen::YT_RESULTS; }
                }

                // ── Browser ───────────────────────────────────────────────────
                else if (app.screen==Screen::BROWSER) {
                    if (!app.cooldown()) break;
                    int total=(int)app.entries.size();
                    if      (b==LB_DU) { app.sel--; if(app.sel<-1) app.sel=total-1; if(app.sel>=0&&app.sel<app.scroll) app.scroll=app.sel; }
                    else if (b==LB_DD) { app.sel++; if(app.sel>=total) app.sel=-1; if(app.sel>=app.scroll+VISIBLE) app.scroll=app.sel-VISIBLE+1; }
                    else if (b==LB_A) {
                        if (app.sel==-1) { app.screen=Screen::YT_SEARCH; app.query=""; app.yt_status=""; app.yt_results.clear(); }
                        else if (!app.entries.empty()) {
                            auto& p=app.entries[app.sel];
                            if (fs::is_directory(p)) { app.cur_dir=p.string(); app.scanDir(); }
                            else if (app.player.open(p.string(),ren)) { app.screen=Screen::PLAYING; app.showOSD(); }
                        }
                    }
                    else if (b==LB_B) { fs::path par=fs::path(app.cur_dir).parent_path(); if(!par.empty()&&par.string()!=app.cur_dir){app.cur_dir=par.string();app.scanDir();} }
                    else if (b==LB_X) app.scanDir();
                }

                // ── Search keyboard ───────────────────────────────────────────
                else if (app.screen==Screen::YT_SEARCH) {
                    if (!app.cooldown(110)) break;
                    const auto& lay=app.kb_sym?SYM_LAYOUT:KB_LAYOUT;
                    const std::string& k=lay[app.kb_row][app.kb_col];

                    if      (b==LB_B)   { app.screen=Screen::BROWSER; }
                    else if (b==LB_X)   { if(!app.query.empty()) app.query.pop_back(); }
                    else if (b==LB_Y)   { app.kb_shift=!app.kb_shift; }
                    else if (b==LB_L2)  { app.kb_sym=!app.kb_sym; }
                    else if (b==LB_DU)  { app.kb_row=(app.kb_row+4)%5; }
                    else if (b==LB_DD)  { app.kb_row=(app.kb_row+1)%5; }
                    else if (b==LB_DL||b==LB_L1) { app.kb_col=(app.kb_col+11)%12; }
                    else if (b==LB_DR||b==LB_R1) { app.kb_col=(app.kb_col+1)%12; }
                    else if (b==LB_A || b==LB_STA) {
                        bool do_srch = (b==LB_STA);
                        if (b==LB_A) {
                            if      (k=="Esc")    { app.screen=Screen::BROWSER; }
                            else if (k=="Bksp")   { if(!app.query.empty()) app.query.pop_back(); }
                            else if (k=="Shift")  { app.kb_shift=!app.kb_shift; }
                            else if (k=="?123")   { app.kb_sym=true; }
                            else if (k=="ABC")    { app.kb_sym=false; }
                            else if (k=="Ctrl")   { app.kb_ctrl=!app.kb_ctrl; }
                            else if (k=="Enter")  { do_srch=true; }
                            else {
                                std::string ch=kb_char(app,k);
                                if (!ch.empty()) app.query+=ch;
                            }
                        }
                        if (do_srch && !app.query.empty() && !app.yt_searching) {
                            app.yt_searching=true; app.yt_results.clear(); app.yt_status="";
                            std::string q=app.query;
                            std::thread([&app,q](){
                                auto res=yt_search(q,12);
                                app.yt_results=res;
                                app.yt_status=res.empty()?"No results - try different query":"";
                                app.yt_sel=0;
                                app.yt_searching=false;
                                if (!res.empty()) app.screen=Screen::YT_RESULTS;
                            }).detach();
                        }
                    }
                }

                // ── Results ───────────────────────────────────────────────────
                else if (app.screen==Screen::YT_RESULTS) {
                    if (!app.cooldown()) break;
                    int total=(int)app.yt_results.size();
                    if      (b==LB_DU) { app.yt_sel=std::max(app.yt_sel-1,0); }
                    else if (b==LB_DD) { app.yt_sel=std::min(app.yt_sel+1,total-1); }
                    else if (b==LB_A)  { launch_stream(app); }
                    else if (b==LB_B)  { app.screen=Screen::YT_SEARCH; }
                }

                // ── Quality ───────────────────────────────────────────────────
                else if (app.screen==Screen::QUALITY_SEL) {
                    if (app.resolving.load()) break; // locked while resolving
                    if (!app.cooldown()) break;
                    if      (b==LB_DU) { app.quality=std::max(app.quality-1,0); }
                    else if (b==LB_DD) { app.quality=std::min(app.quality+1,N_QUALITY-1); }
                    else if (b==LB_A)  { start_probe(app); }
                    else if (b==LB_B)  { app.screen=Screen::YT_RESULTS; }
                }
            }

            if (ev.type==SDL_JOYHATMOTION) {
                bool nav=(app.screen==Screen::BROWSER||app.screen==Screen::YT_RESULTS);
                if (nav&&app.cooldown()) {
                    if      (ev.jhat.value==1) { app.sel--; if(app.sel<-1) app.sel=(int)app.entries.size()-1; if(app.sel>=0&&app.sel<app.scroll) app.scroll=app.sel; }
                    else if (ev.jhat.value==4) { app.sel++; if(app.sel>=(int)app.entries.size()) app.sel=-1; if(app.sel>=app.scroll+VISIBLE) app.scroll=app.sel-VISIBLE+1; }
                }
            }
        }

        // ── Analog stick navigation ───────────────────────────────────────────
        if (app.joyTimer>0.13f && std::abs(app.joyY)>13000) {
            app.joyTimer=0.f;
            if (app.screen==Screen::BROWSER) {
                int total=(int)app.entries.size();
                if (app.joyY<-13000) { app.sel--; if(app.sel<-1) app.sel=total-1; if(app.sel>=0&&app.sel<app.scroll) app.scroll=app.sel; }
                else { app.sel++; if(app.sel>=total) app.sel=-1; if(app.sel>=app.scroll+VISIBLE) app.scroll=app.sel-VISIBLE+1; }
            } else if (app.screen==Screen::YT_RESULTS) {
                int total=(int)app.yt_results.size();
                if (app.joyY<-13000) app.yt_sel=std::max(app.yt_sel-1,0);
                else app.yt_sel=std::min(app.yt_sel+1,total-1);
            } else if (app.screen==Screen::YT_SEARCH) {
                if (app.joyY<-13000) app.kb_row=(app.kb_row+4)%5;
                else app.kb_row=(app.kb_row+1)%5;
            }
        }
        if (std::abs(app.joyY)<5000) app.joyTimer=0.13f;

        // ── OSD / EOF ─────────────────────────────────────────────────────────
        if (app.screen==Screen::PLAYING) {
            if (app.osd_vis&&SDL_GetTicks()>app.osd_hide_t) app.osd_vis=false;
            if (app.player.isEOF()&&!app.player.isPaused()) {
                SDL_Delay(400); app.player.close(); app.screen=Screen::BROWSER;
            }
        }

        // ── Render ────────────────────────────────────────────────────────────
        SDL_SetRenderDrawColor(ren,T_BG.r,T_BG.g,T_BG.b,255);
        SDL_RenderClear(ren);
        switch (app.screen) {
        case Screen::BROWSER:     draw_browser(app);    break;
        case Screen::YT_SEARCH:   draw_yt_search(app);  break;
        case Screen::YT_RESULTS:  draw_yt_results(app); break;
        case Screen::QUALITY_SEL: draw_quality(app);    break;
        case Screen::LOADING:     draw_loading(app);    break;
        case Screen::PLAYING:     draw_playing(app);    break;
        }
        SDL_RenderPresent(ren);
        SDL_Delay(1000/FPS);
    }

    app.player.close();
    TTF_CloseFont(app.fntBig); TTF_CloseFont(app.fntMed); TTF_CloseFont(app.fntSm);
    CleanupArkOS(win,ren,joy);
    return 0;
}
