#ifndef CHAT_IMAGE_PREVIEW_H
#define CHAT_IMAGE_PREVIEW_H
#include "chat.h"
#include "bare_jobs.h"

typedef struct {
    unsigned width, height;
    bool sample_color;
} ImagePreview;

ImagePreview image_preview_probe(bare_request *, const bare_part *, const char *mime, size_t length);
bool image_preview_enqueue(const Context *, Id file);
bare_status image_preview_job(void *, const bare_job *, const bare_worker_control *);

#endif
