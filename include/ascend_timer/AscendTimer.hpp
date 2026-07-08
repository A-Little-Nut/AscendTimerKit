#ifndef ASCEND_TIMER_KIT_ASCEND_TIMER_HPP
#define ASCEND_TIMER_KIT_ASCEND_TIMER_HPP

#include <cstdint>

#ifndef ASCEND_TIMER_DEFAULT_BLOCK_NUM
#define ASCEND_TIMER_DEFAULT_BLOCK_NUM 20
#endif

#ifdef ENABLE_TIMER
#ifndef ENABLE_ASCEND_TIMER
#define ENABLE_ASCEND_TIMER
#endif
#endif

namespace ascend_timer {

#define ASCEND_TIMER_FIXED_LIST \
    X(KERNEL_TIMING_IDX)

enum class FixedTiming : int {
#define X(name) name,
    ASCEND_TIMER_FIXED_LIST
#undef X
    FIXED_TIMING_COUNT
};

#define X(name) inline constexpr FixedTiming name = FixedTiming::name;
ASCEND_TIMER_FIXED_LIST
#undef X

inline constexpr int FIXED_TIMING_COUNT =
    static_cast<int>(FixedTiming::FIXED_TIMING_COUNT);

#define ASCEND_TIMER_DYNAMIC_LIST \
    X(AIC)                        \
    X(AIV)                        \
    X(AIV_RS)                     \
    X(AIV_AG)                     \
    X(AIV_LOCAL_COPY)

enum class DynamicTimingType : int {
#define X(name) name,
    ASCEND_TIMER_DYNAMIC_LIST
#undef X
    DYNAMIC_TYPE_COUNT_ENUM
};

#define X(name) inline constexpr DynamicTimingType name = DynamicTimingType::name;
ASCEND_TIMER_DYNAMIC_LIST
#undef X

inline constexpr int DYNAMIC_TYPE_COUNT_ENUM =
    static_cast<int>(DynamicTimingType::DYNAMIC_TYPE_COUNT_ENUM);
inline constexpr int DYNAMIC_TYPE_COUNT = DYNAMIC_TYPE_COUNT_ENUM;
inline constexpr int MAX_DYNAMIC_ITER = 150;

inline constexpr int N_TIMING_COUNTER_PER_CORE =
    FIXED_TIMING_COUNT * 2 + DYNAMIC_TYPE_COUNT_ENUM * MAX_DYNAMIC_ITER * 2;
inline constexpr int N_TIMING_COUNTER_PER_CORE_ALIGN =
    (N_TIMING_COUNTER_PER_CORE + 15) / 16 * 16;
inline constexpr int N_CORE_COUNT = ASCEND_TIMER_DEFAULT_BLOCK_NUM * 3;
inline constexpr int N_TIMING_COUNTER =
    N_TIMING_COUNTER_PER_CORE_ALIGN * N_CORE_COUNT;

inline constexpr int DYNAMIC_ITER_PER_CORE_ALIGN =
    (DYNAMIC_TYPE_COUNT + 15) / 16 * 16;
inline constexpr int DYNAMIC_ITER_TOTAL_SIZE =
    DYNAMIC_ITER_PER_CORE_ALIGN * N_CORE_COUNT;

inline int GetTimerCoreCount(int platformCoreNum)
{
    int blockNum = platformCoreNum > 0 ? platformCoreNum : ASCEND_TIMER_DEFAULT_BLOCK_NUM;
    return blockNum * 3;
}

inline int GetTimingCounterSize(int platformCoreNum)
{
    return N_TIMING_COUNTER_PER_CORE_ALIGN * GetTimerCoreCount(platformCoreNum);
}

inline int GetDynamicIterTotalSize(int platformCoreNum)
{
    return DYNAMIC_ITER_PER_CORE_ALIGN * GetTimerCoreCount(platformCoreNum);
}

inline int GetTotalBufferSize(int platformCoreNum)
{
    return GetTimingCounterSize(platformCoreNum) + GetDynamicIterTotalSize(platformCoreNum);
}

} // namespace ascend_timer

#ifdef ENABLE_ASCEND_TIMER
#define ASCEND_TIMER_BLOCK(code) \
    do {                         \
        code;                    \
    } while (0)
#else
#define ASCEND_TIMER_BLOCK(code) \
    do {                         \
    } while (0)
#endif

#endif // ASCEND_TIMER_KIT_ASCEND_TIMER_HPP

