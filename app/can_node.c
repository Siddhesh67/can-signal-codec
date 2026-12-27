/* Sends and receives encoded signals over SocketCAN.
 *
 *   can_node tx <iface> <temp_C> <speed_kmh>
 *   can_node rx <iface> [all|temp|speed]
 *
 * Works with any SocketCAN interface. On vcan the frames go through the
 * real kernel CAN stack, but there is no physical wire. */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <linux/can.h>
#include <linux/can/raw.h>

#include "can_signal.h"

typedef struct {
    const char  *name;
    const char  *unit;
    canid_t      id;            /* includes CAN_EFF_FLAG when extended */
    can_signal_t sig;
} message_t;

static const message_t messages[] = {
    { "temp", "degC", 0x100u,                      /* standard, 11-bit */
      { .start_bit = 23, .length = 12, .byte_order = CAN_BYTE_ORDER_LITTLE,
        .is_signed = true, .factor = 0.1, .offset = -40.0,
        .min = -40.0, .max = 100.0 } },
    { "speed", "km/h", 0x18FF50E5u | CAN_EFF_FLAG, /* extended, 29-bit */
      { .start_bit = 7, .length = 16, .byte_order = CAN_BYTE_ORDER_BIG,
        .is_signed = false, .factor = 0.01, .offset = 0.0,
        .min = 0.0, .max = 300.0 } }
};
#define N_MESSAGES (sizeof messages / sizeof messages[0])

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

static int run_tx(const char *iface, const char *temp, const char *speed)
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
    for (size_t i = 0; i < N_MESSAGES; i++) {
        const message_t *m = &messages[i];
        struct can_frame f;
        memset(&f, 0, sizeof f);
        f.can_id  = m->id;
        f.can_dlc = 8;

        uint32_t st = can_sig_encode(f.data, &m->sig, phys[i]);
        if (st & (CAN_SIG_ERR_ARG | CAN_SIG_ERR_NOTFINITE)) {
            fprintf(stderr, "%s: cannot encode %s\n", m->name, values[i]);
            rc = 1;
            continue;
        }
        if (write(fd, &f, sizeof f) != (ssize_t)sizeof f) {
            perror("write");
            rc = 1;
            break;
        }
        printf("tx ");
        print_id(m->id);
        printf("  %-5s %g %s%s\n", m->name, phys[i], m->unit,
               st != CAN_SIG_OK ? "  (clamped)" : "");
    }
    close(fd);
    return rc;
}

static int run_rx(const char *iface, const char *which)
{
    struct can_filter filters[N_MESSAGES];
    size_t n = 0;
    for (size_t i = 0; i < N_MESSAGES; i++) {
        if (strcmp(which, "all") != 0 && strcmp(which, messages[i].name) != 0)
            continue;
        /* Including the EFF and RTR flags in the mask makes the match
           exact: a standard ID cannot match an extended one. */
        filters[n].can_id   = messages[i].id;
        filters[n].can_mask = CAN_EFF_FLAG | CAN_RTR_FLAG | CAN_EFF_MASK;
        n++;
    }
    if (n == 0u) { fprintf(stderr, "unknown message: %s\n", which); return 2; }

    int fd = open_can(iface, filters, n);
    if (fd < 0) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("listening on %s for: %s\n", iface, which);

    for (;;) {
        struct can_frame f;
        ssize_t got = read(fd, &f, sizeof f);
        if (got < 0) {
            if (errno == EINTR) continue;
            perror("read");
            break;
        }
        if (got != (ssize_t)sizeof f) continue;

        for (size_t i = 0; i < N_MESSAGES; i++) {
            const message_t *m = &messages[i];
            double phys = 0.0;
            if (f.can_id != m->id) continue;
            printf("rx ");
            print_id(f.can_id);
            if (f.can_dlc != 8)
                printf("  %-5s wrong length %u\n", m->name, (unsigned)f.can_dlc);
            else if (can_sig_decode(f.data, &m->sig, &phys) == CAN_SIG_OK)
                printf("  %-5s %g %s\n", m->name, phys, m->unit);
        }
    }
    close(fd);
    return 1;
}

int main(int argc, char *argv[])
{
    if (argc == 5 && strcmp(argv[1], "tx") == 0)
        return run_tx(argv[2], argv[3], argv[4]);
    if ((argc == 3 || argc == 4) && strcmp(argv[1], "rx") == 0)
        return run_rx(argv[2], argc == 4 ? argv[3] : "all");

    fprintf(stderr, "usage: %s tx <iface> <temp_C> <speed_kmh>\n"
                    "       %s rx <iface> [all|temp|speed]\n",
            argv[0], argv[0]);
    return 2;
}
