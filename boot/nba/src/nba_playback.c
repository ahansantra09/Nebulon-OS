/*
 * nba_playback.c - Platform-independent NBA playback control state.
 * The platform playback loop polls the checkpoint and yields while paused.
 */
#include "nba.h"

#define NBA_NO_PAUSE_FRAME UINT32_MAX

static volatile uint32_t g_pause_frame = NBA_NO_PAUSE_FRAME;
static volatile uint32_t g_pause_armed = 0;
static volatile uint32_t g_paused = 0;

NBA_ERROR_CODE
nba_pause(uint32_t frame_number)
{
    g_paused = 0;
    g_pause_frame = frame_number;
    g_pause_armed = 1;
    return NBA_SUCCESS;
}

void
nba_play(void)
{
    g_pause_armed = 0;
    g_paused = 0;
    g_pause_frame = NBA_NO_PAUSE_FRAME;
}

int
nba_pause_checkpoint(uint32_t current_frame)
{
    if (g_paused)
        return 1;
    if (g_pause_armed && current_frame >= g_pause_frame) {
        g_pause_armed = 0;
        g_paused = 1;
        return 1;
    }
    return 0;
}

int
nba_is_paused(void)
{
    return g_paused ? 1 : 0;
}
