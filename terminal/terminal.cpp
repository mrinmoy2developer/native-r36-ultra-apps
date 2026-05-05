#include "ark_engine.hpp"
#include <vector>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <fcntl.h>
#include <pty.h>
#include <sys/wait.h>
#include <ctime>
#include <limits.h> 
#include <cctype>   

// ── Controller Mappings ──────────────────────────────────────────────────────
#undef BTN_A
#undef BTN_B
#undef BTN_X
#undef BTN_Y
#undef BTN_L1
#undef BTN_R1
#undef BTN_L2
#undef BTN_R2
#undef BTN_DU
#undef BTN_DD
#undef BTN_DL
#undef BTN_DR
#undef BTN_SEL
#undef BTN_STA

#define BTN_B      0
#define BTN_A      1
#define BTN_X      2
#define BTN_Y      3
#define BTN_L1     4
#define BTN_R1     5
#define BTN_L2     6
#define BTN_R2     7
#define BTN_DU     8
#define BTN_DD     9
#define BTN_DL     10
#define BTN_DR     11
#define BTN_SEL    12
#define BTN_STA    13
#define BTN_L3     14

const char* TERM_FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";

struct Theme {
    std::string name;
    SDL_Color bg, fg, primary, secondary, accent;
};

const std::vector<Theme> THEMES = {
    {"Dracula",  {40, 42, 54, 255}, {248, 248, 242, 255}, {139, 233, 253, 255}, {241, 250, 140, 255}, {255, 121, 198, 255}},
    {"Matrix",   {5, 15, 5, 255},   {50, 255, 50, 255},   {0, 200, 0, 255},     {150, 255, 150, 255}, {0, 255, 0, 255}},
    {"Sublime",  {39, 40, 34, 255}, {248, 248, 242, 255}, {102, 217, 239, 255}, {230, 219, 116, 255}, {249, 38, 114, 255}},
    {"Nord",     {46, 52, 64, 255}, {216, 222, 233, 255}, {136, 192, 208, 255}, {235, 203, 139, 255}, {129, 161, 193, 255}}
};

const std::vector<std::vector<std::string>> KB_LAYOUT = {
    {"Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Bksp"},
    {"Tab", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "Enter"},
    {"?123", "a", "s", "d", "f", "g", "h", "j", "k", "l", ";", "'"},
    {"Shift", "z", "x", "c", "v", "b", "n", "m", ",", ".", "/", "?"},
    {"Ctrl", "-", "_", "=", "+", "Space", "Space", "[", "]", "{", "}", "\\"} 
};

const std::vector<std::vector<std::string>> SYM_LAYOUT = {
    {"Esc", "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "Bksp"},
    {"Tab", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Enter"},
    {"ABC", "`", "~", "-", "_", "=", "+", "[", "{", "]", "}", ":"},
    {"Shift", "'", "\"", ",", "<", ".", ">", "/", "?", "\\", "|", "!"},
    {"Ctrl", "-", "_", "=", "+", "Space", "Space", "[", "]", "{", "}", "\\"} 
};

enum class AppState { TERMINAL, SETTINGS, HELP };

struct Tab {
    int master_fd = -1;
    pid_t pid = -1;
    std::vector<std::string> buffer; 
    int scrollY = 0, scrollX = 0;
    int cursorX = 0, cursorY = 0;
    bool in_ansi = false; 
    std::string ansi_buf;
};

struct TermApp {
    AppState state = AppState::TERMINAL;
    std::vector<Tab> tabs;
    int activeTab = 0;
    int themeIdx = 2, fontSize = 22; 
    bool showKb = true, running = true, shiftActive = false, ctrlActive = false;
    bool isSymMode = false, joyNavigatesKb = false; 
    int kbX = 5, kbY = 2, setSel = 0;
    float joyTimer = 0.f, joyKbTimer = 0.15f; 
};

int drawText(SDL_Renderer* ren, TTF_Font* f, const std::string& s, SDL_Color c, int x, int y) {
    txL(ren, f, s, c, x, y);
    int w, h; TTF_SizeUTF8(f, s.c_str(), &w, &h);
    return x + w;
}

void pty_write(Tab& t, const char* str, size_t len) {
    if(t.master_fd > 0) write(t.master_fd, str, len);
}

void pty_read(Tab& t) {
    if (t.master_fd <= 0) return;
    char buf[512];
    int n = read(t.master_fd, buf, sizeof(buf));
    if (n > 0) {
        if (t.buffer.empty()) t.buffer.push_back("");
        for(int i = 0; i < n; ++i) {
            unsigned char c = buf[i];
            if (t.in_ansi) {
                t.ansi_buf += (char)c;
                if (t.ansi_buf[0] == ']') { if (c == '\x07') { t.in_ansi = false; t.ansi_buf.clear(); } continue; }
                if (isalpha(c)) {
                    t.in_ansi = false;
                    int param = 1;
                    if (t.ansi_buf.length() > 1 && t.ansi_buf[0] == '[') {
                        std::string ns;
                        for (size_t j = 1; j < t.ansi_buf.length(); ++j) { if (isdigit(t.ansi_buf[j])) ns += t.ansi_buf[j]; else if (t.ansi_buf[j] == ';') break; }
                        if (!ns.empty()) param = std::stoi(ns);
                    }
                    if (c == 'K') { if (t.cursorY < (int)t.buffer.size() && t.cursorX < (int)t.buffer[t.cursorY].length()) t.buffer[t.cursorY].erase(t.cursorX); }
                    else if (c == 'D') t.cursorX = std::max(0, t.cursorX - param);
                    else if (c == 'C') t.cursorX += param;
                    else if (c == 'A') t.cursorY = std::max(0, t.cursorY - param);
                    else if (c == 'B') t.cursorY += param;
                    else if (c == 'G' || c == '`') t.cursorX = std::max(0, param - 1);
                    else if (c == 'J') { t.buffer.clear(); t.cursorX = 0; t.cursorY = 0; t.buffer.push_back(""); }
                    t.ansi_buf.clear();
                }
                continue;
            }
            if (c == '\x1b') { t.in_ansi = true; t.ansi_buf = ""; continue; }
            if (c == '\r') { t.cursorX = 0; continue; }
            if (c == '\n') { t.cursorY++; if (t.cursorY >= (int)t.buffer.size()) t.buffer.push_back(""); t.cursorX = 0; continue; }
            if (c == '\b' || c == 127) { t.cursorX = std::max(0, t.cursorX - 1); continue; }
            if (c >= 32 || c == '\t') { 
                if (t.cursorY >= (int)t.buffer.size()) t.buffer.push_back("");
                while ((int)t.buffer[t.cursorY].length() < t.cursorX) t.buffer[t.cursorY] += " ";
                if (t.cursorX < (int)t.buffer[t.cursorY].length()) t.buffer[t.cursorY][t.cursorX] = c;
                else t.buffer[t.cursorY] += c;
                t.cursorX++;
            }
        }
        while (t.buffer.size() > 500) { t.buffer.erase(t.buffer.begin()); if (t.cursorY > 0) t.cursorY--; }
    }
}

void newTab(TermApp& app) {
    Tab t; setenv("TERM", "xterm", 1);
    t.pid = forkpty(&t.master_fd, NULL, NULL, NULL);
    if (t.pid == 0) { execl("/bin/bash", "bash", NULL); exit(1); }
    else if (t.pid > 0) fcntl(t.master_fd, F_SETFL, O_NONBLOCK);
    app.tabs.push_back(t);
    app.activeTab = app.tabs.size() - 1;
}

void killTab(TermApp& app) {
    if (app.tabs.size() <= 1) return;
    Tab& t = app.tabs[app.activeTab];
    if (t.pid > 0) kill(t.pid, SIGKILL);
    if (t.master_fd > 0) close(t.master_fd);
    app.tabs.erase(app.tabs.begin() + app.activeTab);
    if (app.activeTab >= (int)app.tabs.size()) app.activeTab = app.tabs.size() - 1;
}

void handleInputStr(TermApp& app, const std::string& key, Mix_Chunk* snd) {
    Mix_PlayChannel(-1, snd, 0);
    Tab& t = app.tabs[app.activeTab];
    if (key == "?123") { app.isSymMode = true; return; }
    if (key == "ABC") { app.isSymMode = false; return; }
    if (key == "Shift") { app.shiftActive = !app.shiftActive; return; }
    
    std::string s;
    if (key == "Bksp") s = "\x7f";
    else if (key == "Enter") s = "\n";
    else if (key == "Space") s = " ";
    else if (key == "Tab") s = "\t";
    else if (key == "Esc") s = "\x1b";
    else { 
        s = key; 
        if (app.shiftActive && s.length() == 1 && islower(s[0])) s[0] = toupper(s[0]);
        if (app.ctrlActive && s.length() == 1) s[0] = s[0] & 0x1F;
    }
    pty_write(t, s.c_str(), s.length());
}

void handleButtonPress(TermApp& app, int b, Mix_Chunk* sndNav, Mix_Chunk* sndType) {
    if (app.state == AppState::SETTINGS) {
        if(b == BTN_DU) app.setSel = std::max(0, app.setSel-1);
        if(b == BTN_DD) app.setSel = std::min(4, app.setSel+1);
        if(b == BTN_A) {
            if(app.setSel == 0) app.themeIdx = (app.themeIdx + 1) % THEMES.size();
            if(app.setSel == 1) app.fontSize = (app.fontSize >= 28) ? 16 : app.fontSize + 4;
            if(app.setSel == 2) app.state = AppState::HELP;
            if(app.setSel == 3) app.state = AppState::TERMINAL;
            if(app.setSel == 4) app.running = false;
        }
    } else if (app.state == AppState::HELP) {
        if(b == BTN_A || b == BTN_B || b == BTN_STA) app.state = AppState::SETTINGS;
    } else {
        Tab& t = app.tabs[app.activeTab];
        if (b == BTN_STA) app.state = AppState::SETTINGS;
        else if (b == BTN_SEL) app.showKb = !app.showKb;
        else if (b == BTN_L3) app.joyNavigatesKb = !app.joyNavigatesKb;
        else if (b == BTN_L1) app.shiftActive = !app.shiftActive; // Single click toggle
        else if (b == BTN_R1) handleInputStr(app, "Tab", sndType);
        else if (b == BTN_B) handleInputStr(app, "Space", sndType);
        else if (b == BTN_X) handleInputStr(app, "Bksp", sndType);
        else if (b == BTN_Y) handleInputStr(app, "Enter", sndType);
        else if (b == BTN_L2) { if (app.shiftActive) newTab(app); else app.activeTab = (app.activeTab > 0) ? app.activeTab - 1 : app.tabs.size()-1; }
        else if (b == BTN_R2) { if (app.shiftActive) killTab(app); else app.activeTab = (app.activeTab < (int)app.tabs.size()-1) ? app.activeTab + 1 : 0; }
        else if (app.showKb) {
            if(b == BTN_DU) app.kbY = (app.kbY + 4) % 5;
            if(b == BTN_DD) app.kbY = (app.kbY + 1) % 5;
            if(b == BTN_DL) app.kbX = (app.kbX + 11) % 12;
            if(b == BTN_DR) app.kbX = (app.kbX + 1) % 12;
            if(b == BTN_A) { const auto& l = app.isSymMode ? SYM_LAYOUT : KB_LAYOUT; handleInputStr(app, l[app.kbY][app.kbX], sndType); }
        } else {
            if (b == BTN_DL) pty_write(t, "\x1b[D", 3);
            if (b == BTN_DR) pty_write(t, "\x1b[C", 3);
            if (b == BTN_DU) pty_write(t, "\x1b[A", 3);
            if (b == BTN_DD) pty_write(t, "\x1b[B", 3);
        }
    }
}

int main() {
    SDL_Window* win; SDL_Renderer* ren; SDL_Joystick* joy;
    if(!InitArkOS(&win, &ren, &joy)) return -1;
    TermApp app; newTab(app);
    Mix_Chunk *sndNav = mkTone(600, 30, 0.2f, 15.f), *sndType = mkTone(1200, 15, 0.3f, 20.f, true);
    TTF_Font *fKbB = TTF_OpenFont(TERM_FONT_PATH, 34), *fKbS = TTF_OpenFont(TERM_FONT_PATH, 20), *fKbT = TTF_OpenFont(TERM_FONT_PATH, 16), *fMenu = TTF_OpenFont(TERM_FONT_PATH, 32), *fHint = TTF_OpenFont(TERM_FONT_PATH, 14);
    TTF_Font* fTerm = nullptr; int curFS = -1;
    bool btnS[32] = {false}; float btnH[32] = {0.f};
    int joyX = 0, joyY = 0, rsX = 0, rsY = 0; Uint32 last = SDL_GetTicks();

    while(app.running) {
        Uint32 now = SDL_GetTicks(); float dt = (now - last) / 1000.f; last = now;
        if (curFS != app.fontSize) { if (fTerm) TTF_CloseFont(fTerm); fTerm = TTF_OpenFont(TERM_FONT_PATH, app.fontSize); curFS = app.fontSize; }
        pty_read(app.tabs[app.activeTab]);
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) app.running = false;
            if(e.type == SDL_JOYAXISMOTION) {
                if(e.jaxis.axis == 0) joyX = e.jaxis.value; if(e.jaxis.axis == 1) joyY = e.jaxis.value;
                if(e.jaxis.axis == 2) rsX = e.jaxis.value; if(e.jaxis.axis == 3) rsY = e.jaxis.value;
            }
            if(e.type == SDL_JOYBUTTONDOWN) { btnS[e.jbutton.button] = true; btnH[e.jbutton.button] = 0.f; handleButtonPress(app, e.jbutton.button, sndNav, sndType); }
            if(e.type == SDL_JOYBUTTONUP) btnS[e.jbutton.button] = false;
        }

        app.joyTimer += dt;
        if(app.joyTimer > 0.05f) {
            app.joyTimer = 0.f; Tab& t = app.tabs[app.activeTab];
            if (abs(joyX) > 15000 || abs(joyY) > 15000) {
                app.joyKbTimer += 0.05f;
                if (app.joyKbTimer > 0.15f) {
                    if(app.showKb && app.joyNavigatesKb) {
                        if(joyX < -15000) app.kbX = (app.kbX + 11) % 12; if(joyX > 15000) app.kbX = (app.kbX + 1) % 12;
                        if(joyY < -15000) app.kbY = (app.kbY + 4) % 5; if(joyY > 15000) app.kbY = (app.kbY + 1) % 5;
                    } else {
                        if(joyX < -15000) pty_write(t, "\x1b[D", 3); if(joyX > 15000) pty_write(t, "\x1b[C", 3);
                        if(joyY < -15000) pty_write(t, "\x1b[A", 3); if(joyY > 15000) pty_write(t, "\x1b[B", 3);
                    }
                    app.joyKbTimer = 0.f;
                }
            } else app.joyKbTimer = 0.15f;
            
            // Fixed RS Scrolling
            if(abs(rsY) > 15000) { if(rsY < -15000) t.scrollY++; else t.scrollY = std::max(0, t.scrollY - 1); }
            if(abs(rsX) > 15000) { if(rsX > 15000) t.scrollX += 10; else t.scrollX = std::max(0, t.scrollX - 10); }

            for(int b=0; b<32; b++) if(btnS[b]) { btnH[b] += 0.05f; if(btnH[b] > 0.4f) { btnH[b] -= 0.05f; handleButtonPress(app, b, sndNav, sndType); } }
        }

        const Theme& thm = THEMES[app.themeIdx]; fillR(ren, 0, 0, W, H, thm.bg);
        int lineH = app.fontSize + 6; fillR(ren, 0, 0, W, 30, {15, 15, 15, 255});
        int tabW = W / app.tabs.size();
        for(size_t i=0; i<app.tabs.size(); i++) {
            SDL_Color tc = (i == (size_t)app.activeTab) ? thm.fg : SDL_Color{100, 100, 100, 255};
            if(i == (size_t)app.activeTab) fillR(ren, i*tabW, 28, tabW, 2, thm.accent);
            txC(ren, fHint, "Tab " + std::to_string(i+1), tc, i*tabW + tabW/2, 15);
        }

        int termY = 35, termH = app.showKb ? (H - 320 - termY) : (H - termY);
        SDL_Rect clip = {0, termY, W, termH}; SDL_RenderSetClipRect(ren, &clip);
        Tab& t = app.tabs[app.activeTab];
        int maxL = termH / lineH, startL = (t.buffer.size() > maxL) ? std::max(0, (int)t.buffer.size() - maxL - t.scrollY) : 0;
        int ty = termY; int cPx = -1, cPy = -1;

        for(int i = startL; i < (int)t.buffer.size(); i++) {
            if(ty > termY + termH) break;
            std::string l = t.buffer[i]; int px = 10 - t.scrollX;
            size_t pp = l.find("$ "); if (pp == std::string::npos) pp = l.find("# ");
            size_t cp = l.find(":");
            if (pp != std::string::npos && cp != std::string::npos && cp < pp) {
                int startX = px;
                px = drawText(ren, fTerm, "[", thm.primary, px, ty); px = drawText(ren, fTerm, l.substr(0, cp), COLOR_WHITE, px, ty);
                px = drawText(ren, fTerm, "] ", thm.primary, px, ty); px = drawText(ren, fTerm, l.substr(cp+1, pp-cp-1), thm.accent, px, ty);
                px = drawText(ren, fTerm, l.substr(pp, 2), {255, 121, 198, 255}, px, ty);
                if (i == t.cursorY) {
                    int cw = 0; if (t.cursorX <= (int)pp + 1) { TTF_SizeUTF8(fTerm, l.substr(0, t.cursorX).c_str(), &cw, NULL); cPx = startX + cw; }
                    else { TTF_SizeUTF8(fTerm, l.substr(pp+2, t.cursorX - (pp+2)).c_str(), &cw, NULL); cPx = px + cw; }
                    cPy = ty;
                }
                drawText(ren, fTerm, l.substr(pp+2), thm.fg, px, ty);
            } else {
                if (i == t.cursorY) { int cw = 0; TTF_SizeUTF8(fTerm, l.substr(0, t.cursorX).c_str(), &cw, NULL); cPx = px + cw; cPy = ty; }
                txL(ren, fTerm, l, thm.fg, px, ty);
            }
            ty += lineH;
        }
        if(cPx != -1 && (now / 500) % 2 == 0 && t.cursorY >= startL) fillR(ren, cPx, cPy + 2, 2, lineH - 4, thm.fg);
        SDL_RenderSetClipRect(ren, nullptr);

        if(app.showKb) {
            int kbY = H - 320; fillR(ren, 0, kbY, W, 320, {20, 20, 25, 250}); outR(ren, 0, kbY, W, 320, thm.primary, 2);
            int kw = W/12, kh = 280/5; const auto& lay = app.isSymMode ? SYM_LAYOUT : KB_LAYOUT;
            for(int y=0; y<5; y++) for(int x=0; x<12; x++) {
                std::string k = lay[y][x]; if(app.shiftActive && k.size()==1 && islower(k[0])) k[0]=toupper(k[0]);
                if(x==app.kbX && y==app.kbY) fillR(ren, x*kw+2, kbY+10+y*kh, kw-4, kh-4, {98, 114, 164, 255});
                else if ((k=="Shift" && app.shiftActive) || (k=="Ctrl" && app.ctrlActive)) fillR(ren, x*kw+2, kbY+10+y*kh, kw-4, kh-4, {100,100,100,100});
                outR(ren, x*kw+2, kbY+10+y*kh, kw-4, kh-4, {80,80,80,100}, 1);
                TTF_Font* kf = (k=="?123" || k=="ABC") ? fKbT : (k.length()>1 ? fKbS : fKbB);
                txC(ren, kf, k, (x==app.kbX && y==app.kbY)?thm.bg:thm.fg, x*kw+kw/2, kbY+10+y*kh+kh/2);
            }
            fillR(ren, 0, H-30, W, 30, {10,10,10,255});
            std::string hint = "SEL:Hide | START:Menu | L3:JoyMode | L2/R2:Tabs (Sh+L2:New, Sh+R2:Kill) | A:Typ B:Sp X:Bk Y:En";
            txC(ren, fHint, hint, {180,180,200,255}, W/2, H-15);
        }
        if(app.state == AppState::SETTINGS) {
            fillR(ren, 0, 0, W, H, {0,0,0,230}); txC(ren, fMenu, "SETTINGS", thm.fg, W/2, 100);
            drawButton(ren, fTerm, "Theme: " + THEMES[app.themeIdx].name, W/2, 220, 380, 50, app.setSel==0);
            drawButton(ren, fTerm, "Quit", W/2, 500, 380, 50, app.setSel==4);
        }
        SDL_RenderPresent(ren); SDL_Delay(16);
    }
    for(auto& t : app.tabs) { if(t.pid > 0) kill(t.pid, SIGKILL); if(t.master_fd > 0) close(t.master_fd); }
    CleanupArkOS(win, ren, joy); return 0;
}