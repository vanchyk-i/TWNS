#include "core/tasks.hpp"

#include <borealis/core/thread.hpp>
#include <borealis/core/time.hpp>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace twns {

namespace {

class Pool {
public:
    // lifo: the newest request first (pictures: the ones just scrolled into view).
    explicit Pool(int count, bool lifo = false) : lifo(lifo) {
        for (int i = 0; i < count; i++)
            threads.emplace_back([this]() { loop(); });
    }
    ~Pool() { stop(); }

    void push(std::function<void()> work) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping) return;
            queue.push_back(std::move(work));
        }
        cv.notify_one();
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping) return;
            stopping = true;
            queue.clear();
        }
        cv.notify_all();
        for (auto& t : threads)
            if (t.joinable()) t.join();
    }

private:
    void loop() {
        while (true) {
            std::function<void()> work;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stopping || !queue.empty(); });
                if (stopping) return;
                if (lifo) {
                    work = std::move(queue.back());
                    queue.pop_back();
                } else {
                    work = std::move(queue.front());
                    queue.pop_front();
                }
            }
            try {
                work();
            } catch (...) {
            }
        }
    }

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::function<void()>> queue;
    std::vector<std::thread> threads;
    bool stopping = false;
    bool lifo = false;
};

Pool& apiPool() {
    static Pool pool(2);
    return pool;
}

Pool& imagePool() {
    static Pool pool(3, true);
    return pool;
}

// UI work handed over by syncPaced. Never freed (no destructors at exit).
std::mutex& pacedMutex() {
    static auto* m = new std::mutex();
    return *m;
}
std::deque<std::function<void()>>& paced() {
    static auto* q = new std::deque<std::function<void()>>();
    return *q;
}
bool pacedScheduled = false;  // guarded by pacedMutex

constexpr brls::Time PACED_BUDGET_US = 4000;

void runPaced() {
    brls::Time start = brls::getCPUTimeUsec();
    while (true) {
        std::function<void()> work;
        {
            std::lock_guard<std::mutex> lock(pacedMutex());
            if (paced().empty()) {
                pacedScheduled = false;
                return;
            }
            work = std::move(paced().front());
            paced().pop_front();
        }
        try {
            work();
        } catch (...) {
        }
        if (brls::getCPUTimeUsec() - start >= PACED_BUDGET_US) break;
    }
    brls::sync(runPaced);  // the rest in the next frame
}

}  // namespace

void syncPaced(std::function<void()> work) {
    std::lock_guard<std::mutex> lock(pacedMutex());
    paced().push_back(std::move(work));
    if (!pacedScheduled) {
        pacedScheduled = true;
        brls::sync(runPaced);
    }
}

void runAsync(std::function<void()> work) { apiPool().push(std::move(work)); }
void runImageAsync(std::function<void()> work) { imagePool().push(std::move(work)); }

void stopWorkers() {
    apiPool().stop();
    imagePool().stop();
}

}  // namespace twns
