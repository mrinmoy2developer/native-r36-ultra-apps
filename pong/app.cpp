#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <dirent.h>
#include <fstream>
#include <string>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <vector>
#include <algorithm>

// ── Constants ─────────────────────────────────────────────────────────────────
const int   W              = 720;
const int   H              = 720;
const int   PADDLE_W       = 14;
const int   PADDLE_H       = 90;
const int   BALL_SIZE      = 14;
const float PADDLE_SPEED   = 520.0f;
const float BALL_SPEED_INIT= 380.0f;
const float BALL_SPEED_MAX = 800.0f;
const float BALL_ACCEL     = 1.05f;
const int   WINNING_SCORE  = 7;
const int   FPS            = 60;
const char* FONT           = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";

// ── Colour palette ────────────────────────────────────────────────────────────
const SDL_Color WHITE  = {255,255,255,255};
const SDL_Color YELLOW = {255,220,50, 255};
const SDL_Color GREY   = {160,160,160,255};
const SDL_Color DIM    = {70, 70, 90, 255};

struct PColor { const char* name; SDL_Color col; int lr,lg,lb; };
const PColor PALETTE[] = {
    {"Blue",   {100,100,220,255},  40, 40,220},
    {"Red",    {220, 80, 80,255}, 220, 20, 20},
    {"Green",  { 60,200, 80,255},  20,200, 40},
    {"Purple", {180, 80,220,255}, 160, 20,220},
    {"Cyan",   { 60,210,210,255},  20,200,200},
    {"Orange", {240,140, 40,255}, 240,100,  5},
    {"Pink",   {230,100,160,255}, 230, 50,130},
    {"White",  {220,220,220,255}, 180,180,180},
};
const int NCOLORS = (int)(sizeof(PALETTE)/sizeof(PALETTE[0]));

// ── Enums ─────────────────────────────────────────────────────────────────────
enum class Mode   { ONE_PLAYER, TWO_PLAYER };
enum class Screen { MAIN_MENU, MODE_SELECT, COLOR_SELECT, PLAYING, PAUSED, GAME_OVER };

// ── Structs ───────────────────────────────────────────────────────────────────
struct Paddle   { float x,y,dy; int score; };
struct Ball     { float x,y,dx,dy,speed; };
struct Particle { float x,y,vx,vy,life; SDL_Color col; };

// ── LED controller ────────────────────────────────────────────────────────────
struct LED {
    struct Side { std::string r,g,b; bool ok() const { return !r.empty(); } } L,R;
    float fL=0,fR=0;
    int lr=0,lg=0,lb=0,rr=0,rg=0,rb=0;
    void wr(const std::string& p,int v){ if(p.empty()) return; std::ofstream f(p); if(f) f<<v<<"\n"; }
    void setL(int r,int g,int b){ wr(L.r,r);wr(L.g,g);wr(L.b,b); }
    void setR(int r,int g,int b){ wr(R.r,r);wr(R.g,g);wr(R.b,b); }
    void init(){
        const std::string base="/sys/class/leds/";
        DIR* d=opendir(base.c_str()); if(!d) return;
        std::vector<std::string> ns;
        dirent* e; while((e=readdir(d))){ std::string n(e->d_name); if(n!="."&&n!="..") ns.push_back(n); }
        closedir(d);
        auto f=[&](const std::string& s,const std::string& c)->std::string{
            for(auto& n:ns) if(n.find(s)!=std::string::npos&&n.find(c)!=std::string::npos) return base+n+"/brightness";
            return "";
        };
        L.r=f("left","red");  L.g=f("left","green");  L.b=f("left","blue");
        R.r=f("right","red"); R.g=f("right","green"); R.b=f("right","blue");
        if(!L.ok()){ L.r=f("rgb","red"); L.g=f("rgb","green"); L.b=f("rgb","blue"); }
        std::ofstream t("/dev/tty1",std::ios::app); t<<"LED L="<<L.r<<" R="<<R.r<<"\n";
    }
    void setResting(int a,int b,int c,int d,int ee,int ff){
        lr=a;lg=b;lb=c;rr=d;rg=ee;rb=ff; setL(lr,lg,lb); setR(rr,rg,rb);
    }
    void trigL(){ fL=0.35f; }
    void trigR(){ fR=0.35f; }
    void update(float dt){
        auto lp=[](int a,int b,float t){ return (int)(a*t+b*(1-t)); };
        if(fL>0){ fL=std::max(0.f,fL-dt); float t=fL; setL(lp(255,lr,1-t),lp(255,lg,1-t),lp(255,lb,1-t)); }
        if(fR>0){ fR=std::max(0.f,fR-dt); float t=fR; setR(lp(255,rr,1-t),lp(255,rg,1-t),lp(255,rb,1-t)); }
    }
} leds;

// ── Helpers ───────────────────────────────────────────────────────────────────
static std::ofstream tty;
void log(const std::string& s){ tty<<s<<"\n"; tty.flush(); }

void fillR(SDL_Renderer* r,int x,int y,int w,int h,SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a); SDL_Rect rc{x,y,w,h}; SDL_RenderFillRect(r,&rc);
}
void outR(SDL_Renderer* r,int x,int y,int w,int h,SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a); SDL_Rect rc{x,y,w,h}; SDL_RenderDrawRect(r,&rc);
}
void txt(SDL_Renderer* r,TTF_Font* f,const std::string& s,SDL_Color c,int x,int y,bool ctr=true){
    SDL_Surface* sf=TTF_RenderText_Blended(f,s.c_str(),c); if(!sf) return;
    SDL_Texture* tx=SDL_CreateTextureFromSurface(r,sf);
    SDL_Rect rc{ctr?x-sf->w/2:x,ctr?y-sf->h/2:y,sf->w,sf->h};
    SDL_RenderCopy(r,tx,nullptr,&rc); SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

Mix_Chunk* tone(int hz,int ms,float vol=1.f){
    int n=44100*ms/1000; Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b=(Uint8*)SDL_malloc(n*2); c->allocated=1;c->abuf=b;c->alen=n*2;c->volume=128;
    for(int i=0;i<n;i++){ float t=(float)i/44100.f,env=1.f-(float)i/n;
        Sint16 s=(Sint16)(env*32000*vol*sinf(2.f*M_PI*hz*t));
        b[i*2]=s&0xFF;b[i*2+1]=(s>>8)&0xFF; }
    return c;
}

void resetBall(Ball& ball,int dir=0){
    ball.x=W/2.f;ball.y=H/2.f;ball.speed=BALL_SPEED_INIT;
    float a=((rand()%60)-30)*M_PI/180.f; int d=(dir==0)?(rand()%2?1:-1):dir;
    ball.dx=d*ball.speed*cosf(a);ball.dy=ball.speed*sinf(a);
}
void resetGame(Paddle& p1,Paddle& p2,Ball& ball){
    p1={20.f,H/2.f-PADDLE_H/2.f,0,0}; p2={W-20.f-PADDLE_W,H/2.f-PADDLE_H/2.f,0,0};
    resetBall(ball);
}

// ── Menu ──────────────────────────────────────────────────────────────────────
void drawMenu(SDL_Renderer* ren,TTF_Font* fB,TTF_Font* fM,TTF_Font* fS,
              const std::string& title,const std::vector<std::string>& items,
              int sel,const std::string& sub="",SDL_Color titleCol=YELLOW){
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren,0,0,0,170); SDL_Rect full{0,0,W,H}; SDL_RenderFillRect(ren,&full);
    int ph=80+(int)items.size()*72+40,py=H/2-ph/2-30,px=W/2-240;
    fillR(ren,px,py,480,ph,{20,20,40,245}); outR(ren,px,py,480,ph,{100,100,200,255});
    txt(ren,fB,title,titleCol,W/2,py+46);
    if(!sub.empty()) txt(ren,fS,sub,GREY,W/2,py+86);
    int iy=py+(sub.empty()?100:118);
    for(int i=0;i<(int)items.size();i++){
        bool s=(i==sel);
        fillR(ren,W/2-180,iy+i*72-4,360,56,s?SDL_Color{55,55,135,255}:SDL_Color{28,28,55,255});
        if(s) outR(ren,W/2-180,iy+i*72-4,360,56,{150,150,255,255});
        txt(ren,fM,s?"> "+items[i]+" <":items[i],s?WHITE:GREY,W/2,iy+i*72+24);
    }
}

// ── Color picker ──────────────────────────────────────────────────────────────
void drawColorPicker(SDL_Renderer* ren,TTF_Font* fB,TTF_Font* fM,TTF_Font* fS,
                     int p1i,int p2i,int cursor,bool twoP){
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren,0,0,0,200); SDL_Rect full{0,0,W,H}; SDL_RenderFillRect(ren,&full);
    fillR(ren,55,55,610,610,{18,18,40,250}); outR(ren,55,55,610,610,{100,100,200,255});
    txt(ren,fB,"CHOOSE COLOUR",YELLOW,W/2,100);
    std::string picking=(!twoP||cursor==0)?"Player 1":"Player 2";
    SDL_Color pc=(!twoP||cursor==0)?PALETTE[p1i].col:PALETTE[p2i].col;
    txt(ren,fM,"Picking for: "+picking,pc,W/2,148);
    txt(ren,fS,twoP?(cursor==0?"D-Pad Left/Right + A to confirm":"D-Pad Left/Right + A to confirm"):"D-Pad Left/Right + A to confirm",GREY,W/2,180);

    const int SW=110,SH=85,GAP=8;
    int sx=W/2-(4*(SW+GAP)-GAP)/2;
    for(int i=0;i<NCOLORS;i++){
        int col=i%4,row=i/4,x=sx+col*(SW+GAP),y=215+row*(SH+GAP+22);
        bool isP1=(i==p1i),isP2=(twoP&&i==p2i);
        bool isCur=(!twoP&&i==p1i)||(twoP&&((cursor==0&&i==p1i)||(cursor==1&&i==p2i)));
        fillR(ren,x,y,SW,SH,PALETTE[i].col);
        if(isCur){ outR(ren,x-3,y-3,SW+6,SH+6,WHITE); outR(ren,x-4,y-4,SW+8,SH+8,WHITE); }
        if(isP1){ fillR(ren,x,y,24,18,{0,0,0,180}); txt(ren,fS,"P1",WHITE,x+12,y+9); }
        if(isP2){ fillR(ren,x+SW-24,y,24,18,{0,0,0,180}); txt(ren,fS,"P2",WHITE,x+SW-12,y+9); }
        txt(ren,fS,PALETTE[i].name,WHITE,x+SW/2,y+SH+11);
    }
    // Preview paddles
    int py=530;
    fillR(ren,160,py,PADDLE_W+4,PADDLE_H+4,{0,0,0,160});
    fillR(ren,162,py+2,PADDLE_W,PADDLE_H,PALETTE[p1i].col);
    txt(ren,fS,"P1",WHITE,175,py+PADDLE_H/2);
    fillR(ren,W-166,py,PADDLE_W+4,PADDLE_H+4,{0,0,0,160});
    fillR(ren,W-164,py+2,PADDLE_W,PADDLE_H,PALETTE[p2i].col);
    txt(ren,fS,"P2",WHITE,W-152,py+PADDLE_H/2);
    txt(ren,fS,"A=Confirm  B=Back  D-Pad Left/Right=Cycle",GREY,W/2,H-68);
}

// ── Main ──────────────────────────────────────────────────────────────────────
int main(){
    tty.open("/dev/tty1"); srand(time(nullptr));
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init();
    // 2048 buffer fixes ALSA underrun (was 512 — too small)
    if(Mix_OpenAudio(44100,AUDIO_S16LSB,1,2048)<0)
        log("Audio: "+std::string(Mix_GetError()));

    SDL_Window*   win=SDL_CreateWindow("",0,0,W,H,SDL_WINDOW_SHOWN);
    SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);

    TTF_Font* fBig  =TTF_OpenFont(FONT,52);
    TTF_Font* fMed  =TTF_OpenFont(FONT,34);
    TTF_Font* fSml  =TTF_OpenFont(FONT,22);
    TTF_Font* fScore=TTF_OpenFont(FONT,80);

    Mix_Chunk* sndPad =tone(480,55);
    Mix_Chunk* sndWall=tone(280,45);
    Mix_Chunk* sndScr =tone(160,300,0.8f);
    Mix_Chunk* sndWin =tone(880,500);
    Mix_Chunk* sndMnu =tone(600,40,0.6f);
    auto play=[](Mix_Chunk* c){ if(c) Mix_PlayChannel(-1,c,0); };

    SDL_Joystick* j1=nullptr,*j2=nullptr;
    int nJoy=SDL_NumJoysticks();
    if(nJoy>0){ j1=SDL_JoystickOpen(0); log("J1:"+std::string(SDL_JoystickName(j1))); }
    if(nJoy>1){ j2=SDL_JoystickOpen(1); log("J2:"+std::string(SDL_JoystickName(j2))); }

    // Confirmed mapping
    const int A=1,B=0,SEL=12,STA=13;
    const int DU=8,DD=9,DL=10,DR=11;
    const int ALY=1,ARY=3;

    leds.init();

    Paddle p1{},p2{}; Ball ball{};
    resetGame(p1,p2,ball);

    Screen screen=Screen::MAIN_MENU;
    Mode   mode  =Mode::ONE_PLAYER;
    int    mSel=0, p1ci=0, p2ci=1, cCur=0;
    bool   running=true;
    bool   p1U=false,p1D=false,p2U=false,p2D=false;

    std::vector<Particle> parts;
    auto spark=[&](float x,float y,SDL_Color col){
        for(int i=0;i<28;i++){
            float a=(rand()%628)/100.f,spd=60+rand()%200;
            parts.push_back({x,y,cosf(a)*spd,sinf(a)*spd,1.f,
                {(Uint8)std::min(255,(int)col.r+rand()%60-30),
                 (Uint8)std::min(255,(int)col.g+rand()%60-30),
                 (Uint8)std::min(255,(int)col.b+rand()%60-30),255}});
        }
    };

    auto applyLEDs=[&](){
        leds.setResting(PALETTE[p1ci].lr,PALETTE[p1ci].lg,PALETTE[p1ci].lb,
                        PALETTE[p2ci].lr,PALETTE[p2ci].lg,PALETTE[p2ci].lb);
    };
    applyLEDs();

    Uint32 last=SDL_GetTicks();
    while(running){
        Uint32 now=SDL_GetTicks();
        float dt=(now-last)/1000.f; if(dt>0.05f)dt=0.05f; last=now;

        // ── Events ────────────────────────────────────────────────────────────
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            if(e.type==SDL_QUIT){ running=false; break; }

            // Keyboard
            if(e.type==SDL_KEYDOWN||e.type==SDL_KEYUP){
                bool dn=(e.type==SDL_KEYDOWN);
                switch(e.key.keysym.sym){
                    case SDLK_w:case SDLK_UP:    if(screen==Screen::PLAYING)p1U=dn; break;
                    case SDLK_s:case SDLK_DOWN:  if(screen==Screen::PLAYING)p1D=dn; break;
                    case SDLK_ESCAPE: running=false; break;
                }
            }

            // Axes
            if(e.type==SDL_JOYAXISMOTION&&screen==Screen::PLAYING){
                if(e.jaxis.axis==ALY){ p1U=e.jaxis.value<-10000;p1D=e.jaxis.value>10000; }
                if(e.jaxis.axis==ARY){ p2U=e.jaxis.value<-10000;p2D=e.jaxis.value>10000; }
            }

            // Hat fallback
            if(e.type==SDL_JOYHATMOTION&&e.jhat.hat==0){
                Uint8 h=e.jhat.value;
                if(screen==Screen::PLAYING){ p1U=(h&SDL_HAT_UP)!=0;p1D=(h&SDL_HAT_DOWN)!=0; }
                else {
                    int n=(screen==Screen::PAUSED)?3:2;
                    if(h&SDL_HAT_UP)  { mSel=(mSel-1+n)%n;play(sndMnu); }
                    if(h&SDL_HAT_DOWN){ mSel=(mSel+1)%n;  play(sndMnu); }
                    if(screen==Screen::COLOR_SELECT){
                        int& ci=(cCur==0||mode==Mode::ONE_PLAYER)?p1ci:p2ci;
                        if(h&SDL_HAT_LEFT) { ci=(ci-1+NCOLORS)%NCOLORS;play(sndMnu); }
                        if(h&SDL_HAT_RIGHT){ ci=(ci+1)%NCOLORS;         play(sndMnu); }
                    }
                }
            }

            // Buttons
            if(e.type==SDL_JOYBUTTONDOWN||e.type==SDL_JOYBUTTONUP){
                int btn=e.jbutton.button; bool dn=(e.type==SDL_JOYBUTTONDOWN);
                if(dn) log("BTN "+std::to_string(btn));

                // DPad movement + menu nav
                if(btn==DU){ p1U=dn; if(dn&&screen!=Screen::PLAYING&&screen!=Screen::COLOR_SELECT){ int n=(screen==Screen::PAUSED)?3:2;mSel=(mSel-1+n)%n;play(sndMnu); } }
                if(btn==DD){ p1D=dn; if(dn&&screen!=Screen::PLAYING&&screen!=Screen::COLOR_SELECT){ int n=(screen==Screen::PAUSED)?3:2;mSel=(mSel+1)%n;play(sndMnu); } }
                if(btn==DL&&dn&&screen==Screen::COLOR_SELECT){ int& ci=(cCur==0||mode==Mode::ONE_PLAYER)?p1ci:p2ci; ci=(ci-1+NCOLORS)%NCOLORS;play(sndMnu); }
                if(btn==DR&&dn&&screen==Screen::COLOR_SELECT){ int& ci=(cCur==0||mode==Mode::ONE_PLAYER)?p1ci:p2ci; ci=(ci+1)%NCOLORS;play(sndMnu); }

                if(!dn) continue;

                // Start = pause toggle
                if(btn==STA){
                    if(screen==Screen::PLAYING){ screen=Screen::PAUSED;mSel=0;play(sndMnu); }
                    else if(screen==Screen::PAUSED){ screen=Screen::PLAYING;play(sndMnu); }
                }

                // A / Select = confirm
                if(btn==A||btn==SEL){ play(sndMnu);
                    if(screen==Screen::MAIN_MENU){
                        if(mSel==0){ screen=Screen::MODE_SELECT;mSel=0; }
                        else running=false;
                    }
                    else if(screen==Screen::MODE_SELECT){
                        mode=(mSel==0)?Mode::ONE_PLAYER:Mode::TWO_PLAYER;
                        cCur=0; p2ci=(p1ci+1)%NCOLORS;
                        screen=Screen::COLOR_SELECT;
                    }
                    else if(screen==Screen::COLOR_SELECT){
                        if(mode==Mode::TWO_PLAYER&&cCur==0){
                            cCur=1; if(p2ci==p1ci)p2ci=(p1ci+1)%NCOLORS;
                        } else {
                            applyLEDs(); resetGame(p1,p2,ball);
                            screen=Screen::PLAYING;
                        }
                    }
                    else if(screen==Screen::PAUSED){
                        if(mSel==0)      screen=Screen::PLAYING;
                        else if(mSel==1){ resetGame(p1,p2,ball);screen=Screen::PLAYING; }
                        else             running=false;
                    }
                    else if(screen==Screen::GAME_OVER){
                        if(mSel==0){ resetGame(p1,p2,ball);screen=Screen::PLAYING; }
                        else        running=false;
                    }
                }

                // B = back
                if(btn==B){ play(sndMnu);
                    if(screen==Screen::MODE_SELECT)    { screen=Screen::MAIN_MENU;mSel=0; }
                    else if(screen==Screen::COLOR_SELECT){
                        if(mode==Mode::TWO_PLAYER&&cCur==1) cCur=0;
                        else { screen=Screen::MODE_SELECT;mSel=0; }
                    }
                    else if(screen==Screen::PAUSED)    screen=Screen::PLAYING;
                }
            }
        }

        // ── Physics ───────────────────────────────────────────────────────────
        if(screen==Screen::PLAYING){
            p1.dy=0; if(p1U)p1.dy=-PADDLE_SPEED; if(p1D)p1.dy=PADDLE_SPEED;
            p2.dy=0;
            if(mode==Mode::ONE_PLAYER){
                float ctr=p2.y+PADDLE_H/2.f;
                if(ball.dx>0){
                    if(ctr<ball.y-8) p2.dy= PADDLE_SPEED*0.82f;
                    if(ctr>ball.y+8) p2.dy=-PADDLE_SPEED*0.82f;
                }
            } else {
                if(p2U)p2.dy=-PADDLE_SPEED; if(p2D)p2.dy=PADDLE_SPEED;
            }
            p1.y=std::max(0.f,std::min((float)(H-PADDLE_H),p1.y+p1.dy*dt));
            p2.y=std::max(0.f,std::min((float)(H-PADDLE_H),p2.y+p2.dy*dt));
            ball.x+=ball.dx*dt; ball.y+=ball.dy*dt;

            if(ball.y<=0)          { ball.y=0;           ball.dy= fabsf(ball.dy);play(sndWall); }
            if(ball.y>=H-BALL_SIZE){ ball.y=H-BALL_SIZE; ball.dy=-fabsf(ball.dy);play(sndWall); }

            auto hit=[&](Paddle& p,bool isL)->bool{
                if(ball.x<p.x+PADDLE_W&&ball.x+BALL_SIZE>p.x&&ball.y<p.y+PADDLE_H&&ball.y+BALL_SIZE>p.y){
                    ball.dx=isL?fabsf(ball.dx):-fabsf(ball.dx);
                    float hp=((ball.y+BALL_SIZE/2.f)-(p.y+PADDLE_H/2.f))/(PADDLE_H/2.f);
                    ball.dy=hp*ball.speed*0.75f;
                    ball.speed=std::min(ball.speed*BALL_ACCEL,BALL_SPEED_MAX);
                    float mg=sqrtf(ball.dx*ball.dx+ball.dy*ball.dy);
                    ball.dx=ball.dx/mg*ball.speed;ball.dy=ball.dy/mg*ball.speed;
                    ball.x=isL?p.x+PADDLE_W:p.x-BALL_SIZE;
                    play(sndPad);return true;
                }
                return false;
            };
            if(hit(p1,true))  leds.trigL();
            if(hit(p2,false)) leds.trigR();

            if(ball.x+BALL_SIZE<0){ p2.score++;spark(W*.75f,H/2.f,PALETTE[p2ci].col);play(sndScr);leds.trigR();resetBall(ball,1); }
            if(ball.x>W)          { p1.score++;spark(W*.25f,H/2.f,PALETTE[p1ci].col);play(sndScr);leds.trigL();resetBall(ball,-1); }
            if(p1.score>=WINNING_SCORE||p2.score>=WINNING_SCORE){ play(sndWin);screen=Screen::GAME_OVER;mSel=0; }
        }

        for(auto& p:parts){ p.x+=p.vx*dt;p.y+=p.vy*dt;p.vy+=200.f*dt;p.life-=dt*1.5f; }
        parts.erase(std::remove_if(parts.begin(),parts.end(),[](const Particle& p){return p.life<=0;}),parts.end());
        leds.update(dt);

        // ── Render ────────────────────────────────────────────────────────────
        SDL_SetRenderDrawColor(ren,10,10,24,255); SDL_RenderClear(ren);

        SDL_Color c1=PALETTE[p1ci].col, c2=PALETTE[p2ci].col;

        if(screen!=Screen::MAIN_MENU&&screen!=Screen::MODE_SELECT){
            SDL_SetRenderDrawColor(ren,50,50,80,255);
            for(int y=0;y<H;y+=24) SDL_RenderDrawLine(ren,W/2,y,W/2,y+12);
            txt(ren,fScore,std::to_string(p1.score),{c1.r,c1.g,c1.b,110},W/4,80);
            txt(ren,fScore,std::to_string(p2.score),{c2.r,c2.g,c2.b,110},3*W/4,80);
            fillR(ren,(int)p1.x,(int)p1.y,PADDLE_W,PADDLE_H,c1);
            fillR(ren,(int)p2.x,(int)p2.y,PADDLE_W,PADDLE_H,c2);
            fillR(ren,(int)ball.x-3,(int)ball.y-3,BALL_SIZE+6,BALL_SIZE+6,{80,80,80,90});
            fillR(ren,(int)ball.x,(int)ball.y,BALL_SIZE,BALL_SIZE,WHITE);
            for(auto& p:parts){
                Uint8 a=(Uint8)(p.life*255);
                SDL_SetRenderDrawColor(ren,p.col.r,p.col.g,p.col.b,a);
                SDL_Rect pr{(int)p.x,(int)p.y,5,5};SDL_RenderFillRect(ren,&pr);
            }
            std::string hint=(mode==Mode::ONE_PLAYER)
                ?"P1: DPad/L-Stick  |  AI  |  Start=Pause"
                :"P1: DPad/L-Stick  |  P2: R-Stick  |  Start=Pause";
            txt(ren,fSml,hint,DIM,W/2,H-18);
        }

        if(screen==Screen::MAIN_MENU)
            drawMenu(ren,fBig,fMed,fSml,"PONG",{"Play","Exit"},mSel,"DPad + A to select");
        else if(screen==Screen::MODE_SELECT)
            drawMenu(ren,fBig,fMed,fSml,"SELECT MODE",{"1 Player  vs  AI","2 Players"},mSel,"DPad + A  |  B = Back");
        else if(screen==Screen::COLOR_SELECT)
            drawColorPicker(ren,fBig,fMed,fSml,p1ci,p2ci,cCur,mode==Mode::TWO_PLAYER);
        else if(screen==Screen::PAUSED)
            drawMenu(ren,fBig,fMed,fSml,"PAUSED",{"Continue","New Game","Exit"},mSel,"DPad + A  |  B = Continue");
        else if(screen==Screen::GAME_OVER){
            std::string w=(p1.score>=WINNING_SCORE)?"Player 1 Wins!":"Player 2 Wins!";
            SDL_Color wc=(p1.score>=WINNING_SCORE)?c1:c2;
            drawMenu(ren,fBig,fMed,fSml,w,{"New Game","Exit"},mSel,
                std::to_string(p1.score)+"  -  "+std::to_string(p2.score),wc);
        }

        SDL_RenderPresent(ren);
        Uint32 el=SDL_GetTicks()-now; if(el<1000u/FPS) SDL_Delay(1000/FPS-el);
    }

    leds.setL(0,0,0); leds.setR(0,0,0);
    if(j1) SDL_JoystickClose(j1); if(j2) SDL_JoystickClose(j2);
    SDL_free(sndPad->abuf);SDL_free(sndPad); SDL_free(sndWall->abuf);SDL_free(sndWall);
    SDL_free(sndScr->abuf);SDL_free(sndScr); SDL_free(sndWin->abuf); SDL_free(sndWin);
    SDL_free(sndMnu->abuf);SDL_free(sndMnu);
    TTF_CloseFont(fBig);TTF_CloseFont(fMed);TTF_CloseFont(fSml);TTF_CloseFont(fScore);
    SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);
    Mix_CloseAudio();Mix_Quit();TTF_Quit();SDL_Quit();
    tty.close(); return 0;
}