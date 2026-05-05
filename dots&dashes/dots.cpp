#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <fstream>
#include <string>
#include <cmath>
#include <vector>
#include <algorithm>

// ── Hardware & Game Constants ────────────────────────────────────────────────
const int W = 720, H = 720, FPS = 60; // 720x720 hardware resolution[cite: 1]
const char* FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"; // Confirmed font path[cite: 1]

// Controller mapping from r36ultra_gamedev_notes.md[cite: 1]
const int BTN_A=1, BTN_B=0, BTN_SEL=12, BTN_STA=13;
const int BTN_DU=8, BTN_DD=9, BTN_DL=10, BTN_DR=11; // DPad fires as buttons[cite: 1]
const int AXIS_LY=1, AXIS_LX=0;

// ── Colours ───────────────────────────────────────────────────────────────────
const SDL_Color WHITE  = {255, 255, 255, 255};
const SDL_Color GREY   = {150, 150, 160, 255};
const SDL_Color DIM    = {55, 55, 75, 255};
const SDL_Color BG     = {18, 18, 28, 255}; // Deeper, richer background

// Neon Pop Colours for UI
const SDL_Color NEON_PINK = {255, 50, 150, 255};
const SDL_Color NEON_CYAN = {0, 255, 255, 255};
const SDL_Color MENU_BG   = {30, 25, 50, 250};

// 5 Player Colours (Brightened for screen pop)
const SDL_Color PCOL[5] = {
    {255, 60,  80,  255},  // P1: Vibrant Red/Pink
    { 0,  220, 255, 255},  // P2: Bright Cyan
    { 50, 255, 100, 255},  // P3: Neon Green
    {255, 230,  0,  255},  // P4: Electric Yellow
    {180,  80, 255, 255}   // P5: Vivid Purple
};

// ── Helpers (Drawing & Audio) ─────────────────────────────────────────────────
static std::ofstream tty;
void log(const std::string& s) { tty << s << "\n"; tty.flush(); } // Log to /dev/tty1[cite: 1]

void fillR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect rc{x, y, w, h}; SDL_RenderFillRect(r, &rc);
}

void outR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c, int t=1) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for(int i=0; i<t; i++) {
        SDL_Rect rc{x+i, y+i, w-2*i, h-2*i}; SDL_RenderDrawRect(r, &rc);
    }
}

void txC(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y) {
    SDL_Surface* sf = TTF_RenderText_Blended(f, s.c_str(), c); if(!sf) return;
    SDL_Texture* tx = SDL_CreateTextureFromSurface(r, sf);
    SDL_Rect rc{x - sf->w/2, y - sf->h/2, sf->w, sf->h};
    SDL_RenderCopy(r, tx, nullptr, &rc);
    SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

// Procedural sound generators for mono setup[cite: 1]
Mix_Chunk* mkTone(int hz, int ms, float vol, float decay = 6.f) {
    int n = 44100 * ms / 1000;
    Mix_Chunk* c = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b = (Uint8*)SDL_malloc(n * 2);
    c->allocated = 1; c->abuf = b; c->alen = n * 2; c->volume = 128;
    for(int i=0; i<n; i++) {
        float t = (float)i / 44100.f;
        float env = expf(-decay * (float)i/n); 
        Sint16 out = (Sint16)(env * 28000 * vol * sinf(2 * M_PI * hz * t));
        b[i*2] = out & 0xFF; b[i*2+1] = (out >> 8) & 0xFF;
    }
    return c;
}

// ── Game Logic ────────────────────────────────────────────────────────────────
enum class Screen { MENU, SETUP, PLAYING, WIN };

struct GameState {
    int R=4, C=4;      
    int numP=2;        
    int turn=0;        
    int scores[5]={0};
    
    bool hLine[11][11]={false}; 
    bool vLine[11][11]={false};
    int boxOwner[10][10]={0}; 
    
    int cx=0, cy=0;    
    bool cH=true;      
};

void newGame(GameState& g) {
    for(int r=0; r<11; r++) for(int c=0; c<11; c++) {
        g.hLine[r][c] = false; g.vLine[r][c] = false;
        if(r<10 && c<10) g.boxOwner[r][c] = 0;
    }
    for(int i=0; i<5; i++) g.scores[i] = 0;
    g.turn = 0; g.cx = 0; g.cy = 0; g.cH = true;
}

bool checkBoxes(GameState& g) {
    bool scored = false;
    if(g.cH) {
        int r = g.cy, c = g.cx;
        if(r > 0 && g.hLine[r-1][c] && g.vLine[r-1][c] && g.vLine[r-1][c+1] && g.boxOwner[r-1][c] == 0) {
            g.boxOwner[r-1][c] = g.turn + 1; g.scores[g.turn]++; scored = true;
        }
        if(r < g.R && g.hLine[r+1][c] && g.vLine[r][c] && g.vLine[r][c+1] && g.boxOwner[r][c] == 0) {
            g.boxOwner[r][c] = g.turn + 1; g.scores[g.turn]++; scored = true;
        }
    } else { 
        int r = g.cy, c = g.cx;
        if(c > 0 && g.vLine[r][c-1] && g.hLine[r][c-1] && g.hLine[r+1][c-1] && g.boxOwner[r][c-1] == 0) {
            g.boxOwner[r][c-1] = g.turn + 1; g.scores[g.turn]++; scored = true;
        }
        if(c < g.C && g.vLine[r][c+1] && g.hLine[r][c] && g.hLine[r+1][c] && g.boxOwner[r][c] == 0) {
            g.boxOwner[r][c] = g.turn + 1; g.scores[g.turn]++; scored = true;
        }
    }
    return scored;
}

// ── Polished Menus ────────────────────────────────────────────────────────────
void drawMenu(SDL_Renderer* ren, TTF_Font* fB, TTF_Font* fM, TTF_Font* fS,
              const std::string& title, const std::vector<std::string>& items, int sel) {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    fillR(ren, 0, 0, W, H, {0, 0, 0, 210}); // Dim background deeper for contrast
    
    int boxW = 580; // Much wider to prevent spilling on 4-inch display
    int itemH = 75;
    int ph = 140 + items.size() * itemH;
    int py = H/2 - ph/2;
    int px = W/2 - boxW/2;

    // Drop Shadow
    fillR(ren, px + 8, py + 8, boxW, ph, {0, 0, 0, 180});
    // Main UI Box
    fillR(ren, px, py, boxW, ph, MENU_BG);
    // Neon Cyan Glow Border
    outR(ren, px, py, boxW, ph, NEON_CYAN, 4);

    // Title with 3D drop shadow
    txC(ren, fB, title, {0, 0, 0, 255}, W/2 + 3, py + 53);
    txC(ren, fB, title, NEON_PINK, W/2, py + 50);

    for(int i=0; i<(int)items.size(); i++) {
        bool s = (i == sel);
        int itemY = py + 140 + i * itemH;
        
        if (s) {
            // Neon highlighted selection box
            fillR(ren, px + 40, itemY - 32, boxW - 80, 64, {0, 255, 255, 60});
            outR(ren, px + 40, itemY - 32, boxW - 80, 64, NEON_CYAN, 2);
        }

        txC(ren, fM, items[i], s ? WHITE : GREY, W/2, itemY);
    }
}

// ── Main Loop ─────────────────────────────────────────────────────────────────
int main() {
    tty.open("/dev/tty1"); 
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init(); 
    // 2048 buffer required for RK3326 ALSA driver, 1 channel for mono[cite: 1]
    Mix_OpenAudio(44100, AUDIO_S16LSB, 1, 2048);

    SDL_Window* win = SDL_CreateWindow("", 0, 0, W, H, SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND); // Required quirk[cite: 1]

    // Scaled up fonts for 4-inch display legibility
    TTF_Font* fBig = TTF_OpenFont(FONT, 52); 
    TTF_Font* fMed = TTF_OpenFont(FONT, 30);
    TTF_Font* fSml = TTF_OpenFont(FONT, 20);

    // Audio library
    Mix_Chunk* sndPlace   = mkTone(300, 100, 0.6f);
    Mix_Chunk* sndScore   = mkTone(880, 250, 0.8f);
    Mix_Chunk* sndNav     = mkTone(600, 40,  0.4f, 12.f); // Short UI tick
    Mix_Chunk* sndConfirm = mkTone(900, 80,  0.5f,  8.f); // Bright UI confirm
    Mix_Chunk* sndCancel  = mkTone(400, 80,  0.5f,  8.f); // Lower cancel sound

    SDL_Joystick* joy = SDL_NumJoysticks() > 0 ? SDL_JoystickOpen(0) : nullptr;

    GameState g;
    Screen screen = Screen::MENU;
    int mSel = 0, setupRow = 0;
    bool running = true;
    bool axisCool = false; float axisCoolT = 0; 

    Uint32 last = SDL_GetTicks();
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            // Analogue Stick with Cooldown[cite: 1]
            if(e.type == SDL_JOYAXISMOTION && screen == Screen::PLAYING && !axisCool) {
                int dx=0, dy=0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                if(dx || dy) {
                    g.cx = std::max(0, std::min(g.cx + dx, g.cH ? g.C - 1 : g.C));
                    g.cy = std::max(0, std::min(g.cy + dy, g.cH ? g.R : g.R - 1));
                    axisCool = true; axisCoolT = 0.15f;
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                if(screen == Screen::MENU) {
                    if(btn == BTN_DU) { mSel = (mSel - 1 + 2) % 2; Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { mSel = (mSel + 1) % 2;     Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A) {
                        Mix_PlayChannel(-1, sndConfirm, 0);
                        if(mSel == 0) { screen = Screen::SETUP; setupRow = 0; }
                        else running = false;
                    }
                } 
                else if(screen == Screen::SETUP) {
                    if(btn == BTN_DU) { setupRow = (setupRow - 1 + 3) % 3; Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { setupRow = (setupRow + 1) % 3;     Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DL || btn == BTN_DR) {
                        Mix_PlayChannel(-1, sndNav, 0);
                        int d = (btn == BTN_DL) ? -1 : 1;
                        if(setupRow == 0) g.R = g.C = std::max(3, std::min(10, g.R + d));
                        if(setupRow == 1) g.numP = std::max(2, std::min(5, g.numP + d));
                    }
                    if(btn == BTN_A && setupRow == 2) {
                        Mix_PlayChannel(-1, sndConfirm, 0);
                        newGame(g); screen = Screen::PLAYING;
                    }
                    if(btn == BTN_B) { Mix_PlayChannel(-1, sndCancel, 0); screen = Screen::MENU; mSel = 0; }
                }
                else if(screen == Screen::PLAYING) {
                    // DPad mapping triggers here[cite: 1]
                    if(btn == BTN_DL) g.cx = std::max(0, g.cx - 1);
                    if(btn == BTN_DR) g.cx = std::min(g.cx + 1, g.cH ? g.C - 1 : g.C);
                    if(btn == BTN_DU) g.cy = std::max(0, g.cy - 1);
                    if(btn == BTN_DD) g.cy = std::min(g.cy + 1, g.cH ? g.R : g.R - 1);
                    
                    if(btn == BTN_B) {
                        g.cH = !g.cH;
                        if(g.cH && g.cx == g.C) g.cx = g.C - 1;
                        if(!g.cH && g.cy == g.R) g.cy = g.R - 1;
                    }
                    
                    if(btn == BTN_A) {
                        bool valid = false;
                        if(g.cH && !g.hLine[g.cy][g.cx]) { g.hLine[g.cy][g.cx] = true; valid = true; }
                        if(!g.cH && !g.vLine[g.cy][g.cx]) { g.vLine[g.cy][g.cx] = true; valid = true; }
                        
                        if(valid) {
                            if(checkBoxes(g)) {
                                Mix_PlayChannel(-1, sndScore, 0);
                                int total = 0; for(int i=0; i<g.numP; i++) total += g.scores[i];
                                if(total == g.R * g.C) { screen = Screen::WIN; mSel = 0; }
                            } else {
                                Mix_PlayChannel(-1, sndPlace, 0);
                                g.turn = (g.turn + 1) % g.numP;
                            }
                        }
                    }
                    if(btn == BTN_STA || btn == BTN_SEL) { Mix_PlayChannel(-1, sndCancel, 0); screen = Screen::MENU; mSel = 0; }
                }
                else if(screen == Screen::WIN) {
                    if(btn == BTN_A) { Mix_PlayChannel(-1, sndConfirm, 0); screen = Screen::MENU; mSel = 0; }
                }
            }
        }

        // ── Render ────────────────────────────────────────────────────────────
        fillR(ren, 0, 0, W, H, BG);

        if(screen == Screen::PLAYING || screen == Screen::WIN) {
            // UI Header
            for(int i=0; i<g.numP; i++) {
                int px = 50 + i * (620 / g.numP);
                SDL_Color c = PCOL[i]; if(i != g.turn && screen != Screen::WIN) c.a = 70; // Fade non-active players more
                txC(ren, fMed, "P" + std::to_string(i+1) + ": " + std::to_string(g.scores[i]), c, px + 40, 50);
            }
            if(screen == Screen::PLAYING) {
                txC(ren, fSml, "A: Place  |  B: Rotate  |  Select: Pause", GREY, W/2, H - 30);
            }

            // Board Math
            int pad = 60, topY = 140;
            int bSize = W - 2*pad;
            int cell = bSize / g.C;
            int offX = (W - (g.C * cell)) / 2;
            int th = std::max(6, 16 - g.C); 

            // Claimed Boxes
            for(int r=0; r<g.R; r++) for(int c=0; c<g.C; c++) {
                if(g.boxOwner[r][c] > 0) {
                    SDL_Color pCol = PCOL[g.boxOwner[r][c] - 1]; pCol.a = 150;
                    fillR(ren, offX + c*cell + th/2, topY + r*cell + th/2, cell - th, cell - th, pCol);
                }
            }

            // Placed Lines
            for(int r=0; r<=g.R; r++) for(int c=0; c<g.C; c++) {
                if(g.hLine[r][c]) fillR(ren, offX + c*cell, topY + r*cell - th/2, cell, th, WHITE);
            }
            for(int r=0; r<g.R; r++) for(int c=0; c<=g.C; c++) {
                if(g.vLine[r][c]) fillR(ren, offX + c*cell - th/2, topY + r*cell, th, cell, WHITE);
            }

            // Dots
            for(int r=0; r<=g.R; r++) for(int c=0; c<=g.C; c++) {
                fillR(ren, offX + c*cell - th, topY + r*cell - th, th*2, th*2, DIM);
            }

            // Blinking Cursor
            if(screen == Screen::PLAYING) {
                float pulse = (sinf(now * 0.008f) + 1.f) * 0.5f;
                SDL_Color cc = PCOL[g.turn]; cc.a = 100 + (Uint8)(pulse * 155);
                if(g.cH) fillR(ren, offX + g.cx*cell, topY + g.cy*cell - th/2, cell, th, cc);
                else     fillR(ren, offX + g.cx*cell - th/2, topY + g.cy*cell, th, cell, cc);
            }
        }

        if(screen == Screen::MENU) {
            drawMenu(ren, fBig, fMed, fSml, "DOTS & DASHES", {"Play Game", "Exit to OS"}, mSel);
        } else if(screen == Screen::SETUP) {
            std::vector<std::string> opts = {
                "Grid Size: < " + std::to_string(g.R) + "x" + std::to_string(g.C) + " >",
                "Players: < " + std::to_string(g.numP) + " >",
                "START GAME"
            };
            drawMenu(ren, fBig, fMed, fSml, "MATCH SETUP", opts, setupRow);
            txC(ren, fSml, "D-Pad L/R to adjust | B to go back", NEON_CYAN, W/2, H - 75);
        } else if(screen == Screen::WIN) {
            // Find Winner
            int maxSc = -1, winner = -1, tieCount = 0;
            for(int i=0; i<g.numP; i++) {
                if(g.scores[i] > maxSc) { maxSc = g.scores[i]; winner = i; tieCount = 1; }
                else if(g.scores[i] == maxSc) { tieCount++; }
            }
            std::string wText = (tieCount > 1) ? "IT'S A TIE!" : "PLAYER " + std::to_string(winner+1) + " WINS!";
            drawMenu(ren, fBig, fMed, fSml, wText, {"Return to Menu"}, mSel);
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    if(joy) SDL_JoystickClose(joy);
    SDL_free(sndPlace->abuf);   SDL_free(sndPlace);
    SDL_free(sndScore->abuf);   SDL_free(sndScore);
    SDL_free(sndNav->abuf);     SDL_free(sndNav);
    SDL_free(sndConfirm->abuf); SDL_free(sndConfirm);
    SDL_free(sndCancel->abuf);  SDL_free(sndCancel);
    TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win);
    Mix_CloseAudio(); Mix_Quit(); TTF_Quit(); SDL_Quit();
    return 0;
}