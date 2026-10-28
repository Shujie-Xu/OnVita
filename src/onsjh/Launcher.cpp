/* -*- C++ -*-
 *
 *  Launcher.cpp - game list shown when OnVita starts without a game
 *
 *  Copyright (C) 2026 OnVita contributors
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "Launcher.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <algorithm>
#include <psp2/apputil.h>
#include <psp2/system_param.h>

namespace {

const int SCREEN_W = 960, SCREEN_H = 544;
const int HEADER_H = 56, FOOTER_H = 44, ROW_H = 54, MARGIN = 24, ICON_SIZE = 44;
const int LIST_TOP = HEADER_H + 8, ROWS = (SCREEN_H - LIST_TOP - FOOTER_H) / ROW_H;
const int PANEL_W = 600, PANEL_TITLE_H = 64, VALUE_W = 220;
const Uint32 REPEAT_DELAY = 400, REPEAT_INTERVAL = 80;

const SDL_Color TEXT = {0xe8, 0xea, 0xed, 0xff}, DIM = {0x8a, 0x91, 0x9c, 0xff};
const SDL_Color BACKGROUND = {0x16, 0x18, 0x1d, 0xff}, BAR = {0x20, 0x24, 0x2c, 0xff};
const SDL_Color ACCENT = {0x2f, 0x6f, 0xd0, 0xff}, SHADE = {0x00, 0x00, 0x00, 0xa0};

// The script names the engine looks for; a folder holding one of them is a game.
const char *const SCRIPTS[] = {"0.txt", "00.txt", "nscr_sec.dat", "nscript.___", "nscript.dat", "onscript.nt2", "onscript.nt3"};

struct Choice { const char *name, *args; };
struct Option { const char *name; std::vector<Choice> choices; };

// The first choice of each option is the engine default and adds no arguments.
const std::vector<Option> OPTIONS = {
    {"画面", {{"保持比例", ""}, {"拉伸全屏", "--fullscreen"}}},
    {"文字", {{"阴影", ""}, {"描边", "--render-font-outline"}}},
    {"脚本编码", {{"GBK", ""}, {"Shift-JIS", "--enc:sjis"}}},
    {"触摸", {{"前面板", ""}, {"前后面板", "--touch both"}, {"关闭", "--touch off"}}},
};

enum Action { NONE, UP, DOWN, LEFT, RIGHT, PAGE_UP, PAGE_DOWN, CONFIRM, CANCEL, MENU };

std::vector<std::string> split(const std::string &s)
{
    const char *space = " \t\r\n";
    std::vector<std::string> words;
    for (size_t i = s.find_first_not_of(space); i != std::string::npos; i = s.find_first_not_of(space, i)){
        size_t end = s.find_first_of(space, i);
        words.push_back(s.substr(i, end - i));
        i = end;
    }
    return words;
}

// A game's ons_args, split into the launcher's options and the arguments it leaves alone.
struct Settings {
    std::vector<int> choice = std::vector<int>(OPTIONS.size());
    std::vector<std::string> others;

    static Settings load(const std::string &file)
    {
        std::string text;
        if (FILE *fp = fopen(file.c_str(), "r")){
            char buf[256];
            for (size_t n; (n = fread(buf, 1, sizeof(buf), fp)) > 0; ) text.append(buf, n);
            fclose(fp);
        }
        Settings settings;
        settings.others = split(text);
        for (size_t i = 0; i < OPTIONS.size(); i++){
            for (size_t c = 1; c < OPTIONS[i].choices.size(); c++){
                std::vector<std::string> args = split(OPTIONS[i].choices[c].args);
                auto found = std::search(settings.others.begin(), settings.others.end(), args.begin(), args.end());
                if (found == settings.others.end()) continue;
                settings.others.erase(found, found + args.size());
                settings.choice[i] = c;
                break;
            }
        }
        return settings;
    }

    void save(const std::string &file) const
    {
        std::string text;
        for (const std::string &arg : others) text += arg + " ";
        for (size_t i = 0; i < OPTIONS.size(); i++)
            if (choice[i]) text += std::string(OPTIONS[i].choices[choice[i]].args) + " ";
        if (text.empty()){
            remove(file.c_str());
            return;
        }
        text.back() = '\n';
        if (FILE *fp = fopen(file.c_str(), "w")){
            fputs(text.c_str(), fp);
            fclose(fp);
        }
    }
};

struct Text {
    SDL_Texture *texture = nullptr;
    int w = 0, h = 0;
};

struct Game {
    Game(const std::string &dir, const std::string &name, int root) : dir(dir), name(name), root(root) {}
    std::string dir, name;
    int root;
    Text label;
    SDL_Texture *icon = nullptr;
    bool icon_loaded = false;
};

bool isGame(const std::string &dir)
{
    struct stat st;
    for (const char *script : SCRIPTS)
        if (stat((dir + "/" + script).c_str(), &st) == 0) return true;
    return false;
}

bool enterIsCross()
{
    SceAppUtilInitParam init = {};
    SceAppUtilBootParam boot = {};
    sceAppUtilInit(&init, &boot);
    int button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &button);
    return button == SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
}

class Launcher {
public:
    Launcher(const std::vector<std::string> &dirs, const char *font_file);
    ~Launcher();
    std::string run();

private:
    Action buttonAction(Uint8 button) const;
    bool act(Action action);
    bool tap(int x, int y);
    void select(int index);
    void cycle(int step);
    void openSettings();
    void closeSettings();
    std::string settingsFile() const { return games[selected].dir + "/ons_args"; }

    void draw();
    void drawSettings();
    Text text(TTF_Font *font, const std::string &str, SDL_Color color);
    SDL_Texture *loadIcon(const std::string &file);
    void blit(const Text &t, int x, int y, int max_w = SCREEN_W);
    void fill(const SDL_Rect &rect, SDL_Color color);
    static SDL_Rect panel();

    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_Font *title_font, *font, *small_font;
    std::vector<SDL_Texture*> textures;
    bool enter_cross;

    Text title, version, list_hint, settings_hint, empty, empty_hint, less, greater;
    std::vector<Text> roots, option_names;
    std::vector<std::vector<Text>> choice_names;

    std::vector<Game> games;
    int selected = 0, top = 0;

    bool editing = false;
    int option = 0;
    Settings settings;
    std::vector<int> saved_choice;
};

Launcher::Launcher(const std::vector<std::string> &dirs, const char *font_file)
{
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK);
    SDL_JoystickOpen(0);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    window = SDL_CreateWindow("OnVita", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    TTF_Init();
    title_font = TTF_OpenFont(font_file, 30);
    font = TTF_OpenFont(font_file, 24);
    small_font = TTF_OpenFont(font_file, 18);
    if (!font) SDL_Log("can't open font file %s: %s", font_file, TTF_GetError());

    enter_cross = enterIsCross();
    list_hint = text(small_font, std::string(enter_cross ? "×" : "○") + " 开始游戏    △ 游戏设置    L / R 翻页", DIM);
    settings_hint = text(small_font, "↑↓ 选择    ←→ 更改    △ 返回", DIM);
    title = text(title_font, "OnVita", TEXT);
    version = text(small_font, "v" ONVITA_VERSION, DIM);
    empty = text(font, "没有找到游戏", TEXT);
    empty_hint = text(small_font, "请把游戏文件夹放到 " + dirs.front() + "/ 下", DIM);
    less = text(font, "<", DIM);
    greater = text(font, ">", DIM);
    for (const Option &opt : OPTIONS){
        option_names.push_back(text(font, opt.name, TEXT));
        choice_names.emplace_back();
        for (const Choice &choice : opt.choices) choice_names.back().push_back(text(font, choice.name, TEXT));
    }

    for (size_t r = 0; r < dirs.size(); r++){
        roots.push_back(text(small_font, dirs[r].substr(0, dirs[r].find(':')), DIM));
        DIR *dir = opendir(dirs[r].c_str());
        if (!dir) continue;
        while (struct dirent *entry = readdir(dir)){
            std::string name = entry->d_name, path = dirs[r] + "/" + name;
            if (name[0] != '.' && isGame(path)) games.emplace_back(path, name, r);
        }
        closedir(dir);
    }
    std::sort(games.begin(), games.end(), [](const Game &a, const Game &b){ return a.name < b.name; });
}

Launcher::~Launcher()
{
    for (SDL_Texture *texture : textures) SDL_DestroyTexture(texture);
    for (TTF_Font *f : {title_font, font, small_font})
        if (f) TTF_CloseFont(f);
    TTF_Quit();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

std::string Launcher::run()
{
    Action held = NONE; // repeated while its button stays down
    Uint32 repeat_at = 0;
    bool redraw = true;
    for (;;){
        if (redraw) draw();
        redraw = true;

        SDL_Event event;
        int wait = held == NONE ? -1 : std::max(0, (int)(repeat_at - SDL_GetTicks()));
        if (!SDL_WaitEventTimeout(&event, wait)){
            repeat_at = SDL_GetTicks() + REPEAT_INTERVAL;
            if (act(held)) return games[selected].dir;
            continue;
        }
        switch (event.type){
        case SDL_QUIT:
            return std::string();
        case SDL_JOYBUTTONDOWN: {
            Action action = buttonAction(event.jbutton.button);
            if (action == UP || action == DOWN || action == PAGE_UP || action == PAGE_DOWN){
                held = action;
                repeat_at = SDL_GetTicks() + REPEAT_DELAY;
            }
            if (act(action)) return games[selected].dir;
            break;
        }
        case SDL_JOYBUTTONUP:
            if (buttonAction(event.jbutton.button) == held) held = NONE;
            redraw = false;
            break;
        case SDL_FINGERDOWN:
            if (SDL_GetTouchDeviceType(event.tfinger.touchId) == SDL_TOUCH_DEVICE_DIRECT &&
                tap(event.tfinger.x * SCREEN_W, event.tfinger.y * SCREEN_H))
                return games[selected].dir;
            break;
        case SDL_WINDOWEVENT:
            break;
        default:
            redraw = false;
        }
    }
}

// SDL numbers the Vita buttons triangle, circle, cross, square, L, R, down, left, up, right, select, start.
Action Launcher::buttonAction(Uint8 button) const
{
    switch (button){
    case 0: return MENU;
    case 1: return enter_cross ? CANCEL : CONFIRM;
    case 2: return enter_cross ? CONFIRM : CANCEL;
    case 4: return PAGE_UP;
    case 5: return PAGE_DOWN;
    case 6: return DOWN;
    case 7: return LEFT;
    case 8: return UP;
    case 9: return RIGHT;
    case 11: return CONFIRM;
    default: return NONE;
    }
}

// Returns true when the selected game should start.
bool Launcher::act(Action action)
{
    if (editing){
        int n = OPTIONS.size();
        switch (action){
        case UP: option = (option + n - 1) % n; break;
        case DOWN: option = (option + 1) % n; break;
        case LEFT: cycle(-1); break;
        case RIGHT: case CONFIRM: cycle(1); break;
        case CANCEL: case MENU: closeSettings(); break;
        default: break;
        }
        return false;
    }
    switch (action){
    case UP: select(selected - 1); break;
    case DOWN: select(selected + 1); break;
    case PAGE_UP: select(selected - ROWS); break;
    case PAGE_DOWN: select(selected + ROWS); break;
    case CONFIRM: return !games.empty();
    case MENU: if (!games.empty()) openSettings(); break;
    default: break;
    }
    return false;
}

// A tap selects a game and a second tap on it starts it; in the settings, a tap
// changes an option and a tap outside the panel closes it.
bool Launcher::tap(int x, int y)
{
    if (editing){
        SDL_Rect p = panel();
        int row = y - p.y - PANEL_TITLE_H;
        if (x < p.x || x >= p.x + p.w || y < p.y || y >= p.y + p.h) closeSettings();
        else if (row >= 0 && row / ROW_H < (int)OPTIONS.size()){
            option = row / ROW_H;
            cycle(1);
        }
        return false;
    }
    int row = y - LIST_TOP, index = top + row / ROW_H;
    if (row < 0 || row >= ROWS * ROW_H || index >= (int)games.size()) return false;
    if (index == selected) return true;
    selected = index;
    return false;
}

void Launcher::select(int index)
{
    selected = std::max(0, std::min(index, (int)games.size() - 1));
    top = std::max(std::min(top, selected), selected - ROWS + 1);
}

void Launcher::cycle(int step)
{
    int n = OPTIONS[option].choices.size();
    settings.choice[option] = (settings.choice[option] + step + n) % n;
}

void Launcher::openSettings()
{
    settings = Settings::load(settingsFile());
    saved_choice = settings.choice;
    option = 0;
    editing = true;
}

void Launcher::closeSettings()
{
    if (settings.choice != saved_choice) settings.save(settingsFile());
    editing = false;
}

void Launcher::draw()
{
    fill({0, 0, SCREEN_W, SCREEN_H}, BACKGROUND);
    fill({0, 0, SCREEN_W, HEADER_H}, BAR);
    blit(title, MARGIN, (HEADER_H - title.h) / 2);
    blit(version, SCREEN_W - MARGIN - version.w, (HEADER_H - version.h) / 2);

    if (games.empty()){
        blit(empty, (SCREEN_W - empty.w) / 2, SCREEN_H / 2 - empty.h);
        blit(empty_hint, (SCREEN_W - empty_hint.w) / 2, SCREEN_H / 2 + 8);
    }
    for (int i = top; i < std::min(top + ROWS, (int)games.size()); i++){
        Game &game = games[i];
        int y = LIST_TOP + (i - top) * ROW_H, mid = y + (ROW_H - 4) / 2;
        if (i == selected) fill({MARGIN / 2, y, SCREEN_W - MARGIN, ROW_H - 4}, ACCENT);

        if (!game.icon_loaded){
            game.icon = loadIcon(game.dir + "/icon.png");
            game.icon_loaded = true;
        }
        SDL_Rect icon = {MARGIN, mid - ICON_SIZE / 2, ICON_SIZE, ICON_SIZE};
        if (game.icon) SDL_RenderCopy(renderer, game.icon, NULL, &icon);
        else fill(icon, BAR);

        if (!game.label.texture) game.label = text(font, game.name, TEXT);
        const Text &root = roots[game.root];
        int name_x = icon.x + ICON_SIZE + 16, root_x = SCREEN_W - MARGIN - root.w;
        blit(game.label, name_x, mid - game.label.h / 2, root_x - MARGIN - name_x);
        blit(root, root_x, mid - root.h / 2);
    }
    if ((int)games.size() > ROWS){
        int track = ROWS * ROW_H, thumb = std::max(24, track * ROWS / (int)games.size());
        fill({SCREEN_W - 6, LIST_TOP + (track - thumb) * top / ((int)games.size() - ROWS), 3, thumb}, DIM);
    }
    fill({0, SCREEN_H - FOOTER_H, SCREEN_W, FOOTER_H}, BAR);
    blit(list_hint, MARGIN, SCREEN_H - FOOTER_H + (FOOTER_H - list_hint.h) / 2);

    if (editing) drawSettings();
    SDL_RenderPresent(renderer);
}

void Launcher::drawSettings()
{
    fill({0, 0, SCREEN_W, SCREEN_H}, SHADE);
    SDL_Rect p = panel();
    fill(p, BAR);
    const Text &name = games[selected].label;
    blit(name, p.x + MARGIN, p.y + (PANEL_TITLE_H - name.h) / 2, p.w - 2 * MARGIN);

    int right = p.x + p.w - MARGIN;
    for (int i = 0; i < (int)OPTIONS.size(); i++){
        int y = p.y + PANEL_TITLE_H + i * ROW_H, mid = y + (ROW_H - 4) / 2;
        if (i == option) fill({p.x + MARGIN / 2, y, p.w - MARGIN, ROW_H - 4}, ACCENT);
        const Text &value = choice_names[i][settings.choice[i]];
        blit(option_names[i], p.x + MARGIN, mid - option_names[i].h / 2);
        blit(less, right - VALUE_W, mid - less.h / 2);
        blit(value, right - (VALUE_W + value.w) / 2, mid - value.h / 2);
        blit(greater, right - greater.w, mid - greater.h / 2);
    }
    blit(settings_hint, p.x + MARGIN, p.y + p.h - FOOTER_H + (FOOTER_H - settings_hint.h) / 2);
}

Text Launcher::text(TTF_Font *font, const std::string &str, SDL_Color color)
{
    Text t;
    SDL_Surface *surface = font ? TTF_RenderUTF8_Blended(font, str.c_str(), color) : NULL;
    if (!surface) return t;
    t.texture = SDL_CreateTextureFromSurface(renderer, surface);
    t.w = surface->w;
    t.h = surface->h;
    SDL_FreeSurface(surface);
    textures.push_back(t.texture);
    return t;
}

SDL_Texture *Launcher::loadIcon(const std::string &file)
{
    SDL_Surface *surface = IMG_Load(file.c_str());
    if (!surface) return NULL;
    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    textures.push_back(texture);
    return texture;
}

void Launcher::blit(const Text &t, int x, int y, int max_w)
{
    SDL_Rect src = {0, 0, std::min(t.w, max_w), t.h}, dst = {x, y, src.w, t.h};
    SDL_RenderCopy(renderer, t.texture, &src, &dst);
}

void Launcher::fill(const SDL_Rect &rect, SDL_Color color)
{
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer, &rect);
}

SDL_Rect Launcher::panel()
{
    int h = PANEL_TITLE_H + OPTIONS.size() * ROW_H + FOOTER_H;
    return {(SCREEN_W - PANEL_W) / 2, (SCREEN_H - h) / 2, PANEL_W, h};
}

}

std::string runLauncher(const std::vector<std::string> &roots, const char *font_file)
{
    return Launcher(roots, font_file).run();
}
