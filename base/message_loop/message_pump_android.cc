// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/message_loop/message_pump_android.h"

#include <android/looper.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

#include "base/android/input_hint_checker.h"
#include "base/android/yield_to_looper_checker.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/scoped_file.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/io_watcher.h"
#include "base/message_loop/message_pump_wakeup_counter.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/posix/eintr_wrapper.h"
#include "base/run_loop.h"
#include "base/task/task_features.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "partition_alloc/buildflags.h"
#include "third_party/jni_zero/jni_zero.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/stack/stack.h"  // nogncheck
#endif

using base::android::InputHintChecker;
using base::android::InputHintResult;
using base::android::YieldToLooperChecker;

namespace base {

BASE_FEATURE(kDispatchPendingIoDuringWork, FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(TimeDelta,
                   kDispatchPendingIoPollInterval,
                   &kDispatchPendingIoDuringWork,
                   Milliseconds(1));

namespace {

// Cached poll interval when `kDispatchPendingIoDuringWork` is enabled, or
// `TimeDelta::Max()` when disabled. Updated in `InitializeFeatures()`.
constinit std::atomic<TimeDelta> g_pending_io_poll_interval{TimeDelta::Max()};

// https://crbug.com/873588. The stack may not be aligned when the ALooper calls
// into our code due to the inconsistent ABI on older Android OS versions.
//
// https://crbug.com/330761384#comment3. Calls from libutils.so into
// NonDelayedLooperCallback() and DelayedLooperCallback() confuse aarch64 builds
// with orderfile instrumentation causing incorrect value in
// __builtin_return_address(0). Disable instrumentation for them. TODO(pasko):
// Add these symbols to the orderfile manually or fix the builtin.
#if defined(ARCH_CPU_X86)
#define NO_INSTRUMENT_STACK_ALIGN \
  __attribute__((force_align_arg_pointer, no_instrument_function))
#else
#define NO_INSTRUMENT_STACK_ALIGN __attribute__((no_instrument_function))
#endif

NO_INSTRUMENT_STACK_ALIGN int NonDelayedLooperCallback(int fd,
                                                       int events,
                                                       void* data) {
  if (events & ALOOPER_EVENT_HANGUP) {
    return 0;
  }

  DCHECK(events & ALOOPER_EVENT_INPUT);
  MessagePumpAndroid* pump = reinterpret_cast<MessagePumpAndroid*>(data);
  pump->OnNonDelayedLooperCallback();
  return 1;  // continue listening for events
}

NO_INSTRUMENT_STACK_ALIGN int DelayedLooperCallback(int fd,
                                                    int events,
                                                    void* data) {
  if (events & ALOOPER_EVENT_HANGUP) {
    return 0;
  }

  DCHECK(events & ALOOPER_EVENT_INPUT);
  MessagePumpAndroid* pump = reinterpret_cast<MessagePumpAndroid*>(data);
  pump->OnDelayedLooperCallback();
  return 1;  // continue listening for events
}

// A bit added to the |non_delayed_fd_| to keep it signaled when we yield to
// native work below.
constexpr uint64_t kTryNativeWorkBeforeIdleBit = uint64_t(1) << 32;

}  // namespace

// Implements IOWatcher to allow any MessagePumpAndroid thread to watch
// arbitrary file descriptors for I/O events.
// NOTE: When attempting to watch the same `fd` for the same `mode`, this
// implementation of IOWatcher will unregister the previously registered
// FdWatch.
class MessagePumpAndroid::IOWatcherImpl : public IOWatcher {
 public:
  explicit IOWatcherImpl(ALooper* looper)
      : looper_(looper), epoll_fd_(epoll_create1(EPOLL_CLOEXEC)) {
    PCHECK(epoll_fd_.is_valid());
    CHECK_EQ(ALooper_addFd(looper_, epoll_fd_.get(), 0, ALOOPER_EVENT_INPUT,
                           &OnEpollEvent, this),
             1);
  }

  ~IOWatcherImpl() override {
    // Unregister from `looper_` before `epoll_fd_` closes during member
    // destruction; `watched_fds_` entries are detached below so member
    // destruction performs no `epoll_ctl()` calls.
    ALooper_removeFd(looper_, epoll_fd_.get());
    for (auto& [fd, watches] : watched_fds_) {
      if (auto read_watch = std::exchange(watches.read_watch, nullptr)) {
        read_watch->Detach();
      }
      if (auto write_watch = std::exchange(watches.write_watch, nullptr)) {
        write_watch->Detach();
      }
    }
  }

  // Polls the private epoll FD without blocking if
  // `kDispatchPendingIoDuringWork` is enabled and the throttle interval has
  // elapsed, dispatching ready events inline until `should_stop()` returns
  // true.
  void MaybeDispatchPendingEvents(Delegate& delegate,
                                  FunctionRef<bool()> should_stop) {
    const TimeDelta interval =
        g_pending_io_poll_interval.load(std::memory_order_relaxed);
    if (interval.is_max() || watched_fds_.empty()) {
      return;
    }
    if (interval.is_positive()) {
      const TimeTicks now = TimeTicks::Now();
      if (!last_poll_time_.is_null() && (now - last_poll_time_) < interval) {
        return;
      }
      last_poll_time_ = now;
    }
    DispatchReadyEvents(&delegate, should_stop);
  }

  // IOWatcher implementation:
  std::unique_ptr<IOWatcher::FdWatch> WatchFileDescriptorImpl(
      int fd,
      FdWatchDuration duration,
      FdWatchMode mode,
      IOWatcher::FdWatcher& watcher,
      const Location& location) override {
    const bool is_read =
        (mode == FdWatchMode::kRead || mode == FdWatchMode::kReadWrite);
    const bool is_write =
        (mode == FdWatchMode::kWrite || mode == FdWatchMode::kReadWrite);
    TRACE_EVENT("base", "MessagePumpAndroid::IOWatcher::WatchFileDescriptor",
                "fd", fd, "persistent",
                duration == FdWatchDuration::kPersistent, "write_mode",
                is_write, "read_mode", is_read);
    CHECK_GE(fd, 0);
    auto [it, inserted] = watched_fds_.try_emplace(fd);
    WatchPair& watches = it->second;
    watches.watch_id = ++next_watch_id_;
    auto watch = std::make_unique<FdWatchImpl>(*this, fd, duration, watcher);
    if (is_write) {
      // Detaches the previous FdWatch if there's an attempt to watch the same
      // `fd` for the same `mode`. This means the previous watch is no longer
      // responsible for controlling the lifetime of the active FD watch. The
      // most common case for this happening is multiple EAGAINs in
      // channel_posix when handling socket/FD writable callbacks.
      if (watches.write_watch) {
        watches.write_watch->Detach();
      }
      watches.write_watch = watch.get();
    }
    if (is_read) {
      if (watches.read_watch) {
        // Analogous to the write scenario.
        watches.read_watch->Detach();
      }
      watches.read_watch = watch.get();
    }

    UpdateEpollEvents(fd, watches, inserted);
    return watch;
  }

 private:
  // Scopes the maximum lifetime of an FD watch started by WatchFileDescriptor.
  class FdWatchImpl : public FdWatch {
   public:
    FdWatchImpl(IOWatcherImpl& io_watcher,
                int fd,
                FdWatchDuration duration,
                FdWatcher& fd_watcher)
        : fd_(fd),
          duration_(duration),
          fd_watcher_(fd_watcher),
          io_watcher_(&io_watcher) {}

    ~FdWatchImpl() override { Stop(); }

    int fd() const { return fd_; }
    FdWatcher& fd_watcher() const { return *fd_watcher_; }

    bool is_persistent() const {
      return duration_ == FdWatchDuration::kPersistent;
    }

    bool is_active() const { return io_watcher_ != nullptr; }

    void Detach() { io_watcher_ = nullptr; }

    void Stop() {
      if (io_watcher_) {
        std::exchange(io_watcher_, nullptr)->StopWatching(*this);
      }
    }

    WeakPtr<FdWatchImpl> GetWeakPtr() { return weak_ptr_factory_.GetWeakPtr(); }

   private:
    const int fd_;
    const FdWatchDuration duration_;
    raw_ref<FdWatcher> fd_watcher_;
    raw_ptr<IOWatcherImpl> io_watcher_;
    WeakPtrFactory<FdWatchImpl> weak_ptr_factory_{this};
  };

  static NO_INSTRUMENT_STACK_ALIGN int OnEpollEvent(int fd,
                                                    int events,
                                                    void* data) {
    static_cast<IOWatcherImpl*>(data)->DispatchReadyEvents(
        /*inline_delegate=*/nullptr, [] { return false; });
    return 1;
  }

  void DispatchReadyEvents(Delegate* inline_delegate,
                           FunctionRef<bool()> should_stop) {
    if (watched_fds_.empty()) {
      return;
    }
    std::array<epoll_event, 16> events;
    const int rv = HANDLE_EINTR(epoll_wait(epoll_fd_.get(), events.data(),
                                           checked_cast<int>(events.size()),
                                           /*timeout=*/0));
    if (rv <= 0) {
      DPCHECK(rv == 0);
      return;
    }
    for (const epoll_event& event :
         span(events).first(checked_cast<size_t>(rv))) {
      if (should_stop()) {
        break;
      }
      const int fd = checked_cast<int>(static_cast<uint32_t>(event.data.u64));
      const uint32_t watch_id = static_cast<uint32_t>(event.data.u64 >> 32);
      HandleEvent(fd, watch_id, event.events, inline_delegate);
    }
  }

  void HandleEvent(int fd,
                   uint32_t watch_id,
                   uint32_t events,
                   Delegate* inline_delegate) {
    // NOTE: It is possible for an already-fetched `epoll_wait` batch to
    // contain an event for `fd` even after another handler in the same batch
    // removed or replaced its watch; checking `watch_id` filters out stale
    // events before dispatching.
    auto it = watched_fds_.find(fd);
    if (it == watched_fds_.end() || it->second.watch_id != watch_id) {
      return;
    }

    auto& watches = it->second;
    const bool is_readable = events & (EPOLLIN | EPOLLHUP | EPOLLERR);
    const bool is_writable = events & (EPOLLOUT | EPOLLHUP | EPOLLERR);
    auto* read_watch = watches.read_watch.get();
    auto* write_watch = watches.write_watch.get();
    if (!(read_watch && is_readable) && !(write_watch && is_writable)) {
      return;
    }

    Delegate::ScopedDoWorkItem scoped_work_item;
    if (inline_delegate) {
      // Inline dispatch runs inside `DoNonDelayedLooperWork()` while the pump
      // is already active and will run `DoIdleWork()` before sleeping.
      // `OnEpollEvent()` skips `BeginWorkItem()` because `ALooper` does not
      // call `BeforeWait()` on return.
      scoped_work_item = inline_delegate->BeginWorkItem();
    } else {
      MessagePumpWakeupCounter::GetForCurrentThread().RecordWakeup();
    }

    // Must begin after `BeginWorkItem()` so "ThreadController active"
    // outscopes this event, and after `RecordWakeup()`.
    TRACE_EVENT("base", "MessagePumpAndroid::IOWatcher::HandleEvent", "fd", fd,
                "is_inline", inline_delegate != nullptr);

    if (read_watch && is_readable) {
      DCHECK_EQ(read_watch->fd(), fd);
      if (!read_watch->is_persistent()) {
        read_watch->Stop();
        // A shared one-shot watch is consumed by `OnFdReadable`.
        if (read_watch == write_watch) {
          write_watch = nullptr;
        }
      }
      // Capture `weak_write` before calling `OnFdReadable` (iff we need it
      // after) as `write_watch` may be destroyed by the call.
      WeakPtr<FdWatchImpl> weak_write = (write_watch && is_writable)
                                            ? write_watch->GetWeakPtr()
                                            : WeakPtr<FdWatchImpl>();

      read_watch->fd_watcher().OnFdReadable(fd);

      // Skip `OnFdWritable` if `write_watch` was destroyed or replaced during
      // `OnFdReadable`.
      if (write_watch && is_writable &&
          (!weak_write || !weak_write->is_active())) {
        write_watch = nullptr;
      }
    }

    if (write_watch && is_writable) {
      DCHECK_EQ(write_watch->fd(), fd);
      if (!write_watch->is_persistent()) {
        write_watch->Stop();
      }
      write_watch->fd_watcher().OnFdWritable(fd);
    }
  }

  void StopWatching(FdWatchImpl& watch) {
    const int fd = watch.fd();
    auto it = watched_fds_.find(fd);
    if (it == watched_fds_.end()) {
      return;
    }

    WatchPair& watches = it->second;
    if (watches.read_watch == &watch) {
      watches.read_watch = nullptr;
    }
    if (watches.write_watch == &watch) {
      watches.write_watch = nullptr;
    }

    const uint32_t remaining_events = GetEpollEvents(watches);
    if (remaining_events) {
      epoll_event event =
          MakeEpollEvent(fd, remaining_events, watches.watch_id);
      const int rv = epoll_ctl(epoll_fd_.get(), EPOLL_CTL_MOD, fd, &event);
      DPCHECK(rv == 0);
      return;
    }

    const int rv = epoll_ctl(epoll_fd_.get(), EPOLL_CTL_DEL, fd, nullptr);
    DPCHECK(rv == 0);
    watched_fds_.erase(it);
  }

  struct WatchPair {
    raw_ptr<FdWatchImpl> read_watch = nullptr;
    raw_ptr<FdWatchImpl> write_watch = nullptr;

    // Uniquely identifies this WatchPair across epoll batch dispatches.
    uint32_t watch_id = 0;
  };

  static uint32_t GetEpollEvents(const WatchPair& watches) {
    return (watches.read_watch ? EPOLLIN : 0u) |
           (watches.write_watch ? EPOLLOUT : 0u);
  }

  static epoll_event MakeEpollEvent(int fd,
                                    uint32_t events,
                                    uint32_t watch_id) {
    return epoll_event{
        .events = events,
        .data = {.u64 =
                     (uint64_t{watch_id} << 32) | checked_cast<uint32_t>(fd)},
    };
  }

  void UpdateEpollEvents(int fd, const WatchPair& watches, bool is_new) {
    epoll_event event =
        MakeEpollEvent(fd, GetEpollEvents(watches), watches.watch_id);
    const int rv = epoll_ctl(
        epoll_fd_.get(), is_new ? EPOLL_CTL_ADD : EPOLL_CTL_MOD, fd, &event);
    DPCHECK(rv == 0);
  }

  const raw_ptr<ALooper> looper_;
  ScopedFD epoll_fd_;
  uint32_t next_watch_id_ = 0;

  // The set of active FdWatches. Note that each FD may have up to two active
  // watches only - one for read and one for write. No two FdWatches can watch
  // the same FD for the same signal. `read_watch` and `write_watch` may point
  // to the same object.
  std::map<int, WatchPair> watched_fds_;
  TimeTicks last_poll_time_;
};

// static
void MessagePumpAndroid::InitializeFeatures() {
  const TimeDelta interval =
      FeatureList::IsEnabled(kDispatchPendingIoDuringWork)
          ? kDispatchPendingIoPollInterval.Get()
          : TimeDelta::Max();
  g_pending_io_poll_interval.store(interval, std::memory_order_relaxed);
}

MessagePumpAndroid::MessagePumpAndroid()
    : env_(jni_zero::AttachCurrentThread()),
      should_update_pseudo_stack_top_(PlatformThread::CurrentId().raw() ==
                                      getpid()) {
  // The Android native ALooper uses epoll to poll our file descriptors and wake
  // us up. We use a simple level-triggered eventfd to signal that non-delayed
  // work is available, and a timerfd to signal when delayed work is ready to
  // be run.
  non_delayed_fd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  CHECK_NE(non_delayed_fd_, -1);
  DCHECK_EQ(TimeTicks::GetClock(), TimeTicks::Clock::LINUX_CLOCK_MONOTONIC);

  delayed_fd_ = checked_cast<int>(
      timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC));
  CHECK_NE(delayed_fd_, -1);

  looper_ = ALooper_prepare(0);
  DCHECK(looper_);
  // Add a reference to the looper so it isn't deleted on us.
  ALooper_acquire(looper_);
  ALooper_addFd(looper_, non_delayed_fd_, 0, ALOOPER_EVENT_INPUT,
                &NonDelayedLooperCallback, reinterpret_cast<void*>(this));
  ALooper_addFd(looper_, delayed_fd_, 0, ALOOPER_EVENT_INPUT,
                &DelayedLooperCallback, reinterpret_cast<void*>(this));
}

MessagePumpAndroid::~MessagePumpAndroid() {
  DCHECK_EQ(ALooper_forThread(), looper_);
  io_watcher_.reset();
  ALooper_removeFd(looper_, non_delayed_fd_);
  ALooper_removeFd(looper_, delayed_fd_);
  ALooper_release(looper_);
  looper_ = nullptr;

  close(non_delayed_fd_);
  close(delayed_fd_);
}

void MessagePumpAndroid::OnDelayedLooperCallback() {
  MaybeUpdatePseudoStackTop();
  OnReturnFromLooper();
  // There may be non-Chromium callbacks on the same ALooper which may have left
  // a pending exception set, and ALooper does not check for this between
  // callbacks. Check here, and if there's already an exception, just skip this
  // iteration without clearing the fd. If the exception ends up being non-fatal
  // then we'll just get called again on the next polling iteration.
  if (jni_zero::HasException(env_)) {
    return;
  }

  // ALooper_pollOnce may call this after Quit() if OnNonDelayedLooperCallback()
  // resulted in Quit() in the same round.
  if (ShouldQuit()) {
    return;
  }

  // Record non-spurious wakeup. Work is guaranteed in DoDelayedLooperWork().
  MessagePumpWakeupCounter::GetForCurrentThread().RecordWakeup();

  // Clear the fd.
  uint64_t value;
  long ret = read(delayed_fd_, &value, sizeof(value));

  // TODO(mthiesse): Figure out how it's possible to hit EAGAIN here.
  // According to http://man7.org/linux/man-pages/man2/timerfd_create.2.html
  // EAGAIN only happens if no timer has expired. Also according to the man page
  // poll only returns readable when a timer has expired. So this function will
  // only be called when a timer has expired, but reading reveals no timer has
  // expired...
  // Quit() and ScheduleDelayedWork() are the only other functions that touch
  // the timerfd, and they both run on the same thread as this callback, so
  // there are no obvious timing or multi-threading related issues.
  DPCHECK(ret >= 0 || errno == EAGAIN);
  DoDelayedLooperWork();
}

void MessagePumpAndroid::DoDelayedLooperWork() {
  delayed_scheduled_time_.reset();

  Delegate::NextWorkInfo next_work_info = delegate_->DoWork();

  if (ShouldQuit()) {
    return;
  }

  if (next_work_info.is_immediate()) {
    ScheduleWork();
    return;
  }

  delegate_->DoIdleWork();
  if (!next_work_info.delayed_run_time.is_max()) {
    ScheduleDelayedWork(next_work_info);
  }
}

void MessagePumpAndroid::OnNonDelayedLooperCallback() {
  MaybeUpdatePseudoStackTop();
  OnReturnFromLooper();
  // There may be non-Chromium callbacks on the same ALooper which may have left
  // a pending exception set, and ALooper does not check for this between
  // callbacks. Check here, and if there's already an exception, just skip this
  // iteration without clearing the fd. If the exception ends up being non-fatal
  // then we'll just get called again on the next polling iteration.
  if (jni_zero::HasException(env_)) {
    return;
  }

  // ALooper_pollOnce may call this after Quit() if OnDelayedLooperCallback()
  // resulted in Quit() in the same round.
  if (ShouldQuit()) {
    return;
  }

  // Record non-spurious wakeup. Work is guaranteed in DoNonDelayedLooperWork().
  MessagePumpWakeupCounter::GetForCurrentThread().RecordWakeup();

  // We're about to process all the work requested by ScheduleWork().
  // MessagePump users are expected to do their best not to invoke
  // ScheduleWork() again before DoWork() returns a non-immediate
  // NextWorkInfo below. Hence, capturing the file descriptor's value now and
  // resetting its contents to 0 should be okay. The value currently stored
  // should be greater than 0 since work having been scheduled is the reason
  // we're here. See http://man7.org/linux/man-pages/man2/eventfd.2.html
  uint64_t value = 0;
  long ret = read(non_delayed_fd_, &value, sizeof(value));
  DPCHECK(ret >= 0);
  DCHECK_GT(value, 0U);
  bool do_idle_work = value == kTryNativeWorkBeforeIdleBit;
  DoNonDelayedLooperWork(do_idle_work);
}

void MessagePumpAndroid::DoNonDelayedLooperWork(bool do_idle_work) {
  // Note: We can't skip DoWork() even if |do_idle_work| is true here (i.e. no
  // additional ScheduleWork() since yielding to native) as delayed tasks might
  // have come in and we need to re-sample |next_work_info|.

  if (is_type_ui_) {
    YieldToLooperChecker::GetInstance().BeginNonDelayedLooperWork();
  }

  // Runs all application tasks scheduled to run.
  Delegate::NextWorkInfo next_work_info;
  do {
    if (ShouldQuit()) {
      return;
    }

    next_work_info = delegate_->DoWork();

    if (is_type_ui_ && next_work_info.is_immediate()) {
      // To reduce startup and main-thread ANRs, yield if an embedder signifies
      // that startup is currently running or if the periodic yield interval has
      // elapsed.
      if (YieldToLooperChecker::GetInstance().ShouldYield()) {
        ScheduleWork();
        return;
      }

      // As an optimization, yield to the Looper when input events are waiting
      // to be handled. In some cases input events can remain undetected. Such
      // "input hint false negatives" happen, for example, during
      // initialization, in multi-window cases, or when a previous value is
      // cached to throttle polling the input channel.
      if (InputHintChecker::HasInput()) {
        InputHintChecker::GetInstance().set_is_after_input_yield(true);
        ScheduleWork();
        return;
      }
    }

    if (next_work_info.is_immediate() && io_watcher_ && !ShouldQuit()) {
      io_watcher_->MaybeDispatchPendingEvents(
          *delegate_, [this]() { return ShouldQuit(); });
    }
  } while (next_work_info.is_immediate());

  // Do not resignal |non_delayed_fd_| if we're quitting (this pump doesn't
  // allow nesting so needing to resume in an outer loop is not an issue
  // either).
  if (ShouldQuit()) {
    return;
  }

  // Do the idle work.
  //
  // At this point, the Java Looper might not be idle. It is possible to skip
  // idle work if !MessageQueue.isIdle(), but this check is not very accurate
  // because the MessageQueue does not know about the additional tasks
  // potentially waiting in the Looper.
  //
  // Note that this won't cause us to fail to run java tasks using QuitWhenIdle,
  // as the JavaHandlerThread will finish running all currently scheduled tasks
  // before it quits. Also note that we can't just add an idle callback to the
  // java looper, as that will fire even if application tasks are still queued
  // up.
  delegate_->DoIdleWork();
  if (!next_work_info.delayed_run_time.is_max()) {
    ScheduleDelayedWork(next_work_info);
  }
}

void MessagePumpAndroid::Run(Delegate* delegate) {
  NOTREACHED() << "Unexpected call to Run()";
}

void MessagePumpAndroid::Attach(Delegate* delegate) {
  DCHECK(!quit_);

  // Since the Looper is controlled by the UI thread or JavaHandlerThread, we
  // can't use Run() like we do on other platforms or we would prevent Java
  // tasks from running. Instead we create and initialize a run loop here, then
  // return control back to the Looper.

  SetDelegate(delegate);
  run_loop_ = std::make_unique<RunLoop>();
  // Since the RunLoop was just created above, BeforeRun should be guaranteed to
  // return true (it only returns false if the RunLoop has been Quit already).
  CHECK(run_loop_->BeforeRun());
}

void MessagePumpAndroid::Quit() {
  if (quit_) {
    return;
  }

  quit_ = true;

  int64_t value;
  // Clear any pending timer.
  read(delayed_fd_, &value, sizeof(value));
  // Clear the eventfd.
  read(non_delayed_fd_, &value, sizeof(value));

  if (run_loop_) {
    run_loop_->AfterRun();
    run_loop_ = nullptr;
  }
  if (on_quit_callback_) {
    std::move(on_quit_callback_).Run();
  }
}

void MessagePumpAndroid::ScheduleWork() {
  ScheduleWorkInternal(/*do_idle_work=*/false);
}

void MessagePumpAndroid::ScheduleWorkInternal(bool do_idle_work) {
  // Write (add) |value| to the eventfd. This tells the Looper to wake up and
  // call our callback, allowing us to run tasks. This also allows us to detect,
  // when we clear the fd, whether additional work was scheduled after we
  // finished performing work, but before we cleared the fd, as we'll read back
  // >=2 instead of 1 in that case. See the eventfd man pages
  // (http://man7.org/linux/man-pages/man2/eventfd.2.html) for details on how
  // the read and write APIs for this file descriptor work, specifically without
  // EFD_SEMAPHORE.
  // Note: Calls with |do_idle_work| set to true may race with potential calls
  // where the parameter is false. This is fine as write() is adding |value|,
  // not overwriting the existing value, and as such racing calls would merely
  // have their values added together. Since idle work is only executed when the
  // value read equals kTryNativeWorkBeforeIdleBit, a race would prevent idle
  // work from being run and trigger another call to this method with
  // |do_idle_work| set to true.
  uint64_t value = do_idle_work ? kTryNativeWorkBeforeIdleBit : 1;
  long ret = write(non_delayed_fd_, &value, sizeof(value));
  DPCHECK(ret >= 0);
}

void MessagePumpAndroid::OnReturnFromLooper() {
  if (!is_type_ui_) {
    return;
  }
  auto& checker = InputHintChecker::GetInstance();
  if (checker.is_after_input_yield()) {
    InputHintChecker::GetInstance().RecordInputHintResult(
        InputHintResult::kBackToNative);
  }
  checker.set_is_after_input_yield(false);
}

// Records an approximation of the top of the stack ("pseudo stack top") for
// conservative stack scanning, which is much cheaper to obtain than
// `partition_alloc::internal::GetStackTop()`.
//
// This is called at the two entry points from the Android Looper into the
// Chrome native library. Running any native message loop task on the UI thread
// requires going through one of them first. The Looper starts running before
// the Chrome native code is even loaded and never returns, so a stack address
// taken next to it separates the Chrome part of the stack from the Android
// Framework part below it.
//
// The highest address ever observed here is kept, since the depth of the
// Android Framework frames below us varies between wakeups. The highest address
// is cached in `pseudo_stack_top_` so that we only notify the StackTopRegistry
// on the rare occasions when the value actually grows.
//
// We restrict this to the main thread. Before the main thread has pumped its
// first task, the stack top is unset and PartitionAlloc's `StackTopRegistry`
// will return `nullptr`.
void MessagePumpAndroid::MaybeUpdatePseudoStackTop() {
  if (!should_update_pseudo_stack_top_) {
    return;
  }
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  uintptr_t stack_address = partition_alloc::internal::GetStackPointer();
  if (stack_address <= pseudo_stack_top_) {
    return;
  }
  pseudo_stack_top_ = stack_address;
  partition_alloc::internal::StackTopRegistry::Get()
      .OverwriteCurrentThreadStackTop(stack_address);
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void MessagePumpAndroid::ScheduleDelayedWork(
    const Delegate::NextWorkInfo& next_work_info) {
  if (ShouldQuit()) {
    return;
  }

  if (delayed_scheduled_time_ &&
      *delayed_scheduled_time_ == next_work_info.delayed_run_time) {
    return;
  }

  DCHECK(!next_work_info.is_immediate());
  delayed_scheduled_time_ = next_work_info.delayed_run_time;
  int64_t nanos =
      next_work_info.delayed_run_time.since_origin().InNanoseconds();
  struct itimerspec ts;
  ts.it_interval.tv_sec = 0;  // Don't repeat.
  ts.it_interval.tv_nsec = 0;
  ts.it_value.tv_sec =
      static_cast<time_t>(nanos / TimeTicks::kNanosecondsPerSecond);
  ts.it_value.tv_nsec = nanos % TimeTicks::kNanosecondsPerSecond;

  long ret = timerfd_settime(delayed_fd_, TFD_TIMER_ABSTIME, &ts, nullptr);
  DPCHECK(ret >= 0);
}

IOWatcher* MessagePumpAndroid::GetIOWatcher() {
  if (!io_watcher_) {
    io_watcher_ = std::make_unique<IOWatcherImpl>(looper_);
  }
  return io_watcher_.get();
}

bool MessagePumpAndroid::IsAsyncIOSupported() {
  return true;
}

void MessagePumpAndroid::QuitWhenIdle(base::OnceClosure callback) {
  DCHECK(!on_quit_callback_);
  DCHECK(run_loop_);
  on_quit_callback_ = std::move(callback);
  run_loop_->QuitWhenIdle();
  // Pump the loop in case we're already idle.
  ScheduleWork();
}

MessagePump::Delegate* MessagePumpAndroid::SetDelegate(Delegate* delegate) {
  return std::exchange(delegate_, delegate);
}

bool MessagePumpAndroid::SetQuit(bool quit) {
  return std::exchange(quit_, quit);
}

}  // namespace base
