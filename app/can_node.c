/* Sends and receives encoded signals over SocketCAN.
 *
 *   can_node tx <iface> <temp_C> <speed_kmh>
 *   can_node cycle <iface> <temp_C> <speed_kmh>   send periodically
 *   can_node rx <iface> [all|temp|speed]          also reports stale messages
 *
 * Works with any SocketCAN interface. On vcan the frames go through the
 * real kernel CAN stack, but there is no physical wire. */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <linux/can.h>
#include <linux/can/raw.h>

#include "can_sched.h"
#include "can_signal.h"

typedef struct {
    const char  *name;
    const char  *unit;
    canid_t      id;            /* includes CAN_EFF_FLAG when extended */
    uint32_t     period_ms;
    can_signal_t sig;
} message_t;

static const message_t messages[] = {
    { "temp", "degC", 0x100u, 500u,                      /* standard, 11-bit */
      { .start_bit = 23, .length = 12, .byte_order = CAN_BYTE_ORDER_LITTLE,
        .is_signed = true, .factor = 0.1, .offset = -40.0,
        .min = -40.0, .max = 100.0 } },
    { "speed", "km/h", 0x18FF50E5u | CAN_EFF_FLAG, 200u, /* extended, 29-bit */
      { .start_bit = 7, .length = 16, .byte_order = CAN_BYTE_ORDER_BIG,
        .is_signed = false, .factor = 0.01, .offset = 0.0,
        .min = 0.0, .max = 300.0 } }
};
#define N_MESSAGES (sizeof messages / sizeof messages[0])

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u
                      + (uint64_t)ts.tv_nsec / 1000000u);
}

static void print_id(canid_t id)
{
    if (id & CAN_EFF_FLAG) printf("%08X", (unsigned)(id & CAN_EFF_MASK));
    else                   printf("%03X", (unsigned)(id & CAN_SFF_MASK));
}

static int open_can(const char *iface, const struct can_filter *filters,
                    size_t n_filters)
{
    unsigned index = if_nametoindex(iface);
    if (index == 0u) { perror(iface); return -1; }

    int fd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (fd < 0) { perror("socket"); return -1; }

    /* Set before bind, so no unfiltered frame can slip in. Zero filters
       means receive nothing, which is what a transmit-only socket wants. */
    if (setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, filters,
                   (socklen_t)(n_filters * sizeof *filters)) < 0) {
        perror("setsockopt");
        close(fd);
        return -1;
    }

    struct sockaddr_can addr;
    memset(&addr, 0, sizeof addr);
    addr.can_family  = AF_CAN;
    addr.can_ifindex = (int)index;
    if (bind(fd, (const struct sockaddr *)&addr, sizeof addr) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }
    return fd;
}

static int send_message(int fd, const message_t *m, double phys)
{
    struct can_frame f;
    memset(&f, 0, sizeof f);
    f.can_id  = m->id;
    f.can_dlc = 8;

    uint32_t st = can_sig_encode(f.data, &m->sig, phys);
    if (st & (CAN_SIG_ERR_ARG | CAN_SIG_ERR_NOTFINITE)) {
        fprintf(stderr, "%s: cannot encode %g\n", m->name, phys);
        return 1;
    }
    if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) {
        perror("write");
        return 1;
    }
    printf("tx ");
    print_id(m->id);
    printf("  %-5s %g %s%s\n", m->name, phys, m->unit,
           st != CAN_SIG_OK ? "  (clamped)" : "");
    return 0;
}

static int run_tx(const char *iface, bool cyclic, const char *temp,
                  const char *speed)
{
    const char *const values[N_MESSAGES] = { temp, speed };
    double phys[N_MESSAGES];
    for (size_t i = 0; i < N_MESSAGES; i++) {
        char *end;
        phys[i] = strtod(values[i], &end);
        if (end == values[i] || *end != '\0') {
            fprintf(stderr, "not a number: %s\n", values[i]);
            return 2;
        }
    }

    int fd = open_can(iface, NULL, 0);
    if (fd < 0) return 1;

    int rc = 0;
    if (!cyclic) {
        for (size_t i = 0; i < N_MESSAGES; i++)
            rc |= send_message(fd, &messages[i], phys[i]);
        close(fd);
        return rc;
    }

    can_tx_slot_t slots[N_MESSAGES];
    uint32_t start = now_ms();
    for (size_t i = 0; i < N_MESSAGES; i++)
        can_tx_init(&slots[i], messages[i].period_ms, (uint32_t)i * 10u, start);

    while (rc == 0) {
        for (size_t i = 0; i < N_MESSAGES; i++)
            if (can_tx_due(&slots[i], now_ms()))
                rc |= send_message(fd, &messages[i], phys[i]);
        const struct timespec tick = { .tv_sec = 0, .tv_nsec = 1000000L };
        nanosleep(&tick, NULL);
    }
    close(fd);
    return rc;
}

static void handle_frame(const struct can_frame *f, can_rx_monitor_t *mons)
{
    for (size_t i = 0; i < N_MESSAGES; i++) {
        const message_t *m = &messages[i];
        double phys = 0.0;
        if (f->can_id != m->id) continue;

        printf("rx ");
        print_id(f->can_id);
        if (f->can_dlc != 8) {
            /* A malformed frame does not count as a fresh value. */
            printf("  %-5s wrong length %u\n", m->name, (unsigned)f->can_dlc);
        } else if (can_sig_decode(f->data, &m->sig, &phys) == CAN_SIG_OK) {
            bool back = (mons[i].state == CAN_RX_STALE);
            can_rx_received(&mons[i], now_ms());
            printf("  %-5s %g %s%s\n", m->name, phys, m->unit,
                   back ? "  (recovered)" : "");
        }
    }
}

static int run_rx(const char *iface, const char *which)
{
    struct can_filter filters[N_MESSAGES];
    can_rx_monitor_t  mons[N_MESSAGES];
    bool   wanted[N_MESSAGES];
    size_t n = 0;
    for (size_t i = 0; i < N_MESSAGES; i++) {
        wanted[i] = strcmp(which, "all") == 0
                 || strcmp(which, messages[i].name) == 0;
        can_rx_init(&mons[i], can_rx_default_timeout(messages[i].period_ms),
                    now_ms());
        if (!wanted[i]) continue;
        /* Including the EFF and RTR flags in the mask makes the match
           exact: a standard ID cannot match an extended one. */
        filters[n].can_id   = messages[i].id;
        filters[n].can_mask = CAN_EFF_FLAG | CAN_RTR_FLAG | CAN_EFF_MASK;
        n++;
    }
    if (n == 0u) { fprintf(stderr, "unknown message: %s\n", which); return 2; }

    int fd = open_can(iface, filters, n);
    if (fd < 0) return 1;
    printf("listening on %s for: %s\n", iface, which);

    for (;;) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        int ready = poll(&pfd, 1, 10);
        if (ready < 0 && errno != EINTR) { perror("poll"); break; }

        if (ready > 0) {
            struct can_frame f;
            ssize_t got = read(fd, &f, sizeof f);
            if (got < 0 && errno != EINTR) { perror("read"); break; }
            if (got == (ssize_t)sizeof f) handle_frame(&f, mons);
        }

        for (size_t i = 0; i < N_MESSAGES; i++) {
            if (!wanted[i] || mons[i].state == CAN_RX_STALE) continue;
            if (can_rx_check(&mons[i], now_ms()) == CAN_RX_STALE)
                printf("STALE  %-5s nothing for %u ms\n", messages[i].name,
                       (unsigned)mons[i].timeout_ms);
        }
    }
    close(fd);
    return 1;
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (argc == 5 && strcmp(argv[1], "tx") == 0)
        return run_tx(argv[2], false, argv[3], argv[4]);
    if (argc == 5 && strcmp(argv[1], "cycle") == 0)
        return run_tx(argv[2], true, argv[3], argv[4]);
    if ((argc == 3 || argc == 4) && strcmp(argv[1], "rx") == 0)
        return run_rx(argv[2], argc == 4 ? argv[3] : "all");

    fprintf(stderr, "usage: %s tx|cycle <iface> <temp_C> <speed_kmh>\n"
                    "       %s rx <iface> [all|temp|speed]\n",
            argv[0], argv[0]);
    return 2;
}
