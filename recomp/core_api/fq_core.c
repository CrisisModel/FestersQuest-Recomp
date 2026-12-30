#define FQ_CORE_EXPORTS 1
#include "fq_core.h"

#include "cyc_core.h"
#include "cyc_recomp.h"
#include "cyc_render.h"
#include "cyc_run.h"
#include "hw_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Persistent sliding world tile cache (256 x 256 tiles = 2048 x 2048 px)
 * so ultrawide 21:9 / 32:9 views stay richly populated with genuine game tiles. */
#define FQ_CACHE_DIM  256
#define FQ_CACHE_MASK (FQ_CACHE_DIM - 1)

typedef struct FqCacheEntry {
    int32_t    wx;
    int32_t    wy;
    uint32_t   chr_sig;
    FqTileCell cell;
} FqCacheEntry;

static uint8_t      *s_rom_copy = NULL;
static size_t        s_rom_size = 0;
static int           s_sample_rate = 48000;
static int           s_initialized = 0;
static int           s_no_flicker = 1;
static int           s_expanded_culling = 0;
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
static int           s_dev_noclip = 0;
static int           s_dev_god_mode = 0;
static int           s_dev_has_orig_attrs = 0;
static uint8_t       s_dev_orig_map_attrs[3][256];

static void fq_dev_capture_and_apply_attrs(void)
{
    if (!hw_cart.prg || hw_cart.prg_len < 3 * 0x4000) return;
    for (int b = 0; b < 3; ++b) {
        memcpy(s_dev_orig_map_attrs[b], hw_cart.prg + (size_t)b * 0x4000 + 0x3C00, 256);
    }
    s_dev_has_orig_attrs = 1;
    for (int b = 0; b < 3; ++b) {
        uint8_t *dst = hw_cart.prg + (size_t)b * 0x4000 + 0x3C00;
        for (int mt = 0; mt < 256; ++mt) {
            /* Clear ONLY bit 7 (solid wall collision) when noclip is ON; preserve palette (0x03),
             * doorway/stairs/manhole triggers (0x20), and bullet-wall flags (0x40)! */
            dst[mt] = s_dev_noclip ? (uint8_t)(s_dev_orig_map_attrs[b][mt] & 0x7Fu) : s_dev_orig_map_attrs[b][mt];
        }
    }
}
#endif
static uint64_t      s_frame_index = 0;
static uint32_t      s_turbo_counter = 0;

static int32_t       s_prev_scroll_x = 0;
static int32_t       s_prev_scroll_y = 0;
static int           s_has_prev_scroll = 0;
static int32_t       s_world_scroll_x = 0;
static int32_t       s_world_scroll_y = 0;
static uint8_t       s_prev_mode = FQ_MODE_UNKNOWN;
static uint8_t       s_prev_health_pips = 0;
static uint8_t       s_prev_buttons = 0;
static uint8_t       s_last_facing = 0;
static int16_t       s_last_player_x = 124;
static int16_t       s_last_player_y = 126;
static uint32_t      s_prev_chr_sig = 0;

static FqCacheEntry  s_world_cache[FQ_CACHE_DIM * FQ_CACHE_DIM];
static FqFrameSnapshot s_latest_snapshot;

static void fq_clear_world_cache(void)
{
    memset(s_world_cache, 0, sizeof(s_world_cache));
    s_has_prev_scroll = 0;
    s_world_scroll_x = 0;
    s_world_scroll_y = 0;
}

static uint16_t fq_resolve_abs_chr_tile(uint16_t pattern_table, uint8_t tile_id)
{
    uint16_t ppu_addr = (uint16_t)(pattern_table + ((uint16_t)tile_id << 4));
    uint32_t byte_off = hw_cart_chr_index(ppu_addr);
    if (hw_cart.chr_len > 0) {
        byte_off %= hw_cart.chr_len;
    }
    return (uint16_t)(byte_off >> 4);
}

/* Classify Fester's Quest tiles for Octopath-style 2.5D height & PBR response. */
static uint8_t fq_classify_tile(uint8_t mode, uint8_t raw_tile, uint8_t palette_idx)
{
    if (mode == FQ_MODE_INVENTORY_PAUSE || mode == FQ_MODE_TITLE_OR_INTRO) {
        return FQ_TILE_UI;
    }
    if (mode == FQ_MODE_BUILDING_3D) {
        if (raw_tile == 0x00 || raw_tile == 0x01) return FQ_TILE_GROUND;
        return FQ_TILE_WALL;
    }

    /* Overworld streets & sewers (verified directly from Fester's Quest CIRAM dumps):
     * 0x01 = asphalt street, 0x02 / 0xF4 = flat/textured grass, 0x00 = void/black. */
    if (raw_tile == 0x00 || raw_tile == 0x01 || raw_tile == 0x02 || raw_tile == 0xF4) {
        return FQ_TILE_GROUND;
    }
    /* Doorways / sewer hatches / entrances (e.g. 0x0E, 0x0F, 0x1E, 0x1F) */
    if (raw_tile == 0x0E || raw_tile == 0x0F || raw_tile == 0x1E || raw_tile == 0x1F ||
        raw_tile == 0xB0 || raw_tile == 0xB1 || raw_tile == 0xB2 || raw_tile == 0xB3) {
        return FQ_TILE_DOORWAY;
    }
    /* Trees, bushes, hedges (0x2B..0x2E, 0x3B..0x3C, 0x4B..0x4C, 0x5B) */
    if ((raw_tile >= 0x2B && raw_tile <= 0x2E) ||
        raw_tile == 0x3B || raw_tile == 0x3C ||
        raw_tile == 0x4B || raw_tile == 0x4C || raw_tile == 0x5B) {
        return FQ_TILE_WALL;
    }
    /* Stone walls & fences (0x42, 0x48..0x4A, 0x52, 0x58, 0xDD) */
    if (raw_tile == 0x42 || raw_tile == 0x52 || raw_tile == 0xDD ||
        (raw_tile >= 0x48 && raw_tile <= 0x4A) || raw_tile == 0x58) {
        return FQ_TILE_WALL;
    }
    /* Building masonry / roofs / upper architecture (0x60..0xAF) */
    if (raw_tile >= 0x60 && raw_tile <= 0xAF) {
        if (palette_idx == 2 || palette_idx == 3) {
            return FQ_TILE_TALL_WALL;
        }
        return FQ_TILE_WALL;
    }
    /* Water / reflective sewer channels */
    if (mode == FQ_MODE_SEWER && (raw_tile == 0x8C || raw_tile == 0x8D || raw_tile == 0x8E || raw_tile == 0x8F)) {
        return FQ_TILE_WATER;
    }
    /* Small props / curbs / foliage edging */
    if (raw_tile >= 0xC0 && raw_tile <= 0xEF) {
        return FQ_TILE_LOW_PROP;
    }
    return FQ_TILE_GROUND;
}

static uint8_t fq_detect_game_mode(const FqFrameSnapshot *snap, uint8_t *out_health_pips)
{
    const uint8_t *oam = cyc_render_oam();
    int hud_health_sprites = 0;
    int active_sprites = 0;
    int dark_bg_pixels = 0;
    int total_samples = 0;

    for (int i = 0; i < 64; ++i) {
        uint8_t sy = oam[i * 4 + 0];
        uint8_t tile = oam[i * 4 + 1];
        uint8_t sx = oam[i * 4 + 3];
        if (sy < 0xEF) {
            active_sprites++;
            /* Top-left HEALTH label & red pips observed in Fester's Quest at Y=20..36, X=16..96 */
            if (sy >= 16 && sy <= 40 && sx >= 16 && sx <= 104) {
                if (tile == 0xE0 || tile == 0xE1 || tile == 0xF0 || tile == 0xE2 || tile == 0xF1) {
                    hud_health_sprites++;
                }
            }
        }
    }

    int pips = 0;
    for (int i = 0; i < 64; ++i) {
        uint8_t sy = oam[i * 4 + 0];
        uint8_t tile = oam[i * 4 + 1];
        uint8_t sx = oam[i * 4 + 3];
        if (sy >= 16 && sy <= 40 && sx >= 36 && sx <= 112 && tile == 0xE1) {
            pips++;
        }
    }
    if (out_health_pips) {
        *out_health_pips = (uint8_t)pips;
    }

    /* Sample background darkness to distinguish Title/Inventory/Sewer/Overworld. */
    for (int y = 48; y < 224; y += 8) {
        for (int x = 16; x < 240; x += 16) {
            uint32_t c = snap->bg_argb[y * FQ_SCREEN_W + x];
            uint32_t r = (c >> 16) & 0xFF;
            uint32_t g = (c >> 8) & 0xFF;
            uint32_t b = c & 0xFF;
            if (r < 24 && g < 24 && b < 24) dark_bg_pixels++;
            total_samples++;
        }
    }

    /* Check if scroll is zero and screen is predominantly black with menu border/box tiles (Inventory/Pause) */
    int border_tiles = 0;
    for (int col = 1; col < 31; ++col) {
        uint8_t t1 = cyc_render_nametable((uint16_t)(0x2000 + 13 * 32 + col));
        uint8_t t2 = cyc_render_nametable((uint16_t)(0x2000 + 14 * 32 + col));
        uint8_t t3 = cyc_render_nametable((uint16_t)(0x2000 + 25 * 32 + col));
        if (t1 != 0 && t1 != 0x01 && t1 != 0x02) border_tiles++;
        if (t2 != 0 && t2 != 0x01 && t2 != 0x02) border_tiles++;
        if (t3 != 0 && t3 != 0x01 && t3 != 0x02) border_tiles++;
    }

    /* Strict CHR-bank whitelist for Fester's Quest (32 x 4KB CHR banks):
     * ONLY 4 BG CHR banks belong to the 3 scrolling HD-2D world maps:
     *   - 0x00000, 0x01000 (CHR 0/1): Overworld (PRG Bank 0)
     *   - 0x03000 (CHR 3): Sewers (PRG Bank 1)
     *   - 0x04000 (CHR 4): Alien Spaceship / UFO (PRG Bank 2)
     * EVERY other BG CHR bank (3D hallways 0x02000, Inventory 0x05000, Intro/Title 0x06000/0x07000/0x0A000,
     * Family rooms 0x08000, and ALL Boss Rooms including 0x09000, 0x0B000..0x0F000, 0x14000..0x1F000)
     * is strictly locked to 4:3 Classic 2D with ZERO 3D! */
    const uint32_t bg_chr_base = snap->chr_bank_offsets[snap->bg_table ? 4 : 0];
    if (bg_chr_base == 0x02000u || bg_chr_base == 0x08000u) {
        return FQ_MODE_BUILDING_3D;
    }
    if (bg_chr_base == 0x05000u) {
        return (hud_health_sprites > 0 || active_sprites > 4) ? FQ_MODE_INVENTORY_PAUSE : FQ_MODE_TITLE_OR_INTRO;
    }
    if (bg_chr_base == 0x06000u || bg_chr_base == 0x07000u || bg_chr_base == 0x0A000u) {
        return FQ_MODE_TITLE_OR_INTRO;
    }
    if (bg_chr_base != 0x00000u && bg_chr_base != 0x01000u &&
        bg_chr_base != 0x03000u && bg_chr_base != 0x04000u) {
        return FQ_MODE_BOSS;
    }

    if (hud_health_sprites == 0) {
        if (active_sprites <= 4) {
            return FQ_MODE_TITLE_OR_INTRO;
        }
        /* Inventory/Pause screen still shows HEALTH in BG + cursor sprites + predominantly black background */
        if (dark_bg_pixels * 10 > total_samples * 5) {
            return (border_tiles >= 20) ? FQ_MODE_INVENTORY_PAUSE : FQ_MODE_TITLE_OR_INTRO;
        }
    }

    if (dark_bg_pixels * 10 > total_samples * 5 && snap->scroll_x == 0 && snap->scroll_y == 0) {
        if (border_tiles >= 20) {
            return FQ_MODE_INVENTORY_PAUSE;
        }
    }

    /* Detect 3D building corridor: fixed non-scrolling viewport with symmetric perspective walls.
     * In Fester's Quest 3D corridors, the top-left HEALTH HUD is present, scroll stays near 0,
     * and the central horizon band has symmetrical wall tiles with CHR bank switching. */
    if (hud_health_sprites >= 2) {
        /* Check palette 0 universal background color: black (0x0F/0x1D) with 0 scroll and symmetric center */
        uint8_t bg_col = snap->palette_ram[0] & 0x3F;
        int is_black_bg = (bg_col == 0x0F || bg_col == 0x0E || bg_col == 0x1D || bg_col == 0x1E || bg_col == 0x1F);
        if (is_black_bg && snap->scroll_x == 0 && snap->scroll_y == 0 && dark_bg_pixels * 10 > total_samples * 4) {
            /* Distinguish Inventory vs 3D corridor vs Boss/Sewer */
            if (border_tiles >= 14) {
                return FQ_MODE_INVENTORY_PAUSE;
            }
            /* Check horizontal symmetry of tile attributes across left/right halves (corridor signature) */
            int sym_matches = 0;
            for (int r = 6; r < 22; r += 2) {
                uint8_t tl = cyc_render_nametable((uint16_t)(0x2000 + r * 32 + 4));
                uint8_t tr = cyc_render_nametable((uint16_t)(0x2000 + r * 32 + 27));
                if (tl != 0 && tr != 0 && ((tl & 0xF0) == (tr & 0xF0))) sym_matches++;
            }
            if (sym_matches >= 5) {
                return FQ_MODE_BUILDING_3D;
            }
            return FQ_MODE_SEWER;
        }
        return FQ_MODE_OVERWORLD;
    }

    return FQ_MODE_OVERWORLD;
}

static void fq_read_nametable_cell(int nt_x, int nt_y, uint16_t bg_table, uint8_t mode, FqTileCell *out)
{
    /* Wrap into 64x60 logical 2x2 nametable space */
    int lx = ((nt_x % 64) + 64) % 64;
    int ly = ((nt_y % 60) + 60) % 60;
    int nt_idx = (lx >= 32 ? 1 : 0) + (ly >= 30 ? 2 : 0);
    int tx = lx & 31;
    int ty = ly % 30;
    uint16_t base = (uint16_t)(0x2000 + nt_idx * 0x400);
    uint8_t raw_tile = cyc_render_nametable((uint16_t)(base + ty * 32 + tx));
    uint8_t attr = cyc_render_nametable((uint16_t)(base + 0x3C0 + (ty >> 2) * 8 + (tx >> 2)));
    int shift = ((ty & 2) ? 4 : 0) + ((tx & 2) ? 2 : 0);
    uint8_t pal = (uint8_t)((attr >> shift) & 3);

    out->abs_chr_tile = fq_resolve_abs_chr_tile(bg_table, raw_tile);
    out->palette_idx = pal;
    out->tile_class = fq_classify_tile(mode, raw_tile, pal);
    out->valid = 1;
    out->raw_tile = raw_tile;
    out->reserved = 0;
}

static uint32_t fq_bg_chr_signature(uint16_t bg_table)
{
    int base = (bg_table != 0) ? 4 : 0;
    uint32_t h = 2166136261u;
    for (int i = 0; i < 4; ++i) {
        h ^= hw_cart.chr_off[base + i];
        h *= 16777619u;
    }
    return h;
}

static void fq_cache_put(int32_t wx, int32_t wy, uint32_t chr_sig, const FqTileCell *cell)
{
    int idx = ((wy & FQ_CACHE_MASK) * FQ_CACHE_DIM) + (wx & FQ_CACHE_MASK);
    s_world_cache[idx].wx = wx;
    s_world_cache[idx].wy = wy;
    s_world_cache[idx].chr_sig = chr_sig;
    s_world_cache[idx].cell = *cell;
    s_world_cache[idx].cell.valid = 2; /* Mark as verified explored outer-wing cache */
}

static int fq_cache_get(int32_t wx, int32_t wy, uint32_t chr_sig, FqTileCell *out)
{
    int idx = ((wy & FQ_CACHE_MASK) * FQ_CACHE_DIM) + (wx & FQ_CACHE_MASK);
    if (s_world_cache[idx].cell.valid &&
        s_world_cache[idx].wx == wx &&
        s_world_cache[idx].wy == wy &&
        s_world_cache[idx].chr_sig == chr_sig) {
        *out = s_world_cache[idx].cell;
        return 1;
    }
    return 0;
}

static int32_t fq_wrap_delta(int32_t cur, int32_t prev, int32_t period, int *out_jumped)
{
    int32_t c = ((cur % period) + period) % period;
    int32_t p = ((prev % period) + period) % period;
    int32_t d = c - p;
    if (d > period / 2) d -= period;
    if (d < -period / 2) d += period;
    /* Sudden screen jump (doorway / teleport / room transition) */
    if (d > 24 || d < -24) {
        if (out_jumped) *out_jumped = 1;
        return 0;
    }
    return d;
}

/* Helper: check if a Bank 0 metatile belongs to one of the 3 upright multi-story house/building archetypes. */
static int fq_is_wood_roof(uint8_t mt)   { return (mt >= 0x40 && mt <= 0x47) || mt == 0x7F; }
static int fq_is_wood_fac(uint8_t mt)    { return (mt >= 0x30 && mt <= 0x35) || mt == 0x48 || (mt >= 0x4C && mt <= 0x4F) || (mt >= 0x52 && mt <= 0x55); }
static int fq_is_manor_roof(uint8_t mt)  { return (mt >= 0xA3 && mt <= 0xAB); }
static int fq_is_manor_fac(uint8_t mt)   { return (mt >= 0xAC && mt <= 0xB5) || mt == 0xBA || mt == 0xBB || mt == 0xBE; }
static int fq_is_conc_roof_ex(uint8_t mt){ return (mt >= 0x5A && mt <= 0x5F) || mt == 0x9D || mt == 0x9E; }
static int fq_is_conc_fac_ex(uint8_t mt) { return (mt >= 0x62 && mt <= 0x6A) || mt == 0x6E || mt == 0x6F || mt == 0x9F; }
static int fq_is_porch_mt(uint8_t mt)    { return mt == 0x56 || mt == 0x57 || mt == 0xB6 || mt == 0xB7 || mt == 0x6B || mt == 0x09; }

static int fq_is_house_cell(const uint8_t *bp, int mx, int my)
{
    if (mx < 0 || mx >= 128 || my < 0 || my >= 112) return 0;
    uint8_t mt = bp[my * 128 + mx];
    if (fq_is_wood_roof(mt) || fq_is_wood_fac(mt) ||
        fq_is_manor_roof(mt) || fq_is_manor_fac(mt) ||
        fq_is_conc_roof_ex(mt) || fq_is_conc_fac_ex(mt) || mt == 0x60) {
        return 1;
    }
    if ((mt == 0x50 || mt == 0x51) && my > 0) {
        uint8_t ab = bp[(my - 1) * 128 + mx];
        if (fq_is_wood_fac(ab) || fq_is_manor_fac(ab) || fq_is_conc_fac_ex(ab) || ab == 0x60) {
            return 1;
        }
    }
    return 0;
}

/* Compute upright 3D house metadata (arch, part, tile_row, and closed side/back/threshold flags).
 * Returns 1 if (mx, my) belongs to an upright 3D house/manor/office building, 0 otherwise. */
static int fq_compute_house_meta(const uint8_t *bp, int mx, int my, int quad, uint16_t *out_meta)
{
    uint8_t mt = bp[my * 128 + mx];
    int arch = -1; /* 0=wood, 1=manor, 2=concrete */
    int part = -1; /* 0=facade, 1=frontroof, 2=ridge, 3=backroof, 4=flatroof */
    int mt_row = 0;

    if (fq_is_wood_roof(mt)) {
        arch = 0;
        if (mt == 0x7F) {
            part = 2; mt_row = 0;
        } else if (my + 1 < 112 && bp[(my + 1) * 128 + mx] == 0x7F) {
            part = 3; mt_row = 0;
        } else {
            int u = 0;
            while (my - 1 - u >= 0 && fq_is_wood_roof(bp[(my - 1 - u) * 128 + mx]) && bp[(my - 1 - u) * 128 + mx] != 0x7F && u < 6) u++;
            part = 1; mt_row = u;
        }
    } else if (fq_is_wood_fac(mt)) {
        arch = 0; part = 0;
        int u = 0;
        while (my - u >= 0 && bp[(my - u) * 128 + mx] != 0x30 && bp[(my - u) * 128 + mx] != 0x31 && bp[(my - u) * 128 + mx] != 0x32 && u < 8) u++;
        mt_row = u;
    } else if (fq_is_manor_roof(mt)) {
        arch = 1;
        if (mt == 0xAB) {
            part = 2; mt_row = 0;
        } else if (my + 1 < 112 && bp[(my + 1) * 128 + mx] == 0xAB) {
            part = 3; mt_row = 0;
        } else {
            int u = 0;
            while (my - 1 - u >= 0 && fq_is_manor_roof(bp[(my - 1 - u) * 128 + mx]) && bp[(my - 1 - u) * 128 + mx] != 0xAB && u < 8) u++;
            part = 1; mt_row = u;
        }
    } else if (fq_is_manor_fac(mt)) {
        arch = 1; part = 0;
        int u = 0;
        while (my - u >= 0 && bp[(my - u) * 128 + mx] != 0xAC && bp[(my - u) * 128 + mx] != 0xAD && bp[(my - u) * 128 + mx] != 0xAE && u < 10) u++;
        mt_row = u;
    } else if (fq_is_conc_roof_ex(mt)) {
        arch = 2; part = 4; mt_row = 0;
    } else if (mt == 0x60) {
        arch = 2;
        int is_roof = 0;
        for (int k = 1; k <= 4 && my + k < 112; ++k) {
            uint8_t dn = bp[(my + k) * 128 + mx];
            if (dn == 0x5D || dn == 0x5E || dn == 0x5F) { is_roof = 1; break; }
        }
        if (is_roof) {
            part = 4; mt_row = 0;
        } else {
            part = 0;
            int u = 0;
            while (my - 1 - u >= 0 && u < 12) {
                uint8_t up = bp[(my - 1 - u) * 128 + mx];
                if (up == 0x5D || up == 0x5E || up == 0x5F) break;
                u++;
            }
            mt_row = u;
        }
    } else if (fq_is_conc_fac_ex(mt)) {
        arch = 2; part = 0;
        int u = 0;
        while (my - 1 - u >= 0 && u < 12) {
            uint8_t up = bp[(my - 1 - u) * 128 + mx];
            if (up == 0x5D || up == 0x5E || up == 0x5F) break;
            u++;
        }
        mt_row = u;
    } else if ((mt == 0x50 || mt == 0x51) && my > 0) {
        uint8_t ab = bp[(my - 1) * 128 + mx];
        if (fq_is_wood_fac(ab))       { arch = 0; part = 0; mt_row = 5; }
        else if (fq_is_manor_fac(ab)) { arch = 1; part = 0; mt_row = 7; }
        else if (fq_is_conc_fac_ex(ab) || ab == 0x60) { arch = 2; part = 0; mt_row = 9; }
    }

    if (arch < 0) return 0;

    int tile_row = (part == 4) ? 0 : (mt_row * 2 + ((quad >= 2) ? 1 : 0));
    uint16_t flags = 0;
    if ((quad == 0 || quad == 2) && !fq_is_house_cell(bp, mx - 1, my)) flags |= 0x0400; /* bWestEdge */
    if ((quad == 1 || quad == 3) && !fq_is_house_cell(bp, mx + 1, my)) flags |= 0x0800; /* bEastEdge */
    if (quad < 2 && !fq_is_house_cell(bp, mx, my - 1))                 flags |= 0x1000; /* bNorthEdge */
    if (quad >= 2 && my + 1 < 112 && fq_is_porch_mt(bp[(my + 1) * 128 + mx])) flags |= 0x2000; /* bSouthThreshold */

    *out_meta = (uint16_t)((arch & 0x03) | ((part & 0x07) << 2) | ((tile_row & 0x1F) << 5) | flags);
    return 1;
}

/* Classify Fester's Quest ROM metatiles as coherent whole architectural units so houses, windows,
 * doors, dormers, roofs, hot dog stands, trees, potholes, water, and sewer entrances render accurately.
 * Also outputs optional sub-geometry metadata in *out_meta (e.g. kiosk row/side or tree subrole). */
static uint8_t fq_classify_rom_metatile(int bank, uint8_t mt, int quad, uint8_t mode,
                                        uint8_t raw_tile, uint8_t palette_idx, uint8_t attr_byte,
                                        uint16_t *out_meta)
{
    if (out_meta) *out_meta = 0;

    if (mode == FQ_MODE_INVENTORY_PAUSE || mode == FQ_MODE_TITLE_OR_INTRO) {
        return FQ_TILE_UI;
    }
    if (mode == FQ_MODE_BUILDING_3D) {
        if (raw_tile == 0x00 || raw_tile == 0x01) return FQ_TILE_GROUND;
        return FQ_TILE_WALL;
    }

    const uint8_t flg = attr_byte & 0xFC;

    /* Tree trunk base row (0x3D, 0x3E, 0x3F, 0x73): top half (4C/5C) is the grounded tree trunk rising from grass;
     * pure grass quadrants (0x02) remain flat ground. */
    if (bank == 0 && (mt == 0x3D || mt == 0x3E || mt == 0x3F || mt == 0x73)) {
        if (raw_tile == 0x4C || raw_tile == 0x5C) {
            if (out_meta) *out_meta = 0; /* Tree trunk base */
            return FQ_TILE_TREE;
        }
        return FQ_TILE_GROUND;
    }

    /* Walkable flat ground (asphalt, grass, sidewalks, road stripes, cracked pothole rims C6..CB/D3..D8,
     * porch steps 56..59/B6..B9) -> ALWAYS flat ground! */
    if (flg == 0x00) {
        return FQ_TILE_GROUND;
    }

    /* Sewer stairs (0x0E), round manhole cover (0xCC), floor hatches (0x88) -> flat flush doorway! */
    if (flg == 0x20) {
        return FQ_TILE_DOORWAY;
    }

    if (bank == 0) {
        /* Pavement crater / road hole black void (0xA2) -> recessed pit, NEVER raised! */
        if (mt == 0xA2) {
            return FQ_TILE_WATER;
        }
        /* Invisible road/grass edge blockers (0x03, 0x04, 0xA0, 0xA1) -> stay flat ground! */
        if (mt == 0x03 || mt == 0x04 || mt == 0xA0 || mt == 0xA1) {
            return FQ_TILE_GROUND;
        }
        /* River / water & water-edge metatiles (palette 1, flg 0x80) -> recessed flat water! */
        if (attr_byte == 0x81 &&
            ((mt >= 0x20 && mt <= 0x2A) ||
             (mt >= 0x8A && mt <= 0x92) ||
             mt == 0x94 || mt == 0x95 ||
             (mt >= 0x97 && mt <= 0x99) ||
             (mt >= 0xC2 && mt <= 0xC5))) {
            return FQ_TILE_WATER;
        }
        /* Hot Dog Stand Kiosk (2x3 metatiles: CD/D0 top, CE/D1 mid, CF/D2 bot) -> True 3D Kiosk Building!
         * meta bits: [0..3] = local row 0..5, bit 4 = left edge, bit 5 = right edge */
        if (mt >= 0xCD && mt <= 0xD2) {
            uint16_t row_base = (mt == 0xCD || mt == 0xD0) ? 0 : ((mt == 0xCE || mt == 0xD1) ? 2 : 4);
            uint16_t local_row = row_base + ((quad >= 2) ? 1 : 0);
            uint16_t is_left  = ((mt == 0xCD || mt == 0xCE || mt == 0xCF) && (quad == 0 || quad == 2)) ? 0x10 : 0;
            uint16_t is_right = ((mt == 0xD0 || mt == 0xD1 || mt == 0xD2) && (quad == 1 || quad == 3)) ? 0x20 : 0;
            if (out_meta) *out_meta = local_row | is_left | is_right;
            return FQ_TILE_KIOSK;
        }
        /* Sculpted Park Benches (0x1D/0x2D facing West with backrest on East; 0x1E/0x2E facing East with backrest on West)
         * Uses alpha-masked BG Palette 2 cutout over flat grass (ZERO tall cubical walls or green side stripes!).
         * meta: bits [0..1] = local row 0..3, bit 2 = right col (quad 1/3), bit 4 = backrest on West (1E/2E) */
        if (mt == 0x1D || mt == 0x2D || mt == 0x1E || mt == 0x2E) {
            uint16_t row_base = (mt == 0x1D || mt == 0x1E) ? 0 : 2;
            uint16_t local_row = row_base + ((quad >= 2) ? 1 : 0);
            uint16_t is_right = (quad == 1 || quad == 3) ? 0x04 : 0;
            uint16_t backrest_west = (mt == 0x1E || mt == 0x2E) ? 0x10 : 0;
            if (out_meta) *out_meta = local_row | is_right | backrest_west;
            return FQ_TILE_BENCH;
        }
        /* Organic Alpha-Masked Trees, Forest Canopy & Bushes (ZERO square cube walls/shadows!):
         * meta: 0=trunk base, 1=lower crown bot, 2=lower crown top, 3=mid canopy, 4=top crown edge, 5=bush bot, 6=bush top */
        if (mt == 0x2F) {
            if (out_meta) *out_meta = (quad >= 2) ? 5 : 6;
            return FQ_TILE_TREE;
        }
        if (mt == 0x3A || mt == 0x3B || mt == 0x3C) {
            if (out_meta) *out_meta = (quad >= 2) ? 1 : 2;
            return FQ_TILE_TREE;
        }
        if (mt == 0x49 || mt == 0x4A || mt == 0x4B) {
            if (out_meta) *out_meta = (quad < 2) ? 4 : 3;
            return FQ_TILE_TREE;
        }
        if (mt == 0x37 || mt == 0x38 || mt == 0x39) {
            if (out_meta) *out_meta = 3;
            return FQ_TILE_TREE;
        }
        /* Standalone brick/wall props (61, 70..71, 74..77, 80..82) stay standard 24 cm walls;
         * full multi-story houses/manors/office buildings are promoted to upright 3D FQ_TILE_HOUSE in fq_decode_rom_map_cell! */
        if ((mt >= 0x30 && mt <= 0x35) ||
            (mt >= 0x40 && mt <= 0x48) ||
            (mt >= 0x4C && mt <= 0x55) ||
            (mt >= 0x5A && mt <= 0x6A) ||
            (mt >= 0x6E && mt <= 0x6F) ||
            mt == 0x7F ||
            (mt >= 0xA3 && mt <= 0xBB) ||
            mt == 0xBE) {
            return FQ_TILE_TALL_WALL;
        }
        /* Overworld stone garden wall south-facing vertical fronts (0x9A, 0x9B, 0x9C):
         * Always 1 metatile (2 tiles) directly below flat coping tops (0xC0/0xBF at +24 cm),
         * descending cleanly from +24 cm down to 0 cm on the ground! */
        if (mt == 0x9A || mt == 0x9B || mt == 0x9C) {
            if (out_meta) *out_meta = (quad >= 2) ? 1 : 0;
            return FQ_TILE_WALL_FRONT;
        }
        /* Bridge Guardrails (West rail: 0x78 body, 0x7A south end; East rail: 0x7C north, 0x7D body, 0x7E south).
         * Non-rail road halves stay flat ground (0 cm); rail column renders as a narrow raised metal guardrail!
         * meta: bit 0 = East side (7C/7D/7E), bit 1 = North cap, bit 2 = South cap (caps refined with neighbors below). */
        if (mt == 0x78 || mt == 0x7A) {
            if (quad == 0 || quad == 2) return FQ_TILE_GROUND; /* Pure flat road (Tile 01) */
            if (mt == 0x7A && quad == 3) return FQ_TILE_GROUND; /* Flat road past south rail end (Tile 0A) */
            if (out_meta) *out_meta = (mt == 0x7A && quad == 1) ? 0x04 : 0x00;
            return FQ_TILE_GUARDRAIL;
        }
        if (mt == 0x7C || mt == 0x7D || mt == 0x7E) {
            if (quad == 1 || quad == 3) return FQ_TILE_GROUND; /* Flat road shoulder (Tile 13) */
            if (mt == 0x7E && quad == 2) return FQ_TILE_GROUND; /* Flat road shadow past south rail end (Tile 5A) */
            uint16_t gmeta = 0x01; /* East side */
            if (mt == 0x7C && quad == 0) gmeta |= 0x02; /* North end cap */
            if (mt == 0x7E && quad == 0) gmeta |= 0x04; /* South end cap */
            if (out_meta) *out_meta = gmeta;
            return FQ_TILE_GUARDRAIL;
        }
        /* Roadside Traffic Light (1x3 metatiles: 0x80 signal top, 0x81 signal bot + pole, 0x82 pedestal base).
         * Renders upright over flat asphalt with pedestal base, thin metal pole, and slim 3D signal box!
         * meta: bits [0..2] = local row 0..5, bit 3 = right col (quad 1/3) */
        if (mt == 0x80 || mt == 0x81 || mt == 0x82) {
            uint16_t row_base = (mt == 0x80) ? 0 : ((mt == 0x81) ? 2 : 4);
            uint16_t local_row = row_base + ((quad >= 2) ? 1 : 0);
            uint16_t is_right = (quad == 1 || quad == 3) ? 0x08 : 0;
            if (out_meta) *out_meta = local_row | is_right;
            return FQ_TILE_TRAFFICLIGHT;
        }
        /* Remaining solid obstacles (stone wall tops C0/BF, fences, railings) */
        return FQ_TILE_WALL;
    }

    /* Bank 1 (Sewers) */
    if (bank == 1) {
        /* ALL attr 0x81 metatiles (15..19, 1B..1C, 2B..2C) are rippling blue sewer water & recessed water edges,
         * and 0x1A is dark water shadow/void -> sunken flat water, NEVER raised! */
        if (attr_byte == 0x81 || mt == 0x1A) {
            return FQ_TILE_WATER;
        }
        /* ALL remaining attr 0x82 metatiles (0B..0F, 11..13) are the south-facing vertical sides of raised
         * stone walkways/platforms going DOWN into the sewer water (never extruded above the walkway!). */
        if (attr_byte == 0x82) {
            return FQ_TILE_EMBANKMENT;
        }
        /* Sewer wall south-facing vertical pipe fronts (0x20..0x23, 0x2E ladder bottom, 0x42, 0x49):
         * Always 1 metatile (2 tiles) directly below flat sewer wall tops (+24 cm), descending flush down to 0 cm! */
        if (mt == 0x20 || mt == 0x21 || mt == 0x22 || mt == 0x23 || mt == 0x2E || mt == 0x42 || mt == 0x49) {
            if (out_meta) *out_meta = (quad >= 2) ? 1 : 0;
            return FQ_TILE_WALL_FRONT;
        }
        /* Cylindrical stone pillars (vertical N-S: 0x6D top, 0x6E mid, 0x6F circular bottom end)
         * and horizontal cylindrical pipes (E-W: 0x5D left end, 0x5E mid, 0x5F right end, 0x70 broken left end). */
        if (mt == 0x6D || mt == 0x6E || mt == 0x6F) {
            uint16_t row_base = (mt == 0x6D) ? 0 : ((mt == 0x6E) ? 2 : 4);
            uint16_t local_row = row_base + ((quad >= 2) ? 1 : 0);
            uint16_t is_right = (quad == 1 || quad == 3) ? 0x10 : 0;
            if (out_meta) *out_meta = (uint16_t)((local_row << 1) | is_right);
            return FQ_TILE_PILLAR;
        }
        if (mt == 0x5D || mt == 0x5E || mt == 0x5F || mt == 0x70) {
            uint16_t pmeta = 0x01; /* Horizontal E-W cylinder */
            if (quad >= 2) pmeta |= 0x02; /* Bottom half */
            if ((mt == 0x5D || mt == 0x70) && (quad == 0 || quad == 2)) pmeta |= 0x04; /* West cap */
            if (mt == 0x5F && (quad == 1 || quad == 3))                 pmeta |= 0x08; /* East cap */
            if (out_meta) *out_meta = pmeta;
            return FQ_TILE_PILLAR;
        }
        return (flg == 0xC0 || flg == 0x80) ? FQ_TILE_WALL : fq_classify_tile(mode, raw_tile, palette_idx);
    }

    /* Bank 2 (Alien Spaceship / UFO) */
    if (bank == 2) {
        /* Pure black space void (0x00), starfield space (0x60..0x66), and glowing energy chasms (attr 0x83)
         * -> sunken chasm/water (-4 cm), NEVER raised as solid blocks! */
        if (mt == 0x00 || (mt >= 0x60 && mt <= 0x66) || attr_byte == 0x83) {
            return FQ_TILE_WATER;
        }
        return (flg == 0xC0 || flg == 0x80) ? FQ_TILE_WALL : fq_classify_tile(mode, raw_tile, palette_idx);
    }

    /* Fallback for any other bank */
    if (raw_tile == 0x00 && mt == 0x00) {
        return FQ_TILE_GROUND;
    }
    return (flg == 0xC0 || flg == 0x80) ? FQ_TILE_WALL : fq_classify_tile(mode, raw_tile, palette_idx);
}

/* Auto-detect which 16KB PRG map bank (0=Overworld, 1=Sewer, 2=UFO) matches the live CIRAM viewport.
 * Strictly requires the matching world CHR bank AND >= 13/16 tile+palette matches with >= 4 non-zero tiles
 * so dark/black boss rooms or transition fades can NEVER falsely match empty 0x00 map regions! */
static int fq_detect_active_rom_map_bank(const FqFrameSnapshot *snap, int32_t cam_x, int32_t cam_y)
{
    if (!hw_cart.prg || hw_cart.prg_len < 3 * 0x4000) return -1;
    if (cam_x < 0 || cam_x >= 2048 || cam_y < 0 || cam_y >= 1792) return -1;

    const uint32_t bg_chr_base = snap->chr_bank_offsets[snap->bg_table ? 4 : 0];
    int bank = -1;
    if (bg_chr_base == 0x00000u || bg_chr_base == 0x01000u) bank = 0;
    else if (bg_chr_base == 0x03000u) bank = 1;
    else if (bg_chr_base == 0x04000u) bank = 2;
    else return -1;

    int32_t raw_nt_tx = snap->scroll_x >> 3;
    int32_t raw_nt_ty = snap->scroll_y >> 3;
    int32_t tx0 = cam_x >> 3;
    int32_t ty0 = cam_y >> 3;

    const uint8_t *bp = hw_cart.prg + (size_t)bank * 0x4000;
    int matches = 0;
    int non_zero_matches = 0;
    for (int sy = 0; sy < 4; ++sy) {
        int ry = 4 + sy * 6;
        int ty = ty0 + ry;
        if (ty < 0 || ty >= 224) continue;
        for (int sx = 0; sx < 4; ++sx) {
            int rx = 4 + sx * 7;
            int tx = tx0 + rx;
            if (tx < 0 || tx >= 256) continue;

            int mx = tx >> 1;
            int my = ty >> 1;
            int quad = ((ty & 1) << 1) | (tx & 1);
            uint8_t mt = bp[my * 128 + mx];
            uint8_t dec_tile = bp[0x3800 + mt * 4 + quad];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t dec_pal  = (s_dev_has_orig_attrs ? s_dev_orig_map_attrs[bank][mt] : bp[0x3C00 + mt]) & 0x03;
#else
            uint8_t dec_pal  = bp[0x3C00 + mt] & 0x03;
#endif

            FqTileCell live;
            fq_read_nametable_cell(raw_nt_tx + rx, raw_nt_ty + ry, snap->bg_table, FQ_MODE_OVERWORLD, &live);
            if (dec_tile == live.raw_tile && dec_pal == live.palette_idx) {
                matches++;
                if (live.raw_tile != 0x00) non_zero_matches++;
            }
        }
    }
    return (matches >= 13 && non_zero_matches >= 4) ? bank : -1;
}

static void fq_decode_rom_map_cell(const uint8_t *bp, int bank, int32_t tx, int32_t ty,
                                   uint16_t bg_table, uint8_t mode, FqTileCell *dst)
{
    int out_of_bounds = (tx < 0 || tx >= 256 || ty < 0 || ty >= 224);
    uint8_t mt;
    int quad;

    if (!out_of_bounds) {
        int mx = tx >> 1;
        int my = ty >> 1;
        quad = ((ty & 1) << 1) | (tx & 1);
        mt = bp[my * 128 + mx];
    } else if (bank == 0) {
        /* Seamless biome-aware continuation past the true 2048x1792 Overworld boundary:
         * - Eastern coastline (tx >= 256): open sparkling ocean/bay water (0x20) along my=4..97,
         *   with matching north/south shorelines (0x24 / 0x22) and forest borders (0x3B/0x3E, 0x4A)!
         * - West / North / South edges: dense forest canopy (0x38). */
        quad = ((ty & 1) << 1) | (tx & 1);
        if (tx >= 256 && ty >= 0 && ty < 224) {
            int edge_my = ty >> 1;
            uint8_t edge_mt = bp[edge_my * 128 + 127];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t edge_at = s_dev_has_orig_attrs ? s_dev_orig_map_attrs[0][edge_mt] : bp[0x3C00 + edge_mt];
#else
            uint8_t edge_at = bp[0x3C00 + edge_mt];
#endif
            if (edge_my == 1)      mt = 0x3B;
            else if (edge_my == 2) mt = 0x3E;
            else if (edge_my == 3) mt = 0x24; /* North shoreline bank */
            else if (edge_mt == 0x22) mt = 0x22; /* South shoreline bank (my=98) */
            else if (edge_mt == 0x4A) mt = 0x4A; /* Southern forest crown edge (my=99) */
            else if (edge_at == 0x81) mt = 0x20; /* Open sparkling blue ocean water (my=4..97) */
            else mt = 0x38;
        } else {
            mt = 0x38;
        }
    } else {
        /* Underground/sewer outer rock boundary */
        quad = 0;
        mt = 0x00;
    }

    uint8_t raw_tile  = bp[0x3800 + mt * 4 + quad];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
    uint8_t attr_byte = (s_dev_has_orig_attrs && bank >= 0 && bank < 3) ? s_dev_orig_map_attrs[bank][mt] : bp[0x3C00 + mt];
#else
    uint8_t attr_byte = bp[0x3C00 + mt];
#endif
    uint8_t pal       = attr_byte & 0x03;

    uint16_t meta = 0;
    if (bank == 0) {
        /* Overworld uses CHR Bank 0 (0x00000) for West zone (mx <= 95) and CHR Bank 1 (0x01000) for East zone (mx >= 112),
         * with identical shared tiles across mx = 96..111. Pin abs_chr_tile deterministically by world X (tx >= 208 -> mx >= 104)
         * so ultrawide viewports render BOTH zones simultaneously with zero tile garbling or popping when crossing the bridge! */
        dst->abs_chr_tile = (uint16_t)(((tx >= 208) ? 256u : 0u) + raw_tile);
    } else {
        dst->abs_chr_tile = fq_resolve_abs_chr_tile(bg_table, raw_tile);
    }
    dst->palette_idx  = pal;
    dst->raw_tile     = raw_tile;
    dst->tile_class   = fq_classify_rom_metatile(bank, mt, quad, mode, raw_tile, pal, attr_byte, &meta);
    dst->valid        = out_of_bounds ? 2 : 1; /* 1 = full real world map, 2 = smooth map boundary */

    /* Upgrade Overworld houses, manors & office buildings into true upright 3D architectural volumes! */
    if (!out_of_bounds && bank == 0 && (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER)) {
        uint16_t hmeta = 0;
        if (fq_compute_house_meta(bp, tx >> 1, ty >> 1, quad, &hmeta)) {
            dst->tile_class = FQ_TILE_HOUSE;
            meta = hmeta;
        }
    }

    /* For Sewer raised-platform embankments (Bank 1 attr 0x82 non-void), compute exact vertical run
     * position (0..total-1) and west/east water drop flags so the wall drops cleanly from 0 cm into water! */
    if (!out_of_bounds && dst->tile_class == FQ_TILE_EMBANKMENT && bank == 1) {
        int mx = tx >> 1;
        int my = ty >> 1;
        int above = 0, below = 0;
        while (my - 1 - above >= 0 && above < 3) {
            uint8_t nmt = bp[(my - 1 - above) * 128 + mx];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t nat = s_dev_has_orig_attrs ? s_dev_orig_map_attrs[1][nmt] : bp[0x3C00 + nmt];
#else
            uint8_t nat = bp[0x3C00 + nmt];
#endif
            if (nat == 0x82 && nmt != 0x1A) above++; else break;
        }
        while (my + 1 + below < 112 && below < 3) {
            uint8_t nmt = bp[(my + 1 + below) * 128 + mx];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t nat = s_dev_has_orig_attrs ? s_dev_orig_map_attrs[1][nmt] : bp[0x3C00 + nmt];
#else
            uint8_t nat = bp[0x3C00 + nmt];
#endif
            if (nat == 0x82 && nmt != 0x1A) below++; else break;
        }
        int total_tiles = (above + 1 + below) * 2;
        int tile_row    = above * 2 + ((quad >= 2) ? 1 : 0);
        uint16_t flags  = 0;
        if ((quad == 0 || quad == 2) && mx > 0) {
            uint8_t lmt = bp[my * 128 + (mx - 1)];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t lat = s_dev_has_orig_attrs ? s_dev_orig_map_attrs[1][lmt] : bp[0x3C00 + lmt];
#else
            uint8_t lat = bp[0x3C00 + lmt];
#endif
            if (lat == 0x81 || lmt == 0x1A) flags |= 0x100; /* West drop into water */
        }
        if ((quad == 1 || quad == 3) && mx + 1 < 128) {
            uint8_t rmt = bp[my * 128 + (mx + 1)];
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
            uint8_t rat = s_dev_has_orig_attrs ? s_dev_orig_map_attrs[1][rmt] : bp[0x3C00 + rmt];
#else
            uint8_t rat = bp[0x3C00 + rmt];
#endif
            if (rat == 0x81 || rmt == 0x1A) flags |= 0x200; /* East drop into water */
        }
        meta = (uint16_t)((tile_row & 0x0F) | ((total_tiles & 0x0F) << 4) | flags);
    }

    /* For Overworld bridge West guardrails (0x78), flag the topmost tile when north neighbor isn't 0x78 */
    if (!out_of_bounds && dst->tile_class == FQ_TILE_GUARDRAIL && bank == 0 && mt == 0x78 && quad < 2) {
        int mx = tx >> 1;
        int my = ty >> 1;
        if (my == 0 || bp[(my - 1) * 128 + mx] != 0x78) {
            meta |= 0x02; /* North end cap */
        }
    }

    /* For Overworld & Sewer vertical wall fronts (descending from +24 cm wall top down to 0 cm ground),
     * flag exposed West/East ends so closed vertical wall end cheeks seal the wall cleanly! */
    if (!out_of_bounds && dst->tile_class == FQ_TILE_WALL_FRONT) {
        int mx = tx >> 1;
        int my = ty >> 1;
        uint16_t flags = 0;
        if ((quad == 0 || quad == 2) && mx > 0) {
            uint8_t lmt = bp[my * 128 + (mx - 1)];
            int same = (bank == 0) ? (lmt == 0x9A || lmt == 0x9B || lmt == 0x9C || lmt == 0xC0 || lmt == 0xBF)
                                   : (lmt == 0x20 || lmt == 0x21 || lmt == 0x22 || lmt == 0x23 || lmt == 0x2E || lmt == 0x42 || lmt == 0x49);
            if (!same) flags |= 0x10; /* Exposed West end */
        }
        if ((quad == 1 || quad == 3) && mx + 1 < 128) {
            uint8_t rmt = bp[my * 128 + (mx + 1)];
            int same = (bank == 0) ? (rmt == 0x9A || rmt == 0x9B || rmt == 0x9C || rmt == 0xC0 || rmt == 0xBF)
                                   : (rmt == 0x20 || rmt == 0x21 || rmt == 0x22 || rmt == 0x23 || rmt == 0x2E || rmt == 0x42 || rmt == 0x49);
            if (!same) flags |= 0x20; /* Exposed East end */
        }
        meta |= flags;
    }

    dst->reserved     = meta;
}

static void fq_build_snapshot(uint8_t applied_buttons)
{
    FqFrameSnapshot *snap = &s_latest_snapshot;
    snap->frame_index = s_frame_index;

    /* Background capture + all-64-sprite no-flicker composite */
    if (!cyc_render_background(snap->bg_argb)) {
        memcpy(snap->bg_argb, cyc_frame_argb(), sizeof(snap->bg_argb));
    }

    if (s_no_flicker) {
        memcpy(snap->frame_argb, snap->bg_argb, sizeof(snap->frame_argb));
        cyc_render_sprites(snap->frame_argb, FQ_SCREEN_W, FQ_SCREEN_H, 0, cyc_frame_bg_opaque(), NULL, NULL);
    } else {
        memcpy(snap->frame_argb, cyc_frame_argb(), sizeof(snap->frame_argb));
    }

    for (int i = 0; i < 32; ++i) {
        snap->palette_ram[i] = cyc_render_palette(i);
        snap->palette_argb[i] = cyc_render_color(i);
    }

    memcpy(snap->ram, cyc_cpu_ram(), 2048);
    for (int i = 0; i < 8; ++i) {
        snap->chr_bank_offsets[i] = hw_cart.chr_off[i];
    }
    snap->mirroring = hw_cart.mirroring;

    /* Sample scanline 0 for exact top-of-frame scroll & PPU control (Fester's Quest has no split bar!) */
    snap->scroll_x = cyc_render_line_scroll_x(0);
    snap->scroll_y = cyc_render_line_scroll_y(0);
    snap->bg_table = cyc_render_line_bg_table(0);
    snap->spr_table = cyc_render_line_sprite_table(0);
    snap->sprite_16px = cyc_render_line_sprite16(0) ? 1 : 0;
    snap->ppu_mask = cyc_render_line_mask(0);

    /* Detect scene mode and update unwrapped world scroll */
    uint8_t health_pips = 0;
    uint8_t mode = fq_detect_game_mode(snap, &health_pips);
    uint32_t chr_sig = fq_bg_chr_signature(snap->bg_table);

    if (mode != s_prev_mode || chr_sig != s_prev_chr_sig) {
        fq_clear_world_cache();
        s_prev_chr_sig = chr_sig;
    }

    /* Effective PPU wrap period depends on active MMC1 mirroring mode:
     * Single-Screen (Fester's Quest overworld) wraps X mod 256, Y mod 240!
     * Vertical mirroring wraps X mod 512, Y mod 240; Horizontal wraps X mod 256, Y mod 480. */
    const int is_single_screen = (snap->mirroring == HW_MIRROR_SCREEN_A || snap->mirroring == HW_MIRROR_SCREEN_B);
    const int32_t period_x = (snap->mirroring == HW_MIRROR_VERTICAL) ? 512 : 256;
    const int32_t period_y = (snap->mirroring == HW_MIRROR_HORIZONTAL) ? 480 : 240;

    if (!s_has_prev_scroll) {
        s_world_scroll_x = snap->scroll_x % period_x;
        s_world_scroll_y = snap->scroll_y % period_y;
        s_has_prev_scroll = 1;
    } else if (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER) {
        int jumped = 0;
        int32_t dx = fq_wrap_delta(snap->scroll_x, s_prev_scroll_x, period_x, &jumped);
        int32_t dy = fq_wrap_delta(snap->scroll_y, s_prev_scroll_y, period_y, &jumped);
        if (jumped) {
            fq_clear_world_cache();
            s_world_scroll_x = snap->scroll_x % period_x;
            s_world_scroll_y = snap->scroll_y % period_y;
            s_has_prev_scroll = 1;
        } else {
            s_world_scroll_x += dx;
            s_world_scroll_y += dy;
        }
    }
    s_prev_scroll_x = snap->scroll_x;
    s_prev_scroll_y = snap->scroll_y;

    /* ALWAYS lock fine_scroll directly to live PPU scanline-0 scroll so tile coords and sub-tile
     * offset can NEVER drift out of phase during movement! */
    snap->fine_scroll_x = snap->scroll_x & 7;
    snap->fine_scroll_y = snap->scroll_y & 7;

    int32_t vis_tile_x = (s_world_scroll_x >= 0) ? (s_world_scroll_x / 8) : ((s_world_scroll_x - 7) / 8);
    int32_t vis_tile_y = (s_world_scroll_y >= 0) ? (s_world_scroll_y / 8) : ((s_world_scroll_y - 7) / 8);

    int32_t raw_nt_tx = snap->scroll_x >> 3;
    int32_t raw_nt_ty = snap->scroll_y >> 3;

    /* Cache ONLY the guaranteed seam-free interior of the visible playfield!
     * In Single-Screen mirroring (32x30 CIRAM), tx=0/31 and ty=0/29 are the live streaming seam;
     * never pollute the world cache with wraparound or half-updated edge tiles. */
    if (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER) {
        int min_tx = is_single_screen ? 1 : 0;
        int max_tx = is_single_screen ? 30 : 31;
        int min_ty = is_single_screen ? 1 : 0;
        int max_ty = is_single_screen ? 28 : 29;
        for (int ty = min_ty; ty <= max_ty; ++ty) {
            for (int tx = min_tx; tx <= max_tx; ++tx) {
                FqTileCell cell;
                fq_read_nametable_cell(raw_nt_tx + tx, raw_nt_ty + ty, snap->bg_table, mode, &cell);
                fq_cache_put(vis_tile_x + tx, vis_tile_y + ty, chr_sig, &cell);
            }
        }
    }

    /* Fill extended 84x34 ultrawide grid centered on the 32x30 playfield.
     * PRIMARY PATH (Overworld & Sewers): Decode the ENTIRE 84x34 viewport directly from Fester's Quest's
     * live 128x112 metatile PRG-ROM map at (cam_x, cam_y) = ($00DA/$00DB, $00DC/$00DD)!
     * This renders 100% of the real surrounding city/sewer map immediately across the entire ultrawide
     * viewport (even before Fester walks there!) with ZERO NES single-screen seam glitches.
     * FALLBACK PATH (Boss/Title/Menu/Special): Live CIRAM + verified explored world cache. */
    const int32_t pad_left = FQ_EXT_PAD_LEFT; /* 36 tiles each side */
    const int32_t pad_top  = FQ_EXT_PAD_TOP;  /* 26 tiles North horizon, 8 tiles South margin */

    int32_t cam_x = (int32_t)snap->ram[0x00DA] | ((int32_t)snap->ram[0x00DB] << 8);
    int32_t cam_y = (int32_t)snap->ram[0x00DC] | ((int32_t)snap->ram[0x00DD] << 8);
    /* Align RAM camera coords to the exact rendered scanline-0 PPU scroll (game updates $00DA/$00DC
     * 1 px ahead during main loop for the next frame, while OAM & PPU rendered with scanline 0!). */
    {
        int32_t dx_sync = fq_wrap_delta(snap->scroll_x & 7, cam_x & 7, 8, NULL);
        int32_t dy_sync = fq_wrap_delta(snap->scroll_y & 7, cam_y & 7, 8, NULL);
        if (dx_sync >= -2 && dx_sync <= 2) cam_x += dx_sync;
        if (dy_sync >= -2 && dy_sync <= 2) cam_y += dy_sync;
    }
    const int rom_map_bank = (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER)
        ? fq_detect_active_rom_map_bank(snap, cam_x, cam_y) : -1;
    if (rom_map_bank == 1 || rom_map_bank == 2) {
        mode = FQ_MODE_SEWER;
    } else if (rom_map_bank < 0 && (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER)) {
        /* Any gameplay arena that does not match PRG Banks 0/1/2 (e.g. BG-scrolled boss rooms or
         * special indoor arenas) uses dot-accurate 4:3 Classic 2D so BG boss bodies & scroll splits
         * render intact with zero garbled outer-viewport tiles! */
        mode = FQ_MODE_BOSS;
    }

    if (rom_map_bank >= 0) {
        const uint8_t *bp = hw_cart.prg + (size_t)rom_map_bank * 0x4000;
        const int32_t cam_tx = cam_x >> 3;
        const int32_t cam_ty = cam_y >> 3;
        snap->fine_scroll_x = cam_x & 7;
        snap->fine_scroll_y = cam_y & 7;
        snap->ext_origin_tile_x = cam_tx - pad_left;
        snap->ext_origin_tile_y = cam_ty - pad_top;
        s_world_scroll_x = cam_x;
        s_world_scroll_y = cam_y;

        for (int gy = 0; gy < FQ_EXT_GRID_H; ++gy) {
            int32_t ty = cam_ty + (gy - pad_top);
            for (int gx = 0; gx < FQ_EXT_GRID_W; ++gx) {
                int32_t tx = cam_tx + (gx - pad_left);
                fq_decode_rom_map_cell(bp, rom_map_bank, tx, ty, snap->bg_table, mode,
                                       &snap->ext_tiles[gy * FQ_EXT_GRID_W + gx]);
            }
        }
    } else {
        snap->ext_origin_tile_x = vis_tile_x - pad_left;
        snap->ext_origin_tile_y = vis_tile_y - pad_top;

        const int live_w = is_single_screen ? 32 : 33;
        const int live_h = is_single_screen ? 30 : 31;

        for (int gy = 0; gy < FQ_EXT_GRID_H; ++gy) {
            int32_t wy = snap->ext_origin_tile_y + gy;
            int32_t rel_y = gy - pad_top;
            for (int gx = 0; gx < FQ_EXT_GRID_W; ++gx) {
                int32_t wx = snap->ext_origin_tile_x + gx;
                int32_t rel_x = gx - pad_left;
                FqTileCell *dst = &snap->ext_tiles[gy * FQ_EXT_GRID_W + gx];

                if (rel_x >= 0 && rel_x < live_w && rel_y >= 0 && rel_y < live_h) {
                    int on_seam = is_single_screen && (rel_x == 0 || rel_x == 31 || rel_y == 0 || rel_y == 29);
                    if (on_seam && (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER) &&
                        fq_cache_get(wx, wy, chr_sig, dst)) {
                        dst->valid = 1;
                    } else {
                        fq_read_nametable_cell(raw_nt_tx + rel_x, raw_nt_ty + rel_y, snap->bg_table, mode, dst);
                        dst->valid = 1;
                    }
                } else if ((mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER) &&
                           fq_cache_get(wx, wy, chr_sig, dst)) {
                    dst->valid = 2;
                } else {
                    memset(dst, 0, sizeof(*dst));
                    dst->valid = 0;
                }
            }
        }
    }

    /* Decode all 64 OAM sprites (zero 8-sprite-per-scanline limit!) */
    const uint8_t *oam = cyc_render_oam();
    int32_t player_sum_x = 0, player_sum_y = 0, player_cnt = 0;
    for (int i = 0; i < 64; ++i) {
        FqSpriteInfo *sp = &snap->sprites[i];
        const uint8_t *o = &oam[i * 4];
        memset(sp, 0, sizeof(*sp));
        sp->oam_slot = (uint8_t)i;
        if (o[0] >= 0xEF) {
            sp->active = 0;
            continue;
        }
        sp->active = 1;
        sp->y = (int16_t)(o[0] + 1);
        sp->x = (int16_t)o[3];
        sp->palette_idx = o[2] & 0x03;
        sp->behind_bg = (o[2] & 0x20) ? 1 : 0;
        sp->hflip = (o[2] & 0x40) ? 1 : 0;
        sp->vflip = (o[2] & 0x80) ? 1 : 0;
        sp->tall_16 = snap->sprite_16px;

        if (sp->tall_16) {
            uint16_t tbl = (o[1] & 1) ? 0x1000 : 0x0000;
            uint8_t t = (uint8_t)(o[1] & 0xFE);
            sp->abs_chr_tile_top = fq_resolve_abs_chr_tile(tbl, t);
            sp->abs_chr_tile_bot = fq_resolve_abs_chr_tile(tbl, (uint8_t)(t + 1));
            sp->ppu_tile_top = (uint16_t)((tbl ? 256 : 0) + t);
            sp->ppu_tile_bot = (uint16_t)((tbl ? 256 : 0) + ((t + 1) & 0xFF));
        } else {
            sp->abs_chr_tile_top = fq_resolve_abs_chr_tile(snap->spr_table, o[1]);
            sp->abs_chr_tile_bot = sp->abs_chr_tile_top;
            sp->ppu_tile_top = (uint16_t)((snap->spr_table ? 256 : 0) + o[1]);
            sp->ppu_tile_bot = sp->ppu_tile_top;
        }

        /* Flag top-left vanilla HEALTH HUD sprites (0xE0="HEA", 0xF0="LTH", 0xE1=filled pip, 0xF1=empty pip) */
        if (sp->y >= 16 && sp->y <= 40 && sp->x >= 12 && sp->x <= 164 &&
            (o[1] == 0xE0 || o[1] == 0xF0 || o[1] == 0xE1 || o[1] == 0xF1)) {
            sp->is_hud = 1;
        } else if (sp->palette_idx == 0 && sp->x >= 108 && sp->x <= 148 && sp->y >= 100 && sp->y <= 148) {
            /* Fester's body sprites use Sprite Palette 0 near screen center (excludes bullets & enemies!) */
            player_sum_x += sp->x + 4;
            player_sum_y += sp->y + 4;
            player_cnt++;
        }
    }

    /* Populate FqGameState + Haptic/Lighting Event Flags */
    FqGameState *g = &snap->game;
    g->prev_mode = s_prev_mode;
    g->mode = mode;
    g->health_pips = health_pips;
    g->world_scroll_x = s_world_scroll_x;
    g->world_scroll_y = s_world_scroll_y;
    if (player_cnt >= 4) {
        s_last_player_x = (int16_t)(player_sum_x / player_cnt);
        s_last_player_y = (int16_t)(player_sum_y / player_cnt);
    }
    g->player_screen_x = s_last_player_x;
    g->player_screen_y = s_last_player_y;

    if (applied_buttons & FQ_BTN_DOWN)  s_last_facing = 0;
    else if (applied_buttons & FQ_BTN_UP)    s_last_facing = 1;
    else if (applied_buttons & FQ_BTN_LEFT)  s_last_facing = 2;
    else if (applied_buttons & FQ_BTN_RIGHT) s_last_facing = 3;
    g->player_facing = s_last_facing;

    /* 3D corridor wall bitmask heuristic from horizon nametable tiles */
    g->dungeon_x = snap->ram[0x00C3];
    g->dungeon_y = snap->ram[0x00C7];
    g->dungeon_dir = snap->ram[0x00C8] & 3;
    g->dungeon_walls = 0;
    if (mode == FQ_MODE_BUILDING_3D) {
        uint8_t center_tile = cyc_render_nametable(0x2000 + 14 * 32 + 16);
        uint8_t left_tile   = cyc_render_nametable(0x2000 + 14 * 32 + 5);
        uint8_t right_tile  = cyc_render_nametable(0x2000 + 14 * 32 + 26);
        if (center_tile != 0) g->dungeon_walls |= 1;
        if (left_tile   != 0) g->dungeon_walls |= 2;
        if (right_tile  != 0) g->dungeon_walls |= 4;
    }

    uint32_t ev = FQ_EVT_NONE;
    if (mode != s_prev_mode) ev |= FQ_EVT_MODE_CHANGED;
    if ((applied_buttons & FQ_BTN_B) && !(s_prev_buttons & FQ_BTN_B) &&
        (mode == FQ_MODE_OVERWORLD || mode == FQ_MODE_SEWER || mode == FQ_MODE_BUILDING_3D || mode == FQ_MODE_BOSS)) {
        ev |= FQ_EVT_SHOT_FIRED;
    }
    if (s_prev_health_pips > 0 && health_pips < s_prev_health_pips && mode == s_prev_mode) {
        ev |= FQ_EVT_PLAYER_HIT;
    }
    g->event_flags = ev;

    s_prev_mode = mode;
    s_prev_health_pips = health_pips;
    s_prev_buttons = applied_buttons;
}

FQ_API int fq_init_from_memory(const uint8_t *rom_data, size_t rom_size, int sample_rate)
{
    if (!rom_data || rom_size < 16) return 0;
    fq_shutdown();

    s_rom_copy = (uint8_t *)malloc(rom_size);
    if (!s_rom_copy) return 0;
    memcpy(s_rom_copy, rom_data, rom_size);
    s_rom_size = rom_size;
    s_sample_rate = (sample_rate > 0) ? sample_rate : 48000;

    cyc_set_region(CYC_REGION_NTSC);
    cyc_set_console(CYC_CONSOLE_NES);
    cyc_set_audio_synthesis(CYC_AUDIO_SYNTH_BAND_LIMITED);

    if (!cyc_load_ines(s_rom_copy, s_rom_size)) {
        free(s_rom_copy);
        s_rom_copy = NULL;
        s_rom_size = 0;
        return 0;
    }

    cyc_render_capture_background(true);
    cyc_power_on(0);
    cyc_run_power_on();
    cyc_audio_enable(s_sample_rate);
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
    fq_dev_capture_and_apply_attrs();
#endif

    s_frame_index = 0;
    s_turbo_counter = 0;
    s_prev_mode = FQ_MODE_UNKNOWN;
    s_prev_health_pips = 0;
    s_prev_buttons = 0;
    fq_clear_world_cache();
    memset(&s_latest_snapshot, 0, sizeof(s_latest_snapshot));
    s_initialized = 1;
    return 1;
}

FQ_API int fq_init_from_file(const char *rom_path, int sample_rate)
{
    if (!rom_path) return 0;
    FILE *f = fopen(rom_path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0) {
        fclose(f);
        return 0;
    }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int ok = (got == (size_t)sz) ? fq_init_from_memory(buf, got, sample_rate) : 0;
    free(buf);
    return ok;
}

FQ_API void fq_reset(void)
{
    if (!s_initialized || !s_rom_copy) return;
    cyc_load_ines(s_rom_copy, s_rom_size);
    cyc_render_capture_background(true);
    cyc_power_on(0);
    cyc_run_power_on();
    cyc_audio_enable(s_sample_rate);
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
    fq_dev_capture_and_apply_attrs();
#endif
    s_frame_index = 0;
    s_turbo_counter = 0;
    s_prev_mode = FQ_MODE_UNKNOWN;
    s_prev_health_pips = 0;
    s_prev_buttons = 0;
    fq_clear_world_cache();
}

FQ_API void fq_shutdown(void)
{
    if (s_rom_copy) {
        free(s_rom_copy);
        s_rom_copy = NULL;
    }
    s_rom_size = 0;
    s_initialized = 0;
}

FQ_API void fq_step_frame(const FqInputState *input)
{
    if (!s_initialized) return;

    uint8_t pad = 0;
    if (input) {
        pad = input->buttons;
        uint8_t tmask = input->turbo_mask;
        int in_menu = (s_prev_mode == FQ_MODE_TITLE_OR_INTRO || s_prev_mode == FQ_MODE_INVENTORY_PAUSE);
        if (tmask && !(input->suppress_turbo_in_menu && in_menu)) {
            /* Deterministic NMI-synced turbo pulse divider (60 Hz base):
             * 30 Hz = 1 on / 1 off (period 2)
             * 20 Hz = 1 on / 2 off (period 3)
             * 15 Hz = 2 on / 2 off (period 4)
             * 10 Hz = 3 on / 3 off (period 6) */
            uint8_t hz = input->turbo_hz ? input->turbo_hz : 30;
            uint32_t period = 2, on_frames = 1;
            if (hz <= 10)      { period = 6; on_frames = 3; }
            else if (hz <= 15) { period = 4; on_frames = 2; }
            else if (hz <= 20) { period = 3; on_frames = 1; }
            else               { period = 2; on_frames = 1; }

            if ((s_turbo_counter % period) < on_frames) {
                pad |= tmask;
            } else {
                pad &= (uint8_t)(~tmask);
            }
            s_turbo_counter++;
        } else {
            s_turbo_counter = 0;
        }
    }

    /* Prevent simultaneous opposing D-pad directions (classic NES safety) */
    if ((pad & (FQ_BTN_LEFT | FQ_BTN_RIGHT)) == (FQ_BTN_LEFT | FQ_BTN_RIGHT)) {
        pad &= (uint8_t)(~(FQ_BTN_LEFT | FQ_BTN_RIGHT));
    }
    if ((pad & (FQ_BTN_UP | FQ_BTN_DOWN)) == (FQ_BTN_UP | FQ_BTN_DOWN)) {
        pad &= (uint8_t)(~(FQ_BTN_UP | FQ_BTN_DOWN));
    }

    cyc_set_controller(0, pad);
    cyc_set_controller(1, 0);
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
    /* DEV GOD MODE: Keep HP topped off and $04F8=2 (skips damage+hurt SFX at $9C64,
     * decrements to 1 at $CDA4 where (1>>2)&1==0 so Fester NEVER blinks!). */
    if (s_dev_god_mode && hw.ram[0x04EA] >= 2) {
        hw.ram[0x04E9] = hw.ram[0x04EA];
        hw.ram[0x04F8] = 0x02;
        hw.ram[0x00CD] = 0x00; /* Clear slime/slow status */
    }
#endif
    cyc_run_frame();
#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
    if (s_dev_god_mode && hw.ram[0x04EA] >= 2) {
        hw.ram[0x04E9] = hw.ram[0x04EA];
        hw.ram[0x00CD] = 0x00;
    }
    /* Keep Fester safely within the 128x112 map boundaries (2048x1792 px) while noclip is active */
    if (s_dev_noclip && (s_prev_mode == FQ_MODE_OVERWORLD || s_prev_mode == FQ_MODE_SEWER)) {
        uint8_t *ram = hw.ram;
        if (ram[0x00C9] == 0) {
            int32_t px = (int32_t)ram[0x04FB] | ((int32_t)ram[0x04FC] << 8);
            int32_t py = (int32_t)ram[0x04F9] | ((int32_t)ram[0x04FA] << 8);
            if (px < 24 || px > 60000) px = 24;
            else if (px > 2023)        px = 2023;
            if (py < 24 || py > 60000) py = 24;
            else if (py > 1767)        py = 1767;
            ram[0x04FB] = (uint8_t)(px & 0xFF);
            ram[0x04FC] = (uint8_t)((px >> 8) & 0xFF);
            ram[0x04F9] = (uint8_t)(py & 0xFF);
            ram[0x04FA] = (uint8_t)((py >> 8) & 0xFF);
        }
    }
#endif
    cyc_render_frame_done();
    s_frame_index++;

    fq_build_snapshot(pad);
}

FQ_API void fq_get_snapshot(FqFrameSnapshot *out_snapshot)
{
    if (!out_snapshot) return;
    memcpy(out_snapshot, &s_latest_snapshot, sizeof(FqFrameSnapshot));
}

FQ_API size_t fq_pull_audio_pcm(int16_t *out_samples, size_t max_samples)
{
    if (!s_initialized || !out_samples || max_samples == 0) return 0;
    return cyc_audio_read(out_samples, max_samples);
}

FQ_API void fq_set_no_flicker(int enabled) { s_no_flicker = enabled ? 1 : 0; }
FQ_API int  fq_get_no_flicker(void)        { return s_no_flicker; }

FQ_API void fq_set_expanded_ultrawide_culling(int enabled) { s_expanded_culling = enabled ? 1 : 0; }
FQ_API int  fq_get_expanded_ultrawide_culling(void)        { return s_expanded_culling; }

#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
FQ_API void fq_dev_set_noclip(int enabled)
{
    s_dev_noclip = enabled ? 1 : 0;
    if (s_initialized && hw_cart.prg && hw_cart.prg_len >= 3 * 0x4000) {
        if (!s_dev_has_orig_attrs) {
            fq_dev_capture_and_apply_attrs();
        } else {
            for (int b = 0; b < 3; ++b) {
                uint8_t *dst = hw_cart.prg + (size_t)b * 0x4000 + 0x3C00;
                for (int mt = 0; mt < 256; ++mt) {
                    dst[mt] = s_dev_noclip ? (uint8_t)(s_dev_orig_map_attrs[b][mt] & 0x7Fu) : s_dev_orig_map_attrs[b][mt];
                }
            }
        }
    }
}
FQ_API int fq_dev_get_noclip(void) { return s_dev_noclip; }
FQ_API void fq_dev_set_god_mode(int enabled)
{
    s_dev_god_mode = enabled ? 1 : 0;
    if (s_initialized) {
        if (s_dev_god_mode && hw.ram[0x04EA] >= 2) {
            hw.ram[0x04E9] = hw.ram[0x04EA];
            hw.ram[0x04F8] = 0x02;
            hw.ram[0x00CD] = 0x00;
        } else if (!s_dev_god_mode) {
            hw.ram[0x04F8] = 0x00;
        }
    }
}
FQ_API int fq_dev_get_god_mode(void) { return s_dev_god_mode; }
#endif

FQ_API const uint8_t *fq_get_chr_rom(size_t *out_size)
{
    if (out_size) *out_size = hw_cart.chr_len;
    return hw_cart.chr;
}

FQ_API uint32_t fq_get_prg_hash(void) { return cyc_prg_hash(); }
FQ_API double   fq_get_frame_seconds(void) { return cyc_frame_seconds(); }
