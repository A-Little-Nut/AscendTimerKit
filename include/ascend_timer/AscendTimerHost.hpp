#ifndef ASCEND_TIMER_KIT_ASCEND_TIMER_HOST_HPP
#define ASCEND_TIMER_KIT_ASCEND_TIMER_HOST_HPP

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "acl/acl_rt.h"
#include "ascend_timer/AscendTimer.hpp"

namespace ascend_timer {

class AscendTimerHost {
public:
    static constexpr float kCycleToTimeBase = 50.0f;
    static constexpr int kCoresPerGroup = 3;
    static inline int runtimePlatformCoreNum = ASCEND_TIMER_DEFAULT_BLOCK_NUM;

    struct TimerResult {
        int coreCount = N_CORE_COUNT;
        int timingCounterSize = N_TIMING_COUNTER;
        int dynamicIterTotalSize = DYNAMIC_ITER_TOTAL_SIZE;
        std::vector<int64_t> baseCycleData;
        std::vector<int64_t> dynamicActualIterPerCore;
        std::vector<int64_t> dynamicActualIterMax;
        std::vector<bool> isAccumulate;
    };

    static inline void ConfigureCoreNum(int coreNum)
    {
        runtimePlatformCoreNum = coreNum > 0 ? coreNum : ASCEND_TIMER_DEFAULT_BLOCK_NUM;
    }

    static inline int GetTimerCoreCount()
    {
        return ascend_timer::GetTimerCoreCount(runtimePlatformCoreNum);
    }

    static inline int GetTimerCoreCount(int coreNum)
    {
        return ascend_timer::GetTimerCoreCount(coreNum);
    }

    static inline int GetTimingCounterSize()
    {
        return ascend_timer::GetTimingCounterSize(runtimePlatformCoreNum);
    }

    static inline int GetTimingCounterSize(int coreNum)
    {
        return ascend_timer::GetTimingCounterSize(coreNum);
    }

    static inline int GetDynamicIterTotalSize()
    {
        return ascend_timer::GetDynamicIterTotalSize(runtimePlatformCoreNum);
    }

    static inline int GetDynamicIterTotalSize(int coreNum)
    {
        return ascend_timer::GetDynamicIterTotalSize(coreNum);
    }

    static inline int GetTotalTimerBufferSize()
    {
        return ascend_timer::GetTotalBufferSize(runtimePlatformCoreNum);
    }

    static inline int GetTotalTimerBufferSize(int coreNum)
    {
        return ascend_timer::GetTotalBufferSize(coreNum);
    }

    static inline TimerResult GetTimeResult(void *deviceAddr)
    {
        return GetTimeResult(deviceAddr, runtimePlatformCoreNum);
    }

    static inline TimerResult GetTimeResult(void *deviceAddr, int coreNum)
    {
        TimerResult result;
        result.coreCount = ascend_timer::GetTimerCoreCount(coreNum);
        result.timingCounterSize = ascend_timer::GetTimingCounterSize(coreNum);
        result.dynamicIterTotalSize = ascend_timer::GetDynamicIterTotalSize(coreNum);

        int totalBufferSize = ascend_timer::GetTotalBufferSize(coreNum);
        std::vector<int64_t> allData(totalBufferSize, 0);
        auto ret = aclrtMemcpy(
            allData.data(),
            totalBufferSize * sizeof(int64_t),
            deviceAddr,
            totalBufferSize * sizeof(int64_t),
            ACL_MEMCPY_DEVICE_TO_HOST);
        if (ret != ACL_SUCCESS) {
            std::cerr << "[AscendTimer] aclrtMemcpy device to host failed: " << ret << std::endl;
            result.coreCount = 0;
            result.timingCounterSize = 0;
            result.dynamicIterTotalSize = 0;
            result.dynamicActualIterMax.assign(DYNAMIC_TYPE_COUNT, 0);
            result.isAccumulate.assign(DYNAMIC_TYPE_COUNT, false);
            return result;
        }

        result.baseCycleData.assign(allData.begin(), allData.begin() + result.timingCounterSize);
        result.dynamicActualIterPerCore.assign(allData.begin() + result.timingCounterSize, allData.end());
        result.dynamicActualIterMax.assign(DYNAMIC_TYPE_COUNT, 0);
        result.isAccumulate.assign(DYNAMIC_TYPE_COUNT, false);

        for (int core = 0; core < result.coreCount; ++core) {
            int offset = core * DYNAMIC_ITER_PER_CORE_ALIGN;
            for (int type = 0; type < DYNAMIC_TYPE_COUNT; ++type) {
                int idx = offset + type;
                if (idx >= static_cast<int>(result.dynamicActualIterPerCore.size())) {
                    continue;
                }
                int64_t val = result.dynamicActualIterPerCore[idx];
                if (val < 0) {
                    result.isAccumulate[type] = true;
                    val = -val;
                    result.dynamicActualIterPerCore[idx] = val;
                }
                result.dynamicActualIterMax[type] =
                    std::max(result.dynamicActualIterMax[type], val);
            }
        }
        return result;
    }

    static inline bool WriteAllTimerResults(
        const std::string &rawFilename,
        const std::string &durationFilename,
        const TimerResult &result)
    {
        return WriteTimeResultsRaw(rawFilename, result) &&
               WriteTimeResultsDuration(durationFilename, result);
    }

private:
    static inline const std::unordered_map<int, std::string> fixedNameMap = {
#define X(name) {static_cast<int>(FixedTiming::name), #name},
        ASCEND_TIMER_FIXED_LIST
#undef X
    };

    static inline const std::unordered_map<DynamicTimingType, std::string> dynamicNameMap = {
#define X(name) {DynamicTimingType::name, #name},
        ASCEND_TIMER_DYNAMIC_LIST
#undef X
    };

    static inline float CycleToTime(int64_t cycles)
    {
        return static_cast<float>(cycles) / kCycleToTimeBase;
    }

    static inline int GetDynamicTimingIdx(DynamicTimingType type, int iter)
    {
        return FIXED_TIMING_COUNT + static_cast<int>(type) * MAX_DYNAMIC_ITER + iter;
    }

    static inline bool ParseDynamicName(const std::string &name, DynamicTimingType &type, int &iter)
    {
        for (const auto &pair : dynamicNameMap) {
            if (pair.second == name) {
                type = pair.first;
                iter = 0;
                return true;
            }
        }

        auto pos = name.find_last_of('_');
        if (pos == std::string::npos) {
            return false;
        }
        std::string prefix = name.substr(0, pos);
        try {
            iter = std::stoi(name.substr(pos + 1));
        } catch (...) {
            return false;
        }

        for (const auto &pair : dynamicNameMap) {
            if (pair.second == prefix) {
                type = pair.first;
                return true;
            }
        }
        return false;
    }

    static inline std::vector<std::string> GetTimingNames(const TimerResult &result)
    {
        std::vector<std::string> names;
        for (int i = 0; i < FIXED_TIMING_COUNT; ++i) {
            auto it = fixedNameMap.find(i);
            names.push_back(it != fixedNameMap.end() ? it->second : "UNKNOWN_FIXED");
        }

        for (int t = 0; t < DYNAMIC_TYPE_COUNT; ++t) {
            auto type = static_cast<DynamicTimingType>(t);
            auto it = dynamicNameMap.find(type);
            if (it == dynamicNameMap.end()) {
                continue;
            }
            int64_t maxIter = t < static_cast<int>(result.dynamicActualIterMax.size())
                ? result.dynamicActualIterMax[t]
                : 0;
            if (maxIter <= 0) {
                continue;
            }
            if (t < static_cast<int>(result.isAccumulate.size()) && result.isAccumulate[t]) {
                names.push_back(it->second);
            } else {
                for (int iter = 0; iter < maxIter; ++iter) {
                    names.push_back(it->second + "_" + std::to_string(iter));
                }
            }
        }
        return names;
    }

    static inline int BaseIndexForCore(int logicalCore)
    {
        int groupId = logicalCore / kCoresPerGroup;
        int subGroupId = logicalCore % kCoresPerGroup;
        return groupId * N_TIMING_COUNTER_PER_CORE_ALIGN * kCoresPerGroup +
               subGroupId * N_TIMING_COUNTER_PER_CORE_ALIGN;
    }

    static inline bool WriteTimeResultsRaw(const std::string &filename, const TimerResult &result)
    {
        std::ofstream out(filename);
        if (!out.is_open()) {
            return false;
        }
        auto names = GetTimingNames(result);
        out << "group_id,core_type,sub_group_id";
        for (const auto &name : names) {
            out << "," << name << "_start_cycle," << name << "_end_cycle," << name << "_duration_us";
        }
        WriteIterHeaders(out, result);
        out << "\n";
        WriteRows(out, result, names, true);
        return true;
    }

    static inline bool WriteTimeResultsDuration(const std::string &filename, const TimerResult &result)
    {
        std::ofstream out(filename);
        if (!out.is_open()) {
            return false;
        }
        auto names = GetTimingNames(result);
        out << "group_id,core_type,sub_group_id";
        for (const auto &name : names) {
            out << "," << name << "_duration(us)";
        }
        WriteIterHeaders(out, result);
        out << "\n";
        WriteRows(out, result, names, false);
        return true;
    }

    static inline void WriteIterHeaders(std::ofstream &out, const TimerResult &result)
    {
        for (int t = 0; t < DYNAMIC_TYPE_COUNT; ++t) {
            if (t < static_cast<int>(result.dynamicActualIterMax.size()) &&
                result.dynamicActualIterMax[t] <= 0) {
                continue;
            }
            auto type = static_cast<DynamicTimingType>(t);
            auto it = dynamicNameMap.find(type);
            if (it != dynamicNameMap.end()) {
                out << "," << it->second << "_IterCount";
            }
        }
    }

    static inline void WriteRows(
        std::ofstream &out,
        const TimerResult &result,
        const std::vector<std::string> &names,
        bool raw)
    {
        for (int core = 0; core < result.coreCount; ++core) {
            int groupId = core / kCoresPerGroup;
            int subGroupId = core % kCoresPerGroup;
            const char *coreType = subGroupId == 0 ? "AIC" : "AIV";
            int visibleSubId = subGroupId == 0 ? 0 : subGroupId - 1;
            int baseIndex = BaseIndexForCore(core);

            out << groupId << "," << coreType << "," << visibleSubId;
            for (int nameIdx = 0; nameIdx < static_cast<int>(names.size()); ++nameIdx) {
                int elementIdx = -1;
                if (nameIdx < FIXED_TIMING_COUNT) {
                    elementIdx = baseIndex + nameIdx * 2;
                } else {
                    DynamicTimingType dynType;
                    int iter = 0;
                    if (ParseDynamicName(names[nameIdx], dynType, iter)) {
                        elementIdx = baseIndex + GetDynamicTimingIdx(dynType, iter) * 2;
                    }
                }

                int64_t start = 0;
                int64_t end = 0;
                float duration = 0.0f;
                if (elementIdx >= 0 &&
                    elementIdx + 1 < result.timingCounterSize &&
                    elementIdx + 1 < static_cast<int>(result.baseCycleData.size())) {
                    start = result.baseCycleData[elementIdx];
                    end = result.baseCycleData[elementIdx + 1];
                    duration = start == 0 ? CycleToTime(end) :
                        (end > start ? CycleToTime(end - start) : 0.0f);
                }
                if (raw) {
                    out << "," << start << "," << end << "," << duration;
                } else {
                    out << "," << duration;
                }
            }

            for (int t = 0; t < DYNAMIC_TYPE_COUNT; ++t) {
                if (t < static_cast<int>(result.dynamicActualIterMax.size()) &&
                    result.dynamicActualIterMax[t] <= 0) {
                    continue;
                }
                int idx = core * DYNAMIC_ITER_PER_CORE_ALIGN + t;
                int64_t iter = idx < static_cast<int>(result.dynamicActualIterPerCore.size())
                    ? result.dynamicActualIterPerCore[idx]
                    : 0;
                out << "," << iter;
            }
            out << "\n";
        }
    }
};

} // namespace ascend_timer

#endif // ASCEND_TIMER_KIT_ASCEND_TIMER_HOST_HPP
