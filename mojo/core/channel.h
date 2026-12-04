// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_CORE_CHANNEL_H_
#define MOJO_CORE_CHANNEL_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/feature.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/process/process.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "mojo/buildflags.h"
#include "mojo/core/connection_params.h"
#include "mojo/core/platform_handle_in_transit.h"
#include "mojo/core/system_impl_export.h"
#include "mojo/public/cpp/platform/platform_channel_endpoint.h"
#include "mojo/public/cpp/platform/platform_handle.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace mojo::core {

#if BUILDFLAG(MOJO_USE_APPLE_CHANNEL)
MOJO_SYSTEM_IMPL_EXPORT BASE_DECLARE_FEATURE(kUseMachVouchers);
#endif

namespace ipcz_driver {
class Envelope;
}

const size_t kChannelMessageAlignment = 8;

constexpr bool IsAlignedForChannelMessage(size_t n) {
  return n % kChannelMessageAlignment == 0;
}

// Interface to read and write arbitrary delimited messages over an underlying
// I/O channel, optionally transferring one or more platform handles in the
// process. A Channel serves as the driver transport for an ipcz connection.
//
// This class (and its subclasses) is generally not thread-safe. However, it
// allows concurrent calls to Write().
class MOJO_SYSTEM_IMPL_EXPORT Channel
    : public base::RefCountedThreadSafe<Channel> {
 public:
  static constexpr double kMetricSubsamplingProbability = 0.001;

  enum class DispatchBufferPolicy {
    // If the Channel is constructed in this mode, it will create and manage a
    // buffer that implementations should manipulate with GetReadBuffer() and
    // OnReadComplete().
    kManaged,

    // If the Channel is constructed in this mode, it will not create and
    // manage a buffer for the implementation. Instead, the implementation must
    // use its own buffer and pass spans of it to TryDispatchMessage().
    kUnmanaged,
  };

  struct Message;

  using MessagePtr = std::unique_ptr<Message>;
  using AlignedBuffer = base::HeapArray<char>;

  // A message to be written to a channel.
  struct MOJO_SYSTEM_IMPL_EXPORT Message {
    Message(const Message&) = delete;
    Message& operator=(const Message&) = delete;

    virtual ~Message() = default;

    // These values are sent in IpczHeader::experimental_v3 and must not
    // change. 0 was used by a removed legacy message format.
    enum class MessageType : uint16_t {
      // A normal message, carrying data and handles for ipcz.
      NORMAL = 1,

      // The UPGRADE_OFFER control message offers to upgrade the channel to
      // another side who has advertised support for an upgraded channel.
      UPGRADE_OFFER = 2,
      // The UPGRADE_ACCEPT control message is returned when an upgrade offer is
      // accepted.
      UPGRADE_ACCEPT = 3,
      // The UPGRADE_REJECT control message is returned when the receiver cannot
      // or chooses not to upgrade the channel.
      UPGRADE_REJECT = 4,
    };

#pragma pack(push, 1)
    // Header used for all messages.
    //
    // Note: This struct *must* be forward and backward compatible. Changes are
    // append-only, must add a new "struct {} vx" member, and code must be able
    // to deal with newer and older versions of this header.
    struct IpczHeader {
      // The size of this header in bytes. Used for versioning.
      uint16_t size;

      // Number of handles attached to the message, out-of-band from its data.
      // Always zero on Windows, where handles are serialized as inlined data.
      uint16_t num_handles;

      // Total size of this message in bytes. This is the size of this header
      // plus the size of any message data immediately following it.
      uint32_t num_bytes;

      struct {
        // When this header was created, relative to the reference of
        // base::TimeTicks().
        int64_t creation_timeticks_us;
      } v2;

#if BUILDFLAG(IS_ANDROID) || \
    (BUILDFLAG(IS_LINUX) && defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION))
      // On Android for each pair of connected ipcz::Node instances both sides
      // of the connection run the same version of code. Restricting this
      // extension of IpczHeader to Android allows to iterate on the wire format
      // without compatibility issues. Note: This is an exception from the
      // previous Note.
      // TODO(crbug.com/388531132#comment7): Clean up this wire format change
      // after the experiment concludes on Android.
      struct {
        // MessageType is used for facilitating 'channel upgrades'. After an
        // upgrade the channel can start receiving messages from multiple
        // 'notifiers'.
        MessageType message_type;

        // Used for dispatching messages in the same order as they were sent.
        // The initial message for the channel gets the sequence number equal to
        // 1. This is needed when multiple notifiers can wake up the channel to
        // provide a message. Two notifiers used in ChannelLinux are based on
        // AF_UNIX socket and eventfd. They are not ordered with respect to each
        // other.
        uint32_t channel_sequence_number;
      } experimental_v3;
#endif
    };
#pragma pack(pop)

    static constexpr size_t kMinIpczHeaderSize = offsetof(IpczHeader, v2);
    static bool IsAtLeastV2(const IpczHeader& header) {
      return header.size >= offsetof(IpczHeader, v2) + sizeof(header.v2);
    }

    // Whether the message holds its type and count. Used to support multiple
    // notifiers.
    static bool IsExperimentalV3(const IpczHeader& header);

    // Extracts the channel sequence number from the experimental_v3 part of the
    // message. Requires Channel::SupportsMultipleNotifiers().
    static uint32_t ExtractChannelSequenceNumber(const IpczHeader& header);

    // Sets the channel sequence number when multiple notifiers are supported,
    // otherwise no-op.
    static void SetChannelSequenceNumber(IpczHeader& header,
                                         uint32_t channel_sequence_number);

    // Extracts the message type from the experimental_v3 part of the message.
    static MessageType ExtractType(const IpczHeader& header);

    // Sets the message type when multiple notifiers are supported, otherwise
    // no-op.
    static void SetType(IpczHeader& header, MessageType message_type);

    // True for messages used in 'channel upgrade' protocol: offering, accepting
    // and rejecting channel upgrades.
    static bool IsExperimentalControlMessage(const IpczHeader& header);

    // Creates a message consisting of an IpczHeader followed by `data`, with
    // `handles` attached.
    static MessagePtr CreateIpczMessage(
        base::span<const uint8_t> data,
        std::vector<PlatformHandle> handles,
        Channel::Message::MessageType message_type,
        uint32_t channel_sequence_number);

    // Creates a message whose serialized contents are exactly `data`, without
    // any header added by the Channel.
    static MessagePtr CreateRawForFuzzing(base::span<const unsigned char> data);

    const void* data() const { return data_span().data(); }
    virtual base::span<const char> data_span() const = 0;

    size_t data_num_bytes() const { return size_; }

    // Whether any handles are attached to this message.
    virtual bool has_handles() const = 0;

    // Takes ownership of the handles attached to this message.
    virtual std::vector<PlatformHandleInTransit> TakeHandles() = 0;

   protected:
    Message() = default;

    // The size of the message. This is the portion of the message's data that
    // should be transmitted if the message is written to a channel. Includes
    // all headers and user payload.
    size_t size_ = 0;
  };

  // Error types which may be reported by a Channel instance to its delegate.
  enum class Error {
    // The remote end of the channel has been closed, either explicitly or
    // because the process which hosted it is gone.
    kDisconnected,

    // For connection-oriented channels (e.g. named pipes), an unexpected error
    // occurred during channel connection.
    kConnectionFailed,

    // Some incoming data failed validation, implying either a buggy or
    // compromised sender.
    kReceivedMalformedData,
  };

  // Delegate methods are called from the I/O task runner with which the Channel
  // was created (see Channel::Create).
  class MOJO_SYSTEM_IMPL_EXPORT Delegate {
   public:
    virtual ~Delegate() = default;

    // Notify of a received message. |payload| is not owned and must not be
    // retained. |handles| are transferred to the callee.
    virtual void OnChannelMessage(
        const void* payload,
        size_t payload_size,
        std::vector<PlatformHandle> handles,
        scoped_refptr<ipcz_driver::Envelope> envelope) = 0;

    // Notify that an error has occured and the Channel will cease operation.
    virtual void OnChannelError(Error error) = 0;

    // Notify that the Channel is about to be destroyed and will definitely not
    // call into the Delegate again.
    virtual void OnChannelDestroyed();
  };

  // Creates a new Channel around an |endpoint|, taking ownership of the
  // endpoint. All I/O on the endpoint will be performed on |io_task_runner|.
  // Note that ShutDown() MUST be called on the Channel some time before
  // |delegate| is destroyed, and |delegate| must outlive the Channel.
  static scoped_refptr<Channel> Create(
      Delegate* delegate,
      PlatformChannelEndpoint endpoint,
      scoped_refptr<base::SingleThreadTaskRunner> io_task_runner);

  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;

  // SupportsChannelUpgrade will return true if this channel is capable of being
  // upgraded.
  static bool SupportsChannelUpgrade();

  // Returns true if, in addition to SupportsChannelUpgrade(), an upgrade should
  // also be offered on channels connecting two non-broker nodes. In that case
  // both sides offer an upgrade for their outgoing direction.
  static bool SupportsChannelUpgradeBetweenNonBrokers();

  // OfferChannelUpgrade will inform this channel that it should offer an
  // upgrade to the remote.
  void OfferChannelUpgrade();

  // Request that the channel be shut down. This should always be called before
  // releasing the last reference to a Channel to ensure that it's cleaned up
  // on its I/O task runner's thread.
  //
  // Shutdown completes asynchronously on the I/O task runner, and the Delegate
  // may still be invoked until then. The Delegate is notified with
  // OnChannelDestroyed() once the Channel will not call into it again.
  void ShutDown();

  // Sets the process handle of the remote endpoint to which this Channel is
  // connected. If called at all, must be called only once, and before Start().
  void set_remote_process(base::Process remote_process) {
    DCHECK(!remote_process_.IsValid());
    remote_process_ = std::move(remote_process);
  }
  const base::Process& remote_process() const { return remote_process_; }

  // Begin processing I/O events. Delegate methods must only be invoked after
  // this call.
  virtual void Start() = 0;

  // Stop processing I/O events.
  virtual void ShutDownImpl() = 0;

  // Queues an outgoing message on the Channel. This message will either
  // eventually be written or will fail to write and trigger
  // Delegate::OnChannelError.
  virtual void Write(MessagePtr message) = 0;

  // A convenience wrapper around `Write()` for ipcz driver messages. This
  // writes a new NORMAL message to the Channel.
  void WriteNextIpczMessage(base::span<const uint8_t> data,
                            std::vector<PlatformHandle> platform_handles);

  // Causes the platform handle to leak when this channel is shut down instead
  // of closing it.
  virtual void LeakHandle() = 0;

  // On Apple platforms, returns whether the underlying receive port has the
  // MACH_PORT_IMPORTANCE_RECEIVER attribute, or std::nullopt if the port
  // attributes cannot be read. Always returns std::nullopt on other platforms.
  virtual std::optional<bool> IsImportanceReceiverForTesting() const;

  // Returns whether the experimental feature of multiple notifiers are
  // supported by the channel.
  static bool SupportsMultipleNotifiers();

  // Returns the next channel sequence number when packing the message for
  // sending. Always 0 for channels without support for multiple notifiers.
  uint32_t IncrementLastSentChannelSequenceNumber() {
    if (!SupportsMultipleNotifiers()) {
      return 0;
    }
    return last_sent_sequence_number_.fetch_add(1, std::memory_order_relaxed) +
           1;
  }

 protected:
  // Constructor for implementations to call. |delegate| should be passed from
  // Create(). |buffer_policy| should be specified by the implementation.
  explicit Channel(
      Delegate* delegate,
      DispatchBufferPolicy buffer_policy = DispatchBufferPolicy::kManaged);
  virtual ~Channel();

  Delegate* delegate() const { return delegate_; }

  // Called by the implementation when it wants somewhere to stick data.
  // `buffer_capacity` may be set by the caller to indicate the desired buffer
  // size. If 0, a sane default size will be used instead.
  //
  // Returns a buffer of that size which can be written to, or an empty span if
  // computing the size of the underlying allocation overflows.
  //
  // This should only be used with DispatchBufferPolicy::kManaged.
  base::span<char> GetReadBuffer(size_t buffer_capacity);

  // Called by the implementation when new data is available in the read
  // buffer. Returns false to indicate an error. Upon success,
  // |*next_read_size_hint| will be set to a recommended size for the next
  // read done by the implementation. This should only be used with
  // DispatchBufferPolicy::kManaged.
  bool OnReadComplete(size_t bytes_read, size_t* next_read_size_hint);

  // Called by the implementation to deserialize a message stored in |buffer|.
  // If the channel was created with DispatchBufferPolicy::kUnmanaged, the
  // implementation should call this directly. If it was created with kManaged,
  // OnReadComplete() will call this. |*size_hint| will be set to a recommended
  // size for the next read done by the implementation. If `received_handles` is
  // not null, the provided handles are taken as handles which accompanied the
  // bytes in `buffer`. Otherwise the implementation must make handles available
  // via GetReadPlatformHandlesForIpcz() as needed.
  enum class DispatchResult {
    // The message was dispatched and consumed. |size_hint| contains the size
    // of the message.
    kOK,
    // The message could not be deserialized because |buffer| does not contain
    // enough data. |size_hint| contains the amount of data missing. The missing
    // data is expected to be received in a subsequent message.
    kNotEnoughData,
    // The message has associated handles that were not transferred in this
    // message and should be received in a subsequent message.
    kMissingHandles,
    // An error occurred during processing.
    kError,
  };
  DispatchResult TryDispatchMessage(base::span<const char> buffer,
                                    size_t* size_hint);
  DispatchResult TryDispatchMessage(
      base::span<const char> buffer,
      std::optional<std::vector<PlatformHandle>> received_handles,
      scoped_refptr<ipcz_driver::Envelope> envelope,
      size_t* size_hint);

  // Called by the implementation when something goes horribly wrong. It is NOT
  // OK to call this synchronously from any public interface methods.
  void OnError(Error error);

  // Consumes exactly `num_handles` received handles and appends them to
  // `handles` before returning true. If the Channel doesn't have enough
  // unconsumed handles ready to satisfy this request, `handles` is unmodified
  // but this still returns true. If any kind of error condition is detected,
  // this returns false.
  virtual bool GetReadPlatformHandlesForIpcz(
      size_t num_handles,
      std::vector<PlatformHandle>& handles) = 0;

  // Handles a received control message. Returns |true| if the message is
  // accepted, or |false| otherwise.
  virtual bool OnControlMessage(Message::MessageType message_type,
                                const void* payload,
                                size_t payload_size,
                                std::vector<PlatformHandle> handles);

 protected:
  void RecordSentMessageMetricsSubsampled(size_t payload_size);

#if BUILDFLAG(IS_WIN)
  static bool IsRendererProcessForMetrics();
#endif

  // Take delayed messages with increasing message count one by one and dispatch
  // them until there is a new gap.
  bool DispatchDelayedMessages();

 private:
  friend class base::RefCountedThreadSafe<Channel>;

  // Records histograms counting sent messages per process type. Must be
  // subsampled.
  static void RecordSentMessageProcessType();

  // Used to store messaged for delayed dispatch. Such message reordering is
  // only needed when SupportsMultipleNotifiers() is true.
  struct DelayedMessage {
    DelayedMessage();
    ~DelayedMessage();
    DelayedMessage(DelayedMessage&&);
    DelayedMessage& operator=(DelayedMessage&&);

    std::vector<char> data;
    std::vector<PlatformHandle> handles;
    scoped_refptr<ipcz_driver::Envelope> envelope;
  };

  // Put the message away until it can be dispatched according to
  // |channel_sequence_number|.
  //
  // The v3 ipcz messages carry their auto-incremented "channel sequence
  // number". If a message arrives with a sequence number larger than the next
  // expected, it will be dispatched after all preceding sequence numbers
  // arrive.
  //
  // Note: The message reordering logic does not need additional synchronization
  // because messages are received on a single thread.
  void DelayMessage(uint32_t channel_sequence_number,
                    base::span<const char> data,
                    std::vector<PlatformHandle> handles,
                    scoped_refptr<ipcz_driver::Envelope> envelope);

  // Number of dispatched messages after restoring the order. Always 0 when
  // multiple notifiers are not supported.
  uint32_t dispatched_message_count_{0};

  // Maps channel_sequence_number received with the message to the message
  // contents for delayed dispatch. The assumption is that out-of-order
  // messages appear rarely, so most of the time this map is empty, and
  // occasionally it contains only a handful of elements.
  absl::flat_hash_map<uint32_t, DelayedMessage> delayed_messages_;

  // Atomically incremented counter during Write, for restoring message order on
  // the receiving side. The very first message sent for a channel gets the
  // sequence number equal to 1.
  std::atomic<uint32_t> last_sent_sequence_number_{0};

  class ReadBuffer;

  const raw_ptr<Delegate, AcrossTasksDanglingUntriaged> delegate_;
  const std::unique_ptr<ReadBuffer> read_buffer_;

  // Handle to the process on the other end of this Channel, iff known.
  base::Process remote_process_;

  FRIEND_TEST_ALL_PREFIXES(ChannelTest, IpczHeaderCompatibilityTest);
  FRIEND_TEST_ALL_PREFIXES(ChannelTest, TryDispatchMessageWithEnvelope);
};

}  // namespace mojo::core

#endif  // MOJO_CORE_CHANNEL_H_
