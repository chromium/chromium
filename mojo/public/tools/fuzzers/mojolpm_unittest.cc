// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/tools/fuzzers/mojolpm.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "mojo/public/tools/fuzzers/mojolpm_unittest.pb.h"
#include "mojo/public/tools/fuzzers/mojolpm_unittest.test-mojom-mojolpm.h"
#include "mojo/public/tools/fuzzers/mojolpm_unittest.test-mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mojolpm {
namespace {

class TestcaseUnderTest : public Testcase<unittest::proto::TestProto,
                                          unittest::proto::TestAction,
                                          /*kMaxActionCount=*/3> {
 public:
  using ProtoTestProto = unittest::proto::TestProto;
  using ProtoAction = unittest::proto::TestAction;
  explicit TestcaseUnderTest(const unittest::proto::TestProto& testcase)
      : Testcase<unittest::proto::TestProto,
                 unittest::proto::TestAction,
                 /*kMaxActionCount=*/3>(testcase) {}

  int actions_run() const { return actions_run_; }

  void SetUp(base::OnceClosure done_closure) override {
    std::move(done_closure).Run();
  }

  void TearDown(base::OnceClosure done_closure) override {
    std::move(done_closure).Run();
  }

  void RunAction(const unittest::proto::TestAction&,
                 base::OnceClosure run_closure) override {
    ++actions_run_;
    std::move(run_closure).Run();
  }

 private:
  int actions_run_ = 0;
};

// Checks that the Testcase correctly stops after the maximum number of
// actions has been run. This test is written similar to a MojoLPM fuzzer,
// with the RunAction, TearDown, and SetUp functions overridden to fit the
// needs of this test.

// The task environment and testcase is first initialized.
// The testcase is then run with a RunLoop that is only quit once the
// testcase has finished. RunTestcase configures the SequencedTaskRunner to run
// the fuzzer's SetUp, RunAction, and TearDown functions. On loop completion,
// the number of actions run is then checked against the expected maximum number
// of actions (established by the template).
TEST(MojoLPMTestcaseTest, StopsAtMaximumActionCount) {
  base::test::TaskEnvironment task_environment;

  unittest::proto::TestProto proto;
  proto.add_actions();

  auto* sequence = proto.add_sequences();
  sequence->add_action_indexes(0);
  sequence->add_action_indexes(0);
  sequence->add_action_indexes(0);
  sequence->add_action_indexes(0);
  sequence->add_action_indexes(0);

  proto.add_sequence_indexes(0);
  proto.add_sequence_indexes(0);

  TestcaseUnderTest testcase(proto);

  base::RunLoop run_loop;
  RunTestcase(&testcase, base::SequencedTaskRunner::GetCurrentDefault(),
              run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(testcase.actions_run(), 3);
}

}  // namespace
}  // namespace mojolpm

namespace mojo::test::mojolpm_unittest {
namespace {

namespace proto = ::mojolpm::mojo::test::mojolpm_unittest::mojom;

class TestTargetImpl : public mojom::Target {
 public:
  explicit TestTargetImpl(PendingReceiver<mojom::Target> receiver)
      : receiver_(this, std::move(receiver)) {}

  // mojom::Target:
  void Notify(int32_t code, NotifyCallback callback) override {
    std::move(callback).Run(code + 100);
  }

 private:
  Receiver<mojom::Target> receiver_;
};

class TestServiceImpl : public mojom::Service {
 public:
  explicit TestServiceImpl(PendingReceiver<mojom::Service> receiver)
      : receiver_(this, std::move(receiver)) {}

  // mojom::Service:
  void Send(const std::string& plain,
            Unverified<std::string> text,
            Unverified<mojom::HolderPtr> holder,
            SendCallback callback) override {
    base::expected<std::string, std::string> validated_text =
        std::move(text).Extract(
            [](const std::string& value) -> base::expected<void, std::string> {
              if (value.empty()) {
                return base::unexpected("empty text");
              }
              return base::ok();
            });
    if (!validated_text.has_value()) {
      ReportBadMessage(validated_text.error());
      receiver_.reset();
      return;
    }
    std::ignore = std::move(holder).Extract(
        [](const mojom::HolderPtr&) { return base::ok(); });
    last_summary_ = plain + ":" + validated_text.value();
    std::move(callback).Run(last_summary_);
  }

  const std::string& last_summary() const { return last_summary_; }

 private:
  std::string last_summary_;
  Receiver<mojom::Service> receiver_;
};

class UnverifiedMojoLpmTest : public testing::Test {
 public:
  // testing::Test:
  void SetUp() override { mojolpm::GetContext()->StartTestcase(); }
  void TearDown() override { mojolpm::GetContext()->EndTestcase(); }

 protected:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(UnverifiedMojoLpmTest, RemoteActionValidAndBadMessage) {
  Remote<mojom::Service> remote;
  TestServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojolpm::GetContext()->AddInstance(1u, std::move(remote));

  auto send = [](const char* text, uint32_t holder_id) {
    proto::Service::RemoteAction action;
    action.set_id(1u);
    auto* call = action.mutable_m_send();
    call->set_m_plain("plain");
    call->set_m_text(text);
    auto* holder = call->mutable_m_holder()->mutable_new_();
    holder->set_id(holder_id);
    holder->set_m_target(0u);
    return mojolpm::HandleRemoteAction(action);
  };

  EXPECT_TRUE(send("checked", 1u));
  auto* remote_ptr =
      mojolpm::GetContext()->GetInstance<Remote<mojom::Service>>(1u);
  ASSERT_NE(remote_ptr, nullptr);
  remote_ptr->FlushForTesting();
  EXPECT_EQ(service.last_summary(), "plain:checked");

  BadMessageObserver bad_message;
  EXPECT_TRUE(send("", 2u));
  EXPECT_EQ(bad_message.WaitForBadMessage(), "empty text");
  EXPECT_EQ(service.last_summary(), "plain:checked");
}

TEST_F(UnverifiedMojoLpmTest,
       EmulatedImplExtractsUnverifiedAndHarvestsInstances) {
  PendingRemote<mojom::Service> pending_remote;
  ASSERT_TRUE(mojolpm::FromProto(0u, pending_remote));
  Remote<mojom::Service> remote(std::move(pending_remote));

  PendingRemote<mojom::Target> target_remote;
  TestTargetImpl target_impl(target_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<std::string> summary;
  remote->Send("plain", "payload", mojom::Holder::New(std::move(target_remote)),
               summary.GetCallback<const std::string&>());
  remote.FlushForTesting();

  auto* harvested =
      mojolpm::GetContext()->GetInstance<Remote<mojom::Target>>(1u);
  ASSERT_NE(harvested, nullptr);
  ASSERT_TRUE(harvested->is_bound());

  base::test::TestFuture<int32_t> notify;
  (*harvested)->Notify(42, notify.GetCallback());
  EXPECT_EQ(notify.Get(), 142);

  proto::Service::ReceiverAction action;
  action.set_id(0u);
  action.mutable_m_send_response()->set_m_summary("from_fuzzer");
  EXPECT_TRUE(mojolpm::HandleReceiverAction(action));
  EXPECT_EQ(summary.Get(), "from_fuzzer");
}

}  // namespace
}  // namespace mojo::test::mojolpm_unittest
