#include "../src/worker_executor.hpp"
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

int main() {
    std::atomic<int> completed{0};
    {
        bc::WorkerExecutor workers(3);
        if (!workers.Submit([] { throw 7; })) {
            std::cerr << "FAIL: rejected exception-isolation test task\n";
            return 1;
        }
        for (int i = 0; i < 24; ++i) {
            if (!workers.Submit([&completed] {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                completed.fetch_add(1);
            })) {
                std::cerr << "FAIL: task rejected before shutdown\n";
                return 1;
            }
        }
        workers.Shutdown(); // must drain accepted tasks and join every worker
        workers.Shutdown(); // shutdown is idempotent
        if (workers.Submit([] {})) {
            std::cerr << "FAIL: accepted task after shutdown\n";
            return 1;
        }
    }
    if (completed.load() != 24) {
        std::cerr << "FAIL: shutdown returned before all accepted tasks completed ("
                  << completed.load() << "/24)\n";
        return 1;
    }
    std::cout << "PASS: queued tasks drained; workers joined; submissions rejected after shutdown\n";
    return 0;
}
