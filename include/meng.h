#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

/*
 * Shared-library visibility:
 * - When building the DLL/shared object, define MENG_BUILDING_DLL.
 * - Consumers of the DLL get MENG_DLL from the CMake imported target.
 * - Static builds leave both undefined; MENG_API is just the linkage specifier.
 */
#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MENG_BUILDING_DLL)
#    define MENG_API_EXPORT __declspec(dllexport)
#  elif defined(MENG_DLL)
#    define MENG_API_EXPORT __declspec(dllimport)
#  else
#    define MENG_API_EXPORT
#  endif
#else
#  if defined(__GNUC__) && (__GNUC__ >= 4)
#    define MENG_API_EXPORT __attribute__((visibility("default")))
#  else
#    define MENG_API_EXPORT
#  endif
#endif

#ifdef __cplusplus
#  define MENG_API extern "C" MENG_API_EXPORT
#else
#  define MENG_API MENG_API_EXPORT
#endif

#define MENG_VERSION "1.1.0"
#define MENG_VERSION_NUM 110
#define MENG_AUTHOR "esrrhs@163.com"

/* stacksize == 0 in meng_create() selects this default. */
#define MENG_DEFAULT_STACK_SIZE (64 * 1024)

/*
 * After rounding up to 16 bytes, stacksize must be in
 * [MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE].
 * The minimum leaves room for ABI startup (Windows x64 subtracts 40 bytes
 * from the initial stack pointer), the trampoline, and Debug frames on
 * supported platforms (2 KiB was too tight on Windows x64 Debug).
 */
#define MENG_MIN_STACK_SIZE (8 * 1024)
#define MENG_MAX_STACK_SIZE (1024u * 1024u * 1024u)
#define MENG_MAX_ARG_SIZE   MENG_MAX_STACK_SIZE

typedef struct meng meng;

/* 协程入口函数类型 */
typedef void (*meng_main)(meng * m, void * arg, size_t argsize);

/* Optional contract-failure observer. Default is silent (no CRT I/O). */
typedef void (*meng_contract_fail_fn)(const char * msg);

/*
 * 创建一个协程。
 * func: 协程入口函数（不可为 NULL）
 * stacksize: 协程栈大小（字节）。0 表示使用 MENG_DEFAULT_STACK_SIZE。
 *            会向上对齐到 16 字节，且必须落在 [MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE]。
 * arg: 传递给协程的参数指针（会被拷贝到独立的参数缓冲区中）
 * argsize: 参数大小（字节），上限为 MENG_MAX_ARG_SIZE
 *
 * 失败返回 NULL（func 为空、尺寸非法或对齐/加法溢出、分配失败），不修改 errno 约定以外的状态。
 */
MENG_API meng * meng_create(meng_main func, size_t stacksize, const void * arg, size_t argsize);

/* 执行协程（从起点或上次 yield 处继续，直到 yield 或执行完毕）。
 * 对已结束、正在运行（包括自恢复 / 并发重入）的句柄直接拒绝，不切换。
 * On Windows, the calling thread is converted to a fiber on first successful
 * meng_run; if ConvertThreadToFiber fails, the run is rejected and the
 * handle remains restartable (status back to start). */
MENG_API void meng_run(meng * m);

/* 判断协程是否已执行完毕（m 为 NULL 时视为已结束） */
MENG_API bool meng_end(meng * m);

/*
 * 释放并销毁协程。
 * 不会展开挂起中的栈，因此栈上局部对象的析构函数不会运行。
 * 对正在运行的句柄会拒绝释放。NULL 为 no-op。
 */
MENG_API void meng_delete(meng * m);

/* 主动让出执行权，切换回调用者。
 * 仅允许对当前线程正在运行的句柄调用；其它句柄（含 NULL）被拒绝 / 忽略。 */
MENG_API void meng_yield(meng * m);

/* 获取当前正在执行的协程指针（如果在主执行流中则返回 NULL） */
MENG_API meng * meng_running(void);

/* 当前正在执行的协程主动让出执行权（无线程内当前协程时为 no-op） */
MENG_API void meng_yield_current(void);

/* 获取协程绑定的参数地址 */
MENG_API void * meng_get_arg(meng * m);

/* 获取协程绑定的参数大小 */
MENG_API size_t meng_get_arg_size(meng * m);

/* 获取协程栈大小（对齐后的可用栈容量，不含保护页与金丝雀） */
MENG_API size_t meng_get_stack_size(meng * m);

/* True when this handle has a protected guard page below its stack.
 * False for NULL, for builds with MENG_GUARD_PAGE=OFF, or when
 * mmap/VirtualAlloc failed and create fell back to malloc. */
MENG_API bool meng_has_guard_page(const meng * m);

/*
 * Install or clear an optional contract-failure hook (pass NULL to clear).
 * Default behavior with no hook is silent rejection.
 * The hook may run on a custom coroutine stack (for example when rejecting
 * meng_yield of a non-current handle). Do not call CRT stdio (fprintf,
 * fflush, etc.) from the hook on Windows Debug; prefer write(2) / WriteFile
 * or lock-free bookkeeping only.
 */
MENG_API void meng_set_contract_fail_hook(meng_contract_fail_fn hook);
