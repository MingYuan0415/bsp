#include <assert.h>
#include "bench_result.h"

int main(void)
{
    bench_summary_t summary = {0};
    assert(bench_result(&summary) == BENCH_SKIP);
    bench_record(&summary, BENCH_SKIP);
    assert(bench_result(&summary) == BENCH_SKIP);
    bench_record(&summary, BENCH_PASS);
    assert(bench_result(&summary) == BENCH_PASS && summary.skipped == 1U);
    bench_record(&summary, BENCH_FAIL);
    bench_record(&summary, BENCH_PASS);
    bench_record(&summary, BENCH_SKIP);
    assert(bench_result(&summary) == BENCH_FAIL);
    assert(summary.passed == 2U && summary.skipped == 2U && summary.failed == 1U);
    return 0;
}
