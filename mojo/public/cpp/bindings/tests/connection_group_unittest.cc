// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/connection_group.h"

#include <type_traits>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/tests/connection_group_unittest.test-mojom.h"
#include "mojo/public/cpp/system/handle.h"
#include "mojo/public/cpp/system/message.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mojo {
namespace test {
namespace connection_group_unittest {

class ConnectionGroupTest : public testing::Test {
 public:
  ConnectionGroupTest() = default;

  ConnectionGroupTest(const ConnectionGroupTest&) = delete;
  ConnectionGroupTest& operator=(const ConnectionGroupTest&) = delete;

 private:
  base::test::TaskEnvironment task_environment_;
};

class TestInterfaceImpl : public mojom::TestInterface {
 public:
  explicit TestInterfaceImpl(PendingReceiver<mojom::TestInterface> receiver) {
    receivers_.Add(this, std::move(receiver));
    receivers_.set_disconnect_handler(base::BindRepeating(
        &TestInterfaceImpl::OnDisconnect, base::Unretained(this)));
  }

  TestInterfaceImpl(const TestInterfaceImpl&) = delete;
  TestInterfaceImpl& operator=(const TestInterfaceImpl&) = delete;

  ~TestInterfaceImpl() override = default;

  void WaitForDisconnect() {
    base::RunLoop loop;
    wait_for_disconnect_closure_ = loop.QuitClosure();
    loop.Run();
  }

 private:
  void OnDisconnect() {
    if (wait_for_disconnect_closure_) {
      std::move(wait_for_disconnect_closure_).Run();
    }
  }

  // mojom::TestInterface:
  void BindReceiver(
      mojo::PendingReceiver<mojom::TestInterface> receiver) override {
    receivers_.Add(this, std::move(receiver));
  }

  ReceiverSet<mojom::TestInterface> receivers_;
  base::OnceClosure wait_for_disconnect_closure_;
};

static_assert(sizeof(PendingRemote<mojom::TestInterface>) ==
              2 * sizeof(uintptr_t));
static_assert(sizeof(PendingReceiver<mojom::TestInterface>) ==
              2 * sizeof(uintptr_t));
static_assert(std::is_trivially_destructible_v<Handle>);
static_assert(std::is_trivially_copyable_v<Handle>);
static_assert(std::is_trivially_destructible_v<MessageHandle>);
static_assert(std::is_trivially_copyable_v<MessageHandle>);

TEST_F(ConnectionGroupTest, RefCounting) {
  scoped_refptr<ConnectionGroup> group =
      ConnectionGroup::Create(base::DoNothing(), nullptr);

  // The initial weak ref keeps the group alive without increasing ref-count.
  EXPECT_TRUE(group);
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  // MakeRef() creates a strong ref and increments the ref-count.
  ConnectionGroupRef strong = group->MakeRef();
  EXPECT_TRUE(strong);
  EXPECT_EQ(1u, group->GetNumRefsForTesting());

  // Moving a strong ref preserves the single strong ref-count.
  ConnectionGroupRef moved_strong = std::move(strong);
  EXPECT_FALSE(strong);
  EXPECT_TRUE(moved_strong);
  EXPECT_EQ(1u, group->GetNumRefsForTesting());

  // Copying a strong ref increments the ref-count.
  ConnectionGroupRef copy = moved_strong;
  EXPECT_TRUE(copy);
  EXPECT_EQ(2u, group->GetNumRefsForTesting());

  moved_strong.reset();
  EXPECT_FALSE(moved_strong);
  EXPECT_EQ(1u, group->GetNumRefsForTesting());

  copy.reset();
  EXPECT_FALSE(copy);
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  // Copying an empty ref produces an empty ref.
  ConnectionGroupRef empty;
  ConnectionGroupRef empty_copy(empty);
  EXPECT_FALSE(empty_copy);

  // Copy-assigning over a live strong ref (same group, self, different group,
  // and empty).
  scoped_refptr<ConnectionGroup> group2 =
      ConnectionGroup::Create(base::DoNothing(), nullptr);
  ConnectionGroupRef strong1 = group->MakeRef();
  ConnectionGroupRef strong2 = group->MakeRef();
  ConnectionGroupRef strong_other = group2->MakeRef();
  EXPECT_EQ(2u, group->GetNumRefsForTesting());
  EXPECT_EQ(1u, group2->GetNumRefsForTesting());

  strong1 = strong2;
  EXPECT_EQ(2u, group->GetNumRefsForTesting());

  const ConnectionGroupRef& strong1_alias = strong1;
  strong1 = strong1_alias;
  EXPECT_EQ(2u, group->GetNumRefsForTesting());

  strong1 = strong_other;
  EXPECT_EQ(1u, group->GetNumRefsForTesting());
  EXPECT_EQ(2u, group2->GetNumRefsForTesting());

  strong1 = empty;
  EXPECT_FALSE(strong1);
  EXPECT_EQ(1u, group2->GetNumRefsForTesting());

  strong_other.reset();
  EXPECT_EQ(0u, group2->GetNumRefsForTesting());

  // Resetting the last strong ref drops the logical ref-count to 0.
  strong2.reset();
  EXPECT_FALSE(strong2);
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  // Dropping the weak scoped_refptr before releasing the last strong ref leaves
  // the strong ref to drop the final RefCountedThreadSafe reference.
  {
    base::RunLoop loop;
    scoped_refptr<ConnectionGroup> weak = ConnectionGroup::Create(
        loop.QuitClosure(), base::SequencedTaskRunner::GetCurrentDefault());
    ConnectionGroupRef last_strong = weak->MakeRef();
    weak.reset();
    EXPECT_FALSE(weak);
    EXPECT_TRUE(last_strong);
    last_strong.reset();
    EXPECT_FALSE(last_strong);
    loop.Run();
  }
}

TEST_F(ConnectionGroupTest, PassedEndpointsInheritFromReceiver) {
  Remote<mojom::TestInterface> remote;
  auto pending_receiver = remote.BindNewPipeAndPassReceiver();

  scoped_refptr<ConnectionGroup> group =
      ConnectionGroup::Create(base::DoNothing(), nullptr);
  pending_receiver.set_connection_group(group->MakeRef());

  {
    TestInterfaceImpl impl(std::move(pending_receiver));
    EXPECT_EQ(1u, group->GetNumRefsForTesting());

    // Verify that the connection group references spread to receivers passed
    // over the main interface.
    Remote<mojom::TestInterface> remote2;
    remote->BindReceiver(remote2.BindNewPipeAndPassReceiver());
    remote2.FlushForTesting();
    EXPECT_EQ(2u, group->GetNumRefsForTesting());

    Remote<mojom::TestInterface> remote3;
    remote->BindReceiver(remote3.BindNewPipeAndPassReceiver());
    remote3.FlushForTesting();
    EXPECT_EQ(3u, group->GetNumRefsForTesting());

    remote2.reset();
    impl.WaitForDisconnect();
    EXPECT_EQ(2u, group->GetNumRefsForTesting());

    remote3.reset();
    impl.WaitForDisconnect();
    EXPECT_EQ(1u, group->GetNumRefsForTesting());

    // Verify that group references continue to propagate through arbitrarily
    // many indirections (i.e. receivers passed over receivers passed over
    // receivers, etc.)
    remote->BindReceiver(remote2.BindNewPipeAndPassReceiver());
    remote2->BindReceiver(remote3.BindNewPipeAndPassReceiver());

    mojo::Remote<mojom::TestInterface> remote4;
    remote3->BindReceiver(remote4.BindNewPipeAndPassReceiver());
    remote4.FlushForTesting();
    EXPECT_EQ(4u, group->GetNumRefsForTesting());

    remote2.reset();
    impl.WaitForDisconnect();
    EXPECT_EQ(3u, group->GetNumRefsForTesting());

    remote3.reset();
    impl.WaitForDisconnect();
    EXPECT_EQ(2u, group->GetNumRefsForTesting());

    remote4.reset();
    impl.WaitForDisconnect();
    EXPECT_EQ(1u, group->GetNumRefsForTesting());
  }
  EXPECT_EQ(0u, group->GetNumRefsForTesting());
}

TEST_F(ConnectionGroupTest, NotifyOnDecrementToZero) {
  base::RunLoop loop;
  scoped_refptr<ConnectionGroup> group = ConnectionGroup::Create(
      loop.QuitClosure(), base::SequencedTaskRunner::GetCurrentDefault());

  EXPECT_EQ(0u, group->GetNumRefsForTesting());
  ConnectionGroupRef ref = group->MakeRef();
  EXPECT_EQ(1u, group->GetNumRefsForTesting());
  ref.reset();
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  loop.Run();
}

TEST_F(ConnectionGroupTest, NotifyOnDecrementToZeroMultipleTimes) {
  std::optional<base::RunLoop> loop;
  scoped_refptr<ConnectionGroup> group =
      ConnectionGroup::Create(base::BindLambdaForTesting([&] {
                                ASSERT_TRUE(loop.has_value());
                                loop->Quit();
                              }),
                              base::SequencedTaskRunner::GetCurrentDefault());

  ConnectionGroupRef ref = group->MakeRef();
  EXPECT_EQ(1u, group->GetNumRefsForTesting());
  ref.reset();
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  loop.emplace();
  loop->Run();

  EXPECT_EQ(0u, group->GetNumRefsForTesting());
  ref = group->MakeRef();
  EXPECT_EQ(1u, group->GetNumRefsForTesting());
  ref.reset();
  EXPECT_EQ(0u, group->GetNumRefsForTesting());

  loop.emplace();
  loop->Run();
}

}  // namespace connection_group_unittest
}  // namespace test
}  // namespace mojo
