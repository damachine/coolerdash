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
    char uid[CC_UID_SIZE];
} StreamSource;

/** @brief Select GIF output without touching the active stream. */
StreamSource stream_prepare(const Config *config, const json_t *lcd);
void stream_source_cleanup(StreamSource *source);
/** @brief Consume the prepared source and start rendering. */
void stream_start(const Config *config, StreamSource *source);
void stream_stop(void);
int stream_selected(void);
const char *stream_background_notice(void);
void stream_invalidate_frame(void);
/** Draw when due and return the next monotonic deadline in microseconds. */
int64_t stream_draw(void);

#endif
