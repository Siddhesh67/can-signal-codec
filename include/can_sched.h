#ifndef CAN_SCHED_H
#define CAN_SCHED_H

#include <stdbool.h>
#include <stdint.h>

/* Periodic transmit and receive-timeout logic.
 *
 * Nothing here reads a clock. The caller passes the current time in
 * milliseconds, so tests control time and the same code runs on a host
 * or an MCU tick. The counter may wrap (every 49.7 days for a 32-bit
 * millisecond tick) as long as each object is polled at least once
 * every 24 days. Periods and timeouts must be below 2^31 ms. */

typedef struct {
    uint32_t period_ms;
    uint32_t next_due;
} can_tx_slot_t;

/* First transmission is due at now + offset_ms. Different offsets keep
   messages with related periods from all being sent at once. */
void can_tx_init(can_tx_slot_t *t, uint32_t period_ms, uint32_t offset_ms,
                 uint32_t now);

/* True when the message should be sent now. If the caller was held up
   for several periods it returns true once, not once per missed cycle,
   and later sends stay on the original time grid. */
bool can_tx_due(can_tx_slot_t *t, uint32_t now);

typedef enum {
    CAN_RX_WAITING = 0,   /* nothing received yet, still within timeout */
    CAN_RX_FRESH   = 1,
    CAN_RX_STALE   = 2    /* nothing received for timeout_ms            */
} can_rx_state_t;

typedef struct {
    uint32_t       timeout_ms;
    uint32_t       since;       /* time of last reception, or of init */
    can_rx_state_t state;
} can_rx_monitor_t;

/* Default timeout: three cycles, so one lost frame is not an alarm. */
uint32_t can_rx_default_timeout(uint32_t period_ms);

void           can_rx_init(can_rx_monitor_t *m, uint32_t timeout_ms,
                           uint32_t now);
void           can_rx_received(can_rx_monitor_t *m, uint32_t now);

/* Stale is latched: only can_rx_received() clears it. Without that, a
   dead message would look fresh again once the counter wrapped. */
can_rx_state_t can_rx_check(can_rx_monitor_t *m, uint32_t now);

#endif /* CAN_SCHED_H */
