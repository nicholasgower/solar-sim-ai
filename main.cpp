// solar-sim — a 2D solar system with fictional planets (SDL2)
//
// The sun is locked at the center of the window. Each planet orbits on a
// circle scaled to the window size, leaving a fading motion trail behind it.
// Planets may carry moons: a moon rides a small circle whose center (the
// "anchor") drifts around the planet, so the moon's orbit itself moves.
//
// Planet orbit information (radius, period, start angle, size, color) is
// stored in planets.lua and interpreted by the embedded Lua interpreter at
// startup; an alternative script may be passed as the first CLI argument.
//
// All input bindings (pause/quit keys, zoom wheel/buttons, zoom parameters)
// are configurable via config.ini next to the executable; a default file is
// created there on first run.
//
// On-screen text (planet/moon name labels, a small HUD, the PAUSED overlay)
// is rendered with the Inconsolata font via SDL2_ttf. A copy of the font is
// bundled next to the executable (see the Makefile); the app looks there
// first, then in common system font directories. If no font can be read, the
// sim simply runs without any on-screen text.

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <lua.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <random>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>  // GetModuleFileNameA (locate the executable)
#elif defined(__APPLE__)
#include <mach-o/dyld.h>  // _NSGetExecutablePath (locate the executable)
#include <dirent.h>       // opendir/readdir (locate a font file)
#else
#include <unistd.h>  // readlink("/proc/self/exe") (locate the executable)
#include <dirent.h>  // opendir/readdir (locate a font file)
#endif

namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr int kWindowW = 1920;
constexpr int kWindowH = 1080;
constexpr int kSunRadius = 34;
double display_scale = 1;
constexpr std::size_t kTrailMax = 150;            // trail points kept per planet
constexpr double kTrailInterval = 1.0 / 30.0;     // seconds between trail samples
constexpr double kMaxDt = 0.1;                    // clamp frame dt (s)

struct Moon {
    std::string name;
    double orbitRadius;   // reference px, moon -> its orbit center (scaled by window)
    double period;        // seconds per revolution of the moon
    double theta;         // current moon angle (rad)
    double anchorRadius;  // reference px, orbit center -> planet (0 = static orbit)
    double anchorPeriod;  // seconds per revolution of the orbit center
    double anchorTheta;   // current anchor angle (rad)
    double bodyRadius;    // reference px (scaled by window)
    SDL_Color color;
    struct Sample {       // one trail sample: both angles at that instant
        double theta;
        double anchorTheta;
    };
    std::vector<Sample> trail;  // index 0 = newest
    double trailTimer = 0.0;
};

struct Planet {
    std::string name;
    double orbitRadius;  // reference px from the sun (scaled by window)
    double period;       // seconds per revolution
    double theta;        // current angle (rad)
    double bodyRadius;   // reference px (scaled by window)
    SDL_Color color;
    std::vector<Moon> moons;
    std::vector<double> trail;     // orbital angle (rad) of each sample, index 0 = newest
    double trailTimer = 0.0;
};

struct Star {
    double x;
    double y;
    int size;
    Uint8 brightness;
};

void makeStars(std::vector<Star>& stars, int w, int h) {
    stars.clear();
    std::mt19937 rng(1337);
    std::uniform_real_distribution<double> ux(0.0, static_cast<double>(w));
    std::uniform_real_distribution<double> uy(0.0, static_cast<double>(h));
    std::uniform_int_distribution<int> size(1, 2);
    std::uniform_int_distribution<int> bri(60, 210);
    for (int i = 0; i < 240; ++i) {
        Star s;
        s.x = ux(rng);
        s.y = uy(rng);
        s.size = size(rng);
        s.brightness = static_cast<Uint8>(bri(rng));
        stars.push_back(s);
    }
}

// Filled circle as 1px horizontal bands (this SDL build has no polygon
// primitives; SDL_RenderFillRectF gives smooth edges on GPU renderers).
// Reads one required numeric field from the table at `tableIdx`.
bool readNumberField(lua_State* L, int tableIdx, const char* key, double& out, std::string& err) {
    lua_getfield(L, tableIdx, key);
    if (!lua_isnumber(L, -1)) {
        err = std::string("'") + key + "' is missing or not a number";
        lua_pop(L, 1);
        return false;
    }
    out = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return true;
}

// Reads one optional numeric field from the table at `tableIdx`; a nil value
// leaves `out` at `def` and counts as success.
bool readOptionalNumberField(lua_State* L, int tableIdx, const char* key, double& out,
                             double def, std::string& err) {
    lua_getfield(L, tableIdx, key);
    if (lua_isnil(L, -1)) {
        out = def;
        lua_pop(L, 1);
        return true;
    }
    if (!lua_isnumber(L, -1)) {
        err = std::string("'") + key + "' must be a number";
        lua_pop(L, 1);
        return false;
    }
    out = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return true;
}

// Reads the required { r, g, b } color table from the table at `tableIdx`.
bool readColor(lua_State* L, int tableIdx, SDL_Color& out, std::string& err) {
    lua_getfield(L, tableIdx, "color");
    if (!lua_istable(L, -1)) {
        err = "'color' is missing or not a table";
        lua_pop(L, 1);
        return false;
    }
    Uint8 channels[3];
    for (int k = 0; k < 3; ++k) {
        lua_geti(L, -1, k + 1);
        if (!lua_isnumber(L, -1)) {
            err = "'color' needs 3 numeric channels";
            lua_pop(L, 1);
            return false;
        }
        int v = static_cast<int>(lua_tonumber(L, -1));
        if (v < 0 || v > 255) {
            err = "'color' channels must be in 0..255";
            lua_pop(L, 1);
            return false;
        }
        channels[k] = static_cast<Uint8>(v);
        lua_pop(L, 1);
    }
    out.r = channels[0];
    out.g = channels[1];
    out.b = channels[2];
    out.a = 255;
    lua_pop(L, 1);  // pop the color table
    return true;
}

// Runs the Lua script (which must return the planet table) and parses it.
// On success returns the planets; on failure returns an empty vector and
// fills `err` with a human-readable message.
std::vector<Planet> loadPlanets(const char* path, std::string& err) {
    std::vector<Planet> planets;
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);

    int status = luaL_loadfile(L, path);
    if (status == LUA_OK) status = lua_pcall(L, 0, 1, 0);  // run it, keep 1 result
    if (status != LUA_OK) {
        err = std::string("Lua error in '") + path + "': " + lua_tostring(L, -1);
        lua_close(L);
        return planets;
    }
    if (!lua_istable(L, -1)) {
        err = std::string("'") + path + "' must return a table of planets";
        lua_close(L);
        return planets;
    }

    for (lua_Integer i = 1;; ++i) {
        lua_pushinteger(L, static_cast<lua_Integer>(i));
        if (lua_gettable(L, -2) != LUA_TTABLE) {
            lua_pop(L, 1);  // stop at the end of the array part
            break;
        }
        const std::string where = "planet #" + std::to_string(i) + ": ";
        Planet p;

        lua_getfield(L, -1, "name");
        if (!lua_isstring(L, -1)) {
            err = where + "'name' is missing or not a string";
            lua_close(L);
            return planets;
        }
        p.name = lua_tostring(L, -1);
        lua_pop(L, 1);

        if (!readNumberField(L, -1, "orbitRadius", p.orbitRadius, err) ||
            !readNumberField(L, -1, "period", p.period, err) ||
            !readNumberField(L, -1, "theta", p.theta, err) ||
            !readNumberField(L, -1, "bodyRadius", p.bodyRadius, err)) {
            err = where + err;
            lua_close(L);
            return planets;
        }
        if (p.orbitRadius <= 0.0 || p.period <= 0.0 || p.bodyRadius <= 0.0) {
            err = where + "orbitRadius, period and bodyRadius must all be > 0";
            lua_close(L);
            return planets;
        }

        if (!readColor(L, -1, p.color, err)) {
            err = where + err;
            lua_close(L);
            return planets;
        }

        // Optional moon list. Each moon rides a circle of radius orbitRadius
        // whose center (the anchor) drifts around the planet at
        // anchorRadius / anchorPeriod — i.e. the orbit itself moves.
        lua_getfield(L, -1, "moons");
        if (lua_istable(L, -1)) {
            for (lua_Integer j = 1;; ++j) {
                lua_pushinteger(L, static_cast<lua_Integer>(j));
                if (lua_gettable(L, -2) != LUA_TTABLE) {
                    lua_pop(L, 1);  // stop at the end of the array part
                    break;
                }
                const std::string mwhere = where + "moon #" + std::to_string(j) + ": ";
                Moon m;

                lua_getfield(L, -1, "name");
                if (!lua_isstring(L, -1)) {
                    err = mwhere + "'name' is missing or not a string";
                    lua_pop(L, 1);
                    lua_close(L);
                    return planets;
                }
                m.name = lua_tostring(L, -1);
                lua_pop(L, 1);

                if (!readNumberField(L, -1, "orbitRadius", m.orbitRadius, err) ||
                    !readNumberField(L, -1, "period", m.period, err) ||
                    !readNumberField(L, -1, "bodyRadius", m.bodyRadius, err)) {
                    err = mwhere + err;
                    lua_close(L);
                    return planets;
                }
                if (!readOptionalNumberField(L, -1, "anchorRadius", m.anchorRadius, 0.0, err) ||
                    !readOptionalNumberField(L, -1, "anchorPeriod", m.anchorPeriod, 0.0, err) ||
                    !readOptionalNumberField(L, -1, "phase", m.theta, 0.0, err) ||
                    !readOptionalNumberField(L, -1, "anchorPhase", m.anchorTheta, 0.0, err)) {
                    err = mwhere + err;
                    lua_close(L);
                    return planets;
                }
                if (m.orbitRadius <= 0.0 || m.period <= 0.0 || m.bodyRadius <= 0.0) {
                    err = mwhere + "orbitRadius, period and bodyRadius must all be > 0";
                    lua_close(L);
                    return planets;
                }
                if (m.anchorRadius < 0.0) {
                    err = mwhere + "'anchorRadius' must be >= 0";
                    lua_close(L);
                    return planets;
                }
                if (m.anchorRadius > 0.0 && m.anchorPeriod <= 0.0) {
                    err = mwhere + "'anchorPeriod' must be > 0 when 'anchorRadius' > 0";
                    lua_close(L);
                    return planets;
                }
                if (!readColor(L, -1, m.color, err)) {
                    err = mwhere + err;
                    lua_close(L);
                    return planets;
                }

                lua_pop(L, 1);  // pop the moon table
                p.moons.push_back(m);
            }
            lua_pop(L, 1);  // pop the moons table
        } else {
            lua_pop(L, 1);  // pop the nil
        }

        lua_pop(L, 1);  // pop the planet table
        planets.push_back(p);
    }

    if (planets.empty()) {
        err = "no planets found in '" + std::string(path) + "'";
    }
    lua_close(L);
    return planets;
}

void drawFilledCircle(SDL_Renderer* ren, double cx, double cy, double r_in, SDL_Color c) {
    // Scale only the radius. The center is already in screen space; rescaling
    // it (e.g. cx * 0.25 * (scale + 3)) shifts every circle away from the
    // true center by an amount that grows with the window size.
    const double r = r_in * display_scale;
    if (r < 0.5) return;
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    const int top = static_cast<int>(std::floor(cy - r));
    const int bottom = static_cast<int>(std::ceil(cy + r));
    for (int y = top; y <= bottom; ++y) {
        const double dy = (y + 0.5) - cy;
        const double half = std::sqrt(std::max(0.0, r * r - dy * dy));
        if (half <= 0.0) continue;
        const SDL_FRect rect{static_cast<float>(cx - half), static_cast<float>(y),
                            static_cast<float>(2.0 * half), 1.0f};
        SDL_RenderFillRectF(ren, &rect);
    }
}

void drawCircleOutline(SDL_Renderer* ren, int cx, int cy, double r_in, SDL_Color c) {
    const int segs = 128;
    const double r = r_in * display_scale;  // radius scales; center does not
    std::vector<SDL_FPoint> pts(segs + 1);
    for (int i = 0; i <= segs; ++i) {
        const double a = kTwoPi * i / segs;
        pts[i].x = static_cast<float>(cx + r * std::cos(a));
        pts[i].y = static_cast<float>(cy + r * std::sin(a));
    }
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    SDL_RenderDrawLinesF(ren, pts.data(), segs + 1);
}

void drawSun(SDL_Renderer* ren, int cx, int cy) {
    const SDL_Color haloOuter{255, 190, 80, 26};
    const SDL_Color haloMid{255, 200, 90, 45};
    const SDL_Color haloInner{255, 210, 110, 80};
    const SDL_Color core{255, 225, 130, 255};
    const SDL_Color highlight{255, 245, 205, 255};
    drawFilledCircle(ren, cx, cy, kSunRadius + 40.0, haloOuter);
    drawFilledCircle(ren, cx, cy, kSunRadius + 24.0, haloMid);
    drawFilledCircle(ren, cx, cy, kSunRadius + 12.0, haloInner);
    drawFilledCircle(ren, cx, cy, kSunRadius, core);
    drawFilledCircle(ren, cx, cy, kSunRadius * 0.55, highlight);
}

// Trail samples are angles; they are re-projected against the *current*
// window center every frame, so a resize re-renders the trail in place
// (any stale absolute positions from a previous size are discarded).
void drawTrail(SDL_Renderer* ren, const Planet& p, int cx, int cy) {
    const std::size_t n = p.trail.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(n);  // 0 = newest
        const double fade = 1.0 - t;
        const double a = p.trail[i];
        const double px = cx + p.orbitRadius * display_scale * std::cos(a);
        const double py = cy + p.orbitRadius * display_scale * std::sin(a);
        SDL_Color c = p.color;
        c.a = static_cast<Uint8>(210.0 * fade * fade);
        const double dotR = std::max(1.0, static_cast<double>(p.bodyRadius) * 0.32 * (0.4 + 0.6 * fade));
        drawFilledCircle(ren, px, py, dotR, c);
    }
}

// Screen offset of a moon from its parent planet's position: the anchor
// (orbit center) position plus the moon's position on its circle.
void moonOffset(const Moon& m, double& ox, double& oy) {
    const double ax = m.anchorRadius * display_scale * std::cos(m.anchorTheta);
    const double ay = m.anchorRadius * display_scale * std::sin(m.anchorTheta);
    ox = ax + m.orbitRadius * display_scale * std::cos(m.theta);
    oy = ay + m.orbitRadius * display_scale * std::sin(m.theta);
}

// Moon trail, planet-relative: each sample stores the moon angle *and* the
// anchor angle at that instant, so the drifting orbit is re-projected
// correctly (and survives resizes/zoom).
void drawMoonTrail(SDL_Renderer* ren, const Moon& m, double px, double py) {
    const std::size_t n = m.trail.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double fade = 1.0 - static_cast<double>(i) / static_cast<double>(n);
        const Moon::Sample s = m.trail[i];
        const double ax = m.anchorRadius * display_scale * std::cos(s.anchorTheta);
        const double ay = m.anchorRadius * display_scale * std::sin(s.anchorTheta);
        const double mx = px + ax + m.orbitRadius * display_scale * std::cos(s.theta);
        const double my = py + ay + m.orbitRadius * display_scale * std::sin(s.theta);
        SDL_Color c = m.color;
        c.a = static_cast<Uint8>(190.0 * fade * fade);
        const double dotR = std::max(1.0, m.bodyRadius * 0.32 * (0.4 + 0.6 * fade));
        drawFilledCircle(ren, mx, my, dotR, c);
    }
}

// ---------------------------------------------------------------------------
// Input configuration (config.ini)
//
// All input bindings live in config.ini in the directory of the executable.
// If the file is missing, it is created there with the default bindings that
// the app used to hardcode (pause: space, quit: escape/q, zoom: wheel).
// Unknown or invalid entries are reported on the log and fall back to the
// built-in defaults for that entry.
// ---------------------------------------------------------------------------

enum class MouseAction {
    None,
    WheelUp,
    WheelDown,
    WheelLeft,
    WheelRight,
    ButtonLeft,
    ButtonMiddle,
    ButtonRight,
};

struct InputConfig {
    // Built-in defaults (the bindings the app used before config.ini
    // existed); config.ini overrides them entry by entry.
    std::vector<SDL_Scancode> pauseKeys = {SDL_SCANCODE_SPACE};
    std::vector<SDL_Scancode> quitKeys = {SDL_SCANCODE_ESCAPE, SDL_SCANCODE_Q};
    std::vector<MouseAction> zoomIn = {MouseAction::WheelUp};
    std::vector<MouseAction> zoomOut = {MouseAction::WheelDown};
    double zoomStep = 1.15;  // zoom factor per step
    double zoomMin = 0.25;   // minimum zoom (25%)
    double zoomMax = 4.0;    // maximum zoom (400%)
};

// Contents of the default file: the bindings the app used before config.ini
// existed.
const char* kDefaultConfigText = R"ini(
; solar-sim input configuration (auto-generated defaults).
;
; Key names use SDL names (case-insensitive): a-z, 0-9, space, enter, tab,
; escape, backspace, lshift, lctrl, lalt, f1-f12, left, right, up, down, ...
; Mouse names: left, middle, right, wheel_up, wheel_down, wheel_left,
; wheel_right. A line may hold several values, separated by spaces or commas.
; Lines starting with ';' or '#' are comments.

[binds]
pause = space
quit  = escape q

[mouse]
zoom_in  = wheel_up
zoom_out = wheel_down

[zoom]
step = 1.15
min  = 0.25
max  = 4.0
)ini";

std::string trimStr(const std::string& s) {
    static const char* kWs = " \t\r\n";
    const std::size_t b = s.find_first_not_of(kWs);
    if (b == std::string::npos) return "";
    const std::size_t e = s.find_last_not_of(kWs);
    return s.substr(b, e - b + 1);
}

// Splits a config value into individual names (spaces / tabs / commas).
std::vector<std::string> splitValues(const std::string& raw) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : raw) {
        if (c == ' ' || c == '\t' || c == ',') {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

using IniSection = std::map<std::string, std::string>;
using IniFile = std::map<std::string, IniSection>;

// Minimal INI parser: [section] headers, key = value pairs, and full-line
// comments starting with ';' or '#'.
bool parseIniText(const std::string& text, IniFile& out, std::string& err) {
    std::istringstream in(text);
    std::string line;
    std::string section;
    std::size_t lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        const std::string t = trimStr(line);
        if (t.empty() || t.front() == ';' || t.front() == '#') continue;
        if (t.front() == '[') {
            const std::size_t close = t.find(']');
            if (close == std::string::npos) {
                err = "line " + std::to_string(lineNo) + ": malformed section header";
                return false;
            }
            section = trimStr(t.substr(1, close - 1));
            if (section.empty()) {
                err = "line " + std::to_string(lineNo) + ": empty section name";
                return false;
            }
            continue;
        }
        const std::size_t eq = t.find('=');
        if (eq == std::string::npos) {
            err = "line " + std::to_string(lineNo) + ": expected 'key = value'";
            return false;
        }
        const std::string key = trimStr(t.substr(0, eq));
        if (key.empty()) {
            err = "line " + std::to_string(lineNo) + ": empty key";
            return false;
        }
        out[section][key] = trimStr(t.substr(eq + 1));
    }
    return true;
}

bool readFileText(const std::string& path, std::string& text, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open file";
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    if (f.bad()) {
        err = "read error";
        return false;
    }
    text = ss.str();
    return true;
}

// "space", "escape", "f8", ... -> SDL scancode. A few common aliases are
// accepted; SDL_GetScancodeFromName is itself case-insensitive.
bool parseKeyName(const std::string& raw, SDL_Scancode& out) {
    std::string name;
    for (char c : raw) name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (name == "esc") name = "escape";
    else if (name == "return") name = "enter";
    else if (name == "delete") name = "backspace";
    out = SDL_GetScancodeFromName(name.c_str());
    return out != SDL_SCANCODE_UNKNOWN;
}

// "wheel_up", "left", ... -> MouseAction.
bool parseMouseAction(const std::string& raw, MouseAction& out) {
    std::string name;
    for (char c : raw) name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (name == "wheel_up") { out = MouseAction::WheelUp; return true; }
    if (name == "wheel_down") { out = MouseAction::WheelDown; return true; }
    if (name == "wheel_left") { out = MouseAction::WheelLeft; return true; }
    if (name == "wheel_right") { out = MouseAction::WheelRight; return true; }
    if (name == "left") { out = MouseAction::ButtonLeft; return true; }
    if (name == "middle") { out = MouseAction::ButtonMiddle; return true; }
    if (name == "right") { out = MouseAction::ButtonRight; return true; }
    return false;
}

const char* actionName(MouseAction a) {
    switch (a) {
    case MouseAction::WheelUp: return "wheel_up";
    case MouseAction::WheelDown: return "wheel_down";
    case MouseAction::WheelLeft: return "wheel_left";
    case MouseAction::WheelRight: return "wheel_right";
    case MouseAction::ButtonLeft: return "left";
    case MouseAction::ButtonMiddle: return "middle";
    case MouseAction::ButtonRight: return "right";
    default: return "?";
    }
}

std::string fmtNum(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return buf;
}

// Human-readable name of a scancode for the log summary.
std::string scancodeName(SDL_Scancode sc) {
    const char* n = SDL_GetKeyName(SDL_GetKeyFromScancode(sc));
    if (n == nullptr || n[0] == '\0') {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "key%u", static_cast<unsigned>(sc));
        return buf;
    }
    return n;
}

std::string describeInputConfig(const InputConfig& cfg) {
    std::string pause, quit, zin, zout;
    for (std::size_t i = 0; i < cfg.pauseKeys.size(); ++i) {
        if (i) pause += ", ";
        pause += scancodeName(cfg.pauseKeys[i]);
    }
    for (std::size_t i = 0; i < cfg.quitKeys.size(); ++i) {
        if (i) quit += ", ";
        quit += scancodeName(cfg.quitKeys[i]);
    }
    for (std::size_t i = 0; i < cfg.zoomIn.size(); ++i) {
        if (i) zin += ", ";
        zin += actionName(cfg.zoomIn[i]);
    }
    for (std::size_t i = 0; i < cfg.zoomOut.size(); ++i) {
        if (i) zout += ", ";
        zout += actionName(cfg.zoomOut[i]);
    }
    return "pause: " + pause +
           "  quit: " + quit +
           "  zoom in: " + zin +
           "  zoom out: " + zout +
           "  (step " + fmtNum(cfg.zoomStep) + ", range " +
           fmtNum(cfg.zoomMin) + "x-" + fmtNum(cfg.zoomMax) + "x)";
}

// Directory containing the executable (via /proc/self/exe on Linux).
std::string executableDir() {
    std::string exePath;
#if defined(_WIN32)
    char buf[4096];
    const DWORD n = GetModuleFileNameA(nullptr, buf, sizeof(buf));
    if (n > 0 && n < sizeof(buf)) exePath = buf;
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) exePath = buf;
#else
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        exePath = buf;
    }
#endif
    const std::size_t slash = exePath.find_last_of("/\\");
    return (slash != std::string::npos && slash > 0) ? exePath.substr(0, slash) : ".";
}

// Creates config.ini next to the executable with the default bindings if it
// does not exist there.
void ensureDefaultConfig(const std::string& path) {
    std::ifstream existing(path);
    if (existing.good()) return;
    std::ofstream f(path);
    if (!f) {
        SDL_Log("Failed: cannot write default config to %s", path.c_str());
        return;
    }
    f << kDefaultConfigText;
    SDL_Log("Created default input config: %s", path.c_str());
}

bool readKeyBindings(const IniFile& ini, const char* section, const char* key,
                     std::vector<SDL_Scancode>& dst) {
    const auto sit = ini.find(section);
    if (sit == ini.end()) return false;
    const auto it = sit->second.find(key);
    if (it == sit->second.end()) return false;

    std::vector<SDL_Scancode> parsed;
    for (const auto& raw : splitValues(it->second)) {
        SDL_Scancode sc;
        if (parseKeyName(raw, sc)) {
            parsed.push_back(sc);
        } else {
            SDL_Log("config warning: unknown key '%s' in [%s] %s (ignored)",
                    raw.c_str(), section, key);
        }
    }
    if (parsed.empty()) {
        SDL_Log("config warning: [%s] %s has no valid keys, keeping default", section, key);
        return false;
    }
    dst = parsed;
    return true;
}

bool readMouseBindings(const IniFile& ini, const char* section, const char* key,
                       std::vector<MouseAction>& dst) {
    const auto sit = ini.find(section);
    if (sit == ini.end()) return false;
    const auto it = sit->second.find(key);
    if (it == sit->second.end()) return false;

    std::vector<MouseAction> parsed;
    for (const auto& raw : splitValues(it->second)) {
        MouseAction a;
        if (parseMouseAction(raw, a)) {
            parsed.push_back(a);
        } else {
            SDL_Log("config warning: unknown mouse action '%s' in [%s] %s (ignored)",
                    raw.c_str(), section, key);
        }
    }
    if (parsed.empty()) {
        SDL_Log("config warning: [%s] %s has no valid actions, keeping default", section, key);
        return false;
    }
    dst = parsed;
    return true;
}

bool readZoomValue(const IniFile& ini, const char* key, double& dst, double lo, double hi) {
    const auto sit = ini.find("zoom");
    if (sit == ini.end()) return false;
    const auto it = sit->second.find(key);
    if (it == sit->second.end()) return false;
    const std::string& raw = it->second;
    std::size_t pos = 0;
    try {
        const double v = std::stod(raw, &pos);
        if (pos != raw.size() || v < lo || v > hi) throw std::out_of_range("out of range");
        dst = v;
        return true;
    } catch (const std::exception&) {
        SDL_Log("config warning: [zoom] %s = '%s' is invalid (expected a number in %s..%s), "
                "keeping default", key, raw.c_str(), fmtNum(lo).c_str(), fmtNum(hi).c_str());
        return false;
    }
}

void applyInputConfig(const IniFile& ini, InputConfig& cfg) {
    readKeyBindings(ini, "binds", "pause", cfg.pauseKeys);
    readKeyBindings(ini, "binds", "quit", cfg.quitKeys);
    readMouseBindings(ini, "mouse", "zoom_in", cfg.zoomIn);
    readMouseBindings(ini, "mouse", "zoom_out", cfg.zoomOut);
    readZoomValue(ini, "step", cfg.zoomStep, 0.5, 10.0);
    readZoomValue(ini, "min", cfg.zoomMin, 0.05, 10.0);
    readZoomValue(ini, "max", cfg.zoomMax, 0.05, 100.0);
    if (cfg.zoomMin > cfg.zoomMax) {
        SDL_Log("config warning: [zoom] min > max, resetting both to defaults");
        cfg.zoomMin = 0.25;
        cfg.zoomMax = 4.0;
    }
}

bool hasKey(const std::vector<SDL_Scancode>& keys, SDL_Scancode sc) {
    return std::find(keys.begin(), keys.end(), sc) != keys.end();
}

bool hasAction(const std::vector<MouseAction>& actions, MouseAction a) {
    return std::find(actions.begin(), actions.end(), a) != actions.end();
}

MouseAction buttonToAction(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return MouseAction::ButtonLeft;
    case SDL_BUTTON_MIDDLE: return MouseAction::ButtonMiddle;
    case SDL_BUTTON_RIGHT: return MouseAction::ButtonRight;
    default: return MouseAction::None;
    }
}

// ---------------------------------------------------------------------------
// On-screen text (optional)
//
// Name labels, a small HUD and the PAUSED overlay, rendered with the
// Inconsolata font via SDL2_ttf. If no font file can be read, gFont stays
// null and every text call below is skipped, so the sim runs text-free.
// ---------------------------------------------------------------------------

TTF_Font* gFont = nullptr;
bool gTtfInited = false;
int gFontPx = 16;  // current font pixel size (this SDL_ttf has no getter)

bool fileExists(const std::string& path) {
    std::ifstream f(path);
    return f.good();
}

// Candidate locations for the Inconsolata font file, in search order: the
// copy bundled next to the executable first (see the Makefile), then common
// system locations, then (on POSIX) any Inconsolata file in the standard
// font directories.
std::vector<std::string> fontCandidates(const std::string& exeDir) {
    std::vector<std::string> v;
    const char* exeNames[] = {
        "Inconsolata.otf",
        "Inconsolata.ttf",
        "Inconsolata-Regular.otf",
        "Inconsolata-Regular.ttf",
    };
    for (const char* n : exeNames) v.push_back(exeDir + "/" + n);

    const char* sysPaths[] = {
        "/usr/share/fonts/truetype/inconsolata/Inconsolata.otf",
        "/usr/share/fonts/truetype/inconsolata/Inconsolata-Regular.ttf",
        "/usr/share/fonts/truetype/inconsolata/Inconsolata-Regular.otf",
        "/usr/share/fonts/opentype/inconsolata/Inconsolata-Regular.otf",
        "/usr/local/share/fonts/truetype/inconsolata/Inconsolata-Regular.otf",
        "/usr/local/share/fonts/Inconsolata-Regular.otf",
    };
    for (const char* p : sysPaths) v.push_back(p);

    if (const char* home = std::getenv("HOME")) {
        v.push_back(std::string(home) + "/.local/share/fonts/Inconsolata-Regular.otf");
        v.push_back(std::string(home) + "/.fonts/Inconsolata.otf");
    }

#if !defined(_WIN32)
    const char* dirs[] = {
        "/usr/share/fonts/truetype/inconsolata",
        "/usr/share/fonts/opentype/inconsolata",
    };
    for (const char* d : dirs) {
        DIR* dp = ::opendir(d);
        if (dp == nullptr) continue;
        while (struct dirent* e = ::readdir(dp)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lower.find("inconsolata") != std::string::npos) {
                v.push_back(std::string(d) + "/" + name);
            }
        }
        ::closedir(dp);
    }
#endif
    return v;
}

// Initializes SDL_ttf and opens the first Inconsolata font that loads.
void initFont(const std::string& exeDir) {
    if (TTF_Init() != 0) {
        SDL_Log("SDL_ttf init failed: %s — on-screen text disabled", SDL_GetError());
        return;
    }
    gTtfInited = true;
    for (const auto& path : fontCandidates(exeDir)) {
        if (!fileExists(path)) continue;
        gFont = TTF_OpenFont(path.c_str(), 16);
        if (gFont != nullptr) {
            SDL_Log("Font: %s", path.c_str());
            return;
        }
    }
    SDL_Log("No readable Inconsolata font found — on-screen text disabled");
}

// Pixel size of the font, tracking the window size and zoom so the text
// scales with everything else on screen.
int fontPixelSize(int h, double zoom) {
    return std::clamp(static_cast<int>(std::lround(15.0 * h / 1080.0 * zoom)), 9, 48);
}

// Renders `text` to a TTF surface, uploads it as a texture and copies it to
// the renderer with its top-left corner at (x, y). Both the texture and the
// surface are always released before returning.
bool blitTextAt(SDL_Renderer* ren, const char* text, int x, int y, SDL_Color color) {
    if (gFont == nullptr) return false;
    SDL_Surface* surf = TTF_RenderText_Blended(gFont, text, color);
    if (surf == nullptr) {
        SDL_Log("TTF render failed: %s", TTF_GetError());
        return false;
    }
    bool ok = false;
    if (SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf)) {
        const SDL_Rect dst{x, y, surf->w, surf->h};
        ok = SDL_RenderCopy(ren, tex, nullptr, &dst) == 0;
        SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
    return ok;
}

// Same as blitTextAt, but centered on (cx, cy).
bool blitTextCentered(SDL_Renderer* ren, const char* text, int cx, int cy,
                      SDL_Color color) {
    if (gFont == nullptr) return false;
    SDL_Surface* surf = TTF_RenderText_Blended(gFont, text, color);
    if (surf == nullptr) {
        SDL_Log("TTF render failed: %s", TTF_GetError());
        return false;
    }
    bool ok = false;
    if (SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf)) {
        const SDL_Rect dst{cx - surf->w / 2, cy - surf->h / 2, surf->w, surf->h};
        ok = SDL_RenderCopy(ren, tex, nullptr, &dst) == 0;
        SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
    return ok;
}

// Name label above a body.
void drawLabel(SDL_Renderer* ren, const std::string& name, double cx, double cy,
               SDL_Color color) {
    blitTextCentered(ren, name.c_str(), static_cast<int>(cx), static_cast<int>(cy), color);
}

// "pause: space   quit: escape, q   zoom: wheel_up / wheel_down"
std::string hudBindings(const InputConfig& cfg) {
    auto keyNames = [](const std::vector<SDL_Scancode>& v) {
        std::string s;
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (i) s += ", ";
            s += scancodeName(v[i]);
        }
        return s;
    };
    auto actNames = [](const std::vector<MouseAction>& v) {
        std::string s;
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (i) s += ", ";
            s += actionName(v[i]);
        }
        return s;
    };
    return "pause: " + keyNames(cfg.pauseKeys) +
           "   quit: " + keyNames(cfg.quitKeys) +
           "   zoom: " + actNames(cfg.zoomIn) + " / " + actNames(cfg.zoomOut);
}

// Two left-aligned lines in the bottom-left corner.
void drawHud(SDL_Renderer* ren, int h, const std::string& summary,
             const std::string& bindings, double zoom) {
    const int fp = fontPixelSize(h, 1);
    const SDL_Color fg{195, 205, 230, 215};
    blitTextAt(ren, summary.c_str(), 14, h - fp - 14, fg);
    blitTextAt(ren, bindings.c_str(), 14, h - 2 * fp - 18, fg);
}

// "PAUSED" in a dark box, a bit below the middle of the screen.
void drawPausedOverlay(SDL_Renderer* ren, int w, int h) {
    const int big = std::clamp(static_cast<int>(std::lround(36.0 * h / 1080.0)), 22, 80);
    const int prev = gFontPx;
    TTF_SetFontSize(gFont, big);

    int tw = 0;
    int th = 0;
    TTF_SizeText(gFont, "PAUSED", &tw, &th);
    const int padX = 22;
    const int padY = 12;
    const int boxW = tw + 2 * padX;
    const int boxH = th + 2 * padY;
    const int boxX = w / 2 - boxW / 2;
    const int boxY = h / 2 + static_cast<int>(90.0 * h / 1080.0) - boxH / 2;

    SDL_SetRenderDrawColor(ren, 10, 13, 26, 255);
    const SDL_Rect box{boxX, boxY, boxW, boxH};
    SDL_RenderFillRect(ren, &box);
    blitTextCentered(ren, "PAUSED", w / 2, boxY + boxH / 2, SDL_Color{255, 228, 130, 255});
    TTF_SetFontSize(gFont, prev);
    gFontPx = prev;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow("Solar System — fictional planets",
                                          SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          kWindowW, kWindowH, SDL_WINDOW_RESIZABLE);
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* ren = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (ren == nullptr) {
        ren = SDL_CreateRenderer(window, -1, 0);  // software fallback
    }
    if (ren == nullptr) {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    // Planet orbit data comes from planets.lua (Lua-interpreted at startup).
    const char* planetsPath = "planets.lua";
    if (argc > 1) planetsPath = argv[1];
    std::string loadErr;
    std::vector<Planet> planets = loadPlanets(planetsPath, loadErr);
    if (planets.empty()) {
        if (loadErr.empty()) loadErr = "no planets defined";
        SDL_Log("Failed to load planet data: %s", loadErr.c_str());
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    double avgPeriod = 0.0;
    for (const auto& p : planets) {
        avgPeriod += p.period;
        SDL_Log("  %-9s orbit %5.0f px  period %5.1f s", p.name.c_str(), p.orbitRadius, p.period);
        for (const auto& m : p.moons) {
            SDL_Log("      %s  orbit %4.0f px  period %4.1f s  anchor %4.0f px / %4.1f s",
                    m.name.c_str(), m.orbitRadius, m.period, m.anchorRadius, m.anchorPeriod);
        }
    }
    avgPeriod /= static_cast<double>(planets.size());
    SDL_Log("Solar-sim running: %zu planets from %s, average orbital period %.1f s",
            planets.size(), planetsPath, avgPeriod);

    // Input configuration: config.ini in the directory of the executable.
    // Created there with the default bindings if missing.
    const std::string configPath = executableDir() + "/config.ini";
    ensureDefaultConfig(configPath);

    InputConfig input;  // built-in defaults, overridden by config.ini
    std::string cfgErr;
    std::string cfgText;
    IniFile ini;
    if (!readFileText(configPath, cfgText, cfgErr) ||
        !parseIniText(cfgText, ini, cfgErr)) {
        SDL_Log("config error in %s: %s (using built-in defaults)",
                configPath.c_str(), cfgErr.c_str());
    } else {
        applyInputConfig(ini, input);
    }
    SDL_Log("Input config (%s): %s", configPath.c_str(), describeInputConfig(input).c_str());

    // On-screen text (labels / HUD / pause overlay): load the Inconsolata
    // font. If no font can be read the sim runs without any text.
    initFont(executableDir());

    std::vector<Star> stars;
    int starW = 0;
    int starH = 0;

    bool running = true;
    bool paused = false;
    double zoom = 1.0;  // zoom factor (see config.ini [zoom]), multiplied into display_scale
    auto last = std::chrono::steady_clock::now();

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_KEYDOWN:
                    if (e.key.repeat == 0) {
                        // Bindings come from config.ini ([binds] pause / quit).
                        const SDL_Scancode sc = e.key.keysym.scancode;
                        if (hasKey(input.quitKeys, sc)) {
                            running = false;
                        } else if (hasKey(input.pauseKeys, sc)) {
                            paused = !paused;
                            SDL_Log(paused ? "Paused" : "Resumed");
                        }
                    }
                    break;
                case SDL_WINDOWEVENT:
                    if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        starW = 0;  // force starfield regeneration
                    }
                    break;
                case SDL_MOUSEWHEEL: {
                    // The wheel direction is mapped to an action name and
                    // checked against the [mouse] zoom_in / zoom_out bindings.
                    const MouseAction act =
                        (e.wheel.y > 0) ? MouseAction::WheelUp
                        : (e.wheel.y < 0) ? MouseAction::WheelDown
                        : (e.wheel.x > 0) ? MouseAction::WheelRight
                        : MouseAction::WheelLeft;
                    if (hasAction(input.zoomIn, act)) {
                        zoom = std::clamp(zoom * input.zoomStep, input.zoomMin, input.zoomMax);
                    } else if (hasAction(input.zoomOut, act)) {
                        zoom = std::clamp(zoom / input.zoomStep, input.zoomMin, input.zoomMax);
                    }
                    break;
                }
                case SDL_MOUSEBUTTONDOWN: {
                    const MouseAction act = buttonToAction(e.button.button);
                    if (act != MouseAction::None) {
                        if (hasAction(input.zoomIn, act)) {
                            zoom = std::clamp(zoom * input.zoomStep, input.zoomMin, input.zoomMax);
                        } else if (hasAction(input.zoomOut, act)) {
                            zoom = std::clamp(zoom / input.zoomStep, input.zoomMin, input.zoomMax);
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
        if (!running) break;

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        dt = std::min(dt, kMaxDt);

        int w = 0;
        int h = 0;
        SDL_GetWindowSize(window, &w, &h);
        if (w <= 0 || h <= 0) { w = kWindowW; h = kWindowH; }
        display_scale = (h / 1080.0) * zoom;
        if (w != starW || h != starH) {
            makeStars(stars, w, h);
            starW = w;
            starH = h;
        }

        const int cx = w / 2;
        const int cy = h / 2;

        if (!paused) {
            for (auto& p : planets) {
                p.theta += kTwoPi * dt / p.period;

                p.trailTimer += dt;
                while (p.trailTimer >= kTrailInterval) {
                    p.trailTimer -= kTrailInterval;
                    p.trail.insert(p.trail.begin(), p.theta);
                    if (p.trail.size() > kTrailMax) p.trail.pop_back();
                }

                for (auto& m : p.moons) {
                    m.theta += kTwoPi * dt / m.period;
                    if (m.anchorRadius > 0.0) {
                        m.anchorTheta += kTwoPi * dt / m.anchorPeriod;  // the orbit itself moves
                    }

                    m.trailTimer += dt;
                    while (m.trailTimer >= kTrailInterval) {
                        m.trailTimer -= kTrailInterval;
                        m.trail.insert(m.trail.begin(), Moon::Sample{m.theta, m.anchorTheta});
                        if (m.trail.size() > kTrailMax) m.trail.pop_back();
                    }
                }
            }
        }

        SDL_SetRenderDrawColor(ren, 4, 6, 14, 255);
        SDL_RenderClear(ren);

        for (const auto& s : stars) {
            const Uint8 b = s.brightness;
            SDL_SetRenderDrawColor(ren, b, b, b, 255);
            const SDL_Rect rect{static_cast<int>(s.x), static_cast<int>(s.y), s.size, s.size};
            SDL_RenderFillRect(ren, &rect);
        }

        const SDL_Color orbit{70, 85, 120, 70};
        const SDL_Color moonOrbit{110, 130, 175, 90};
        for (const auto& p : planets) {
            drawCircleOutline(ren, cx, cy, p.orbitRadius, orbit);
        }

        for (const auto& p : planets) {
            drawTrail(ren, p, cx, cy);
        }

        drawSun(ren, cx, cy);

        for (const auto& p : planets) {
            const double px = cx + p.orbitRadius * display_scale * std::cos(p.theta);
            const double py = cy + p.orbitRadius * display_scale * std::sin(p.theta);
            drawFilledCircle(ren, px, py, p.bodyRadius, p.color);
            SDL_Color rim{255, 255, 255, 70};
            const double off = (p.bodyRadius * display_scale) / 4.0;
            drawFilledCircle(ren, px - off, py - off, p.bodyRadius * 0.35, rim);

            for (const auto& m : p.moons) {
                // The orbit itself moves: draw its guide circle at the
                // anchor's current position, then the moon's trail and body.
                const double ax = px + m.anchorRadius * display_scale * std::cos(m.anchorTheta);
                const double ay = py + m.anchorRadius * display_scale * std::sin(m.anchorTheta);
                drawCircleOutline(ren, static_cast<int>(ax), static_cast<int>(ay), m.orbitRadius, moonOrbit);

                drawMoonTrail(ren, m, px, py);

                double ox = 0.0;
                double oy = 0.0;
                moonOffset(m, ox, oy);
                drawFilledCircle(ren, px + ox, py + oy, m.bodyRadius, m.color);
            }
        }

        // On-screen text: keep the font's pixel size in step with the window
        // size and zoom, then draw the name labels, the HUD and (if paused)
        // the overlay. All of it is skipped when no font was loaded.
        if (gFont != nullptr) {
            const int want = fontPixelSize(h, zoom);
            if (gFontPx != want) {
                TTF_SetFontSize(gFont, want);
                gFontPx = want;
            }
        }

        if (gFont != nullptr) {
            const SDL_Color planetFg{235, 240, 252, 235};
            const SDL_Color moonFg{185, 196, 222, 205};
            for (const auto& p : planets) {
                const double px = cx + p.orbitRadius * display_scale * std::cos(p.theta);
                const double py = cy + p.orbitRadius * display_scale * std::sin(p.theta);
                const double above = p.bodyRadius * display_scale + 10.0 * display_scale;
                drawLabel(ren, p.name, px, py - above, planetFg);
                for (const auto& m : p.moons) {
                    double ox = 0.0;
                    double oy = 0.0;
                    moonOffset(m, ox, oy);
                    const double mabove = m.bodyRadius * display_scale + 8.0 * display_scale;
                    drawLabel(ren, m.name, px + ox, py + oy - mabove, moonFg);
                }
            }
        }

        if (gFont != nullptr) {
            const std::string hudSummary = "solar-sim  ·  " + std::to_string(planets.size()) +
                " planets  ·  avg period " + fmtNum(avgPeriod) + " s  ·  zoom " +
                std::to_string(static_cast<int>(std::lround(zoom * 100.0))) + "%";
            drawHud(ren, h, hudSummary, hudBindings(input), 1);
        }

        if (paused && gFont != nullptr) {
            drawPausedOverlay(ren, w, h);
        }

        SDL_RenderPresent(ren);
        SDL_Delay(4);  // avoid a busy loop when vsync is unavailable
    }

    if (gFont != nullptr) {
        TTF_CloseFont(gFont);
        gFont = nullptr;
    }
    if (gTtfInited) TTF_Quit();

    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
