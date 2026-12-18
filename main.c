#include "wifi_button.h"
#include "wifi_linux.h"

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>

static int emit(enum wb_event event)
{
    switch (event) {
    case WB_PRESS:
        if (puts("press") < 0 || fflush(stdout)) return -1;
        break;
    case WB_READY: fputs("Ready\n", stderr); break;
    case WB_RESET: fputs("Link changed or interrupted. Relearning.\n", stderr); break;
    default: break;
    }
    return 0;
}

static int replay(wb_button *b)
{
    char line[128];
    double t;
    int dbm;
    unsigned n = 0;
    while (fgets(line, sizeof line, stdin)) {
        char extra;
        ++n;
        if (sscanf(line, "%lf %d %c", &t, &dbm, &extra) != 2) {
            fprintf(stderr, "Expected monotonic seconds and dBm at line %u\n", n);
            return EXIT_FAILURE;
        }
        if (emit(wb_feed(b, t, dbm))) return EXIT_FAILURE;
    }
    return ferror(stdin) ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int usage(int help)
{
    fprintf(help ? stdout : stderr,
          "Usage: wifi-button [--sensitivity 0.5..2] [interface | --replay]\n"
          "Print one press per cover. Default interface is wlan0.\n"
          "Sensitivity defaults to 1. Higher values accept lighter covers.\n"
          "Replay reads seconds and integer dBm from stdin at the build rate.\n"
          "Build: %d Hz, %zu bytes of filter state.\n", WB_HZ, wb_bytes());
    return help ? EXIT_SUCCESS : EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        {"help", no_argument, NULL, 'h'},
        {"replay", no_argument, NULL, 'r'},
        {"sensitivity", required_argument, NULL, 's'},
        {NULL, 0, NULL, 0}
    };
    int from_file = 0, option;
    double sensitivity = 1;
    while ((option = getopt_long(argc, argv, "hrs:", opts, NULL)) != -1) {
        if (option == 'r') from_file = 1;
        else if (option == 's') {
            char *end;
            sensitivity = strtod(optarg, &end);
            if (end == optarg || *end) return usage(0);
        } else return usage(option == 'h');
    }
    if (argc - optind > 1 - from_file) return usage(0);
    const char *name = optind < argc ? argv[optind] : "wlan0";
    wb_button *b = wb_create(WB_HZ);
    if (!b) { perror("wb_create"); return EXIT_FAILURE; }
    if (wb_set_sensitivity(b, sensitivity)) {
        wb_destroy(b);
        return usage(0);
    }
    if (from_file) {
        int rc = replay(b);
        wb_destroy(b);
        return rc;
    }
    wb_radio *r = wb_radio_open(name);
    if (!r) { perror("wb_radio_open"); wb_destroy(b); return EXIT_FAILURE; }
    if (!wb_radio_read(r, NULL)) {
        perror("No usable signal reading. Check the interface and driver. Retrying");
    } else {
        fputs("Learning the local signal...\n", stderr);
    }
    while (!emit(wb_wait(b, r, WB_HZ))) {}
    wb_radio_close(r);
    wb_destroy(b);
    return EXIT_FAILURE;
}
