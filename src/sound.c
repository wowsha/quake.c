/* A software mixer. Panning follows the listener's right vector and volume falls
 * off linearly with distance. The platform layer pulls the mixed stream. */
#include "quake.h"

#define RANGE 1000.0f       /* sounds with attenuation 1 fade out at this distance */
#define CHANNELS 8
#define MAX_STATIC 256
#define AMBIENT_LEVEL 0.3f
#define AMBIENT_FADE 100.0f

typedef struct sample_s {
    char name[64];
    int16_t *data;          /* mono */
    int length, rate, loop_start;   /* loop_start -1: one-shot */
    struct sample_s *next;
} sample_t;

typedef struct {
    sample_t *sample;
    double pos;
    float left, right;      /* current gain 0..1 */
    int ent, channel;
    float origin[3], volume, falloff;
} voice_t;

typedef struct { sample_t *sample; float origin[3], volume, falloff; } static_t;

static sample_t *samples;
static voice_t voices[CHANNELS];
static voice_t static_voices[64];
static static_t statics[MAX_STATIC];
static int num_static_voices, num_statics;
static voice_t ambient[2];
static float ambient_level[2];
static float ear[3], ear_right[3] = { 0, -1, 0 };
static int view_entity = 1;
static int out_rate;    /* 0 while there is no audio device */

/* Mono PCM reader. A cue point marks a looping sound; an optional labelled-text
 * chunk tagged "mark" gives the loop length, otherwise it runs to the end. */
static bool decode_wav(sample_t *s, const uint8_t *d, int size)
{
    int pos = 12, bits = 8, channels = 1, loop_start = -1, loop_length = -1, body_size = 0, step, count, i;
    const uint8_t *body = NULL;
    s->rate = 11025;
    if (size < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return false;
    while (pos <= size - 8) {
        const uint8_t *id = d + pos;
        uint32_t len = get_u32(d + pos + 4);
        int start = pos + 8;
        int usable = len < (uint32_t)(size - start) ? (int)len : size - start;
        if (!memcmp(id, "fmt ", 4) && usable >= 16) {
            if (get_u16(d + start) != 1) return false;
            channels = get_u16(d + start + 2);
            s->rate = get_i32(d + start + 4);
            bits = get_u16(d + start + 14);
        } else if (!memcmp(id, "cue ", 4) && usable >= 28) {
            loop_start = get_i32(d + start + 24);
        } else if (!memcmp(id, "LIST", 4) && usable >= 24 && loop_start >= 0) {
            if (!memcmp(d + start + 20, "mark", 4)) loop_length = get_i32(d + start + 16);
        } else if (!memcmp(id, "data", 4)) {
            body = d + start;
            body_size = usable;
        }
        if (len > (uint32_t)(size - start)) break;
        pos = start + (int)len + (int)(len & 1);
    }
    if (!body || (bits != 8 && bits != 16) || channels < 1 || channels > 2 || s->rate < 1000 || s->rate > 192000)
        return false;
    step = bits / 8 * channels;
    count = body_size / step;
    if (loop_start >= 0 && loop_length > 0 && loop_start < count && loop_length < count - loop_start)
        count = loop_start + loop_length;
    if (count < 1) return false;
    s->data = xmalloc((size_t)count * sizeof(int16_t));
    for (i = 0; i < count; i++)
        s->data[i] = (int16_t)(bits == 8 ? (body[i * step] - 128) * 256 : get_i16(body + i * step));
    s->length = count;
    s->loop_start = loop_start >= 0 && loop_start < count ? loop_start : -1;
    return true;
}

static sample_t *find_sample(const char *name)
{
    sample_t *s;
    char path[128];
    uint8_t *data;
    int size;
    if (!name || !*name) return NULL;
    for (s = samples; s; s = s->next)
        if (!strcmp(s->name, name)) return s->data ? s : NULL;
    s = xcalloc(1, sizeof(*s));
    q_strlcpy(s->name, name, sizeof(s->name));
    s->next = samples;
    samples = s;
    snprintf(path, sizeof(path), "sound/%s", name);
    data = fs_load(path, &size);
    if (data) decode_wav(s, data, size);
    free(data);
    return s->data ? s : NULL;
}

void snd_init(int rate)
{
    out_rate = rate;
    cvar_get("volume", "0.7", true);
}

void snd_shutdown(void)
{
    snd_stop_all();
    while (samples) {
        sample_t *next = samples->next;
        free(samples->data);
        free(samples);
        samples = next;
    }
    out_rate = 0;
}

void snd_stop_all(void)
{
    memset(voices, 0, sizeof(voices));
    memset(static_voices, 0, sizeof(static_voices));
    memset(ambient, 0, sizeof(ambient));
    ambient_level[0] = ambient_level[1] = 0;
    num_statics = num_static_voices = 0;
}

static float pan_gain(float volume, float near_, float pan)
{
    return clampf(volume * near_ * pan, 0, 1);
}

static void gains(const float *origin, float volume, float falloff, float *left, float *right)
{
    float dir[3], near_, side;
    sub3(dir, origin, ear);
    near_ = 1 - norm3(dir) * falloff;
    side = dot3(ear_right, dir);
    *left = pan_gain(volume, near_, 1 - side);
    *right = pan_gain(volume, near_, 1 + side);
}

/* A new sound replaces the one on the same entity and channel (channel 0 never
 * does), and monsters never cut off the player's own sounds. */
static voice_t *pick_channel(int ent, int channel)
{
    voice_t *best = NULL;
    double best_left = 0;
    int i;
    if (channel != 0)
        for (i = 0; i < CHANNELS; i++)
            if (voices[i].sample && voices[i].ent == ent && (voices[i].channel == channel || channel == -1))
                return &voices[i];
    for (i = 0; i < CHANNELS; i++)
        if (!voices[i].sample) return &voices[i];
    for (i = 0; i < CHANNELS; i++) {
        double left = (voices[i].sample->length - voices[i].pos) / voices[i].sample->rate;
        if (voices[i].ent == view_entity && ent != view_entity) continue;
        if (!best || left < best_left) {
            best = &voices[i];
            best_left = left;
        }
    }
    return best;
}

void snd_start(int ent, int channel, const char *name, const float *origin, float volume, float attenuation)
{
    sample_t *s;
    voice_t *v;
    float left, right, falloff = attenuation / RANGE;
    if (!out_rate || !(s = find_sample(name))) return;
    if (ent == view_entity) left = right = clampf(volume, 0, 1);
    else gains(origin, volume, falloff, &left, &right);
    v = pick_channel(ent, channel);
    if (!v) return;
    v->sample = NULL;
    if (left <= 0 && right <= 0) return;    /* too far to hear */
    v->pos = 0;
    v->left = left;
    v->right = right;
    v->ent = ent;
    v->channel = channel;
    copy3(v->origin, origin);
    v->volume = volume;
    v->falloff = falloff;
    v->sample = s;
}

void snd_local(const char *name) { snd_start(view_entity, -1, name, ear, 1, 1); }

void snd_stop(int ent, int channel)
{
    int i;
    for (i = 0; i < CHANNELS; i++)
        if (voices[i].ent == ent && voices[i].channel == channel) voices[i].sample = NULL;
}

void snd_static(const char *name, const float *origin, float volume, float attenuation)
{
    static_t *s;
    sample_t *smp;
    int i;
    if (!out_rate || num_statics >= MAX_STATIC) return;
    smp = find_sample(name);
    if (!smp || smp->loop_start < 0) return;
    s = &statics[num_statics++];
    s->sample = smp;
    copy3(s->origin, origin);
    s->volume = volume / 255;
    s->falloff = attenuation / RANGE;
    for (i = 0; i < num_static_voices; i++)
        if (static_voices[i].sample == smp) return;
    if (num_static_voices < COUNTOF(static_voices)) {
        memset(&static_voices[num_static_voices], 0, sizeof(voice_t));
        static_voices[num_static_voices++].sample = smp;
    }
}

void snd_listener(const float *origin, const float *right, const uint8_t *levels, float dt, int entity)
{
    static const char *names[2] = { "ambience/water1.wav", "ambience/wind2.wav" };
    int i, k;
    if (!out_rate) return;
    view_entity = entity;
    copy3(ear, origin);
    if (right) copy3(ear_right, right);     /* none while no level is loaded */
    else set3(ear_right, 0, 0, 0);
    for (i = 0; i < CHANNELS; i++)
        if (voices[i].sample && voices[i].ent != view_entity)
            gains(voices[i].origin, voices[i].volume, voices[i].falloff, &voices[i].left, &voices[i].right);

    /* many torches share one hum: sum their loudness into a single voice per sound */
    for (k = 0; k < num_static_voices; k++) {
        float left = 0, rgt = 0, l, r;
        for (i = 0; i < num_statics; i++) {
            if (statics[i].sample != static_voices[k].sample) continue;
            gains(statics[i].origin, statics[i].volume, statics[i].falloff, &l, &r);
            left += l;
            rgt += r;
        }
        static_voices[k].left = left < 1 ? left : 1;
        static_voices[k].right = rgt < 1 ? rgt : 1;
    }

    for (i = 0; i < 2; i++) {
        float target = levels ? AMBIENT_LEVEL * levels[i] : 0, level = ambient_level[i], step = dt * AMBIENT_FADE;
        if (target < 8) target = 0;
        if (level < target) level = level + step < target ? level + step : target;
        else level = level - step > target ? level - step : target;
        ambient_level[i] = level;
        ambient[i].left = ambient[i].right = level / 255;
        if (!ambient[i].sample && level > 0) {
            ambient[i].sample = find_sample(names[i]);
            ambient[i].pos = 0;
        }
    }
}

static void mix_voice(voice_t *v, int32_t *acc, int frames, int volume)
{
    const sample_t *s = v->sample;
    double step, pos = v->pos;
    int l = (int)(v->left * volume), r = (int)(v->right * volume), i;
    if (!s) return;
    step = (double)s->rate / out_rate;
    for (i = 0; i < frames; i++) {
        int at = (int)pos, next, a, b, value;
        if (at >= s->length) {
            if (s->loop_start < 0) {
                v->sample = NULL;
                break;
            }
            pos = s->loop_start + fmod(pos - s->length, (double)(s->length - s->loop_start));
            at = (int)pos;
        }
        next = at + 1 < s->length ? at + 1 : s->loop_start >= 0 ? s->loop_start : at;
        a = s->data[at];
        b = s->data[next];
        value = a + (int)((b - a) * (pos - at));
        acc[i * 2] += (value * l) >> 8;
        acc[i * 2 + 1] += (value * r) >> 8;
        pos += step;
    }
    v->pos = pos;
}

void snd_mix(int16_t *out, int frames)
{
    int32_t acc[1024 * 2];
    int volume = (int)(clampf(cvar_value("volume"), 0, 1) * 256);
    while (frames > 0) {
        int n = frames < 1024 ? frames : 1024, i;
        memset(acc, 0, (size_t)n * 2 * sizeof(int32_t));
        if (out_rate) {
            for (i = 0; i < CHANNELS; i++) mix_voice(&voices[i], acc, n, volume);
            for (i = 0; i < num_static_voices; i++)
                if (static_voices[i].left > 0 || static_voices[i].right > 0)
                    mix_voice(&static_voices[i], acc, n, volume);
            for (i = 0; i < 2; i++) mix_voice(&ambient[i], acc, n, volume);
        }
        for (i = 0; i < n * 2; i++) out[i] = (int16_t)clampi(acc[i], -32768, 32767);
        out += n * 2;
        frames -= n;
    }
}
