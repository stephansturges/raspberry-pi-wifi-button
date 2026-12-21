#define _POSIX_C_SOURCE 200809L
#include "wifi_linux.h"
#include "wifi_model.h"
#include "wifi_review.h"
#include "wifi_replay.h"

#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum mode { CLASSIC, AI, TRAIN };
static volatile sig_atomic_t finish;

static int usage(int help)
{
    fprintf(help ? stdout : stderr,
        "Usage: wifi-button [--mode classic|ai | --train] [--model FILE]\n"
        "                   [--sensitivity 0.5..4] [--seconds N] [--review FILE] [interface | --replay]\n"
        "Optional --review adds a labelled veto in AI mode only.\n"
        "No arguments in a terminal opens the chooser. Default: Classic, 1x, wlan0.\n"
        "Classic needs no recording. AI uses your local wifi-button.model.\n"
        "Train hands-off, walk past, then press Enter. Repeat to add more data.\n"
        "Use --seconds N for a timed training session, or Ctrl-C to finish early.\n"
        "AI needs 2 dips through 1x. Above 1x, allow 4 per half step (8 at 2x, 24 at 4x).\n"
        "Above 2x is experimental and may trigger on ordinary movement.\n"
        "Replay reads seconds and integer dBm from stdin at the build rate.\n"
        "Only accepted presses go to stdout. Training never fires actions.\n"
        "Build: %d Hz, %zu bytes of filter state.\n", WB_HZ, wb_bytes());
    return help ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int emit(enum wb_event event)
{
    switch (event) {
    case WB_PRESS:
        if (puts("press") < 0 || fflush(stdout)) return -1;
        break;
    case WB_READY: fputs("Ready\n", stderr); break;
    case WB_FILTERED: fputs("Filtered by labelled examples\n", stderr); break;
    case WB_RESET: fputs("Link changed or interrupted. Relearning.\n", stderr); break;
    case WB_RETUNED: fputs("Wi-Fi channel changed. Keeping calibration.\n", stderr); break;
    default: break;
    }
    return 0;
}

static double now(void);

static int replay(wb_button *b, int training)
{
    double t;
    int dbm, rc;
    uint64_t n = 0;
    struct stat input;
    int regular = training && !fstat(STDIN_FILENO, &input) && S_ISREG(input.st_mode);
    double start = now(), report = start;
    while ((rc = wb_read_sample(stdin,&t,&dbm)) > 0) {
        ++n;
        enum wb_event e = rc == WB_REPLAY_RETUNE ? wb_retune(b,t,dbm) : wb_feed(b,t,dbm);
        if (!training && emit(e)) return -1;
        if (training && n % 4096 == 0 && now() >= report) {
            double elapsed = now()-start;
            off_t offset = regular ? ftello(stdin) : 0;
            fprintf(stderr, "Learning from %" PRIu64 " samples", n);
            if (offset > 0 && input.st_size >= offset)
                fprintf(stderr, "  |  %.0f%%  |  ~%.1f s left",
                        100.*offset/input.st_size, elapsed*(input.st_size-offset)/offset);
            else fputs("  |  streaming until end of input", stderr);
            fputc('\n', stderr);
            report = now() + 2;
        }
    }
    if (rc < 0)
        fprintf(stderr, "Expected seconds and dBm at line %" PRIu64 "\n", n+1);
    return rc;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec*1e-9;
}

static void stop_training(int sig)
{
    (void)sig;
    finish = 1;
}

static int confirm(const char *prompt)
{
    char line[64];
    fputs(prompt, stderr);
    return fgets(line, sizeof line, stdin) && *line == '\n';
}

static void progress(const struct wb_training *d, double sensitivity)
{
    fprintf(stderr, "%" PRIu64 " samples (%.0f s). %.0f useful dips. "
            "Minimum for %gx is %u.\n", d->samples, (double)d->samples/WB_HZ,
            d->gram[0], sensitivity, wb_required(sensitivity));
}

static void meter(const struct wb_training *d, double initial, unsigned need,
                  double elapsed, double seconds, int tty)
{
    unsigned bars = (unsigned)fmin(10, 10*d->gram[0]/need);
    if (tty) fputs("\r\033[2K", stderr);
    fprintf(stderr, "%02d:%02d  %" PRIu64 " samples  [%.*s%.*s] %.0f/%u dips  ",
            (int)(elapsed/60), (int)elapsed%60, d->samples, bars, "##########",
            10-bars, "..........", d->gram[0], need);
    if (seconds) fprintf(stderr, "%.0fs left", fmax(0, seconds-elapsed));
    else if (d->gram[0] >= need) fputs("Ready to fit", stderr);
    else if (d->gram[0]-initial >= 2)
        fprintf(stderr, "~%.0fs to target", elapsed*(need-d->gram[0])/(d->gram[0]-initial));
    else fputs("Walk past", stderr);
    if (!tty) fputc('\n', stderr);
    fflush(stderr);
}

static int capture(wb_button *b, wb_radio *r, const struct wb_training *d,
                   double sensitivity, double seconds)
{
    const int keyboard = isatty(STDIN_FILENO) && !seconds;
    fputs("Leave the Pi uncovered. Walk past, approach, stand nearby and move away.\n"
          "Vary the activity. A quiet clock alone cannot teach the button.\n"
          "Try a few minutes at 1x, 10 minutes at 1.5x or 30 minutes or more at 2x.\n"
          "Training mixes cover shapes with your room. Only summaries are saved locally.\n", stderr);
    progress(d, sensitivity);
    if (keyboard && !confirm("Press Enter to start, or type q then Enter to cancel. ")) return -1;
    struct sigaction action = {0}, previous;
    action.sa_handler = stop_training;
    sigemptyset(&action.sa_mask);
    finish = 0;
    if (sigaction(SIGINT, &action, &previous)) { perror("sigaction"); return -1; }
    int tty = isatty(STDERR_FILENO) && getenv("TERM") && strcmp(getenv("TERM"),"dumb");
    double start = now(), report = start;
    double count = d->gram[0], initial = count;
    struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
    fputs(keyboard ? "Recording. Press Enter to finish and fit.\n" :
                     "Recording. Ctrl-C finishes and fits early.\n", stderr);
    fprintf(stderr, "%d samples/sec. Learning as you go. Final fit is usually under a second.\n",
            WB_HZ);
    if (seconds)
        fprintf(stderr, "Plan: %.0f seconds, up to ~%.0f new samples.\n", seconds, seconds*WB_HZ);
    else fputs("No time limit. Estimate follows your rate of useful dips.\n", stderr);
    while (!finish && (!seconds || now()-start < seconds)) {
        if (keyboard && poll(&input, 1, 0) > 0) {
            char line[64];
            if (!fgets(line, sizeof line, stdin)) finish = 1;
            break;
        }
        enum wb_event e = wb_wait(b, r, 1);
        if (e == WB_RESET) fputs("\nLink interrupted. Waiting to recalibrate.\n", stderr);
        if (now() >= report || count != d->gram[0]) {
            meter(d, initial, wb_required(sensitivity), now()-start, seconds, tty);
            count = d->gram[0];
            report = now() + (tty ? 1 : 15);
        }
    }
    if (tty) fputc('\n', stderr);
    sigaction(SIGINT, &previous, NULL);
    return 0;
}

static int learn(const char *path, struct wb_training *d, struct wb_model *m,
                 double sensitivity, int from_file, double seconds, wb_radio *r)
{
    wb_button *b = wb_create(WB_HZ);
    if (!b || wb_start_training(b, d)) {
        fputs("Cannot start training at this sample rate.\n", stderr);
        wb_destroy(b);
        return -1;
    }
    uint64_t before = d->samples;
    double start = now();
    int rc = from_file ? replay(b, 1) : capture(b, r, d, sensitivity, seconds);
    wb_destroy(b);
    if (rc) return -1;
    if (d->samples == before) {
        fputs("No valid signal. Check the Wi-Fi interface and driver. Nothing saved.\n", stderr);
        return -1;
    }
    double fitting = now();
    if (wb_profile_save(path, d) || wb_profile_load(path, d, m)) {
        perror(path);
        return -1;
    }
    fprintf(stderr, "%s %" PRIu64 " new samples in %.2f s. %s took %.1f ms.\n",
            from_file ? "Processed" : "Recorded", d->samples-before,
            from_file ? fitting-start : (double)(d->samples-before)/WB_HZ,
            d->gram[0] >= wb_required(1) ? "Fit and save" : "Saving progress",
            1000*(now()-fitting));
    fprintf(stderr, "Saved %s. ", path);
    progress(d, sensitivity);
    fprintf(stderr, "%.0f mixed covers. Only real room dips count toward the minimum.\n", d->mixed[0]);
    return 0;
}

static int choose(enum mode *mode, double *sensitivity)
{
    char line[64];
    fputs("Wi-Fi Button\n"
          "  [Enter] Classic   Start now, no training.\n"
          "  [a]     AI        Train on first use or load this room.\n"
          "  [t]     Train     Add hands-off data and exit.\n"
          "Choose a mode: ", stderr);
    if (!fgets(line, sizeof line, stdin)) return -1;
    switch (*line) {
    case '\n': case 'c': case 'C': *mode = CLASSIC; break;
    case 'a': case 'A': *mode = AI; break;
    case 't': case 'T': *mode = TRAIN; break;
    default: return -1;
    }
    if (*mode != CLASSIC)
        fputs("Higher sensitivity needs more examples. 1x needs 2 useful dips, "
              "1.5x needs 4, 2x needs 8, 3x needs 16 and 4x needs 24.\n", stderr);
    fputs("Sensitivity 0.5 to 4 (above 2 is experimental) [1]: ", stderr);
    if (!fgets(line, sizeof line, stdin)) return -1;
    if (*line != '\n') {
        char extra;
        if (sscanf(line, "%lf %c", sensitivity, &extra) != 1) return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        {"help", no_argument, NULL, 'h'}, {"replay", no_argument, NULL, 'r'},
        {"sensitivity", required_argument, NULL, 's'},
        {"mode", required_argument, NULL, 'm'}, {"model", required_argument, NULL, 'p'},
        {"train", no_argument, NULL, 't'}, {"seconds", required_argument, NULL, 'd'},
        {"review", required_argument, NULL, 'v'},
        {NULL, 0, NULL, 0}
    };
    int from_file = 0, option, explicit_mode = 0;
    const int interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    enum mode mode = CLASSIC;
    const char *path = NULL, *review_path = NULL;
    struct wb_review review = {0};
    double sensitivity = 1, seconds = 0;
    while ((option = getopt_long(argc, argv, "hrs:m:p:td:v:", opts, NULL)) != -1) {
        if (option == 'r') from_file = 1;
        else if (option == 'v') review_path = optarg;
        else if (option == 's' || option == 'd') {
            char *end;
            double n = strtod(optarg, &end);
            if (end == optarg || *end || !isfinite(n) || n <= 0) return usage(0);
            if (option == 's') sensitivity = n;
            else seconds = n;
        } else if (option == 'p') path = optarg;
        else if (option == 'm' || option == 't') {
            if (explicit_mode++) return usage(0);
            if (option == 't') mode = TRAIN;
            else if (!strcmp(optarg, "classic")) mode = CLASSIC;
            else if (!strcmp(optarg, "ai")) mode = AI;
            else return usage(0);
        } else return usage(option == 'h');
    }
    if (argc == 1 && interactive && choose(&mode, &sensitivity)) return EXIT_FAILURE;
    if (argc - optind > 1 - from_file || !wb_required(sensitivity) ||
        (seconds && (mode != TRAIN || from_file)) ||
        (review_path && (mode != AI || !*review_path)) ||
        (path && (mode == CLASSIC || !*path))) return usage(0);
    if (review_path && wb_review_load(review_path,&review)) {
        perror(review_path);
        return EXIT_FAILURE;
    }
    if (!path) path = "wifi-button.model";
    const char *name = optind < argc ? argv[optind] : "wlan0";

    struct wb_training data = {0};
    struct wb_model model = {0};
    unsigned need = wb_required(sensitivity);
    if (sensitivity > 2)
        fputs("Experimental sensitivity. Ordinary movement may trigger presses.\n", stderr);
    if (mode != CLASSIC) {
        if (wb_profile_load(path, &data, &model)) {
            if (errno != ENOENT) { perror(path); return EXIT_FAILURE; }
        } else if (model.hz != WB_HZ) {
            fprintf(stderr, "Profile is for %" PRIu64 " Hz. Use a %d Hz profile.\n",
                    model.hz, WB_HZ);
            return EXIT_FAILURE;
        }
    }
    wb_button *b = NULL;
    wb_radio *r = NULL;
    int rc = EXIT_FAILURE;
    if (!from_file) {
        r = wb_radio_open(name);
        if (!r) { perror("wb_radio_open"); goto done; }
        if (!wb_radio_read(r, NULL))
            perror("No usable signal reading. Check the interface and driver. Retrying");
    }
    if (mode == TRAIN || (mode == AI && model.examples < need && !from_file && interactive)) {
        if (learn(path, &data, &model, sensitivity, from_file, seconds, r)) goto done;
    }
    if (mode != CLASSIC && model.examples < need) {
        fprintf(stderr, "AI at %gx needs %u useful dips. Found %" PRIu64 " in %s.\n"
                "Run --train with the same profile to add movement or use --mode classic.\n",
                sensitivity, need, model.examples, path);
        rc = 2;
        goto done;
    }
    if (mode == TRAIN) {
        fputs("AI is available. Use --mode ai with the same profile to listen.\n", stderr);
        rc = EXIT_SUCCESS;
        goto done;
    }
    b = wb_create(WB_HZ);
    if (!b || wb_set_sensitivity(b, sensitivity) ||
        (mode == AI && wb_set_model(b, &model)) ||
        (review_path && wb_set_review(b,&review))) {
        fputs("Cannot configure the selected detector.\n", stderr);
        goto done;
    }
    if (review_path) fprintf(stderr,"Labelled filter active from %s.\n",review_path);
    if (mode == AI)
        fprintf(stderr, "AI at %gx, %" PRIu64 " local examples from %s.\n",
                sensitivity, model.examples, path);
    else fprintf(stderr, "Classic at %gx.\n", sensitivity);
    if (from_file) rc = replay(b, 0) ? EXIT_FAILURE : EXIT_SUCCESS;
    else {
        fputs("Leave the Pi clear while it learns the local signal...\n", stderr);
        while (!emit(wb_wait(b, r, WB_HZ))) {}
    }
done:
    wb_radio_close(r);
    wb_destroy(b);
    return rc;
}
