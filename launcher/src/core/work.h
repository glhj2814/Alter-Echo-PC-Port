#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace ae {

// a long piece of work on its own thread, watched and stopped from the window
class Work {
public:
    void Step(const std::string& text) {  // what it is doing now; starts the progress over
        std::lock_guard lock(lock_);
        text_ = text;
        done_ = total_ = 0;
    }
    void Report(uint64_t done, uint64_t total) {  // total 0: unknown
        done_ = done;
        total_ = total;
    }
    bool Cancelled() const { return cancel_; }
    void Cancel() { cancel_ = true; }

    std::string Text() const {
        std::lock_guard lock(lock_);
        return text_;
    }
    uint64_t Done() const { return done_; }
    uint64_t Total() const { return total_; }
    float Fraction() const {  // below 0: unknown
        uint64_t total = total_;
        return total ? float(double(done_) / double(total)) : -1.0f;
    }

private:
    mutable std::mutex lock_;
    std::string text_;
    std::atomic<uint64_t> done_{0}, total_{0};
    std::atomic<bool> cancel_{false};
};

}  // namespace ae
