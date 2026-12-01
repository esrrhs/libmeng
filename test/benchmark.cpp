#include "meng.h"
#include <chrono>
#include <iostream>
#include <iomanip>

static const int NUM_SWITCHES = 10000000;
static const int NUM_LIFECYCLES = 100000;

static void bench_worker(meng* m, void* arg, size_t argsize) {
    (void)arg;
    (void)argsize;
    for (int i = 0; i < NUM_SWITCHES; ++i) {
        meng_yield(m);
    }
}

static void noop_worker(meng* m, void* arg, size_t argsize) {
    (void)m;
    (void)arg;
    (void)argsize;
}

int main() {
    std::cout << std::fixed << std::setprecision(2);

    std::cout << "=== libmeng Context Switch Benchmark ===" << std::endl;
    std::cout << "Total switches: " << NUM_SWITCHES * 2 << " (ping-pong)" << std::endl;

    meng* m = meng_create(bench_worker, 32 * 1024, nullptr, 0);
    if (!m) {
        std::cerr << "meng_create failed" << std::endl;
        return 1;
    }

    auto start = std::chrono::high_resolution_clock::now();

    while (!meng_end(m)) {
        meng_run(m);
    }

    auto finish = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::nano> elapsed_ns = finish - start;
    double total_sec = elapsed_ns.count() / 1e9;

    double switches = static_cast<double>(NUM_SWITCHES) * 2.0;
    double ns_per_switch = elapsed_ns.count() / switches;
    double switches_per_sec = switches / total_sec;

    std::cout << "Elapsed time: " << total_sec << " s" << std::endl;
    std::cout << "Latency:      " << ns_per_switch << " ns / context switch" << std::endl;
    std::cout << "Throughput:   " << switches_per_sec / 1e6 << " M switches / sec" << std::endl;

    meng_delete(m);

    const size_t life_stack = 32 * 1024;
    std::cout << "\n=== libmeng Create / Destroy Benchmark ===" << std::endl;
    std::cout << "Iterations: " << NUM_LIFECYCLES
              << " (create + run-to-end + delete, stack "
              << life_stack / 1024 << " KiB)" << std::endl;

    start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < NUM_LIFECYCLES; ++i) {
        meng* c = meng_create(noop_worker, life_stack, nullptr, 0);
        if (!c) {
            std::cerr << "meng_create failed at iteration " << i << std::endl;
            return 1;
        }
        meng_run(c);
        meng_delete(c);
    }
    finish = std::chrono::high_resolution_clock::now();
    elapsed_ns = finish - start;
    total_sec = elapsed_ns.count() / 1e9;
    double ns_per_life = elapsed_ns.count() / static_cast<double>(NUM_LIFECYCLES);

    std::cout << "Elapsed time: " << total_sec << " s" << std::endl;
    std::cout << "Latency:      " << ns_per_life << " ns / create+run+delete" << std::endl;
    std::cout << "Throughput:   " << (static_cast<double>(NUM_LIFECYCLES) / total_sec) / 1e3
              << " K lifecycles / sec" << std::endl;
    std::cout << "Stack size:   " << life_stack << " bytes usable (plus guard page / canary when enabled)"
              << std::endl;

    return 0;
}
