#pragma once

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>
#include <vector>

namespace bc {
// A bounded worker pool. Shutdown rejects new work, drains accepted work, and joins
// every worker before the owning window/WebView is destroyed.
class WorkerExecutor final {
public:
    explicit WorkerExecutor(std::size_t workerCount = 2) {
        if (workerCount == 0) workerCount = 1;
        workers_.reserve(workerCount);
        for (std::size_t i = 0; i < workerCount; ++i)
            workers_.emplace_back([this] { WorkerLoop(); });
    }

    WorkerExecutor(const WorkerExecutor&) = delete;
    WorkerExecutor& operator=(const WorkerExecutor&) = delete;

    ~WorkerExecutor() { Shutdown(); }

    bool Submit(std::function<void()> task) {
        if (!task) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || tasks_.size() >= kMaxQueuedTasks) return false;
            tasks_.push(std::move(task));
        }
        ready_.notify_one();
        return true;
    }

    void Shutdown() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ && workers_.empty()) return;
            stopping_ = true;
        }
        ready_.notify_all();
        for (auto& worker : workers_) {
            if (worker.joinable() && worker.get_id() != std::this_thread::get_id())
                worker.join();
        }
        workers_.clear();
    }

private:
    static constexpr std::size_t kMaxQueuedTasks = 64;

    void WorkerLoop() noexcept {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
                if (tasks_.empty()) {
                    if (stopping_) return;
                    continue;
                }
                task = std::move(tasks_.front());
                tasks_.pop();
            }
            try { task(); }
            catch (...) { /* A task must not terminate the worker or the process. */ }
        }
    }

    std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
    bool stopping_ = false;
};
} // namespace bc
