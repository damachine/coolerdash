#ifndef COOLERDASH_STREAM_H
#define COOLERDASH_STREAM_H

#include <jansson.h>
#include "../device/config.h"
#include "../device/profile.h"
#include "../srv/cc_main.h"

typedef struct
{
    struct _GdkPixbufAnimationIter *gif;
    const DisplayProfile *profile;
    const char *notice;
    int managed;
    char uid[CC_UID_SIZE];
    int64_t ownership_until;
} StreamSource;

/** @brief Select GIF output without touching the active stream. */
StreamSource stream_prepare(const Config *config, const json_t *lcd);
void stream_source_cleanup(StreamSource *source);
/** @brief Consume the prepared source and claim the LCD. */
void stream_start(const Config *config, StreamSource *source);
void stream_stop(void);
const DisplayProfile *stream_active_profile(void);
int stream_selected(void);
int stream_uses_usb(void);
const char *stream_background_notice(void);
void stream_invalidate_frame(void);
/** Draw when due and return the next monotonic deadline in microseconds. */
int64_t stream_draw(const Config *config);

#endif
