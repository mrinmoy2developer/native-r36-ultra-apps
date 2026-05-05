#include "ark_engine.hpp"
#include <queue>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <string>

// ── Strict Controller Mappings ───────────────────────────────────────────────
const int MAP_BTN_A = 1, MAP_BTN_B = 0, MAP_BTN_X = 2, MAP_BTN_Y = 3;
const int MAP_DPAD_U = 8, MAP_DPAD_D = 9, MAP_DPAD_L = 10, MAP_DPAD_R = 11;
const int MAP_BTN_START = 13, MAP_BTN_SELECT = 12;
const int MAP_AXIS_LX = 0, MAP_AXIS_LY = 1;

enum class AppState { MAIN_MENU, SETTINGS, EDITING, SIMULATING, PAUSED, RESULTS, HELP };

struct Point { 
    int x, y; 
    bool operator==(const Point& o) const { return x == o.x && y == o.y; } 
};

struct FloatPoint { float x, y; };

struct Block {
    int x, y; 
    bool active = false;
    bool isFixed = false;
    bool isIce = false;
    float iceCooldown = 0.0f;
    float iceFlash = 0.0f;
};

struct GameConfig {
    int gridW = 16, gridH = 20;
    int cellSize = 32;
    int density = 1; 
    int playerNormalBlocks = 8;
    int playerIceBlocks = 4;
    bool isMultiplayer = false;
    float timeLimit = 60.0f; 
};

const int HUD_TOP_HEIGHT = 60;
const int HUD_BOTTOM_HEIGHT = 50; // Slightly taller for the scrubber
const int BOARD_OFFSET_Y = HUD_TOP_HEIGHT;

// ── Aesthetics Helpers ───────────────────────────────────────────────────────
void draw3DBlock(SDL_Renderer* ren, int x, int y, int w, int h, SDL_Color baseCol) {
    fillR(ren, x + 4, y + 4, w, h, {0, 0, 0, 80}); 
    fillR(ren, x, y, w, h, baseCol); 
    
    Uint8 rHigh = (Uint8)std::min(255, baseCol.r + 50);
    Uint8 gHigh = (Uint8)std::min(255, baseCol.g + 50);
    Uint8 bHigh = (Uint8)std::min(255, baseCol.b + 50);
    
    Uint8 rShadow = (Uint8)std::max(0, baseCol.r - 50);
    Uint8 gShadow = (Uint8)std::max(0, baseCol.g - 50);
    Uint8 bShadow = (Uint8)std::max(0, baseCol.b - 50);
    
    Uint8 rInner = (Uint8)std::max(0, baseCol.r - 30);
    Uint8 gInner = (Uint8)std::max(0, baseCol.g - 30);
    Uint8 bInner = (Uint8)std::max(0, baseCol.b - 30);

    fillR(ren, x, y, w, 4, {rHigh, gHigh, bHigh, 255});
    fillR(ren, x, y, 4, h, {rHigh, gHigh, bHigh, 255});
    fillR(ren, x, y + h - 4, w, 4, {rShadow, gShadow, bShadow, 255});
    fillR(ren, x + w - 4, y, 4, h, {rShadow, gShadow, bShadow, 255});
    
    outR(ren, x + 8, y + 8, w - 16, h - 16, {rInner, gInner, bInner, 100}, 2);
}

void drawSnowflakeComplex(SDL_Renderer* ren, int cx, int cy, int size) {
    SDL_SetRenderDrawColor(ren, 100, 200, 255, 255);
    const float barb_ratio = 0.4f;
    for(int i=0; i<6; i++) {
        float angle = i * (M_PI / 3.0f);
        int dx = cos(angle) * size;
        int dy = sin(angle) * size;
        SDL_RenderDrawLine(ren, cx, cy, cx + dx, cy + dy);
        SDL_RenderDrawLine(ren, cx, cy + 1, cx + dx, cy + dy + 1); 

        float angleBarb = M_PI/4.0f;
        for (int j = size/3; j < size; j += size/3) {
            float bbx = cx + cos(angle) * j;
            float bby = cy + sin(angle) * j;
            float barbAng1 = angle + angleBarb;
            float barbAng2 = angle - angleBarb;
            float bL = size / 2.5f; 
            SDL_RenderDrawLine(ren, bbx, bby, bbx + cos(barbAng1) * bL, bby + sin(barbAng1) * bL);
            SDL_RenderDrawLine(ren, bbx, bby, bbx + cos(barbAng2) * bL, bby + sin(barbAng2) * bL);
        }
    }
}

// ── Core Game Logic ──────────────────────────────────────────────────────────
class MazeGame {
public:
    GameConfig cfg;
    AppState state = AppState::MAIN_MENU;
    Point start, end;    
    std::vector<Block> blocks;
    std::vector<Block> initialLevelState; 
    int cursorX = 7, cursorY = 10;
    
    std::vector<Point> currentPath;
    std::vector<FloatPoint> visualPath; 
    
    int availableNormal, availableIce;

    std::vector<FloatPoint> preSimPath; 
    std::vector<bool> preSimSlowStatus; // Restored to MazeGame class
    float currentSimTime = 0, totalSimTime = 0;
    bool isSimPaused = false;
    
    int currentPlayer = 1;
    float p1Score = 0, p2Score = 0;
    float editTimer = 0;

    float ballX, ballY, slowTimer, currentSpeed;
    int pathIdx;
    int startEdge, endEdge;

    void setRandomEdgePoint(Point& p, int& edgeFlag) {
        edgeFlag = rand() % 4; 
        if (edgeFlag == 0) { p.x = (rand() % (cfg.gridW/2 - 2))*2 + 1; p.y = 0; }
        else if (edgeFlag == 1) { p.x = cfg.gridW - 1; p.y = (rand() % (cfg.gridH/2 - 2))*2 + 1; }
        else if (edgeFlag == 2) { p.x = (rand() % (cfg.gridW/2 - 2))*2 + 1; p.y = cfg.gridH - 1; }
        else { p.x = 0; p.y = (rand() % (cfg.gridH/2 - 2))*2 + 1; }
    }

    void generateLevel() {
        blocks.clear();
        do { setRandomEdgePoint(start, startEdge); setRandomEdgePoint(end, endEdge); } 
        while (abs(start.x - end.x) < 4 && abs(start.y - end.y) < 4);

        int numFixed = (cfg.density == 0 ? 4 : (cfg.density == 1 ? 8 : 12)) + (rand() % 4);
        
        for(int i=0; i<numFixed; i++) {
            Block b;
            bool valid = false; int attempts = 0;
            while(!valid && attempts < 50) {
                b.x = rand() % (cfg.gridW - 2); b.y = rand() % (cfg.gridH - 2);
                b.active = true; b.isFixed = true; b.isIce = (rand() % 4 == 0); 
                
                valid = true;
                if (b.x < start.x + 2 && b.x + 2 > start.x && b.y < start.y + 2 && b.y + 2 > start.y) valid = false;
                if (b.x < end.x + 2 && b.x + 2 > end.x && b.y < end.y + 2 && b.y + 2 > end.y) valid = false;
                
                for(const auto& ob : blocks) {
                    if (b.x < ob.x + 2 && b.x + 2 > ob.x && b.y < ob.y + 2 && b.y + 2 > ob.y) { valid = false; break; }
                }
                attempts++;
            }
            if(valid) blocks.push_back(b);
        }

        for(int i = 0; i < 48; i++) blocks.push_back({0, 0, false, false, false});
        initialLevelState = blocks; 
        resetForPlayer(1);
    }

    void generateInventories() {
        availableNormal = cfg.playerNormalBlocks;
        availableIce = cfg.playerIceBlocks;
        for(const auto& b : blocks) {
            if(b.active && !b.isFixed) {
                if(b.isIce) availableIce--;
                else availableNormal--;
            }
        }
    }

    void resetForPlayer(int playerNum) {
        currentPlayer = playerNum;
        blocks = initialLevelState;
        editTimer = cfg.timeLimit;
        generateInventories();
        cursorX = cfg.gridW / 2; cursorY = cfg.gridH / 2;
        state = AppState::EDITING;
        solve();
    }

    bool isBlocked(int gx, int gy) {
        if (gx < 0 || gx >= cfg.gridW || gy < 0 || gy >= cfg.gridH) return true;
        for (const auto& b : blocks) {
            if (b.active && gx >= b.x && gx < b.x + 2 && gy >= b.y && gy < b.y + 2) return true;
        }
        return false;
    }

    bool isOverlapping(int cx, int cy) {
        if (cx < start.x + 2 && cx + 2 > start.x && cy < start.y + 2 && cy + 2 > start.y) return true;
        if (cx < end.x + 2 && cx + 2 > end.x && cy < end.y + 2 && cy + 2 > end.y) return true;
        for (const auto& b : blocks) {
            if (b.active && cx < b.x + 2 && cx + 2 > b.x && cy < b.y + 2 && cy + 2 > b.y) return true;
        }
        return false;
    }

    void solve() {
        currentPath.clear();
        visualPath.clear();
        std::queue<Point> q;
        std::vector<std::vector<Point>> parent(cfg.gridW, std::vector<Point>(cfg.gridH, {-1, -1}));
        
        auto pushAccessible = [&](Point p) {
            if (p.x >= 0 && p.x < cfg.gridW && p.y >= 0 && p.y < cfg.gridH && !isBlocked(p.x, p.y)) {
                if (parent[p.x][p.y].x == -1) { q.push(p); parent[p.x][p.y] = p; }
            }
        };

        Point start1 = start, start2 = start;
        if (startEdge == 0 || startEdge == 2) start2.x += 1; else start2.y += 1;
        pushAccessible(start1); pushAccessible(start2);

        if (q.empty()) { preSimPath.clear(); totalSimTime = 0; return; }

        bool found = false; Point exitPoint = end;

        auto isExit = [&](Point p) {
            if (p == end) return true;
            Point end2 = end;
            if (endEdge == 0 || endEdge == 2) end2.x += 1; else end2.y += 1;
            return p == end2;
        };

        while(!q.empty()) {
            Point curr = q.front(); q.pop();
            if (isExit(curr)) { exitPoint = curr; found = true; break; }

            Point dirs[4] = {{0,1}, {0,-1}, {1,0}, {-1,0}};
            for(auto d : dirs) {
                Point next = {curr.x + d.x, curr.y + d.y};
                if (next.x >= 0 && next.x < cfg.gridW && next.y >= 0 && next.y < cfg.gridH) {
                    if (!isBlocked(next.x, next.y) && parent[next.x][next.y].x == -1) {
                        parent[next.x][next.y] = curr; q.push(next);
                    }
                }
            }
        }

        if (found) {
            Point p = exitPoint;
            while (!(p == parent[p.x][p.y])) { 
                currentPath.push_back(p); p = parent[p.x][p.y]; 
            }
            currentPath.push_back(p); 
            std::reverse(currentPath.begin(), currentPath.end());

            FloatPoint vStart = {(float)currentPath[0].x + 0.5f, (float)currentPath[0].y + 0.5f};
            if(startEdge==0) { vStart.y = -0.25f; }
            else if(startEdge==2) { vStart.y = cfg.gridH + 0.25f; }
            else if(startEdge==1) { vStart.x = cfg.gridW + 0.25f; }
            else if(startEdge==3) { vStart.x = -0.25f; }

            FloatPoint vEnd = {(float)exitPoint.x + 0.5f, (float)exitPoint.y + 0.5f};
            if(endEdge==0) { vEnd.y = -0.25f; }
            else if(endEdge==2) { vEnd.y = cfg.gridH + 0.25f; }
            else if(endEdge==1) { vEnd.x = cfg.gridW + 0.25f; }
            else if(endEdge==3) { vEnd.x = -0.25f; }

            visualPath.push_back(vStart);
            for(auto pt : currentPath) visualPath.push_back({pt.x + 0.5f, pt.y + 0.5f});
            visualPath.push_back(vEnd);
        } else {
            preSimPath.clear(); totalSimTime = 0;
        }
    }

    void startSimulation() {
        if (visualPath.empty()) { 
            state = AppState::RESULTS; 
            currentPlayer == 1 ? p1Score=0 : p2Score=0; 
            return; 
        }
        state = AppState::SIMULATING;
        preSimulatePath();
        currentSimTime = 0; 
        isSimPaused = false;
        scrubSimulation();
    }

    void preSimulatePath(float maxDuration = 120.0f) {
        preSimPath.clear(); preSimSlowStatus.clear(); totalSimTime = 0;
        
        float currTime = 0; float dt = 1.0f / 60.0f; 
        float curX = visualPath[0].x, curY = visualPath[0].y;
        float currSlowTime = 0.0f; int currPathIdx = 0;
        std::vector<float> iceCooldowns(blocks.size(), 0.0f); 

        while (currTime < maxDuration) {
            float moveSpeed = 7.0f;
            
            currSlowTime -= dt;
            if (currSlowTime < 0) currSlowTime = 0; else moveSpeed = 2.5f;

            for(int i=0; i<blocks.size(); i++) {
                if(blocks[i].active && blocks[i].isIce) {
                    iceCooldowns[i] -= dt;
                    if (iceCooldowns[i] < 0) iceCooldowns[i] = 0;
                    float dist = sqrt(pow(curX - (blocks[i].x+1), 2) + pow(curY - (blocks[i].y+1), 2));
                    if (dist < 2.5f && iceCooldowns[i] <= 0) { 
                        currSlowTime = 1.0f; iceCooldowns[i] = 3.0f; 
                    }
                }
            }
            
            preSimPath.push_back({curX, curY});
            preSimSlowStatus.push_back(currSlowTime > 0);

            if (currPathIdx < visualPath.size() - 1) {
                FloatPoint target = visualPath[currPathIdx + 1];
                float dx = target.x - curX; float dy = target.y - curY;
                float dist = sqrt(dx*dx + dy*dy);
                float moveDist = moveSpeed * dt;
                
                if (moveDist >= dist) { curX = target.x; curY = target.y; currPathIdx++; } 
                else { curX += (dx / dist) * moveDist; curY += (dy / dist) * moveDist; }
            } else {
                break; 
            }
            currTime += dt;
        }
        totalSimTime = currTime;
    }

    void updateSimulationHUD(float dt, Mix_Chunk* sndRoll) {
        if (state != AppState::SIMULATING) return;
        
        if (!isSimPaused) {
            currentSimTime += dt;
            if(!Mix_Playing(1)) Mix_PlayChannel(1, sndRoll, -1);

            if (currentSimTime > totalSimTime) {
                currentSimTime = totalSimTime;
                Mix_HaltChannel(1); state = AppState::RESULTS;
                if(currentPlayer == 1) p1Score = totalSimTime; else p2Score = totalSimTime;
                return;
            }
        } else {
            Mix_HaltChannel(1);
        }
        scrubSimulation();
    }

    void scrubSimulation() {
        if (preSimPath.empty()) return;
        int frame = (currentSimTime / totalSimTime) * (preSimPath.size() - 1);
        if(frame < 0) frame = 0; if(frame >= preSimPath.size()) frame = preSimPath.size() - 1;
        
        ballX = preSimPath[frame].x;
        ballY = preSimPath[frame].y;
        slowTimer = preSimSlowStatus[frame] ? 1.0f : 0.0f;
    }
};

// ── UI Drawing Functions ─────────────────────────────────────────────────────

void drawMenuButton(SDL_Renderer* ren, TTF_Font* f, std::string text, int y, bool selected) {
    SDL_Color bg = selected ? SDL_Color{50, 150, 200, 255} : SDL_Color{40, 45, 60, 255};
    draw3DBlock(ren, W/2 - 140, y, 280, 50, bg);
    txC(ren, f, text, {255, 255, 255, 255}, W/2, y + 25);
    if(selected) outR(ren, W/2 - 142, y - 2, 284, 54, {255, 255, 255, 200}, 2);
}

void drawMainMenuScreen(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, int menuSel) {
    txC(ren, fLrg, "MAZING 3D", {255, 200, 50, 255}, W/2, 100);
    drawMenuButton(ren, fMed, "Single Player", 200, menuSel == 0);
    drawMenuButton(ren, fMed, "Multiplayer (P1 v P2)", 270, menuSel == 1);
    drawMenuButton(ren, fMed, "Settings", 340, menuSel == 2);
    drawMenuButton(ren, fMed, "Help", 410, menuSel == 3);
    drawMenuButton(ren, fMed, "Quit to OS", 480, menuSel == 4);
}

void drawSettingsScreen(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml, const GameConfig& cfg, int menuSel) {
    txC(ren, fLrg, "SETTINGS", {255, 255, 255, 255}, W/2, 80);
    std::string densStr = (cfg.density == 0) ? "Low" : (cfg.density == 1 ? "Med" : "High");
    drawMenuButton(ren, fMed, "< Density: " + densStr + " >", 160, menuSel == 0);
    drawMenuButton(ren, fMed, "< Normal Blocks: " + std::to_string(cfg.playerNormalBlocks) + " >", 230, menuSel == 1);
    drawMenuButton(ren, fMed, "< Ice Blocks: " + std::to_string(cfg.playerIceBlocks) + " >", 300, menuSel == 2);
    drawMenuButton(ren, fMed, "< Time Limit: " + std::to_string((int)cfg.timeLimit) + "s >", 370, menuSel == 3);
    txC(ren, fSml, "Press B to Return", {150, 150, 150, 255}, W/2, H - 50);
}

void drawHelpScreen(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml) {
    txC(ren, fLrg, "HOW TO PLAY", {255, 200, 50, 255}, W/2, 100);
    txC(ren, fMed, "Build the longest path for the ball!", {255, 255, 255, 255}, W/2, 200);
    txC(ren, fMed, "Red Blocks = Fixed. Grey Blocks = Yours.", {200, 100, 100, 255}, W/2, 250);
    txC(ren, fMed, "Ice Blocks slow the ball down temporarily.", {100, 200, 255, 255}, W/2, 300);
    txC(ren, fMed, "Edit: A=Place/Rem B=Rem X=Ice/Norm", {200, 200, 200, 255}, W/2, 380);
    txC(ren, fMed, "Sim: A=Play/Pause D-Pad=Scrub", {200, 200, 200, 255}, W/2, 420);
    txC(ren, fSml, "Press A or B to Return", {150, 150, 150, 255}, W/2, H - 50);
}

void drawResultsScreen(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml, const MazeGame& game) {
    txC(ren, fLrg, "RESULTS", {255, 200, 50, 255}, W/2, 150);
    if (game.cfg.isMultiplayer) {
        char p1[32]; sprintf(p1, "Player 1 Time: %.2fs", game.p1Score);
        char p2[32]; sprintf(p2, "Player 2 Time: %.2fs", game.p2Score);
        txC(ren, fMed, p1, {100, 200, 255, 255}, W/2, 300);
        txC(ren, fMed, p2, {255, 100, 100, 255}, W/2, 350);
        
        std::string winner;
        if(game.p1Score == 0 && game.p2Score == 0) winner = "Draw! (Both Blocked)";
        else if(game.p1Score == 0) winner = "Player 2 Wins!";
        else if(game.p2Score == 0) winner = "Player 1 Wins!";
        else winner = (game.p1Score > game.p2Score) ? "Player 1 Wins! (Longer Path)" : "Player 2 Wins! (Longer Path)";
        txC(ren, fMed, winner, {50, 255, 50, 255}, W/2, 450);
    } else {
        char res[32]; sprintf(res, "Final Path Time: %.2fs", game.p1Score);
        txC(ren, fMed, res, game.p1Score > 0 ? SDL_Color{255, 255, 255, 255} : SDL_Color{255, 100, 100, 255}, W/2, 300);
    }
    txC(ren, fSml, "Press A to Return to Menu", {150, 150, 150, 255}, W/2, H - 50);
}

void drawTopHUD(SDL_Renderer* ren, TTF_Font* fMed, const MazeGame& game) {
    fillR(ren, 0, 0, W, HUD_TOP_HEIGHT, {30, 35, 40, 255}); 
    outR(ren, 0, 0, W, HUD_TOP_HEIGHT, {20, 25, 30, 255}, 2); 
    
    int bS = game.cfg.cellSize;
    int px = 20, py = HUD_TOP_HEIGHT/2 - bS/2;
    draw3DBlock(ren, px, py, bS, bS, {110, 115, 120, 255}); 
    char normStr[32]; sprintf(normStr, " x%d", game.availableNormal);
    txL(ren, fMed, normStr, {255, 255, 255, 255}, px + bS + 5, HUD_TOP_HEIGHT/2 - 12); 
    
    int px_ice = px + 100 + bS;
    draw3DBlock(ren, px_ice, py, bS, bS, {110, 115, 120, 255}); 
    drawSnowflakeComplex(ren, px_ice + bS/2, py + bS/2, bS/3); 
    char iceStr[32]; sprintf(iceStr, " x%d", game.availableIce);
    txL(ren, fMed, iceStr, {100, 200, 255, 255}, px_ice + bS + 5, HUD_TOP_HEIGHT/2 - 12); 
    
    char tStr[32]; sprintf(tStr, "Time: %ds", (int)game.editTimer);
    txC(ren, fMed, tStr, {255, 100, 100, 255}, W/2 + 70, HUD_TOP_HEIGHT/2);
    
    if (game.cfg.isMultiplayer) {
        std::string pStr = (game.currentPlayer == 1) ? "P1" : "P2";
        txC(ren, fMed, pStr, {255, 255, 255, 255}, W - 40, HUD_TOP_HEIGHT/2);
    }
}

void drawBottomHUDTimelinescrub(SDL_Renderer* ren, TTF_Font* fMed, TTF_Font* fSml, const MazeGame& game) {
    fillR(ren, 0, H - HUD_BOTTOM_HEIGHT, W, HUD_BOTTOM_HEIGHT, {30, 35, 40, 255});
    outR(ren, 0, H - HUD_BOTTOM_HEIGHT, W, HUD_BOTTOM_HEIGHT, {20, 25, 30, 255}, 2);
    
    if (game.state == AppState::SIMULATING) {
        int sliderW = W - 140;
        int sliderX = 30, sliderY = H - HUD_BOTTOM_HEIGHT/2;
        int sliderH = 8;
        fillR(ren, sliderX, sliderY - sliderH/2, sliderW, sliderH, {100, 105, 110, 255}); 
        fillR(ren, sliderX, sliderY - sliderH/2, sliderW, sliderH/2, {20, 25, 30, 100}); 
        
        int knobPos = 0;
        if(game.totalSimTime > 0) knobPos = (game.currentSimTime / game.totalSimTime) * sliderW;
        
        fillR(ren, sliderX, sliderY - sliderH/2, knobPos, sliderH, {255, 200, 50, 255}); 
        draw3DBlock(ren, sliderX + knobPos - 8, sliderY - 8, 16, 16, {200, 200, 200, 255}); 
        
        char timeStr[32]; sprintf(timeStr, "%.1f/%.1f", game.currentSimTime, game.totalSimTime);
        txL(ren, fSml, timeStr, {255, 255, 255, 255}, sliderX + sliderW + 15, sliderY - 8); 
    } else {
        txC(ren, fSml, "A: Place/Rem  B: Rem  X: Toggle Ice  START: Run", {180, 190, 200, 255}, W/2, H - 20);
    }
}

// ── Main Loop ────────────────────────────────────────────────────────────────
int main() {
    SDL_Window* win; SDL_Renderer* ren; SDL_Joystick* joy;
    if(!InitArkOS(&win, &ren, &joy)) return -1;

    TTF_Font* fLrg = TTF_OpenFont(FONT_PATH, 42);
    TTF_Font* fMed = TTF_OpenFont(FONT_PATH, 24);
    TTF_Font* fSml = TTF_OpenFont(FONT_PATH, 16);
    
    Mix_Chunk* sndNav = mkTone(500, 40, 0.3f, 10.f);
    Mix_Chunk* sndSelect = mkTone(800, 60, 0.4f, 6.f);
    Mix_Chunk* sndPlace = mkTone(400, 80, 0.5f, 4.f);
    Mix_Chunk* sndErr = mkTone(200, 150, 0.5f, 4.f);
    
    // Attempt to load the user's specific MP3 file, fallback if missing
    Mix_Chunk* sndRoll = Mix_LoadWAV("rolling.mp3");
    if(!sndRoll) sndRoll = mkTone(60, 2000, 0.4f, 0.0f, false); 

    MazeGame game;
    bool running = true;
    int menuSel = 0;
    float moveTimer = 0.0f; 
    Uint32 lastTime = SDL_GetTicks();

    while(running) {
        Uint32 nowTime = SDL_GetTicks();
        float dt = (nowTime - lastTime) / 1000.0f; lastTime = nowTime;

        if (moveTimer > 0) moveTimer -= dt;

        if (game.state == AppState::EDITING) {
            game.editTimer -= dt;
            if (game.editTimer <= 0) {
                Mix_PlayChannel(1, sndRoll, -1);
                game.startSimulation(); 
            }
        }
        game.updateSimulationHUD(dt, sndRoll);

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) running = false;
            
            if(e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;

                if (game.state == AppState::SIMULATING) {
                    if (btn == MAP_BTN_A) {
                        game.isSimPaused = !game.isSimPaused;
                        Mix_PlayChannel(-1, sndSelect, 0);
                    }
                    if (btn == MAP_BTN_B || btn == MAP_BTN_SELECT) {
                        Mix_HaltChannel(1);
                        game.state = AppState::EDITING;
                        Mix_PlayChannel(-1, sndSelect, 0);
                    }
                }
                else if(btn == MAP_BTN_START && game.state == AppState::EDITING) {
                    Mix_PlayChannel(1, sndRoll, -1);
                    game.startSimulation();
                }
                else if (game.state == AppState::PAUSED) {
                    if (btn == MAP_DPAD_U) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_DPAD_D) { menuSel = std::min(2, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_BTN_A) {
                        Mix_PlayChannel(-1, sndSelect, 0);
                        if (menuSel == 0) game.state = AppState::EDITING; 
                        if (menuSel == 1) { Mix_PlayChannel(1, sndRoll, -1); game.startSimulation(); } 
                        if (menuSel == 2) game.state = AppState::MAIN_MENU; 
                    }
                }
                else if (game.state == AppState::MAIN_MENU) {
                    if (btn == MAP_DPAD_U) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_DPAD_D) { menuSel = std::min(4, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_BTN_A) {
                        Mix_PlayChannel(-1, sndSelect, 0);
                        if(menuSel == 0) { game.cfg.isMultiplayer = false; game.generateLevel(); }
                        if(menuSel == 1) { game.cfg.isMultiplayer = true; game.generateLevel(); }
                        if(menuSel == 2) { game.state = AppState::SETTINGS; menuSel = 0; }
                        if(menuSel == 3) { game.state = AppState::HELP; }
                        if(menuSel == 4) running = false;
                    }
                }
                else if (game.state == AppState::SETTINGS) {
                    if (btn == MAP_DPAD_U) { menuSel = std::max(0, menuSel - 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_DPAD_D) { menuSel = std::min(3, menuSel + 1); Mix_PlayChannel(-1, sndNav, 0); }
                    if (btn == MAP_DPAD_L || btn == MAP_DPAD_R) {
                        Mix_PlayChannel(-1, sndNav, 0);
                        int dir = (btn == MAP_DPAD_R) ? 1 : -1;
                        if(menuSel == 0) game.cfg.density = std::max(0, std::min(2, game.cfg.density + dir));
                        if(menuSel == 1) game.cfg.playerNormalBlocks = std::max(2, std::min(20, game.cfg.playerNormalBlocks + dir));
                        if(menuSel == 2) game.cfg.playerIceBlocks = std::max(0, std::min(10, game.cfg.playerIceBlocks + dir));
                        if(menuSel == 3) game.cfg.timeLimit = std::max(30.0f, std::min(120.0f, game.cfg.timeLimit + dir * 15.0f));
                    }
                    if (btn == MAP_BTN_B) { game.state = AppState::MAIN_MENU; menuSel = 2; Mix_PlayChannel(-1, sndSelect, 0); }
                }
                else if (game.state == AppState::HELP) {
                    if (btn == MAP_BTN_A || btn == MAP_BTN_B) { game.state = AppState::MAIN_MENU; menuSel = 3; Mix_PlayChannel(-1, sndSelect, 0); }
                }
                else if (game.state == AppState::RESULTS) {
                    if(btn == MAP_BTN_A || btn == MAP_BTN_B || btn == MAP_BTN_START) {
                        game.state = AppState::MAIN_MENU; menuSel = 0; Mix_PlayChannel(-1, sndSelect, 0);
                    }
                }
                else if (game.state == AppState::EDITING) {
                    if (btn == MAP_DPAD_U) game.cursorY--;
                    if (btn == MAP_DPAD_D) game.cursorY++;
                    if (btn == MAP_DPAD_L) game.cursorX--;
                    if (btn == MAP_DPAD_R) game.cursorX++;
                    game.cursorX = std::max(0, std::min(game.cfg.gridW-2, game.cursorX));
                    game.cursorY = std::max(0, std::min(game.cfg.gridH-2, game.cursorY));

                    if (btn == MAP_BTN_A || btn == MAP_BTN_B || btn == MAP_BTN_X) {
                        bool actionTaken = false;
                        
                        // Interaction with existing blocks
                        for(auto& b : game.blocks) {
                            if(b.active && !b.isFixed && game.cursorX == b.x && game.cursorY == b.y) {
                                if (btn == MAP_BTN_B || btn == MAP_BTN_A) {
                                    b.active = false; actionTaken = true; game.solve(); game.generateInventories(); Mix_PlayChannel(-1, sndPlace, 0); break;
                                } else if (btn == MAP_BTN_X) {
                                    if (!b.isIce && game.availableIce > 0) { b.isIce = true; }
                                    else if (b.isIce && game.availableNormal > 0) { b.isIce = false; }
                                    else { Mix_PlayChannel(-1, sndErr, 0); break; }
                                    actionTaken = true; game.generateInventories(); Mix_PlayChannel(-1, sndPlace, 0); break;
                                }
                            }
                        }
                        
                        // Placement logic
                        if(btn == MAP_BTN_A && !actionTaken) {
                            if(!game.isOverlapping(game.cursorX, game.cursorY) && game.availableNormal > 0) {
                                for(auto& b : game.blocks) {
                                    if(!b.active && !b.isFixed) {
                                        b.x = game.cursorX; b.y = game.cursorY; b.active = true; b.isIce = false;
                                        game.solve();
                                        if(game.visualPath.empty()) { 
                                            b.active = false; game.solve(); Mix_PlayChannel(-1, sndErr, 0);
                                        } else {
                                            game.generateInventories(); Mix_PlayChannel(-1, sndPlace, 0);
                                        }
                                        break;
                                    }
                                }
                            } else {
                                Mix_PlayChannel(-1, sndErr, 0);
                            }
                        }
                    }
                }
            }

            if(game.state == AppState::SIMULATING && game.isSimPaused) {
                if (e.type == SDL_JOYBUTTONDOWN) {
                    if (e.jbutton.button == MAP_DPAD_L) game.currentSimTime = std::max(0.0f, game.currentSimTime - 0.5f);
                    if (e.jbutton.button == MAP_DPAD_R) game.currentSimTime = std::min(game.totalSimTime, game.currentSimTime + 0.5f);
                }
                if (e.type == SDL_JOYAXISMOTION && moveTimer <= 0) {
                    if(e.jaxis.axis == MAP_AXIS_LX) { 
                        if(e.jaxis.value > 16000) { game.currentSimTime += 0.5f; moveTimer = 0.05f; }
                        if(e.jaxis.value < -16000) { game.currentSimTime -= 0.5f; moveTimer = 0.05f; }
                    }
                }
                game.currentSimTime = std::max(0.0f, std::min(game.totalSimTime, game.currentSimTime));
            }
            else if(game.state == AppState::EDITING && e.type == SDL_JOYAXISMOTION && moveTimer <= 0) {
                int dx = 0, dy = 0;
                if(e.jaxis.axis == MAP_AXIS_LX) { if(e.jaxis.value > 16000) dx = 1; if(e.jaxis.value < -16000) dx = -1; }
                if(e.jaxis.axis == MAP_AXIS_LY) { if(e.jaxis.value > 16000) dy = 1; if(e.jaxis.value < -16000) dy = -1; }
                if (dx != 0 || dy != 0) {
                    game.cursorX = std::max(0, std::min(game.cfg.gridW-2, game.cursorX + dx));
                    game.cursorY = std::max(0, std::min(game.cfg.gridH-2, game.cursorY + dy));
                    moveTimer = 0.12f;
                }
            }
        }

        // ── Rendering ────────────────────────────────────────────────────────
        fillR(ren, 0, 0, W, H, {40, 45, 50, 255}); 

        if (game.state == AppState::MAIN_MENU) drawMainMenuScreen(ren, fLrg, fMed, menuSel);
        else if (game.state == AppState::SETTINGS) drawSettingsScreen(ren, fLrg, fMed, fSml, game.cfg, menuSel);
        else if (game.state == AppState::HELP) drawHelpScreen(ren, fLrg, fMed, fSml);
        else if (game.state == AppState::RESULTS) drawResultsScreen(ren, fLrg, fMed, fSml, game);
        else {
            drawTopHUD(ren, fMed, game);

            int cs = game.cfg.cellSize;
            int boardW = game.cfg.gridW * cs; int boardH = game.cfg.gridH * cs;
            int offX = (W - boardW) / 2; int offY = BOARD_OFFSET_Y;

            draw3DBlock(ren, offX - 16, offY - 16, boardW + 32, boardH + 32, {210, 215, 220, 255});
            fillR(ren, offX, offY, boardW, boardH, {220, 225, 230, 255}); 
            outR(ren, offX, offY, boardW, boardH, {160, 165, 170, 255}, 2); 

            int sX, sY, sW, sH;
            if (game.startEdge == 0) { sX = offX + game.start.x * cs; sY = offY - 16; sW = cs * 2; sH = 16; }
            else if (game.startEdge == 1) { sX = offX + boardW; sY = offY + game.start.y * cs; sW = 16; sH = cs * 2; }
            else if (game.startEdge == 2) { sX = offX + game.start.x * cs; sY = offY + boardH; sW = cs * 2; sH = 16; }
            else { sX = offX - 16; sY = offY + game.start.y * cs; sW = 16; sH = cs * 2; }

            int eX, eY, eW, eH;
            if (game.endEdge == 0) { eX = offX + game.end.x * cs; eY = offY - 16; eW = cs * 2; eH = 16; }
            else if (game.endEdge == 1) { eX = offX + boardW; eY = offY + game.end.y * cs; eW = 16; eH = cs * 2; }
            else if (game.endEdge == 2) { eX = offX + game.end.x * cs; eY = offY + boardH; eW = cs * 2; eH = 16; }
            else { eX = offX - 16; eY = offY + game.end.y * cs; eW = 16; eH = cs * 2; }

            fillR(ren, sX, sY, sW, sH, {60, 120, 200, 255});
            fillR(ren, sX, sY, sW, 4, {0,0,0,100}); fillR(ren, sX, sY, 4, sH, {0,0,0,100}); 
            
            fillR(ren, eX, eY, eW, eH, {230, 140, 40, 255}); 
            fillR(ren, eX, eY, eW, 4, {0,0,0,100}); fillR(ren, eX, eY, 4, eH, {0,0,0,100}); 

            for(int x = 1; x < game.cfg.gridW; x++) fillR(ren, offX + x * cs, offY, 1, boardH, {200, 205, 215, 255});
            for(int y = 1; y < game.cfg.gridH; y++) fillR(ren, offX, offY + y * cs, boardW, 1, {200, 205, 215, 255});

            if (game.state == AppState::EDITING) {
                for(const auto& p : game.visualPath) fillR(ren, offX + p.x*cs - 2, offY + p.y*cs - 2, 4, 4, {150, 150, 150, 150});
            }

            for(const auto& b : game.blocks) {
                if(b.active) {
                    SDL_Color col = b.isFixed ? SDL_Color{190, 80, 80, 255} : SDL_Color{110, 115, 120, 255};
                    if (b.iceFlash > 0) col = {255, 255, 255, 255};
                    
                    int bx = offX + b.x*cs; int by = offY + b.y*cs;
                    draw3DBlock(ren, bx, by, cs*2, cs*2, col);
                    
                    if (b.isIce) {
                        drawSnowflakeComplex(ren, bx + cs, by + cs, 12);
                    }
                }
            }

            if (game.state == AppState::EDITING) {
                bool overlapping = game.isOverlapping(game.cursorX, game.cursorY);
                SDL_Color cursCol = overlapping ? SDL_Color{255, 50, 50, 220} : SDL_Color{50, 255, 50, 220};
                outR(ren, offX + game.cursorX*cs, offY + game.cursorY*cs, cs*2, cs*2, cursCol, 4);
            }

            if (game.state == AppState::SIMULATING) {
                int bcx = offX + game.ballX * cs;
                int bcy = offY + game.ballY * cs;
                
                fillCircle(ren, bcx + 3, bcy + 3, 12, {0, 0, 0, 90}); 
                fillCircle(ren, bcx, bcy, 12, {30, 180, 70, 255}); 
                fillCircle(ren, bcx - 2, bcy - 2, 10, {50, 200, 90, 255}); 
                fillCircle(ren, bcx - 4, bcy - 4, 6, {255, 255, 255, 150}); 
                fillR(ren, bcx - 10, bcy - 2, 20, 4, {255, 255, 255, 200}); 
                
                if (game.slowTimer > 0) outR(ren, bcx - 14, bcy - 14, 28, 28, {100, 200, 255, 255}, 2); 
            }

            if (game.state == AppState::PAUSED) {
                fillR(ren, 0, 0, W, H, {0, 0, 0, 180});
                txC(ren, fLrg, "PAUSED", {255, 255, 255, 255}, W/2, H/2 - 150);
                drawMenuButton(ren, fMed, "Resume Edit", H/2 - 50, menuSel == 0);
                drawMenuButton(ren, fMed, "Submit Early", H/2 + 20, menuSel == 1);
                drawMenuButton(ren, fMed, "Quit to Menu", H/2 + 90, menuSel == 2);
            }
            
            drawBottomHUDTimelinescrub(ren, fMed, fSml, game);
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - nowTime; if(el < 16) SDL_Delay(16 - el);
    }

    if (sndRoll) Mix_FreeChunk(sndRoll);
    Mix_HaltChannel(-1);
    CleanupArkOS(win, ren, joy);
    return 0;
}