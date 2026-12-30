#include "fq_core.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: fq_core_test <rom.nes>\n");
        return 1;
    }

    if (!fq_init_from_file(argv[1], 48000)) {
        fprintf(stderr, "FAIL: fq_init_from_file failed for %s\n", argv[1]);
        return 2;
    }

    size_t chr_size = 0;
    const uint8_t *chr = fq_get_chr_rom(&chr_size);
    printf("OK: Initialized FestersQuestCore | PRG hash=0x%08X | CHR=%zu bytes | dt=%.6fs | no_flicker=%d\n",
           fq_get_prg_hash(), chr_size, fq_get_frame_seconds(), fq_get_no_flicker());

    if (!chr || chr_size != 131072) {
        fprintf(stderr, "FAIL: Expected 128KB CHR-ROM, got %zu\n", chr_size);
        fq_shutdown();
        return 3;
    }

    FqFrameSnapshot *snap = (FqFrameSnapshot *)calloc(1, sizeof(FqFrameSnapshot));
    int16_t audio_buf[2048];
    size_t total_audio = 0;
    int shot_events = 0;
    int saw_overworld = 0;
    int saw_title = 0;

    for (int f = 0; f < 720; ++f) {
        FqInputState in = {0};
        in.turbo_hz = 30;
        in.suppress_turbo_in_menu = 1;

        if ((f >= 180 && f < 190) || (f >= 250 && f < 260) || (f >= 340 && f < 350)) {
            in.buttons = FQ_BTN_START;
        } else if (f >= 440 && f < 680) {
            in.buttons = FQ_BTN_RIGHT;
            in.turbo_mask = FQ_BTN_B; /* Test 30 Hz NMI-locked turbo fire while moving */
        }

        fq_step_frame(&in);
        fq_get_snapshot(snap);

        size_t got = fq_pull_audio_pcm(audio_buf, 2048);
        total_audio += got;

        if (snap->game.mode == FQ_MODE_TITLE_OR_INTRO) saw_title = 1;
        if (snap->game.mode == FQ_MODE_OVERWORLD) saw_overworld = 1;
        if (snap->game.event_flags & FQ_EVT_SHOT_FIRED) shot_events++;

        if (f == 150 || f == 460 || f == 660) {
            int active_spr = 0, hud_spr = 0;
            for (int i = 0; i < 64; ++i) {
                if (snap->sprites[i].active) {
                    active_spr++;
                    if (snap->sprites[i].is_hud) hud_spr++;
                }
            }
            printf("Frame %3d: mode=%u health=%u scroll=(%d,%d) world=(%d,%d) spr=%d (hud=%d) player=(%d,%d)\n",
                   f, snap->game.mode, snap->game.health_pips,
                   snap->scroll_x, snap->scroll_y,
                   snap->game.world_scroll_x, snap->game.world_scroll_y,
                   active_spr, hud_spr,
                   snap->game.player_screen_x, snap->game.player_screen_y);
        }
    }

    printf("Summary: total_audio=%zu samples, shot_events=%d, saw_title=%d, saw_overworld=%d\n",
           total_audio, shot_events, saw_title, saw_overworld);

    free(snap);
    fq_shutdown();

    if (total_audio < 400000 || !saw_title || !saw_overworld || shot_events < 30) {
        fprintf(stderr, "FAIL: Verification assertions not met!\n");
        return 4;
    }

    printf("ALL FestersQuestCore DLL VERIFICATION CHECKS PASSED!\n");
    return 0;
}
