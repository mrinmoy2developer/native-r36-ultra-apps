#include "ark_engine.hpp"
#include <algorithm>
#include <array>
#include <vector>

// ── Game Specific Theming ────────────────────────────────────────────────────
const SDL_Color GRID_BG     = { 28,  32,  45, 255};
const SDL_Color LINE_THIN   = { 55,  60,  80, 255};
const SDL_Color LINE_THICK  = {150, 160, 190, 255};

const SDL_Color CELL_NORM   = { 35,  40,  55, 255};
const SDL_Color CELL_SEL    = { 50,  90, 150, 255}; 
const SDL_Color CELL_HL     = { 45,  55,  80, 255}; 
const SDL_Color CELL_ERR_BG = { 90,  30,  40, 255}; 

const SDL_Color TXT_GIVEN   = {150, 255, 150, 255}; 
const SDL_Color TXT_USER    = { 50, 200, 255, 255}; 
const SDL_Color TXT_MATCH   = {255, 200,  50, 255}; 
const SDL_Color TXT_ERR     = {255, 255, 255, 255}; 
const SDL_Color TXT_NOTE    = {150, 160, 180, 255}; 

// ── Sudoku Logic Engine ──────────────────────────────────────────────────────
struct Cell {
    int val = 0;
    int sol = 0;       
    bool given = false;
    bool notes[10] = {false}; 
    bool isConflict = false; 
    bool error = false; 
};

struct GameState {
    Cell grid[9][9];
    int cx = 4, cy = 4; 
    int diff = 1;       
    float playTime = 0.f;
    int errors = 0; 
    bool noteMode = false;
    bool assistMode = true; // NEW: Toggleable highlighting
    
    bool isEditing = false;
    int editVal = 0;
    int editX = 0, editY = 0;

    float errorFlashTimer = 0.f;
    int errorRow = -1, errorCol = -1, errorBox = -1;
};

bool getConflicts(Cell g[9][9], int r, int c, int num, bool& rowConflict, bool& colConflict, bool& boxConflict) {
    rowConflict = colConflict = boxConflict = false;
    for(int i=0; i<9; i++) {
        if(g[r][i].val == num && i != c) { rowConflict = true; g[r][i].isConflict = true; }
        if(g[i][c].val == num && i != r) { colConflict = true; g[i][c].isConflict = true; }
    }
    int br = (r/3)*3, bc = (c/3)*3;
    for(int i=0; i<3; i++) {
        for(int j=0; j<3; j++) {
            if(g[br+i][bc+j].val == num && (br+i != r || bc+j != c)) { 
                boxConflict = true; 
                g[br+i][bc+j].isConflict = true; 
            }
        }
    }
    return (rowConflict || colConflict || boxConflict);
}

bool isValid(Cell g[9][9], int r, int c, int num) {
    for(int i=0; i<9; i++) {
        if(g[r][i].val == num && i != c) return false;
        if(g[i][c].val == num && i != r) return false;
    }
    int br = (r/3)*3, bc = (c/3)*3;
    for(int i=0; i<3; i++) {
        for(int j=0; j<3; j++) {
            if(g[br+i][bc+j].val == num && (br+i != r || bc+j != c)) return false;
        }
    }
    return true;
}

bool solveGrid(Cell g[9][9]) {
    for(int r=0; r<9; r++) {
        for(int c=0; c<9; c++) {
            if(g[r][c].val == 0) {
                for(int n=1; n<=9; n++) { // Removed random shuffle for raw speed during validation
                    if(isValid(g, r, c, n)) {
                        g[r][c].val = n;
                        if(solveGrid(g)) return true;
                        g[r][c].val = 0;
                    }
                }
                return false;
            }
        }
    }
    return true;
}

// Optimized Board Generator
void generateLevel(GameState& state) {
    for(int r=0; r<9; r++) for(int c=0; c<9; c++) state.grid[r][c] = Cell();
    
    // 1. Fill diagonal 3x3 boxes with random numbers (guaranteed valid)
    for(int i=0; i<9; i+=3) {
        std::array<int, 9> nums = {1,2,3,4,5,6,7,8,9};
        std::random_shuffle(nums.begin(), nums.end());
        int idx = 0;
        for(int r=0; r<3; r++) {
            for(int c=0; c<3; c++) {
                state.grid[i+r][i+c].val = nums[idx++];
            }
        }
    }

    // 2. Solve the rest of the board to get a full valid grid
    solveGrid(state.grid);

    // Save the solution
    for(int r=0; r<9; r++) for(int c=0; c<9; c++) state.grid[r][c].sol = state.grid[r][c].val;

    // 3. Remove cells (Optimized for speed so Hard mode doesn't hang)
    // Difficulty targets: Easy (keep ~40), Medium (keep ~32), Hard (keep ~26)
    int targetKeep = state.diff == 0 ? 40 : (state.diff == 1 ? 32 : 26);
    
    // Create a list of all 81 positions and shuffle them
    std::vector<std::pair<int, int>> positions;
    for(int r=0; r<9; r++) for(int c=0; c<9; c++) positions.push_back({r, c});
    std::random_shuffle(positions.begin(), positions.end());

    int removed = 0;
    int maxRemovals = 81 - targetKeep;

    for(auto& p : positions) {
        if (removed >= maxRemovals) break;
        
        int r = p.first, c = p.second;
        if(state.grid[r][c].val != 0) {
            int backup = state.grid[r][c].val;
            state.grid[r][c].val = 0;
            
            // To ensure unique solution, we temporarily copy the grid and see if solving it
            // yields a different result than our known solution.
            Cell copy[9][9];
            for(int i=0; i<9; i++) for(int j=0; j<9; j++) copy[i][j] = state.grid[i][j];
            
            // Deliberately try to solve it backwards to catch alternate solutions quickly
            bool alternateFound = false;
            for(int i=0; i<9 && !alternateFound; i++) {
                for(int j=0; j<9 && !alternateFound; j++) {
                    if(copy[i][j].val == 0) {
                        for(int n=9; n>=1; n--) { // Backwards
                            if(n != state.grid[i][j].sol && isValid(copy, i, j, n)) {
                                copy[i][j].val = n;
                                if(solveGrid(copy)) {
                                    alternateFound = true;
                                    break;
                                }
                                copy[i][j].val = 0;
                            }
                        }
                    }
                }
            }

            if(alternateFound) {
                state.grid[r][c].val = backup; // Revert, removing this caused ambiguity
            } else {
                removed++; // Safe to remove
            }
        }
    }

    for(int r=0; r<9; r++) {
        for(int c=0; c<9; c++) {
            if(state.grid[r][c].val != 0) state.grid[r][c].given = true;
            for(int i=0; i<10; i++) state.grid[r][c].notes[i] = false;
            state.grid[r][c].isConflict = false;
            state.grid[r][c].error = false;
        }
    }
    
    state.cx = 4; state.cy = 4;
    state.playTime = 0.f;
    state.errors = 0; 
    state.noteMode = false;
    state.isEditing = false;
    state.errorFlashTimer = 0.f;
}

void updateErrors(GameState& state) {
    for(int r=0; r<9; r++) {
        for(int c=0; c<9; c++) {
            state.grid[r][c].error = false;
            if(state.grid[r][c].val != 0 && !state.grid[r][c].given) {
                if(state.grid[r][c].val != state.grid[r][c].sol) {
                    state.grid[r][c].error = true;
                }
            }
        }
    }
}

bool checkWin(const GameState& state) {
    for(int r=0; r<9; r++) {
        for(int c=0; c<9; c++) {
            if(state.grid[r][c].val != state.grid[r][c].sol) return false;
        }
    }
    return true;
}

void clearConflicts(GameState& state) {
    for(int r=0; r<9; r++) for(int c=0; c<9; c++) state.grid[r][c].isConflict = false;
    state.errorRow = -1; state.errorCol = -1; state.errorBox = -1;
}

enum class AppState { MAIN_MENU, PLAYING, PAUSED, VICTORY, HELP };

struct UndoAction {
    int r, c;
    int prevVal;
    bool wasNoteMode;
    bool prevNotes[10];
};

int main() {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Joystick* joy = nullptr;
    
    if(!InitArkOS(&win, &ren, &joy)) return -1;

    TTF_Font* fHuge = TTF_OpenFont(FONT_PATH, 64);
    TTF_Font* fBig  = TTF_OpenFont(FONT_PATH, 42); 
    TTF_Font* fMed  = TTF_OpenFont(FONT_PATH, 28);
    TTF_Font* fSml  = TTF_OpenFont(FONT_PATH, 20);
    TTF_Font* fTiny = TTF_OpenFont(FONT_PATH, 14); 

    Mix_Chunk* sndNav   = mkTone(600, 40,  0.3f, 12.f);
    Mix_Chunk* sndPlace = mkTone(800, 80, 0.4f, 6.f);
    Mix_Chunk* sndNote  = mkTone(1200, 30, 0.2f, 15.f);
    Mix_Chunk* sndErr   = mkTone(250, 200, 0.5f, 4.f); 
    Mix_Chunk* sndUndo  = mkTone(350, 100, 0.4f, -6.f); 
    Mix_Chunk* sndWin   = mkVictoryArp(); 

    GameState g;
    std::vector<UndoAction> undoStack;
    ConfettiSystem confetti;
    
    AppState appState = AppState::MAIN_MENU;
    int menuSel = 0;
    int helpScrollY = 0;

    bool running = true;
    bool axisCool = false; float axisCoolT = 0;

    int topHud = 80;
    int cellSize = 64; 
    int boardSize = cellSize * 9;
    int offX = (W - boardSize) / 2;
    int offY = topHud + 32; 

    Uint32 last = SDL_GetTicks();
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        if(appState == AppState::PLAYING) {
            g.playTime += dt;
            if(g.errorFlashTimer > 0) g.errorFlashTimer -= dt;
            else clearConflicts(g); 
        }
        
        if(appState == AppState::VICTORY) confetti.update(dt);
        if(appState == AppState::VICTORY && rand() % 2 == 0) confetti.spawn(rand() % W, -20, 2);

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            if(e.type == SDL_JOYAXISMOTION && !axisCool) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                
                if(appState == AppState::PLAYING && (dx || dy)) {
                    if(g.isEditing) {
                        g.editVal += dx;
                        if(dy == -1) g.editVal += 3;
                        if(dy == 1) g.editVal -= 3;
                        if(g.editVal > 9) g.editVal = 1;
                        if(g.editVal < 1) g.editVal = 9;
                    } else {
                        g.cx = std::max(0, std::min(8, g.cx + dx));
                        g.cy = std::max(0, std::min(8, g.cy + dy));
                    }
                    Mix_PlayChannel(-1, sndNav, 0);
                    axisCool = true; axisCoolT = 0.15f;
                }
                else if (appState == AppState::HELP && dy) {
                    helpScrollY = std::max(0, std::min(250, helpScrollY + dy * 30));
                    axisCool = true; axisCoolT = 0.1f;
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                if(appState == AppState::MAIN_MENU) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(4, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPlace, 0);
                        if(menuSel == 3) { appState = AppState::HELP; helpScrollY = 0; }
                        else if(menuSel == 4) { running = false; } 
                        else { g.diff = menuSel; generateLevel(g); undoStack.clear(); appState = AppState::PLAYING; }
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
                else if(appState == AppState::PAUSED) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(2, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A) {
                        Mix_PlayChannel(-1, sndPlace, 0);
                        if(menuSel == 0) appState = AppState::PLAYING; 
                        else if(menuSel == 1) { generateLevel(g); undoStack.clear(); appState = AppState::PLAYING; } 
                        else if(menuSel == 2) { appState = AppState::MAIN_MENU; menuSel = 0; } 
                    }
                    if(btn == BTN_B || btn == BTN_STA) appState = AppState::PLAYING; 
                }
                else if(appState == AppState::VICTORY) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(1, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndPlace, 0);
                        if(menuSel == 0) { generateLevel(g); undoStack.clear(); appState = AppState::PLAYING; } 
                        else { appState = AppState::MAIN_MENU; menuSel = 0; }
                    }
                }
                else if(appState == AppState::PLAYING) {
                    
                    if((btn == BTN_FUNC || btn == BTN_SEL) && !g.isEditing && !undoStack.empty()) {
                        UndoAction act = undoStack.back(); undoStack.pop_back();
                        g.grid[act.r][act.c].val = act.prevVal;
                        for(int i=0; i<10; i++) g.grid[act.r][act.c].notes[i] = act.prevNotes[i];
                        g.cx = act.c; g.cy = act.r; 
                        updateErrors(g);
                        Mix_PlayChannel(-1, sndUndo, 0);
                    }

                    // NEW: Toggle Assist Mode with L1/R1
                    if(!g.isEditing && (btn == BTN_L1 || btn == BTN_R1)) {
                        g.assistMode = !g.assistMode;
                        Mix_PlayChannel(-1, sndNav, 0);
                    }

                    if(g.isEditing) {
                        if(btn == BTN_DL) { g.editVal = g.editVal > 1 ? g.editVal - 1 : 9; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_DR) { g.editVal = g.editVal < 9 ? g.editVal + 1 : 1; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_DU) { g.editVal = (g.editVal + 2) % 9 + 1; Mix_PlayChannel(-1, sndNav, 0); }
                        if(btn == BTN_DD) { g.editVal = (g.editVal + 7) % 9 + 1; Mix_PlayChannel(-1, sndNav, 0); }
                        
                        if(btn == BTN_L2 || btn == BTN_R2 || btn == BTN_Y) {
                            g.noteMode = !g.noteMode;
                            Mix_PlayChannel(-1, sndNav, 0);
                        }

                        if(btn == BTN_B || btn == BTN_X) { g.isEditing = false; Mix_PlayChannel(-1, sndNav, 0); }

                        if(btn == BTN_A) {
                            bool rowC = false, colC = false, boxC = false;
                            
                            if(!g.noteMode && getConflicts(g.grid, g.editY, g.editX, g.editVal, rowC, colC, boxC)) {
                                Mix_PlayChannel(-1, sndErr, 0);
                                g.errorFlashTimer = 0.5f; 
                                g.errors++; 
                                if(rowC) g.errorRow = g.editY;
                                if(colC) g.errorCol = g.editX;
                                if(boxC) g.errorBox = (g.editY/3)*3 + (g.editX/3);
                                g.isEditing = false; 
                            } else {
                                UndoAction act = {g.editY, g.editX, g.grid[g.editY][g.editX].val, g.noteMode};
                                for(int i=0; i<10; i++) act.prevNotes[i] = g.grid[g.editY][g.editX].notes[i];
                                undoStack.push_back(act);

                                if(g.noteMode) {
                                    g.grid[g.editY][g.editX].notes[g.editVal] = !g.grid[g.editY][g.editX].notes[g.editVal];
                                    Mix_PlayChannel(-1, sndNote, 0);
                                } else {
                                    g.grid[g.editY][g.editX].val = g.editVal;
                                    updateErrors(g); 
                                    Mix_PlayChannel(-1, sndPlace, 0);
                                    
                                    for(int i=0; i<9; i++) {
                                        g.grid[g.editY][i].notes[g.editVal] = false;
                                        g.grid[i][g.editX].notes[g.editVal] = false;
                                    }
                                    int br = (g.editY/3)*3, bc = (g.editX/3)*3;
                                    for(int i=0; i<3; i++) for(int j=0; j<3; j++) g.grid[br+i][bc+j].notes[g.editVal] = false;

                                    if(checkWin(g)) {
                                        appState = AppState::VICTORY;
                                        menuSel = 0;
                                        Mix_PlayChannel(-1, sndWin, 0);
                                    }
                                }
                                g.isEditing = false;
                            }
                        }
                    } 
                    else { 
                        if(btn == BTN_DL) g.cx = std::max(0, g.cx - 1);
                        if(btn == BTN_DR) g.cx = std::min(8, g.cx + 1);
                        if(btn == BTN_DU) g.cy = std::max(0, g.cy - 1);
                        if(btn == BTN_DD) g.cy = std::min(8, g.cy + 1);

                        if(btn == BTN_B || btn == BTN_X) {
                            if(!g.grid[g.cy][g.cx].given && g.grid[g.cy][g.cx].val != 0) {
                                UndoAction act = {g.cy, g.cx, g.grid[g.cy][g.cx].val, false};
                                for(int i=0; i<10; i++) act.prevNotes[i] = g.grid[g.cy][g.cx].notes[i];
                                undoStack.push_back(act);
                                g.grid[g.cy][g.cx].val = 0;
                                updateErrors(g);
                                Mix_PlayChannel(-1, sndNav, 0);
                            }
                        }

                        if(btn == BTN_A && !g.grid[g.cy][g.cx].given) {
                            g.isEditing = true;
                            g.editX = g.cx; g.editY = g.cy;
                            g.editVal = 5; 
                            Mix_PlayChannel(-1, sndNav, 0);
                        }
                        
                        if(btn == BTN_STA) { appState = AppState::PAUSED; menuSel = 0; }
                    }
                }
            }
        }

        // ── Render Frame ──────────────────────────────────────────────────────
        fillR(ren, 0, 0, W, H, COLOR_BG);

        if(appState == AppState::MAIN_MENU) {
            txC(ren, fHuge, "SUDOKU", {0, 0, 0, 150}, W/2 + 4, H/2 - 196); 
            txC(ren, fHuge, "SUDOKU", {0, 255, 255, 255}, W/2, H/2 - 200);
            
            drawButton(ren, fMed, "Easy",        W/2, H/2 - 100, 260, 50, menuSel == 0);
            drawButton(ren, fMed, "Medium",      W/2, H/2 -  40, 260, 50, menuSel == 1);
            drawButton(ren, fMed, "Hard",        W/2, H/2 +  20, 260, 50, menuSel == 2);
            drawButton(ren, fMed, "How to Play", W/2, H/2 +  80, 260, 50, menuSel == 3);
            drawButton(ren, fMed, "Quit to OS",  W/2, H/2 + 140, 260, 50, menuSel == 4);
        } 
        else if(appState == AppState::HELP) {
            txC(ren, fBig, "HOW TO PLAY", {0, 255, 255, 255}, W/2, 60);
            
            SDL_Rect clip = {40, 110, W - 80, H - 160};
            SDL_RenderSetClipRect(ren, &clip);
            
            std::vector<std::string> lines = {
                "SUDOKU RULES:",
                "Fill the 9x9 grid so every row, column,",
                "and 3x3 box contains digits 1-9.",
                "",
                "CONTROLS:",
                "D-Pad / Stick : Move Cursor or Scroll",
                "A Button      : Open Cell Editor / Confirm",
                "B / X Button  : Erase Cell / Cancel Edit",
                "L1/R1         : Toggle Assist Highlights",
                "Y / L2 / R2   : Toggle Pencil Notes",
                "FUNC / SELECT : Undo Last Action",
                "START         : Pause Menu",
                "",
                "TIPS:",
                "1. Use 'Pencil Mode' to mark possibilities",
                "   before making a final choice.",
                "2. When Assist Mode is ON, matching numbers",
                "   are highlighted in golden yellow.",
                "3. Rule violations will flash red.",
                "4. A counter at the top shows your progress."
            };
            
            int ty = 120 - helpScrollY;
            for(auto& l : lines) {
                if(ty > 80 && ty < H) txL(ren, fSml, l, COLOR_WHITE, 60, ty);
                ty += 30;
            }
            SDL_RenderSetClipRect(ren, nullptr);
            
            fillR(ren, W - 30, 110 + (helpScrollY * (H - 300)) / 250, 6, 40, {150, 150, 150, 255});
            txC(ren, fSml, "Press B or A to return", TXT_NOTE, W/2, H - 30);
        }
        else {
            fillR(ren, 0, 0, W, topHud, {0, 0, 0, 150});
            
            int filled = 0;
            for(int r=0; r<9; r++) for(int c=0; c<9; c++) if(g.grid[r][c].val != 0) filled++;
            int emptyCount = 81 - filled;

            char timeStr[16]; sprintf(timeStr, "TIME: %02d:%02d", (int)g.playTime / 60, (int)g.playTime % 60);
            txC(ren, fMed, timeStr, {255, 255, 255, 255}, 100, topHud/2);
            txC(ren, fMed, "ERRORS: " + std::to_string(g.errors), g.errors > 0 ? TXT_ERR : TXT_GIVEN, W - 120, topHud/2);
            
            txC(ren, fSml, "FILLED: " + std::to_string(filled) + "/81", COLOR_WHITE, W/2, topHud/2 - 12);
            txC(ren, fSml, g.assistMode ? "ASSIST: ON" : "ASSIST: OFF", g.assistMode ? TXT_USER : TXT_NOTE, W/2, topHud/2 + 12);

            fillR(ren, offX, offY, boardSize, boardSize, GRID_BG);

            int hlVal = (g.grid[g.cy][g.cx].val != 0) ? g.grid[g.cy][g.cx].val : 0;
            if(g.isEditing) hlVal = g.editVal;

            for(int r=0; r<9; r++) {
                for(int c=0; c<9; c++) {
                    int px = offX + c * cellSize;
                    int py = offY + r * cellSize;
                    Cell& cell = g.grid[r][c];

                    SDL_Color cellBG = CELL_NORM;
                    bool flashRed = false;

                    if(g.errorFlashTimer > 0) {
                        if(r == g.errorRow || c == g.errorCol || (r/3)*3+(c/3) == g.errorBox) {
                            if(cell.isConflict) flashRed = true; 
                            else cellBG = {70, 35, 45, 255}; 
                        }
                    }

                    if(flashRed) {
                        cellBG = CELL_ERR_BG;
                    } else if(r == g.cy && c == g.cx && appState == AppState::PLAYING) {
                        cellBG = CELL_SEL; 
                    } else if(appState == AppState::PLAYING && !g.isEditing && (r == g.cy || c == g.cx || (r/3 == g.cy/3 && c/3 == g.cx/3))) {
                        cellBG = CELL_HL; 
                    }
                    
                    if(cellBG.r != CELL_NORM.r || cellBG.g != CELL_NORM.g || cellBG.b != CELL_NORM.b) {
                        fillR(ren, px, py, cellSize, cellSize, cellBG);
                    }

                    if(g.isEditing && r == g.editY && c == g.editX) {
                        fillR(ren, px + 2, py + 2, cellSize - 4, cellSize - 4, {0, 0, 0, 150});
                        txC(ren, fTiny, g.noteMode ? "PENCIL" : "PEN", g.noteMode ? TXT_NOTE : COLOR_WHITE, px + cellSize/2, py + 12);
                        txC(ren, fMed, std::to_string(g.editVal), g.noteMode ? TXT_NOTE : COLOR_WHITE, px + cellSize/2, py + cellSize/2 + 10);
                        
                        SDL_SetRenderDrawColor(ren, 150, 150, 150, 255);
                        SDL_RenderDrawLine(ren, px + 8, py + cellSize/2 + 5, px + 12, py + cellSize/2);
                        SDL_RenderDrawLine(ren, px + 8, py + cellSize/2 + 5, px + 12, py + cellSize/2 + 10);
                        SDL_RenderDrawLine(ren, px + cellSize - 8, py + cellSize/2 + 5, px + cellSize - 12, py + cellSize/2);
                        SDL_RenderDrawLine(ren, px + cellSize - 8, py + cellSize/2 + 5, px + cellSize - 12, py + cellSize/2 + 10);
                    } 
                    else {
                        if(cell.val != 0) {
                            SDL_Color col = cell.given ? TXT_GIVEN : TXT_USER;
                            if(flashRed && cell.isConflict) col = TXT_ERR;
                            else if(cell.error) col = TXT_ERR; 
                            else if(g.assistMode && cell.val == hlVal && hlVal != 0) col = TXT_MATCH; 

                            txC(ren, fBig, std::to_string(cell.val), col, px + cellSize/2, py + cellSize/2 + 4);
                        } 
                        else {
                            for(int i=1; i<=9; i++) {
                                if(cell.notes[i]) {
                                    int nx = px + ((i-1)%3) * (cellSize/3) + (cellSize/6);
                                    int ny = py + ((i-1)/3) * (cellSize/3) + (cellSize/6) + 2;
                                    txC(ren, fTiny, std::to_string(i), TXT_NOTE, nx, ny);
                                }
                            }
                        }
                    }
                }
            }

            for(int i=0; i<=9; i++) {
                SDL_Color c = (i % 3 == 0) ? LINE_THICK : LINE_THIN;
                int t = (i % 3 == 0) ? 3 : 1;
                fillR(ren, offX + i*cellSize - t/2, offY, t, boardSize, c);
                fillR(ren, offX, offY + i*cellSize - t/2, boardSize, t, c);
            }

            confetti.draw(ren);

            if(appState == AppState::VICTORY) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 180}); 
                txC(ren, fHuge, "SOLVED!", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); 
                txC(ren, fHuge, "SOLVED!", {50, 255, 100, 255}, W/2, H/2 - 140);
                drawButton(ren, fMed, "Play Again", W/2, H/2 + 20, 260, 60, menuSel == 0);
                drawButton(ren, fMed, "Main Menu", W/2, H/2 + 100, 260, 60, menuSel == 1);
            }
            else if(appState == AppState::PAUSED) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 200}); 
                txC(ren, fHuge, "PAUSED", {0, 0, 0, 150}, W/2 + 4, H/2 - 216); 
                txC(ren, fHuge, "PAUSED", {255, 255, 255, 255}, W/2, H/2 - 220);
                drawButton(ren, fMed, "Resume", W/2, H/2 - 60, 240, 60, menuSel == 0);
                drawButton(ren, fMed, "Restart", W/2, H/2 + 20, 240, 60, menuSel == 1);
                drawButton(ren, fMed, "Exit to Menu", W/2, H/2 + 100, 240, 60, menuSel == 2);
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    SDL_free(sndNav->abuf); SDL_free(sndNav); SDL_free(sndPlace->abuf); SDL_free(sndPlace);
    SDL_free(sndNote->abuf); SDL_free(sndNote); SDL_free(sndErr->abuf); SDL_free(sndErr);
    SDL_free(sndUndo->abuf); SDL_free(sndUndo); SDL_free(sndWin->abuf); SDL_free(sndWin);
    TTF_CloseFont(fHuge); TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml); TTF_CloseFont(fTiny);
    
    CleanupArkOS(win, ren, joy);
    return 0;
}