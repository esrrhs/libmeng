#include "meng.h"
#include "meng.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static int g_test_count = 0;
static int g_test_pass = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: Assertion '%s' failed!\n", __FILE__, __LINE__, #cond); \
        abort(); \
    } \
} while (0)

#define RUN_TEST(name) do { \
    g_test_count++; \
    printf("[RUN ] %s\n", #name); \
    name(); \
    g_test_pass++; \
    printf("[PASS] %s\n", #name); \
} while (0)

// ---------------------------------------------------------------------------
// C API helpers
// ---------------------------------------------------------------------------

static void noop_worker(meng* m, void* arg, size_t argsize) {
    (void)m;
    (void)arg;
    (void)argsize;
}

static void yield_once_worker(meng* m, void* arg, size_t argsize) {
    (void)arg;
    (void)argsize;
    meng_yield(m);
}

static void inc_then_yield_then_inc(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int* val = (int*)arg;
    *val += 1;
    meng_yield(m);
    *val += 1;
}

static void expect_copied_arg_worker(meng* m, void* arg, size_t argsize) {
    (void)m;
    TEST_ASSERT(argsize == sizeof(int));
    TEST_ASSERT(arg != NULL);
    TEST_ASSERT(*(int*)arg == 5);
}

static void running_identity_worker(meng* m, void* arg, size_t argsize) {
    (void)arg;
    (void)argsize;
    TEST_ASSERT(meng_running() == m);
    meng_yield_current();
    TEST_ASSERT(meng_running() == m);
}

static void recurse_then_yield(meng* m, int depth) {
    if (depth <= 0) {
        TEST_ASSERT(meng_running() == m);
        meng_yield(m);
        TEST_ASSERT(meng_running() == m);
        return;
    }
    recurse_then_yield(m, depth - 1);
}

static void deep_stack_worker(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int depth = arg ? *(int*)arg : 40;
    recurse_then_yield(m, depth);
}

// ---------------------------------------------------------------------------
// C API: null / edge inputs
// ---------------------------------------------------------------------------

void test_c_null_and_create_edges() {
    TEST_ASSERT(meng_create(NULL, 16 * 1024, NULL, 0) == NULL);
    TEST_ASSERT(meng_end(NULL) == true);
    meng_run(NULL);
    meng_yield(NULL);
    meng_delete(NULL);
    TEST_ASSERT(meng_get_arg(NULL) == NULL);
    TEST_ASSERT(meng_get_arg_size(NULL) == 0);
    TEST_ASSERT(meng_get_stack_size(NULL) == 0);
    TEST_ASSERT(meng_running() == NULL);
    meng_yield_current(); // no-op on main thread
    TEST_ASSERT(meng_running() == NULL);

    meng* def = meng_create(noop_worker, 0, NULL, 0);
    TEST_ASSERT(def != NULL);
    TEST_ASSERT(meng_get_stack_size(def) == 64 * 1024);
    TEST_ASSERT(meng_get_arg(def) == NULL);
    TEST_ASSERT(meng_get_arg_size(def) == 0);
    meng_run(def);
    TEST_ASSERT(meng_end(def));
    meng_delete(def);

    /* Sizes below the minimum (after 16-byte rounding) are rejected. */
    TEST_ASSERT(meng_create(noop_worker, 1000, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 40, NULL, 0) == NULL);

    meng* aligned = meng_create(noop_worker, MENG_MIN_STACK_SIZE + 17, NULL, 0);
    TEST_ASSERT(aligned != NULL);
    TEST_ASSERT(meng_get_stack_size(aligned) == MENG_MIN_STACK_SIZE + 32);
    meng_run(aligned);
    TEST_ASSERT(meng_end(aligned));
    meng_delete(aligned);

    // argsize > 0 but arg is NULL: must not crash; arg pointer stays NULL
    meng* no_src = meng_create(noop_worker, 8 * 1024, NULL, 32);
    TEST_ASSERT(no_src != NULL);
    TEST_ASSERT(meng_get_arg(no_src) == NULL);
    TEST_ASSERT(meng_get_arg_size(no_src) == 32);
    meng_run(no_src);
    TEST_ASSERT(meng_end(no_src));
    meng_delete(no_src);
}

// ---------------------------------------------------------------------------
// C API: argument is copied; repeated resume after end
// ---------------------------------------------------------------------------

void test_c_arg_copy_and_repeated_resume() {
    int val = 5;
    meng* m = meng_create(expect_copied_arg_worker, 8 * 1024, &val, sizeof(val));
    TEST_ASSERT(m != NULL);
    TEST_ASSERT(meng_get_arg(m) != &val);
    val = 99;
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    TEST_ASSERT(*(int*)meng_get_arg(m) == 5);

    for (int i = 0; i < 16; ++i) {
        meng_run(m);
        TEST_ASSERT(meng_end(m));
        TEST_ASSERT(*(int*)meng_get_arg(m) == 5);
    }
    meng_delete(m);
}

// ---------------------------------------------------------------------------
// C API: destroy while suspended, then reuse the pattern
// ---------------------------------------------------------------------------

void test_c_delete_while_suspended() {
    for (int i = 0; i < 64; ++i) {
        int val = i;
        meng* m = meng_create(inc_then_yield_then_inc, 8 * 1024, &val, sizeof(val));
        meng_run(m);
        TEST_ASSERT(!meng_end(m));
        TEST_ASSERT(*(int*)meng_get_arg(m) == i + 1);
        meng_delete(m); // destroy mid-yield; must not require completion
    }
}

// ---------------------------------------------------------------------------
// C API: repeated create / yield / finish cycles
// ---------------------------------------------------------------------------

void test_c_create_run_destroy_cycles() {
    for (int i = 0; i < 128; ++i) {
        int val = 0;
        meng* m = meng_create(inc_then_yield_then_inc, 8 * 1024, &val, sizeof(val));
        TEST_ASSERT(!meng_end(m));
        meng_run(m);
        TEST_ASSERT(*(int*)meng_get_arg(m) == 1);
        TEST_ASSERT(!meng_end(m));
        meng_run(m);
        TEST_ASSERT(*(int*)meng_get_arg(m) == 2);
        TEST_ASSERT(meng_end(m));
        meng_run(m);
        TEST_ASSERT(meng_end(m));
        meng_delete(m);
    }
}

// ---------------------------------------------------------------------------
// C API: meng_running identity across two-level and three-level nesting
// ---------------------------------------------------------------------------

static void inner_leaf_worker(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int* phase = (int*)arg;
    TEST_ASSERT(meng_running() == m);
    *phase = 1;
    meng_yield(m);
    TEST_ASSERT(meng_running() == m);
    *phase = 2;
}

static void mid_worker(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int* phase = (int*)arg;
    TEST_ASSERT(meng_running() == m);
    *phase = 10;

    int inner_phase = 0;
    meng* inner = meng_create(inner_leaf_worker, 16 * 1024, &inner_phase, sizeof(inner_phase));
    TEST_ASSERT(meng_running() == m);
    meng_run(inner);
    TEST_ASSERT(meng_running() == m);
    TEST_ASSERT(*(int*)meng_get_arg(inner) == 1);
    TEST_ASSERT(!meng_end(inner));
    *phase = 11;
    meng_yield(m);

    TEST_ASSERT(meng_running() == m);
    meng_run(inner);
    TEST_ASSERT(meng_running() == m);
    TEST_ASSERT(*(int*)meng_get_arg(inner) == 2);
    TEST_ASSERT(meng_end(inner));
    meng_delete(inner);
    *phase = 12;
}

static void outer_nested_worker(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int* phase = (int*)arg;
    TEST_ASSERT(meng_running() == m);
    *phase = 100;

    int mid_phase = 0;
    meng* mid = meng_create(mid_worker, 32 * 1024, &mid_phase, sizeof(mid_phase));
    meng_run(mid);
    TEST_ASSERT(meng_running() == m);
    TEST_ASSERT(*(int*)meng_get_arg(mid) == 11);
    *phase = 101;
    meng_yield(m);

    TEST_ASSERT(meng_running() == m);
    meng_run(mid);
    TEST_ASSERT(meng_running() == m);
    TEST_ASSERT(*(int*)meng_get_arg(mid) == 12);
    TEST_ASSERT(meng_end(mid));
    meng_delete(mid);
    *phase = 102;
}

void test_c_nested_running_identity() {
    TEST_ASSERT(meng_running() == NULL);
    int phase = 0;
    meng* outer = meng_create(outer_nested_worker, 48 * 1024, &phase, sizeof(phase));
    meng_run(outer);
    TEST_ASSERT(meng_running() == NULL);
    TEST_ASSERT(*(int*)meng_get_arg(outer) == 101);
    TEST_ASSERT(!meng_end(outer));

    meng_run(outer);
    TEST_ASSERT(meng_running() == NULL);
    TEST_ASSERT(*(int*)meng_get_arg(outer) == 102);
    TEST_ASSERT(meng_end(outer));
    meng_delete(outer);
}

// ---------------------------------------------------------------------------
// C API: many interleaved coroutines (bounded)
// ---------------------------------------------------------------------------

static void counted_yield_worker(meng* m, void* arg, size_t argsize) {
    (void)argsize;
    int* count = (int*)arg;
    for (int i = 0; i < 4; ++i) {
        *count += 1;
        meng_yield(m);
    }
    *count += 1;
}

void test_c_many_interleaved() {
    const int N = 32;
    meng* ms[32];
    // each coroutine has its own copied int; keep originals only for create
    int ids[32];
    for (int i = 0; i < N; ++i) {
        ids[i] = 0;
        ms[i] = meng_create(counted_yield_worker, 8 * 1024, &ids[i], sizeof(ids[i]));
        TEST_ASSERT(ms[i] != NULL);
    }

    int rounds = 0;
    bool any = true;
    while (any) {
        any = false;
        for (int i = 0; i < N; ++i) {
            if (!meng_end(ms[i])) {
                meng_run(ms[i]);
                any = any || !meng_end(ms[i]);
            }
        }
        ++rounds;
        TEST_ASSERT(rounds <= 8);
    }

    for (int i = 0; i < N; ++i) {
        TEST_ASSERT(meng_end(ms[i]));
        TEST_ASSERT(*(int*)meng_get_arg(ms[i]) == 5);
        meng_delete(ms[i]);
    }
}

// ---------------------------------------------------------------------------
// C API: modest deep call stack then yield
// ---------------------------------------------------------------------------

void test_c_deep_call_stack_yield() {
    int depth = 48;
    meng* m = meng_create(deep_stack_worker, 32 * 1024, &depth, sizeof(depth));
    meng_run(m);
    TEST_ASSERT(!meng_end(m));
    TEST_ASSERT(meng_running() == NULL);
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

// ---------------------------------------------------------------------------
// C API: thread isolation of meng_running / independent stacks
// ---------------------------------------------------------------------------

static void thread_isolation_body(int /*id*/, std::atomic<int>* failures, std::atomic<int>* done) {
    try {
        TEST_ASSERT(meng_running() == NULL);
        meng* m = meng_create(running_identity_worker, 16 * 1024, NULL, 0);
        TEST_ASSERT(m != NULL);
        meng_run(m);
        TEST_ASSERT(meng_running() == NULL);
        TEST_ASSERT(!meng_end(m));

        // second independent coroutine on the same thread
        meng* m2 = meng_create(running_identity_worker, 16 * 1024, NULL, 0);
        TEST_ASSERT(m2 != m);
        meng_run(m2);
        TEST_ASSERT(meng_running() == NULL);
        TEST_ASSERT(!meng_end(m2));

        meng_run(m);
        TEST_ASSERT(meng_end(m));
        meng_run(m2);
        TEST_ASSERT(meng_end(m2));
        meng_delete(m);
        meng_delete(m2);
        TEST_ASSERT(meng_running() == NULL);
        done->fetch_add(1);
    } catch (...) {
        failures->fetch_add(1);
    }
}

void test_c_thread_isolation() {
    const int N = 8;
    std::atomic<int> failures(0);
    std::atomic<int> done(0);
    std::vector<std::thread> threads;
    threads.reserve(N);
    for (int i = 0; i < N; ++i) {
        threads.emplace_back(thread_isolation_body, i, &failures, &done);
    }
    for (size_t i = 0; i < threads.size(); ++i) {
        threads[i].join();
    }
    TEST_ASSERT(failures.load() == 0);
    TEST_ASSERT(done.load() == N);
    TEST_ASSERT(meng_running() == NULL);
}

// ---------------------------------------------------------------------------
// C++ API: empty / repeated resume after done
// ---------------------------------------------------------------------------

void test_cpp_empty_and_repeated_resume() {
    libmeng::coroutine empty;
    TEST_ASSERT(empty.raw() == NULL);
    TEST_ASSERT(empty.done());
    TEST_ASSERT(!static_cast<bool>(empty));
    TEST_ASSERT(empty.stack_size() == 0);
    TEST_ASSERT(!empty.resume());
    TEST_ASSERT(!empty.resume());

    int n = 0;
    libmeng::coroutine co([&n]() {
        n = 1;
        libmeng::yield();
        n = 2;
    });
    TEST_ASSERT(static_cast<bool>(co));
    TEST_ASSERT(co.resume());
    TEST_ASSERT(n == 1);
    TEST_ASSERT(!co.done());
    TEST_ASSERT(!co.resume()); // finishes
    TEST_ASSERT(n == 2);
    TEST_ASSERT(co.done());
    TEST_ASSERT(!static_cast<bool>(co));
    for (int i = 0; i < 16; ++i) {
        TEST_ASSERT(!co.resume());
        TEST_ASSERT(co.done());
        TEST_ASSERT(n == 2);
    }
}

// ---------------------------------------------------------------------------
// C++ API: destroy / RAII while suspended
// ---------------------------------------------------------------------------

void test_cpp_destroy_while_suspended() {
    int n = 0;
    {
        libmeng::coroutine co([&n]() {
            n = 1;
            libmeng::yield();
            n = 2;
        });
        TEST_ASSERT(co.resume());
        TEST_ASSERT(n == 1);
        TEST_ASSERT(!co.done());
    }
    TEST_ASSERT(n == 1);
}

// ---------------------------------------------------------------------------
// C++ API: move construct / assign across lifecycle states
// ---------------------------------------------------------------------------

void test_cpp_move_semantics_extended() {
    // Move a never-started coroutine, then run it
    int step = 0;
    libmeng::coroutine pending([&step]() {
        step = 1;
        libmeng::yield();
        step = 2;
    });
    libmeng::coroutine started(std::move(pending));
    TEST_ASSERT(pending.raw() == NULL);
    TEST_ASSERT(pending.done());
    TEST_ASSERT(!pending.resume());
    TEST_ASSERT(started.resume());
    TEST_ASSERT(step == 1);

    // Move-assign a live coroutine over another live coroutine
    int other = 0;
    libmeng::coroutine victim([&other]() {
        other = 10;
        libmeng::yield();
        other = 20;
    });
    TEST_ASSERT(victim.resume());
    TEST_ASSERT(other == 10);

    victim = std::move(started);
    TEST_ASSERT(started.raw() == NULL);
    TEST_ASSERT(other == 10); // victim's old body was destroyed mid-yield
    TEST_ASSERT(!victim.done());
    TEST_ASSERT(!victim.resume());
    TEST_ASSERT(step == 2);
    TEST_ASSERT(victim.done());

    // Self-move-assign must be a no-op
    int selfn = 0;
    libmeng::coroutine selfco([&selfn]() {
        selfn = 1;
        libmeng::yield();
        selfn = 2;
    });
    TEST_ASSERT(selfco.resume());
    selfco = std::move(selfco);
    TEST_ASSERT(selfco.raw() != NULL);
    TEST_ASSERT(!selfco.done());
    TEST_ASSERT(!selfco.resume());
    TEST_ASSERT(selfn == 2);
}

// ---------------------------------------------------------------------------
// C++ API: exception timing, non-std exceptions, and after move
// ---------------------------------------------------------------------------

void test_cpp_exception_propagation() {
    // Throw before any yield
    {
        libmeng::coroutine co([]() {
            throw std::runtime_error("before-yield");
        });
        bool caught = false;
        try {
            co.resume();
        } catch (const std::runtime_error& e) {
            caught = true;
            TEST_ASSERT(std::string(e.what()) == "before-yield");
        }
        TEST_ASSERT(caught);
        TEST_ASSERT(co.done());
        TEST_ASSERT(!co.resume());
    }

    // Throw a non-std::exception after a yield
    {
        libmeng::coroutine co([]() {
            libmeng::yield();
            throw 42;
        });
        TEST_ASSERT(co.resume());
        bool caught = false;
        try {
            co.resume();
        } catch (int v) {
            caught = true;
            TEST_ASSERT(v == 42);
        }
        TEST_ASSERT(caught);
        TEST_ASSERT(co.done());
        TEST_ASSERT(!co.resume());
    }

    // Yield, move, then throw on the destination
    {
        libmeng::coroutine co1([]() {
            libmeng::yield();
            throw std::runtime_error("after-move");
        });
        TEST_ASSERT(co1.resume());
        libmeng::coroutine co2(std::move(co1));
        TEST_ASSERT(co1.raw() == NULL);
        bool caught = false;
        try {
            co2.resume();
        } catch (const std::runtime_error& e) {
            caught = true;
            TEST_ASSERT(std::string(e.what()) == "after-move");
        }
        TEST_ASSERT(caught);
        TEST_ASSERT(co2.done());
        TEST_ASSERT(libmeng::current() == NULL);
    }
}

// ---------------------------------------------------------------------------
// C++ API: nested current() identity + inner exception isolation
// ---------------------------------------------------------------------------

void test_cpp_nested_current_and_inner_exception() {
    std::vector<int> order;
    libmeng::coroutine* outer_ptr = NULL;
    libmeng::coroutine* inner_ptr = NULL;

    libmeng::coroutine outer([&order, &outer_ptr, &inner_ptr]() {
        TEST_ASSERT(libmeng::current() == outer_ptr);
        order.push_back(1);

        libmeng::coroutine inner([&order, &outer_ptr, &inner_ptr]() {
            TEST_ASSERT(libmeng::current() == inner_ptr);
            TEST_ASSERT(libmeng::current() != outer_ptr);
            order.push_back(2);
            libmeng::yield();
            TEST_ASSERT(libmeng::current() == inner_ptr);
            throw std::runtime_error("inner-fail");
        });
        inner_ptr = &inner;

        TEST_ASSERT(libmeng::current() == outer_ptr);
        TEST_ASSERT(inner.resume());
        TEST_ASSERT(libmeng::current() == outer_ptr);
        order.push_back(3);

        libmeng::yield();
        TEST_ASSERT(libmeng::current() == outer_ptr);

        bool caught = false;
        try {
            inner.resume();
        } catch (const std::runtime_error& e) {
            caught = true;
            TEST_ASSERT(std::string(e.what()) == "inner-fail");
        }
        TEST_ASSERT(caught);
        TEST_ASSERT(inner.done());
        TEST_ASSERT(libmeng::current() == outer_ptr);
        order.push_back(4);
    });
    outer_ptr = &outer;

    TEST_ASSERT(libmeng::current() == NULL);
    TEST_ASSERT(outer.resume());
    TEST_ASSERT(libmeng::current() == NULL);
    order.push_back(100);
    TEST_ASSERT(!outer.resume());
    TEST_ASSERT(libmeng::current() == NULL);
    TEST_ASSERT(outer.done());

    const int expected_vals[] = {1, 2, 3, 100, 4};
    TEST_ASSERT(order.size() == 5);
    for (size_t i = 0; i < 5; ++i) {
        TEST_ASSERT(order[i] == expected_vals[i]);
    }
}

// ---------------------------------------------------------------------------
// C++ API: method yield() vs libmeng::yield()
// ---------------------------------------------------------------------------

void test_cpp_method_yield() {
    int n = 0;
    libmeng::coroutine* self = NULL;
    libmeng::coroutine co([&n, &self]() {
        TEST_ASSERT(libmeng::current() == self);
        n = 1;
        self->yield();
        TEST_ASSERT(libmeng::current() == self);
        n = 2;
    });
    self = &co;
    TEST_ASSERT(co.resume());
    TEST_ASSERT(n == 1);
    TEST_ASSERT(!co.resume());
    TEST_ASSERT(n == 2);
    TEST_ASSERT(co.done());
}

// ---------------------------------------------------------------------------
// C++ API: thread isolation of libmeng::current()
// ---------------------------------------------------------------------------

static void cpp_thread_body(std::atomic<int>* failures, std::atomic<int>* done) {
    try {
        TEST_ASSERT(libmeng::current() == NULL);
        libmeng::coroutine* self = NULL;
        int n = 0;
        libmeng::coroutine co([&self, &n]() {
            TEST_ASSERT(libmeng::current() == self);
            n = 1;
            libmeng::yield();
            TEST_ASSERT(libmeng::current() == self);
            n = 2;
        });
        self = &co;
        TEST_ASSERT(co.resume());
        TEST_ASSERT(libmeng::current() == NULL);
        TEST_ASSERT(n == 1);
        TEST_ASSERT(!co.resume());
        TEST_ASSERT(libmeng::current() == NULL);
        TEST_ASSERT(n == 2);
        TEST_ASSERT(co.done());
        done->fetch_add(1);
    } catch (...) {
        failures->fetch_add(1);
    }
}

void test_cpp_thread_isolation() {
    const int N = 8;
    std::atomic<int> failures(0);
    std::atomic<int> done(0);
    std::vector<std::thread> threads;
    threads.reserve(N);
    for (int i = 0; i < N; ++i) {
        threads.emplace_back(cpp_thread_body, &failures, &done);
    }
    for (size_t i = 0; i < threads.size(); ++i) {
        threads[i].join();
    }
    TEST_ASSERT(failures.load() == 0);
    TEST_ASSERT(done.load() == N);
    TEST_ASSERT(libmeng::current() == NULL);
}

int main() {
    printf("=== Running Stability Regression Tests ===\n");

    RUN_TEST(test_c_null_and_create_edges);
    RUN_TEST(test_c_arg_copy_and_repeated_resume);
    RUN_TEST(test_c_delete_while_suspended);
    RUN_TEST(test_c_create_run_destroy_cycles);
    RUN_TEST(test_c_nested_running_identity);
    RUN_TEST(test_c_many_interleaved);
    RUN_TEST(test_c_deep_call_stack_yield);
    RUN_TEST(test_c_thread_isolation);
    RUN_TEST(test_cpp_empty_and_repeated_resume);
    RUN_TEST(test_cpp_destroy_while_suspended);
    RUN_TEST(test_cpp_move_semantics_extended);
    RUN_TEST(test_cpp_exception_propagation);
    RUN_TEST(test_cpp_nested_current_and_inner_exception);
    RUN_TEST(test_cpp_method_yield);
    RUN_TEST(test_cpp_thread_isolation);

    printf("\nAll %d stability tests passed!\n", g_test_pass);
    return 0;
}
