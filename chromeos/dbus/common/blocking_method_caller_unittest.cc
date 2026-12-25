// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/dbus/common/blocking_method_caller.h"

#include <dbus/dbus-protocol.h>

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "dbus/error.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "dbus/object_proxy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromeos {

namespace {

using ::testing::_;

constexpr char kExpectedAbortedErrorName[] =
    "org.chromium.Error.AbortedForShutdown";

}  // namespace

class BlockingMethodCallerTest : public testing::Test {
 protected:
  using CallResult =
      base::expected<std::unique_ptr<dbus::Response>, dbus::Error>;

  struct AsyncCall {
    std::unique_ptr<base::test::TestFuture<CallResult>> result;
    dbus::ObjectProxy::DBusThreadResultCallback callback;
  };

  void SetUp() override {
    dbus::Bus::Options options;
    options.bus_type = dbus::Bus::SYSTEM;
    mock_bus_ = base::MakeRefCounted<testing::NiceMock<dbus::MockBus>>(
        std::move(options));
    mock_proxy_ =
        base::MakeRefCounted<testing::NiceMock<dbus::MockObjectProxy>>(
            mock_bus_.get(), "org.chromium.TestService",
            dbus::ObjectPath("/org/chromium/TestObject"));

    auto enqueue = pending_callbacks_.GetSequenceBoundRepeatingCallback();
    ON_CALL(*mock_proxy_, CallMethodWithDBusThreadCallback(_, _, _))
        .WillByDefault(
            [enqueue](dbus::MethodCall* /*method_call*/, int /*timeout_ms*/,
                      dbus::ObjectProxy::DBusThreadResultCallback callback) {
              enqueue.Run(std::move(callback));
            });
  }

  void TearDown() override {
    BlockingMethodCaller::AbortPendingCallsForShutdown();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    pending_callbacks_.Clear();
    BlockingMethodCaller::ResetShutdownForTesting();
  }

  AsyncCall StartAsyncCall() {
    auto result = std::make_unique<base::test::TestFuture<CallResult>>();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](scoped_refptr<dbus::ObjectProxy> proxy) {
              // Keep `method_call` stack-local to verify late replies after
              // early return do not touch the destroyed caller frame.
              dbus::MethodCall method_call("org.chromium.TestInterface",
                                           "Echo");
              return BlockingMethodCaller::CallMethodAndBlock(proxy.get(),
                                                              &method_call);
            },
            mock_proxy_),
        result->GetCallback());
    return {std::move(result), pending_callbacks_.Take()};
  }

  base::test::TaskEnvironment task_environment_;
  base::test::TestFuture<dbus::ObjectProxy::DBusThreadResultCallback>
      pending_callbacks_{base::test::TestFutureMode::kQueue};
  scoped_refptr<testing::NiceMock<dbus::MockBus>> mock_bus_;
  scoped_refptr<testing::NiceMock<dbus::MockObjectProxy>> mock_proxy_;
};

TEST_F(BlockingMethodCallerTest, Echo) {
  constexpr char kHello[] = "Hello";
  EXPECT_CALL(*mock_proxy_, CallMethodWithDBusThreadCallback(_, _, _))
      .WillOnce([](dbus::MethodCall* method_call, int /*timeout_ms*/,
                   dbus::ObjectProxy::DBusThreadResultCallback callback) {
        EXPECT_EQ("org.chromium.TestInterface", method_call->GetInterface());
        EXPECT_EQ("Echo", method_call->GetMember());
        dbus::MessageReader reader(method_call);
        std::string text_message;
        ASSERT_TRUE(reader.PopString(&text_message));
        std::unique_ptr<dbus::Response> response =
            dbus::Response::CreateEmpty();
        dbus::MessageWriter writer(response.get());
        writer.AppendString(text_message);
        std::move(callback).Run(base::ok(std::move(response)));
      });

  dbus::MethodCall method_call("org.chromium.TestInterface", "Echo");
  dbus::MessageWriter writer(&method_call);
  writer.AppendString(kHello);

  CallResult result =
      BlockingMethodCaller::CallMethodAndBlock(mock_proxy_.get(), &method_call);
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->get());
  dbus::MessageReader reader(result->get());
  std::string text_message;
  ASSERT_TRUE(reader.PopString(&text_message));
  EXPECT_EQ(kHello, text_message);
}

TEST_F(BlockingMethodCallerTest, SynchronousCallbackDropUnblocksCaller) {
  EXPECT_CALL(*mock_proxy_, CallMethodWithDBusThreadCallback(_, _, _))
      .WillOnce([](dbus::MethodCall* /*method_call*/, int /*timeout_ms*/,
                   dbus::ObjectProxy::DBusThreadResultCallback callback) {
        // Drop `callback` synchronously, simulating `PostTask()` failure.
      });

  dbus::MethodCall method_call("org.chromium.TestInterface", "Echo");
  CallResult result =
      BlockingMethodCaller::CallMethodAndBlock(mock_proxy_.get(), &method_call);
  EXPECT_FALSE(BlockingMethodCaller::IsAbortedForShutdown());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DBUS_ERROR_NO_REPLY, result.error().name());
}

TEST_F(BlockingMethodCallerTest, CompletionBeforeWaitBeatsShutdownAbort) {
  EXPECT_CALL(*mock_proxy_, CallMethodWithDBusThreadCallback(_, _, _))
      .WillOnce([](dbus::MethodCall* /*method_call*/, int /*timeout_ms*/,
                   dbus::ObjectProxy::DBusThreadResultCallback callback) {
        std::unique_ptr<dbus::Response> response =
            dbus::Response::CreateEmpty();
        dbus::MessageWriter writer(response.get());
        writer.AppendString("completed-before-abort");
        std::move(callback).Run(base::ok(std::move(response)));
        // Abort after completion but before `CallMethodAndBlock()` enters its
        // wait loop.
        BlockingMethodCaller::AbortPendingCallsForShutdown();
      });

  dbus::MethodCall method_call("org.chromium.TestInterface", "Echo");
  CallResult result =
      BlockingMethodCaller::CallMethodAndBlock(mock_proxy_.get(), &method_call);
  EXPECT_TRUE(BlockingMethodCaller::IsAbortedForShutdown());
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->get());
  dbus::MessageReader reader(result->get());
  std::string echoed;
  ASSERT_TRUE(reader.PopString(&echoed));
  EXPECT_EQ("completed-before-abort", echoed);
}

TEST_F(BlockingMethodCallerTest, CallsFailImmediatelyAfterAbortForShutdown) {
  EXPECT_CALL(*mock_proxy_, CallMethodWithDBusThreadCallback(_, _, _)).Times(0);

  BlockingMethodCaller::AbortPendingCallsForShutdown();
  // Calling `AbortPendingCallsForShutdown()` more than once must be a no-op.
  BlockingMethodCaller::AbortPendingCallsForShutdown();
  EXPECT_TRUE(BlockingMethodCaller::IsAbortedForShutdown());

  dbus::MethodCall method_call("org.chromium.TestInterface", "Echo");
  CallResult result =
      BlockingMethodCaller::CallMethodAndBlock(mock_proxy_.get(), &method_call);
  ASSERT_FALSE(result.has_value());
  EXPECT_TRUE(result.error().IsValid());
  EXPECT_EQ(kExpectedAbortedErrorName, result.error().name());
}

TEST_F(BlockingMethodCallerTest, DroppedCallbackUnblocksCaller) {
  AsyncCall call = StartAsyncCall();
  // Drop the callback without running it, simulating `ObjectProxy::Detach()`.
  call.callback.Reset();

  CallResult result = call.result->Take();
  EXPECT_FALSE(BlockingMethodCaller::IsAbortedForShutdown());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DBUS_ERROR_NO_REPLY, result.error().name());
}

TEST_F(BlockingMethodCallerTest, ForwardsDBusErrorsAndInvalidPreSendError) {
  for (const bool valid_error : {true, false}) {
    AsyncCall call = StartAsyncCall();
    if (valid_error) {
      std::move(call.callback)
          .Run(base::unexpected(dbus::Error("org.chromium.TestError", "boom")));
    } else {
      std::move(call.callback).Run(base::unexpected(dbus::Error()));
    }

    CallResult result = call.result->Take();
    ASSERT_FALSE(result.has_value());
    if (valid_error) {
      EXPECT_TRUE(result.error().IsValid());
      EXPECT_EQ("org.chromium.TestError", result.error().name());
      EXPECT_EQ("boom", result.error().message());
    } else {
      EXPECT_FALSE(result.error().IsValid());
    }
  }
}

TEST_F(BlockingMethodCallerTest,
       AbortPendingCallsForShutdownUnblocksConcurrentCalls) {
  EXPECT_FALSE(BlockingMethodCaller::IsAbortedForShutdown());
  AsyncCall call1 = StartAsyncCall();
  AsyncCall call2 = StartAsyncCall();

  BlockingMethodCaller::AbortPendingCallsForShutdown();
  EXPECT_TRUE(BlockingMethodCaller::IsAbortedForShutdown());

  CallResult result1 = call1.result->Take();
  CallResult result2 = call2.result->Take();
  ASSERT_FALSE(result1.has_value());
  EXPECT_TRUE(result1.error().IsValid());
  EXPECT_EQ(kExpectedAbortedErrorName, result1.error().name());
  ASSERT_FALSE(result2.has_value());
  EXPECT_TRUE(result2.error().IsValid());
  EXPECT_EQ(kExpectedAbortedErrorName, result2.error().name());

  // Delivering a late reply to one call and dropping the other (simulating
  // `Detach()` after abort) must both be safe no-ops.
  std::move(call1.callback).Run(base::ok(dbus::Response::CreateEmpty()));
  call2.callback.Reset();
}

}  // namespace chromeos
