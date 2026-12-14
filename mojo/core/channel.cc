// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/core/channel.h"

#include <stddef.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/numerics/safe_math.h"
#include "base/process/current_process.h"
#include "base/rand_util.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/trace_event/typed_macros.h"
#include "build/build_config.h"
#include "mojo/core/configuration.h"
#include "mojo/core/embedder/features.h"
#include "mojo/core/ipcz_driver/envelope.h"

namespace mojo::core {

namespace {

// TODO(crbug.com/40824727): Consider asking the memory allocator for a suitable
// size.
constexpr int kGrowthFactor = 2;

const size_t kReadBufferSize = 4096;
const size_t kMaxUnusedReadBufferCapacity = 4096;

static_assert(alignof(std::max_align_t) >= kChannelMessageAlignment, "");
Channel::AlignedBuffer MakeAlignedBuffer(size_t size) {
  // Generic allocators (such as malloc) return a pointer that is suitably
  // aligned for storing any type of object with a fundamental alignment
  // requirement. Buffers have no additional alignment requirement beyond that.
  auto buffer = Channel::AlignedBuffer::Uninit(size);

  // Even though the allocator is configured in such a way that it crashes
  // rather than return nullptr, ASAN and friends don't know about that. This
  // CHECK() prevents Clusterfuzz from complaining. crbug.com/1180576.
  CHECK(buffer.data());
  return buffer;
}

// The type of message used by a Channel for messages which carry handles, or
// which are too large to fit in a TrivialMessage.
struct IpczMessage final : public Channel::Message {
  IpczMessage(base::span<const uint8_t> data,
              std::vector<PlatformHandle> handles,
              Channel::Message::MessageType message_type,
              uint32_t channel_sequence_number)
      : handles_(std::move(handles)) {
    size_ = sizeof(IpczHeader) + data.size();
    data_ = Channel::AlignedBuffer::Uninit(size_);

    IpczHeader& header = *reinterpret_cast<IpczHeader*>(data_.data());
    header.size = sizeof(IpczHeader);

    DCHECK_LE(handles_.size(), std::numeric_limits<uint16_t>::max());
    DCHECK_LE(size_, std::numeric_limits<uint32_t>::max());
    header.num_handles = static_cast<uint16_t>(handles_.size());
    header.num_bytes = static_cast<uint32_t>(size_);
    header.v2.creation_timeticks_us =
        (base::TimeTicks::Now() - base::TimeTicks()).InMicroseconds();
    if (Channel::SupportsMultipleNotifiers()) {
      Message::SetType(header, message_type);
      Message::SetChannelSequenceNumber(header, channel_sequence_number);
    }
    data_.subspan(sizeof(IpczHeader)).copy_prefix_from(base::as_chars(data));
  }

  // Constructs a message whose contents are exactly `raw_data`, without an
  // IpczHeader. Only used for fuzzing.
  explicit IpczMessage(base::span<const unsigned char> raw_data)
      : data_(Channel::AlignedBuffer::CopiedFrom(base::as_chars(raw_data))) {
    size_ = data_.size();
  }

  ~IpczMessage() override = default;

  // Channel::Message impl:
  base::span<const char> data_span() const override { return data_; }
  bool has_handles() const override { return !handles_.empty(); }
  std::vector<PlatformHandle> TakeHandles() override {
    return std::move(handles_);
  }

 private:
  Channel::AlignedBuffer data_;
  std::vector<PlatformHandle> handles_;
};

// A Message with fixed capacity for payload and no support for carrying
// handles. Allocated instead of IpczMessage for small messages to reduce the
// number of memory allocations.
struct TrivialMessage final : public Channel::Message {
  TrivialMessage(const TrivialMessage&) = delete;
  TrivialMessage& operator=(const TrivialMessage&) = delete;

  ~TrivialMessage() override = default;

  // TryConstruct should be used to build a TrivialMessage. Returns nullptr
  // if |data| is too large to fit.
  static Channel::MessagePtr TryConstruct(
      base::span<const uint8_t> data,
      Channel::Message::MessageType message_type,
      uint32_t message_count);

  // Channel::Message impl:
  base::span<const char> data_span() const override {
    return base::as_chars(base::span(trivial_data_));
  }
  bool has_handles() const override { return false; }
  std::vector<PlatformHandle> TakeHandles() override;

  // The choice of 248 as message size is to allow using the fullness of size
  // class in PartitionAlloc (256) minus the space that can be reserved for
  // MiraclePtr (8).
  static constexpr size_t kIntendedMessageSize = 248;

 private:
  TrivialMessage() = default;

  alignas(sizeof(void*)) uint8_t
      trivial_data_[kIntendedMessageSize - sizeof(Channel::Message)];

  static constexpr size_t kInternalCapacity = sizeof(trivial_data_);
};

static_assert(sizeof(TrivialMessage) == TrivialMessage::kIntendedMessageSize,
              "The TrivialMessage is of wrong size");

bool ShouldRecordSubsampledHistograms() {
  return base::ShouldRecordSubsampledMetric(
      Channel::kMetricSubsamplingProbability);
}

}  // namespace

#if BUILDFLAG(IS_ANDROID) || \
    (BUILDFLAG(IS_LINUX) && defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION))

namespace {

bool IsMessageTypeForUpgrade(Channel::Message::MessageType message_type) {
  using MessageType = Channel::Message::MessageType;
  switch (message_type) {
    case MessageType::UPGRADE_OFFER:
      [[fallthrough]];
    case MessageType::UPGRADE_ACCEPT:
      [[fallthrough]];
    case MessageType::UPGRADE_REJECT:
      return true;
    default:
      return false;
  }
}

}  // namespace

// static
bool Channel::SupportsMultipleNotifiers() {
  return true;
}

// static
bool Channel::Message::IsExperimentalV3(const IpczHeader& header) {
  if (!Channel::SupportsMultipleNotifiers()) {
    // Platforms without support for message sequencing pretend they do
    // not see the experimental_v3 part of the header.
    return false;
  }
  return header.size >=
         offsetof(IpczHeader, experimental_v3) + sizeof(header.experimental_v3);
}

// static
uint32_t Channel::Message::ExtractChannelSequenceNumber(
    const IpczHeader& header) {
  DCHECK(Channel::SupportsMultipleNotifiers());
  return header.experimental_v3.channel_sequence_number;
}

// static
void Channel::Message::SetChannelSequenceNumber(
    IpczHeader& header,
    uint32_t channel_sequence_number) {
  DCHECK(IsExperimentalV3(header));
  header.experimental_v3.channel_sequence_number = channel_sequence_number;
}

// static
Channel::Message::MessageType Channel::Message::ExtractType(
    const IpczHeader& header) {
  DCHECK(IsExperimentalV3(header));
  if (IsMessageTypeForUpgrade(header.experimental_v3.message_type)) {
    return header.experimental_v3.message_type;
  }
  // Clamp all other values to NORMAL to avoid later confusions from potentially
  // untrusted data.
  return Channel::Message::MessageType::NORMAL;
}

// static
void Channel::Message::SetType(IpczHeader& header, MessageType message_type) {
  header.experimental_v3.message_type = message_type;
}

#else   // BUILDFLAG(IS_ANDROID) || \
        //    (BUILDFLAG(IS_LINUX) && \
        //     defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION))

// static
bool Channel::SupportsMultipleNotifiers() {
  return false;
}

// static
bool Channel::Message::IsExperimentalV3(const IpczHeader& header) {
  return false;
}

// static
uint32_t Channel::Message::ExtractChannelSequenceNumber(
    const IpczHeader& header) {
  NOTREACHED();
}

// static
void Channel::Message::SetChannelSequenceNumber(IpczHeader& header,
                                                uint32_t message_count) {
  // No-op.
}

// static
Channel::Message::MessageType Channel::Message::ExtractType(
    const IpczHeader& header) {
  NOTREACHED();
}

// static
void Channel::Message::SetType(IpczHeader& header, MessageType message_type) {
  // No-op.
}
#endif  // BUILDFLAG(IS_ANDROID) || \
        //    (BUILDFLAG(IS_LINUX) && \
        //     defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION))

// static
bool Channel::Message::IsExperimentalControlMessage(const IpczHeader& header) {
  if (!IsExperimentalV3(header)) {
    return false;
  }
  return (ExtractType(header) != MessageType::NORMAL);
}

// static
Channel::MessagePtr Channel::Message::CreateIpczMessage(
    base::span<const uint8_t> data,
    std::vector<PlatformHandle> handles,
    Channel::Message::MessageType message_type,
    uint32_t channel_sequence_number) {
  if (handles.size() == 0) {
    auto msg = TrivialMessage::TryConstruct(data, message_type,
                                            channel_sequence_number);
    if (msg) {
      return msg;
    }
  }
  return std::make_unique<IpczMessage>(data, std::move(handles), message_type,
                                       channel_sequence_number);
}

// static
Channel::MessagePtr Channel::Message::CreateRawForFuzzing(
    base::span<const unsigned char> data) {
  return std::make_unique<IpczMessage>(data);
}

// static
Channel::MessagePtr TrivialMessage::TryConstruct(
    base::span<const uint8_t> data,
    Channel::Message::MessageType message_type,
    uint32_t channel_sequence_number) {
  const size_t header_size = sizeof(IpczHeader);

  size_t size = header_size + data.size();
  DCHECK(base::IsValueInRangeForNumericType<uint32_t>(size));
  if (size > kInternalCapacity) {
    return nullptr;
  }

  auto message = base::WrapUnique(new TrivialMessage);
  std::ranges::fill(base::span(message->trivial_data_).first(header_size), 0);

  IpczHeader& header = *reinterpret_cast<IpczHeader*>(message->trivial_data_);
  header.size = sizeof(IpczHeader);
  header.num_handles = 0;
  header.num_bytes = size;
  header.v2.creation_timeticks_us =
      (base::TimeTicks::Now() - base::TimeTicks()).InMicroseconds();
  Message::SetType(header, message_type);
  Message::SetChannelSequenceNumber(header, channel_sequence_number);
  message->size_ = size;
  base::span(message->trivial_data_)
      .subspan(sizeof(IpczHeader))
      .copy_prefix_from(data);
  return message;
}

std::vector<PlatformHandle> TrivialMessage::TakeHandles() {
  return std::vector<PlatformHandle>();
}

// Helper class for managing a Channel's read buffer allocations. This maintains
// a single contiguous buffer with the layout:
//
//   [discarded bytes][occupied bytes][unoccupied bytes]
//
// The Reserve() method ensures that a certain capacity of unoccupied bytes are
// available. It does not claim that capacity and only allocates new capacity
// when strictly necessary.
//
// Claim() marks unoccupied bytes as occupied.
//
// Discard() marks occupied bytes as discarded, signifying that their contents
// can be forgotten or overwritten.
//
// Realign() moves occupied bytes to the front of the buffer so that those
// occupied bytes are properly aligned.
//
// The most common Channel behavior in practice should result in very few
// allocations and copies, as memory is claimed and discarded shortly after
// being reserved, and future reservations will immediately reuse discarded
// memory.
class Channel::ReadBuffer {
 public:
  ReadBuffer() {
    size_ = kReadBufferSize;
    data_ = MakeAlignedBuffer(size_);
  }

  ReadBuffer(const ReadBuffer&) = delete;
  ReadBuffer& operator=(const ReadBuffer&) = delete;

  ~ReadBuffer() { DCHECK(data_.data()); }

  const char* occupied_bytes() const {
    return data_.subspan(num_discarded_bytes_).data();
  }

  size_t num_occupied_bytes() const {
    return num_occupied_bytes_ - num_discarded_bytes_;
  }

  // Ensures the ReadBuffer has enough contiguous space allocated to hold
  // |num_bytes| more bytes, and returns that space. If computing the new size
  // overflows, returns an empty span.
  base::span<char> Reserve(size_t num_bytes) {
    const auto new_size = base::CheckAdd(num_bytes, size_);
    if (!new_size.IsValid()) {
      return {};
    }
    if (num_occupied_bytes_ + num_bytes > size_) {
      size_ = std::max(static_cast<size_t>(size_ * kGrowthFactor),
                       num_occupied_bytes_ + num_bytes);
      AlignedBuffer new_data = MakeAlignedBuffer(size_);
      new_data.copy_prefix_from(data_.first(num_occupied_bytes_));
      data_ = std::move(new_data);
    }

    return data_.subspan(num_occupied_bytes_, num_bytes);
  }

  // Marks the first |num_bytes| unoccupied bytes as occupied.
  void Claim(size_t num_bytes) {
    DCHECK_LE(num_occupied_bytes_ + num_bytes, size_);
    num_occupied_bytes_ += num_bytes;
  }

  // Marks the first |num_bytes| occupied bytes as discarded. This may result in
  // shrinkage of the internal buffer, and it is not safe to assume the result
  // of a previous Reserve() call is still valid after this.
  void Discard(size_t num_bytes) {
    DCHECK_LE(num_discarded_bytes_ + num_bytes, num_occupied_bytes_);
    num_discarded_bytes_ += num_bytes;

    if (num_discarded_bytes_ == num_occupied_bytes_) {
      // We can just reuse the buffer from the beginning in this common case.
      num_discarded_bytes_ = 0;
      num_occupied_bytes_ = 0;
    }

    if (num_discarded_bytes_ > kMaxUnusedReadBufferCapacity) {
      // In the uncommon case that we have a lot of discarded data at the
      // front of the buffer, simply move remaining data to a smaller buffer.
      size_t num_preserved_bytes = num_occupied_bytes_ - num_discarded_bytes_;
      size_ = std::max(num_preserved_bytes, kReadBufferSize);
      AlignedBuffer new_data = MakeAlignedBuffer(size_);
      new_data.copy_prefix_from(
          data_.subspan(num_discarded_bytes_, num_preserved_bytes));
      data_ = std::move(new_data);
      num_discarded_bytes_ = 0;
      num_occupied_bytes_ = num_preserved_bytes;
    }

    if (num_occupied_bytes_ == 0 && size_ > kMaxUnusedReadBufferCapacity) {
      // Opportunistically shrink the read buffer back down to a small size if
      // it's grown very large. We only do this if there are no remaining
      // unconsumed bytes in the buffer to avoid copies in most the common
      // cases.
      size_ = kMaxUnusedReadBufferCapacity;
      data_ = MakeAlignedBuffer(size_);
    }
  }

  void Realign() {
    size_t num_bytes = num_occupied_bytes();
    auto new_data = MakeAlignedBuffer(data_.size());
    new_data.copy_prefix_from(data_.subspan(num_discarded_bytes_, num_bytes));
    data_ = std::move(new_data);
    num_discarded_bytes_ = 0;
    num_occupied_bytes_ = num_bytes;
  }

 private:
  AlignedBuffer data_;

  // The total size of the allocated buffer.
  size_t size_ = 0;

  // The number of discarded bytes at the beginning of the allocated buffer.
  size_t num_discarded_bytes_ = 0;

  // The total number of occupied bytes, including discarded bytes.
  size_t num_occupied_bytes_ = 0;
};

void Channel::Delegate::OnChannelDestroyed() {}

Channel::Channel(Delegate* delegate, DispatchBufferPolicy buffer_policy)
    : delegate_(delegate),
      read_buffer_(buffer_policy == DispatchBufferPolicy::kManaged
                       ? new ReadBuffer
                       : nullptr) {
  DCHECK(delegate_);
  DETACH_FROM_SEQUENCE(io_sequence_checker_);
}

Channel::~Channel() {
  delegate_->OnChannelDestroyed();
}

void Channel::ShutDown() {
  ShutDownImpl();
  // `delegate_` is left intact so the Channel can notify it once it's finally
  // being destroyed.
}

void Channel::WriteNextIpczMessage(
    base::span<const uint8_t> data,
    std::vector<PlatformHandle> platform_handles) {
  Write(Message::CreateIpczMessage(data, std::move(platform_handles),
                                   Message::MessageType::NORMAL,
                                   IncrementLastSentChannelSequenceNumber()));
}

std::optional<bool> Channel::IsImportanceReceiverForTesting() const {
  return std::nullopt;
}

base::span<char> Channel::GetReadBuffer(size_t buffer_capacity) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(io_sequence_checker_);
  DCHECK(read_buffer_);
  if (!buffer_capacity) {
    buffer_capacity = kReadBufferSize;
  }
  return read_buffer_->Reserve(buffer_capacity);
}

bool Channel::OnReadComplete(size_t bytes_read, size_t* next_read_size_hint) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(io_sequence_checker_);
  DCHECK(read_buffer_);
  *next_read_size_hint = kReadBufferSize;
  read_buffer_->Claim(bytes_read);

  const size_t header_size = sizeof(Message::IpczHeader);

  while (read_buffer_->num_occupied_bytes() >= header_size) {
    // Ensure the occupied data is properly aligned. If it isn't, a SIGBUS could
    // happen on architectures that don't allow misaligned words access (i.e.
    // anything other than x86). Only re-align when necessary to avoid copies.
    if (!IsAlignedForChannelMessage(
            reinterpret_cast<uintptr_t>(read_buffer_->occupied_bytes()))) {
      read_buffer_->Realign();
    }

    DispatchResult result = TryDispatchMessage(
        UNSAFE_TODO(base::span(base::unchecked, read_buffer_->occupied_bytes(),
                               read_buffer_->num_occupied_bytes())),
        next_read_size_hint);
    if (result == DispatchResult::kOK) {
      read_buffer_->Discard(*next_read_size_hint);
      *next_read_size_hint = 0;

      if (!DispatchDelayedMessages()) {
        return false;
      }
    } else if (result == DispatchResult::kNotEnoughData ||
               result == DispatchResult::kMissingHandles) {
      return true;
    } else if (result == DispatchResult::kError) {
      return false;
    }
  }
  return true;
}

Channel::DispatchResult Channel::TryDispatchMessage(
    base::span<const char> buffer,
    size_t* size_hint) {
  return TryDispatchMessage(buffer, std::nullopt, nullptr, size_hint);
}

Channel::DispatchResult Channel::TryDispatchMessage(
    base::span<const char> buffer,
    std::optional<std::vector<PlatformHandle>> received_handles,
    scoped_refptr<ipcz_driver::Envelope> envelope,
    size_t* size_hint) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(io_sequence_checker_);
  TRACE_EVENT(TRACE_DISABLED_BY_DEFAULT("toplevel.ipc"),
              "Mojo dispatch message");
  // This has already been validated.
  DCHECK_GE(buffer.size(), Message::kMinIpczHeaderSize);

  const auto& header =
      *reinterpret_cast<const Message::IpczHeader*>(buffer.data());
  const size_t header_size = header.size;
  const size_t num_bytes = header.num_bytes;
  const size_t num_handles = header.num_handles;
  if (header_size < Message::kMinIpczHeaderSize || num_bytes < header_size) {
    return DispatchResult::kError;
  }

  if (buffer.size() < num_bytes) {
    *size_hint = num_bytes - buffer.size();
    return DispatchResult::kNotEnoughData;
  }

  std::vector<PlatformHandle> handles;
  if (num_handles > 0) {
    if (received_handles) {
      handles = std::move(*received_handles);
    } else if (!GetReadPlatformHandlesForIpcz(num_handles, handles)) {
      return DispatchResult::kError;
    }

    if (handles.size() < num_handles) {
      return DispatchResult::kMissingHandles;
    }
  }

  if (ShouldRecordSubsampledHistograms() && Message::IsAtLeastV2(header)) {
    base::TimeTicks creation_time =
        base::TimeTicks() + base::Microseconds(header.v2.creation_timeticks_us);
    UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
        "Mojo.Channel.WriteToReadLatencyUs",
        base::TimeTicks::Now() - creation_time, base::Microseconds(1),
        base::Seconds(1), 100);
  }

  auto data = buffer.first(num_bytes).subspan(header_size);

  // If a v3 message arrives earlier than it should, according to
  // |dispatched_message_count_|, delay dispatching it.
  // Note: On Android all messages are IsExperimentalV3(), independent of the
  // Finch state. On other platforms messages are not v3 (except for fuzzing
  // on Linux).
  if (Message::IsExperimentalV3(header)) {
    uint32_t sequence_number = Message::ExtractChannelSequenceNumber(header);
    if (sequence_number <= dispatched_message_count_) {
      return DispatchResult::kError;
    }
    if (sequence_number != dispatched_message_count_ + 1) {
      DelayMessage(sequence_number, buffer.first(num_bytes), std::move(handles),
                   std::move(envelope));
      *size_hint = num_bytes;
      return DispatchResult::kOK;
    }
    dispatched_message_count_ = sequence_number;
  }

  // Handle the message.
  if (Message::IsExperimentalControlMessage(header)) {
    // Note: IsExperimentalControlMessage() implies IsExperimentalV3().
#if !defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
    // Let fuzzers go further without crashing.
    CHECK(SupportsChannelUpgrade()) << "Cannot handle control messages";
#endif
    if (!OnControlMessage(Message::ExtractType(header), data.data(),
                          data.size(), std::move(handles))) {
      return DispatchResult::kError;
    }
  } else {
    delegate_->OnChannelMessage(data.data(), data.size(), std::move(handles),
                                std::move(envelope));
  }
  *size_hint = num_bytes;
  return DispatchResult::kOK;
}

void Channel::OnError(Error error) {
  delegate_->OnChannelError(error);
}

bool Channel::OnControlMessage(Message::MessageType message_type,
                               const void* payload,
                               size_t payload_size,
                               std::vector<PlatformHandle> handles) {
  return false;
}

// Currently only CrOs, Linux, and Android support upgrades.
#if !(BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID))
// static
MOJO_SYSTEM_IMPL_EXPORT bool Channel::SupportsChannelUpgrade() {
  return false;
}

// static
MOJO_SYSTEM_IMPL_EXPORT bool
Channel::SupportsChannelUpgradeBetweenNonBrokers() {
  return false;
}

MOJO_SYSTEM_IMPL_EXPORT void Channel::OfferChannelUpgrade() {
  NOTREACHED();
}
#endif

void Channel::RecordSentMessageMetricsSubsampled(size_t payload_size) {
  if (ShouldRecordSubsampledHistograms()) {
    UMA_HISTOGRAM_COUNTS_100000("Mojo.Channel.WriteMessageSize", payload_size);
    RecordSentMessageProcessType();
  }
}

bool Channel::DispatchDelayedMessages() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(io_sequence_checker_);
  if (!SupportsMultipleNotifiers()) {
    return true;
  }
  while (true) {
    auto it = delayed_messages_.find(dispatched_message_count_ + 1);
    if (it == delayed_messages_.end()) {
      return true;
    }

    DelayedMessage delayed_message = std::move(it->second);
    delayed_messages_.erase(it);
    dispatched_message_count_++;
    const auto& header =
        *UNSAFE_TODO(reinterpret_cast<const Message::IpczHeader*>(
            delayed_message.data.data()));
    auto data =
        base::span<const char>(delayed_message.data).subspan(header.size);

    if (Message::IsExperimentalControlMessage(header)) {
      DCHECK(Message::IsExperimentalV3(header));
      if (!OnControlMessage(Message::ExtractType(header), data.data(),
                            data.size(), std::move(delayed_message.handles))) {
        return false;
      }
    } else {
      delegate_->OnChannelMessage(data.data(), data.size(),
                                  std::move(delayed_message.handles),
                                  std::move(delayed_message.envelope));
    }
  }
}

void Channel::ClearDelayedMessagesOnIOThread() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(io_sequence_checker_);
  delayed_messages_.clear();
}

Channel::DelayedMessage::DelayedMessage() = default;
Channel::DelayedMessage::~DelayedMessage() = default;
Channel::DelayedMessage::DelayedMessage(DelayedMessage&&) = default;
Channel::DelayedMessage& Channel::DelayedMessage::operator=(DelayedMessage&&) =
    default;

void Channel::DelayMessage(uint32_t channel_sequence_number,
                           base::span<const char> data,
                           std::vector<PlatformHandle> handles,
                           scoped_refptr<ipcz_driver::Envelope> envelope) {
  DelayedMessage delayed_message;
  delayed_message.data.assign(data.begin(), data.end());
  delayed_message.handles = std::move(handles);
  delayed_message.envelope = std::move(envelope);
  delayed_messages_.emplace(channel_sequence_number,
                            std::move(delayed_message));
}

// static
void Channel::RecordSentMessageProcessType() {
  UMA_HISTOGRAM_ENUMERATION(
      "Mojo.Channel.WriteSendMessageProcessType",
      base::CurrentProcess::GetInstance().GetShortType({}));
}

}  // namespace mojo::core
