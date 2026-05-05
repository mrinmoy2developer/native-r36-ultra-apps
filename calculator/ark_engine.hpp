#ifndef ARK_ENGINE_H
#define ARK_ENGINE_H

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <string>
#include <vector>

// ── Hardware Constants ───────────────────────────────────────────────────────
const int W = 720, H = 720, FPS = 60; 
// const char* FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
// inline const char* FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
// Controller Mappings
const int BTN_A=1, BTN_B=0, BTN_X=2, BTN_Y=3, BTN_SEL=12, BTN_STA=13, BTN_FUNC=16;
const int BTN_L1=4, BTN_R1=5, BTN_L2=6, BTN_R2=7;
const int BTN_DU=8, BTN_DD=9, BTN_DL=10, BTN_DR=11; 
const int AXIS_LY=1, AXIS_LX=0;

// ── Standard UI Colors ───────────────────────────────────────────────────────
const SDL_Color COLOR_WHITE = {255, 255, 255, 255}; 
const SDL_Color COLOR_BG    = { 15,  18,  25, 255}; 

// ── Engine Initialization ────────────────────────────────────────────────────
// Sets up SDL, TTF, and Mixer with the exact RK3326 audio constraints
bool InitArkOS(SDL_Window** win, SDL_Renderer** ren, SDL_Joystick** joy);
void CleanupArkOS(SDL_Window* win, SDL_Renderer* ren, SDL_Joystick* joy);

// ── Rendering Primitives ─────────────────────────────────────────────────────
void fillR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c);
void outR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c, int t=1);
void fillCircle(SDL_Renderer* ren, int cx, int cy, int radius, SDL_Color c);
void txC(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y);
void txL(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y);
void drawButton(SDL_Renderer* ren, TTF_Font* f, std::string text, int x, int y, int w, int h, bool selected);

// ── Procedural Audio ─────────────────────────────────────────────────────────
Mix_Chunk* mkTone(int hz, int ms, float vol, float decay = 6.f, bool noise = false);
Mix_Chunk* mkVictoryArp();

// ── Reusable VFX ─────────────────────────────────────────────────────────────
struct Confetti { float x, y, vx, vy, timer; SDL_Color col; int w, h; };
class ConfettiSystem {
    std::vector<Confetti> parts;
public:
    void spawn(int x, int y, int count);
    void update(float dt);
    void draw(SDL_Renderer* ren);
};

#endif