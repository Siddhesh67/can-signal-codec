/* Sweep B harness: physical layer, differential against cantools.
   in : <start> <len> <big> <signed> <factor_hex> <offset_hex>
        <phys_hex> <cantools_payload_hex>
   out: <c_payload_hex> <c_decoded_hex> <enc_status> <dec_status>
   All doubles are the hex of their IEEE-754 bit pattern. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "can_signal.h"

static double d_from_hex(const char *h)
{
    uint64_t u = strtoull(h, NULL, 16);
    double   d;
    memcpy(&d, &u, sizeof d);
    return d;
}

static void d_to_hex(double d, char out[17])
{
    uint64_t u;
    memcpy(&u, &d, sizeof u);
    snprintf(out, 17, "%016llx", (unsigned long long)u);
}

static void hex_to_bytes(const char *h, uint8_t out[8])
{
    for (int i = 0; i < 8; i++) {
        const char buf[3] = { h[2*i], h[2*i+1], 0 };
        out[i] = (uint8_t)strtoul(buf, NULL, 16);
    }
}

int main(void)
{
    char line[512];
    while (fgets(line, sizeof line, stdin) != NULL) {
        unsigned start, length, big, sgn;
        char fac[32], off[32], ph[32], pay[32];

        if (sscanf(line, "%u %u %u %u %31s %31s %31s %31s",
                   &start, &length, &big, &sgn, fac, off, ph, pay) != 8)
            continue;

        can_signal_t s = {
            .start_bit  = (uint16_t)start,
            .length     = (uint8_t)length,
            .byte_order = big ? CAN_BYTE_ORDER_BIG : CAN_BYTE_ORDER_LITTLE,
            .is_signed  = (sgn != 0u),
            .factor     = d_from_hex(fac),
            .offset     = d_from_hex(off),
            .min        = 0.0,
            .max        = 0.0
        };

        uint8_t  mine[8] = {0};
        uint32_t st1 = can_sig_encode(mine, &s, d_from_hex(ph));

        uint8_t theirs[8];
        double  got = 0.0;
        hex_to_bytes(pay, theirs);
        uint32_t st2 = can_sig_decode(theirs, &s, &got);

        char gh[17];
        d_to_hex(got, gh);
        for (int i = 0; i < 8; i++) printf("%02x", (unsigned)mine[i]);
        printf(" %s %u %u\n", gh, (unsigned)st1, (unsigned)st2);
    }
    return 0;
}
