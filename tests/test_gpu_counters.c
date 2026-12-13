/* test_gpu_counters.c - GPU counter instance names: what parses, and what must not. */
#include <string.h>

#include "core/gpu_counters.h"
#include "support/check.h"

static void test_valid(void)
{
    gpu_instance g;

    CHECK(gpu_parse_instance("pid_12345_luid_0x00000000_0x0000F0A1_phys_0_eng_3_engtype_VideoDecode", &g));
    CHECK(g.kind == GPU_INST_ENGINE && g.pid == 12345 && g.luid_high == 0 && g.luid_low == 0xF0A1u);
    CHECK(g.phys == 0 && g.eng == 3 && strcmp(g.engtype, "VideoDecode") == 0 && !g.engtype_cut);

    CHECK(gpu_parse_instance("pid_4_luid_0x00000001_0x0001234a_phys_1", &g)); /* lower-case hex */
    CHECK(g.kind == GPU_INST_PROCESS && g.pid == 4 && g.luid_high == 1 && g.luid_low == 0x1234Au && g.phys == 1);

    CHECK(gpu_parse_instance("luid_0x00000000_0x0000F0A1_phys_0", &g));
    CHECK(g.kind == GPU_INST_ADAPTER && g.pid == 0 && g.luid_low == 0xF0A1u);

    CHECK(gpu_parse_instance("pid_4294967295_luid_0xFFFFFFFF_0xFFFFFFFF_phys_0_eng_0_engtype_3D", &g));
    CHECK(g.pid == UINT32_MAX && g.luid_high == UINT32_MAX && strcmp(g.engtype, "3D") == 0);

    /* the engine type is whatever follows, spaces and all, cut at 32 bytes */
    CHECK(gpu_parse_instance("pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_Video Codec_0", &g));
    CHECK(strcmp(g.engtype, "Video Codec_0") == 0);
    CHECK(gpu_parse_instance("pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", &g));
    CHECK(g.engtype_cut && strlen(g.engtype) == 32 && strncmp(g.engtype, "ABCDEFGHIJ", 10) == 0);
    CHECK(gpu_parse_instance("pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_", &g)); /* empty: kept, said by the caller */
    CHECK(g.engtype[0] == '\0' && !g.engtype_cut);
}

static void test_refused(void)
{
    static const char *const bad[] = {
        "", "_Total", "pid_", "pid_x_luid_0x0_0x1_phys_0",
        "pid_4294967296_luid_0x0_0x1_phys_0",            /* pid over 32 bits */
        "pid_1_luid_0x123456789_0x1_phys_0",             /* 9 hex digits */
        "pid_1_luid_0x_0x1_phys_0",                      /* no hex digits */
        "pid_1_luid_00000000_0x1_phys_0",                /* no 0x */
        "pid_1_luid_0x0_0x1_phys_",                      /* no phys number */
        "pid_1_luid_0x0_0x1_phys_0_",                    /* trailing text */
        "pid_1_luid_0x0_0x1_phys_0_eng_",                /* engine cut short */
        "pid_1_luid_0x0_0x1_phys_0_eng_2",
        "pid_1_luid_0x0_0x1_phys_0_eng_2_type_3D",
        "luid_0x0_0x1_phys_0_eng_0_engtype_3D",          /* an engine needs a pid */
        "luid_0x0_0x1",
        " pid_1_luid_0x0_0x1_phys_0",                    /* leading space */
        "PID_1_luid_0x0_0x1_phys_0",                     /* case matters in the fixed parts */
    };
    size_t i;
    gpu_instance g;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        g.pid = 77;
        if (gpu_parse_instance(bad[i], &g)) {
            (void)fprintf(stderr, "parsed but should not: \"%s\"\n", bad[i]);
            CHECK(0);
        }
        CHECK(g.pid == 0); /* zeroed on failure */
    }
    CHECK(!gpu_parse_instance(NULL, &g));
}

int main(void)
{
    test_valid();
    test_refused();
    return CHECK_DONE();
}
