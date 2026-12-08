// SPDX-License-Identifier: MIT
/* grclassify: classify kernel-log / spine.log lines with the M7 taxonomy.
 *   grclassify [--teardown] < lines
 * Prints one "alert disp why | line" row per line that is not ok, then a summary.
 * Exit 0: nothing above none; 1: alert; 2: escalate. */
#include "../lib/gr_taxonomy.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    enum gr_phase ph = (argc > 1 && !strcmp(argv[1], "--teardown")) ? GR_PHASE_TEARDOWN : GR_PHASE_RUN;
    char line[4096];
    struct gr_tally t;
    unsigned long n = 0;
    memset(&t, 0, sizeof t);
    while (fgets(line, sizeof line, stdin)) {
        struct gr_class c;
        line[strcspn(line, "\n")] = 0;
        c = gr_classify_line(line, ph);
        n++;
        gr_tally_add(&t, c);
        if (c.disp != GR_DISP_OK)
            printf("%s %s %s | %s\n", gr_alert_name(c.alert), gr_disp_name(c.disp), c.why, line);
    }
    printf("grclassify lines=%lu none=%llu alert=%llu escalate=%llu expected=%llu\n", n,
           (unsigned long long)t.none, (unsigned long long)t.alert, (unsigned long long)t.escalate,
           (unsigned long long)t.by_disp[GR_DISP_EXPECTED]);
    return t.escalate ? 2 : t.alert ? 1 : 0;
}
