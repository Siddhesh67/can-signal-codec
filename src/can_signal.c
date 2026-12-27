#include "can_signal.h"
#include <stddef.h>
#include <assert.h>
#include <fenv.h>
#include <math.h>

static uint64_t field_mask(uint8_t length)
{
    return (length >= 64u) ? UINT64_MAX : ((1ull << length) - 1ull);
}

bool can_sig_valid(const can_signal_t *s)
{
    if (s == NULL) return false;
    if (s->length < 1u || s->length > 64u) return false;
    if (s->start_bit > 63u) return false;

    if (s->byte_order == CAN_BYTE_ORDER_LITTLE) {
        return (uint32_t)s->start_bit + s->length <= 64u;
    } else {
        uint32_t sb = (uint32_t)(s->start_bit / 8u) * 8u
                    + (7u - (uint32_t)(s->start_bit % 8u));
        return sb + s->length <= 64u;
    }
}

uint16_t can_sig_bit_pos(const can_signal_t *s, uint8_t k)
{
    if (s->byte_order == CAN_BYTE_ORDER_LITTLE) {
        return (uint16_t)(s->start_bit + (s->length - 1u - k));
    } else {
        uint16_t sb  = (uint16_t)((s->start_bit / 8u) * 8u
                                  + (7u - s->start_bit % 8u));
        uint16_t idx = (uint16_t)(sb + k);
        return (uint16_t)((idx / 8u) * 8u + (7u - idx % 8u));
    }
}

uint32_t can_sig_pack_bits(uint8_t payload[8], const can_signal_t *s,
                           uint64_t bits)
{
    if (payload == NULL || !can_sig_valid(s)) return CAN_SIG_ERR_ARG;

    uint32_t status = CAN_SIG_OK;
    uint64_t m = field_mask(s->length);
    if (bits > m) { bits = m; status |= CAN_SIG_CLAMPED_FIELD; }

    for (uint8_t k = 0; k < s->length; k++) {
        uint8_t  b    = (uint8_t)(s->length - 1u - k);  /* index from LSB */
        uint16_t p    = can_sig_bit_pos(s, k);
        uint8_t  byte = (uint8_t)(p / 8u);
        unsigned msk  = 1u << (p % 8u);
        unsigned v    = (unsigned)((bits >> b) & 1ull);
        payload[byte] = (uint8_t)((payload[byte] & ~msk) | (v ? msk : 0u));
    }
    return status;
}

uint32_t can_sig_unpack_bits(const uint8_t payload[8], const can_signal_t *s,
                             uint64_t *bits)
{
    if (payload == NULL || bits == NULL || !can_sig_valid(s))
        return CAN_SIG_ERR_ARG;

    uint64_t v = 0ull;
    for (uint8_t k = 0; k < s->length; k++) {   /* k runs MSB -> LSB */
        uint16_t p = can_sig_bit_pos(s, k);
        uint64_t b = (uint64_t)(((unsigned)payload[p / 8u] >> (p % 8u)) & 1u);
        v = (v << 1) | b;
    }
    *bits = v;
    return CAN_SIG_OK;
}

uint32_t can_sig_pack_raw(uint8_t payload[8], const can_signal_t *s,
                          int64_t raw)
{
    if (payload == NULL || !can_sig_valid(s)) return CAN_SIG_ERR_ARG;

    uint32_t status = CAN_SIG_OK;
    int64_t  lo, hi;

    if (s->is_signed) {
        if (s->length >= 64u) {
            lo = INT64_MIN;
            hi = INT64_MAX;
        } else {
            hi = (int64_t)((1ull << (s->length - 1u)) - 1ull);
            lo = -hi - 1;
        }
    } else {
        lo = 0;
        hi = (s->length >= 64u) ? INT64_MAX
                                : (int64_t)((1ull << s->length) - 1ull);
    }

    if (raw < lo) { raw = lo; status |= CAN_SIG_CLAMPED_FIELD; }
    if (raw > hi) { raw = hi; status |= CAN_SIG_CLAMPED_FIELD; }

    status |= can_sig_pack_bits(payload, s,
                                (uint64_t)raw & field_mask(s->length));
    return status;
}

uint32_t can_sig_unpack_raw(const uint8_t payload[8], const can_signal_t *s,
                            int64_t *raw)
{
    if (raw == NULL) return CAN_SIG_ERR_ARG;

    uint64_t bits   = 0ull;
    uint32_t status = can_sig_unpack_bits(payload, s, &bits);
    if (status & CAN_SIG_ERR_ARG) return status;

    if (s->is_signed) {
        if (s->length < 64u) {
            uint64_t sign = 1ull << (s->length - 1u);
            if (bits & sign) bits |= ~field_mask(s->length);
        }
    } else if (bits > (uint64_t)INT64_MAX) {
        *raw = INT64_MAX;
        return status | CAN_SIG_CLAMPED_FIELD;
    }

    *raw = (int64_t)bits;
    return status;
}

/* ---- physical layer ---------------------------------------------- */

static bool limits_declared(const can_signal_t *s)
{
    return !(s->min == 0.0 && s->max == 0.0);
}

uint32_t can_sig_encode(uint8_t payload[8], const can_signal_t *s,
                        double phys)
{
    if (payload == NULL || !can_sig_valid(s)) return CAN_SIG_ERR_ARG;
    if (s->factor == 0.0 || !isfinite(s->factor) || !isfinite(s->offset))
        return CAN_SIG_ERR_ARG;
    if (!isfinite(phys))                      return CAN_SIG_ERR_NOTFINITE;

    assert(fegetround() == FE_TONEAREST);

    uint32_t status = CAN_SIG_OK;

    if (limits_declared(s)) {
        if (phys < s->min) { phys = s->min; status |= CAN_SIG_CLAMPED_LIMIT; }
        if (phys > s->max) { phys = s->max; status |= CAN_SIG_CLAMPED_LIMIT; }
    }

    /* d may overflow to +/-infinity here. That is an out-of-range value,
       not an error, and the comparisons below saturate it. It cannot be
       NaN, because phys, offset and factor are finite. */
    double d = (phys - s->offset) / s->factor;
    d = nearbyint(d);

    if (!s->is_signed) {
        uint64_t bits;
        if (d < 0.0) {
            bits = 0u;          status |= CAN_SIG_CLAMPED_FIELD;
        } else if (d >= 18446744073709551616.0) {      /* 2^64 */
            bits = UINT64_MAX;  status |= CAN_SIG_CLAMPED_FIELD;
        } else {
            bits = (uint64_t)d;
        }
        return status | can_sig_pack_bits(payload, s, bits);
    }

    int64_t raw;
    if (d >= 9223372036854775808.0) {                  /* 2^63 */
        raw = INT64_MAX;  status |= CAN_SIG_CLAMPED_FIELD;
    } else if (d < -9223372036854775808.0) {
        raw = INT64_MIN;  status |= CAN_SIG_CLAMPED_FIELD;
    } else {
        raw = (int64_t)d;
    }
    return status | can_sig_pack_raw(payload, s, raw);
}

/* Exact integer decode path.

   Measured against cantools 46.0.0 (tools/diag_b.py): when a signal's
   scale and offset are both integral, cantools evaluates
   raw*scale + offset in exact arbitrary-precision integer arithmetic
   and rounds once on conversion to float. Double arithmetic rounds
   twice and differs by one ULP once the intermediate exceeds 2^53.
   One rounding is strictly more accurate, so the codec does the same.

   If the exact product or sum overflows int64_t the codec falls back
   to double arithmetic and may differ from cantools by one ULP. That
   needs a raw value and scale whose product exceeds about 9.2e18. */

static bool mul_overflows(int64_t a, int64_t b, int64_t *r)
{
    if (a == 0 || b == 0) { *r = 0; return false; }
    if (a > 0) {
        if (b > 0) { if (a > INT64_MAX / b) return true; }
        else       { if (b < INT64_MIN / a) return true; }
    } else {
        if (b > 0) { if (a < INT64_MIN / b) return true; }
        else       { if (a < INT64_MAX / b) return true; }
    }
    *r = a * b;
    return false;
}

static bool add_overflows(int64_t a, int64_t b, int64_t *r)
{
    if (b > 0 && a > INT64_MAX - b) return true;
    if (b < 0 && a < INT64_MIN - b) return true;
    *r = a + b;
    return false;
}

static bool integral_value(double x, int64_t *out)
{
    if (!isfinite(x)) return false;
    if (x < -9223372036854775808.0 || x >= 9223372036854775808.0) return false;
    if (trunc(x) != x) return false;
    *out = (int64_t)x;
    return true;
}

static double raw_to_phys(int64_t raw, const can_signal_t *s)
{
    int64_t fi, oi, prod, sum;

    if (integral_value(s->factor, &fi) && integral_value(s->offset, &oi)
        && !mul_overflows(raw, fi, &prod)
        && !add_overflows(prod, oi, &sum)) {
        return (double)sum;          /* one rounding */
    }
    return (double)raw * s->factor + s->offset;   /* two roundings */
}

uint32_t can_sig_decode(const uint8_t payload[8], const can_signal_t *s,
                        double *phys)
{
    if (phys == NULL) return CAN_SIG_ERR_ARG;

    uint64_t bits   = 0u;
    uint32_t status = can_sig_unpack_bits(payload, s, &bits);
    if (status != CAN_SIG_OK) return status;

    /* Upper half of an unsigned 64-bit field does not fit int64_t. */
    if (!s->is_signed && bits > (uint64_t)INT64_MAX) {
        *phys = (double)bits * s->factor + s->offset;
        return CAN_SIG_OK;
    }

    int64_t raw = 0;
    status = can_sig_unpack_raw(payload, s, &raw);
    *phys  = raw_to_phys(raw, s);
    return status;
}
