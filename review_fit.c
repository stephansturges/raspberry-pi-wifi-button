/* Private data stays with the caller. Read a label and three normalized
 * measurements per line. Write a model only after a successful fit. */
#include "wifi_review.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    struct wb_label *row = NULL;
    size_t n = 0, cap = 0;
    char line[256];
    int rc = EXIT_FAILURE;
    while (fgets(line,sizeof line,stdin)) {
        if (n == cap) {
            if (cap > SIZE_MAX/2/sizeof *row) goto done;
            cap = cap ? cap*2 : 32;
            void *tmp = realloc(row,cap*sizeof *row);
            if (!tmp) { perror("labels"); goto done; }
            row = tmp;
        }
        char sign, extra;
        double *x = row[n].x;
        if ((!strchr(line,'\n') && !feof(stdin)) ||
            sscanf(line," %c %lf %lf %lf %c",&sign,x,x+1,x+2,&extra) != 4 ||
            (sign != '0' && sign != '1')) {
            fprintf(stderr,"Invalid label at line %zu.\n",n+1);
            goto done;
        }
        row[n++].press = sign == '1';
    }
    if (ferror(stdin)) { perror("labels"); goto done; }
    struct wb_review r;
    if (wb_review_fit(row,n,&r)) {
        size_t covers = 0;
        for (size_t i = 0; i < n; ++i) covers += row[i].press;
        if (covers < 2 || n-covers < 2)
            fputs("Label at least two covers and two accidents for training.\n",stderr);
        else
            fputs("The personal filter could not separate every cover from every accident. "
                  "Their Wi-Fi signals may look alike. Check any uncertain labels.\n",stderr);
        goto done;
    }
    if (printf("WBR1 %.17g %.17g %.17g %.17g\n",r.weight[0],r.weight[1],r.weight[2],r.cutoff) > 0 &&
        !fflush(stdout)) rc = EXIT_SUCCESS;
done:
    free(row);
    return rc;
}
