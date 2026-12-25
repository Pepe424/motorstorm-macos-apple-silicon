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
    for (const char* bad : {"", "0", "-3", "5x", " ", "3601", "99999999999999999999", "abc"})
        assert(wait_report_secs(bad) == 5);
    assert(wait_report_secs(nullptr) == 5);

    // A writer paused between its ns and count updates must not lose that ns.
    const unsigned r = PC_MAIN, k = PW_SYNC_MUTEX;
    ps3_wait_counter* c = &g_ps3_waits[r][k];
    uint64_t ns = 0, count = 0;
    auto sample = [&] { const auto o = wait_report_drain(r, k); ns += o.ns, count += o.count; };
    __atomic_fetch_add(&c->ns, 1000, __ATOMIC_RELAXED);   // writer paused here
    sample();                                             // sample boundary
    __atomic_fetch_add(&c->count, 1, __ATOMIC_RELAXED);   // writer resumes
    __atomic_fetch_add(&c->reason[0], 1, __ATOMIC_RELAXED);
    sample();
    sample();
    assert(ns == 1000 && count == 1);

    setenv("PS3_WAIT_LOG", "1", 1);
    motorstorm_wait_report_start();
    motorstorm_wait_report_start();
    assert(g_workers == 1);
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
