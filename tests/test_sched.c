/* Scheduler and timeout monitor, with time injected by the test. */
#include <stdio.h>
#include "can_sched.h"

static int failures;

#define CHECK(cond) do {                                         \
    if (!(cond)) {                                               \
        printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        failures++;                                              \
    }                                                            \
} while (0)

/* Each scenario runs from an ordinary start time and from just before
   the 32-bit counter wraps. */
static const uint32_t starts[] = { 0u, 1000u, UINT32_MAX - 250u };
#define N_STARTS (sizeof starts / sizeof starts[0])

static void test_tx_exact_cycle(uint32_t t0)
{
    can_tx_slot_t t;
    int sent = 0;
    can_tx_init(&t, 100u, 30u, t0);
    for (uint32_t i = 0; i < 1000u; i++) {
        bool due = can_tx_due(&t, t0 + i);
        CHECK(due == (i % 100u == 30u));
        sent += due ? 1 : 0;
    }
    CHECK(sent == 10);
}

/* Polling every 7 ms makes each send a little late. The error must not
   build up: 10 s at 100 ms is still 100 sends. */
static void test_tx_no_drift(uint32_t t0)
{
    can_tx_slot_t t;
    int sent = 0;
    can_tx_init(&t, 100u, 0u, t0);
    for (uint32_t i = 0; i < 10000u; i += 7u)
        sent += can_tx_due(&t, t0 + i) ? 1 : 0;
    CHECK(sent == 100);
}

static void test_tx_no_burst_after_stall(uint32_t t0)
{
    can_tx_slot_t t;
    can_tx_init(&t, 100u, 0u, t0);
    CHECK(can_tx_due(&t, t0));
    CHECK(can_tx_due(&t, t0 + 550u));     /* held up for 5 cycles */
    CHECK(!can_tx_due(&t, t0 + 550u));    /* one send, not five   */
    CHECK(!can_tx_due(&t, t0 + 599u));
    CHECK(can_tx_due(&t, t0 + 600u));     /* back on the grid     */
}

static void test_rx_timeout_edge(uint32_t t0)
{
    can_rx_monitor_t m;
    can_rx_init(&m, can_rx_default_timeout(100u), t0);
    CHECK(can_rx_check(&m, t0) == CAN_RX_WAITING);
    CHECK(can_rx_check(&m, t0 + 299u) == CAN_RX_WAITING);
    can_rx_received(&m, t0 + 299u);
    CHECK(can_rx_check(&m, t0 + 299u) == CAN_RX_FRESH);
    CHECK(can_rx_check(&m, t0 + 598u) == CAN_RX_FRESH);   /* 299 ms */
    CHECK(can_rx_check(&m, t0 + 599u) == CAN_RX_STALE);   /* 300 ms */
    can_rx_received(&m, t0 + 700u);
    CHECK(can_rx_check(&m, t0 + 700u) == CAN_RX_FRESH);   /* recovers */
}

static void test_rx_never_received(uint32_t t0)
{
    can_rx_monitor_t m;
    can_rx_init(&m, 300u, t0);
    CHECK(can_rx_check(&m, t0 + 300u) == CAN_RX_STALE);
}

/* One lost frame leaves a 200 ms gap, two leave 300 ms. */
static void test_rx_tolerates_one_loss(uint32_t t0)
{
    can_rx_monitor_t m;
    can_rx_init(&m, can_rx_default_timeout(100u), t0);
    for (uint32_t i = 0; i <= 1000u; i++) {
        if (i % 100u == 0u && i != 500u) can_rx_received(&m, t0 + i);
        CHECK(can_rx_check(&m, t0 + i) == CAN_RX_FRESH);
    }
}

static void test_rx_stale_survives_wrap(uint32_t t0)
{
    can_rx_monitor_t m;
    can_rx_init(&m, 300u, t0);
    can_rx_received(&m, t0);
    CHECK(can_rx_check(&m, t0 + 300u) == CAN_RX_STALE);
    /* Exactly one full wrap later the elapsed time reads as zero. */
    CHECK(can_rx_check(&m, t0) == CAN_RX_STALE);
}

int main(void)
{
    for (unsigned i = 0; i < N_STARTS; i++) {
        test_tx_exact_cycle(starts[i]);
        test_tx_no_drift(starts[i]);
        test_tx_no_burst_after_stall(starts[i]);
        test_rx_timeout_edge(starts[i]);
        test_rx_never_received(starts[i]);
        test_rx_tolerates_one_loss(starts[i]);
        test_rx_stale_survives_wrap(starts[i]);
    }
    printf("%s: %d failure(s)\n", __FILE__, failures);
    return failures ? 1 : 0;
}
