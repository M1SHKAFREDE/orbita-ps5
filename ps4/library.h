// PS5-style library, laid out like the launcher: badge and title, tabs, a 5-column grid of covers
#pragma once
#include <map>
#include <set>
#include <algorithm>
#include "details.h"
#include "library_icon.h"
#define LIB_ID "L:" // the last tile of the home row
#define LIB_SORT "/user/data/ifps5_library.txt"
#define LIB_COLS 5

// small anti-aliased arrow of the round sort button; (cx, cy) is its middle
static void libArrow(uint32_t *fb, int cx, int cy, bool up, uint32_t c, int a) {
    for (int j = -12; j <= 12; j++)
        for (int i = -12; i <= 12; i++) {
            const float px = i + 0.5f, py = up ? j + 0.5f : -(j + 0.5f);
            const float d = fminf(ui::seg(px, py, 0, 9, 0, -8), fminf(ui::seg(px, py, -7, -1, 0, -8), ui::seg(px, py, 7, -1, 0, -8))) - 2.0f;
            const int cov = ui::cover(d);
            if (cov > 0) ui::put(fb, cx + i, cy + j, c, a * cov / 255);
        }
}

struct Library {
    int section = 0, zone = 1, cell = 0, top = 0, row = 0; // zone: 0 tabs, 1 grid, 3 sort list, 4 launch question, 5 sort button (row: focused tab there)
    std::string ask, askName;                              // the title the question is about
    int sort[3] = {0, 0, 0};                               // per section: recent, A-Z, Z-A, size
    std::map<std::string, uint64_t> sizes;
    std::vector<const ui::Game *> list; // what items() built last
    int listed = -1;                    // section * 4 + sort of "list"; -1: build again
    void changed() { listed = -1; }     // the installed titles moved or changed

    static const char *sortName(int i) {
        return i == 0 ? tr("Recent", "Недавние") : i == 1 ? tr("Name A-Z", "Название А-Я")
             : i == 2 ? tr("Name Z-A", "Название Я-А") : tr("Size", "Размер");
    }
    static std::string key(const std::string &s) { // ignores case, both Latin and Cyrillic
        std::string out;
        for (size_t p = 0; p < s.size();) {
            unsigned c = rtl::utf8(s, p);
            if (c >= 'A' && c <= 'Z') c += 32;
            else if (c >= 0x410 && c <= 0x42f) c += 32;
            else if (c == 0x401 || c == 0x451) c = 0x435;
            out += (char)(c >> 8), out += (char)c;
        }
        return out;
    }
    void open(int tab) {
        FILE *f = fopen(LIB_SORT, "r");
        if (f) {
            if (fscanf(f, "%d %d %d", &sort[0], &sort[1], &sort[2]) != 3) sort[0] = sort[1] = sort[2] = 0;
            fclose(f);
        }
        for (int &s : sort) s = s < 0 || s > 3 ? 0 : s;
        section = tab ? 2 : 0, zone = 1, cell = top = 0, row = section, sizes.clear(), changed();
    }
    const std::vector<const ui::Game *> &items(const std::vector<ui::Game> &all, const std::set<std::string> &apps) {
        const int how = sort[section];
        if (listed == section * 4 + how) return list;
        listed = section * 4 + how;
        list.clear(); // "all" is already newest first
        for (auto &g : all)
            if (section == 0 || (apps.count(g.id) != 0) == (section == 2)) list.push_back(&g);
        if (!how) return list;
        // every key is made once, not once per comparison
        std::vector<std::pair<std::string, const ui::Game *>> named;
        std::vector<std::pair<uint64_t, const ui::Game *>> sized;
        for (auto *g : list) {
            if (how != 3) { named.push_back({key(g->name), g}); continue; }
            if (!sizes.count(g->id)) {
                std::string root = g->meta.find("external") != std::string::npos ? "/mnt/ext0/user/" : "/user/";
                sizes[g->id] = fileSize(root + "app/" + g->id + "/app.pkg") + fileSize(root + "patch/" + g->id + "/patch.pkg");
            }
            sized.push_back({sizes[g->id], g});
        }
        std::stable_sort(named.begin(), named.end(), [how](const std::pair<std::string, const ui::Game *> &a,
                                                           const std::pair<std::string, const ui::Game *> &b) {
            return how == 1 ? a.first < b.first : b.first < a.first;
        });
        std::stable_sort(sized.begin(), sized.end(), [](const std::pair<uint64_t, const ui::Game *> &a,
                                                        const std::pair<uint64_t, const ui::Game *> &b) { return a.first > b.first; });
        for (size_t i = 0; i < named.size(); i++) list[i] = named[i].second;
        for (size_t i = 0; i < sized.size(); i++) list[i] = sized[i].second;
        return list;
    }
    // the title under the frame in the grid, or NULL
    const ui::Game *selected(const std::vector<ui::Game> &all, const std::set<std::string> &apps) {
        if (zone != 1) return 0;
        const auto &l = items(all, apps);
        return cell < (int)l.size() ? l[cell] : 0;
    }
    // handles the pad; returns the title to start, or ""; "close" is set on leaving
    std::string input(unsigned down, const std::vector<ui::Game> &all, const std::set<std::string> &apps, bool &close) {
        const bool up = down & ORBIS_PAD_BUTTON_UP, dn = down & ORBIS_PAD_BUTTON_DOWN;
        const bool left = down & ORBIS_PAD_BUTTON_LEFT, right = down & ORBIS_PAD_BUTTON_RIGHT;
        const bool ok = down & ORBIS_PAD_BUTTON_CROSS, back = down & ORBIS_PAD_BUTTON_CIRCLE;
        if (zone == 3) { // sort list
            if (up && row > 0) row--;
            if (dn && row < 3) row++;
            if (ok) {
                sort[section] = row, cell = top = 0, zone = 1, row = section;
                FILE *f = fopen(LIB_SORT, "w");
                if (f) fprintf(f, "%d %d %d\n", sort[0], sort[1], sort[2]), fclose(f);
            }
            if (back) zone = 5;
            return "";
        }
        if (zone == 4) { // row: 0 start, 1 cancel
            if (left) row = 0;
            if (right) row = 1;
            if (!ok && !back) return "";
            zone = 1, row = section;
            return ok && row == 0 ? ask : "";
        }
        if (back) return close = true, "";
        if (down & ORBIS_PAD_BUTTON_SQUARE) return zone = 3, row = sort[section], "";
        const auto &list = items(all, apps);
        const int n = list.size();
        if (cell >= n) cell = n ? n - 1 : 0;
        if (zone == 0) { // tabs: 0 all, 1 games, 2 apps
            if (left && row > 0) row--;
            if (right && row < 2) row++;
            if (section != row) section = row, cell = top = 0;
            if (ok || dn) zone = 1, cell = 0;
        } else if (zone == 5) { // round sort button beside the grid
            if (ok) zone = 3, row = sort[section];
            if (right) zone = 1, cell = cell / LIB_COLS * LIB_COLS;
            if (up) zone = 0, row = section;
        } else { // grid
            if (left) cell % LIB_COLS ? cell-- : (zone = 5);
            if (right && cell + 1 < n) cell++;
            if (up) cell >= LIB_COLS ? cell -= LIB_COLS : (zone = 0, row = section);
            if (dn && n && cell / LIB_COLS < (n - 1) / LIB_COLS) cell = cell + LIB_COLS < n ? cell + LIB_COLS : n - 1;
            if (ok && n) zone = 4, row = 0, ask = list[cell]->id, askName = list[cell]->name;
        }
        if (cell / LIB_COLS < top) top = cell / LIB_COLS;
        if (cell / LIB_COLS > top + 1) top = cell / LIB_COLS - 1;
        return "";
    }
    void draw(uint32_t *fb, FT_Face f, const uint32_t *base, const std::vector<ui::Game> &all, const std::set<std::string> &apps,
              const std::set<std::string> &running, const std::string &status) {
        using namespace ui;
        memcpy(fb, base, W * H * 4);
        const auto &list = items(all, apps);
        if (cell >= (int)list.size()) cell = list.empty() ? 0 : list.size() - 1; // a title was deleted
        if (top > cell / LIB_COLS) top = cell / LIB_COLS;
        const int n = list.size();
        // header: the square badge and the title, as in the launcher
        rrect(fb, 48, 48, 80, 80, 14, 0xffffff, 8);
        for (int k = 0; k < 4; k++) rrect(fb, 68 + k % 2 * 22, 68 + k / 2 * 22, 19, 19, 5, 0xdedddc, 255);
        text(fb, f, 32, 174, 100, tr("Game Library", "Библиотека"), 0xffffff, 255);
        text(fb, f, 24, 1754 - width(f, 24, status), 100, status, 0xffffff, 170);
        // tabs, as in the launcher: the focused one is white, the rest dim
        const char *names[3] = {tr("All", "Все"), tr("Games", "Игры"), tr("Apps", "Приложения")};
        int tx = 174;
        for (int i = 0; i < 3; i++) {
            const std::string name = names[i];
            const int w = width(f, 32, name);
            if (zone == 0 && row == i) focusRing(fb, tx - 27, 122, w + 54, 76, 4, 0, 255); // measured from the launcher: 27 px beside the name
            text(fb, f, 32, tx, 174, name, 0xffffff, i == section || (zone == 0 && row == i) ? 255 : 82);
            tx += w + 24 + 27;
        }
        // round sort button left of the grid
        {
            const int bx = 52, by = 338, on = zone == 5;
            if (on) rrect(fb, bx - 7, by - 7, 86, 86, 43, 0xffffff, 44), focusRing(fb, bx, by, 72, 72, 36, 0, 255);
            else rrect(fb, bx, by, 72, 72, 36, 0x1e212a, 190);
            libArrow(fb, bx + 25, by + 36, true, on ? 0x0b0c10 : 0xffffff, 255);
            libArrow(fb, bx + 47, by + 36, false, on ? 0x0b0c10 : 0xffffff, 255);
        }
        if (list.empty()) {
            text(fb, f, 32, 174, 400, tr("Nothing here", "Здесь пусто"), 0xffffff, 200);
            return;
        }
        const int sel = cell;
        for (int i = top * LIB_COLS; i < n && i < (top + 3) * LIB_COLS; i++) {
            const Game &g = *list[i];
            const int x = 174 + i % LIB_COLS * 321, y = 338 + (i / LIB_COLS - top) * 321;
            if (y >= H) continue;
            const bool on = i == sel && zone == 1;
            // focused cover: 2% larger, ring 5 px outside, badge and name on a dark foot
            const int sx = on ? x - 3 : x, sy = on ? y - 3 : y, ss = on ? 302 : 296;
            if (on) { rrect(fb, sx - 3, sy + 8, ss + 6, ss, 10, 0x000000, 90); focusRing(fb, sx, sy, ss, ss, 6, 5, 245); }
            rrect(fb, sx, sy, ss, ss, 6, 0x1e212a, 255, g.icon);
            if (on) {
                const int from = sy + (int)(ss * 0.45f);
                for (int yy = from; yy < sy + ss - 4 && yy < H; yy++) {
                    const int a = (int)(215 * (float)(yy - from) / (float)(ss * 0.55f));
                    blendRow(fb + yy * W + sx + 3, fb + yy * W + sx + 3, 0x000000, a, ss - 6);
                }
                badge(fb, f, sx + 20, sy + ss - 86, apps.count(g.id) ? "APP" : "PS4", true);
                text(fb, f, 23, sx + 20, sy + ss - 24, clip(g.name, 20), 0xffffff, 255);
            }
            if (running.count(g.id)) { // green dot: this app is open
                rrect(fb, sx + ss - 30, sy + 14, 16, 16, 8, 0x22c55e, 255);
            }
        }
        if (zone == 3) { // sort list under the sort button
            std::vector<std::string> rows;
            for (int i = 0; i < 4; i++) rows.push_back(sortName(i));
            panel(fb, f, base, rows, row, 156, 236);
        }
        if (zone == 4) {
            rrect(fb, 0, 0, W, H, 0, 0x000000, 150);
            menuCard(fb, base, 560, 360, 800, 330, 28);
            centered(fb, f, 38, 960, 446, running.count(ask) ? tr("Return to it?", "Вернуться?") : tr("Start?", "Запустить?"), 0xffffff, 255);
            centered(fb, f, 28, 960, 506, clip(askName, 40), 0xffffff, 190);
            for (int i = 0; i < 2; i++) {
                const int x = 610 + i * 370;
                if (row == i) {
                    rrect(fb, x, 570, 330, 72, 36, ACCENT, 255);
                    centered(fb, f, 27, x + 165, 616, i ? tr("Cancel", "Отмена") : tr("Yes", "Да"), 0x0b0c10, 255);
                } else {
                    rrect(fb, x, 570, 330, 72, 36, 0x1e2028, 190);
                    centered(fb, f, 27, x + 165, 616, i ? tr("Cancel", "Отмена") : tr("Yes", "Да"), 0xffffff, 255);
                }
            }
        }
    }
};
// home tile
static uint32_t *libraryIcon() {
    static uint32_t p[220 * 220];
    static bool ready = false;
    if (ready) return p;
    ready = true;
    int w = 0, h = 0, c = 0;
    unsigned char *s = stbi_load_from_memory(LIBRARY_PNG, sizeof(LIBRARY_PNG), &w, &h, &c, 3);
    for (int i = 0; i < 220 * 220; i++)
        p[i] = s && w == 220 && h == 220 ? s[i * 3] << 16 | s[i * 3 + 1] << 8 | s[i * 3 + 2] : 0x1c2c55;
    stbi_image_free(s);
    return p;
}
