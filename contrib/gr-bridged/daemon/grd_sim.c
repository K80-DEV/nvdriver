// SPDX-License-Identifier: MIT
/* grd-sim: the v2 daemon on the offline simulator. Same engine, server and protocol as the
 * hardware spine; only the gr_hw_view differs. */
#include "../lib/gr_daemon.h"
#include "../lib/gr_sim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int u64opt(const char *a, const char *k, uint64_t *out)
{
    size_t l = strlen(k);
    char *end;
    if (strncmp(a, k, l))
        return 0;
    *out = strtoull(a + l, &end, 0);
    return *end ? -1 : 1;
}

int main(int argc, char **argv)
{
    struct gr_daemon_opts o;
    struct gr_sim *sim = calloc(1, sizeof *sim);
    uint64_t lat = 2000, jit = 1000;
    int i, lockfd, rc;
    if (!sim)
        return 1;
    gr_daemon_opts_defaults(&o);
    o.cfg.watch_ms = 2000;
    o.cfg.grace_ms = 1000;
    for (i = 1; i < argc; i++) {
        int r = gr_daemon_opt(&o, argv[i]);
        if (!r) r = u64opt(argv[i], "--sim-latency-us=", &lat);
        if (!r) r = u64opt(argv[i], "--sim-jitter-us=", &jit);
        if (!r) r = u64opt(argv[i], "--sim-drop-nth=", &sim->fault.drop_nth);
        if (!r) r = u64opt(argv[i], "--sim-drop-every=", &sim->fault.drop_every);
        if (r <= 0) {
            fprintf(stderr, "usage: grd-sim [--socket=P] [--lock=P] [--max-k=N] [--poll-ms=N] [--watch-ms=N]\n"
                            "  [--grace-ms=N] [--warmup=N] [--sim-latency-us=N] [--sim-jitter-us=N]\n"
                            "  [--sim-drop-nth=N] [--sim-drop-every=N]   (bad: %s)\n", argv[i]);
            return 2;
        }
    }
    {
        struct gr_sim_fault f = sim->fault;
        if (gr_sim_init(sim, lat, jit))
            return 1;
        sim->fault = f;
    }
    lockfd = gr_daemon_lock(o.lock);
    if (lockfd < 0)
        return 75; /* EX_TEMPFAIL */
    rc = gr_daemon_run(&o, &sim->view);
    fprintf(stderr, "grd-sim: sim bells=%llu empty_bells=%llu jobs=%llu landed=%llu dropped=%llu bad_window=%llu "
                    "bad_qmd=%llu alias=%llu max_batch=%llu\n",
            (unsigned long long)sim->st.bells, (unsigned long long)sim->st.empty_bells,
            (unsigned long long)sim->st.jobs, (unsigned long long)sim->st.landed,
            (unsigned long long)sim->st.dropped, (unsigned long long)sim->st.bad_window,
            (unsigned long long)sim->st.bad_qmd, (unsigned long long)sim->st.alias,
            (unsigned long long)sim->st.max_batch);
    close(lockfd);
    gr_sim_fini(sim);
    free(sim);
    return rc;
}
