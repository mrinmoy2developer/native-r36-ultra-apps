#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include <cmath>
#include <algorithm>

const int W = 720, H = 720;
const char* FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";

const SDL_Color WHITE  = {255,255,255,255};
const SDL_Color YELLOW = {255,220,50,255};
const SDL_Color GREEN  = {80,220,100,255};
const SDL_Color CYAN   = {80,200,220,255};
const SDL_Color GREY   = {140,140,140,255};
const SDL_Color DIM    = {60,60,80,255};
const SDL_Color ORANGE = {255,160,40,255};
const SDL_Color RED    = {220,80,80,255};
const SDL_Color PURPLE = {180,100,220,255};
const SDL_Color BG     = {10,10,24,255};

// ── Input kinds ───────────────────────────────────────────────────────────────
enum class Kind { BUTTON, AXIS_POS, AXIS_NEG, HAT };
struct Binding {
    Kind kind; int index; int value;
    std::string desc() const {
        switch(kind){
            case Kind::BUTTON:   return "button,"   + std::to_string(index);
            case Kind::AXIS_POS: return "axis_pos," + std::to_string(index);
            case Kind::AXIS_NEG: return "axis_neg," + std::to_string(index);
            case Kind::HAT:      return "hat,"      + std::to_string(index) + "," + std::to_string(value);
        }
        return "?";
    }
    std::string pretty() const {
        switch(kind){
            case Kind::BUTTON:   return "BTN "  + std::to_string(index);
            case Kind::AXIS_POS: return "AXIS " + std::to_string(index) + " [+]";
            case Kind::AXIS_NEG: return "AXIS " + std::to_string(index) + " [-]";
            case Kind::HAT:      return "HAT "  + std::to_string(index) + " =" + std::to_string(value);
        }
        return "?";
    }
};

// ── Action groups ─────────────────────────────────────────────────────────────
struct Action {
    std::string key;
    std::string prompt;   // large label
    std::string icon;     // small icon in sidebar
    std::string group;    // for section headers
    SDL_Color   color;
};

const std::vector<Action> ACTIONS = {
    // Face buttons
    {"btn_a",       "A  Button",          "A",   "FACE",     {80, 220,100,255}},
    {"btn_b",       "B  Button",          "B",   "FACE",     {220, 80, 80,255}},
    {"btn_x",       "X  Button",          "X",   "FACE",     {80, 150,220,255}},
    {"btn_y",       "Y  Button",          "Y",   "FACE",     {220,180, 50,255}},
    // Shoulder
    {"btn_l1",      "L1  Shoulder",       "L1",  "SHOULDER", CYAN},
    {"btn_l2",      "L2  Trigger",        "L2",  "SHOULDER", CYAN},
    {"btn_r1",      "R1  Shoulder",       "R1",  "SHOULDER", PURPLE},
    {"btn_r2",      "R2  Trigger",        "R2",  "SHOULDER", PURPLE},
    // D-pad
    {"dpad_up",     "D-Pad  UP",          "D^",  "DPAD",     YELLOW},
    {"dpad_down",   "D-Pad  DOWN",        "Dv",  "DPAD",     YELLOW},
    {"dpad_left",   "D-Pad  LEFT",        "D<",  "DPAD",     YELLOW},
    {"dpad_right",  "D-Pad  RIGHT",       "D>",  "DPAD",     YELLOW},
    // Meta
    {"btn_select",  "SELECT  Button",     "SEL", "META",     GREY},
    {"btn_start",   "START  Button",      "STA", "META",     GREEN},
    {"btn_function","FUNCTION  Button",   "FN",  "META",     ORANGE},
    // Left stick axes
    {"ls_up",       "Left Stick  UP",     "LS^", "L-STICK",  CYAN},
    {"ls_down",     "Left Stick  DOWN",   "LSv", "L-STICK",  CYAN},
    {"ls_left",     "Left Stick  LEFT",   "LS<", "L-STICK",  CYAN},
    {"ls_right",    "Left Stick  RIGHT",  "LS>", "L-STICK",  CYAN},
    {"btn_l3",      "Left Stick  CLICK",  "L3",  "L-STICK",  CYAN},
    // Right stick axes
    {"rs_up",       "Right Stick  UP",    "RS^", "R-STICK",  PURPLE},
    {"rs_down",     "Right Stick  DOWN",  "RSv", "R-STICK",  PURPLE},
    {"rs_left",     "Right Stick  LEFT",  "RS<", "R-STICK",  PURPLE},
    {"rs_right",    "Right Stick  RIGHT", "RS>", "R-STICK",  PURPLE},
    {"btn_r3",      "Right Stick  CLICK", "R3",  "R-STICK",  PURPLE},
};

// ── Helpers ───────────────────────────────────────────────────────────────────
static std::ofstream tty;
void log(const std::string& s){ tty << s << "\n"; tty.flush(); }

void fillRect(SDL_Renderer* r, int x,int y,int w,int h, SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    SDL_Rect rect{x,y,w,h};
    SDL_RenderFillRect(r,&rect);
}
void outlineRect(SDL_Renderer* r, int x,int y,int w,int h, SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    SDL_Rect rect{x,y,w,h};
    SDL_RenderDrawRect(r,&rect);
}

void drawText(SDL_Renderer* ren, TTF_Font* font, const std::string& s,
              SDL_Color c, int x, int y, bool centre=true){
    if(s.empty()) return;
    SDL_Surface* surf=TTF_RenderText_Blended(font,s.c_str(),c);
    if(!surf) return;
    SDL_Texture* tex=SDL_CreateTextureFromSurface(ren,surf);
    SDL_Rect r{centre?x-surf->w/2:x, centre?y-surf->h/2:y, surf->w, surf->h};
    SDL_RenderCopy(ren,tex,nullptr,&r);
    SDL_FreeSurface(surf); SDL_DestroyTexture(tex);
}

Mix_Chunk* makeTone(int hz, int ms, float vol=1.0f){
    int n=44100*ms/1000;
    // Stereo: 2 channels * 2 bytes = 4 bytes per frame
    Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* buf=(Uint8*)SDL_malloc(n*4);
    c->allocated=1;c->abuf=buf;c->alen=n*4;c->volume=(int)(128*vol);
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f, env=1.f-(float)i/n;
        Sint16 s=(Sint16)(env*28000*sinf(2.f*M_PI*hz*t));
        // Left channel
        buf[i*4+0]=s&0xFF;buf[i*4+1]=(s>>8)&0xFF;
        // Right channel (same)
        buf[i*4+2]=s&0xFF;buf[i*4+3]=(s>>8)&0xFF;
    }
    return c;
}
Mix_Chunk* makeChime(){
    int n=44100*35/100;
    Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* buf=(Uint8*)SDL_malloc(n*4);
    c->allocated=1;c->abuf=buf;c->alen=n*4;c->volume=110;
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f, env=1.f-(float)i/n;
        int hz=(i<n/2)?523:784;
        Sint16 s=(Sint16)(env*26000*sinf(2.f*M_PI*hz*t));
        buf[i*4+0]=s&0xFF;buf[i*4+1]=(s>>8)&0xFF;
        buf[i*4+2]=s&0xFF;buf[i*4+3]=(s>>8)&0xFF;
    }
    return c;
}
Mix_Chunk* makeFanfare(){
    // C-E-G ascending
    int n=44100*6/10;
    Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* buf=(Uint8*)SDL_malloc(n*4);
    c->allocated=1;c->abuf=buf;c->alen=n*4;c->volume=120;
    int freqs[]={523,659,784};
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f, env=1.f-(float)i/n;
        int seg=i/(n/3), hz=freqs[std::min(seg,2)];
        Sint16 s=(Sint16)(env*26000*sinf(2.f*M_PI*hz*t));
        buf[i*4+0]=s&0xFF;buf[i*4+1]=(s>>8)&0xFF;
        buf[i*4+2]=s&0xFF;buf[i*4+3]=(s>>8)&0xFF;
    }
    return c;
}

// ── Sidebar ───────────────────────────────────────────────────────────────────
void drawSidebar(SDL_Renderer* ren, TTF_Font* fTin,
                 const std::vector<Action>& actions,
                 const std::map<std::string,Binding>& done, int current){
    const int sx=W-160, sy=75, rH=24;
    fillRect(ren,sx-8,sy-4,168,(int)actions.size()*rH+12,{18,18,40,230});
    outlineRect(ren,sx-8,sy-4,168,(int)actions.size()*rH+12,DIM);

    std::string lastGroup;
    int row=0;
    for(int i=0;i<(int)actions.size();i++){
        const auto& a=actions[i];
        // Group label
        if(a.group!=lastGroup){
            lastGroup=a.group;
            // thin line
            SDL_SetRenderDrawColor(ren,60,60,90,255);
            SDL_RenderDrawLine(ren,sx-8,sy+row*rH-2,sx+158,sy+row*rH-2);
        }
        SDL_Color col;
        std::string pfx;
        if(done.count(a.key)){  col=GREEN;  pfx="+ "; }
        else if(i==current){    col=YELLOW; pfx="> "; }
        else{                   col=DIM;    pfx="  "; }
        drawText(ren,fTin,pfx+a.icon,col,sx,sy+row*rH+11,false);
        row++;
    }
}

// ── Progress bar ──────────────────────────────────────────────────────────────
void drawProgress(SDL_Renderer* ren, int done, int total){
    int bx=20,by=H-38,bw=W-40,bh=18;
    fillRect(ren,bx,by,bw,bh,DIM);
    if(total>0) fillRect(ren,bx,by,(int)((float)bw*done/total),bh,GREEN);
    outlineRect(ren,bx,by,bw,bh,GREY);
    // percentage text inside bar
}

// ── Group colour ──────────────────────────────────────────────────────────────
SDL_Color groupColor(const std::string& g){
    if(g=="FACE")     return SDL_Color{220,220,80,255};
    if(g=="SHOULDER") return CYAN;
    if(g=="DPAD")     return YELLOW;
    if(g=="META")     return GREY;
    if(g=="L-STICK")  return CYAN;
    if(g=="R-STICK")  return PURPLE;
    return WHITE;
}

// ── Save ──────────────────────────────────────────────────────────────────────
void saveMapping(const std::map<std::string,Binding>& m, const std::string& path){
    std::ofstream f(path);
    f<<"# Controller mapping - generated by mapper\n";
    f<<"# Format: action=type,index[,hat_value]\n\n";
    // Write in action order
    for(auto& a:ACTIONS){
        if(m.count(a.key))
            f<<a.key<<"="<<m.at(a.key).desc()<<"\n";
        else
            f<<"#"<<a.key<<"=unmapped\n";
    }
    f.close();
}

// ── Main ──────────────────────────────────────────────────────────────────────
int main(){
    tty.open("/dev/tty1");
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init();
    Mix_OpenAudio(44100,MIX_DEFAULT_FORMAT,2,1024);

    SDL_Window* win=SDL_CreateWindow("",0,0,W,H,SDL_WINDOW_SHOWN);
    SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);

    TTF_Font* fBig=TTF_OpenFont(FONT,46);
    TTF_Font* fMed=TTF_OpenFont(FONT,30);
    TTF_Font* fSml=TTF_OpenFont(FONT,20);
    TTF_Font* fTin=TTF_OpenFont(FONT,15);

    Mix_Chunk* sndOk   = makeChime();
    Mix_Chunk* sndBad  = makeTone(180,200,0.7f);
    Mix_Chunk* sndSkip = makeTone(380,90,0.5f);
    Mix_Chunk* sndDone = makeFanfare();
    Mix_Chunk* sndTick = makeTone(900,25,0.3f);

    SDL_Joystick* joy=nullptr;
    std::string joyName="No joystick found";
    if(SDL_NumJoysticks()>0){
        joy=SDL_JoystickOpen(0);
        joyName=SDL_JoystickName(joy);
        log("Joystick: "+joyName);
        log("Buttons: "+std::to_string(SDL_JoystickNumButtons(joy)));
        log("Axes: "+std::to_string(SDL_JoystickNumAxes(joy)));
        log("Hats: "+std::to_string(SDL_JoystickNumHats(joy)));
    }

    std::map<std::string,Binding> mapped;
    std::map<int,Sint16> axisBase;
    const int AXIS_THRESH=12000;

    int cur=0;
    bool waitRelease=false;

    float flashTimer=0; SDL_Color flashCol=GREEN; std::string flashMsg;
    float pulseT=0;     // for animated prompt pulse
    bool allDone=false;

    enum class Phase { INTRO, MAPPING, SAVED };
    Phase phase=Phase::INTRO;
    float introTimer=4.0f;
    float doneTimer=0;

    Uint32 lastTime=SDL_GetTicks();
    bool running=true;

    while(running){
        Uint32 now=SDL_GetTicks();
        float dt=(now-lastTime)/1000.f;
        if(dt>0.05f)dt=0.05f;
        lastTime=now;

        flashTimer=std::max(0.f,flashTimer-dt);
        pulseT+=dt;
        if(phase==Phase::INTRO)   introTimer-=dt;
        if(phase==Phase::SAVED)   doneTimer+=dt;
        if(phase==Phase::INTRO && introTimer<=0) phase=Phase::MAPPING;
        if(phase==Phase::SAVED  && doneTimer>5)  running=false;

        // Advance past already-mapped
        while(cur<(int)ACTIONS.size() && mapped.count(ACTIONS[cur].key)) cur++;
        if(cur>=(int)ACTIONS.size() && !allDone){
            allDone=true;
            saveMapping(mapped,"/roms/controller_map.cfg");
            Mix_PlayChannel(-1,sndDone,0);
            phase=Phase::SAVED;
        }

        // ── Events ───────────────────────────────────────────────────────────
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            if(e.type==SDL_QUIT){running=false;break;}
            if(e.type==SDL_KEYDOWN){
                if(e.key.keysym.sym==SDLK_q){running=false;break;}
                // Skip with keyboard space
                if(e.key.keysym.sym==SDLK_SPACE && phase==Phase::MAPPING && cur<(int)ACTIONS.size()){
                    Mix_PlayChannel(-1,sndSkip,0);
                    flashMsg="Skipped"; flashCol=ORANGE; flashTimer=1.0f;
                    cur++; waitRelease=false;
                }
            }
            if(phase!=Phase::MAPPING) continue;
            if(cur>=(int)ACTIONS.size()) continue;

            // Wait for release between inputs
            if(waitRelease){
                if(e.type==SDL_JOYBUTTONUP)   waitRelease=false;
                if(e.type==SDL_JOYAXISMOTION && abs(e.jaxis.value)<AXIS_THRESH/2) waitRelease=false;
                if(e.type==SDL_JOYHATMOTION  && e.jhat.value==SDL_HAT_CENTERED)   waitRelease=false;
                continue;
            }

            Binding b{}; bool got=false;

            if(e.type==SDL_JOYBUTTONDOWN){
                b={Kind::BUTTON,e.jbutton.button,0}; got=true;
                log("BTN "+std::to_string(e.jbutton.button)+" -> "+ACTIONS[cur].key);
            }
            else if(e.type==SDL_JOYAXISMOTION){
                int ax=e.jaxis.axis;
                Sint16 base=axisBase.count(ax)?axisBase[ax]:0;
                Sint16 val=e.jaxis.value;
                if(!axisBase.count(ax)&&abs(val)<AXIS_THRESH){ axisBase[ax]=val; }
                if(val-base> AXIS_THRESH){ b={Kind::AXIS_POS,ax,0}; got=true; log("AXIS "+std::to_string(ax)+" + -> "+ACTIONS[cur].key); }
                if(val-base<-AXIS_THRESH){ b={Kind::AXIS_NEG,ax,0}; got=true; log("AXIS "+std::to_string(ax)+" - -> "+ACTIONS[cur].key); }
            }
            else if(e.type==SDL_JOYHATMOTION && e.jhat.value!=SDL_HAT_CENTERED){
                b={Kind::HAT,e.jhat.hat,e.jhat.value}; got=true;
                log("HAT "+std::to_string(e.jhat.hat)+" val="+std::to_string(e.jhat.value)+" -> "+ACTIONS[cur].key);
            }

            if(got){
                // Duplicate check
                bool dup=false;
                for(auto& [k,ex]:mapped){
                    if(ex.kind==b.kind&&ex.index==b.index&&ex.value==b.value){
                        flashMsg="Already used for: "+k; flashCol=RED; flashTimer=1.8f;
                        Mix_PlayChannel(-1,sndBad,0); dup=true; break;
                    }
                }
                if(!dup){
                    mapped[ACTIONS[cur].key]=b;
                    flashMsg=ACTIONS[cur].prompt+" = "+b.pretty();
                    flashCol=GREEN; flashTimer=1.0f;
                    Mix_PlayChannel(-1,sndOk,0);
                    waitRelease=true; cur++;
                }
            }
        }

        // ── Render ───────────────────────────────────────────────────────────
        fillRect(ren,0,0,W,H,BG);

        // ── INTRO ─────────────────────────────────────────────────────────────
        if(phase==Phase::INTRO){
            // Animated background strips
            for(int i=0;i<6;i++){
                float t=fmodf(pulseT*0.3f+(float)i/6.f,1.f);
                Uint8 a=(Uint8)(sinf(t*M_PI)*40);
                fillRect(ren,0,(int)(i*(H/6.f)),W,(int)(H/6.f),{40,40,100,(Uint8)a});
            }
            drawText(ren,fBig,"CONTROLLER MAPPER",YELLOW,W/2,H/2-140);
            outlineRect(ren,60,H/2-100,W-120,200,{60,60,100,255});
            fillRect(ren,60,H/2-100,W-120,200,{20,20,50,200});
            drawText(ren,fMed,"Press each input when prompted",WHITE,W/2,H/2-55);
            drawText(ren,fMed,"Hold still = skip axis detection",GREY,W/2,H/2-10);
            drawText(ren,fSml,"SPACE or keyboard = skip optional",ORANGE,W/2,H/2+40);
            drawText(ren,fSml,"Mapping saved to: /roms/controller_map.cfg",CYAN,W/2,H/2+80);
            // Countdown
            int secs=(int)ceilf(introTimer);
            std::string ct=std::to_string(secs)+"...";
            drawText(ren,fMed,ct,DIM,W/2,H/2+150);
            drawText(ren,fSml,"Detected: "+joyName,GREY,W/2,H-30);
        }

        // ── MAPPING ───────────────────────────────────────────────────────────
        else if(phase==Phase::MAPPING){
            // Top bar
            fillRect(ren,0,0,W,68,{18,18,50,255});
            drawText(ren,fMed,"CONTROLLER MAPPER",CYAN,W/2,36);

            // Step counter top-right
            std::string step=std::to_string(mapped.size())+"/"+std::to_string(ACTIONS.size());
            drawText(ren,fSml,step,GREY,W-195,20,false);

            // Sidebar
            drawSidebar(ren,fTin,ACTIONS,mapped,cur);

            if(cur<(int)ACTIONS.size()){
                const Action& act=ACTIONS[cur];
                SDL_Color gc=groupColor(act.group);

                // Group badge
                fillRect(ren,20,75,130,32,{25,25,55,255});
                outlineRect(ren,20,75,130,32,gc);
                drawText(ren,fSml,act.group,gc,85,91);

                float pulse=0.5f+0.5f*sinf(pulseT*3.f);

                // Icon panel (left, square)
                int ipx=30, ipy=120, ips=160;
                fillRect(ren,ipx,ipy,ips,ips,{(Uint8)(gc.r/5),(Uint8)(gc.g/5),(Uint8)(gc.b/5),220});
                SDL_SetRenderDrawColor(ren,
                    (Uint8)(gc.r*0.5f+gc.r*0.5f*pulse),
                    (Uint8)(gc.g*0.5f+gc.g*0.5f*pulse),
                    (Uint8)(gc.b*0.5f+gc.b*0.5f*pulse),255);
                SDL_Rect iconBox{ipx,ipy,ips,ips};
                SDL_RenderDrawRect(ren,&iconBox);
                drawText(ren,fBig,act.icon,gc,ipx+ips/2,ipy+ips/2);

                // Prompt panel (right of icon)
                int ppx=210, ppy=120, ppw=340, pph=160;
                fillRect(ren,ppx,ppy,ppw,pph,{20,20,45,200});
                outlineRect(ren,ppx,ppy,ppw,pph,DIM);
                drawText(ren,fSml,"PRESS THIS:",GREY,ppx+ppw/2,ppy+28);
                // Split prompt into two lines at the double-space
                std::string pr=act.prompt;
                size_t sp=pr.find("  ");
                if(sp!=std::string::npos){
                    drawText(ren,fMed,pr.substr(0,sp),    gc,   ppx+ppw/2,ppy+70);
                    drawText(ren,fBig,pr.substr(sp+2),    WHITE,ppx+ppw/2,ppy+115);
                } else {
                    drawText(ren,fBig,pr,WHITE,ppx+ppw/2,ppy+90);
                }

                // Instructions below both panels
                drawText(ren,fSml,"Press then release to confirm",GREY, W/2-80,300);
                drawText(ren,fSml,"[SPACE] = skip this input",    ORANGE,W/2-80,328);

                // Flash message
                if(flashTimer>0){
                    Uint8 fa=std::min(255,(int)(flashTimer*350));
                    SDL_Color fc=flashCol; fc.a=fa;
                    // Background pill
                    int fw=500,fh=46;
                    fillRect(ren,W/2-fw/2,H/2+90,fw,fh,{20,20,20,fa});
                    outlineRect(ren,W/2-fw/2,H/2+90,fw,fh,{fc.r,fc.g,fc.b,(Uint8)(fa/2)});
                    drawText(ren,fMed,flashMsg,fc,W/2,H/2+113);
                }
            }

            // Progress bar
            drawProgress(ren,(int)mapped.size(),(int)ACTIONS.size());
            // Pct text
            int pct=(ACTIONS.size()>0)?(int)(100.f*mapped.size()/ACTIONS.size()):0;
            drawText(ren,fTin,std::to_string(pct)+"%",GREEN,W/2,H-29);
        }

        // ── SAVED ─────────────────────────────────────────────────────────────
        else if(phase==Phase::SAVED){
            // Animated green sweep
            float sweep=std::min(1.f,doneTimer*0.8f);
            fillRect(ren,0,0,(int)(W*sweep),H,{0,30,5,255});

            drawText(ren,fBig,"ALL DONE!",GREEN,W/2,60);
            drawText(ren,fMed,"Saved to /roms/controller_map.cfg",CYAN,W/2,120);
            drawText(ren,fSml,std::to_string(mapped.size())+" of "+
                std::to_string(ACTIONS.size())+" inputs mapped",WHITE,W/2,165);

            // Summary table
            int col1x=30, col2x=280, rowH=24, sy=210;
            fillRect(ren,20,sy-10,680,(int)ACTIONS.size()*rowH+20,{15,25,15,220});
            outlineRect(ren,20,sy-10,680,(int)ACTIONS.size()*rowH+20,GREEN);

            for(int i=0;i<(int)ACTIONS.size();i++){
                const auto& a=ACTIONS[i];
                SDL_Color lc=mapped.count(a.key)?GREEN:RED;
                std::string val=mapped.count(a.key)?mapped.at(a.key).pretty():"-- unmapped --";
                drawText(ren,fTin,a.key,lc,col1x,sy+i*rowH+11,false);
                drawText(ren,fTin,val, lc,col2x,sy+i*rowH+11,false);
            }

            int remaining=(int)(5-doneTimer);
            drawText(ren,fSml,"Closing in "+std::to_string(std::max(0,remaining))+"s",DIM,W/2,H-25);
        }

        SDL_RenderPresent(ren);
    }

    // Cleanup
    if(joy) SDL_JoystickClose(joy);
    SDL_free(sndOk->abuf);   SDL_free(sndOk);
    SDL_free(sndBad->abuf);  SDL_free(sndBad);
    SDL_free(sndSkip->abuf); SDL_free(sndSkip);
    SDL_free(sndDone->abuf); SDL_free(sndDone);
    SDL_free(sndTick->abuf); SDL_free(sndTick);
    TTF_CloseFont(fBig); TTF_CloseFont(fMed);
    TTF_CloseFont(fSml); TTF_CloseFont(fTin);
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win);
    Mix_CloseAudio(); Mix_Quit(); TTF_Quit(); SDL_Quit();
    tty.close();
    return 0;
}