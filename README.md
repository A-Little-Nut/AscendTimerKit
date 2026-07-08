# AscendTimer Kit

AscendTimer Kit is a small, reusable profiling helper for Ascend C custom
operators. It records high-resolution device-side `GetSystemCycle()` timestamps
inside AIC/AIV kernels, copies the result back on the host, exports CSV files,
and optionally converts them to Chrome Tracing JSON.

This package is a refactored, easier-to-integrate version of the original
AscendTimer utility from `catccos/tools`.

## What It Provides

- Header-only timer definitions shared by host and device.
- Device-side `AscendTimerDevice` for `Tik/Tok` instrumentation.
- Host-side `AscendTimerSession` RAII wrapper for buffer allocation, export, and
  cleanup.
- Kernel macros that compile to no-ops when profiling is disabled.
- CMake helper for enabling `ENABLE_ASCEND_TIMER`.
- `process.py` postprocessor for Chrome Tracing timeline visualization.

## Directory Layout

```text
ascend_timer_kit/
  README.md
  cmake/
    AscendTimer.cmake
  include/
    ascend_timer/
      AscendTimer.hpp
      AscendTimerDevice.hpp
      AscendTimerHost.hpp
      AscendTimerMacros.hpp
      AscendTimerSession.hpp
  tools/
    process.py
```

## Quick Start

Copy `ascend_timer_kit/` into your Ascend C project, then add the include path:

```cmake
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ascend_timer_kit/cmake")
include(AscendTimer)

add_ascend_timer_host(my_host_target)
add_ascend_timer_kernel_ccec(my_kernel_target)
```

Build with profiling enabled:

```bash
cmake -DENABLE_ASCEND_TIMER=ON ..
make
```

When disabled, all device-side timer macros become empty and the runtime cost is
zero apart from code that you explicitly keep in your host wrapper.

## Host-Side Usage

For a direct ACL launcher:

```cpp
#include "ascend_timer/AscendTimerSession.hpp"

void LaunchMyOp(aclrtStream stream, uint32_t blockDim, /* args */)
{
    ascend_timer::AscendTimerSession timer("my_op", blockDim);

    my_kernel<<<blockDim, nullptr, stream>>>(
        /* normal args */,
        timer.device_ptr()
    );

    timer.ExportAfterSync(stream);
}
```

`AscendTimerSession` automatically:

- configures the expected core count from `blockDim`;
- allocates the device timer buffer when `ENABLE_ASCEND_TIMER` is enabled;
- synchronizes the stream before export;
- writes both raw timeline CSV and duration CSV;
- frees the device buffer in its destructor;
- appends `rank` and `call_id` to file names to avoid overwriting repeated calls.

Prefer `AscendTimerSession` for new integrations. The lower-level
`AscendTimerHost::ConfigureCoreNum()` API is kept only for compatibility with
older hand-written launchers; it stores process-global state and is not ideal
for concurrent Torch/operator launches.

The default output layout is:

```text
output_timer/
  my_op/
    timer_rank_0_call_0.csv
    data/
      timer_rank_0_call_0_timeline.csv
```

## Torch Extension Usage

Use AscendTimer in the C++/host wrapper of your PyTorch custom operator. Python
should only pass a switch such as `enable_timer=True`; it should not allocate
ACL memory or call `AscendTimerHost` directly.

### 1. Expected Call Path

```text
Python torch call
  -> C++/Torch extension wrapper
    -> AscendTimerSession allocates device timer buffer
    -> wrapper launches Ascend C kernel(..., timer.device_ptr())
    -> wrapper synchronizes and exports CSV when timer is enabled
```

### 2. Python API

Expose a boolean profiling switch from your extension:

```python
import torch
import my_ext

x = torch.randn((1024, 1024), device="npu", dtype=torch.float16)

# Normal path: no timer output, no forced profiling sync.
y = my_ext.my_op(x, False)

# Profiling path: exports output_timer/my_torch_op/*.csv.
y = my_ext.my_op(x, True)
```

You can also hide the switch behind an environment variable in C++ if you do not
want to change the Python call signature.

### 3. C++ Wrapper

Create `AscendTimerSession` around the kernel launch. The session owns the
device timer buffer and frees it automatically.

```cpp
#include <cstdlib>
#include "ascend_timer/AscendTimerSession.hpp"

torch::Tensor my_op(torch::Tensor x, bool enableTimer)
{
    auto y = torch::empty_like(x);

    // Replace these helpers with the stream/rank utilities from your runtime.
    auto stream = GetAclStreamFromYourRuntime();
    uint32_t blockDim = 20;

    ascend_timer::AscendTimerSession::Options options;
    options.enabled = enableTimer;
    options.rank = GetRankIdOrZero();

    ascend_timer::AscendTimerSession timer("my_torch_op", blockDim, options);

    my_kernel<<<blockDim, nullptr, stream>>>(
        /* normal kernel args */,
        timer.device_ptr()
    );

    if (enableTimer) {
        timer.ExportAfterSync(stream);
    }
    return y;
}
```

If you prefer environment-variable control:

```cpp
bool enableTimer = std::getenv("ASCEND_TIMER_ENABLE") != nullptr;
```

Run:

```bash
ASCEND_TIMER_ENABLE=1 python test_my_op.py
```

### 4. Kernel Signature

Keep the final `timerBuffer` argument in both timer-enabled and timer-disabled
builds. When timer is disabled, `timer.device_ptr()` returns `nullptr` and the
device macros compile to no-ops.

```cpp
#include "ascend_timer/AscendTimerMacros.hpp"

extern "C" __global__ __aicore__
void my_kernel(/* normal kernel args */, GM_ADDR timerBuffer)
{
    ASCEND_TIMER_DECLARE(timer);
    ASCEND_TIMER_INIT(timer, timerBuffer);

    ASCEND_TIMER_TIK(timer, AIC);
    // compute section
    ASCEND_TIMER_TOK(timer, AIC);

    ASCEND_TIMER_KERNEL_END(timer);
}
```

### 5. CMake

For the Torch extension or host wrapper target:

```cmake
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ascend_timer_kit/cmake")
include(AscendTimer)

add_ascend_timer_host(my_torch_extension_target)
```

For a normal CMake CCEC kernel target:

```cmake
add_ascend_timer_kernel_ccec(my_kernel_target)
```

If your project builds the kernel with a custom `ccec` command:

```cmake
ascend_timer_kernel_flags(TIMER_FLAGS)

add_custom_command(
    OUTPUT ${KERNEL_SO}
    COMMAND ${CCEC} ${TIMER_FLAGS} ... -o ${KERNEL_SO}
)
```

### 6. Output

One Python process repeatedly calling the same op produces separate files:

```text
output_timer/
  my_torch_op/
    timer_rank_0_call_0.csv
    timer_rank_0_call_1.csv
    data/
      timer_rank_0_call_0_timeline.csv
      timer_rank_0_call_1_timeline.csv
```

For distributed runs, set `options.rank` to your real rank id so every process
writes distinct files.

### 7. Visualize

```bash
python3 ascend_timer_kit/tools/process.py ./output_timer/my_torch_op my_torch_op
```

Open Chrome, visit `chrome://tracing`, and load the generated JSON file.

Only enable timer mode for debugging or benchmarking. `ExportAfterSync()` calls
`aclrtSynchronizeStream()`, which intentionally breaks asynchronous execution so
that the host can safely copy the timer buffer.

## Kernel-Side Usage

Add a final kernel argument for the timer buffer:

```cpp
// Include your Ascend C runtime header first if your project does not already
// include it before this point. AscendTimerDevice tries to include
// kernel_operator.h when available, but some projects provide GM_ADDR and
// AscendC symbols through their own wrapper headers.
#include "ascend_timer/AscendTimerDevice.hpp"
#include "ascend_timer/AscendTimerMacros.hpp"

extern "C" __global__ __aicore__ void my_kernel(/* args */, GM_ADDR timerBuffer)
{
    ASCEND_TIMER_DECLARE(timer);
    ASCEND_TIMER_INIT(timer, timerBuffer);

    ASCEND_TIMER_TIK(timer, AIC);
    // AIC compute work
    ASCEND_TIMER_TOK(timer, AIC);

    ASCEND_TIMER_TIK(timer, AIV);
    // AIV communication or copy work
    ASCEND_TIMER_TOK(timer, AIV);

    ASCEND_TIMER_KERNEL_END(timer);
}
```

Keep this final `timerBuffer` argument in both timer-enabled and timer-disabled
builds. When `ENABLE_ASCEND_TIMER` is off, `AscendTimerSession::device_ptr()`
returns `nullptr` and the `ASCEND_TIMER_*` macros compile to no-ops, so the
launch signature remains stable.

For accumulated statistics:

```cpp
ASCEND_TIMER_TIK(timer, AIV_RS);
// repeated wait/copy section
ASCEND_TIMER_TOK_ACC(timer, AIV_RS);
```

`Overwrite` mode records one column per iteration, such as `AIC_0`,
`AIC_1`, `AIC_2`. `Accumulate` mode stores only one total duration column.

## Adding Timer Items

Edit `include/ascend_timer/AscendTimer.hpp`.

Fixed items are recorded once per kernel:

```cpp
#define ASCEND_TIMER_FIXED_LIST \
    X(KERNEL_TIMING_IDX)        \
    X(MY_KERNEL_STAGE)
```

Dynamic items can be recorded repeatedly:

```cpp
#define ASCEND_TIMER_DYNAMIC_LIST \
    X(AIC)                       \
    X(AIV)                       \
    X(AIV_RS)                    \
    X(AIV_AG)                    \
    X(AIV_LOCAL_COPY)            \
    X(AIC_MATMUL)
```

Naming convention:

- names starting with `AIC` are placed on AIC lanes in the timeline;
- names starting with `AIV` are placed on AIV lanes;
- other names are exported to CSV but ignored by timeline visualization.

## Timeline Visualization

After a run:

```bash
python3 ascend_timer_kit/tools/process.py ./output_timer/my_op my_op
```

Open Chrome, visit `chrome://tracing`, and load the generated JSON file.

## Important Notes

- `MAX_DYNAMIC_ITER` defaults to `150`; extra dynamic iterations are dropped.
- Timer points insert `PipeBarrier<PIPE_ALL>()`, so use this for profiling and
  diagnosis, not final performance numbers.
- Some Ascend C targets may not support `--cce-aicore-block-local-init`. If your
  compiler rejects it, keep the host/session layer but adapt the device-side
  storage style for your target.
- `AscendTimer.hpp` no longer depends on `catccos/utils/info.h`; set
  `ASCEND_TIMER_DEFAULT_BLOCK_NUM` before including it if your default block
  count is not `20`.
