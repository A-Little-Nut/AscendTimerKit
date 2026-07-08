#ifndef ASCEND_TIMER_KIT_ASCEND_TIMER_MACROS_HPP
#define ASCEND_TIMER_KIT_ASCEND_TIMER_MACROS_HPP

#include "ascend_timer/AscendTimerDevice.hpp"

#ifdef ENABLE_ASCEND_TIMER
#define ASCEND_TIMER_DECLARE(name) ascend_timer::AscendTimerDevice name
#define ASCEND_TIMER_INIT(name, buffer) \
    do {                               \
        if ((buffer) != nullptr) {     \
            (name).Init(buffer);       \
            (name).Tik();              \
        }                              \
    } while (0)
#define ASCEND_TIMER_KERNEL_END(name)                                      \
    do {                                                                  \
        if ((name).t_addr != nullptr) {                                    \
            (name).Tok<Overwrite>(ascend_timer::KERNEL_TIMING_IDX);        \
        }                                                                 \
    } while (0)
#define ASCEND_TIMER_TIK(name, item) \
    do { if ((name).t_addr != nullptr) { (name).Tik(ascend_timer::item); } } while (0)
#define ASCEND_TIMER_TOK(name, item) \
    do { if ((name).t_addr != nullptr) { (name).Tok<Overwrite>(ascend_timer::item); } } while (0)
#define ASCEND_TIMER_TOK_ACC(name, item) \
    do { if ((name).t_addr != nullptr) { (name).Tok<Accumulate>(ascend_timer::item); } } while (0)
#else
#define ASCEND_TIMER_DECLARE(name)
#define ASCEND_TIMER_INIT(name, buffer) do { (void)(buffer); } while (0)
#define ASCEND_TIMER_KERNEL_END(name) do { } while (0)
#define ASCEND_TIMER_TIK(name, item) do { } while (0)
#define ASCEND_TIMER_TOK(name, item) do { } while (0)
#define ASCEND_TIMER_TOK_ACC(name, item) do { } while (0)
#endif

#endif // ASCEND_TIMER_KIT_ASCEND_TIMER_MACROS_HPP
