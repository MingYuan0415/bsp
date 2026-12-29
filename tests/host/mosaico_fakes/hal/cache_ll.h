#ifndef __HAL_CACHE_LL_H__
#define __HAL_CACHE_LL_H__

#include <stdint.h>

#define CACHE_LL_LEVEL_EXT_MEM 1U
#define CACHE_LL_ID_ALL 2U

typedef enum
{
    CACHE_TYPE_INSTRUCTION,
    CACHE_TYPE_DATA,
    CACHE_TYPE_ALL,
} cache_type_t;

typedef enum
{
    CACHE_LL_PRELOAD_UNTIL_FETCH_DONE,
    CACHE_LL_PRELOAD_AFTER_FETCH,
    CACHE_LL_PRELOAD_ARBITRARY,
} cache_ll_preload_strategy_t;

void cache_ll_preload_set_strategy(uint32_t level, cache_type_t type,
                                   uint32_t id, cache_ll_preload_strategy_t strategy);

#endif /* __HAL_CACHE_LL_H__ */
