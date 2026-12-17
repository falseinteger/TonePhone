/* Offline test of the transmit filter. Build instructions in DEVELOPMENT.md. */
#include "tp_internal.h"
#include <re.h>
#include <rem.h>
#include <baresip.h>
#include <assert.h>
#include <string.h>

static struct aufilt_enc_st *setup(const struct audio *au, uint32_t rate,
                                   uint8_t channels, enum aufmt format)
{
    struct aufilt_enc_st *st = NULL;
    struct aufilt_prm prm = { .srate = rate, .ch = channels, .fmt = format };
    assert(!tp_inband_filter.encupdh(&st, NULL, &tp_inband_filter, &prm, au));
    return st;
}

static void detected(char digit, void *arg)
{
    const char **expected = arg;
    assert(digit == **expected);
    ++*expected;
}

/* Exercise repeated keys, rapid appends, gaps, and a packet boundary that
 * splits a tone. Verify the actual digits after a G.711 round trip. */
static void test_g711(const struct audio *au, bool alaw)
{
    const char *expected = "11234567890*#ABCD";
    struct dtmf_dec *dec = NULL;
    struct aufilt_enc_st *st = setup(au, 8000, 1, AUFMT_S16LE);
    assert(!dtmf_dec_alloc(&dec, 8000, 1, detected, &expected));
    assert(tp_inband_send(au, "1") == TP_OK);
    assert(tp_inband_send(au, "1234567890*#abcd") == TP_OK);

    const size_t total = strlen(expected) * 1600;
    int16_t samples[240];
    struct auframe frame;
    auframe_init(&frame, AUFMT_S16LE, samples, RE_ARRAY_SIZE(samples), 8000, 1);
    for (size_t start = 0; start < total; start += frame.sampc) {
        for (size_t i = 0; i < frame.sampc; ++i)
            samples[i] = 42;
        assert(!tp_inband_filter.ench(st, &frame));
        for (size_t i = 0; i < frame.sampc; ++i) {
            if (start + i >= total)
                assert(samples[i] == 42);
            else if ((start + i) % 1600 >= 800)
                assert(samples[i] == 0);
            samples[i] = alaw ? g711_alaw2pcm(g711_pcm2alaw(samples[i]))
                              : g711_ulaw2pcm(g711_pcm2ulaw(samples[i]));
        }
        dtmf_dec_probe(dec, samples, frame.sampc);
    }
    assert(!*expected);
    mem_deref(dec);
    mem_deref(st);
}

int main(void)
{
    /* Only the identity of each stream is used by the filter. */
    char ids[2];
    const struct audio *a = (const struct audio *)&ids[0];
    const struct audio *b = (const struct audio *)&ids[1];
    struct aufilt_enc_st *other = setup(b, 48000, 2, AUFMT_FLOAT);
    assert(tp_inband_send(b, "9") == TP_OK);
    test_g711(a, true);
    test_g711(a, false);
    assert(tp_inband_send(a, "1") == TP_ERR_MEDIA_FAILED);

    float stereo[960 * 2] = {0};
    struct auframe frame;
    auframe_init(&frame, AUFMT_FLOAT, stereo, RE_ARRAY_SIZE(stereo), 48000, 2);
    assert(tp_inband_send(b, "2X") == TP_ERR_INVALID_ARG);
    assert(tp_inband_send(b, "12345678901234567890123456789012") == TP_ERR_INVALID_ARG);
    for (int packet = 0; packet < 10; ++packet) {
        assert(!tp_inband_filter.ench(other, &frame));
        for (size_t i = 0; i < frame.sampc; i += 2)
            assert(stereo[i] == stereo[i + 1]);
        if (packet < 5)
            assert(stereo[2] != 0);
        else
            assert(stereo[2] == 0);
    }
    stereo[2] = 0.5f;
    assert(!tp_inband_filter.ench(other, &frame));
    assert(stereo[2] == 0.5f);
    mem_deref(other);
    return 0;
}
