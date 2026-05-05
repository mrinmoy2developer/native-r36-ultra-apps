#include "ark_engine.hpp"
#include <vector>
#include <stack>
#include <string>
#include <cstdlib>
#include <ctime>
#include <cmath>
#include <algorithm>

// ── Game Specific Theming ────────────────────────────────────────────────────
const SDL_Color COL_BG       = { 15,  18,  25, 255};
const SDL_Color COL_WALL     = { 50, 200, 255, 255}; // Neon Blue walls
const SDL_Color COL_PLAYER   = {255, 255, 255, 255}; // White Block
const SDL_Color COL_GOAL     = { 50, 255, 100, 255}; // Neon Green Portal
const SDL_Color COL_TRAIL    = { 50,  90, 150, 100}; // Faint blue trail

enum class AppState { MAIN_MENU, PLAYING, PAUSED, LEVEL_DONE, HELP };

// ── Maze Logic ───────────────────────────────────────────────────────────────
struct Cell {
    bool top = true;
    bool right = true;
    bool bottom = true;
    bool left = true;
    bool visited = false; 
    bool playerVisited = false; 
};

struct MazeGame {
    int level = 1;
    int cols = 8;
    int rows = 8;
    std::vector<Cell> grid;
    
    int px = 0, py = 0; // Player pos
    int gx = 0, gy = 0; // Goal pos
    
    float playTime = 0.f;
    bool showTrail = true;
    bool goatMode = false; // Toggle for the torch effect
    
    float moveTimer = 0.f;
    float moveThreshold = 0.05f; 
};

// Procedural Generation using Recursive Backtracking
void generateMaze(MazeGame& g) {
    g.cols = std::min(35, 6 + (g.level * 2)); // Starts at 8x8, caps at 35x35
    g.rows = g.cols;
    g.grid.assign(g.cols * g.rows, Cell());
    
    std::stack<int> stack;
    int curr = 0;
    g.grid[curr].visited = true;
    int visitedCells = 1;

    auto getNeighbors = [&](int idx) {
        std::vector<int> neighbors;
        int x = idx % g.cols;
        int y = idx / g.cols;
        if (y > 0 && !g.grid[idx - g.cols].visited) neighbors.push_back(0); // UP
        if (x < g.cols - 1 && !g.grid[idx + 1].visited) neighbors.push_back(1); // RIGHT
        if (y < g.rows - 1 && !g.grid[idx + g.cols].visited) neighbors.push_back(2); // DOWN
        if (x > 0 && !g.grid[idx - 1].visited) neighbors.push_back(3); // LEFT
        return neighbors;
    };

    while (visitedCells < g.cols * g.rows) {
        auto neighbors = getNeighbors(curr);
        if (!neighbors.empty()) {
            stack.push(curr);
            int dir = neighbors[rand() % neighbors.size()];
            int next = curr;
            
            if (dir == 0) { next = curr - g.cols; g.grid[curr].top = false; g.grid[next].bottom = false; }
            else if (dir == 1) { next = curr + 1; g.grid[curr].right = false; g.grid[next].left = false; }
            else if (dir == 2) { next = curr + g.cols; g.grid[curr].bottom = false; g.grid[next].top = false; }
            else if (dir == 3) { next = curr - 1; g.grid[curr].left = false; g.grid[next].right = false; }

            curr = next;
            g.grid[curr].visited = true;
            visitedCells++;
        } else if (!stack.empty()) {
            curr = stack.top();
            stack.pop();
        }
    }

    g.px = 0; g.py = 0;
    g.gx = g.cols - 1; g.gy = g.rows - 1;
    g.grid[0].playerVisited = true;
    g.playTime = 0.f;
}

// ── Main Engine ──────────────────────────────────────────────────────────────
int main() {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Joystick* joy = nullptr;
    
    if(!InitArkOS(&win, &ren, &joy)) return -1;
    srand((unsigned)time(nullptr));

    TTF_Font* fHuge = TTF_OpenFont(FONT_PATH, 64);
    TTF_Font* fBig  = TTF_OpenFont(FONT_PATH, 42); 
    TTF_Font* fMed  = TTF_OpenFont(FONT_PATH, 28);
    TTF_Font* fSml  = TTF_OpenFont(FONT_PATH, 20);

    Mix_Chunk* sndNav   = mkTone(600, 40,  0.3f, 12.f);
    Mix_Chunk* sndPop   = mkTone(800, 60,  0.4f, 8.f);
    Mix_Chunk* sndBump  = mkTone(200, 50,  0.3f, 10.f, true); 
    Mix_Chunk* sndWin   = mkVictoryArp(); 

    MazeGame g;
    ConfettiSystem confetti;
    
    AppState appState = AppState::MAIN_MENU;
    int menuSel = 0;
    int helpScrollY = 0;

    bool running = true;
    bool axisCool = false; float axisCoolT = 0;

    int holdDx = 0, holdDy = 0;

    Uint32 last = SDL_GetTicks();
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        if(appState == AppState::PLAYING) g.playTime += dt;
        if(appState == AppState::LEVEL_DONE) {
            confetti.update(dt);
            if(rand() % 3 == 0) confetti.spawn(rand() % W, -20, 1);
        }

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            if(e.type == SDL_JOYAXISMOTION) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                
                if(appState == AppState::PLAYING) {
                    holdDx = dx; holdDy = dy;
                } else if (!axisCool && (dx || dy)) {
                    if (appState == AppState::HELP && dy) {
                        helpScrollY = std::max(0, std::min(250, helpScrollY + dy * 30));
                    }
                    axisCool = true; axisCoolT = 0.15f;
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                if(appState == AppState::MAIN_MENU) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(3, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        if(menuSel == 0) { g.goatMode = false; g.level = 1; generateMaze(g); appState = AppState::PLAYING; }
                        else if(menuSel == 1) { g.goatMode = true; g.level = 1; generateMaze(g); appState = AppState::PLAYING; }
                        else if(menuSel == 2) { appState = AppState::HELP; helpScrollY = 0; }
                        else if(menuSel == 3) { running = false; }
                    }
                }
                else if(appState == AppState::HELP) {
                    if(btn == BTN_DU) helpScrollY = std::max(0, helpScrollY - 40);
                    if(btn == BTN_DD) helpScrollY = std::min(250, helpScrollY + 40);
                    if(btn == BTN_B || btn == BTN_STA || btn == BTN_A) { 
                        appState = AppState::MAIN_MENU; 
                        Mix_PlayChannel(-1, sndNav, 0); 
                    }
                }
                else if(appState == AppState::LEVEL_DONE) {
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        g.level++;
                        generateMaze(g);
                        appState = AppState::PLAYING;
                    }
                }
                else if(appState == AppState::PAUSED) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(1, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        if(menuSel == 0) appState = AppState::PLAYING; 
                        else { appState = AppState::MAIN_MENU; menuSel = 0; } 
                    }
                    if(btn == BTN_B || btn == BTN_STA) appState = AppState::PLAYING; 
                }
                else if(appState == AppState::PLAYING) {
                    if(btn == BTN_STA) { appState = AppState::PAUSED; menuSel = 0; holdDx = 0; holdDy = 0; }
                    if(btn == BTN_Y || btn == BTN_L1 || btn == BTN_R1) {
                        g.showTrail = !g.showTrail;
                        Mix_PlayChannel(-1, sndNav, 0);
                    }

                    if(btn == BTN_DL) holdDx = -1;
                    if(btn == BTN_DR) holdDx = 1;
                    if(btn == BTN_DU) holdDy = -1;
                    if(btn == BTN_DD) holdDy = 1;
                }
            }

            if(e.type == SDL_JOYBUTTONUP && appState == AppState::PLAYING) {
                int btn = e.jbutton.button;
                if(btn == BTN_DL || btn == BTN_DR) holdDx = 0;
                if(btn == BTN_DU || btn == BTN_DD) holdDy = 0;
            }
        }

        // ── Gameplay Movement Processing ──
        if(appState == AppState::PLAYING) {
            g.moveTimer += dt;
            
            if((holdDx != 0 || holdDy != 0) && g.moveTimer >= g.moveThreshold) {
                g.moveTimer = 0.f;
                int idx = g.py * g.cols + g.px;
                bool moved = false;

                if(holdDx == -1 && !g.grid[idx].left)   { g.px--; moved = true; }
                else if(holdDx == 1 && !g.grid[idx].right) { g.px++; moved = true; }
                else if(holdDy == -1 && !g.grid[idx].top)  { g.py--; moved = true; }
                else if(holdDy == 1 && !g.grid[idx].bottom){ g.py++; moved = true; }

                if(moved) {
                    g.grid[g.py * g.cols + g.px].playerVisited = true;
                    if(g.px == g.gx && g.py == g.gy) {
                        appState = AppState::LEVEL_DONE;
                        holdDx = 0; holdDy = 0;
                        Mix_PlayChannel(-1, sndWin, 0);
                    }
                } else {
                    static float bumpCool = 0.f;
                    if(now - bumpCool > 200) { Mix_PlayChannel(-1, sndBump, 0); bumpCool = now; }
                }
            }
        }

        // ── Render Frame ──────────────────────────────────────────────────────
        fillR(ren, 0, 0, W, H, COL_BG);

        if(appState == AppState::MAIN_MENU) {
            txC(ren, fHuge, "NEON MAZE", {0, 0, 0, 150}, W/2 + 4, H/2 - 176); 
            txC(ren, fHuge, "NEON MAZE", COL_WALL, W/2, H/2 - 180);
            
            drawButton(ren, fMed, "Normal Run", W/2, H/2 - 50, 260, 50, menuSel == 0);
            drawButton(ren, fMed, "Goat Mode",  W/2, H/2 + 10, 260, 50, menuSel == 1);
            drawButton(ren, fMed, "How to Play",W/2, H/2 + 70, 260, 50, menuSel == 2);
            drawButton(ren, fMed, "Quit to OS", W/2, H/2 + 130, 260, 50, menuSel == 3);
        }
        else if(appState == AppState::HELP) {
            txC(ren, fBig, "HOW TO PLAY", COL_WALL, W/2, 60);
            SDL_Rect clip = {40, 110, W - 80, H - 160}; SDL_RenderSetClipRect(ren, &clip);
            std::vector<std::string> lines = {
                "Navigate the maze from the top-left to",
                "the neon green portal at the bottom-right.",
                "",
                "GOAT MODE:",
                "Tests your memory! The entire maze is",
                "shrouded in darkness, visible only by the",
                "light of your flickering torch.",
                "",
                "CONTROLS:",
                "D-Pad / Stick : Move block",
                "Hold Dir      : Continuous sliding",
                "Y / L1 / R1   : Toggle Breadcrumb Trail",
                "START         : Pause Menu",
            };
            int ty = 120 - helpScrollY;
            for(auto& l : lines) { if(ty > 80 && ty < H) txL(ren, fSml, l, COLOR_WHITE, 60, ty); ty += 30; }
            SDL_RenderSetClipRect(ren, nullptr);
            txC(ren, fSml, "Press B or A to return", {150, 160, 180, 255}, W/2, H - 30);
        }
        else {
            // HUD
            fillR(ren, 0, 0, W, 80, {0, 0, 0, 150});
            std::string lvlTxt = g.goatMode ? "GOAT LVL: " : "LEVEL: ";
            txC(ren, fMed, lvlTxt + std::to_string(g.level), COLOR_WHITE, 120, 40);
            char timeStr[16]; sprintf(timeStr, "TIME: %02d:%02d", (int)g.playTime / 60, (int)g.playTime % 60);
            txC(ren, fMed, timeStr, COLOR_WHITE, W - 120, 40);
            txC(ren, fSml, g.showTrail ? "TRAIL: ON" : "TRAIL: OFF", {150, 160, 180, 255}, W/2, 40);

            // ── Dynamic Rendering Setup & Resizing ──
            int availableW = W - 60; 
            int availableH = H - 120; // Accounts for 80px HUD + 40px bottom padding
            int cellSize = std::min(availableW / g.cols, availableH / g.rows);
            int wall_t = std::max(2, cellSize / 8); 
            
            int board_w = g.cols * cellSize;
            int board_h = g.rows * cellSize;
            int offX = (W - board_w) / 2;
            int offY = 80 + (H - 80 - board_h) / 2;

            // ── Goat Mode Torch Math ──
            float pcx = offX + g.px * cellSize + cellSize / 2.f;
            float pcy = offY + g.py * cellSize + cellSize / 2.f;
            
            // Compound sine wave for organic flickering
            float torchBase = cellSize * 2.8f;
            float flicker = std::sin(now * 0.005f) * (cellSize * 0.25f) + std::sin(now * 0.013f) * (cellSize * 0.1f);
            float torchRadius = torchBase + flicker;

            // Lambda to calculate alpha drop-off based on distance
            auto getAlpha = [&](float x, float y) -> Uint8 {
                if(!g.goatMode) return 255;
                float dist = std::hypot(x - pcx, y - pcy);
                if(dist > torchRadius) return 0;
                
                float fadeStart = torchRadius * 0.4f;
                if(dist < fadeStart) return 255;
                
                float factor = 1.f - ((dist - fadeStart) / (torchRadius - fadeStart));
                return (Uint8)(255 * factor);
            };

            // Draw Breadcrumb Trail
            if(g.showTrail) {
                for(int r=0; r<g.rows; r++) {
                    for(int c=0; c<g.cols; c++) {
                        if(g.grid[r * g.cols + c].playerVisited) {
                            Uint8 a = getAlpha(offX + c * cellSize + cellSize/2.f, offY + r * cellSize + cellSize/2.f);
                            if(a > 0) {
                                SDL_Color tc = COL_TRAIL;
                                tc.a = std::min((int)tc.a, (int)a);
                                fillR(ren, offX + c * cellSize, offY + r * cellSize, cellSize, cellSize, tc);
                            }
                        }
                    }
                }
            }

            // Draw Goal Portal
            Uint8 goalAlpha = getAlpha(offX + g.gx * cellSize + cellSize/2.f, offY + g.gy * cellSize + cellSize/2.f);
            if(goalAlpha > 0) {
                int pulse = (int)(std::sin(now * 0.01f) * (cellSize/4.f));
                SDL_Color gc = COL_GOAL; gc.a = goalAlpha;
                fillR(ren, offX + g.gx * cellSize + wall_t + pulse/2, offY + g.gy * cellSize + wall_t + pulse/2, 
                      cellSize - wall_t*2 - pulse, cellSize - wall_t*2 - pulse, gc);
            }

            // Draw Player (Always full alpha)
            fillR(ren, offX + g.px * cellSize + wall_t + 2, offY + g.py * cellSize + wall_t + 2, 
                  cellSize - wall_t*2 - 4, cellSize - wall_t*2 - 4, COL_PLAYER);

            // Draw Maze Walls (Segment by segment for perfect fade shading)
            for(int r=0; r<g.rows; r++) {
                for(int c=0; c<g.cols; c++) {
                    int px = offX + c * cellSize;
                    int py = offY + r * cellSize;
                    Cell& cell = g.grid[r * g.cols + c];
                    
                    Uint8 a = getAlpha(px + cellSize/2.f, py + cellSize/2.f);
                    if(a > 0) {
                        SDL_Color wc = COL_WALL; wc.a = a;
                        if(cell.top)  fillR(ren, px, py, cellSize + wall_t, wall_t, wc);
                        if(cell.left) fillR(ren, px, py, wall_t, cellSize + wall_t, wc);
                    }
                }
            }
            
            // Draw Right and Bottom Outer Borders (Segmented for fading)
            for(int c=0; c<g.cols; c++) {
                Uint8 a = getAlpha(offX + c * cellSize + cellSize/2.f, offY + board_h);
                if(a > 0) {
                    SDL_Color wc = COL_WALL; wc.a = a;
                    fillR(ren, offX + c * cellSize, offY + board_h, cellSize + wall_t, wall_t, wc);
                }
            }
            for(int r=0; r<g.rows; r++) {
                Uint8 a = getAlpha(offX + board_w, offY + r * cellSize + cellSize/2.f);
                if(a > 0) {
                    SDL_Color wc = COL_WALL; wc.a = a;
                    fillR(ren, offX + board_w, offY + r * cellSize, wall_t, cellSize + wall_t, wc);
                }
            }

            confetti.draw(ren);

            // Overlays
            if(appState == AppState::LEVEL_DONE) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 180}); 
                txC(ren, fHuge, "ESCAPED!", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); 
                txC(ren, fHuge, "ESCAPED!", COL_GOAL, W/2, H/2 - 140);
                drawButton(ren, fMed, "Next Level", W/2, H/2 + 20, 260, 60, menuSel == 0);
            }
            else if(appState == AppState::PAUSED) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 200}); 
                txC(ren, fHuge, "PAUSED", {0, 0, 0, 150}, W/2 + 4, H/2 - 216); 
                txC(ren, fHuge, "PAUSED", {255, 255, 255, 255}, W/2, H/2 - 220);
                drawButton(ren, fMed, "Resume",   W/2, H/2 - 60, 240, 60, menuSel == 0);
                drawButton(ren, fMed, "Quit Run", W/2, H/2 + 20, 240, 60, menuSel == 1);
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    SDL_free(sndNav->abuf); SDL_free(sndNav);
    SDL_free(sndPop->abuf); SDL_free(sndPop);
    SDL_free(sndBump->abuf); SDL_free(sndBump);
    SDL_free(sndWin->abuf); SDL_free(sndWin);
    TTF_CloseFont(fHuge); TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    
    CleanupArkOS(win, ren, joy);
    return 0;
}