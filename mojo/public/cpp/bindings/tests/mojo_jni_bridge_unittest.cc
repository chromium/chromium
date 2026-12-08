// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/mojo_jni_bridge.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/scoped_java_ref.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/lib/message_fragment.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/tests/unverified_jni_unittest.test-mojom-jni.h"
#include "mojo/public/cpp/bindings/tests/unverified_jni_unittest.test-mojom.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest_mojom_traits.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/interfaces/bindings/tests/jni.test-mojom-jni.h"
#include "mojo/public/interfaces/bindings/tests/jni.test-mojom.h"
#include "mojo/public/interfaces/bindings/tests/rect.test-mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

// Must come after jni.test-mojom.h.
#include "mojo/public/interfaces/bindings/tests/jni.test-mojom-params-data.h"

namespace mojo::test {
namespace {

template <typename T>
T ExtractAny(Unverified<T> param) {
  return std::move(param)
      .Extract([](const T&) -> base::expected<void, std::string> {
        return base::ok();
      })
      .value();
}

template <typename ResultPtr, typename StubType>
ResultPtr InvokeAndDeserialize(JNIEnv* env,
                               MojoJniBridge<StubType>& bridge,
                               Message request) {
  base::android::ScopedJavaLocalRef<jbyteArray> j_response =
      bridge.Invoke(env, std::move(request));
  EXPECT_TRUE(j_response);

  std::vector<uint8_t> response_bytes;
  base::android::JavaByteArrayToByteVector(env, j_response, &response_bytes);
  ResultPtr result;
  EXPECT_TRUE(ResultPtr::Struct::DeserializeFromMessage(
      Message(response_bytes, {}), &result));
  return result;
}

class CapturingReceiver : public MessageReceiverWithResponder {
 public:
  bool Accept(Message* message) override {
    message->SerializeIfNecessary();
    captured_ = std::move(*message);
    return true;
  }

  bool AcceptWithResponder(
      Message* message,
      std::unique_ptr<MessageReceiver> responder) override {
    message->SerializeIfNecessary();
    captured_ = std::move(*message);
    return true;
  }

  Message TakeMessage() { return std::move(captured_); }

 private:
  Message captured_;
};

class TestJniResultStub : public jni::mojom::JniResultIfaceDirectReturnStub {
 public:
  TestJniResultStub() = default;
  ~TestJniResultStub() override = default;

  AddResult Add(int32_t a, int32_t b) override {
    if (a < 0) {
      return base::unexpected(
          jni::mojom::JniTestError::New(400, "negative input"));
    }
    return base::ok(a + b);
  }

  EchoResult Echo(const std::string& input) override {
    return base::ok("echo: " + input);
  }

  PingResult Ping() override { return base::ok(true); }
};

class TestUnverifiedJniStub
    : public unverified_jni::mojom::UnverifiedJniServiceDirectReturnStub {
 public:
  ValidateUnverifiedResult ValidateUnverified(
      Unverified<int32_t> value,
      Unverified<std::optional<int32_t>> optional_value,
      Unverified<std::string> text,
      Unverified<unverified_jni::mojom::UnverifiedJniMode> mode) override {
    auto validated_value = std::move(value).Extract(
        [](const int32_t& v) -> base::expected<void, std::string> {
          if (v < 0) {
            return base::unexpected("negative value");
          }
          return base::ok();
        });
    if (!validated_value.has_value()) {
      return base::unexpected(unverified_jni::mojom::UnverifiedJniError::New(
          400, validated_value.error()));
    }

    std::optional<int32_t> opt = ExtractAny(std::move(optional_value));
    return base::ok(base::NumberToString(*validated_value) + ":" +
                    (opt ? base::NumberToString(*opt) : "none") + ":" +
                    ExtractAny(std::move(text)) + ":" +
                    (ExtractAny(std::move(mode)) ==
                             unverified_jni::mojom::UnverifiedJniMode::kAllow
                         ? "allow"
                         : "deny"));
  }
};

class TestUnverifiedJniTypemapStub
    : public unverified_jni::mojom::
          UnverifiedJniTypemapServiceDirectReturnStub {
 public:
  ProcessTypemapsResult ProcessTypemaps(
      Unverified<unverified::MoveOnlyMappedItem> move_only,
      Unverified<unverified::NonDefaultConstructibleItem> non_default,
      Unverified<unverified::NonConstRefItem> unverified_non_const,
      const unverified::NonConstRefItem& verified_non_const) override {
    return base::ok(ExtractAny(std::move(move_only)).token() +
                    ExtractAny(std::move(non_default)).id() +
                    ExtractAny(std::move(unverified_non_const)).value +
                    verified_non_const.value);
  }
};

TEST(MojoJniBridgeTest, SerializeToJavaThenBackToNative) {
  JNIEnv* env = base::android::AttachCurrentThread();
  RectPtr input = Rect::New(7, 8, 90, 100);

  base::android::ScopedJavaLocalRef<jbyteArray> j_bytes =
      MojoDirectJniSerialize(env, input);
  ASSERT_TRUE(j_bytes);

  std::vector<uint8_t> bytes;
  base::android::JavaByteArrayToByteVector(env, j_bytes, &bytes);

  Message message(bytes, {});
  RectPtr output;
  ASSERT_TRUE(Rect::DeserializeFromMessage(std::move(message), &output));
  ASSERT_TRUE(output);
  EXPECT_EQ(7, output->x);
  EXPECT_EQ(8, output->y);
  EXPECT_EQ(90, output->width);
  EXPECT_EQ(100, output->height);
}

TEST(MojoJniBridgeTest, GeneratedDirectReturnStubDispatch) {
  JNIEnv* env = base::android::AttachCurrentThread();
  TestJniResultStub stub;
  MojoJniBridge<TestJniResultStub> bridge(&stub);

  Message request(/*name=*/0, Message::kFlagExpectsResponse, 0, 0, nullptr);
  ::mojo::internal::MessageFragment<
      jni::mojom::internal::JniResultIface_Add_Params_Data>
      params(request);
  params.Allocate();
  params->a = 15;
  params->b = 27;

  base::android::ScopedJavaLocalRef<jbyteArray> j_response =
      bridge.Invoke(env, std::move(request));
  ASSERT_TRUE(j_response);

  std::vector<uint8_t> response_bytes;
  base::android::JavaByteArrayToByteVector(env, j_response, &response_bytes);
  Message response_message(response_bytes, {});

  jni::mojom::JniResultIface_Add_ResponseParam_ResultPtr result;
  ASSERT_TRUE(jni::mojom::JniResultIface_Add_ResponseParam_Result::
                  DeserializeFromMessage(std::move(response_message), &result));
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_success());
  EXPECT_EQ(42, result->get_success());
}

TEST(MojoJniBridgeTest, JniSerializeRejectsNullPtr) {
  JNIEnv* env = base::android::AttachCurrentThread();
  RectPtr null_rect;
  EXPECT_DEATH_IF_SUPPORTED(MojoDirectJniSerialize(env, null_rect), "");
}

TEST(MojoJniBridgeTest, GeneratedDirectReturnStubUnverifiedParams) {
  JNIEnv* env = base::android::AttachCurrentThread();
  TestUnverifiedJniStub stub;
  MojoJniBridge<TestUnverifiedJniStub> bridge(&stub);

  auto invoke_validate = [&](int32_t value,
                             std::optional<int32_t> optional_value,
                             const std::string& text,
                             unverified_jni::mojom::UnverifiedJniMode mode) {
    CapturingReceiver receiver;
    unverified_jni::mojom::UnverifiedJniServiceProxy proxy(&receiver);
    proxy.ValidateUnverified(value, optional_value, text, mode,
                             base::DoNothing());
    return InvokeAndDeserialize<
        unverified_jni::mojom::
            UnverifiedJniService_ValidateUnverified_ResponseParam_ResultPtr>(
        env, bridge, receiver.TakeMessage());
  };

  auto ok_present = invoke_validate(
      7, 5, "hello", unverified_jni::mojom::UnverifiedJniMode::kAllow);
  ASSERT_TRUE(ok_present);
  ASSERT_TRUE(ok_present->is_success());
  EXPECT_EQ("7:5:hello:allow", ok_present->get_success());

  auto ok_null =
      invoke_validate(3, std::nullopt, "world",
                      unverified_jni::mojom::UnverifiedJniMode::kDeny);
  ASSERT_TRUE(ok_null);
  ASSERT_TRUE(ok_null->is_success());
  EXPECT_EQ("3:none:world:deny", ok_null->get_success());

  auto err = invoke_validate(-1, 5, "hello",
                             unverified_jni::mojom::UnverifiedJniMode::kAllow);
  ASSERT_TRUE(err);
  ASSERT_TRUE(err->is_failure());
  EXPECT_EQ(400, err->get_failure()->code);
  EXPECT_EQ("negative value", err->get_failure()->message);
}

TEST(MojoJniBridgeTest, GeneratedDirectReturnStubUnverifiedTypemaps) {
  JNIEnv* env = base::android::AttachCurrentThread();
  TestUnverifiedJniTypemapStub stub;
  MojoJniBridge<TestUnverifiedJniTypemapStub> bridge(&stub);

  CapturingReceiver receiver;
  unverified_jni::mojom::UnverifiedJniTypemapServiceProxy proxy(&receiver);
  unverified::NonConstRefItem unverified_non_const{5};
  unverified::NonConstRefItem verified_non_const{6};
  proxy.ProcessTypemaps(unverified::MoveOnlyMappedItem(3),
                        unverified::NonDefaultConstructibleItem(4),
                        unverified_non_const, verified_non_const,
                        base::DoNothing());

  auto result = InvokeAndDeserialize<
      unverified_jni::mojom::
          UnverifiedJniTypemapService_ProcessTypemaps_ResponseParam_ResultPtr>(
      env, bridge, receiver.TakeMessage());
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_success());
  EXPECT_EQ(18, result->get_success());
}

}  // namespace
}  // namespace mojo::test
