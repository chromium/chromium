// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ipc/ipc_mojo_bootstrap.h"

#include <inttypes.h>
#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/circular_deque.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/rand_util.h"
#include "base/sequence_checker.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/common/task_annotator.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/trace_event/memory_allocator_dump.h"
#include "base/trace_event/memory_dump_manager.h"
#include "base/trace_event/memory_dump_provider.h"
#include "base/trace_event/typed_macros.h"
#include "ipc/ipc_channel.h"
#include "ipc/urgent_message_observer.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/bindings/associated_group.h"
#include "mojo/public/cpp/bindings/associated_group_controller.h"
#include "mojo/public/cpp/bindings/connector.h"
#include "mojo/public/cpp/bindings/interface_endpoint_client.h"
#include "mojo/public/cpp/bindings/interface_endpoint_controller.h"
#include "mojo/public/cpp/bindings/interface_id.h"
#include "mojo/public/cpp/bindings/lib/validation_errors.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/message_header_validator.h"
#include "mojo/public/cpp/bindings/pipe_control_message_handler.h"
#include "mojo/public/cpp/bindings/pipe_control_message_handler_delegate.h"
#include "mojo/public/cpp/bindings/pipe_control_message_proxy.h"
#include "mojo/public/cpp/bindings/sequence_local_sync_event_watcher.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace IPC {

class ChannelAssociatedGroupController;

namespace {

constinit thread_local bool off_sequence_binding_allowed = false;

BASE_FEATURE(kMojoChannelAssociatedSendUsesRunOrPostTask,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr double kMetricSubsamplingProbability = 0.001;

// Used to track some internal Channel state in pursuit of message leaks.
//
// TODO(crbug.com/40563310): Remove this.
class ControllerMemoryDumpProvider
    : public base::trace_event::MemoryDumpProvider {
 public:
  ControllerMemoryDumpProvider() {
    base::trace_event::MemoryDumpManager::GetInstance()->RegisterDumpProvider(
        this, "IPCChannel", nullptr);
  }

  ControllerMemoryDumpProvider(const ControllerMemoryDumpProvider&) = delete;
  ControllerMemoryDumpProvider& operator=(const ControllerMemoryDumpProvider&) =
      delete;

  ~ControllerMemoryDumpProvider() override {
    base::trace_event::MemoryDumpManager::GetInstance()->UnregisterDumpProvider(
        this);
  }

  void AddController(ChannelAssociatedGroupController* controller) {
    base::AutoLock lock(lock_);
    controllers_.insert(controller);
  }

  void RemoveController(ChannelAssociatedGroupController* controller) {
    base::AutoLock lock(lock_);
    controllers_.erase(controller);
  }

  // base::trace_event::MemoryDumpProvider:
  bool OnMemoryDump(const base::trace_event::MemoryDumpArgs& args,
                    base::trace_event::ProcessMemoryDump* pmd) override;

 private:
  base::Lock lock_;
  std::set<raw_ptr<ChannelAssociatedGroupController>> controllers_;
};

ControllerMemoryDumpProvider& GetMemoryDumpProvider() {
  static base::NoDestructor<ControllerMemoryDumpProvider> provider;
  return *provider;
}

// Messages are grouped by this info when recording memory metrics.
struct MessageMemoryDumpInfo {
  MessageMemoryDumpInfo(const mojo::Message& message)
      : id(message.name()), profiler_tag(message.heap_profiler_tag()) {}
  MessageMemoryDumpInfo() = default;

  bool operator==(const MessageMemoryDumpInfo& other) const {
    return other.id == id && other.profiler_tag == profiler_tag;
  }

  uint32_t id = 0;
  const char* profiler_tag = nullptr;
};

struct MessageMemoryDumpInfoHash {
  size_t operator()(const MessageMemoryDumpInfo& info) const {
    return base::HashInts(
        info.id, info.profiler_tag ? base::FastHash(info.profiler_tag) : 0);
  }
};

class ScopedUrgentMessageNotification {
 public:
  explicit ScopedUrgentMessageNotification(
      UrgentMessageObserver* observer = nullptr)
      : observer_(observer) {
    if (observer_) {
      observer_->OnUrgentMessageReceived();
    }
  }

  ~ScopedUrgentMessageNotification() {
    if (observer_) {
      observer_->OnUrgentMessageProcessed();
    }
  }

  ScopedUrgentMessageNotification(ScopedUrgentMessageNotification&& other)
      : observer_(std::exchange(other.observer_, nullptr)) {}

  ScopedUrgentMessageNotification& operator=(
      ScopedUrgentMessageNotification&& other) {
    observer_ = std::exchange(other.observer_, nullptr);
    return *this;
  }

 private:
  raw_ptr<UrgentMessageObserver> observer_;
};

bool IsInvalidSyncMessage(const mojo::Message& message,
                          mojo::InterfaceEndpointClient* client) {
  if (!message.has_flag(mojo::Message::kFlagIsSync) ||
      message.has_flag(mojo::Message::kFlagIsResponse)) {
    return false;
  }
  if (!client) {
    return false;
  }
  return !std::ranges::contains(client->sync_method_ordinals(), message.name());
}

void ReportInvalidSyncMessage(mojo::Message* message,
                              const char* interface_name) {
  mojo::internal::ReportValidationErrorForMessage(
      message, mojo::internal::VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS,
      interface_name, message->name(), /*is_response=*/false);
}

}  // namespace

// AssociatedGroupController for legacy IPC::Channel pipes.
//
// Threading:
// - Pipe I/O runs on the IO thread (`task_runner_`).
// - Most endpoints bind on `proxy_task_runner_`, or virtual TaskQueues sharing
//   its OS thread (e.g. in Blink; see crbug.com/1209188).
// - Endpoints may also bind on the IO thread.
// - `ScopedAllowOffSequenceChannelAssociatedBindings` allows binding an
//   endpoint on another sequence altogether, provided the caller guarantees it
//   is bound before any incoming messages can arrive for it.
//
// Interface IDs:
// - ID 0 (`kPrimaryInterfaceId`) is unused.
// - ID 1 and ID (1 | kInterfaceIdNamespaceMask) are reserved for the bootstrap
//   `mojom::Channel` endpoints.
// - Locally allocated IDs start at 2; if `set_interface_id_namespace_bit_` is
//   true, locally allocated IDs also have the `kInterfaceIdNamespaceMask` bit
//   set.
class ChannelAssociatedGroupController
    : public mojo::AssociatedGroupController,
      public mojo::MessageReceiver,
      public mojo::PipeControlMessageHandlerDelegate {
 public:
  ChannelAssociatedGroupController(
      bool set_interface_id_namespace_bit,
      const scoped_refptr<base::SingleThreadTaskRunner>& ipc_task_runner,
      const scoped_refptr<base::SingleThreadTaskRunner>& proxy_task_runner)
      : AssociatedGroupController(ipc_task_runner),
        task_runner_(ipc_task_runner),
        proxy_task_runner_(proxy_task_runner),
        set_interface_id_namespace_bit_(set_interface_id_namespace_bit),
        dispatcher_(this),
        control_message_handler_(this),
        control_message_proxy_thunk_(this),
        control_message_proxy_(&control_message_proxy_thunk_) {
    control_message_handler_.SetDescription(
        "IPC::mojom::Bootstrap [primary] PipeControlMessageHandler");
    dispatcher_.SetValidator(&mojo::MessageHeaderValidator::Accept);

    GetMemoryDumpProvider().AddController(this);

    DETACH_FROM_SEQUENCE(sequence_checker_);
  }

  ChannelAssociatedGroupController(const ChannelAssociatedGroupController&) =
      delete;
  ChannelAssociatedGroupController& operator=(
      const ChannelAssociatedGroupController&) = delete;

  size_t GetQueuedMessageCount() {
    base::AutoLock lock(outgoing_messages_lock_);
    return outgoing_messages_.size();
  }

  void GetTopQueuedMessageMemoryDumpInfo(MessageMemoryDumpInfo* info,
                                         size_t* count) {
    std::unordered_map<MessageMemoryDumpInfo, size_t, MessageMemoryDumpInfoHash>
        counts;
    std::pair<MessageMemoryDumpInfo, size_t> top_message_info_and_count = {
        MessageMemoryDumpInfo(), 0};
    base::AutoLock lock(outgoing_messages_lock_);
    for (const auto& message : outgoing_messages_) {
      auto it_and_inserted = counts.emplace(MessageMemoryDumpInfo(message), 0);
      it_and_inserted.first->second++;
      if (it_and_inserted.first->second > top_message_info_and_count.second)
        top_message_info_and_count = *it_and_inserted.first;
    }
    *info = top_message_info_and_count.first;
    *count = top_message_info_and_count.second;
  }

  void Pause() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(was_bound_or_message_sent_);
    CHECK(!paused_);
    paused_ = true;
  }

  void Unpause() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(was_bound_or_message_sent_);
    CHECK(paused_);
    paused_ = false;
  }

  void FlushOutgoingMessages() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(was_bound_or_message_sent_);

    std::vector<mojo::Message> outgoing_messages;
    {
      base::AutoLock lock(outgoing_messages_lock_);
      std::swap(outgoing_messages, outgoing_messages_);
    }

    for (auto& message : outgoing_messages)
      SendMessage(&message);
  }

  void Bind(mojo::ScopedMessagePipeHandle handle,
            mojo::PendingAssociatedRemote<mojom::Channel>* sender,
            mojo::PendingAssociatedReceiver<mojom::Channel>* receiver) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    connector_ = std::make_unique<mojo::Connector>(
        std::move(handle), mojo::Connector::SINGLE_THREADED_SEND,
        "IPC Channel");
    connector_->set_incoming_receiver(&dispatcher_);
    connector_->set_connection_error_handler(
        base::BindOnce(&ChannelAssociatedGroupController::OnPipeError,
                       base::Unretained(this)));
    connector_->set_enforce_errors_from_incoming_receiver(false);

    // Don't let the Connector do any sort of queuing on our behalf. Individual
    // messages bound for the IPC::ChannelProxy thread (i.e. that vast majority
    // of messages received by this Connector) are already individually
    // scheduled for dispatch by ChannelProxy, so Connector's normal mode of
    // operation would only introduce a redundant scheduling step for most
    // messages.
    connector_->set_force_immediate_dispatch(true);

    mojo::InterfaceId sender_id, receiver_id;
    if (set_interface_id_namespace_bit_) {
      sender_id = 1 | mojo::kInterfaceIdNamespaceMask;
      receiver_id = 1;
    } else {
      sender_id = 1;
      receiver_id = 1 | mojo::kInterfaceIdNamespaceMask;
    }

    {
      base::AutoLock locker(lock_);
      CHECK(TryInsertEndpoint(sender_id));
      CHECK(TryInsertEndpoint(receiver_id));
    }

    mojo::ScopedInterfaceEndpointHandle sender_handle =
        CreateScopedInterfaceEndpointHandle(sender_id);
    mojo::ScopedInterfaceEndpointHandle receiver_handle =
        CreateScopedInterfaceEndpointHandle(receiver_id);

    *sender = mojo::PendingAssociatedRemote<mojom::Channel>(
        std::move(sender_handle), 0);
    *receiver = mojo::PendingAssociatedReceiver<mojom::Channel>(
        std::move(receiver_handle));

    if (!was_bound_or_message_sent_) {
      was_bound_or_message_sent_ = true;
      DETACH_FROM_SEQUENCE(sequence_checker_);
    }
  }

  void StartReceiving() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(was_bound_or_message_sent_);
    connector_->StartReceiving(task_runner_);
  }

  void ShutDown() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    shut_down_ = true;
    urgent_message_observer_ = nullptr;
    if (connector_)
      connector_->CloseMessagePipe();
    OnPipeError();
    connector_.reset();

    base::AutoLock lock(outgoing_messages_lock_);
    outgoing_messages_.clear();
  }

  // mojo::AssociatedGroupController:
  mojo::InterfaceId AssociateInterface(
      mojo::ScopedInterfaceEndpointHandle handle_to_send) override {
    if (!handle_to_send.pending_association())
      return mojo::kInvalidInterfaceId;

    uint32_t id = 0;
    {
      base::AutoLock locker(lock_);
      do {
        if (next_interface_id_ >= mojo::kInterfaceIdNamespaceMask)
          next_interface_id_ = 2;
        id = next_interface_id_++;
        if (set_interface_id_namespace_bit_)
          id |= mojo::kInterfaceIdNamespaceMask;
      } while (!TryInsertEndpoint(id));
    }

    if (!NotifyAssociation(&handle_to_send, id)) {
      // The peer handle of `handle_to_send`, which is supposed to join this
      // associated group, has been closed.
      {
        base::AutoLock locker(lock_);
        Endpoint* endpoint = FindEndpointById(id);
        if (endpoint) {
          MarkClosedAndMaybeRemove(endpoint);
        }
      }

      control_message_proxy_.NotifyPeerEndpointClosed(
          id, handle_to_send.disconnect_reason());
    }
    return id;
  }

  mojo::ScopedInterfaceEndpointHandle CreateLocalEndpointHandle(
      mojo::InterfaceId id) override {
    if (!IsRemoteInterfaceId(id)) {
      return mojo::ScopedInterfaceEndpointHandle();
    }

    base::AutoLock locker(lock_);
    Endpoint* endpoint = TryInsertEndpoint(id);
    if (!endpoint) {
      return mojo::ScopedInterfaceEndpointHandle();
    }
    if (auto iter = pre_closed_remote_endpoints_.find(id);
        iter != pre_closed_remote_endpoints_.end()) {
      if (iter->second) {
        endpoint->set_disconnect_reason(iter->second);
      }
      endpoint->set_peer_closed();
      pre_closed_remote_endpoints_.erase(iter);
    }
    return CreateScopedInterfaceEndpointHandle(id);
  }

  void CloseEndpointHandle(
      mojo::InterfaceId id,
      const std::optional<mojo::DisconnectReason>& reason) override {
    if (!mojo::IsValidInterfaceId(id))
      return;
    {
      base::AutoLock locker(lock_);
      DCHECK(endpoints_.contains(id));
      Endpoint* endpoint = endpoints_[id].get();
      DCHECK(!endpoint->has_client());
      DCHECK(!endpoint->closed());
      MarkClosedAndMaybeRemove(endpoint);
    }

    if (!mojo::IsPrimaryInterfaceId(id) || reason)
      control_message_proxy_.NotifyPeerEndpointClosed(id, reason);
  }

  void NotifyLocalEndpointOfPeerClosure(mojo::InterfaceId id) override {
    if (!mojo::IsValidInterfaceId(id) || mojo::IsPrimaryInterfaceId(id)) {
      return;
    }
    if (!task_runner_->RunsTasksInCurrentSequence()) {
      task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&ChannelAssociatedGroupController::
                                        NotifyLocalEndpointOfPeerClosure,
                                    base::WrapRefCounted(this), id));
      return;
    }
    HandlePeerAssociatedEndpointClosed(id, std::nullopt,
                                       PeerClosureSource::kLocal);
  }

  mojo::InterfaceEndpointController* AttachEndpointClient(
      const mojo::ScopedInterfaceEndpointHandle& handle,
      mojo::InterfaceEndpointClient* client,
      scoped_refptr<base::SequencedTaskRunner> runner) override {
    const mojo::InterfaceId id = handle.id();

    DCHECK(mojo::IsValidInterfaceId(id));
    DCHECK(client);

    base::AutoLock locker(lock_);
    DCHECK(endpoints_.contains(id));

    scoped_refptr<Endpoint> endpoint = endpoints_[id];
    endpoint->AttachClient(client, std::move(runner));

    if (endpoint->peer_closed()) {
      NotifyEndpointOfError(endpoint.get(), /*force_async=*/true);
    }

    return endpoint.get();
  }

  void DetachEndpointClient(
      const mojo::ScopedInterfaceEndpointHandle& handle) override {
    const mojo::InterfaceId id = handle.id();

    DCHECK(mojo::IsValidInterfaceId(id));

    base::AutoLock locker(lock_);
    DCHECK(endpoints_.contains(id));

    Endpoint* endpoint = endpoints_[id].get();
    endpoint->DetachClient();
  }

  void RaiseError() override {
    // We ignore errors on channel endpoints, leaving the pipe open. There are
    // good reasons for this:
    //
    //   * We should never close a channel endpoint in either process as long as
    //     the child process is still alive. The child's endpoint should only be
    //     closed implicitly by process death, and the browser's endpoint should
    //     only be closed after the child process is confirmed to be dead. Crash
    //     reporting logic in Chrome relies on this behavior in order to do the
    //     right thing.
    //
    //   * There are two interesting conditions under which RaiseError() can be
    //     implicitly reached: an incoming message fails validation, or the
    //     local endpoint drops a response callback without calling it.
    //
    //   * In the validation case, we also report the message as bad, and this
    //     will imminently trigger the common bad-IPC path in the browser,
    //     causing the browser to kill the offending renderer.
    //
    //   * In the dropped response callback case, the net result of ignoring the
    //     issue is generally innocuous. While indicative of programmer error,
    //     it's not a severe failure and is already covered by separate DCHECKs.
    //
    // See https://crbug.com/861607 for additional discussion.
  }

  void SetUrgentMessageObserver(UrgentMessageObserver* observer) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(!was_bound_or_message_sent_);
    urgent_message_observer_ = observer;
    DETACH_FROM_SEQUENCE(sequence_checker_);
  }

 private:
  // Pairs an InterfaceId with a controller-wide monotonic generation so
  // deferred tasks can disambiguate lookups if an ID is reused.
  struct EndpointToken {
    mojo::InterfaceId id = mojo::kInvalidInterfaceId;
    uint64_t generation = 0;
  };

  enum class PeerClosureSource {
    kRemote,
    kLocal,
  };

  class Endpoint;
  class ControlMessageProxyThunk;
  friend class Endpoint;
  friend class ControlMessageProxyThunk;

  // MessageWrapper objects are always destroyed under the controller's lock. On
  // destruction, if the message it wrappers contains
  // ScopedInterfaceEndpointHandles (which cannot be destructed under the
  // controller's lock), the wrapper unlocks to clean them up.
  class MessageWrapper {
   public:
    MessageWrapper() = default;

    MessageWrapper(ChannelAssociatedGroupController* controller,
                   mojo::Message message)
        : controller_(controller), value_(std::move(message)) {}

    MessageWrapper(MessageWrapper&& other)
        : controller_(other.controller_), value_(std::move(other.value_)) {}

    MessageWrapper(const MessageWrapper&) = delete;
    MessageWrapper& operator=(const MessageWrapper&) = delete;

    ~MessageWrapper() {
      if (value_.associated_endpoint_handles()->empty())
        return;

      controller_->lock_.AssertAcquired();
      {
        base::AutoUnlock unlocker(controller_->lock_);
        value_.mutable_associated_endpoint_handles()->clear();
      }
    }

    MessageWrapper& operator=(MessageWrapper&& other) {
      controller_ = other.controller_;
      value_ = std::move(other.value_);
      return *this;
    }

    bool HasRequestId(uint64_t request_id) {
      return !value_.IsNull() && value_.version() >= 1 &&
             value_.header_v1()->request_id == request_id;
    }

    mojo::Message& value() { return value_; }

   private:
    raw_ptr<ChannelAssociatedGroupController> controller_ = nullptr;
    mojo::Message value_;
  };

  // Tracks the lifecycle and dispatch state of one associated interface
  // endpoint. Accessed from the IO thread (`controller_->task_runner_`),
  // `controller_->proxy_task_runner_`, optional off-sequence task runners, and
  // arbitrary threads associating or closing handles.
  //
  // `controller_->lock_` guards mutable state (with `task_runner_` and
  // `sync_watcher_` also readable without the lock on the client's bound
  // sequence). `client_` is only exposed via `GetClientForCurrentSequence()`.
  class Endpoint : public base::RefCountedThreadSafe<Endpoint>,
                   public mojo::InterfaceEndpointController {
   public:
    Endpoint(ChannelAssociatedGroupController* controller,
             mojo::InterfaceId id,
             uint64_t generation)
        : controller_(controller), generation_(generation), id_(id) {}

    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;

    mojo::InterfaceId id() const { return id_; }
    uint64_t generation() const { return generation_; }
    EndpointToken token() const { return {id_, generation_}; }

    bool closed() const {
      controller_->lock_.AssertAcquired();
      return closed_;
    }

    void set_closed() {
      controller_->lock_.AssertAcquired();
      closed_ = true;
    }

    bool peer_closed() const {
      controller_->lock_.AssertAcquired();
      return peer_closed_;
    }

    void set_peer_closed() {
      controller_->lock_.AssertAcquired();
      peer_closed_ = true;
    }

    std::optional<mojo::DisconnectReason> disconnect_reason() const {
      controller_->lock_.AssertAcquired();
      if (!disconnect_reason_) {
        return std::nullopt;
      }
      return *disconnect_reason_;
    }

    void set_disconnect_reason(
        const std::optional<mojo::DisconnectReason>& disconnect_reason) {
      controller_->lock_.AssertAcquired();
      disconnect_reason_ =
          disconnect_reason
              ? std::make_unique<mojo::DisconnectReason>(*disconnect_reason)
              : nullptr;
    }

    bool has_client() const {
      controller_->lock_.AssertAcquired();
      return client_ != nullptr;
    }

    const char* client_interface_name() const {
      controller_->lock_.AssertAcquired();
      return client_ ? client_->interface_name() : "unknown interface";
    }

    scoped_refptr<base::SequencedTaskRunner> client_task_runner() const {
      controller_->lock_.AssertAcquired();
      DCHECK(client_ && task_runner_);
      return task_runner_;
    }

    bool IsInvalidSyncMessage(const mojo::Message& message) const {
      controller_->lock_.AssertAcquired();
      return IPC::IsInvalidSyncMessage(message, client_.get());
    }

    mojo::InterfaceEndpointClient* GetClientForCurrentSequence() const {
      controller_->lock_.AssertAcquired();
      if (!client_ || !task_runner_->RunsTasksInCurrentSequence()) {
        return nullptr;
      }
      return client_.get();
    }

    scoped_refptr<base::SequencedTaskRunner> GetDispatchTaskRunner() const {
      controller_->lock_.AssertAcquired();
      if (client_ && use_custom_task_runner_) {
        return task_runner_;
      }
      return controller_->proxy_task_runner_;
    }

    void AttachClient(mojo::InterfaceEndpointClient* client,
                      scoped_refptr<base::SequencedTaskRunner> runner) {
      controller_->lock_.AssertAcquired();
      DCHECK(!client_);
      DCHECK(!closed_);
      DCHECK(client);
      DCHECK(runner);

      task_runner_ = std::move(runner);
      client_ = client;
      use_custom_task_runner_ = off_sequence_binding_allowed;
    }

    void DetachClient() {
      controller_->lock_.AssertAcquired();
      DCHECK(client_);
      DCHECK(!closed_);

      task_runner_ = nullptr;
      client_ = nullptr;
      use_custom_task_runner_ = false;
      sync_watcher_.reset();
    }

    std::optional<uint32_t> EnqueueSyncMessage(MessageWrapper message) {
      controller_->lock_.AssertAcquired();
      if (exclusive_wait_ && exclusive_wait_->TryFulfillingWith(message)) {
        exclusive_wait_ = nullptr;
        return std::nullopt;
      }

      uint32_t id = GenerateSyncMessageId();
      sync_messages_.emplace_back(id, std::move(message));
      SignalSyncMessageEvent();
      return id;
    }

    void SignalSyncMessageEvent() {
      controller_->lock_.AssertAcquired();

      if (sync_watcher_)
        sync_watcher_->SignalEvent();
    }

    MessageWrapper PopSyncMessage(uint32_t id) {
      controller_->lock_.AssertAcquired();
      if (sync_messages_.empty() || sync_messages_.front().first != id) {
        return MessageWrapper();
      }
      MessageWrapper message = std::move(sync_messages_.front().second);
      sync_messages_.pop_front();
      return message;
    }

    // mojo::InterfaceEndpointController:
    bool SendMessage(mojo::Message* message) override {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      message->set_interface_id(id_);
      return controller_->SendMessage(message);
    }

    void AllowWokenUpBySyncWatchOnSameThread() override {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());

      EnsureSyncWatcherExists();
      sync_watcher_->AllowWokenUpBySyncWatchOnSameSequence();
    }

    bool SyncWatch(const bool& should_stop) override {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());

      // It's not legal to make sync calls from the primary endpoint's thread,
      // and in fact they must only happen from the proxy task runner.
      DCHECK(!controller_->task_runner_->BelongsToCurrentThread());
      DCHECK(controller_->proxy_task_runner_->BelongsToCurrentThread());

      EnsureSyncWatcherExists();
      {
        base::AutoLock locker(controller_->lock_);
        if (peer_closed_) {
          SignalSyncMessageEvent();
        }
      }
      return sync_watcher_->SyncWatch(&should_stop);
    }

    MessageWrapper WaitForIncomingSyncReply(uint64_t request_id) {
      std::optional<ExclusiveSyncWait> wait;
      {
        base::AutoLock lock(controller_->lock_);
        for (auto& [id, message] : sync_messages_) {
          if (message.HasRequestId(request_id)) {
            return std::move(message);
          }
        }

        DCHECK(!exclusive_wait_);
        wait.emplace(request_id);
        exclusive_wait_ = &wait.value();
      }

      wait->event.Wait();
      return std::move(wait->message);
    }

    bool SyncWatchExclusive(uint64_t request_id) override {
      MessageWrapper message = WaitForIncomingSyncReply(request_id);
      if (message.value().IsNull()) {
        return false;
      }

      mojo::InterfaceEndpointClient* client = nullptr;
      {
        base::AutoLock locker(controller_->lock_);
        client = GetClientForCurrentSequence();
      }
      if (!client) {
        return false;
      }

      if (!client->HandleIncomingMessage(&message.value())) {
        base::AutoLock locker(controller_->lock_);
        controller_->RaiseError();
        return false;
      }

      return true;
    }

    void RegisterExternalSyncWaiter(uint64_t request_id) override {}

   private:
    friend class base::RefCountedThreadSafe<Endpoint>;

    ~Endpoint() override {
      controller_->lock_.AssertAcquired();
      DCHECK(!client_);
      DCHECK(closed_);
      DCHECK(peer_closed_);
      DCHECK(!sync_watcher_);
      if (exclusive_wait_) {
        exclusive_wait_->event.Signal();
      }
    }

    void OnSyncMessageEventReady() {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());

      // SUBTLE: The order of these scoped_refptrs matters.
      // `controller_keepalive` MUST outlive `keepalive` because the Endpoint
      // holds raw pointer to the AssociatedGroupController.
      scoped_refptr<AssociatedGroupController> controller_keepalive(
          controller_.get());
      scoped_refptr<Endpoint> keepalive(this);
      base::AutoLock locker(controller_->lock_);
      bool more_to_process = false;
      if (!sync_messages_.empty()) {
        mojo::InterfaceEndpointClient* client = GetClientForCurrentSequence();
        if (!client) {
          return;
        }
        MessageWrapper message_wrapper =
            std::move(sync_messages_.front().second);
        sync_messages_.pop_front();

        const bool is_invalid_sync =
            IsInvalidSyncMessage(message_wrapper.value());
        const char* interface_name = client->interface_name();
        bool dispatch_succeeded = false;
        {
          base::AutoUnlock unlocker(controller_->lock_);
          if (is_invalid_sync) {
            ReportInvalidSyncMessage(&message_wrapper.value(), interface_name);
          } else {
            dispatch_succeeded =
                client->HandleIncomingMessage(&message_wrapper.value());
          }
        }

        if (!sync_messages_.empty())
          more_to_process = true;

        if (!is_invalid_sync && !dispatch_succeeded) {
          controller_->RaiseError();
        }
      }

      if (!more_to_process)
        sync_watcher_->ResetEvent();

      // If there are no queued sync messages and the peer has closed, there
      // there won't be incoming sync messages in the future. If any
      // SyncWatch() calls are on the stack for this endpoint, resetting the
      // watcher will allow them to exit as the stack undwinds.
      if (!more_to_process && peer_closed_)
        sync_watcher_.reset();
    }

    void EnsureSyncWatcherExists() {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      if (sync_watcher_)
        return;

      base::AutoLock locker(controller_->lock_);
      sync_watcher_ = std::make_unique<mojo::SequenceLocalSyncEventWatcher>(
          base::BindRepeating(&Endpoint::OnSyncMessageEventReady,
                              base::Unretained(this)));
      if (peer_closed_ || !sync_messages_.empty())
        SignalSyncMessageEvent();
    }

    uint32_t GenerateSyncMessageId()
        EXCLUSIVE_LOCKS_REQUIRED(controller_->lock_) {
      // Overflow is fine.
      uint32_t id = next_sync_message_id_++;
      DCHECK(sync_messages_.empty() || sync_messages_.front().first != id);
      return id;
    }

    // Tracks the state of a pending sync wait which excludes all other incoming
    // IPC on the waiting thread.
    struct ExclusiveSyncWait {
      explicit ExclusiveSyncWait(uint64_t request_id)
          : request_id(request_id) {}
      ~ExclusiveSyncWait() = default;

      bool TryFulfillingWith(MessageWrapper& wrapper) {
        if (!wrapper.HasRequestId(request_id)) {
          return false;
        }

        message = std::move(wrapper);
        event.Signal();
        return true;
      }

      uint64_t request_id;
      base::WaitableEvent event;
      MessageWrapper message;
    };

    uint32_t next_sync_message_id_ GUARDED_BY(controller_->lock_) = 0;
    const raw_ptr<ChannelAssociatedGroupController> controller_;
    const uint64_t generation_;
    const mojo::InterfaceId id_;

    bool closed_ GUARDED_BY(controller_->lock_) = false;
    bool peer_closed_ GUARDED_BY(controller_->lock_) = false;
    bool use_custom_task_runner_ GUARDED_BY(controller_->lock_) = false;
    // The browser process can hold 10k+ live Endpoints (see
    // crbug.com/576572140); `disconnect_reason_` is large and rarely set.
    std::unique_ptr<mojo::DisconnectReason> disconnect_reason_
        GUARDED_BY(controller_->lock_);
    raw_ptr<mojo::InterfaceEndpointClient> client_
        GUARDED_BY(controller_->lock_) = nullptr;
    scoped_refptr<base::SequencedTaskRunner> task_runner_;
    std::unique_ptr<mojo::SequenceLocalSyncEventWatcher> sync_watcher_;
    base::circular_deque<std::pair<uint32_t, MessageWrapper>> sync_messages_
        GUARDED_BY(controller_->lock_);
    raw_ptr<ExclusiveSyncWait> exclusive_wait_ GUARDED_BY(controller_->lock_) =
        nullptr;
  };

  class ControlMessageProxyThunk : public MessageReceiver {
   public:
    explicit ControlMessageProxyThunk(
        ChannelAssociatedGroupController* controller)
        : controller_(controller) {}

    ControlMessageProxyThunk(const ControlMessageProxyThunk&) = delete;
    ControlMessageProxyThunk& operator=(const ControlMessageProxyThunk&) =
        delete;

   private:
    // MessageReceiver:
    bool Accept(mojo::Message* message) override {
      return controller_->SendMessage(message);
    }

    raw_ptr<ChannelAssociatedGroupController> controller_;
  };

  ~ChannelAssociatedGroupController() override {
    DCHECK(!connector_);

    base::AutoLock locker(lock_);
    for (auto& [id, endpoint] : endpoints_) {
      DCHECK(!endpoint->has_client());
      // `AssociateInterface()` can race with a concurrent `State::Close()`
      // after `NotifyAssociation()` succeeds, leaving an unowned endpoint with
      // `closed() == false` at controller teardown. Ensure both flags are set
      // before `~Endpoint()` runs.
      endpoint->set_closed();
      MarkPeerClosed(endpoint.get());
    }
    endpoints_.clear();
    pre_closed_remote_endpoints_.clear();

    GetMemoryDumpProvider().RemoveController(this);
  }

  bool SendMessage(mojo::Message* message) {
    DCHECK(message->heap_profiler_tag());
    if (task_runner_->BelongsToCurrentThread()) {
      return SendMessageOnSequence(message);
    }

    base::TimeTicks post_time;
    if (base::ShouldRecordSubsampledMetric(kMetricSubsamplingProbability)) {
      post_time = base::TimeTicks::Now();
    }

    // PostTask (or RunOrPostTask) so that `message` is sent after messages from
    // tasks that are already queued (e.g. by `IPC::ChannelProxy::Send`).
    auto callback = base::BindOnce(
        &ChannelAssociatedGroupController::SendMessageOnSequenceViaTask, this,
        std::move(*message), post_time);
    if (base::FeatureList::IsEnabled(
            kMojoChannelAssociatedSendUsesRunOrPostTask)) {
      task_runner_->RunOrPostTask(base::subtle::RunOrPostTaskPassKey(),
                                  FROM_HERE, std::move(callback));
    } else {
      task_runner_->PostTask(FROM_HERE, std::move(callback));
    }

    return true;
  }

  bool SendMessageOnSequence(mojo::Message* message) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    was_bound_or_message_sent_ = true;

    if (!connector_ || paused_) {
      if (!shut_down_) {
        base::AutoLock lock(outgoing_messages_lock_);
        outgoing_messages_.emplace_back(std::move(*message));
      }
      return true;
    }

    MojoResult result = connector_->AcceptAndGetResult(message);
    if (result == MOJO_RESULT_OK) {
      return true;
    }

    CHECK(connector_->encountered_error());
    return false;
  }

  void SendMessageOnSequenceViaTask(mojo::Message message,
                                    base::TimeTicks post_time) {
    if (!post_time.is_null()) {
      base::UmaHistogramCustomMicrosecondsTimes(
          "Mojo.Channel.OffThreadSendQueueTime",
          base::TimeTicks::Now() - post_time, base::Microseconds(1),
          base::Seconds(1), 100);
    }
    if (!SendMessageOnSequence(&message)) {
      RaiseError();
    }
  }

  void OnPipeError() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    // We keep |this| alive here because it's possible for the notifications
    // below to release all other references.
    scoped_refptr<ChannelAssociatedGroupController> keepalive(this);

    base::AutoLock locker(lock_);
    encountered_error_ = true;
    pre_closed_remote_endpoints_.clear();

    // Defer destroying erased endpoints until iteration is done. Dropping the
    // last ref can run `~Endpoint()` -> `~MessageWrapper()`, which can
    // re-entrantly erase entries from `endpoints_`.
    std::vector<scoped_refptr<Endpoint>> endpoints_to_remove;
    std::vector<scoped_refptr<Endpoint>> endpoints_to_notify;
    for (auto iter = endpoints_.begin(); iter != endpoints_.end();) {
      Endpoint* endpoint = iter->second.get();

      if (endpoint->has_client()) {
        endpoints_to_notify.push_back(endpoint);
      }

      if (MarkPeerClosed(endpoint)) {
        endpoints_to_remove.push_back(std::move(iter->second));
        iter = endpoints_.erase(iter);
      } else {
        ++iter;
      }
    }

    for (auto& endpoint : endpoints_to_notify) {
      // Because a notification may in turn detach any endpoint, we have to
      // check each client again here.
      if (endpoint->has_client()) {
        NotifyEndpointOfError(endpoint.get(), /*force_async=*/false);
      }
    }
  }

  void NotifyEndpointOfError(Endpoint* endpoint, bool force_async)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    DCHECK(endpoint->has_client());
    if (mojo::InterfaceEndpointClient* client =
            force_async ? nullptr : endpoint->GetClientForCurrentSequence()) {
      std::optional<mojo::DisconnectReason> reason(
          endpoint->disconnect_reason());

      base::AutoUnlock unlocker(lock_);
      client->NotifyError(reason);
    } else {
      scoped_refptr<base::SequencedTaskRunner> task_runner =
          endpoint->client_task_runner();
      EndpointToken token = endpoint->token();

      base::AutoUnlock unlocker(lock_);
      task_runner->PostTask(
          FROM_HERE, base::BindOnce(&ChannelAssociatedGroupController::
                                        NotifyEndpointOfErrorOnEndpointThread,
                                    this, token));
    }
  }

  void NotifyEndpointOfErrorOnEndpointThread(EndpointToken token) {
    base::AutoLock locker(lock_);
    Endpoint* endpoint = FindEndpointByToken(token);
    if (!endpoint || !endpoint->peer_closed()) {
      return;
    }
    if (!endpoint->GetClientForCurrentSequence()) {
      return;
    }

    NotifyEndpointOfError(endpoint, /*force_async=*/false);
  }

  // Marks `endpoint` as closed and returns true if and only if its peer was
  // also already closed.
  bool MarkClosed(Endpoint* endpoint) EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    endpoint->set_closed();
    return endpoint->peer_closed();
  }

  // Marks `endpoint` as having a closed peer and returns true if and only if
  // `endpoint` itself was also already closed.
  bool MarkPeerClosed(Endpoint* endpoint) EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    endpoint->set_peer_closed();
    endpoint->SignalSyncMessageEvent();
    return endpoint->closed();
  }

  void MarkClosedAndMaybeRemove(Endpoint* endpoint)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    if (MarkClosed(endpoint)) {
      endpoints_.erase(endpoint->id());
    }
  }

  bool IsRemoteInterfaceId(mojo::InterfaceId id) const {
    return mojo::IsValidInterfaceId(id) && !mojo::IsPrimaryInterfaceId(id) &&
           mojo::HasInterfaceIdNamespaceBitSet(id) !=
               set_interface_id_namespace_bit_;
  }

  void RecordPreClosedRemoteEndpoint(
      mojo::InterfaceId id,
      const std::optional<mojo::DisconnectReason>& reason)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    DCHECK(IsRemoteInterfaceId(id));
    // No need to track anything if the pipe has already encountered an error,
    // i.e. is disconnected.
    if (encountered_error_) {
      return;
    }
    // Ignore duplicate IDs, e.g. from a buggy peer, keeping the first
    // DisconnectReason.
    pre_closed_remote_endpoints_.try_emplace(id, reason);
  }

  Endpoint* TryInsertEndpoint(mojo::InterfaceId id)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    auto [iter, inserted] = endpoints_.try_emplace(id);
    if (!inserted) {
      return nullptr;
    }
    auto endpoint =
        base::MakeRefCounted<Endpoint>(this, id, next_endpoint_generation_++);
    if (encountered_error_) {
      endpoint->set_peer_closed();
    }
    iter->second = std::move(endpoint);
    return iter->second.get();
  }

  // Looks up an endpoint by raw InterfaceId (e.g., when handling an incoming
  // message from the pipe). Callers resuming work for a previously resolved
  // Endpoint must use FindEndpointByToken() so InterfaceId reuse cannot match
  // a newer Endpoint.
  Endpoint* FindEndpointById(mojo::InterfaceId id)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    auto iter = endpoints_.find(id);
    return iter != endpoints_.end() ? iter->second.get() : nullptr;
  }

  // Looks up the exact Endpoint instance identified by `token`, returning
  // nullptr if it has been removed (even if its InterfaceId was reused).
  Endpoint* FindEndpointByToken(EndpointToken token)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) {
    Endpoint* endpoint = FindEndpointById(token.id);
    return endpoint && endpoint->generation() == token.generation ? endpoint
                                                                  : nullptr;
  }

  // mojo::MessageReceiver:
  bool Accept(mojo::Message* message) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (!message->DeserializeAssociatedEndpointHandles(this)) {
      message->NotifyBadMessage(
          "Failed to deserialize associated endpoint handles");
      return false;
    }

    if (mojo::PipeControlMessageHandler::IsPipeControlMessage(message))
      return control_message_handler_.Accept(message);

    mojo::InterfaceId id = message->interface_id();
    if (!mojo::IsValidInterfaceId(id) || mojo::IsPrimaryInterfaceId(id)) {
      message->NotifyBadMessage("Invalid interface ID");
      return false;
    }

    base::ReleasableAutoLock locker(&lock_);
    Endpoint* endpoint = FindEndpointById(id);
    if (!endpoint || endpoint->closed() || endpoint->peer_closed()) {
      return true;
    }

    if (endpoint->IsInvalidSyncMessage(*message)) {
      const char* interface_name = endpoint->client_interface_name();
      locker.Release();
      ReportInvalidSyncMessage(message, interface_name);
      return false;
    }

    mojo::InterfaceEndpointClient* client =
        endpoint->GetClientForCurrentSequence();
    if (!client) {
      // The ChannelProxy for this channel is bound to `proxy_task_runner_` and
      // by default legacy IPCs must dispatch to either the IO thread or the
      // proxy task runner. We generally impose the same constraint on
      // associated interface endpoints so that FIFO can be guaranteed across
      // all interfaces without stalling any of them to wait for a pending
      // endpoint to be bound.
      //
      // This allows us to assume that if an endpoint is not yet bound when we
      // receive a message targeting it, it *will* be bound on the proxy task
      // runner by the time a newly posted task runs there. Hence we simply post
      // a hopeful dispatch task to that task runner.
      //
      // As it turns out, there are even some instances of endpoints binding to
      // alternative (non-IO-thread, non-proxy) task runners, but still
      // ultimately relying on the fact that we schedule their messages on the
      // proxy task runner. So even if the endpoint is already bound, we
      // default to scheduling it on the proxy task runner as long as it's not
      // bound specifically to the IO task runner.
      // TODO(rockot): Try to sort out these cases and maybe eliminate them.
      //
      // Finally, it's also possible that an endpoint was bound to an
      // alternative task runner and it really does want its messages to
      // dispatch there. In that case `use_custom_task_runner_` is true and
      // `GetDispatchTaskRunner()` returns the bound task runner.
      const scoped_refptr<base::SequencedTaskRunner> task_runner =
          endpoint->GetDispatchTaskRunner();
      const EndpointToken token = endpoint->token();

      ScopedUrgentMessageNotification scoped_urgent_message_notification(
          message->has_flag(mojo::Message::kFlagIsUrgent)
              ? urgent_message_observer_
              : nullptr);

      if (message->has_flag(mojo::Message::kFlagIsSync)) {
        MessageWrapper message_wrapper(this, std::move(*message));
        // Sync messages may need to be handled by the endpoint if it's blocking
        // on a sync reply. We pass ownership of the message to the endpoint's
        // sync message queue. If the endpoint was blocking, it will dequeue the
        // message and dispatch it. Otherwise the posted `AcceptSyncMessage()`
        // call will dequeue the message and dispatch it.
        std::optional<uint32_t> message_id =
            endpoint->EnqueueSyncMessage(std::move(message_wrapper));
        if (message_id) {
          task_runner->PostTask(
              FROM_HERE,
              base::BindOnce(
                  &ChannelAssociatedGroupController::AcceptSyncMessage, this,
                  token, *message_id,
                  std::move(scoped_urgent_message_notification)));
        }
        return true;
      }

      // If `task_runner` has been torn down already, this PostTask will fail
      // and destroy `message`. That operation may need to in turn destroy
      // in-transit associated endpoints and thus acquire `lock_`. We no longer
      // need the lock to be held now, so we can release it before the PostTask.
      {
        // Grab interface name before releasing the lock to ensure that
        // `endpoint` is safe to access.
        base::TaskAnnotator::ScopedSetIpcHash scoped_set_ipc_hash(
            endpoint->client_interface_name());
        locker.Release();
        task_runner->PostTask(
            FROM_HERE,
            base::BindOnce(
                &ChannelAssociatedGroupController::AcceptOnEndpointThread, this,
                token, std::move(*message),
                std::move(scoped_urgent_message_notification)));
      }
      return true;
    }

    locker.Release();
    // It's safe to access `client` here without holding a lock, because this
    // code runs on the endpoint's sequence and `client` can't be destroyed from
    // any other sequence.
    return client->HandleIncomingMessage(message);
  }

  void AcceptOnEndpointThread(
      EndpointToken token,
      mojo::Message message,
      ScopedUrgentMessageNotification scoped_urgent_message_notification) {
    TRACE_EVENT0(TRACE_DISABLED_BY_DEFAULT("mojom"),
                 "ChannelAssociatedGroupController::AcceptOnEndpointThread");

    mojo::InterfaceId id = message.interface_id();
    DCHECK(mojo::IsValidInterfaceId(id) && !mojo::IsPrimaryInterfaceId(id));
    DCHECK_EQ(id, token.id);

    base::AutoLock locker(lock_);
    Endpoint* endpoint = FindEndpointByToken(token);
    if (!endpoint) {
      return;
    }

    mojo::InterfaceEndpointClient* client =
        endpoint->GetClientForCurrentSequence();
    if (!client) {
      return;
    }

    // TODO(altimin): This event is temporarily kept as a debug fallback. Remove
    // it once the new implementation proves to be stable.
    TRACE_EVENT(
        TRACE_DISABLED_BY_DEFAULT("mojom"),
        // Using client->interface_name() is safe here because this is a static
        // string defined for each mojo interface.
        perfetto::StaticString(client->interface_name()),
        [&](perfetto::EventContext& ctx) {
          static const uint8_t* toplevel_flow_enabled =
              TRACE_EVENT_API_GET_CATEGORY_GROUP_ENABLED("toplevel.flow");
          if (!*toplevel_flow_enabled)
            return;

          perfetto::Flow::Global(message.GetTraceId())(ctx);
        });

    // Sync messages should never make their way to this method.
    DCHECK(!message.has_flag(mojo::Message::kFlagIsSync));

    bool result = false;
    {
      base::AutoUnlock unlocker(lock_);
      result = client->HandleIncomingMessage(&message);
    }

    if (!result)
      RaiseError();
  }

  void AcceptSyncMessage(
      EndpointToken token,
      uint32_t message_id,
      ScopedUrgentMessageNotification scoped_urgent_message_notification) {
    TRACE_EVENT0(TRACE_DISABLED_BY_DEFAULT("mojom"),
                 "ChannelAssociatedGroupController::AcceptSyncMessage");

    base::AutoLock locker(lock_);
    Endpoint* endpoint = FindEndpointByToken(token);
    if (!endpoint) {
      return;
    }

    // Pop before checking `client` below so an undispatchable sync message
    // (e.g. pre-bind or post-close) cannot stay stranded in `sync_messages_`.
    MessageWrapper message_wrapper = endpoint->PopSyncMessage(message_id);

    // A null message means this entry was already consumed by a sync wait on
    // the endpoint's sequence.
    if (message_wrapper.value().IsNull()) {
      return;
    }

    // `client` can be null if the endpoint has not been bound yet, was detached
    // (e.g. via `Unbind()`), is in the process of closing (i.e.
    // `closed_ && !peer_closed_` is true), or was bound on another sequence
    // (the IO thread or via `ScopedAllowOffSequenceChannelAssociatedBindings`)
    // after this speculative task was posted to `proxy_task_runner_`.
    //
    // In all cases, drop the message: ChannelAssociatedGroupController does not
    // buffer messages across `Unbind()`, endpoints bound off
    // `proxy_task_runner_` do not support messages arriving before they are
    // bound, and re-posting here would break FIFO ordering against newer
    // messages already posted directly to the bound sequence.
    mojo::InterfaceEndpointClient* client =
        endpoint->GetClientForCurrentSequence();
    if (!client) {
      return;
    }

    // Using client->interface_name() is safe here because this is a static
    // string defined for each mojo interface.
    TRACE_EVENT0("mojom", client->interface_name());

    if (endpoint->IsInvalidSyncMessage(message_wrapper.value())) {
      const char* interface_name = client->interface_name();
      base::AutoUnlock unlocker(lock_);
      ReportInvalidSyncMessage(&message_wrapper.value(), interface_name);
      return;
    }

    bool result = false;
    {
      base::AutoUnlock unlocker(lock_);
      result = client->HandleIncomingMessage(&message_wrapper.value());
    }

    if (!result)
      RaiseError();
  }

  void HandlePeerAssociatedEndpointClosed(
      mojo::InterfaceId id,
      const std::optional<mojo::DisconnectReason>& reason,
      PeerClosureSource source) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    scoped_refptr<ChannelAssociatedGroupController> keepalive(this);
    base::AutoLock locker(lock_);
    scoped_refptr<Endpoint> endpoint = FindEndpointById(id);
    if (!endpoint) {
      if (source == PeerClosureSource::kRemote && IsRemoteInterfaceId(id)) {
        RecordPreClosedRemoteEndpoint(id, reason);
      }
      return;
    }

    if (!endpoint->peer_closed()) {
      if (reason) {
        endpoint->set_disconnect_reason(reason);
      }
      if (MarkPeerClosed(endpoint.get())) {
        DCHECK(!endpoint->has_client());
        endpoints_.erase(id);
      } else if (endpoint->has_client()) {
        NotifyEndpointOfError(endpoint.get(), /*force_async=*/false);
      }
    }
  }

  // mojo::PipeControlMessageHandlerDelegate:
  bool OnPeerAssociatedEndpointClosed(
      mojo::InterfaceId id,
      const std::optional<mojo::DisconnectReason>& reason) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (!mojo::IsValidInterfaceId(id) || mojo::IsPrimaryInterfaceId(id)) {
      mojo::ReportBadMessage(
          "Invalid interface ID in PeerAssociatedEndpointClosed");
      return false;
    }

    HandlePeerAssociatedEndpointClosed(id, reason, PeerClosureSource::kRemote);
    return true;
  }

  bool WaitForFlushToComplete(
      mojo::ScopedMessagePipeHandle flush_pipe) override {
    // We don't support async flushing on the IPC Channel pipe.
    return false;
  }

  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  const scoped_refptr<base::SingleThreadTaskRunner> proxy_task_runner_;
  const bool set_interface_id_namespace_bit_;

  // Ensures sequenced access to members below.
  SEQUENCE_CHECKER(sequence_checker_);

  // Whether `Bind()` or `SendMessageOnSequence()` was called.
  // `sequence_checker_` can be detached when this is `false`.
  bool was_bound_or_message_sent_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  bool paused_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool shut_down_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::unique_ptr<mojo::Connector> connector_
      GUARDED_BY_CONTEXT(sequence_checker_);
  mojo::MessageDispatcher dispatcher_ GUARDED_BY_CONTEXT(sequence_checker_);
  mojo::PipeControlMessageHandler control_message_handler_
      GUARDED_BY_CONTEXT(sequence_checker_);
  ControlMessageProxyThunk control_message_proxy_thunk_
      GUARDED_BY_CONTEXT(sequence_checker_);
  raw_ptr<UrgentMessageObserver> urgent_message_observer_
      GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;

  // NOTE: It is unsafe to call into this object while holding |lock_|.
  mojo::PipeControlMessageProxy control_message_proxy_;

  // Outgoing messages sent before this controller Bound() to a pipe or while it
  // was paused. Protected by a lock to support memory dumps from any thread.
  base::Lock outgoing_messages_lock_;
  std::vector<mojo::Message> outgoing_messages_
      GUARDED_BY(outgoing_messages_lock_);

  // Guards the fields below for thread-safe access.
  base::Lock lock_;

  bool encountered_error_ GUARDED_BY(lock_) = false;

  // ID #1 is reserved for the mojom::Channel interface.
  uint32_t next_interface_id_ GUARDED_BY(lock_) = 2;
  uint64_t next_endpoint_generation_ GUARDED_BY(lock_) = 1;

  std::map<uint32_t, scoped_refptr<Endpoint>> endpoints_ GUARDED_BY(lock_);
  // Pre-closed endpoints are remote endpoints for which the controller has
  // already received a PeerAssociatedEndpointClosed event before the local
  // endpoint handle is created (e.g. the peer closed its handle before the
  // carrier message was sent, or an IO-thread close overtook an off-thread
  // send).
  absl::flat_hash_map<mojo::InterfaceId, std::optional<mojo::DisconnectReason>>
      pre_closed_remote_endpoints_ GUARDED_BY(lock_);
};

namespace {

bool ControllerMemoryDumpProvider::OnMemoryDump(
    const base::trace_event::MemoryDumpArgs& args,
    base::trace_event::ProcessMemoryDump* pmd) {
  base::AutoLock lock(lock_);
  for (ChannelAssociatedGroupController* controller : controllers_) {
    base::trace_event::MemoryAllocatorDump* dump = pmd->CreateAllocatorDump(
        base::StringPrintf("mojo/queued_ipc_channel_message/0x%" PRIxPTR,
                           reinterpret_cast<uintptr_t>(controller)));
    dump->AddScalar(base::trace_event::MemoryAllocatorDump::kNameObjectCount,
                    base::trace_event::MemoryAllocatorDump::kUnitsObjects,
                    controller->GetQueuedMessageCount());
    MessageMemoryDumpInfo info;
    size_t count = 0;
    controller->GetTopQueuedMessageMemoryDumpInfo(&info, &count);
    dump->AddScalar("top_message_name", "id", info.id);
    dump->AddScalar("top_message_count",
                    base::trace_event::MemoryAllocatorDump::kUnitsObjects,
                    count);

    if (info.profiler_tag) {
      // TODO(ssid): Memory dumps currently do not support adding string
      // arguments in background dumps. So, add this value as a trace event for
      // now.
      TRACE_EVENT2(base::trace_event::MemoryDumpManager::kTraceCategory,
                   "ControllerMemoryDumpProvider::OnMemoryDump",
                   "top_queued_message_tag", info.profiler_tag,
                   "count", count);
    }
  }

  return true;
}

class MojoBootstrapImpl : public MojoBootstrap {
 public:
  MojoBootstrapImpl(
      mojo::ScopedMessagePipeHandle handle,
      const scoped_refptr<ChannelAssociatedGroupController> controller)
      : controller_(controller),
        associated_group_(controller),
        handle_(std::move(handle)) {}

  MojoBootstrapImpl(const MojoBootstrapImpl&) = delete;
  MojoBootstrapImpl& operator=(const MojoBootstrapImpl&) = delete;

  ~MojoBootstrapImpl() override {
    controller_->ShutDown();
  }

 private:
  void Connect(
      mojo::PendingAssociatedRemote<mojom::Channel>* sender,
      mojo::PendingAssociatedReceiver<mojom::Channel>* receiver) override {
    controller_->Bind(std::move(handle_), sender, receiver);
  }

  void StartReceiving() override { controller_->StartReceiving(); }

  void Pause() override {
    controller_->Pause();
  }

  void Unpause() override {
    controller_->Unpause();
  }

  void Flush() override {
    controller_->FlushOutgoingMessages();
  }

  mojo::AssociatedGroup* GetAssociatedGroup() override {
    return &associated_group_;
  }

  void SetUrgentMessageObserver(UrgentMessageObserver* observer) override {
    controller_->SetUrgentMessageObserver(observer);
  }

  scoped_refptr<ChannelAssociatedGroupController> controller_;
  mojo::AssociatedGroup associated_group_;

  mojo::ScopedMessagePipeHandle handle_;
};

}  // namespace

ScopedAllowOffSequenceChannelAssociatedBindings::
    ScopedAllowOffSequenceChannelAssociatedBindings()
    : resetter_(&off_sequence_binding_allowed, true) {}

ScopedAllowOffSequenceChannelAssociatedBindings::
    ~ScopedAllowOffSequenceChannelAssociatedBindings() = default;

// static
std::unique_ptr<MojoBootstrap> MojoBootstrap::Create(
    mojo::ScopedMessagePipeHandle handle,
    Channel::Mode mode,
    const scoped_refptr<base::SingleThreadTaskRunner>& ipc_task_runner,
    const scoped_refptr<base::SingleThreadTaskRunner>& proxy_task_runner) {
  return std::make_unique<MojoBootstrapImpl>(
      std::move(handle),
      base::MakeRefCounted<ChannelAssociatedGroupController>(
          mode == Channel::MODE_SERVER, ipc_task_runner, proxy_task_runner));
}

}  // namespace IPC
