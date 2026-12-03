// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"

#include <bsm/libbsm.h>
#include <mach/mach.h>
#include <mach/message.h>
#include <mach/notify.h>
#include <servers/bootstrap.h>
#include <unistd.h>

#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/scoped_mach_port.h"
#include "base/containers/buffer_iterator.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/unguessable_token.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_wire_format.h"
#include "chrome/browser/browser_actuator/local_actuation/peer_verifier.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

constexpr std::string_view kCallerPlist = "<plist>caller</plist>";
constexpr uint8_t kChromePlist[] = {'<', 'p', 'l', 'i', 's', 't', '>'};

struct MachClientResult {
  // Unset if the step was not reached.
  std::optional<mach_msg_return_t> send_result;
  std::optional<mach_msg_return_t> receive_result;
  mach_msg_id_t msgh_id = 0;
  uint32_t protocol_version = 0;
  std::string chrome_info_plist;
  std::optional<LocalActuationResponse> response;
};

struct RawMachRequest {
  bool attach_reply_port = true;
  base::HeapArray<uint8_t> message;
};

MachClientResult SendRawMachRequest(mach_port_t service_port,
                                    RawMachRequest raw) {
  MachClientResult result;
  if (raw.message.size() < sizeof(mach_msg_header_t)) {
    ADD_FAILURE() << "RawMachRequest message smaller than mach_msg_header_t: "
                  << raw.message.size();
    return result;
  }

  auto* header = base::BufferIterator<uint8_t>(raw.message.as_span())
                     .MutableObject<mach_msg_header_t>();
  header->msgh_remote_port = service_port;

  base::apple::ScopedMachReceiveRight reply_port;
  if (raw.attach_reply_port) {
    kern_return_t kr = mach_port_allocate(
        mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
        base::apple::ScopedMachReceiveRight::Receiver(reply_port).get());
    if (kr != KERN_SUCCESS) {
      ADD_FAILURE() << "mach_port_allocate failed: " << kr;
      return result;
    }
    header->msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    header->msgh_local_port = reply_port.get();
  } else {
    header->msgh_bits = MACH_MSGH_BITS_REMOTE(MACH_MSG_TYPE_COPY_SEND);
    header->msgh_local_port = MACH_PORT_NULL;
  }

  result.send_result =
      mach_msg(header, MACH_SEND_MSG, header->msgh_size, 0, MACH_PORT_NULL,
               MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  if (result.send_result != MACH_MSG_SUCCESS || !raw.attach_reply_port) {
    return result;
  }

  auto reply = base::HeapArray<uint8_t>::WithSize(
      kLocalActuationMaxMessageSize + sizeof(mach_msg_max_trailer_t));
  auto* reply_header = base::BufferIterator<uint8_t>(reply.as_span())
                           .MutableObject<mach_msg_header_t>();
  reply_header->msgh_size = reply.size();
  reply_header->msgh_local_port = reply_port.get();
  result.receive_result =
      mach_msg(reply_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, reply.size(),
               reply_port.get(),
               base::checked_cast<mach_msg_timeout_t>(
                   TestTimeouts::action_timeout().InMilliseconds()),
               MACH_PORT_NULL);
  if (result.receive_result != MACH_MSG_SUCCESS) {
    return result;
  }

  result.msgh_id = reply_header->msgh_id;
  if (result.msgh_id != kLocalActuationReplyMsgId ||
      reply_header->msgh_size < sizeof(mach_msg_header_t) ||
      reply_header->msgh_size > reply.size()) {
    return result;
  }

  std::optional<ParsedLocalActuationMessage> parsed =
      ParseLocalActuationWireBody(reply.first(reply_header->msgh_size)
                                      .subspan(sizeof(mach_msg_header_t)));
  if (!parsed.has_value()) {
    ADD_FAILURE() << "Malformed reply wire body";
    return result;
  }

  result.protocol_version = kLocalActuationProtocolVersion;
  result.chrome_info_plist.assign(parsed->info_plist.begin(),
                                  parsed->info_plist.end());
  LocalActuationResponse response;
  if (response.ParseFromArray(parsed->payload.data(), parsed->payload.size())) {
    result.response = std::move(response);
  } else {
    ADD_FAILURE() << "Failed to parse LocalActuationResponse";
  }
  return result;
}

MachClientResult SendRawMachRequestOnThreadPool(mach_port_t service_port,
                                                RawMachRequest raw) {
  base::test::TestFuture<MachClientResult> future;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&SendRawMachRequest, service_port, std::move(raw)),
      future.GetCallback());
  return future.Take();
}

MachClientResult SendLocalActuationRequestOnThreadPool(
    mach_port_t service_port,
    std::string_view caller_info_plist,
    const LocalActuationRequest& request) {
  std::string serialized;
  if (!request.SerializeToString(&serialized)) {
    ADD_FAILURE() << "Failed to serialize LocalActuationRequest";
    return {};
  }
  RawMachRequest raw;
  raw.message = BuildLocalActuationWireMessage(
      kLocalActuationRequestMsgId, base::as_byte_span(caller_info_plist),
      base::as_byte_span(serialized));
  if (raw.message.empty()) {
    ADD_FAILURE() << "Failed to frame LocalActuationRequest";
    return {};
  }
  return SendRawMachRequestOnThreadPool(service_port, std::move(raw));
}

std::vector<uint8_t> Serialize(const LocalActuationRequest& request) {
  std::string bytes;
  EXPECT_TRUE(request.SerializeToString(&bytes));
  return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

LocalActuationRequest MakeHello() {
  LocalActuationRequest request;
  request.mutable_hello();
  return request;
}

// Records calls to `FakePeerVerifier::Verify()`. The test owns it, so it
// outlives the server and the verifier.
class VerifyLog {
 public:
  void Record(pid_t pid, base::span<const uint8_t> info_plist) {
    base::AutoLock lock(lock_);
    ++calls_;
    last_pid_ = pid;
    last_plist_.assign(info_plist.begin(), info_plist.end());
  }

  int calls() const {
    base::AutoLock lock(lock_);
    return calls_;
  }
  pid_t last_pid() const {
    base::AutoLock lock(lock_);
    return last_pid_;
  }
  std::string last_plist() const {
    base::AutoLock lock(lock_);
    return last_plist_;
  }

 private:
  mutable base::Lock lock_;
  int calls_ GUARDED_BY(lock_) = 0;
  pid_t last_pid_ GUARDED_BY(lock_) = 0;
  std::string last_plist_ GUARDED_BY(lock_);
};

class FakePeerVerifier : public PeerVerifier {
 public:
  FakePeerVerifier(VerifyLog& log, bool accepts)
      : log_(log), accepts_(accepts) {}

  bool Verify(audit_token_t audit_token,
              base::span<const uint8_t> info_plist) const override {
    log_->Record(audit_token_to_pid(audit_token), info_plist);
    return accepts_;
  }

 private:
  const raw_ref<VerifyLog> log_;
  const bool accepts_;
};

// Records requests and answers each one immediately with a `HelloResponse`.
class TestRequestReceiver {
 public:
  MachRequestServer::RequestCallback GetCallback() {
    return base::BindRepeating(&TestRequestReceiver::OnRequest,
                               base::Unretained(this));
  }

  void OnRequest(LocalActuationRequest request,
                 MachRequestServer::ReplyCallback reply) {
    EXPECT_TRUE(owning_sequence_->RunsTasksInCurrentSequence());
    requests_.push_back(std::move(request));
    LocalActuationResponse response;
    response.mutable_hello();
    std::move(reply).Run(std::move(response));
  }

  const std::vector<LocalActuationRequest>& requests() const {
    return requests_;
  }

 private:
  const scoped_refptr<base::SequencedTaskRunner> owning_sequence_ =
      base::SequencedTaskRunner::GetCurrentDefault();
  std::vector<LocalActuationRequest> requests_;
};

class MachRequestServerTest : public testing::Test {
 protected:
  // Each test registers its own name.
  static std::string UniqueBootstrapName() {
    return base::StrCat({"org.chromium.local-actuation.test.",
                         base::UnguessableToken::Create().ToString()});
  }

  std::unique_ptr<MachRequestServer> CreateServer(TestRequestReceiver& receiver,
                                                  bool verifier_accepts) {
    return MachRequestServer::CreateForTesting(
        bootstrap_name_,
        std::make_unique<FakePeerVerifier>(verify_log_, verifier_accepts),
        base::SequencedTaskRunner::GetCurrentDefault(), receiver.GetCallback(),
        std::vector<uint8_t>(std::begin(kChromePlist), std::end(kChromePlist)));
  }

  // Creates `server_`; returns false if that failed.
  bool StartServer(bool verifier_accepts) {
    server_ = CreateServer(receiver_, verifier_accepts);
    return !!server_;
  }

  // Looks the service up the way a client would.
  mach_port_t LookUpService() {
    if (!service_port_.is_valid()) {
      kern_return_t kr = bootstrap_look_up(
          bootstrap_port, bootstrap_name_.c_str(),
          base::apple::ScopedMachSendRight::Receiver(service_port_).get());
      EXPECT_EQ(kr, KERN_SUCCESS);
    }
    return service_port_.get();
  }

  MachClientResult SendRaw(RawMachRequest raw) {
    return SendRawMachRequestOnThreadPool(LookUpService(), std::move(raw));
  }

  MachClientResult SendHello() {
    return SendLocalActuationRequestOnThreadPool(LookUpService(), kCallerPlist,
                                                 MakeHello());
  }

  base::test::TaskEnvironment task_environment_;
  const std::string bootstrap_name_ = UniqueBootstrapName();
  TestRequestReceiver receiver_;
  VerifyLog verify_log_;
  std::unique_ptr<MachRequestServer> server_;
  base::apple::ScopedMachSendRight service_port_;
};

TEST_F(MachRequestServerTest, HelloFromAcceptedPeerIsAnswered) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));

  MachClientResult result = SendHello();

  ASSERT_EQ(result.send_result, MACH_MSG_SUCCESS);
  ASSERT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, kLocalActuationReplyMsgId);
  EXPECT_EQ(result.protocol_version, kLocalActuationProtocolVersion);
  EXPECT_EQ(result.chrome_info_plist,
            std::string(std::begin(kChromePlist), std::end(kChromePlist)));
  ASSERT_TRUE(result.response.has_value());
  EXPECT_EQ(result.response->result_case(), LocalActuationResponse::kHello);

  // The verifier saw this process and the plist from the message.
  EXPECT_EQ(verify_log_.calls(), 1);
  EXPECT_EQ(verify_log_.last_pid(), getpid());
  EXPECT_EQ(verify_log_.last_plist(), kCallerPlist);

  // `on_request` ran with the parsed `HelloRequest`.
  ASSERT_EQ(receiver_.requests().size(), 1u);
  EXPECT_EQ(receiver_.requests()[0].request_case(),
            LocalActuationRequest::kHello);
}

TEST_F(MachRequestServerTest, RejectedPeerGetsNoReply) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/false));

  // Invalid protobuf bytes (`0xff`) from a verified peer would draw an `Error`
  // reply; a rejected peer gets no reply and `on_request` does not run.
  const uint8_t invalid_proto[] = {0xff, 0xff, 0xff, 0xff};
  RawMachRequest raw;
  raw.message = BuildLocalActuationWireMessage(kLocalActuationRequestMsgId,
                                               base::as_byte_span(kCallerPlist),
                                               invalid_proto);
  MachClientResult result = SendRaw(std::move(raw));

  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
  EXPECT_TRUE(result.chrome_info_plist.empty());
  EXPECT_FALSE(result.response.has_value());
  EXPECT_EQ(verify_log_.calls(), 1);
  EXPECT_TRUE(receiver_.requests().empty());
}

TEST_F(MachRequestServerTest, MalformedMessagesAreDroppedWithoutReply) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));
  const auto plist = base::as_byte_span(kCallerPlist);
  const std::vector<uint8_t> hello = Serialize(MakeHello());

  // No reply port (one-way); the round trips below show it was handled first.
  {
    RawMachRequest raw;
    raw.attach_reply_port = false;
    raw.message = BuildLocalActuationWireMessage(kLocalActuationRequestMsgId,
                                                 plist, hello);
    MachClientResult result = SendRaw(std::move(raw));
    EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
    EXPECT_FALSE(result.response.has_value());
  }

  // Wrong message id.
  {
    RawMachRequest raw;
    raw.message =
        BuildLocalActuationWireMessage(kLocalActuationReplyMsgId, plist, hello);
    MachClientResult result = SendRaw(std::move(raw));
    EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
    EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
    EXPECT_FALSE(result.response.has_value());
  }

  // Too short to hold the 12-byte fixed wire header.
  {
    RawMachRequest raw;
    raw.message =
        base::HeapArray<uint8_t>::WithSize(sizeof(mach_msg_header_t) + 8);
    auto* header = base::BufferIterator<uint8_t>(raw.message.as_span())
                       .MutableObject<mach_msg_header_t>();
    header->msgh_size = raw.message.size();
    header->msgh_id = kLocalActuationRequestMsgId;
    MachClientResult result = SendRaw(std::move(raw));
    EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
    EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
    EXPECT_FALSE(result.response.has_value());
  }

  // Invalid wire body (`info_plist_len == 0`; byte-level boundary cases are
  // covered in `LocalActuationWireFormatTest`).
  {
    RawMachRequest raw;
    raw.message = BuildLocalActuationWireMessage(kLocalActuationRequestMsgId,
                                                 plist, hello);
    raw.message.as_span().subspan<sizeof(mach_msg_header_t) + 4, 4>().copy_from(
        base::U32ToNativeEndian(0u));
    MachClientResult result = SendRaw(std::move(raw));
    EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
    EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
    EXPECT_FALSE(result.response.has_value());
  }

  // None of these structural failures reached the verifier or `on_request`.
  EXPECT_EQ(verify_log_.calls(), 0);
  EXPECT_TRUE(receiver_.requests().empty());

  // The server still works afterwards.
  MachClientResult ok = SendHello();
  ASSERT_TRUE(ok.response.has_value());
  EXPECT_EQ(ok.response->result_case(), LocalActuationResponse::kHello);
}

TEST_F(MachRequestServerTest,
       InvalidPayloadOrMissingMethodFromAcceptedPeerGetsErrorReply) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));

  // Unparsable protobuf bytes from a verified peer get `INVALID_REQUEST`.
  {
    const uint8_t invalid_proto[] = {0xff, 0xff, 0xff, 0xff};
    RawMachRequest raw;
    raw.message = BuildLocalActuationWireMessage(
        kLocalActuationRequestMsgId, base::as_byte_span(kCallerPlist),
        invalid_proto);
    MachClientResult result = SendRaw(std::move(raw));
    EXPECT_EQ(result.msgh_id, kLocalActuationReplyMsgId);
    ASSERT_TRUE(result.response.has_value());
    ASSERT_EQ(result.response->result_case(), LocalActuationResponse::kError);
    EXPECT_EQ(result.response->error(),
              LocalActuationResponse::INVALID_REQUEST);
    EXPECT_FALSE(result.chrome_info_plist.empty());
  }

  // Empty `LocalActuationRequest` (`REQUEST_NOT_SET`) gets
  // `UNSUPPORTED_REQUEST`.
  {
    LocalActuationRequest empty_request;
    MachClientResult result = SendLocalActuationRequestOnThreadPool(
        LookUpService(), kCallerPlist, empty_request);
    EXPECT_EQ(result.msgh_id, kLocalActuationReplyMsgId);
    ASSERT_TRUE(result.response.has_value());
    ASSERT_EQ(result.response->result_case(), LocalActuationResponse::kError);
    EXPECT_EQ(result.response->error(),
              LocalActuationResponse::UNSUPPORTED_REQUEST);
    EXPECT_FALSE(result.chrome_info_plist.empty());
  }

  EXPECT_TRUE(receiver_.requests().empty());
}

TEST_F(MachRequestServerTest, UnsupportedVersionIsDroppedBeforeVerification) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));

  // Non-v1 messages are dropped without calling `PeerVerifier::Verify()` or
  // sending an `Error` reply.
  const uint8_t invalid_proto[] = {0xff, 0xff, 0xff, 0xff};
  RawMachRequest raw;
  raw.message = BuildLocalActuationWireMessage(kLocalActuationRequestMsgId,
                                               base::as_byte_span(kCallerPlist),
                                               invalid_proto);
  raw.message.as_span().subspan<sizeof(mach_msg_header_t), 4>().copy_from(
      base::U32ToNativeEndian(2u));
  MachClientResult result = SendRaw(std::move(raw));

  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
  EXPECT_TRUE(result.chrome_info_plist.empty());
  EXPECT_FALSE(result.response.has_value());
  EXPECT_EQ(verify_log_.calls(), 0);
  EXPECT_TRUE(receiver_.requests().empty());
}

TEST_F(MachRequestServerTest, CreateFailsWhenNameIsTaken) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));

  TestRequestReceiver other_receiver;
  EXPECT_FALSE(CreateServer(other_receiver, /*verifier_accepts=*/true));

  // The first server is unaffected.
  MachClientResult result = SendHello();
  ASSERT_TRUE(result.response.has_value());
  EXPECT_EQ(result.response->result_case(), LocalActuationResponse::kHello);
  EXPECT_EQ(receiver_.requests().size(), 1u);
  EXPECT_TRUE(other_receiver.requests().empty());
}

TEST_F(MachRequestServerTest, DropsMessageTooLargeForReceiveBuffer) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));

  // When the server tries to receive the message, the kernel destroys it,
  // which closes the sender's reply port.
  RawMachRequest raw;
  raw.message =
      base::HeapArray<uint8_t>::WithSize(2 * kLocalActuationMaxMessageSize);
  auto* header = base::BufferIterator<uint8_t>(raw.message.as_span())
                     .MutableObject<mach_msg_header_t>();
  header->msgh_size = raw.message.size();
  header->msgh_id = kLocalActuationRequestMsgId;
  MachClientResult result = SendRaw(std::move(raw));
  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
  EXPECT_EQ(verify_log_.calls(), 0);

  // The message is no longer queued, so the server receives the next one.
  MachClientResult ok = SendHello();
  ASSERT_TRUE(ok.response.has_value());
  EXPECT_EQ(ok.response->result_case(), LocalActuationResponse::kHello);
}

TEST_F(MachRequestServerTest, DestroyingServerFreesName) {
  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));
  server_.reset();

  ASSERT_TRUE(StartServer(/*verifier_accepts=*/true));
  MachClientResult result = SendHello();
  ASSERT_TRUE(result.response.has_value());
  EXPECT_EQ(result.response->result_case(), LocalActuationResponse::kHello);
}

}  // namespace
}  // namespace browser_actuator
