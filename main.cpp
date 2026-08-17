// solar-sim — a 2D solar system with fictional planets (SDL2)
//
// The sun is locked at the center of the window. Each planet orbits on a
// circle scaled to the window size, leaving a fading motion trail behind it.
//
// Planet orbit information (radius, period, start angle, size, color) is
// stored in planets.lua and interpreted by the embedded Lua interpreter at
// startup; an alternative script may be passed as the first CLI argument.
//
// Controls: Space = pause/resume, mouse wheel = zoom, Esc or Q = quit.

#include <SDL2/SDL.h>

#include <lua.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr int kWindowW = 1920;
constexpr int kWindowH = 1080;
constexpr int kSunRadius = 34;
double display_scale = 1;
constexpr std::size_t kTrailMax = 150;            // trail points kept per planet
constexpr double kTrailInterval = 1.0 / 30.0;     // seconds between trail samples
constexpr double kMaxDt = 0.1;                    // clamp frame dt (s)

struct Planet {
    std::string name;
    double orbitRadius;  // reference px from the sun (scaled by window)
    double period;       // seconds per revolution
    double theta;        // current angle (rad)
    double bodyRadius;   // reference px (scaled by window)
    SDL_Color color;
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
// Reads one required numeric field from the planet table on top of the stack
// (which must be at `tableIdx`).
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

        lua_getfield(L, -1, "color");
        if (!lua_istable(L, -1)) {
            err = where + "'color' is missing or not a table";
            lua_close(L);
            return planets;
        }
        Uint8 channels[3];
        for (int k = 0; k < 3; ++k) {
            lua_geti(L, -1, k + 1);
            if (!lua_isnumber(L, -1)) {
                err = where + "'color' needs 3 numeric channels";
                lua_close(L);
                return planets;
            }
            int v = static_cast<int>(lua_tonumber(L, -1));
            if (v < 0 || v > 255) {
                err = where + "'color' channels must be in 0..255";
                lua_close(L);
                return planets;
            }
            channels[k] = static_cast<Uint8>(v);
            lua_pop(L, 1);
        }
        p.color.r = channels[0];
        p.color.g = channels[1];
        p.color.b = channels[2];
        p.color.a = 255;
        lua_pop(L, 1);  // pop the color table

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
    }
    avgPeriod /= static_cast<double>(planets.size());
    SDL_Log("Solar-sim running: %zu planets from %s, average orbital period %.1f s",
            planets.size(), planetsPath, avgPeriod);

    std::vector<Star> stars;
    int starW = 0;
    int starH = 0;

    bool running = true;
    bool paused = false;
    double zoom = 1.0;  // mouse-wheel zoom, multiplied into display_scale
    auto last = std::chrono::steady_clock::now();

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_KEYDOWN:
                    if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_q) {
                        running = false;
                    } else if (e.key.keysym.sym == SDLK_SPACE) {
                        paused = !paused;
                        SDL_Log(paused ? "Paused" : "Resumed");
                    }
                    break;
                case SDL_WINDOWEVENT:
                    if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        starW = 0;  // force starfield regeneration
                    }
                    break;
                case SDL_MOUSEWHEEL:
                    // Scroll wheel zooms the whole scene in/out (multiplicative).
                    if (e.wheel.y > 0) zoom *= 1.15;
                    else if (e.wheel.y < 0) zoom /= 1.15;
                    zoom = std::clamp(zoom, 0.25, 4.0);
                    break;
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
        }

        SDL_RenderPresent(ren);
        SDL_Delay(4);  // avoid a busy loop when vsync is unavailable
    }

    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
