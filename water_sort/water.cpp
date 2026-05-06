// watersort.cpp — Water Sort Deluxe
// Resolution-adaptive: all fixed pixel values are multiplied by SCALE,
// which is set at runtime by InitArkOS() based on the actual display size.
// Supported: 640×480, 720×720, 854×480, 1280×720, and any square display.

#include "ark_engine.hpp"
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <fstream>
#include <cstdio>

// ── Scale helpers ─────────────────────────────────────────────────────────────
// sc()  — scale an integer pixel value
// scf() — scale a float pixel value (for animation math)
static inline int   sc (float v) { return (int)(v * SCALE); }
static inline float scf(float v) { return       v * SCALE;  }

// ── Dracula-inspired liquid palette ──────────────────────────────────────────
static const SDL_Color LIQUID[10] = {
    {255,  85,  85, 255}, // Dracula Red
    {255, 121, 198, 255}, // Dracula Pink
    {189, 147, 249, 255}, // Dracula Purple
    { 80, 250, 123, 255}, // Dracula Green
    {139, 233, 253, 255}, // Dracula Cyan
    {255, 184, 108, 255}, // Dracula Orange
    {241, 250, 140, 255}, // Dracula Yellow
    {255, 150, 100, 255}, // Peach
    {  0, 210, 190, 255}, // Teal
    {160, 185, 255, 255}, // Lavender
};

static const SDL_Color GLASS_BG      = { 40,  45,  60, 100};
static const SDL_Color GLASS_GLINT   = {255, 255, 255,  60};
static const SDL_Color GLASS_OUTLINE = {150, 160, 190, 220};

static std::ofstream tty;

// ── Tube-specific geometry ────────────────────────────────────────────────────

void fillEllipse(SDL_Renderer* ren, int cx, int cy, int rx, int ry, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    for (int y = -ry; y <= ry; y++) {
        float dy = (float)y / ry;
        int   x  = (int)(rx * std::sqrt(std::max(0.f, 1.f - dy*dy)));
        SDL_RenderDrawLine(ren, cx-x, cy+y, cx+x, cy+y);
    }
}

void drawEllipseOutline(SDL_Renderer* ren, int cx, int cy, int rx, int ry, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    int px = rx, py = 0;
    for (int i = 5; i <= 360; i += 5) {
        float rad = i * (float)M_PI / 180.f;
        int nx = (int)(rx*std::cos(rad)), ny = (int)(ry*std::sin(rad));
        SDL_RenderDrawLine(ren, cx+px, cy+py, cx+nx, cy+ny);
        px = nx; py = ny;
    }
}

void drawBottomSemiCircleOutline(SDL_Renderer* ren, int cx, int cy, int r, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    int px = r, py = 0;
    for (int i = 5; i <= 180; i += 5) {
        float rad = i * (float)M_PI / 180.f;
        int nx = (int)(r*std::cos(rad)), ny = (int)(r*std::sin(rad));
        SDL_RenderDrawLine(ren, cx+px, cy+py, cx+nx, cy+ny);
        px = nx; py = ny;
    }
}

void drawBezierStream(SDL_Renderer* ren,
                      float x0, float y0, float x1, float y1, float x2, float y2,
                      SDL_Color col, float maxThick) {
    for (int i = 0; i <= 20; i++) {
        float t = (float)i/20.f, u = 1.f-t;
        float px = u*u*x0 + 2*u*t*x1 + t*t*x2;
        float py = u*u*y0 + 2*u*t*y1 + t*t*y2;
        fillCircle(ren, (int)px, (int)py, (int)std::max(scf(2), maxThick*(1.f-t*0.4f)), col);
    }
}

// ── SplashSystem ──────────────────────────────────────────────────────────────
struct Splash { float x, y, vx, vy, life, maxLife; SDL_Color col; };
class SplashSystem {
    std::vector<Splash> drops;
public:
    void spawn(int x, int y, SDL_Color c, int n) {
        for (int i=0;i<n;i++)
            drops.push_back({(float)x,(float)y,
                ((rand()%100)/50.f-1.f)*scf(100),
                -((rand()%100)/50.f+2.f)*scf(180),
                0.2f+(rand()%100)/400.f, 0.2f+(rand()%100)/400.f, c});
    }
    void update(float dt) {
        for (auto& p:drops){p.x+=p.vx*dt;p.y+=p.vy*dt;p.vy+=scf(800)*dt;p.life-=dt;}
        drops.erase(std::remove_if(drops.begin(),drops.end(),[](const Splash&p){return p.life<=0;}),drops.end());
    }
    void draw(SDL_Renderer* ren) {
        int sz = std::max(1,sc(4));
        for (const auto& p:drops){
            SDL_Color c=p.col; c.a=(Uint8)((p.life/p.maxLife)*255);
            fillR(ren,(int)p.x-sz/2,(int)p.y-sz/2,sz,sz,c);
        }
    }
};

// ── Game types ────────────────────────────────────────────────────────────────
const int CAP = 4;
enum class AnimPhase { NONE, LIFT, MOVE, TILT, POUR, UNTILT, RETURN, DROP, VICTORY };
enum class AppState  { MAIN_MENU, PLAYING, PAUSED };

struct Tube {
    std::vector<int> liq;
    int x=0,y=0;
    float dX=0,dY=0,angle=0,visualFill=0;
    SDL_Texture* tex=nullptr;
    bool dirty=true,isComplete=false;
};

bool isFullAndSorted(const Tube& t){
    if((int)t.liq.size()!=CAP) return false;
    for(int c:t.liq) if(c!=t.liq[0]) return false;
    return true;
}

struct MoveRecord { int src,dst,color,amt; };

struct GameState {
    int diff=1,nTubes=8,nColors=6;
    std::vector<Tube>       tubes;
    std::vector<MoveRecord> history;
    int cur=0,sel=-1;
    AnimPhase phase=AnimPhase::NONE;
    int pSrc=-1,pDst=-1,pCol=-1,pAmt=0;
    float animT=0,playTime=0;
    SplashSystem   splashes;
    ConfettiSystem confetti;
};

void generateLevel(GameState& g){
    if(g.diff==0){g.nColors=3;g.nTubes=5;}
    else if(g.diff==1){g.nColors=6;g.nTubes=8;}
    else{g.nColors=9;g.nTubes=11;}
    for(auto&t:g.tubes)if(t.tex){SDL_DestroyTexture(t.tex);t.tex=nullptr;}
    g.tubes.clear();g.tubes.resize(g.nTubes);g.history.clear();
    for(int i=0;i<g.nColors;i++)for(int j=0;j<CAP;j++)g.tubes[i].liq.push_back(i);
    int mixes=g.nColors*40;
    while(mixes>0){
        int s=rand()%g.nTubes,d=rand()%g.nTubes;
        if(s!=d&&!g.tubes[s].liq.empty()&&(int)g.tubes[d].liq.size()<CAP){
            g.tubes[d].liq.push_back(g.tubes[s].liq.back());
            g.tubes[s].liq.pop_back();mixes--;
        }
    }
    g.cur=0;g.sel=-1;g.phase=AnimPhase::NONE;g.playTime=0;
    for(auto&t:g.tubes){t.dirty=true;t.visualFill=(float)t.liq.size();t.isComplete=false;}
}

bool checkGlobalWin(const GameState& g){
    for(const auto&t:g.tubes)if(!t.liq.empty()&&!isFullAndSorted(t))return false;
    return true;
}

SDL_Texture* createTubeTexture(SDL_Renderer* ren, const Tube& t, int tw, int th){
    SDL_Texture* tex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_RGBA8888,SDL_TEXTUREACCESS_TARGET,tw,th);
    SDL_SetTextureBlendMode(tex,SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(ren,tex);
    SDL_SetRenderDrawColor(ren,0,0,0,0);SDL_RenderClear(ren);

    // All internal values derived proportionally from tw/th (already scaled externally)
    int rad      = tw/2;
    int straightH= th - rad;
    int rimY     = sc(15);
    int liqH     = (straightH - rimY - sc(30)) / CAP;

    fillR(ren,0,rimY,tw,straightH-rimY,GLASS_BG);
    fillCircle(ren,rad,straightH,rad,GLASS_BG);

    for(size_t i=0;i<t.liq.size();i++){
        int col=t.liq[i];
        float amt=1.f;
        if(i==t.liq.size()-1&&t.visualFill<(float)t.liq.size())
            amt=t.visualFill-(float)(t.liq.size()-1);
        else if((float)i>=t.visualFill)amt=0.f;
        if(amt>0.f){
            int bpx=(int)(liqH*amt),botY=straightH-(int)(i*liqH),topY=botY-bpx;
            int margin=sc(3);
            fillR(ren,margin,topY,tw-2*margin,bpx,LIQUID[col]);
            if(i==0)fillCircle(ren,rad,straightH,rad-margin,LIQUID[col]);
            bool isTop=(i==(size_t)std::max(0.f,std::ceil(t.visualFill)-1.f));
            if(isTop&&bpx>0){
                SDL_Color hi=LIQUID[col];
                hi.r=(Uint8)std::min(255,hi.r+40);hi.g=(Uint8)std::min(255,hi.g+40);hi.b=(Uint8)std::min(255,hi.b+40);
                fillEllipse(ren,rad,topY,rad-margin,sc(6),hi);
                drawEllipseOutline(ren,rad,topY,rad-margin,sc(6),{0,0,0,180});
            } else if(amt>=1.f) drawEllipseOutline(ren,rad,topY,rad-margin,sc(6),{0,0,0,180});
        }
    }

    int glintX = tw - sc(12);
    fillR(ren,glintX,rimY+sc(10),sc(5),straightH-rimY-sc(10),GLASS_GLINT);
    fillCircle(ren,tw-sc(9),straightH,sc(2),GLASS_GLINT);

    SDL_SetRenderDrawColor(ren,GLASS_OUTLINE.r,GLASS_OUTLINE.g,GLASS_OUTLINE.b,GLASS_OUTLINE.a);
    SDL_RenderDrawLine(ren,0,rimY,0,straightH);
    SDL_RenderDrawLine(ren,tw-1,rimY,tw-1,straightH);
    drawBottomSemiCircleOutline(ren,rad,straightH,rad-1,GLASS_OUTLINE);
    drawEllipseOutline(ren,rad,rimY,rad-1,sc(6),{255,255,255,255});
    drawEllipseOutline(ren,rad,rimY,rad-2,sc(5),{255,255,255,200});

    SDL_SetRenderTarget(ren,nullptr);
    return tex;
}

// ── Render helpers ────────────────────────────────────────────────────────────
void drawBG(SDL_Renderer* ren){
    for(int y=0;y<H;y++){
        float f=(float)y/H;
        SDL_SetRenderDrawColor(ren,(Uint8)(COLOR_BG.r+f*8),(Uint8)(COLOR_BG.g+f*10),(Uint8)(COLOR_BG.b+f*18),255);
        SDL_RenderDrawLine(ren,0,y,W,y);
    }
}

void drawAnimatedTitle(SDL_Renderer* ren, TTF_Font* fHuge, TTF_Font* fBig, float t){
    float pulse=(sinf(t*2.5f)+1.f)*0.5f;
    SDL_Color col={0,(Uint8)(190+(int)(pulse*55)),(Uint8)(210+(int)(pulse*40)),255};
    txC(ren,fHuge,"WATER SORT",{0,0,0,160},W/2+sc(4),sc(132));   // shadow
    SDL_Color g2=col;g2.r/=2;g2.g/=2;g2.b/=2;g2.a=70;
    txC(ren,fHuge,"WATER SORT",g2,W/2,sc(132));                    // glow
    txC(ren,fHuge,"WATER SORT",col,W/2,sc(132));                   // text
    txC(ren,fBig,"DELUXE",{189,147,249,200},W/2,sc(196));
}

void drawMenuButton(SDL_Renderer* ren, TTF_Font* fMed, TTF_Font* fSml,
                    const char* label, const char* sub,
                    int x, int y, int w, int bh, bool sel, bool isExit=false){
    if(isExit&&sel){
        fillR(ren,x-w/2,y-bh/2,w,bh,{80,20,20,255});
        outR(ren,x-w/2,y-bh/2,w,bh,{255,85,85,255},3);
        SDL_SetRenderDrawColor(ren,255,255,255,45);
        SDL_RenderDrawLine(ren,x-w/2+2,y-bh/2+2,x+w/2-2,y-bh/2+2);
        txC(ren,fMed,label,{255,130,130,255},x,y);
    } else {
        drawButton(ren,fMed,label,x,y,w,bh,sel);
    }
    if(sub&&sub[0])
        txC(ren,fSml,sub,sel?SDL_Color{190,235,255,220}:SDL_Color{98,114,164,180},
            x,y+bh/2+sc(13));
}

// ── main ──────────────────────────────────────────────────────────────────────
int main(){
    tty.open("/dev/tty1");
    srand((unsigned)time(nullptr));

    SDL_Window*   win=nullptr;
    SDL_Renderer* ren=nullptr;
    SDL_Joystick* joy=nullptr;

    // Request SDL_RENDERER_TARGETTEXTURE for off-screen tube texture caching.
    // InitArkOS also handles resolution detection and viewport centering.
    if(!InitArkOS(&win,&ren,&joy,SDL_RENDERER_TARGETTEXTURE)){
        tty<<"InitArkOS failed\n";return 1;
    }
    tty<<"Renderer ready — "<<W<<"x"<<H<<" SCALE="<<SCALE<<"\n";

    TTF_Font* fHuge=TTF_OpenFont(FONT_PATH,sc(64));
    TTF_Font* fBig =TTF_OpenFont(FONT_PATH,sc(42));
    TTF_Font* fMed =TTF_OpenFont(FONT_PATH,sc(28));
    TTF_Font* fSml =TTF_OpenFont(FONT_PATH,sc(18));

    Mix_Chunk* sndNav      =mkTone(600, 40,0.3f,12.f);
    Mix_Chunk* sndLift     =mkTone(800,100,0.4f, 6.f);
    Mix_Chunk* sndDrop     =mkTone(400,100,0.4f, 6.f);
    Mix_Chunk* sndPour     =mkTone(250,400,0.3f, 2.f,true);
    Mix_Chunk* sndUndo     =mkTone(350,150,0.5f,-4.f);
    Mix_Chunk* sndTubeDone =mkTone(1000,200,0.6f,4.f);
    Mix_Chunk* sndVictory  =mkVictoryArp();

    GameState g; generateLevel(g);
    AppState appState=AppState::MAIN_MENU;
    int menuSel=0;

    // Tube dimensions — scaled to fit current resolution
    const int TW=sc(58), TH=sc(220);
    // Tube grid spacing — also scaled
    const int TUBE_STEP_X=sc(95), TUBE_STEP_Y=sc(260);

    struct MI{const char* label;const char* sub;};
    static const MI ITEMS[4]={
        {"Easy",  "3 colours  \xB7  5 tubes"},
        {"Medium","6 colours  \xB7  8 tubes"},
        {"Hard",  "9 colours  \xB7 11 tubes"},
        {"Exit",  "Return to launcher"},
    };

    bool running=true,axisCool=false;
    float axisCoolT=0;
    Uint32 last=SDL_GetTicks();

    while(running){
        Uint32 now=SDL_GetTicks();
        float dt=(now-last)/1000.f; last=now;
        float t=now/1000.f;
        if(axisCool){axisCoolT-=dt;if(axisCoolT<=0)axisCool=false;}

        // ── STATE UPDATE ──────────────────────────────────────────────────────
        if(appState==AppState::PLAYING){
            if(g.phase==AnimPhase::NONE&&!checkGlobalWin(g))g.playTime+=dt;
            g.splashes.update(dt);g.confetti.update(dt);
            if(g.phase==AnimPhase::VICTORY&&rand()%2==0)
                g.confetti.spawn(rand()%W,-20,2);

            int cols=(g.nTubes>6)?g.nTubes/2+(g.nTubes%2):g.nTubes;
            int rows=(g.nTubes>6)?2:1;
            int sX=W/2-((cols-1)*TUBE_STEP_X)/2;
            int sY=H/2-((rows-1)*TUBE_STEP_Y)/2+sc(40);
            for(int i=0;i<g.nTubes;i++){
                g.tubes[i].x=sX+(i%cols)*TUBE_STEP_X;
                g.tubes[i].y=sY+(i/cols)*TUBE_STEP_Y;
                bool anim=(g.phase!=AnimPhase::NONE&&g.phase!=AnimPhase::VICTORY&&(i==g.pSrc||i==g.pDst));
                if(!anim){
                    g.tubes[i].dX=(float)g.tubes[i].x;
                    g.tubes[i].dY=(float)g.tubes[i].y-(g.sel==i?scf(30):0.f);
                    g.tubes[i].angle=0;
                }
            }

            if(g.phase!=AnimPhase::NONE&&g.phase!=AnimPhase::VICTORY){
                Tube&src=g.tubes[g.pSrc];Tube&dst=g.tubes[g.pDst];
                float tilt=(src.x>dst.x?-80.f:80.f);
                float tX=(float)(dst.x+(src.x>dst.x?sc(110):-sc(110)));
                float tY=(float)(dst.y-sc(150));
                g.animT+=dt;
                switch(g.phase){
                case AnimPhase::LIFT:
                    src.dY=(float)src.y-(g.animT/0.15f)*scf(150);
                    if(g.animT>=0.15f){g.phase=AnimPhase::MOVE;g.animT=0;}break;
                case AnimPhase::MOVE:{
                    float p=std::min(g.animT/0.20f,1.f);
                    src.dX=(float)src.x+(tX-src.x)*p;
                    src.dY=(src.y-scf(150))+(tY-(src.y-scf(150)))*p;
                    if(g.animT>=0.20f){g.phase=AnimPhase::TILT;g.animT=0;}break;}
                case AnimPhase::TILT:
                    src.dX=tX;src.dY=tY;src.angle=tilt*(g.animT/0.15f);
                    if(g.animT>=0.15f){g.phase=AnimPhase::POUR;g.animT=0;Mix_PlayChannel(-1,sndPour,0);}break;
                case AnimPhase::POUR:{
                    src.dX=tX;src.dY=tY;src.angle=tilt;
                    float r=std::min(g.animT/0.45f,1.f);
                    src.visualFill=(float)(src.liq.size()+g.pAmt)-(float)g.pAmt*r;
                    dst.visualFill=(float)(dst.liq.size()-g.pAmt)+(float)g.pAmt*r;
                    src.dirty=dst.dirty=true;
                    g.splashes.spawn(dst.x,dst.y-TH/2+sc(30),LIQUID[g.pCol],2);
                    if(g.animT>=0.45f){
                        src.visualFill=(float)src.liq.size();
                        dst.visualFill=(float)dst.liq.size();
                        g.phase=AnimPhase::UNTILT;g.animT=0;
                    }
                    break;}
                case AnimPhase::UNTILT:
                    src.dX=tX;src.dY=tY;src.angle=tilt*(1.f-g.animT/0.15f);
                    if(g.animT>=0.15f){
                        g.phase=AnimPhase::RETURN;g.animT=0;
                        bool was=g.tubes[g.pDst].isComplete;
                        g.tubes[g.pDst].isComplete=isFullAndSorted(g.tubes[g.pDst]);
                        if(!was&&g.tubes[g.pDst].isComplete){
                            g.confetti.spawn(dst.x,dst.y-TH/2,50);
                            Mix_PlayChannel(-1,sndTubeDone,0);
                        }
                    }break;
                case AnimPhase::RETURN:{
                    float p=std::min(g.animT/0.20f,1.f);
                    src.angle=0;
                    src.dX=tX+((float)src.x-tX)*p;
                    src.dY=tY+((float)(src.y-sc(150))-tY)*p;
                    if(g.animT>=0.20f){g.phase=AnimPhase::DROP;g.animT=0;}break;}
                case AnimPhase::DROP:
                    src.dX=(float)src.x;src.angle=0;
                    src.dY=(float)(src.y-sc(150))+(g.animT/0.15f)*scf(150);
                    if(g.animT>=0.15f){
                        Mix_PlayChannel(-1,sndDrop,0);
                        if(checkGlobalWin(g)){g.phase=AnimPhase::VICTORY;menuSel=0;Mix_PlayChannel(-1,sndVictory,0);}
                        else g.phase=AnimPhase::NONE;
                    }break;
                default:break;
                }
            }
        }

        // ── INPUT ─────────────────────────────────────────────────────────────
        SDL_Event ev;
        while(SDL_PollEvent(&ev)){
            if(ev.type==SDL_QUIT)running=false;

            if(ev.type==SDL_JOYAXISMOTION&&!axisCool&&appState==AppState::PLAYING&&g.phase==AnimPhase::NONE){
                int dx=0,dy=0;
                if(ev.jaxis.axis==AXIS_LX){if(ev.jaxis.value<-15000)dx=-1;else if(ev.jaxis.value>15000)dx=1;}
                if(ev.jaxis.axis==AXIS_LY){if(ev.jaxis.value<-15000)dy=-1;else if(ev.jaxis.value>15000)dy=1;}
                int c=(g.nTubes>6)?g.nTubes/2+(g.nTubes%2):g.nTubes;
                if(dx==-1&&g.cur%c>0){g.cur--;axisCool=true;axisCoolT=0.15f;}
                if(dx==1&&g.cur%c<c-1&&g.cur<g.nTubes-1){g.cur++;axisCool=true;axisCoolT=0.15f;}
                if(dy==-1&&g.cur>=c){g.cur-=c;axisCool=true;axisCoolT=0.15f;}
                if(dy==1&&g.cur+c<g.nTubes){g.cur+=c;axisCool=true;axisCoolT=0.15f;}
            }

            if(ev.type==SDL_JOYBUTTONDOWN){
                int btn=ev.jbutton.button;

                if(appState==AppState::MAIN_MENU){
                    if(btn==BTN_DU){menuSel=(menuSel+3)%4;Mix_PlayChannel(-1,sndNav,0);}
                    if(btn==BTN_DD){menuSel=(menuSel+1)%4;Mix_PlayChannel(-1,sndNav,0);}
                    if(btn==BTN_A||btn==BTN_STA){
                        Mix_PlayChannel(-1,sndDrop,0);
                        if(menuSel==3)running=false;
                        else{g.diff=menuSel;generateLevel(g);appState=AppState::PLAYING;}
                    }
                    if(btn==BTN_B)running=false;
                }
                else if(appState==AppState::PAUSED){
                    if(btn==BTN_DU){menuSel=(menuSel+3)%4;Mix_PlayChannel(-1,sndNav,0);}
                    if(btn==BTN_DD){menuSel=(menuSel+1)%4;Mix_PlayChannel(-1,sndNav,0);}
                    if(btn==BTN_A){
                        Mix_PlayChannel(-1,sndDrop,0);
                        switch(menuSel){
                        case 0:appState=AppState::PLAYING;break;
                        case 1:generateLevel(g);appState=AppState::PLAYING;break;
                        case 2:
                            if(!g.history.empty()){
                                MoveRecord m=g.history.back();g.history.pop_back();
                                for(int i=0;i<m.amt;i++){g.tubes[m.dst].liq.pop_back();g.tubes[m.src].liq.push_back(m.color);}
                                g.tubes[m.src].dirty=g.tubes[m.dst].dirty=true;
                                g.tubes[m.dst].isComplete=false;g.sel=-1;
                                Mix_PlayChannel(-1,sndUndo,0);
                            }
                            appState=AppState::PLAYING;break;
                        case 3:appState=AppState::MAIN_MENU;menuSel=0;break;
                        }
                    }
                    if(btn==BTN_B||btn==BTN_STA)appState=AppState::PLAYING;
                }
                else if(appState==AppState::PLAYING&&g.phase==AnimPhase::VICTORY){
                    if(btn==BTN_DU||btn==BTN_DD){menuSel=(menuSel+1)%2;Mix_PlayChannel(-1,sndNav,0);}
                    if(btn==BTN_A||btn==BTN_STA){
                        Mix_PlayChannel(-1,sndDrop,0);
                        if(menuSel==0)generateLevel(g);
                        else{appState=AppState::MAIN_MENU;menuSel=0;}
                    }
                }
                else if(appState==AppState::PLAYING&&g.phase==AnimPhase::NONE){
                    int c=(g.nTubes>6)?g.nTubes/2+(g.nTubes%2):g.nTubes;
                    if(btn==BTN_DL&&g.cur%c>0)g.cur--;
                    if(btn==BTN_DR&&g.cur%c<c-1&&g.cur<g.nTubes-1)g.cur++;
                    if(btn==BTN_DU&&g.cur>=c)g.cur-=c;
                    if(btn==BTN_DD&&g.cur+c<g.nTubes)g.cur+=c;
                    if(btn==BTN_B&&g.sel!=-1){g.sel=-1;Mix_PlayChannel(-1,sndDrop,0);}
                    if(btn==BTN_A){
                        if(g.sel==-1){
                            if(!g.tubes[g.cur].liq.empty()){g.sel=g.cur;Mix_PlayChannel(-1,sndLift,0);}
                        } else {
                            int src=g.sel,dst=g.cur,amt=0;bool canPour=false;
                            if(src!=dst&&(int)g.tubes[dst].liq.size()<CAP){
                                int top=g.tubes[src].liq.back();
                                if(g.tubes[dst].liq.empty()||g.tubes[dst].liq.back()==top){
                                    canPour=true;
                                    for(int i=(int)g.tubes[src].liq.size()-1;i>=0;i--){
                                        if(g.tubes[src].liq[i]==top&&(int)g.tubes[dst].liq.size()+amt<CAP)amt++;
                                        else break;
                                    }
                                }
                            }
                            if(canPour){
                                g.pSrc=src;g.pDst=dst;g.pCol=g.tubes[src].liq.back();g.pAmt=amt;
                                g.phase=AnimPhase::LIFT;g.animT=0;
                                g.history.push_back({src,dst,g.pCol,amt});
                                for(int i=0;i<amt;i++){g.tubes[src].liq.pop_back();g.tubes[dst].liq.push_back(g.pCol);}
                            } else Mix_PlayChannel(-1,sndNav,0);
                            g.sel=-1;
                        }
                    }
                    if(btn==BTN_STA||btn==BTN_SEL){appState=AppState::PAUSED;menuSel=0;}
                    if(btn==BTN_L1){generateLevel(g);g.sel=-1;Mix_PlayChannel(-1,sndDrop,0);}
                }
            }
        }

        // ── RENDER ────────────────────────────────────────────────────────────
        drawBG(ren);

        // MAIN MENU
        if(appState==AppState::MAIN_MENU){
            drawAnimatedTitle(ren,fHuge,fBig,t);
            SDL_SetRenderDrawColor(ren,98,114,164,65);
            SDL_RenderDrawLine(ren,W/2-sc(210),sc(232),W/2+sc(210),sc(232));
            const int BW=sc(360),BH=sc(56),BY0=sc(316),BSTEP=sc(112);
            for(int i=0;i<4;i++)
                drawMenuButton(ren,fMed,fSml,ITEMS[i].label,ITEMS[i].sub,
                               W/2,BY0+i*BSTEP,BW,BH,menuSel==i,i==3);
            txC(ren,fSml,"D-Pad navigate  \xB7  A select  \xB7  B quit",
                {98,114,164,165},W/2,H-sc(28));
        }

        // PLAYING / PAUSED
        else{
            // cursor highlight
            if(appState==AppState::PLAYING&&g.phase==AnimPhase::NONE){
                int cx=(int)g.tubes[g.cur].dX,cy=(int)g.tubes[g.cur].dY;
                int pad=sc(14);
                fillR(ren,cx-TW/2-pad,cy-TH/2-pad,TW+2*pad,TH+2*pad,{255,255,255,18});
                outR(ren,cx-TW/2-pad,cy-TH/2-pad,TW+2*pad,TH+2*pad,{0,255,255,160},3);
            }
            // pour stream
            if(g.phase==AnimPhase::POUR){
                float ar=g.tubes[g.pSrc].angle*((float)M_PI/180.f);
                float lx=g.tubes[g.pSrc].dX+sinf(ar)*(TH/2.f);
                float ly=g.tubes[g.pSrc].dY-cosf(ar)*(TH/2.f);
                float dx=(float)g.tubes[g.pDst].dX;
                float dy=(float)g.tubes[g.pDst].dY-TH/2.f+scf(10);
                drawBezierStream(ren,lx,ly,dx,ly-scf(30),dx,dy,LIQUID[g.pCol],scf(8));
            }
            // tubes
            for(int i=0;i<g.nTubes;i++){
                if(g.tubes[i].dirty){
                    if(g.tubes[i].tex)SDL_DestroyTexture(g.tubes[i].tex);
                    g.tubes[i].tex=createTubeTexture(ren,g.tubes[i],TW,TH);
                    g.tubes[i].dirty=false;
                }
                SDL_Rect dr={(int)g.tubes[i].dX-TW/2,(int)g.tubes[i].dY-TH/2,TW,TH};
                SDL_Point cen={TW/2,TH/2};
                SDL_RenderCopyEx(ren,g.tubes[i].tex,nullptr,&dr,g.tubes[i].angle,&cen,SDL_FLIP_NONE);
            }
            g.splashes.draw(ren);g.confetti.draw(ren);

            // HUD
            if(g.phase!=AnimPhase::VICTORY){
                int hudH=sc(48);
                fillR(ren,0,0,W,hudH,{0,0,0,165});
                char ts[16];sprintf(ts,"%02d:%02d",(int)g.playTime/60,(int)g.playTime%60);
                txC(ren,fMed,ts,COLOR_WHITE,W/2,hudH/2);
                txC(ren,fSml,"L1: New",{98,114,164,200},sc(52),hudH/2);
                txC(ren,fSml,"Start: Menu",{98,114,164,200},W-sc(72),hudH/2);
            }

            // VICTORY OVERLAY
            if(g.phase==AnimPhase::VICTORY){
                fillR(ren,0,0,W,H,{0,0,0,190});
                float pulse=(sinf(t*3.f)+1.f)*0.5f;
                Uint8 yy=(Uint8)(215+(int)(pulse*35));
                txC(ren,fHuge,"LEVEL CLEARED!",{0,0,0,160},W/2+sc(4),H/2-sc(152));
                txC(ren,fHuge,"LEVEL CLEARED!",{yy,yy,50,255},W/2,H/2-sc(148));
                char ts[32];sprintf(ts,"Time: %02d:%02d",(int)g.playTime/60,(int)g.playTime%60);
                txC(ren,fBig,ts,{189,147,249,220},W/2,H/2-sc(64));
                drawButton(ren,fMed,"Next Level",W/2,H/2+sc(24), sc(280),sc(60),menuSel==0);
                drawButton(ren,fMed,"Main Menu", W/2,H/2+sc(108),sc(280),sc(60),menuSel==1);
            }

            // PAUSE OVERLAY
            if(appState==AppState::PAUSED){
                fillR(ren,0,0,W,H,{0,0,0,215});
                txC(ren,fHuge,"PAUSED",{0,0,0,160},W/2+sc(4),H/2-sc(228));
                txC(ren,fHuge,"PAUSED",COLOR_WHITE,W/2,H/2-sc(224));
                static const char* pl[4]={"Resume","Restart","Undo Move","Main Menu"};
                for(int i=0;i<4;i++)
                    drawButton(ren,fMed,pl[i],W/2,H/2-sc(58)+i*sc(82),sc(280),sc(60),menuSel==i);
                txC(ren,fSml,"B: Resume quickly",{98,114,164,180},W/2,H/2+sc(240));
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el=SDL_GetTicks()-now;
        if(el<1000u/FPS)SDL_Delay(1000/FPS-el);
    }

    for(auto&tube:g.tubes)if(tube.tex)SDL_DestroyTexture(tube.tex);
    auto fc=[](Mix_Chunk*c){SDL_free(c->abuf);SDL_free(c);};
    fc(sndNav);fc(sndLift);fc(sndDrop);fc(sndPour);fc(sndUndo);fc(sndTubeDone);fc(sndVictory);
    TTF_CloseFont(fHuge);TTF_CloseFont(fBig);TTF_CloseFont(fMed);TTF_CloseFont(fSml);
    CleanupArkOS(win,ren,joy);
    return 0;
}