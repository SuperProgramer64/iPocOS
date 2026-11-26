#include <assert.h>
#include "menu.h"

static void touch_release(struct boot_menu *menu, unsigned count)
{
    for (int i = 0; i < MENU_TOUCH_MISS_LIMIT - 1; i++)
        assert(!menu_touch_sample(menu, 1, 0, MENU_HIT_NONE, count));
}

int main(void)
{
    /* Physical button navigation and confirm */
    struct boot_menu menu = {0};
    for (int i = 0; i < 5; i++)
        assert(!menu_sample(&menu, MENU_POWER, 3));
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, 0, 3));
    assert(!menu_sample(&menu, MENU_DOWN, 3));
    assert(!menu_sample(&menu, -1, 3));
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, MENU_DOWN, 3));
    assert(menu.selected == 0);
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, 0, 3));
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, MENU_DOWN, 3));
    assert(menu.selected == 1);
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, 0, 3));
    assert(!menu_sample(&menu, MENU_POWER, 3));
    assert(!menu_sample(&menu, MENU_POWER, 3));
    assert(menu_sample(&menu, MENU_POWER, 3));
    for (int i = 0; i < 3; i++)
        assert(!menu_sample(&menu, 0, 3));
    for (int i = 0; i < 6; i++)
        assert(!menu_sample(&menu, MENU_UP | MENU_DOWN, 3));
    assert(menu.light == 1 && menu.selected == 1);

    /* Touch: 1st tap highlights card 2 without launching; 2nd tap on card 2 launches on lift */
    struct boot_menu tmenu = {0};
    assert(!menu_touch_sample(&tmenu, 0, 1, 2, 3)); /* failed SPI read ignored */
    assert(tmenu.selected == 0 && !tmenu.touch_down);

    assert(!menu_touch_sample(&tmenu, 1, 1, 2, 3)); /* press card 2 */
    assert(tmenu.selected == 2 && tmenu.touch_down);
    /* Single dropped report during contact does NOT falsely lift */
    assert(!menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3));
    assert(tmenu.touch_down);
    assert(!menu_touch_sample(&tmenu, 1, 1, 2, 3));
    touch_release(&tmenu, 3);
    assert(!menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3)); /* 1st tap release does NOT launch */
    assert(!tmenu.touch_down && tmenu.selected == 2);

    /* Drag off before releasing on 2nd tap must cancel launch */
    assert(!menu_touch_sample(&tmenu, 1, 1, 2, 3));
    assert(!menu_touch_sample(&tmenu, 1, 1, MENU_HIT_NONE, 3));
    touch_release(&tmenu, 3);
    assert(!menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3));

    /* Theme icon tap toggles light mode; drag-out cancels */
    assert(!menu_touch_sample(&tmenu, 1, 1, MENU_HIT_THEME, 3));
    touch_release(&tmenu, 3);
    assert(!menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3));
    assert(tmenu.light == 1);

    assert(!menu_touch_sample(&tmenu, 1, 1, MENU_HIT_THEME, 3));
    assert(!menu_touch_sample(&tmenu, 1, 1, 0, 3));
    touch_release(&tmenu, 3);
    assert(!menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3));
    assert(tmenu.light == 1);

    /* Clean 2nd tap inside card 2 launches card 2 */
    assert(!menu_touch_sample(&tmenu, 1, 1, 2, 3));
    touch_release(&tmenu, 3);
    assert(menu_touch_sample(&tmenu, 1, 0, MENU_HIT_NONE, 3) == 1);
    assert(tmenu.selected == 2);
    return 0;
}
