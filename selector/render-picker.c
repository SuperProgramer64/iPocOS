#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mtkdbg.h"
#define IOS16_ONLY
#define BOOT_PICKER_PREVIEW
#include "splash.h"

static uint32_t pixels[PANEL_W * PANEL_H];

static int verify_redraw(void)
{
    struct boot_menu menu = { .selected = START_16 };
    size_t size = sizeof(pixels);
    uint32_t *snapshot = malloc(size);
    if (!snapshot)
        return EXIT_FAILURE;
    draw_boot_menu(&menu);
    memcpy(snapshot, pixels, size);
    menu.selected = START_ANDROID;
    draw_boot_card(&menu, START_16);
    draw_boot_card(&menu, START_ANDROID);
    unsigned end = PICKER_TOP + PICKER_STEP + PICKER_HEIGHT;
    size_t prefix = PICKER_TOP * PANEL_W * sizeof(uint32_t);
    size_t suffix = end * PANEL_W;
    int outside_unchanged =
        memcmp(snapshot, pixels, prefix) == 0 &&
        memcmp(snapshot + suffix, pixels + suffix, size - suffix * sizeof(uint32_t)) == 0;
    memcpy(snapshot, pixels, size);
    draw_boot_menu(&menu);
    int same_as_full_redraw = memcmp(snapshot, pixels, size) == 0;

    /* Verify circular-wave dark -> light -> dark matches direct draw_boot_menu bit-for-bit */
    menu.light = 1;
    draw_boot_menu(&menu);
    memcpy(snapshot, pixels, size);
    menu.light = 0;
    draw_boot_menu(&menu);
    menu.light = 1;
    animate_theme_reveal(&menu, 1, THEME_FRAMES);
    int reveal_to_light_exact = memcmp(snapshot, pixels, size) == 0;

    menu.light = 0;
    draw_boot_menu(&menu);
    memcpy(snapshot, pixels, size);
    menu.light = 1;
    draw_boot_menu(&menu);
    menu.light = 0;
    animate_theme_reveal(&menu, 1, THEME_FRAMES);
    int reveal_to_dark_exact = memcmp(snapshot, pixels, size) == 0;

    int hit_ok =
        picker_hit_test(THEME_BTN_X + THEME_BTN_SIZE / 2u, THEME_BTN_Y + THEME_BTN_SIZE / 2u, START_COUNT) == MENU_HIT_THEME &&
        picker_hit_test(PICKER_LEFT + 100u, PICKER_TOP + 50u, START_COUNT) == START_16 &&
        picker_hit_test(PICKER_LEFT + 100u, PICKER_TOP + PICKER_STEP + 50u, START_COUNT) == START_ANDROID &&
        picker_hit_test(PICKER_LEFT + 100u, PICKER_TOP + 2u * PICKER_STEP + 50u, START_COUNT) == START_RECOVERY &&
        picker_hit_test(10u, 10u, START_COUNT) == MENU_HIT_NONE;

    int slowpoke_exact = 1;
    /* Compare sequential dirty updates against a fresh full render at each phase. */
    for (unsigned light = 0; light <= 1; light++) {
        for (unsigned step = 1; step <= SLOWPOKE_FRAMES; step++) {
            preview_play_animation = 0;
            show_slowpoke_splash_at(light, START_ANDROID, 1, step);
            memcpy(snapshot, pixels, size);
            preview_play_animation = 1;
            show_slowpoke_splash_at(light, START_ANDROID, 1, step);
            slowpoke_exact &= memcmp(snapshot, pixels, size) == 0;
        }
    }
    uint64_t full = (uint64_t)(SLOWPOKE_FRAMES + 1) * SLOWPOKE_BOX_W * SLOWPOKE_BOX_H;
    printf("Slowpoke sprite copy: %llu / %llu pixels (%.1f%%)\n",
           (unsigned long long)preview_sprite_pixels, (unsigned long long)full,
           100.0 * preview_sprite_pixels / full);
    slowpoke_exact &= preview_sprite_pixels * 2 < full;
    preview_play_animation = 0;
    free(snapshot);
    return outside_unchanged && same_as_full_redraw && reveal_to_light_exact &&
           reveal_to_dark_exact && hit_ok && slowpoke_exact ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int dump_ppm(void)
{
    printf("P6\n%u %u\n255\n", PANEL_W, PANEL_H);
    for (unsigned i = 0; i < PANEL_W * PANEL_H; i++) {
        unsigned char rgb[] = {pixels[i] >> 16, pixels[i] >> 8, pixels[i]};
        if (fwrite(rgb, sizeof(rgb), 1, stdout) != 1)
            return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "0";
    struct boot_menu menu = { .selected = START_16, .light = 0 };
    fbcon_init((uintptr_t)pixels, PANEL_W * sizeof(uint32_t), 0, 1);
    if (strcmp(mode, "verify") == 0)
        return verify_redraw();
    if (strcmp(mode, "reveal-light") == 0) {
        menu.light = 0;
        draw_boot_menu(&menu);
        menu.light = 1;
        animate_theme_reveal(&menu, 1, THEME_FRAMES * 45u / 100u);
    } else if (strcmp(mode, "reveal-dark") == 0) {
        menu.light = 1;
        draw_boot_menu(&menu);
        menu.light = 0;
        animate_theme_reveal(&menu, 1, THEME_FRAMES * 55u / 100u);
    } else if (strcmp(mode, "splash-dark") == 0) {
        show_slowpoke_splash_at(0, START_ANDROID, 1, SLOWPOKE_FRAMES);
    } else if (strcmp(mode, "splash-light") == 0) {
        show_slowpoke_splash_at(1, START_ANDROID, 1, SLOWPOKE_FRAMES);
    } else if (strcmp(mode, "splash-dark-small") == 0) {
        show_slowpoke_splash_at(0, START_16, 1, 2u);
    } else {
        menu.light = mode[0] == '1';
        draw_boot_menu(&menu);
    }
    return dump_ppm();
}
