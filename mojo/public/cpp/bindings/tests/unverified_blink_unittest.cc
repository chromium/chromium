// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <concepts>
#include <deque>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-blink-test-utils.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-blink.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-forward.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace mojo::test::unverified::blink_test {
namespace {

using ValidationDecision = base::expected<void, std::string>;
using ValidatorCallback = base::RepeatingCallback<ValidationDecision()>;

ValidatorCallback AlwaysPass() {
  return base::BindRepeating([]() -> ValidationDecision { return base::ok(); });
}

ValidatorCallback AlwaysFail(std::string error) {
  return base::BindRepeating(
      [](const std::string& error) -> ValidationDecision {
        return base::unexpected(error);
      },
      std::move(error));
}

class BlinkUnverifiedServiceImpl
    : public mojom::blink::UnverifiedTestServiceInterceptorForTesting {
 public:
  explicit BlinkUnverifiedServiceImpl(
      PendingReceiver<mojom::blink::UnverifiedTestService> receiver,
      ValidatorCallback validator = AlwaysPass())
      : default_validator_(std::move(validator)),
        receiver_(this, std::move(receiver)) {}

  void SetValidator(ValidatorCallback validator) {
    queued_validators_.clear();
    default_validator_ = std::move(validator);
  }

  void SetValidators(std::initializer_list<ValidatorCallback> validators) {
    queued_validators_.assign(validators.begin(), validators.end());
  }

  // mojom::blink::UnverifiedTestServiceInterceptorForTesting:
  mojom::blink::UnverifiedTestService* GetForwardingInterface() override {
    NOTREACHED();
  }

  void MyMethod(const ::blink::String& safe_string,
                Unverified<::blink::String> risky_string,
                MyMethodCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(risky_string));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(safe_string + ":" + validated.value());
  }

  void SendNullables(Unverified<std::optional<int32_t>> maybe_num,
                     Unverified<::blink::String> maybe_text,
                     SendNullablesCallback callback) override {
    auto num = ExtractOrReportBadMessage(std::move(maybe_num));
    if (!num.has_value()) {
      return;
    }
    auto text = ExtractOrReportBadMessage(std::move(maybe_text));
    if (!text.has_value()) {
      return;
    }
    int32_t sum =
        num.value().value_or(0) +
        (text.value().IsNull() ? 0
                               : static_cast<int32_t>(text.value().length()));
    std::move(callback).Run(sum);
  }

  void SendImportedArray(
      Unverified<::blink::Vector<
          unverified_imported::mojom::blink::ImportedPayloadPtr>> payloads,
      SendImportedArrayCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(payloads));
    if (!validated.has_value()) {
      return;
    }
    int32_t total = 0;
    for (const auto& payload : validated.value()) {
      total += payload->id;
    }
    std::move(callback).Run(total);
  }

  void SendImportedMap(
      Unverified<::blink::HashMap<::blink::String, ImportedForwardDeclared>>
          items,
      SendImportedMapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(items));
    if (!validated.has_value()) {
      return;
    }
    int32_t total = 0;
    for (const auto& entry : validated.value()) {
      total += entry.value.value;
    }
    std::move(callback).Run(total);
  }

  void SendImportedHashMap(
      Unverified<::blink::HashMap<
          unverified_imported::mojom::blink::ImportedEnum,
          unverified_imported::mojom::blink::ImportedPayloadPtr>> entries,
      SendImportedHashMapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(entries));
    if (!validated.has_value()) {
      return;
    }
    int32_t total = 0;
    for (const auto& entry : validated.value()) {
      total += entry.value->id;
    }
    std::move(callback).Run(total);
  }

 private:
  template <typename T>
  base::expected<T, std::string> ExtractOrReportBadMessage(
      Unverified<T> param) {
    auto validated = std::move(param).Extract(
        [this](const T&) -> ValidationDecision { return RunValidator(); });
    if (!validated.has_value()) {
      mojo::ReportBadMessage(validated.error());
      receiver_.reset();
    }
    return validated;
  }

  ValidationDecision RunValidator() {
    if (!queued_validators_.empty()) {
      ValidatorCallback next = std::move(queued_validators_.front());
      queued_validators_.pop_front();
      return next.Run();
    }
    return default_validator_.Run();
  }

  ValidatorCallback default_validator_;
  std::deque<ValidatorCallback> queued_validators_;
  Receiver<mojom::blink::UnverifiedTestService> receiver_;
};

TEST(BlinkUnverifiedTest, BlinkStringsAndNullableStrings) {
  base::test::SingleThreadTaskEnvironment task_environment;

  Remote<mojom::blink::UnverifiedTestService> remote;
  BlinkUnverifiedServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojom::blink::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

  // [Unverified] string wraps ::blink::String.
  ASSERT_EQ(::blink::String("ok:valid"),
            waiter.MyMethod(::blink::String("ok"), ::blink::String("valid")));
  ASSERT_EQ(::blink::String("ok:direct"),
            mojom::blink::UnverifiedTestServiceAsyncWaiter(&service).MyMethod(
                ::blink::String("ok"), ::blink::String("direct")));
  {
    Remote<mojom::blink::UnverifiedTestService> fail_remote;
    BlinkUnverifiedServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("blink string rejected"));
    BadMessageObserver bad_message;
    base::RunLoop disconnect_loop;
    fail_remote.set_disconnect_handler(disconnect_loop.QuitClosure());
    fail_remote->MyMethod(::blink::String("ok"), ::blink::String("valid"),
                          base::DoNothing());
    ASSERT_EQ("blink string rejected", bad_message.WaitForBadMessage());
    disconnect_loop.Run();
  }

  // [Unverified] string? wraps ::blink::String (nullable via IsNull()).
  ASSERT_EQ(0, waiter.SendNullables(std::nullopt, ::blink::String()));
  ASSERT_EQ(14, waiter.SendNullables(10, ::blink::String("four")));
  {
    Remote<mojom::blink::UnverifiedTestService> fail_remote;
    BlinkUnverifiedServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver());
    fail_service.SetValidators(
        {AlwaysPass(), AlwaysFail("blink nullable string rejected")});
    BadMessageObserver bad_message;
    fail_remote->SendNullables(10, ::blink::String("four"), base::DoNothing());
    EXPECT_EQ("blink nullable string rejected",
              bad_message.WaitForBadMessage());
  }
}

TEST(BlinkUnverifiedTest, BlinkVectorAndHashMapContainers) {
  base::test::SingleThreadTaskEnvironment task_environment;

  Remote<mojom::blink::UnverifiedTestService> remote;
  BlinkUnverifiedServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojom::blink::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

  // 1. [Unverified] array<ImportedPayload> mapped to blink::Vector.
  {
    ::blink::Vector<unverified_imported::mojom::blink::ImportedPayloadPtr>
        empty;
    ASSERT_EQ(0, waiter.SendImportedArray(std::move(empty)));

    ::blink::Vector<unverified_imported::mojom::blink::ImportedPayloadPtr>
        payloads;
    payloads.push_back(
        unverified_imported::mojom::blink::ImportedPayload::New(10));
    payloads.push_back(
        unverified_imported::mojom::blink::ImportedPayload::New(25));
    ASSERT_EQ(35, waiter.SendImportedArray(std::move(payloads)));

    Remote<mojom::blink::UnverifiedTestService> fail_remote;
    BlinkUnverifiedServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver());
    fail_service.SetValidator(AlwaysFail("blink vector rejected"));
    BadMessageObserver bad_message;
    ::blink::Vector<unverified_imported::mojom::blink::ImportedPayloadPtr>
        bad_payloads;
    bad_payloads.push_back(
        unverified_imported::mojom::blink::ImportedPayload::New(10));
    fail_remote->SendImportedArray(std::move(bad_payloads), base::DoNothing());
    ASSERT_EQ("blink vector rejected", bad_message.WaitForBadMessage());
  }

  // 2. [Unverified] map<string, ImportedForwardDeclared> mapped to
  // blink::HashMap.
  {
    ::blink::HashMap<::blink::String, ImportedForwardDeclared> items;
    items.insert(::blink::String("a"), ImportedForwardDeclared{.value = 3});
    items.insert(::blink::String("b"), ImportedForwardDeclared{.value = 7});
    ASSERT_EQ(10, waiter.SendImportedMap(std::move(items)));

    Remote<mojom::blink::UnverifiedTestService> fail_remote;
    BlinkUnverifiedServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("blink map rejected"));
    BadMessageObserver bad_message;
    ::blink::HashMap<::blink::String, ImportedForwardDeclared> bad_items;
    bad_items.insert(::blink::String("a"), ImportedForwardDeclared{.value = 3});
    fail_remote->SendImportedMap(std::move(bad_items), base::DoNothing());
    ASSERT_EQ("blink map rejected", bad_message.WaitForBadMessage());
  }

  // 3. [Unverified] hash_map<ImportedEnum, ImportedPayload> mapped to
  // blink::HashMap.
  {
    ::blink::HashMap<unverified_imported::mojom::blink::ImportedEnum,
                     unverified_imported::mojom::blink::ImportedPayloadPtr>
        entries;
    entries.insert(unverified_imported::mojom::blink::ImportedEnum::kFirst,
                   unverified_imported::mojom::blink::ImportedPayload::New(4));
    entries.insert(unverified_imported::mojom::blink::ImportedEnum::kSecond,
                   unverified_imported::mojom::blink::ImportedPayload::New(6));
    ASSERT_EQ(10, waiter.SendImportedHashMap(std::move(entries)));

    Remote<mojom::blink::UnverifiedTestService> fail_remote;
    BlinkUnverifiedServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("blink hash_map rejected"));
    BadMessageObserver bad_message;
    ::blink::HashMap<unverified_imported::mojom::blink::ImportedEnum,
                     unverified_imported::mojom::blink::ImportedPayloadPtr>
        bad_entries;
    bad_entries.insert(
        unverified_imported::mojom::blink::ImportedEnum::kFirst,
        unverified_imported::mojom::blink::ImportedPayload::New(4));
    fail_remote->SendImportedHashMap(std::move(bad_entries), base::DoNothing());
    EXPECT_EQ("blink hash_map rejected", bad_message.WaitForBadMessage());
  }
}

// Non-blink -forward.h forward-declares Proxy (incomplete); Blink Proxy shares
// InterfaceBase and nested-enum callback aliases with Blink Interface.
using BlinkService = mojom::blink::UnverifiedTestService;
static_assert(![]<typename T>() {
  return requires { sizeof(T); };
}.template operator()<mojom::UnverifiedTestServiceProxy>());
static_assert(std::derived_from<BlinkService::Proxy_, BlinkService::Base_>);
static_assert(std::same_as<BlinkService::Proxy_::SendNestedEnumCallback,
                           BlinkService::SendNestedEnumCallback>);

}  // namespace
}  // namespace mojo::test::unverified::blink_test
