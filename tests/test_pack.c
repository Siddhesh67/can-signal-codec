#include <stdio.h>
#include <string.h>
#include "can_signal.h"

static int failures;

#define CHECK(cond) do {                                         \
    if (!(cond)) {                                               \
        printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        failures++;                                              \
    }                                                            \
} while (0)

/* Vector from cantools 46.0.0: SigA raw 1900 at 23|12@1-
   gives payload 00 00 00 b6 03 00 00 00. */
static void test_vector_little(void)
{
    can_signal_t s = { .start_bit = 23, .length = 12,
                       .byte_order = CAN_BYTE_ORDER_LITTLE,
                       .is_signed = true };
    uint8_t p[8] = {0};
    const uint8_t want[8] = {0x00,0x00,0x00,0xb6,0x03,0x00,0x00,0x00};

    CHECK(can_sig_pack_raw(p, &s, 1900) == CAN_SIG_OK);
    CHECK(memcmp(p, want, 8) == 0);

    int64_t back = 0;
    CHECK(can_sig_unpack_raw(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == 1900);
}

/* Vector from cantools 46.0.0: SigC 0x1234 at 7|16@0+
   gives payload 12 34 00 00 00 00 00 00. */
static void test_vector_big(void)
{
    can_signal_t s = { .start_bit = 7, .length = 16,
                       .byte_order = CAN_BYTE_ORDER_BIG,
                       .is_signed = false };
    uint8_t p[8] = {0};
    const uint8_t want[8] = {0x12,0x34,0x00,0x00,0x00,0x00,0x00,0x00};

    CHECK(can_sig_pack_bits(p, &s, 0x1234u) == CAN_SIG_OK);
    CHECK(memcmp(p, want, 8) == 0);

    uint64_t back = 0;
    CHECK(can_sig_unpack_bits(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == 0x1234u);
}

/* Every valid layout must round-trip every test pattern exactly. */
static void test_roundtrip_all_layouts(void)
{
    for (int big = 0; big <= 1; big++) {
        for (uint16_t start = 0; start < 64; start++) {
            for (uint8_t len = 1; len <= 64; len++) {
                can_signal_t s = { .start_bit = start, .length = len,
                                   .byte_order = big ? CAN_BYTE_ORDER_BIG
                                                     : CAN_BYTE_ORDER_LITTLE };
                if (!can_sig_valid(&s)) continue;

                uint64_t m = (len >= 64) ? UINT64_MAX : ((1ull << len) - 1ull);
                const uint64_t pats[5] = { 0ull, m, m & 0xAAAAAAAAAAAAAAAAull,
                                           m & 0x5555555555555555ull, m >> 1 };
                for (int i = 0; i < 5; i++) {
                    uint8_t  p[8] = {0};
                    uint64_t back = 0;
                    CHECK(can_sig_pack_bits(p, &s, pats[i]) == CAN_SIG_OK);
                    CHECK(can_sig_unpack_bits(p, &s, &back) == CAN_SIG_OK);
                    CHECK(back == pats[i]);
                }
            }
        }
    }
}

/* Packing must never disturb bits outside the signal. */
static void test_no_collateral_damage(void)
{
    for (int big = 0; big <= 1; big++) {
        for (uint16_t start = 0; start < 64; start++) {
            for (uint8_t len = 1; len <= 64; len++) {
                can_signal_t s = { .start_bit = start, .length = len,
                                   .byte_order = big ? CAN_BYTE_ORDER_BIG
                                                     : CAN_BYTE_ORDER_LITTLE };
                if (!can_sig_valid(&s)) continue;

                uint8_t p[8];
                memset(p, 0xFF, sizeof p);
                can_sig_pack_bits(p, &s, 0ull);

                int cleared = 0;
                for (int i = 0; i < 8; i++)
                    for (int b = 0; b < 8; b++)
                        if (((p[i] >> b) & 1) == 0) cleared++;
                CHECK(cleared == (int)len);
            }
        }
    }
}

static void test_sign_extension(void)
{
    can_signal_t s = { .start_bit = 0, .length = 12,
                       .byte_order = CAN_BYTE_ORDER_LITTLE,
                       .is_signed = true };
    uint8_t p[8] = {0};
    int64_t back = 0;

    CHECK(can_sig_pack_raw(p, &s, -1) == CAN_SIG_OK);
    CHECK(can_sig_unpack_raw(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == -1);

    CHECK(can_sig_pack_raw(p, &s, -2048) == CAN_SIG_OK);
    CHECK(can_sig_unpack_raw(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == -2048);

    CHECK((can_sig_pack_raw(p, &s, -2049) & CAN_SIG_CLAMPED_FIELD) != 0);
    CHECK(can_sig_unpack_raw(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == -2048);

    CHECK((can_sig_pack_raw(p, &s, 2048) & CAN_SIG_CLAMPED_FIELD) != 0);
    CHECK(can_sig_unpack_raw(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == 2047);
}

static void test_unsigned_64(void)
{
    can_signal_t s = { .start_bit = 0, .length = 64,
                       .byte_order = CAN_BYTE_ORDER_LITTLE,
                       .is_signed = false };
    uint8_t  p[8] = {0};
    uint64_t back = 0;

    CHECK(can_sig_pack_bits(p, &s, UINT64_MAX) == CAN_SIG_OK);
    CHECK(can_sig_unpack_bits(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == UINT64_MAX);

    int64_t r = 0;
    CHECK((can_sig_unpack_raw(p, &s, &r) & CAN_SIG_CLAMPED_FIELD) != 0);
    CHECK(r == INT64_MAX);
}

static void test_rejects_bad_descriptors(void)
{
    uint8_t p[8] = {0};
    can_signal_t over = { .start_bit = 60, .length = 8,
                          .byte_order = CAN_BYTE_ORDER_LITTLE };
    can_signal_t zero = { .start_bit = 0, .length = 0,
                          .byte_order = CAN_BYTE_ORDER_LITTLE };

    CHECK(!can_sig_valid(&over));
    CHECK(!can_sig_valid(&zero));
    CHECK(can_sig_pack_bits(p, &over, 1ull) == CAN_SIG_ERR_ARG);
    CHECK(can_sig_pack_bits(p, &zero, 1ull) == CAN_SIG_ERR_ARG);
}

int main(void)
{
    test_vector_little();
    test_vector_big();
    test_roundtrip_all_layouts();
    test_no_collateral_damage();
    test_sign_extension();
    test_unsigned_64();
    test_rejects_bad_descriptors();
    printf("%s: %d failure(s)\n", __FILE__, failures);
    return failures ? 1 : 0;
}
