// wordle.cpp  –  Wordle for R36 Ultra (RK3326 / ArkOS4Clone)
// Compile: g++ -std=c++17 wordle.cpp -o wordle -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm
// Run:     SDL_VIDEODRIVER=kmsdrm ./wordle
//
// Controls (in-game):
//   D-Pad / L-Stick  ─  navigate on-screen keyboard
//   A   (btn  1)     ─  type highlighted letter
//   B   (btn  0)     ─  backspace
//   L1  (btn  4)     ─  USE HINT  (costs one hint gem)
//   Start (btn 13)   ─  submit guess
//   Select (btn 12)  ─  return to menu
//   Fn    (btn 16)   ─  return to menu
// ─────────────────────────────────────────────────────────────────────────────

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>
#include <cstring>

// ─── Constants ────────────────────────────────────────────────────────────────
static constexpr int SCR_W = 720, SCR_H = 720;
static constexpr int WLEN  = 5;
static constexpr int ROWS  = 6;
static constexpr int SR    = 44100;

static constexpr int TW = 62, TH = 62, TGAP = 8;
static constexpr int GRID_X = (SCR_W - (WLEN*TW + (WLEN-1)*TGAP)) / 2;
static constexpr int GRID_Y = 75;

static constexpr int KW = 48, KH = 52, KGAP = 5;
static constexpr int KB_Y  = 492;
static constexpr int KB_DY = KH + KGAP + 2;

static constexpr float FLIP_STAGGER = 200.f;
static constexpr float FLIP_HALF    = 200.f;
static constexpr float FLIP_TOTAL   = FLIP_HALF * 2.f;

static constexpr int    AXIS_DEAD = 12000;
static constexpr Uint32 AXIS_RPT  = 180;

// ─── Colors ───────────────────────────────────────────────────────────────────
static const SDL_Color C_BG      = {18, 18, 19,  255};
static const SDL_Color C_EMPTY   = {18, 18, 19,  255};
static const SDL_Color C_EOUT    = {58, 58, 60,  255};
static const SDL_Color C_TYPED   = {18, 18, 19,  255};
static const SDL_Color C_TOUT    = {134,134,134, 255};
static const SDL_Color C_GREEN   = {83, 141, 78,  255};
static const SDL_Color C_YELLOW  = {181,159, 59,  255};
static const SDL_Color C_GRAY    = {58,  58, 60,  255};
static const SDL_Color C_TEXT    = {255,255,255,  255};
static const SDL_Color C_KEY     = {129,131,132,  255};
static const SDL_Color C_KTEXT   = {255,255,255,  255};
static const SDL_Color C_KCUR    = {255,255,255,  255};
static const SDL_Color C_HINT    = {255,195, 50,  255};
static const SDL_Color C_DIMTEXT = {110,110,110,  255};

// ─── Enums ────────────────────────────────────────────────────────────────────
enum LState { LS_NONE=0, LS_ABSENT, LS_PRESENT, LS_CORRECT };
enum GState { GS_MENU, GS_DIFFICULTY, GS_PLAYING, GS_PAUSE, GS_WIN, GS_LOSE };
enum Diff   { D_EASY=0, D_NORMAL, D_HARD, D_NIGHTMARE };

static const char* KB_ROW[3] = {"QWERTYUIOP","ASDFGHJKL","ZXCVBNM"};
static const int   KB_LEN[3] = {10, 9, 7};

// ─── Audio ───────────────────────────────────────────────────────────────────
static std::mt19937 g_rng{std::random_device{}()};

Mix_Chunk* mkChunk(std::vector<int16_t>& d){
    auto*buf=new int16_t[d.size()]; std::copy(d.begin(),d.end(),buf);
    auto*c=new Mix_Chunk{}; c->allocated=1; c->abuf=(Uint8*)buf;
    c->alen=(Uint32)(d.size()*2); c->volume=128; return c;
}
Mix_Chunk* mkTone(float freq,float dur,float vol=0.5f){
    int n=(int)(SR*dur); std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){float t=(float)i/SR,e=1.f-(float)i/n;e*=e;b[i]=(int16_t)(vol*e*32767*sinf(2*M_PI*freq*t));}
    return mkChunk(b);
}
Mix_Chunk* mkClick(){
    int n=(int)(SR*0.05f); std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){float e=1.f-(float)i/n,s=((float)(g_rng()%2000)/1000.f-1.f);b[i]=(int16_t)(e*e*s*0.2f*32767);}
    return mkChunk(b);
}
Mix_Chunk* mkBuzz(){
    int n=(int)(SR*0.22f); std::vector<int16_t>b(n);
    for(int i=0;i<n;i++){float t=(float)i/SR,e=1.f-(float)i/n,saw=fmodf(90*t,1.f)*2-1;b[i]=(int16_t)(e*saw*0.35f*32767);}
    return mkChunk(b);
}
Mix_Chunk* mkReveal(int st){
    float f=(st==LS_CORRECT)?660:(st==LS_PRESENT)?440:220;
    return mkTone(f,0.12f,0.4f);
}
Mix_Chunk* mkHint(){
    const float fs[]={880.f,1320.f}; const float ds[]={0.10f,0.16f};
    int tot=0; for(float d:ds)tot+=(int)(SR*d);
    std::vector<int16_t>b(tot,0); int pos=0;
    for(int i=0;i<2;i++){
        int n=(int)(SR*ds[i]);
        for(int j=0;j<n;j++){float t=(float)j/SR,e=1.f-(float)j/n;e*=e;b[pos+j]+=(int16_t)(0.38f*e*32767*sinf(2*M_PI*fs[i]*t));}
        pos+=n;
    }
    return mkChunk(b);
}
Mix_Chunk* mkWin(){
    const float fs[]={261.6f,329.6f,392,523.2f,659.3f}; const float ds[]={0.12f,0.12f,0.12f,0.18f,0.32f};
    int tot=0; for(float d:ds)tot+=(int)(SR*d);
    std::vector<int16_t>b(tot,0); int pos=0;
    for(int i=0;i<5;i++){int n=(int)(SR*ds[i]);for(int j=0;j<n;j++){float t=(float)j/SR,e=1.f-(float)j/n;e*=e;b[pos+j]+=(int16_t)(0.52f*e*32767*sinf(2*M_PI*fs[i]*t));}pos+=n;}
    return mkChunk(b);
}
Mix_Chunk* mkLose(){
    const float fs[]={392,329.6f,261.6f,196}; const float ds[]={0.2f,0.2f,0.2f,0.42f};
    int tot=0; for(float d:ds)tot+=(int)(SR*d);
    std::vector<int16_t>b(tot,0); int pos=0;
    for(int i=0;i<4;i++){int n=(int)(SR*ds[i]);for(int j=0;j<n;j++){float t=(float)j/SR,e=1.f-(float)j/n;b[pos+j]=(int16_t)(0.48f*e*32767*sinf(2*M_PI*fs[i]*t));}pos+=n;}
    return mkChunk(b);
}
Mix_Chunk* mkBlip(){return mkTone(880,0.06f,0.25f);}

static Mix_Chunk *sClick=nullptr,*sBuzz=nullptr,*sWin=nullptr,
                  *sLose=nullptr,*sBlip=nullptr,*sBack=nullptr,*sHint=nullptr;
static void snd(Mix_Chunk*c,int ch=-1){if(c)Mix_PlayChannel(ch,c,0);}

// ─── Render helpers ───────────────────────────────────────────────────────────
static TTF_Font *gFBig=nullptr,*gFMed=nullptr,*gFSm=nullptr;
void fillR(SDL_Renderer*r,int x,int y,int w,int h,SDL_Color c){SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);SDL_Rect rc={x,y,w,h};SDL_RenderFillRect(r,&rc);}
void outR(SDL_Renderer*r,int x,int y,int w,int h,SDL_Color c,int t=2){SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a);for(int i=0;i<t;i++){SDL_Rect rc={x+i,y+i,w-2*i,h-2*i};SDL_RenderDrawRect(r,&rc);}}
void drawT(SDL_Renderer*r,TTF_Font*f,const std::string&t,int cx,int cy,SDL_Color col,Uint8 a=255){
    if(t.empty())return;
    SDL_Surface*s=TTF_RenderText_Blended(f,t.c_str(),col);if(!s)return;
    SDL_Texture*tx=SDL_CreateTextureFromSurface(r,s);SDL_SetTextureAlphaMod(tx,a);
    SDL_Rect d={cx-s->w/2,cy-s->h/2,s->w,s->h};SDL_FreeSurface(s);
    SDL_RenderCopy(r,tx,nullptr,&d);SDL_DestroyTexture(tx);
}

// ─── Word lists ────────────────────────────────────────────────────────────────
struct WListDef{std::string name,desc,file;std::vector<std::string>builtin;};

static std::vector<WListDef> WLISTS = {
  {"CLASSIC","Everyday words","words_classic.txt",{
    "ABOUT","AGENT","ALERT","ALIKE","ALIVE","ALONE","ANGER","ANGLE","APPLE","ARENA",
    "BOARD","BRAIN","BRAVE","BREAD","BREAK","BRIEF","BRING","BUILD","BURST","BUYER",
    "CARRY","CHAIN","CLAIM","CLASS","CLEAN","CLEAR","CLIMB","CLOSE","CLOUD","COACH",
    "COUNT","COURT","COVER","CRAFT","CRASH","CREAM","CRIME","CROSS","CROWD","CRUSH",
    "CYCLE","DANCE","DEATH","DELAY","DEMON","DEPTH","DEVIL","DIGIT","DIRTY","DOUBT",
    "DRAIN","DREAM","DRESS","DRINK","DRIVE","DROWN","EAGER","EAGLE","EARLY","EARTH",
    "EMPTY","ENEMY","ENJOY","ENTER","EQUAL","ERROR","EVENT","EVERY","EXACT","EXIST",
    "EXTRA","FAINT","FAITH","FALSE","FANCY","FIELD","FIGHT","FINAL","FIRST","FLAME",
    "FLASH","FLESH","FLOAT","FLOOD","FLOOR","FLUID","FOCUS","FORCE","FORGE","FORUM",
    "FOUND","FRAME","FRANK","FRAUD","FRESH","FRONT","FROST","FRUIT","FULLY","FUNNY",
    "GIANT","GIVEN","GLASS","GLEAM","GLOOM","GLORY","GRACE","GRADE","GRAIN","GRAND",
    "GRANT","GRASP","GRASS","GRAVE","GREAT","GREED","GREEN","GRIEF","GRIND","GROAN",
    "GROUP","GROWN","GUESS","GUEST","GUIDE","HABIT","HAPPY","HARSH","HEART","HEAVY",
    "HENCE","HONOR","HORSE","HOTEL","HUMAN","HUMOR","IDEAL","IMAGE","INNER","INPUT",
    "ISSUE","JEWEL","JOINT","JUDGE","JUICE","JUICY","KNIFE","KNOCK","KNOWN","LABEL",
    "LASER","LATER","LAYER","LEARN","LEGAL","LEVEL","LIGHT","LIMIT","LOGIC","LOOSE",
    "LOWER","LOYAL","LUCKY","LUNCH","MAGIC","MAJOR","MAKER","MARCH","MATCH","MAYBE",
    "MEDIA","METAL","MINOR","MODEL","MONEY","MONTH","MORAL","MOUNT","MOUTH","MOVIE",
    "MUSIC","NERVE","NEVER","NIGHT","NOBLE","NOISE","NORTH","NOVEL","NURSE","OCEAN",
    "OFFER","OFTEN","ORDER","OTHER","OWNER","PAINT","PANEL","PAPER","PARTY","PAUSE",
    "PEACE","PEARL","PLACE","PLAIN","PLANT","PLATE","POINT","POWER","PRESS","PRICE",
    "PRIDE","PRIME","PRINT","PRIZE","PROVE","QUEEN","QUICK","QUIET","QUITE","RAISE",
    "RANGE","RAPID","REACH","READY","REALM","REBEL","REFER","REIGN","RELAX","REPLY",
    "RIGHT","RIGID","RIVAL","RIVER","ROUGH","ROUND","ROUTE","ROYAL","RULER","SALAD",
    "SAUCE","SCALE","SCENE","SCOPE","SCORE","SCOUT","SENSE","SERVE","SHADE","SHAKE",
    "SHAME","SHAPE","SHARE","SHARK","SHARP","SHELL","SHIFT","SHIRT","SHOCK","SHORT",
    "SHOUT","SIGHT","SILLY","SKILL","SLAVE","SLEEP","SLICE","SLIDE","SLOPE","SMART",
    "SMELL","SMILE","SMOKE","SNAKE","SOLAR","SOLID","SOLVE","SORRY","SOUTH","SPACE",
    "SPARE","SPARK","SPEAK","SPEED","SPEND","SPICE","SPLIT","SPOON","SPORT","SPRAY",
    "STACK","STAGE","STAIN","STAND","STARE","STARK","START","STATE","STEEL","STICK",
    "STILL","STOCK","STONE","STORE","STORM","STORY","STRAW","STRIP","STUDY","STYLE",
    "SUGAR","SUPER","SURGE","SWAMP","SWEET","SWIFT","SWING","SWORD","TABLE","TASTE",
    "TEACH","TEETH","THEFT","THEME","THICK","THING","THINK","THIRD","THREE","THROW",
    "TIGHT","TIMER","TIRED","TITLE","TODAY","TOKEN","TOTAL","TOUCH","TOUGH","TOWER",
    "TOXIC","TRACE","TRACK","TRADE","TRAIL","TRAIN","TRAIT","TRASH","TREAT","TREND",
    "TRIAL","TRICK","TRUCK","TRULY","TRUNK","TRUST","TRUTH","TWICE","TWIST","ULTRA",
    "UNDER","UNION","UNITE","UNTIL","UPPER","URBAN","USAGE","USUAL","VALID","VALUE",
    "VAPOR","VAULT","VERSE","VIDEO","VIGOR","VIRAL","VISIT","VITAL","VOCAL","VOICE",
    "WASTE","WATCH","WATER","WEARY","WEAVE","WEIRD","WHITE","WHOLE","WITCH","WOMAN",
    "WOMEN","WORLD","WORRY","WORSE","WORST","WORTH","WOULD","WRITE","WRONG","YIELD",
    "YOUNG","YOUTH","ZEBRA","ZONES"
  }},
  {"HARD","Tricky words","words_hard.txt",{
    "ABASH","ABHOR","ABIDE","ABYSS","ACUTE","ADEPT","ADORN","AGONY","AFOOT","ALOFT",
    "AMISS","ANNEX","ANVIL","ARDOR","ATILT","ATONE","AVERT","AZURE","BASTE","BAYOU",
    "BIGOT","BLIMP","BLITZ","BRACT","BRASH","BRAWN","BROIL","BRUNT","CAULK","CHASM",
    "CHIDE","CINCH","CLEFT","CLOUT","CREAK","CREED","CREPT","CREST","CRIMP","CROON",
    "CRYPT","CYNIC","DAUNT","DEPOT","DIRGE","DROLL","EDICT","ELIDE","EMOTE","ENVOY",
    "EPOXY","EXTOL","FEINT","FETCH","FJORD","FLINT","FLUKE","FORAY","FROTH","GLYPH",
    "GRAFT","GRIPE","GRUFF","GUILE","GUSTO","HALVE","HARPY","HASTE","HAUNT","HEIST",
    "HOARD","ICILY","IGLOO","IMBUE","IMPEL","INEPT","INGOT","INURE","JAUNT","JOUST",
    "KNAVE","KNEEL","KNELT","KNOLL","LADEN","LAPEL","LAPSE","LARVA","LIBEL","LITHE",
    "LOATH","LOFTY","LUCID","LUSTY","LYMPH","MAXIM","MELEE","MOURN","MOXIE","MURKY",
    "MUSTY","NADIR","NAIVE","NEXUS","NICHE","NYMPH","OFFAL","OPTIC","OUGHT","OVOID",
    "PAGAN","PATSY","PIQUE","PLANK","PLEAT","PLUMB","PLUME","POACH","PROWL","PRUDE",
    "PSALM","PUDGY","PYGMY","QUIRK","RAVEL","RETCH","RIDGE","RIGOR","RIVET","ROUGE",
    "RUDDY","RUSTY","SCALD","SCANT","SCOFF","SCONE","SCOWL","SCRUB","SHAFT","SHEEN",
    "SIEGE","SKIMP","SKULK","SLANT","SLOTH","SMITE","SNIDE","SNUFF","SOOTH","SPLAY",
    "SPOOF","SPRIG","SQUAB","STIFF","STOIC","STOMP","STRUT","SUAVE","SULKY","SWATH",
    "SYNOD","TACIT","TERSE","THANE","THROB","TINGE","TITHE","TOPAZ","TROVE","TRYST",
    "TUBER","TUNIC","TWAIN","UMBRA","UNFIT","UNIFY","USURP","VENOM","VERVE","VICAR",
    "VIGIL","VINYL","VOGUE","VOUCH","WALTZ","WREST","WRING","XENON","XYLEM","YEARN",
    "ZINGY","ZESTY","ENNUI","SCAMP","CRUMB","WRUNG","OAKEN","GRUEL","SWOON","CRONE"
  }},
  {"ANIMALS","Animal kingdom","words_animals.txt",{
    "ADDER","AGAMA","BISON","BONGO","BOOBY","BREAM","CAMEL","CIVET","COATI","COBRA",
    "CRANE","DHOLE","DINGO","EAGLE","EGRET","FILLY","FINCH","GECKO","GENET","GOOSE",
    "GORAL","GREBE","GUPPY","HERON","HIPPO","HORSE","HYENA","INDRI","KOALA","KRAIT",
    "LEMUR","LLAMA","LOACH","LORIS","MACAW","MAMBA","MOOSE","MORAY","NYALA","OKAPI",
    "OTTER","PANDA","PERCH","PIPIT","PRAWN","QUAIL","QUOLL","RACER","RAVEN","RHINO",
    "ROBIN","SABLE","SAKER","SEROW","SHREW","SKINK","SKUNK","SNAIL","SNIPE","SQUID",
    "STOAT","STORK","SWIFT","TAKIN","TAPIR","TENCH","TIGER","TROUT","VIPER","VIXEN",
    "WHALE","WHELK","ZEBRA","DRACO","KIANG","MONAL","MUNIA","ORIBI","SAIGA","SNOOK"
  }},
  {"GAMING","Gamer edition","words_gaming.txt",{
    "QUEST","SCORE","SPAWN","PIXEL","ARROW","BLADE","SWORD","MAGIC","LEVEL","ITEMS",
    "CHEAT","COMBO","DODGE","MELEE","SNIPE","TOWER","TURBO","ULTRA","BONUS","POWER",
    "LASER","ZONES","NINJA","ELITE","ROGUE","CRAFT","CHEST","COINS","JOUST","HEIST",
    "RALLY","RACER","BRAWL","TITAN","NEXUS","REALM","VAULT","SIEGE","CHAIN","CLOAK",
    "MIMIC","GOLEM","DRAKE","DWARF","WITCH","TROLL","BLOOD","FROST","STORM","DEATH",
    "CURSE","RELIC","FORGE","SWAMP","CAVES","GUILD","SNEAK","SCOUT","GUARD","ARMOR",
    "DEMON","ANGEL","GHOST","SHADE","BURST","FLANK","PARRY","CARRY","TOXIC","PAUSE",
    "HEAVY","NITRO","BOOST","STEEL","FLAME","SHOCK","DRAIN","ETHER","TAUNT","REGEN",
    "GRIND","HASTE","AGILE","STEED","FEINT","BLINK","SMITE","FLASH","BLAZE","STAFF",
    "WRATH","SHARD","GLYPH","RUINS","TRAPS","CHAOS","EMBER","TOTEM","CREST","PIVOT"
  }}
};

// ─── Difficulty table ─────────────────────────────────────────────────────────
struct DiffDef{
    const char* name;
    const char* line1;
    const char* line2;
    int  preBlacked; // non-word letters shown gray at start
    int  hintCount;
    bool nightmare;  // must reuse found letters
    SDL_Color accent;
};
static const DiffDef DIFFS[4]={
    {"EASY",      "12 letters ruled out for you", "Guessing with guardrails",   12, 3, false, {83,141,78,255}},
    {"NORMAL",    "6 letters ruled out for you",  "A gentle head-start",         6, 2, false, {181,159,59,255}},
    {"HARD",      "No free information",           "Pure Wordle experience",      0, 1, false, {129,131,132,255}},
    {"NIGHTMARE", "No hints. No free letters.",    "Must reuse found letters!",   0, 0, true,  {180,60,60,255}},
};

// ─── Word loading ──────────────────────────────────────────────────────────────
std::vector<std::string> loadWords(const std::string& path,const std::vector<std::string>& fb){
    std::vector<std::string> out;
    std::ifstream f(path);
    if(f.is_open()){
        std::string line;
        while(std::getline(f,line)){
            while(!line.empty()&&(line.back()=='\r'||line.back()=='\n'||line.back()==' '))line.pop_back();
            if((int)line.size()!=WLEN)continue;
            for(char&c:line)c=toupper(c);
            bool ok=true;for(char c:line)if(!isalpha(c)){ok=false;break;}
            if(ok)out.push_back(line);
        }
    }
    if((int)out.size()<20)out=fb;
    std::sort(out.begin(),out.end());
    out.erase(std::unique(out.begin(),out.end()),out.end());
    return out;
}

// ─── Evaluate guess ───────────────────────────────────────────────────────────
std::vector<int> evalGuess(const std::string& g,const std::string& t){
    std::vector<int> res(WLEN,LS_ABSENT);
    int cnt[26]={};for(char c:t)cnt[c-'A']++;
    for(int i=0;i<WLEN;i++)if(g[i]==t[i]){res[i]=LS_CORRECT;cnt[g[i]-'A']--;}
    for(int i=0;i<WLEN;i++)if(res[i]!=LS_CORRECT&&cnt[g[i]-'A']>0){res[i]=LS_PRESENT;cnt[g[i]-'A']--;}
    return res;
}

// ─── Game state ───────────────────────────────────────────────────────────────
struct Game{
    GState state=GS_MENU;
    int  menuSel=0, diffSel=2, pendingListIdx=0;

    int  listIdx=-1;
    Diff difficulty=D_HARD;
    std::vector<std::string> words;

    char board[ROWS][WLEN+1]={};
    int  result[ROWS][WLEN]={};
    int  curRow=0,curCol=0;
    bool rowDone[ROWS]={};
    std::string target;

    int  hintsLeft=0;
    bool hintCell[WLEN]={};   // hint-filled cells in current row

    Uint32 rowSubmit[ROWS]={};
    bool   revealPlayed[ROWS][WLEN]={};

    float shakeTimer=0.f;
    std::string msgText; float msgTimer=0.f;
    float endWait=0.f; bool jingleDone=false;

    int  kbRow=1,kbCol=4;
    int  letterState[26]={};

    Uint32 axisCd[4]={};

    // Pause menu
    int  pauseSel  = 0;   // 0=Resume 1=Restart 2=Menu 3=Quit
    bool wantQuit  = false;
};

// ─── Keyboard helpers ─────────────────────────────────────────────────────────
int kbRowStartX(int r){return(SCR_W-(KB_LEN[r]*KW+(KB_LEN[r]-1)*KGAP))/2;}
int kbKeyX(int r,int c){return kbRowStartX(r)+c*(KW+KGAP);}
int kbKeyY(int r){return KB_Y+r*KB_DY;}
int nearestKbCol(int r,int cx){
    int b=0,bd=9999;for(int c=0;c<KB_LEN[r];c++){int kx=kbKeyX(r,c)+KW/2,d=abs(kx-cx);if(d<bd){bd=d;b=c;}}return b;
}
char kbChar(int r,int c){return KB_ROW[r][c];}

SDL_Color resultColor(int s){return s==LS_CORRECT?C_GREEN:s==LS_PRESENT?C_YELLOW:C_GRAY;}
SDL_Color keyColor(int s){return s==LS_CORRECT?C_GREEN:s==LS_PRESENT?C_YELLOW:s==LS_ABSENT?C_GRAY:C_KEY;}
const char* winMsg(int r){const char*m[]={"GENIUS!","MAGNIFICENT!","IMPRESSIVE!","SPLENDID!","GREAT!","PHEW!"};return m[std::max(0,std::min(r,5))];}

// ─── Nightmare constraint check ───────────────────────────────────────────────
bool checkNightmare(const Game& g,const std::string& guess){
    for(int row=0;row<g.curRow;row++){
        if(!g.rowDone[row])continue;
        for(int col=0;col<WLEN;col++){
            if(g.result[row][col]==LS_CORRECT&&guess[col]!=g.board[row][col])return false;
            if(g.result[row][col]==LS_PRESENT){
                bool found=false;for(int k=0;k<WLEN;k++)if(guess[k]==g.board[row][col]){found=true;break;}
                if(!found)return false;
            }
        }
    }
    return true;
}

// ─── Start game ───────────────────────────────────────────────────────────────
void startGame(Game& g,int listIdx,int diff){
    g.listIdx=listIdx; g.difficulty=(Diff)diff;
    g.words=loadWords(WLISTS[listIdx].file,WLISTS[listIdx].builtin);
    std::uniform_int_distribution<int>dist(0,(int)g.words.size()-1);
    g.target=g.words[dist(g_rng)];

    g.state=GS_PLAYING; g.curRow=0; g.curCol=0;
    g.shakeTimer=0.f; g.endWait=0.f; g.jingleDone=false;
    g.msgText.clear(); g.msgTimer=0.f;
    g.hintsLeft=DIFFS[diff].hintCount;
    memset(g.board,0,sizeof(g.board)); memset(g.result,0,sizeof(g.result));
    memset(g.rowDone,0,sizeof(g.rowDone)); memset(g.rowSubmit,0,sizeof(g.rowSubmit));
    memset(g.revealPlayed,0,sizeof(g.revealPlayed)); memset(g.letterState,0,sizeof(g.letterState));
    memset(g.hintCell,0,sizeof(g.hintCell));
    g.kbRow=1; g.kbCol=4;

    // Pre-black N non-target letters (easier difficulties give free elimination info)
    int nb=DIFFS[diff].preBlacked;
    if(nb>0){
        std::set<char> inWord(g.target.begin(),g.target.end());
        std::vector<int> cands;
        for(int i=0;i<26;i++)if(inWord.find((char)('A'+i))==inWord.end())cands.push_back(i);
        std::shuffle(cands.begin(),cands.end(),g_rng);
        int n=std::min(nb,(int)cands.size());
        for(int i=0;i<n;i++)g.letterState[cands[i]]=LS_ABSENT;
    }
}

// ─── Hint action ─────────────────────────────────────────────────────────────
void doHint(Game& g){
    if(g.hintsLeft<=0){snd(sBuzz);return;}
    if(g.state!=GS_PLAYING)return;

    if(g.curCol>=WLEN){
        // Row is full: fix the first wrong letter
        for(int i=0;i<WLEN;i++){
            if(!g.hintCell[i]&&g.board[g.curRow][i]!=g.target[i]){
                g.board[g.curRow][i]=g.target[i];
                g.hintCell[i]=true; g.hintsLeft--;
                snd(sHint); return;
            }
        }
        snd(sBuzz); return;
    }
    // Place correct letter at current position
    g.board[g.curRow][g.curCol]=g.target[g.curCol];
    g.hintCell[g.curCol]=true; g.curCol++; g.hintsLeft--;
    snd(sHint);
}

// ─── Submit guess ─────────────────────────────────────────────────────────────
void submitGuess(Game& g){
    if(g.curCol<WLEN){snd(sBuzz);g.shakeTimer=0.55f;return;}
    std::string guess(g.board[g.curRow],WLEN);
    bool ok=true;for(char c:guess)if(!isalpha(c)){ok=false;break;}
    if(!ok){snd(sBuzz);g.shakeTimer=0.55f;return;}

    if(DIFFS[g.difficulty].nightmare&&g.curRow>0&&!checkNightmare(g,guess)){
        snd(sBuzz);g.shakeTimer=0.55f;
        g.msgText="Must use found letters!";g.msgTimer=2.2f;return;
    }

    auto ev=evalGuess(guess,g.target);
    for(int i=0;i<WLEN;i++){
        g.result[g.curRow][i]=ev[i];
        int&ls=g.letterState[guess[i]-'A'];if(ev[i]>ls)ls=ev[i];
    }
    g.rowDone[g.curRow]=true; g.rowSubmit[g.curRow]=SDL_GetTicks();
    bool won=(guess==g.target);
    g.curRow++; g.curCol=0;
    memset(g.hintCell,0,sizeof(g.hintCell));
    if(won)g.state=GS_WIN;
    else if(g.curRow==ROWS)g.state=GS_LOSE;
}

// ─── Draw tile ────────────────────────────────────────────────────────────────
void drawTile(SDL_Renderer*r,int row,int col,const Game&g,float now){
    int tx=GRID_X+col*(TW+TGAP), ty=GRID_Y+row*(TH+TGAP);
    if(row==g.curRow&&g.shakeTimer>0.f)tx+=(int)(sinf(g.shakeTimer*55.f)*7.f);
    char ch=g.board[row][col]; bool done=g.rowDone[row];
    if(done){
        float st=(float)g.rowSubmit[row]+col*FLIP_STAGGER, el=now-st;
        if(el<0.f){fillR(r,tx,ty,TW,TH,C_TYPED);outR(r,tx,ty,TW,TH,C_TOUT,2);if(ch){char s[2]={ch,0};drawT(r,gFBig,s,tx+TW/2,ty+TH/2,C_TEXT);}return;}
        float p=std::min(el/FLIP_TOTAL,1.f); float sy; SDL_Color fill;
        if(p<0.5f){sy=1.f-2*p;fill=ch?C_TYPED:C_EMPTY;}
        else{sy=2*(p-0.5f);fill=resultColor(g.result[row][col]);}
        sy=std::max(sy,0.f);int th=(int)(TH*sy),ty2=ty+(TH-th)/2;
        if(th<2)return;
        fillR(r,tx,ty2,TW,th,fill);
        if(p>=0.5f&&th>8){char s[2]={ch,0};drawT(r,gFBig,s,tx+TW/2,ty2+th/2,C_TEXT);}
    } else {
        if(ch){
            fillR(r,tx,ty,TW,TH,C_TYPED);
            bool isHint=(row==g.curRow&&col<g.curCol&&g.hintCell[col]);
            if(isHint){outR(r,tx-1,ty-1,TW+2,TH+2,C_HINT,3);}
            else{outR(r,tx,ty,TW,TH,C_TOUT,2);}
            char s[2]={ch,0};drawT(r,gFBig,s,tx+TW/2,ty+TH/2,isHint?C_HINT:C_TEXT);
        } else {
            fillR(r,tx,ty,TW,TH,C_EMPTY);outR(r,tx,ty,TW,TH,C_EOUT,2);
        }
    }
}

// ─── Draw keyboard ────────────────────────────────────────────────────────────
void drawKeyboard(SDL_Renderer*r,const Game&g){
    for(int row=0;row<3;row++)for(int col=0;col<KB_LEN[row];col++){
        int kx=kbKeyX(row,col),ky=kbKeyY(row);char ch=kbChar(row,col);
        SDL_Color bg=keyColor(g.letterState[ch-'A']);
        bool cur=(g.state==GS_PLAYING&&!g.rowDone[g.curRow]&&g.kbRow==row&&g.kbCol==col);
        fillR(r,kx,ky,KW,KH,bg);if(cur)outR(r,kx,ky,KW,KH,C_KCUR,3);
        char s[2]={ch,0};drawT(r,gFSm,s,kx+KW/2,ky+KH/2,C_KTEXT);
    }
}

// ─── Draw hint gems (top-right corner) ───────────────────────────────────────
void drawHintGems(SDL_Renderer*r,const Game&g){
    int total=DIFFS[g.difficulty].hintCount;
    if(DIFFS[g.difficulty].nightmare){
        drawT(r,gFSm,"NIGHTMARE",SCR_W-72,32,{180,60,60,255});return;
    }
    if(total==0)return;
    // Draw diamond shapes: filled amber = available, dark = used
    int gx=SCR_W-16, gy=32, sz=10, sp=14;
    for(int i=0;i<total;i++){
        int x=gx-(total-1-i)*sp;
        SDL_Color c=(i<g.hintsLeft)?C_HINT:SDL_Color{55,55,55,255};
        // Diamond: 4 triangles via filled rect rotated 45° approximated as overlapping rects
        fillR(r,x-sz/2,gy-2,sz,4,c);
        fillR(r,x-2,gy-sz/2,4,sz,c);
    }
    // Label
    std::string lab="L1:HINT x"+std::to_string(g.hintsLeft);
    drawT(r,gFSm,lab,SCR_W-70,50,g.hintsLeft>0?C_HINT:C_DIMTEXT);
}

// ─── Draw menu ────────────────────────────────────────────────────────────────
void drawMenu(SDL_Renderer*r,int sel){
    fillR(r,0,0,SCR_W,SCR_H,C_BG);
    drawT(r,gFBig,"WORDLE",SCR_W/2,75,C_TEXT);
    SDL_SetRenderDrawColor(r,70,70,72,255);SDL_RenderDrawLine(r,60,108,SCR_W-60,108);
    drawT(r,gFSm,"SELECT WORD LIST",SCR_W/2,133,C_DIMTEXT);
    int bW=580,bH=68,bX=(SCR_W-bW)/2,baseY=155;
    SDL_Color icons[]={{83,141,78,255},{181,159,59,255},{86,140,200,255},{200,100,80,255}};
    for(int i=0;i<4;i++){
        int by=baseY+i*(bH+12); bool act=(i==sel);
        SDL_Color border=act?C_TEXT:SDL_Color{60,60,62,255};
        SDL_Color fill=act?SDL_Color{38,38,40,255}:SDL_Color{24,24,25,255};
        fillR(r,bX,by,bW,bH,fill);outR(r,bX,by,bW,bH,border,act?3:1);
        fillR(r,bX+14,by+bH/2-18,36,36,icons[i%4]);
        drawT(r,gFMed,WLISTS[i].name,bX+160,by+bH/2-9,C_TEXT);
        drawT(r,gFSm,WLISTS[i].desc, bX+160,by+bH/2+13,C_DIMTEXT);
    }
    drawT(r,gFSm,"D-Pad:Navigate   A:Select",SCR_W/2,690,{80,80,80,255});
}

// ─── Draw difficulty screen ───────────────────────────────────────────────────
void drawDifficulty(SDL_Renderer*r,int dsel,int listIdx){
    fillR(r,0,0,SCR_W,SCR_H,C_BG);
    drawT(r,gFBig,"DIFFICULTY",SCR_W/2,62,C_TEXT);
    drawT(r,gFSm,("List: "+WLISTS[listIdx].name).c_str(),SCR_W/2,90,C_DIMTEXT);
    SDL_SetRenderDrawColor(r,70,70,72,255);SDL_RenderDrawLine(r,60,108,SCR_W-60,108);

    int bW=620,bH=118,bX=(SCR_W-bW)/2,baseY=118;
    for(int i=0;i<4;i++){
        int by=baseY+i*(bH+5); bool act=(i==dsel);
        const DiffDef&d=DIFFS[i];
        SDL_Color fill=act?SDL_Color{32,32,34,255}:SDL_Color{22,22,23,255};
        SDL_Color border=act?d.accent:SDL_Color{50,50,52,255};
        fillR(r,bX,by,bW,bH,fill);outR(r,bX,by,bW,bH,border,act?3:1);
        // Accent side bar
        fillR(r,bX,by,6,bH,d.accent);

        // Name + descriptions
        drawT(r,gFMed,d.name,bX+110,by+26,act?d.accent:C_TEXT);
        drawT(r,gFSm, d.line1,bX+110,by+52,C_DIMTEXT);
        drawT(r,gFSm, d.line2,bX+110,by+70,{85,85,85,255});

        // Pre-blacked key visualisation: N small dark blocks on the right
        if(d.preBlacked>0){
            int nShow=std::min(d.preBlacked,12);
            int kw=15,kh=15,kg=3;
            int ksx=bX+bW-nShow*(kw+kg)-12;
            for(int j=0;j<nShow;j++)
                fillR(r,ksx+j*(kw+kg),by+bH/2-kh/2-8,kw,kh,C_GRAY);
            // label
            drawT(r,gFSm,("-"+std::to_string(d.preBlacked)+" free").c_str(),
                  bX+bW-nShow*(kw+kg)/2-12,by+bH/2+12,C_GRAY);
        }

        // Hint gems
        int hx=bX+bW-16,hy=by+92;
        for(int j=0;j<d.hintCount;j++){
            fillR(r,hx-j*18-8,hy-6,12,12,C_HINT);
        }
        if(d.hintCount==0)drawT(r,gFSm,"NO HINTS",bX+bW-66,by+92,{140,55,55,255});
        if(d.nightmare)   drawT(r,gFSm,"HARD RULES",bX+110,by+90,{180,80,80,255});
    }
    drawT(r,gFSm,"D-Pad:Choose   A:Start   B:Back to list",SCR_W/2,690,{80,80,80,255});
}

// ─── Draw game ────────────────────────────────────────────────────────────────
void drawGame(SDL_Renderer*r,const Game&g){
    float now=(float)SDL_GetTicks();
    fillR(r,0,0,SCR_W,SCR_H,C_BG);
    // Header bar
    drawT(r,gFMed,"WORDLE",SCR_W/2,30,C_TEXT);
    drawT(r,gFSm,DIFFS[g.difficulty].name,68,30,DIFFS[g.difficulty].accent);
    drawT(r,gFSm,WLISTS[g.listIdx].name,SCR_W-55,30,C_DIMTEXT);
    SDL_SetRenderDrawColor(r,55,55,57,255);SDL_RenderDrawLine(r,0,50,SCR_W,50);

    // Hint gems display
    drawHintGems(r,g);

    // Tile grid
    for(int row=0;row<ROWS;row++)for(int col=0;col<WLEN;col++)drawTile(r,row,col,g,now);

    // Keyboard
    drawKeyboard(r,g);

    // Controls footer
    const char* footer=g.hintsLeft>0?"A:Type  B:Del  L1:HINT  Start:Submit":"A:Type  B:Del  Start:Submit  Sel:Menu";
    drawT(r,gFSm,footer,SCR_W/2,676,{70,70,70,255});

    // Notification message (nightmare violation etc.)
    if(g.msgTimer>0.f){
        Uint8 a=(Uint8)std::min(255.f,g.msgTimer*400.f);
        fillR(r,50,290,620,52,{0,0,0,165});
        drawT(r,gFMed,g.msgText,SCR_W/2,317,{220,100,100,255},a);
    }

    // Win / Lose overlay
    if(g.state==GS_WIN&&g.endWait>0.3f){
        Uint8 a=(Uint8)std::min(255.f,(g.endWait-0.3f)*500.f);
        fillR(r,0,285,SCR_W,70,{0,0,0,180});
        drawT(r,gFBig,winMsg(g.curRow-1),SCR_W/2,320,C_GREEN,a);
    }
    if(g.state==GS_LOSE&&g.endWait>0.3f){
        Uint8 a=(Uint8)std::min(255.f,(g.endWait-0.3f)*500.f);
        fillR(r,0,280,SCR_W,88,{0,0,0,180});
        drawT(r,gFBig,"GAME OVER",SCR_W/2,310,C_YELLOW,a);
        drawT(r,gFMed,g.target,   SCR_W/2,345,C_TEXT,  a);
    }
    if((g.state==GS_WIN||g.state==GS_LOSE)&&g.endWait>2.5f){
        Uint8 a=(Uint8)std::min(255.f,(g.endWait-2.5f)*300.f);
        drawT(r,gFSm,"Press START or SELECT to continue",SCR_W/2,448,{180,180,180,255},a);
    }
}

// ─── Draw pause overlay ───────────────────────────────────────────────────────
void drawPause(SDL_Renderer*r,const Game&g){
    // Dim the game behind
    SDL_SetRenderDrawColor(r,0,0,0,172);
    SDL_Rect full={0,0,SCR_W,SCR_H}; SDL_RenderFillRect(r,&full);

    // Modal box
    int bW=380,bH=310,bX=(SCR_W-bW)/2,bY=(SCR_H-bH)/2;
    fillR(r,bX,bY,bW,bH,{28,28,30,255});
    outR(r,bX,bY,bW,bH,C_TEXT,2);

    // Title
    drawT(r,gFBig,"PAUSED",SCR_W/2,bY+42,C_TEXT);
    SDL_SetRenderDrawColor(r,70,70,72,255);
    SDL_RenderDrawLine(r,bX+20,bY+70,bX+bW-20,bY+70);

    // Menu options
    static const char* OPTS[]={"RESUME","RESTART","MAIN MENU","QUIT"};
    static const SDL_Color OCOL[]={
        {255,255,255,255},  // resume – white
        {181,159, 59,255},  // restart – yellow
        {129,131,132,255},  // menu – gray
        {180, 60, 60,255},  // quit – red
    };
    int itemH=48, startY=bY+90;
    for(int i=0;i<4;i++){
        int iy=startY+i*itemH;
        bool sel=(i==g.pauseSel);
        if(sel){
            fillR(r,bX+16,iy-2,bW-32,itemH-4,{45,45,48,255});
            outR(r,bX+16,iy-2,bW-32,itemH-4,OCOL[i],2);
        }
        drawT(r,gFMed,OPTS[i],SCR_W/2,iy+itemH/2-2,sel?OCOL[i]:SDL_Color{90,90,90,255});
    }

    // Hint
    drawT(r,gFSm,"D-Pad:Navigate   A:Confirm   B:Resume",SCR_W/2,bY+bH-20,C_DIMTEXT);
}

// ─── Input ────────────────────────────────────────────────────────────────────
void handleBtn(Game&g,int btn){
    if(g.state==GS_PAUSE){
        if(btn==8){g.pauseSel=(g.pauseSel-1+4)%4;snd(sBlip);}
        if(btn==9){g.pauseSel=(g.pauseSel+1)%4;  snd(sBlip);}
        if(btn==0||btn==12||btn==16){g.state=GS_PLAYING;snd(sBlip);} // B or Select = resume
        if(btn==1||btn==13){ // A or Start = confirm selection
            switch(g.pauseSel){
                case 0: g.state=GS_PLAYING; snd(sBlip); break;           // Resume
                case 1: startGame(g,g.listIdx,g.difficulty); break;       // Restart
                case 2: g.state=GS_MENU; snd(sBlip); break;              // Main Menu
                case 3: g.wantQuit=true; break;                           // Quit
            }
        }
        return;
    }
    if(g.state==GS_MENU){
        if(btn==8){g.menuSel=(g.menuSel-1+4)%4;snd(sBlip);}
        if(btn==9){g.menuSel=(g.menuSel+1)%4;  snd(sBlip);}
        if(btn==1||btn==13){g.pendingListIdx=g.menuSel;g.state=GS_DIFFICULTY;snd(sBlip);}
        return;
    }
    if(g.state==GS_DIFFICULTY){
        if(btn==8){g.diffSel=(g.diffSel-1+4)%4;snd(sBlip);}
        if(btn==9){g.diffSel=(g.diffSel+1)%4;  snd(sBlip);}
        if(btn==1||btn==13)startGame(g,g.pendingListIdx,g.diffSel);
        if(btn==0||btn==12){g.state=GS_MENU;snd(sBlip);}
        return;
    }
    if(g.state==GS_WIN||g.state==GS_LOSE){
        if((btn==13||btn==12)&&g.endWait>1.5f)g.state=GS_MENU;return;
    }
    // Playing
    if(btn==8){if(g.kbRow>0){int cx=kbKeyX(g.kbRow,g.kbCol)+KW/2;g.kbRow--;g.kbCol=nearestKbCol(g.kbRow,cx);snd(sBlip);}}
    else if(btn==9){if(g.kbRow<2){int cx=kbKeyX(g.kbRow,g.kbCol)+KW/2;g.kbRow++;g.kbCol=nearestKbCol(g.kbRow,cx);snd(sBlip);}}
    else if(btn==10){g.kbCol=(g.kbCol-1+KB_LEN[g.kbRow])%KB_LEN[g.kbRow];snd(sBlip);}
    else if(btn==11){g.kbCol=(g.kbCol+1)%KB_LEN[g.kbRow];snd(sBlip);}
    else if(btn==1){if(g.curCol<WLEN){g.board[g.curRow][g.curCol++]=kbChar(g.kbRow,g.kbCol);snd(sClick);}}
    else if(btn==0){if(g.curCol>0){g.curCol--;g.hintCell[g.curCol]=false;g.board[g.curRow][g.curCol]=0;snd(sBack);}}
    else if(btn==4)doHint(g);
    else if(btn==13)submitGuess(g);
    else if(btn==12||btn==16){g.pauseSel=0;g.state=GS_PAUSE;snd(sBlip);}
}

// ─── Update ───────────────────────────────────────────────────────────────────
void update(Game&g,float dt){
    if(g.shakeTimer>0.f)g.shakeTimer-=dt;
    if(g.msgTimer >0.f)g.msgTimer -=dt;
    if(g.state==GS_WIN||g.state==GS_LOSE){
        g.endWait+=dt;
        if(!g.jingleDone&&g.endWait>1.4f){snd(g.state==GS_WIN?sWin:sLose);g.jingleDone=true;}
    }
    for(int row=0;row<ROWS;row++){
        if(!g.rowDone[row])continue;
        float base=(float)g.rowSubmit[row],now=(float)SDL_GetTicks();
        for(int col=0;col<WLEN;col++){
            if(g.revealPlayed[row][col])continue;
            float mid=base+col*FLIP_STAGGER+FLIP_HALF;
            if(now>=mid){Mix_Chunk*rc=mkReveal(g.result[row][col]);Mix_PlayChannel(-1,rc,0);g.revealPlayed[row][col]=true;}
        }
    }
}

int axisToBtn(int axis,int value,Uint32 now,Uint32*cd){
    if(axis!=0&&axis!=1)return -1;
    int idx=-1,vb=-1;
    if(axis==0&&value<-AXIS_DEAD){idx=0;vb=10;}if(axis==0&&value>AXIS_DEAD){idx=1;vb=11;}
    if(axis==1&&value<-AXIS_DEAD){idx=2;vb=8;} if(axis==1&&value>AXIS_DEAD){idx=3;vb=9;}
    if(idx<0||now-cd[idx]<AXIS_RPT)return -1;
    cd[idx]=now;return vb;
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main(){
    SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_JOYSTICK);
    TTF_Init();Mix_OpenAudio(SR,AUDIO_S16LSB,1,2048);Mix_AllocateChannels(16);

    SDL_Window*win=SDL_CreateWindow("WORDLE",0,0,SCR_W,SCR_H,SDL_WINDOW_SHOWN);
    SDL_Renderer*ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(ren,SDL_BLENDMODE_BLEND);
    SDL_Joystick*joy=SDL_NumJoysticks()>0?SDL_JoystickOpen(0):nullptr;

    static const char*FONT="/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
    gFBig=TTF_OpenFont(FONT,36);gFMed=TTF_OpenFont(FONT,24);gFSm=TTF_OpenFont(FONT,18);

    sClick=mkClick();sBack=mkTone(180,0.06f,0.25f);sBuzz=mkBuzz();
    sWin=mkWin();sLose=mkLose();sBlip=mkBlip();sHint=mkHint();

    Game g; g.state=GS_MENU;
    Uint32 lastTick=SDL_GetTicks();bool running=true;

    while(running){
        Uint32 now=SDL_GetTicks();float dt=std::min((now-lastTick)/1000.f,0.05f);lastTick=now;
        SDL_Event ev;
        while(SDL_PollEvent(&ev)){
            if(ev.type==SDL_QUIT){running=false;break;}
            if(ev.type==SDL_JOYBUTTONDOWN)handleBtn(g,ev.jbutton.button);
            if(ev.type==SDL_JOYAXISMOTION){int vb=axisToBtn(ev.jaxis.axis,ev.jaxis.value,now,g.axisCd);if(vb>=0)handleBtn(g,vb);}
            if(ev.type==SDL_KEYDOWN){
                SDL_Keycode k=ev.key.keysym.sym;
                if(k==SDLK_ESCAPE){
                    if(g.state==GS_PLAYING){g.pauseSel=0;g.state=GS_PAUSE;snd(sBlip);}
                    else if(g.state==GS_PAUSE){g.state=GS_PLAYING;snd(sBlip);}
                    else if(g.state!=GS_MENU)g.state=GS_MENU;
                    else running=false;
                }
                if(g.state==GS_PAUSE){
                    if(k==SDLK_UP)handleBtn(g,8);if(k==SDLK_DOWN)handleBtn(g,9);
                    if(k==SDLK_RETURN)handleBtn(g,1);if(k==SDLK_BACKSPACE)handleBtn(g,0);
                } else if(g.state==GS_MENU||g.state==GS_DIFFICULTY){
                    if(k==SDLK_UP)handleBtn(g,8);if(k==SDLK_DOWN)handleBtn(g,9);
                    if(k==SDLK_RETURN||k==SDLK_SPACE)handleBtn(g,1);
                    if(k==SDLK_BACKSPACE)handleBtn(g,0);
                } else if(g.state==GS_PLAYING){
                    if(k==SDLK_LEFT)handleBtn(g,10);if(k==SDLK_RIGHT)handleBtn(g,11);
                    if(k==SDLK_UP)handleBtn(g,8);if(k==SDLK_DOWN)handleBtn(g,9);
                    if(k==SDLK_SPACE||k==SDLK_z)handleBtn(g,1);
                    if(k==SDLK_x||k==SDLK_BACKSPACE)handleBtn(g,0);
                    if(k==SDLK_RETURN)handleBtn(g,13);
                    if(k==SDLK_h)handleBtn(g,4); // H = hint on desktop
                    if(k>=SDLK_a&&k<=SDLK_z&&g.curCol<WLEN){g.board[g.curRow][g.curCol++]=(char)('A'+(k-SDLK_a));snd(sClick);}
                } else {
                    if(k==SDLK_RETURN||k==SDLK_SPACE)g.state=GS_MENU;
                }
            }
        }
        update(g,dt);
        if(g.wantQuit)break;
        SDL_SetRenderDrawColor(ren,18,18,19,255);SDL_RenderClear(ren);
        switch(g.state){
            case GS_MENU:       drawMenu(ren,g.menuSel);break;
            case GS_DIFFICULTY: drawDifficulty(ren,g.diffSel,g.pendingListIdx);break;
            case GS_PAUSE:      drawGame(ren,g); drawPause(ren,g); break;
            default:            drawGame(ren,g);break;
        }
        SDL_RenderPresent(ren);
    }

    Mix_FreeChunk(sClick);Mix_FreeChunk(sBuzz);Mix_FreeChunk(sWin);
    Mix_FreeChunk(sLose);Mix_FreeChunk(sBlip);Mix_FreeChunk(sBack);Mix_FreeChunk(sHint);
    TTF_CloseFont(gFBig);TTF_CloseFont(gFMed);TTF_CloseFont(gFSm);
    if(joy)SDL_JoystickClose(joy);
    SDL_DestroyRenderer(ren);SDL_DestroyWindow(win);
    Mix_CloseAudio();TTF_Quit();SDL_Quit();return 0;
}