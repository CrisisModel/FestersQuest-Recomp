#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
  #if defined(FQ_CORE_EXPORTS)
    #define FQ_API __declspec(dllexport)
  #else
    #define FQ_API __declspec(dllimport)
  #endif
#else
  #define FQ_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Standard NES controller bitmask (matches cyc_set_controller MSB-first order). */
enum FqButtonBits {
    FQ_BTN_RIGHT  = 0x01,
    FQ_BTN_LEFT   = 0x02,
    FQ_BTN_DOWN   = 0x04,
    FQ_BTN_UP     = 0x08,
    FQ_BTN_START  = 0x10,
    FQ_BTN_SELECT = 0x20,
    FQ_BTN_B      = 0x40,
    FQ_BTN_A      = 0x80
};

typedef enum FqGameMode {
    FQ_MODE_UNKNOWN         = 0,
    FQ_MODE_TITLE_OR_INTRO  = 1,
    FQ_MODE_OVERWORLD       = 2,
    FQ_MODE_SEWER           = 3,
    FQ_MODE_BUILDING_3D     = 4,
    FQ_MODE_BOSS            = 5,
    FQ_MODE_INVENTORY_PAUSE = 6
} FqGameMode;

/* Heuristic + ROM-aware tile surface classification for Octopath-style HD-2D extrusion. */
typedef enum FqTileClass {
    FQ_TILE_GROUND     = 0, /* Flat road, grass, sewer floor */
    FQ_TILE_LOW_PROP   = 1, /* Curbs, low shrubs, grates, small details */
    FQ_TILE_WALL       = 2, /* Stone walls, hedges, trees, building facades */
    FQ_TILE_TALL_WALL  = 3, /* Tall buildings / roofs / tall pillars */
    FQ_TILE_DOORWAY    = 4, /* Entrances / hatches / boss doors */
    FQ_TILE_WATER      = 5, /* Sewer water / reflective puddles / road pits */
    FQ_TILE_EMISSIVE   = 6, /* Streetlamps / lit windows / glowing accents */
    FQ_TILE_UI         = 7, /* Menu borders / text / HUD */
    FQ_TILE_TREE       = 8, /* Organic alpha-masked trees & bushes (no cubical walls!) */
    FQ_TILE_KIOSK      = 9, /* 3D sloped-facade kiosk buildings (Hot Dog stands) */
    FQ_TILE_EMBANKMENT = 10,/* Raised-platform south sides dropping down into water (Sewers) */
    FQ_TILE_BENCH        = 11,/* Sculpted low alpha-masked park benches (non-cubical) */
    FQ_TILE_WALL_FRONT   = 12,/* South-facing vertical wall faces descending from +24 cm to 0 cm */
    FQ_TILE_HOUSE        = 13,/* Upright 3D houses, manors & office buildings with pitched/flat roofs */
    FQ_TILE_PILLAR       = 14,/* Smooth cylindrical stone pillars & horizontal pipes (Bank 1 Sewers) */
    FQ_TILE_GUARDRAIL    = 15,/* Narrow raised metal bridge guardrails over flat road (Bank 0) */
    FQ_TILE_TRAFFICLIGHT = 16 /* Upright 3D roadside traffic signal post (Bank 0) */
} FqTileClass;

enum FqEventFlags {
    FQ_EVT_NONE         = 0,
    FQ_EVT_SHOT_FIRED   = 1u << 0,
    FQ_EVT_PLAYER_HIT   = 1u << 1,
    FQ_EVT_MODE_CHANGED = 1u << 2,
    FQ_EVT_ITEM_PICKUP  = 1u << 3
};

typedef struct FqInputState {
    uint8_t buttons;                /* Direct NES buttons bitmask */
    uint8_t turbo_mask;             /* Buttons requesting NMI-locked turbo pulses */
    uint8_t turbo_hz;               /* 30, 20, 15, or 10 (0 defaults to 30 Hz) */
    uint8_t suppress_turbo_in_menu; /* Nonzero suppresses turbo on Title/Inventory */
} FqInputState;

typedef struct FqTileCell {
    uint16_t abs_chr_tile; /* Absolute 8x8 tile index into 128KB CHR-ROM (0..8191) */
    uint8_t  palette_idx;  /* Background palette 0..3 */
    uint8_t  tile_class;   /* FqTileClass */
    uint8_t  valid;        /* Nonzero if populated */
    uint8_t  raw_tile;     /* Original 8-bit nametable tile ID */
    uint16_t reserved;
} FqTileCell;

typedef struct FqSpriteInfo {
    int16_t  x;                /* Screen X (0..255) */
    int16_t  y;                /* Screen Y (0..239) */
    uint16_t abs_chr_tile_top; /* Absolute CHR-ROM tile index (top 8x8) */
    uint16_t abs_chr_tile_bot; /* Absolute CHR-ROM tile index (bottom 8x8 if tall_16) */
    uint16_t ppu_tile_top;     /* Active PPU pattern index 0..511 ($0000..$1FFF) */
    uint16_t ppu_tile_bot;     /* Active PPU pattern index 0..511 (bottom 8x8 if tall_16) */
    uint8_t  palette_idx;      /* Sprite palette 0..3 (corresponds to palette_ram[16 + idx*4]) */
    uint8_t  hflip;
    uint8_t  vflip;
    uint8_t  behind_bg;
    uint8_t  tall_16;
    uint8_t  active;
    uint8_t  is_hud;           /* Nonzero for top-left HEALTH HUD sprites */
    uint8_t  oam_slot;         /* 0..63 */
} FqSpriteInfo;

typedef struct FqGameState {
    uint8_t  mode;             /* FqGameMode */
    uint8_t  prev_mode;
    uint8_t  health_pips;      /* Current visible health pips */
    uint8_t  player_facing;    /* 0=Down, 1=Up, 2=Left, 3=Right */
    int16_t  player_screen_x;  /* Estimated Fester screen X */
    int16_t  player_screen_y;  /* Estimated Fester screen Y */
    int32_t  world_scroll_x;   /* Continuous unwrapped world scroll X (px) */
    int32_t  world_scroll_y;   /* Continuous unwrapped world scroll Y (px) */
    /* First-person 3D building state (populated when mode == FQ_MODE_BUILDING_3D) */
    uint8_t  dungeon_x;
    uint8_t  dungeon_y;
    uint8_t  dungeon_dir;      /* 0=N, 1=E, 2=S, 3=W */
    uint8_t  dungeon_walls;    /* Bitmask: 1=Front, 2=Left, 4=Right, 8=DoorFront */
    uint32_t event_flags;      /* FqEventFlags triggered on this frame */
} FqGameState;

#define FQ_SCREEN_W     256
#define FQ_SCREEN_H     240
#define FQ_EXT_GRID_W   112 /* 896 px wide (covers >32:9 ultrawide + perspective far horizon at 35 deg tilt) */
#define FQ_EXT_GRID_H   64  /* 512 px tall (26 tiles North horizon + 30 playfield + 8 tiles South margin) */
#define FQ_EXT_PAD_LEFT 40  /* (FQ_EXT_GRID_W - 32) / 2 */
#define FQ_EXT_PAD_TOP  26  /* Extra North horizon rows so low camera angles never show a black top bar */

typedef struct FqFrameSnapshot {
    uint64_t     frame_index;
    uint32_t     frame_argb[FQ_SCREEN_W * FQ_SCREEN_H]; /* Flicker-free (or raw) ARGB8888 */
    uint32_t     bg_argb[FQ_SCREEN_W * FQ_SCREEN_H];    /* Clean background-only ARGB8888 */
    uint32_t     palette_argb[32];                      /* Live decoded ARGB for 8 palettes */
    uint8_t      palette_ram[32];
    uint8_t      ram[2048];
    uint32_t     chr_bank_offsets[8];                   /* Active 1KB CHR offsets ($0000..$1C00) */
    int32_t      scroll_x;                              /* Raw PPU X scroll (0..511) */
    int32_t      scroll_y;                              /* Raw PPU Y scroll (0..479) */
    uint16_t     bg_table;                              /* 0x0000 or 0x1000 */
    uint16_t     spr_table;                             /* 0x0000 or 0x1000 */
    uint8_t      mirroring;                             /* 0=H, 1=V, 2=OneScreenA, 3=OneScreenB */
    uint8_t      sprite_16px;
    uint8_t      ppu_mask;
    uint8_t      reserved;
    /* Extended tile grid centered around current playfield for HD-2D & Ultrawide (up to 32:9).
     * Origin in world tile coords is (ext_origin_tile_x, ext_origin_tile_y).
     * Native 32x30 viewport starts at column (FQ_EXT_GRID_W - 32)/2 = 26, row 2. */
    int32_t      ext_origin_tile_x;
    int32_t      ext_origin_tile_y;
    int32_t      fine_scroll_x; /* 0..7 */
    int32_t      fine_scroll_y; /* 0..7 */
    FqTileCell   ext_tiles[FQ_EXT_GRID_W * FQ_EXT_GRID_H];
    FqSpriteInfo sprites[64];
    FqGameState  game;
} FqFrameSnapshot;

/* Lifecycle (No save states by design: preserves authentic one-life/one-try game spirit). */
FQ_API int      fq_init_from_file(const char *rom_path, int sample_rate);
FQ_API int      fq_init_from_memory(const uint8_t *rom_data, size_t rom_size, int sample_rate);
FQ_API void     fq_reset(void);
FQ_API void     fq_shutdown(void);

/* Execution */
FQ_API void     fq_step_frame(const FqInputState *input);
FQ_API void     fq_get_snapshot(FqFrameSnapshot *out_snapshot);
FQ_API size_t   fq_pull_audio_pcm(int16_t *out_samples, size_t max_samples);

/* Configuration toggles */
FQ_API void     fq_set_no_flicker(int enabled);                 /* Default: 1 (fixed!) */
FQ_API int      fq_get_no_flicker(void);
FQ_API void     fq_set_expanded_ultrawide_culling(int enabled); /* Default: 0 (opt-in) */
FQ_API int      fq_get_expanded_ultrawide_culling(void);

#if defined(FQ_DEV_BUILD) && FQ_DEV_BUILD
/* DEV BUILD ONLY: Noclip & God Mode (never compiled into the main build). */
FQ_API void     fq_dev_set_noclip(int enabled);
FQ_API int      fq_dev_get_noclip(void);
FQ_API void     fq_dev_set_god_mode(int enabled);
FQ_API int      fq_dev_get_god_mode(void);
#endif

/* ROM CHR-ROM access for UE5 GPU tile atlas (runtime-loaded from user's ROM). */
FQ_API const uint8_t *fq_get_chr_rom(size_t *out_size);
FQ_API uint32_t       fq_get_prg_hash(void);
FQ_API double         fq_get_frame_seconds(void);

#ifdef __cplusplus
}
#endif
