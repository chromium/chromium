// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <atomic>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/circular_deque.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequence_manager/sequence_manager.h"
#include "base/task/sequence_manager/task_queue.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_io_thread.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "ipc/ipc.mojom.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "ipc/ipc_listener.h"
#include "ipc/ipc_mojo_bootstrap.h"
#include "ipc/ipc_test.test-mojom.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/bindings/associated_group_controller.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/disconnect_reason.h"
#include "mojo/public/cpp/bindings/generic_pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/interface_id.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pipe_control_message_handler.h"
#include "mojo/public/cpp/bindings/pipe_control_message_proxy.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/bindings/sync_call_restrictions.h"
#include "mojo/public/cpp/system/functions.h"
#include "mojo/public/cpp/system/handle.h"
#include "mojo/public/cpp/system/handle_signals_state.h"
#include "mojo/public/cpp/system/message.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace IPC {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr mojo::InterfaceId kServerChannelReceiverId = 1;
constexpr std::string_view kTestEndpointInterface = "test.Endpoint";
constexpr std::string_view kIOBarrierInterface = "test.IOBarrier";

bool TimedWait(base::WaitableEvent& event) {
  return event.TimedWait(TestTimeouts::action_timeout());
}

// Thread-safe queue for process errors reported via Mojo's default error
// handler. Must be installed before any IO thread starts and kept alive until
// after the IO thread stops.
class BadMessageQueue {
 public:
  class ScopedObserver {
   public:
    ScopedObserver(BadMessageQueue& queue,
                   base::RepeatingCallback<void(std::string_view)> observer)
        : queue_(queue) {
      queue_->SetObserver(std::move(observer));
    }
    ScopedObserver(const ScopedObserver&) = delete;
    ScopedObserver& operator=(const ScopedObserver&) = delete;
    ~ScopedObserver() { queue_->SetObserver(base::NullCallback()); }

   private:
    const raw_ref<BadMessageQueue> queue_;
  };

  BadMessageQueue() : cv_(&lock_) {}
  BadMessageQueue(const BadMessageQueue&) = delete;
  BadMessageQueue& operator=(const BadMessageQueue&) = delete;

  void Record(const std::string& error) {
    base::RepeatingCallback<void(std::string_view)> observer;
    {
      base::AutoLock lock(lock_);
      messages_.push_back(error);
      observer = observer_;
      cv_.Signal();
    }
    if (observer) {
      observer.Run(error);
    }
  }

  bool IsEmpty() const {
    base::AutoLock lock(lock_);
    return messages_.empty();
  }

  std::string TakeNext() {
    base::AutoLock lock(lock_);
    const base::TimeTicks deadline =
        base::TimeTicks::Now() + TestTimeouts::action_timeout();
    while (messages_.empty()) {
      const base::TimeDelta remaining = deadline - base::TimeTicks::Now();
      if (remaining <= base::TimeDelta()) {
        ADD_FAILURE() << "Timed out waiting for bad message";
        return {};
      }
      cv_.TimedWait(remaining);
    }
    std::string error = std::move(messages_.front());
    messages_.pop_front();
    return error;
  }

  std::vector<std::string> DrainAll() {
    base::AutoLock lock(lock_);
    std::vector<std::string> drained;
    drained.reserve(messages_.size());
    while (!messages_.empty()) {
      drained.push_back(std::move(messages_.front()));
      messages_.pop_front();
    }
    return drained;
  }

 private:
  void SetObserver(base::RepeatingCallback<void(std::string_view)> observer) {
    base::AutoLock lock(lock_);
    observer_ = std::move(observer);
  }

  mutable base::Lock lock_;
  base::ConditionVariable cv_;
  base::circular_deque<std::string> messages_ GUARDED_BY(lock_);
  base::RepeatingCallback<void(std::string_view)> observer_ GUARDED_BY(lock_);
};

// Assigns an explicit wire InterfaceId when serializing handles in RawPeerPipe.
class IdAssigningGroupController : public mojo::AssociatedGroupController {
 public:
  explicit IdAssigningGroupController(
      scoped_refptr<base::SequencedTaskRunner> runner)
      : mojo::AssociatedGroupController(std::move(runner)) {}

  void set_next_id(mojo::InterfaceId id) { next_id_ = id; }

  mojo::InterfaceId AssociateInterface(
      mojo::ScopedInterfaceEndpointHandle) override {
    return next_id_;
  }
  mojo::ScopedInterfaceEndpointHandle CreateLocalEndpointHandle(
      mojo::InterfaceId) override {
    return {};
  }
  void CloseEndpointHandle(
      mojo::InterfaceId,
      const std::optional<mojo::DisconnectReason>&) override {}
  void NotifyLocalEndpointOfPeerClosure(mojo::InterfaceId) override {}
  mojo::InterfaceEndpointController* AttachEndpointClient(
      const mojo::ScopedInterfaceEndpointHandle&,
      mojo::InterfaceEndpointClient*,
      scoped_refptr<base::SequencedTaskRunner>) override {
    return nullptr;
  }
  void DetachEndpointClient(
      const mojo::ScopedInterfaceEndpointHandle&) override {}
  void RaiseError() override {}

 private:
  ~IdAssigningGroupController() override = default;
  mojo::InterfaceId next_id_ = mojo::kInvalidInterfaceId;
};

class RecordingDriver : public mojom::SimpleTestDriver {
 public:
  explicit RecordingDriver(
      scoped_refptr<base::SequencedTaskRunner> expected_runner = nullptr)
      : expected_runner_(std::move(expected_runner)) {}

  void set_on_expect_value(base::RepeatingCallback<void(int32_t)> cb) {
    base::AutoLock lock(lock_);
    on_expect_value_ = std::move(cb);
  }
  void set_on_sync_call(base::RepeatingClosure cb) {
    base::AutoLock lock(lock_);
    on_sync_call_ = std::move(cb);
  }

  void ExpectValue(int32_t value) override {
    AssertSequence();
    base::RepeatingCallback<void(int32_t)> cb;
    {
      base::AutoLock lock(lock_);
      values_.push_back(value);
      cb = on_expect_value_;
    }
    if (cb) {
      cb.Run(value);
    }
  }

  void GetExpectedValue(GetExpectedValueCallback callback) override {
    AssertSequence();
    base::RepeatingClosure cb;
    {
      base::AutoLock lock(lock_);
      ++sync_call_count_;
      cb = on_sync_call_;
    }
    std::move(callback).Run(42);
    if (cb) {
      cb.Run();
    }
  }

  void RequestValue(RequestValueCallback cb) override { std::move(cb).Run(0); }

  void RequestQuit(RequestQuitCallback callback) override {
    ADD_FAILURE() << "Unexpected RequestQuit dispatch";
    std::move(callback).Run();
  }

  std::vector<int32_t> values() const {
    base::AutoLock lock(lock_);
    return values_;
  }
  int sync_call_count() const {
    base::AutoLock lock(lock_);
    return sync_call_count_;
  }

 private:
  void AssertSequence() const {
    if (expected_runner_) {
      EXPECT_TRUE(expected_runner_->RunsTasksInCurrentSequence());
    }
  }

  const scoped_refptr<base::SequencedTaskRunner> expected_runner_;
  mutable base::Lock lock_;
  std::vector<int32_t> values_ GUARDED_BY(lock_);
  int sync_call_count_ GUARDED_BY(lock_) = 0;
  base::RepeatingCallback<void(int32_t)> on_expect_value_ GUARDED_BY(lock_);
  base::RepeatingClosure on_sync_call_ GUARDED_BY(lock_);
};

// Raw wire-level peer for a MODE_SERVER ChannelAssociatedGroupController.
// Builds messages via generated proxies and mutates only the header fields
// needed to test routing and validation. Thread-safe across main and responder
// threads.
class RawPeerPipe {
 public:
  RawPeerPipe(mojo::ScopedMessagePipeHandle pipe,
              scoped_refptr<base::SequencedTaskRunner> task_runner)
      : pipe_(std::move(pipe)),
        id_controller_(base::MakeRefCounted<IdAssigningGroupController>(
            std::move(task_runner))) {}

  RawPeerPipe(const RawPeerPipe&) = delete;
  RawPeerPipe& operator=(const RawPeerPipe&) = delete;

  void Close() {
    base::AutoLock lock(lock_);
    pipe_.reset();
  }

  void WriteMessage(mojo::Message message) {
    message.SerializeIfNecessary();
    base::AutoLock lock(lock_);
    WriteMessageLocked(std::move(message));
  }

  void SendGetAssociatedInterface(std::string_view interface_name,
                                  mojo::InterfaceId target_id) {
    mojo::ScopedInterfaceEndpointHandle local, peer;
    mojo::ScopedInterfaceEndpointHandle::CreatePairPendingAssociation(&local,
                                                                      &peer);
    mojo::Message msg = CaptureMessage<mojom::ChannelProxy>([&](auto& p) {
      p.GetAssociatedInterface(mojo::GenericPendingAssociatedReceiver(
          interface_name, std::move(peer)));
    });
    SerializeAndWrite(std::move(msg), kServerChannelReceiverId, target_id);
  }

  void SendExpectValue(mojo::InterfaceId id, int32_t value) {
    mojo::Message msg = CaptureMessage<mojom::SimpleTestDriverProxy>(
        [value](auto& p) { p.ExpectValue(value); });
    msg.set_interface_id(id);
    WriteMessage(std::move(msg));
  }

  void SendRequestQuit(mojo::InterfaceId id,
                       uint64_t request_id,
                       uint32_t extra_flags = 0) {
    WriteRequest(CaptureMessage<mojom::SimpleTestDriverProxy>(
                     [](auto& p) { p.RequestQuit(base::DoNothing()); }),
                 id, request_id, extra_flags);
  }

  void SendGetExpectedValue(mojo::InterfaceId id, uint64_t request_id) {
    WriteRequest(CaptureMessage<mojom::SimpleTestDriverProxy>(
                     [](auto& p) { p.GetExpectedValue(base::DoNothing()); }),
                 id, request_id, mojo::Message::kFlagIsSync);
  }

  void SendIndirectGetPingReceiver(mojo::InterfaceId id,
                                   mojo::InterfaceId carried_id) {
    mojo::ScopedInterfaceEndpointHandle local, peer;
    mojo::ScopedInterfaceEndpointHandle::CreatePairPendingAssociation(&local,
                                                                      &peer);
    mojo::Message msg =
        CaptureMessage<mojom::IndirectTestDriverProxy>([&](auto& p) {
          p.GetPingReceiver(
              mojo::PendingAssociatedReceiver<mojom::PingReceiver>(
                  std::move(peer)));
        });
    SerializeAndWrite(std::move(msg), id, carried_id);
  }

  void SendClientBindSync(mojo::InterfaceId id,
                          uint64_t request_id,
                          mojo::InterfaceId carried_id) {
    mojo::ScopedInterfaceEndpointHandle local, peer;
    mojo::ScopedInterfaceEndpointHandle::CreatePairPendingAssociation(&local,
                                                                      &peer);
    mojo::Message msg =
        CaptureMessage<mojom::SimpleTestClientProxy>([&](auto& p) {
          p.BindSync(mojo::PendingAssociatedReceiver<mojom::SimpleTestClient>(
                         std::move(peer)),
                     base::DoNothing());
        });
    msg.set_request_id(request_id);
    msg.header()->flags |= mojo::Message::kFlagIsSync;
    SerializeAndWrite(std::move(msg), id, carried_id);
  }

  // `Terminator::Terminate` has identical empty request and response payloads,
  // so rewriting a captured request header produces a valid sync reply without
  // referencing private `-params-data.h` types.
  void SendTerminateReply(mojo::InterfaceId target_id, uint64_t request_id) {
    mojo::Message msg = CaptureMessage<mojom::TerminatorProxy>(
        [](auto& p) { p.Terminate(base::DoNothing()); });
    msg.set_interface_id(target_id);
    msg.set_request_id(request_id);
    msg.header()->flags =
        mojo::Message::kFlagIsResponse | mojo::Message::kFlagIsSync;
    WriteMessage(std::move(msg));
  }

  void SendPeerClosed(
      mojo::InterfaceId id,
      const std::optional<mojo::DisconnectReason>& reason = std::nullopt) {
    WriteMessage(
        mojo::PipeControlMessageProxy::ConstructPeerEndpointClosedMessage(
            id, reason));
  }

  bool ReadNextAssociatedMessageBlocking(mojo::Message* out_message) {
    constexpr mojo::InterfaceId kServerChannelSenderId =
        kServerChannelReceiverId | mojo::kInterfaceIdNamespaceMask;
    return WaitForPipeRead([&]() -> MojoResult {
      while (true) {
        mojo::ScopedMessageHandle handle;
        MojoResult rv;
        {
          base::AutoLock lock(lock_);
          if (!pipe_.is_valid()) {
            return MOJO_RESULT_CANCELLED;
          }
          rv = mojo::ReadMessageNew(pipe_.get(), &handle,
                                    MOJO_READ_MESSAGE_FLAG_NONE);
        }
        if (rv != MOJO_RESULT_OK) {
          return rv;
        }
        mojo::Message msg = mojo::Message::CreateFromMessageHandle(&handle);
        if (msg.IsNull()) {
          return MOJO_RESULT_ABORTED;
        }
        // Skip pipe-control messages and bootstrap mojom::Channel messages
        // (such as SetPeerPid or GetAssociatedInterface).
        if (mojo::PipeControlMessageHandler::IsPipeControlMessage(&msg) ||
            msg.interface_id() == kServerChannelSenderId) {
          continue;
        }
        *out_message = std::move(msg);
        return MOJO_RESULT_OK;
      }
    });
  }

  bool WaitForPeerClosedIds(std::set<mojo::InterfaceId> expected_ids) {
    return WaitForPipeRead([&]() -> MojoResult {
      while (!expected_ids.empty()) {
        mojo::ScopedMessageHandle handle;
        MojoResult rv;
        {
          base::AutoLock lock(lock_);
          if (!pipe_.is_valid()) {
            return MOJO_RESULT_CANCELLED;
          }
          rv = mojo::ReadMessageNew(pipe_.get(), &handle,
                                    MOJO_READ_MESSAGE_FLAG_NONE);
        }
        if (rv != MOJO_RESULT_OK) {
          return rv;
        }
        mojo::Message msg = mojo::Message::CreateFromMessageHandle(&handle);
        if (msg.IsNull()) {
          return MOJO_RESULT_ABORTED;
        }
        if (std::optional<mojo::InterfaceId> closed_id =
                mojo::PipeControlMessageHandler::
                    IsPeerAssociatedEndpointClosedEvent(msg)) {
          expected_ids.erase(*closed_id);
        }
      }
      return MOJO_RESULT_OK;
    });
  }

 private:
  template <typename TryReadFn>
  bool WaitForPipeRead(TryReadFn&& try_read) {
    MojoResult initial_rv = try_read();
    if (initial_rv == MOJO_RESULT_OK) {
      return true;
    }
    if (initial_rv != MOJO_RESULT_SHOULD_WAIT) {
      return false;
    }

    mojo::Handle raw_pipe;
    {
      base::AutoLock lock(lock_);
      if (!pipe_.is_valid()) {
        return false;
      }
      raw_pipe = pipe_.get();
    }

    bool satisfied = false;
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    mojo::SimpleWatcher watcher(FROM_HERE,
                                mojo::SimpleWatcher::ArmingPolicy::MANUAL);
    MojoResult watch_rv = watcher.Watch(
        raw_pipe, MOJO_HANDLE_SIGNAL_READABLE,
        MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
        base::BindLambdaForTesting(
            [&](MojoResult result, const mojo::HandleSignalsState&) {
              if (result != MOJO_RESULT_OK) {
                watcher.Cancel();
                run_loop.Quit();
                return;
              }
              MojoResult rv = try_read();
              if (rv == MOJO_RESULT_OK) {
                satisfied = true;
                watcher.Cancel();
                run_loop.Quit();
              } else if (rv == MOJO_RESULT_SHOULD_WAIT) {
                watcher.ArmOrNotify();
              } else {
                watcher.Cancel();
                run_loop.Quit();
              }
            }));
    if (watch_rv != MOJO_RESULT_OK) {
      return false;
    }
    watcher.ArmOrNotify();

    base::OneShotTimer timer;
    timer.Start(FROM_HERE, TestTimeouts::action_timeout(),
                base::BindLambdaForTesting([&] {
                  watcher.Cancel();
                  run_loop.Quit();
                }));
    run_loop.Run();
    return satisfied;
  }
  template <typename Proxy, typename Fn>
  static mojo::Message CaptureMessage(Fn&& fn) {
    struct Capture : mojo::MessageReceiverWithResponder {
      bool Accept(mojo::Message* m) override {
        m->SerializeIfNecessary();
        msg = std::move(*m);
        return true;
      }
      bool AcceptWithResponder(
          mojo::Message* m,
          std::unique_ptr<mojo::MessageReceiver>) override {
        return Accept(m);
      }
      mojo::Message msg;
    } capture;
    Proxy proxy(&capture);
    fn(proxy);
    EXPECT_FALSE(capture.msg.IsNull());
    return std::move(capture.msg);
  }

  void WriteMessageLocked(mojo::Message message)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    if (!pipe_.is_valid()) {
      ADD_FAILURE() << "WriteMessage called on closed RawPeerPipe";
      return;
    }
    EXPECT_EQ(MOJO_RESULT_OK,
              mojo::WriteMessageNew(pipe_.get(), message.TakeMojoMessage(),
                                    MOJO_WRITE_MESSAGE_FLAG_NONE));
  }

  void WriteRequest(mojo::Message msg,
                    mojo::InterfaceId id,
                    uint64_t request_id,
                    uint32_t extra_flags) {
    msg.set_interface_id(id);
    msg.set_request_id(request_id);
    msg.header()->flags |= extra_flags;
    WriteMessage(std::move(msg));
  }

  void SerializeAndWrite(mojo::Message msg,
                         mojo::InterfaceId target_id,
                         mojo::InterfaceId carried_id) {
    base::AutoLock lock(lock_);
    id_controller_->set_next_id(carried_id);
    msg.SerializeHandles(id_controller_.get());
    msg.set_interface_id(target_id);
    WriteMessageLocked(std::move(msg));
  }

  base::Lock lock_;
  mojo::ScopedMessagePipeHandle pipe_ GUARDED_BY(lock_);
  scoped_refptr<IdAssigningGroupController> id_controller_ GUARDED_BY(lock_);
};

class ProxyReceiver {
 public:
  explicit ProxyReceiver(mojo::ScopedInterfaceEndpointHandle handle)
      : driver_(base::SequencedTaskRunner::GetCurrentDefault()),
        receiver_(&driver_,
                  mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>(
                      std::move(handle))) {}

  RecordingDriver& driver() { return driver_; }
  mojo::AssociatedReceiver<mojom::SimpleTestDriver>& receiver() {
    return receiver_;
  }

 private:
  RecordingDriver driver_;
  mojo::AssociatedReceiver<mojom::SimpleTestDriver> receiver_;
};

// Binds a RecordingDriver on a remote sequence (IO or worker thread) and
// guarantees sequence-affine teardown even on early ASSERT_* failure.
class RemoteSequenceReceiver {
 public:
  RemoteSequenceReceiver(scoped_refptr<base::SequencedTaskRunner> runner,
                         mojo::ScopedInterfaceEndpointHandle handle,
                         bool allow_off_sequence = false,
                         base::OnceClosure on_disconnect = base::NullCallback())
      : runner_(std::move(runner)), driver_(runner_) {
    base::WaitableEvent bound;
    runner_->PostTask(
        FROM_HERE, base::BindLambdaForTesting([this, h = std::move(handle),
                                               allow_off_sequence,
                                               cb = std::move(on_disconnect),
                                               &bound]() mutable {
          std::optional<ScopedAllowOffSequenceChannelAssociatedBindings> allow;
          if (allow_off_sequence) {
            allow.emplace();
          }
          receiver_.emplace(
              &driver_,
              mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>(
                  std::move(h)));
          if (cb) {
            receiver_->set_disconnect_handler(std::move(cb));
          }
          bound.Signal();
        }));
    // Must not return before `bound` signals, or the task would touch dangling
    // `&bound` and `this`.
    CHECK(TimedWait(bound));
  }

  RemoteSequenceReceiver(const RemoteSequenceReceiver&) = delete;
  RemoteSequenceReceiver& operator=(const RemoteSequenceReceiver&) = delete;

  ~RemoteSequenceReceiver() {
    base::WaitableEvent done;
    PostResetAsync(done);
    // Must not destroy `driver_` / `receiver_` before the remote sequence
    // finishes resetting `receiver_`.
    CHECK(TimedWait(done));
  }

  RecordingDriver& driver() { return driver_; }

  void PostResetAsync(base::WaitableEvent& done) {
    runner_->PostTask(FROM_HERE, base::BindLambdaForTesting([this, &done] {
                        receiver_.reset();
                        done.Signal();
                      }));
  }

 private:
  scoped_refptr<base::SequencedTaskRunner> runner_;
  RecordingDriver driver_;
  std::optional<mojo::AssociatedReceiver<mojom::SimpleTestDriver>> receiver_;
};

struct EmptyListener : Listener {};

class CallbackListener : public Listener {
 public:
  using Callback =
      base::RepeatingCallback<void(const std::string&,
                                   mojo::ScopedInterfaceEndpointHandle)>;
  explicit CallbackListener(Callback cb) : on_request_(std::move(cb)) {}
  void OnAssociatedInterfaceRequest(
      const std::string& name,
      mojo::ScopedInterfaceEndpointHandle handle) override {
    on_request_.Run(name, std::move(handle));
  }

 private:
  Callback on_request_;
};

class ChannelAssociatedTestBase : public testing::Test {
 protected:
  struct RefCountedEvent : base::RefCountedThreadSafe<RefCountedEvent> {
    base::WaitableEvent event;

   private:
    friend class base::RefCountedThreadSafe<RefCountedEvent>;
    ~RefCountedEvent() = default;
  };

  ChannelAssociatedTestBase()
      : error_handler_(base::BindLambdaForTesting(
            [this](const std::string& error) { bad_messages_.Record(error); })),
        io_thread_(base::TestIOThread::kManualStart) {}

  void InitChannel(scoped_refptr<base::SingleThreadTaskRunner> proxy_runner) {
    proxy_runner_ = std::move(proxy_runner);
    io_thread_.Start();

    mojo::MessagePipe pipe;
    peer_ =
        std::make_unique<RawPeerPipe>(std::move(pipe.handle1), proxy_runner_);
    server_proxy_ = std::make_unique<ChannelProxy>(
        &listener_, io_thread_.task_runner(), proxy_runner_);

    server_proxy_->AddGenericAssociatedInterfaceForIOThread(
        std::string(kTestEndpointInterface),
        base::BindLambdaForTesting(
            [this](mojo::ScopedInterfaceEndpointHandle handle) {
              base::AutoLock lock(handles_lock_);
              received_handles_.push_back(std::move(handle));
            }));
    server_proxy_->AddGenericAssociatedInterfaceForIOThread(
        std::string(kIOBarrierInterface),
        base::BindLambdaForTesting(
            [this](mojo::ScopedInterfaceEndpointHandle handle) {
              const mojo::InterfaceId id = handle.id();
              handle.reset();
              scoped_refptr<RefCountedEvent> barrier;
              {
                base::AutoLock lock(barriers_lock_);
                if (auto iter = pending_barriers_.find(id);
                    iter != pending_barriers_.end()) {
                  barrier = std::move(iter->second);
                  pending_barriers_.erase(iter);
                }
              }
              if (barrier) {
                barrier->event.Signal();
              }
            }));

    server_proxy_->Init(std::move(pipe.handle0), Channel::MODE_SERVER, true);
    ASSERT_TRUE(SyncPeerToIOThread());
  }

  void ShutDownChannel() {
    {
      base::AutoLock lock(handles_lock_);
      received_handles_.clear();
    }
    if (peer_) {
      peer_->Close();
    }
    server_proxy_.reset();
    io_thread_.Stop();
    peer_.reset();
    if (proxy_runner_) {
      FlushProxyThread();
      proxy_runner_.reset();
    }
    EXPECT_THAT(bad_messages_.DrainAll(), IsEmpty());
  }

  // Executes a FIFO fence on the proxy thread so all tasks already posted by
  // the IO thread before this call have completed.
  void FlushProxyThread() {
    base::RunLoop run_loop;
    proxy_runner_->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Writes a FIFO barrier on `peer_` and waits until the IO thread processes
  // it, guaranteeing preceding wire messages finished Accept() / PeerClosed.
  // Pre-sends PeerClosed before GetAssociatedInterface so resetting the handle
  // in the IO-thread barrier callback immediately removes the Endpoint.
  bool SyncPeerToIOThread() {
    auto barrier = base::MakeRefCounted<RefCountedEvent>();
    const mojo::InterfaceId barrier_id = next_barrier_id_.fetch_add(1);
    {
      base::AutoLock lock(barriers_lock_);
      pending_barriers_.emplace(barrier_id, barrier);
    }
    peer_->SendPeerClosed(barrier_id);
    peer_->SendGetAssociatedInterface(kIOBarrierInterface, barrier_id);
    const bool ok = TimedWait(barrier->event);
    if (!ok) {
      base::AutoLock lock(barriers_lock_);
      pending_barriers_.erase(barrier_id);
      ADD_FAILURE() << "Timed out syncing peer to IO thread";
    }
    return ok;
  }

  mojo::ScopedInterfaceEndpointHandle TakeNextHandle() {
    base::AutoLock lock(handles_lock_);
    if (received_handles_.empty()) {
      ADD_FAILURE() << "Expected a queued associated endpoint handle";
      return {};
    }
    auto handle = std::move(received_handles_.front());
    received_handles_.pop_front();
    EXPECT_TRUE(handle.is_valid());
    return handle;
  }

  mojo::ScopedInterfaceEndpointHandle OpenEndpoint(mojo::InterfaceId id) {
    peer_->SendGetAssociatedInterface(kTestEndpointInterface, id);
    EXPECT_TRUE(SyncPeerToIOThread());
    return TakeNextHandle();
  }

  // Constructed before `io_thread_` starts and destroyed after `io_thread_`
  // stops so Mojo's process-global error handler never races IO-thread errors.
  BadMessageQueue bad_messages_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_;
  base::TestIOThread io_thread_;
  scoped_refptr<base::SingleThreadTaskRunner> proxy_runner_;
  EmptyListener listener_;
  base::Lock handles_lock_;
  base::circular_deque<mojo::ScopedInterfaceEndpointHandle> received_handles_
      GUARDED_BY(handles_lock_);
  base::Lock barriers_lock_;
  absl::flat_hash_map<mojo::InterfaceId, scoped_refptr<RefCountedEvent>>
      pending_barriers_ GUARDED_BY(barriers_lock_);
  std::atomic<mojo::InterfaceId> next_barrier_id_{0x40000000};
  std::unique_ptr<ChannelProxy> server_proxy_;
  std::unique_ptr<RawPeerPipe> peer_;
};

class ChannelAssociatedRoutingTest : public ChannelAssociatedTestBase {
 protected:
  void SetUp() override {
    InitChannel(task_environment_.GetMainThreadTaskRunner());
  }

  void TearDown() override { ShutDownChannel(); }

  // Reads one outgoing associated request on a background thread and runs
  // `on_request`, closing `peer_` on timeout so sync waits never hang.
  std::unique_ptr<base::Thread> StartOneShotResponder(
      base::OnceCallback<void(mojo::Message)> on_request) {
    auto responder = std::make_unique<base::Thread>("SyncResponder");
    if (!responder->Start()) {
      ADD_FAILURE() << "Failed to start SyncResponder thread";
      return nullptr;
    }
    responder->task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [this, cb = std::move(on_request)]() mutable {
                         mojo::Message req;
                         if (!peer_->ReadNextAssociatedMessageBlocking(&req)) {
                           ADD_FAILURE() << "Timed out waiting for request";
                           peer_->Close();
                           return;
                         }
                         std::move(cb).Run(std::move(req));
                       }));
    return responder;
  }

  std::unique_ptr<base::Thread> StartTerminateResponder(
      base::WaitableEvent* wait_before_reply = nullptr) {
    return StartOneShotResponder(base::BindLambdaForTesting(
        [this, wait_before_reply](mojo::Message req) {
          if (wait_before_reply && !TimedWait(*wait_before_reply)) {
            ADD_FAILURE() << "Timed out waiting for pre-reply signal";
            peer_->Close();
            return;
          }
          peer_->SendTerminateReply(req.interface_id(), req.request_id());
        }));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
};

// Speculative pre-bind messages queued to `proxy_task_runner_` must drop once
// the endpoint binds on the IO thread, both with PeerClosed and under
// concurrent IO-thread teardown with no PeerClosed.
TEST_F(ChannelAssociatedRoutingTest, PreBindMessagesDroppedForIOBoundEndpoint) {
  constexpr mojo::InterfaceId kId1 = 2;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kId1);
  peer_->SendExpectValue(kId1, 101);
  peer_->SendGetExpectedValue(kId1, /*request_id=*/1);
  peer_->SendPeerClosed(kId1);
  ASSERT_TRUE(SyncPeerToIOThread());

  base::WaitableEvent io_disconnected1;
  {
    RemoteSequenceReceiver receiver1(
        io_thread_.task_runner(), TakeNextHandle(),
        /*allow_off_sequence=*/false,
        base::BindLambdaForTesting([&] { io_disconnected1.Signal(); }));
    FlushProxyThread();
    ASSERT_TRUE(TimedWait(io_disconnected1));
    EXPECT_THAT(receiver1.driver().values(), IsEmpty());
    EXPECT_EQ(receiver1.driver().sync_call_count(), 0);
  }

  constexpr mojo::InterfaceId kId2 = 3;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kId2);
  peer_->SendExpectValue(kId2, 201);
  peer_->SendGetExpectedValue(kId2, /*request_id=*/2);
  ASSERT_TRUE(SyncPeerToIOThread());

  base::WaitableEvent io_destroyed2;
  RemoteSequenceReceiver receiver2(io_thread_.task_runner(), TakeNextHandle());
  peer_->SendExpectValue(kId2, 202);
  ASSERT_TRUE(SyncPeerToIOThread());
  EXPECT_THAT(receiver2.driver().values(), ElementsAre(202));

  receiver2.PostResetAsync(io_destroyed2);
  FlushProxyThread();
  ASSERT_TRUE(TimedWait(io_destroyed2));
  EXPECT_THAT(receiver2.driver().values(), ElementsAre(202));
  EXPECT_EQ(receiver2.driver().sync_call_count(), 0);
}

// Pre-bind messages targeting an endpoint later bound off-sequence must drop on
// `proxy_task_runner_` without stranding queued sync messages or racing
// concurrent worker teardown with no PeerClosed, while post-bind messages
// dispatch on the worker sequence.
TEST_F(ChannelAssociatedRoutingTest,
       PreBindMessagesDroppedForOffSequenceBoundEndpoint) {
  base::Thread worker("OffSequenceWorker");
  ASSERT_TRUE(worker.Start());

  // 1. Pre-bind async and sync messages drop on `proxy_task_runner_` while the
  // worker binding is live, and popping the dropped pre-bind sync message
  // allows subsequent post-bind sync calls on `worker` to succeed.
  constexpr mojo::InterfaceId kId1 = 2;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kId1);
  peer_->SendExpectValue(kId1, 10);
  peer_->SendGetExpectedValue(kId1, /*request_id=*/1);
  ASSERT_TRUE(SyncPeerToIOThread());

  base::WaitableEvent post_bind_async_done;
  base::WaitableEvent post_bind_sync_done;
  {
    RemoteSequenceReceiver receiver1(worker.task_runner(), TakeNextHandle(),
                                     /*allow_off_sequence=*/true);
    receiver1.driver().set_on_expect_value(
        base::BindLambdaForTesting([&](int32_t v) {
          if (v == 20) {
            post_bind_async_done.Signal();
          }
        }));
    receiver1.driver().set_on_sync_call(
        base::BindLambdaForTesting([&] { post_bind_sync_done.Signal(); }));

    FlushProxyThread();
    EXPECT_THAT(receiver1.driver().values(), IsEmpty());
    EXPECT_EQ(receiver1.driver().sync_call_count(), 0);

    peer_->SendExpectValue(kId1, 20);
    peer_->SendGetExpectedValue(kId1, /*request_id=*/2);
    ASSERT_TRUE(TimedWait(post_bind_async_done));
    ASSERT_TRUE(TimedWait(post_bind_sync_done));
    EXPECT_THAT(receiver1.driver().values(), ElementsAre(20));
    EXPECT_EQ(receiver1.driver().sync_call_count(), 1);
  }

  // 2. Pre-bind messages also drop safely under concurrent worker teardown with
  // no PeerClosed.
  constexpr mojo::InterfaceId kId2 = 3;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kId2);
  peer_->SendExpectValue(kId2, 30);
  peer_->SendGetExpectedValue(kId2, /*request_id=*/3);
  ASSERT_TRUE(SyncPeerToIOThread());

  base::WaitableEvent worker_destroyed;
  RemoteSequenceReceiver receiver2(worker.task_runner(), TakeNextHandle(),
                                   /*allow_off_sequence=*/true);
  receiver2.PostResetAsync(worker_destroyed);
  FlushProxyThread();
  ASSERT_TRUE(TimedWait(worker_destroyed));
  EXPECT_THAT(receiver2.driver().values(), IsEmpty());
  EXPECT_EQ(receiver2.driver().sync_call_count(), 0);
}

// Forged kFlagIsSync on a non-[Sync] method (RequestQuit) must be rejected on
// bound ingress (`Accept()`) and pre-bind dispatch (`AcceptSyncMessage()`).
TEST_F(ChannelAssociatedRoutingTest, ForgedSyncFlagOnNonSyncMethodRejected) {
  // 1. Bound receiver: rejected at Accept().
  constexpr mojo::InterfaceId kBoundId = 2;
  ProxyReceiver bound_receiver(OpenEndpoint(kBoundId));
  peer_->SendRequestQuit(kBoundId, 1, mojo::Message::kFlagIsSync);
  EXPECT_THAT(bad_messages_.TakeNext(),
              HasSubstr("VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS"));
  FlushProxyThread();

  // 2. Pre-bind: enqueued while unbound, rejected in AcceptSyncMessage().
  constexpr mojo::InterfaceId kPreBindId = 3;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kPreBindId);
  peer_->SendRequestQuit(kPreBindId, 2, mojo::Message::kFlagIsSync);
  ASSERT_TRUE(SyncPeerToIOThread());
  EXPECT_TRUE(bad_messages_.IsEmpty());

  ProxyReceiver prebind_receiver(TakeNextHandle());
  FlushProxyThread();
  EXPECT_THAT(bad_messages_.TakeNext(),
              HasSubstr("VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS"));
}

// Forged kFlagIsSync queued before bind must also be rejected inside
// `OnSyncMessageEventReady()` when woken during `SyncWatch()`.
TEST_F(ChannelAssociatedRoutingTest, ForgedSyncFlagRejectedDuringSyncWatch) {
  mojo::AssociatedRemote<mojom::Terminator> caller_remote;
  server_proxy_->GetRemoteAssociatedInterface(&caller_remote);

  constexpr mojo::InterfaceId kSyncWatchId = 2;
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kSyncWatchId);
  peer_->SendRequestQuit(kSyncWatchId, 1, mojo::Message::kFlagIsSync);
  ASSERT_TRUE(SyncPeerToIOThread());
  EXPECT_TRUE(bad_messages_.IsEmpty());

  // Gate the Terminate reply on `bad_messages_` observing the rejection
  // synchronously inside SyncWatch(), then reset `sync_watch_receiver` before
  // flushing so AcceptSyncMessage() cannot mask a miss.
  ProxyReceiver sync_watch_receiver(TakeNextHandle());
  base::WaitableEvent sync_watch_error_seen;
  {
    BadMessageQueue::ScopedObserver observer(
        bad_messages_, base::BindLambdaForTesting([&](std::string_view) {
          sync_watch_error_seen.Signal();
        }));
    auto responder = StartTerminateResponder(&sync_watch_error_seen);
    ASSERT_TRUE(responder);
    mojo::ScopedAllowSyncCallForTesting allow_sync;
    ASSERT_TRUE(caller_remote->Terminate());
    responder->Stop();
  }
  sync_watch_receiver.receiver().reset();
  EXPECT_THAT(bad_messages_.TakeNext(),
              HasSubstr("VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS"));
  FlushProxyThread();
}

// Reusing a closed InterfaceId must not allow stale queued async, sync, or
// error tasks from the old generation to deliver to or disconnect the new one.
TEST_F(ChannelAssociatedRoutingTest, InterfaceIdReusePreventsStaleTaskABA) {
  constexpr mojo::InterfaceId kId = 2;
  ProxyReceiver receiver1(OpenEndpoint(kId));
  peer_->SendExpectValue(kId, 111);
  peer_->SendGetExpectedValue(kId, 1);
  peer_->SendPeerClosed(kId);
  ASSERT_TRUE(SyncPeerToIOThread());

  receiver1.receiver().reset();
  bool receiver2_disconnected = false;
  ProxyReceiver receiver2(OpenEndpoint(kId));
  receiver2.receiver().set_disconnect_handler(
      base::BindLambdaForTesting([&] { receiver2_disconnected = true; }));

  FlushProxyThread();
  EXPECT_FALSE(receiver2_disconnected);
  EXPECT_THAT(receiver2.driver().values(), IsEmpty());
  EXPECT_EQ(receiver2.driver().sync_call_count(), 0);

  peer_->SendExpectValue(kId, 222);
  ASSERT_TRUE(SyncPeerToIOThread());
  FlushProxyThread();
  EXPECT_THAT(receiver1.driver().values(), IsEmpty());
  EXPECT_THAT(receiver2.driver().values(), ElementsAre(222));
  EXPECT_FALSE(receiver2_disconnected);
}

// Unbinding and rebinding the same endpoint (preserving its EndpointToken
// generation) onto a worker sequence must drop stale queued async, sync, and
// PeerClosed tasks on proxy_task_runner_ via GetClientForCurrentSequence().
TEST_F(ChannelAssociatedRoutingTest,
       SameGenerationCrossSequenceRebindDropsStaleTasks) {
  base::Thread worker("SameGenRebindWorker");
  ASSERT_TRUE(worker.Start());

  constexpr mojo::InterfaceId kId = 2;
  ProxyReceiver receiver1(OpenEndpoint(kId));
  peer_->SendExpectValue(kId, 111);
  peer_->SendGetExpectedValue(kId, 1);
  peer_->SendPeerClosed(kId);
  ASSERT_TRUE(SyncPeerToIOThread());

  // Unbind on proxy_task_runner_ and rebind the same endpoint handle (same
  // generation) on `worker`. `AttachEndpointClient()` sees `peer_closed()` and
  // schedules an async disconnect notification on `worker`, while the earlier
  // async, sync, and PeerClosed tasks remain queued on `proxy_task_runner_`.
  mojo::ScopedInterfaceEndpointHandle same_gen_handle =
      receiver1.receiver().Unbind().PassHandle();
  base::WaitableEvent worker_disconnected;
  RemoteSequenceReceiver worker_receiver(
      worker.task_runner(), std::move(same_gen_handle),
      /*allow_off_sequence=*/true, base::BindLambdaForTesting([&] {
        EXPECT_TRUE(worker.task_runner()->RunsTasksInCurrentSequence());
        worker_disconnected.Signal();
      }));

  FlushProxyThread();
  ASSERT_TRUE(TimedWait(worker_disconnected));
  EXPECT_THAT(receiver1.driver().values(), IsEmpty());
  EXPECT_EQ(receiver1.driver().sync_call_count(), 0);
  EXPECT_THAT(worker_receiver.driver().values(), IsEmpty());
  EXPECT_EQ(worker_receiver.driver().sync_call_count(), 0);
}

// Primary/invalid IDs, wrong-namespace handle IDs, and duplicate remote handle
// creation must report bad messages.
TEST_F(ChannelAssociatedRoutingTest, ProtocolViolationsReportBadMessage) {
  peer_->SendExpectValue(mojo::kPrimaryInterfaceId, 2);
  EXPECT_THAT(bad_messages_.TakeNext(), HasSubstr("Invalid interface ID"));

  peer_->SendPeerClosed(mojo::kInvalidInterfaceId);
  EXPECT_THAT(
      bad_messages_.TakeNext(),
      HasSubstr("Invalid interface ID in PeerAssociatedEndpointClosed"));

  peer_->SendPeerClosed(mojo::kPrimaryInterfaceId);
  EXPECT_THAT(
      bad_messages_.TakeNext(),
      HasSubstr("Invalid interface ID in PeerAssociatedEndpointClosed"));

  peer_->SendGetAssociatedInterface(kTestEndpointInterface,
                                    99 | mojo::kInterfaceIdNamespaceMask);
  EXPECT_THAT(bad_messages_.TakeNext(),
              HasSubstr("Failed to deserialize associated endpoint handles"));

  constexpr mojo::InterfaceId kLiveId = 2;
  mojo::ScopedInterfaceEndpointHandle live_handle = OpenEndpoint(kLiveId);
  mojo::AssociatedGroupController* controller = live_handle.group_controller();
  ASSERT_NE(controller, nullptr);
  // Wire-level smuggling of `kPrimaryInterfaceId` is already rejected by
  // `MessageHeaderValidator`, so test `CreateLocalEndpointHandle()` directly.
  EXPECT_FALSE(controller->CreateLocalEndpointHandle(mojo::kPrimaryInterfaceId)
                   .is_valid());
  EXPECT_FALSE(controller->CreateLocalEndpointHandle(mojo::kInvalidInterfaceId)
                   .is_valid());

  ProxyReceiver receiver(std::move(live_handle));
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kLiveId);
  EXPECT_THAT(bad_messages_.TakeNext(),
              HasSubstr("Failed to deserialize associated endpoint handles"));
}

// NotifyLocalEndpointOfPeerClosure() called from a non-IO sequence must post to
// the IO thread, disconnect live endpoints, ignore invalid/primary IDs, and not
// record unknown remote IDs in `pre_closed_remote_endpoints_`.
TEST_F(ChannelAssociatedRoutingTest,
       NotifyLocalEndpointOfPeerClosureFromNonIOThread) {
  constexpr mojo::InterfaceId kLiveId = 2;
  constexpr mojo::InterfaceId kUnknownRemoteId = 3;

  mojo::ScopedInterfaceEndpointHandle live_handle = OpenEndpoint(kLiveId);
  mojo::AssociatedGroupController* controller = live_handle.group_controller();
  ASSERT_NE(controller, nullptr);

  base::RunLoop disconnected;
  ProxyReceiver live_receiver(std::move(live_handle));
  live_receiver.receiver().set_disconnect_handler(disconnected.QuitClosure());

  // Invalid/primary IDs and unknown remote IDs are clean no-ops and must not
  // pollute `pre_closed_remote_endpoints_`.
  controller->NotifyLocalEndpointOfPeerClosure(mojo::kInvalidInterfaceId);
  controller->NotifyLocalEndpointOfPeerClosure(mojo::kPrimaryInterfaceId);
  controller->NotifyLocalEndpointOfPeerClosure(kUnknownRemoteId);

  // Live endpoint disconnects cleanly via cross-thread post to IO.
  controller->NotifyLocalEndpointOfPeerClosure(kLiveId);
  disconnected.Run();

  // Opening `kUnknownRemoteId` afterwards must succeed without disconnecting,
  // proving local peer-closure did not insert a remote tombstone.
  bool unknown_disconnected = false;
  ProxyReceiver unknown_receiver(OpenEndpoint(kUnknownRemoteId));
  unknown_receiver.receiver().set_disconnect_handler(
      base::BindLambdaForTesting([&] { unknown_disconnected = true; }));
  peer_->SendExpectValue(kUnknownRemoteId, 42);
  ASSERT_TRUE(SyncPeerToIOThread());
  FlushProxyThread();
  EXPECT_FALSE(unknown_disconnected);
  EXPECT_THAT(unknown_receiver.driver().values(), ElementsAre(42));
}

// Dropping async and sync messages carrying serialized associated endpoint
// handles (at ingress for a locally closed endpoint, or on deferred dispatch
// for a pre-bind IO-bound endpoint) must not deadlock and must close each
// carried handle (sending PeerAssociatedEndpointClosed back to the peer).
TEST_F(ChannelAssociatedRoutingTest,
       DroppedMessagesWithCarriedHandlesCleanUpWithoutDeadlock) {
  constexpr mojo::InterfaceId kClosedId = 2;
  constexpr mojo::InterfaceId kCarriedClosedAsync = 3;
  constexpr mojo::InterfaceId kCarriedClosedSync = 4;
  constexpr mojo::InterfaceId kPreBindIoId = 5;
  constexpr mojo::InterfaceId kCarriedPreBindAsync = 6;
  constexpr mojo::InterfaceId kCarriedPreBindSync = 7;

  // 1. Locally closed endpoint: dropped at Accept() ingress.
  OpenEndpoint(kClosedId).reset();
  peer_->SendIndirectGetPingReceiver(kClosedId, kCarriedClosedAsync);
  peer_->SendClientBindSync(kClosedId, /*request_id=*/1, kCarriedClosedSync);

  // 2. Pre-bind IO-bound endpoint: async and sync messages carrying associated
  // handles are queued to `proxy_task_runner_` and dropped in
  // `AcceptOnEndpointThread()` and `AcceptSyncMessage()` after IO bind.
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kPreBindIoId);
  peer_->SendIndirectGetPingReceiver(kPreBindIoId, kCarriedPreBindAsync);
  peer_->SendClientBindSync(kPreBindIoId, /*request_id=*/2,
                            kCarriedPreBindSync);
  ASSERT_TRUE(SyncPeerToIOThread());

  RemoteSequenceReceiver io_receiver(io_thread_.task_runner(),
                                     TakeNextHandle());
  FlushProxyThread();
  EXPECT_THAT(io_receiver.driver().values(), IsEmpty());
  EXPECT_EQ(io_receiver.driver().sync_call_count(), 0);

  // All four carried handles must be closed and reported back to the peer.
  EXPECT_TRUE(
      peer_->WaitForPeerClosedIds({kCarriedClosedAsync, kCarriedClosedSync,
                                   kCarriedPreBindAsync, kCarriedPreBindSync}));
}

// Messages targeting locally closed endpoints and unknown local-namespace
// PeerClosed notifications must drop silently without reporting bad messages.
TEST_F(ChannelAssociatedRoutingTest,
       ClosedAndUnknownEndpointsDropMessagesSilently) {
  constexpr mojo::InterfaceId kLiveId = 2;
  ProxyReceiver receiver(OpenEndpoint(kLiveId));

  // Sync and async messages targeting a locally closed endpoint drop at
  // ingress.
  constexpr mojo::InterfaceId kClosedId = 3;
  OpenEndpoint(kClosedId).reset();
  peer_->SendGetExpectedValue(kClosedId, 1);
  peer_->SendExpectValue(kClosedId, 123);

  // Unknown local-namespace PeerClosed is silently ignored.
  peer_->SendPeerClosed(99 | mojo::kInterfaceIdNamespaceMask);
  peer_->SendExpectValue(kLiveId, 55);
  ASSERT_TRUE(SyncPeerToIOThread());
  FlushProxyThread();
  EXPECT_THAT(receiver.driver().values(), ElementsAre(55));
}

// Early remote PeerAssociatedEndpointClosed messages must preserve peer-closure
// and first-close-wins DisconnectReason across duplicates.
TEST_F(ChannelAssociatedRoutingTest,
       PreClosedRemoteEndpointPreservesFirstDisconnectReason) {
  constexpr mojo::InterfaceId kEarlyId = 2;
  peer_->SendPeerClosed(kEarlyId, mojo::DisconnectReason(42, "early-close"));
  peer_->SendPeerClosed(kEarlyId, mojo::DisconnectReason(99, "ignored-1"));
  peer_->SendGetAssociatedInterface(kTestEndpointInterface, kEarlyId);
  peer_->SendPeerClosed(kEarlyId, mojo::DisconnectReason(123, "ignored-2"));
  peer_->SendExpectValue(kEarlyId, 777);
  ASSERT_TRUE(SyncPeerToIOThread());

  base::test::TestFuture<uint32_t, const std::string&> reason;
  ProxyReceiver receiver(TakeNextHandle());
  receiver.receiver().set_disconnect_with_reason_handler(reason.GetCallback());
  ASSERT_TRUE(reason.Wait());
  EXPECT_EQ(reason.Get<0>(), 42u);
  EXPECT_EQ(reason.Get<1>(), "early-close");
  FlushProxyThread();
  EXPECT_THAT(receiver.driver().values(), IsEmpty());

  // An early close without a custom reason also disconnects cleanly once the
  // handle is created, with the default reason (0, "").
  constexpr mojo::InterfaceId kNoReasonId = 3;
  peer_->SendPeerClosed(kNoReasonId, std::nullopt);
  peer_->SendPeerClosed(kNoReasonId, mojo::DisconnectReason(7, "ignored"));
  ASSERT_TRUE(SyncPeerToIOThread());

  base::test::TestFuture<uint32_t, const std::string&> no_reason;
  ProxyReceiver no_reason_receiver(OpenEndpoint(kNoReasonId));
  no_reason_receiver.receiver().set_disconnect_with_reason_handler(
      no_reason.GetCallback());
  ASSERT_TRUE(no_reason.Wait());
  EXPECT_EQ(no_reason.Get<0>(), 0u);
  EXPECT_EQ(no_reason.Get<1>(), "");
}

// Resetting an AssociatedRemote with a custom DisconnectReason before sending
// its PendingAssociatedReceiver over a real ChannelProxy delivers that reason.
TEST(ChannelAssociatedRealPeerTest,
     PreClosedAssociatedHandleDeliversDisconnectReason) {
  base::test::SingleThreadTaskEnvironment task_environment;
  BadMessageQueue bad_messages;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      base::BindLambdaForTesting(
          [&](const std::string& error) { bad_messages.Record(error); }));
  base::TestIOThread io_thread(base::TestIOThread::kAutoStart);

  struct VendorImpl : mojom::AssociatedInterfaceVendor {
    void GetTestInterface(
        mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver> r) override {
      driver_receiver.Bind(std::move(r));
      driver_receiver.set_disconnect_with_reason_handler(reason.GetCallback());
    }
    base::test::TestFuture<uint32_t, const std::string&> reason;
    mojo::AssociatedReceiver<mojom::AssociatedInterfaceVendor> vendor_receiver{
        this};
    RecordingDriver driver;
    mojo::AssociatedReceiver<mojom::SimpleTestDriver> driver_receiver{&driver};
  } vendor;

  CallbackListener server_listener(base::BindLambdaForTesting(
      [&](const std::string& name, mojo::ScopedInterfaceEndpointHandle handle) {
        if (name == mojom::AssociatedInterfaceVendor::Name_) {
          vendor.vendor_receiver.Bind(
              mojo::PendingAssociatedReceiver<mojom::AssociatedInterfaceVendor>(
                  std::move(handle)));
        }
      }));
  EmptyListener client_listener;
  auto main_runner = task_environment.GetMainThreadTaskRunner();
  mojo::MessagePipe pipe;
  auto server = ChannelProxy::Create(std::move(pipe.handle0),
                                     Channel::MODE_SERVER, &server_listener,
                                     io_thread.task_runner(), main_runner);
  auto client = ChannelProxy::Create(std::move(pipe.handle1),
                                     Channel::MODE_CLIENT, &client_listener,
                                     io_thread.task_runner(), main_runner);

  mojo::AssociatedRemote<mojom::AssociatedInterfaceVendor> vendor_remote;
  base::ScopedClosureRunner cleanup(base::BindLambdaForTesting([&] {
    vendor_remote.reset();
    vendor.driver_receiver.reset();
    vendor.vendor_receiver.reset();
    client.reset();
    server.reset();
    io_thread.Stop();
    EXPECT_THAT(bad_messages.DrainAll(), IsEmpty());
  }));

  client->GetRemoteAssociatedInterface(&vendor_remote);
  mojo::AssociatedRemote<mojom::SimpleTestDriver> doomed_remote;
  auto pending_receiver = doomed_remote.BindNewEndpointAndPassReceiver();
  doomed_remote.ResetWithReason(77, "closed-before-send");
  vendor_remote->GetTestInterface(std::move(pending_receiver));

  ASSERT_TRUE(vendor.reason.Wait());
  EXPECT_EQ(vendor.reason.Get<0>(), 77u);
  EXPECT_EQ(vendor.reason.Get<1>(), "closed-before-send");
}

// Fire-and-forget messages sent before PeerClosed must deliver before
// disconnect.
TEST_F(ChannelAssociatedRoutingTest, FireAndForgetBeforeResetDeliversMessage) {
  constexpr mojo::InterfaceId kId = 2;
  std::vector<std::string> events;
  base::test::TestFuture<void> disconnected;
  ProxyReceiver receiver(OpenEndpoint(kId));
  receiver.driver().set_on_expect_value(
      base::BindLambdaForTesting([&](int32_t v) {
        events.push_back(base::StrCat({"value:", base::NumberToString(v)}));
      }));
  receiver.receiver().set_disconnect_handler(base::BindLambdaForTesting([&] {
    events.push_back("disconnected");
    disconnected.SetValue();
  }));

  peer_->SendExpectValue(kId, 123);
  peer_->SendPeerClosed(kId);
  ASSERT_TRUE(SyncPeerToIOThread());

  ASSERT_TRUE(disconnected.Wait());
  EXPECT_THAT(events, ElementsAre("value:123", "disconnected"));
}

// A sync reply immediately followed by PeerClosed must still deliver to a
// waiting SyncWatch caller before disconnect fires.
TEST_F(ChannelAssociatedRoutingTest, SyncReplyBeforePeerCloseDeliversReply) {
  constexpr mojo::InterfaceId kId = 2;
  base::test::TestFuture<void> disconnected;
  mojo::AssociatedRemote<mojom::Terminator> remote(
      mojo::PendingAssociatedRemote<mojom::Terminator>(OpenEndpoint(kId), 0));
  remote.set_disconnect_handler(disconnected.GetCallback());

  // Pre-queue the sync reply and PeerClosed before calling Terminate() so
  // SyncWatch() deterministically observes peer_closed_ == true with a queued
  // sync message.
  peer_->SendTerminateReply(kId, /*request_id=*/1);
  peer_->SendPeerClosed(kId);
  ASSERT_TRUE(SyncPeerToIOThread());

  {
    mojo::ScopedAllowSyncCallForTesting allow_sync;
    EXPECT_TRUE(remote->Terminate());
  }

  mojo::Message req;
  ASSERT_TRUE(peer_->ReadNextAssociatedMessageBlocking(&req));
  EXPECT_EQ(req.interface_id(), kId);
  EXPECT_EQ(req.request_id(), 1u);
  EXPECT_TRUE(disconnected.Wait());
}

// Fixture modeling Blink per-frame virtual TaskQueues (crbug.com/1209188) on
// `proxy_task_runner_`'s OS thread, with one frozen queue alongside the default
// queue.
class ChannelAssociatedFrozenQueueTest : public ChannelAssociatedTestBase {
 protected:
  ChannelAssociatedFrozenQueueTest()
      : scoped_timeout_(FROM_HERE, TestTimeouts::action_timeout()) {}

  void SetUp() override {
    seq_mgr_ =
        base::sequence_manager::CreateSequenceManagerOnCurrentThreadWithPump(
            base::MessagePump::Create(base::MessagePumpType::DEFAULT));
    auto spec = base::sequence_manager::TaskQueue::Spec(
        base::sequence_manager::QueueName::TEST_TQ);
    default_queue_ = seq_mgr_->CreateTaskQueue(spec);
    frozen_queue_ = seq_mgr_->CreateTaskQueue(spec);
    seq_mgr_->SetDefaultTaskQueue(default_queue_.get());

    frozen_voter_ = frozen_queue_->CreateQueueEnabledVoter();
    frozen_voter_->SetVoteToEnable(false);
    ASSERT_FALSE(frozen_queue_->IsQueueEnabled());
    ASSERT_TRUE(frozen_queue_->task_runner()->RunsTasksInCurrentSequence());

    InitChannel(default_queue_->task_runner());
  }

  void TearDown() override {
    ShutDownChannel();
    frozen_voter_.reset();
    frozen_queue_.reset();
    default_queue_.reset();
    seq_mgr_.reset();
  }

  base::test::ScopedRunLoopTimeout scoped_timeout_;
  std::unique_ptr<base::sequence_manager::SequenceManager> seq_mgr_;
  base::sequence_manager::TaskQueue::Handle default_queue_;
  base::sequence_manager::TaskQueue::Handle frozen_queue_;
  std::unique_ptr<base::sequence_manager::TaskQueue::QueueEnabledVoter>
      frozen_voter_;
};

// Messages targeting an endpoint bound to a frozen virtual TaskQueue on
// `proxy_task_runner_`'s OS thread must still route through
// `proxy_task_runner_` and preserve strict cross-interface FIFO.
TEST_F(ChannelAssociatedFrozenQueueTest, FrozenVirtualTaskQueuePreservesFifo) {
  std::vector<int32_t> observed_order;
  base::RunLoop all_delivered;
  auto record_value = base::BindLambdaForTesting([&](int32_t value) {
    observed_order.push_back(value);
    if (observed_order.size() == 4) {
      all_delivered.Quit();
    }
  });

  RecordingDriver frame_driver(default_queue_->task_runner());
  RecordingDriver default_driver(default_queue_->task_runner());
  frame_driver.set_on_expect_value(record_value);
  default_driver.set_on_expect_value(record_value);

  mojo::AssociatedReceiver<mojom::SimpleTestDriver> frame_receiver(
      &frame_driver,
      mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>(OpenEndpoint(2)),
      frozen_queue_->task_runner());
  mojo::AssociatedReceiver<mojom::SimpleTestDriver> default_receiver(
      &default_driver,
      mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>(OpenEndpoint(3)),
      default_queue_->task_runner());

  peer_->SendExpectValue(2, 1);
  peer_->SendExpectValue(3, 2);
  peer_->SendExpectValue(2, 3);
  peer_->SendExpectValue(3, 4);
  all_delivered.Run();

  EXPECT_FALSE(frozen_queue_->IsQueueEnabled());
  EXPECT_THAT(observed_order, ElementsAre(1, 2, 3, 4));
}

// Detaching an off-sequence binding must clear `use_custom_task_runner_` so
// rebinding onto a frozen virtual TaskQueue routes through
// `proxy_task_runner_`.
TEST_F(ChannelAssociatedFrozenQueueTest,
       OffSequenceDetachResetsCustomTaskRunner) {
  base::Thread worker("OffSequenceRebindWorker");
  ASSERT_TRUE(worker.Start());

  constexpr mojo::InterfaceId kId = 2;
  base::test::TestFuture<
      mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>>
      unbound_future;
  worker.task_runner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindLambdaForTesting(
          [handle = OpenEndpoint(kId),
           worker_runner = worker.task_runner()]() mutable {
            RecordingDriver temp_driver(worker_runner);
            ScopedAllowOffSequenceChannelAssociatedBindings allow_off_sequence;
            mojo::AssociatedReceiver<mojom::SimpleTestDriver> temp_receiver(
                &temp_driver,
                mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver>(
                    std::move(handle)));
            return temp_receiver.Unbind();
          }),
      unbound_future.GetCallback());
  mojo::PendingAssociatedReceiver<mojom::SimpleTestDriver> unbound_from_worker =
      unbound_future.Take();

  base::RunLoop rebound_delivered;
  RecordingDriver frame_driver(default_queue_->task_runner());
  frame_driver.set_on_expect_value(
      base::BindLambdaForTesting([&](int32_t) { rebound_delivered.Quit(); }));
  mojo::AssociatedReceiver<mojom::SimpleTestDriver> frame_receiver(
      &frame_driver, std::move(unbound_from_worker),
      frozen_queue_->task_runner());

  peer_->SendExpectValue(kId, 99);
  rebound_delivered.Run();
  EXPECT_FALSE(frozen_queue_->IsQueueEnabled());
  EXPECT_THAT(frame_driver.values(), ElementsAre(99));
}

}  // namespace
}  // namespace IPC
