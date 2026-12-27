#include "can_sched.h"

/* Elapsed time by unsigned subtraction is correct across a counter wrap.
   Comparing timestamps directly is not. */

void can_tx_init(can_tx_slot_t *t, uint32_t period_ms, uint32_t offset_ms,
                 uint32_t now)
{
    t->period_ms = (period_ms == 0u) ? 1u : period_ms;
    t->next_due  = now + offset_ms;
}

bool can_tx_due(can_tx_slot_t *t, uint32_t now)
{
    uint32_t late = now - t->next_due;
    if (late >= 0x80000000u) return false;      /* due in the future */

    t->next_due += (late / t->period_ms + 1u) * t->period_ms;
    return true;
}

uint32_t can_rx_default_timeout(uint32_t period_ms)
{
    return 3u * period_ms;
}

void can_rx_init(can_rx_monitor_t *m, uint32_t timeout_ms, uint32_t now)
{
    m->timeout_ms = timeout_ms;
    m->since      = now;
    m->state      = CAN_RX_WAITING;
}

void can_rx_received(can_rx_monitor_t *m, uint32_t now)
{
    m->since = now;
    m->state = CAN_RX_FRESH;
}

can_rx_state_t can_rx_check(can_rx_monitor_t *m, uint32_t now)
{
    if (now - m->since >= m->timeout_ms) m->state = CAN_RX_STALE;
    return m->state;
}
