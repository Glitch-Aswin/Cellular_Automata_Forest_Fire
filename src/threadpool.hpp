// threadpool.hpp — a persistent fork/join pool for the simulation tick.
//
// Spawning std::threads every tick would cost more than the work itself: thread
// creation is a syscall (clone) plus stack allocation, easily tens of
// microseconds. Instead we spawn N workers once and park them on a condition
// variable. Each tick the main thread bumps a generation counter and wakes them;
// they run their slice and report back. The whole sync cost is a couple of
// futex wakeups, not N clone() calls.
//
// The job is always "given a worker index, process my row-band", so the pool
// only needs to hand each worker its id and let the body figure out its rows.
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ff {

class ThreadPool {
public:
    explicit ThreadPool(unsigned n) : n_(n ? n : 1) {
        workers_.reserve(n_);
        for (unsigned i = 0; i < n_; ++i)
            workers_.emplace_back([this, i] { worker_loop(i); });
    }

    ~ThreadPool() {
        {
            std::unique_lock lk(m_);
            stop_ = true;
            ++generation_;        // release any parked worker
        }
        cv_start_.notify_all();
        for (auto& t : workers_) t.join();
    }

    unsigned size() const { return n_; }

    // Run `body(worker_index)` on every worker and block until all finish.
    void run(const std::function<void(unsigned)>& body) {
        {
            std::unique_lock lk(m_);
            body_ = &body;
            done_ = 0;
            ++generation_;
        }
        cv_start_.notify_all();
        std::unique_lock lk(m_);
        cv_done_.wait(lk, [this] { return done_ == n_; });
        body_ = nullptr;
    }

private:
    void worker_loop(unsigned id) {
        uint64_t seen = 0;
        for (;;) {
            const std::function<void(unsigned)>* job;
            {
                std::unique_lock lk(m_);
                cv_start_.wait(lk, [this, &seen] { return generation_ != seen; });
                seen = generation_;
                if (stop_) return;
                job = body_;
            }
            if (job) (*job)(id);          // the slice runs lock-free
            {
                std::unique_lock lk(m_);
                if (++done_ == n_) cv_done_.notify_one();
            }
        }
    }

    unsigned                 n_;
    std::vector<std::thread> workers_;
    std::mutex               m_;
    std::condition_variable  cv_start_, cv_done_;
    uint64_t                 generation_ = 0;
    unsigned                 done_       = 0;
    bool                     stop_       = false;
    const std::function<void(unsigned)>* body_ = nullptr;
};

} // namespace ff
