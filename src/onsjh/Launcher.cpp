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
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_ttf.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <algorithm>
#include <bitset>
#include <map>
#include <memory>
#include <set>
#include <psp2/apputil.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>

#include "NsaReader.h"

namespace {

const char *const FONT_FILE = "app0:default.ttf";
const std::string DATA_DIR = "ux0:data/OnVita";
const std::string SETTINGS_FILE = DATA_DIR + "/settings.txt";
const std::string RECENT_FILE = DATA_DIR + "/recent.txt"; // "time folder" for each game started
const std::string CACHE_DIR = DATA_DIR + "/cache"; // covers and theme names taken from the games

const int SCREEN_W = 960, SCREEN_H = 544;
const int MARGIN = 24, FOOTER_H = 44, ROW_H = 54;
const int LIST_X = 36, LIST_W = 520, LIST_TOP = 70, LIST_BOTTOM = SCREEN_H - 56;
const int LIST_Y = 250; // the middle of the selected game's row
const int ITEM_H = 52, THUMB = 38, FOCUS_H = 116, FOCUS_THUMB = 92, PAGE = 5;
const int COVER_W = 640, COVER_H = 362; // cached covers: the screen's shape at two thirds its size
const int MEDIA_RANGE = 6; // games on each side of the selected one whose covers stay loaded
const float DRAG_START = 12;
const int PANEL_W = 600, PANEL_TITLE_H = 64, VALUE_W = 220;
const int PICKER_H = 2 * ROW_H + FOOTER_H + MARGIN / 2;
const int PROMPT_W = 520, PROMPT_H = 200, BUTTON_H = 52;
const Uint32 REPEAT_DELAY = 400, REPEAT_INTERVAL = 80, IDLE_INTERVAL = 500;
const Uint32 THEME_DELAY = 600; // a game's theme starts once the list has rested on it this long
const Uint32 START_FADE = 250, COVER_FADE = 250;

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
    {"列表音乐", {{"开", ""}, {"关", "--list-music off"}}},
};

enum Action { NONE, UP, DOWN, LEFT, RIGHT, PAGE_UP, PAGE_DOWN, CONFIRM, CANCEL, MENU, PICK, SETTINGS };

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

SDL_Rect pickerRect()
{
    return {(SCREEN_W - PANEL_W) / 2, SCREEN_H - PICKER_H - MARGIN, PANEL_W, PICKER_H};
}

bool contains(const SDL_Rect &rect, int x, int y)
{
    return x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h;
}

struct Text {
    SDL_Texture *texture = nullptr;
    int w = 0, h = 0;
};

// Draws boxes and text into a renderer; owns every text it makes.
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
        t.texture = SDL_CreateTextureFromSurface(renderer, surface);
        if (t.texture) textures.push_back(t.texture);
        t.w = surface->w;
        t.h = surface->h;
        SDL_FreeSurface(surface);
        return t;
    }

    void discard(Text &t)
    {
        textures.erase(std::remove(textures.begin(), textures.end(), t.texture), textures.end());
        SDL_DestroyTexture(t.texture);
        t = Text();
    }

    void blit(const Text &t, int x, int y, int max_w = SCREEN_W, float opacity = 1)
    {
        SDL_Rect src = {0, 0, std::min(t.w, max_w), t.h}, dst = {x, y, src.w, t.h};
        SDL_SetTextureAlphaMod(t.texture, 255 * opacity);
        SDL_RenderCopy(renderer, t.texture, &src, &dst);
    }

    void center(const Text &t, const SDL_Rect &rect)
    {
        blit(t, rect.x + (rect.w - t.w) / 2, rect.y + (rect.h - t.h) / 2, rect.w);
    }

    void fill(const SDL_Rect &rect, SDL_Color color, float opacity = 1)
    {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a * opacity);
        SDL_RenderFillRect(renderer, &rect);
    }

    SDL_Renderer *const renderer;

private:
    TTF_Font *fonts[3];
    std::vector<SDL_Texture*> textures;
};

// What a game's script says about its files, kept in the cache as one line each.
struct Media {
    std::string theme;    // the music file, as the script names it
    std::string save_dir; // savedir's folder
    std::string nsa_dir;  // nsadir's folder
    int nsa_offset = 0;   // 1 after ns2, 2 after ns3
    std::string cover;    // the image the cover was made from, as the script names it

    bool load(const std::string &file)
    {
        FILE *fp = fopen(file.c_str(), "r");
        if (!fp) return false;
        char line[256];
        std::string *fields[] = {&theme, &save_dir, &nsa_dir};
        for (std::string *field : fields)
            if (fgets(line, sizeof(line), fp)) field->assign(line, strcspn(line, "\n"));
        if (fgets(line, sizeof(line), fp)) nsa_offset = atoi(line);
        if (fgets(line, sizeof(line), fp)) cover.assign(line, strcspn(line, "\n"));
        fclose(fp);
        return true;
    }

    void save(const std::string &file) const
    {
        if (FILE *fp = fopen(file.c_str(), "w")){
            fprintf(fp, "%s\n%s\n%s\n%d\n%s\n", theme.c_str(), save_dir.c_str(), nsa_dir.c_str(), nsa_offset, cover.c_str());
            fclose(fp);
        }
    }
};

// The images and the music a game can show and play in the list.
struct Choices {
    std::vector<std::string> images, music;
};

struct Game {
    Game(const std::string &dir, const std::string &name, int root) : dir(dir), name(name), root(root) {}
    std::string dir, name;
    int root;
    time_t played = 0; // when it was last started from the list
    Text label, title, detail;
    bool media_loaded = false;
    SDL_Texture *cover = nullptr;
    Uint32 cover_at = 0; // when the cover arrived, from which it fades in
    Media media;
};

// A cover fades in when it arrives.
float coverFade(const Game &game)
{
    return std::min(1.f, (SDL_GetTicks() - game.cover_at) / (float)COVER_FADE);
}

bool isGame(const std::string &dir)
{
    struct stat st;
    for (const char *script : SCRIPTS)
        if (stat((dir + "/" + script).c_str(), &st) == 0) return true;
    return false;
}

// The game's script as plain text. Scripts that need a key from the game's EXE
// (nscript.___) or their own header (onscript.nt3) come back empty.
std::string readScript(const std::string &dir)
{
    enum { PLAIN, XOR_84, XOR_MAGIC, NT2 };
    std::string text;
    auto append = [&](const std::string &name, int format){
        static const unsigned char magic[5] = {0x79, 0x57, 0x0d, 0x80, 0x04};
        FILE *fp = fopen((dir + "/" + name).c_str(), "rb");
        if (!fp) return false;
        size_t start = text.size();
        char buf[4096];
        for (size_t n; (n = fread(buf, 1, sizeof(buf), fp)) > 0; ) text.append(buf, n);
        fclose(fp);
        for (size_t i = start; i < text.size(); i++){
            unsigned char ch = text[i];
            if (format == XOR_84) ch ^= 0x84;
            else if (format == XOR_MAGIC) ch ^= magic[(i - start) % 5];
            else if (format == NT2) ch = (ch ^ 0x85) - 1;
            text[i] = ch;
        }
        text += '\n';
        return true;
    };
    if (append("0.txt", PLAIN) || append("00.txt", PLAIN)){
        for (int i = 1; i < 100; i++){
            char name[8];
            sprintf(name, "%d.txt", i);
            if (append(name, PLAIN)) continue;
            sprintf(name, "%02d.txt", i);
            append(name, PLAIN);
        }
    }
    else if (!append("nscr_sec.dat", XOR_MAGIC) && !append("nscript.dat", XOR_84)) append("onscript.nt2", NT2);
    return text;
}

// Whether a line of the script starts with the command, and its string argument if it has one.
bool findCommand(const std::string &script, const char *command, std::string *argument = NULL)
{
    size_t length = strlen(command);
    for (size_t line = 0, next; line < script.size(); line = next){
        next = script.find('\n', line);
        next = next == std::string::npos ? script.size() : next + 1;
        size_t start = script.find_first_not_of(" \t", line);
        if (start == std::string::npos || strncasecmp(&script[start], command, length)) continue;
        char after = script[start + length];
        if (isalnum((unsigned char)after) || after == '_') continue;
        size_t open = script.find('"', start + length), close = script.find('"', open + 1);
        if (argument && close < next) *argument = script.substr(open + 1, close - open - 1);
        return true;
    }
    return false;
}

bool hasExtension(const std::string &file, std::initializer_list<const char*> extensions)
{
    size_t dot = file.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = file.substr(dot + 1);
    for (char &c : ext) c = tolower(c);
    return std::find(extensions.begin(), extensions.end(), ext) != extensions.end();
}

// A game's files, read the way the engine reads them: from the folder or its archives.
class GameFiles {
public:
    GameFiles(const std::string &dir, const Media &media)
        : root(dir + "/"), reader(media.nsa_offset, &root[0], BaseReader::ARCHIVE_TYPE_NS2 | BaseReader::ARCHIVE_TYPE_NSA)
    {
        reader.open(media.nsa_dir.empty() ? NULL : (media.nsa_dir + "/").c_str());
    }

    size_t length(const std::string &file) { return reader.getFileLength(file.c_str()); }

    std::vector<unsigned char> read(const std::string &file)
    {
        std::vector<unsigned char> data(length(file));
        if (!data.empty()) reader.getFile(file.c_str(), data.data());
        return data;
    }

    // The files in the archives and their lengths there. The archives spell
    // the names in capitals with backslashes.
    std::map<std::string, size_t> archived()
    {
        std::map<std::string, size_t> lengths;
        for (int i = 0, n = reader.getNumFiles(); i < n; i++){
            BaseReader::FileInfo info = reader.getFileByIndex(i);
            lengths[info.name] = info.length;
        }
        return lengths;
    }

private:
    std::string root;
    NsaReader reader;
};

// How many of 4096 colours a grid of the image's pixels uses. Logos, masks and
// frames on a flat ground use few.
int countColours(SDL_Surface *image)
{
    const int GRID = 32;
    std::bitset<4096> used;
    for (int y = 0; y < GRID; y++){
        const Uint32 *row = (Uint32*)((Uint8*)image->pixels + image->h * y / GRID * image->pitch);
        for (int x = 0; x < GRID; x++){
            Uint32 p = row[image->w * x / GRID];
            used.set((p >> 12 & 0xf00) | (p >> 8 & 0xf0) | (p >> 4 & 0xf));
        }
    }
    return used.count();
}

// The image and music files a script names, each once, in the script's order,
// as far as the given number of images.
Choices listFiles(const std::string &script, size_t max_images)
{
    Choices choices;
    std::set<std::string> seen;
    for (size_t open = script.find('"'); open != std::string::npos && choices.images.size() < max_images; ){
        size_t close = script.find_first_of("\"\n", open + 1);
        if (close == std::string::npos) break;
        std::string file = script[close] == '"' ? script.substr(open + 1, close - open - 1) : "";
        file.erase(0, file.rfind(';') + 1); // sprite tags like ":a;" come before the name
        open = script.find('"', close + 1);

        bool is_image = hasExtension(file, {"bmp", "jpg", "jpeg", "png"});
        if ((!is_image && !hasExtension(file, {"ogg", "mp3"})) || !seen.insert(file).second) continue;
        (is_image ? choices.images : choices.music).push_back(file);
    }
    return choices;
}

// Music shorter than this is a sound or a voice.
const size_t MIN_THEME_BYTES = 500000;

// Makes the files a script names what there is to choose from: drops the music
// too short for a theme and adds the images and music in the archives that the
// script does not name itself, since many scripts put file names together as
// they run. Lengths come from the archives' own lists where they can, which
// spares the memory card a visit for each of a game's voices.
void completeChoices(Choices &choices, GameFiles &files)
{
    auto spell = [](std::string name){
        for (char &c : name) c = c == '/' ? '\\' : toupper((unsigned char)c);
        return name;
    };
    const std::map<std::string, size_t> archived = files.archived();
    std::set<std::string> named;
    for (const std::string &file : choices.images) named.insert(spell(file));
    std::vector<std::string> themes;
    for (const std::string &file : choices.music){
        auto found = archived.find(spell(file));
        named.insert(spell(file));
        if ((found != archived.end() ? found->second : files.length(file)) >= MIN_THEME_BYTES) themes.push_back(file);
    }
    choices.music.swap(themes);
    for (const auto &file : archived){
        if (named.count(file.first)) continue;
        if (hasExtension(file.first, {"bmp", "jpg", "jpeg", "png"})) choices.images.push_back(file.first);
        else if (hasExtension(file.first, {"ogg", "mp3"}) && file.second >= MIN_THEME_BYTES) choices.music.push_back(file.first);
    }
}

// The image, if it is shaped like a screen: between 6:5 and 2:1. Wider ones are
// sprite strips or carry a mask.
SDL_Surface *loadScreen(GameFiles &files, const std::string &file)
{
    std::vector<unsigned char> data = files.read(file);
    SDL_Surface *loaded = data.empty() ? NULL : IMG_Load_RW(SDL_RWFromConstMem(data.data(), data.size()), 1);
    if (!loaded) return NULL;
    SDL_Surface *image = SDL_ConvertSurfaceFormat(loaded, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(loaded);
    if (image && image->w >= 320 && image->w * 5 >= image->h * 6 && image->w <= image->h * 2) return image;
    SDL_FreeSurface(image);
    return NULL;
}

// Writes the image as the cover cache.jpg and returns that cover, or NULL if it can't be written.
SDL_Surface *saveCover(SDL_Surface *image, const std::string &cache)
{
    SDL_Rect crop = {0, 0, image->w, std::min(image->h, image->w * COVER_H / COVER_W)};
    crop.y = (image->h - crop.h) / 2;
    SDL_Surface *cover = SDL_CreateRGBSurfaceWithFormat(0, COVER_W, COVER_H, 32, SDL_PIXELFORMAT_ARGB8888);
    SDL_SoftStretchLinear(image, &crop, cover, NULL);
    if (IMG_SaveJPG(cover, (cache + ".jpg").c_str(), 88) == 0) return cover;
    SDL_FreeSurface(cover);
    return NULL;
}

// Picks a game's cover and theme from the files its script names, which start
// with what its title screen shows and plays: of the first screen-shaped images
// the most colourful, and the first music long enough. Writes the cover as
// cache.jpg and the rest as cache.txt, unless it is cancelled on the way.
void extractMedia(const std::string &dir, const std::string &cache, SDL_atomic_t *cancelled)
{
    const size_t MAX_SCREENS = 12, MAX_IMAGES = 100;
    const std::string script = readScript(dir);
    Media media;
    findCommand(script, "savedir", &media.save_dir);
    findCommand(script, "nsadir", &media.nsa_dir);
    media.nsa_offset = findCommand(script, "ns3") ? 2 : findCommand(script, "ns2") ? 1 : 0;
    GameFiles files(dir, media);
    Choices choices = listFiles(script, MAX_IMAGES);
    mkdir(DATA_DIR.c_str(), 0777);
    mkdir(CACHE_DIR.c_str(), 0777);
    SDL_Surface *best = NULL;
    int best_colours = 0;

    for (size_t i = 0, screens = 0; i < choices.images.size() && screens < MAX_SCREENS; i++){
        if (SDL_AtomicGet(cancelled)) break;
        SDL_Surface *image = loadScreen(files, choices.images[i]);
        if (!image) continue;
        screens++;
        int colours = countColours(image);
        if (colours > best_colours){
            std::swap(image, best);
            best_colours = colours;
            media.cover = choices.images[i];
        }
        SDL_FreeSurface(image);
    }
    auto theme = std::find_if(choices.music.begin(), choices.music.end(), [&](const std::string &file){ return files.length(file) >= MIN_THEME_BYTES; });
    if (theme != choices.music.end()) media.theme = *theme;

    SDL_Surface *cover = best ? saveCover(best, cache) : NULL;
    bool failed = (best && !cover) || SDL_AtomicGet(cancelled);
    SDL_FreeSurface(best);
    SDL_FreeSurface(cover);
    if (!failed) media.save(cache + ".txt"); // without it, the next launch tries again
}

int countSaves(const std::string &dir)
{
    int saves = 0;
    if (DIR *d = opendir(dir.c_str())){
        while (struct dirent *entry = readdir(d))
            if (!strncmp(entry->d_name, "save", 4) && isdigit(entry->d_name[4])) saves++;
        closedir(d);
    }
    return saves;
}

std::string timeAgo(time_t then)
{
    long minutes = (time(NULL) - then) / 60;
    if (minutes < 60) return "刚刚";
    if (minutes < 24 * 60) return std::to_string(minutes / 60) + " 小时前";
    return std::to_string(minutes / 60 / 24) + " 天前";
}

// Reading a game's files, which the launcher leaves to another thread so that
// the list never waits for the memory card.
struct Job {
    enum Kind {
        MEDIA,   // the game's cover, save count and what its script says, picked first if not cached
        THEME,   // the theme's data
        CHOICES, // the images and music to choose from
        COVER    // the next screen-shaped image from `image` in the direction `step`, made the cover
    };
    Kind kind;
    int game;
    std::string cache;
    Media media;
    int image = -1, step = 0, saves = 0;
    SDL_Surface *cover = nullptr;
    std::vector<unsigned char> theme;
    Choices choices;
};

// The launcher's window, made before and destroyed after everything drawn in it.
struct Window {
    Window()
    {
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_AUDIO);
        SDL_JoystickOpen(0);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        window = SDL_CreateWindow("OnVita", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
        Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048);
    }

    ~Window()
    {
        Mix_CloseAudio();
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
    ~Launcher();
    std::vector<std::string> run();

private:
    std::vector<std::string> gameArgs() const;
    Action buttonAction(Uint8 button) const;
    bool handle(const SDL_Event &event);
    bool act(Action action);
    bool tap(int x, int y);
    void select(int index);
    void cycle(int step);
    void openPanel(Panel &p, const std::string &file, const Text &title);
    void closePanel();
    void applySettings(const Settings &global);

    bool work(bool rested);
    void startJob(Job::Kind kind, int game);
    void runJob();
    void finishJob();
    void setCover(Game &game, SDL_Surface *surface);
    void stopTheme();
    void step(int direction);
    void resetMedia();
    void closePicker();
    const Text &pickerValue(int row);
    void saveRecent() const;

    int rowMiddle(int index) const;
    void draw();
    void drawGame(int index);
    void drawPanel();
    void drawPicker();

    Window window;
    Canvas canvas;
    bool confirm_cross, music_on;

    Text logo, clock, list_hints[2], panel_hint, picker_hint, picker_names[2], loading;
    Text empty, empty_hint, less, greater, settings_title;
    int clock_minute = -1;
    SDL_Texture *shade; // darkens the cover behind the list
    std::vector<std::string> root_names;
    Panel game_panel, global_panel;

    std::vector<Game> games;
    int selected = 0;
    float position = 0; // the list's scroll position in games, which eases towards selected
    float fade = 0; // how far the screen has faded out before a game starts

    Action held = NONE; // repeated while its button stays down
    Uint32 repeat_at = 0;
    SDL_FingerID finger = 0;
    bool touching = false, dragging = false;
    float touch_y = 0, touch_position = 0;

    int theme_of = -1; // the game whose theme is playing or was found missing
    Uint32 theme_at = 0;
    Mix_Music *music = nullptr;
    std::vector<unsigned char> music_data;

    SDL_Thread *thread = nullptr; // runs the job, if there is one
    SDL_atomic_t job_done, job_cancelled;
    Job job;
    std::unique_ptr<GameFiles> files; // the job thread's: the files of the last game it read
    int files_of = -1;
    Uint32 fading_until = 0; // a cover is fading in

    bool picking = false; // choosing the selected game's cover and theme
    int picker_row = 0, cover_step = 0;
    Choices choices; // what there is to choose from, once read
    int choices_of = -1;
    Text picker_text[2];
    std::string picker_shown[2];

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
    applySettings(Settings::load(SETTINGS_FILE, GLOBAL_OPTIONS));
    for (int cross = 0; cross < 2; cross++)
        list_hints[cross] = canvas.text(Canvas::SMALL, std::string(cross ? "×" : "○") + " 开始游戏    △ 游戏设置    □ 封面和音乐    START 设置", DIM);
    panel_hint = canvas.text(Canvas::SMALL, "↑↓ 选择    ←→ 更改    △ 返回", DIM);
    picker_hint = canvas.text(Canvas::SMALL, "↑↓ 选择    ←→ 更换    START 恢复自动    △ 返回", DIM);
    picker_names[0] = canvas.text(Canvas::NORMAL, "封面", TEXT);
    picker_names[1] = canvas.text(Canvas::NORMAL, "音乐", TEXT);
    loading = canvas.text(Canvas::SMALL, "正在读取…", DIM);
    logo = canvas.text(Canvas::SMALL, "OnVita  v" ONVITA_VERSION, DIM);
    empty = canvas.text(Canvas::NORMAL, "没有找到游戏", TEXT);
    empty_hint = canvas.text(Canvas::SMALL, "请把游戏文件夹放到 " + dirs.front() + "/ 下", DIM);
    less = canvas.text(Canvas::NORMAL, "<", DIM);
    greater = canvas.text(Canvas::NORMAL, ">", DIM);
    settings_title = canvas.text(Canvas::NORMAL, "设置", TEXT);

    // Opaque enough behind the list to read it, clearing towards the right.
    SDL_Surface *gradient = SDL_CreateRGBSurfaceWithFormat(0, 256, 1, 32, SDL_PIXELFORMAT_ARGB8888);
    for (int x = 0; x < 256; x++) ((Uint32*)gradient->pixels)[x] = (x < 96 ? 224 : 224 - (x - 96)) << 24;
    shade = SDL_CreateTextureFromSurface(canvas.renderer, gradient);
    SDL_FreeSurface(gradient);

    for (size_t r = 0; r < dirs.size(); r++){
        root_names.push_back(dirs[r].substr(0, dirs[r].find(':')));
        DIR *dir = opendir(dirs[r].c_str());
        if (!dir) continue;
        while (struct dirent *entry = readdir(dir)){
            std::string name = entry->d_name, path = dirs[r] + "/" + name;
            if (name[0] != '.' && isGame(path)) games.emplace_back(path, name, r);
        }
        closedir(dir);
    }
    if (FILE *fp = fopen(RECENT_FILE.c_str(), "r")){
        char line[512];
        while (fgets(line, sizeof(line), fp)){
            char *dir;
            long played = strtol(line, &dir, 10);
            std::string path(dir + 1, strcspn(dir + 1, "\n"));
            for (Game &game : games)
                if (game.dir == path) game.played = played;
        }
        fclose(fp);
    }
    std::sort(games.begin(), games.end(), [](const Game &a, const Game &b){
        return a.played != b.played ? a.played > b.played : a.name < b.name;
    });
}

Launcher::~Launcher()
{
    if (thread){
        // A cover being chosen is seen through, so that the cache names the cover it holds.
        if (job.kind != Job::COVER) SDL_AtomicSet(&job_cancelled, 1);
        SDL_WaitThread(thread, NULL);
        finishJob();
    }
    stopTheme();
}

std::vector<std::string> Launcher::run()
{
    Uint32 last = SDL_GetTicks();
    for (;;){
        Uint32 now = SDL_GetTicks();
        if (!dragging){
            // Covers 90% of the remaining distance every 160 ms.
            position += (selected - position) * (1 - expf((now - last) / -70.f));
            if (fabsf(selected - position) < 0.002f) position = selected;
        }
        last = now;
        draw();

        bool busy = dragging || position != selected;
        busy = work(!busy) || busy || !SDL_TICKS_PASSED(SDL_GetTicks(), fading_until);
        if (held != NONE && SDL_TICKS_PASSED(SDL_GetTicks(), repeat_at)){
            repeat_at = SDL_GetTicks() + REPEAT_INTERVAL;
            act(held);
        }

        SDL_Event event;
        bool start = false;
        // While idle, wake up for the button repeat, the theme and the clock.
        if (SDL_WaitEventTimeout(&event, busy ? 0 : held != NONE ? REPEAT_INTERVAL : IDLE_INTERVAL)){
            do {
                if (event.type == SDL_QUIT) return {};
                start = start || handle(event);
            } while (SDL_PollEvent(&event));
        }
        if (!start) continue;

        Mix_FadeOutMusic(START_FADE);
        for (Uint32 began = SDL_GetTicks(), t; (t = SDL_GetTicks() - began) < START_FADE; ){
            fade = (float)t / START_FADE;
            draw();
        }
        games[selected].played = time(NULL);
        saveRecent();
        return gameArgs();
    }
}

// Returns true when the selected game should start.
bool Launcher::handle(const SDL_Event &event)
{
    switch (event.type){
    case SDL_JOYBUTTONDOWN: {
        Action action = buttonAction(event.jbutton.button);
        if (action == UP || action == DOWN || action == PAGE_UP || action == PAGE_DOWN){
            held = action;
            repeat_at = SDL_GetTicks() + REPEAT_DELAY;
        }
        return act(action);
    }
    case SDL_JOYBUTTONUP:
        if (buttonAction(event.jbutton.button) == held) held = NONE;
        break;
    case SDL_FINGERDOWN:
        if (touching || SDL_GetTouchDeviceType(event.tfinger.touchId) != SDL_TOUCH_DEVICE_DIRECT) break;
        finger = event.tfinger.fingerId;
        touching = true;
        touch_y = event.tfinger.y * SCREEN_H;
        touch_position = position;
        break;
    case SDL_FINGERMOTION: {
        if (!touching || event.tfinger.fingerId != finger || panel || picking || games.empty()) break;
        float moved = event.tfinger.y * SCREEN_H - touch_y;
        if (fabsf(moved) > DRAG_START) dragging = true;
        if (!dragging) break;
        position = std::max(0.f, std::min(touch_position - moved / ITEM_H, games.size() - 1.f));
        if (lroundf(position) != selected) select(lroundf(position));
        break;
    }
    case SDL_FINGERUP: {
        if (!touching || event.tfinger.fingerId != finger) break;
        bool tapped = !dragging;
        touching = dragging = false;
        if (tapped) return tap(event.tfinger.x * SCREEN_W, event.tfinger.y * SCREEN_H);
        break;
    }
    }
    return false;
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
    case SQUARE: return PICK;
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
    if (picking){
        switch (action){
        case UP: case DOWN: picker_row = !picker_row; break;
        case LEFT: step(-1); break;
        case RIGHT: case CONFIRM: step(1); break;
        case SETTINGS: resetMedia(); break;
        case CANCEL: case MENU: case PICK: closePicker(); break;
        default: break;
        }
        return false;
    }
    switch (action){
    case UP: select(selected - 1); break;
    case DOWN: select(selected + 1); break;
    case PAGE_UP: select(selected - PAGE); break;
    case PAGE_DOWN: select(selected + PAGE); break;
    case CONFIRM: return !games.empty();
    case MENU:
        if (!games.empty()) openPanel(game_panel, games[selected].dir + "/ons_args", games[selected].title);
        break;
    case PICK:
        picking = !games.empty();
        picker_row = 0;
        break;
    case SETTINGS: openPanel(global_panel, SETTINGS_FILE, settings_title); break;
    default: break;
    }
    return false;
}

// A tap selects a game and a tap on the selected one starts it; in a settings
// panel, a tap changes an option and a tap outside the panel closes it. So it
// does in the picker, where the left half of a row goes back and the right on.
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
    if (picking){
        SDL_Rect p = pickerRect();
        if (!contains(p, x, y)) closePicker();
        else if (y < p.y + 2 * ROW_H){
            picker_row = (y - p.y) / ROW_H;
            step(x < SCREEN_W / 2 ? -1 : 1);
        }
        return false;
    }
    if (x >= LIST_W) return false;
    for (int i = 0; i < (int)games.size(); i++){
        if (abs(y - rowMiddle(i)) > (i == selected ? FOCUS_H : ITEM_H) / 2) continue;
        if (i == selected) return true;
        select(i);
        break;
    }
    return false;
}

void Launcher::select(int index)
{
    index = std::max(0, std::min(index, (int)games.size() - 1));
    if (index == selected) return;
    selected = index;
    theme_at = SDL_GetTicks() + THEME_DELAY;
    Mix_FadeOutMusic(THEME_DELAY / 2);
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
        if (panel == &global_panel) applySettings(settings);
    }
    panel = nullptr;
}

void Launcher::applySettings(const Settings &global)
{
    confirm_cross = confirmIsCross(global);
    music_on = global.choice[1] == 0;
    stopTheme();
}

// Takes in what the job thread has done and gives it what to do next: whatever
// the selected game waits for, then the games around it, nearest first. Covers
// far from the selected game are freed. Returns true while there is a job.
bool Launcher::work(bool rested)
{
    if (thread){
        if (!SDL_AtomicGet(&job_done)) return true;
        SDL_WaitThread(thread, NULL);
        thread = nullptr;
        finishJob();
    }
    if (games.empty()) return false;
    for (int i = 0; i < (int)games.size(); i++){
        if (abs(i - selected) <= MEDIA_RANGE * 2 || !games[i].media_loaded) continue;
        SDL_DestroyTexture(games[i].cover);
        games[i].cover = nullptr;
        games[i].media_loaded = false;
    }

    const Game &game = games[selected];
    if (!game.media_loaded) startJob(Job::MEDIA, selected);
    else if (picking && choices_of != selected) startJob(Job::CHOICES, selected);
    else if (picking && cover_step) startJob(Job::COVER, selected);
    else if (rested && theme_of != selected && SDL_TICKS_PASSED(SDL_GetTicks(), theme_at)){
        theme_of = selected;
        if ((music_on || picking) && !game.media.theme.empty()) startJob(Job::THEME, selected);
    }
    for (int distance = 1; distance <= MEDIA_RANGE && !thread; distance++)
        for (int i : {selected - distance, selected + distance})
            if (i >= 0 && i < (int)games.size() && !games[i].media_loaded && !thread) startJob(Job::MEDIA, i);
    return thread;
}

void Launcher::startJob(Job::Kind kind, int game)
{
    job = Job();
    job.kind = kind;
    job.game = game;
    job.cache = CACHE_DIR + "/" + root_names[games[game].root] + "_" + games[game].name;
    job.media = games[game].media;
    if (kind == Job::COVER){
        auto current = std::find(choices.images.begin(), choices.images.end(), job.media.cover);
        job.image = current != choices.images.end() ? current - choices.images.begin() : cover_step < 0 ? 0 : -1;
        job.step = cover_step;
        cover_step = 0;
    }
    SDL_AtomicSet(&job_done, 0);
    SDL_AtomicSet(&job_cancelled, 0);
    // Room for the image decoders, which the default stack of a Vita thread lacks.
    thread = SDL_CreateThreadWithStackSize([](void *self){
        ((Launcher*)self)->runJob();
        SDL_AtomicSet(&((Launcher*)self)->job_done, 1);
        return 0;
    }, "OnVita files", 1 << 20, this);
    if (!thread){
        runJob();
        finishJob();
    }
}

// Runs on the job thread, which alone reads the games' files.
void Launcher::runJob()
{
    const std::string &dir = games[job.game].dir;
    if (job.kind == Job::MEDIA){
        if (!job.media.load(job.cache + ".txt")){
            extractMedia(dir, job.cache, &job_cancelled);
            job.media.load(job.cache + ".txt");
        }
        job.cover = IMG_Load((job.cache + ".jpg").c_str());
        job.saves = countSaves(dir + "/" + job.media.save_dir);
        return;
    }
    if (files_of != job.game){
        files.reset(new GameFiles(dir, job.media));
        files_of = job.game;
    }
    if (job.kind == Job::THEME) job.theme = files->read(job.media.theme);
    else if (job.kind == Job::CHOICES){
        job.choices = listFiles(readScript(dir), SIZE_MAX);
        completeChoices(job.choices, *files);
    }
    else {
        int n = choices.images.size();
        for (int tried = 0; tried < n && !job.cover && !SDL_AtomicGet(&job_cancelled); tried++){
            job.image = (job.image + job.step + n) % n;
            SDL_Surface *image = loadScreen(*files, choices.images[job.image]);
            if (!image) continue;
            job.cover = saveCover(image, job.cache);
            SDL_FreeSurface(image);
        }
    }
}

void Launcher::finishJob()
{
    Game &game = games[job.game];
    switch (job.kind){
    case Job::MEDIA:
        game.media = job.media;
        setCover(game, job.cover);
        if (!game.detail.texture){
            std::string detail = game.played ? "上次游玩 " + timeAgo(game.played) : "尚未游玩";
            if (job.saves) detail += "    存档 " + std::to_string(job.saves) + " 个";
            game.detail = canvas.text(Canvas::SMALL, detail + "    " + root_names[game.root], DIM);
        }
        game.media_loaded = true;
        break;
    case Job::THEME:
        if (theme_of != job.game || selected != job.game || job.theme.empty()) break;
        stopTheme();
        theme_of = job.game;
        music_data.swap(job.theme);
        music = Mix_LoadMUS_RW(SDL_RWFromConstMem(music_data.data(), music_data.size()), 1);
        if (music) Mix_FadeInMusic(music, -1, THEME_DELAY);
        break;
    case Job::CHOICES:
        choices = std::move(job.choices);
        choices_of = job.game;
        break;
    case Job::COVER:
        if (!job.cover || SDL_AtomicGet(&job_cancelled)){
            SDL_FreeSurface(job.cover);
            break;
        }
        setCover(game, job.cover);
        game.media.cover = choices.images[job.image];
        game.media.save(job.cache + ".txt");
        break;
    }
    job.cover = nullptr;
}

// Takes the surface.
void Launcher::setCover(Game &game, SDL_Surface *surface)
{
    SDL_DestroyTexture(game.cover);
    game.cover = surface ? SDL_CreateTextureFromSurface(canvas.renderer, surface) : nullptr;
    SDL_SetTextureBlendMode(game.cover, SDL_BLENDMODE_BLEND);
    SDL_FreeSurface(surface);
    game.cover_at = SDL_GetTicks();
    fading_until = game.cover_at + COVER_FADE;
}

void Launcher::stopTheme()
{
    Mix_HaltMusic();
    if (music) Mix_FreeMusic(music);
    music = nullptr;
    theme_of = -1;
}

// Moves the picker's row to the next cover or theme in the direction.
void Launcher::step(int direction)
{
    if (choices_of != selected) return;
    if (picker_row == 0){
        cover_step = direction;
        return;
    }
    Game &game = games[selected];
    int n = choices.music.size();
    if (!n) return;
    int current = std::find(choices.music.begin(), choices.music.end(), game.media.theme) - choices.music.begin();
    game.media.theme = choices.music[(current == n ? (direction > 0 ? 0 : n - 1) : current + direction + n) % n];
    game.media.save(CACHE_DIR + "/" + root_names[game.root] + "_" + game.name + ".txt");
    stopTheme();
    theme_at = SDL_GetTicks();
}

// Forgets the game's cover and theme, which are then picked again as at first.
void Launcher::resetMedia()
{
    Game &game = games[selected];
    std::string cache = CACHE_DIR + "/" + root_names[game.root] + "_" + game.name;
    SDL_AtomicSet(&job_cancelled, 1); // a cover on its way is no longer wanted
    cover_step = 0;
    remove((cache + ".txt").c_str());
    remove((cache + ".jpg").c_str());
    game.media_loaded = false;
    stopTheme();
    theme_at = SDL_GetTicks();
}

void Launcher::closePicker()
{
    picking = false;
    cover_step = 0;
    if (!music_on) stopTheme();
}

// The place among the choices of the game's cover or theme, drawn anew when it changes.
const Text &Launcher::pickerValue(int row)
{
    const Media &media = games[selected].media;
    const std::vector<std::string> &all = row ? choices.music : choices.images;
    std::string value = "正在读取…";
    if (choices_of == selected && !(row == 0 && (cover_step || (thread && job.kind == Job::COVER)))){
        size_t at = std::find(all.begin(), all.end(), row ? media.theme : media.cover) - all.begin();
        value = all.empty() ? "无" : (at == all.size() ? "–" : std::to_string(at + 1)) + " / " + std::to_string(all.size());
    }
    if (value != picker_shown[row]){
        if (picker_text[row].texture) canvas.discard(picker_text[row]);
        picker_text[row] = canvas.text(Canvas::NORMAL, value, TEXT);
        picker_shown[row] = value;
    }
    return picker_text[row];
}

void Launcher::saveRecent() const
{
    mkdir(DATA_DIR.c_str(), 0777);
    if (FILE *fp = fopen(RECENT_FILE.c_str(), "w")){
        for (const Game &game : games)
            if (game.played) fprintf(fp, "%ld %s\n", (long)game.played, game.dir.c_str());
        fclose(fp);
    }
}

// The selected game's row is taller than the rest, which makes room around it.
int Launcher::rowMiddle(int index) const
{
    float offset = index - position;
    return LIST_Y + offset * ITEM_H + std::max(-1.f, std::min(offset, 1.f)) * (FOCUS_H - ITEM_H) / 2;
}

void Launcher::draw()
{
    const SDL_Rect screen = {0, 0, SCREEN_W, SCREEN_H};
    canvas.fill(screen, BACKGROUND);
    // The covers of the two games the list is between, cross-faded.
    for (int i = position; i <= (int)position + 1 && i < (int)games.size(); i++){
        if (!games[i].cover) continue;
        SDL_SetTextureAlphaMod(games[i].cover, 255 * (1 - fabsf(i - position)) * coverFade(games[i]));
        SDL_RenderCopy(canvas.renderer, games[i].cover, NULL, NULL);
    }
    if (picking){
        drawPicker();
        if (fade > 0) canvas.fill(screen, {0, 0, 0, 0xff}, fade);
        SDL_RenderPresent(canvas.renderer);
        return;
    }
    SDL_RenderCopy(canvas.renderer, shade, NULL, NULL);

    for (int i = 0; i < (int)games.size(); i++) drawGame(i);
    if (games.empty()){
        canvas.blit(empty, (SCREEN_W - empty.w) / 2, SCREEN_H / 2 - empty.h);
        canvas.blit(empty_hint, (SCREEN_W - empty_hint.w) / 2, SCREEN_H / 2 + 8);
    }

    SceDateTime time;
    sceRtcGetCurrentClockLocalTime(&time);
    if (time.hour * 60 + time.minute != clock_minute){
        clock_minute = time.hour * 60 + time.minute;
        char text[8];
        sprintf(text, "%02d:%02d", time.hour, time.minute);
        if (clock.texture) canvas.discard(clock);
        clock = canvas.text(Canvas::SMALL, text, TEXT);
    }
    canvas.blit(logo, LIST_X, MARGIN);
    canvas.blit(clock, SCREEN_W - LIST_X - clock.w, MARGIN);
    const Text &hint = list_hints[confirm_cross];
    canvas.blit(hint, LIST_X, SCREEN_H - MARGIN - hint.h);

    if (panel) drawPanel();
    if (fade > 0) canvas.fill(screen, {0, 0, 0, 0xff}, fade);
    SDL_RenderPresent(canvas.renderer);
}

void Launcher::drawGame(int index)
{
    Game &game = games[index];
    int middle = rowMiddle(index);
    // Rows fade out towards the logo above and the hints below.
    float opacity = std::min(1.f, std::min(middle - LIST_TOP, LIST_BOTTOM - middle) / (float)ITEM_H);
    if (opacity <= 0) return;
    float focus = std::max(0.f, 1 - fabsf(index - position));
    int size = THUMB + focus * (FOCUS_THUMB - THUMB);
    SDL_Rect thumb = {LIST_X, middle - size / 2, size, size};

    canvas.fill({thumb.x - 3, thumb.y - 3, size + 6, size + 6}, TEXT, focus * opacity);
    canvas.fill(thumb, BAR, opacity);
    if (game.cover){
        SDL_Rect square = {(COVER_W - COVER_H) / 2, 0, COVER_H, COVER_H};
        SDL_SetTextureAlphaMod(game.cover, 255 * opacity * (0.6f + 0.4f * focus) * coverFade(game));
        SDL_RenderCopy(canvas.renderer, game.cover, &square, &thumb);
    }

    if (!game.label.texture){
        game.label = canvas.text(Canvas::NORMAL, game.name, TEXT);
        game.title = canvas.text(Canvas::TITLE, game.name, TEXT);
    }
    int x = thumb.x + size + 18, max_w = LIST_W - x;
    // The two sizes of the name swap rather than blend, so neither shows as a ghost of the other.
    float small = std::max(0.f, 1 - focus * 2), large = std::max(0.f, focus * 2 - 1);
    canvas.blit(game.label, x, middle - game.label.h / 2, max_w, opacity * small * 0.6f);
    int top = middle - (game.title.h + 6 + game.detail.h) / 2;
    canvas.blit(game.title, x, top, max_w, opacity * large);
    canvas.blit(game.media_loaded ? game.detail : loading, x, top + game.title.h + 6, max_w, opacity * large);
}

// The picker leaves the cover in full view above it.
void Launcher::drawPicker()
{
    SDL_Rect p = pickerRect();
    canvas.fill(p, BAR, 0.9f);
    int right = p.x + p.w - MARGIN;
    for (int row = 0; row < 2; row++){
        int y = p.y + MARGIN / 2 + row * ROW_H, mid = y + (ROW_H - 4) / 2;
        if (row == picker_row) canvas.fill({p.x + MARGIN / 2, y, p.w - MARGIN, ROW_H - 4}, ACCENT);
        const Text &name = picker_names[row], &value = pickerValue(row);
        canvas.blit(name, p.x + MARGIN, mid - name.h / 2);
        canvas.blit(less, right - VALUE_W, mid - less.h / 2);
        canvas.blit(value, right - (VALUE_W + value.w) / 2, mid - value.h / 2);
        canvas.blit(greater, right - greater.w, mid - greater.h / 2);
    }
    canvas.blit(picker_hint, p.x + MARGIN, p.y + p.h - FOOTER_H + (FOOTER_H - picker_hint.h) / 2);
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
