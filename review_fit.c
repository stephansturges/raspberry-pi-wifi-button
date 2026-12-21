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
        fputs("Need two covers and two accidents with distinguishable signals. No model written.\n",stderr);
        goto done;
    }
    if (printf("WBR1 %.17g %.17g %.17g %.17g\n",r.weight[0],r.weight[1],r.weight[2],r.cutoff) > 0 &&
        !fflush(stdout)) rc = EXIT_SUCCESS;
done:
    free(row);
    return rc;
}
