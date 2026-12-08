# libmeng

[![CI](https://github.com/esrrhs/libmeng/actions/workflows/ci.yml/badge.svg)](https://github.com/esrrhs/libmeng/actions/workflows/ci.yml)

[English](README.md) | [中文](README_ZH.md)

**libmeng** 是一个高性能、跨平台的轻量级协程库（Fiber / Coroutine），支持单机千万级高并发协程调度与低延迟上下文切换。

---

## 🌟 特性

- **极速上下文切换**：基于手写轻量汇编，单次上下文切换延迟仅 **~25 ns**，吞吐量可达 **~4000 万次/秒**。
- **跨平台与多架构支持**：
  - Linux (x86_64, aarch64 / ARM64, GCC / Clang)
  - Windows (x86_64, x86, MinGW-w64 / 面向 MinGW 的 Clang；**不支持 MSVC**)
  - macOS (Apple Silicon ARM64, Intel x86_64, Apple Clang)
- **双重 API 接口**：
  - **原生 C API** (`meng.h`)：极简、零依赖、100% 向后兼容。
  - **现代 C++ 接口** (`meng.hpp`)：支持 C++11/14/17/20，具备 RAII 自动管理、Lambda 闭包、捕获变量、异常自动捕获与跨协程重新抛出、移动语义。
- **协程嵌套调用**：支持协程内部创建并调度新协程。
- **线程隔离**：基于 `thread_local` 隔离，支持在多个工作线程中并行运行**各自独立**的协程。同一句柄不可并发使用；未运行的句柄可以稍后在另一线程上恢复。
- **严格遵循 ABI**：栈帧保证 16 字节对齐，安全支持 SSE / AVX 向量化指令。
- **栈溢出加固**：默认在协程栈下方放置保护页（guard page），溢出通常会直接触发访问错误。若 `mmap` / `VirtualAlloc` 失败，创建会回退到无保护页的 `malloc`（仅金丝雀），可用 `meng_has_guard_page` 查询。栈底金丝雀在协程回到调用方以及销毁时检查，损坏则中止进程。这是检测与加固，并不表示溢出行为是良定义的，也不保证拦截每一次越界写入。
- **现代 CMake 构建**：原生支持 `FetchContent`、`find_package(meng)` 与 CTest 自动化测试。

---

## ⚡ 性能基准

在 Linux x86_64 环境下的实测性能（10,000,000 次 Ping-Pong 往返切换）：

| 指标 | 测试数值 |
| :--- | :--- |
| **切换延迟 (Latency)** | **~25.08 ns** / 次 |
| **吞吐量 (Throughput)** | **~39.87 M** switches / s |
| **内存占用** | 结构体精简，自定义栈大小（默认 64KB） |

---

## 🚀 快速上手

### 1. 现代 C++ 示例 (`meng.hpp`)

使用现代 C++ Lambda 与 RAII：

```cpp
#include "meng.hpp"
#include <iostream>

int main() {
    int counter = 0;

    // 创建协程，支持捕获变量与任意 Lambda
    libmeng::coroutine co([&counter]() {
        for (int i = 0; i < 3; ++i) {
            counter++;
            std::cout << "Coroutine step " << i << ", counter = " << counter << std::endl;
            libmeng::yield(); // 让出执行权
        }
    });

    // 调度执行
    while (co.resume()) {
        std::cout << "Back in main thread" << std::endl;
    }

    std::cout << "Done! Final counter: " << counter << std::endl;
    return 0; // RAII 释放句柄、栈与闭包（不会析构挂起栈上的局部对象）
}
```

### 2. 原生 C API 示例 (`meng.h`)

兼容经典 C 风格接口：

```c
#include "meng.h"
#include <stdio.h>

void func(meng * m, void * arg, size_t argsize) {
    int id = *(int*)arg;
    for (int i = 0; i < 5; i++) {
        printf("coroutine %d step %d\n", id, i);
        meng_yield(m); // 或者调用 meng_yield_current()
    }
}

int main() {
    int arg1 = 1, arg2 = 2;
    meng * m1 = meng_create(func, 16 * 1024, &arg1, sizeof(arg1));
    meng * m2 = meng_create(func, 16 * 1024, &arg2, sizeof(arg2));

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

## 🛠️ 构建与测试

### 环境要求
- CMake 3.15 或更高版本
- GCC 4.8+ / Clang 3.8+ / MinGW-w64（C++11）。**不支持 MSVC**（依赖 GAS `.S` 汇编与 `__atomic_*` 内建）。

### 一键构建与测试
```bash
./build.sh           # Debug 模式构建并自动运行单元测试
./build.sh release   # Release 模式构建
```

### 使用标准 CMake 构建
```bash
# 配置构建目录
cmake -B build -DCMAKE_BUILD_TYPE=Release -DMENG_BUILD_TESTS=ON -DMENG_GUARD_PAGE=ON

# 编译
cmake --build build -j

# 运行自动化测试
ctest --test-dir build --output-on-failure

# 运行性能基准测试
./build/bin/benchmark
```

---

## 📦 集成到你的项目中

### 方式 1: CMake `FetchContent` (推荐)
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

### 方式 2: `find_package` (先安装后使用)
```bash
cmake --build build --target install
```
在你的 `CMakeLists.txt` 中：
```cmake
find_package(meng REQUIRED)
target_link_libraries(your_target PRIVATE meng::meng)
```

---

## 📖 API 说明

### C API (`meng.h`)
- `meng * meng_create(meng_main func, size_t stacksize, const void * arg, size_t argsize)`: 创建协程。失败（`func` 为空、对齐后的栈 / 参数尺寸越界、整数溢出或分配失败）返回 `NULL`。`stacksize == 0` 表示使用 `MENG_DEFAULT_STACK_SIZE`（64 KB）；合法栈范围为 `[MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE]`。
- `void meng_run(meng * m)`: 执行或恢复该协程。已结束、已在运行或自恢复的调用会被拒绝。
- `void meng_yield(meng * m)`: 协程主动让出 CPU 执行权，返回调用者。仅允许对当前线程正在运行的句柄调用。
- `void meng_yield_current(void)`: 当前运行的协程让出执行权（无需显式持有 `m` 指针）。
- `bool meng_end(meng * m)`: 判断协程是否已运行完毕。
- `void meng_delete(meng * m)`: 销毁协程并释放内存。不会展开挂起中的栈。拒绝释放正在运行的句柄。
- `meng * meng_running(void)`: 获取当前线程正在运行的协程指针。
- `void * meng_get_arg(meng * m)`: 获取协程参数缓冲区的指针。
- `size_t meng_get_arg_size(meng * m)`: 获取协程参数大小。
- `size_t meng_get_stack_size(meng * m)`: 获取协程栈容量。
- `bool meng_has_guard_page(const meng * m)`: 该句柄是否带有保护页（`NULL`、`MENG_GUARD_PAGE=OFF` 或 malloc 回退时为 false）。
- `void meng_set_contract_fail_hook(meng_contract_fail_fn hook)`: 可选的契约失败观察回调；默认静默。回调可能在自定义栈上运行，Windows Debug 下不要在其中使用 CRT 标准 IO。

### C++ API (`meng.hpp`)
- `libmeng::coroutine`: 现代 C++ 协程类。
  - `coroutine(Callable&& fn, size_t stack_size = 64 * 1024)`: 构造并绑定任意可调用对象。
  - `bool resume()`: 恢复执行；若有未处理异常会在主线程抛出。无效或已在运行的句柄会被拒绝。
  - `void yield()`: 让出执行权（仅对当前句柄合法）。
  - `bool done() const`: 检查是否结束。
  - 析构函数按 RAII 释放句柄、栈内存与捕获的闭包；**不会**展开挂起栈上的局部对象。
- `libmeng::yield()`: 任意调用深度让出当前协程。
- `libmeng::current()`: 获取当前 `coroutine*`。

---

## 📜 契约与限制

- **创建**：`meng_create` 在 `func` 为空、16 字节对齐后的栈大小超出 `[MENG_MIN_STACK_SIZE, MENG_MAX_STACK_SIZE]`、`argsize` 超过 `MENG_MAX_ARG_SIZE`、尺寸计算溢出或分配失败时返回 `NULL`，与原有失败风格一致。
- **销毁 / 取消**：`meng_delete` 与 `libmeng::coroutine` 析构会释放栈（C++ 还会释放闭包），但**不会**展开挂起中的协程栈，因此栈上局部对象的析构函数不会运行。若这些析构必须执行，请先把协程运行结束。正在运行的句柄拒绝销毁。
- **栈溢出**：默认开启保护页（`-DMENG_GUARD_PAGE=ON`）。若操作系统映射（`mmap` / `VirtualAlloc`）失败，`meng_create` 会回退到无保护页的 `malloc` 并仍安装金丝雀，可用 `meng_has_guard_page` 检测。金丝雀检查在 Debug 与 Release 下均有效，不依赖 `assert`。若检查未能拦截，溢出仍是未定义行为；有保护页时通常会在该协程上触发访问错误。只有在接受仅金丝雀检测时才使用 `-DMENG_GUARD_PAGE=OFF`。
- **C 入口与异常**：C trampoline **不会**捕获 C++ 异常。以 C（或 `extern "C"`）编写的 `meng_main` 不得抛出异常。请使用 `meng.hpp`，它在自己的入口包装里捕获并在 `resume()` 时重新抛出。
- **Windows fiber**：第一次成功的 `meng_run` 会通过 `ConvertThreadToFiber` 把调用线程转成 fiber。库不会调用 `ConvertFiberToThread`，因此该线程之后会一直保持 fiber。若转换失败，`meng_run` 被拒绝（不换栈），句柄回到可再次启动的状态，已安装的契约 hook 可能观察到失败；不会因此 abort 进程。
- **契约失败**：非法的 `meng_run` / `meng_yield` / `meng_delete` 会被拒绝，不切换也不释放。默认静默（在自定义栈上更安全）。可选的 `meng_set_contract_fail_hook` 可观察原因；在 Windows Debug 的协程栈上，hook 不得调用 CRT 标准 IO。
- **线程与重入**：禁止两个线程同时对同一句柄调用 `meng_run` / `meng_yield` / `meng_delete`。未运行的句柄可以稍后在另一线程恢复（顺序迁移）。自恢复以及对非当前句柄的 `meng_yield` 会被拒绝。各线程使用独立句柄是支持的，这不等于跨线程共享并并发操作同一个句柄。
- **上下文寄存器（Linux x86_64）**：`swap_context` 出于历史完整性保存了一组偏保守的 GPR/XMM。**不保存、不恢复 MXCSR 与 x87 控制字。** 按 System V ABI，XMM 在跨过 `meng_yield` / `meng_run` 调用时由调用方负责；不要依赖切换后残留的 MXCSR/x87 CW。
- **编译器支持**：仅 GCC、Clang、MinGW-w64。不支持 MSVC。
- **Sanitizer**：AddressSanitizer 对自定义协程栈的可见性有限；保护页仍能捕获许多溢出。CI 包含 Linux ASan 任务，并考虑到这一限制；ASan 任务不跑 1000 万次切换的 benchmark。
- **CI 覆盖**：当前托管 CI 覆盖 Linux x86_64（GCC/Clang、Debug/Release，以及 ASan）、Windows x86_64 MinGW、macOS Apple Silicon。Linux ARM64、Windows x86、macOS Intel 已在代码中支持，但因没有对应的托管 runner，未加入本工作流。Windows x86 的 TEB 切换已在代码中实现；本工作区未在 32 位 Windows 主机上实跑。

---

## 📄 开源许可
MIT License
