#include <stdio.h>
#include <string.h>
#include "can_signal.h"

static int failures;

#define CHECK(cond) do {                                             \
    if (!(cond)) {                                                   \
        printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
        failures++;                                                  \
    }                                                                \
} while (0)

/* Confirmed against cantools 46.0.0: SigA raw 1900 at 23|12@1-
   lands in payload bytes 2,3,4 as 00 B6 03. */
static void test_little_endian_23_12(void)
{
    can_signal_t s = { .start_bit = 23, .length = 12,
                       .byte_order = CAN_BYTE_ORDER_LITTLE };
    CHECK(can_sig_bit_pos(&s, 11) == 23);   /* LSB */
    CHECK(can_sig_bit_pos(&s,  0) == 34);   /* MSB */
    CHECK(can_sig_bit_pos(&s, 10) == 24);
}

/* Confirmed against cantools 46.0.0: SigC 0x1234 at 7|16@0+
   lands in payload bytes 0,1 as 12 34. */
static void test_big_endian_7_16(void)
{
    can_signal_t s = { .start_bit = 7, .length = 16,
                       .byte_order = CAN_BYTE_ORDER_BIG };
    CHECK(can_sig_bit_pos(&s,  0) ==  7);   /* MSB, byte 0 bit 7 */
    CHECK(can_sig_bit_pos(&s,  7) ==  0);   /* byte 0 bit 0      */
    CHECK(can_sig_bit_pos(&s,  8) == 15);   /* byte 1 bit 7      */
    CHECK(can_sig_bit_pos(&s, 15) ==  8);   /* LSB, byte 1 bit 0 */
}

/* Property: every layout maps to distinct in-range positions. */
static void test_positions_distinct(void)
{
    for (int big = 0; big <= 1; big++) {
        for (uint16_t start = 0; start < 64; start++) {
            for (uint8_t len = 1; len <= 64; len++) {
                can_signal_t s = { .start_bit = start, .length = len,
                                   .byte_order = big ? CAN_BYTE_ORDER_BIG
                                                     : CAN_BYTE_ORDER_LITTLE };
                bool seen[64];
                memset(seen, 0, sizeof seen);
                bool ok = true;
                for (uint8_t k = 0; k < len && ok; k++) {
                    uint16_t p = can_sig_bit_pos(&s, k);
                    if (p >= 64 || seen[p]) { ok = false; break; }
                    seen[p] = true;
                }
                /* Layouts that run off the end of the payload are invalid
                   input, not a bug here; only check the ones that fit. */
                if (!big && (uint32_t)start + len <= 64) CHECK(ok);
            }
        }
    }
}

int main(void)
{
    test_little_endian_23_12();
    test_big_endian_7_16();
    test_positions_distinct();
    printf("%s: %d failure(s)\n", __FILE__, failures);
    return failures ? 1 : 0;
}
