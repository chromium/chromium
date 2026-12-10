// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/message_loop/message_pump_epoll.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/message_loop/message_pump_type.h"
#include "base/posix/eintr_wrapper.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/synchronization/waitable_event_watcher.h"
#include "base/task/current_thread.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

class MessagePumpEpollTest : public testing::Test {
 public:
  MessagePumpEpollTest()
      : task_environment_(std::make_unique<test::SingleThreadTaskEnvironment>(
            test::SingleThreadTaskEnvironment::MainThreadType::UI)),
        io_thread_("MessagePumpEpollTestIOThread") {}
  ~MessagePumpEpollTest() override = default;

  int receiver() const { return receiver_.get(); }
  int sender() const { return sender_.get(); }

  scoped_refptr<SingleThreadTaskRunner> io_runner() const {
    return io_thread_.task_runner();
  }

  void ClearNotifications() {
    int unused;
    while (read(receiver_.get(), &unused, sizeof(unused)) == sizeof(unused)) {
    }
  }

  void Notify() {
    const int data = 42;
    PCHECK(write(sender_.get(), &data, sizeof(data)) == sizeof(data));
  }

  // Performs a single non-blocking epoll_wait() or poll() and dispatches
  // whatever is ready, exactly as Run() would. Returns true iff any events
  // were dispatched.
  static bool DispatchReadyEvents(MessagePumpEpoll* pump) {
    return pump->WaitForEpollEvents(TimeDelta());
  }

 protected:
  void SetUp() override {
    Thread::Options options(MessagePumpType::IO, 0);
    ASSERT_TRUE(io_thread_.StartWithOptions(std::move(options)));
    int fds[2];
    int rv = socketpair(AF_UNIX, SOCK_STREAM, 0, fds);
    CHECK_EQ(rv, 0);
    PCHECK(fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0);
    receiver_ = base::ScopedFD(fds[0]);
    sender_ = base::ScopedFD(fds[1]);
  }

  void TearDown() override {
    // Some tests watch `receiver_` from the `io_thread_`. The `io_thread_` must
    // thus be joined to ensure those watches are complete before closing the
    // sockets.
    io_thread_.Stop();
  }

  void SimulateIOEvent(MessagePumpEpoll* pump,
                       MessagePumpEpoll::FdWatchController* controller) {
    pump->HandleEvent(0, /*can_read=*/true, /*can_write=*/true, controller);
  }

  static constexpr char null_byte_ = 0;
  std::unique_ptr<test::SingleThreadTaskEnvironment> task_environment_;

 private:
  Thread io_thread_;
  base::ScopedFD receiver_;
  base::ScopedFD sender_;
};

namespace {

TEST_F(MessagePumpEpollTest, QuitOutsideOfRun) {
  auto pump = std::make_unique<MessagePumpEpoll>();
  ASSERT_DCHECK_DEATH(pump->Quit());
}

class BaseWatcher : public MessagePumpEpoll::FdWatcher {
 public:
  BaseWatcher() = default;
  ~BaseWatcher() override = default;

  // base:MessagePumpEpoll::FdWatcher interface
  void OnFileCanReadWithoutBlocking(int /* fd */) override { NOTREACHED(); }
  void OnFileCanWriteWithoutBlocking(int /* fd */) override { NOTREACHED(); }
};

class DeleteWatcher : public BaseWatcher {
 public:
  explicit DeleteWatcher(
      std::unique_ptr<MessagePumpEpoll::FdWatchController> controller)
      : controller_(std::move(controller)) {}

  ~DeleteWatcher() override { DCHECK(!controller_); }

  MessagePumpEpoll::FdWatchController* controller() {
    return controller_.get();
  }

  void OnFileCanWriteWithoutBlocking(int /* fd */) override {
    DCHECK(controller_);
    controller_.reset();
  }

 private:
  std::unique_ptr<MessagePumpEpoll::FdWatchController> controller_;
};

TEST_F(MessagePumpEpollTest, DeleteWatcher) {
  DeleteWatcher delegate(
      std::make_unique<MessagePumpEpoll::FdWatchController>(FROM_HERE));
  auto pump = std::make_unique<MessagePumpEpoll>();
  pump->WatchFileDescriptor(receiver(), false,
                            MessagePumpEpoll::WATCH_READ_WRITE,
                            delegate.controller(), &delegate);
  SimulateIOEvent(pump.get(), delegate.controller());
}

class StopWatcher : public BaseWatcher {
 public:
  explicit StopWatcher(MessagePumpEpoll::FdWatchController* controller)
      : controller_(controller) {}

  ~StopWatcher() override = default;

  void OnFileCanWriteWithoutBlocking(int /* fd */) override {
    controller_->StopWatchingFileDescriptor();
  }

 private:
  raw_ptr<MessagePumpEpoll::FdWatchController> controller_ = nullptr;
};

TEST_F(MessagePumpEpollTest, StopWatcher) {
  auto pump = std::make_unique<MessagePumpEpoll>();
  MessagePumpEpoll::FdWatchController controller(FROM_HERE);
  StopWatcher delegate(&controller);
  pump->WatchFileDescriptor(receiver(), false,
                            MessagePumpEpoll::WATCH_READ_WRITE, &controller,
                            &delegate);
  SimulateIOEvent(pump.get(), &controller);
}

// A read watcher which, when notified, stops watching on a different
// FdWatchController.
class StopOtherWatcherOnRead : public BaseWatcher {
 public:
  explicit StopOtherWatcherOnRead(MessagePumpEpoll::FdWatchController* other)
      : other_(other) {}
  ~StopOtherWatcherOnRead() override = default;

  void OnFileCanReadWithoutBlocking(int /* fd */) override {
    ++read_count_;
    other_->StopWatchingFileDescriptor();
  }

  int read_count() const { return read_count_; }

 private:
  raw_ptr<MessagePumpEpoll::FdWatchController> other_ = nullptr;
  int read_count_ = 0;
};

// Regression test for crbug.com/540823650: when two controllers watch the same
// fd and both of their interests are satisfied by a single epoll event, the
// first callback stopping (but not destroying) the second controller must not
// cause the pump to dispatch to the second controller's now-null watcher.
//
// In production this happens with net::UDPSocketPosix (which owns separate
// read_socket_watcher_ and write_socket_watcher_ controllers on the same fd)
// when its read completion callback triggers synchronous socket closure in the
// caller (e.g. QuicChromiumClientSession::OnReadError() ->
// OnConnectionClosed() -> QuicChromiumPacketReader::CloseSocket() ->
// UDPSocketPosix::Close()), stopping write_socket_watcher_ while a write watch
// is pending.
TEST_F(MessagePumpEpollTest, StopOtherControllerOnSameFdDuringDispatch) {
  auto pump = std::make_unique<MessagePumpEpoll>();
  MessagePumpEpoll::FdWatchController read_controller(FROM_HERE);
  MessagePumpEpoll::FdWatchController write_controller(FROM_HERE);
  StopOtherWatcherOnRead read_watcher(&write_controller);
  // BaseWatcher's callbacks are NOTREACHED(), so any dispatch to this watcher
  // fails the test.
  BaseWatcher write_watcher;

  // Registration order matters: the read interest must be dispatched first.
  ASSERT_TRUE(pump->WatchFileDescriptor(receiver(), /*persistent=*/true,
                                        MessagePumpEpoll::WATCH_READ,
                                        &read_controller, &read_watcher));
  ASSERT_TRUE(pump->WatchFileDescriptor(receiver(), /*persistent=*/true,
                                        MessagePumpEpoll::WATCH_WRITE,
                                        &write_controller, &write_watcher));

  // A fresh socketpair end is always writable; making it readable too means a
  // single epoll event satisfies both interests.
  Notify();
  EXPECT_TRUE(DispatchReadyEvents(pump.get()));
  EXPECT_EQ(read_watcher.read_count(), 1);

  read_controller.StopWatchingFileDescriptor();
  ClearNotifications();
}

void QuitMessageLoopAndStart(OnceClosure quit_closure) {
  std::move(quit_closure).Run();

  RunLoop runloop(RunLoop::Type::kNestableTasksAllowed);
  SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                        runloop.QuitClosure());
  runloop.Run();
}

class NestedPumpWatcher : public MessagePumpEpoll::FdWatcher {
 public:
  NestedPumpWatcher() = default;
  ~NestedPumpWatcher() override = default;

  void OnFileCanReadWithoutBlocking(int /* fd */) override {
    RunLoop runloop;
    SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, BindOnce(&QuitMessageLoopAndStart, runloop.QuitClosure()));
    runloop.Run();
  }

  void OnFileCanWriteWithoutBlocking(int /* fd */) override {}
};

TEST_F(MessagePumpEpollTest, NestedPumpWatcher) {
  NestedPumpWatcher delegate;
  auto pump = std::make_unique<MessagePumpEpoll>();
  MessagePumpEpoll::FdWatchController controller(FROM_HERE);
  pump->WatchFileDescriptor(receiver(), false, MessagePumpEpoll::WATCH_READ,
                            &controller, &delegate);
  SimulateIOEvent(pump.get(), &controller);
}

void FatalClosure() {
  FAIL() << "Reached fatal closure.";
}

class QuitWatcher : public BaseWatcher {
 public:
  explicit QuitWatcher(base::OnceClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}

  void OnFileCanReadWithoutBlocking(int /* fd */) override {
    // Post a fatal closure to the MessageLoop before we quit it.
    SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, BindOnce(&FatalClosure));

    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

 private:
  base::OnceClosure quit_closure_;
};

void WriteFDWrapper(const int fd,
                    const char* buf,
                    int size,
                    WaitableEvent* event) {
  ASSERT_TRUE(WriteFileDescriptor(fd, std::string_view(buf, size)));
}

// Tests that MessagePumpEpoll quits immediately when it is quit from
// within a wakeup.
TEST_F(MessagePumpEpollTest, QuitWatcher) {
  // Delete the old TaskEnvironment so that we can manage our own one here.
  task_environment_.reset();

  auto executor_pump = std::make_unique<MessagePumpEpoll>();
  MessagePumpEpoll* pump = executor_pump.get();
  SingleThreadTaskExecutor executor(std::move(executor_pump));
  RunLoop run_loop;
  QuitWatcher delegate(run_loop.QuitClosure());
  MessagePumpEpoll::FdWatchController controller(FROM_HERE);
  WaitableEvent event(WaitableEvent::ResetPolicy::AUTOMATIC,
                      WaitableEvent::InitialState::NOT_SIGNALED);
  auto watcher = std::make_unique<WaitableEventWatcher>();

  // Tell the pump to watch the pipe.
  pump->WatchFileDescriptor(receiver(), false, MessagePumpEpoll::WATCH_READ,
                            &controller, &delegate);

  // Make the IO thread wait for |event| before writing to sender().
  WaitableEventWatcher::EventCallback write_fd_task =
      BindOnce(&WriteFDWrapper, sender(), &null_byte_, 1);
  io_runner()->PostTask(
      FROM_HERE, BindOnce(IgnoreResult(&WaitableEventWatcher::StartWatching),
                          Unretained(watcher.get()), &event,
                          std::move(write_fd_task), io_runner()));

  // Queue |event| to signal on |sequence_manager|.
  SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, BindOnce(&WaitableEvent::Signal, Unretained(&event)));

  // Now run the MessageLoop.
  run_loop.Run();

  // StartWatching can move |watcher| to IO thread. Release on IO thread.
  io_runner()->PostTask(FROM_HERE, BindOnce(&WaitableEventWatcher::StopWatching,
                                            Owned(watcher.release())));
}

class InnerNestedWatcher : public MessagePumpEpoll::FdWatcher {
 public:
  InnerNestedWatcher(MessagePumpEpollTest& test,
                     MessagePumpEpoll::FdWatchController& outer_controller,
                     base::OnceClosure callback)
      : test_(test),
        outer_controller_(outer_controller),
        callback_(std::move(callback)) {
    base::CurrentIOThread::Get().WatchFileDescriptor(
        test_->receiver(), false, MessagePumpEpoll::WATCH_READ, &controller_,
        this);
  }
  ~InnerNestedWatcher() override = default;

  void OnFileCanReadWithoutBlocking(int) override {
    // Cancelling the outer watch from within this inner event handler must be
    // safe.
    outer_controller_->StopWatchingFileDescriptor();
    std::move(callback_).Run();
  }

  void OnFileCanWriteWithoutBlocking(int) override {}

 private:
  const raw_ref<MessagePumpEpollTest> test_;
  const raw_ref<MessagePumpEpoll::FdWatchController> outer_controller_;
  base::OnceClosure callback_;
  MessagePumpEpoll::FdWatchController controller_{FROM_HERE};
};

class OuterNestedWatcher : public MessagePumpEpoll::FdWatcher {
 public:
  OuterNestedWatcher(MessagePumpEpollTest& test, base::OnceClosure callback)
      : test_(test), callback_(std::move(callback)) {
    base::RunLoop loop;
    test_->io_runner()->PostTask(
        FROM_HERE, base::BindOnce(&OuterNestedWatcher::InitOnIOThread,
                                  base::Unretained(this), loop.QuitClosure()));
    loop.Run();
  }

  ~OuterNestedWatcher() override = default;

  void OnFileCanReadWithoutBlocking(int) override {
    // Ensure that another notification will wake any active FdWatcher.
    test_->ClearNotifications();

    base::RunLoop loop;
    std::unique_ptr<InnerNestedWatcher> inner_watcher =
        std::make_unique<InnerNestedWatcher>(test_.get(), *controller_,
                                             loop.QuitClosure());
    test_->Notify();
    loop.Run();

    // Ensure that `InnerNestedWatcher` is destroyed before
    // `OuterNestedWatcher`.
    inner_watcher.reset();
    controller_.reset();
    std::move(callback_).Run();
  }

  void OnFileCanWriteWithoutBlocking(int) override {}

 private:
  void InitOnIOThread(base::OnceClosure ready_callback) {
    controller_ =
        std::make_unique<MessagePumpEpoll::FdWatchController>(FROM_HERE);
    base::CurrentIOThread::Get().WatchFileDescriptor(
        test_->receiver(), false, MessagePumpEpoll::WATCH_READ,
        controller_.get(), this);
    std::move(ready_callback).Run();
  }

  const raw_ref<MessagePumpEpollTest> test_;
  base::OnceClosure callback_;
  std::unique_ptr<MessagePumpEpoll::FdWatchController> controller_;
};

TEST_F(MessagePumpEpollTest, NestedNotification) {
  // Regression test for https://crbug.com/1469529. Verifies that it's safe for
  // a nested RunLoop to stop watching a file descriptor while the outer RunLoop
  // is handling an event for the same descriptor.
  base::RunLoop loop;
  OuterNestedWatcher watcher(*this, loop.QuitClosure());
  Notify();
  loop.Run();
}

class RepeatWatcher : public BaseWatcher {
 public:
  RepeatWatcher(MessagePumpEpoll* pump,
                int fd,
                MessagePumpForIO::Mode mode,
                bool persistent,
                int repeat)
      : pump_(pump),
        fd_(fd),
        mode_(mode),
        persistent_(persistent),
        repeat_(repeat),
        fd_watch_controller_(FROM_HERE) {}

  ~RepeatWatcher() override { EXPECT_EQ(repeat_, 0); }

  void StartWatching() {
    const bool watch_success = pump_->WatchFileDescriptor(
        fd_, persistent_, mode_, &fd_watch_controller_, this);
    ASSERT_TRUE(watch_success);
  }

  void OnFileCanReadWithoutBlocking(int fd) override {
    EXPECT_EQ(fd_, fd);
    EXPECT_GT(repeat_, 0);

    --repeat_;

    if (persistent_) {
      if (repeat_ == 0) {
        // Need to stop watching the fd explicitly if it's configured as
        // persistent.
        fd_watch_controller_.StopWatchingFileDescriptor();
      }
    } else {
      if (repeat_ > 0) {
        // Need to restart watching the fd explicitly if it's not configured as
        // persistent.
        StartWatching();
      }
    }
  }

 private:
  raw_ptr<MessagePumpEpoll> pump_;
  int fd_;
  MessagePumpForIO::Mode mode_;
  bool persistent_;
  int repeat_;
  MessagePumpEpoll::FdWatchController fd_watch_controller_;
};

void RepeatEventTest(bool persistent,
                     int repeat,
                     std::unique_ptr<MessagePumpEpoll> executor_pump,
                     int sender,
                     int receiver) {
  MessagePumpEpoll* pump = executor_pump.get();
  SingleThreadTaskExecutor executor(std::move(executor_pump));
  RunLoop run_loop;
  RepeatWatcher delegate(pump, receiver, MessagePumpEpoll::WATCH_READ,
                         persistent, repeat);

  delegate.StartWatching();

  const char null = 0;
  ASSERT_TRUE(WriteFileDescriptor(sender, std::string_view(&null, 1)));

  // The RunLoop must go to the idle state after the callback is called the
  // number of times specified by `repeat`.
  run_loop.RunUntilIdle();
}

// Tests that MessagePumpEpoll calls FdWatcher's callback repeatedly when
// it's configured as persistent.
TEST_F(MessagePumpEpollTest, RepeatPersistentEvent) {
  // Delete the old TaskEnvironment so that we can manage our own one here.
  task_environment_.reset();

  RepeatEventTest(/* persistent= */ true, /* repeat= */ 3,
                  std::make_unique<MessagePumpEpoll>(), sender(), receiver());
}

// Tests that MessagePumpEpoll calls FdWatcher's callback repeatedly when it's
// not configured as persistent but reconfigured in the callback.
TEST_F(MessagePumpEpollTest, RepeatOneShotEvent) {
  // Delete the old TaskEnvironment so that we can manage our own one here.
  task_environment_.reset();

  RepeatEventTest(/* persistent= */ false, /* repeat= */ 3,
                  std::make_unique<MessagePumpEpoll>(), sender(), receiver());
}

class StopBothWatchersOnRead : public BaseWatcher {
 public:
  StopBothWatchersOnRead(MessagePumpEpoll::FdWatchController* read_controller,
                         MessagePumpEpoll::FdWatchController* write_controller,
                         OnceClosure quit_closure)
      : read_controller_(read_controller),
        write_controller_(write_controller),
        quit_closure_(std::move(quit_closure)) {}
  ~StopBothWatchersOnRead() override = default;

  void OnFileCanReadWithoutBlocking(int /* fd */) override {
    read_controller_->StopWatchingFileDescriptor();
    write_controller_->StopWatchingFileDescriptor();
    std::move(quit_closure_).Run();
  }

 private:
  raw_ptr<MessagePumpEpoll::FdWatchController> read_controller_;
  raw_ptr<MessagePumpEpoll::FdWatchController> write_controller_;
  OnceClosure quit_closure_;
};

// Regression test for b/515435405. Verifies that when two controllers watch the
// same fd (for read and write respectively) and a single epoll event satisfies
// both, stopping the second controller from within the first controller's
// callback without destroying it does not dispatch the event to the stopped
// controller or access a destroyed EpollEventEntry.
TEST_F(MessagePumpEpollTest, StopOtherWatcherDuringEvent) {
  task_environment_.reset();

  auto executor_pump = std::make_unique<MessagePumpEpoll>();
  MessagePumpEpoll* pump = executor_pump.get();
  SingleThreadTaskExecutor executor(std::move(executor_pump));
  RunLoop run_loop;

  MessagePumpEpoll::FdWatchController read_controller(FROM_HERE);
  MessagePumpEpoll::FdWatchController write_controller(FROM_HERE);
  StopBothWatchersOnRead delegate(&read_controller, &write_controller,
                                  run_loop.QuitClosure());

  ASSERT_TRUE(pump->WatchFileDescriptor(receiver(), /*persistent=*/false,
                                        MessagePumpEpoll::WATCH_READ,
                                        &read_controller, &delegate));
  ASSERT_TRUE(pump->WatchFileDescriptor(receiver(), /*persistent=*/false,
                                        MessagePumpEpoll::WATCH_WRITE,
                                        &write_controller, &delegate));

  // Make `receiver()` readable in addition to already being writable, so that
  // a single epoll event triggers both interests.
  Notify();

  run_loop.Run();
}

void DrainFd(int fd) {
  std::array<char, 16> buf;
  ssize_t rv;
  while ((rv = HANDLE_EINTR(read(fd, buf.data(), buf.size()))) > 0) {
  }
  EXPECT_TRUE(rv == 0 || errno == EAGAIN || errno == EWOULDBLOCK);
}

class TestPipe {
 public:
  TestPipe() {
    EXPECT_TRUE(CreatePipe(&read_fd_, &write_fd_, /*non_blocking=*/true));
  }

  void WriteByte() { EXPECT_TRUE(WriteFileDescriptor(write_fd_.get(), "x")); }
  void Drain() { DrainFd(read_fd_.get()); }
  int read_fd() const { return read_fd_.get(); }

 private:
  ScopedFD read_fd_;
  ScopedFD write_fd_;
};

// Auto-draining BaseWatcher that owns its FdWatchController (destroyed before
// the BaseWatcher base class) and tracks notification counts.
class TestWatch : public BaseWatcher {
 public:
  TestWatch() = default;
  ~TestWatch() override = default;

  void Watch(MessagePumpEpoll* pump,
             int fd,
             bool persistent,
             RepeatingClosure on_readable = DoNothing()) {
    on_readable_ = std::move(on_readable);
    if (!controller_) {
      controller_ =
          std::make_unique<MessagePumpEpoll::FdWatchController>(FROM_HERE);
    }
    EXPECT_TRUE(pump->WatchFileDescriptor(
        fd, persistent, MessagePumpEpoll::WATCH_READ, controller_.get(), this));
  }

  void Stop() {
    if (controller_) {
      controller_->StopWatchingFileDescriptor();
    }
  }

  void DestroyController() { controller_.reset(); }
  int notifications() const { return notifications_; }

  void OnFileCanReadWithoutBlocking(int fd) override {
    DrainFd(fd);
    ++notifications_;
    on_readable_.Run();
  }

 private:
  RepeatingClosure on_readable_;
  int notifications_ = 0;
  std::unique_ptr<MessagePumpEpoll::FdWatchController> controller_;
};

enum class PumpMode {
  kEpoll,
  kPoll,
};

// Single-threaded parameterized fixture that configures
// `kUsePollForMessagePumpEpoll` before any pump or thread exists, avoiding
// mutating global FeatureList state while background threads are running.
class MessagePumpEpollModeTest : public testing::TestWithParam<PumpMode> {
 protected:
  MessagePumpEpollModeTest()
      : restore_features_(BindOnce(&MessagePumpEpoll::InitializeFeatures)) {
    features_.InitWithFeatureState(kUsePollForMessagePumpEpoll, use_poll());
    MessagePumpEpoll::InitializeFeatures();
    auto pump = std::make_unique<MessagePumpEpoll>();
    MessagePumpEpoll* raw_pump = pump.get();
    executor_ = std::make_unique<SingleThreadTaskExecutor>(std::move(pump));
    pump_ = raw_pump;
  }

  ~MessagePumpEpollModeTest() override = default;

  static bool use_poll() { return GetParam() == PumpMode::kPoll; }
  MessagePumpEpoll* pump() { return pump_; }
  bool DispatchReadyEvents() {
    return MessagePumpEpollTest::DispatchReadyEvents(pump_);
  }

  // Symmetric helper for verifying that stopping an active `persistent` or
  // one-shot watch on an FD that still has an inactive one-shot watch
  // invalidates its pending slot in the same WaitForEpollEvents() batch.
  void VerifyStopPendingEntryWithInactiveOneShot(bool persistent) {
    // Declared in teardown-safe order: watches unregister before pipes close.
    std::array<TestPipe, 2> pipes;
    std::array<TestWatch, 2> oneshots;
    std::array<TestWatch, 2> actives;
    int stop_callbacks = 0;
    std::optional<size_t> stopped_index;

    // Trigger and deactivate a one-shot watch on both FDs so either FD's entry
    // retains an inactive interest after its second controller is stopped.
    for (size_t i = 0; i < pipes.size(); ++i) {
      oneshots[i].Watch(pump(), pipes[i].read_fd(), /*persistent=*/false);
      pipes[i].WriteByte();
    }
    EXPECT_TRUE(DispatchReadyEvents());
    EXPECT_EQ(oneshots[0].notifications(), 1);
    EXPECT_EQ(oneshots[1].notifications(), 1);

    for (size_t i = 0; i < pipes.size(); ++i) {
      actives[i].Watch(pump(), pipes[i].read_fd(), persistent,
                       BindLambdaForTesting([&, i] {
                         ++stop_callbacks;
                         const size_t other = 1 - i;
                         stopped_index = other;
                         // Stop the other pending FD's active controller, drain
                         // it, and re-arm its inactive one-shot controller in
                         // the same callback; the stale pending slot must be
                         // invalidated rather than spuriously firing.
                         actives[other].Stop();
                         pipes[other].Drain();
                         oneshots[other].Watch(pump(), pipes[other].read_fd(),
                                               /*persistent=*/false);
                       }));
      pipes[i].WriteByte();
    }

    EXPECT_TRUE(DispatchReadyEvents());
    ASSERT_TRUE(stopped_index.has_value());
    EXPECT_EQ(stop_callbacks, 1);
    EXPECT_EQ(oneshots[*stopped_index].notifications(), 1);

    // Subsequent readiness on the re-armed FD must still notify its one-shot.
    pipes[*stopped_index].WriteByte();
    EXPECT_TRUE(DispatchReadyEvents());
    EXPECT_EQ(oneshots[*stopped_index].notifications(), 2);
  }

 private:
  // Declared in reverse teardown order: `pump_` clears before `executor_`
  // destroys it, and `restore_features_` runs last after `features_` resets.
  ScopedClosureRunner restore_features_;
  test::ScopedFeatureList features_;
  std::unique_ptr<SingleThreadTaskExecutor> executor_;
  raw_ptr<MessagePumpEpoll> pump_ = nullptr;
};

// Verifies that when two persistent FDs are ready in an outer
// WaitForEpollEvents() batch and the first callback runs a nested RunLoop that
// dispatches and destroys the second FD's controller (erasing its
// EpollEventEntry), resuming the outer WaitForEpollEvents() safely skips the
// invalidated outer slot.
TEST_P(MessagePumpEpollModeTest, NestedRunLoopDestroysOtherPendingEntry) {
  std::array<TestPipe, 2> pipes;
  std::array<TestWatch, 2> watches;
  RunLoop outer_loop;
  RunLoop* active_inner_loop = nullptr;

  for (size_t i = 0; i < pipes.size(); ++i) {
    watches[i].Watch(
        pump(), pipes[i].read_fd(), /*persistent=*/true,
        BindLambdaForTesting([&, i] {
          if (!active_inner_loop) {
            RunLoop inner_loop(RunLoop::Type::kNestableTasksAllowed);
            active_inner_loop = &inner_loop;
            inner_loop.Run();
            active_inner_loop = nullptr;
            outer_loop.Quit();
          } else {
            // Destroy the second FD's controller while its outer
            // slot is still pending.
            watches[i].DestroyController();
            active_inner_loop->Quit();
          }
        }));
    pipes[i].WriteByte();
  }

  outer_loop.Run();
  EXPECT_EQ(watches[0].notifications(), 1);
  EXPECT_EQ(watches[1].notifications(), 1);
}

// Verifies that when a nested WaitForEpollEvents() drains a second pending
// persistent FD without destroying its controller, the outer
// WaitForEpollEvents() does not dispatch a stale duplicate notification, and
// subsequent readiness still notifies the persistent watcher.
TEST_P(MessagePumpEpollModeTest,
       NestedWaitDrainsOtherPendingEntryWithoutDuplicateDispatch) {
  std::array<TestPipe, 2> pipes;
  std::array<TestWatch, 2> watches;
  std::optional<size_t> second;

  for (size_t i = 0; i < pipes.size(); ++i) {
    watches[i].Watch(pump(), pipes[i].read_fd(), /*persistent=*/true,
                     BindLambdaForTesting([&, i] {
                       if (!second.has_value()) {
                         second = 1 - i;
                         EXPECT_TRUE(DispatchReadyEvents());
                       }
                     }));
    pipes[i].WriteByte();
  }

  EXPECT_TRUE(DispatchReadyEvents());
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(watches[0].notifications(), 1);
  EXPECT_EQ(watches[1].notifications(), 1);

  // Persistent watch on the second FD must still receive new notifications.
  pipes[*second].WriteByte();
  EXPECT_TRUE(DispatchReadyEvents());
  EXPECT_EQ(watches[*second].notifications(), 2);
}

TEST_P(MessagePumpEpollModeTest,
       StopPendingPersistentEntryWithInactiveOneShotInterest) {
  VerifyStopPendingEntryWithInactiveOneShot(/*persistent=*/true);
}

TEST_P(MessagePumpEpollModeTest,
       StopPendingOneShotEntryWithInactiveOneShotInterest) {
  VerifyStopPendingEntryWithInactiveOneShot(/*persistent=*/false);
}

INSTANTIATE_TEST_SUITE_P(All,
                         MessagePumpEpollModeTest,
                         testing::Values(PumpMode::kEpoll, PumpMode::kPoll),
                         [](const testing::TestParamInfo<PumpMode>& info) {
                           return info.param == PumpMode::kPoll ? "Poll"
                                                                : "Epoll";
                         });

}  // namespace
}  // namespace base
