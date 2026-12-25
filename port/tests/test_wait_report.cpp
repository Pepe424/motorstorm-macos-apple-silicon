// #187: wait report opt-in/interval parsing, lossless drain across a sample boundary, single start.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include "../wait_report.cpp"
#if PS3_PASSIVE_METRICS && defined(__APPLE__) && !TARGET_OS_IPHONE
int main()
{
    assert(wait_report_enabled("1") && !wait_report_enabled("10") && !wait_report_enabled("0") &&
           !wait_report_enabled("") && !wait_report_enabled(nullptr));
    assert(wait_report_secs("7") == 7 && wait_report_secs("3600") == 3600);
    for (const char* bad : {"", "0", "-3", "5x", " ", "3601", "99999999999999999999", "abc", " 10", "+10"})
        assert(wait_report_secs(bad) == 5);
    assert(wait_report_secs(nullptr) == 5 && wait_report_secs("10") == 10);

    // A writer paused between its field updates must not lose ns, count, reasons or max
    // across a sample boundary (writer order: ns, count, reason, max).
    const unsigned r = PC_MAIN, k = PW_SYNC_MUTEX;
    ps3_wait_counter* c = &g_ps3_waits[r][k];
    uint64_t ns = 0, count = 0, reason[4] = {0}, mx = 0, shown = 0;
    auto sample = [&] {
        const auto o = wait_report_drain(r, k);
        ns += o.ns, count += o.count, mx = std::max(mx, o.max_ns);
        for (int i = 0; i < 4; i++) reason[i] += o.reason[i];
        shown += wait_report_nonzero(o);
    };
    __atomic_fetch_add(&c->ns, 1000, __ATOMIC_RELAXED);   // writer paused here
    sample();                                             // boundary 1: ns only
    __atomic_fetch_add(&c->count, 1, __ATOMIC_RELAXED);   // resumes, pauses again
    sample();                                             // boundary 2: count only
    __atomic_fetch_add(&c->reason[2], 1, __ATOMIC_RELAXED);
    sample();                                             // boundary 3: reason only, must still print
    assert(shown == 3);
    __atomic_store_n(&c->max_ns, 700, __ATOMIC_RELAXED);
    sample();                                             // boundary 4: max only, must still print
    sample();                                             // quiet: nothing to print
    assert(shown == 4 && ns == 1000 && count == 1 && mx == 700);
    assert(reason[2] == 1 && !reason[0] && !reason[1] && !reason[3]);

    setenv("PS3_WAIT_LOG", "1", 1);
    motorstorm_wait_report_start();
    motorstorm_wait_report_start();
    assert(g_workers == 1);

    // Flush (atexit / _exit path) writes the PW summary line.
    __atomic_fetch_add(&c->ns, 2000000, __ATOMIC_RELAXED);
    __atomic_fetch_add(&c->count, 1, __ATOMIC_RELAXED);
    FILE* f = tmpfile();
    assert(f);
    wait_report_write(f);
    rewind(f);
    char line[256] = {0};
    assert(fgets(line, sizeof line, f) && !strncmp(line, "PW role=main kind=sync_mutex n=1 ms=2.00 ", 41));
    fclose(f);
    puts("PASS test_wait_report");
    return 0;
}
#else
int main()
{
    puts("PASS test_wait_report (metrics off: reporter compiled out)");
    return 0;
}
#endif
