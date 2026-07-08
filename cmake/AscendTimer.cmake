option(ENABLE_ASCEND_TIMER "Enable AscendTimer profiling instrumentation" OFF)

set(ASCEND_TIMER_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." CACHE PATH "AscendTimer Kit root")

function(add_ascend_timer_include target)
    target_include_directories(${target} PRIVATE "${ASCEND_TIMER_ROOT}/include")
endfunction()

function(add_ascend_timer_host target)
    target_include_directories(${target} PRIVATE "${ASCEND_TIMER_ROOT}/include")
    if(ENABLE_ASCEND_TIMER)
        target_compile_definitions(${target} PRIVATE ENABLE_ASCEND_TIMER ENABLE_TIMER)
    endif()
endfunction()

function(add_ascend_timer_kernel_ccec target)
    target_include_directories(${target} PRIVATE "${ASCEND_TIMER_ROOT}/include")
    if(ENABLE_ASCEND_TIMER)
        target_compile_definitions(${target} PRIVATE ENABLE_ASCEND_TIMER ENABLE_TIMER)
        target_compile_options(${target} PRIVATE --cce-aicore-block-local-init)
    endif()
endfunction()

function(add_ascend_timer_compile_options target)
    message(WARNING "add_ascend_timer_compile_options() is deprecated. Use add_ascend_timer_kernel_ccec() for CCEC kernel targets or add_ascend_timer_host() for host targets.")
    add_ascend_timer_kernel_ccec(${target})
endfunction()

function(ascend_timer_kernel_flags out_var)
    if(ENABLE_ASCEND_TIMER)
        set(${out_var}
            -I${ASCEND_TIMER_ROOT}/include
            -DENABLE_ASCEND_TIMER
            -DENABLE_TIMER
            --cce-aicore-block-local-init
            PARENT_SCOPE)
    else()
        set(${out_var} -I${ASCEND_TIMER_ROOT}/include PARENT_SCOPE)
    endif()
endfunction()
