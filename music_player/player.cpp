#include "ark_engine.hpp"
#include <filesystem>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
// HTTP via curl CLI — no libcurl needed

namespace fs = std::filesystem;

// ── Spotify-inspired Palette ─────────────────────────────────────────────────
const SDL_Color C_BG      = { 18,  18,  18, 255};   // #121212
const SDL_Color C_CARD    = { 24,  24,  24, 255};   // #181818
const SDL_Color C_CARD2   = { 40,  40,  40, 255};   // #282828
const SDL_Color C_CARD3   = { 55,  55,  55, 255};   // #373737
const SDL_Color C_GREEN   = { 29, 185,  84, 255};   // #1DB954 Spotify green
const SDL_Color C_GREEN2  = { 22, 160,  73, 255};
const SDL_Color C_WHITE   = {255, 255, 255, 255};
const SDL_Color C_GRAY    = {179, 179, 179, 255};   // #B3B3B3
const SDL_Color C_DGRAY   = {100, 100, 100, 255};
const SDL_Color C_XDGRAY  = { 50,  50,  50, 255};
const SDL_Color C_RED     = {220,  60,  60, 255};
const SDL_Color C_BLACK   = {  0,   0,   0, 255};

// ── App States ───────────────────────────────────────────────────────────────
enum class AppState { MAIN_MENU, LOCAL_BROWSER, NOW_PLAYING,
                      SPOTIFY_SEARCH, SPOTIFY_RESULTS, SETTINGS, HELP };

// ── Data Types ───────────────────────────────────────────────────────────────
struct Track {
    std::string title  = "Unknown Track";
    std::string artist = "Unknown Artist";
    std::string album  = "";
    std::string path   = "";      // local file path
    std::string spotId = "";      // Spotify track ID
    int  durationSec   = 0;
    bool isLocal       = true;
};

struct FileEntry { std::string name, fullPath; bool isDir, isAudio; };

// ── Settings config (persisted to ~/.arkmusic.cfg) ───────────────────────────
struct Config {
    std::string musicFolder    = "/roms/Music";
    std::string spotClientId   = "647869e4a3d84886b937abac8d0a3111";
    std::string spotSecret     = "0d50a09179b2499db978bf24b8473a9d";
    int  volume                = 100;   // 0–128
    bool shuffle               = 1;
    bool repeat                = false;
};

void saveConfig(const Config& cfg) {
    std::ofstream f(std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.arkmusic.cfg");
    if (!f) return;
    f << "music_folder="  << cfg.musicFolder  << "\n"
      << "spotify_id="    << cfg.spotClientId << "\n"
      << "spotify_secret="<< cfg.spotSecret   << "\n"
      << "volume="        << cfg.volume       << "\n"
      << "shuffle="       << cfg.shuffle      << "\n"
      << "repeat="        << cfg.repeat       << "\n";
}

void loadConfig(Config& cfg) {
    std::ifstream f(std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.arkmusic.cfg");
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "music_folder")   cfg.musicFolder   = v;
        if (k == "spotify_id")     cfg.spotClientId  = v;
        if (k == "spotify_secret") cfg.spotSecret    = v;
        if (k == "volume")         cfg.volume        = std::stoi(v);
        if (k == "shuffle")        cfg.shuffle       = v == "1";
        if (k == "repeat")         cfg.repeat        = v == "1";
    }
}

// ── Music Player State ───────────────────────────────────────────────────────
struct MusicPlayer {
    AppState state = AppState::MAIN_MENU;
    Config   cfg;

    // Active music handle (kept alive while playing)
    Mix_Music* currentMusic = nullptr;

    // Playback
    Track currentTrack;
    bool  isPlaying    = false;
    float playTimer    = 0.f;
    float trackDuration= 0.f;
    std::vector<Track> playlist;
    int   playlistIdx  = -1;

    // Local browser
    std::string           currentDir;
    std::vector<FileEntry>dirEntries;
    int browserSel = 0, browserScroll = 0;

    // Now playing controls  0=prev 1=play/pause 2=next
    int npFocus = 1;

    // Spotify
    std::string         spotToken      = "";
    bool                spotTokenValid = false;
    std::string         searchQuery    = "";
    std::vector<Track>  searchResults;
    int  resultSel = 0, resultScroll = 0;
    bool searching = false;
    std::string searchMsg = "";

    // Virtual keyboard  (4 rows × 10 cols)
    int kbRow = 0, kbCol = 0;

    // Menu / settings
    int menuSel = 0, settingsSel = 0;

    // Visualizer
    float wavePhase   = 0.f;
    float barH[16]    = {};
};

// ── Helpers: filesystem ──────────────────────────────────────────────────────
bool isAudioFile(const std::string& nm) {
    const char* EXT[] = {".mp3",".ogg",".wav",".flac",".opus",".m4a",".aac",nullptr};
    std::string lo = nm;
    std::transform(lo.begin(), lo.end(), lo.begin(), ::tolower);
    for (int i = 0; EXT[i]; i++) {
        size_t el = strlen(EXT[i]);
        if (lo.size() > el && lo.substr(lo.size() - el) == EXT[i]) return true;
    }
    return false;
}

void loadDir(MusicPlayer& mp) {
    mp.dirEntries.clear(); mp.browserSel = 0; mp.browserScroll = 0;
    try {
        if (mp.currentDir != "/")
            mp.dirEntries.push_back({"..", fs::path(mp.currentDir).parent_path().string(), true, false});
        for (auto& e : fs::directory_iterator(mp.currentDir)) {
            FileEntry fe;
            fe.name     = e.path().filename().string();
            fe.fullPath = e.path().string();
            fe.isDir    = e.is_directory();
            fe.isAudio  = !fe.isDir && isAudioFile(fe.name);
            if (fe.isDir || fe.isAudio) mp.dirEntries.push_back(fe);
        }
        std::sort(mp.dirEntries.begin(), mp.dirEntries.end(), [](const FileEntry& a, const FileEntry& b){
            if (a.name == "..") return true;
            if (b.name == "..") return false;
            if (a.isDir != b.isDir) return a.isDir > b.isDir;
            return a.name < b.name;
        });
    } catch (...) {}
}

// ── Helpers: HTTP / JSON ─────────────────────────────────────────────────────
// Shell-escape a string for single-quoted use in a shell command
static std::string shEsc(const std::string& s) {
    std::string out; out.reserve(s.size() + 2);
    out += '\'';
    for (char c : s) { if (c == '\'') out += "'\\''"; else out += c; }
    out += '\'';
    return out;
}

static std::string runCmd(const std::string& cmd) {
    FILE* f = popen(cmd.c_str(), "r"); if (!f) return "";
    std::string res; char buf[4096];
    while (fgets(buf, sizeof(buf), f)) res += buf;
    pclose(f);
    return res;
}

std::string httpGet(const std::string& url, const std::string& auth = "") {
    std::string cmd = "curl -sk --max-time 8";
    if (!auth.empty()) cmd += " -H " + shEsc(auth);
    cmd += " " + shEsc(url);
    return runCmd(cmd);
}

std::string httpPost(const std::string& url, const std::string& body, const std::string& auth = "") {
    std::string cmd = "curl -sk --max-time 8 -X POST";
    if (!auth.empty()) cmd += " -H " + shEsc(auth);
    cmd += " -H 'Content-Type: application/x-www-form-urlencoded'";
    cmd += " -d " + shEsc(body);
    cmd += " " + shEsc(url);
    return runCmd(cmd);
}

// Extract first string value for a JSON key
std::string jstr(const std::string& json, const std::string& key, size_t from = 0) {
    std::string needle = "\"" + key + "\":\"";
    size_t p = json.find(needle, from);
    if (p == std::string::npos) { needle = "\"" + key + "\": \""; p = json.find(needle, from); }
    if (p == std::string::npos) return "";
    p += needle.size();
    std::string out;
    while (p < json.size() && json[p] != '"') {
        if (json[p] == '\\') p++; // skip escape
        if (p < json.size()) out += json[p++];
    }
    return out;
}

// Extract first integer value for a JSON key
int jint(const std::string& json, const std::string& key, size_t from = 0) {
    std::string needle = "\"" + key + "\":";
    size_t p = json.find(needle, from);
    if (p == std::string::npos) return 0;
    p += needle.size();
    while (p < json.size() && json[p] == ' ') p++;
    int v = 0; bool neg = (json[p] == '-');
    if (neg) p++;
    while (p < json.size() && isdigit(json[p])) v = v*10 + (json[p++] - '0');
    return neg ? -v : v;
}

// Extract all top-level objects from a JSON array at key
std::vector<std::string> jarr(const std::string& json, const std::string& key, size_t from = 0) {
    std::vector<std::string> out;
    std::string needle = "\"" + key + "\":[";
    size_t p = json.find(needle, from);
    if (p == std::string::npos) return out;
    p += needle.size();
    while (p < json.size()) {
        while (p < json.size() && (json[p]==' '||json[p]=='\n'||json[p]=='\r'||json[p]==','||json[p]=='\t')) p++;
        if (p >= json.size() || json[p] == ']') break;
        if (json[p] != '{' && json[p] != '[') { p++; continue; }
        size_t st = p; int depth = 0; bool inStr = false;
        while (p < json.size()) {
            char ch = json[p];
            if (inStr) { if (ch == '\\') p++; else if (ch == '"') inStr = false; }
            else {
                if (ch == '"') inStr = true;
                else if (ch=='{'||ch=='[') depth++;
                else if (ch=='}'||ch==']') { if (--depth == 0) { p++; break; } }
            }
            p++;
        }
        out.push_back(json.substr(st, p - st));
    }
    return out;
}

// ── Base64 (for Spotify OAuth) ───────────────────────────────────────────────
std::string b64(const std::string& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out; int v = 0, vb = -6;
    for (unsigned char c : in) { v = (v<<8)+c; vb += 8; while(vb>=0){out+=T[(v>>vb)&63];vb-=6;} }
    if (vb > -6) out += T[((v<<8)>>(vb+8))&63];
    while (out.size()%4) out += '=';
    return out;
}

// ── Spotify API ───────────────────────────────────────────────────────────────
bool spotGetToken(MusicPlayer& mp) {
    if (mp.cfg.spotClientId.empty() || mp.cfg.spotSecret.empty()) return false;
    std::string auth = "Authorization: Basic " + b64(mp.cfg.spotClientId + ":" + mp.cfg.spotSecret);
    std::string res  = httpPost("https://accounts.spotify.com/api/token", "grant_type=client_credentials", auth);
    std::string tok  = jstr(res, "access_token");
    if (!tok.empty()) { mp.spotToken = tok; mp.spotTokenValid = true; return true; }
    return false;
}

std::vector<Track> spotSearch(MusicPlayer& mp, const std::string& q) {
    std::vector<Track> out;
    if (!mp.spotTokenValid && !spotGetToken(mp)) {
        mp.searchMsg = "Spotify: set credentials in Settings"; return out;
    }
    // Percent-encode the query
    std::string encoded;
    for (unsigned char c : q) {
        if (isalnum(c) || c=='-'||c=='_'||c=='.'||c=='~') encoded += c;
        else { char buf[4]; snprintf(buf, sizeof(buf), "%%%02X", c); encoded += buf; }
    }

    std::string url = "https://api.spotify.com/v1/search?q=" + encoded + "&type=track&limit=20";
    std::string res = httpGet(url, "Authorization: Bearer " + mp.spotToken);
    if (res.empty()) { mp.searchMsg = "Network error"; return out; }

    // Navigate to tracks.items
    size_t tracksPos = res.find("\"tracks\"");
    if (tracksPos == std::string::npos) { mp.searchMsg = "No results"; return out; }
    auto items = jarr(res, "items", tracksPos);
    for (auto& item : items) {
        Track t; t.isLocal = false;
        t.title      = jstr(item, "name");
        t.spotId     = jstr(item, "id");
        t.durationSec= jint(item, "duration_ms") / 1000;
        auto artists = jarr(item, "artists");
        t.artist     = artists.empty() ? "Unknown" : jstr(artists[0], "name");
        size_t albPos = item.find("\"album\"");
        if (albPos != std::string::npos) t.album = jstr(item, "name", albPos + 8);
        if (!t.title.empty()) out.push_back(t);
        if (out.size() >= 15) break;
    }
    mp.searchMsg = out.empty() ? "No tracks found" : "";
    return out;
}

// ── Playback helpers ─────────────────────────────────────────────────────────
// Formats that SDL_mixer's built-in decoder handles natively (no transcoding needed)
static bool needsTranscode(const std::string& p) {
    std::string lo = p;
    std::transform(lo.begin(), lo.end(), lo.begin(), ::tolower);
    // OGG and WAV are always safe; everything else goes through ffmpeg
    auto ends = [&](const char* s){ size_t el=strlen(s); return lo.size()>el && lo.substr(lo.size()-el)==s; };
    return !(ends(".ogg") || ends(".wav"));
}

// Get duration in seconds via ffprobe (returns 0 on failure)
static float probeDuration(const std::string& path) {
    std::string cmd = "ffprobe -v quiet -show_entries format=duration "
                      "-of default=noprint_wrappers=1:nokey=1 " + shEsc(path) + " 2>/dev/null";
    std::string out = runCmd(cmd);
    try { return out.empty() ? 0.f : std::stof(out); } catch (...) { return 0.f; }
}

static const char* TMP_WAV = "/tmp/arkmusic_play.wav";

void playFile(MusicPlayer& mp, const std::string& path, const std::string& displayName) {
    if (mp.currentMusic) { Mix_HaltMusic(); Mix_FreeMusic(mp.currentMusic); mp.currentMusic = nullptr; }

    // Probe duration before any transcoding (fast, metadata-only)
    float dur = probeDuration(path);

    std::string loadPath = path;
    if (needsTranscode(path)) {
        // SDL_mixer's MP3 decoder mis-handles ID3v2 tags and many encodings.
        // ffmpeg strips all that and writes a clean signed-16-bit stereo WAV.
        std::string cmd = "ffmpeg -y -loglevel quiet -i " + shEsc(path) +
                          " -vn -acodec pcm_s16le -ar 44100 -ac 2 " + std::string(TMP_WAV);
        int rc = system(cmd.c_str());
        if (rc == 0) loadPath = TMP_WAV;
        // If ffmpeg fails, fall through and try loading the original anyway
    }

    mp.currentMusic = Mix_LoadMUS(loadPath.c_str());
    if (!mp.currentMusic) return;

    Mix_PlayMusic(mp.currentMusic, mp.cfg.repeat ? -1 : 1);
    Mix_VolumeMusic(mp.cfg.volume);
    mp.isPlaying     = true;
    mp.playTimer     = 0.f;
    mp.trackDuration = dur;
    mp.currentTrack  = {};
    mp.currentTrack.path   = path;
    mp.currentTrack.artist = "Local File";
    std::string nm = displayName;
    auto dot = nm.rfind('.'); if (dot != std::string::npos) nm = nm.substr(0, dot);
    mp.currentTrack.title = nm;
}

// ── Draw Primitives ───────────────────────────────────────────────────────────
void gradientRect(SDL_Renderer* ren, int x, int y, int w, int h,
                  SDL_Color top, SDL_Color bot) {
    for (int i = 0; i < h; i++) {
        float t = (float)i / h;
        SDL_SetRenderDrawColor(ren,
            (Uint8)(top.r + t*(bot.r-top.r)),
            (Uint8)(top.g + t*(bot.g-top.g)),
            (Uint8)(top.b + t*(bot.b-top.b)), 255);
        SDL_RenderDrawLine(ren, x, y+i, x+w, y+i);
    }
}

void drawAlbumArt(SDL_Renderer* ren, int x, int y, int sz, float phase) {
    // Animated gradient square
    SDL_Color top = {(Uint8)(30 + 20*sinf(phase)),       (Uint8)(10 + 15*cosf(phase*0.7f)), 80, 255};
    SDL_Color bot = {(Uint8)(80 + 30*cosf(phase*0.5f)),  (Uint8)(30 + 20*sinf(phase*1.3f)), 40, 255};
    gradientRect(ren, x, y, sz, sz, top, bot);
    outR(ren, x, y, sz, sz, C_CARD3, 2);
    // music note icon (centred)
    int cx = x+sz/2, cy = y+sz/2;
    fillR(ren, cx-14, cy-16, 7, 28, {255,255,255,180});
    fillR(ren, cx+6,  cy-22, 7, 28, {255,255,255,180});
    fillR(ren, cx-14, cy-18, 34, 7, {255,255,255,180});
    fillCircle(ren, cx-14, cy+12, 9,  {255,255,255,180});
    fillCircle(ren, cx+6,  cy+6,  9,  {255,255,255,180});
}

void drawWaveViz(SDL_Renderer* ren, int x, int y, int w, int h,
                 float* bars, int n, bool playing, float phase) {
    int bw = w / n;
    for (int i = 0; i < n; i++) {
        float target = playing ? (0.15f + 0.85f * fabsf(sinf(phase*2.3f + i*0.65f + cosf(phase*0.8f+i)))) : 0.06f;
        bars[i] += (target - bars[i]) * (playing ? 0.18f : 0.05f);
        int bh = std::max(4, (int)(bars[i] * h));
        int bx = x + i * bw;
        int by = y + h/2 - bh/2;
        Uint8 green = (Uint8)(100 + 85 * bars[i]);
        fillR(ren, bx+2, by, bw-4, bh, {29, green, 84, 220});
        // Reflection below mid
        fillR(ren, bx+2, y+h/2, bw-4, bh/3, {29, green, 84, 60});
    }
}

void drawProgressBar(SDL_Renderer* ren, int x, int y, int w, float pct, bool focused) {
    fillR(ren, x, y, w, 4, C_XDGRAY);
    int filled = (int)(pct * w);
    if (filled > 0) fillR(ren, x, y, filled, 4, focused ? C_GREEN : C_DGRAY);
    if (focused) fillCircle(ren, x + filled, y+2, 8, C_WHITE);
}

// Mini bottom player bar
void drawMiniPlayer(SDL_Renderer* ren, TTF_Font* fMed, TTF_Font* fSml, const MusicPlayer& mp) {
    if (mp.currentTrack.title.empty()) return;
    const int MH = 62, Y = H - MH;
    fillR(ren, 0, Y, W, MH, {28, 28, 30, 255});
    SDL_SetRenderDrawColor(ren, 60, 60, 60, 255);
    SDL_RenderDrawLine(ren, 0, Y, W, Y);

    // Micro album art
    gradientRect(ren, 8, Y+8, 46, 46, {60,20,100,255}, {20,80,60,255});
    fillCircle(ren, 31, Y+31, 8, {255,255,255,180});
    fillCircle(ren, 31, Y+31, 4, {28,28,30,255});

    // Info
    std::string title = mp.currentTrack.title;
    if (title.size() > 24) title = title.substr(0,21) + "...";
    txL(ren, fMed, title, C_WHITE, 62, Y+8);
    txL(ren, fSml, mp.currentTrack.artist, C_GRAY, 62, Y+34);

    // Play/Pause glyph
    if (mp.isPlaying) {
        fillR(ren, W-74, Y+21, 7, 20, C_WHITE);
        fillR(ren, W-60, Y+21, 7, 20, C_WHITE);
    } else {
        for (int i=0; i<18; i++) fillR(ren, W-76+i, Y+13+i/2, 1, 22-i, C_WHITE);
    }

    // Thin progress at very bottom
    if (mp.trackDuration > 0) {
        float p = mp.playTimer / mp.trackDuration;
        fillR(ren, 0, Y+MH-3, W, 3, C_XDGRAY);
        fillR(ren, 0, Y+MH-3, (int)(p*W), 3, C_GREEN);
    }
}

// ── SCREEN: Main Menu ─────────────────────────────────────────────────────────
void drawMainMenu(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml,
                  const MusicPlayer& mp) {
    // Header gradient
    gradientRect(ren, 0, 0, W, 130, {15,40,20,255}, C_BG);
    // Spotify-green logo disc
    fillCircle(ren, 68, 65, 46, C_GREEN2);
    fillCircle(ren, 68, 65, 42, C_GREEN);
    // Note icon inside
    fillR(ren, 56, 47, 6, 26, C_BLACK); fillR(ren, 71, 41, 6, 26, C_BLACK);
    fillR(ren, 56, 45, 27, 6, C_BLACK);
    fillCircle(ren, 56, 73, 8, C_BLACK); fillCircle(ren, 71, 67, 8, C_BLACK);
    // App name
    txL(ren, fLrg, "ARKMUSIC", C_WHITE, 126, 28);
    txL(ren, fSml, "Music for ArkOS", C_GRAY, 128, 78);
    SDL_SetRenderDrawColor(ren, 60, 60, 60, 255);
    SDL_RenderDrawLine(ren, 0, 129, W, 129);

    struct { const char* icon; const char* label; const char* sub; SDL_Color icBg; } items[5] = {
        {"LIB", "Local Library",    "Browse & play files from disk",   {70,130,180,255}},
        {" SP", "Spotify Search",   "Search Spotify catalogue",         C_GREEN2          },
        {"SET", "Settings",         "Configure player & credentials",  {120,80,160,255}  },
        {"[?]", "Help",             "Controls reference",              {180,120,30,255}  },
        {"[X]", "Quit",             "",                                {160, 50,50,255}  },
    };

    for (int i = 0; i < 5; i++) {
        bool sel = (mp.menuSel == i);
        int y = 142 + i * 98;
        SDL_Color bg  = sel ? C_CARD3 : C_CARD;
        fillR(ren, 20, y, W-40, 86, bg);
        outR(ren, 20, y, W-40, 86, sel ? C_GREEN : C_XDGRAY, sel ? 2 : 1);
        if (sel) fillR(ren, 20, y, 5, 86, C_GREEN);  // green accent strip

        fillCircle(ren, 72, y+43, 26, items[i].icBg);
        txC(ren, fSml, items[i].icon, C_WHITE, 72, y+43);
        txL(ren, fMed, items[i].label, sel ? C_WHITE : C_GRAY, 110, y+14);
        if (items[i].sub[0]) txL(ren, fSml, items[i].sub, C_DGRAY, 112, y+46);
    }
    txC(ren, fSml, "D-PAD: Navigate  A: Select", C_DGRAY, W/2, H-14);
}

// ── SCREEN: Local Browser ─────────────────────────────────────────────────────
void drawLocalBrowser(SDL_Renderer* ren, TTF_Font* fMed, TTF_Font* fSml,
                      const MusicPlayer& mp) {
    // Header
    fillR(ren, 0, 0, W, 58, C_CARD);
    SDL_SetRenderDrawColor(ren, 50, 50, 50, 255);
    SDL_RenderDrawLine(ren, 0, 57, W, 57);
    txL(ren, fMed, "  Local Library", C_WHITE, 0, 16);
    std::string dir = mp.currentDir;
    if (dir.size() > 38) dir = ".." + dir.substr(dir.size()-36);
    txL(ren, fSml, "  " + dir, C_GRAY, 0, 40);

    const int VIS = 9, IH = 60, SY = 63;
    for (int i = 0; i < VIS && i+mp.browserScroll < (int)mp.dirEntries.size(); i++) {
        const auto& fe = mp.dirEntries[i + mp.browserScroll];
        int y = SY + i * IH;
        bool sel = ((i+mp.browserScroll) == mp.browserSel);
        fillR(ren, 0, y, W, IH-2, sel ? C_CARD3 : (i%2==0 ? C_CARD : C_BG));
        if (sel) fillR(ren, 0, y, 4, IH-2, C_GREEN);

        // Icon
        SDL_Color icCol = fe.isDir ? SDL_Color{80,160,240,255} : C_GREEN;
        fillCircle(ren, 30, y+IH/2, 18, icCol);
        txC(ren, fSml, fe.isDir ? "/" : "N", C_BLACK, 30, y+IH/2-1);

        std::string nm = fe.name;
        if (nm.size() > 30) nm = nm.substr(0,27) + "...";
        txL(ren, fMed, nm, sel ? C_WHITE : C_WHITE, 56, y+7);
        txL(ren, fSml, fe.isDir ? "Folder" : "Audio file", fe.isDir ? SDL_Color{80,160,240,255} : C_DGRAY, 56, y+34);

        if (mp.isPlaying && !fe.isDir && fe.fullPath == mp.currentTrack.path) {
            txL(ren, fSml, ">> PLAYING", C_GREEN, W-116, y+22);
        }
    }
    // Scrollbar
    int total = (int)mp.dirEntries.size();
    if (total > VIS) {
        int sbH = H-120-SY, thH = sbH*VIS/total;
        int thY = SY + sbH*mp.browserScroll/total;
        fillR(ren, W-5, SY, 5, sbH, C_XDGRAY);
        fillR(ren, W-5, thY, 5, thH, C_DGRAY);
    }
    drawMiniPlayer(ren, fMed, fSml, mp);
    txC(ren, fSml, "A: Open/Play  B: Up  START: Now Playing  SELECT: Menu", C_DGRAY, W/2, H-66);
}

// ── SCREEN: Now Playing ───────────────────────────────────────────────────────
void drawNowPlaying(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml,
                    MusicPlayer& mp) {
    // Tinted full background
    fillR(ren, 0, 0, W, H, {12, 12, 14, 255});
    gradientRect(ren, 0, 0, W, H/2, {20,14,30,255}, {12,12,14,255});

    // Album art
    const int ART = 200, AX = (W-ART)/2, AY = 24;
    drawAlbumArt(ren, AX, AY, ART, mp.wavePhase);

    // Track info
    int IY = AY + ART + 18;
    std::string title = mp.currentTrack.title;
    if (title.size() > 26) title = title.substr(0,23) + "...";
    txC(ren, fLrg, title.empty() ? "No Track" : title, C_WHITE, W/2, IY);
    txC(ren, fMed, mp.currentTrack.artist, C_GRAY, W/2, IY+44);
    if (!mp.currentTrack.album.empty())
        txC(ren, fSml, mp.currentTrack.album, C_DGRAY, W/2, IY+70);

    // Waveform
    drawWaveViz(ren, 30, IY+90, W-60, 38, mp.barH, 16, mp.isPlaying, mp.wavePhase);

    // Progress bar + times
    int PBY = IY+142;
    float pct = (mp.trackDuration > 0) ? mp.playTimer / mp.trackDuration : 0.f;
    drawProgressBar(ren, 30, PBY, W-60, pct, true);
    char tElap[10], tTot[10];
    int es=(int)mp.playTimer, ts=(int)mp.trackDuration;
    sprintf(tElap, "%d:%02d", es/60, es%60); sprintf(tTot, "%d:%02d", ts/60, ts%60);
    txL(ren, fSml, tElap, C_DGRAY, 30, PBY+10);
    txL(ren, fSml, tTot,  C_DGRAY, W-64, PBY+10);

    // Controls row
    int CY = PBY + 58;
    // Shuffle
    SDL_Color shC = mp.cfg.shuffle ? C_GREEN : C_DGRAY;
    txC(ren, fSml, "SHUF", shC, 54, CY);

    auto circle3 = [&](int cx, int cy, int r, bool sel, bool bigSel) {
        fillCircle(ren, cx, cy, sel ? r+5 : r, sel && bigSel ? C_WHITE : C_CARD2);
        outR(ren, cx-r, cy-r, r*2, r*2, sel ? C_GREEN : C_XDGRAY, sel ? 2 : 1);
    };

    // Prev
    bool pSel = (mp.npFocus==0);
    circle3(W/2-120, CY, 26, pSel, false);
    txC(ren, fMed, "<<", pSel ? C_WHITE : C_GRAY, W/2-120, CY-2);

    // Play/Pause (larger)
    bool ppSel = (mp.npFocus==1);
    fillCircle(ren, W/2, CY, ppSel ? 37 : 34, ppSel ? C_WHITE : C_CARD3);
    if (mp.isPlaying) {
        fillR(ren, W/2-11, CY-14, 8, 28, ppSel ? C_BLACK : C_WHITE);
        fillR(ren, W/2+3,  CY-14, 8, 28, ppSel ? C_BLACK : C_WHITE);
    } else {
        for (int i=0; i<24; i++) fillR(ren, W/2-8+i, CY-12+i/2, 1, 24-i, ppSel ? C_BLACK : C_WHITE);
    }

    // Next
    bool nSel = (mp.npFocus==2);
    circle3(W/2+120, CY, 26, nSel, false);
    txC(ren, fMed, ">>", nSel ? C_WHITE : C_GRAY, W/2+120, CY-2);

    // Repeat
    SDL_Color rpC = mp.cfg.repeat ? C_GREEN : C_DGRAY;
    txC(ren, fSml, "REP", rpC, W-54, CY);

    // Volume bar
    int VY = CY+68;
    fillR(ren, 60, VY, W-120, 4, C_XDGRAY);
    int vfill = (int)((mp.cfg.volume/128.f) * (W-120));
    fillR(ren, 60, VY, vfill, 4, C_GREEN);
    fillCircle(ren, 60+vfill, VY+2, 8, C_WHITE);
    txL(ren, fSml, "VOL", C_DGRAY, 30, VY-8);

    txC(ren, fSml, "B: Back   L2/R2: Volume   X: Shuffle   Y: Repeat", C_XDGRAY, W/2, H-14);
}

// ── SCREEN: Spotify Search (virtual keyboard + results) ───────────────────────
const char KB[4][10] = {
    {'A','B','C','D','E','F','G','H','I','J'},
    {'K','L','M','N','O','P','Q','R','S','T'},
    {'U','V','W','X','Y','Z',' ','1','2','3'},
    {'4','5','6','7','8','9','0','<','<','\n'},
};
const int KB_R=4, KB_C=10;

void drawSpotifySearch(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml,
                       const MusicPlayer& mp) {
    fillR(ren, 0, 0, W, H, C_BG);
    // Header
    fillR(ren, 0, 0, W, 58, {10, 30, 16, 255});
    fillCircle(ren, 30, 29, 18, C_GREEN);
    txC(ren, fSml, "SP", C_BLACK, 30, 29);
    txL(ren, fMed, "  Spotify Search", C_WHITE, 56, 18);
    SDL_SetRenderDrawColor(ren, 40, 40, 40, 255);
    SDL_RenderDrawLine(ren, 0, 57, W, 57);

    if (mp.searchResults.empty()) {
        // Search text box
        outR(ren, 20, 66, W-40, 46, mp.searchQuery.empty() ? C_DGRAY : C_GREEN, 2);
        fillR(ren, 21, 67, W-42, 44, C_CARD);
        std::string disp = mp.searchQuery.empty() ? "Type to search..." : mp.searchQuery + "_";
        SDL_Color tc = mp.searchQuery.empty() ? C_DGRAY : C_WHITE;
        txL(ren, fMed, "  " + disp, tc, 20, 77);

        // Virtual keyboard
        const int KX=20, KY=120, KW=(W-40)/KB_C, KH=46;
        for (int r=0; r<KB_R; r++) for (int c=0; c<KB_C; c++) {
            bool sel = (mp.kbRow==r && mp.kbCol==c);
            int x = KX+c*KW, y = KY+r*KH;
            fillR(ren, x+2, y+2, KW-4, KH-4, sel ? C_GREEN : C_CARD2);
            char ch = KB[r][c];
            std::string lb = (ch=='<') ? "DEL" : (ch=='\n') ? "GO" : (ch==' ') ? "SPC" : std::string(1,ch);
            SDL_Color fc = sel ? C_BLACK : (ch=='\n' ? C_GREEN : C_WHITE);
            txC(ren, fSml, lb, fc, x+KW/2, y+KH/2);
        }

        if (mp.searching)
            txC(ren, fMed, "Searching Spotify...", C_GREEN, W/2, H-40);
        else if (!mp.searchMsg.empty())
            txC(ren, fSml, mp.searchMsg, C_RED, W/2, H-40);
        else
            txC(ren, fSml, "A: Type   B/DEL: Delete   START: Search   SELECT: Back", C_DGRAY, W/2, H-14);
    } else {
        // Results list
        txL(ren, fSml, "  Results for: \"" + mp.searchQuery + "\"", C_GRAY, 0, 62);
        const int VIS=8, IH=62, SY=80;
        for (int i=0; i<VIS && i+mp.resultScroll<(int)mp.searchResults.size(); i++) {
            const auto& t = mp.searchResults[i+mp.resultScroll];
            int y = SY + i*IH;
            bool sel = ((i+mp.resultScroll)==mp.resultSel);
            fillR(ren, 0, y, W, IH-2, sel ? C_CARD3 : (i%2==0 ? C_CARD : C_BG));
            if (sel) fillR(ren, 0, y, 4, IH-2, C_GREEN);

            // Mini art placeholder
            gradientRect(ren, 8, y+6, 50, 50, {50,15,80,255}, {15,70,50,255});
            fillCircle(ren, 33, y+31, 10, {255,255,255,120});

            std::string title = t.title; if (title.size()>28) title=title.substr(0,25)+"...";
            txL(ren, fMed, title, C_WHITE, 66, y+6);
            txL(ren, fSml, t.artist + (t.album.empty() ? "" : "  •  " + t.album), C_GRAY, 66, y+34);

            if (t.durationSec > 0) {
                char dur[10]; sprintf(dur, "%d:%02d", t.durationSec/60, t.durationSec%60);
                txL(ren, fSml, dur, C_DGRAY, W-58, y+22);
            }
        }
        // Scrollbar
        int total = (int)mp.searchResults.size();
        if (total > VIS) {
            int sbH=H-80-26, thH=sbH*VIS/total, thY=SY+sbH*mp.resultScroll/total;
            fillR(ren, W-5, SY, 5, sbH, C_XDGRAY);
            fillR(ren, W-5, thY, 5, thH, C_DGRAY);
        }
        txC(ren, fSml, "B: New Search   SELECT: Menu", C_DGRAY, W/2, H-14);
    }
}

// ── SCREEN: Settings ─────────────────────────────────────────────────────────
void drawSettings(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml,
                  const MusicPlayer& mp) {
    fillR(ren, 0, 0, W, H, C_BG);
    gradientRect(ren, 0, 0, W, 70, {20,15,35,255}, C_BG);
    txC(ren, fLrg, "Settings", C_WHITE, W/2, 36);

    struct { std::string label, value; bool editable; } rows[6] = {
        {"Music Folder", mp.cfg.musicFolder.size()>28 ? "..."+mp.cfg.musicFolder.substr(mp.cfg.musicFolder.size()-25) : mp.cfg.musicFolder, false},
        {"Spotify Client ID", mp.cfg.spotClientId.empty() ? "(not set)" : mp.cfg.spotClientId.substr(0,std::min((int)mp.cfg.spotClientId.size(),14))+"...", false},
        {"Spotify Secret", mp.cfg.spotSecret.empty() ? "(not set)" : std::string(8,'*'), false},
        {"Volume", std::to_string((int)(mp.cfg.volume*100/128)) + "%", true},
        {"Shuffle", mp.cfg.shuffle ? "On" : "Off", true},
        {"Repeat",  mp.cfg.repeat  ? "On" : "Off", true},
    };
    for (int i=0; i<6; i++) {
        int y = 80 + i*98;
        bool sel = (mp.settingsSel==i);
        fillR(ren, 22, y, W-44, 88, sel ? C_CARD3 : C_CARD);
        outR(ren, 22, y, W-44, 88, sel ? C_GREEN : C_XDGRAY, sel ? 2 : 1);
        if (sel) fillR(ren, 22, y, 5, 88, C_GREEN);
        txL(ren, fSml, rows[i].label, C_GRAY,  38, y+12);
        SDL_Color vc = (i>=3 && rows[i].value=="On") ? C_GREEN :
                       (i>=3 && rows[i].value=="Off") ? C_DGRAY : C_WHITE;
        txL(ren, fMed, rows[i].value, vc, 38, y+44);
        if (rows[i].editable && sel) txL(ren, fSml, "< L/R to change >", C_DGRAY, W-220, y+52);
    }
    txC(ren, fSml, "Edit credentials in ~/.arkmusic.cfg   B/SELECT: Back", C_DGRAY, W/2, H-14);
}

// ── SCREEN: Help ─────────────────────────────────────────────────────────────
void drawHelp(SDL_Renderer* ren, TTF_Font* fLrg, TTF_Font* fMed, TTF_Font* fSml) {
    fillR(ren, 0, 0, W, H, C_BG);
    gradientRect(ren, 0, 0, W, 72, {10,30,18,255}, C_BG);
    txC(ren, fLrg, "Help", C_WHITE, W/2, 36);

    struct { const char* btn; const char* desc; SDL_Color col; } rows[] = {
        {"D-PAD",   "Navigate menus, move cursor",      C_WHITE                 },
        {"A",       "Select / Play / Type character",   C_GREEN                 },
        {"B",       "Back / Delete character",          {255, 80, 80, 255}      },
        {"START",   "Now Playing / Submit search",      C_GREEN                 },
        {"SELECT",  "Back to main menu",                C_GRAY                  },
        {"L1 / R1", "Previous / Next track",           {100,180,255,255}       },
        {"L2 / R2", "Volume Down / Volume Up",          {200,150, 50,255}       },
        {"X",       "Toggle Shuffle",                   {160,100,255,255}       },
        {"Y",       "Toggle Repeat",                    {200,100,200,255}       },
    };
    int n = 9;
    for (int i=0; i<n; i++) {
        int y = 80 + i*66;
        fillR(ren, 0,   y, 130, 58, C_CARD2);
        fillR(ren, 130, y, W-130, 58, i%2==0 ? C_CARD : C_BG);
        txC(ren, fMed, rows[i].btn,  rows[i].col, 65, y+29);
        txL(ren, fMed, rows[i].desc, C_GRAY, 144, y+17);
    }

    // Spotify note box
    int noteY = H - 70;
    fillR(ren, 16, noteY, W-32, 54, {12,30,16,255});
    outR(ren, 16, noteY, W-32, 54, C_GREEN2, 1);
    txC(ren, fSml, "Spotify search uses Web API — set credentials in Settings", {150,255,150,255}, W/2, noteY+14);
    txC(ren, fSml, "Streaming requires librespot running as background daemon",  C_GRAY, W/2, noteY+36);

    txC(ren, fSml, "B or SELECT: Back", C_DGRAY, W/2, H-8);
}

// ── Main ─────────────────────────────────────────────────────────────────────
int main() {

    SDL_Window* win; SDL_Renderer* ren; SDL_Joystick* joy;
    if (!InitArkOS(&win, &ren, &joy)) { return -1; }

    TTF_Font* fLrg = TTF_OpenFont(FONT_PATH, 42);
    TTF_Font* fMed = TTF_OpenFont(FONT_PATH, 24);
    TTF_Font* fSml = TTF_OpenFont(FONT_PATH, 16);

    Mix_Chunk* sndNav  = mkTone(520, 30, 0.18f, 12.f);
    Mix_Chunk* sndSel  = mkTone(820, 55, 0.28f,  6.f);
    Mix_Chunk* sndBack = mkTone(310, 55, 0.18f,  9.f);
    Mix_Chunk* sndErr  = mkTone(160, 90, 0.25f,  5.f);

    MusicPlayer mp;
    loadConfig(mp.cfg);
    mp.currentDir = mp.cfg.musicFolder;
    loadDir(mp);

    bool running = true;
    Uint32 lastTime = SDL_GetTicks();

    while (running) {
        Uint32 now = SDL_GetTicks();
        float dt = (now - lastTime) / 1000.f;
        lastTime = now;

        // Update
        if (mp.isPlaying) {
            mp.wavePhase += dt * 3.f;
            mp.playTimer += dt;
            if (!Mix_PlayingMusic()) { // track finished
                mp.isPlaying = false;
                if (mp.cfg.repeat && mp.currentMusic) {
                    Mix_PlayMusic(mp.currentMusic, 1); mp.isPlaying = true; mp.playTimer = 0;
                }
            }
        }

        // Events
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) { running = false; break; }

            if (e.type == SDL_JOYBUTTONDOWN) {
                int btn = e.jbutton.button;

                if (mp.state == AppState::MAIN_MENU) {
                    if (btn==BTN_DU) { mp.menuSel=std::max(0,mp.menuSel-1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_DD) { mp.menuSel=std::min(4,mp.menuSel+1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_A || btn==BTN_STA) {
                        Mix_PlayChannel(-1,sndSel,0);
                        if (mp.menuSel==0) { mp.state=AppState::LOCAL_BROWSER; loadDir(mp); }
                        if (mp.menuSel==1) { mp.state=AppState::SPOTIFY_SEARCH; mp.searchQuery=""; mp.searchResults.clear(); }
                        if (mp.menuSel==2) { mp.state=AppState::SETTINGS; mp.settingsSel=0; }
                        if (mp.menuSel==3)   mp.state=AppState::HELP;
                        if (mp.menuSel==4)   running=false;
                    }
                }

                else if (mp.state == AppState::LOCAL_BROWSER) {
                    if (btn==BTN_DU) {
                        mp.browserSel=std::max(0,mp.browserSel-1);
                        if (mp.browserSel<mp.browserScroll) mp.browserScroll=mp.browserSel;
                        Mix_PlayChannel(-1,sndNav,0);
                    }
                    if (btn==BTN_DD) {
                        mp.browserSel=std::min((int)mp.dirEntries.size()-1,mp.browserSel+1);
                        if (mp.browserSel>=mp.browserScroll+9) mp.browserScroll=mp.browserSel-8;
                        Mix_PlayChannel(-1,sndNav,0);
                    }
                    if (btn==BTN_A && !mp.dirEntries.empty()) {
                        auto& fe = mp.dirEntries[mp.browserSel];
                        if (fe.isDir) { mp.currentDir=fe.fullPath; loadDir(mp); Mix_PlayChannel(-1,sndSel,0); }
                        else if (fe.isAudio) {
                            playFile(mp, fe.fullPath, fe.name);
                            mp.state=AppState::NOW_PLAYING;
                            Mix_PlayChannel(-1,sndSel,0);
                        } else Mix_PlayChannel(-1,sndErr,0);
                    }
                    if (btn==BTN_B) {
                        Mix_PlayChannel(-1,sndBack,0);
                        if (mp.currentDir!="/") { mp.currentDir=fs::path(mp.currentDir).parent_path().string(); loadDir(mp); }
                        else mp.state=AppState::MAIN_MENU;
                    }
                    if (btn==BTN_STA && mp.isPlaying) { mp.state=AppState::NOW_PLAYING; }
                    if (btn==BTN_SEL) { Mix_PlayChannel(-1,sndBack,0); mp.state=AppState::MAIN_MENU; }
                }

                else if (mp.state == AppState::NOW_PLAYING) {
                    if (btn==BTN_DL) { mp.npFocus=std::max(0,mp.npFocus-1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_DR) { mp.npFocus=std::min(2,mp.npFocus+1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_A) {
                        if (mp.npFocus==1) {
                            if (mp.isPlaying) { Mix_PauseMusic(); mp.isPlaying=false; }
                            else              { Mix_ResumeMusic(); mp.isPlaying=true;  }
                            Mix_PlayChannel(-1,sndSel,0);
                        }
                    }
                    if (btn==BTN_L1) { /* prev – playlist support future */ Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_R1) { /* next */ Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_L2) { mp.cfg.volume=std::max(0,mp.cfg.volume-8); Mix_VolumeMusic(mp.cfg.volume); }
                    if (btn==BTN_R2) { mp.cfg.volume=std::min(128,mp.cfg.volume+8); Mix_VolumeMusic(mp.cfg.volume); }
                    if (btn==BTN_X)  { mp.cfg.shuffle=!mp.cfg.shuffle; Mix_PlayChannel(-1,sndSel,0); }
                    if (btn==BTN_Y)  { mp.cfg.repeat=!mp.cfg.repeat;   Mix_PlayChannel(-1,sndSel,0); }
                    if (btn==BTN_B||btn==BTN_SEL) { Mix_PlayChannel(-1,sndBack,0); mp.state=AppState::LOCAL_BROWSER; }
                }

                else if (mp.state == AppState::SPOTIFY_SEARCH) {
                    if (mp.searchResults.empty()) {
                        bool nav = false;
                        if (btn==BTN_DU) { mp.kbRow=std::max(0,mp.kbRow-1);       nav=true; }
                        if (btn==BTN_DD) { mp.kbRow=std::min(KB_R-1,mp.kbRow+1);  nav=true; }
                        if (btn==BTN_DL) { mp.kbCol=std::max(0,mp.kbCol-1);       nav=true; }
                        if (btn==BTN_DR) { mp.kbCol=std::min(KB_C-1,mp.kbCol+1);  nav=true; }
                        if (nav) Mix_PlayChannel(-1,sndNav,0);
                        if (btn==BTN_A) {
                            Mix_PlayChannel(-1,sndSel,0);
                            char ch = KB[mp.kbRow][mp.kbCol];
                            if (ch=='<') { if (!mp.searchQuery.empty()) mp.searchQuery.pop_back(); }
                            else if (ch=='\n') {
                                if (!mp.searchQuery.empty()) {
                                    mp.searching=true;
                                    // Note: blocks render for HTTP call duration (~1-2s)
                                    mp.searchResults = spotSearch(mp, mp.searchQuery);
                                    mp.searching=false;
                                    mp.resultSel=0; mp.resultScroll=0;
                                }
                            } else mp.searchQuery += ch;
                        }
                        if (btn==BTN_B && !mp.searchQuery.empty()) { mp.searchQuery.pop_back(); Mix_PlayChannel(-1,sndBack,0); }
                        if (btn==BTN_STA && !mp.searchQuery.empty()) {
                            mp.searching=true;
                            mp.searchResults = spotSearch(mp, mp.searchQuery);
                            mp.searching=false;
                            mp.resultSel=0; mp.resultScroll=0;
                        }
                        if (btn==BTN_SEL) { Mix_PlayChannel(-1,sndBack,0); mp.state=AppState::MAIN_MENU; }
                    } else {
                        if (btn==BTN_DU) {
                            mp.resultSel=std::max(0,mp.resultSel-1);
                            if (mp.resultSel<mp.resultScroll) mp.resultScroll=mp.resultSel;
                            Mix_PlayChannel(-1,sndNav,0);
                        }
                        if (btn==BTN_DD) {
                            mp.resultSel=std::min((int)mp.searchResults.size()-1,mp.resultSel+1);
                            if (mp.resultSel>=mp.resultScroll+8) mp.resultScroll=mp.resultSel-7;
                            Mix_PlayChannel(-1,sndNav,0);
                        }
                        if (btn==BTN_B||btn==BTN_SEL) { mp.searchResults.clear(); Mix_PlayChannel(-1,sndBack,0); }
                        // A on a Spotify result – note: direct stream requires librespot
                        if (btn==BTN_A) Mix_PlayChannel(-1,sndErr,0);
                    }
                }

                else if (mp.state == AppState::SETTINGS) {
                    if (btn==BTN_DU) { mp.settingsSel=std::max(0,mp.settingsSel-1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_DD) { mp.settingsSel=std::min(5,mp.settingsSel+1); Mix_PlayChannel(-1,sndNav,0); }
                    if (btn==BTN_DL||btn==BTN_DR) {
                        int d=(btn==BTN_DR)?1:-1; Mix_PlayChannel(-1,sndNav,0);
                        if (mp.settingsSel==3) mp.cfg.volume=std::max(0,std::min(128,mp.cfg.volume+d*8));
                        if (mp.settingsSel==4) mp.cfg.shuffle=!mp.cfg.shuffle;
                        if (mp.settingsSel==5) mp.cfg.repeat=!mp.cfg.repeat;
                    }
                    if (btn==BTN_B||btn==BTN_SEL) {
                        saveConfig(mp.cfg); Mix_PlayChannel(-1,sndBack,0); mp.state=AppState::MAIN_MENU;
                    }
                }

                else if (mp.state == AppState::HELP) {
                    if (btn==BTN_B||btn==BTN_SEL) { Mix_PlayChannel(-1,sndBack,0); mp.state=AppState::MAIN_MENU; }
                }
            } // joybuttondown
        } // event poll

        // ── Render ───────────────────────────────────────────────────────────
        fillR(ren, 0, 0, W, H, C_BG);

        switch (mp.state) {
            case AppState::MAIN_MENU:      drawMainMenu(ren, fLrg, fMed, fSml, mp);  break;
            case AppState::LOCAL_BROWSER:  drawLocalBrowser(ren, fMed, fSml, mp);    break;
            case AppState::NOW_PLAYING:    drawNowPlaying(ren, fLrg, fMed, fSml, mp);break;
            case AppState::SPOTIFY_SEARCH:
            case AppState::SPOTIFY_RESULTS:drawSpotifySearch(ren, fLrg, fMed, fSml, mp); break;
            case AppState::SETTINGS:       drawSettings(ren, fLrg, fMed, fSml, mp); break;
            case AppState::HELP:           drawHelp(ren, fLrg, fMed, fSml);          break;
        }

        SDL_RenderPresent(ren);
        Uint32 el = SDL_GetTicks() - now;
        if (el < 16) SDL_Delay(16 - el);
    }

    // Cleanup
    saveConfig(mp.cfg);
    if (mp.currentMusic) { Mix_HaltMusic(); Mix_FreeMusic(mp.currentMusic); }
    remove(TMP_WAV);
    Mix_FreeChunk(sndNav); Mix_FreeChunk(sndSel);
    Mix_FreeChunk(sndBack); Mix_FreeChunk(sndErr);
    TTF_CloseFont(fLrg); TTF_CloseFont(fMed); TTF_CloseFont(fSml);
    CleanupArkOS(win, ren, joy);
    return 0;
}