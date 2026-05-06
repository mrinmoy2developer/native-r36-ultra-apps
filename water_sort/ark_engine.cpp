#include "ark_engine.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <algorithm>

bool InitArkOS(SDL_Window** win, SDL_Renderer** ren, SDL_Joystick** joy,
               Uint32 extraRendererFlags)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK) < 0) return false;
    if (TTF_Init() == -1) return false;
    if (Mix_OpenAudio(44100, AUDIO_S16LSB, 1, 2048) < 0) return false;

    // ── Create fullscreen window at native resolution ────────────────────────
    *win = SDL_CreateWindow("ArkOS Game", 0, 0, 0, 0,
                            SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_SHOWN);
    if (!*win) return false;

    // ── Resolve actual display size ──────────────────────────────────────────
    int actual_w = 0, actual_h = 0;
    SDL_GetWindowSize(*win, &actual_w, &actual_h);

    // The game is square; fit the largest square that fills the screen.
    int game_size = std::min(actual_w, actual_h);
    W     = game_size;
    H     = game_size;
    SCALE = game_size / 720.0f;

    // ── Create renderer ──────────────────────────────────────────────────────
    Uint32 flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
                   | extraRendererFlags;
    *ren = SDL_CreateRenderer(*win, -1, flags);
    if (!*ren) {
        // Fallback: software renderer (e.g. inside a VM / CI)
        *ren = SDL_CreateRenderer(*win, -1, SDL_RENDERER_SOFTWARE | extraRendererFlags);
    }
    if (!*ren) return false;

    SDL_SetRenderDrawBlendMode(*ren, SDL_BLENDMODE_BLEND);

    // ── Centre the square game area (black bars on wider screens) ────────────
    // SDL_RenderSetViewport offsets all subsequent draw calls automatically,
    // so no game code needs to know about letterboxing / pillarboxing.
    int off_x = (actual_w - game_size) / 2;
    int off_y = (actual_h - game_size) / 2;
    SDL_Rect vp = {off_x, off_y, game_size, game_size};
    SDL_RenderSetViewport(*ren, &vp);

    *joy = SDL_NumJoysticks() > 0 ? SDL_JoystickOpen(0) : nullptr;
    return true;
}

void CleanupArkOS(SDL_Window* win, SDL_Renderer* ren, SDL_Joystick* joy) {
    if (joy) SDL_JoystickClose(joy);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    Mix_CloseAudio(); Mix_Quit(); TTF_Quit(); SDL_Quit();
}

void fillR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect rc{x, y, w, h}; SDL_RenderFillRect(r, &rc);
}

void outR(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c, int t) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int i = 0; i < t; i++) {
        SDL_Rect rc{x+i, y+i, w-2*i, h-2*i};
        SDL_RenderDrawRect(r, &rc);
    }
}

void fillCircle(SDL_Renderer* ren, int cx, int cy, int radius, SDL_Color c) {
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    for (int y = -radius; y <= radius; y++) {
        int x = (int)std::sqrt((double)(radius * radius - y * y));
        SDL_RenderDrawLine(ren, cx - x, cy + y, cx + x, cy + y);
    }
}

void txC(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y) {
    SDL_Surface* sf = TTF_RenderText_Blended(f, s.c_str(), c); if (!sf) return;
    SDL_Texture* tx = SDL_CreateTextureFromSurface(r, sf);
    SDL_Rect rc{x - sf->w/2, y - sf->h/2, sf->w, sf->h};
    SDL_RenderCopy(r, tx, nullptr, &rc);
    SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

void txL(SDL_Renderer* r, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y) {
    SDL_Surface* sf = TTF_RenderText_Blended(f, s.c_str(), c); if (!sf) return;
    SDL_Texture* tx = SDL_CreateTextureFromSurface(r, sf);
    SDL_Rect rc{x, y, sf->w, sf->h};
    SDL_RenderCopy(r, tx, nullptr, &rc);
    SDL_FreeSurface(sf); SDL_DestroyTexture(tx);
}

void drawButton(SDL_Renderer* ren, TTF_Font* f, std::string text,
                int x, int y, int w, int h, bool selected) {
    SDL_Color bg     = selected ? SDL_Color{0, 150, 200, 255} : SDL_Color{40, 45, 60, 255};
    SDL_Color border = selected ? SDL_Color{0, 255, 255, 255} : SDL_Color{100, 110, 130, 255};
    SDL_Color txtCol = selected ? SDL_Color{255, 255, 255, 255} : SDL_Color{200, 200, 220, 255};
    fillR(ren, x - w/2, y - h/2, w, h, bg);
    outR (ren, x - w/2, y - h/2, w, h, border, selected ? 3 : 1);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, selected ? 80 : 30);
    SDL_RenderDrawLine(ren, x - w/2 + 2, y - h/2 + 2, x + w/2 - 2, y - h/2 + 2);
    txC(ren, f, text, txtCol, x, y + 2);
}

Mix_Chunk* mkTone(int hz, int ms, float vol, float decay, bool noise) {
    int n = 44100 * ms / 1000;
    Mix_Chunk* c = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b = (Uint8*)SDL_malloc(n * 2);
    c->allocated = 1; c->abuf = b; c->alen = n * 2; c->volume = 128;
    for (int i = 0; i < n; i++) {
        float t   = (float)i / 44100.f;
        float env = expf(-decay * t);
        float wave = noise ? ((rand() % 1000) / 500.f - 1.f)
                           : sinf(2 * (float)M_PI * hz * t);
        Sint16 out = (Sint16)(env * 28000 * vol * wave);
        b[i*2] = out & 0xFF; b[i*2+1] = (out >> 8) & 0xFF;
    }
    return c;
}

Mix_Chunk* mkVictoryArp() {
    int ms = 1500, n = 44100 * ms / 1000;
    Mix_Chunk* c = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    Uint8* b = (Uint8*)SDL_malloc(n * 2);
    c->allocated = 1; c->abuf = b; c->alen = n * 2; c->volume = 128;
    float freqs[] = {523.25f, 659.25f, 783.99f, 1046.50f, 1318.51f};
    for (int i = 0; i < n; i++) {
        float t   = (float)i / 44100.f;
        float env = 1.0f - (float)(i % (n/5)) / (n/5);
        Sint16 out = (Sint16)(env * 20000 * sinf(2 * (float)M_PI * freqs[(i * 5) / n] * t));
        b[i*2] = out & 0xFF; b[i*2+1] = (out >> 8) & 0xFF;
    }
    return c;
}

void ConfettiSystem::spawn(int x, int y, int count) {
    const SDL_Color COLS[6] = {
        {255,50,50,255},{50,255,50,255},{50,50,255,255},
        {255,255,50,255},{255,50,255,255},{50,255,255,255}
    };
    for (int i = 0; i < count; i++) {
        float vx = ((rand() % 200) - 100) * 4.f * SCALE;
        float vy = -((rand() % 100) + 200) * 4.f * SCALE;
        parts.push_back({(float)x, (float)y, vx, vy, 4.f,
                         COLS[rand()%6], (rand()%6)+6, (rand()%6)+6});
    }
}
void ConfettiSystem::update(float dt) {
    for (auto& p : parts) {
        p.x += p.vx * dt; p.y += p.vy * dt;
        p.vy += 450.f * SCALE * dt; p.timer -= dt;
        p.w = std::abs((int)(std::sin(p.timer * 15.f) * 8.f * SCALE)) + 2;
    }
    parts.erase(std::remove_if(parts.begin(), parts.end(),
        [](const Confetti& p){ return p.timer <= 0; }), parts.end());
}
void ConfettiSystem::draw(SDL_Renderer* ren) {
    for (const auto& p : parts) fillR(ren, (int)p.x, (int)p.y, p.w, p.h, p.col);
}