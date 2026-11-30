#pragma once
#include <condition_variable>
#include <thread>

// A single outstanding xrWaitFrame, submitted after the preceding xrBeginFrame.
// Only this worker calls xrWaitFrame in pipelined mode. The render thread owns
// begin/end, view locations and the predicted time returned for each frame.
class FrameWaitWorker {
    enum class State { idle, requested, waiting, available };
    std::mutex mutex_;
    std::condition_variable changed_;
    std::thread thread_;
    State state_ = State::idle;
    bool stopping_{};
    XrFrameState frame_{XR_TYPE_FRAME_STATE};
    XrResult result_{};
    double elapsed_{};
public:
    void start(XrSession session, PFN_xrWaitFrame wait = xrWaitFrame) {
        stopping_ = false;
        state_ = State::idle;
        thread_ = std::thread([this,session,wait] {
            std::unique_lock lock(mutex_);
            for (;;) {
                changed_.wait(lock,[&] { return stopping_ || state_ == State::requested; });
                if (stopping_) return;
                state_ = State::waiting;
                lock.unlock();
                XrFrameWaitInfo info{XR_TYPE_FRAME_WAIT_INFO};
                XrFrameState frame{XR_TYPE_FRAME_STATE};
                const auto start = Wall::now();
                const auto result = wait(session,&info,&frame);
                const double elapsed = elapsedMs(start);
                lock.lock();
                frame_ = frame; result_ = result; elapsed_ = elapsed;
                state_ = State::available;
                changed_.notify_all();
            }
        });
    }
    bool enabled() const { return thread_.joinable(); }
    void request() {
        std::lock_guard lock(mutex_);
        if (state_ == State::idle) {
            state_ = State::requested;
            changed_.notify_one();
        }
    }
    XrResult take(XrFrameState& frame, double& elapsed) {
        request(); // The first frame has no predecessor to schedule its wait.
        std::unique_lock lock(mutex_);
        changed_.wait(lock,[&] { return state_ == State::available; });
        frame = frame_; elapsed = elapsed_; state_ = State::idle;
        return result_;
    }
    void stop() {
        if (!enabled()) return;
        {
            std::lock_guard lock(mutex_);
            stopping_=true;
        }
        changed_.notify_all();
        // xrWaitFrame must unblock independently of the preceding xrEndFrame.
        // All worker waits were issued only after a successful xrBeginFrame
        // (or as the first call of the session). No presenter lock is required.
        thread_.join();
    }
    ~FrameWaitWorker() { stop(); }
};
