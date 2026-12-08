# libmeng 稳定性测试记录

本文档保留历史跑分与覆盖说明。文首「历史」段落描述的是当时未提交的本地测试状态，不是当前 `master` 工作树。

## 历史：2026-11-10 本地稳定性套件接入

- 时间：2026-11-10 20:05 Asia/Shanghai (CST)
- 平台：Linux x86_64，GCC 14.2.0，CMake 4.4.4
- 仓库：`/workspace/github/libmeng`
- 分支：`master`
- 当时 HEAD：`0f13a37d949e1e860dd3095f1be1a0c0dcd44073`（esrrhs <esrrhs@163.com>，Delete bin/LIB && BIN）
- 当时说明：未 pull、未 commit、未 push；local git 作者保持 `esrrhs <esrrhs@163.com>`
- 随后这些测试改动已合入主线；勿再把上文当作「仍有未提交改动」。

### 当时改动文件

- `test/test_stability.cpp`（新增，15 个用例）
- `test/CMakeLists.txt`（接入 `test_stability`、链接 pthread、测试超时 120s）
- `test/STABILITY_RECORD.md`（本记录）

### 当时测试命令

未跑 `benchmark`（`MENG_BUILD_BENCHMARKS=OFF`）。构建与 ctest 均使用 `-j2`，ctest 超时 120s。

Debug：

```
cmake -B build/debug -DCMAKE_BUILD_TYPE=Debug -DMENG_BUILD_TESTS=ON -DMENG_BUILD_BENCHMARKS=OFF
cmake --build build/debug -j2
ctest --test-dir build/debug --output-on-failure --timeout 120 -j2
```

Release：

```
cmake -B build/release -DCMAKE_BUILD_TYPE=Release -DMENG_BUILD_TESTS=ON -DMENG_BUILD_BENCHMARKS=OFF
cmake --build build/release -j2
ctest --test-dir build/release --output-on-failure --timeout 120 -j2
```

额外 ASan：

```
cmake -B build/asan -DCMAKE_BUILD_TYPE=Debug -DMENG_BUILD_TESTS=ON -DMENG_BUILD_BENCHMARKS=OFF \
  -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer" \
  -DCMAKE_C_FLAGS="-fsanitize=address -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address"
cmake --build build/asan -j2
ctest --test-dir build/asan --output-on-failure --timeout 120 -j2
```

### 当时结果

| 配置 | ctest | 结果 | 墙钟时间 |
|------|-------|------|----------|
| Debug | 4/4 | 全部通过（0 失败） | 1.61s |
| Release | 4/4 | 全部通过（0 失败） | 0.70s |
| ASan | 4/4 | 全部通过（0 失败） | 1.85s |

ctest 项：`test_basic`、`test_cpp`、`test_legacy`、`test_stability`。

用例级计数（Debug 二进制逐项输出，Release/ASan 的 ctest 项一致）：

- `test_basic`：5/5 通过（原有 C API）
- `test_cpp`：5/5 通过（原有 C++ 包装）
- `test_stability`：15/15 通过（新增）
- `test_legacy`：1/1 通过（进程级循环；Linux GCC 未定义 `_DEBUG`，Debug/Release 均为 `LOOP_NUM=10000000`）

合计：26/26 用例通过，0 失败。

### 当时新增稳定性覆盖

C API：空指针/非法创建（`func==NULL`）、默认与非对齐栈大小、`arg==NULL` 且 `argsize>0`、参数拷贝独立性、结束后重复 `meng_run`、挂起中 `meng_delete`、128 次创建-运行-销毁、三层嵌套时 `meng_running()` 恢复、32 个协程交错、48 层调用栈后 yield、8 线程隔离。

C++ API：空协程与结束后重复 `resume`、挂起中 RAII 销毁、未启动/活体覆盖/自移动赋值、yield 前异常、非 `std::exception`（`throw 42`）、移动后再抛、嵌套 `current()` 与内层异常隔离、`coroutine::yield()`、8 线程隔离。

### 当时限制

- 仅在本机 Linux x86_64 验证；未跑 Windows / macOS / ARM64。
- 未测栈溢出、保护页，也未把同一 `meng*` 跨线程共享（不属于当时支持的确定性行为）。
- 未跑 1000 万次上下文切换的 `benchmark` 目标。
- ASan 对自定义协程栈的检测能力有限，当时未报告内存错误。
- `test_legacy` 在 GCC Debug 下仍走 1000 万次循环（看 `_DEBUG` 而非 `NDEBUG`），当时约 1s 内完成，未改该测试。

## 后续

硬化套件 `test_hardening`、溢出子进程、Windows fiber/TEB 修复等已另合入。版本号仍为 `1.1.0`（`MENG_VERSION` / CMake `project`）；本次迭代以修复与文档/可选 API 扩展为主，未升到 `1.2.0`。
