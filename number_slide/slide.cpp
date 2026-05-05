#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <fstream>
#include <string>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <vector>
#include <algorithm>
#include <tuple>

// ── Constants ─────────────────────────────────────────────────────────────────
const int   W    = 720, H = 720, FPS = 60;
const float ANIM_DUR  = 0.11f;   // slide animation seconds
const float POP_DUR   = 0.18f;   // merge pop seconds
const char* FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";

// Confirmed controller mapping
const int BTN_A=1,BTN_B=0,BTN_SEL=12,BTN_STA=13;
const int BTN_DU=8,BTN_DD=9,BTN_DL=10,BTN_DR=11;
const int AXIS_LY=1, AXIS_LX=0;

// ── Colours ───────────────────────────────────────────────────────────────────
const SDL_Color WHITE  = {255,255,255,255};
const SDL_Color YELLOW = {255,220,50,255};
const SDL_Color GREY   = {150,150,150,255};
const SDL_Color DIM    = {55,55,75,255};

// Tile colours per power level (1-indexed exponent)
const SDL_Color TCOL[] = {
    {255,235,180,255}, // 1  warm cream
    {255,210, 60,255}, // 2  golden yellow
    {255,160, 20,255}, // 3  vivid orange
    {255,100, 20,255}, // 4  deep orange
    {240, 50, 50,255}, // 5  vivid red
    {210, 30,110,255}, // 6  hot pink/crimson
    {160, 40,220,255}, // 7  vivid purple
    { 80, 80,240,255}, // 8  electric blue
    { 20,180,240,255}, // 9  bright cyan
    { 20,220,140,255}, // 10 bright teal
    {120,240, 60,255}, // 11 lime green
    {255,215,  0,255}, // 12 gold  (win)
    {255,255,180,255}, // 13 pale gold
    {255,255,255,255}, // 14 white
};
const int NTCOL=(int)(sizeof(TCOL)/sizeof(TCOL[0]));

SDL_Color tileTextCol(int lev){
    // Dark text only on very light tiles (level 1=cream)
    if(lev==1) return SDL_Color{100,80,50,255};
    return WHITE;
}
SDL_Color dimCol(SDL_Color c,float a){ return {c.r,c.g,c.b,(Uint8)(c.a*a)}; }

// ── Helpers ───────────────────────────────────────────────────────────────────
static std::ofstream tty;
void log(const std::string& s){tty<<s<<"\n";tty.flush();}

void fillR(SDL_Renderer* r,int x,int y,int w,int h,SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    SDL_Rect rc{x,y,w,h};SDL_RenderFillRect(r,&rc);
}
void outR(SDL_Renderer* r,int x,int y,int w,int h,SDL_Color c,int t=1){
    for(int i=0;i<t;i++){SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);SDL_Rect rc{x+i,y+i,w-2*i,h-2*i};SDL_RenderDrawRect(r,&rc);}
}
void txC(SDL_Renderer* r,TTF_Font* f,const std::string& s,SDL_Color c,int x,int y){
    SDL_Surface* sf=TTF_RenderText_Blended(f,s.c_str(),c);if(!sf)return;
    SDL_Texture* tx=SDL_CreateTextureFromSurface(r,sf);
    SDL_Rect rc{x-sf->w/2,y-sf->h/2,sf->w,sf->h};
    SDL_RenderCopy(r,tx,nullptr,&rc);SDL_FreeSurface(sf);SDL_DestroyTexture(tx);
}
void txL(SDL_Renderer* r,TTF_Font* f,const std::string& s,SDL_Color c,int x,int y){
    SDL_Surface* sf=TTF_RenderText_Blended(f,s.c_str(),c);if(!sf)return;
    SDL_Texture* tx=SDL_CreateTextureFromSurface(r,sf);
    SDL_Rect rc{x,y-sf->h/2,sf->w,sf->h};
    SDL_RenderCopy(r,tx,nullptr,&rc);SDL_FreeSurface(sf);SDL_DestroyTexture(tx);
}

// Outlined text — uses TTF_SetFontOutline for a clean single-pass black border
void txCOutlined(SDL_Renderer* r,TTF_Font* f,const std::string& s,
                 SDL_Color fg,int x,int y,int outPx=2){
    if(s.empty()) return;
    SDL_Color black={0,0,0,fg.a};
    // Render outline layer
    TTF_SetFontOutline(f,outPx);
    SDL_Surface* olSf=TTF_RenderText_Blended(f,s.c_str(),black);
    // Render foreground layer (no outline)
    TTF_SetFontOutline(f,0);
    SDL_Surface* fgSf=TTF_RenderText_Blended(f,s.c_str(),fg);
    if(!olSf||!fgSf){if(olSf)SDL_FreeSurface(olSf);if(fgSf)SDL_FreeSurface(fgSf);return;}
    // Blit fg centred onto outline surface (offset by outPx so borders show)
    SDL_Rect dst{outPx,outPx,fgSf->w,fgSf->h};
    SDL_SetSurfaceBlendMode(fgSf,SDL_BLENDMODE_BLEND);
    SDL_BlitSurface(fgSf,nullptr,olSf,&dst);
    SDL_Texture* tex=SDL_CreateTextureFromSurface(r,olSf);
    SDL_Rect rc{x-olSf->w/2,y-olSf->h/2,olSf->w,olSf->h};
    SDL_RenderCopy(r,tex,nullptr,&rc);
    SDL_FreeSurface(olSf);SDL_FreeSurface(fgSf);SDL_DestroyTexture(tex);
}

float easeOut(float t){return 1-(1-t)*(1-t);}
float easeOutElastic(float t){
    if(t<=0)return 0;if(t>=1)return 1;
    return powf(2,-10*t)*sinf((t*10-0.75f)*2.f*M_PI/3.f)+1;
}

std::string fmtNum(long v){
    if(v>=1000000000L)return std::to_string(v/1000000L)+"M";
    if(v>=10000)       return std::to_string(v/1000L)+"K";
    return std::to_string(v);
}

// ── Sound ──────────────────────────────────────────────────────────────────────
// Rich tone with exponential decay + harmonics
Mix_Chunk* mkRich(int hz,int ms,float vol=1.f,float decay=6.f){
    int n=44100*ms/1000; Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b=(Uint8*)SDL_malloc(n*2);
    c->allocated=1;c->abuf=b;c->alen=n*2;c->volume=128;
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f;
        float env=expf(-decay*t);
        float s=0.55f*sinf(2*M_PI*hz*t)
               +0.28f*sinf(2*M_PI*hz*2*t)
               +0.12f*sinf(2*M_PI*hz*3*t)
               +0.05f*sinf(2*M_PI*hz*4*t);
        Sint16 out=(Sint16)(env*28000*vol*s);
        b[i*2]=out&0xFF;b[i*2+1]=(out>>8)&0xFF;
    }
    return c;
}

// Whoosh: noise burst + descending tone sweep layered together
Mix_Chunk* mkWhoosh(float vol=1.f){
    int ms=110, n=44100*ms/1000;
    Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b=(Uint8*)SDL_malloc(n*2);
    c->allocated=1;c->abuf=b;c->alen=n*2;c->volume=128;
    float phase=0;
    unsigned int rng=12345;
    for(int i=0;i<n;i++){
        float prog=(float)i/n;
        // Envelope: sharp attack, smooth decay
        float env=prog<0.08f?(prog/0.08f):expf(-(prog-0.08f)*9.f);
        // White noise (cheap LCG)
        rng=rng*1664525u+1013904223u;
        float noise=((int)rng/2147483648.f); // -1..1 approx
        // Descending tone sweep 420→140 Hz
        float freq=420.f-280.f*prog;
        phase+=2.f*M_PI*freq/44100.f;
        float sweep=sinf(phase);
        // Mix: 55% sweep + 45% noise, both shaped by envelope
        float s=env*(sweep*0.55f+noise*0.45f);
        Sint16 out=(Sint16)(s*26000*vol);
        b[i*2]=out&0xFF; b[i*2+1]=(out>>8)&0xFF;
    }
    return c;
}

// Rising fanfare (C-E-G-C)
Mix_Chunk* mkFanfare(){
    int n=44100*8/10; Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b=(Uint8*)SDL_malloc(n*2);
    c->allocated=1;c->abuf=b;c->alen=n*2;c->volume=128;
    int freqs[]={523,659,784,1047};
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f;
        int seg=std::min((int)(i/(n/4)),3);
        float segT=(float)(i%(n/4))/(n/4);
        float env=expf(-segT*4.f);
        float s=0.6f*sinf(2*M_PI*freqs[seg]*t)+0.3f*sinf(2*M_PI*freqs[seg]*2*t);
        Sint16 out=(Sint16)(env*26000*s);
        b[i*2]=out&0xFF;b[i*2+1]=(out>>8)&0xFF;
    }
    return c;
}

// Descending lose sound
Mix_Chunk* mkLose(){
    int n=44100*6/10; Mix_Chunk* c=(Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b=(Uint8*)SDL_malloc(n*2);
    c->allocated=1;c->abuf=b;c->alen=n*2;c->volume=128;
    for(int i=0;i<n;i++){
        float t=(float)i/44100.f, prog=(float)i/n;
        float env=expf(-prog*3.f);
        float hz=300-prog*180; // descend 300→120
        Sint16 s=(Sint16)(env*26000*(sinf(2*M_PI*hz*t)*0.6f+sinf(2*M_PI*hz*1.5f*t)*0.4f));
        b[i*2]=s&0xFF;b[i*2+1]=(s>>8)&0xFF;
    }
    return c;
}

// Merge pitches (A minor pentatonic scale, 8 levels)
const int MERGE_HZ[]={220,262,330,392,523,659,784,1047};

// ── Game types ────────────────────────────────────────────────────────────────
enum class Screen { MENU, SETUP, PLAYING, PAUSED, WIN, LOSE };

struct LogTile { int val; bool merged; };

// Animation tile - tracks visual state of a moving tile
struct AnimTile {
    long  val;
    float r0,c0,r1,c1;   // start/end grid coords
    float t;              // [0,1] animation progress
    float blinkT;         // [0,1] merge border blink progress
    float alpha;          // [0,1] for new tile spawn
    bool  absorbed;       // moves to dest then fades (was consumed by merge)
    bool  isMerged;       // plays pop when arrives
    bool  isNew;          // fade-in spawn
};

struct GameState {
    int  base=2, gridN=4, winPow=11;
    long score=0, best=0;
    LogTile grid[7][7]={};
};

// ── Best score ────────────────────────────────────────────────────────────────
long loadBest(int base,int N){
    std::ifstream f("/roms/slide_best.txt");int b,n;long s;
    while(f>>b>>n>>s) if(b==base&&n==N)return s;
    return 0;
}
void saveBest(int base,int N,long sc){
    std::vector<std::tuple<int,int,long>> e;
    {std::ifstream f("/roms/slide_best.txt");int b,n;long s;
     while(f>>b>>n>>s) if(!(b==base&&n==N))e.push_back({b,n,s});}
    e.push_back({base,N,sc});
    std::ofstream f("/roms/slide_best.txt");
    for(auto&[b,n,s]:e)f<<b<<" "<<n<<" "<<s<<"\n";
}

// ── Logic ─────────────────────────────────────────────────────────────────────
struct CellMove { int fromR,fromC,toR,toC; long val; bool absorbed,isMerge; };

// Slide a row left, return moves
std::vector<CellMove> slideRowL(LogTile row[],int N,int rowIdx,long& score){
    struct C{int pos;long val;};
    std::vector<C> cells;
    for(int i=0;i<N;i++) if(row[i].val) cells.push_back({i,row[i].val});
    for(int i=0;i<N;i++) row[i]={0,false};

    std::vector<CellMove> moves;
    int write=0; size_t ri=0;
    while(ri<cells.size()){
        if(ri+1<cells.size()&&cells[ri].val==cells[ri+1].val){
            long nv=cells[ri].val*2; score+=nv;
            moves.push_back({rowIdx,cells[ri].pos,  rowIdx,write,nv,  false,true});
            moves.push_back({rowIdx,cells[ri+1].pos,rowIdx,write,cells[ri+1].val,true,false});
            row[write++]={nv,true}; ri+=2;
        } else {
            moves.push_back({rowIdx,cells[ri].pos,rowIdx,write,cells[ri].val,false,false});
            row[write++]={cells[ri].val,false}; ri++;
        }
    }
    return moves;
}

// Full slide in direction (dx,dy): returns all moves
std::vector<CellMove> doSlide(GameState& g,int dx,int dy){
    int N=g.gridN;
    std::vector<CellMove> allMoves;
    for(int r=0;r<N;r++) for(int c=0;c<N;c++) g.grid[r][c].merged=false;

    if(dy==0){ // horizontal
        for(int r=0;r<N;r++){
            LogTile row[7]; for(int c=0;c<N;c++) row[c]=g.grid[r][c];
            std::vector<CellMove> mv;
            if(dx<0){ // left
                mv=slideRowL(row,N,r,g.score);
            } else { // right: reverse, slide, reverse
                LogTile rev[7]; for(int c=0;c<N;c++) rev[c]=row[N-1-c];
                mv=slideRowL(rev,N,r,g.score);
                for(auto& m:mv){m.fromC=N-1-m.fromC;m.toC=N-1-m.toC;}
                for(int c=0;c<N;c++) row[c]=rev[N-1-c];
            }
            for(int c=0;c<N;c++) g.grid[r][c]=row[c];
            for(auto& m:mv) allMoves.push_back(m);
        }
    } else { // vertical: work on columns
        for(int c=0;c<N;c++){
            LogTile col[7]; for(int r=0;r<N;r++) col[r]={g.grid[r][c].val,g.grid[r][c].merged};
            std::vector<CellMove> mv;
            if(dy<0){ // up
                mv=slideRowL(col,N,c,g.score); // treat col index as "row" temporarily
                for(auto& m:mv){m.fromR=m.fromC;m.toR=m.toC;m.fromC=c;m.toC=c;}
            } else { // down: reverse
                LogTile rev[7]; for(int r=0;r<N;r++) rev[r]=col[N-1-r];
                mv=slideRowL(rev,N,c,g.score);
                for(auto& m:mv){
                    m.fromR=N-1-m.fromC;m.toR=N-1-m.toC;
                    m.fromC=c;m.toC=c;
                }
                for(int r=0;r<N;r++) col[r]=rev[N-1-r];
            }
            for(int r=0;r<N;r++){g.grid[r][c].val=col[r].val;g.grid[r][c].merged=col[r].merged;}
            for(auto& m:mv) allMoves.push_back(m);
        }
    }
    return allMoves;
}

bool hasMoved(const std::vector<CellMove>& mv){
    for(auto& m:mv) if(m.fromR!=m.toR||m.fromC!=m.toC||m.isMerge) return true;
    return false;
}

std::vector<std::pair<int,int>> emptyCells(const GameState& g){
    std::vector<std::pair<int,int>> v;
    for(int r=0;r<g.gridN;r++) for(int c=0;c<g.gridN;c++) if(!g.grid[r][c].val) v.push_back({r,c});
    return v;
}
void spawnTile(GameState& g,std::vector<AnimTile>& at){
    auto e=emptyCells(g); if(e.empty())return;
    auto[r,c]=e[rand()%e.size()];
    g.grid[r][c]={g.base,false};
    at.push_back({g.base,(float)r,(float)c,(float)r,(float)c,1.f,0.f,0.f,false,false,true});
}
void newGame(GameState& g,std::vector<AnimTile>& at){
    for(int r=0;r<7;r++)for(int c=0;c<7;c++)g.grid[r][c]={};
    g.score=0; g.best=loadBest(g.base,g.gridN);
    at.clear();
    spawnTile(g,at); spawnTile(g,at);
}

bool hasWon(const GameState& g){
    long t=1;for(int i=0;i<g.winPow;i++)t*=g.base;
    for(int r=0;r<g.gridN;r++)for(int c=0;c<g.gridN;c++)if(g.grid[r][c].val>=t)return true;
    return false;
}
bool hasLost(const GameState& g){
    if(!emptyCells(g).empty())return false;
    int N=g.gridN;
    for(int r=0;r<N;r++)for(int c=0;c<N;c++){
        int v=g.grid[r][c].val;
        if(c+1<N&&g.grid[r][c+1].val==v)return false;
        if(r+1<N&&g.grid[r+1][c].val==v)return false;
    }
    return true;
}

// ── Board geometry ────────────────────────────────────────────────────────────
struct BoardGeo {
    int bx,by,bw,bh,pad,cellW,cellH;
    void cellOrigin(float gr,float gc,float& px,float& py) const {
        px=bx+pad+gc*(cellW+pad);
        py=by+pad+gr*(cellH+pad);
    }
    void cellCenter(float gr,float gc,float& px,float& py) const {
        cellOrigin(gr,gc,px,py); px+=cellW/2.f; py+=cellH/2.f;
    }
};
BoardGeo makeGeo(int N){
    int margin=20,topY=105;
    int bSize=std::min(W-2*margin,H-topY-margin);
    int bx=(W-bSize)/2,by=topY;
    int pad=std::max(5,8-N+4); // tighter padding for larger grids
    int cellW=(bSize-pad*(N+1))/N;
    int cellH=cellW;
    int bh=pad*(N+1)+cellH*N;
    return {bx,by,bSize,bh,pad,cellW,cellH};
}

// Pick font based on string length and cell size
TTF_Font* pickFont(TTF_Font* fL,TTF_Font* fM,TTF_Font* fS,const std::string& s,int cellW){
    int len=(int)s.size();
    // Prefer large font — drop down only when text won't fit
    if(len<=2)               return fL;              // 1-2 digits: always large
    if(len<=3&&cellW>=75)    return fL;              // 3 digits: large if cell big enough
    if(len<=4&&cellW>=65)    return fM;              // 4 chars (e.g. 128K): medium
    if(len<=3)               return fM;              // 3 digits small cell: medium
    return fS;
}

// ── Tile level ────────────────────────────────────────────────────────────────
int tileLevel(long val,int base){
    int lev=0; long t=base; while(t<=val&&lev<NTCOL-1){t*=base;lev++;}
    return lev;
}

// ── Draw tile at pixel pos with scale/alpha ────────────────────────────────────
void drawTileAt(SDL_Renderer* ren,TTF_Font* fL,TTF_Font* fM,TTF_Font* fS,
                long val,float px,float py,int cellW,int cellH,
                float scale,float alpha,int base){
    int lev=tileLevel(val,base);
    SDL_Color col=TCOL[std::min(lev,NTCOL-1)];
    SDL_Color tc=tileTextCol(lev+1);

    int tw=(int)(cellW*scale), th=(int)(cellH*scale);
    int tx=(int)(px-tw/2.f),   ty=(int)(py-th/2.f);

    // Shadow
    Uint8 sha=(Uint8)(40*alpha);
    SDL_SetRenderDrawColor(ren,0,0,0,sha);
    SDL_Rect shR{tx+4,ty+5,tw,th}; SDL_RenderFillRect(ren,&shR);

    // Main tile
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren,col.r,col.g,col.b,(Uint8)(255*alpha));
    SDL_Rect tr{tx,ty,tw,th}; SDL_RenderFillRect(ren,&tr);

    // Top highlight
    SDL_SetRenderDrawColor(ren,255,255,255,(Uint8)(80*alpha));
    SDL_Rect hl{tx,ty,tw,5}; SDL_RenderFillRect(ren,&hl);

    // Number with black outline
    tc.a=(Uint8)(255*alpha);
    std::string lab=fmtNum(val);
    TTF_Font* f=pickFont(fL,fM,fS,lab,tw);
    // Scale outline thickness with cell size
    int outPx=(tw>=120)?3:(tw>=80)?2:1;
    txCOutlined(ren,f,lab,tc,(int)px,(int)py,outPx);
}

// ── Draw board (background grid only) ─────────────────────────────────────────
void drawBoardBg(SDL_Renderer* ren,const BoardGeo& geo,int N){
    // Board background
    fillR(ren,geo.bx-4,geo.by-4,geo.bw+8,geo.bh+8,{30,28,46,255});
    fillR(ren,geo.bx,  geo.by,  geo.bw,  geo.bh,   {40,38,58,255});
    outR(ren,geo.bx,  geo.by,  geo.bw,  geo.bh,   {70,65,95,255},2);
    // Empty cells
    for(int r=0;r<N;r++) for(int c=0;c<N;c++){
        float px,py; geo.cellOrigin(r,c,px,py);
        fillR(ren,(int)px,(int)py,geo.cellW,geo.cellH,{60,56,82,255});
    }
}

// ── Menu ──────────────────────────────────────────────────────────────────────
void drawMenu(SDL_Renderer* ren,TTF_Font* fB,TTF_Font* fM,TTF_Font* fS,
              const std::string& title,const std::vector<std::string>& items,
              int sel,const std::string& sub="",SDL_Color titleCol=YELLOW){
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren,0,0,0,185); SDL_Rect full{0,0,W,H}; SDL_RenderFillRect(ren,&full);
    int ph=88+(int)items.size()*74+36,py=H/2-ph/2-18,px=W/2-255;
    fillR(ren,px,py,510,ph,{20,20,44,250}); outR(ren,px,py,510,ph,{90,90,200,255},2);
    txC(ren,fB,title,titleCol,W/2,py+46);
    if(!sub.empty()) txC(ren,fS,sub,GREY,W/2,py+88);
    int iy=py+(sub.empty()?108:126);
    for(int i=0;i<(int)items.size();i++){
        bool s=(i==sel);
        fillR(ren,W/2-205,iy+i*74-4,410,58,s?SDL_Color{50,50,140,255}:SDL_Color{28,28,58,255});
        if(s)outR(ren,W/2-205,iy+i*74-4,410,58,{140,140,255,255});
        txC(ren,fM,s?"> "+items[i]+" <":items[i],s?WHITE:GREY,W/2,iy+i*74+25);
    }
}

// ── Setup screen ──────────────────────────────────────────────────────────────
void drawSetup(SDL_Renderer* ren,TTF_Font* fB,TTF_Font* fM,TTF_Font* fS,
               int base,int N,int winPow,int row){
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren,0,0,0,195);SDL_Rect f{0,0,W,H};SDL_RenderFillRect(ren,&f);
    fillR(ren,55,50,610,620,{20,20,44,252});outR(ren,55,50,610,620,{90,90,200,255},2);
    txC(ren,fB,"GAME SETUP",YELLOW,W/2,100);
    txC(ren,fS,"Left/Right change  |  Up/Down switch  |  A start  |  B back",GREY,W/2,148);

    long target=1;for(int i=0;i<winPow;i++)target*=base;

    struct R{std::string lbl,val,hint;};
    R rows[]={
        {"Base Block",   std::to_string(base),          "2–6  (new tiles = this value)"},
        {"Grid Size",    std::to_string(N)+"x"+std::to_string(N),"3x3 / 4x4 / 5x5 / 6x6 / 7x7"},
        {"Win Target",   fmtNum(target)+" ("+std::to_string(base)+"^"+std::to_string(winPow)+")",
                         "Left/Right to adjust exponent"},
        {"",             "START",                        ""},
    };

    int sy=200,rh=96;
    for(int i=0;i<4;i++){
        bool s=(i==row);
        int x=85,y=sy+i*rh,w=550,h=82;
        fillR(ren,x,y,w,h,s?SDL_Color{48,48,136,240}:SDL_Color{28,28,58,200});
        outR(ren,x,y,w,h,s?SDL_Color{150,150,255,255}:SDL_Color{65,65,100,200});
        if(i==3){txC(ren,fM,s?"> START <":"START",s?WHITE:GREY,W/2,y+h/2);}
        else {
            txL(ren,fS,rows[i].lbl,s?SDL_Color{200,200,255,255}:GREY,x+16,y+20);
            txC(ren,fM,rows[i].val,s?WHITE:SDL_Color{180,180,190,255},W/2,y+h/2+6);
            if(s)txC(ren,fS,rows[i].hint,SDL_Color{130,130,210,255},W/2,y+h-15);
        }
        if(s&&i<3){
            txC(ren,fM,"<",{130,130,255,255},x+24,y+h/2+6);
            txC(ren,fM,">",{130,130,255,255},x+w-24,y+h/2+6);
        }
    }
}

// ── Main ──────────────────────────────────────────────────────────────────────
int main(){
    tty.open("/dev/tty1"); srand(time(nullptr));
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init(); Mix_OpenAudio(44100,AUDIO_S16LSB,1,2048);

    SDL_Window*   win=SDL_CreateWindow("",0,0,W,H,SDL_WINDOW_SHOWN);
    SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);

    TTF_Font* fBig =TTF_OpenFont(FONT,50);
    TTF_Font* fMed =TTF_OpenFont(FONT,32);
    TTF_Font* fSml =TTF_OpenFont(FONT,20);
    TTF_Font* fTil =TTF_OpenFont(FONT,50); // tile large
    TTF_Font* fTilM=TTF_OpenFont(FONT,36); // tile medium
    TTF_Font* fTilS=TTF_OpenFont(FONT,24); // tile small

    // Sounds
    Mix_Chunk* sndSlide=mkWhoosh(0.85f);
    Mix_Chunk* sndMrg[8];
    for(int i=0;i<8;i++) sndMrg[i]=mkRich(MERGE_HZ[i],120,0.85f,5.f);
    Mix_Chunk* sndMenu =mkRich(600,50,0.5f,12.f);
    Mix_Chunk* sndWin  =mkFanfare();
    Mix_Chunk* sndLose =mkLose();
    auto play=[](Mix_Chunk* c){if(c)Mix_PlayChannel(-1,c,0);};

    SDL_Joystick* joy=nullptr;
    if(SDL_NumJoysticks()>0){joy=SDL_JoystickOpen(0);log("J:"+std::string(SDL_JoystickName(joy)));}

    GameState g; g.base=2;g.gridN=4;g.winPow=11;
    std::vector<AnimTile> animTiles;
    newGame(g,animTiles);

    Screen screen=Screen::MENU;
    int mSel=0,setupRow=0;
    bool running=true,won=false;
    bool animating=false;
    float animT=0;
    bool axisCool=false; float axisCoolT=0;
    int lastMergeLevel=0; // for picking merge pitch

    Uint32 last=SDL_GetTicks();
    while(running){
        Uint32 now=SDL_GetTicks();
        float dt=(now-last)/1000.f;if(dt>0.05f)dt=0.05f;last=now;
        if(axisCool){axisCoolT-=dt;if(axisCoolT<=0)axisCool=false;}

        // ── Advance animation ─────────────────────────────────────────────────
        if(animating){
            animT+=dt;
            float prog=std::min(1.f,animT/ANIM_DUR);
            for(auto& at:animTiles){
                if(!at.isNew) at.t=prog;
                // blink animation for merged tiles (runs after slide arrives)
                if(at.isMerged&&prog>=1.f) at.blinkT=std::min(1.f,at.blinkT+dt/POP_DUR);
                // new tile fade in after slide done
                if(at.isNew) at.alpha=std::min(1.f,at.alpha+dt*5.f);
            }
            if(prog>=1.f){
                animating=false;
                // Remove absorbed tiles
                animTiles.erase(std::remove_if(animTiles.begin(),animTiles.end(),
                    [](const AnimTile& a){return a.absorbed;}),animTiles.end());
            }
        }

        // ── Input ─────────────────────────────────────────────────────────────
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            if(e.type==SDL_QUIT){running=false;break;}
            if(e.type==SDL_KEYDOWN&&e.key.keysym.sym==SDLK_ESCAPE){running=false;break;}

            // Axis slide
            if(e.type==SDL_JOYAXISMOTION&&screen==Screen::PLAYING&&!animating&&!axisCool){
                int dx=0,dy=0;
                if(e.jaxis.axis==AXIS_LX){if(e.jaxis.value<-15000)dx=-1;else if(e.jaxis.value>15000)dx=1;}
                if(e.jaxis.axis==AXIS_LY){if(e.jaxis.value<-15000)dy=-1;else if(e.jaxis.value>15000)dy=1;}
                if(dx||dy){
                    long before=g.score;
                    auto moves=doSlide(g,dx,dy);
                    if(hasMoved(moves)){
                        // Build animTiles from moves
                        animTiles.clear();
                        int maxMergeLevel=0;
                        for(auto& m:moves){
                            int lev=tileLevel(m.val,g.base);
                            if(m.isMerge) maxMergeLevel=std::max(maxMergeLevel,lev);
                            animTiles.push_back({m.val,(float)m.fromR,(float)m.fromC,
                                (float)m.toR,(float)m.toC,0.f,0.f,1.f,
                                m.absorbed,m.isMerge,false});
                        }
                        if(g.score>before){ play(sndMrg[std::min(maxMergeLevel,7)]); }
                        else play(sndSlide);
                        // Spawn new tile
                        spawnTile(g,animTiles);
                        animating=true; animT=0;
                        if(g.score>g.best){g.best=g.score;saveBest(g.base,g.gridN,g.best);}
                        if(!won&&hasWon(g)){won=true;play(sndWin);screen=Screen::WIN;mSel=0;}
                        else if(hasLost(g)){play(sndLose);screen=Screen::LOSE;mSel=0;}
                    }
                    axisCool=true;axisCoolT=0.15f;
                }
            }

            if(e.type==SDL_JOYBUTTONDOWN||e.type==SDL_JOYBUTTONUP){
                int btn=e.jbutton.button;bool dn=(e.type==SDL_JOYBUTTONDOWN);
                if(dn)log("BTN "+std::to_string(btn));

                // DPad slide
                if(dn&&screen==Screen::PLAYING&&!animating){
                    int dx=0,dy=0;
                    if(btn==BTN_DU)dy=-1;if(btn==BTN_DD)dy=1;
                    if(btn==BTN_DL)dx=-1;if(btn==BTN_DR)dx=1;
                    if(dx||dy){
                        long before=g.score;
                        auto moves=doSlide(g,dx,dy);
                        if(hasMoved(moves)){
                            animTiles.clear();
                            int maxLev=0;
                            for(auto& m:moves){
                                if(m.isMerge)maxLev=std::max(maxLev,tileLevel(m.val,g.base));
                                animTiles.push_back({m.val,(float)m.fromR,(float)m.fromC,
                                    (float)m.toR,(float)m.toC,0.f,0.f,1.f,
                                    m.absorbed,m.isMerge,false});
                            }
                            if(g.score>before)play(sndMrg[std::min(maxLev,7)]);
                            else play(sndSlide);
                            spawnTile(g,animTiles);
                            animating=true;animT=0;
                            if(g.score>g.best){g.best=g.score;saveBest(g.base,g.gridN,g.best);}
                            if(!won&&hasWon(g)){won=true;play(sndWin);screen=Screen::WIN;mSel=0;}
                            else if(hasLost(g)){play(sndLose);screen=Screen::LOSE;mSel=0;}
                        }
                    }
                }

                // Setup nav
                if(dn&&screen==Screen::SETUP){
                    if(btn==BTN_DU){setupRow=(setupRow-1+4)%4;play(sndMenu);}
                    if(btn==BTN_DD){setupRow=(setupRow+1)%4;  play(sndMenu);}
                    if((btn==BTN_DL||btn==BTN_DR)&&setupRow<3){
                        int d=(btn==BTN_DL)?-1:1;play(sndMenu);
                        if(setupRow==0)g.base=std::max(2,std::min(6,g.base+d));
                        if(setupRow==1){int ns[]={3,4,5,6,7};int cur=0;
                            for(int i=0;i<5;i++)if(ns[i]==g.gridN)cur=i;
                            cur=std::max(0,std::min(4,cur+d));g.gridN=ns[cur];}
                        if(setupRow==2)g.winPow=std::max(3,std::min(16,g.winPow+d));
                    }
                }

                // Menu nav
                if(dn&&(screen==Screen::MENU||screen==Screen::WIN||screen==Screen::LOSE||screen==Screen::PAUSED)){
                    int n=(screen==Screen::PAUSED)?3:2;
                    if(btn==BTN_DU){mSel=(mSel-1+n)%n;play(sndMenu);}
                    if(btn==BTN_DD){mSel=(mSel+1)%n;  play(sndMenu);}
                }

                // Confirm A
                if(dn&&(btn==BTN_A||btn==BTN_SEL)){play(sndMenu);
                    if(screen==Screen::MENU){
                        if(mSel==0){screen=Screen::SETUP;setupRow=0;}else running=false;
                    }
                    else if(screen==Screen::SETUP&&setupRow==3){
                        won=false;newGame(g,animTiles);screen=Screen::PLAYING;
                    }
                    else if(screen==Screen::WIN){
                        if(mSel==0)screen=Screen::PLAYING;
                        else{won=false;newGame(g,animTiles);screen=Screen::PLAYING;}
                    }
                    else if(screen==Screen::LOSE){
                        if(mSel==0){won=false;newGame(g,animTiles);screen=Screen::PLAYING;}
                        else screen=Screen::MENU;
                    }
                    else if(screen==Screen::PAUSED){
                        if(mSel==0)screen=Screen::PLAYING;
                        else if(mSel==1){won=false;newGame(g,animTiles);screen=Screen::PLAYING;}
                        else screen=Screen::MENU;
                    }
                }

                // Back / pause B or Start
                if(dn&&(btn==BTN_B||btn==BTN_STA)){play(sndMenu);
                    if(screen==Screen::PLAYING){screen=Screen::PAUSED;mSel=0;}
                    else if(screen==Screen::PAUSED)screen=Screen::PLAYING;
                    else if(screen==Screen::SETUP){screen=Screen::MENU;mSel=0;}
                }

                // Select = new game
                if(dn&&btn==BTN_SEL&&screen==Screen::PLAYING&&!animating){
                    play(sndMenu);won=false;newGame(g,animTiles);
                }
            }
        }

        // ── Render ────────────────────────────────────────────────────────────
        // Background
        for(int y=0;y<H;y++){
            float t=(float)y/H;
            SDL_SetRenderDrawColor(ren,(Uint8)(16+t*6),(Uint8)(16+t*5),(Uint8)(34+t*10),255);
            SDL_RenderDrawLine(ren,0,y,W,y);
        }

        if(screen==Screen::PLAYING||screen==Screen::PAUSED||
           screen==Screen::WIN||screen==Screen::LOSE){

            // HUD
            txC(ren,fBig,"SLIDE",YELLOW,110,50);
            auto sbox=[&](const std::string& lbl,long val,int x,int y){
                fillR(ren,x,y,155,68,{38,36,60,255});outR(ren,x,y,155,68,{75,70,105,255});
                txC(ren,fSml,lbl,GREY,x+77,y+18);txC(ren,fMed,fmtNum(val),WHITE,x+77,y+48);
            };
            sbox("SCORE",g.score,300,15);sbox("BEST",g.best,475,15);
            txC(ren,fSml,"Base:"+std::to_string(g.base)+"  "+std::to_string(g.gridN)+"x"+
                std::to_string(g.gridN),DIM,110,88);

            // Board background
            BoardGeo geo=makeGeo(g.gridN);
            drawBoardBg(ren,geo,g.gridN);

            // Render animation tiles
            for(auto& at:animTiles){
                float prog=easeOut(at.t);
                float gr=at.r0+(at.r1-at.r0)*prog;
                float gc=at.c0+(at.c1-at.c0)*prog;
                float px,py; geo.cellCenter(gr,gc,px,py);

                float alpha=at.alpha;
                float scale=1.f;

                // New spawn: elastic scale-in
                if(at.isNew)
                    scale=easeOutElastic(std::min(1.f,at.alpha*1.5f))*0.94f+0.06f;
                // Absorbed: fade as they reach target
                if(at.absorbed) alpha=1.f-prog;

                if(alpha>0.01f)
                    drawTileAt(ren,fTil,fTilM,fTilS,at.val,px,py,geo.cellW,geo.cellH,scale,alpha,g.base);

                // Merge border blink — drawn on top, no scale change
                if(at.isMerged&&at.blinkT>0&&at.blinkT<1.f&&!at.absorbed){
                    // 3 blinks using sin: positive half = bright flash
                    float blink=sinf(at.blinkT*M_PI*6.f);
                    if(blink>0){
                        int lev=tileLevel(at.val,g.base);
                        // Alternate between white and tile-complementary flash
                        Uint8 fa=(Uint8)(blink*220);
                        int tw=geo.cellW, th=geo.cellH;
                        int tx=(int)(px-tw/2.f), ty=(int)(py-th/2.f);
                        SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
                        // Bright fill flash (just 30% opacity)
                        SDL_SetRenderDrawColor(ren,255,255,255,(Uint8)(blink*70));
                        SDL_Rect fr{tx,ty,tw,th}; SDL_RenderFillRect(ren,&fr);
                        // Bold border flash
                        for(int i=0;i<4;i++){
                            SDL_SetRenderDrawColor(ren,255,255,255,(Uint8)(fa*(1.f-i*0.18f)));
                            SDL_Rect br{tx-i,ty-i,tw+i*2,th+i*2};
                            SDL_RenderDrawRect(ren,&br);
                        }
                    }
                }
            }

            txC(ren,fSml,"DPad/Stick=Slide  Start=Pause  Sel=New",DIM,W/2,H-14);
        }

        // Overlays
        if(screen==Screen::MENU){
            // Mini tile preview
            int previews[]={2,4,8,16,32,64};
            for(int i=0;i<6;i++){
                int tx=W/2-170+(i%3)*120,ty=150+(i/3)*90;
                SDL_Color c=TCOL[i];
                fillR(ren,tx,ty,105,72,c);
                txC(ren,fMed,std::to_string(previews[i]),tileTextCol(i+1),tx+52,ty+36);
            }
            drawMenu(ren,fBig,fMed,fSml,"SLIDE",{"Play","Exit"},mSel,"DPad + A to select");
        }
        else if(screen==Screen::SETUP) drawSetup(ren,fBig,fMed,fSml,g.base,g.gridN,g.winPow,setupRow);
        else if(screen==Screen::PAUSED) drawMenu(ren,fBig,fMed,fSml,"PAUSED",{"Continue","New Game","Menu"},mSel,"Start or B = Continue");
        else if(screen==Screen::WIN){
            long t=1;for(int i=0;i<g.winPow;i++)t*=g.base;
            drawMenu(ren,fBig,fMed,fSml,"YOU WIN!",{"Keep Going","New Game"},mSel,
                "Reached "+fmtNum(t)+"!  Score: "+fmtNum(g.score),SDL_Color{80,220,100,255});
        }
        else if(screen==Screen::LOSE)
            drawMenu(ren,fBig,fMed,fSml,"GAME OVER",{"New Game","Menu"},mSel,
                "Score: "+fmtNum(g.score)+"  Best: "+fmtNum(g.best),SDL_Color{220,80,80,255});

        SDL_RenderPresent(ren);
        Uint32 el=SDL_GetTicks()-now;if(el<1000u/FPS)SDL_Delay(1000/FPS-el);
    }

    if(joy)SDL_JoystickClose(joy);
    SDL_free(sndSlide->abuf);SDL_free(sndSlide);
    for(int i=0;i<8;i++){SDL_free(sndMrg[i]->abuf);SDL_free(sndMrg[i]);}
    SDL_free(sndMenu->abuf);SDL_free(sndMenu);
    SDL_free(sndWin->abuf); SDL_free(sndWin);
    SDL_free(sndLose->abuf);SDL_free(sndLose);
    TTF_CloseFont(fBig);TTF_CloseFont(fMed);TTF_CloseFont(fSml);
    TTF_CloseFont(fTil);TTF_CloseFont(fTilM);TTF_CloseFont(fTilS);
    SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);
    Mix_CloseAudio();Mix_Quit();TTF_Quit();SDL_Quit();
    tty.close();return 0;
}