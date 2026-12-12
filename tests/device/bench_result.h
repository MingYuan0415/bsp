#ifndef __BENCH_RESULT_H__
#define __BENCH_RESULT_H__

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bench_result
{
    BENCH_PASS,
    BENCH_FAIL,
    BENCH_SKIP,
} bench_result_t;

typedef struct bench_summary
{
    unsigned passed;
    unsigned failed;
    unsigned skipped;
} bench_summary_t;

static inline void bench_record(bench_summary_t *summary, bench_result_t result)
{
    switch (result)
    {
    case BENCH_PASS:
        ++summary->passed;
        break;
    case BENCH_SKIP:
        ++summary->skipped;
        break;
    default:
        ++summary->failed;
        break;
    }
}

static inline bench_result_t bench_result(const bench_summary_t *summary)
{
    if (summary->failed != 0U)
    {
        return BENCH_FAIL;
    }
    return summary->passed != 0U ? BENCH_PASS : BENCH_SKIP;
}

#ifdef __cplusplus
}
#endif
#endif /* __BENCH_RESULT_H__ */
