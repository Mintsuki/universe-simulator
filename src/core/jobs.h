// Minimal thread pool for background generation work (star sectors, planetary
// systems, planet macro maps). Results are handed back through shared state
// that the main thread polls.
#pragma once

#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <memory>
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
    // Run fn(i) for i in [0,n) across the pool, blocking until done. The calling thread takes
    // part, so it is safe to call from a worker; and it never does any other work meanwhile, nor
    // waits for a thread that is busy with some (the main thread would stand still for seconds
    // while the maps of a planet are made): helpers that come too late find nothing left to do.
    void parallelFor(int n, const std::function<void(int)>& fn) {
        if (n <= 0) return;
        struct Batch {
            std::atomic<int> next{0}, done{0};
            int n;
            const std::function<void(int)>* fn; // (there as long as not all is done)
            void work() {
                for (int i; (i = next.fetch_add(1)) < n;) {
                    (*fn)(i);
                    if (done.fetch_add(1) + 1 == n) done.notify_all();
                }
            }
        };
        auto batch = std::make_shared<Batch>();
        batch->n = n;
        batch->fn = &fn;
        const int helpers = std::min<int>((int)workers_.size(), n - 1);
        for (int h = 0; h < helpers; h++) submit([batch] { batch->work(); }, -1);
        batch->work();
        for (int d; (d = batch->done.load()) < n;) batch->done.wait(d);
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
