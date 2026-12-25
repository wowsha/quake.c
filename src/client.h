/* Reads the server's (or a demo's) message stream and keeps everything needed
 * to draw and hear it. */
#ifndef CLIENT_H
#define CLIENT_H

#include "model.h"
#include "protocol.h"

#define SIGNON_DONE 4
#define MAX_CL_ENTITIES 2048
#define MAX_STATICS 512
#define MAX_BEAMS 24
#define MAX_VISIBLE 2560
#define MAX_DLIGHTS 32
#define MAX_PARTICLES 8192
#define CL_STYLES 64

typedef struct {
    entity_state_t baseline;
    model_t *model;
    int frame, skin, effects;
    float origin[3], angles[3];
    float new_origin[3], old_origin[3], new_angles[3], old_angles[3];
    float updated;      /* server time of the last update naming this entity */
    bool snap;          /* jump to the new position rather than blending */
    float phase;        /* keeps identical animated models out of step */
    /* smoothing between the ten-a-second steps of animation and monster movement */
    const model_t *pose_model;
    int pose_from, pose_to;
    float pose_start;
    bool stepping;
    float step_from[3], step_to[3], turn_from[3], step_start;
    int num_leafs, leafs[16];   /* static decoration only */
} entity_t;

typedef struct {
    int key;
    float origin[3], radius, die, decay, minlight;
} dlight_t;

typedef struct {
    float origin[3], velocity[3];
    float die, ramp;
    uint8_t color, kind;
} particle_t;

typedef struct { int ent; model_t *model; float until, from[3], to[3]; } beam_t;

typedef struct {
    int signon;
    double time, oldtime;
    float newtime, prevtime;

    float viewangles[3];
    float demo_angles[2][3];
    float velocity[3], new_velocity[3], old_velocity[3], punch[3];
    float viewheight, idealpitch;
    bool onground;
    int stats[STAT_COUNT];
    int items;
    float item_time[32];
    float pain_until;

    int intermission;       /* 1 tally, 2 story text, 3 cutscene */
    float completed_at;
    char levelname[128];
    bool paused;
    int viewentity;

    bsp_t *world;
    model_t *models[MAX_PRECACHE];  int num_models;
    char sounds[MAX_PRECACHE][64];  int num_sounds;
    int protocol;
    entity_t entities[MAX_CL_ENTITIES];     int num_entities;
    entity_t statics[MAX_STATICS];          int num_statics;
    entity_t temps[512];                    int num_temps;  /* lightning segments */
    entity_t *visible[MAX_VISIBLE];         int num_visible;
    entity_t gun;

    char style_pattern[CL_STYLES][64];
    float style_values[256];    /* 256 is neutral; unused styles stay 0 */
    dlight_t lights[MAX_DLIGHTS];
    particle_t particles[MAX_PARTICLES];    int num_particles;
    int tracer_phase;
    beam_t beams[MAX_BEAMS];
} client_t;

extern client_t cl;

void cl_reset(void);
static inline bool cl_playing(void) { return cl.signon == SIGNON_DONE && cl.world; }
void cl_parse(msg_t *m);
void cl_relink(bool live, bool demo);
void cl_animate_lights(void);
void cl_update_effects(float time, float dt, float gravity);

/* cl_view.c: the camera, the held weapon and full-screen colour shifts */
typedef struct {
    float origin[3], angles[3];
} view_t;
extern view_t view;

void view_init(void);
void view_reset(void);
void view_hurt(int armor, int blood, const float *from);
void view_bonus(void);
void view_start_recentre(void);
void view_hold_pitch(void);
void view_recentre(float dt, bool walking);
void view_place(void);
void view_fade(float dt);
/* This frame's colour for every (row, index) pair as 0xAARRGGBB, R_SHADE_ROWS * 256
 * of them, with damage tints and gamma applied. True if they changed. */
bool view_palette(const uint8_t *base, const uint8_t *colormap, uint32_t *out);
void view_palette_invalidate(void);

/* services the host provides */
void host_center_print(const char *text);
void host_level_started(void);
void host_server_closed(void);
bool host_skip_demo(int protocol);   /* false unless a demo is playing */

#endif
