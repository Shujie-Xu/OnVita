/* -*- C++ -*-
 *
 *  Launcher.cpp - OnVita's own screens: the game list and the return prompt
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

const char *const FONT_FILE = "app0:default.ttf";
const std::string SETTINGS_FILE = "ux0:data/OnVita/settings.txt";

const int SCREEN_W = 960, SCREEN_H = 544;
const int HEADER_H = 56, FOOTER_H = 44, ROW_H = 54, MARGIN = 24, ICON_SIZE = 44;
const int LIST_TOP = HEADER_H + 8, ROWS = (SCREEN_H - LIST_TOP - FOOTER_H) / ROW_H;
const int PANEL_W = 600, PANEL_TITLE_H = 64, VALUE_W = 220;
const int PROMPT_W = 520, PROMPT_H = 200, BUTTON_H = 52;
const Uint32 REPEAT_DELAY = 400, REPEAT_INTERVAL = 80;

const SDL_Color TEXT = {0xe8, 0xea, 0xed, 0xff}, DIM = {0x8a, 0x91, 0x9c, 0xff};
const SDL_Color BACKGROUND = {0x16, 0x18, 0x1d, 0xff}, BAR = {0x20, 0x24, 0x2c, 0xff};
const SDL_Color ACCENT = {0x2f, 0x6f, 0xd0, 0xff}, SHADE = {0x00, 0x00, 0x00, 0xa0};

// SDL numbers the Vita buttons triangle, circle, cross, square, L, R, down, left, up, right, select, start.
enum Button { TRIANGLE, CIRCLE, CROSS, SQUARE, LTRIGGER, RTRIGGER, DPAD_DOWN, DPAD_LEFT, DPAD_UP, DPAD_RIGHT, SELECT, START };

// The script names the engine looks for; a folder holding one of them is a game.
const char *const SCRIPTS[] = {"0.txt", "00.txt", "nscr_sec.dat", "nscript.___", "nscript.dat", "onscript.nt2", "onscript.nt3"};

struct Choice { const char *name, *args; };
struct Option { const char *name; std::vector<Choice> choices; };

// The first choice of each option is the default and adds no arguments.
const std::vector<Option> GAME_OPTIONS = {
    {"画面", {{"保持比例", ""}, {"拉伸全屏", "--fullscreen"}}},
    {"文字", {{"阴影", ""}, {"描边", "--render-font-outline"}}},
    {"脚本编码", {{"GBK", ""}, {"Shift-JIS", "--enc:sjis"}}},
    {"触摸", {{"前面板", ""}, {"前后面板", "--touch both"}, {"关闭", "--touch off"}}},
};
const std::vector<Option> GLOBAL_OPTIONS = {
    {"确认键", {{"跟随系统", ""}, {"○", "--confirm circle"}, {"×", "--confirm cross"}}},
};

enum Action { NONE, UP, DOWN, LEFT, RIGHT, PAGE_UP, PAGE_DOWN, CONFIRM, CANCEL, MENU, SETTINGS };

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

// A settings file, split into the choices of its options and the arguments it leaves alone.
struct Settings {
    std::vector<int> choice;
    std::vector<std::string> others;

    static Settings load(const std::string &file, const std::vector<Option> &options)
    {
        std::string text;
        if (FILE *fp = fopen(file.c_str(), "r")){
            char buf[256];
            for (size_t n; (n = fread(buf, 1, sizeof(buf), fp)) > 0; ) text.append(buf, n);
            fclose(fp);
        }
        Settings settings;
        settings.choice.resize(options.size());
        settings.others = split(text);
        for (size_t i = 0; i < options.size(); i++){
            for (size_t c = 1; c < options[i].choices.size(); c++){
                std::vector<std::string> args = split(options[i].choices[c].args);
                auto found = std::search(settings.others.begin(), settings.others.end(), args.begin(), args.end());
                if (found == settings.others.end()) continue;
                settings.others.erase(found, found + args.size());
                settings.choice[i] = c;
                break;
            }
        }
        return settings;
    }

    void save(const std::string &file, const std::vector<Option> &options) const
    {
        std::string text;
        for (const std::string &arg : others) text += arg + " ";
        for (size_t i = 0; i < options.size(); i++)
            if (choice[i]) text += std::string(options[i].choices[choice[i]].args) + " ";
        if (text.empty()){
            remove(file.c_str());
            return;
        }
        text.back() = '\n';
        mkdir(file.substr(0, file.rfind('/')).c_str(), 0777); // OnVita's own folder may not exist yet
        if (FILE *fp = fopen(file.c_str(), "w")){
            fputs(text.c_str(), fp);
            fclose(fp);
        }
    }
};

bool systemConfirmIsCross()
{
    SceAppUtilInitParam init = {};
    SceAppUtilBootParam boot = {};
    sceAppUtilInit(&init, &boot);
    int button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &button);
    return button == SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
}

// The confirm button chosen in OnVita's settings, which by default follows the system.
bool confirmIsCross(const Settings &global)
{
    switch (global.choice[0]){
    case 1: return false;
    case 2: return true;
    default: return systemConfirmIsCross();
    }
}

bool contains(const SDL_Rect &rect, int x, int y)
{
    return x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h;
}

struct Text {
    SDL_Texture *texture = nullptr;
    int w = 0, h = 0;
};

// Draws boxes, images and text into a renderer; owns every texture it makes.
class Canvas {
public:
    enum Size { TITLE, NORMAL, SMALL };

    explicit Canvas(SDL_Renderer *renderer) : renderer(renderer)
    {
        TTF_Init();
        const int sizes[] = {30, 24, 18};
        for (int i = 0; i < 3; i++) fonts[i] = TTF_OpenFont(FONT_FILE, sizes[i]);
        if (!fonts[NORMAL]) SDL_Log("can't open font file %s: %s", FONT_FILE, TTF_GetError());
    }

    ~Canvas()
    {
        for (SDL_Texture *texture : textures) SDL_DestroyTexture(texture);
        for (TTF_Font *font : fonts)
            if (font) TTF_CloseFont(font);
        TTF_Quit();
    }

    Text text(Size size, const std::string &str, SDL_Color color)
    {
        Text t;
        SDL_Surface *surface = fonts[size] ? TTF_RenderUTF8_Blended(fonts[size], str.c_str(), color) : NULL;
        if (!surface) return t;
        t.texture = keep(SDL_CreateTextureFromSurface(renderer, surface));
        t.w = surface->w;
        t.h = surface->h;
        SDL_FreeSurface(surface);
        return t;
    }

    SDL_Texture *image(const std::string &file)
    {
        SDL_Surface *surface = IMG_Load(file.c_str());
        if (!surface) return NULL;
        SDL_Texture *texture = keep(SDL_CreateTextureFromSurface(renderer, surface));
        SDL_FreeSurface(surface);
        return texture;
    }

    void blit(const Text &t, int x, int y, int max_w = SCREEN_W)
    {
        SDL_Rect src = {0, 0, std::min(t.w, max_w), t.h}, dst = {x, y, src.w, t.h};
        SDL_RenderCopy(renderer, t.texture, &src, &dst);
    }

    void center(const Text &t, const SDL_Rect &rect)
    {
        blit(t, rect.x + (rect.w - t.w) / 2, rect.y + (rect.h - t.h) / 2, rect.w);
    }

    void fill(const SDL_Rect &rect, SDL_Color color)
    {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
        SDL_RenderFillRect(renderer, &rect);
    }

    SDL_Renderer *const renderer;

private:
    SDL_Texture *keep(SDL_Texture *texture)
    {
        if (texture) textures.push_back(texture);
        return texture;
    }

    TTF_Font *fonts[3];
    std::vector<SDL_Texture*> textures;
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

// The launcher's window, made before and destroyed after everything drawn in it.
struct Window {
    Window()
    {
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK);
        SDL_JoystickOpen(0);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        window = SDL_CreateWindow("OnVita", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    }

    ~Window()
    {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
    }

    SDL_Window *window;
    SDL_Renderer *renderer;
};

// A settings panel: its options, with their names drawn once.
struct Panel {
    Panel(Canvas &canvas, const std::vector<Option> &options) : options(options)
    {
        for (const Option &opt : options){
            names.push_back(canvas.text(Canvas::NORMAL, opt.name, TEXT));
            values.emplace_back();
            for (const Choice &choice : opt.choices) values.back().push_back(canvas.text(Canvas::NORMAL, choice.name, TEXT));
        }
    }

    SDL_Rect rect() const
    {
        int h = PANEL_TITLE_H + options.size() * ROW_H + FOOTER_H;
        return {(SCREEN_W - PANEL_W) / 2, (SCREEN_H - h) / 2, PANEL_W, h};
    }

    const std::vector<Option> &options;
    std::vector<Text> names;
    std::vector<std::vector<Text>> values;
};

class Launcher {
public:
    explicit Launcher(const std::vector<std::string> &dirs);
    std::vector<std::string> run();

private:
    std::vector<std::string> gameArgs() const;
    Action buttonAction(Uint8 button) const;
    bool act(Action action);
    bool tap(int x, int y);
    void select(int index);
    void cycle(int step);
    void openPanel(Panel &p, const std::string &file, const Text &title);
    void closePanel();

    void draw();
    void drawPanel();

    Window window;
    Canvas canvas;
    bool confirm_cross;

    Text title, version, list_hints[2], panel_hint, empty, empty_hint, less, greater, settings_title;
    std::vector<Text> roots;
    Panel game_panel, global_panel;

    std::vector<Game> games;
    int selected = 0, top = 0;

    Panel *panel = nullptr; // the open settings panel, if any
    std::string panel_file;
    Text panel_title;
    int option = 0;
    Settings settings;
    std::vector<int> saved_choice;
};

Launcher::Launcher(const std::vector<std::string> &dirs)
    : canvas(window.renderer), game_panel(canvas, GAME_OPTIONS), global_panel(canvas, GLOBAL_OPTIONS)
{
    confirm_cross = confirmIsCross(Settings::load(SETTINGS_FILE, GLOBAL_OPTIONS));
    for (int cross = 0; cross < 2; cross++)
        list_hints[cross] = canvas.text(Canvas::SMALL, std::string(cross ? "×" : "○") + " 开始游戏    △ 游戏设置    START 设置    L / R 翻页", DIM);
    panel_hint = canvas.text(Canvas::SMALL, "↑↓ 选择    ←→ 更改    △ 返回", DIM);
    title = canvas.text(Canvas::TITLE, "OnVita", TEXT);
    version = canvas.text(Canvas::SMALL, "v" ONVITA_VERSION, DIM);
    empty = canvas.text(Canvas::NORMAL, "没有找到游戏", TEXT);
    empty_hint = canvas.text(Canvas::SMALL, "请把游戏文件夹放到 " + dirs.front() + "/ 下", DIM);
    less = canvas.text(Canvas::NORMAL, "<", DIM);
    greater = canvas.text(Canvas::NORMAL, ">", DIM);
    settings_title = canvas.text(Canvas::NORMAL, "设置", TEXT);

    for (size_t r = 0; r < dirs.size(); r++){
        roots.push_back(canvas.text(Canvas::SMALL, dirs[r].substr(0, dirs[r].find(':')), DIM));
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

std::vector<std::string> Launcher::run()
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
            if (act(held)) return gameArgs();
            continue;
        }
        switch (event.type){
        case SDL_QUIT:
            return {};
        case SDL_JOYBUTTONDOWN: {
            Action action = buttonAction(event.jbutton.button);
            if (action == UP || action == DOWN || action == PAGE_UP || action == PAGE_DOWN){
                held = action;
                repeat_at = SDL_GetTicks() + REPEAT_DELAY;
            }
            if (act(action)) return gameArgs();
            break;
        }
        case SDL_JOYBUTTONUP:
            if (buttonAction(event.jbutton.button) == held) held = NONE;
            redraw = false;
            break;
        case SDL_FINGERDOWN:
            if (SDL_GetTouchDeviceType(event.tfinger.touchId) == SDL_TOUCH_DEVICE_DIRECT &&
                tap(event.tfinger.x * SCREEN_W, event.tfinger.y * SCREEN_H))
                return gameArgs();
            break;
        case SDL_WINDOWEVENT:
            break;
        default:
            redraw = false;
        }
    }
}

std::vector<std::string> Launcher::gameArgs() const
{
    std::vector<std::string> args = {"--root", games[selected].dir};
    if (confirm_cross) args.insert(args.end(), {"--confirm", "cross"});
    return args;
}

Action Launcher::buttonAction(Uint8 button) const
{
    switch (button){
    case TRIANGLE: return MENU;
    case CIRCLE: return confirm_cross ? CANCEL : CONFIRM;
    case CROSS: return confirm_cross ? CONFIRM : CANCEL;
    case LTRIGGER: return PAGE_UP;
    case RTRIGGER: return PAGE_DOWN;
    case DPAD_DOWN: return DOWN;
    case DPAD_LEFT: return LEFT;
    case DPAD_UP: return UP;
    case DPAD_RIGHT: return RIGHT;
    case START: return SETTINGS;
    default: return NONE;
    }
}

// Returns true when the selected game should start.
bool Launcher::act(Action action)
{
    if (panel){
        int n = panel->options.size();
        switch (action){
        case UP: option = (option + n - 1) % n; break;
        case DOWN: option = (option + 1) % n; break;
        case LEFT: cycle(-1); break;
        case RIGHT: case CONFIRM: cycle(1); break;
        case CANCEL: case MENU: case SETTINGS: closePanel(); break;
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
    case MENU:
        if (!games.empty()) openPanel(game_panel, games[selected].dir + "/ons_args", games[selected].label);
        break;
    case SETTINGS: openPanel(global_panel, SETTINGS_FILE, settings_title); break;
    default: break;
    }
    return false;
}

// A tap selects a game and a second tap on it starts it; in a settings panel, a
// tap changes an option and a tap outside the panel closes it.
bool Launcher::tap(int x, int y)
{
    if (panel){
        SDL_Rect p = panel->rect();
        int row = y - p.y - PANEL_TITLE_H;
        if (!contains(p, x, y)) closePanel();
        else if (row >= 0 && row / ROW_H < (int)panel->options.size()){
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
    int n = panel->options[option].choices.size();
    settings.choice[option] = (settings.choice[option] + step + n) % n;
}

void Launcher::openPanel(Panel &p, const std::string &file, const Text &title)
{
    panel = &p;
    panel_file = file;
    panel_title = title;
    settings = Settings::load(file, p.options);
    saved_choice = settings.choice;
    option = 0;
}

void Launcher::closePanel()
{
    if (settings.choice != saved_choice){
        settings.save(panel_file, panel->options);
        if (panel == &global_panel) confirm_cross = confirmIsCross(settings);
    }
    panel = nullptr;
}

void Launcher::draw()
{
    canvas.fill({0, 0, SCREEN_W, SCREEN_H}, BACKGROUND);
    canvas.fill({0, 0, SCREEN_W, HEADER_H}, BAR);
    canvas.blit(title, MARGIN, (HEADER_H - title.h) / 2);
    canvas.blit(version, SCREEN_W - MARGIN - version.w, (HEADER_H - version.h) / 2);

    if (games.empty()){
        canvas.blit(empty, (SCREEN_W - empty.w) / 2, SCREEN_H / 2 - empty.h);
        canvas.blit(empty_hint, (SCREEN_W - empty_hint.w) / 2, SCREEN_H / 2 + 8);
    }
    for (int i = top; i < std::min(top + ROWS, (int)games.size()); i++){
        Game &game = games[i];
        int y = LIST_TOP + (i - top) * ROW_H, mid = y + (ROW_H - 4) / 2;
        if (i == selected) canvas.fill({MARGIN / 2, y, SCREEN_W - MARGIN, ROW_H - 4}, ACCENT);

        if (!game.icon_loaded){
            game.icon = canvas.image(game.dir + "/icon.png");
            game.icon_loaded = true;
        }
        SDL_Rect icon = {MARGIN, mid - ICON_SIZE / 2, ICON_SIZE, ICON_SIZE};
        if (game.icon) SDL_RenderCopy(canvas.renderer, game.icon, NULL, &icon);
        else canvas.fill(icon, BAR);

        if (!game.label.texture) game.label = canvas.text(Canvas::NORMAL, game.name, TEXT);
        const Text &root = roots[game.root];
        int name_x = icon.x + ICON_SIZE + 16, root_x = SCREEN_W - MARGIN - root.w;
        canvas.blit(game.label, name_x, mid - game.label.h / 2, root_x - MARGIN - name_x);
        canvas.blit(root, root_x, mid - root.h / 2);
    }
    if ((int)games.size() > ROWS){
        int track = ROWS * ROW_H, thumb = std::max(24, track * ROWS / (int)games.size());
        canvas.fill({SCREEN_W - 6, LIST_TOP + (track - thumb) * top / ((int)games.size() - ROWS), 3, thumb}, DIM);
    }
    const Text &hint = list_hints[confirm_cross];
    canvas.fill({0, SCREEN_H - FOOTER_H, SCREEN_W, FOOTER_H}, BAR);
    canvas.blit(hint, MARGIN, SCREEN_H - FOOTER_H + (FOOTER_H - hint.h) / 2);

    if (panel) drawPanel();
    SDL_RenderPresent(canvas.renderer);
}

void Launcher::drawPanel()
{
    canvas.fill({0, 0, SCREEN_W, SCREEN_H}, SHADE);
    SDL_Rect p = panel->rect();
    canvas.fill(p, BAR);
    canvas.blit(panel_title, p.x + MARGIN, p.y + (PANEL_TITLE_H - panel_title.h) / 2, p.w - 2 * MARGIN);

    int right = p.x + p.w - MARGIN;
    for (int i = 0; i < (int)panel->options.size(); i++){
        int y = p.y + PANEL_TITLE_H + i * ROW_H, mid = y + (ROW_H - 4) / 2;
        if (i == option) canvas.fill({p.x + MARGIN / 2, y, p.w - MARGIN, ROW_H - 4}, ACCENT);
        const Text &name = panel->names[i], &value = panel->values[i][settings.choice[i]];
        canvas.blit(name, p.x + MARGIN, mid - name.h / 2);
        canvas.blit(less, right - VALUE_W, mid - less.h / 2);
        canvas.blit(value, right - (VALUE_W + value.w) / 2, mid - value.h / 2);
        canvas.blit(greater, right - greater.w, mid - greater.h / 2);
    }
    canvas.blit(panel_hint, p.x + MARGIN, p.y + p.h - FOOTER_H + (FOOTER_H - panel_hint.h) / 2);
}

}

std::vector<std::string> runLauncher(const std::vector<std::string> &roots)
{
    return Launcher(roots).run();
}

bool askReturnToList(SDL_Renderer *renderer, bool confirm_cross, const std::function<void()> &background)
{
    Canvas canvas(renderer);
    Text title = canvas.text(Canvas::NORMAL, "返回游戏列表？", TEXT);
    Text message = canvas.text(Canvas::SMALL, "尚未保存的进度将会丢失。", DIM);
    Text stay = canvas.text(Canvas::SMALL, std::string(confirm_cross ? "○" : "×") + " 继续游戏", TEXT);
    Text leave = canvas.text(Canvas::SMALL, std::string(confirm_cross ? "×" : "○") + " 返回列表", TEXT);

    SDL_Rect p = {(SCREEN_W - PROMPT_W) / 2, (SCREEN_H - PROMPT_H) / 2, PROMPT_W, PROMPT_H};
    int button_w = (PROMPT_W - 3 * MARGIN) / 2, button_y = p.y + PROMPT_H - MARGIN - BUTTON_H;
    SDL_Rect stay_rect = {p.x + MARGIN, button_y, button_w, BUTTON_H};
    SDL_Rect leave_rect = {stay_rect.x + button_w + MARGIN, button_y, button_w, BUTTON_H};

    std::vector<SDL_Event> kept;
    int answer = -1; // 1 leaves, 0 stays
    bool redraw = true;
    while (answer < 0){
        if (redraw){
            background();
            canvas.fill({0, 0, SCREEN_W, SCREEN_H}, SHADE);
            canvas.fill(p, BAR);
            canvas.blit(title, p.x + MARGIN, p.y + MARGIN);
            canvas.blit(message, p.x + MARGIN, p.y + MARGIN + title.h + 8);
            canvas.fill(stay_rect, BACKGROUND);
            canvas.fill(leave_rect, ACCENT);
            canvas.center(stay, stay_rect);
            canvas.center(leave, leave_rect);
            SDL_RenderPresent(renderer);
            redraw = false;
        }
        SDL_Event event;
        if (!SDL_WaitEvent(&event)) break;
        switch (event.type){
        case SDL_JOYBUTTONDOWN: {
            Uint8 button = event.jbutton.button;
            if (button == (confirm_cross ? CROSS : CIRCLE)) answer = 1;
            else if (button == (confirm_cross ? CIRCLE : CROSS) || button == START) answer = 0;
            break;
        }
        case SDL_FINGERDOWN: {
            if (SDL_GetTouchDeviceType(event.tfinger.touchId) != SDL_TOUCH_DEVICE_DIRECT) break;
            int x = event.tfinger.x * SCREEN_W, y = event.tfinger.y * SCREEN_H;
            if (contains(leave_rect, x, y)) answer = 1;
            else if (contains(stay_rect, x, y) || !contains(p, x, y)) answer = 0;
            break;
        }
        case SDL_QUIT:
            kept.push_back(event);
            answer = 0;
            break;
        case SDL_WINDOWEVENT:
            kept.push_back(event);
            redraw = true;
            break;
        default:
            // Input was meant for the prompt; timers, music and the rest are the engine's.
            if (event.type < SDL_KEYDOWN || event.type > SDL_MULTIGESTURE) kept.push_back(event);
        }
    }
    for (SDL_Event &event : kept) SDL_PushEvent(&event);
    return answer == 1;
}
