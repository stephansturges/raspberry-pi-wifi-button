/* One in-memory classroom for the browser. The trainer and scorer are
 * exactly the Pi implementations. All readings come from docs/app.js. */
#include "wifi_model.h"
#include "wifi_motion.h"

static struct wb_training data;
static struct wb_model model;

int demo_start(wb_button *b)
{
    data = (struct wb_training){0};
    model = (struct wb_model){0};
    return wb_start_training(b, &data);
}

int demo_fit(void)
{
    return wb_fit(&data, &model) ? 0 : (int)model.examples;
}

int demo_mixed(void)
{
    return (int)data.mixed[0];
}

int demo_apply(wb_button *b)
{
    return wb_set_model(b, &model);
}

/* The chart can try new gestures without replacing the training recipe. */
static struct wb_motion example;

double demo_hand(uint32_t seed)
{
    example = wb_hand(seed,1);
    return example.land;
}

double demo_hold(void) { return example.hold; }

int demo_sample(double age, int dbm)
{
    return wb_overlay(&example,age,dbm);
}
