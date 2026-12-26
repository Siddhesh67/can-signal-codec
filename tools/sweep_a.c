/* Sweep A harness: reads cases on stdin, writes results on stdout.
   in : <start> <length> <big> <signed> <bits_hex> <cantools_payload_hex>
   out: <c_payload_hex> <c_decoded_bits_hex> <pack_status> <unpack_status> */
#include <stdio.h>
#include <stdlib.h>
#include "can_signal.h"

static void hex_to_bytes(const char *h, uint8_t out[8])
{
    for (int i = 0; i < 8; i++) {
        const char buf[3] = { h[2*i], h[2*i+1], 0 };
        out[i] = (uint8_t)strtoul(buf, NULL, 16);
    }
}

int main(void)
{
    char line[256];
    while (fgets(line, sizeof line, stdin) != NULL) {
        unsigned start, length, big, sgn;
        char bits_hex[32], pay_hex[32];

        if (sscanf(line, "%u %u %u %u %31s %31s",
                   &start, &length, &big, &sgn, bits_hex, pay_hex) != 6)
            continue;

        can_signal_t s = {
            .start_bit  = (uint16_t)start,
            .length     = (uint8_t)length,
            .byte_order = big ? CAN_BYTE_ORDER_BIG : CAN_BYTE_ORDER_LITTLE,
            .is_signed  = (sgn != 0u)
        };

        uint64_t bits = strtoull(bits_hex, NULL, 16);

        uint8_t  mine[8] = {0};
        uint32_t st1 = can_sig_pack_bits(mine, &s, bits);

        uint8_t  theirs[8];
        uint64_t got = 0ull;
        hex_to_bytes(pay_hex, theirs);
        uint32_t st2 = can_sig_unpack_bits(theirs, &s, &got);

        for (int i = 0; i < 8; i++) printf("%02x", (unsigned)mine[i]);
        printf(" %016llx %u %u\n", (unsigned long long)got,
               (unsigned)st1, (unsigned)st2);
    }
    return 0;
}
