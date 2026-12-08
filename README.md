# libmeng

[![CI](https://github.com/esrrhs/libmeng/actions/workflows/ci.yml/badge.svg)](https://github.com/esrrhs/libmeng/actions/workflows/ci.yml)

[English](README.md) | [中文](README_ZH.md)

**libmeng** is a lightweight, ultra-fast, cross-platform coroutine / fiber library written in C and modern C++. Designed for high-performance concurrent systems, it provides ultra-low latency context switching (~25 ns) and supports tens of millions of concurrent coroutines.

---

## 🌟 Key Features

- **Blazing Fast Context Switching**: Handcrafted lightweight assembly switching achieves latency down to **~25 ns** per context switch and a throughput of **~40 million switches/sec**.
- **Cross-Platform & Multi-Architecture**:
  - **Linux**: x86_64, aarch64 / ARM64 (GCC, Clang)
  - **Windows**: x86_64, x86 (MinGW-w64 / Clang targeting MinGW; **MSVC is not supported**)
  - **macOS**: Apple Silicon (ARM64), Intel (x86_64) (Apple Clang)
- **Dual API Design**:
  - **Pure C API** (`meng.h`): Minimal, zero dependencies, ABI stable, and 100% backward compatible.
  - **Modern C++ API** (`meng.hpp`): C++11/14/17/20 ready, featuring RAII resource management, lambda closures with variable captures, exception propagation across coroutines, and move semantics.
- **Nested Coroutine Support**: Coroutines can create and schedule sub-coroutines seamlessly.
- **Thread isolation**: Uses `thread_local` state so each thread can run its own coroutines in parallel. A single handle must not be used concurrently; a non-running handle may be resumed later on another thread.
- **Strict ABI Compliance**: Enforces 16-byte stack alignment, ensuring safe execution of vectorized SSE/AVX instructions and modern runtime libraries.
- **Stack overflow hardening**: A protected guard page (on by default) sits below each coroutine stack so overflows typically fault. If `mmap` / `VirtualAlloc` fails, create falls back to `malloc` **without** a guard page (canary-only); query with `meng_has_guard_page`. A canary at the stack base is checked when control returns to the caller and when the coroutine is destroyed; a corrupted canary aborts the process. This is detection and hardening, not a guarantee that overflow is well-defined.
- **Modern CMake Integration**: First-class support for CMake 3.15+, `FetchContent`, `find_package(meng)`, and CTest automated testing.

---

## ⚡ Performance Benchmark

Measured on a Linux x86_64 machine with 10,000,000 ping-pong context switches:

| Metric | Measurement |
| :--- | :--- |
| **Switch Latency** | **~25.08 ns** / switch |
| **Throughput** | **~39.87 M** switches / second |
| **Memory Footprint** | Extremely compact control block, configurable stack size (default 64 KB) |

---

## 🚀 Quick Start

### 1. Modern C++ Interface (`meng.hpp`)

Use modern C++ lambdas, captures, and RAII:

```cpp
#include "meng.hpp"
#include <iostream>

int main() {
    int counter = 0;

    // Create a coroutine with lambda and variable capture
    libmeng::coroutine co([&counter]() {
        for (int i = 0; i < 3; ++i) {
            counter++;
            std::cout << "Coroutine step " << i << ", counter = " << counter << std::endl;
            libmeng::yield(); // Yield execution back to the caller
        }
    });

    // Schedule and resume until completion
    while (co.resume()) {
        std::cout << "Back in main thread" << std::endl;
    }

    std::cout << "Done! Final counter: " << counter << std::endl;
    return 0; // RAII frees the handle, stack, and closure (not suspended-stack locals)
}
```

### 2. Pure C Interface (`meng.h`)

Compatible with standard C codebases:

```c
#include "meng.h"
#include <stdio.h>

void worker(meng * m, void * arg, size_t argsize) {
    int id = *(int*)arg;
    for (int i = 0; i < 5; i++) {
        printf("Coroutine %d step %d\n", id, i);
        meng_yield(m); // Or call meng_yield_current()
    }
}

int main() {
    int id1 = 1, id2 = 2;
    meng * m1 = meng_create(worker, 16 * 1024, &id1, sizeof(id1));
    meng * m2 = meng_create(worker, 16 * 1024, &id2, sizeof(id2));

    while (!meng_end(m1) || !meng_end(m2)) {
        if (!meng_end(m1)) meng_run(m1);
        if (!meng_end(m2)) meng_run(m2);
    }

    meng_delete(m1);
    meng_delete(m2);
    return 0;
}
```

---

## 🛠️ Build and Test

### Prerequisites
- CMake 3.15 or newer
- GCC 4.8+ / Clang 3.8+ / MinGW-w64 (C++11). **MSVC is not supported** (GAS `.S` assembly and `__atomic_*` builtins).

### One-line Build & Test
```bash
./build.sh           # Builds in Debug mode and runs all unit tests
./build.sh release   # Builds in Release mode
```

### Standard CMake Workflow
```bash
# Configure
cmake -B build -DCMAKE_BUILD_TYPE=Release -DMENG_BUILD_TESTS=ON -DMENG_GUARD_PAGE=ON

# Build
cmake --build build -j

# Run automated tests
ctest --test-dir build --output-on-failure

# Run benchmark
./build/bin/benchmark
```

---

## 📦 Integration

### Option 1: CMake `FetchContent` (Recommended)
```cmake
include(FetchContent)
FetchContent_Declare(
    meng
    GIT_REPOSITORY https://github.com/esrrhs/libmeng.git
    GIT_TAG        master
)
FetchContent_MakeAvailable(meng)

target_link_libraries(your_target PRIVATE meng::meng)
```

### Option 2: System Installation (`find_package`)
```bash
cmake --build build --target install
```
In your `CMakeLists.txt`:
```cmake
find_package(meng REQUIRED)
target_link_libraries(your_target PRIVATE meng::meng)
```

---

## 📖 API Reference

### C API (`meng.h`)
- `meng * meng_create(meng_main func, size_t stacksize, const void * arg, size_t argsize)`: Create a new coroutine. Returns `NULL` on failure (null `func`, stack/arg size out of range after 16-byte rounding, integer overflow, or allocation failure). `stacksize == 0` selects `MENG_DEFAULT_STACK_SIZE` (64 KB). Valid stacks are in `[MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE]`.
- `void meng_run(meng * m)`: Run or resume the coroutine until it yields or terminates. Already-ended, already-running, or self-resume calls are rejected.
- `void meng_yield(meng * m)`: Yield CPU execution back to the caller. Only valid for the current thread's running handle; other handles are rejected.
- `void meng_yield_current(void)`: Yield execution from the currently running coroutine without needing the handle.
- `bool meng_end(meng * m)`: Check if the coroutine has finished execution.
- `void meng_delete(meng * m)`: Destroy the coroutine and release allocated memory. Does not unwind a suspended stack. Refuses to free a currently running handle.
- `meng * meng_running(void)`: Returns the currently running coroutine in this thread (or NULL if in main thread).
- `void * meng_get_arg(meng * m)`: Retrieve the pointer to user arguments.
- `size_t meng_get_arg_size(meng * m)`: Retrieve user argument size in bytes.
- `size_t meng_get_stack_size(meng * m)`: Retrieve coroutine stack size in bytes.
- `bool meng_has_guard_page(const meng * m)`: True when this handle has a protected guard page (false for `NULL`, `MENG_GUARD_PAGE=OFF`, or malloc fallback).
- `void meng_set_contract_fail_hook(meng_contract_fail_fn hook)`: Optional observer for contract rejections. Default is silent. The hook may run on a custom stack; do not use CRT stdio there on Windows Debug.

### C++ API (`meng.hpp`)
- `libmeng::coroutine`:
  - `coroutine(Callable&& fn, size_t stack_size = 64 * 1024)`: Constructs a coroutine from any callable (lambda, functor, function).
  - `bool resume()`: Resumes execution. Propagates uncaught exceptions back to the caller. Returns `true` if suspended and still runnable; `false` if finished. An invalid or already-running handle is refused.
  - `void yield()`: Yields execution back to the caller (only valid on the current handle).
  - `bool done() const`: Returns `true` when finished.
  - Destructor releases the handle, stack memory, and captured closure (RAII). It does **not** unwind locals on a suspended coroutine stack.
- `libmeng::yield()`: Yield the currently running coroutine from any call stack depth.
- `libmeng::current()`: Retrieve the current `libmeng::coroutine*` pointer.

---

## 📜 Contracts and limitations

- **Create**: `meng_create` returns `NULL` if `func` is null, if the stack size after 16-byte rounding is outside `[MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE]`, if `argsize` exceeds `MENG_MAX_ARG_SIZE`, if size arithmetic would overflow, or if allocation fails. This matches the existing `NULL` failure style.
- **Destroy / cancel**: `meng_delete` and `libmeng::coroutine`'s destructor free the stack (and, in C++, the closure). They do **not** unwind a suspended coroutine, so destructors of locals on that stack do not run. Let the coroutine finish if those destructors must run. Destroying the handle you are currently running on is rejected.
- **Stack overflow**: A guard page is enabled by default (`-DMENG_GUARD_PAGE=ON`). If the OS mapping (`mmap` / `VirtualAlloc`) fails, `meng_create` falls back to `malloc` without a guard page and still installs the canary; use `meng_has_guard_page` to detect that. The canary check runs in both Debug and Release (it does not depend on `assert`). Overflow is still undefined if the process continues past a missed check; the usual result with a guard page is a fault in that coroutine. Build with `-DMENG_GUARD_PAGE=OFF` only when you accept canary-only detection.
- **C entry and exceptions**: The C trampoline does **not** catch C++ exceptions. A `meng_main` written in C (or as `extern "C"`) must not throw. Use `meng.hpp`, which catches inside its own entry wrapper and rethrows on `resume()`.
- **Windows fibers**: On first successful `meng_run`, the calling thread is converted with `ConvertThreadToFiber`. The library never calls `ConvertFiberToThread`, so the thread stays a fiber afterward. If conversion fails, `meng_run` is rejected (no stack switch), the handle returns to the start state, and an installed contract hook may observe it; the process is not aborted.
- **Contract failures**: Illegal `meng_run` / `meng_yield` / `meng_delete` uses are rejected without switching or freeing. Default is silent (safe on custom stacks). Optional `meng_set_contract_fail_hook` may observe the reason; hooks must not call CRT stdio on a coroutine stack under Windows Debug.
- **Threads and reentrancy**: Do not call `meng_run` / `meng_yield` / `meng_delete` on the same handle from two threads at once. A handle that is not running may be resumed later on a different thread (sequential migration). Self-resume and `meng_yield` on a non-current handle are rejected. Independent handles on different threads are supported; that is not the same as sharing one handle concurrently.
- **Context registers (Linux x86_64)**: `swap_context` saves a conservative GPR/XMM set for historical completeness. **MXCSR and the x87 control word are not saved or restored.** Under the System V ABI, XMM registers are caller-saved across the `meng_yield` / `meng_run` call; do not rely on residual MXCSR/x87 CW across a switch.
- **Compiler support**: GCC, Clang, and MinGW-w64 only. MSVC is not supported.
- **Sanitizers**: AddressSanitizer has limited visibility into custom coroutine stacks. Guard pages still catch many overflows. CI includes a Linux ASan job with this limitation in mind; the 10,000,000-switch benchmark is not run under ASan.
- **CI coverage**: GitHub-hosted CI currently runs Linux x86_64 (GCC/Clang, Debug/Release, plus ASan), Windows x86_64 MinGW, and macOS Apple Silicon. Linux ARM64, Windows x86, and macOS Intel are implemented but not exercised in CI because matching hosted runners are not part of this workflow. Windows x86 TEB switching is implemented in code; it has not been run on a 32-bit Windows host in this workspace.

---

## 📄 License
MIT License
