// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote_set.h"

#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/null_task_runner.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-blink-test-utils.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-blink.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/interfaces/bindings/tests/sample_service.test-mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/context_lifecycle_notifier.h"
#include "third_party/blink/renderer/platform/heap/heap_test_utilities.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "third_party/blink/renderer/platform/heap_observer_list.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_wrapper_mode.h"
#include "third_party/blink/renderer/platform/mojo/mojo_binding_context.h"
#include "third_party/blink/renderer/platform/testing/mock_context_lifecycle_notifier.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

using mojo::test::unverified::mojom::blink::UnverifiedTestService;
using mojo::test::unverified::mojom::blink::
    UnverifiedTestServiceInterceptorForTesting;

template <HeapMojoWrapperMode Mode, typename Interface = sample::blink::Service>
class HeapMojoRemoteSetGCBaseTest;

template <HeapMojoWrapperMode Mode, typename Interface = sample::blink::Service>
class GCOwner final : public GarbageCollected<GCOwner<Mode, Interface>> {
  USING_PRE_FINALIZER(GCOwner, Dispose);

 public:
  explicit GCOwner(MockContextLifecycleNotifier* context,
                   HeapMojoRemoteSetGCBaseTest<Mode, Interface>* test)
      : remote_set_(context), test_(test) {
    test_->set_is_owner_alive(true);
  }
  void Dispose() { test_->set_is_owner_alive(false); }
  void Trace(Visitor* visitor) const { visitor->Trace(remote_set_); }

  HeapMojoRemoteSet<Interface, Mode>& remote_set() { return remote_set_; }

 private:
  HeapMojoRemoteSet<Interface, Mode> remote_set_;
  raw_ptr<HeapMojoRemoteSetGCBaseTest<Mode, Interface>> test_;
};

template <HeapMojoWrapperMode Mode, typename Interface>
class HeapMojoRemoteSetGCBaseTest : public TestSupportingGC {
 public:
  MockContextLifecycleNotifier* context() { return context_.Notifier(); }
  scoped_refptr<base::NullTaskRunner> task_runner() {
    return null_task_runner_;
  }
  GCOwner<Mode, Interface>* owner() { return owner_; }
  void set_is_owner_alive(bool alive) { is_owner_alive_ = alive; }

  void ClearOwner() { owner_ = nullptr; }

 protected:
  void SetUp() override {
    owner_ = MakeGarbageCollected<GCOwner<Mode, Interface>>(context(), this);
  }
  void TearDown() override {
    owner_ = nullptr;
    PreciselyCollectGarbage();
  }

  ScopedMockContextLifecycleNotifier context_;
  Persistent<GCOwner<Mode, Interface>> owner_;
  bool is_owner_alive_ = false;
  scoped_refptr<base::NullTaskRunner> null_task_runner_ =
      base::MakeRefCounted<base::NullTaskRunner>();
};

class UnverifiedTestServiceImpl
    : public UnverifiedTestServiceInterceptorForTesting {
 public:
  explicit UnverifiedTestServiceImpl(
      mojo::PendingReceiver<UnverifiedTestService> receiver)
      : receiver_(this, std::move(receiver)) {}

  UnverifiedTestService* GetForwardingInterface() override { NOTREACHED(); }

  void MyMethod(const String& safe_string,
                mojo::Unverified<String> risky_string,
                MyMethodCallback callback) override {
    auto validated =
        std::move(risky_string)
            .Extract([](const String&) -> base::expected<void, std::string> {
              return base::ok();
            });
    ASSERT_TRUE(validated.has_value());
    std::move(callback).Run(StrCat({safe_string, ":", validated.value()}));
  }

 private:
  mojo::Receiver<UnverifiedTestService> receiver_;
};

}  // namespace

class HeapMojoRemoteSetGCWithContextObserverTest
    : public HeapMojoRemoteSetGCBaseTest<
          HeapMojoWrapperMode::kWithContextObserver> {};
class HeapMojoRemoteSetGCWithoutContextObserverTest
    : public HeapMojoRemoteSetGCBaseTest<
          HeapMojoWrapperMode::kForceWithoutContextObserver> {};
class HeapMojoRemoteSetGCWithContextObserverUnverifiedTest
    : public HeapMojoRemoteSetGCBaseTest<
          HeapMojoWrapperMode::kWithContextObserver,
          UnverifiedTestService> {};

// GC the HeapMojoRemoteSet with context observer and verify that the remote
// is no longer part of the set, and that the service was deleted.
TEST_F(HeapMojoRemoteSetGCWithContextObserverTest, RemovesRemote) {
  auto& remote_set = owner()->remote_set();
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);

  mojo::RemoteSetElementId rid =
      remote_set.Add(std::move(remote), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid));

  remote_set.Remove(rid);

  EXPECT_FALSE(remote_set.Contains(rid));
}

// GC the HeapMojoRemoteSet without context observer and verify that the
// remote is no longer part of the set, and that the service was deleted.
TEST_F(HeapMojoRemoteSetGCWithoutContextObserverTest, RemovesRemote) {
  auto& remote_set = owner()->remote_set();
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);

  mojo::RemoteSetElementId rid =
      remote_set.Add(std::move(remote), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid));

  remote_set.Remove(rid);

  EXPECT_FALSE(remote_set.Contains(rid));
}

// GC the HeapMojoRemoteSet with context observer and verify that the remote
// is no longer part of the set, and that the service was deleted.
TEST_F(HeapMojoRemoteSetGCWithContextObserverTest, ClearLeavesSetEmpty) {
  auto& remote_set = owner()->remote_set();
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);

  mojo::RemoteSetElementId rid =
      remote_set.Add(std::move(remote), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid));

  remote_set.Clear();

  EXPECT_FALSE(remote_set.Contains(rid));
}

// GC the HeapMojoRemoteSet without context observer and verify that the
// remote is no longer part of the set, and that the service was deleted.
TEST_F(HeapMojoRemoteSetGCWithoutContextObserverTest, ClearLeavesSetEmpty) {
  auto& remote_set = owner()->remote_set();
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);

  mojo::RemoteSetElementId rid =
      remote_set.Add(std::move(remote), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid));

  remote_set.Clear();

  EXPECT_FALSE(remote_set.Contains(rid));
}

// Add several remote and confirm that remote_set holds properly.
TEST_F(HeapMojoRemoteSetGCWithContextObserverTest, AddSeveralRemoteSet) {
  auto& remote_set = owner()->remote_set();

  EXPECT_TRUE(remote_set.empty());
  EXPECT_EQ(remote_set.size(), 0u);

  auto remote_1 = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);
  mojo::RemoteSetElementId rid_1 =
      remote_set.Add(std::move(remote_1), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid_1));
  EXPECT_FALSE(remote_set.empty());
  EXPECT_EQ(remote_set.size(), 1u);

  auto remote_2 = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);
  mojo::RemoteSetElementId rid_2 =
      remote_set.Add(std::move(remote_2), task_runner());
  EXPECT_TRUE(remote_set.Contains(rid_1));
  EXPECT_TRUE(remote_set.Contains(rid_2));
  EXPECT_FALSE(remote_set.empty());
  EXPECT_EQ(remote_set.size(), 2u);

  remote_set.Clear();
  EXPECT_FALSE(remote_set.Contains(rid_1));
  EXPECT_FALSE(remote_set.Contains(rid_2));
  EXPECT_TRUE(remote_set.empty());
  EXPECT_EQ(remote_set.size(), 0u);
}

// Make HeapMojoRemoteSet garbage collected and check that the remote_set is
// cleared right after the marking phase.
TEST_F(HeapMojoRemoteSetGCWithContextObserverTest, ResetsOnGC) {
  auto wrapper = WrapWeakPersistent(owner_->remote_set().wrapper_.Get());
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);
  mojo::RemoteSetElementId rid =
      owner()->remote_set().Add(std::move(remote), task_runner());
  EXPECT_TRUE(wrapper->remote_set().Contains(rid));

  ClearOwner();
  EXPECT_TRUE(is_owner_alive_);
  PreciselyCollectGarbage();
  EXPECT_FALSE(is_owner_alive_);
  EXPECT_FALSE(wrapper);
}

TEST_F(HeapMojoRemoteSetGCWithoutContextObserverTest, ResetsOnGC) {
  auto wrapper = WrapWeakPersistent(owner_->remote_set().wrapper_.Get());
  auto remote = mojo::PendingRemote<sample::blink::Service>(
      mojo::MessagePipe().handle0, 0);
  mojo::RemoteSetElementId rid =
      owner()->remote_set().Add(std::move(remote), task_runner());
  EXPECT_TRUE(wrapper->remote_set().Contains(rid));

  ClearOwner();
  EXPECT_TRUE(is_owner_alive_);
  PreciselyCollectGarbage();
  EXPECT_FALSE(is_owner_alive_);
  EXPECT_FALSE(wrapper);
}

// Verify `Get()` returns the interface proxy so calls work on interfaces with
// [Unverified] parameters (whose proxy does not inherit from the interface),
// and returns `nullptr` once removed.
TEST_F(HeapMojoRemoteSetGCWithContextObserverUnverifiedTest,
       GetWithUnverifiedInterface) {
  mojo::PendingRemote<UnverifiedTestService> pending_remote;
  UnverifiedTestServiceImpl service(
      pending_remote.InitWithNewPipeAndPassReceiver());

  auto& remote_set = owner()->remote_set();
  mojo::RemoteSetElementId id =
      remote_set.Add(std::move(pending_remote),
                     base::SequencedTaskRunner::GetCurrentDefault());

  auto* proxy = remote_set.Get(id);
  ASSERT_NE(proxy, nullptr);

  base::test::TestFuture<String> future;
  proxy->MyMethod(String("set"), String("ok"),
                  future.GetCallback<const String&>());
  EXPECT_EQ(String("set:ok"), future.Take());

  remote_set.Remove(id);
  EXPECT_EQ(remote_set.Get(id), nullptr);
}

// Verify `HeapMojoRemoteSet` can be declared with a forward-declared interface.
class IncompleteService;
static_assert(sizeof(HeapMojoRemoteSet<IncompleteService>) > 0);

}  // namespace blink
