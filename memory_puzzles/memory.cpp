#include "ark_engine.hpp"
#include <vector>
#include <string>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <algorithm>

// ── Shared Game Settings ─────────────────────────────────────────────────────
const int GRID_SIZE = 5; 
const int CELL = 80;
const int BOARD_W = GRID_SIZE * CELL;
const int OFF_X = (W - BOARD_W) / 2;
const int OFF_Y = (H - BOARD_W) / 2 + 40;

enum class AppState { MAIN_MENU, CHIMP, SEQUENCE, NUMBER, GAME_OVER, HELP };
enum class Phase { IDLE, SHOWING, MASKED, INPUTTING, SUCCESS, FAIL };

// ── Theming & Colors ─────────────────────────────────────────────────────────
const SDL_Color COL_HIDDEN = { 40,  45,  60, 255}; 
const SDL_Color COL_ACTIVE = {255, 255, 255, 255}; 
const SDL_Color COL_MASKED = { 50,  90, 150, 255}; 
const SDL_Color COL_SEL    = {255, 200,  50, 255}; 
const SDL_Color COL_SUCCESS= { 50, 255, 100, 255}; 
const SDL_Color COL_FAIL   = {255,  50,  50, 255}; 
const SDL_Color TXT_NOTE   = {150, 160, 180, 255}; 

const SDL_Color SEQ_COLS[4] = { {255, 50, 50, 255}, {50, 100, 255, 255}, {50, 255, 100, 255}, {255, 200, 50, 255} };

// ── Game State Data ──────────────────────────────────────────────────────────
struct MemoryGame {
    AppState mode = AppState::MAIN_MENU;
    Phase phase = Phase::IDLE;
    
    int score = 0;
    int level = 1;
    float timer = 0.f;
    
    int cx = 2, cy = 2;
    int lastClickedX = -1, lastClickedY = -1;

    // Chimp Test Data
    std::vector<int> chimpGrid;   
    std::vector<int> chimpInput;  
    int editDigit = 1;            

    // Sequence Test Data
    std::vector<int> sequence; 
    int seqPlayIdx = 0;
    
    // Number Memory Data
    std::vector<int> numSequence; 
    std::vector<int> numInput;    
};

// ── Smart UI Movement Logic ──────────────────────────────────────────────────
bool isValidCell(const MemoryGame& g, int c, int r) {
    if (c < 0 || c >= GRID_SIZE || r < 0 || r >= GRID_SIZE) return false;
    if(g.mode == AppState::CHIMP) {
        return g.chimpGrid[r * GRID_SIZE + c] > 0;
    } else if(g.mode == AppState::SEQUENCE) {
        int idx = r * GRID_SIZE + c;
        return (idx == 6 || idx == 8 || idx == 16 || idx == 18);
    }
    return false;
}

void snapCursor(MemoryGame& g) {
    if (isValidCell(g, g.cx, g.cy)) return;
    for(int r = 0; r < GRID_SIZE; r++) {
        for(int c = 0; c < GRID_SIZE; c++) {
            if(isValidCell(g, c, r)) {
                g.cx = c; g.cy = r; return;
            }
        }
    }
}

void moveCursor(MemoryGame& g, int dx, int dy) {
    if(dx == 0 && dy == 0) return;
    
    int bestX = g.cx, bestY = g.cy;
    int bestDist = 9999;

    for(int r = 0; r < GRID_SIZE; r++) {
        for(int c = 0; c < GRID_SIZE; c++) {
            if(!isValidCell(g, c, r)) continue;
            if(c == g.cx && r == g.cy) continue;

            bool validDir = false;
            if(dx > 0 && c > g.cx) validDir = true;
            if(dx < 0 && c < g.cx) validDir = true;
            if(dy > 0 && r > g.cy) validDir = true;
            if(dy < 0 && r < g.cy) validDir = true;

            if(validDir) {
                int dist;
                if(dx != 0) dist = std::abs(c - g.cx) + std::abs(r - g.cy) * 10;
                else        dist = std::abs(r - g.cy) + std::abs(c - g.cx) * 10;

                if(dist < bestDist) {
                    bestDist = dist; bestX = c; bestY = r;
                }
            }
        }
    }
    g.cx = bestX; g.cy = bestY;
}

// ── Audio Generation ─────────────────────────────────────────────────────────
Mix_Chunk* sndWin    = nullptr;
Mix_Chunk* sndLose   = nullptr;
Mix_Chunk* sndNav    = nullptr;
Mix_Chunk* sndPop    = nullptr;
Mix_Chunk* sndSeq[4] = {nullptr, nullptr, nullptr, nullptr};

void initAudio() {
    sndNav  = mkTone(600, 40, 0.3f, 12.f);
    sndPop  = mkTone(800, 60, 0.4f, 8.f);
    sndWin  = mkTone(1000, 300, 0.5f, 2.f);
    sndLose = mkTone(200, 500, 0.6f, 2.f, true); 
    
    sndSeq[0] = mkTone(523, 250, 0.5f, 2.f); 
    sndSeq[1] = mkTone(659, 250, 0.5f, 2.f); 
    sndSeq[2] = mkTone(784, 250, 0.5f, 2.f); 
    sndSeq[3] = mkTone(1046, 250, 0.5f, 2.f); 
}

// ── Level Initializers ───────────────────────────────────────────────────────
void startChimpLevel(MemoryGame& g) {
    g.chimpGrid.assign(GRID_SIZE * GRID_SIZE, 0);
    g.chimpInput.assign(GRID_SIZE * GRID_SIZE, -1);
    g.editDigit = 1;
    g.phase = Phase::SHOWING;
    g.timer = 0.f;

    int totalNums = 3 + g.level; 
    if(totalNums > 25) totalNums = 25;

    std::vector<int> positions;
    for(int i=0; i<25; i++) positions.push_back(i);
    std::random_shuffle(positions.begin(), positions.end());

    for(int i=0; i<totalNums; i++) {
        g.chimpGrid[positions[i]] = i + 1; 
    }
    snapCursor(g);
}

void startSequenceLevel(MemoryGame& g) {
    g.phase = Phase::SHOWING;
    g.timer = 0.5f; 
    g.seqPlayIdx = 0;
    
    int corners[4] = {6, 8, 16, 18}; 
    g.sequence.push_back(corners[rand() % 4]); 
    snapCursor(g);
}

void startNumberLevel(MemoryGame& g) {
    g.phase = Phase::SHOWING;
    g.timer = 0.f;
    g.numInput.clear();
    g.editDigit = 5;
    g.numSequence.push_back(rand() % 10);
}

// ── Main Engine ──────────────────────────────────────────────────────────────
int main() {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Joystick* joy = nullptr;
    
    if(!InitArkOS(&win, &ren, &joy)) return -1;
    srand((unsigned)time(nullptr));
    initAudio();

    TTF_Font* fHuge = TTF_OpenFont(FONT_PATH, 64);
    TTF_Font* fBig  = TTF_OpenFont(FONT_PATH, 42); 
    TTF_Font* fMed  = TTF_OpenFont(FONT_PATH, 28);
    TTF_Font* fSml  = TTF_OpenFont(FONT_PATH, 20);

    MemoryGame g;
    int menuSel = 0;
    int helpScrollY = 0;

    bool running = true;
    bool axisCool = false; float axisCoolT = 0;
    Uint32 last = SDL_GetTicks();
    
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        if(g.phase == Phase::SHOWING) {
            g.timer += dt;
            if(g.mode == AppState::CHIMP) {
                float showTime = std::max(0.4f, 2.0f - (g.level * 0.1f));
                if(g.timer >= showTime) { g.phase = Phase::MASKED; g.timer = 0; }
            } 
            else if (g.mode == AppState::SEQUENCE) {
                if(g.timer >= 0.6f) { 
                    if(g.seqPlayIdx < (int)g.sequence.size()) {
                        int pos = g.sequence[g.seqPlayIdx];
                        int colorIdx = 0;
                        if(pos==8) colorIdx=1; if(pos==16) colorIdx=2; if(pos==18) colorIdx=3;
                        Mix_PlayChannel(-1, sndSeq[colorIdx], 0);
                        
                        g.lastClickedX = pos % GRID_SIZE;
                        g.lastClickedY = pos / GRID_SIZE;
                        
                        g.seqPlayIdx++;
                        g.timer = 0.f;
                    } else {
                        g.phase = Phase::INPUTTING;
                        g.seqPlayIdx = 0; 
                        g.lastClickedX = -1;
                    }
                } else if (g.timer > 0.3f) {
                    g.lastClickedX = -1; 
                }
            }
            else if (g.mode == AppState::NUMBER) {
                float showTime = 1.0f + (g.numSequence.size() * 0.5f); 
                if(g.timer >= showTime) { g.phase = Phase::INPUTTING; g.timer = 0; }
            }
        } 
        else if (g.phase == Phase::SUCCESS || g.phase == Phase::FAIL) {
            g.timer += dt;
            float waitTime = (g.mode == AppState::CHIMP) ? 3.0f : 1.5f;
            if(g.timer >= waitTime) {
                if(g.phase == Phase::SUCCESS) {
                    g.level++;
                    g.score++;
                    if(g.mode == AppState::CHIMP) startChimpLevel(g);
                    else if(g.mode == AppState::SEQUENCE) startSequenceLevel(g);
                    else if(g.mode == AppState::NUMBER) startNumberLevel(g);
                } else {
                    g.mode = AppState::GAME_OVER;
                    g.phase = Phase::IDLE; // FIXED: Kill the timer loop so we don't glitch on the menu!
                    menuSel = 0; 
                }
            }
        }

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            if(e.type == SDL_JOYAXISMOTION && !axisCool) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                
                if(dx || dy) {
                    if(g.mode == AppState::NUMBER && g.phase == Phase::INPUTTING) {
                        if(dy == -1) g.editDigit = (g.editDigit + 1) % 10;
                        if(dy == 1) g.editDigit = (g.editDigit + 9) % 10;
                    } else if (g.phase == Phase::MASKED || g.phase == Phase::INPUTTING || g.phase == Phase::SHOWING) {
                        moveCursor(g, dx, dy);
                    }
                    Mix_PlayChannel(-1, sndNav, 0);
                    axisCool = true; axisCoolT = 0.15f;
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                if(g.mode == AppState::MAIN_MENU) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(4, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        g.score = 0; g.level = 1;
                        if(menuSel == 0) { g.mode = AppState::CHIMP; startChimpLevel(g); }
                        else if(menuSel == 1) { g.mode = AppState::SEQUENCE; g.sequence.clear(); startSequenceLevel(g); }
                        else if(menuSel == 2) { g.mode = AppState::NUMBER; g.numSequence.clear(); startNumberLevel(g); }
                        else if(menuSel == 3) { g.mode = AppState::HELP; helpScrollY = 0; }
                        else if(menuSel == 4) running = false;
                    }
                }
                else if(g.mode == AppState::GAME_OVER) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(1, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        if(menuSel == 0) { 
                            g.mode = AppState::MAIN_MENU; 
                            g.phase = Phase::IDLE; // FIXED: Make sure phase is cleared
                            menuSel = 0; 
                        } 
                        else running = false;
                    }
                }
                else if(g.mode == AppState::HELP) {
                    if(btn == BTN_DU || btn == BTN_L1) helpScrollY = std::max(0, helpScrollY - 40);
                    if(btn == BTN_DD || btn == BTN_R1) helpScrollY = std::min(250, helpScrollY + 40);
                    if(btn == BTN_B || btn == BTN_STA || btn == BTN_A) { g.mode = AppState::MAIN_MENU; menuSel = 0; Mix_PlayChannel(-1, sndNav, 0); }
                }
                else if (g.phase == Phase::MASKED || g.phase == Phase::INPUTTING) {
                    
                    // FIXED: Properly abort to Main Menu mid-game
                    if(btn == BTN_STA) { 
                        g.mode = AppState::MAIN_MENU; 
                        g.phase = Phase::IDLE; 
                        menuSel = 0; 
                        Mix_PlayChannel(-1, sndPop, 0);
                    } 
                    
                    if(g.mode == AppState::CHIMP && btn == BTN_SEL) {
                        Mix_PlayChannel(-1, sndPop, 0);
                        bool perfect = true;
                        for(int i=0; i<25; i++) {
                            if(g.chimpGrid[i] > 0) { 
                                if(g.chimpInput[i] != g.chimpGrid[i]) perfect = false;
                            }
                        }
                        if(perfect) { g.phase = Phase::SUCCESS; g.timer = 0; Mix_PlayChannel(-1, sndWin, 0); }
                        else        { g.phase = Phase::FAIL;    g.timer = 0; Mix_PlayChannel(-1, sndLose, 0); }
                    }
                    
                    if(g.mode != AppState::NUMBER) {
                        int dx = 0, dy = 0;
                        if(btn == BTN_DL) dx = -1;
                        if(btn == BTN_DR) dx = 1;
                        if(btn == BTN_DU) dy = -1;
                        if(btn == BTN_DD) dy = 1;
                        moveCursor(g, dx, dy);
                    }
                    
                    if(g.mode == AppState::CHIMP) {
                        int maxNum = std::min(25, 3 + g.level);
                        if(btn == BTN_L1) { g.editDigit = g.editDigit > 1 ? g.editDigit - 1 : maxNum; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_R1) { g.editDigit = g.editDigit < maxNum ? g.editDigit + 1 : 1; Mix_PlayChannel(-1, sndNav, 0); }
                        
                        if(btn == BTN_B || btn == BTN_X) {
                            int idx = g.cy * GRID_SIZE + g.cx;
                            if(g.chimpGrid[idx] > 0 && g.chimpInput[idx] != -1) {
                                g.chimpInput[idx] = -1;
                                Mix_PlayChannel(-1, sndNav, 0);
                            }
                        }
                    }

                    if(g.mode == AppState::NUMBER) {
                        if(btn == BTN_L1 || btn == BTN_DU) { g.editDigit = (g.editDigit + 1) % 10; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_R1 || btn == BTN_DD) { g.editDigit = (g.editDigit + 9) % 10; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_B || btn == BTN_X) {
                            if(!g.numInput.empty()) { g.numInput.pop_back(); Mix_PlayChannel(-1, sndNav, 0); }
                        }
                    }

                    if(btn == BTN_A) {
                        if(g.mode == AppState::CHIMP) {
                            int idx = g.cy * GRID_SIZE + g.cx;
                            if(g.chimpGrid[idx] > 0) { 
                                Mix_PlayChannel(-1, sndPop, 0);
                                g.chimpInput[idx] = g.editDigit;
                                int maxNum = std::min(25, 3 + g.level);
                                g.editDigit = g.editDigit < maxNum ? g.editDigit + 1 : 1;
                            }
                        }
                        else if(g.mode == AppState::SEQUENCE) {
                            int idx = g.cy * GRID_SIZE + g.cx;
                            if(idx == g.sequence[g.seqPlayIdx]) {
                                int cIdx = 0; if(idx==8) cIdx=1; if(idx==16) cIdx=2; if(idx==18) cIdx=3;
                                Mix_PlayChannel(-1, sndSeq[cIdx], 0);
                                
                                g.lastClickedX = g.cx; g.lastClickedY = g.cy; g.timer = -0.2f; 
                                
                                g.seqPlayIdx++;
                                if(g.seqPlayIdx >= (int)g.sequence.size()) {
                                    g.phase = Phase::SUCCESS; g.timer = 0; Mix_PlayChannel(-1, sndWin, 0);
                                }
                            } else {
                                g.phase = Phase::FAIL; g.timer = 0; Mix_PlayChannel(-1, sndLose, 0);
                            }
                        }
                        else if(g.mode == AppState::NUMBER) {
                            Mix_PlayChannel(-1, sndPop, 0);
                            g.numInput.push_back(g.editDigit);
                            
                            if(g.numInput.size() == g.numSequence.size()) {
                                bool match = true;
                                for(size_t i=0; i<g.numSequence.size(); i++) {
                                    if(g.numInput[i] != g.numSequence[i]) match = false;
                                }
                                if(match) { g.phase = Phase::SUCCESS; g.timer = 0; Mix_PlayChannel(-1, sndWin, 0); }
                                else      { g.phase = Phase::FAIL;    g.timer = 0; Mix_PlayChannel(-1, sndLose, 0); }
                            }
                        }
                    }
                }
            }
        }

        if(g.mode == AppState::SEQUENCE && g.phase == Phase::INPUTTING && g.timer > 0) g.lastClickedX = -1;

        fillR(ren, 0, 0, W, H, COLOR_BG);

        if(g.mode == AppState::MAIN_MENU) {
            txC(ren, fHuge, "MEMORY LAB", {0, 0, 0, 150}, W/2 + 4, H/2 - 196); 
            txC(ren, fHuge, "MEMORY LAB", {50, 200, 255, 255}, W/2, H/2 - 200);
            
            drawButton(ren, fMed, "Chimp Test",     W/2, H/2 - 80, 300, 50, menuSel == 0);
            drawButton(ren, fMed, "Sequence Memory",W/2, H/2 - 20, 300, 50, menuSel == 1);
            drawButton(ren, fMed, "Number Memory",  W/2, H/2 + 40, 300, 50, menuSel == 2);
            drawButton(ren, fMed, "How to Play",    W/2, H/2 + 100, 300, 50, menuSel == 3);
            drawButton(ren, fMed, "Quit to OS",     W/2, H/2 + 160, 300, 50, menuSel == 4);
        }
        else if(g.mode == AppState::HELP) {
            txC(ren, fBig, "HOW TO PLAY", {50, 200, 255, 255}, W/2, 60);
            SDL_Rect clip = {40, 110, W - 80, H - 160}; SDL_RenderSetClipRect(ren, &clip);
            std::vector<std::string> lines = {
                "CHIMP TEST:",
                "Memorize the numbers, then they turn blank.",
                "Use L1/R1 to pick a number, and press A to",
                "assign it to a block.",
                "Press SELECT to submit your answers.",
                "",
                "SEQUENCE MEMORY (Simon Says):",
                "Watch the pattern of flashing lights.",
                "Repeat the pattern by clicking the blocks",
                "in the exact same order.",
                "",
                "NUMBER MEMORY:",
                "A long number will appear briefly.",
                "Type the number back from memory.",
                "Use L1/R1 or Up/Down to change digit,",
                "and A to confirm each digit."
            };
            int ty = 120 - helpScrollY;
            for(auto& l : lines) { if(ty > 80 && ty < H) txL(ren, fSml, l, COLOR_WHITE, 60, ty); ty += 30; }
            SDL_RenderSetClipRect(ren, nullptr);
            txC(ren, fSml, "Press B or A to return", TXT_NOTE, W/2, H - 30);
        }
        else if(g.mode == AppState::GAME_OVER) {
            txC(ren, fHuge, "MEMORY FAILED", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); 
            txC(ren, fHuge, "MEMORY FAILED", {255, 50, 80, 255}, W/2, H/2 - 140);
            
            txC(ren, fMed, "Final Score: " + std::to_string(g.score), COLOR_WHITE, W/2, H/2 - 40);
            
            drawButton(ren, fMed, "Main Menu",  W/2, H/2 + 60,  260, 60, menuSel == 0);
            drawButton(ren, fMed, "Quit to OS", W/2, H/2 + 140, 260, 60, menuSel == 1);
        }
        else {
            fillR(ren, 0, 0, W, 80, {0, 0, 0, 150});
            txC(ren, fMed, "LEVEL: " + std::to_string(g.level), COLOR_WHITE, 120, 40);
            std::string modeTxt = g.mode == AppState::CHIMP ? "CHIMP TEST" : (g.mode == AppState::SEQUENCE ? "SEQUENCE" : "NUMBERS");
            txC(ren, fSml, modeTxt, {150, 160, 180, 255}, W/2, 40);
            txC(ren, fSml, "Start: Quit", {150, 160, 180, 255}, W - 80, 40);

            if(g.mode == AppState::NUMBER) {
                if(g.phase == Phase::SHOWING || g.phase == Phase::SUCCESS) {
                    std::string numStr = "";
                    for(int n : g.numSequence) numStr += std::to_string(n) + " ";
                    txC(ren, fHuge, numStr, g.phase == Phase::SUCCESS ? COL_SUCCESS : COLOR_WHITE, W/2, H/2);
                } 
                else if (g.phase == Phase::FAIL) {
                    std::string expected = "Expected: ";
                    for(int n : g.numSequence) expected += std::to_string(n);
                    txC(ren, fMed, expected, COLOR_WHITE, W/2, H/2 - 40);
                    
                    std::string got = "You typed: ";
                    for(int n : g.numInput) got += std::to_string(n);
                    txC(ren, fMed, got, COL_FAIL, W/2, H/2 + 20);
                }
                else if (g.phase == Phase::INPUTTING) {
                    txC(ren, fSml, "What was the number?", {150, 160, 180, 255}, W/2, H/2 - 80);
                    
                    std::string currStr = "";
                    for(int n : g.numInput) currStr += std::to_string(n) + " ";
                    
                    txC(ren, fHuge, currStr, COLOR_WHITE, W/2, H/2);
                    
                    int px = W/2 + (currStr.length() * 15) + 10;
                    fillR(ren, px - 30, H/2 - 40, 60, 80, {50, 90, 150, 100});
                    outR(ren, px - 30, H/2 - 40, 60, 80, {0, 255, 255, 255}, 2);
                    txC(ren, fHuge, std::to_string(g.editDigit), COLOR_WHITE, px, H/2);
                    
                    txC(ren, fSml, "L1/R1: Change  |  A: Enter  |  B: Delete", {150, 160, 180, 255}, W/2, H - 60);
                }
            } 
            else {
                for(int r=0; r<GRID_SIZE; r++) {
                    for(int c=0; c<GRID_SIZE; c++) {
                        int px = OFF_X + c * CELL;
                        int py = OFF_Y + r * CELL;
                        
                        SDL_Color cellCol = COL_HIDDEN;
                        
                        if(g.mode == AppState::CHIMP) {
                            int idx = r * GRID_SIZE + c;
                            int trueVal = g.chimpGrid[idx];
                            int guessVal = g.chimpInput[idx];
                            
                            if(trueVal == 0) continue; 
                            
                            if(g.phase == Phase::SHOWING) cellCol = COL_ACTIVE; 
                            else cellCol = COL_MASKED; 
                            
                            if(g.phase == Phase::SUCCESS || g.phase == Phase::FAIL) {
                                if(guessVal == trueVal) cellCol = COL_SUCCESS;
                                else cellCol = COL_FAIL;
                            }
                            
                            if(c == g.cx && r == g.cy && g.phase == Phase::MASKED) {
                                cellCol = COL_SEL; 
                            }

                            fillR(ren, px + 4, py + 4, CELL - 8, CELL - 8, cellCol);
                            
                            if(g.phase == Phase::SHOWING) {
                                txC(ren, fBig, std::to_string(trueVal), {0, 0, 0, 255}, px + CELL/2, py + CELL/2 + 2);
                            } 
                            else if(g.phase == Phase::MASKED) {
                                if(guessVal != -1) {
                                    txC(ren, fBig, std::to_string(guessVal), COLOR_WHITE, px + CELL/2, py + CELL/2 + 2);
                                }
                                if(c == g.cx && r == g.cy) {
                                    txC(ren, fSml, std::to_string(g.editDigit), {0,0,0,100}, px + CELL/2, py + CELL/2 + 2);
                                }
                            }
                            else if(g.phase == Phase::SUCCESS || g.phase == Phase::FAIL) {
                                if(guessVal == trueVal) {
                                    txC(ren, fBig, std::to_string(trueVal), {0, 0, 0, 255}, px + CELL/2, py + CELL/2 + 2);
                                } else {
                                    txC(ren, fSml, "Was " + std::to_string(trueVal), COLOR_WHITE, px + CELL/2, py + 20);
                                    if(guessVal != -1) txC(ren, fMed, std::to_string(guessVal), {0,0,0,255}, px + CELL/2, py + CELL/2 + 10);
                                    else txC(ren, fMed, "?", {0,0,0,255}, px + CELL/2, py + CELL/2 + 10);
                                }
                            }
                        }
                        else if(g.mode == AppState::SEQUENCE) {
                            int idx = r * GRID_SIZE + c;
                            if(idx == 6 || idx == 8 || idx == 16 || idx == 18) { 
                                int cIdx = 0; if(idx==8) cIdx=1; if(idx==16) cIdx=2; if(idx==18) cIdx=3;
                                
                                cellCol = { (Uint8)(SEQ_COLS[cIdx].r/3), (Uint8)(SEQ_COLS[cIdx].g/3), (Uint8)(SEQ_COLS[cIdx].b/3), 255 }; 
                                
                                if(g.lastClickedX == c && g.lastClickedY == r) {
                                    cellCol = SEQ_COLS[cIdx]; 
                                }
                                
                                if(c == g.cx && r == g.cy && g.phase == Phase::INPUTTING) {
                                    outR(ren, px, py, CELL, CELL, COLOR_WHITE, 3); 
                                }

                                fillR(ren, px + 4, py + 4, CELL - 8, CELL - 8, cellCol);
                            }
                        }
                    }
                }
                
                if(g.mode == AppState::CHIMP && g.phase == Phase::MASKED) {
                    txC(ren, fSml, "L1/R1: Pick Num  |  A: Assign  |  SELECT: Submit", {150, 160, 180, 255}, W/2, H - 40);
                }

                if(g.phase == Phase::SUCCESS && g.mode != AppState::CHIMP) {
                    fillR(ren, 0, H/2 - 40, W, 80, {0, 0, 0, 200});
                    txC(ren, fBig, "CORRECT!", COL_SUCCESS, W/2, H/2);
                } else if (g.phase == Phase::FAIL && g.mode != AppState::CHIMP) {
                    fillR(ren, 0, H/2 - 40, W, 80, {0, 0, 0, 200});
                    txC(ren, fBig, "WRONG!", COL_FAIL, W/2, H/2);
                }
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    SDL_free(sndWin->abuf); SDL_free(sndWin); SDL_free(sndLose->abuf); SDL_free(sndLose);
    SDL_free(sndNav->abuf); SDL_free(sndNav); SDL_free(sndPop->abuf); SDL_free(sndPop);
    for(int i=0; i<4; i++) { SDL_free(sndSeq[i]->abuf); SDL_free(sndSeq[i]); }
    
    TTF_CloseFont(fHuge); TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    
    CleanupArkOS(win, ren, joy);
    return 0;
}