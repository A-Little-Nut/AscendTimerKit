#ifndef ASCEND_TIMER_KIT_ASCEND_TIMER_DEVICE_HPP
#define ASCEND_TIMER_KIT_ASCEND_TIMER_DEVICE_HPP

#include <type_traits>

#if __has_include("kernel_operator.h")
#include "kernel_operator.h"
#endif

#include "ascend_timer/AscendTimer.hpp"

struct AscendTimerAccumulateTag {};
struct AscendTimerOverwriteTag {};
using Accumulate = AscendTimerAccumulateTag;
using Overwrite = AscendTimerOverwriteTag;

namespace ascend_timer {

class AscendTimerDevice {
public:
    GM_ADDR t_addr;
    int64_t start_cycle;
    int64_t dynamic_start_cycles[DYNAMIC_TYPE_COUNT];
    int16_t iter_counters[DYNAMIC_TYPE_COUNT];
    bool type_valid[DYNAMIC_TYPE_COUNT];
    int block_id;
    int group_id;
    int subblockid;
    int core_id;
    int core_count;
    int timing_counter_size;
    int total_buffer_size;

    __aicore__ inline AscendTimerDevice()
    {
        t_addr = nullptr;
        start_cycle = 0;
        block_id = 0;
        group_id = 0;
        subblockid = 0;
        core_id = 0;
        core_count = N_CORE_COUNT;
        timing_counter_size = N_TIMING_COUNTER;
        total_buffer_size = N_TIMING_COUNTER + DYNAMIC_ITER_TOTAL_SIZE;
        for (int i = 0; i < DYNAMIC_TYPE_COUNT; ++i) {
            dynamic_start_cycles[i] = 0;
            iter_counters[i] = 0;
            type_valid[i] = false;
        }
    }

    __aicore__ inline void Init(GM_ADDR timeAddr)
    {
        t_addr = timeAddr;
        block_id = AscendC::GetBlockIdx();
        group_id = block_id;
        subblockid = 0;
        core_id = block_id * 3;
        core_count = static_cast<int>(AscendC::GetBlockNum()) * 3;
        timing_counter_size = N_TIMING_COUNTER_PER_CORE_ALIGN * core_count;
        total_buffer_size = timing_counter_size + DYNAMIC_ITER_PER_CORE_ALIGN * core_count;

        if ASCEND_IS_AIV {
            int r = AscendC::GetTaskRation();
            group_id = r > 0 ? block_id / r : block_id;
            subblockid = AscendC::GetSubBlockIdx();
            core_id = group_id * 3 + subblockid + 1;
        }

        for (int i = 0; i < DYNAMIC_TYPE_COUNT; ++i) {
            dynamic_start_cycles[i] = 0;
            iter_counters[i] = 0;
            type_valid[i] = false;
        }
        ZeroAll();
    }

    __aicore__ inline void Tik()
    {
        AscendC::PipeBarrier<PIPE_ALL>();
        start_cycle = AscendC::GetSystemCycle();
    }

    __aicore__ inline void Tik(DynamicTimingType type)
    {
        AscendC::PipeBarrier<PIPE_ALL>();
        int typeIdx = static_cast<int>(type);
        int iter = iter_counters[typeIdx];
        int timingIdx = FIXED_TIMING_COUNT + typeIdx * MAX_DYNAMIC_ITER + iter;
        int32_t adjustedIdx = CalculateIndex(timingIdx);
        int64_t start = AscendC::GetSystemCycle();

        if (iter < MAX_DYNAMIC_ITER && (adjustedIdx > 0 || timingIdx == 0)) {
            AscendC::GlobalTensor<int64_t> tensor;
            tensor.SetGlobalBuffer((__gm__ int64_t *)t_addr);
            tensor(adjustedIdx) = start;
        }
        dynamic_start_cycles[typeIdx] = start;
        type_valid[typeIdx] = true;
    }

    template <typename ModeTag = Overwrite>
    __aicore__ inline void Tok(FixedTiming timing)
    {
        Tok<ModeTag>(static_cast<int32_t>(timing));
    }

    template <typename ModeTag = Overwrite>
    __aicore__ inline void Tok(int32_t timingIdx)
    {
        AscendC::PipeBarrier<PIPE_ALL>();
        int32_t adjustedIdx = CalculateIndex(timingIdx);
        if (adjustedIdx < 0 || (adjustedIdx == 0 && timingIdx != 0)) {
            return;
        }

        int64_t end = AscendC::GetSystemCycle();
        AscendC::GlobalTensor<int64_t> tensor;
        tensor.SetGlobalBuffer((__gm__ int64_t *)t_addr);
        tensor(adjustedIdx) = start_cycle;
        tensor(adjustedIdx + 1) = end;
    }

    template <typename ModeTag = Overwrite>
    __aicore__ inline void Tok(DynamicTimingType type)
    {
        int typeIdx = static_cast<int>(type);
        if (!type_valid[typeIdx]) {
            return;
        }

        AscendC::PipeBarrier<PIPE_ALL>();
        int iter = iter_counters[typeIdx];
        if (iter >= MAX_DYNAMIC_ITER) {
            type_valid[typeIdx] = false;
            return;
        }

        int64_t end = AscendC::GetSystemCycle();
        int64_t elapsed = end - dynamic_start_cycles[typeIdx];
        AscendC::GlobalTensor<int64_t> tensor;
        tensor.SetGlobalBuffer((__gm__ int64_t *)t_addr);

        if constexpr (std::is_same_v<ModeTag, Accumulate>) {
            int timingIdx = FIXED_TIMING_COUNT + typeIdx * MAX_DYNAMIC_ITER;
            int32_t adjustedIdx = CalculateIndex(timingIdx);
            if (adjustedIdx > 0 || timingIdx == 0) {
                if (iter == 0) {
                    tensor(adjustedIdx) = 0;
                    tensor(adjustedIdx + 1) = elapsed;
                } else {
                    tensor(adjustedIdx + 1) = tensor(adjustedIdx + 1) + elapsed;
                }
            }
            WriteIterCount(typeIdx, -(iter + 1));
        } else {
            int timingIdx = FIXED_TIMING_COUNT + typeIdx * MAX_DYNAMIC_ITER + iter;
            int32_t adjustedIdx = CalculateIndex(timingIdx);
            if (adjustedIdx > 0 || timingIdx == 0) {
                tensor(adjustedIdx + 1) = end;
            }
            WriteIterCount(typeIdx, iter + 1);
        }

        iter_counters[typeIdx] = iter + 1;
        type_valid[typeIdx] = false;
    }

private:
    __aicore__ inline void ZeroAll()
    {
        if (t_addr == nullptr || core_id < 0 || core_id >= core_count) {
            return;
        }

        AscendC::GlobalTensor<int64_t> tensor;
        tensor.SetGlobalBuffer((__gm__ int64_t *)t_addr);
        int32_t base = CoreBaseOffset();
        for (int i = 0; i < N_TIMING_COUNTER_PER_CORE_ALIGN; ++i) {
            int32_t idx = base + i;
            if (idx < timing_counter_size) {
                tensor(idx) = 0;
            }
        }

        int32_t iterBase = timing_counter_size + core_id * DYNAMIC_ITER_PER_CORE_ALIGN;
        for (int i = 0; i < DYNAMIC_TYPE_COUNT; ++i) {
            int32_t idx = iterBase + i;
            if (idx < total_buffer_size) {
                tensor(idx) = 0;
            }
        }
    }

    __aicore__ inline int32_t CoreBaseOffset()
    {
        if ASCEND_IS_AIV {
            return group_id * N_TIMING_COUNTER_PER_CORE_ALIGN * 3 +
                   N_TIMING_COUNTER_PER_CORE_ALIGN * (1 + subblockid);
        }
        return group_id * N_TIMING_COUNTER_PER_CORE_ALIGN * 3;
    }

    __aicore__ inline int32_t CalculateIndex(int32_t idx)
    {
        if (idx * 2 >= N_TIMING_COUNTER_PER_CORE_ALIGN) {
            return 0;
        }
        int32_t finalIdx = CoreBaseOffset() + idx * 2;
        return finalIdx >= timing_counter_size ? 0 : finalIdx;
    }

    __aicore__ inline void WriteIterCount(int typeIdx, int64_t value)
    {
        int32_t iterIdx = timing_counter_size + core_id * DYNAMIC_ITER_PER_CORE_ALIGN + typeIdx;
        if (iterIdx < total_buffer_size) {
            AscendC::GlobalTensor<int64_t> tensor;
            tensor.SetGlobalBuffer((__gm__ int64_t *)t_addr);
            tensor(iterIdx) = value;
        }
    }
};

} // namespace ascend_timer

#endif // ASCEND_TIMER_KIT_ASCEND_TIMER_DEVICE_HPP
