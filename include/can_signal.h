#ifndef CAN_SIGNAL_H
#define CAN_SIGNAL_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CAN_BYTE_ORDER_LITTLE = 0,   /* Intel    */
    CAN_BYTE_ORDER_BIG    = 1    /* Motorola */
} can_byte_order_t;

typedef struct {
    uint16_t         start_bit;
    uint8_t          length;     /* 1..64 */
    can_byte_order_t byte_order;
    bool             is_signed;
    double           factor;
    double           offset;
    double           min;        /* min == max == 0 means no limits */
    double           max;
} can_signal_t;

enum {
    CAN_SIG_OK            = 0u,
    CAN_SIG_CLAMPED_LIMIT = 1u << 0,
    CAN_SIG_CLAMPED_FIELD = 1u << 1,
    CAN_SIG_ERR_ARG       = 1u << 2,
    CAN_SIG_ERR_NOTFINITE = 1u << 3
};

/* True when the descriptor is well formed and the signal fits inside
   the 8-byte payload. */
bool can_sig_valid(const can_signal_t *s);

/* Payload bit position of the signal's k-th bit counting from the MSB.
   k == 0 is the MSB, k == length-1 is the LSB.
   Precondition: k < s->length. */
uint16_t can_sig_bit_pos(const can_signal_t *s, uint8_t k);

/* Bit-pattern layer. Lossless for all lengths 1..64 and both
   signednesses. 'bits' is the field value right-aligned in a uint64_t,
   with no sign interpretation. Bits of the payload outside the signal
   are left untouched. */
uint32_t can_sig_pack_bits(uint8_t payload[8], const can_signal_t *s,
                           uint64_t bits);
uint32_t can_sig_unpack_bits(const uint8_t payload[8], const can_signal_t *s,
                             uint64_t *bits);

/* Signed convenience layer on top of the above. For an unsigned 64-bit
   signal, values above INT64_MAX cannot be represented here: pack_raw
   clamps and unpack_raw saturates, both setting CAN_SIG_CLAMPED_FIELD.
   Use the bits layer for that case. */
uint32_t can_sig_pack_raw(uint8_t payload[8], const can_signal_t *s,
                          int64_t raw);
uint32_t can_sig_unpack_raw(const uint8_t payload[8], const can_signal_t *s,
                            int64_t *raw);


/* Physical layer. Owns rounding and saturation; everything below it is
   exact integer work. Rounding is round-half-to-even, matching cantools
   46.0.0 as measured in tools/probe. Arithmetic order is fixed as
   (phys - offset) / factor on encode and raw * factor + offset on
   decode, so results match cantools bit for bit. Build with
   -ffp-contract=off or the compiler may fuse the decode multiply-add
   and change the result. */
uint32_t can_sig_encode(uint8_t payload[8], const can_signal_t *s,
                        double phys);
uint32_t can_sig_decode(const uint8_t payload[8], const can_signal_t *s,
                        double *phys);

#endif /* CAN_SIGNAL_H */
