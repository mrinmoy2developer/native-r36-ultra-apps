#include "ark_engine.hpp"
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include <string>
#include <cstring>
#include <chrono>
#include <thread>
#include <atomic>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>

// ══════════════════════════════════════════════════════════════════════════════
// §1  LAYOUT, PIECE ENCODING, GLYPHS
// ══════════════════════════════════════════════════════════════════════════════
static const int SQ = 70;            
static const int BX = 58;            
static const int BY = 46;            

static const uint8_t wP=1,wN=2,wB=3,wR=4,wQ=5,wK=6;
static const uint8_t bP=9,bN=10,bB=11,bR=12,bQ=13,bK=14;
#define PT(p)      ((int)((p)&7))
#define PW(p)      ((p)&&!((p)&8))
#define SAME(a,b)  ((a)&&(b)&&(((a)&8)==((b)&8)))

static const char* GU[15]={
    "",
    "\xe2\x99\x99","\xe2\x99\x98","\xe2\x99\x97",
    "\xe2\x99\x96","\xe2\x99\x95","\xe2\x99\x94",   
    "","",                                            
    "\xe2\x99\x9f","\xe2\x99\x9e","\xe2\x99\x9d",
    "\xe2\x99\x9c","\xe2\x99\x9b","\xe2\x99\x9a"    
};

// ══════════════════════════════════════════════════════════════════════════════
// §2  BOARD THEMES  
// ══════════════════════════════════════════════════════════════════════════════
struct Theme {
    SDL_Color light, dark, coord;       
    SDL_Color from_hl, to_hl;           
    SDL_Color sel_hl;                   
    SDL_Color legal_dot;                
    SDL_Color check_hl;                 
    const char* name;
};

static const Theme TH[] = {
    {{240,217,181,255},{181,136, 99,255},{100, 70, 50,255},
     {205,210,106,200},{170,162, 58,200},{130,151,105,210},
     {100,111, 64,210},{220, 50, 50,160},"Classic Brown"},
    {{222,227,230,255},{140,162,173,255},{ 50, 80,100,255},
     {100,200,240,200},{ 60,160,210,200},{ 40,180,220,200},
     { 50,150,190,200},{220, 60, 60,160},"Slate Ocean"},
    {{236,236,208,255},{119,154, 88,255},{ 40, 70, 40,255},
     {205,211,144,200},{170,162, 70,200},{140,180,100,200},
     { 70,140, 70,200},{220, 50, 50,160},"Dark Forest"},
    {{244,234,248,255},{154,119,181,255},{ 60, 40, 80,255},
     {220,180,255,200},{190,150,240,200},{200,160,255,200},
     {160,120,210,200},{220, 60, 80,160},"Amethyst"},
    {{248,228,200,255},{200,100,100,255},{110, 50, 50,255},
     {255,210,120,200},{240,170, 80,200},{255,200,100,200},
     {200,140, 80,200},{ 80, 60,220,160},"Coral Reef"},
    {{210,220,240,255},{ 90,110,150,255},{ 30, 50, 80,255},
     {140,200,255,200},{100,170,240,200},{120,180,240,200},
     { 80,150,220,200},{220, 70, 50,160},"Deep Marine"},
    {{200,200,210,255},{ 70, 75, 90,255},{180,185,200,255},
     {100,255,180,200},{ 60,210,140,200},{100,240,170,200},
     { 50,200,120,200},{255, 70, 70,160},"Obsidian"},
    {{252,228,230,255},{188,118,128,255},{100, 50, 55,255},
     {255,200,190,200},{240,160,160,200},{255,180,180,200},
     {220,140,145,200},{ 60, 80,220,160},"Rose Gold"},
};
static const int NTH = 8;

// ══════════════════════════════════════════════════════════════════════════════
// §3  CHESS MOVE + BOARD
// ══════════════════════════════════════════════════════════════════════════════
struct Mv { uint8_t fr,to,pc,cp,pr; bool ep,ca; };
static const Mv INVALID_MV = {255,255,0,0,0,false,false};
inline bool mv_valid(const Mv&m){ return m.fr!=255; }

struct Board {
    uint8_t sq[64]={};
    bool wtm=true, cr[4]={1,1,1,1}; 
    int  ep=-1, hm=0, fm=1;

    void reset(){
        memset(sq,0,64);
        static const uint8_t B[]={wR,wN,wB,wQ,wK,wB,wN,wR};
        for(int f=0;f<8;f++){
            sq[f]=B[f]; sq[8+f]=wP;
            sq[48+f]=bP; sq[56+f]=(uint8_t)(B[f]^8);
        }
        wtm=true; ep=-1; hm=0; fm=1;
        cr[0]=cr[1]=cr[2]=cr[3]=true;
    }

    bool atk(int s, bool byw) const {
        int R=s/8, F=s%8;
        uint8_t eP=byw?wP:bP, eN=byw?wN:bN, eB=byw?wB:bB,
                eR=byw?wR:bR, eQ=byw?wQ:bQ, eK=byw?wK:bK;
        int pd = byw?-1:1;
        for(int df:{-1,1}){int r=R+pd,f=F+df;if((unsigned)r<8u&&(unsigned)f<8u&&sq[r*8+f]==eP)return true;}
        static const int KD[8][2]={{2,1},{2,-1},{-2,1},{-2,-1},{1,2},{1,-2},{-1,2},{-1,-2}};
        for(auto&k:KD){int r=R+k[0],f=F+k[1];if((unsigned)r<8u&&(unsigned)f<8u&&sq[r*8+f]==eN)return true;}
        for(int dr:{1,-1})for(int df:{1,-1}){int r=R+dr,f=F+df;while((unsigned)r<8u&&(unsigned)f<8u){uint8_t p=sq[r*8+f];if(p){if(p==eB||p==eQ)return true;break;}r+=dr;f+=df;}}
        for(int dr:{1,-1}){int r=R+dr;while((unsigned)r<8u){uint8_t p=sq[r*8+F];if(p){if(p==eR||p==eQ)return true;break;}r+=dr;}}
        for(int df:{1,-1}){int f=F+df;while((unsigned)f<8u){uint8_t p=sq[R*8+f];if(p){if(p==eR||p==eQ)return true;break;}f+=df;}}
        for(int dr=-1;dr<=1;dr++)for(int df=-1;df<=1;df++){if(!dr&&!df)continue;int r=R+dr,f=F+df;if((unsigned)r<8u&&(unsigned)f<8u&&sq[r*8+f]==eK)return true;}
        return false;
    }

    bool inchk(bool w) const {
        uint8_t K=w?wK:bK;
        for(int s=0;s<64;s++) if(sq[s]==K) return atk(s,!w);
        return false;
    }

    void gpawn(int s, std::vector<Mv>&ms) const {
        uint8_t p=sq[s]; bool w=PW(p);
        int r=s/8, f=s%8, dr=w?1:-1, sr=w?1:6, pr=w?7:0;
        auto add=[&](int to,uint8_t cp,bool isep){
            if(to/8==pr)
                for(uint8_t pp:{w?wQ:bQ,w?wR:bR,w?wB:bB,w?wN:bN})
                    ms.push_back({(uint8_t)s,(uint8_t)to,p,cp,pp,isep,false});
            else ms.push_back({(uint8_t)s,(uint8_t)to,p,cp,0,isep,false});
        };
        int t1=s+dr*8;
        if((unsigned)t1<64u&&!sq[t1]){
            add(t1,0,false);
            if(r==sr&&!sq[s+dr*16]) ms.push_back({(uint8_t)s,(uint8_t)(s+dr*16),p,0,0,false,false});
        }
        for(int df:{-1,1}){
            int nf=f+df; if((unsigned)nf>7u)continue;
            int to=(r+dr)*8+nf;
            if((unsigned)to<64u){
                if(sq[to]&&PW(sq[to])!=w) add(to,sq[to],false);
                else if(to==ep)            add(to,w?bP:wP,true);
            }
        }
    }

    void gknig(int s, std::vector<Mv>&ms) const {
        static const int KD[8][2]={{2,1},{2,-1},{-2,1},{-2,-1},{1,2},{1,-2},{-1,2},{-1,-2}};
        uint8_t p=sq[s]; int r=s/8,f=s%8;
        for(auto&k:KD){int nr=r+k[0],nf=f+k[1];if((unsigned)nr<8u&&(unsigned)nf<8u){int to=nr*8+nf;if(!SAME(p,sq[to]))ms.push_back({(uint8_t)s,(uint8_t)to,p,sq[to],0,false,false});}}
    }

    void gslide(int s, int dr, int df, std::vector<Mv>&ms) const {
        uint8_t p=sq[s]; int rr=s/8+dr, ff=s%8+df;
        while((unsigned)rr<8u&&(unsigned)ff<8u){
            int to=rr*8+ff;
            if(!sq[to]){ ms.push_back({(uint8_t)s,(uint8_t)to,p,0,0,false,false}); rr+=dr; ff+=df; }
            else{ if(!SAME(p,sq[to])) ms.push_back({(uint8_t)s,(uint8_t)to,p,sq[to],0,false,false}); break; }
        }
    }

    void gking(int s, std::vector<Mv>&ms) const {
        uint8_t p=sq[s]; bool w=PW(p); int r=s/8,f=s%8;
        for(int dr=-1;dr<=1;dr++) for(int df=-1;df<=1;df++){
            if(!dr&&!df) continue;
            int nr=r+dr,nf=f+df;
            if((unsigned)nr<8u&&(unsigned)nf<8u){int to=nr*8+nf;if(!SAME(p,sq[to]))ms.push_back({(uint8_t)s,(uint8_t)to,p,sq[to],0,false,false});}
        }
        bool ic=inchk(w);
        if(w&&s==4&&!ic){
            if(cr[0]&&!sq[5]&&!sq[6]&&sq[7]==wR&&!atk(5,false)&&!atk(6,false)) ms.push_back({4,6,wK,0,0,false,true});
            if(cr[1]&&!sq[1]&&!sq[2]&&!sq[3]&&sq[0]==wR&&!atk(2,false)&&!atk(3,false)) ms.push_back({4,2,wK,0,0,false,true});
        }
        if(!w&&s==60&&!ic){
            if(cr[2]&&!sq[61]&&!sq[62]&&sq[63]==bR&&!atk(61,true)&&!atk(62,true)) ms.push_back({60,62,bK,0,0,false,true});
            if(cr[3]&&!sq[57]&&!sq[58]&&!sq[59]&&sq[56]==bR&&!atk(58,true)&&!atk(59,true)) ms.push_back({60,58,bK,0,0,false,true});
        }
    }

    std::vector<Mv> legal() const {
        std::vector<Mv> ps, ls;
        for(int s=0;s<64;s++){
            uint8_t p=sq[s]; if(!p||PW(p)!=wtm) continue;
            switch(PT(p)){
            case 1: gpawn(s,ps); break;
            case 2: gknig(s,ps); break;
            case 3: gslide(s,1,1,ps);gslide(s,1,-1,ps);gslide(s,-1,1,ps);gslide(s,-1,-1,ps); break;
            case 4: gslide(s,1,0,ps);gslide(s,-1,0,ps);gslide(s,0,1,ps);gslide(s,0,-1,ps); break;
            case 5: gslide(s,1,1,ps);gslide(s,1,-1,ps);gslide(s,-1,1,ps);gslide(s,-1,-1,ps);
                    gslide(s,1,0,ps);gslide(s,-1,0,ps);gslide(s,0,1,ps);gslide(s,0,-1,ps); break;
            case 6: gking(s,ps); break;
            }
        }
        for(auto&m:ps){ Board t=*this; t.mk(m); if(!t.inchk(wtm)) ls.push_back(m); }
        return ls;
    }

    void mk(const Mv&m){
        sq[m.to]=m.pr?m.pr:m.pc; sq[m.fr]=0;
        if(m.ep)  sq[wtm?m.to-8:m.to+8]=0;
        if(m.ca){
            if(m.to==6){sq[7]=0;sq[5]=wR;}   else if(m.to==2){sq[0]=0;sq[3]=wR;}
            else if(m.to==62){sq[63]=0;sq[61]=bR;}else{sq[56]=0;sq[59]=bR;}
        }
        if(PT(m.pc)==6){ if(wtm) cr[0]=cr[1]=false; else cr[2]=cr[3]=false; }
        if(m.fr==0||m.to==0) cr[1]=false; if(m.fr==7||m.to==7) cr[0]=false;
        if(m.fr==56||m.to==56) cr[3]=false; if(m.fr==63||m.to==63) cr[2]=false;
        ep=-1; if(PT(m.pc)==1&&abs((int)m.to-(int)m.fr)==16) ep=(m.fr+m.to)/2;
        hm=(PT(m.pc)==1||m.cp)?0:hm+1; if(!wtm)fm++; wtm=!wtm;
    }

    std::string fen() const {
        std::string s; static const char*WP="PNBRQK",*BP="pnbrqk";
        for(int r=7;r>=0;r--){int e=0;for(int f=0;f<8;f++){uint8_t p=sq[r*8+f];if(!p){e++;continue;}if(e){s+=(char)('0'+e);e=0;}s+=PW(p)?WP[PT(p)-1]:BP[PT(p)-1];}if(e)s+=(char)('0'+e);if(r)s+='/';}
        s+=wtm?" w ":" b ";
        std::string c; if(cr[0])c+='K';if(cr[1])c+='Q';if(cr[2])c+='k';if(cr[3])c+='q';
        s+=(c.empty()?"- ":c+" ");
        if(ep<0)s+='-'; else{s+=(char)('a'+ep%8);s+=(char)('1'+ep/8);}
        return s+" "+std::to_string(hm)+" "+std::to_string(fm);
    }
};

static std::string muci(const Mv&m){
    std::string s;
    s+=(char)('a'+m.fr%8); s+=(char)('1'+m.fr/8);
    s+=(char)('a'+m.to%8); s+=(char)('1'+m.to/8);
    if(m.pr){const char*pp="pnbrqk"; s+=pp[PT(m.pr)-1];}
    return s;
}

static std::string msan(const Mv&m, bool chk, bool mate){
    static const char*P="?PNBRQK"; std::string s; int t=PT(m.pc);
    if(m.ca) return m.to%8==6?"O-O":"O-O-O";
    if(t!=1) s+=P[t];
    if(t==1&&m.cp) s+=(char)('a'+m.fr%8);
    if(m.cp||m.ep) s+='x';
    s+=(char)('a'+m.to%8); s+=(char)('1'+m.to/8);
    if(m.pr){s+='=';s+=P[PT(m.pr)];}
    if(mate) s+='#'; else if(chk) s+='+';
    return s;
}

// ══════════════════════════════════════════════════════════════════════════════
// §4  STOCKFISH SUBPROCESS 
// ══════════════════════════════════════════════════════════════════════════════
struct SF {
    pid_t pid=-1; int fdr=-1,fdw=-1; FILE*fw=nullptr;
    bool is_dead = true;

    bool start(int elo){
        is_dead = true;
        int p2c[2],c2p[2];
        if(pipe(p2c)||pipe(c2p)) return false;
        pid=fork();
        if(pid<0){ close(p2c[0]);close(p2c[1]);close(c2p[0]);close(c2p[1]); return false; }
        if(pid==0){
            dup2(p2c[0],0); dup2(c2p[1],1); dup2(c2p[1],2);
            close(p2c[0]);close(p2c[1]);close(c2p[0]);close(c2p[1]);
            execlp("stockfish","stockfish",nullptr); _exit(1);
        }
        close(p2c[0]); close(c2p[1]);
        fdw=p2c[1]; fdr=c2p[0];
        fw=fdopen(fdw,"w");
        
        send("uci"); 
        if (wfor("uciok", 2000).empty()) {
            stop(); 
            return false;
        }
        
        is_dead = false;
        char b[128];
        snprintf(b,128,"setoption name UCI_LimitStrength value true\n"); fputs(b,fw);
        snprintf(b,128,"setoption name UCI_Elo value %d\n",std::max(800,std::min(3000,elo))); fputs(b,fw);
        fflush(fw);
        send("isready"); wfor("readyok",5000);
        return pid>0;
    }

    void send(const std::string&s){ if(fw){ fputs((s+"\n").c_str(),fw); fflush(fw); } }

    std::string wfor(const std::string&tok, int ms){
        auto t0=std::chrono::steady_clock::now(); std::string line;
        while(true){
            int rem=(int)(ms-std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now()-t0).count());
            if(rem<=0) break;
            struct pollfd pf={fdr,POLLIN,0};
            if(poll(&pf,1,rem)<=0) break;
            char c; if(read(fdr,&c,1)!=1) break;
            if(c=='\n'){ if(line.find(tok)!=std::string::npos) return line; line.clear(); }
            else line+=c;
        }
        return "";
    }

    std::string best(const std::string&fen_str, int mt){
        if(pid<0 || is_dead) return "";
        send("position fen "+fen_str);
        send("go movetime "+std::to_string(mt));
        std::string r=wfor("bestmove",mt+3000);
        auto p=r.find("bestmove "); if(p==std::string::npos) return "";
        std::string mv=r.substr(p+9);
        auto sp=mv.find(' '); if(sp!=std::string::npos) mv=mv.substr(0,sp);
        return (mv=="(none)"||mv.size()<4)?"":mv;
    }

    void stop(){
        if(pid>0){
            send("quit"); usleep(80000);
            if(fw){fclose(fw);fw=nullptr;} else if(fdw>=0) close(fdw);
            if(fdr>=0) close(fdr);
            waitpid(pid,nullptr,WNOHANG); pid=-1; fdw=fdr=-1;
        }
        is_dead = true;
    }
};

// ══════════════════════════════════════════════════════════════════════════════
// §5  GAME STATE
// ══════════════════════════════════════════════════════════════════════════════
enum GState { GS_MENU, GS_ELO, GS_GAME, GS_PAUSED, GS_PROMO, GS_OVER, GS_REPLAY };
static GState gstate = GS_MENU;

static Board board;
static std::vector<Mv>          cur_leg;
static int cursor=27, sel_sq=-1, lf=-1, lt=-1, theme_i=0;
static std::string              result;
static std::vector<Board>       hist;       
static std::vector<Mv>          hmov;       
static std::vector<std::string> hsan;       

static bool ai_mode=false, ai_plays_white=false;
static int  ai_elo=1500, ai_mt=1000;
static SF   sf_engine;
static std::atomic<bool> ai_done{false};
static std::string ai_mv_str;
static std::thread ai_thr;
static bool ai_busy=false;

static int promo_fr=-1, promo_to=-1, promo_cur=0;
static int menu_sel=0;          
static int elo_ctl=0;           
static int elo_val=1500, col_choice=0;
static int pause_sel=0;

// Time Control
static float time_w=0.f, time_b=0.f;
static int time_opt=0; // 0=No Limit, 1=1m, 2=3m, 3=5m, 4=10m, 5=30m, 6=60m
static bool time_enabled = false;
static float limits_sec[] = {0.f, 60.f, 180.f, 300.f, 600.f, 1800.f, 3600.f};
static const char* limit_names[] = {"No Limit", "1 min (Bullet)", "3 min (Blitz)", "5 min (Blitz)", "10 min (Rapid)", "30 min (Casual)", "60 min (Custom)"};

static int   replay_i=0; float replay_t=0.f; bool replay_auto=false;
static bool  want_quit=false;

// Audio
static Mix_Chunk *snd_move=nullptr, *snd_capture=nullptr,
                  *snd_check=nullptr, *snd_end=nullptr;

static void stop_ai_safely() {
    if (sf_engine.pid > 0) sf_engine.send("quit");
    if (ai_thr.joinable()) ai_thr.join();
    sf_engine.stop();
}

static Mv find_legal(int fr, int to, uint8_t pr=0){
    for(auto&m:cur_leg)
        if(m.fr==(uint8_t)fr && m.to==(uint8_t)to && m.pr==pr) return m;
    return INVALID_MV;
}

static Mv uci_to_mv(const std::string&uci){
    if(uci.size()<4) return INVALID_MV;
    int fr=(uci[1]-'1')*8+(uci[0]-'a');
    int to=(uci[3]-'1')*8+(uci[2]-'a');
    uint8_t pr=0;
    if(uci.size()>=5){
        bool w=PW(board.sq[fr]); char c=uci[4];
        if(c=='q')pr=w?wQ:bQ; else if(c=='r')pr=w?wR:bR;
        else if(c=='b')pr=w?wB:bB; else if(c=='n')pr=w?wN:bN;
    }
    for(auto&m:cur_leg) if(m.fr==(uint8_t)fr&&m.to==(uint8_t)to&&m.pr==pr) return m;
    if(pr) for(auto&m:cur_leg) if(m.fr==(uint8_t)fr&&m.to==(uint8_t)to) return m;
    return INVALID_MV;
}

static void do_move(const Mv&m){
    Board after=board; after.mk(m);
    bool chk=after.inchk(after.wtm);
    bool mate=chk&&after.legal().empty();
    bool stale=!chk&&after.legal().empty();
    hsan.push_back(msan(m,chk,mate));
    hist.push_back(board);
    hmov.push_back(m);
    lf=m.fr; lt=m.to;
    board.mk(m);
    
    if(chk){         if(snd_check)  Mix_PlayChannel(-1,snd_check,0); }
    else if(m.cp||m.ep){if(snd_capture)Mix_PlayChannel(-1,snd_capture,0);}
    else{              if(snd_move)  Mix_PlayChannel(-1,snd_move,0); }
    if(mate){  result=board.wtm?"0-1":"1-0"; if(snd_end)Mix_PlayChannel(-1,snd_end,0); gstate=GS_OVER; }
    else if(stale){ result="1/2-1/2"; if(snd_end)Mix_PlayChannel(-1,snd_end,0); gstate=GS_OVER; }
    else if(board.hm>=100){ result="1/2-1/2"; gstate=GS_OVER; }
    else{ cur_leg=board.legal(); sel_sq=-1; }
}

static void undo_move() {
    if (hist.empty()) return;
    
    board = hist.back();
    hist.pop_back(); hmov.pop_back(); hsan.pop_back();
    
    if (ai_mode && !hist.empty() && board.wtm == ai_plays_white) {
        board = hist.back();
        hist.pop_back(); hmov.pop_back(); hsan.pop_back();
    }
    
    cur_leg = board.legal();
    sel_sq = -1;
    lf = lt = -1;
    if(!hmov.empty()){ lf = hmov.back().fr; lt = hmov.back().to; }
    
    if (ai_busy) {
        stop_ai_safely();
        sf_engine.start(ai_elo);
        ai_busy = false;
    }
}

static void start_ai_think(){
    if(ai_busy) return;
    ai_busy=true; ai_done=false;
    std::string f=board.fen(); int mt=ai_mt;
    if(ai_thr.joinable()) ai_thr.join();
    ai_thr=std::thread([f,mt](){ 
        if (sf_engine.is_dead) { usleep(300000); ai_mv_str = ""; } 
        else { ai_mv_str=sf_engine.best(f,mt); }
        ai_done=true; 
    });
}

static void begin_game(bool pva, bool human_white, int elo){
    ai_mode=pva; ai_plays_white=pva&&!human_white;
    ai_elo=elo;
    ai_mt= elo<1000?300 : elo<1500?600 : elo<2000?1000 : elo<2500?1500 : 2000;
    theme_i=rand()%NTH;
    board.reset(); cur_leg=board.legal();
    hist.clear(); hmov.clear(); hsan.clear();
    lf=lt=-1; sel_sq=-1; cursor=27; result="";
    replay_i=0; replay_t=0.f; replay_auto=false; pause_sel=0;
    time_w = time_b = limits_sec[time_opt];
    time_enabled = (time_opt > 0);
    
    if(pva){ stop_ai_safely(); sf_engine.start(elo); }
    gstate=GS_GAME;
    if(pva&&ai_plays_white) start_ai_think();
}

// ══════════════════════════════════════════════════════════════════════════════
// §6  RENDERING HELPERS
// ══════════════════════════════════════════════════════════════════════════════
static SDL_Renderer* REN;
static TTF_Font *F_LG, *F_MD, *F_SM, *F_PC;  

struct PTex { SDL_Texture*n=nullptr,*s=nullptr; int w=0,h=0; };
static PTex pcache[15];

static void init_pcache(){
    for(int p=1;p<15;p++){
        if(!GU[p][0]) continue;
        SDL_Color nc = PW(p) ? SDL_Color{255,255,255,255} : SDL_Color{18,18,18,255};
        SDL_Color sc = PW(p) ? SDL_Color{0,0,0,200}       : SDL_Color{200,200,200,140};
        SDL_Surface* sf=TTF_RenderUTF8_Blended(F_PC,GU[p],nc);
        if(sf){ pcache[p].n=SDL_CreateTextureFromSurface(REN,sf); pcache[p].w=sf->w; pcache[p].h=sf->h; SDL_FreeSurface(sf); }
        sf=TTF_RenderUTF8_Blended(F_PC,GU[p],sc);
        if(sf){ pcache[p].s=SDL_CreateTextureFromSurface(REN,sf); SDL_FreeSurface(sf); }
    }
}

static void drawPiece(int p, int cx, int cy, float scale = 1.0f){
    if(!p||p>14||!pcache[p].n) return;
    int w=pcache[p].w*scale, h=pcache[p].h*scale;
    if(pcache[p].s){ SDL_Rect r{cx-w/2+2,cy-h/2+2,w,h}; SDL_RenderCopy(REN,pcache[p].s,nullptr,&r); }
    SDL_Rect r{cx-w/2,cy-h/2,w,h}; SDL_RenderCopy(REN,pcache[p].n,nullptr,&r);
}

static void circ(int cx,int cy,int r,SDL_Color c){
    SDL_SetRenderDrawColor(REN,c.r,c.g,c.b,c.a);
    for(int y=-r;y<=r;y++){ int x=(int)std::sqrt((double)(r*r-y*y)); SDL_RenderDrawLine(REN,cx-x,cy+y,cx+x,cy+y); }
}

static void txU8(const char*s, TTF_Font*f, SDL_Color c, int cx, int cy){
    SDL_Surface*sf=TTF_RenderUTF8_Blended(f,s,c); if(!sf)return;
    SDL_Texture*tx=SDL_CreateTextureFromSurface(REN,sf);
    SDL_Rect r{cx-sf->w/2,cy-sf->h/2,sf->w,sf->h};
    SDL_RenderCopy(REN,tx,nullptr,&r); SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

static void drawCaptured() {
    int counts[15] = {0};
    for(int i=0; i<64; i++) counts[board.sq[i]]++;
    
    int w_lost[] = { 1 - counts[wQ], 2 - counts[wR], 2 - counts[wB], 2 - counts[wN], 8 - counts[wP] };
    int b_lost[] = { 1 - counts[bQ], 2 - counts[bR], 2 - counts[bB], 2 - counts[bN], 8 - counts[bP] };
    uint8_t w_pcs[] = {wQ, wR, wB, wN, wP};
    uint8_t b_pcs[] = {bQ, bR, bB, bN, bP};

    int cy = BY + 8*SQ + 50; 

    int cx_l = BX + 15;
    for(int i=0; i<5; i++) {
        for(int k=0; k<b_lost[i]; k++) {
            drawPiece(b_pcs[i], cx_l, cy, 0.45f);
            cx_l += 20;
        }
    }
    
    int cx_r = BX + 8*SQ - 15;
    for(int i=0; i<5; i++) {
        for(int k=0; k<w_lost[i]; k++) {
            drawPiece(w_pcs[i], cx_r, cy, 0.45f);
            cx_r -= 20;
        }
    }
}

static void drawBoard(const Board&b, int olf=-1, int olt=-1){
    const Theme&th=TH[theme_i];
    for(int s=0;s<64;s++){
        int f=s%8, r=s/8, px=BX+f*SQ, py=BY+(7-r)*SQ;
        SDL_Color col=(r+f)%2 ? th.dark : th.light;
        if(s==olf)      col=th.from_hl;
        else if(s==olt) col=th.to_hl;
        fillR(REN,px,py,SQ,SQ,col);
        if(PT(b.sq[s])==6 && b.inchk(PW(b.sq[s])))
            fillR(REN,px,py,SQ,SQ,th.check_hl);
    }
    if(sel_sq>=0) fillR(REN,BX+(sel_sq%8)*SQ,BY+(7-sel_sq/8)*SQ,SQ,SQ,th.sel_hl);
    
    if(gstate==GS_GAME&&sel_sq>=0){
        for(const Mv&m:cur_leg){
            if(m.fr!=(uint8_t)sel_sq) continue;
            int f_=m.to%8, r_=m.to/8, px=BX+f_*SQ, py=BY+(7-r_)*SQ;
            if(!b.sq[m.to]&&!m.ep) circ(px+SQ/2,py+SQ/2,SQ/8,th.legal_dot);
            else outR(REN,px+3,py+3,SQ-6,SQ-6,th.legal_dot,5);
        }
    }
    if(gstate==GS_GAME){
        int f_=cursor%8, r_=cursor/8;
        SDL_Color bg_col = (r_+f_)%2 ? th.dark : th.light;
        
        // Dynamically calculate diametrically opposite hue via RGB inversion
        SDL_Color opp_col = { (uint8_t)(255 - bg_col.r), (uint8_t)(255 - bg_col.g), (uint8_t)(255 - bg_col.b), 120 };
        SDL_Color border_col = { (uint8_t)(255 - bg_col.r), (uint8_t)(255 - bg_col.g), (uint8_t)(255 - bg_col.b), 255 };
        
        fillR(REN, BX+f_*SQ, BY+(7-r_)*SQ, SQ, SQ, opp_col);
        outR(REN, BX+f_*SQ, BY+(7-r_)*SQ, SQ, SQ, border_col, 2);
    }
    for(int s=0;s<64;s++){
        uint8_t p=b.sq[s]; if(!p) continue;
        drawPiece(p, BX+(s%8)*SQ+SQ/2, BY+(7-s/8)*SQ+SQ/2);
    }
    for(int r_=0;r_<8;r_++){ char buf[2]={(char)('1'+r_),0}; txC(REN,F_SM,buf,th.coord,BX-19,BY+(7-r_)*SQ+SQ/2); }
    for(int f_=0;f_<8;f_++){ char buf[2]={(char)('a'+f_),0}; txC(REN,F_SM,buf,th.coord,BX+f_*SQ+SQ/2,BY+8*SQ+18); }
    outR(REN,BX-3,BY-3,8*SQ+6,8*SQ+6,{45,50,70,255},3);
    
    drawCaptured();
}

static void format_time(float t, char* buf) {
    if(t < 0) t = 0;
    int m = (int)t / 60;
    int s = (int)t % 60;
    snprintf(buf, 16, "%02d:%02d", m, s);
}

static void drawSidePanel(){
    int px=BX+8*SQ+10, pw=W-px-4;
    const char* turn = board.wtm?"WHITE":"BLACK";
    SDL_Color tclr   = board.wtm?SDL_Color{230,230,230,255}:SDL_Color{50,50,50,255};
    SDL_Color tbg    = board.wtm?SDL_Color{210,210,210,40}:SDL_Color{25,25,25,40};
    fillR(REN,px,BY,pw,38,tbg);
    outR(REN,px,BY,pw,38,{60,65,85,255},1);
    txC(REN,F_SM,turn,tclr,px+pw/2,BY+19);
    
    int my=BY+50;
    
    if (time_enabled) {
        char bw[16], bb[16];
        format_time(time_w, bw);
        format_time(time_b, bb);
        
        fillR(REN, px, my, pw, 32, board.wtm ? TH[theme_i].sel_hl : SDL_Color{30,30,30,100});
        txC(REN, F_SM, std::string("W: ") + bw, COLOR_WHITE, px + pw/2, my + 16);
        my += 36;
        fillR(REN, px, my, pw, 32, !board.wtm ? TH[theme_i].sel_hl : SDL_Color{30,30,30,100});
        txC(REN, F_SM, std::string("B: ") + bb, COLOR_WHITE, px + pw/2, my + 16);
        my += 45;
    } else {
        char buf[64]; snprintf(buf,64,"Move %d",board.fm);
        txC(REN,F_SM,buf,{130,140,165,255},px+pw/2,my + 10);
        my += 30;
    }

    if(board.inchk(board.wtm)){
        fillR(REN,px,my,pw,28,{220,50,50,180});
        txC(REN,F_SM,"CHECK!",{255,255,255,255},px+pw/2,my+14);
    }
    if(ai_busy&&ai_mode){
        fillR(REN,px,my+35,pw,28,{20,100,190,180});
        txC(REN,F_SM,"thinking",{255,255,255,255},px+pw/2,my+49);
    }
    
    my = std::max(my+75, BY+165);
    txC(REN,F_SM,"Moves",{100,110,135,255},px+pw/2,my); my+=22;
    int start=std::max(0,(int)hsan.size()-10);
    for(int i=start;i<(int)hsan.size();i++){
        bool wm=i%2==0;
        char mb[32]; snprintf(mb,32,wm?"%d.%s":"%s",wm?i/2+1:0,hsan[i].c_str());
        SDL_Color mc=wm?SDL_Color{205,210,225,255}:SDL_Color{155,160,175,255};
        txL(REN,F_SM,mb,mc,px+4,my); my+=21;
    }
    txC(REN,F_SM,TH[theme_i].name,{60,65,85,255},px+pw/2,BY+8*SQ-15);
}

// ══════════════════════════════════════════════════════════════════════════════
// §7  PER-STATE RENDERERS
// ══════════════════════════════════════════════════════════════════════════════
static void drawMenu(){
    fillR(REN,0,0,W,H,COLOR_BG);
    for(int r_=0;r_<6;r_++) for(int c_=0;c_<8;c_++){
        bool lt=(r_+c_)%2;
        SDL_Color g={(uint8_t)(lt?26:20),(uint8_t)(lt?29:22),(uint8_t)(lt?40:31),255};
        fillR(REN,c_*90,r_*60,90,60,g);
    }
    fillR(REN,0,0,W,H,{15,18,25,210}); 

    txU8("\xe2\x99\x94",F_LG,{220,220,220,255},W/2-180,118); 
    txC(REN,F_LG,"CHESS",COLOR_WHITE,W/2,118);
    txU8("\xe2\x99\x9a",F_LG,{80,80,80,255},W/2+180,118);   
    txC(REN,F_SM,"R36 Ultra Edition  ·  Powered by Stockfish",{90,100,125,255},W/2,162);

    drawButton(REN,F_MD,"Player vs Player", W/2,260,420,60,menu_sel==0);
    drawButton(REN,F_MD,"Player vs AI",     W/2,335,420,60,menu_sel==1);
    
    std::string tMode = std::string("Time: ") + limit_names[time_opt];
    drawButton(REN,F_MD,tMode,              W/2,410,420,60,menu_sel==2);
    drawButton(REN,F_MD,"Quit",             W/2,485,420,60,menu_sel==3);

    txC(REN,F_SM,"D-Pad: Navigate   A: Select   FUNC: Exit",{70,80,100,255},W/2,620);
    txC(REN,F_SM,"Board theme is randomised each game",{55,60,80,255},W/2,650);
}

static void drawEloScreen(){
    fillR(REN,0,0,W,H,COLOR_BG);
    txC(REN,F_LG,"AI Settings",COLOR_WHITE,W/2,52);

    int bx=70,bw=580,byt=140,bh=16;
    txC(REN,F_SM,"AI Strength (ELO)",{160,175,210,255},W/2,90);
    
    fillR(REN,bx,byt,bw,bh,{22,26,38,255});
    float fr2=(float)(elo_val-800)/(3000-800);
    fillR(REN,bx,byt,(int)(bw*fr2),bh,{0,170,230,255});
    outR(REN,bx,byt,bw,bh,elo_ctl==0?SDL_Color{0,220,255,255}:SDL_Color{60,70,95,255},2);
    
    int kx=bx+(int)(bw*fr2);
    circ(kx,byt+bh/2,10,{0,220,255,255});

    static const struct{const char*n;int e;}P[]=
        {{"Beginner",800},{"Casual",1200},{"Club",1600},{"Expert",2000},{"Master",2500},{"Max",3000}};
    for(auto&p:P){
        int kx2=bx+(int)((float)(p.e-800)/(3000-800)*bw);
        fillR(REN,kx2-1,byt-7,2,bh+14,{80,90,115,255});
        bool near=std::abs(elo_val-p.e)<80;
        txC(REN,F_SM,p.n,near?SDL_Color{0,210,255,255}:SDL_Color{95,105,130,255},kx2,byt-22);
    }

    char buf[32]; snprintf(buf,32,"%d ELO",elo_val);
    txC(REN,F_LG,buf,{0,220,255,255},W/2,190);

    txC(REN,F_MD,"Play as",{160,175,210,255},W/2,260);
    bool hlt_col=(elo_ctl==1);
    
    drawButton(REN,F_MD,"White",W/2-130,315,230,62,col_choice==0);
    drawButton(REN,F_MD,"Black",W/2+130,315,230,62,col_choice==1);
    if(hlt_col){ 
        outR(REN,W/2-130-116,315-32,232,64,{0,220,255,255},3); 
        outR(REN,W/2+130-116,315-32,232,64,{0,220,255,255},3); 
    }

    drawButton(REN,F_MD,"Start Game",W/2,415,340,70,elo_ctl==2);
    drawButton(REN,F_MD,"< Back",    W/2,510,220,58,elo_ctl==3);

    txC(REN,F_SM,"L1/R1: +/-100 ELO   L2/R2: +/-500 ELO   D-Left/Right: +/-50 ELO",{70,80,100,255},W/2,580);
    txC(REN,F_SM,"D-Up/Down: Navigate   A: Confirm",{70,80,100,255},W/2,610);
}

static void drawGameScreen(){
    fillR(REN,0,0,W,H,COLOR_BG);
    const char*wn=ai_mode?(ai_plays_white?"AI  ♔":"You ♔"):"White ♔";
    const char*bn=ai_mode?(ai_plays_white?"You ♚":"AI  ♚"):"Black ♚";
    txU8(wn,F_SM,{210,210,210,255},BX+2*SQ,BY/2);
    txC(REN,F_SM,"vs",{80,90,110,255},W/2,BY/2);
    txU8(bn,F_SM,{90,90,90,255},BX+6*SQ,BY/2);

    drawBoard(board,lf,lt);
    drawSidePanel();

    txC(REN,F_SM,"D-Pad:Move  A:Select  B:Cancel  START:Pause",{55,62,82,255},BX+4*SQ,BY+8*SQ+90);
}

static void drawPauseScreen() {
    drawGameScreen();
    fillR(REN,0,0,W,H,{0,0,0,180});
    txC(REN,F_LG,"PAUSED",COLOR_WHITE,W/2,H/2-100);
    
    drawButton(REN,F_MD,"Resume",      W/2, H/2 - 10, 320, 60, pause_sel==0);
    drawButton(REN,F_MD,"Undo Move",   W/2, H/2 + 65, 320, 60, pause_sel==1);
    drawButton(REN,F_MD,"Quit to Menu",W/2, H/2 + 140,320, 60, pause_sel==2);
}

static void drawPromoDialog(){
    drawGameScreen();
    fillR(REN,0,0,W,H,{0,0,0,145});
    int dx=W/2-185,dy=H/2-115,dw=370,dh=230;
    fillR(REN,dx,dy,dw,dh,{18,22,35,248});
    outR(REN,dx,dy,dw,dh,{0,210,255,255},3);
    txC(REN,F_MD,"Promote Pawn",COLOR_WHITE,W/2,dy+35);

    bool w=(promo_fr>=0)&&PW(board.sq[promo_fr]);
    uint8_t opts[]={w?wQ:bQ,w?wR:bR,w?wB:bB,w?wN:bN};
    static const char* lbl[]={"Queen","Rook","Bishop","Knight"};
    for(int i=0;i<4;i++){
        int px=dx+16+i*88, py=dy+70; bool sel_=(promo_cur==i);
        fillR(REN,px,py,80,80,sel_?SDL_Color{0,150,210,210}:SDL_Color{28,33,50,210});
        outR(REN,px,py,80,80,sel_?SDL_Color{0,230,255,255}:SDL_Color{65,75,100,255},sel_?3:1);
        drawPiece(opts[i],px+40,py+38);
        txC(REN,F_SM,lbl[i],sel_?SDL_Color{0,230,255,255}:SDL_Color{110,120,145,255},px+40,py+70);
    }
    txC(REN,F_SM,"D-Left/Right: Choose   A: Confirm   B: Cancel",{100,110,135,255},W/2,dy+198);
}

static void drawGameOver(){
    fillR(REN,0,0,W,H,COLOR_BG);
    SDL_Color rc = result=="1-0"?SDL_Color{220,185,80,255}:
                   result=="0-1"?SDL_Color{80,145,230,255}:SDL_Color{160,170,195,255};
    txC(REN,F_LG,result.c_str(),rc,W/2,60);
    std::string who;
    if(result=="1-0") who = "White wins!";
    else if(result=="0-1") who = "Black wins!";
    else who = "Draw!";
    txC(REN,F_MD,who.c_str(),COLOR_WHITE,W/2,108);

    txC(REN,F_SM,"─── Move List ───",{100,110,135,255},W/2,140);
    int sy=162, rh=24, max_show=std::min((int)hsan.size(),22);
    for(int i=0;i<max_show;i++){
        int col=i%2, row=i/2;
        int px=col==0?30:W/2+10, py=sy+row*rh;
        char mb[32];
        if(col==0) snprintf(mb,32,"%d. %s",i/2+1,hsan[i].c_str());
        else        snprintf(mb,32,"%s",hsan[i].c_str());
        SDL_Color mc=col==0?SDL_Color{200,205,225,255}:SDL_Color{155,160,180,255};
        txL(REN,F_SM,mb,mc,px,py);
    }
    if((int)hsan.size()>22) txC(REN,F_SM,"...",{95,105,130,255},W/2,sy+11*rh);

    drawButton(REN,F_MD,"Watch Replay",W/2,510,340,66,menu_sel==0);
    drawButton(REN,F_MD,"Main Menu",   W/2,595,340,66,menu_sel==1);
    txC(REN,F_SM,"D-Up/Down: Navigate   A: Select",{65,75,95,255},W/2,672);
}

static void drawReplayScreen(){
    fillR(REN,0,0,W,H,COLOR_BG);

    const Board& rb=(replay_i<(int)hist.size())?hist[replay_i]:board;
    int olf2=(replay_i>0)?(int)hmov[replay_i-1].fr:-1;
    int olt2=(replay_i>0)?(int)hmov[replay_i-1].to:-1;

    int save_sel=sel_sq; sel_sq=-1;
    drawBoard(rb,olf2,olt2);
    sel_sq=save_sel;

    char buf[80];
    if(replay_i<(int)hsan.size())
        snprintf(buf,80,"Move %d/%d  %s%s", replay_i+1,(int)hsan.size(),
                 replay_i%2==0?"":"...",hsan[replay_i].c_str());
    else
        snprintf(buf,80,"Final position  (%d moves)",(int)hsan.size());
    txC(REN,F_MD,buf,COLOR_WHITE,BX+4*SQ,BY/2);

    if(replay_i>=(int)hist.size())
        txC(REN,F_LG,result.c_str(),{220,185,80,255},BX+4*SQ,BY+4*SQ-10);

    if(replay_auto){
        fillR(REN,BX+8*SQ+10,BY+260,80,28,{0,150,100,160});
        txC(REN,F_SM,"AUTO",{0,255,180,255},BX+8*SQ+50,BY+274);
    }

    txC(REN,F_SM,"<D-Left: Prev   D-Right: Next   A: Auto-Play   B: Back",
        {65,75,95,255},BX+4*SQ,BY+8*SQ+90);
}

// ══════════════════════════════════════════════════════════════════════════════
// §8  INPUT HANDLERS
// ══════════════════════════════════════════════════════════════════════════════
static void handleMenu(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_DU) menu_sel=std::max(0,menu_sel-1);
    else if(b==BTN_DD) menu_sel=std::min(3,menu_sel+1);
    else if(b==BTN_DL || b==BTN_DR) {
        if(menu_sel==2) {
            if(b==BTN_DR) time_opt = std::min(6, time_opt+1);
            else time_opt = std::max(0, time_opt-1);
        }
    }
    else if(b==BTN_A){
        if(menu_sel==0) begin_game(false,true,0);
        else if(menu_sel==1){ gstate=GS_ELO; elo_ctl=0; }
        else if(menu_sel==2) time_opt = (time_opt + 1) % 7;
        else want_quit=true;
    }
}

static void handleElo(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_B){ gstate=GS_MENU; return; }
    if(elo_ctl==0){
        if(b==BTN_DL) elo_val=std::max(800,elo_val-50);
        else if(b==BTN_DR) elo_val=std::min(3000,elo_val+50);
        else if(b==BTN_L1) elo_val=std::max(800,elo_val-100);
        else if(b==BTN_R1) elo_val=std::min(3000,elo_val+100);
        else if(b==BTN_L2) elo_val=std::max(800,elo_val-500);
        else if(b==BTN_R2) elo_val=std::min(3000,elo_val+500);
    } else if(elo_ctl==1){
        if(b==BTN_DL||b==BTN_DR) col_choice^=1;
        else if(b==BTN_A) col_choice^=1;
    }
    if(b==BTN_DU) elo_ctl=std::max(0,elo_ctl-1);
    else if(b==BTN_DD) elo_ctl=std::min(3,elo_ctl+1);
    else if(b==BTN_A){
        if(elo_ctl==2) begin_game(true,col_choice==0,elo_val);
        else if(elo_ctl==3) gstate=GS_MENU;
    }
}

static void handleGame(const SDL_Event&e){
    if(ai_busy) return;                               
    if(ai_mode&&board.wtm==ai_plays_white) return;    
    if(e.type==SDL_JOYBUTTONDOWN&&e.jbutton.button==(BTN_STA)){
        gstate = GS_PAUSED; pause_sel = 0; return;
    }
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_DU&&cursor/8<7) cursor+=8;
    else if(b==BTN_DD&&cursor/8>0) cursor-=8;
    else if(b==BTN_DL&&cursor%8>0) cursor--;
    else if(b==BTN_DR&&cursor%8<7) cursor++;
    else if(b==BTN_B){ sel_sq=-1; }
    else if(b==BTN_A){
        if(sel_sq<0){
            uint8_t p=board.sq[cursor];
            if(p&&PW(p)==board.wtm){
                bool has=false; for(auto&m:cur_leg) if(m.fr==(uint8_t)cursor){has=true;break;}
                if(has) sel_sq=cursor;
            }
        } else {
            if(cursor==sel_sq){ sel_sq=-1; return; }
            bool is_prom = PT(board.sq[sel_sq])==1 &&
                           ((board.wtm&&cursor/8==7)||(!board.wtm&&cursor/8==0));
            if(is_prom){
                uint8_t test_pr=board.wtm?wQ:bQ;
                Mv m=find_legal(sel_sq,cursor,test_pr);
                if(mv_valid(m)){ promo_fr=sel_sq; promo_to=cursor; promo_cur=0; gstate=GS_PROMO; }
                else{ sel_sq=-1; } 
            } else {
                Mv m=find_legal(sel_sq,cursor,0);
                if(mv_valid(m)){
                    do_move(m);
                    if(ai_mode&&gstate==GS_GAME) start_ai_think();
                } else {
                    uint8_t p=board.sq[cursor];
                    sel_sq=-1;
                    if(p&&PW(p)==board.wtm){
                        bool has=false; for(auto&m:cur_leg) if(m.fr==(uint8_t)cursor){has=true;break;}
                        if(has) sel_sq=cursor;
                    }
                }
            }
        }
    }
}

static void handlePause(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_STA || b==BTN_B) { gstate=GS_GAME; return; }
    
    if(b==BTN_DU) pause_sel=std::max(0,pause_sel-1);
    else if(b==BTN_DD) pause_sel=std::min(2,pause_sel+1);
    else if(b==BTN_A){
        if(pause_sel==0) gstate=GS_GAME;
        else if(pause_sel==1){ undo_move(); gstate=GS_GAME; }
        else if(pause_sel==2){ stop_ai_safely(); gstate=GS_MENU; menu_sel=0; }
    }
}

static void handlePromo(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_DL) promo_cur=std::max(0,promo_cur-1);
    else if(b==BTN_DR) promo_cur=std::min(3,promo_cur+1);
    else if(b==BTN_B){ gstate=GS_GAME; sel_sq=-1; }
    else if(b==BTN_A){
        bool w=board.wtm;
        uint8_t opts[]={w?wQ:bQ,w?wR:bR,w?wB:bB,w?wN:bN};
        Mv m=find_legal(promo_fr,promo_to,opts[promo_cur]);
        if(mv_valid(m)){
            gstate=GS_GAME;
            do_move(m);
            if(ai_mode&&gstate==GS_GAME) start_ai_think();
        } else { gstate=GS_GAME; sel_sq=-1; }
    }
}

static void handleOver(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    if(b==BTN_DU) menu_sel=std::max(0,menu_sel-1);
    else if(b==BTN_DD) menu_sel=std::min(1,menu_sel+1);
    else if(b==BTN_A||b==BTN_B){
        if((b==BTN_A&&menu_sel==0)||b==BTN_B){
            replay_i=0; replay_t=0.f; replay_auto=false;
            sel_sq=-1; gstate=GS_REPLAY;
        } else {
            stop_ai_safely(); gstate=GS_MENU; menu_sel=0;
        }
    }
}

static void handleReplay(const SDL_Event&e){
    if(e.type!=SDL_JOYBUTTONDOWN) return;
    int b=e.jbutton.button;
    int max_i=(int)hist.size(); 
    if(b==BTN_DL){ replay_i=std::max(0,replay_i-1); replay_auto=false; replay_t=0.f; }
    else if(b==BTN_DR){ replay_i=std::min(max_i,replay_i+1); }
    else if(b==BTN_A){ replay_auto=!replay_auto; replay_t=0.f; }
    else if(b==BTN_B||b==BTN_STA){ gstate=GS_OVER; menu_sel=0; }
    else if(b==BTN_DU){ replay_i=0; replay_auto=false; } 
    else if(b==BTN_DD){ replay_i=max_i; replay_auto=false; } 
}

// ══════════════════════════════════════════════════════════════════════════════
// §9  MAIN
// ══════════════════════════════════════════════════════════════════════════════
int main(){
    signal(SIGPIPE, SIG_IGN); 
    srand((unsigned)time(nullptr));

    SDL_Window* win; SDL_Renderer* ren_; SDL_Joystick* joy;
    if(!InitArkOS(&win,&ren_,&joy)){ SDL_Log("InitArkOS failed"); return 1; }
    REN=ren_;

    static const char* PFONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    F_SM = TTF_OpenFont(FONT_PATH,18);
    F_MD = TTF_OpenFont(FONT_PATH,26);
    F_LG = TTF_OpenFont(FONT_PATH,52);
    F_PC = TTF_OpenFont(PFONT,58);      
    if(!F_PC) F_PC=TTF_OpenFont(FONT_PATH,58); 
    if(!F_SM||!F_MD||!F_LG||!F_PC){ SDL_Log("Font load failed"); return 1; }

    init_pcache();

    snd_move    = mkTone(440,80,0.35f,14.f,false);
    snd_capture = mkTone(220,130,0.55f,10.f,false);
    snd_check   = mkTone(880,200,0.45f,7.f,false);
    snd_end     = mkVictoryArp();

    bool running=true;
    Uint32 last_t=SDL_GetTicks();

    while(running&&!want_quit){
        Uint32 now=SDL_GetTicks();
        float dt=std::min((now-last_t)/1000.f,0.1f);
        last_t=now;

        SDL_Event ev;
        while(SDL_PollEvent(&ev)){
            if(ev.type==SDL_QUIT){ running=false; break; }
            if(ev.type==SDL_JOYBUTTONDOWN&&ev.jbutton.button==BTN_FUNC){ running=false; break; }
            switch(gstate){
            case GS_MENU:   handleMenu(ev);   break;
            case GS_ELO:    handleElo(ev);    break;
            case GS_GAME:   handleGame(ev);   break;
            case GS_PAUSED: handlePause(ev);  break;
            case GS_PROMO:  handlePromo(ev);  break;
            case GS_OVER:   handleOver(ev);   break;
            case GS_REPLAY: handleReplay(ev); break;
            }
        }

        if(gstate==GS_GAME && time_enabled && result.empty()){
            if(board.wtm) time_w -= dt;
            else time_b -= dt;
            
            if(time_w <= 0.f) { time_w=0.f; result="0-1"; if(snd_end) Mix_PlayChannel(-1,snd_end,0); gstate=GS_OVER; }
            if(time_b <= 0.f) { time_b=0.f; result="1-0"; if(snd_end) Mix_PlayChannel(-1,snd_end,0); gstate=GS_OVER; }
        }

        if(gstate==GS_GAME&&ai_busy&&ai_done){
            ai_busy=false;
            if(ai_mv_str.empty()){
                if(!cur_leg.empty()){
                    ai_mv_str = muci(cur_leg[rand()%cur_leg.size()]);
                }
            }
            if(!ai_mv_str.empty()){
                Mv m=uci_to_mv(ai_mv_str);
                if(mv_valid(m)) do_move(m);
                if(gstate==GS_GAME&&ai_mode&&board.wtm==ai_plays_white) start_ai_think();
            }
        }

        if(gstate==GS_REPLAY&&replay_auto){
            replay_t+=dt;
            if(replay_t>=1.3f){
                replay_t=0.f;
                if(replay_i<(int)hist.size()) replay_i++;
                else replay_auto=false;
            }
        }

        SDL_SetRenderDrawColor(REN,15,18,25,255);
        SDL_RenderClear(REN);
        switch(gstate){
        case GS_MENU:   drawMenu();         break;
        case GS_ELO:    drawEloScreen();    break;
        case GS_GAME:   drawGameScreen();   break;
        case GS_PAUSED: drawPauseScreen();  break;
        case GS_PROMO:  drawPromoDialog();  break;
        case GS_OVER:   drawGameOver();     break;
        case GS_REPLAY: drawReplayScreen(); break;
        }
        SDL_RenderPresent(REN);
        SDL_Delay(16); 
    }

    stop_ai_safely();
    
    if(snd_move)    Mix_FreeChunk(snd_move);
    if(snd_capture) Mix_FreeChunk(snd_capture);
    if(snd_check)   Mix_FreeChunk(snd_check);
    if(snd_end)     Mix_FreeChunk(snd_end);
    for(int p=0;p<15;p++){
        if(pcache[p].n) SDL_DestroyTexture(pcache[p].n);
        if(pcache[p].s) SDL_DestroyTexture(pcache[p].s);
    }
    TTF_CloseFont(F_SM); TTF_CloseFont(F_MD);
    TTF_CloseFont(F_LG); TTF_CloseFont(F_PC);
    CleanupArkOS(win,REN,joy);
    return 0;
}