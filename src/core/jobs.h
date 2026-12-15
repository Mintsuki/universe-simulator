// Minimal thread pool for background generation work (star sectors, planetary
// systems, planet macro maps). Results are handed back through shared state
// that the main thread polls.
#pragma once

#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <deque>
#include <vector>
#include <atomic>

class JobSystem {
public:
    static JobSystem& get() {
        static JobSystem js;
        return js;
    }
    // Lower priority value runs first.
    void submit(std::function<void()> fn, int priority = 0) {
        {
            std::lock_guard<std::mutex> lk(m_);
            if (priority <= 0) q_.push_front(std::move(fn));
            else q_.push_back(std::move(fn));
        }
        cv_.notify_one();
    }
    // Run fn(i) for i in [0,n) across the pool, blocking until done. The calling
    // thread takes part, so it is safe to call from a worker.
    void parallelFor(int n, const std::function<void(int)>& fn) {
        if (n <= 0) return;
        std::atomic<int> next{0}, done{0};
        int helpers = std::min<int>((int)workers_.size(), n - 1);
        auto body = [&]() {
            int i;
            while ((i = next.fetch_add(1)) < n) {
                fn(i);
                done.fetch_add(1);
            }
        };
        std::atomic<int> helpersFinished{0};
        for (int h = 0; h < helpers; h++) {
            submit([&]() { body(); helpersFinished.fetch_add(1); }, -1);
        }
        body();
        // Wait for all items and for helpers to leave the lambda (they reference locals).
        while (done.load() < n || helpersFinished.load() < helpers) {
            // Helpers might still be queued behind other work; run queued work meanwhile.
            if (!runOne()) std::this_thread::yield();
        }
    }
    int threads() const { return (int)workers_.size(); }
    size_t pending() {
        std::lock_guard<std::mutex> lk(m_);
        return q_.size();
    }

private:
    JobSystem() {
        unsigned n = std::thread::hardware_concurrency();
        if (n < 2) n = 2;
        n = n > 2 ? n - 1 : n;
        for (unsigned i = 0; i < n; i++) workers_.emplace_back([this] { loop(); });
    }
    ~JobSystem() {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_) t.join();
    }
    bool runOne() {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (q_.empty()) return false;
            fn = std::move(q_.front());
            q_.pop_front();
        }
        fn();
        return true;
    }
    void loop() {
        for (;;) {
            std::function<void()> fn;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [this] { return stop_ || !q_.empty(); });
                if (stop_ && q_.empty()) return;
                fn = std::move(q_.front());
                q_.pop_front();
            }
            fn();
        }
    }
    std::vector<std::thread> workers_;
    std::deque<std::function<void()>> q_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;
};
