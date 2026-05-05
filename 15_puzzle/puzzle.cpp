// puzzle.cpp – Sliding Puzzle for R36 Ultra (RK3326 / ArkOS4Clone)
// Compile: g++ -std=c++17 puzzle.cpp -o puzzle -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm
// Run:     SDL_VIDEODRIVER=kmsdrm ./puzzle
//
// Controls (game):
//   D-Pad / L-Stick  ─  slide tiles
//   Select (btn 12)  ─  pause
//   Fn     (btn 16)  ─  pause
//   Start  (btn 13)  ─  pause
//   R1     (btn  5)  ─  instant reshuffle
// ─────────────────────────────────────────────────────────────────────────────

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

// ─── Constants ────────────────────────────────────────────────────────────────
static constexpr int W  = 720, H = 720;
static constexpr int SR = 44100;
static constexpr int IMG_SZ  = 600;   // image texture square side
static constexpr int GRID_X  = 60;    // grid top-left on screen
static constexpr int GRID_Y  = 65;
static constexpr int GRID_SZ = 600;   // screen grid square side
static constexpr int TILE_GAP = 4;
static constexpr float ANIM_DUR = 0.09f; // seconds per slide
static constexpr int   AXIS_DEAD = 12000;
static constexpr Uint32 AXIS_RPT = 160;
static constexpr int NUM_IMAGES  = 6;

// ─── Colors ───────────────────────────────────────────────────────────────────
static const SDL_Color C_BG      = {18,18,19,255};
static const SDL_Color C_TEXT    = {255,255,255,255};
static const SDL_Color C_DIM     = {110,110,110,255};
static const SDL_Color C_BLANK   = {35,35,38,255};
static const SDL_Color C_BORDER  = {80,80,82,255};
static const SDL_Color C_YELLOW  = {181,159,59,255};
static const SDL_Color C_GREEN   = {83,141,78,255};
static const SDL_Color C_RED     = {180,60,60,255};

// ─── Enums ────────────────────────────────────────────────────────────────────
enum GState { GS_SIZE, GS_MODE, GS_IMG, GS_PLAY, GS_PAUSE, GS_WIN };

// ─── Audio ───────────────────────────────────────────────────────────────────
static std::mt19937 g_rng{ std::random_device{}() };

Mix_Chunk* mkChunk(std::vector<int16_t>& d){
    auto*b=new int16_t[d.size()];std::copy(d.begin(),d.end(),b);
    auto*c=new Mix_Chunk{};c->allocated=1;c->abuf=(Uint8*)b;
    c->alen=(Uint32)(d.size()*2);c->volume=128;return c;
}
Mix_Chunk* mkTone(float f,float dur,float vol=0.5f){
    int n=(int)(SR*dur);std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){float t=(float)i/SR,e=1.f-(float)i/n;e*=e;b[i]=(int16_t)(vol*e*32767*sinf(2*M_PI*f*t));}
    return mkChunk(b);
}
Mix_Chunk* mkSlide(){
    int n=(int)(SR*0.06f);std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){
        float e=1.f-(float)i/n;
        float noise=((float)(g_rng()%2000)/1000.f-1.f);
        float tone=sinf(2*M_PI*200*((float)i/SR));
        b[i]=(int16_t)(e*e*(0.3f*noise+0.15f*tone)*32767);
    }
    return mkChunk(b);
}
Mix_Chunk* mkThud(){
    int n=(int)(SR*0.08f);std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){
        float t=(float)i/SR,e=1.f-(float)i/n;
        float saw=fmodf(80*t,1.f)*2-1;
        b[i]=(int16_t)(e*e*saw*0.3f*32767);
    }
    return mkChunk(b);
}
Mix_Chunk* mkBlip(){return mkTone(880,0.06f,0.22f);}
Mix_Chunk* mkWin(){
    const float fs[]={261.6f,329.6f,392,523.2f,659.3f,784.f};
    const float ds[]={0.10f,0.10f,0.10f,0.14f,0.14f,0.28f};
    int tot=0;for(float d:ds)tot+=(int)(SR*d);
    std::vector<int16_t>b(tot,0);int pos=0;
    for(int i=0;i<6;i++){
        int nn=(int)(SR*ds[i]);
        for(int j=0;j<nn;j++){float t=(float)j/SR,e=1.f-(float)j/nn;e*=e;
            b[pos+j]+=(int16_t)(0.48f*e*32767*sinf(2*M_PI*fs[i]*t));}
        pos+=nn;
    }
    return mkChunk(b);
}

static Mix_Chunk *sSlide=nullptr,*sThud=nullptr,*sBlip=nullptr,*sWin=nullptr;
static void snd(Mix_Chunk*c,int ch=-1){if(c)Mix_PlayChannel(ch,c,0);}

// ─── Render helpers ───────────────────────────────────────────────────────────
static TTF_Font *gF[4]={};  // indexed by gridSize-3 (0..3)
static TTF_Font *gFMed=nullptr,*gFSm=nullptr,*gFBig=nullptr;

void fillR(SDL_Renderer*r,int x,int y,int w,int h,SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);SDL_Rect rc={x,y,w,h};SDL_RenderFillRect(r,&rc);}
void outR(SDL_Renderer*r,int x,int y,int w,int h,SDL_Color c,int t=2){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    for(int i=0;i<t;i++){SDL_Rect rc={x+i,y+i,w-2*i,h-2*i};SDL_RenderDrawRect(r,&rc);}}
void drawT(SDL_Renderer*r,TTF_Font*f,const std::string&t,int cx,int cy,SDL_Color col,Uint8 a=255){
    if(t.empty()||!f)return;
    SDL_Surface*s=TTF_RenderText_Blended(f,t.c_str(),col);if(!s)return;
    SDL_Texture*tx=SDL_CreateTextureFromSurface(r,s);SDL_SetTextureAlphaMod(tx,a);
    SDL_Rect d={cx-s->w/2,cy-s->h/2,s->w,s->h};SDL_FreeSurface(s);
    SDL_RenderCopy(r,tx,nullptr,&d);SDL_DestroyTexture(tx);}

// ─── HSV → SDL_Color ─────────────────────────────────────────────────────────
SDL_Color hsv(float h,float s,float v){
    h=fmodf(h,360.f); int i=(int)(h/60)%6; float f=h/60-i;
    float p=v*(1-s),q=v*(1-f*s),t2=v*(1-(1-f)*s);
    float r,g,b;
    switch(i){case 0:r=v;g=t2;b=p;break;case 1:r=q;g=v;b=p;break;
              case 2:r=p;g=v;b=t2;break;case 3:r=p;g=q;b=v;break;
              case 4:r=t2;g=p;b=v;break;default:r=v;g=p;b=q;}
    return {(Uint8)(r*255),(Uint8)(g*255),(Uint8)(b*255),255};
}

// ─── Circle helpers ───────────────────────────────────────────────────────────
void fillCircle(SDL_Renderer*r,int cx,int cy,int rad,SDL_Color c){
    SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);
    for(int y=-rad;y<=rad;y++){
        int half=(int)sqrtf((float)(rad*rad-y*y));
        SDL_RenderDrawLine(r,cx-half,cy+y,cx+half,cy+y);
    }
}
void ringCircle(SDL_Renderer*r,int cx,int cy,int rad,int thick,SDL_Color c){
    for(int t=0;t<thick;t++)fillCircle(r,cx,cy,rad-t,c);
}

// ─── Procedural image generation ─────────────────────────────────────────────
static const char* IMG_NAMES[NUM_IMAGES]={"SUNSET","OCEAN","NEON CITY","GALAXY","TROPICAL","MANDALA"};

void genSunset(SDL_Renderer*r){
    // Sky: deep blue-violet → fiery orange gradient
    for(int y=0;y<400;y++){
        float t=(float)y/400;
        SDL_SetRenderDrawColor(r,(int)(15+t*240),(int)(10+t*80),(int)(80-t*80),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Ground: dark red-brown
    for(int y=400;y<IMG_SZ;y++){
        float t=(float)(y-400)/200;
        SDL_SetRenderDrawColor(r,(int)(60-t*30),(int)(20-t*10),(int)(10),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Sun glow (big soft circle)
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int i=8;i>=1;i--){
        SDL_Color g2={255,180,40,(Uint8)(25*i)};
        fillCircle(r,300,270,30+i*18,g2);
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Sun core
    fillCircle(r,300,270,52,{255,235,80,255});
    fillCircle(r,300,270,38,{255,255,180,255});
    // Horizon reflection strip
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int y=390;y<430;y++){
        float f=1.f-fabsf(y-410)/20.f;
        SDL_SetRenderDrawColor(r,255,160,40,(Uint8)(180*f));
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Stars
    srand(7);
    for(int i=0;i<80;i++){
        int sx=rand()%IMG_SZ,sy=rand()%240;
        Uint8 br=180+rand()%75;
        SDL_SetRenderDrawColor(r,br,br,br,255);
        SDL_Rect sr={sx,sy,rand()%2+1,rand()%2+1};
        SDL_RenderFillRect(r,&sr);
    }
    // Silhouette hills
    SDL_SetRenderDrawColor(r,25,12,8,255);
    for(int x=0;x<IMG_SZ;x++){
        float h1=80+50*sinf(x*0.012f)+30*sinf(x*0.021f+1.f);
        SDL_RenderDrawLine(r,x,400-(int)h1,x,IMG_SZ-1);
    }
}

void genOcean(SDL_Renderer*r){
    // Sky gradient
    for(int y=0;y<300;y++){
        float t=(float)y/300;
        SDL_SetRenderDrawColor(r,(int)(30+t*100),(int)(80+t*140),(int)(180+t*60),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Ocean
    for(int y=300;y<IMG_SZ;y++){
        float t=(float)(y-300)/300;
        SDL_SetRenderDrawColor(r,(int)(0+t*5),(int)(80-t*60),(int)(160-t*100),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Sun
    fillCircle(r,460,120,55,{255,245,200,255});
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int i=6;i>=1;i--)fillCircle(r,460,120,55+i*14,{255,230,120,(Uint8)(30*i)});
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Horizon shimmer
    for(int y=295;y<310;y++){
        float f=1.f-fabsf(y-302)/8.f;
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r,200,230,255,(Uint8)(160*f));
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    }
    // Waves
    for(int wave=0;wave<8;wave++){
        float wy=310+wave*38;
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
        for(int x=0;x<IMG_SZ;x++){
            float yoff=12*sinf(x*0.025f+wave*0.8f);
            int py=(int)(wy+yoff);
            for(int d=0;d<4;d++){
                float alpha=(4-d)*40.f;
                SDL_SetRenderDrawColor(r,150,210,255,(Uint8)alpha);
                SDL_RenderDrawLine(r,x,py-d,x,py-d);
            }
        }
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    }
    // Clouds
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r,255,255,255,80);
    int cxs[]={80,250,420,560}; int cys[]={80,50,90,60};
    for(int i=0;i<4;i++){
        fillCircle(r,cxs[i],cys[i],35,{255,255,255,60});
        fillCircle(r,cxs[i]+30,cys[i]+5,28,{255,255,255,60});
        fillCircle(r,cxs[i]-25,cys[i]+10,22,{255,255,255,60});
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
}

void genNeon(SDL_Renderer*r){
    // Black background
    SDL_SetRenderDrawColor(r,5,5,10,255);SDL_RenderClear(r);
    // Grid lines with glow
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int x=0;x<IMG_SZ;x+=60){
        float hue=(float)x/IMG_SZ*240;
        SDL_Color lc=hsv(hue,1,1);
        for(int gw=8;gw>=1;gw--){
            SDL_SetRenderDrawColor(r,lc.r,lc.g,lc.b,(Uint8)(30+gw*8));
            for(int d=-gw;d<=gw;d++)SDL_RenderDrawLine(r,x+d,0,x+d,IMG_SZ-1);
        }
    }
    for(int y=0;y<IMG_SZ;y+=60){
        float hue=120+(float)y/IMG_SZ*240;
        SDL_Color lc=hsv(hue,1,1);
        for(int gw=8;gw>=1;gw--){
            SDL_SetRenderDrawColor(r,lc.r,lc.g,lc.b,(Uint8)(30+gw*8));
            for(int d=-gw;d<=gw;d++)SDL_RenderDrawLine(r,0,y+d,IMG_SZ-1,y+d);
        }
    }
    // Intersection dots
    for(int x=0;x<IMG_SZ;x+=60)for(int y=0;y<IMG_SZ;y+=60){
        float hue=(float)(x+y)/(IMG_SZ*2)*360;
        SDL_Color dc=hsv(hue,0.8f,1.f);
        for(int rad=12;rad>=1;rad--)
            fillCircle(r,x,y,rad,{dc.r,dc.g,dc.b,(Uint8)(15*rad)});
        fillCircle(r,x,y,4,{255,255,255,255});
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Diagonal accent lines
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int i=0;i<IMG_SZ*2;i+=120){
        SDL_Color ac=hsv((float)i/IMG_SZ*180,1,1);
        SDL_SetRenderDrawColor(r,ac.r,ac.g,ac.b,60);
        SDL_RenderDrawLine(r,i,0,0,i);
        SDL_RenderDrawLine(r,i,IMG_SZ-1,IMG_SZ-1,i-IMG_SZ);
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
}

void genGalaxy(SDL_Renderer*r){
    // Deep space background
    for(int y=0;y<IMG_SZ;y++){
        float t=(float)y/IMG_SZ;
        SDL_SetRenderDrawColor(r,(int)(5+t*15),(int)(0+t*8),(int)(25+t*30),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Nebula clouds
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    struct Neb{int x,y,r;SDL_Color c;};
    Neb nebs[]={{180,200,130,{80,0,140,40}},{400,300,110,{0,40,140,50}},
                {300,420,90,{140,0,80,45}},{500,150,100,{0,100,120,40}},
                {100,450,80,{60,0,160,35}}};
    for(auto&n:nebs){
        for(int rad=n.r;rad>0;rad-=3)
            fillCircle(r,n.x,n.y,rad,{n.c.r,n.c.g,n.c.b,(Uint8)(n.c.a*(1.f-(float)rad/n.r)*3)});
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Stars – varied sizes and colors
    srand(123);
    for(int i=0;i<800;i++){
        int sx=rand()%IMG_SZ,sy=rand()%IMG_SZ;
        float hue=rand()%360;
        SDL_Color sc=hsv(hue,0.3f+(rand()%70)/100.f,1.f);
        int sz=rand()%4;
        if(sz==0)SDL_RenderDrawPoint(r,sx,sy);
        else{SDL_Rect sr={sx-sz/2,sy-sz/2,sz,sz};SDL_RenderFillRect(r,&sr);}
        SDL_SetRenderDrawColor(r,sc.r,sc.g,sc.b,255);
        SDL_RenderDrawPoint(r,sx,sy);
    }
    // Bright core stars
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    srand(456);
    for(int i=0;i<60;i++){
        int sx=rand()%IMG_SZ,sy=rand()%IMG_SZ;
        float hue=rand()%360;
        SDL_Color sc=hsv(hue,0.6f,1.f);
        for(int rad=5;rad>=1;rad--)
            fillCircle(r,sx,sy,rad,{sc.r,sc.g,sc.b,(Uint8)(40*rad)});
        SDL_SetRenderDrawColor(r,255,255,255,255);
        SDL_Rect br={sx-1,sy-1,3,3};SDL_RenderFillRect(r,&br);
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Galaxy spiral suggestion
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(float a=0;a<M_PI*8;a+=0.03f){
        float rad=a*12, x=300+rad*cosf(a), y=300+rad*sinf(a);
        if(x<0||x>=IMG_SZ||y<0||y>=IMG_SZ)continue;
        float hue=a*20;SDL_Color sc=hsv(hue,0.8f,1.f);
        SDL_SetRenderDrawColor(r,sc.r,sc.g,sc.b,80);
        SDL_Rect pr={(int)x-1,(int)y-1,3,3};SDL_RenderFillRect(r,&pr);
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
}

void genTropical(SDL_Renderer*r){
    // Warm gradient background
    for(int y=0;y<IMG_SZ;y++){
        float t=(float)y/IMG_SZ;
        SDL_SetRenderDrawColor(r,(int)(30+t*40),(int)(180-t*60),(int)(200-t*80),255);
        SDL_RenderDrawLine(r,0,y,IMG_SZ-1,y);
    }
    // Big colorful overlapping circles
    struct Circ{int x,y,r;SDL_Color c;};
    Circ circs[]={
        {150,150,110,{255,80,120,200}},{420,200,130,{80,200,255,180}},
        {280,360,120,{255,200,40,190}},{100,450,90,{150,80,255,180}},
        {500,400,100,{80,255,150,185}},{350,100,80,{255,140,60,180}},
        {60,280,70,{200,255,80,170}},{530,280,85,{255,60,180,175}},
        {380,500,75,{60,180,255,170}},{220,520,65,{255,180,80,175}},
    };
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(auto&c:circs)fillCircle(r,c.x,c.y,c.r,c.c);
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // White highlights
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(auto&c:circs){
        fillCircle(r,c.x-c.r/4,c.y-c.r/4,c.r/4,{255,255,255,60});
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Palm silhouette
    SDL_SetRenderDrawColor(r,20,50,10,255);
    // trunk
    for(int y=350;y<IMG_SZ;y++){
        int hw=10-(y-350)/20;if(hw<3)hw=3;
        SDL_Rect tr={290,y,hw*2,1};SDL_RenderFillRect(r,&tr);
    }
    // leaves (arcs)
    SDL_SetRenderDrawColor(r,30,100,20,255);
    int leafpts[][4]={{300,350,-120,-80},{300,350,120,-70},{300,350,-80,-120},
                      {300,350,60,-130},{300,350,-40,-140},{300,350,150,-50}};
    for(auto&l:leafpts){
        for(float t=0;t<=1;t+=0.02f){
            int lx=(int)(l[0]+l[2]*t*(1-t)*2+l[2]*t*t);
            int ly=(int)(l[1]+l[3]*t*(1-t)*2+l[3]*t*t-40*t*(1-t));
            SDL_Rect lr={lx-3,ly-3,6+((int)(8*(1-t))),4};
            SDL_RenderFillRect(r,&lr);
        }
    }
}

void genMandala(SDL_Renderer*r){
    // Dark background
    SDL_SetRenderDrawColor(r,12,8,20,255);SDL_RenderClear(r);
    int cx=300,cy=300;
    // Outer ring layers
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int ring=0;ring<8;ring++){
        float innerR=30+ring*32, outerR=innerR+24;
        float hue=ring*45.f;
        SDL_Color rc=hsv(hue,0.9f,0.9f);
        // Ring fill with segments
        int segs=ring*4+8;
        for(int s=0;s<segs;s++){
            float a0=s*2*M_PI/segs, a1=(s+0.85f)*2*M_PI/segs;
            // Fill sector using lines
            for(float a=a0;a<a1;a+=0.015f){
                float sa=sinf(a),ca=cosf(a);
                SDL_SetRenderDrawColor(r,rc.r,rc.g,rc.b,(Uint8)(180+(s%2)*40));
                SDL_RenderDrawLine(r,(int)(cx+innerR*ca),(int)(cy+innerR*sa),
                                     (int)(cx+outerR*ca),(int)(cy+outerR*sa));
            }
        }
    }
    // Radial spokes
    for(int i=0;i<24;i++){
        float a=i*2*M_PI/24;
        float hue=i*15.f;
        SDL_Color sc=hsv(hue,0.8f,0.8f);
        SDL_SetRenderDrawColor(r,sc.r,sc.g,sc.b,80);
        SDL_RenderDrawLine(r,cx,cy,(int)(cx+280*cosf(a)),(int)(cy+280*sinf(a)));
    }
    // Petal shapes
    for(int p=0;p<8;p++){
        float pa=p*M_PI/4;
        float hue=p*45.f+20;
        SDL_Color pc=hsv(hue,1.f,1.f);
        for(float t=0;t<=1;t+=0.01f){
            float a=pa+0.6f*(t-0.5f);
            float rad=60+80*sinf(t*M_PI);
            int px2=(int)(cx+rad*cosf(a));
            int py2=(int)(cy+rad*sinf(a));
            SDL_SetRenderDrawColor(r,pc.r,pc.g,pc.b,(Uint8)(120*sinf(t*M_PI)));
            SDL_Rect pr={px2-3,py2-3,6,6};SDL_RenderFillRect(r,&pr);
        }
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    // Center jewel
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    for(int rad=28;rad>=1;rad--){
        float hue=rad*8.f;
        SDL_Color jc=hsv(hue,1,1);
        fillCircle(r,cx,cy,rad,{jc.r,jc.g,jc.b,(Uint8)(200)});
    }
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
    fillCircle(r,cx,cy,12,{255,255,255,255});
}

SDL_Texture* genImage(SDL_Renderer*ren,int idx){
    SDL_Texture*tex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_RGBA8888,
                                       SDL_TEXTUREACCESS_TARGET,IMG_SZ,IMG_SZ);
    SDL_SetRenderTarget(ren,tex);
    SDL_SetRenderDrawColor(ren,0,0,0,255);SDL_RenderClear(ren);
    switch(idx){
        case 0:genSunset(ren);break;case 1:genOcean(ren);break;
        case 2:genNeon(ren);  break;case 3:genGalaxy(ren);break;
        case 4:genTropical(ren);break;default:genMandala(ren);break;
    }
    SDL_SetRenderTarget(ren,nullptr);
    return tex;
}

// ─── Game state ───────────────────────────────────────────────────────────────
struct Anim {
    bool  active=false;
    int   val=0,fr,fc,tr,tc;
    float t=0.f;
};

struct Game {
    GState state  = GS_SIZE;
    int  menuSel  = 0;      // generic selection index

    // Settings
    int  gridSize = 4;      // 3-6
    bool imgMode  = false;
    int  imgIdx   = 0;

    // Board (0 = blank)
    std::vector<std::vector<int>> board;
    int  blankR=0,blankC=0;
    int  moves=0;

    // Timer
    bool     timerOn=false;
    Uint32   startMs=0, pauseMs=0;
    float    elapsed=0.f;   // accumulated seconds while playing
    float    finalTime=0.f;

    // Score & bests
    int  score=0;
    // best[gridSize-3][imgMode 0/1] = best time in ms (0=none)
    int  best[4][2]={};
    bool newBest=false;

    // Animation
    Anim anim;

    // Pause
    int  pauseSel=0;
    bool wantQuit=false;

    // Win flash
    float winTimer=0.f;

    // Axis
    Uint32 axisCd[4]={};
};

// ─── Tile geometry ────────────────────────────────────────────────────────────
int tileSize(int sz){ return (GRID_SZ - (sz-1)*TILE_GAP) / sz; }
int tileX(int sz,int col){ return GRID_X + col*(tileSize(sz)+TILE_GAP); }
int tileY(int sz,int row){ return GRID_Y + row*(tileSize(sz)+TILE_GAP); }
// Actual grid pixel width (may be slightly less than GRID_SZ due to int rounding)
int gridPx(int sz){ return sz*tileSize(sz)+(sz-1)*TILE_GAP; }

// ─── Tile color (rainbow gradient for number mode) ────────────────────────────
SDL_Color tileCol(int val,int maxVal){
    float h=(float)(val-1)/(maxVal)*300.f; // 0..300 deg
    return hsv(h,0.75f,0.82f);
}

// ─── Puzzle logic ─────────────────────────────────────────────────────────────
void initBoard(Game& g){
    int n=g.gridSize;
    g.board.assign(n,std::vector<int>(n));
    // Solved state: 1..n*n-1, then 0
    for(int i=0;i<n;i++)for(int j=0;j<n;j++){
        int v=i*n+j+1;
        g.board[i][j]=(v==n*n)?0:v;
    }
    g.blankR=n-1; g.blankC=n-1;
}

bool isSolved(const Game& g){
    int n=g.gridSize;
    for(int i=0;i<n;i++)for(int j=0;j<n;j++){
        int exp=(i==n-1&&j==n-1)?0:i*n+j+1;
        if(g.board[i][j]!=exp)return false;
    }
    return true;
}

void shuffleBoard(Game& g){
    int n=g.gridSize;
    int br=g.blankR,bc=g.blankC;
    int last_dr=0,last_dc=0;
    int iters=n*n*40+200;
    std::uniform_int_distribution<int> d4(0,3);
    static const int DR[]={-1,1,0,0},DC[]={0,0,-1,1};
    for(int i=0;i<iters;i++){
        int dir=d4(g_rng);
        int nr=br+DR[dir],nc=bc+DC[dir];
        if(nr<0||nr>=n||nc<0||nc>=n)continue;
        if(DR[dir]==-last_dr&&DC[dir]==-last_dc)continue; // avoid immediate undo
        std::swap(g.board[br][bc],g.board[nr][nc]);
        last_dr=DR[dir];last_dc=DC[dir];
        br=nr;bc=nc;
    }
    g.blankR=br;g.blankC=bc;
}

// ─── Score formula ────────────────────────────────────────────────────────────
int calcScore(int gridSize, float seconds, int moves){
    int n=gridSize;
    float base=(float)(n*n*n)*500.f;
    float penalty=seconds*1.5f+moves*0.3f;
    return std::max(0,(int)(base/std::max(1.f,penalty)));
}

std::string fmtTime(float s){
    int m=(int)s/60,sec=(int)s%60;
    char buf[16]; snprintf(buf,16,"%02d:%02d",m,sec);
    return buf;
}

void saveBests(const Game& g){
    std::ofstream f("puzzle_scores.txt");
    for(int s=0;s<4;s++)for(int m=0;m<2;m++)
        if(g.best[s][m])f<<(s+3)<<" "<<m<<" "<<g.best[s][m]<<"\n";
}
void loadBests(Game& g){
    std::ifstream f("puzzle_scores.txt");
    if(!f.is_open())return;
    int s,m,v; while(f>>s>>m>>v)if(s>=3&&s<=6&&m>=0&&m<=1)g.best[s-3][m]=v;
}

// ─── Slide action ─────────────────────────────────────────────────────────────
// dr,dc = direction the blank should move (tile slides into blank from opposite)
bool trySlide(Game& g, int dr, int dc){
    if(g.anim.active)return false;
    int tr=g.blankR-dr, tc=g.blankC-dc; // tile to slide
    if(tr<0||tr>=g.gridSize||tc<0||tc>=g.gridSize)return false;
    // Start animation
    g.anim={true,g.board[tr][tc],tr,tc,g.blankR,g.blankC,0.f};
    return true;
}

// ─── Timer helpers ────────────────────────────────────────────────────────────
void timerResume(Game& g){
    if(g.timerOn)return;
    g.timerOn=true;
    g.startMs=SDL_GetTicks()-g.pauseMs;
}
void timerPause(Game& g){
    if(!g.timerOn)return;
    g.pauseMs=SDL_GetTicks()-g.startMs;
    g.timerOn=false;
}

// ─── Drawing ──────────────────────────────────────────────────────────────────
static SDL_Texture* gImgs[NUM_IMAGES]={};
static SDL_Texture* gThumb[NUM_IMAGES]={};  // 180×180 thumbnails

void drawTile(SDL_Renderer*r, int val, float px, float py, int ts, int gridSz,
              bool imgMode, int imgIdx){
    if(val==0){fillR(r,(int)px,(int)py,ts,ts,C_BLANK);return;}
    if(imgMode){
        int tp=IMG_SZ/gridSz;
        int ic=(val-1)%gridSz, ir=(val-1)/gridSz;
        SDL_Rect src={ic*tp,ir*tp,tp,tp};
        SDL_Rect dst={(int)px,(int)py,ts,ts};
        SDL_RenderCopy(r,gImgs[imgIdx],&src,&dst);
        // tile border
        SDL_SetRenderDrawColor(r,0,0,0,255);
        SDL_Rect brd={(int)px,(int)py,ts,ts};SDL_RenderDrawRect(r,&brd);
    } else {
        int maxV=gridSz*gridSz-1;
        SDL_Color bg=tileCol(val,maxV);
        fillR(r,(int)px,(int)py,ts,ts,bg);
        outR(r,(int)px,(int)py,ts,ts,{(Uint8)std::min(255,bg.r+40),(Uint8)std::min(255,bg.g+40),(Uint8)std::min(255,bg.b+40),255},2);
        // Round corner suggestion: inner highlight
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r,255,255,255,25);
        SDL_Rect hi={(int)px+2,(int)py+2,ts-4,ts/2-4};SDL_RenderFillRect(r,&hi);
        SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);
        // Number
        char buf[4]; snprintf(buf,4,"%d",val);
        TTF_Font* nf=gF[gridSz-3]?gF[gridSz-3]:gFMed;
        drawT(r,nf,buf,(int)(px+ts/2),(int)(py+ts/2),C_TEXT);
    }
}

void drawBoard(SDL_Renderer*r, const Game& g){
    int sz=g.gridSize, ts=tileSize(sz);
    // Background for grid
    int gw=gridPx(sz);
    int ox=GRID_X+(GRID_SZ-gw)/2;
    fillR(r,ox-4,GRID_Y-4,gw+8,gw+8,{30,30,32,255});

    for(int row=0;row<sz;row++)for(int col=0;col<sz;col++){
        int val=g.board[row][col];
        // During animation: skip the tile that's moving AND the blank dest
        if(g.anim.active && row==g.anim.fr && col==g.anim.fc) continue;
        float px=(float)(ox+col*(ts+TILE_GAP));
        float py=(float)(GRID_Y+row*(ts+TILE_GAP));
        drawTile(r,val,px,py,ts,sz,g.imgMode,g.imgIdx);
    }
    // Draw animating tile at interpolated position
    if(g.anim.active){
        float ease=g.anim.t*(2.f-g.anim.t); // ease-out quad
        float fpx=(float)(ox+g.anim.fc*(ts+TILE_GAP));
        float fpy=(float)(GRID_Y+g.anim.fr*(ts+TILE_GAP));
        float tpx=(float)(ox+g.anim.tc*(ts+TILE_GAP));
        float tpy=(float)(GRID_Y+g.anim.tr*(ts+TILE_GAP));
        float px=fpx+(tpx-fpx)*ease;
        float py=fpy+(tpy-fpy)*ease;
        drawTile(r,g.anim.val,px,py,ts,sz,g.imgMode,g.imgIdx);
    }
}

// ─── HUD (timer, moves, score) ────────────────────────────────────────────────
void drawHud(SDL_Renderer*r, const Game& g){
    // Left: size badge
    char szbuf[12]; snprintf(szbuf,12,"%dx%d",g.gridSize,g.gridSize);
    drawT(r,gFMed,szbuf,55,32,C_DIM);
    // Mode badge
    const char* modeStr=g.imgMode?IMG_NAMES[g.imgIdx]:"NUMBERS";
    drawT(r,gFSm,modeStr,W/2,32,C_DIM);
    // Timer
    float t=g.elapsed+(g.timerOn?(float)(SDL_GetTicks()-g.startMs)/1000.f:0.f);
    drawT(r,gFBig,fmtTime(t),W-80,32,C_TEXT);
    // Moves
    char mbuf[24]; snprintf(mbuf,24,"Moves: %d",g.moves);
    drawT(r,gFSm,mbuf,W-90,52,C_DIM);
    // Divider
    SDL_SetRenderDrawColor(r,50,50,52,255);
    SDL_RenderDrawLine(r,0,56,W,56);
}

void drawFooter(SDL_Renderer*r, const Game& g){
    drawT(r,gFSm,"D-Pad:Slide   Sel:Pause   R1:Reshuffle",W/2,700,{65,65,65,255});
}

// ─── Size selection ───────────────────────────────────────────────────────────
void drawSizeMenu(SDL_Renderer*r, int sel){
    fillR(r,0,0,W,H,C_BG);
    drawT(r,gFBig,"SLIDE PUZZLE",W/2,80,C_TEXT);
    SDL_SetRenderDrawColor(r,60,60,62,255);SDL_RenderDrawLine(r,60,112,W-60,112);
    drawT(r,gFSm,"SELECT GRID SIZE",W/2,138,C_DIM);

    const char* labels[]={"3  x  3\n8 tiles","4  x  4\n15 tiles","5  x  5\n24 tiles","6  x  6\n35 tiles"};
    const char* names[]={"3x3","4x4","5x5","6x6"};
    const char* subs[]={"8 tiles","15 tiles","24 tiles","35 tiles"};
    SDL_Color accents[]={{83,141,78,255},{181,159,59,255},{86,140,200,255},{180,80,80,255}};
    int bW=560,bH=80,bX=(W-bW)/2,baseY=162;
    for(int i=0;i<4;i++){
        int by=baseY+i*(bH+12); bool act=(i==sel);
        SDL_Color fill=act?SDL_Color{36,36,38,255}:SDL_Color{22,22,23,255};
        SDL_Color border=act?accents[i]:SDL_Color{52,52,54,255};
        fillR(r,bX,by,bW,bH,fill);outR(r,bX,by,bW,bH,border,act?3:1);
        fillR(r,bX,by,6,bH,accents[i]);
        drawT(r,gFBig,names[i],bX+100,by+bH/2-6,act?accents[i]:C_TEXT);
        drawT(r,gFSm, subs[i], bX+100,by+bH/2+18,C_DIM);
        // Mini preview grid
        int gs=i+3,ms=12,mg=3;
        int gsx=bX+bW-gs*ms-(gs-1)*mg-20,gsy=by+bH/2-((gs-1)*mg+gs*ms)/2;
        for(int rr=0;rr<gs;rr++)for(int cc=0;cc<gs;cc++){
            bool blank=(rr==gs-1&&cc==gs-1);
            SDL_Color tc=blank?SDL_Color{40,40,42,255}:tileCol(rr*gs+cc+1,gs*gs-1);
            fillR(r,gsx+cc*(ms+mg),gsy+rr*(ms+mg),ms,ms,tc);
        }
    }
    drawT(r,gFSm,"D-Pad:Navigate   A:Select",W/2,690,{70,70,70,255});
}

// ─── Mode selection ───────────────────────────────────────────────────────────
void drawModeMenu(SDL_Renderer*r, int sel, int gridSize){
    fillR(r,0,0,W,H,C_BG);
    char t[32]; snprintf(t,32,"SLIDE PUZZLE  %dx%d",gridSize,gridSize);
    drawT(r,gFBig,t,W/2,75,C_TEXT);
    SDL_SetRenderDrawColor(r,60,60,62,255);SDL_RenderDrawLine(r,60,108,W-60,108);
    drawT(r,gFSm,"SELECT MODE",W/2,135,C_DIM);

    int bW=600,bH=220,bX=(W-bW)/2;
    // Numbers option
    {
        bool act=(sel==0);
        int by=160;
        fillR(r,bX,by,bW,bH,act?SDL_Color{36,36,38,255}:SDL_Color{22,22,23,255});
        outR(r,bX,by,bW,bH,act?C_GREEN:SDL_Color{52,52,54,255},act?3:1);
        fillR(r,bX,by,6,bH,C_GREEN);
        drawT(r,gFBig,"NUMBERS",W/2,by+65,act?C_GREEN:C_TEXT);
        drawT(r,gFSm,"Classic tiles numbered 1 to N",W/2,by+100,C_DIM);
        // Mini number tiles preview
        for(int i=0;i<5;i++){
            SDL_Color tc=tileCol(i+1,8);
            fillR(r,bX+bW/2-130+i*52,by+140,44,40,tc);
            char nb[4];snprintf(nb,4,"%d",i+1);
            drawT(r,gFSm,nb,bX+bW/2-130+i*52+22,by+160,C_TEXT);
        }
    }
    // Image option
    {
        bool act=(sel==1);
        int by=395;
        fillR(r,bX,by,bW,bH,act?SDL_Color{36,36,38,255}:SDL_Color{22,22,23,255});
        outR(r,bX,by,bW,bH,act?SDL_Color{86,140,200,255}:SDL_Color{52,52,54,255},act?3:1);
        fillR(r,bX,by,6,bH,{86,140,200,255});
        drawT(r,gFBig,"IMAGE",W/2,by+65,act?SDL_Color{86,140,200,255}:C_TEXT);
        drawT(r,gFSm,"Reassemble a beautiful picture",W/2,by+100,C_DIM);
        // Color swatches for images
        SDL_Color sw[]={{255,120,50,255},{60,140,220,255},{0,220,200,255},
                        {100,20,150,255},{255,200,80,255},{200,50,200,255}};
        for(int i=0;i<6;i++)fillR(r,bX+bW/2-155+i*54,by+140,44,40,sw[i]);
    }
    drawT(r,gFSm,"D-Pad:Navigate   A:Select   B:Back",W/2,690,{70,70,70,255});
}

// ─── Image selection ──────────────────────────────────────────────────────────
void drawImgMenu(SDL_Renderer*r, int sel){
    fillR(r,0,0,W,H,C_BG);
    drawT(r,gFBig,"SELECT IMAGE",W/2,65,C_TEXT);
    SDL_SetRenderDrawColor(r,60,60,62,255);SDL_RenderDrawLine(r,60,95,W-60,95);

    // 3×2 grid of thumbnails, each 190×190
    int tw=188,th=154,tgx=16,tgy=14;
    int cols=3,rows=2;
    int totalW=cols*tw+(cols-1)*tgx, totalH=rows*th+(rows-1)*tgy;
    int ox=(W-totalW)/2, oy=105;
    for(int i=0;i<6;i++){
        int col=i%3,row=i/3;
        int tx=ox+col*(tw+tgx),ty=oy+row*(th+tgy);
        bool act=(i==sel);
        // Draw thumbnail
        SDL_Rect src={0,0,IMG_SZ,IMG_SZ};
        SDL_Rect dst={tx,ty,tw,th};
        if(gImgs[i])SDL_RenderCopy(r,gImgs[i],&src,&dst);
        // Selection border
        outR(r,tx-2,ty-2,tw+4,th+4,act?C_TEXT:SDL_Color{55,55,58,255},act?3:1);
        // Label
        drawT(r,gFSm,IMG_NAMES[i],tx+tw/2,ty+th+10,act?C_TEXT:C_DIM);
    }
    drawT(r,gFSm,"D-Pad:Navigate   A:Start   B:Back",W/2,690,{70,70,70,255});
}

// ─── Pause overlay ────────────────────────────────────────────────────────────
void drawPause(SDL_Renderer*r, const Game& g){
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r,0,0,0,175);
    SDL_Rect full={0,0,W,H};SDL_RenderFillRect(r,&full);
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);

    int bW=360,bH=300,bX=(W-bW)/2,bY=(H-bH)/2;
    fillR(r,bX,bY,bW,bH,{28,28,30,255});
    outR(r,bX,bY,bW,bH,C_TEXT,2);
    drawT(r,gFBig,"PAUSED",W/2,bY+42,C_TEXT);
    SDL_SetRenderDrawColor(r,65,65,68,255);
    SDL_RenderDrawLine(r,bX+16,bY+68,bX+bW-16,bY+68);

    const char* opts[]={"RESUME","RESTART","MAIN MENU","QUIT"};
    SDL_Color ocols[]={C_TEXT,C_YELLOW,C_DIM,C_RED};
    int itemH=46,sY=bY+80;
    for(int i=0;i<4;i++){
        int iy=sY+i*itemH; bool act=(i==g.pauseSel);
        if(act){fillR(r,bX+14,iy-1,bW-28,itemH-4,{42,42,45,255});outR(r,bX+14,iy-1,bW-28,itemH-4,ocols[i],2);}
        drawT(r,gFMed,opts[i],W/2,iy+itemH/2-2,act?ocols[i]:SDL_Color{80,80,80,255});
    }
    drawT(r,gFSm,"D-Pad:Navigate   A:Confirm   B:Resume",W/2,bY+bH-18,C_DIM);
}

// ─── Win screen ───────────────────────────────────────────────────────────────
void drawWin(SDL_Renderer*r, const Game& g){
    // Dim background
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r,0,0,0,190);
    SDL_Rect full={0,0,W,H};SDL_RenderFillRect(r,&full);
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE);

    int bW=480,bH=380,bX=(W-bW)/2,bY=(H-bH)/2-20;
    fillR(r,bX,bY,bW,bH,{24,24,26,255});
    outR(r,bX,bY,bW,bH,C_GREEN,3);

    // Pulsing title
    float pulse=0.8f+0.2f*sinf(g.winTimer*4.f);
    Uint8 pa=(Uint8)(255*pulse);
    drawT(r,gFBig,"SOLVED!",W/2,bY+52,{(Uint8)(C_GREEN.r*pulse),(Uint8)(C_GREEN.g*pulse),(Uint8)(C_GREEN.b*pulse),pa});

    SDL_SetRenderDrawColor(r,50,50,52,255);
    SDL_RenderDrawLine(r,bX+20,bY+80,bX+bW-20,bY+80);

    // Stats
    drawT(r,gFMed,"TIME",W/2-100,bY+118,C_DIM);
    drawT(r,gFBig,fmtTime(g.finalTime),W/2+60,bY+118,C_TEXT);

    drawT(r,gFMed,"MOVES",W/2-100,bY+165,C_DIM);
    char mb[16];snprintf(mb,16,"%d",g.moves);
    drawT(r,gFBig,mb,W/2+60,bY+165,C_TEXT);

    drawT(r,gFMed,"SCORE",W/2-100,bY+212,C_DIM);
    char sb[16];snprintf(sb,16,"%d",g.score);
    drawT(r,gFBig,sb,W/2+60,bY+212,g.newBest?C_YELLOW:C_TEXT);
    if(g.newBest)drawT(r,gFSm,"NEW BEST!",W/2+120,bY+230,C_YELLOW);

    SDL_SetRenderDrawColor(r,50,50,52,255);
    SDL_RenderDrawLine(r,bX+20,bY+248,bX+bW-20,bY+248);

    // Buttons: PLAY AGAIN / MENU
    int btn1X=bX+bW/4, btn2X=bX+3*bW/4, btnY=bY+300;
    bool b1=(g.pauseSel==0),b2=(g.pauseSel==1);
    fillR(r,btn1X-90,btnY-22,180,44,b1?C_GREEN:SDL_Color{40,40,42,255});
    outR(r,btn1X-90,btnY-22,180,44,b1?C_GREEN:SDL_Color{65,65,68,255},b1?2:1);
    drawT(r,gFMed,"PLAY AGAIN",btn1X,btnY,C_TEXT);

    fillR(r,btn2X-70,btnY-22,140,44,b2?SDL_Color{86,140,200,255}:SDL_Color{40,40,42,255});
    outR(r,btn2X-70,btnY-22,140,44,b2?SDL_Color{86,140,200,255}:SDL_Color{65,65,68,255},b2?2:1);
    drawT(r,gFMed,"MENU",btn2X,btnY,C_TEXT);

    if(g.winTimer>2.f)
        drawT(r,gFSm,"A:Confirm   D-Pad:Navigate",W/2,bY+bH-18,C_DIM);
}

// ─── Input ────────────────────────────────────────────────────────────────────
static const int DR[]={-1,1,0,0}, DC[]={0,0,-1,1};
// btn mappings for slide direction:
// btn 8=up→tile above slides down→blank moves up (dr=-1)
// btn 9=down→tile below slides up→blank moves down (dr=+1)
// btn10=left, btn11=right

void startGame(Game& g){
    initBoard(g);shuffleBoard(g);
    g.moves=0;g.timerOn=false;g.timerOn=false;
    g.elapsed=0.f;g.pauseMs=0;g.finalTime=0.f;
    g.score=0;g.newBest=false;g.winTimer=0.f;
    g.anim={};g.pauseSel=0;
    g.state=GS_PLAY;
}

void handleBtn(Game& g, int btn){
    // ── Pause ─────────────────────────────────────────────────────────────────
    if(g.state==GS_PAUSE){
        if(btn==8){g.pauseSel=(g.pauseSel-1+4)%4;snd(sBlip);}
        if(btn==9){g.pauseSel=(g.pauseSel+1)%4;  snd(sBlip);}
        if(btn==0||btn==12){timerResume(g);g.state=GS_PLAY;snd(sBlip);}
        if(btn==1||btn==13){
            switch(g.pauseSel){
                case 0:timerResume(g);g.state=GS_PLAY;snd(sBlip);break;
                case 1:startGame(g);break;
                case 2:g.state=GS_SIZE;timerPause(g);snd(sBlip);break;
                case 3:g.wantQuit=true;break;
            }
        }
        return;
    }
    // ── Win ───────────────────────────────────────────────────────────────────
    if(g.state==GS_WIN){
        if(btn==10){g.pauseSel=0;snd(sBlip);}
        if(btn==11){g.pauseSel=1;snd(sBlip);}
        if(btn==8||btn==9){g.pauseSel^=1;snd(sBlip);}
        if(btn==1||btn==13){
            if(g.pauseSel==0)startGame(g);
            else{g.state=GS_SIZE;snd(sBlip);}
        }
        return;
    }
    // ── Size select ───────────────────────────────────────────────────────────
    if(g.state==GS_SIZE){
        if(btn==8){g.menuSel=(g.menuSel-1+4)%4;snd(sBlip);}
        if(btn==9){g.menuSel=(g.menuSel+1)%4;  snd(sBlip);}
        if(btn==1||btn==13){g.gridSize=g.menuSel+3;g.menuSel=0;g.state=GS_MODE;snd(sBlip);}
        return;
    }
    // ── Mode select ───────────────────────────────────────────────────────────
    if(g.state==GS_MODE){
        if(btn==8||btn==9){g.menuSel^=1;snd(sBlip);}
        if(btn==0||btn==12){g.menuSel=0;g.state=GS_SIZE;snd(sBlip);}
        if(btn==1||btn==13){
            g.imgMode=(g.menuSel==1);
            if(g.imgMode){g.menuSel=0;g.state=GS_IMG;snd(sBlip);}
            else{startGame(g);}
        }
        return;
    }
    // ── Image select ──────────────────────────────────────────────────────────
    if(g.state==GS_IMG){
        if(btn==10){g.menuSel=(g.menuSel-1+6)%6;snd(sBlip);}
        if(btn==11){g.menuSel=(g.menuSel+1)%6;  snd(sBlip);}
        if(btn==8){g.menuSel=(g.menuSel-3+6)%6;snd(sBlip);}
        if(btn==9){g.menuSel=(g.menuSel+3)%6;  snd(sBlip);}
        if(btn==0||btn==12){g.menuSel=1;g.state=GS_MODE;snd(sBlip);}
        if(btn==1||btn==13){g.imgIdx=g.menuSel;startGame(g);}
        return;
    }
    // ── Playing ───────────────────────────────────────────────────────────────
    // Pause
    if(btn==12||btn==16||btn==13){timerPause(g);g.pauseSel=0;g.state=GS_PAUSE;snd(sBlip);return;}
    // Reshuffle
    if(btn==5){shuffleBoard(g);g.moves=0;g.elapsed=0;g.timerOn=false;g.pauseMs=0;g.anim={};snd(sBlip);return;}
    // Slide
    int dr=0,dc=0;
    if(btn==8){dr=-1;}else if(btn==9){dr=1;}
    else if(btn==10){dc=-1;}else if(btn==11){dc=1;}
    if(dr||dc){
        if(trySlide(g,dr,dc)){
            if(!g.timerOn)timerResume(g);
        } else {
            snd(sThud);
        }
    }
}

// ─── Update ───────────────────────────────────────────────────────────────────
void update(Game& g, float dt){
    if(g.state==GS_WIN) g.winTimer+=dt;
    if(g.state!=GS_PLAY) return;

    // Animate
    if(g.anim.active){
        g.anim.t+=dt/ANIM_DUR;
        if(g.anim.t>=1.f){
            // Commit move
            g.board[g.anim.tr][g.anim.tc]=g.anim.val;
            g.board[g.anim.fr][g.anim.fc]=0;
            g.blankR=g.anim.fr; g.blankC=g.anim.fc;
            g.moves++;
            g.anim.active=false;
            snd(sSlide);
            // Check solved
            if(isSolved(g)){
                timerPause(g);
                g.finalTime=g.elapsed+(float)g.pauseMs/1000.f;
                g.score=calcScore(g.gridSize,g.finalTime,g.moves);
                // Update best
                int bi=g.gridSize-3, bm=g.imgMode?1:0;
                int tms=(int)(g.finalTime*1000);
                if(!g.best[bi][bm]||tms<g.best[bi][bm]){
                    g.best[bi][bm]=tms;g.newBest=true;saveBests(g);
                }
                g.pauseSel=0;
                g.state=GS_WIN;
                snd(sWin);
            }
        }
    }
}

int axisToBtn(int axis,int val,Uint32 now,Uint32*cd){
    if(axis!=0&&axis!=1)return -1;
    int idx=-1,vb=-1;
    if(axis==0&&val<-AXIS_DEAD){idx=0;vb=10;}if(axis==0&&val>AXIS_DEAD){idx=1;vb=11;}
    if(axis==1&&val<-AXIS_DEAD){idx=2;vb=8;} if(axis==1&&val>AXIS_DEAD){idx=3;vb=9;}
    if(idx<0||now-cd[idx]<AXIS_RPT)return -1;
    cd[idx]=now;return vb;
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main(){
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init();Mix_OpenAudio(SR,AUDIO_S16LSB,1,2048);Mix_AllocateChannels(16);

    SDL_Window*win=SDL_CreateWindow("PUZZLE",0,0,W,H,SDL_WINDOW_SHOWN);
    SDL_Renderer*ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_Joystick*joy=SDL_NumJoysticks()>0?SDL_JoystickOpen(0):nullptr;

    static const char*FONT="/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
    gFBig=TTF_OpenFont(FONT,34);gFMed=TTF_OpenFont(FONT,24);gFSm=TTF_OpenFont(FONT,18);
    // Tile number fonts per grid size
    static const int FSIZES[4]={46,34,26,20};
    for(int i=0;i<4;i++) gF[i]=TTF_OpenFont(FONT,FSIZES[i]);

    // Generate images (show a loading message first)
    SDL_SetRenderDrawColor(ren,18,18,19,255);SDL_RenderClear(ren);
    drawT(ren,gFBig,"Generating images...",W/2,H/2,{100,100,100,255});
    SDL_RenderPresent(ren);
    for(int i=0;i<NUM_IMAGES;i++) gImgs[i]=genImage(ren,i);

    sSlide=mkSlide();sThud=mkThud();sBlip=mkBlip();sWin=mkWin();

    Game g; loadBests(g);
    Uint32 lastTick=SDL_GetTicks();bool running=true;

    while(running){
        Uint32 now=SDL_GetTicks();
        float dt=std::min((now-lastTick)/1000.f,0.05f);lastTick=now;

        SDL_Event ev;
        while(SDL_PollEvent(&ev)){
            if(ev.type==SDL_QUIT){running=false;break;}
            if(ev.type==SDL_JOYBUTTONDOWN)handleBtn(g,ev.jbutton.button);
            if(ev.type==SDL_JOYAXISMOTION){
                int vb=axisToBtn(ev.jaxis.axis,ev.jaxis.value,now,g.axisCd);
                if(vb>=0)handleBtn(g,vb);
            }
            if(ev.type==SDL_KEYDOWN){
                SDL_Keycode k=ev.key.keysym.sym;
                if(k==SDLK_ESCAPE){
                    if(g.state==GS_PLAY){timerPause(g);g.pauseSel=0;g.state=GS_PAUSE;}
                    else if(g.state==GS_PAUSE)handleBtn(g,0);
                    else if(g.state!=GS_SIZE)g.state=GS_SIZE;
                    else running=false;
                }
                // Menu navigation
                if(g.state==GS_SIZE||g.state==GS_MODE||g.state==GS_IMG||g.state==GS_WIN||g.state==GS_PAUSE){
                    if(k==SDLK_UP)handleBtn(g,8);if(k==SDLK_DOWN)handleBtn(g,9);
                    if(k==SDLK_LEFT)handleBtn(g,10);if(k==SDLK_RIGHT)handleBtn(g,11);
                    if(k==SDLK_RETURN||k==SDLK_SPACE)handleBtn(g,1);
                    if(k==SDLK_BACKSPACE)handleBtn(g,0);
                } else if(g.state==GS_PLAY){
                    if(k==SDLK_UP)handleBtn(g,8);if(k==SDLK_DOWN)handleBtn(g,9);
                    if(k==SDLK_LEFT)handleBtn(g,10);if(k==SDLK_RIGHT)handleBtn(g,11);
                    if(k==SDLK_r)handleBtn(g,5);
                    if(k==SDLK_p||k==SDLK_RETURN)handleBtn(g,13);
                }
            }
        }

        update(g,dt);
        if(g.wantQuit)break;

        SDL_SetRenderDrawColor(ren,18,18,19,255);SDL_RenderClear(ren);

        switch(g.state){
            case GS_SIZE: drawSizeMenu(ren,g.menuSel);break;
            case GS_MODE: drawModeMenu(ren,g.menuSel,g.gridSize);break;
            case GS_IMG:  drawImgMenu(ren,g.menuSel);break;
            case GS_PLAY:
                drawBoard(ren,g);
                drawHud(ren,g);
                drawFooter(ren,g);
                break;
            case GS_PAUSE:
                drawBoard(ren,g);drawHud(ren,g);
                drawPause(ren,g);break;
            case GS_WIN:
                drawBoard(ren,g);drawHud(ren,g);
                drawWin(ren,g);break;
        }

        SDL_RenderPresent(ren);
    }

    // Cleanup
    Mix_FreeChunk(sSlide);Mix_FreeChunk(sThud);Mix_FreeChunk(sBlip);Mix_FreeChunk(sWin);
    for(int i=0;i<NUM_IMAGES;i++){SDL_DestroyTexture(gImgs[i]);}
    for(int i=0;i<4;i++)TTF_CloseFont(gF[i]);
    TTF_CloseFont(gFBig);TTF_CloseFont(gFMed);TTF_CloseFont(gFSm);
    if(joy)SDL_JoystickClose(joy);
    SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);
    Mix_CloseAudio();TTF_Quit();SDL_Quit();return 0;
}