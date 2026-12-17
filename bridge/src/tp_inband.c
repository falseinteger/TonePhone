/**
 * @file tp_inband.c
 * @brief Send DTMF in the outgoing audio, after microphone mute and before encoding.
 */

#include "tp_internal.h"

#include <re.h>
#include <rem.h>
#include <baresip.h>
#include <stdatomic.h>
#include <string.h>

#define QUEUE_SIZE 32

/* Filter setup, teardown and sending are serialized by the re lock. Each
 * stream has one producer (the bridge) and one consumer (the audio thread).
 * Only the queue crosses threads. Published tone samples are immutable. */
static struct list encoders;

struct encoder {
    struct aufilt_enc_st base;
    struct le le;
    const struct audio *audio;
    uint32_t rate;
    unsigned tone_frames;
    enum aufmt format;
    struct mbuf *tones[16];
    const int16_t *queue[QUEUE_SIZE];
    atomic_uint head;
    atomic_uint tail;
    unsigned offset;
};

static void destroy_encoder(void *arg)
{
    struct encoder *enc = arg;
    list_unlink(&enc->base.le);
    list_unlink(&enc->le);
    for (size_t i = 0; i < RE_ARRAY_SIZE(enc->tones); ++i)
        mem_deref(enc->tones[i]);
}

static int setup_encoder(struct aufilt_enc_st **out, void **ctx,
                         const struct aufilt *filter, struct aufilt_prm *prm,
                         const struct audio *audio)
{
    (void)ctx;
    (void)filter;
    struct encoder *enc = mem_zalloc(sizeof(*enc), destroy_encoder);
    if (!enc)
        return ENOMEM;

    enc->audio = audio;
    enc->rate = prm->srate;
    enc->tone_frames = prm->srate / 10;  /* 100 ms */
    enc->format = prm->fmt;
    atomic_init(&enc->head, 0);
    atomic_init(&enc->tail, 0);
    list_append(&encoders, &enc->le, enc);
    *out = &enc->base;
    return 0;
}

static tp_error_t enqueue(struct encoder *enc, const char *digits)
{
    if (!enc->tone_frames || (enc->format != AUFMT_S16LE && enc->format != AUFMT_FLOAT))
        return TP_ERR_MEDIA_FAILED;

    unsigned tail = atomic_load(&enc->tail);
    unsigned used = tail - atomic_load(&enc->head);
    if (!*digits || strlen(digits) > QUEUE_SIZE - used)
        return TP_ERR_INVALID_ARG;

    for (const char *p = digits; *p; ++p) {
        int code = telev_digit2code((unsigned char)*p);
        if (code < 0)
            return TP_ERR_INVALID_ARG;

        /* libre generates one second of mono PCM. Cache the first 100 ms
         * per key so the audio thread never allocates or synthesizes tones. */
        if (!enc->tones[code]) {
            struct mbuf *tone = mbuf_alloc(enc->rate * sizeof(int16_t));
            if (!tone)
                return TP_ERR_NO_MEMORY;
            if (autone_dtmf(tone, enc->rate, telev_code2digit(code))) {
                mem_deref(tone);
                return TP_ERR_MEDIA_FAILED;
            }
            mbuf_set_posend(tone, 0, enc->tone_frames * sizeof(int16_t));
            mbuf_trim(tone);
            enc->tones[code] = tone;
        }

        enc->queue[tail++ % QUEUE_SIZE] = (const int16_t *)enc->tones[code]->buf;
    }

    /* Publish the entire sequence at once, never a partially valid prefix. */
    atomic_store(&enc->tail, tail);
    return TP_OK;
}

tp_error_t tp_inband_send(const struct audio *audio, const char *digits)
{
    struct le *le;
    LIST_FOREACH(&encoders, le) {
        struct encoder *enc = le->data;
        if (enc->audio == audio)
            return enqueue(enc, digits);
    }
    return TP_ERR_MEDIA_FAILED;
}

static int encode(struct aufilt_enc_st *st, struct auframe *frame)
{
    struct encoder *enc = (struct encoder *)st;
    unsigned head = atomic_load(&enc->head);
    unsigned tail = atomic_load(&enc->tail);
    if (head == tail)
        return 0;

    if (frame->fmt != enc->format || frame->srate != enc->rate ||
        !frame->ch || frame->sampc % frame->ch)
        return EINVAL;

    /* Replace the microphone for 100 ms of tone and 100 ms of silence.
     * Count sample frames, not interleaved samples or RTP packets. */
    const unsigned length = enc->tone_frames;
    for (size_t i = 0; i < frame->sampc && head != tail; i += frame->ch) {
        const int16_t *tone = enc->queue[head % QUEUE_SIZE];
        int16_t sample = enc->offset < length ? tone[enc->offset] : 0;
        for (unsigned ch = 0; ch < frame->ch; ++ch) {
            if (frame->fmt == AUFMT_FLOAT)
                ((float *)frame->sampv)[i + ch] = sample / 32768.0f;
            else
                ((int16_t *)frame->sampv)[i + ch] = sample;
        }
        if (++enc->offset == 2 * length) {
            enc->offset = 0;
            atomic_store(&enc->head, ++head);
        }
    }
    return 0;
}

struct aufilt tp_inband_filter = {
    .name = "tp_inband_dtmf",
    .encupdh = setup_encoder,
    .ench = encode,
};
