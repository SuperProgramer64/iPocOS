#ifndef HAKIOS_RECOVERY_MENU_H
#define HAKIOS_RECOVERY_MENU_H

enum { MENU_POWER = 1 << 1, MENU_DOWN = 1 << 3, MENU_UP = 1 << 4 };
enum { MENU_HIT_NONE = -1, MENU_HIT_THEME = -2 };
enum { MENU_TOUCH_MISS_LIMIT = 3 };

struct boot_menu {
    unsigned selected;
    int sample;
    unsigned consecutive;
    int armed;
    int light;
    int touch_down;
    int touch_origin;
    int touch_last_hit;
    int touch_selected_now;
    unsigned touch_misses;
};

/* A clean release arms the next press, including after a read error. */
static inline int menu_sample(struct boot_menu *menu, int keys, unsigned count)
{
    if (keys < 0) {
        menu->consecutive = 0;
        menu->armed = 0;
        return 0;
    }
    keys &= MENU_POWER | MENU_DOWN | MENU_UP;
    if (keys != menu->sample) {
        menu->sample = keys;
        menu->consecutive = 0;
    }
    if (menu->consecutive >= 3 || ++menu->consecutive != 3)
        return 0;
    if (!keys) {
        menu->armed = 1;
        return 0;
    }
    if (!menu->armed)
        return 0;
    menu->armed = 0;
    if (keys == (MENU_UP | MENU_DOWN))
        menu->light = !menu->light;
    if (keys == MENU_UP)
        menu->selected = (menu->selected + count - 1) % count;
    if (keys == MENU_DOWN)
        menu->selected = (menu->selected + 1) % count;
    return keys == MENU_POWER;
}

/*
 * Touch interaction: 1st tap highlights a card; 2nd tap on the already-selected card confirms and launches it
 * on release inside that card. Tapping the theme toggle icon switches between dark and light mode.
 */
static inline int menu_touch_sample(struct boot_menu *menu, int read_ok, int finger_down, int hit, unsigned count)
{
    if (!read_ok)
        return 0;
    if (!menu->touch_down) {
        if (!finger_down)
            return 0;
        menu->touch_down = 1;
        menu->touch_misses = 0;
        menu->touch_origin = hit;
        menu->touch_last_hit = hit;
        menu->touch_selected_now = 0;
        if (hit >= 0 && (unsigned)hit < count && (unsigned)hit != menu->selected) {
            menu->selected = (unsigned)hit;
            menu->touch_selected_now = 1;
        }
        return 0;
    }

    if (finger_down) {
        menu->touch_misses = 0;
        menu->touch_last_hit = hit;
        return 0;
    }

    if (++menu->touch_misses < MENU_TOUCH_MISS_LIMIT)
        return 0;

    menu->touch_down = 0;
    menu->touch_misses = 0;
    if (menu->touch_origin == MENU_HIT_THEME && menu->touch_last_hit == MENU_HIT_THEME) {
        menu->light = !menu->light;
        return 0;
    }
    if (menu->touch_origin >= 0 && menu->touch_origin == menu->touch_last_hit &&
        !menu->touch_selected_now && (unsigned)menu->touch_origin < count) {
        menu->selected = (unsigned)menu->touch_origin;
        return 1;
    }
    return 0;
}
#endif
