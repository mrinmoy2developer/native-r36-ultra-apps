#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <vector>
#include <string>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <fstream>
#include <cstdio>

// ── Hardware Constants ───────────────────────────────────────────────────────
const int W = 720, H = 720, FPS = 60; 
const char* FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";

// Controller Mappings
const int BTN_A=1, BTN_B=0, BTN_X=2, BTN_Y=3, BTN_SEL=12, BTN_STA=13;
const int BTN_L1=4, BTN_R1=5;
const int BTN_DU=8, BTN_DD=9, BTN_DL=10, BTN_DR=11; 
const int AXIS_LY=1, AXIS_LX=0;

// ── Colours & Theming ────────────────────────────────────────────────────────
const SDL_Color GLASS_BG = {40, 45, 60, 100};
const SDL_Color GLASS_GLINT = {255, 255, 255, 60};
const SDL_Color GLASS_OUTLINE = {150, 160, 190, 220};

const SDL_Color LIQUID[10] = {
    {255, 50,  100, 255}, { 0,  220, 255, 255}, { 50, 255, 100, 255}, 
    {255, 200,   0, 255}, {180,  80, 255, 255}, {255, 100,  20, 255}, 
    { 20,  80, 255, 255}, {200, 255, 255, 255}, {150, 255,  50, 255}, 
    {255,  50,  50, 255}
};

// ── Rendering Primitives ─────────────────────────────────────────────────────
static std::ofstream tty;
void log(const std::string& s) { tty << s << "\n"; tty.flush(); }

void fillR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect rc{x, y, w, h}; SDL_RenderFillRect(r, &rc);
}

void outR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c, int t=1) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for(int i=0; i<t; i++) {
        SDL_Rect rc{x+i, y+i, w-2*i, h-2*i}; 
        SDL_RenderDrawRect(r, &rc);
    }
}

void fillCircle(SDL_Renderer* ren, int cx, int cy, int radius, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    for (int y = -radius; y <= radius; y++) {
        int x = (int)std::sqrt(radius * radius - y * y);
        SDL_RenderDrawLine(ren, cx - x, cy + y, cx + x, cy + y);
    }
}

void fillEllipse(SDL_Renderer* ren, int cx, int cy, int rx, int ry, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    for (int y = -ry; y <= ry; y++) {
        float dy = (float)y / ry;
        int x = (int)(rx * std::sqrt(1.0f - dy * dy));
        SDL_RenderDrawLine(ren, cx - x, cy + y, cx + x, cy + y);
    }
}

void drawEllipseOutline(SDL_Renderer* ren, int cx, int cy, int rx, int ry, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    int prevX = rx, prevY = 0;
    for (int i = 5; i <= 360; i += 5) {
        float rad = i * M_PI / 180.0f;
        int x = (int)(rx * std::cos(rad));
        int y = (int)(ry * std::sin(rad));
        SDL_RenderDrawLine(ren, cx + prevX, cy + prevY, cx + x, cy + y);
        prevX = x; prevY = y;
    }
}

void drawBottomSemiCircleOutline(SDL_Renderer* ren, int cx, int cy, int radius, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    int prevX = radius, prevY = 0;
    for (int i = 5; i <= 180; i += 5) {
        float rad = i * M_PI / 180.0f;
        int x = (int)(radius * std::cos(rad));
        int y = (int)(radius * std::sin(rad)); 
        SDL_RenderDrawLine(ren, cx + prevX, cy + prevY, cx + x, cy + y);
        prevX = x; prevY = y;
    }
}

void drawBezierStream(SDL_Renderer* ren, float x0, float y0, float x1, float y1, float x2, float y2, SDL_Color col, float maxThick) {
    int steps = 20; 
    for(int i=0; i<=steps; i++) {
        float t = (float)i / steps;
        float u = 1.f - t;
        float px = u*u*x0 + 2.f*u*t*x1 + t*t*x2;
        float py = u*u*y0 + 2.f*u*t*y1 + t*t*y2;
        float r = maxThick * (1.f - t*0.4f); 
        fillCircle(ren, (int)px, (int)py, (int)std::max(2.f, r), col);
    }
}

void txC(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y) {
    SDL_Surface* sf = TTF_RenderText_Blended(f, s.c_str(), c); if(!sf) return;
    SDL_Texture* tx = SDL_CreateTextureFromSurface(r, sf);
    SDL_Rect rc{x - sf->w/2, y - sf->h/2, sf->w, sf->h};
    SDL_RenderCopy(r, tx, nullptr, &rc);
    SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

// ── Audio & Particle Engines ─────────────────────────────────────────────────
Mix_Chunk* mkTone(int hz, int ms, float vol, float decay = 6.f, bool noise = false) {
    int n = 44100 * ms / 1000;
    Mix_Chunk* c = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b = (Uint8*)SDL_malloc(n * 2);
    c->allocated = 1; c->abuf = b; c->alen = n * 2; c->volume = 128;
    for(int i=0; i<n; i++) {
        float t = (float)i / 44100.f;
        float env = expf(-decay * t); 
        float wave = noise ? ((rand() % 1000) / 500.f - 1.f) : sinf(2 * M_PI * hz * t);
        Sint16 out = (Sint16)(env * 28000 * vol * wave);
        b[i*2] = out & 0xFF; b[i*2+1] = (out >> 8) & 0xFF;
    }
    return c;
}

Mix_Chunk* mkVictoryArp() {
    int ms = 1200, n = 44100 * ms / 1000;
    Mix_Chunk* c = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b = (Uint8*)SDL_malloc(n * 2);
    c->allocated = 1; c->abuf = b; c->alen = n * 2; c->volume = 128;
    float freqs[] = {523.25f, 659.25f, 783.99f, 1046.50f}; 
    for(int i=0; i<n; i++) {
        float t = (float)i / 44100.f;
        int note = (i * 4) / n; 
        float hz = freqs[note];
        float env = 1.0f - (float)(i % (n/4)) / (n/4); 
        Sint16 out = (Sint16)(env * 22000 * sinf(2 * M_PI * hz * t));
        b[i*2] = out & 0xFF; b[i*2+1] = (out >> 8) & 0xFF;
    }
    return c;
}

struct Splash { float x, y, vx, vy, life, maxLife; SDL_Color col; };
class SplashSystem {
    std::vector<Splash> drops;
public:
    void spawn(int x, int y, SDL_Color c, int count) {
        for(int i=0; i<count; i++) {
            float vx = ((rand() % 100) / 50.f) - 1.f;
            float vy = -((rand() % 100) / 50.f) - 2.f;
            float life = 0.2f + ((rand() % 100) / 400.f);
            drops.push_back({(float)x, (float)y, vx*100.f, vy*180.f, life, life, c});
        }
    }
    void update(float dt) {
        for(auto& p : drops) {
            p.x += p.vx * dt; p.y += p.vy * dt;
            p.vy += 800.f * dt; p.life -= dt;
        }
        drops.erase(std::remove_if(drops.begin(), drops.end(), [](const Splash& p){ return p.life <= 0; }), drops.end());
    }
    void draw(SDL_Renderer* ren) {
        for(const auto& p : drops) {
            SDL_Color c = p.col; c.a = (Uint8)((p.life / p.maxLife) * 255);
            fillR(ren, (int)p.x - 2, (int)p.y - 2, 4, 4, c); 
        }
    }
};

struct Confetti { float x, y, vx, vy, timer; SDL_Color col; int w, h; };
class ConfettiSystem {
    std::vector<Confetti> parts;
public:
    void spawn(int x, int y, int count) {
        for(int i=0; i<count; i++) {
            float vx = ((rand() % 200) - 100) * 3.f; 
            float vy = -((rand() % 100) + 150) * 3.f; 
            SDL_Color c = LIQUID[rand() % 10]; 
            parts.push_back({(float)x, (float)y, vx, vy, 4.f, c, (rand()%6)+6, (rand()%6)+6});
        }
    }
    void update(float dt) {
        for(auto& p : parts) {
            p.x += p.vx * dt; p.y += p.vy * dt;
            p.vy += 400.f * dt; 
            p.timer -= dt;
            p.w = std::abs((int)(std::sin(p.timer * 12.f) * 8.f)) + 2; 
        }
        parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Confetti& p){ return p.timer <= 0; }), parts.end());
    }
    void draw(SDL_Renderer* ren) {
        for(const auto& p : parts) fillR(ren, (int)p.x, (int)p.y, p.w, p.h, p.col);
    }
};

// ── Game Structures & Logic ──────────────────────────────────────────────────
const int CAP = 4;
enum class AnimPhase { NONE, LIFT, MOVE, TILT, POUR, UNTILT, RETURN, DROP, VICTORY };
enum class AppState { MAIN_MENU, PLAYING, PAUSED };

struct Tube {
    std::vector<int> liq;
    int x, y;          
    float dX, dY;      
    float angle;       
    float visualFill;  
    
    SDL_Texture* tex = nullptr;
    bool dirty = true;
    bool isComplete = false; 
};

bool isFullAndSorted(const Tube& t) {
    if(t.liq.size() != CAP) return false;
    for(int c : t.liq) if(c != t.liq[0]) return false;
    return true;
}

struct MoveRecord { int src, dst, color, amt; }; 

struct GameState {
    int diff = 1, nTubes = 8, nColors = 6;
    std::vector<Tube> tubes;
    std::vector<MoveRecord> history;
    int cur = 0, sel = -1;
    
    AnimPhase phase = AnimPhase::NONE;
    int pSrc = -1, pDst = -1, pCol = -1, pAmt = 0;
    float animT = 0.f;
    float playTime = 0.f;
    SplashSystem splashes;
    ConfettiSystem confetti;
};

void generateLevel(GameState& g) {
    if(g.diff == 0) { g.nColors = 3; g.nTubes = 5; }
    else if(g.diff == 1) { g.nColors = 6; g.nTubes = 8; }
    else { g.nColors = 9; g.nTubes = 11; } 

    for(auto& t : g.tubes) { if (t.tex) { SDL_DestroyTexture(t.tex); t.tex = nullptr; } }

    g.tubes.clear(); g.tubes.resize(g.nTubes);
    g.history.clear();
    
    for(int i=0; i<g.nColors; i++) {
        for(int j=0; j<CAP; j++) g.tubes[i].liq.push_back(i);
    }
    
    int mixes = g.nColors * 40; 
    while(mixes > 0) {
        int src = rand() % g.nTubes, dst = rand() % g.nTubes;
        if(src != dst && !g.tubes[src].liq.empty() && g.tubes[dst].liq.size() < CAP) {
            g.tubes[dst].liq.push_back(g.tubes[src].liq.back());
            g.tubes[src].liq.pop_back();
            mixes--;
        }
    }
    g.cur = 0; g.sel = -1; g.phase = AnimPhase::NONE; g.playTime = 0.f;
    for(auto& t : g.tubes) { 
        t.dirty = true; 
        t.visualFill = t.liq.size(); 
        t.isComplete = false; 
    }
}

bool checkGlobalWin(const GameState& g) {
    for(const auto& t : g.tubes) {
        if(!t.liq.empty() && !isFullAndSorted(t)) return false;
    }
    return true;
}

// ── Menu Helpers ─────────────────────────────────────────────────────────────
void drawButton(SDL_Renderer* ren, TTF_Font* f, std::string text, int x, int y, int w, int h, bool selected) {
    SDL_Color bg = selected ? SDL_Color{0, 180, 200, 255} : SDL_Color{50, 50, 70, 255};
    SDL_Color border = selected ? SDL_Color{0, 255, 255, 255} : SDL_Color{100, 100, 130, 255};
    SDL_Color txtCol = selected ? SDL_Color{255, 255, 255, 255} : SDL_Color{200, 200, 220, 255};

    // Button body
    fillR(ren, x - w/2, y - h/2, w, h, bg);
    outR(ren, x - w/2, y - h/2, w, h, border, selected ? 3 : 1);
    
    // Highlight inner top edge
    SDL_SetRenderDrawColor(ren, 255, 255, 255, selected ? 80 : 30);
    SDL_RenderDrawLine(ren, x - w/2 + 2, y - h/2 + 2, x + w/2 - 2, y - h/2 + 2);

    txC(ren, f, text, txtCol, x, y + 2);
}

// ── Visual Tube Generator ────────────────────────────────────────────────────
SDL_Texture* createTubeTexture(SDL_Renderer* ren, const Tube& t, int w, int h) {
    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, w, h);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(ren, tex);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0); SDL_RenderClear(ren);

    int radius = w / 2;
    int straightH = h - radius;
    int rimY = 15; 

    fillR(ren, 0, rimY, w, straightH - rimY, GLASS_BG);
    fillCircle(ren, radius, straightH, radius, GLASS_BG);

    int topPadding = rimY + 30; 
    int liqH = (straightH - topPadding) / CAP;

    for(size_t i=0; i<t.liq.size(); i++) {
        int color = t.liq[i];
        float amtToDraw = 1.0f;
        
        if(i == t.liq.size() - 1 && t.visualFill < t.liq.size()) {
            amtToDraw = t.visualFill - (t.liq.size() - 1);
        } else if (i >= t.visualFill) amtToDraw = 0.f;

        if(amtToDraw > 0) {
            int blockPixels = (int)(liqH * amtToDraw);
            int blockBottomY = straightH - (int)(i * liqH);
            int blockY = blockBottomY - blockPixels;
            
            fillR(ren, 3, blockY, w - 6, blockPixels, LIQUID[color]);
            
            if(i == 0) fillCircle(ren, radius, straightH, radius - 3, LIQUID[color]);

            bool isTopSegment = (i == (size_t)std::max(0.0f, std::ceil(t.visualFill) - 1.0f));
            
            if (isTopSegment && blockPixels > 0) {
                SDL_Color sCol = LIQUID[color];
                sCol.r = std::min(255, sCol.r + 40);
                sCol.g = std::min(255, sCol.g + 40);
                sCol.b = std::min(255, sCol.b + 40);
                
                fillEllipse(ren, radius, blockY, radius - 3, 6, sCol);
                drawEllipseOutline(ren, radius, blockY, radius - 3, 6, {0, 0, 0, 180});
            } else if (amtToDraw >= 1.0f) {
                drawEllipseOutline(ren, radius, blockY, radius - 3, 6, {0, 0, 0, 180});
            }
        }
    }

    fillR(ren, w - 12, rimY + 10, 5, straightH - rimY - 10, GLASS_GLINT);
    fillCircle(ren, w - 9, straightH, 2, GLASS_GLINT);

    SDL_SetRenderDrawColor(ren, GLASS_OUTLINE.r, GLASS_OUTLINE.g, GLASS_OUTLINE.b, GLASS_OUTLINE.a);
    SDL_RenderDrawLine(ren, 0, rimY, 0, straightH);
    SDL_RenderDrawLine(ren, w-1, rimY, w-1, straightH);
    drawBottomSemiCircleOutline(ren, radius, straightH, radius - 1, GLASS_OUTLINE);
    
    drawEllipseOutline(ren, radius, rimY, radius - 1, 6, {255, 255, 255, 255}); 
    drawEllipseOutline(ren, radius, rimY, radius - 2, 5, {255, 255, 255, 200}); 
    
    SDL_SetRenderTarget(ren, nullptr);
    return tex;
}

// ── Main Engine ──────────────────────────────────────────────────────────────
int main() {
    tty.open("/dev/tty1"); 
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK);
    TTF_Init(); 
    Mix_OpenAudio(44100, AUDIO_S16LSB, 1, 2048); 

    SDL_Window* win = SDL_CreateWindow("WaterSort Deluxe", 0, 0, W, H, SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND); 

    TTF_Font* fHuge = TTF_OpenFont(FONT, 64);
    TTF_Font* fBig  = TTF_OpenFont(FONT, 42); 
    TTF_Font* fMed  = TTF_OpenFont(FONT, 28);
    TTF_Font* fSml  = TTF_OpenFont(FONT, 20);

    Mix_Chunk* sndNav   = mkTone(600, 40,  0.3f, 12.f);
    Mix_Chunk* sndLift  = mkTone(800, 100, 0.4f, 6.f);
    Mix_Chunk* sndDrop  = mkTone(400, 100, 0.4f, 6.f);
    Mix_Chunk* sndPour  = mkTone(250, 400, 0.3f, 2.f, true); 
    Mix_Chunk* sndUndo  = mkTone(350, 150, 0.5f, -4.f); 
    Mix_Chunk* sndTubeDone = mkTone(1000, 200, 0.6f, 4.f); 
    Mix_Chunk* sndVictory  = mkVictoryArp(); 

    SDL_Joystick* joy = SDL_NumJoysticks() > 0 ? SDL_JoystickOpen(0) : nullptr;

    GameState g;
    generateLevel(g);
    
    AppState appState = AppState::MAIN_MENU;
    int menuSel = 0;
    
    bool running = true;
    bool axisCool = false; float axisCoolT = 0;

    int tW = 58, tH = 220; 

    Uint32 last = SDL_GetTicks();
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        // State Updates
        if(appState == AppState::PLAYING) {
            if(g.phase == AnimPhase::NONE && !checkGlobalWin(g)) g.playTime += dt;
            g.splashes.update(dt);
            g.confetti.update(dt);

            if(g.phase == AnimPhase::VICTORY && rand() % 2 == 0) g.confetti.spawn(rand() % W, -20, 2);

            int cols = (g.nTubes > 6) ? g.nTubes / 2 + (g.nTubes % 2) : g.nTubes;
            int rows = (g.nTubes > 6) ? 2 : 1;
            int sX = W/2 - ((cols - 1) * 95) / 2;
            int sY = H/2 - ((rows - 1) * 260) / 2 + 40;

            for(int i=0; i<g.nTubes; i++) {
                g.tubes[i].x = sX + (i % cols) * 95;
                g.tubes[i].y = sY + (i / cols) * 260;
                if(g.phase == AnimPhase::NONE || g.phase == AnimPhase::VICTORY || (i != g.pSrc && i != g.pDst)) {
                    g.tubes[i].dX = g.tubes[i].x;
                    g.tubes[i].dY = g.tubes[i].y - (g.sel == i ? 30 : 0);
                    g.tubes[i].angle = 0;
                }
            }

            if(g.phase != AnimPhase::NONE && g.phase != AnimPhase::VICTORY) {
                Tube& src = g.tubes[g.pSrc]; Tube& dst = g.tubes[g.pDst];
                int targetX = dst.x + (src.x > dst.x ? 110 : -110);
                int targetY = dst.y - 150; 
                float tiltAng = (src.x > dst.x ? -80.f : 80.f);

                g.animT += dt;
                if(g.phase == AnimPhase::LIFT) {
                    src.dY = src.y - (g.animT / 0.15f) * 150.f;
                    if(g.animT >= 0.15f) { g.phase = AnimPhase::MOVE; g.animT = 0; }
                }
                else if(g.phase == AnimPhase::MOVE) {
                    float prog = g.animT / 0.2f;
                    src.dX = src.x + (targetX - src.x) * prog;
                    src.dY = (src.y - 150.f) + (targetY - (src.y - 150.f)) * prog; 
                    if(g.animT >= 0.2f) { g.phase = AnimPhase::TILT; g.animT = 0; }
                }
                else if(g.phase == AnimPhase::TILT) {
                    src.dX = targetX; src.dY = targetY;
                    src.angle = tiltAng * (g.animT / 0.15f);
                    if(g.animT >= 0.15f) { g.phase = AnimPhase::POUR; g.animT = 0; Mix_PlayChannel(-1, sndPour, 0); }
                }
                else if(g.phase == AnimPhase::POUR) {
                    src.dX = targetX; src.dY = targetY; src.angle = tiltAng;
                    float pourRatio = g.animT / 0.45f;
                    
                    src.visualFill = (src.liq.size() + g.pAmt) - (g.pAmt * pourRatio);
                    dst.visualFill = (dst.liq.size() - g.pAmt) + (g.pAmt * pourRatio);
                    src.dirty = true; dst.dirty = true; 
                    
                    g.splashes.spawn(dst.x, dst.y - tH/2 + 30, LIQUID[g.pCol], 2);

                    if(g.animT >= 0.45f) { 
                        src.visualFill = src.liq.size(); dst.visualFill = dst.liq.size();
                        g.phase = AnimPhase::UNTILT; g.animT = 0; 
                    }
                }
                else if(g.phase == AnimPhase::UNTILT) {
                    src.dX = targetX; src.dY = targetY;
                    src.angle = tiltAng * (1.f - g.animT / 0.15f);
                    if(g.animT >= 0.15f) { 
                        g.phase = AnimPhase::RETURN; g.animT = 0; 
                        
                        bool wasComplete = g.tubes[g.pDst].isComplete;
                        g.tubes[g.pDst].isComplete = isFullAndSorted(g.tubes[g.pDst]);
                        if(!wasComplete && g.tubes[g.pDst].isComplete) {
                            g.confetti.spawn(dst.x, dst.y - tH/2, 50); 
                            Mix_PlayChannel(-1, sndTubeDone, 0);
                        }
                    }
                }
                else if(g.phase == AnimPhase::RETURN) {
                    float prog = g.animT / 0.2f;
                    src.angle = 0;
                    src.dX = targetX + (src.x - targetX) * prog;
                    src.dY = targetY + ((src.y - 150.f) - targetY) * prog;
                    if(g.animT >= 0.2f) { g.phase = AnimPhase::DROP; g.animT = 0; }
                }
                else if(g.phase == AnimPhase::DROP) {
                    src.dX = src.x; src.angle = 0;
                    src.dY = (src.y - 150.f) + (g.animT / 0.15f) * 150.f;
                    if(g.animT >= 0.15f) { 
                        Mix_PlayChannel(-1, sndDrop, 0);
                        
                        if(checkGlobalWin(g)) { 
                            g.phase = AnimPhase::VICTORY; 
                            menuSel = 0; // Prepare victory menu
                            Mix_PlayChannel(-1, sndVictory, 0); 
                        } else {
                            g.phase = AnimPhase::NONE; 
                        }
                    }
                }
            }
        }

        // Input Handling
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            if(e.type == SDL_JOYAXISMOTION && !axisCool) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                
                if(appState == AppState::PLAYING && g.phase == AnimPhase::NONE) {
                    int c = (g.nTubes > 6) ? g.nTubes / 2 + (g.nTubes % 2) : g.nTubes;
                    if(dx == -1 && g.cur % c > 0) { g.cur--; axisCool = true; axisCoolT = 0.15f; }
                    if(dx ==  1 && g.cur % c < c - 1 && g.cur < g.nTubes - 1) { g.cur++; axisCool = true; axisCoolT = 0.15f; }
                    if(dy == -1 && g.cur >= c) { g.cur -= c; axisCool = true; axisCoolT = 0.15f; }
                    if(dy ==  1 && g.cur + c < g.nTubes) { g.cur += c; axisCool = true; axisCoolT = 0.15f; }
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                // MAIN MENU
                if(appState == AppState::MAIN_MENU) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(2, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndDrop, 0);
                        if(menuSel == 0) { g.diff = 0; generateLevel(g); appState = AppState::PLAYING; }
                        else if(menuSel == 1) { g.diff = 1; generateLevel(g); appState = AppState::PLAYING; }
                        else if(menuSel == 2) { g.diff = 2; generateLevel(g); appState = AppState::PLAYING; }
                    }
                } 
                // PAUSE MENU
                else if(appState == AppState::PAUSED) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(3, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    
                    if(btn == BTN_A) {
                        Mix_PlayChannel(-1, sndDrop, 0);
                        if(menuSel == 0) appState = AppState::PLAYING; 
                        else if(menuSel == 1) { generateLevel(g); appState = AppState::PLAYING; } // Restart
                        else if(menuSel == 2) { // Undo
                            if(!g.history.empty()) {
                                MoveRecord m = g.history.back(); g.history.pop_back();
                                for(int i=0; i<m.amt; i++) { g.tubes[m.dst].liq.pop_back(); g.tubes[m.src].liq.push_back(m.color); }
                                g.tubes[m.src].dirty = true; g.tubes[m.dst].dirty = true;
                                g.tubes[m.dst].isComplete = false; 
                                g.sel = -1;
                            }
                            appState = AppState::PLAYING;
                        }
                        else if(menuSel == 3) { appState = AppState::MAIN_MENU; menuSel = 0; } // Exit
                    }
                    if(btn == BTN_B || btn == BTN_STA) appState = AppState::PLAYING; // Resume
                }
                // VICTORY SCREEN
                else if(appState == AppState::PLAYING && g.phase == AnimPhase::VICTORY) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(1, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndDrop, 0);
                        if(menuSel == 0) { generateLevel(g); } // Next Level
                        else { appState = AppState::MAIN_MENU; menuSel = 0; }
                    }
                }
                // IN-GAME
                else if(appState == AppState::PLAYING && g.phase == AnimPhase::NONE) {
                    int c = (g.nTubes > 6) ? g.nTubes / 2 + (g.nTubes % 2) : g.nTubes;
                    if(btn == BTN_DL && g.cur % c > 0) g.cur--;
                    if(btn == BTN_DR && g.cur % c < c - 1 && g.cur < g.nTubes - 1) g.cur++;
                    if(btn == BTN_DU && g.cur >= c) g.cur -= c;
                    if(btn == BTN_DD && g.cur + c < g.nTubes) g.cur += c;
                    
                    if(btn == BTN_B && g.sel != -1) { g.sel = -1; Mix_PlayChannel(-1, sndDrop, 0); }

                    if(btn == BTN_A) {
                        if(g.sel == -1) {
                            if(!g.tubes[g.cur].liq.empty()) { 
                                g.sel = g.cur; Mix_PlayChannel(-1, sndLift, 0); 
                            }
                        } else {
                            int src = g.sel, dst = g.cur;
                            bool canPour = false; int amt = 0;
                            if(src != dst && g.tubes[dst].liq.size() < CAP) {
                                int top = g.tubes[src].liq.back();
                                if(g.tubes[dst].liq.empty() || g.tubes[dst].liq.back() == top) {
                                    canPour = true;
                                    for(int i=g.tubes[src].liq.size()-1; i>=0; i--) {
                                        if(g.tubes[src].liq[i] == top && g.tubes[dst].liq.size()+amt < CAP) amt++; else break;
                                    }
                                }
                            }
                            if(canPour) {
                                g.pSrc = src; g.pDst = dst; g.pCol = g.tubes[src].liq.back(); g.pAmt = amt;
                                g.phase = AnimPhase::LIFT; g.animT = 0.f;
                                g.history.push_back({src, dst, g.pCol, amt}); 
                                
                                for(int i=0; i<amt; i++) {
                                    g.tubes[src].liq.pop_back();
                                    g.tubes[dst].liq.push_back(g.pCol);
                                }
                            } else { Mix_PlayChannel(-1, sndNav, 0); }
                            g.sel = -1;
                        }
                    }
                    if(btn == BTN_STA || btn == BTN_SEL) { appState = AppState::PAUSED; menuSel = 0; }
                }
            }
        }

        // ── Render Frame ──────────────────────────────────────────────────────
        for(int y = 0; y < H; y++) {
            float fac = (float)y / H;
            SDL_SetRenderDrawColor(ren, (Uint8)(10 + fac*10), (Uint8)(10 + fac*15), (Uint8)(20 + fac*25), 255);
            SDL_RenderDrawLine(ren, 0, y, W, y);
        }

        if(appState == AppState::MAIN_MENU) {
            txC(ren, fHuge, "WATER SORT", {0, 0, 0, 150}, W/2 + 4, H/2 - 196); // Shadow
            txC(ren, fHuge, "WATER SORT", {0, 255, 255, 255}, W/2, H/2 - 200);
            
            drawButton(ren, fMed, "Easy (5 Tubes)", W/2, H/2 - 40, 300, 60, menuSel == 0);
            drawButton(ren, fMed, "Medium (8 Tubes)", W/2, H/2 + 40, 300, 60, menuSel == 1);
            drawButton(ren, fMed, "Hard (11 Tubes)", W/2, H/2 + 120, 300, 60, menuSel == 2);
            
        } 
        else if (appState == AppState::PLAYING || appState == AppState::PAUSED) {
            
            if(appState == AppState::PLAYING && g.phase == AnimPhase::NONE && g.phase != AnimPhase::VICTORY) {
                fillR(ren, g.tubes[g.cur].dX - tW/2 - 15, g.tubes[g.cur].dY - tH/2 - 15, tW + 30, tH + 30, {255, 255, 255, 20});
                outR(ren, g.tubes[g.cur].dX - tW/2 - 15, g.tubes[g.cur].dY - tH/2 - 15, tW + 30, tH + 30, {0, 255, 255, 150}, 3);
            }

            if(g.phase == AnimPhase::POUR) {
                float angleRad = g.tubes[g.pSrc].angle * (M_PI / 180.f);
                float lipX = g.tubes[g.pSrc].dX + sinf(angleRad) * (tH/2);
                float lipY = g.tubes[g.pSrc].dY - cosf(angleRad) * (tH/2);
                float dstX = g.tubes[g.pDst].dX;
                float dstY = g.tubes[g.pDst].dY - tH/2 + 10;
                float ctrlX = dstX; 
                float ctrlY = lipY - 30.f; 
                drawBezierStream(ren, lipX, lipY, ctrlX, ctrlY, dstX, dstY, LIQUID[g.pCol], 8.f);
            }

            for(int i=0; i<g.nTubes; i++) {
                if(g.tubes[i].dirty) {
                    if(g.tubes[i].tex) SDL_DestroyTexture(g.tubes[i].tex);
                    g.tubes[i].tex = createTubeTexture(ren, g.tubes[i], tW, tH);
                    g.tubes[i].dirty = false;
                }
                SDL_Rect dstRect = {(int)g.tubes[i].dX - tW/2, (int)g.tubes[i].dY - tH/2, tW, tH};
                SDL_Point center = {tW/2, tH/2};
                SDL_RenderCopyEx(ren, g.tubes[i].tex, nullptr, &dstRect, g.tubes[i].angle, &center, SDL_FLIP_NONE);
            }

            g.splashes.draw(ren);
            g.confetti.draw(ren);

            // Overlay Top HUD (Clock/Menu Hint)
            if(g.phase != AnimPhase::VICTORY) {
                fillR(ren, 0, 0, W, 50, {0, 0, 0, 150});
                char timeStr[16];
                sprintf(timeStr, "TIME: %02d:%02d", (int)g.playTime / 60, (int)g.playTime % 60);
                txC(ren, fMed, timeStr, {255, 255, 255, 255}, W/2, 25);
                txC(ren, fSml, "Start: Menu", {180, 180, 200, 255}, W - 80, 25);
            }

            if(g.phase == AnimPhase::VICTORY) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 180}); // Darken board
                txC(ren, fHuge, "LEVEL CLEARED", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); // Shadow
                txC(ren, fHuge, "LEVEL CLEARED", {255, 255, 50, 255}, W/2, H/2 - 140);
                
                drawButton(ren, fMed, "Next Level", W/2, H/2 + 20, 260, 60, menuSel == 0);
                drawButton(ren, fMed, "Main Menu", W/2, H/2 + 100, 260, 60, menuSel == 1);
            }

            if(appState == AppState::PAUSED) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 200}); // Darken board
                txC(ren, fHuge, "PAUSED", {0, 0, 0, 150}, W/2 + 4, H/2 - 216); // Shadow
                txC(ren, fHuge, "PAUSED", {255, 255, 255, 255}, W/2, H/2 - 220);
                
                drawButton(ren, fMed, "Resume", W/2, H/2 - 60, 240, 60, menuSel == 0);
                drawButton(ren, fMed, "Restart", W/2, H/2 + 20, 240, 60, menuSel == 1);
                drawButton(ren, fMed, "Undo Move", W/2, H/2 + 100, 240, 60, menuSel == 2);
                drawButton(ren, fMed, "Exit to Menu", W/2, H/2 + 180, 240, 60, menuSel == 3);
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    // Cleanup
    if(joy) SDL_JoystickClose(joy);
    for(auto& t : g.tubes) { if(t.tex) SDL_DestroyTexture(t.tex); }
    SDL_free(sndNav->abuf); SDL_free(sndNav); SDL_free(sndLift->abuf); SDL_free(sndLift);
    SDL_free(sndDrop->abuf); SDL_free(sndDrop); SDL_free(sndPour->abuf); SDL_free(sndPour);
    SDL_free(sndUndo->abuf); SDL_free(sndUndo);
    SDL_free(sndTubeDone->abuf); SDL_free(sndTubeDone); 
    SDL_free(sndVictory->abuf); SDL_free(sndVictory); 
    TTF_CloseFont(fHuge); TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win);
    Mix_CloseAudio(); Mix_Quit(); TTF_Quit(); SDL_Quit();
    return 0;
}