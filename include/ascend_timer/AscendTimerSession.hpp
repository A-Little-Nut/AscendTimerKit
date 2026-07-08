#ifndef ASCEND_TIMER_KIT_ASCEND_TIMER_SESSION_HPP
#define ASCEND_TIMER_KIT_ASCEND_TIMER_SESSION_HPP

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "acl/acl_rt.h"
#include "ascend_timer/AscendTimerHost.hpp"

#if defined(_WIN32)
#include <direct.h>
#define ASCEND_TIMER_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#define ASCEND_TIMER_MKDIR(path) mkdir(path, 0777)
#endif

namespace ascend_timer {

class AscendTimerSession {
public:
    struct Options {
        bool enabled = true;
        int rank = 0;
        int callId = -1;
        std::string outputRoot = "output_timer";
        bool printPaths = true;
    };

    AscendTimerSession(const std::string &opName, int blockDim, Options options = {})
        : opName_(Sanitize(opName)), blockDim_(blockDim), options_(options)
    {
#ifdef ENABLE_ASCEND_TIMER
        if (!options_.enabled) {
            return;
        }
        if (options_.callId < 0) {
            options_.callId = NextCallId();
        }
        bufferSizeBytes_ = static_cast<size_t>(AscendTimerHost::GetTotalTimerBufferSize(blockDim_)) *
            sizeof(int64_t);
        if (bufferSizeBytes_ > 0) {
            auto ret = aclrtMalloc(
                reinterpret_cast<void **>(&buffer_),
                bufferSizeBytes_,
                ACL_MEM_MALLOC_HUGE_FIRST);
            if (ret != ACL_SUCCESS) {
                std::fprintf(stderr, "[AscendTimer] aclrtMalloc failed: %d\n", ret);
                buffer_ = nullptr;
                bufferSizeBytes_ = 0;
            }
        }
#else
        (void)blockDim_;
#endif
    }

    ~AscendTimerSession()
    {
#ifdef ENABLE_ASCEND_TIMER
        if (buffer_ != nullptr) {
            aclrtFree(buffer_);
            buffer_ = nullptr;
        }
#endif
    }

    AscendTimerSession(const AscendTimerSession &) = delete;
    AscendTimerSession &operator=(const AscendTimerSession &) = delete;

    uint8_t *device_ptr() const
    {
#ifdef ENABLE_ASCEND_TIMER
        return options_.enabled ? buffer_ : nullptr;
#else
        return nullptr;
#endif
    }

    bool enabled() const
    {
#ifdef ENABLE_ASCEND_TIMER
        return options_.enabled && buffer_ != nullptr;
#else
        return false;
#endif
    }

    bool ExportAfterSync(aclrtStream stream)
    {
#ifdef ENABLE_ASCEND_TIMER
        if (!enabled()) {
            return false;
        }
        auto ret = aclrtSynchronizeStream(stream);
        if (ret != ACL_SUCCESS) {
            std::fprintf(stderr, "[AscendTimer] aclrtSynchronizeStream failed: %d\n", ret);
            return false;
        }
        return Export();
#else
        (void)stream;
        return false;
#endif
    }

    bool Export()
    {
#ifdef ENABLE_ASCEND_TIMER
        if (!enabled()) {
            return false;
        }

        EnsureOutputDirs();
        auto result = AscendTimerHost::GetTimeResult(buffer_, blockDim_);
        std::string rawPath = RawCsvPath();
        std::string durationPath = DurationCsvPath();
        bool ok = AscendTimerHost::WriteAllTimerResults(rawPath, durationPath, result);
        if (options_.printPaths) {
            std::fprintf(stderr, "[AscendTimer] Raw CSV: %s\n", rawPath.c_str());
            std::fprintf(stderr, "[AscendTimer] Duration CSV: %s\n", durationPath.c_str());
        }
        return ok;
#else
        return false;
#endif
    }

    std::string output_dir() const
    {
        return options_.outputRoot + "/" + opName_;
    }

    std::string RawCsvPath() const
    {
        return output_dir() + "/data/timer_rank_" + std::to_string(options_.rank) +
            "_call_" + std::to_string(options_.callId) + "_timeline.csv";
    }

    std::string DurationCsvPath() const
    {
        return output_dir() + "/timer_rank_" + std::to_string(options_.rank) +
            "_call_" + std::to_string(options_.callId) + ".csv";
    }

private:
    static int NextCallId()
    {
        static std::atomic<int> next{0};
        return next.fetch_add(1);
    }

    static std::string Sanitize(const std::string &name)
    {
        std::string out = name.empty() ? "unknown_op" : name;
        for (char &ch : out) {
            bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
            if (!ok) {
                ch = '_';
            }
        }
        return out;
    }

    void EnsureOutputDirs() const
    {
        ASCEND_TIMER_MKDIR(options_.outputRoot.c_str());
        ASCEND_TIMER_MKDIR(output_dir().c_str());
        ASCEND_TIMER_MKDIR((output_dir() + "/data").c_str());
    }

    std::string opName_;
    int blockDim_;
    Options options_;
    uint8_t *buffer_ = nullptr;
    size_t bufferSizeBytes_ = 0;
};

} // namespace ascend_timer

#endif // ASCEND_TIMER_KIT_ASCEND_TIMER_SESSION_HPP
