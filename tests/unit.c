/* Checks of the small building blocks. No game data needed. */
#include "host.h"

static int checks, failures;

#define CHECK(x) \
    do { \
        checks++; \
        if (!(x)) { \
            failures++; \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
        } \
    } while (0)

static bool near_to(float a, float b, float slack) { return fabsf(a - b) <= slack; }

static void strings(void)
{
    char s[8];
    q_strlcpy(s, "abcdefghijk", sizeof(s));
    CHECK(!strcmp(s, "abcdefg"));
    q_strlcpy(s, "abc", sizeof(s));
    q_strlcat(s, "defghijk", sizeof(s));
    CHECK(!strcmp(s, "abcdefg"));
    CHECK(q_strcasecmp("QuAkE", "quake") == 0);
    CHECK(q_strcasecmp("a", "b") < 0);
}

static void angles(void)
{
    float a[3] = { 0, 90, 0 }, f[3], r[3], u[3];
    angle_vectors(a, f, r, u);
    CHECK(near_to(f[0], 0, 1e-5f) && near_to(f[1], 1, 1e-5f));
    CHECK(near_to(r[0], 1, 1e-5f) && near_to(u[2], 1, 1e-5f));
    CHECK(near_to(angle_mod(370), 10, 0.01f));
    CHECK(near_to(angle_mod(-90), 270, 0.01f));
}

static void messages(void)
{
    msg_t m;
    memset(&m, 0, sizeof(m));
    msg_byte(&m, 200);
    msg_short(&m, -1234);
    msg_long(&m, 0x12345678);
    msg_float(&m, 1.5f);
    msg_string(&m, "hello");
    msg_coord(&m, 100.125f);
    msg_angle(&m, 90);
    CHECK(msg_read_u8(&m) == 200);
    CHECK(msg_read_i16(&m) == -1234);
    CHECK(msg_read_i32(&m) == 0x12345678);
    CHECK(msg_read_float(&m) == 1.5f);
    CHECK(!strcmp(msg_read_string(&m), "hello"));
    CHECK(msg_read_coord(&m) == 100.125f);
    CHECK(near_to(angle_mod(msg_read_angle(&m)), 90, 1.5f));
    msg_read_i32(&m);       /* reading past the end must be harmless */
    msg_read_string(&m);
    msg_free(&m);
}

static void variables(void)
{
    cvar_get("test_value", "2.5", false);
    CHECK(cvar_value("test_value") == 2.5f);
    cvar_set("test_value", "text");
    CHECK(!strcmp(cvar_string("test_value"), "text"));
    cvar_setf("test_value", 3);
    CHECK(cvar_value("test_value") == 3);
    CHECK(cvar_value("never_made") == 0);
}

static void versions(void)
{
    CHECK(update_compare_versions("v1.0.0", "1.0.0") == 0);
    CHECK(update_compare_versions("0.2.0", "0.10.0") < 0);
    CHECK(update_compare_versions("1.0.0", "0.9.9") > 0);
    CHECK(update_compare_versions("0.1.0-alpha", "0.1.0") < 0);
    CHECK(update_compare_versions("0.1.0-alpha", "0.1.0-beta") < 0);
    CHECK(update_compare_versions("v0.1.1-alpha", "v0.1.0") > 0);
}

int main(void)
{
    strings();
    angles();
    messages();
    variables();
    versions();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
