// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/core/channel.h"

#include <mach/mach.h>
#include <string.h>
#include <sys/fileport.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/apple/mach_logging.h"
#include "base/apple/scoped_mach_port.h"
#include "base/apple/scoped_mach_vm.h"
#include "base/compiler_specific.h"
#include "base/containers/buffer_iterator.h"
#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/feature.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/mac/scoped_mach_msg_destroy.h"
#include "base/message_loop/message_pump_for_io.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/byte_conversions.h"
#include "base/rand_util.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/trace_event/typed_macros.h"
#include "build/build_config.h"
#include "mojo/core/configuration.h"
#include "mojo/core/ipcz_driver/envelope.h"
#include "mojo/core/ipcz_driver/mach_voucher_release_pool_mac.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/process_requirement.h"
#endif

namespace mojo::core {

// IMPORTANT: Features used in this file must be registered with
// base::FeatureList::SetEarlyAccessInstance in
// chrome/app_shim/app_shim_controller.mm, because they can be checked early in
// startup.
BASE_FEATURE(kUseMachVouchers, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

BASE_FEATURE_PARAM(bool, kSkipInvalidMachVouchers, &kUseMachVouchers, false);

BASE_FEATURE_PARAM(bool, kUseMachVoucherReleasePool, &kUseMachVouchers, false);

// Maximum known refcount per voucher before dropping accumulated refs. Only
// used when `kUseMachVoucherReleasePool` is true.
BASE_FEATURE_PARAM(int,
                   kMaxMachVoucherRefCount,
                   &kUseMachVouchers,
                   ipcz_driver::MachVoucherReleasePool::kDefaultMaxRefCount);

bool ShouldUseVouchers() {
  return GetConfiguration().enable_mach_vouchers &&
         base::FeatureList::IsEnabled(kUseMachVouchers);
}

constexpr mach_msg_id_t kChannelMacHandshakeMsgId = 'mjhs';
constexpr mach_msg_id_t kChannelMacInlineMsgId = 'MOJO';
constexpr mach_msg_id_t kChannelMacOOLMsgId = 'MOJ+';

#if BUILDFLAG(IS_MAC)
// When a peer process requirement is set, the peer must authenticate itself
// within this interval after the channel starts. The security decision is the
// audit-token check itself; this is only a liveness backstop so that a peer
// that completes the channel handshake but never sends a qualifying message
// (for example, a process squatting the bootstrap name that stalls on purpose)
// cannot hold this channel's outbound messages indefinitely. It is deliberately
// generous so a slow-but-legitimate server is not disconnected.
constexpr base::TimeDelta kPeerValidationTimeout = base::Seconds(10);
#endif  // BUILDFLAG(IS_MAC)

// Returns whether the message at the start of `buffer`, which must have been
// received with a MACH_RCV_TRAILER_AUDIT trailer, was sent by the kernel. Only
// messages sent by the kernel can be trusted to be genuine Mach notifications,
// since anyone holding a send right to a port can send it a message with any
// msgh_id. `buffer` is taken by value so that the caller's position in it is
// not changed.
bool IsMessageFromKernel(base::BufferIterator<char> buffer,
                         const mach_msg_header_t& header) {
  buffer.Seek(header.msgh_size);
  auto* trailer = buffer.Object<mach_msg_audit_trailer_t>();
  static const audit_token_t kernel_audit_token = KERNEL_AUDIT_TOKEN_VALUE;
  return trailer && base::byte_span_from_ref(trailer->msgh_audit) ==
                        base::byte_span_from_ref(kernel_audit_token);
}

class ChannelMac : public Channel,
                   public base::CurrentThread::DestructionObserver,
                   public base::MessagePumpKqueue::MachPortWatcher {
 public:
  ChannelMac(Delegate* delegate,
             ConnectionParams connection_params,
             HandlePolicy handle_policy,
             scoped_refptr<base::SingleThreadTaskRunner> io_task_runner)
      : Channel(delegate, handle_policy, DispatchBufferPolicy::kUnmanaged),
        self_(this),
        io_task_runner_(io_task_runner),
        watch_controller_(FROM_HERE) {
    PlatformChannelEndpoint endpoint = connection_params.TakeEndpoint();

#if BUILDFLAG(IS_MAC)
    // If the consumer attached a server process requirement, the peer
    // (server) must satisfy it before it is trusted. Attaching a requirement
    // is the consumer's decision; this channel honors whatever was set.
    peer_process_requirement_ = endpoint.TakePeerProcessRequirement();
#endif

    PlatformHandle channel_handle = endpoint.TakePlatformHandle();
    if (channel_handle.is_mach_send()) {
      send_port_ = channel_handle.TakeMachSendRight();
    } else if (channel_handle.is_mach_receive()) {
      receive_port_ = channel_handle.TakeMachReceiveRight();
    } else {
      NOTREACHED();
    }
  }

  ChannelMac(const ChannelMac&) = delete;
  ChannelMac& operator=(const ChannelMac&) = delete;

  void Start() override {
    io_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ChannelMac::StartOnIOThread, this));
  }

  void ShutDownImpl() override {
    io_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ChannelMac::ShutDownOnIOThread, this));
  }

  void Write(MessagePtr message) override {
    RecordSentMessageMetricsSubsampled(message->data_num_bytes());

    base::TimeTicks creation_time;
    if (base::ShouldRecordSubsampledMetric(
            Channel::kMetricSubsamplingProbability)) {
      creation_time = base::TimeTicks::Now();
    }

    base::AutoLock lock(write_lock_);
    if (reject_writes_) {
      return;
    }

    // Queue pending messages until the channel is fully established, or until
    // the peer has been authenticated against `peer_process_requirement_`.
    if (!handshake_done_ || IsAwaitingPeerValidationLocked()) {
      pending_messages_.emplace_back(std::move(message), creation_time);
      return;
    }

    // If messages are being queued, enqueue |message| and try to flush
    // the queue.
    if (send_buffer_contains_message_ || !pending_messages_.empty()) {
      pending_messages_.emplace_back(std::move(message), creation_time);
      SendPendingMessagesLocked();
      return;
    }

    SendMessageLocked(std::move(message), creation_time);
  }

  void LeakHandle() override {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());
    leak_handles_ = true;
  }

  std::optional<bool> IsImportanceReceiverForTesting() const override {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());
    if (!receive_port_.is_valid()) {
      return std::nullopt;
    }

    // Check if the port was given the MACH_PORT_IMPORTANCE_RECEIVER attribute.
    mach_port_status_t status = {};
    mach_msg_type_number_t count = MACH_PORT_RECEIVE_STATUS_COUNT;
    kern_return_t kr = mach_port_get_attributes(
        mach_task_self(), receive_port_.get(), MACH_PORT_RECEIVE_STATUS,
        reinterpret_cast<mach_port_info_t>(&status), &count);
    if (kr != KERN_SUCCESS) {
      MACH_LOG(ERROR, kr)
          << "mach_port_get_attributes MACH_PORT_RECEIVE_STATUS";
      return std::nullopt;
    }
    return (status.mps_flags & MACH_PORT_STATUS_FLAG_IMP_DONATION) != 0;
  }

  bool GetReadPlatformHandles(const void* payload,
                              size_t payload_size,
                              size_t num_handles,
                              const void* extra_header,
                              size_t extra_header_size,
                              std::vector<PlatformHandle>* handles) override {
    // Validate the incoming handles. If validation fails, ensure they are
    // destroyed.
    std::vector<PlatformHandle> incoming_handles;
    std::swap(incoming_handles, incoming_handles_);

    if (extra_header_size <
        sizeof(Message::MachPortsExtraHeader) +
            (incoming_handles.size() * sizeof(Message::MachPortsEntry))) {
      return false;
    }

    const auto* mach_ports_header =
        reinterpret_cast<const Message::MachPortsExtraHeader*>(extra_header);
    if (mach_ports_header->num_ports != incoming_handles.size()) {
      return false;
    }

    for (uint16_t i = 0; i < mach_ports_header->num_ports; ++i) {
      auto type = static_cast<PlatformHandle::Type>(
          UNSAFE_TODO(mach_ports_header->entries[i]).type);
      if (type == PlatformHandle::Type::kNone) {
        return false;
      } else if (type == PlatformHandle::Type::kFd &&
                 incoming_handles[i].is_mach_send()) {
        int fd = fileport_makefd(incoming_handles[i].GetMachSendRight().get());
        if (fd < 0) {
          return false;
        }
        incoming_handles[i] = PlatformHandle(base::ScopedFD(fd));
      } else if (type != incoming_handles[i].type()) {
        return false;
      }
    }

    *handles = std::move(incoming_handles);
    return true;
  }

  // Unlike GetReadPlatformHandles(), this does not validate the underlying
  // PlatformHandle type here. Instead, ipcz does this in
  // ipcz::Message::DeserializeFromTransport(), which is called by
  // the AcceptParcel message deserializer (OnAcceptParcel).
  bool GetReadPlatformHandlesForIpcz(
      size_t num_handles,
      std::vector<PlatformHandle>& handles) override {
    if (incoming_handles_.size() != num_handles) {
      // ChannelMac messages are transmitted all at once or not at all, so this
      // method should always be invoked with the exact, correct number of
      // handles already in `incoming_handles_`.
      return false;
    }

    DCHECK(handles.empty());
    incoming_handles_.swap(handles);
    return true;
  }

 private:
  enum class ReceiveResult {
    kHandled,
    kTimedOut,
    kError,
  };

  struct PendingMessage {
    MessagePtr message;
    base::TimeTicks creation_time;
  };

  ~ChannelMac() override = default;

  void StartOnIOThread() {
    vm_address_t address = 0;
    const vm_size_t size = getpagesize();
    kern_return_t kr =
        vm_allocate(mach_task_self(), &address, size,
                    VM_MAKE_TAG(VM_MEMORY_MACH_MSG) | VM_FLAGS_ANYWHERE);
    MACH_CHECK(kr == KERN_SUCCESS, kr) << "vm_allocate";
    {
      base::AutoLock lock(write_lock_);
      send_buffer_.reset(address, size);
    }

    kr = vm_allocate(mach_task_self(), &address, size,
                     VM_MAKE_TAG(VM_MEMORY_MACH_MSG) | VM_FLAGS_ANYWHERE);
    MACH_CHECK(kr == KERN_SUCCESS, kr) << "vm_allocate";
    receive_buffer_.reset(address, size);

    // When a channel is created, it only has one end of communication (either
    // send or receive). If it was created with a receive port, the first thing
    // a channel does is receive a special channel-internal message containing
    // its peer's send right. If the channel was created with a send right, it
    // creates a new receive right and sends to its peer (using the send right
    // it was created with) a new send right to the receive right. This
    // establishes the bidirectional communication channel.
    if (send_port_ != MACH_PORT_NULL) {
      DCHECK(receive_port_ == MACH_PORT_NULL);
      CHECK(base::apple::CreateMachPort(&receive_port_, nullptr,
                                        MACH_PORT_QLIMIT_LARGE));
      if (!RequestSendDeadNameNotification()) {
        OnError(Error::kConnectionFailed);
        return;
      }
      SendHandshake();
    } else if (receive_port_ != MACH_PORT_NULL) {
      DCHECK(send_port_ == MACH_PORT_NULL);
      CHECK(base::apple::CreateMachPort(&notification_port_, nullptr));
      // Wait for the handshake message via the MessageLoop, watching for peer
      // loss meanwhile.
      RequestNoSendersNotification();
    } else {
      NOTREACHED();
    }

    if (should_use_vouchers_) {
      kr = mach_port_set_attributes(mach_task_self(), receive_port_.get(),
                                    MACH_PORT_IMPORTANCE_RECEIVER, nullptr, 0);
      MACH_LOG_IF(ERROR, kr != KERN_SUCCESS, kr)
          << "mach_port_set_attributes MACH_PORT_IMPORTANCE_RECEIVER";

      if (kUseMachVoucherReleasePool.Get()) {
        const mach_port_delta_t max_ref_count = std::clamp(
            kMaxMachVoucherRefCount.Get(), 1,
            ipcz_driver::MachVoucherReleasePool::kMaxAllowedRefCount);
        voucher_release_pool_.emplace(io_task_runner_, max_ref_count);
        voucher_release_callback_ =
            voucher_release_pool_->GetAcceptVoucherCallback();
      }
    }

    base::CurrentThread::Get()->AddDestructionObserver(this);
    base::CurrentIOThread::Get()->WatchMachReceivePort(
        receive_port_.get(), &watch_controller_, this);
    if (notification_port_.is_valid()) {
      base::CurrentIOThread::Get()->WatchMachReceivePort(
          notification_port_.get(), &notification_watch_controller_, this);
    }

#if BUILDFLAG(IS_MAC)
    // If the peer must satisfy a process requirement, it has to authenticate
    // itself within kPeerValidationTimeout. Failing closed converts a peer that
    // stalls without ever sending a qualifying message into a clean connection
    // error instead of an indefinite hold on outbound messages.
    if (peer_process_requirement_) {
      io_task_runner_->PostDelayedTask(
          FROM_HERE, base::BindOnce(&ChannelMac::OnPeerValidationTimeout, this),
          kPeerValidationTimeout);
    }
#endif
  }

  void ShutDownOnIOThread() {
    base::CurrentThread::Get()->RemoveDestructionObserver(this);

    watch_controller_.StopWatchingMachPort();
    notification_watch_controller_.StopWatchingMachPort();

    {
      base::AutoLock lock(write_lock_);
      send_buffer_.reset();
      send_buffer_creation_time_ = base::TimeTicks();
      reject_writes_ = true;
    }
    receive_buffer_.reset();
    incoming_handles_.clear();

    if (leak_handles_) {
      std::ignore = receive_port_.release();
      std::ignore = send_port_.release();
    } else {
      receive_port_.reset();
      send_port_.reset();
    }
    notification_port_.reset();

    voucher_release_callback_.Reset();
    voucher_release_pool_.reset();

    // May destroy the |this| if it was the last reference.
    self_ = nullptr;
  }

  // Returns the locally created port used to receive kernel notifications for
  // this channel.
  mach_port_t NotificationPort() const {
    return notification_port_.is_valid() ? notification_port_.get()
                                         : receive_port_.get();
  }

  // Requests that the kernel notify `NotificationPort()` when the receive
  // right connected to `send_port_` becomes a dead name. This should be called
  // as soon as the Channel establishes both the send and receive ports.
  bool RequestSendDeadNameNotification() {
    base::apple::ScopedMachSendRight previous;
    kern_return_t kr = mach_port_request_notification(
        mach_task_self(), send_port_.get(), MACH_NOTIFY_DEAD_NAME, 0,
        NotificationPort(), MACH_MSG_TYPE_MAKE_SEND_ONCE,
        base::apple::ScopedMachSendRight::Receiver(previous).get());
    if (kr != KERN_SUCCESS) {
      // If port is already a dead name (i.e. the receiver is already gone),
      // then the channel should be shut down by the caller.
      MACH_LOG_IF(ERROR, kr != KERN_INVALID_ARGUMENT, kr)
          << "mach_port_request_notification";
      return false;
    }
    awaiting_dead_name_notification_ = true;
    return true;
  }

  // For a channel created with only a receive right, requests that the kernel
  // notify `notification_port_` once no send rights to `receive_port_` exist
  // anymore. Until the handshake provides `send_port_` for a dead-name
  // notification, this is how the channel detects that its peer's send right
  // was destroyed without ever sending a handshake (e.g., if a Mach message
  // carrying the send right was destroyed undelivered, or its recipient dropped
  // it).
  //
  // This relies on the following Mach semantics:
  //  - The kernel's send-right count for a port includes send rights in transit
  //    in queued Mach messages (including as a message destination), while
  //    excluding send-once rights. A send right that is still queued thus does
  //    not trigger this notification; once the count drops to zero, no peer can
  //    ever send a handshake because this channel makes no send rights to
  //    `receive_port_` before the handshake.
  //  - Passing `sync = 0` fires the notification immediately if all send rights
  //    were already gone before the channel started.
  void RequestNoSendersNotification() {
    DCHECK(send_port_ == MACH_PORT_NULL);
    DCHECK(notification_port_.is_valid());
    base::apple::ScopedMachSendRight previous;
    kern_return_t kr = mach_port_request_notification(
        mach_task_self(), receive_port_.get(), MACH_NOTIFY_NO_SENDERS,
        /*sync=*/0, notification_port_.get(), MACH_MSG_TYPE_MAKE_SEND_ONCE,
        base::apple::ScopedMachSendRight::Receiver(previous).get());
    if (kr != KERN_SUCCESS) {
      MACH_LOG(ERROR, kr) << "mach_port_request_notification NO_SENDERS";
      return;
    }
    awaiting_no_senders_notification_ = true;
  }

  // Cancels the request made in RequestNoSendersNotification() and ignores any
  // MACH_NOTIFY_NO_SENDERS notification already queued behind the handshake.
  void CancelNoSendersNotification() {
    if (!awaiting_no_senders_notification_) {
      return;
    }
    awaiting_no_senders_notification_ = false;
    base::apple::ScopedMachSendRight previous;
    kern_return_t kr = mach_port_request_notification(
        mach_task_self(), receive_port_.get(), MACH_NOTIFY_NO_SENDERS,
        /*sync=*/0, MACH_PORT_NULL, MACH_MSG_TYPE_MAKE_SEND_ONCE,
        base::apple::ScopedMachSendRight::Receiver(previous).get());
    MACH_LOG_IF(ERROR, kr != KERN_SUCCESS, kr)
        << "mach_port_request_notification cancel NO_SENDERS";
  }

  // SendHandshake() sends to the |receive_port_| a right to |send_port_|,
  // establishing bi-directional communication with the peer. After the
  // handshake message has been sent, this Channel can queue any pending
  // messages for its peer.
  void SendHandshake() {
    mach_msg_header_t message{};
    message.msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND);
    message.msgh_size = sizeof(message);
    message.msgh_remote_port = send_port_.get();
    message.msgh_local_port = receive_port_.get();
    message.msgh_id = kChannelMacHandshakeMsgId;
    kern_return_t kr =
        mach_msg(&message, MACH_SEND_MSG, sizeof(message), 0, MACH_PORT_NULL,
                 MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
    if (kr != KERN_SUCCESS) {
      MACH_LOG(ERROR, kr) << "mach_msg send handshake";

      base::AutoLock lock(write_lock_);
      OnWriteErrorLocked(Error::kConnectionFailed);
      return;
    }

    base::AutoLock lock(write_lock_);
    handshake_done_ = true;
    SendPendingMessagesLocked();
  }

  // Acquires the peer's send right from the handshake message sent via
  // SendHandshake(). After this, bi-directional communication is established
  // and this Channel can send to its peer any pending messages.
  bool ReceiveHandshake(base::BufferIterator<char>& buffer) {
    if (handshake_done_) {
      OnError(Error::kReceivedMalformedData);
      return false;
    }

    DCHECK(send_port_ == MACH_PORT_NULL);

    // Once a handshake arrives, either it fails right away or the dead-name
    // notification on `send_port_` takes over peer-death detection.
    CancelNoSendersNotification();

    auto* message = buffer.MutableObject<mach_msg_header_t>();
    if (!message || message->msgh_id != kChannelMacHandshakeMsgId ||
        message->msgh_size != sizeof(mach_msg_header_t) ||
        (message->msgh_bits & MACH_MSGH_BITS_COMPLEX) != 0 ||
        MACH_MSGH_BITS_REMOTE(message->msgh_bits) != MACH_MSG_TYPE_PORT_SEND ||
        !MACH_PORT_VALID(message->msgh_remote_port)) {
      OnError(Error::kConnectionFailed);
      return false;
    }

    // Record the audit token of the sender. All messages received by the
    // channel must be from this same sender.
    buffer.Seek(message->msgh_size);
    auto* trailer = buffer.Object<mach_msg_audit_trailer_t>();
    if (!trailer) {
      OnError(Error::kConnectionFailed);
      return false;
    }
    audit_token_t audit_token;
    UNSAFE_TODO(
        memcpy(&audit_token, &trailer->msgh_audit, sizeof(audit_token_t)));

#if BUILDFLAG(IS_MAC)
    // If a requirement was supplied, the handshake sender is the peer that must
    // satisfy it before any of its messages are trusted. Validate before taking
    // `send_port_` or requesting a dead-name notification.
    if (peer_process_requirement_ &&
        !peer_process_requirement_->ValidateProcess(audit_token)) {
      LOG(ERROR) << "Rejecting peer that does not meet the process requirement";
      OnError(Error::kConnectionFailed);
      return false;
    }
#endif

    send_port_ = base::apple::ScopedMachSendRight(message->msgh_remote_port);
    // Clear the header field so `ScopedMachMsgDestroy` in the caller does not
    // double-deallocate the right if `RequestSendDeadNameNotification()` fails.
    message->msgh_remote_port = MACH_PORT_NULL;

    if (!RequestSendDeadNameNotification()) {
      send_port_.reset();
      OnError(Error::kConnectionFailed);
      return false;
    }

    peer_audit_token_ = std::make_unique<audit_token_t>(audit_token);

    base::AutoLock lock(write_lock_);
    peer_validated_ = true;
    handshake_done_ = true;
    SendPendingMessagesLocked();

    return true;
  }

  // Whether outbound messages must be held because the peer has not yet been
  // authenticated against `peer_process_requirement_`.
  bool IsAwaitingPeerValidationLocked() const
      EXCLUSIVE_LOCKS_REQUIRED(write_lock_) {
#if BUILDFLAG(IS_MAC)
    return peer_process_requirement_ && !peer_validated_;
#else
    return false;
#endif
  }

  void SendPendingMessagesLocked() EXCLUSIVE_LOCKS_REQUIRED(write_lock_) {
    if (!send_buffer_.address()) {
      return;
    }

    // Hold all outbound messages until the peer has been authenticated against
    // `peer_process_requirement_`. The receive path flushes them once
    // validation succeeds.
    if (IsAwaitingPeerValidationLocked()) {
      return;
    }

    // If a previous send failed due to the receiver's kernel message queue
    // being full, attempt to send that failed message first.
    if (send_buffer_contains_message_ && !reject_writes_) {
      auto* header =
          reinterpret_cast<mach_msg_header_t*>(send_buffer_.address());
      if (!MachMessageSendLocked(header)) {
        // The send failed again. If the peer is still unable to receive,
        // MachMessageSendLocked() will have arranged another attempt. If an
        // error occurred, the channel will be shut down.
        return;
      }
    }

    // Try and send any other pending messages that were queued.
    while (!pending_messages_.empty() && !reject_writes_) {
      PendingMessage& pending = pending_messages_.front();
      bool did_send =
          SendMessageLocked(std::move(pending.message), pending.creation_time);
      // If the message failed to send because the kernel message queue is
      // full, the message will have been fully serialized and
      // |send_buffer_contains_message_| will be set to true. The Mojo message
      // object can be destroyed at this point.
      pending_messages_.pop_front();
      if (!did_send) {
        break;
      }
    }
  }

  bool SendMessageLocked(MessagePtr message, base::TimeTicks creation_time)
      EXCLUSIVE_LOCKS_REQUIRED(write_lock_) {
    if (!send_buffer_.address()) {
      return false;
    }

    DCHECK(!send_buffer_contains_message_);
    base::BufferIterator<char> UNSAFE_TODO(buffer(
        reinterpret_cast<char*>(send_buffer_.address()), send_buffer_.size()));

    auto* header = buffer.MutableObject<mach_msg_header_t>();
    *header = mach_msg_header_t{};

    std::vector<PlatformHandleInTransit> handles = message->TakeHandles();

    // Compute the total size of the message. If the message data are larger
    // than the allocated receive buffer, the data will be transferred out-of-
    // line. The receive buffer is the same size as the send buffer, but there
    // also needs to be room to receive the trailer.
    const size_t mach_header_size =
        sizeof(mach_msg_header_t) + sizeof(mach_msg_body_t) +
        (handles.size() * sizeof(mach_msg_port_descriptor_t));
    const size_t expected_message_size =
        round_msg(mach_header_size + sizeof(uint64_t) +
                  message->data_num_bytes() + sizeof(mach_msg_audit_trailer_t));
    const bool transfer_message_ool =
        expected_message_size >= send_buffer_.size();

    const bool is_complex = !handles.empty() || transfer_message_ool;

    header->msgh_bits = MACH_MSGH_BITS_REMOTE(MACH_MSG_TYPE_COPY_SEND) |
                        (is_complex ? MACH_MSGH_BITS_COMPLEX : 0);
    header->msgh_remote_port = send_port_.get();
    header->msgh_id =
        transfer_message_ool ? kChannelMacOOLMsgId : kChannelMacInlineMsgId;

    auto* body = buffer.MutableObject<mach_msg_body_t>();
    body->msgh_descriptor_count = handles.size();

    auto descriptors =
        buffer.MutableSpan<mach_msg_port_descriptor_t>(handles.size());
    for (size_t i = 0; i < handles.size(); ++i) {
      auto* descriptor = &descriptors[i];
      descriptor->pad1 = 0;
      descriptor->pad2 = 0;
      descriptor->type = MACH_MSG_PORT_DESCRIPTOR;

      PlatformHandle handle = handles[i].TakeHandle();

      switch (handle.type()) {
        case PlatformHandle::Type::kMachSend:
          descriptor->name = handle.ReleaseMachSendRight();
          descriptor->disposition = MACH_MSG_TYPE_MOVE_SEND;
          break;
        case PlatformHandle::Type::kMachReceive:
          descriptor->name = handle.ReleaseMachReceiveRight();
          descriptor->disposition = MACH_MSG_TYPE_MOVE_RECEIVE;
          break;
        case PlatformHandle::Type::kFd: {
          // After putting the FD in a fileport, the kernel will keep a
          // reference to the opened file, and the local descriptor can be
          // closed.
          kern_return_t kr =
              fileport_makeport(handle.GetFD().get(), &descriptor->name);
          if (kr != KERN_SUCCESS) {
            MACH_LOG(ERROR, kr) << "fileport_makeport";
            OnWriteErrorLocked(Error::kDisconnected);
            return false;
          }
          descriptor->disposition = MACH_MSG_TYPE_MOVE_SEND;
          break;
        }
        default:
          NOTREACHED() << "Unsupported handle type "
                       << static_cast<int>(handle.type());
      }
    }

    if (transfer_message_ool) {
      auto* descriptor = buffer.MutableObject<mach_msg_ool_descriptor_t>();
      descriptor->address = const_cast<void*>(message->data());
      descriptor->size = message->data_num_bytes();
      descriptor->copy = MACH_MSG_VIRTUAL_COPY;
      descriptor->deallocate = false;
      descriptor->pad1 = 0;
      descriptor->type = MACH_MSG_OOL_DESCRIPTOR;
      ++body->msgh_descriptor_count;
    } else {
      // Mach message structs are all 4-byte aligned, but `uint64_t` is 8-byte
      // aligned on 64-bit architectures. To avoid alignment issues, write the
      // size as bytes.
      buffer.MutableSpan<uint8_t, 8>()->copy_from(
          base::U64ToNativeEndian(message->data_num_bytes()));

      auto data = buffer.MutableSpan<char>(message->data_num_bytes());
      UNSAFE_TODO(
          memcpy(data.data(), message->data(), message->data_num_bytes()));
    }

    header->msgh_size = round_msg(buffer.position());
    send_buffer_creation_time_ = creation_time;
    return MachMessageSendLocked(header);
  }

  bool MachMessageSendLocked(mach_msg_header_t* header)
      EXCLUSIVE_LOCKS_REQUIRED(write_lock_) {
    kern_return_t kr = mach_msg(header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
                                header->msgh_size, 0, MACH_PORT_NULL,
                                /*timeout=*/0, MACH_PORT_NULL);
    if (kr != KERN_SUCCESS) {
      if (kr == MACH_SEND_TIMED_OUT) {
        // The kernel message queue for the peer's receive port is full, so the
        // send timed out. Since the send buffer contains a fully serialized
        // message, set a flag to indicate this condition.
        send_buffer_contains_message_ = true;
        if (!is_retry_scheduled_) {
          // Arrange to retry sending the message again. Set a flag to ensure
          // that this does not build up a flood of tasks to retry it, which
          // could happen if Write() is called (potentially from a different
          // thread), and the receiver's queue is still blocked.
          io_task_runner_->PostTask(
              FROM_HERE,
              base::BindOnce(&ChannelMac::RetrySendPendingMessages, this));
          is_retry_scheduled_ = true;
        }
      } else {
        // If the message failed to send for other reasons, destroy it.
        send_buffer_contains_message_ = false;
        send_buffer_creation_time_ = base::TimeTicks();
        mach_msg_destroy(header);
        if (kr != MACH_SEND_INVALID_DEST) {
          // If the message failed to send because the receiver is a dead-name,
          // wait for the Channel to process the dead-name notification.
          // Otherwise, the notification message will never be received and the
          // dead-name right contained within it will be leaked
          // (https://crbug.com/1041682). If the message failed to send for any
          // other reason, report an error and shut down.
          MACH_LOG(ERROR, kr) << "mach_msg send";
          OnWriteErrorLocked(Error::kDisconnected);
        }
      }
      return false;
    }

    if (!send_buffer_creation_time_.is_null()) {
      base::TimeDelta latency =
          base::TimeTicks::Now() - send_buffer_creation_time_;
      UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES("Mojo.Channel.WriteLatencyUs",
                                              latency, base::Microseconds(1),
                                              base::Seconds(1), 100);
      send_buffer_creation_time_ = base::TimeTicks();
    }
    send_buffer_contains_message_ = false;
    return true;
  }

  void RetrySendPendingMessages() {
    base::AutoLock lock(write_lock_);
    is_retry_scheduled_ = false;
    SendPendingMessagesLocked();
  }

#if BUILDFLAG(IS_MAC)
  // Called kPeerValidationTimeout after StartOnIOThread() when a peer process
  // requirement is set. If the peer still has not been authenticated, the
  // channel is torn down so callers observe a connection failure instead of an
  // indefinite stall.
  void OnPeerValidationTimeout() {
    {
      base::AutoLock lock(write_lock_);
      // Already authenticated, or the channel is already shutting down.
      if (peer_validated_ || reject_writes_) {
        return;
      }
    }
    LOG(ERROR) << "Peer did not satisfy the process requirement within the "
                  "validation timeout";
    OnError(Error::kConnectionFailed);
  }
#endif  // BUILDFLAG(IS_MAC)

  // base::CurrentThread::DestructionObserver:
  void WillDestroyCurrentMessageLoop() override {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());
    if (self_) {
      ShutDownOnIOThread();
    }
  }

  // base::MessagePumpKqueue::MachPortWatcher:
  void OnMachMessageReceived(mach_port_t port) override {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());

    if (notification_port_.is_valid() && port == notification_port_.get()) {
      OnNotificationMessageReceived();
      return;
    }

    DCHECK(port == receive_port_.get());
    ReceiveOneMessage();
  }

  // Releases the extra dead-name reference carried by a genuine
  // MACH_NOTIFY_DEAD_NAME notification for `send_port_`. Returns true if the
  // notification matched this channel's active request.
  bool HandleDeadNameNotification(
      const mach_dead_name_notification_t& notification) {
    if (!awaiting_dead_name_notification_ || !send_port_.is_valid() ||
        notification.not_port != send_port_.get()) {
      return false;
    }
    awaiting_dead_name_notification_ = false;
    // The DEAD_NAME notification adds a dead-name user reference that must be
    // explicitly released, as it is not carried in a descriptor. Specify
    // MACH_PORT_RIGHT_DEAD_NAME so a live send right can never be dropped.
    kern_return_t kr = mach_port_mod_refs(mach_task_self(), send_port_.get(),
                                          MACH_PORT_RIGHT_DEAD_NAME, -1);
    MACH_LOG_IF(ERROR, kr != KERN_SUCCESS, kr)
        << "mach_port_mod_refs MACH_PORT_RIGHT_DEAD_NAME";
    return true;
  }

  // Drains messages already queued on `receive_port_` before reporting a
  // disconnect observed on `notification_port_`, preserving ordering relative
  // to messages sent before the peer closed. Bounded by the current queue depth
  // so a peer that keeps sending after destroying its receive right cannot
  // starve the IO thread. Returns false if an error was reported.
  bool DrainReceivePort() {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());
    if (!receive_buffer_.address() || !receive_port_.is_valid()) {
      return false;
    }
    mach_port_status_t status = {};
    mach_msg_type_number_t count = MACH_PORT_RECEIVE_STATUS_COUNT;
    kern_return_t kr = mach_port_get_attributes(
        mach_task_self(), receive_port_.get(), MACH_PORT_RECEIVE_STATUS,
        reinterpret_cast<mach_port_info_t>(&status), &count);
    const mach_port_msgcount_t max_messages =
        kr == KERN_SUCCESS ? status.mps_msgcount : 0;
    for (mach_port_msgcount_t i = 0; i < max_messages; ++i) {
      switch (ReceiveOneMessage()) {
        case ReceiveResult::kHandled:
          continue;
        case ReceiveResult::kTimedOut:
          return true;
        case ReceiveResult::kError:
          return false;
      }
    }
    return true;
  }

  void OnNotificationMessageReceived() {
    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());

    if (!notification_port_.is_valid() || !receive_buffer_.address()) {
      return;
    }

    alignas(std::max_align_t)
        std::array<char, std::max(sizeof(mach_dead_name_notification_t),
                                  sizeof(mach_no_senders_notification_t)) +
                             sizeof(mach_msg_audit_trailer_t)>
            raw_buffer{};
    base::BufferIterator<char> buffer(raw_buffer);
    auto* header = buffer.MutableObject<mach_msg_header_t>();
    header->msgh_size = buffer.total_size();
    header->msgh_local_port = notification_port_.get();

    const mach_msg_option_t rcv_options =
        MACH_RCV_MSG | MACH_RCV_TIMEOUT |
        MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
        MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
    kern_return_t kr =
        mach_msg(header, rcv_options, 0, header->msgh_size,
                 notification_port_.get(), /*timeout=*/0, MACH_PORT_NULL);
    if (kr != KERN_SUCCESS) {
      if (kr == MACH_RCV_TIMED_OUT) {
        return;
      }
      MACH_LOG(ERROR, kr) << "mach_msg receive notification";
      OnError(Error::kDisconnected);
      return;
    }

    base::ScopedMachMsgDestroy scoped_message(header);

    if (header->msgh_id == MACH_NOTIFY_DEAD_NAME &&
        IsMessageFromKernel(buffer, *header)) {
      buffer.Seek(0);
      auto* notification = buffer.Object<mach_dead_name_notification_t>();
      if (notification && HandleDeadNameNotification(*notification) &&
          DrainReceivePort()) {
        OnError(Error::kDisconnected);
      }
    } else if (header->msgh_id == MACH_NOTIFY_NO_SENDERS &&
               IsMessageFromKernel(buffer, *header)) {
      // Ignored if `CancelNoSendersNotification()` has already been called, or
      // runs while draining a queued handshake from `receive_port_`.
      if (awaiting_no_senders_notification_ && DrainReceivePort() &&
          awaiting_no_senders_notification_) {
        awaiting_no_senders_notification_ = false;
        OnError(Error::kDisconnected);
      }
    }
    // MACH_NOTIFY_SEND_ONCE is sent when an extant notification send-once
    // right is destroyed and requires no action.
  }

  ReceiveResult ReceiveOneMessage() {
    TRACE_EVENT(TRACE_DISABLED_BY_DEFAULT("toplevel.ipc"), "Mojo read message");

    DCHECK(io_task_runner_->RunsTasksInCurrentSequence());

    if (!receive_buffer_.address()) {
      return ReceiveResult::kError;
    }

    base::BufferIterator<char> UNSAFE_TODO(
        buffer(reinterpret_cast<char*>(receive_buffer_.address()),
               receive_buffer_.size()));
    auto* header = buffer.MutableObject<mach_msg_header_t>();
    *header = mach_msg_header_t{};
    header->msgh_size = buffer.total_size();
    header->msgh_local_port = receive_port_.get();

    const mach_msg_option_t rcv_options =
        MACH_RCV_MSG | MACH_RCV_TIMEOUT |
        MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
        MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT) |
        (should_use_vouchers_ ? MACH_RCV_VOUCHER : 0);
    kern_return_t kr =
        mach_msg(header, rcv_options, 0, header->msgh_size, receive_port_.get(),
                 /*timeout=*/0, MACH_PORT_NULL);
    if (kr != KERN_SUCCESS) {
      if (kr == MACH_RCV_TIMED_OUT) {
        return ReceiveResult::kTimedOut;
      }
      MACH_LOG(ERROR, kr) << "mach_msg receive";
      OnError(Error::kDisconnected);
      return ReceiveResult::kError;
    }

    scoped_refptr<ipcz_driver::Envelope> envelope;
    if (should_use_vouchers_) {
      base::apple::ScopedMachSendRight voucher(header->msgh_voucher_port);
      header->msgh_voucher_port = MACH_PORT_NULL;
      header->msgh_bits &= ~MACH_MSGH_BITS_VOUCHER_MASK;

      // If kSkipInvalidMachVouchers is enabled, only create an Envelope when a
      // valid voucher is attached (not MACH_PORT_NULL or MACH_PORT_DEAD.)
      if (!kSkipInvalidMachVouchers.Get() || MACH_PORT_VALID(voucher.get())) {
        envelope = base::MakeRefCounted<ipcz_driver::Envelope>(
            std::move(voucher), voucher_release_callback_);
      }
    }

    base::ScopedMachMsgDestroy scoped_message(header);

    if (header->msgh_id == kChannelMacHandshakeMsgId) {
      buffer.Seek(0);
      if (ReceiveHandshake(buffer)) {
        scoped_message.Disarm();
        return ReceiveResult::kHandled;
      }
      return ReceiveResult::kError;
    }

    if (header->msgh_id == MACH_NOTIFY_DEAD_NAME &&
        IsMessageFromKernel(buffer, *header)) {
      // When `notification_port_` is in use, `receive_port_` was supplied
      // externally and any kernel notification arriving on it was registered
      // by a prior holder of that right (so `not_port` belongs to that task's
      // IPC space); ignore it without releasing `not_port`.
      if (!notification_port_.is_valid()) {
        buffer.Seek(0);
        auto* notification = buffer.Object<mach_dead_name_notification_t>();
        if (notification && HandleDeadNameNotification(*notification)) {
          OnError(Error::kDisconnected);
          return ReceiveResult::kError;
        }
      }
      return ReceiveResult::kHandled;
    } else if (header->msgh_id == MACH_NOTIFY_NO_SENDERS &&
               IsMessageFromKernel(buffer, *header)) {
      // NO_SENDERS is only requested on `notification_port_`, so any kernel
      // NO_SENDERS arriving on `receive_port_` was registered by a prior
      // holder and is ignored. Non-kernel messages with this ID (or
      // `MACH_NOTIFY_DEAD_NAME`) are not notifications and fall through to
      // regular message handling below.
      return ReceiveResult::kHandled;
    } else if (header->msgh_id == MACH_NOTIFY_SEND_ONCE) {
      // Notification of an extant send-once right being destroyed. This is
      // sent for the rights allocated in RequestSendDeadNameNotification()
      // and RequestNoSendersNotification(), and no action needs to be taken.
      // Since it is ignored, the kernel audit token need not be checked.
      return ReceiveResult::kHandled;
    }

    if (header->msgh_size < sizeof(mach_msg_base_t)) {
      OnError(Error::kReceivedMalformedData);
      return ReceiveResult::kError;
    }

#if BUILDFLAG(IS_MAC)
    // On a channel created from a bootstrap name lookup, the first message
    // received from the peer (server) is used to authenticate it against
    // `peer_process_requirement_`. Outbound messages are held until this
    // succeeds (see Write() and SendPendingMessagesLocked()).
    if (peer_process_requirement_ && !peer_audit_token_) {
      buffer.Seek(header->msgh_size);
      auto* trailer = buffer.Object<mach_msg_audit_trailer_t>();
      audit_token_t audit_token;
      UNSAFE_TODO(
          memcpy(&audit_token, &trailer->msgh_audit, sizeof(audit_token_t)));
      if (!peer_process_requirement_->ValidateProcess(audit_token)) {
        LOG(ERROR)
            << "Rejecting server that does not meet the process requirement";
        OnError(Error::kConnectionFailed);
        return ReceiveResult::kError;
      }
      peer_audit_token_ = std::make_unique<audit_token_t>(audit_token);
      {
        base::AutoLock lock(write_lock_);
        peer_validated_ = true;
        SendPendingMessagesLocked();
      }
      buffer.Seek(sizeof(*header));
    } else if (peer_audit_token_) {
#else
    if (peer_audit_token_) {
#endif  // BUILDFLAG(IS_MAC)
      buffer.Seek(header->msgh_size);
      auto* trailer = buffer.Object<mach_msg_audit_trailer_t>();
      if (UNSAFE_TODO(memcmp(&trailer->msgh_audit, peer_audit_token_.get(),
                             sizeof(audit_token_t))) != 0) {
        // Do not shut down the channel because this endpoint could be
        // accessible via the bootstrap server, which means anyone could send
        // messages to it.
        LOG(ERROR) << "Rejecting message from unauthorized peer";
        return ReceiveResult::kHandled;
      }
      buffer.Seek(sizeof(*header));
    }

    auto* body = buffer.Object<mach_msg_body_t>();
    if (((header->msgh_bits & MACH_MSGH_BITS_COMPLEX) != 0) !=
        (body->msgh_descriptor_count > 0)) {
      LOG(ERROR) << "Message complex bit does not match descriptor count";
      OnError(Error::kReceivedMalformedData);
      return ReceiveResult::kError;
    }

    bool transfer_message_ool = false;
    mach_msg_size_t mojo_handle_count = body->msgh_descriptor_count;
    if (header->msgh_id == kChannelMacOOLMsgId) {
      transfer_message_ool = true;
      // The number of Mojo handles to process will be one fewer, since the
      // message itself was transferred using OOL memory.
      if (body->msgh_descriptor_count < 1) {
        LOG(ERROR) << "OOL message does not have descriptor";
        OnError(Error::kReceivedMalformedData);
        return ReceiveResult::kError;
      }
      --mojo_handle_count;
    } else if (header->msgh_id != kChannelMacInlineMsgId) {
      OnError(Error::kReceivedMalformedData);
      return ReceiveResult::kError;
    }

    incoming_handles_.clear();
    incoming_handles_.reserve(mojo_handle_count);

    // Accept the descriptors into |incoming_handles_|. They will be validated
    // in GetReadPlatformHandles(). If the handle is accepted, the name in the
    // descriptor is cleared, so that it is not double-unrefed if the
    // |scoped_message| destroys the message on error.
    auto descriptors =
        buffer.MutableSpan<mach_msg_port_descriptor_t>(mojo_handle_count);
    for (auto& descriptor : descriptors) {
      if (descriptor.type != MACH_MSG_PORT_DESCRIPTOR) {
        LOG(ERROR) << "Incorrect descriptor type " << descriptor.type;
        OnError(Error::kReceivedMalformedData);
        return ReceiveResult::kError;
      }
      switch (descriptor.disposition) {
        case MACH_MSG_TYPE_MOVE_SEND:
          incoming_handles_.emplace_back(
              base::apple::ScopedMachSendRight(descriptor.name));
          descriptor.name = MACH_PORT_NULL;
          break;
        case MACH_MSG_TYPE_MOVE_RECEIVE:
          incoming_handles_.emplace_back(
              base::apple::ScopedMachReceiveRight(descriptor.name));
          descriptor.name = MACH_PORT_NULL;
          break;
        default:
          DLOG(ERROR) << "Unhandled descriptor disposition "
                      << descriptor.disposition;
          OnError(Error::kReceivedMalformedData);
          return ReceiveResult::kError;
      }
    }

    base::span<const char> payload;
    base::apple::ScopedMachVM ool_memory;
    if (transfer_message_ool) {
      auto* descriptor = buffer.Object<mach_msg_ool_descriptor_t>();
      if (descriptor->type != MACH_MSG_OOL_DESCRIPTOR) {
        LOG(ERROR) << "Incorrect descriptor type " << descriptor->type;
        OnError(Error::kReceivedMalformedData);
        return ReceiveResult::kError;
      }

      payload = UNSAFE_TODO(base::span<const char>(
          reinterpret_cast<const char*>(descriptor->address),
          descriptor->size));
      // The kernel page-aligns the OOL memory when performing the mach_msg on
      // the send side, but it preserves the original size in the descriptor.
      ool_memory.reset_unaligned(
          reinterpret_cast<vm_address_t>(descriptor->address),
          descriptor->size);
    } else {
      // Mach message structs are all 4-byte aligned, but `uint64_t` is 8-byte
      // aligned on 64-bit architectures. To avoid alignment issues, write the
      // size as bytes.
      uint64_t data_size =
          base::U64FromNativeEndian(*buffer.Span<uint8_t, 8>());
      payload = buffer.Span<const char>(data_size);
    }

    if (payload.empty()) {
      OnError(Error::kReceivedMalformedData);
      return ReceiveResult::kError;
    }

    scoped_message.Disarm();

    size_t ignored;
    // The envelope wrapping the voucher is attached to the message.
    DispatchResult result = TryDispatchMessage(payload, std::nullopt,
                                               std::move(envelope), &ignored);
    if (result != DispatchResult::kOK) {
      OnError(Error::kReceivedMalformedData);
      return ReceiveResult::kError;
    }
    return ReceiveResult::kHandled;
  }

  // Marks the channel as unaccepting of new messages and shuts it down.
  void OnWriteErrorLocked(Error error) EXCLUSIVE_LOCKS_REQUIRED(write_lock_) {
    reject_writes_ = true;
    io_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ChannelMac::OnError, this, error));
  }

  // Keeps the Channel alive at least until explicit shutdown on the IO thread.
  scoped_refptr<ChannelMac> self_;

  scoped_refptr<base::SingleThreadTaskRunner> io_task_runner_;

  base::apple::ScopedMachReceiveRight receive_port_;
  base::apple::ScopedMachSendRight send_port_;

  // Whether to leak the above Mach ports when the channel is shut down.
  bool leak_handles_ = false;

  // Locally created port for receiving kernel notifications when
  // `receive_port_` was supplied externally (and may have had notifications
  // registered by a prior holder). Null when `receive_port_` was created by
  // this channel. Only accessed on `io_task_runner_`.
  base::apple::ScopedMachReceiveRight notification_port_;

  // Whether or not the channel-internal handshake, which establishes bi-
  // directional communication, is complete. If false, calls to Write() will
  // enqueue messages on |pending_messages_|.
  bool handshake_done_ = false;

  // Whether a MACH_NOTIFY_DEAD_NAME notification for `send_port_` is active.
  // Only accessed on `io_task_runner_`.
  bool awaiting_dead_name_notification_ = false;

  // Whether a MACH_NOTIFY_NO_SENDERS notification for `receive_port_` is
  // active and should be reported as a disconnection if it arrives. Only
  // accessed on `io_task_runner_`.
  bool awaiting_no_senders_notification_ = false;

  // If the channel was created with a receive right, the first message it
  // receives is the internal handshake. The audit token of the sender of the
  // handshake is recorded here, and all future messages are required to be
  // from that sender.
  std::unique_ptr<audit_token_t> peer_audit_token_;

#if BUILDFLAG(IS_MAC)
  // If non-null, the requirement the peer must satisfy before this channel
  // trusts any message from it or flushes queued messages to it. Set from the
  // endpoint at construction (a bootstrap name lookup on the client side).
  std::optional<base::mac::ProcessRequirement> peer_process_requirement_;
#endif

  // IO buffer for receiving Mach messages. Only accessed on |io_task_runner_|.
  base::apple::ScopedMachVM receive_buffer_;

  // Handles that were received with a message that are validated and returned
  // in GetReadPlatformHandles(). Only accessed on |io_task_runner_|.
  std::vector<PlatformHandle> incoming_handles_;

  // Watch controller for |receive_port_|, calls OnMachMessageReceived() when
  // new messages are available.
  base::MessagePumpForIO::MachPortWatchController watch_controller_;

  // Watch controller for `notification_port_`, when used.
  base::MessagePumpForIO::MachPortWatchController
      notification_watch_controller_{FROM_HERE};

  // Periodically releases the vouchers from closed Envelopes. If this is
  // nullopt, vouchers are released immediately, which can cause congestion as
  // `mach_port_deallocate` contends on a lock. Must be accessed on the IO
  // sequence.
  std::optional<ipcz_driver::MachVoucherReleasePool> voucher_release_pool_;

  // Callback that passes a voucher to `voucher_release_pool_`. Can be invoked
  // from any sequence.
  base::RepeatingCallback<void(base::apple::ScopedMachSendRight)>
      voucher_release_callback_;

  // Whether this channel should use vouchers. Cached on creation so that the
  // value doesn't change if the mojo config is reinitialized (which can happen
  // in tests).
  const bool should_use_vouchers_ = ShouldUseVouchers();

  // Lock that protects the following members.
  base::Lock write_lock_;
  // Whether writes should be rejected due to an internal error or channel
  // shutdown.
  bool reject_writes_ GUARDED_BY(write_lock_) = false;
  // IO buffer for sending Mach messages.
  base::apple::ScopedMachVM send_buffer_ GUARDED_BY(write_lock_);
  // If a message timed out during send in MachMessageSendLocked(), this will
  // be true to indicate that |send_buffer_| contains a message that must
  // be sent. If this is true, then other calls to Write() queue messages onto
  // |pending_messages_|.
  bool send_buffer_contains_message_ GUARDED_BY(write_lock_) = false;
  // If |send_buffer_contains_message_| is true, this boolean tracks whether
  // a task to RetrySendPendingMessages() has been posted. There should only be
  // one retry task in-flight at once.
  bool is_retry_scheduled_ GUARDED_BY(write_lock_) = false;
  // Creation timestamp of the message currently serialized in `send_buffer_`,
  // or null if not subsampled for latency metrics.
  base::TimeTicks send_buffer_creation_time_ GUARDED_BY(write_lock_);
  // Whether the peer has been authenticated against
  // |peer_process_requirement_|. Until true, outbound messages are held in
  // |pending_messages_|. Always true when no requirement was supplied.
  bool peer_validated_ GUARDED_BY(write_lock_) = false;
  // When |handshake_done_| is false or |send_buffer_contains_message_| is true,
  // calls to Write() will enqueue messages here.
  base::circular_deque<PendingMessage> pending_messages_
      GUARDED_BY(write_lock_);
};

}  // namespace

MOJO_SYSTEM_IMPL_EXPORT
scoped_refptr<Channel> Channel::Create(
    Channel::Delegate* delegate,
    ConnectionParams connection_params,
    Channel::HandlePolicy handle_policy,
    scoped_refptr<base::SingleThreadTaskRunner> io_task_runner) {
  return new ChannelMac(delegate, std::move(connection_params), handle_policy,
                        io_task_runner);
}

}  // namespace mojo::core
