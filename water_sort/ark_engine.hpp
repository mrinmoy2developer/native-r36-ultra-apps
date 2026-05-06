#ifndef ARK_ENGINE_H
#define ARK_ENGINE_H

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <string>
#include <vector>

// ── Hardware Constants ───────────────────────────────────────────────────────
// W, H, and SCALE are set at runtime by InitArkOS() based on actual display
// resolution. Do NOT treat them as compile-time constants.
inline int   W     = 720;   // logical game width  (= min(screen_w, screen_h))
inline int   H     = 720;   // logical game height (= min(screen_w, screen_h))
inline float SCALE = 1.0f;  // W / 720  — multiply every fixed pixel value by this

inline constexpr int FPS = 60;

// Font lives next to the binary (relative path)
inline const char* FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
// inline const char* FONT_PATH = "DejaVuSans-Bold.ttf";

// Controller Mappings
inline constexpr int BTN_A=1, BTN_B=0, BTN_X=2, BTN_Y=3, BTN_SEL=12, BTN_STA=13, BTN_FUNC=16;
inline constexpr int BTN_L1=4, BTN_R1=5, BTN_L2=6, BTN_R2=7;
inline constexpr int BTN_DU=8, BTN_DD=9, BTN_DL=10, BTN_DR=11;
inline constexpr int AXIS_LY=1, AXIS_LX=0;

// ── Standard UI Colors ───────────────────────────────────────────────────────
inline constexpr SDL_Color COLOR_WHITE = {255, 255, 255, 255};
inline constexpr SDL_Color COLOR_BG    = { 15,  18,  25, 255};

// ── Engine Initialization ────────────────────────────────────────────────────
// Detects actual screen size, sets W / H / SCALE, centres the square game
// viewport (pillarbox/letterbox on non-square screens).
// Pass SDL_RENDERER_TARGETTEXTURE in extraRendererFlags when the game renders
// to off-screen textures (e.g. watersort tube caching).
bool InitArkOS(SDL_Window**   win,
               SDL_Renderer** ren,
               SDL_Joystick** joy,
               Uint32         extraRendererFlags = 0);

void CleanupArkOS(SDL_Window* win, SDL_Renderer* ren, SDL_Joystick* joy);

// ── Rendering Primitives ─────────────────────────────────────────────────────
void fillR     (SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c);
void outR      (SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c, int t = 1);
void fillCircle(SDL_Renderer* ren, int cx, int cy, int radius, SDL_Color c);
void txC       (SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y);
void txL       (SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y);
void drawButton(SDL_Renderer* ren, TTF_Font* f, std::string text,
                int x, int y, int w, int h, bool selected);

// ── Procedural Audio ─────────────────────────────────────────────────────────
Mix_Chunk* mkTone      (int hz, int ms, float vol, float decay = 6.f, bool noise = false);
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