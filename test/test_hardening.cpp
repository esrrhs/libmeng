#include "meng.h"
#include "meng.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static int g_test_count = 0;
static int g_test_pass = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: Assertion '%s' failed!\n", __FILE__, __LINE__, #cond); \
        fflush(stderr); \
        abort(); \
    } \
} while (0)

#define RUN_TEST(name) do { \
    g_test_count++; \
    printf("[RUN ] %s\n", #name); \
    fflush(stdout); \
    name(); \
    g_test_pass++; \
    printf("[PASS] %s\n", #name); \
    fflush(stdout); \
} while (0)

extern "C" void meng_test_force_alloc_fail(int count);
extern "C" void meng_test_force_alloc_fail_after(int succeed_count, int fail_count);

static int g_contract_hits = 0;
static char g_contract_last[128];

static void test_contract_hook(const char* msg) {
    /* Intentionally avoid CRT stdio: this may run on a coroutine stack. */
    g_contract_hits++;
    if (!msg) {
        g_contract_last[0] = '\0';
        return;
    }
    size_t n = 0;
    while (msg[n] && n + 1 < sizeof(g_contract_last)) {
        g_contract_last[n] = msg[n];
        n++;
    }
    g_contract_last[n] = '\0';
}

static void noop_worker(meng* m, void* arg, size_t argsize) {
    (void)m;
    (void)arg;
    (void)argsize;
}

// ---------------------------------------------------------------------------
// Create parameter and allocation safety
// ---------------------------------------------------------------------------

void test_create_rejects_overflow_and_tiny_stacks() {
    char dummy = 0;

    TEST_ASSERT(meng_create(noop_worker, (size_t)-1, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, SIZE_MAX, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, SIZE_MAX - 8, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, SIZE_MAX - 15, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, MENG_MAX_STACK_SIZE + 1, NULL, 0) == NULL);

    TEST_ASSERT(meng_create(noop_worker, 1, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 16, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 40, NULL, 0) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 1024, NULL, 0) == NULL);
    /* Just below the minimum stays below it after 16-byte rounding. */
    TEST_ASSERT(meng_create(noop_worker, MENG_MIN_STACK_SIZE - 16, NULL, 0) == NULL);

    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, NULL, SIZE_MAX) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, &dummy, SIZE_MAX) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, NULL, SIZE_MAX - 7) == NULL);
    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, &dummy, MENG_MAX_ARG_SIZE + 1) == NULL);

    meng* ok = meng_create(noop_worker, MENG_MIN_STACK_SIZE, NULL, 0);
    TEST_ASSERT(ok != NULL);
    TEST_ASSERT(meng_get_stack_size(ok) == MENG_MIN_STACK_SIZE);
    meng_run(ok);
    TEST_ASSERT(meng_end(ok));
    meng_delete(ok);

    /* Values that round up to the minimum must be accepted. */
    meng* aligned_min = meng_create(noop_worker, MENG_MIN_STACK_SIZE - 15, NULL, 0);
    TEST_ASSERT(aligned_min != NULL);
    TEST_ASSERT(meng_get_stack_size(aligned_min) == MENG_MIN_STACK_SIZE);
    meng_delete(aligned_min);

    meng* aligned = meng_create(noop_worker, MENG_MIN_STACK_SIZE + 1, NULL, 0);
    TEST_ASSERT(aligned != NULL);
    TEST_ASSERT(meng_get_stack_size(aligned) == MENG_MIN_STACK_SIZE + 16);
    meng_run(aligned);
    TEST_ASSERT(meng_end(aligned));
    meng_delete(aligned);

    meng* def = meng_create(noop_worker, 0, NULL, 0);
    TEST_ASSERT(def != NULL);
    TEST_ASSERT(meng_get_stack_size(def) == MENG_DEFAULT_STACK_SIZE);
    meng_delete(def);
}

void test_create_allocation_failure() {
    meng_test_force_alloc_fail(1);
    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, NULL, 0) == NULL);

    /* First allocation (control block) succeeds; stack region fails and is cleaned up. */
    meng_test_force_alloc_fail_after(1, 1);
    TEST_ASSERT(meng_create(noop_worker, 16 * 1024, NULL, 0) == NULL);

    /* Hook must be off; a normal create should work again. */
    meng_test_force_alloc_fail(0);
    meng* m = meng_create(noop_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

void test_cpp_create_failure_is_empty() {
    libmeng::coroutine too_small([]() {}, 40);
    TEST_ASSERT(too_small.raw() == NULL);
    TEST_ASSERT(too_small.done());
    TEST_ASSERT(!static_cast<bool>(too_small));
    TEST_ASSERT(!too_small.resume());
    TEST_ASSERT(too_small.stack_size() == 0);

    meng_test_force_alloc_fail(1);
    libmeng::coroutine oom([]() {}, 16 * 1024);
    meng_test_force_alloc_fail(0);
    TEST_ASSERT(oom.raw() == NULL);
    TEST_ASSERT(oom.done());
    TEST_ASSERT(!oom.resume());
}

// ---------------------------------------------------------------------------
// Suspend-destroy does not unwind stack locals; the closure is still released
// ---------------------------------------------------------------------------

struct Probe {
    static int live;
    Probe() { ++live; }
    ~Probe() { --live; }
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;
};
int Probe::live = 0;

void test_cpp_suspend_destroy_does_not_unwind_locals() {
    TEST_ASSERT(Probe::live == 0);
    {
        libmeng::coroutine co([]() {
            Probe p;
            TEST_ASSERT(Probe::live == 1);
            libmeng::yield();
            /* Not reached if the handle is destroyed while suspended. */
            TEST_ASSERT(0);
        });
        TEST_ASSERT(co.resume());
        TEST_ASSERT(Probe::live == 1);
        TEST_ASSERT(!co.done());
    }
    /* Contract: locals on the suspended stack are not destroyed. */
    TEST_ASSERT(Probe::live == 1);
    /* Bookkeeping only: the object storage was released with the stack. */
    Probe::live = 0;
}

void test_cpp_normal_exit_runs_local_dtors() {
    TEST_ASSERT(Probe::live == 0);
    {
        libmeng::coroutine co([]() {
            Probe p;
            TEST_ASSERT(Probe::live == 1);
        });
        TEST_ASSERT(!co.resume());
        TEST_ASSERT(co.done());
    }
    TEST_ASSERT(Probe::live == 0);
}

void test_cpp_closure_released_on_handle_destroy() {
    auto flag = std::make_shared<int>(0);
    {
        libmeng::coroutine co([flag]() {
            libmeng::yield();
        });
        TEST_ASSERT(flag.use_count() >= 2);
        TEST_ASSERT(co.resume());
        TEST_ASSERT(!co.done());
    }
    TEST_ASSERT(flag.use_count() == 1);
}

// ---------------------------------------------------------------------------
// Same-handle thread and reentrancy contracts
// ---------------------------------------------------------------------------

static meng* g_other_handle = nullptr;
static int g_yield_steps = 0;

static void yield_non_current_worker(meng* m, void* arg, size_t argsize) {
    (void)arg;
    (void)argsize;
    g_yield_steps = 1;
    meng_yield(g_other_handle); /* rejected: not the current handle */
    TEST_ASSERT(meng_running() == m);
    g_yield_steps = 2;
    meng_yield(m);
    g_yield_steps = 3;
}

void test_yield_non_current_rejected() {
    g_other_handle = meng_create(noop_worker, 8 * 1024, NULL, 0);
    TEST_ASSERT(g_other_handle != NULL);
    meng* m = meng_create(yield_non_current_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);

    g_yield_steps = 0;
    meng_run(m);
    TEST_ASSERT(g_yield_steps == 2);
    TEST_ASSERT(!meng_end(m));
    TEST_ASSERT(!meng_end(g_other_handle));
    TEST_ASSERT(meng_running() == NULL);

    meng_run(m);
    TEST_ASSERT(g_yield_steps == 3);
    TEST_ASSERT(meng_end(m));

    meng_run(g_other_handle);
    TEST_ASSERT(meng_end(g_other_handle));
    meng_delete(m);
    meng_delete(g_other_handle);
    g_other_handle = nullptr;
}

static void self_resume_worker(meng* m, void* arg, size_t argsize) {
    (void)arg;
    (void)argsize;
    meng_run(m); /* self-resume must be rejected */
    TEST_ASSERT(meng_running() == m);
    TEST_ASSERT(!meng_end(m));
    meng_yield(m);
}

void test_self_resume_rejected() {
    meng* m = meng_create(self_resume_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);
    meng_run(m);
    TEST_ASSERT(!meng_end(m));
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

static void migrate_worker(meng* handle, void* arg, size_t argsize) {
    (void)argsize;
    int* p = (int*)arg;
    *p = 1;
    meng_yield(handle);
    *p = 2;
}

void test_sequential_cross_thread_migration() {
    int val = 0;
    meng* m = meng_create(migrate_worker, 16 * 1024, &val, sizeof(val));
    TEST_ASSERT(m != NULL);

    std::thread t1([&]() { meng_run(m); });
    t1.join();
    TEST_ASSERT(*(int*)meng_get_arg(m) == 1);
    TEST_ASSERT(!meng_end(m));

    std::thread t2([&]() { meng_run(m); });
    t2.join();
    TEST_ASSERT(*(int*)meng_get_arg(m) == 2);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

void test_concurrent_run_rejected() {
    static std::atomic<int> phase(0);
    static auto busy_worker = [](meng* handle, void* arg, size_t argsize) {
        (void)arg;
        (void)argsize;
        phase.store(1, std::memory_order_release);
        while (phase.load(std::memory_order_acquire) < 2) {
        }
        meng_yield(handle);
    };

    phase.store(0, std::memory_order_relaxed);
    meng* m = meng_create(busy_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);

    std::thread other([&]() {
        while (phase.load(std::memory_order_acquire) < 1) {
        }
        meng_run(m); /* already running: rejected */
        phase.store(2, std::memory_order_release);
    });

    meng_run(m);
    other.join();
    TEST_ASSERT(!meng_end(m));
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

void test_delete_while_running_rejected() {
    static std::atomic<int> phase(0);
    static auto busy_worker = [](meng* handle, void* arg, size_t argsize) {
        (void)arg;
        (void)argsize;
        phase.store(1, std::memory_order_release);
        while (phase.load(std::memory_order_acquire) < 2) {
        }
        meng_yield(handle);
    };

    phase.store(0, std::memory_order_relaxed);
    meng* m = meng_create(busy_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);

    std::thread other([&]() {
        while (phase.load(std::memory_order_acquire) < 1) {
        }
        meng_delete(m); /* running: rejected, handle remains valid */
        phase.store(2, std::memory_order_release);
    });

    meng_run(m);
    other.join();
    TEST_ASSERT(!meng_end(m));
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

// ---------------------------------------------------------------------------
// Guard-page query, contract hook, and create fallback documentation surface
// ---------------------------------------------------------------------------

void test_has_guard_page_on_normal_create() {
    meng* m = meng_create(noop_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);
#if MENG_GUARD_PAGE
    TEST_ASSERT(meng_has_guard_page(m));
#else
    TEST_ASSERT(!meng_has_guard_page(m));
#endif
    TEST_ASSERT(!meng_has_guard_page(NULL));
    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_delete(m);
}

void test_contract_fail_hook_observes_rejection() {
    g_contract_hits = 0;
    g_contract_last[0] = '\0';
    meng_set_contract_fail_hook(test_contract_hook);

    g_other_handle = meng_create(noop_worker, 8 * 1024, NULL, 0);
    TEST_ASSERT(g_other_handle != NULL);
    meng* m = meng_create(yield_non_current_worker, 16 * 1024, NULL, 0);
    TEST_ASSERT(m != NULL);

    g_yield_steps = 0;
    meng_run(m);
    TEST_ASSERT(g_yield_steps == 2);
    TEST_ASSERT(g_contract_hits >= 1);
    TEST_ASSERT(g_contract_last[0] != '\0');

    meng_run(m);
    TEST_ASSERT(meng_end(m));
    meng_run(g_other_handle);
    TEST_ASSERT(meng_end(g_other_handle));
    meng_delete(m);
    meng_delete(g_other_handle);
    g_other_handle = nullptr;

    meng_set_contract_fail_hook(NULL);
    g_contract_hits = 0;
    /* Default silent path still rejects without requiring a hook. */
    meng* a = meng_create(noop_worker, 8 * 1024, NULL, 0);
    meng* b = meng_create(yield_non_current_worker, 16 * 1024, NULL, 0);
    g_other_handle = a;
    g_yield_steps = 0;
    meng_run(b);
    TEST_ASSERT(g_yield_steps == 2);
    TEST_ASSERT(g_contract_hits == 0);
    meng_run(b);
    meng_run(a);
    meng_delete(b);
    meng_delete(a);
    g_other_handle = nullptr;
}

// ---------------------------------------------------------------------------
// Overflow child: isolated subprocess must fault or abort, not return normally
// ---------------------------------------------------------------------------

static const char* overflow_child_path = nullptr;

#ifdef _WIN32
static bool spawn_overflow_child(int* exit_code, bool* signaled) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    std::string cmd = std::string("\"") + overflow_child_path + "\"";
    std::vector<char> buf(cmd.begin(), cmd.end());
    buf.push_back('\0');

    if (!CreateProcessA(overflow_child_path, buf.data(), NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return false;

    DWORD wait = WaitForSingleObject(pi.hProcess, 8000);
    if (wait != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }

    DWORD code = 0;
    if (!GetExitCodeProcess(pi.hProcess, &code)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    *exit_code = (int)code;
    /* NT exception status or abort() typically used by overflow / canary. */
    *signaled = (code & 0x80000000u) != 0 || code == 3;
    return true;
}
#else
static bool spawn_overflow_child(int* exit_code, bool* signaled) {
    pid_t pid = fork();
    if (pid < 0)
        return false;
    if (pid == 0) {
        execl(overflow_child_path, overflow_child_path, (char*)NULL);
        _exit(99);
    }

    int status = 0;
    int waited = 0;
    for (int i = 0; i < 80; ++i) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid)
            break;
        if (r < 0 && errno != EINTR) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return false;
        }
        usleep(100 * 1000);
        waited++;
    }
    if (waited >= 80) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        return false;
    }

    if (WIFSIGNALED(status)) {
        *signaled = true;
        *exit_code = WTERMSIG(status);
        return true;
    }
    if (WIFEXITED(status)) {
        *signaled = false;
        *exit_code = WEXITSTATUS(status);
        return true;
    }
    return false;
}
#endif

void test_stack_overflow_isolated() {
    TEST_ASSERT(overflow_child_path != NULL);
    TEST_ASSERT(overflow_child_path[0] != '\0');

    int exit_code = 0;
    bool signaled = false;
    TEST_ASSERT(spawn_overflow_child(&exit_code, &signaled));

    /*
     * The overflow must be isolated in the child and must not return
     * normally. On macOS/BSD a guard-page fault is often SIGBUS (10);
     * that is success when WIFSIGNALED, and must not be confused with a
     * voluntary exit. Child voluntary codes are 70 (create failed) and
     * 80 (returned), both of which fail this test.
     */
#ifdef _WIN32
    bool ok = false;
    if (signaled) {
        ok = exit_code == 3
            || (unsigned)exit_code == 0xC0000005u
            || (unsigned)exit_code == 0xC00000FDu
            || (unsigned)exit_code == 0xC0000409u
            || (unsigned)exit_code == 0x80000003u;
    } else {
        /* abort() may surface as exit code 3 without the NT severity bit. */
        ok = exit_code == 3;
    }
    if (!ok) {
        fprintf(stderr, "overflow child unexpected Windows signaled=%d exit 0x%x\n",
                (int)signaled, (unsigned)exit_code);
        fflush(stderr);
    }
    TEST_ASSERT(ok);
#else
    bool ok = false;
    if (signaled) {
        ok = (exit_code == SIGSEGV || exit_code == SIGABRT
              || exit_code == SIGBUS || exit_code == SIGILL);
    } else {
        /* ASan abort_on_error may _exit(1); never accept create-fail (70)
         * or a normal return (80) or exec failure (99). */
        ok = (exit_code == 1);
    }
    if (!ok) {
        fprintf(stderr, "overflow child unexpected status signaled=%d code=%d\n",
                (int)signaled, exit_code);
        fflush(stderr);
    }
    TEST_ASSERT(ok);
#endif
}

int main(int argc, char** argv) {
    /* ctest pipes stdout; unbuffered logs survive a later crash. */
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    if (argc > 1 && argv[1] && argv[1][0])
        overflow_child_path = argv[1];
    else
        overflow_child_path = std::getenv("MENG_OVERFLOW_CHILD");

    printf("=== Running Hardening Tests ===\n");

    RUN_TEST(test_create_rejects_overflow_and_tiny_stacks);
    RUN_TEST(test_create_allocation_failure);
    RUN_TEST(test_cpp_create_failure_is_empty);
    RUN_TEST(test_cpp_suspend_destroy_does_not_unwind_locals);
    RUN_TEST(test_cpp_normal_exit_runs_local_dtors);
    RUN_TEST(test_cpp_closure_released_on_handle_destroy);
    RUN_TEST(test_yield_non_current_rejected);
    RUN_TEST(test_self_resume_rejected);
    RUN_TEST(test_sequential_cross_thread_migration);
    RUN_TEST(test_concurrent_run_rejected);
    RUN_TEST(test_delete_while_running_rejected);
    RUN_TEST(test_has_guard_page_on_normal_create);
    RUN_TEST(test_contract_fail_hook_observes_rejection);
    RUN_TEST(test_stack_overflow_isolated);

    printf("\nAll %d hardening tests passed!\n", g_test_pass);
    return 0;
}
