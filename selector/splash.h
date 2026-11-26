#include "menu.h"
#include "animation-clock.h"
#include "span-geometry.h"

#ifdef IOS16_ONLY
enum { START_16, START_ANDROID, START_RECOVERY, START_COUNT };
#define DEFAULT_SYSTEM START_16
#else
enum { START_18, START_16, START_RECOVERY, START_COUNT };
#define DEFAULT_SYSTEM START_18
#endif

struct picker_mask {
    unsigned width, height, bytes;
    const uint8_t *runs;
};

#include "picker-font.h"
#include "slowpoke-sprite.h"

static const struct picker_mask *const picker_details[START_COUNT] = {
#ifdef IOS16_ONLY
    &mask_hackios, NULL, NULL
#else
    &mask_experiment, &mask_hackios, &mask_orangefox
#endif
};

enum {
    PICKER_LEFT = 104,
    PICKER_TOP = 1030,
    PICKER_HEIGHT = 174,
    PICKER_STEP = 200,
    THEME_BTN_SIZE = 104,
    THEME_BTN_X = PANEL_W - PICKER_LEFT - THEME_BTN_SIZE,
    THEME_BTN_Y = 796,
    THEME_HIT_PAD = 24,
    UI_BAND_TOP = 740,
    UI_BAND_BOT = 1800,
    UI_BAND_H = UI_BAND_BOT - UI_BAND_TOP,
    THEME_R_MAX = 2160,
    THEME_FRAMES = 27,
    THEME_DURATION_MS = 450
};

#define PICKER_SCRATCH_BASE 0x50000000ULL
#define SLOWPOKE_PAD_L 96u
#define SLOWPOKE_PAD_R 156u
#define SLOWPOKE_PAD_T 140u
#define SLOWPOKE_PAD_B 48u
#define SLOWPOKE_BOX_W (SLOWPOKE_W + SLOWPOKE_PAD_L + SLOWPOKE_PAD_R)
#define SLOWPOKE_BOX_H (SLOWPOKE_H + SLOWPOKE_PAD_T + SLOWPOKE_PAD_B)
#define SLOWPOKE_SY    1040u
#define SLOWPOKE_FRAMES 84u
#define SLOWPOKE_DURATION_MS 1344u

struct splash_surf {
    uintptr_t base;
    uint32_t pitch;
    uint32_t y_origin;
    uint32_t y_limit;
};

#ifdef BOOT_PICKER_PREVIEW
static uint32_t preview_ui_band[UI_BAND_H * PANEL_W];
static uint32_t preview_slowpoke_base[SLOWPOKE_BOX_H * SLOWPOKE_BOX_W];
static uint32_t preview_slowpoke_frame[SLOWPOKE_BOX_H * SLOWPOKE_BOX_W];
static int preview_play_animation;
static uint64_t preview_sprite_pixels;
#endif

static inline struct splash_surf fb_surf(void)
{
    return (struct splash_surf){ (uintptr_t)fbc.base, fbc.pitch, 0u, PANEL_H };
}

static inline void fb_fill_span64(uintptr_t row_base, uint32_t x0, uint32_t x1, uint32_t color)
{
    if (x1 > PANEL_W)
        x1 = PANEL_W;
    if (x0 >= x1)
        return;
    uintptr_t addr = row_base + (uintptr_t)x0 * 4u;
    if ((addr & 7u) != 0u) {
        *(volatile uint32_t *)addr = color;
        addr += 4u;
        x0++;
    }
    uint64_t color64 = ((uint64_t)color << 32) | (uint64_t)color;
    while (x0 + 2u <= x1) {
        *(volatile uint64_t *)addr = color64;
        addr += 8u;
        x0 += 2u;
    }
    if (x0 < x1)
        *(volatile uint32_t *)addr = color;
}

static inline void fb_copy_span64(uintptr_t dst_row, const uint32_t *src_row, uint32_t x0, uint32_t x1)
{
    if (x1 > PANEL_W)
        x1 = PANEL_W;
    if (x0 >= x1)
        return;
    uintptr_t d = dst_row + (uintptr_t)x0 * 4u;
    uintptr_t s = (uintptr_t)(src_row + x0);
    if (((d ^ s) & 7u) == 0u) {
        if ((d & 7u) != 0u) {
            *(volatile uint32_t *)d = *(const uint32_t *)s;
            d += 4u;
            s += 4u;
            x0++;
        }
        while (x0 + 2u <= x1) {
            *(volatile uint64_t *)d = *(const uint64_t *)s;
            d += 8u;
            s += 8u;
            x0 += 2u;
        }
        if (x0 < x1)
            *(volatile uint32_t *)d = *(const uint32_t *)s;
    } else {
        while (x0 < x1) {
            *(volatile uint32_t *)d = *(const uint32_t *)s;
            d += 4u;
            s += 4u;
            x0++;
        }
    }
}

static void surf_rect(struct splash_surf surf, unsigned x, unsigned y,
                      unsigned w, unsigned h, uint32_t color)
{
    if (x >= PANEL_W || !w || !h)
        return;
    unsigned x1 = x + w;
    if (x1 > PANEL_W)
        x1 = PANEL_W;
    unsigned y1 = y + h;
    if (y1 > surf.y_limit)
        y1 = surf.y_limit;
    if (y < surf.y_origin)
        y = surf.y_origin;
    for (unsigned row = y; row < y1; row++)
        fb_fill_span64(surf.base + (uintptr_t)(row - surf.y_origin) * surf.pitch, x, x1, color);
}

static inline uint32_t isqrt32(uint32_t n)
{
    uint32_t x = n;
    uint32_t y = 0;
    uint32_t bit = 1u << 30;
    while (bit > x)
        bit >>= 2;
    while (bit != 0) {
        if (x >= y + bit) {
            x -= y + bit;
            y = (y >> 1) + bit;
        } else {
            y >>= 1;
        }
        bit >>= 2;
    }
    return y;
}

static uint32_t picker_blend(uint32_t fg, uint32_t bg, unsigned alpha)
{
    uint32_t color = 0xff000000u;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned fore = (fg >> shift) & 255u;
        unsigned back = (bg >> shift) & 255u;
        color |= ((fore * alpha + back * (15u - alpha) + 7u) / 15u) << shift;
    }
    return color;
}

static inline uint32_t blend_alpha255(uint32_t fg, uint32_t bg, unsigned a)
{
    if (a == 0u)
        return bg;
    if (a >= 255u)
        return 0xff000000u | (fg & 0x00ffffffu);
    uint32_t color = 0xff000000u;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned fore = (fg >> shift) & 255u;
        unsigned back = (bg >> shift) & 255u;
        color |= ((fore * a + back * (255u - a) + 127u) / 255u) << shift;
    }
    return color;
}

static void picker_text_surf(struct splash_surf surf, unsigned x, unsigned y,
                             uint32_t fg, uint32_t bg, const struct picker_mask *mask)
{
    uint32_t colors[16];
    for (unsigned a = 1; a < 16; a++)
        colors[a] = picker_blend(fg, bg, a);

    unsigned column = 0, row = 0;
    for (unsigned i = 0; i < mask->bytes; i++) {
        unsigned length = (mask->runs[i] & 15u) + 1u;
        unsigned alpha = mask->runs[i] >> 4;
        while (length) {
            unsigned room = mask->width - column;
            unsigned span = length < room ? length : room;
            if (alpha)
                surf_rect(surf, x + column, y + row, span, 1u, colors[alpha]);
            length -= span;
            column += span;
            if (column == mask->width) {
                column = 0;
                row++;
            }
        }
    }
}

static void picker_text(unsigned x, unsigned y, uint32_t fg, uint32_t bg,
                        const struct picker_mask *mask)
{
    picker_text_surf(fb_surf(), x, y, fg, bg, mask);
}

static unsigned corner_inset(unsigned row, unsigned radius)
{
    unsigned y = radius - row - 1u;
    unsigned x = radius;
    while (x > 0 && x * x + y * y > radius * radius)
        x--;
    return radius - x;
}

static void picker_rounded_rect_surf(struct splash_surf surf, unsigned x, unsigned y,
                                     unsigned w, unsigned h, unsigned radius, uint32_t color)
{
    if (radius * 2u > w) radius = w / 2u;
    if (radius * 2u > h) radius = h / 2u;
    for (unsigned row = 0; row < radius; row++) {
        unsigned inset = corner_inset(row, radius);
        surf_rect(surf, x + inset, y + row, w - 2u * inset, 1u, color);
        surf_rect(surf, x + inset, y + h - row - 1u, w - 2u * inset, 1u, color);
    }
    surf_rect(surf, x, y + radius, w, h - 2u * radius, color);
}

static void picker_card_surf(struct splash_surf surf, unsigned x, unsigned y,
                             unsigned w, unsigned h, uint32_t color)
{
    picker_rounded_rect_surf(surf, x, y, w, h, 28u, color);
}

struct picker_palette {
    uint32_t bg, fg, muted, accent, active, inactive, theme_bg, theme_pressed, theme_fg;
};

static struct picker_palette picker_colors(int light)
{
    if (light)
        return (struct picker_palette){
            0xfff6f7f9u, 0xff141821u, 0xff50586bu, 0xff244bbeu,
            0xffe1e9ffu, 0xffe9ebf0u, 0xffe4e8f2u, 0xffd0daeeu, 0xff244bbeu
        };
    return (struct picker_palette){
        0xff000000u, 0xfff5f7fbu, 0xffaeb9cdu, 0xff88abffu,
        0xff182748u, 0xff11141bu, 0xff161c28u, 0xff24324au, 0xffffd166u
    };
}

static void draw_theme_button_surf(struct splash_surf surf, const struct boot_menu *menu, int pressed)
{
    struct picker_palette p = picker_colors(menu->light);
    uint32_t fill = pressed ? p.theme_pressed : p.theme_bg;
    const struct picker_mask *icon = menu->light ? &mask_moon : &mask_sun;
    picker_rounded_rect_surf(surf, THEME_BTN_X, THEME_BTN_Y, THEME_BTN_SIZE, THEME_BTN_SIZE,
                             THEME_BTN_SIZE / 2u, fill);
    picker_text_surf(surf, THEME_BTN_X + (THEME_BTN_SIZE - icon->width) / 2u,
                     THEME_BTN_Y + (THEME_BTN_SIZE - icon->height) / 2u,
                     p.theme_fg, fill, icon);
}

static inline void draw_theme_button(const struct boot_menu *menu, int pressed)
{
    draw_theme_button_surf(fb_surf(), menu, pressed);
}

static int picker_hit_test(unsigned px, unsigned py, unsigned count)
{
    if (px + THEME_HIT_PAD >= THEME_BTN_X && px <= THEME_BTN_X + THEME_BTN_SIZE + THEME_HIT_PAD &&
        py + THEME_HIT_PAD >= THEME_BTN_Y && py <= THEME_BTN_Y + THEME_BTN_SIZE + THEME_HIT_PAD)
        return MENU_HIT_THEME;
    if (px >= PICKER_LEFT && px < PANEL_W - PICKER_LEFT) {
        for (unsigned i = 0; i < count; i++) {
            unsigned y = PICKER_TOP + i * PICKER_STEP;
            if (py >= y && py < y + PICKER_HEIGHT)
                return (int)i;
        }
    }
    return MENU_HIT_NONE;
}

static void draw_boot_card_surf(struct splash_surf surf, const struct boot_menu *menu, unsigned i)
{
#ifdef IOS16_ONLY
    const struct picker_mask *titles[] = {&mask_ios16, &mask_android, &mask_recovery};
#else
    const struct picker_mask *titles[] = {&mask_ios18, &mask_ios16, &mask_recovery};
#endif
    const struct picker_mask *detail = picker_details[i];
    const unsigned width = PANEL_W - 2u * PICKER_LEFT;
    unsigned y = PICKER_TOP + i * PICKER_STEP;
    struct picker_palette p = picker_colors(menu->light);
    int selected = i == menu->selected;
    uint32_t fill = selected ? p.active : p.inactive;
    picker_card_surf(surf, PICKER_LEFT, y, width, PICKER_HEIGHT, fill);
    if (selected)
        surf_rect(surf, PICKER_LEFT + 28u, y + 49u, 6u, 76u, p.accent);
    const unsigned title_y = detail ? 35u : (PICKER_HEIGHT - titles[i]->height) / 2u;
    picker_text_surf(surf, PICKER_LEFT + 66u, y + title_y, p.fg, fill, titles[i]);
    if (detail)
        picker_text_surf(surf, PICKER_LEFT + 66u, y + 110u, p.muted, fill, detail);
    if (selected)
        picker_text_surf(surf, PICKER_LEFT + width - 94u, y + 65u, p.accent, fill, &mask_arrow);
}

static void draw_boot_card(const struct boot_menu *menu, unsigned i)
{
    draw_boot_card_surf(fb_surf(), menu, i);
}

static void draw_boot_menu_surf(struct splash_surf surf, const struct boot_menu *menu)
{
    struct picker_palette p = picker_colors(menu->light);
    surf_rect(surf, 0, surf.y_origin, PANEL_W, surf.y_limit - surf.y_origin, p.bg);
    surf_rect(surf, PICKER_LEFT, 746u, 84u, 8u, p.accent);
    picker_text_surf(surf, PICKER_LEFT, 792u, p.fg, p.bg, &mask_brand);
    draw_theme_button_surf(surf, menu, menu->touch_down && menu->touch_origin == MENU_HIT_THEME &&
                                       menu->touch_last_hit == MENU_HIT_THEME);
    picker_text_surf(surf, PICKER_LEFT, 928u, p.muted, p.bg, &mask_subtitle);
    for (unsigned i = 0; i < START_COUNT; i++)
        draw_boot_card_surf(surf, menu, i);
    picker_text_surf(surf, PICKER_LEFT, PICKER_TOP + START_COUNT * PICKER_STEP + 42u,
                     p.muted, p.bg, &mask_navigation);
    picker_text_surf(surf, PICKER_LEFT, PICKER_TOP + START_COUNT * PICKER_STEP + 98u,
                     p.muted, p.bg, &mask_theme);
}

static void draw_boot_menu(const struct boot_menu *menu)
{
    draw_boot_menu_surf(fb_surf(), menu);
}

static uint32_t *picker_band_buf(int allow_scratch)
{
    if (!allow_scratch)
        return (uint32_t *)0;
#ifdef BOOT_PICKER_PREVIEW
    return preview_ui_band;
#else
    return (uint32_t *)PICKER_SCRATCH_BASE;
#endif
}

static inline void paint_reveal_span(const uint32_t *band, uint32_t new_bg,
                                     unsigned y, unsigned x0, unsigned x1)
{
    if (x0 >= x1)
        return;
    uintptr_t row = (uintptr_t)fbc.base + (uintptr_t)y * fbc.pitch;
    if (y >= UI_BAND_TOP && y < UI_BAND_BOT && band)
        fb_copy_span64(row, band + (y - UI_BAND_TOP) * PANEL_W, x0, x1);
    else
        fb_fill_span64(row, x0, x1, new_bg);
}

static void animate_theme_reveal_step(const uint32_t *band, uint32_t new_bg,
                                      int have_prev, unsigned r0, unsigned r1)
{
    const unsigned cx = THEME_BTN_X + THEME_BTN_SIZE / 2u;
    const unsigned cy = THEME_BTN_Y + THEME_BTN_SIZE / 2u;
    unsigned y_min = cy > r1 ? cy - r1 : 0u;
    unsigned y_max = cy + r1 < PANEL_H ? cy + r1 : PANEL_H - 1u;
    unsigned first_dy = cy - y_min;
    unsigned dx1 = isqrt32(r1 * r1 - first_dy * first_dy);
    unsigned dx0 = 0;
    int inside_previous = 0;
    for (unsigned y = y_min; y <= y_max; y++) {
        uint32_t dy = y >= cy ? y - cy : cy - y;
        dx1 = circle_next_edge(r1, dy, dx1);
        unsigned l1 = dx1 <= cx ? cx - dx1 : 0u;
        unsigned r1x = cx + dx1 + 1u < PANEL_W ? cx + dx1 + 1u : PANEL_W;
        if (!have_prev || dy > r0) {
            paint_reveal_span(band, new_bg, y, l1, r1x);
        } else {
            if (!inside_previous) {
                dx0 = isqrt32(r0 * r0 - dy * dy);
                inside_previous = 1;
            } else {
                dx0 = circle_next_edge(r0, dy, dx0);
            }
            unsigned l0 = dx0 <= cx ? cx - dx0 : 0u;
            unsigned r0x = cx + dx0 + 1u < PANEL_W ? cx + dx0 + 1u : PANEL_W;
            paint_reveal_span(band, new_bg, y, l1, l0);
            paint_reveal_span(band, new_bg, y, r0x, r1x);
        }
    }
}

static unsigned theme_reveal_radius(unsigned step, unsigned total)
{
    if (step == 0u)
        return THEME_BTN_SIZE / 2u + 4u;
    if (step >= total)
        return THEME_R_MAX;
    uint64_t t = ((uint64_t)step * 1024u) / total;
    /* Smoothstep ease-in-out so the circular wave sweeps smoothly across the cards and UI. */
    uint64_t eased = (t * t * (3072u - 2u * t)) >> 20;
    unsigned r0 = THEME_BTN_SIZE / 2u + 4u;
    return r0 + (unsigned)(((uint64_t)(THEME_R_MAX - r0) * eased) >> 10);
}

#ifndef BOOT_PICKER_PREVIEW
static void picker_log_animation(const char *name, uint64_t start, uint64_t freq,
                                 unsigned rendered, unsigned scheduled)
{
    plog_puts("iPocOS: ");
    plog_puts(name);
    plog_puts(" frames ");
    dbg_dec_to_plog(rendered);
    plog_puts("/");
    dbg_dec_to_plog(scheduled);
    plog_puts(" ms ");
    dbg_dec_to_plog((dbg_ticks() - start) * 1000u / freq);
    plog_puts("\n");
}
static unsigned picker_next_frame(uint64_t start, uint64_t freq, unsigned duration,
                                  unsigned frames, unsigned next)
{
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t target = start + animation_deadline(freq, duration, frames, next);
    uint64_t now;
    while ((now = dbg_ticks()) < target)
        __asm__ volatile("yield");
    return animation_step(now - start, freq, duration, frames, next);
}
#endif

static void animate_theme_reveal(const struct boot_menu *menu, int allow_scratch, unsigned max_step)
{
    uint32_t *band = picker_band_buf(allow_scratch);
    if (!band) {
        draw_boot_menu(menu);
        return;
    }
    struct splash_surf bsurf = { (uintptr_t)band, PANEL_W * 4u, UI_BAND_TOP, UI_BAND_BOT };
    draw_boot_menu_surf(bsurf, menu);
    struct picker_palette p = picker_colors(menu->light);
    unsigned limit = max_step < THEME_FRAMES ? max_step : THEME_FRAMES;
#ifndef BOOT_PICKER_PREVIEW
    uint64_t freq = dbg_freq();
    uint64_t start = dbg_ticks();
    unsigned rendered = 0;
#endif
    unsigned prev_r = 0;
    for (unsigned step = 0;;) {
        unsigned r = theme_reveal_radius(step, THEME_FRAMES);
        animate_theme_reveal_step(band, p.bg, step != 0, prev_r, r);
        prev_r = r;
#ifndef BOOT_PICKER_PREVIEW
        rendered++;
#endif
        if (step >= limit)
            break;
        step++;
#ifndef BOOT_PICKER_PREVIEW
        step = picker_next_frame(start, freq, THEME_DURATION_MS, THEME_FRAMES, step);
#endif
    }
#ifndef BOOT_PICKER_PREVIEW
    picker_log_animation("theme", start, freq, rendered, limit + 1);
#endif
}

/* ---- Animated Slowpoke Boot Splash ---- */

static void slowpoke_decode_base(uint32_t *base_buf, uint32_t bg)
{
    for (unsigned i = 0; i < SLOWPOKE_BOX_W * SLOWPOKE_BOX_H; i++)
        base_buf[i] = bg;

    uint32_t blended_palette[sizeof(slowpoke_palette) / sizeof(slowpoke_palette[0])];
    for (unsigned color = 1; color < sizeof(slowpoke_palette) / sizeof(slowpoke_palette[0]); color++)
        blended_palette[color] = blend_alpha255(slowpoke_palette[color], bg, slowpoke_palette[color] >> 24);
    unsigned pix = 0;
    const unsigned total = SLOWPOKE_W * SLOWPOKE_H;
    unsigned i = 0;
    while (i < SLOWPOKE_RLE_LEN && pix < total) {
        uint8_t b = slowpoke_rle[i++];
        if (b < 128u) {
            unsigned cnt = (unsigned)b + 1u;
            while (cnt-- && i < SLOWPOKE_RLE_LEN && pix < total) {
                uint8_t idx = slowpoke_rle[i++];
                if (idx) {
                    unsigned x = SLOWPOKE_PAD_L + (pix % SLOWPOKE_W);
                    unsigned y = SLOWPOKE_PAD_T + (pix / SLOWPOKE_W);
                    base_buf[y * SLOWPOKE_BOX_W + x] = blended_palette[idx];
                }
                pix++;
            }
        } else {
            unsigned cnt = (unsigned)(b - 128u) + 3u;
            uint8_t idx = i < SLOWPOKE_RLE_LEN ? slowpoke_rle[i++] : 0u;
            uint32_t blended = idx ? blended_palette[idx] : 0u;
            while (cnt-- && pix < total) {
                if (idx) {
                    unsigned x = SLOWPOKE_PAD_L + (pix % SLOWPOKE_W);
                    unsigned y = SLOWPOKE_PAD_T + (pix / SLOWPOKE_W);
                    base_buf[y * SLOWPOKE_BOX_W + x] = blended;
                }
                pix++;
            }
        }
    }
}

struct slowpoke_damage {
    unsigned left, top, right, bottom;
};

static void slowpoke_damage_add(struct slowpoke_damage *dirty, int x0, int y0, int x1, int y1)
{
    unsigned left = x0 > 0 ? (unsigned)x0 : 0;
    unsigned top = y0 > 0 ? (unsigned)y0 : 0;
    unsigned right = x1 < (int)SLOWPOKE_BOX_W ? (unsigned)x1 : SLOWPOKE_BOX_W;
    unsigned bottom = y1 < (int)SLOWPOKE_BOX_H ? (unsigned)y1 : SLOWPOKE_BOX_H;
    if (x1 <= 0 || y1 <= 0 || left >= right || top >= bottom)
        return;
    if (left < dirty->left) dirty->left = left;
    if (top < dirty->top) dirty->top = top;
    if (right > dirty->right) dirty->right = right;
    if (bottom > dirty->bottom) dirty->bottom = bottom;
}

static void slowpoke_draw_bubble(uint32_t *frame_buf, unsigned r, struct slowpoke_damage *dirty)
{
    if (r < 6u)
        return;
    int nx = (int)(SLOWPOKE_PAD_L + SLOWPOKE_NOSE_X);
    int ny = (int)(SLOWPOKE_PAD_T + SLOWPOKE_NOSE_Y);
    int bx = nx + (SLOWPOKE_BUBBLE_DX * (int)r) / 100;
    int by = ny + (SLOWPOKE_BUBBLE_DY * (int)r) / 100;

    int hx = bx - (int)(r * 36u) / 100;
    int hy = by - (int)(r * 36u) / 100;
    int sx2 = bx + (int)(r * 30u) / 100;
    int sy2 = by + (int)(r * 32u) / 100;

    int x0 = bx - (int)r - 3; if (x0 < 0) x0 = 0;
    int x1 = bx + (int)r + 3; if (x1 >= (int)SLOWPOKE_BOX_W) x1 = (int)SLOWPOKE_BOX_W - 1;
    int y0 = by - (int)r - 3; if (y0 < 0) y0 = 0;
    int y1 = by + (int)r + 3; if (y1 >= (int)SLOWPOKE_BOX_H) y1 = (int)SLOWPOKE_BOX_H - 1;

    slowpoke_damage_add(dirty, x0, y0, x1 + 1, y1 + 1);
    uint32_t r2 = r * r;
    uint32_t outer_r2 = (r + 2u) * (r + 2u);
    uint32_t hi_r = (r * 24u) / 100u;
    if (hi_r < 3u) hi_r = 3u;
    uint32_t hi_r2 = hi_r * hi_r;
    uint32_t sp_r = (r * 10u) / 100u;
    if (sp_r < 2u) sp_r = 2u;
    uint32_t sp_r2 = sp_r * sp_r;

    for (int y = y0; y <= y1; y++) {
        uint32_t *row = frame_buf + (unsigned)y * SLOWPOKE_BOX_W;
        int dy = y - by;
        for (int x = x0; x <= x1; x++) {
            int dx = x - bx;
            uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
            if (d2 >= outer_r2)
                continue;
            uint32_t bg = row[x];
            if (d2 >= r2) {
                /* Soft crisp outer rim */
                uint32_t rim_d = d2 - r2;
                uint32_t denom = outer_r2 - r2;
                unsigned ea = rim_d < denom ? ((denom - rim_d) * 145u) / denom : 0u;
                row[x] = blend_alpha255(0xff7baed8u, bg, ea);
                continue;
            }
            /* Normalized r^2 in 0..256 */
            uint32_t u = (d2 * 256u) / r2;
            /* Airy center (alpha ~60) smoothly rising to translucent rim (alpha ~195) */
            unsigned tint_a = 62u + ((u * u * 134u) >> 16);
            uint32_t tint = 0xffdaf0ffu;
            if (u >= 218u) {
                unsigned edge_t = ((u - 218u) * 255u) / 38u;
                tint = blend_alpha255(0xff84b8e4u, 0xffdaf0ffu, edge_t);
            }
            uint32_t col = blend_alpha255(tint, bg, tint_a);

            /* Primary upper-left glossy highlight */
            int hdx = x - hx;
            int hdy = y - hy;
            /* Tilt ellipse slightly diagonally (-0.5*x + 0.86*y stretched) via simple squash */
            uint32_t hd2 = (uint32_t)(hdx * hdx + ((hdy * 13) / 10) * ((hdy * 13) / 10));
            if (hd2 < hi_r2) {
                unsigned ha = ((hi_r2 - hd2) * 235u) / hi_r2;
                col = blend_alpha255(0xffffffffu, col, ha);
            }
            /* Tiny secondary bounce highlight lower-right */
            int sdx = x - sx2;
            int sdy = y - sy2;
            uint32_t sd2 = (uint32_t)(sdx * sdx + sdy * sdy);
            if (sd2 < sp_r2) {
                unsigned sa = ((sp_r2 - sd2) * 165u) / sp_r2;
                col = blend_alpha255(0xffffffffu, col, sa);
            }
            row[x] = col;
        }
    }
}

static void slowpoke_draw_mask_box(uint32_t *frame_buf, int bx, int by,
                                   uint32_t fg, unsigned opacity255,
                                   const struct picker_mask *mask, struct slowpoke_damage *dirty)
{
    if (!opacity255)
        return;
    slowpoke_damage_add(dirty, bx, by, bx + (int)mask->width, by + (int)mask->height);
    unsigned column = 0, row = 0;
    for (unsigned i = 0; i < mask->bytes; i++) {
        unsigned length = (mask->runs[i] & 15u) + 1u;
        unsigned ma = mask->runs[i] >> 4;
        while (length) {
            unsigned room = mask->width - column;
            unsigned span = length < room ? length : room;
            int y = by + (int)row;
            if (ma && y >= 0 && y < (int)SLOWPOKE_BOX_H) {
                unsigned a = (ma * opacity255) / 15u;
                for (unsigned k = 0; k < span; k++) {
                    int x = bx + (int)(column + k);
                    if (x >= 0 && x < (int)SLOWPOKE_BOX_W) {
                        uint32_t *p = &frame_buf[(unsigned)y * SLOWPOKE_BOX_W + (unsigned)x];
                        *p = blend_alpha255(fg, *p, a);
                    }
                }
            }
            length -= span;
            column += span;
            if (column == mask->width) {
                column = 0;
                row++;
            }
        }
    }
}

static void slowpoke_draw_zzz(uint32_t *frame_buf, uint32_t fg, unsigned step, unsigned total,
                              struct slowpoke_damage *dirty)
{
    unsigned progress = (step * 1000u) / (total ? total : 1u);
    int base_x = (int)(SLOWPOKE_PAD_L + SLOWPOKE_ZZZ_X);
    int base_y = (int)(SLOWPOKE_PAD_T + SLOWPOKE_ZZZ_Y);
    for (unsigned k = 0; k < 3u; k++) {
        unsigned ph = (progress + 110u + k * 310u) % 1000u;
        int y = base_y - (int)((ph * 106u) / 1000u);
        int tri = ph < 500u ? (int)ph - 250 : 750 - (int)ph;
        int x = base_x + (int)((ph * 72u) / 1000u) + tri / 26;
        const struct picker_mask *m = ph < 333u ? &mask_zzz_sm : (ph < 666u ? &mask_zzz_md : &mask_zzz_lg);
        unsigned op = 215u;
        if (ph < 180u)
            op = (ph * 215u) / 180u;
        else if (ph > 740u)
            op = ((1000u - ph) * 215u) / 260u;
        slowpoke_draw_mask_box(frame_buf, x, y, fg, op, m, dirty);
    }
}

static unsigned slowpoke_bubble_radius(unsigned step, unsigned total)
{
    /* Breathe smoothly from 14 -> 52 -> 24 -> 46 px so the bubble finishes visibly inflated! */
    static const uint8_t curve[21] = {
        14, 18, 25, 34, 43, 50, 52, 51, 46, 39,
        32, 26, 24, 26, 31, 37, 43, 46, 46, 46, 46
    };
    if (!total || step >= total)
        return curve[20];
    unsigned t = step * 20u;
    unsigned idx = t / total;
    unsigned fraction = t % total;
    return (curve[idx] * (total - fraction) + curve[idx + 1] * fraction + total / 2) / total;
}

static void show_slowpoke_splash_at(int light, unsigned selection, int allow_scratch,
                                    unsigned stop_step)
{
    struct picker_palette p = picker_colors(light);
    struct splash_surf fb = fb_surf();
    surf_rect(fb, 0, 0, PANEL_W, PANEL_H, p.bg);

    const struct picker_mask *status_masks[START_COUNT] = {
#ifdef IOS16_ONLY
        &mask_starting_ios16, &mask_starting_android, &mask_starting_recovery
#else
        &mask_starting_ios18, &mask_starting_ios16, &mask_starting_recovery
#endif
    };
    unsigned sel = selection < START_COUNT ? selection : 0u;
    const struct picker_mask *m_title = status_masks[sel];
    const struct picker_mask *m_sub = picker_details[sel];

    unsigned sx = (PANEL_W - SLOWPOKE_W) / 2u;
    unsigned sy = SLOWPOKE_SY;
    unsigned text_y = sy + SLOWPOKE_H + 68u;
    picker_text((PANEL_W - m_title->width) / 2u, text_y, p.fg, p.bg, m_title);
    if (m_sub)
        picker_text((PANEL_W - m_sub->width) / 2u, text_y + 62u, p.muted, p.bg, m_sub);

    if (!allow_scratch)
        return;

#ifdef BOOT_PICKER_PREVIEW
    uint32_t *base_buf = preview_slowpoke_base;
    uint32_t *frame_buf = preview_slowpoke_frame;
#else
    uint32_t *base_buf = (uint32_t *)PICKER_SCRATCH_BASE;
    uint32_t *frame_buf = (uint32_t *)(PICKER_SCRATCH_BASE + 0x200000ULL);
#endif

#ifdef BOOT_PICKER_PREVIEW
    preview_sprite_pixels = 0;
#endif
    slowpoke_decode_base(base_buf, p.bg);
    int box_x0 = (int)sx - (int)SLOWPOKE_PAD_L;
    int box_y0 = (int)sy - (int)SLOWPOKE_PAD_T;

    unsigned limit = stop_step <= SLOWPOKE_FRAMES ? stop_step : SLOWPOKE_FRAMES;
    unsigned step = 0;
#ifdef BOOT_PICKER_PREVIEW
    if (!preview_play_animation)
        step = limit;
#else
    uint64_t freq = dbg_freq();
    uint64_t t0 = dbg_ticks();
    unsigned rendered = 0;
#endif
    struct slowpoke_damage previous = {SLOWPOKE_BOX_W, SLOWPOKE_BOX_H, 0, 0};
    int first = 1;
    for (;;) {
        struct slowpoke_damage dirty = {SLOWPOKE_BOX_W, SLOWPOKE_BOX_H, 0, 0};
        if (first)
            memcpy(frame_buf, base_buf, SLOWPOKE_BOX_W * SLOWPOKE_BOX_H * sizeof(*frame_buf));
        else
            for (unsigned row = previous.top; row < previous.bottom; row++) {
                unsigned at = row * SLOWPOKE_BOX_W + previous.left;
                memcpy(frame_buf + at, base_buf + at, (previous.right - previous.left) * sizeof(*frame_buf));
            }
        slowpoke_draw_bubble(frame_buf, slowpoke_bubble_radius(step, SLOWPOKE_FRAMES), &dirty);
        slowpoke_draw_zzz(frame_buf, p.muted, step, SLOWPOKE_FRAMES, &dirty);

        struct slowpoke_damage blit = dirty;
        if (first)
            blit = (struct slowpoke_damage){0, 0, SLOWPOKE_BOX_W, SLOWPOKE_BOX_H};
        else
            slowpoke_damage_add(&blit, previous.left, previous.top, previous.right, previous.bottom);
        /* The sprite canvas fits inside the panel, including both margins. */
        _Static_assert((PANEL_W - SLOWPOKE_W) / 2u >= SLOWPOKE_PAD_L, "Slowpoke left edge");
        _Static_assert((PANEL_W + SLOWPOKE_W) / 2u + SLOWPOKE_PAD_R <= PANEL_W, "Slowpoke right edge");
        _Static_assert(SLOWPOKE_SY >= SLOWPOKE_PAD_T &&
                       SLOWPOKE_SY + SLOWPOKE_H + SLOWPOKE_PAD_B <= PANEL_H, "Slowpoke vertical bounds");
#ifdef BOOT_PICKER_PREVIEW
        preview_sprite_pixels += (uint64_t)(blit.bottom - blit.top) * (blit.right - blit.left);
#endif
        for (unsigned row = blit.top; row < blit.bottom; row++) {
            uintptr_t dst = (uintptr_t)fbc.base + (uintptr_t)(box_y0 + (int)row) * fbc.pitch +
                            (uintptr_t)box_x0 * sizeof(*frame_buf);
            fb_copy_span64(dst, frame_buf + row * SLOWPOKE_BOX_W, blit.left, blit.right);
        }
        previous = dirty;
        first = 0;
#ifndef BOOT_PICKER_PREVIEW
        rendered++;
#endif
        if (step >= limit)
            break;
        step++;
#ifndef BOOT_PICKER_PREVIEW
        step = picker_next_frame(t0, freq, SLOWPOKE_DURATION_MS, SLOWPOKE_FRAMES, step);
#endif
    }
#ifndef BOOT_PICKER_PREVIEW
    picker_log_animation("Slowpoke", t0, freq, rendered, limit + 1);
#endif
}

static inline void show_slowpoke_splash(int light, unsigned selection, int allow_scratch)
{
    show_slowpoke_splash_at(light, selection, allow_scratch, SLOWPOKE_FRAMES);
}

#ifndef BOOT_PICKER_PREVIEW
static int picker_scratch_ok(uint64_t dtb, uint64_t bytes)
{
    if (!dtb)
        return 1;
    const uint8_t *fdt = (const uint8_t *)dtb;
    if (fdt[0] != 0xd0 || fdt[1] != 0x0d || fdt[2] != 0xfe || fdt[3] != 0xed)
        return 0;
    uint32_t fdt_size = ((uint32_t)fdt[4] << 24) | ((uint32_t)fdt[5] << 16) |
                        ((uint32_t)fdt[6] << 8) | (uint32_t)fdt[7];
    uint64_t start = PICKER_SCRATCH_BASE;
    uint64_t end = start + bytes;
    return !(dtb < end && dtb + fdt_size > start);
}

static unsigned choose_system(uint64_t dtb)
{
    struct boot_menu menu = { .selected = DEFAULT_SYSTEM };
    int allow_scratch = picker_scratch_ok(dtb, 0x600000ULL);
    watch_freq = dbg_freq();
    draw_boot_menu(&menu);
#ifdef PICKER_ANDROID_ISOLATION
    /* Bench image only: maintain the stock LK hardware state until Linux entry. */
    dbg_delay_ms(1000);
    show_slowpoke_splash(0, START_ANDROID, allow_scratch);
    return START_ANDROID;
#else
    touch_picker_init();
#endif
    for (;;) {
        unsigned previous = menu.selected;
        int previous_theme = menu.light;
        int previous_theme_pressed = menu.touch_down && menu.touch_origin == MENU_HIT_THEME &&
                                     menu.touch_last_hit == MENU_HIT_THEME;
        int status = spmi_read8(MTK_SPMI_SID_MT6363, 0x1eu);
        if (menu_sample(&menu, status < 0 ? -1 : ~status & 0xff, START_COUNT)) {
            touch_picker_teardown(menu.selected == START_ANDROID);
            show_slowpoke_splash(menu.light, menu.selected, allow_scratch);
            return menu.selected;
        }
        int fdown = 0;
        unsigned px = 0, py = 0;
        int tread = touch_picker_poll(&fdown, &px, &py);
        int hit = (tread && fdown) ? picker_hit_test(px, py, START_COUNT) : MENU_HIT_NONE;
        if (menu_touch_sample(&menu, tread, fdown, hit, START_COUNT)) {
            touch_picker_teardown(menu.selected == START_ANDROID);
            show_slowpoke_splash(menu.light, menu.selected, allow_scratch);
            return menu.selected;
        }
        int theme_pressed = menu.touch_down && menu.touch_origin == MENU_HIT_THEME &&
                            menu.touch_last_hit == MENU_HIT_THEME;
        if (previous_theme != menu.light) {
            animate_theme_reveal(&menu, allow_scratch, THEME_FRAMES);
        } else {
            if (previous != menu.selected) {
                draw_boot_card(&menu, previous);
                draw_boot_card(&menu, menu.selected);
            }
            if (previous_theme_pressed != theme_pressed)
                draw_theme_button(&menu, theme_pressed);
        }
        dbg_delay_ms(10u);
    }
}
#endif
