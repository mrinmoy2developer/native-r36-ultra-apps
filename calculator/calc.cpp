#include "ark_engine.hpp"
#include <vector>
#include <string>
#include <cmath>
#include <sstream>
#include <iomanip>

// ── Controller Mappings ──────────────────────────────────────────────────────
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

#ifndef AXIS_RX
#define AXIS_RX 2
#define AXIS_RY 3
#endif

const char* FONT_PATH = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";

// ── Native Statistical Math Engine ───────────────────────────────────────────
double nCr(int n, int r) {
    if (r < 0 || r > n) return 0;
    if (r == 0 || r == n) return 1;
    double res = 1;
    for (int i = 1; i <= r; ++i) res = res * (n - i + 1) / i;
    return res;
}

double normal_pdf(double x, double mu, double sigma) {
    static const double inv_sqrt_2pi = 0.3989422804014327;
    double a = (x - mu) / sigma;
    return (inv_sqrt_2pi / sigma) * std::exp(-0.5 * a * a);
}

double normal_cdf(double x, double mu, double sigma) {
    return 0.5 * std::erfc(-(x - mu) / (sigma * std::sqrt(2.0)));
}

double exp_pdf(double x, double lambda) { return (x < 0) ? 0.0 : lambda * std::exp(-lambda * x); }
double exp_cdf(double x, double lambda) { return (x < 0) ? 0.0 : 1.0 - std::exp(-lambda * x); }
double binomial_pmf(int k, int n, double p) { return (k < 0 || k > n) ? 0.0 : nCr(n, k) * std::pow(p, k) * std::pow(1.0 - p, n - k); }
double poisson_pmf(int k, double lambda) { return (k < 0) ? 0.0 : std::pow(lambda, k) * std::exp(-lambda) / std::tgamma(k + 1.0); }

// ── Calculator Modes & Layouts ───────────────────────────────────────────────
enum class CalcMode { NORMAL, SCIENTIFIC, PROGRAMMER, STAT, ALGEBRA };

const std::vector<std::vector<std::string>> LAYOUT_NORMAL = {
    {"C", "+/-", "%", "/"},
    {"7", "8", "9", "*"},
    {"4", "5", "6", "-"},
    {"1", "2", "3", "+"},
    {"Mode", "0", ".", "="}
};

const std::vector<std::vector<std::string>> LAYOUT_SCI = {
    {"C", "(", ")", "/", "Shift", "!"},
    {"7", "8", "9", "*", "sin", "sinh"},
    {"4", "5", "6", "-", "cos", "cosh"},
    {"1", "2", "3", "+", "tan", "tanh"},
    {"Mode", "0", ".", "=", "sqrt", "e^x"}
};

const std::vector<std::vector<std::string>> LAYOUT_PROG = {
    {"C", "Hex", "Dec", "Bin", "/"},
    {"7", "8", "9", "A", "*"},
    {"4", "5", "6", "B", "-"},
    {"1", "2", "3", "C", "+"},
    {"Mode", "0", "D", "E", "F"}
};

const std::vector<std::vector<std::string>> LAYOUT_STAT = {
    {"C", "PDF", "CDF", "/", "Shift", "Pois"},
    {"7", "8", "9", "*", "Norm", "Exp"},
    {"4", "5", "6", "-", "Binom", "nCr"},
    {"1", "2", "3", "+", "mu", "sigma"},
    {"Mode", "0", ".", "=", "n", "x"}
};

const std::vector<std::vector<std::string>> LAYOUT_ALG = {
    {"C", "x", "y", "/", "Shift", "Solve"},
    {"7", "8", "9", "*", "a", "b"},
    {"4", "5", "6", "-", "c", "^2"},
    {"1", "2", "3", "+", "(", ")"},
    {"Mode", "0", ".", "=", "==", "sqrt"}
};

// ── App State ────────────────────────────────────────────────────────────────
struct CalcApp {
    bool running = true;
    CalcMode mode = CalcMode::NORMAL;
    bool shiftActive = false; 
    std::string displayStr = "";
    std::vector<std::string> history;
    int kbX = 0, kbY = 0;
    float joyTimer = 0.f;
};

// ── Shift Logic ──────────────────────────────────────────────────────────────
std::string getShiftedKey(const std::string& k, CalcMode mode) {
    if (mode == CalcMode::SCIENTIFIC) {
        if (k == "sin") return "asin";
        if (k == "cos") return "acos";
        if (k == "tan") return "atan";
        if (k == "sinh") return "asinh";
        if (k == "cosh") return "acosh";
        if (k == "tanh") return "atanh";
        if (k == "sqrt") return "cbrt";
        if (k == "e^x") return "ln";
        if (k == "!") return "nPr";
    } else if (mode == CalcMode::STAT) {
        if (k == "Norm") return "invNorm";
        if (k == "Binom") return "Geom";
    }
    return k; 
}

// ── Apple iOS Style Colors ───────────────────────────────────────────────────
SDL_Color getColor(const std::string& key, bool isSelected, bool shiftActive) {
    SDL_Color c;
    if (key == "Shift" && shiftActive) c = {255, 255, 255, 255}; 
    else if (key == "Mode") c = {100, 100, 100, 255}; 
    else if (key == "/" || key == "*" || key == "-" || key == "+" || key == "=") c = {255, 149, 0, 255}; 
    else if (key == "C" || key == "+/-" || key == "%" || key == "(" || key == ")") c = {165, 165, 165, 255}; 
    else c = {51, 51, 51, 255}; 

    if (isSelected) {
        c.r = std::min(255, c.r + 50); c.g = std::min(255, c.g + 50); c.b = std::min(255, c.b + 50);
    }
    return c;
}

SDL_Color getTextColor(const std::string& key, bool shiftActive) {
    if (key == "Shift" && shiftActive) return {0, 0, 0, 255}; 
    if (key == "C" || key == "+/-" || key == "%" || key == "(" || key == ")") return {0, 0, 0, 255}; 
    return {255, 255, 255, 255}; 
}

// ── Basic Evaluator ──────────────────────────────────────────────────────────
std::string evaluateMath(std::string expr) {
    try {
        size_t opPos = expr.find_first_of("+-*/^");
        if (opPos == std::string::npos || opPos == 0) return expr; 
        
        double left = std::stod(expr.substr(0, opPos));
        double right = std::stod(expr.substr(opPos + 1));
        char op = expr[opPos];
        double res = 0;

        if (op == '+') res = left + right;
        else if (op == '-') res = left - right;
        else if (op == '*') res = left * right;
        else if (op == '/') { if (right == 0) return "Error"; res = left / right; }
        else if (op == '^') res = pow(left, right);

        std::ostringstream out;
        out << std::setprecision(8) << res;
        return out.str();
    } catch (...) {
        return "Error";
    }
}

// ── Input Handling ───────────────────────────────────────────────────────────
void handleKey(CalcApp& app, const std::string& key) {
    if (key == "C") {
        app.displayStr = "";
    } else if (key == "Mode") {
        int m = (int)app.mode + 1;
        if (m > (int)CalcMode::ALGEBRA) m = 0;
        app.mode = (CalcMode)m;
        app.kbX = 0; app.kbY = 0; 
        app.shiftActive = false;
    } else if (key == "Shift") {
        app.shiftActive = !app.shiftActive;
    } else if (key == "=") {
        if (!app.displayStr.empty()) {
            std::string result = evaluateMath(app.displayStr); // Basic eval fallback
            app.history.push_back(app.displayStr + " = " + result);
            app.displayStr = result;
            if (app.history.size() > 5) app.history.erase(app.history.begin());
        }
    } else if (key == "Bksp") {
        if (!app.displayStr.empty()) app.displayStr.pop_back();
    } else if (key == "+/-") {
        if (!app.displayStr.empty() && app.displayStr[0] != '-') app.displayStr = "-" + app.displayStr;
        else if (!app.displayStr.empty() && app.displayStr[0] == '-') app.displayStr.erase(0, 1);
    } else if (key == "Norm" || key == "Exp" || key == "Binom" || key == "Pois" || key == "sin" || key == "cos" || key == "tan" || key.find("sinh") != std::string::npos) {
        app.displayStr += key + "("; // Auto-append parenthesis for functions
    } else {
        app.displayStr += key;
    }
}

void txRight(SDL_Renderer* ren, TTF_Font* f, const std::string& s, SDL_Color c, int rightX, int y) {
    int w, h;
    TTF_SizeUTF8(f, s.c_str(), &w, &h);
    txL(ren, f, s, c, rightX - w, y);
}

// ── Main Loop ────────────────────────────────────────────────────────────────
int main() {
    SDL_Window* win; SDL_Renderer* ren; SDL_Joystick* joy;
    if(!InitArkOS(&win, &ren, &joy)) return -1;

    CalcApp app;
    Mix_Chunk *sndNav = mkTone(600, 30, 0.2f, 15.f), *sndType = mkTone(1200, 15, 0.3f, 20.f, true);
    
    TTF_Font *fDisplay = TTF_OpenFont(FONT_PATH, 56);
    TTF_Font *fHist    = TTF_OpenFont(FONT_PATH, 24);
    TTF_Font *fBtnB    = TTF_OpenFont(FONT_PATH, 36); 
    TTF_Font *fBtnM    = TTF_OpenFont(FONT_PATH, 28); 
    TTF_Font *fBtnS    = TTF_OpenFont(FONT_PATH, 20); 

    bool btnS[32] = {false}; 
    int joyX = 0, joyY = 0; Uint32 last = SDL_GetTicks();

    while(app.running) {
        Uint32 now = SDL_GetTicks(); float dt = (now - last) / 1000.f; last = now;
        
        const std::vector<std::vector<std::string>>* activeLayoutPtr = &LAYOUT_NORMAL;
        if (app.mode == CalcMode::SCIENTIFIC) activeLayoutPtr = &LAYOUT_SCI;
        else if (app.mode == CalcMode::PROGRAMMER) activeLayoutPtr = &LAYOUT_PROG;
        else if (app.mode == CalcMode::STAT) activeLayoutPtr = &LAYOUT_STAT;
        else if (app.mode == CalcMode::ALGEBRA) activeLayoutPtr = &LAYOUT_ALG;
        const auto& layout = *activeLayoutPtr;

        int cols = layout[0].size();

        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) app.running = false;
            if(e.type == SDL_JOYAXISMOTION) {
                if(e.jaxis.axis == 0) joyX = e.jaxis.value; 
                if(e.jaxis.axis == 1) joyY = e.jaxis.value;
            }
            if(e.type == SDL_JOYBUTTONDOWN) { 
                btnS[e.jbutton.button] = true; 
                if (e.jbutton.button == BTN_STA) app.running = false; 
                if (e.jbutton.button == BTN_X) handleKey(app, "Bksp"); 
            }
            if(e.type == SDL_JOYBUTTONUP) {
                btnS[e.jbutton.button] = false;
                if (e.jbutton.button == BTN_A) {
                    Mix_PlayChannel(-1, sndType, 0);
                    std::string key = layout[app.kbY][app.kbX];
                    if (app.shiftActive && key != "Shift") key = getShiftedKey(key, app.mode);
                    handleKey(app, key);
                }
                if (e.jbutton.button == BTN_DU) { app.kbY = std::max(0, app.kbY - 1); Mix_PlayChannel(-1, sndNav, 0); }
                if (e.jbutton.button == BTN_DD) { app.kbY = std::min(4, app.kbY + 1); Mix_PlayChannel(-1, sndNav, 0); }
                if (e.jbutton.button == BTN_DL) { app.kbX = std::max(0, app.kbX - 1); Mix_PlayChannel(-1, sndNav, 0); }
                if (e.jbutton.button == BTN_DR) { app.kbX = std::min(cols - 1, app.kbX + 1); Mix_PlayChannel(-1, sndNav, 0); }
            }
        }

        app.joyTimer += dt;
        if(app.joyTimer > 0.15f) {
            if (joyX < -15000) { app.kbX = std::max(0, app.kbX - 1); Mix_PlayChannel(-1, sndNav, 0); app.joyTimer = 0.f; }
            if (joyX > 15000)  { app.kbX = std::min(cols - 1, app.kbX + 1); Mix_PlayChannel(-1, sndNav, 0); app.joyTimer = 0.f; }
            if (joyY < -15000) { app.kbY = std::max(0, app.kbY - 1); Mix_PlayChannel(-1, sndNav, 0); app.joyTimer = 0.f; }
            if (joyY > 15000)  { app.kbY = std::min(4, app.kbY + 1); Mix_PlayChannel(-1, sndNav, 0); app.joyTimer = 0.f; }
        }

        fillR(ren, 0, 0, W, H, {0, 0, 0, 255});

        // ── Render Top Header (Mode) ──
        std::string modeStr = "Standard";
        if (app.mode == CalcMode::SCIENTIFIC) modeStr = "Scientific";
        else if (app.mode == CalcMode::PROGRAMMER) modeStr = "Programmer";
        else if (app.mode == CalcMode::STAT) modeStr = "Statistical";
        else if (app.mode == CalcMode::ALGEBRA) modeStr = "Algebra CAS";
        txL(ren, fBtnS, modeStr, {180, 180, 180, 255}, 15, 15);

        // ── Render Display Area ──
        int displayAreaH = H * 0.35; 
        int hy = 20;
        for (const auto& hLine : app.history) {
            txRight(ren, fHist, hLine, {120, 120, 120, 255}, W - 20, hy);
            hy += 30;
        }

        std::string disp = app.displayStr.empty() ? "0" : app.displayStr;
        txRight(ren, fDisplay, disp, {255, 255, 255, 255}, W - 20, displayAreaH - 70);

        // ── Render Button Grid ──
        int rows = 5;
        int gridStartY = displayAreaH;
        int gridH = H - displayAreaH;
        int pad = 8; 
        int btnW = (W - (pad * (cols + 1))) / cols;
        int btnH = (gridH - (pad * (rows + 1))) / rows;

        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < cols; x++) {
                std::string key = layout[y][x];
                if (app.shiftActive && key != "Shift") key = getShiftedKey(key, app.mode);

                bool isSelected = (app.kbX == x && app.kbY == y);
                int bx = pad + x * (btnW + pad);
                int by = gridStartY + pad + y * (btnH + pad);

                SDL_Color btnCol = getColor(key, isSelected, app.shiftActive);
                fillR(ren, bx, by, btnW, btnH, btnCol);
                
                if (isSelected) outR(ren, bx - 2, by - 2, btnW + 4, btnH + 4, {255, 255, 255, 200}, 3);

                TTF_Font* kFont;
                if (key.length() >= 5) kFont = fBtnS; 
                else if (key.length() >= 2 && key != "+/-" && key != "C") kFont = fBtnM; 
                else kFont = fBtnB; 

                SDL_Color txtCol = getTextColor(key, app.shiftActive);
                txC(ren, kFont, key, txtCol, bx + btnW / 2, by + btnH / 2);
            }
        }

        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }
    
    TTF_CloseFont(fDisplay); TTF_CloseFont(fHist); TTF_CloseFont(fBtnB); TTF_CloseFont(fBtnM); TTF_CloseFont(fBtnS);
    CleanupArkOS(win, ren, joy); 
    return 0;
}