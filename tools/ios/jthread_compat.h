// The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
// C++20's stop requests and joining threads (std::stop_source, std::stop_token, std::stop_callback, std::jthread) for
// the torrent engine on iOS: the C++ library in the iPhone SDK this build uses (Xcode 15.4) does not have them yet.
// Only what the engine uses. Put in front of the engine's sources by tools/ios/build-deps.sh; a library that has them
// keeps its own.
#pragma once
#if defined(__cplusplus) && __cplusplus >= 202002L   /* (C++20 only: the build's own compiler checks compile older code) */
#include <version>
#if !defined(__cpp_lib_jthread)
#include <atomic>
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
namespace std {
namespace sbjt {
struct cb_node { function<void()> fn; bool running = false; thread::id runner; };
struct state {
    atomic<bool> stopped{false};
    mutex m; condition_variable done;
    list<shared_ptr<cb_node>> cbs;
    bool request() {
        list<shared_ptr<cb_node>> run;
        { lock_guard<mutex> l(m); if (stopped.exchange(true)) return false; run = cbs; for (auto& c : run) { c->running = true; c->runner = this_thread::get_id(); } }
        for (auto& c : run) { c->fn(); lock_guard<mutex> l(m); c->running = false; }
        done.notify_all(); return true;
    }
};
}
class stop_token {
public:
    stop_token() noexcept = default;
    bool stop_requested() const noexcept { return s_ && s_->stopped.load(); }
    bool stop_possible() const noexcept { return s_ != nullptr; }
    shared_ptr<sbjt::state> s_;
};
class stop_source {
public:
    stop_source() : s_(make_shared<sbjt::state>()) {}
    bool request_stop() noexcept { return s_ && s_->request(); }
    stop_token get_token() const noexcept { stop_token t; t.s_ = s_; return t; }
    bool stop_requested() const noexcept { return s_ && s_->stopped.load(); }
    bool stop_possible() const noexcept { return s_ != nullptr; }
    shared_ptr<sbjt::state> s_;
};
template <class F> class stop_callback {
public:
    template <class G> explicit stop_callback(const stop_token& t, G&& g) : s_(t.s_) {
        if (!s_) return;
        auto n = make_shared<sbjt::cb_node>(); n->fn = function<void()>(std::forward<G>(g));
        { unique_lock<mutex> l(s_->m); if (!s_->stopped.load()) { s_->cbs.push_back(n); node_ = n; return; } }
        n->fn(); // (already stopped: at once, on this thread)
    }
    ~stop_callback() {
        if (!s_ || !node_) return; unique_lock<mutex> l(s_->m);
        s_->cbs.remove(node_);
        if (node_->running && node_->runner != this_thread::get_id()) s_->done.wait(l, [this] { return !node_->running; }); // (another thread is running it: it ends first)
    }
    stop_callback(const stop_callback&) = delete; stop_callback& operator=(const stop_callback&) = delete;
private:
    shared_ptr<sbjt::state> s_; shared_ptr<sbjt::cb_node> node_;
};
template <class G> stop_callback(stop_token, G) -> stop_callback<G>;
class jthread {
public:
    jthread() noexcept = default;
    template <class F, class... A, class = enable_if_t<!is_same_v<decay_t<F>, jthread>>>
    explicit jthread(F&& f, A&&... a) : src_() {
        if constexpr (is_invocable_v<decay_t<F>, stop_token, decay_t<A>...>) t_ = thread(std::forward<F>(f), src_.get_token(), std::forward<A>(a)...);
        else t_ = thread(std::forward<F>(f), std::forward<A>(a)...);
    }
    ~jthread() { if (t_.joinable()) { src_.request_stop(); t_.join(); } }
    jthread(jthread&& o) noexcept = default;
    jthread& operator=(jthread&& o) noexcept { if (this != &o) { if (t_.joinable()) { src_.request_stop(); t_.join(); } t_ = std::move(o.t_); src_ = std::move(o.src_); } return *this; }
    jthread(const jthread&) = delete; jthread& operator=(const jthread&) = delete;
    bool joinable() const noexcept { return t_.joinable(); }
    void join() { t_.join(); }
    void detach() { t_.detach(); }
    bool request_stop() noexcept { return src_.request_stop(); }
    stop_token get_stop_token() const noexcept { return src_.get_token(); }
    stop_source get_stop_source() const noexcept { return src_; }
    thread::id get_id() const noexcept { return t_.get_id(); }
private:
    stop_source src_; thread t_;
};
}
#endif
#endif
