#include "ark_engine.hpp"
#include <deque>
#include <vector>
#include <string>
#include <cstdlib>
#include <ctime>

// ── Game Specific Constants & Colors ─────────────────────────────────────────
const int GRID_SIZE = 20; // 20x20 grid
const int CELL = 30;      // 30 pixels per cell
const int BOARD_PX = GRID_SIZE * CELL;
const int OFF_X = (W - BOARD_PX) / 2;
const int OFF_Y = (H - BOARD_PX) / 2 + 30; // Shifted down for HUD

const SDL_Color BOARD_BG = { 20,  25,  35, 255};
const SDL_Color WALL_COL = {100, 110, 140, 255};
const SDL_Color FOOD_COL = {255,  50,  80, 255};

struct Point { 
    int x, y; 
    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
};

enum class Dir { UP, DOWN, LEFT, RIGHT, NONE };
enum class AppState { MAIN_MENU, PLAYING, PAUSED, GAME_OVER };

// ── Game State ───────────────────────────────────────────────────────────────
struct GameState {
    std::deque<Point> snake;
    std::deque<Dir> inputQueue; // Buffers inputs to prevent impossible instant-turns
    Dir currentDir;
    Point food;
    
    int score = 0;
    int highScore = 0;
    float moveTimer = 0.f;
    float moveThreshold = 0.15f; // Starts at 0.15 seconds per move
};

void spawnFood(GameState& g) {
    bool valid = false;
    while (!valid) {
        g.food.x = rand() % GRID_SIZE;
        g.food.y = rand() % GRID_SIZE;
        valid = true;
        for (const auto& segment : g.snake) {
            if (g.food == segment) { valid = false; break; }
        }
    }
}

void resetGame(GameState& g) {
    g.snake.clear();
    g.inputQueue.clear();
    // Start with a length of 3 in the middle
    g.snake.push_back({GRID_SIZE/2, GRID_SIZE/2});
    g.snake.push_back({GRID_SIZE/2, GRID_SIZE/2 + 1});
    g.snake.push_back({GRID_SIZE/2, GRID_SIZE/2 + 2});
    
    g.currentDir = Dir::UP;
    g.score = 0;
    g.moveTimer = 0.f;
    g.moveThreshold = 0.16f; // Initial speed
    spawnFood(g);
}

// Helper to check opposite directions
bool isOpposite(Dir a, Dir b) {
    if (a == Dir::UP && b == Dir::DOWN) return true;
    if (a == Dir::DOWN && b == Dir::UP) return true;
    if (a == Dir::LEFT && b == Dir::RIGHT) return true;
    if (a == Dir::RIGHT && b == Dir::LEFT) return true;
    return false;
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
    Mix_Chunk* sndEat   = mkTone(1200, 80, 0.4f, 6.f); // High ping
    Mix_Chunk* sndDie   = mkTone(150, 400, 0.5f, 2.f, true); // Low crunch/noise
    Mix_Chunk* sndStart = mkTone(800, 150, 0.4f, 4.f);

    GameState g;
    AppState appState = AppState::MAIN_MENU;
    int menuSel = 0;

    bool running = true;
    bool axisCool = false; float axisCoolT = 0;

    Uint32 last = SDL_GetTicks();
    
    // --- MAIN GAME LOOP ---
    while(running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - last) / 1000.f; last = now;
        if(axisCool) { axisCoolT -= dt; if(axisCoolT <= 0) axisCool = false; }

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            // Analog joystick mapping
            if(e.type == SDL_JOYAXISMOTION && !axisCool) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == AXIS_LX) { if(e.jaxis.value < -15000) dx=-1; else if(e.jaxis.value > 15000) dx=1; }
                if(e.jaxis.axis == AXIS_LY) { if(e.jaxis.value < -15000) dy=-1; else if(e.jaxis.value > 15000) dy=1; }
                
                if(appState == AppState::PLAYING && (dx || dy)) {
                    Dir reqDir = Dir::NONE;
                    if(dx == -1) reqDir = Dir::LEFT;
                    else if(dx == 1) reqDir = Dir::RIGHT;
                    else if(dy == -1) reqDir = Dir::UP;
                    else if(dy == 1) reqDir = Dir::DOWN;

                    // Buffer up to 2 rapid inputs
                    if(reqDir != Dir::NONE && g.inputQueue.size() < 2) {
                        Dir lastReq = g.inputQueue.empty() ? g.currentDir : g.inputQueue.back();
                        if(reqDir != lastReq && !isOpposite(reqDir, lastReq)) {
                            g.inputQueue.push_back(reqDir);
                        }
                    }
                    axisCool = true; axisCoolT = 0.1f;
                }
            }

            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;
                
                // MENUS
                if(appState != AppState::PLAYING) {
                    if(btn == BTN_DU) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if(btn == BTN_DD) { menuSel = std::min(1, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    
                    if(btn == BTN_A || btn == BTN_STA) {
                        Mix_PlayChannel(-1, sndStart, 0);
                        if(appState == AppState::MAIN_MENU || appState == AppState::GAME_OVER) {
                            if(menuSel == 0) { resetGame(g); appState = AppState::PLAYING; }
                            else running = false;
                        } 
                        else if(appState == AppState::PAUSED) {
                            if(menuSel == 0) appState = AppState::PLAYING; 
                            else { appState = AppState::MAIN_MENU; menuSel = 0; }
                        }
                    }
                }
                // IN-GAME CONTROLS
                else if(appState == AppState::PLAYING) {
                    if(btn == BTN_STA || btn == BTN_SEL) { appState = AppState::PAUSED; menuSel = 0; }
                    
                    Dir reqDir = Dir::NONE;
                    if(btn == BTN_DU) reqDir = Dir::UP;
                    if(btn == BTN_DD) reqDir = Dir::DOWN;
                    if(btn == BTN_DL) reqDir = Dir::LEFT;
                    if(btn == BTN_DR) reqDir = Dir::RIGHT;
                    
                    if(reqDir != Dir::NONE && g.inputQueue.size() < 2) {
                        Dir lastReq = g.inputQueue.empty() ? g.currentDir : g.inputQueue.back();
                        if(reqDir != lastReq && !isOpposite(reqDir, lastReq)) {
                            g.inputQueue.push_back(reqDir);
                        }
                    }
                }
            }
        }

        // ── Game Logic Tick ──
        if(appState == AppState::PLAYING) {
            g.moveTimer += dt;
            if(g.moveTimer >= g.moveThreshold) {
                g.moveTimer -= g.moveThreshold;

                // Process queued input
                if(!g.inputQueue.empty()) {
                    g.currentDir = g.inputQueue.front();
                    g.inputQueue.pop_front();
                }

                // Calculate new head position
                Point nextHead = g.snake.front();
                if(g.currentDir == Dir::UP)    nextHead.y--;
                if(g.currentDir == Dir::DOWN)  nextHead.y++;
                if(g.currentDir == Dir::LEFT)  nextHead.x--;
                if(g.currentDir == Dir::RIGHT) nextHead.x++;

                // Collision: Wall
                if(nextHead.x < 0 || nextHead.x >= GRID_SIZE || nextHead.y < 0 || nextHead.y >= GRID_SIZE) {
                    appState = AppState::GAME_OVER;
                    menuSel = 0;
                    Mix_PlayChannel(-1, sndDie, 0);
                }
                else {
                    // Collision: Self (Ignore the very tail tip, as it will move out of the way)
                    bool selfHit = false;
                    for(size_t i = 0; i < g.snake.size() - 1; i++) {
                        if(nextHead == g.snake[i]) { selfHit = true; break; }
                    }

                    if(selfHit) {
                        appState = AppState::GAME_OVER;
                        menuSel = 0;
                        Mix_PlayChannel(-1, sndDie, 0);
                    } 
                    else {
                        // Move snake
                        g.snake.push_front(nextHead);

                        // Check Food
                        if(nextHead == g.food) {
                            g.score += 10;
                            if(g.score > g.highScore) g.highScore = g.score;
                            Mix_PlayChannel(-1, sndEat, 0);
                            spawnFood(g);
                            
                            // Speed up dynamically
                            g.moveThreshold = std::max(0.06f, 0.16f - (g.score / 100.0f) * 0.03f);
                        } else {
                            // If no food eaten, remove tail
                            g.snake.pop_back();
                        }
                    }
                }
            }
        }

        // ── Rendering ──
        fillR(ren, 0, 0, W, H, COLOR_BG);

        if(appState == AppState::MAIN_MENU) {
            txC(ren, fHuge, "NEON SNAKE", {0, 0, 0, 150}, W/2 + 4, H/2 - 196); 
            txC(ren, fHuge, "NEON SNAKE", {50, 255, 100, 255}, W/2, H/2 - 200);
            drawButton(ren, fMed, "Start Game", W/2, H/2, 260, 60, menuSel == 0);
            drawButton(ren, fMed, "Quit to OS", W/2, H/2 + 80, 260, 60, menuSel == 1);
        } 
        else {
            // Draw HUD
            fillR(ren, 0, 0, W, 80, {0, 0, 0, 150});
            txC(ren, fMed, "SCORE: " + std::to_string(g.score), COLOR_WHITE, 120, 40);
            txC(ren, fMed, "BEST: " + std::to_string(g.highScore), {255, 200, 50, 255}, W - 120, 40);

            // Draw Board Background and Border
            fillR(ren, OFF_X, OFF_Y, BOARD_PX, BOARD_PX, BOARD_BG);
            outR(ren, OFF_X - 4, OFF_Y - 4, BOARD_PX + 8, BOARD_PX + 8, WALL_COL, 4);

            // Draw Food (Pulsing Effect)
            int pulse = (int)(std::sin(now * 0.01f) * 4.f);
            fillR(ren, OFF_X + g.food.x * CELL + 2 + pulse/2, OFF_Y + g.food.y * CELL + 2 + pulse/2, 
                  CELL - 4 - pulse, CELL - 4 - pulse, FOOD_COL);

            // Draw Snake (Dynamic Gradient from Head to Tail)
            for(size_t i = 0; i < g.snake.size(); i++) {
                int px = OFF_X + g.snake[i].x * CELL;
                int py = OFF_Y + g.snake[i].y * CELL;
                
                // Head is bright white/green, tail fades to darker green
                float fade = 1.0f - ((float)i / g.snake.size()) * 0.7f;
                SDL_Color sCol = { (Uint8)(50 * fade), (Uint8)(255 * fade), (Uint8)(100 * fade), 255 };
                
                if(i == 0) sCol = {200, 255, 200, 255}; // Highlight Head
                
                fillR(ren, px + 1, py + 1, CELL - 2, CELL - 2, sCol);
            }

            // Overlay Menus
            if(appState == AppState::GAME_OVER) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 200}); 
                txC(ren, fHuge, "CRASHED!", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); 
                txC(ren, fHuge, "CRASHED!", {255, 50, 80, 255}, W/2, H/2 - 140);
                drawButton(ren, fMed, "Play Again", W/2, H/2 + 20, 260, 60, menuSel == 0);
                drawButton(ren, fMed, "Main Menu",  W/2, H/2 + 100, 260, 60, menuSel == 1);
            }
            else if(appState == AppState::PAUSED) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 200}); 
                txC(ren, fHuge, "PAUSED", {0, 0, 0, 150}, W/2 + 4, H/2 - 136); 
                txC(ren, fHuge, "PAUSED", {255, 255, 255, 255}, W/2, H/2 - 140);
                drawButton(ren, fMed, "Resume",   W/2, H/2 + 20, 260, 60, menuSel == 0);
                drawButton(ren, fMed, "Main Menu", W/2, H/2 + 100, 260, 60, menuSel == 1);
            }
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now; if(el < 1000u/FPS) SDL_Delay(1000/FPS - el);
    }

    // Cleanup
    SDL_free(sndNav->abuf); SDL_free(sndNav);
    SDL_free(sndEat->abuf); SDL_free(sndEat);
    SDL_free(sndDie->abuf); SDL_free(sndDie);
    SDL_free(sndStart->abuf); SDL_free(sndStart);
    TTF_CloseFont(fHuge); TTF_CloseFont(fBig); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    
    CleanupArkOS(win, ren, joy);
    return 0;
}