// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"

#include <mach/mach.h>
#include <mach/message.h>
#include <mach/notify.h>
#include <servers/bootstrap.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/scoped_mach_port.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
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

struct ProbeResult {
  // Unset if the step was not reached.
  std::optional<mach_msg_return_t> send_result;
  std::optional<mach_msg_return_t> receive_result;
  mach_msg_id_t msgh_id = 0;
};

// A request too large for the server's receive buffer.
struct OversizedRequest {
  mach_msg_header_t header;
  std::array<uint8_t, 2 * kLocalActuationMaxMessageSize> body;
};

// Sends `request`, a message of `size` bytes, to `service_port` with a reply
// port, and waits for whatever arrives on the reply port.
ProbeResult SendAndAwaitReply(mach_port_t service_port,
                              mach_msg_header_t& request,
                              mach_msg_size_t size) {
  ProbeResult result;
  base::apple::ScopedMachReceiveRight reply_port;
  kern_return_t kr = mach_port_allocate(
      mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
      base::apple::ScopedMachReceiveRight::Receiver(reply_port).get());
  if (kr != KERN_SUCCESS) {
    ADD_FAILURE() << "mach_port_allocate failed: " << kr;
    return result;
  }

  request.msgh_bits =
      MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
  request.msgh_size = size;
  request.msgh_remote_port = service_port;
  request.msgh_local_port = reply_port.get();
  request.msgh_id = kLocalActuationRequestMsgId;

  result.send_result =
      mach_msg(&request, MACH_SEND_MSG, request.msgh_size, 0, MACH_PORT_NULL,
               MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  if (result.send_result != MACH_MSG_SUCCESS) {
    return result;
  }

  struct {
    mach_msg_header_t header;
    mach_msg_max_trailer_t trailer;
  } reply{};
  result.receive_result =
      mach_msg(&reply.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(reply),
               reply_port.get(),
               base::checked_cast<mach_msg_timeout_t>(
                   TestTimeouts::action_timeout().InMilliseconds()),
               MACH_PORT_NULL);
  if (result.receive_result == MACH_MSG_SUCCESS) {
    result.msgh_id = reply.header.msgh_id;
  }
  return result;
}

// Sends a request with no body.
ProbeResult SendProbeMessage(mach_port_t service_port) {
  mach_msg_header_t request{};
  return SendAndAwaitReply(service_port, request, sizeof(request));
}

ProbeResult SendOversizedMessage(mach_port_t service_port) {
  auto request = std::make_unique<OversizedRequest>();
  return SendAndAwaitReply(service_port, request->header,
                           sizeof(OversizedRequest));
}

// Counts calls to `FakePeerVerifier::Verify()`. The test owns it, so it
// outlives the server and the verifier.
class VerifyLog {
 public:
  void Record() {
    base::AutoLock lock(lock_);
    ++calls_;
  }

  int calls() const {
    base::AutoLock lock(lock_);
    return calls_;
  }

 private:
  mutable base::Lock lock_;
  int calls_ GUARDED_BY(lock_) = 0;
};

class FakePeerVerifier : public PeerVerifier {
 public:
  explicit FakePeerVerifier(VerifyLog& log) : log_(log) {}

  bool Verify(audit_token_t audit_token,
              base::span<const uint8_t> info_plist) const override {
    log_->Record();
    return true;
  }

 private:
  const raw_ref<VerifyLog> log_;
};

class TestRequestReceiver {
 public:
  MachRequestServer::RequestCallback GetCallback() {
    return base::BindRepeating(&TestRequestReceiver::OnRequest,
                               base::Unretained(this));
  }

  void OnRequest(LocalActuationRequest request,
                 MachRequestServer::ReplyCallback reply) {
    requests_.push_back(std::move(request));
  }

  const std::vector<LocalActuationRequest>& requests() const {
    return requests_;
  }

 private:
  std::vector<LocalActuationRequest> requests_;
};

class MachRequestServerTest : public testing::Test {
 protected:
  // Each test registers its own name.
  static std::string UniqueBootstrapName() {
    return base::StrCat({"org.chromium.local-actuation.test.",
                         base::UnguessableToken::Create().ToString()});
  }

  std::unique_ptr<MachRequestServer> CreateServer(
      TestRequestReceiver& receiver) {
    return MachRequestServer::Create(
        bootstrap_name_, std::make_unique<FakePeerVerifier>(verify_log_),
        base::SequencedTaskRunner::GetCurrentDefault(), receiver.GetCallback());
  }

  mach_port_t LookUpService() {
    if (!service_port_.is_valid()) {
      kern_return_t kr = bootstrap_look_up(
          bootstrap_port, bootstrap_name_.c_str(),
          base::apple::ScopedMachSendRight::Receiver(service_port_).get());
      EXPECT_EQ(kr, KERN_SUCCESS);
    }
    return service_port_.get();
  }

  // Runs `send`, which blocks, on the thread pool and returns its result.
  ProbeResult SendOnThreadPool(ProbeResult (*send)(mach_port_t)) {
    base::test::TestFuture<ProbeResult> future;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()}, base::BindOnce(send, LookUpService()),
        future.GetCallback());
    return future.Take();
  }

  ProbeResult SendProbeOnThreadPool() {
    return SendOnThreadPool(&SendProbeMessage);
  }

  ProbeResult SendOversizedOnThreadPool() {
    return SendOnThreadPool(&SendOversizedMessage);
  }

  base::test::TaskEnvironment task_environment_;
  const std::string bootstrap_name_ = UniqueBootstrapName();
  TestRequestReceiver receiver_;
  VerifyLog verify_log_;
  base::apple::ScopedMachSendRight service_port_;
};

TEST_F(MachRequestServerTest, RegistersServiceAndDropsIncomingMessages) {
  std::unique_ptr<MachRequestServer> server = CreateServer(receiver_);
  ASSERT_TRUE(server);
  ASSERT_NE(LookUpService(), static_cast<mach_port_t>(MACH_PORT_NULL));

  ProbeResult result = SendProbeOnThreadPool();
  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
  EXPECT_EQ(verify_log_.calls(), 0);
  EXPECT_TRUE(receiver_.requests().empty());
}

TEST_F(MachRequestServerTest, CreateFailsWhenNameIsTaken) {
  std::unique_ptr<MachRequestServer> server = CreateServer(receiver_);
  ASSERT_TRUE(server);

  TestRequestReceiver other_receiver;
  EXPECT_FALSE(CreateServer(other_receiver));

  // The first server still receives.
  ProbeResult result = SendProbeOnThreadPool();
  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
  EXPECT_TRUE(other_receiver.requests().empty());
}

TEST_F(MachRequestServerTest, DropsMessageTooLargeForReceiveBuffer) {
  std::unique_ptr<MachRequestServer> server = CreateServer(receiver_);
  ASSERT_TRUE(server);

  // When the server tries to receive the message, the kernel destroys it,
  // which closes the sender's reply port.
  ProbeResult oversized = SendOversizedOnThreadPool();
  EXPECT_EQ(oversized.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(oversized.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(oversized.msgh_id, MACH_NOTIFY_SEND_ONCE);

  // The message is no longer queued, so the server receives the next one.
  ProbeResult next = SendProbeOnThreadPool();
  EXPECT_EQ(next.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(next.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(next.msgh_id, MACH_NOTIFY_SEND_ONCE);
}

TEST_F(MachRequestServerTest, DestroyingServerFreesName) {
  std::unique_ptr<MachRequestServer> server = CreateServer(receiver_);
  ASSERT_TRUE(server);
  server.reset();

  server = CreateServer(receiver_);
  ASSERT_TRUE(server);

  ProbeResult result = SendProbeOnThreadPool();
  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, MACH_NOTIFY_SEND_ONCE);
}

}  // namespace
}  // namespace browser_actuator
