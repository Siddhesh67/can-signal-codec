/* Sweep C: out-of-range behaviour of the physical layer, checked against
   this codec's own contract. cantools raises here, so there is no
   reference to compare with. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "can_signal.h"

static int failures;
static long checks;

#define CHECK(cond) do {                                             \
    checks++;                                                        \
    if (!(cond)) {                                                   \
        if (failures < 20)                                           \
            printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        failures++;                                                  \
    }                                                                \
} while (0)

static uint64_t top_bits(const can_signal_t *s)   /* largest field value */
{
    uint8_t n = s->is_signed ? (uint8_t)(s->length - 1u) : s->length;
    return n == 0u ? 0u : UINT64_MAX >> (64u - n);
}

static uint64_t low_bits(const can_signal_t *s)   /* smallest field value */
{
    return s->is_signed ? 1ull << (s->length - 1u) : 0u;
}

/* Encode over a patterned payload. Check status, stored bits, and that
   every bit outside the signal survived. */
static void expect(const can_signal_t *s, double phys, uint32_t status,
                   uint64_t bits)
{
    uint8_t p[8], q[8];
    uint64_t got = 0, old = 0;
    memset(p, 0xA5, sizeof p);
    memcpy(q, p, sizeof q);
    CHECK(can_sig_unpack_bits(p, s, &old) == CAN_SIG_OK);
    CHECK(can_sig_encode(p, s, phys) == status);
    CHECK(can_sig_unpack_bits(p, s, &got) == CAN_SIG_OK);
    CHECK(got == bits);
    CHECK(can_sig_pack_bits(p, s, old) == CAN_SIG_OK);
    CHECK(memcmp(p, q, sizeof p) == 0);
}

/* An error must leave the payload completely alone. */
static void expect_error(const can_signal_t *s, double phys, uint32_t status)
{
    uint8_t p[8], q[8];
    memset(p, 0xA5, sizeof p);
    memcpy(q, p, sizeof q);
    CHECK(can_sig_encode(p, s, phys) == status);
    CHECK(memcmp(p, q, sizeof p) == 0);
}

/* Every valid descriptor: far outside the field on both sides, plus
   non-finite input. */
static void test_field_clamp_all_layouts(void)
{
    int n = 0;
    for (unsigned i = 0; i < 64u * 64u * 4u; i++) {
        can_signal_t s = {
            .start_bit  = (uint16_t)(i % 64u),
            .length     = (uint8_t)(i / 64u % 64u + 1u),
            .byte_order = (i / 4096u) & 1u ? CAN_BYTE_ORDER_BIG
                                           : CAN_BYTE_ORDER_LITTLE,
            .is_signed  = ((i / 8192u) & 1u) != 0u,
            .factor     = 0.5
        };
        if (!can_sig_valid(&s)) continue;
        n++;
        expect(&s,  1e30,  CAN_SIG_CLAMPED_FIELD, top_bits(&s));
        expect(&s, -1e30,  CAN_SIG_CLAMPED_FIELD, low_bits(&s));
        expect(&s,  1e308, CAN_SIG_CLAMPED_FIELD, top_bits(&s));
        expect_error(&s, (double)NAN,       CAN_SIG_ERR_NOTFINITE);
        expect_error(&s, (double)INFINITY,  CAN_SIG_ERR_NOTFINITE);
        expect_error(&s, -(double)INFINITY, CAN_SIG_ERR_NOTFINITE);
    }
    CHECK(n == 8320);
}

static void test_field_edges(void)
{
    can_signal_t s = { .start_bit = 23, .length = 12, .is_signed = true,
                       .factor = 1.0 };
    expect(&s,  2047.0, CAN_SIG_OK,            0x7FF);
    expect(&s,  2048.0, CAN_SIG_CLAMPED_FIELD, 0x7FF);
    expect(&s, -2048.0, CAN_SIG_OK,            0x800);
    expect(&s, -2049.0, CAN_SIG_CLAMPED_FIELD, 0x800);
    s.factor = -1.0;                       /* negative scale flips the ends */
    expect(&s,  1e6, CAN_SIG_CLAMPED_FIELD, 0x800);
    expect(&s, -1e6, CAN_SIG_CLAMPED_FIELD, 0x7FF);
}

static void test_declared_limits(void)
{
    can_signal_t s = { .start_bit = 23, .length = 12, .is_signed = true,
                       .factor = 0.1, .offset = -40.0,
                       .min = -40.0, .max = 100.0 };
    expect(&s,  100.0, CAN_SIG_OK,            1400);
    expect(&s,  150.0, CAN_SIG_CLAMPED_LIMIT, 1400);
    expect(&s,  -40.0, CAN_SIG_OK,            0);
    expect(&s, -100.0, CAN_SIG_CLAMPED_LIMIT, 0);
    s.min = -1000.0; s.max = 1000.0;       /* limits wider than the field */
    expect(&s, 5000.0, CAN_SIG_CLAMPED_LIMIT | CAN_SIG_CLAMPED_FIELD, 0x7FF);
    s.min = 0.0; s.max = 0.0;              /* 0|0 means no limits */
    expect(&s, 150.0, CAN_SIG_OK, 1900);
}

/* The top half of an unsigned 64-bit field is in range, not an overflow. */
static void test_unsigned_64_upper_half(void)
{
    can_signal_t s = { .length = 64, .factor = 1.0 };
    uint8_t p[8];
    double back = 0.0;
    expect(&s, 9223372036854775808.0,  CAN_SIG_OK, 1ull << 63);
    expect(&s, 13835058055282163712.0, CAN_SIG_OK, 3ull << 62);
    expect(&s, 18446744073709551616.0, CAN_SIG_CLAMPED_FIELD, UINT64_MAX);
    CHECK(can_sig_pack_bits(p, &s, 3ull << 62) == CAN_SIG_OK);
    CHECK(can_sig_decode(p, &s, &back) == CAN_SIG_OK);
    CHECK(back == 13835058055282163712.0);
}

static void test_bad_scale(void)
{
    can_signal_t s = { .length = 8, .factor = 0.0 };
    expect_error(&s, 1.0, CAN_SIG_ERR_ARG);
    s.factor = (double)INFINITY;
    expect_error(&s, 1.0, CAN_SIG_ERR_ARG);
    s.factor = (double)NAN;
    expect_error(&s, 1.0, CAN_SIG_ERR_ARG);
}

int main(void)
{
    test_field_clamp_all_layouts();
    test_field_edges();
    test_declared_limits();
    test_unsigned_64_upper_half();
    test_bad_scale();
    printf("%s: %ld checks, %d failure(s)\n", __FILE__, checks, failures);
    return failures ? 1 : 0;
}
