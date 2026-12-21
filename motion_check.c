/* Offline A/B experiment. Read two different hands-off recordings.
 * No live sampler, saved profiles or command execution in this tool. */
#include "wifi_model.h"
#include "wifi_motion.h"
#include "wifi_replay.h"

#include <inttypes.h>

enum { STANDARD, MOTION, METHODS, RUNS = 5 };
struct stats { uint64_t controls, detected, early, extra; };

static void fail(const char *message)
{
    fprintf(stderr,"%s\n",message);
    exit(EXIT_FAILURE);
}

static FILE *recording(const char *name)
{
    FILE *f = fopen(name,"r");
    if (!f) { perror(name); exit(EXIT_FAILURE); }
    return f;
}

/* Compare only complete, continuous clips at the compiled sample rate.
 * Real link losses should be checked separately with --replay. */
static int next(FILE *f, double *t, int *dbm)
{
    double last = *t;
    int ok = wb_read_sample(f,t,dbm);
    if (!ok) return 0;
    if (ok != WB_REPLAY_SAMPLE || !*dbm || *t <= last ||
        (isfinite(last) && *t-last >= 3./WB_HZ))
        fail("Use consecutive seconds and negative dBm readings without gaps or channel switches.");
    return 1;
}

static void train(const char *path, double gain, struct wb_model model[METHODS])
{
    FILE *f = recording(path);
    struct wb_training d[METHODS] = {0};
    wb_button *b[METHODS] = {wb_create(WB_HZ),wb_create(WB_HZ)};
    if (wb_start_training(b[STANDARD],d+STANDARD) ||
        wb_start_motion_training(b[MOTION],d+MOTION)) fail("Cannot start trainers.");
    double t = -INFINITY;
    int dbm;
    while (next(f,&t,&dbm))
        for (int j=0; j<METHODS; ++j) wb_feed(b[j],t,dbm);
    fclose(f);
    for (int j=0; j<METHODS; ++j) {
        wb_destroy(b[j]);
        if (d[j].gram[0] < wb_required(gain) || wb_fit(d+j,model+j))
            fail("Need more hands-off movement for this sensitivity.");
    }
    printf("Training  %" PRIu64 " readings, %.0f room dips, %.0f standard and %.0f motion mixtures\n",
           d[0].samples,d[0].gram[0],d[0].mixed[0],d[1].mixed[0]);
}

static wb_button *listener(const struct wb_model *m, double gain)
{
    wb_button *b = wb_create(WB_HZ);
    if (!b || wb_set_sensitivity(b,gain) || wb_set_model(b,m))
        fail("Cannot initialize detector.");
    return b;
}

static uint64_t compare(const char *path, const struct wb_model model[METHODS],
                        double gain, uint32_t seed, int control, struct stats out[METHODS])
{
    FILE *f = recording(path);
    wb_button *plain[METHODS], *mixed[METHODS];
    for (int j=0; j<METHODS; ++j) {
        plain[j] = control ? listener(model+j,gain) : NULL;
        mixed[j] = listener(model+j,gain);
    }
    double t = -INFINITY;
    int dbm;
    if (!next(f,&t,&dbm)) fail("Empty validation recording.");
    double start = t + 24 + 11*wb_draw(&seed);
    struct wb_motion h = wb_hand(++seed,1);
    uint64_t count = 0;
    int hit[METHODS] = {0};
    do {
        /* Only credit gestures that finished before the recording ended. */
        if (t-start >= h.land+h.hold+h.lift+1) {
            for (int j=0; j<METHODS; ++j) {
                out[j].detected += hit[j];
                hit[j] = 0;
            }
            ++count;
            start += 11 + 6*wb_draw(&seed);
            h = wb_hand(++seed,1);
        }
        double age = t-start;
        int v = wb_overlay(&h,age,dbm);
        for (int j=0; j<METHODS; ++j) {
            if (control && wb_feed(plain[j],t,dbm)==WB_PRESS) ++out[j].controls;
            if (wb_feed(mixed[j],t,v)!=WB_PRESS) continue;
            /* Allow for one radio starting up. Count a second trigger,
             * a late press or a trigger between covers as extra. */
            if (!hit[j] && age>=WB_HOLD-.1 && age<=h.land+h.hold+.25) hit[j]=1;
            else if (age>0 && age<WB_HOLD-.1) ++out[j].early;
            else ++out[j].extra;
            wb_finished(mixed[j],t+1.15);
        }
    } while (next(f,&t,&dbm));
    fclose(f);
    for (int j=0; j<METHODS; ++j) {
        wb_destroy(plain[j]);
        wb_destroy(mixed[j]);
    }
    return count;
}

int main(int argc, char **argv)
{
    if (argc<3 || argc>5 || !strcmp(argv[1],argv[2]))
        fail("Usage: motion-check TRAIN.txt CHECK.txt [seed [sensitivity]]");
    char *end;
    unsigned long seed = 98721;
    double gain = 2;
    if (argc>=4) {
        seed = strtoul(argv[3],&end,10);
        if (*end || end==argv[3] || *argv[3]=='-' || seed>UINT32_MAX)
            fail("Seed must be an unsigned 32-bit integer.");
    }
    if (argc==5) {
        gain = strtod(argv[4],&end);
        if (*end || !wb_required(gain)) fail("Sensitivity must be 0.5 to 4.");
    }
    struct wb_model model[METHODS];
    train(argv[1],gain,model);
    struct stats s[METHODS] = {0};
    uint64_t n = 0;
    for (unsigned i=0; i<RUNS; ++i)
        n += compare(argv[2],model,gain,(uint32_t)seed+i*100003u,i==0,s);
    if (!n) fail("Use at least 45 seconds of validation readings.");
    printf("Replay    %d Hz, %.2gx, seed %lu, one untouched pass and %d simulated passes\n",
           WB_HZ,gain,seed,RUNS);
    for (int j=0; j<METHODS; ++j)
        printf("%-9s %" PRIu64 " untouched presses, %" PRIu64 "/%" PRIu64
               " covers, %" PRIu64 " early, %" PRIu64 " extra\n",
               j==STANDARD ? "Standard" : "Motion",s[j].controls,s[j].detected,n,s[j].early,s[j].extra);
    puts("Simulated covers on repeated backgrounds cannot measure real touch accuracy.");
    return 0;
}
