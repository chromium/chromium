// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <concepts>
#include <deque>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_future.h"
#include "base/threading/thread.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "mojo/public/cpp/bindings/shared_associated_remote.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "mojo/public/cpp/bindings/tests/bindings_test_base.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-test-utils.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom.h"
#include "mojo/public/cpp/bindings/unverified.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace mojo::test::unverified {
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

class PingTargetImpl : public mojom::PingTarget {
 public:
  explicit PingTargetImpl(PendingReceiver<mojom::PingTarget> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Ping(int32_t nonce, PingCallback callback) override {
    std::move(callback).Run(nonce + 1000);
  }

 private:
  Receiver<mojom::PingTarget> receiver_;
};

class AssociatedChildImpl : public mojom::AssociatedChild {
 public:
  AssociatedChildImpl() = default;

  void Bind(PendingAssociatedReceiver<mojom::AssociatedChild> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  void SetValidator(ValidatorCallback validator) {
    validator_ = std::move(validator);
  }

  void SendChildValue(Unverified<int32_t> value,
                      SendChildValueCallback callback) override {
    base::expected<int32_t, std::string> validated =
        std::move(value).Extract([this](const int32_t&) -> ValidationDecision {
          return validator_.Run();
        });
    if (!validated.has_value()) {
      mojo::ReportBadMessage(validated.error());
      receiver_.reset();
      return;
    }
    std::move(callback).Run(validated.value() * 2);
  }

 private:
  ValidatorCallback validator_ = AlwaysPass();
  AssociatedReceiver<mojom::AssociatedChild> receiver_{this};
};

class DirectReturnServiceImpl
    : public mojom::DirectReturnUnverifiedServiceDirectReturnStub {
 public:
  void SetValidator(ValidatorCallback validator) {
    validator_ = std::move(validator);
  }

  ValidatePositiveResult ValidatePositive(Unverified<int32_t> value) override {
    return std::move(value).Extract(
        [this](const int32_t&) -> ValidationDecision {
          return validator_.Run();
        });
  }

  void ValidatePositiveAsync(Unverified<int32_t> value,
                             int32_t offset,
                             ValidatePositiveAsyncCallback callback) override {
    auto validated =
        std::move(value).Extract([this](const int32_t&) -> ValidationDecision {
          return validator_.Run();
        });
    if (!validated.has_value()) {
      std::move(callback).Run(base::unexpected(std::move(validated).error()));
      return;
    }
    std::move(callback).Run(base::ok(validated.value() + offset));
  }

 private:
  ValidatorCallback validator_ = AlwaysPass();
};

class UnverifiedTestServiceImpl : public mojom::UnverifiedTestService {
 public:
  explicit UnverifiedTestServiceImpl(ValidatorCallback validator = AlwaysPass())
      : default_validator_(std::move(validator)) {}
  explicit UnverifiedTestServiceImpl(
      PendingReceiver<mojom::UnverifiedTestService> receiver,
      ValidatorCallback validator = AlwaysPass())
      : default_validator_(std::move(validator)),
        receiver_(this, std::move(receiver)) {}
  ~UnverifiedTestServiceImpl() override = default;

  void Bind(PendingReceiver<mojom::UnverifiedTestService> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  void SetValidator(ValidatorCallback validator) {
    queued_validators_.clear();
    default_validator_ = std::move(validator);
  }

  void SetValidators(std::initializer_list<ValidatorCallback> validators) {
    queued_validators_.assign(validators.begin(), validators.end());
  }

  int32_t last_primitive() const { return last_primitive_; }
  void set_primitive_received_closure(base::OnceClosure closure) {
    primitive_received_closure_ = std::move(closure);
  }

  // mojom::UnverifiedTestService:
  void MyMethod(const std::string& safe_string,
                Unverified<std::string> risky_string,
                MyMethodCallback callback) override {
    base::expected<std::string, std::string> validated_string =
        ExtractOrReportBadMessage(std::move(risky_string));
    if (!validated_string.has_value()) {
      return;
    }
    std::move(callback).Run(safe_string + ":" + validated_string.value());
  }

  void SendPrimitive(Unverified<int32_t> value) override {
    base::expected<int32_t, std::string> validated =
        ExtractOrReportBadMessage(std::move(value));
    if (!validated.has_value()) {
      return;
    }
    last_primitive_ = validated.value();
    if (primitive_received_closure_) {
      std::move(primitive_received_closure_).Run();
    }
  }

  void SendNestedEnum(Unverified<Mode> mode,
                      SendNestedEnumCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(mode));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value());
  }

  void SendNullables(Unverified<std::optional<int32_t>> maybe_num,
                     Unverified<std::optional<std::string>> maybe_text,
                     SendNullablesCallback callback) override {
    auto num = ExtractOrReportBadMessage(std::move(maybe_num));
    if (!num.has_value()) {
      return;
    }
    auto text = ExtractOrReportBadMessage(std::move(maybe_text));
    if (!text.has_value()) {
      return;
    }

    int32_t total = num.value().value_or(0);
    if (text.value().has_value()) {
      total += static_cast<int32_t>(text.value()->size());
    }
    std::move(callback).Run(total);
  }

  void SendCopyableTypemap(Unverified<CopyableItem> item,
                           SendCopyableTypemapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value().code + validated.value().tag);
  }

  void SendMoveOnlyStruct(Unverified<mojom::MoveOnlyItemPtr> item,
                          SendMoveOnlyStructCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    mojom::MoveOnlyItemPtr owned = std::move(validated).value();
    std::move(callback).Run(owned->id, std::move(owned->label));
  }

  void SendMoveOnlyTypemap(Unverified<MoveOnlyMappedItem> item,
                           SendMoveOnlyTypemapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    MoveOnlyMappedItem owned = std::move(validated).value();
    std::move(callback).Run(owned.token());
  }

  void SendNonDefaultConstructible(
      Unverified<NonDefaultConstructibleItem> item,
      SendNonDefaultConstructibleCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value().id());
  }

  void SendStructWithPendingRemote(
      Unverified<mojom::PingTargetHolderPtr> holder,
      int32_t nonce,
      SendStructWithPendingRemoteCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(holder));
    if (!validated.has_value()) {
      return;
    }
    Remote<mojom::PingTarget> bound(std::move(validated.value()->target));
    auto* raw = bound.get();
    raw->Ping(nonce,
              base::BindOnce([](Remote<mojom::PingTarget>,
                                SendStructWithPendingRemoteCallback cb,
                                int32_t echoed) { std::move(cb).Run(echoed); },
                             std::move(bound), std::move(callback)));
  }

  void SendImported(
      Unverified<unverified_imported::mojom::ImportedPayloadPtr> payload,
      SendImportedCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(payload));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value()->id);
  }

  void SendImportedForwardDeclared(
      Unverified<ImportedForwardDeclared> item,
      SendImportedForwardDeclaredCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value().value);
  }

  void SendImportedArray(
      Unverified<std::vector<unverified_imported::mojom::ImportedPayloadPtr>>
          payloads,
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
      Unverified<base::flat_map<std::string, ImportedForwardDeclared>> items,
      SendImportedMapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(items));
    if (!validated.has_value()) {
      return;
    }
    int32_t total = 0;
    for (const auto& entry : validated.value()) {
      total += entry.second.value;
    }
    std::move(callback).Run(total);
  }

  void SendImportedHashMap(
      Unverified<absl::flat_hash_map<
          unverified_imported::mojom::ImportedEnum,
          unverified_imported::mojom::ImportedPayloadPtr>> entries,
      SendImportedHashMapCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(entries));
    if (!validated.has_value()) {
      return;
    }
    int32_t total = 0;
    for (const auto& entry : validated.value()) {
      total += entry.second->id;
    }
    std::move(callback).Run(total);
  }

  void SendUnion(Unverified<mojom::LocalInlineUnionPtr> value,
                 SendUnionCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(value));
    if (!validated.has_value()) {
      return;
    }
    const auto& owned = validated.value();
    int32_t result =
        owned->is_number() ? owned->get_number() : (owned->get_flag() ? 1 : 0);
    std::move(callback).Run(result);
  }

  void SendImportedUnion(
      Unverified<unverified_imported::mojom::ImportedUnionPtr> value,
      SendImportedUnionCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(value));
    if (!validated.has_value()) {
      return;
    }
    const auto& owned = validated.value();
    int32_t result = 0;
    if (owned) {
      result = owned->is_number()
                   ? owned->get_number()
                   : static_cast<int32_t>(owned->get_text().size());
    }
    std::move(callback).Run(result);
  }

  void SendNullableImported(
      Unverified<unverified_imported::mojom::ImportedPayloadPtr> payload,
      Unverified<std::optional<ImportedForwardDeclared>> item,
      Unverified<std::optional<unverified_imported::mojom::ImportedEnum>> kind,
      SendNullableImportedCallback callback) override {
    auto validated_payload = ExtractOrReportBadMessage(std::move(payload));
    if (!validated_payload.has_value()) {
      return;
    }
    auto validated_item = ExtractOrReportBadMessage(std::move(item));
    if (!validated_item.has_value()) {
      return;
    }
    auto validated_kind = ExtractOrReportBadMessage(std::move(kind));
    if (!validated_kind.has_value()) {
      return;
    }

    int32_t total =
        (validated_payload.value() ? validated_payload.value()->id : 0) +
        (validated_item.value().has_value() ? validated_item.value()->value
                                            : 0) +
        (validated_kind.value().has_value()
             ? (*validated_kind.value() ==
                        unverified_imported::mojom::ImportedEnum::kSecond
                    ? 2
                    : 1)
             : 0);
    std::move(callback).Run(total);
  }

  void SendNonConstRef(Unverified<NonConstRefItem> item,
                       SendNonConstRefCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(item));
    if (!validated.has_value()) {
      return;
    }
    // Ownership was transferred; mutate locally before replying.
    validated.value().value += 100;
    std::move(callback).Run(validated.value().value);
  }

  void SendMixedNonConstRef(Unverified<mojom::MoveOnlyItemPtr> item,
                            const NonConstRefItem& mutable_item,
                            SendMixedNonConstRefCallback callback) override {
    auto validated_item = ExtractOrReportBadMessage(std::move(item));
    if (!validated_item.has_value()) {
      return;
    }
    std::move(callback).Run(validated_item.value()->id + mutable_item.value);
  }

  void SendMultipleUnverified(
      Unverified<int32_t> first,
      Unverified<std::string> second,
      SendMultipleUnverifiedCallback callback) override {
    auto v1 = ExtractOrReportBadMessage(std::move(first));
    if (!v1.has_value()) {
      // Return early without extracting `second`.
      return;
    }
    auto v2 = ExtractOrReportBadMessage(std::move(second));
    if (!v2.has_value()) {
      return;
    }
    std::move(callback).Run(true);
  }

  void SyncCheck(Unverified<int32_t> input,
                 SyncCheckCallback callback) override {
    auto validated = ExtractOrReportBadMessage(std::move(input));
    if (!validated.has_value()) {
      return;
    }
    std::move(callback).Run(validated.value() + 10);
  }

  void BindAssociatedChild(
      PendingAssociatedReceiver<mojom::AssociatedChild> receiver) override {
    child_.Bind(std::move(receiver));
  }

 protected:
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

 private:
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
  int32_t last_primitive_ = 0;
  base::OnceClosure primitive_received_closure_;
  AssociatedChildImpl child_;
  Receiver<mojom::UnverifiedTestService> receiver_{this};
};

// Overrides the non_const_ref optimization overload on SendMixedNonConstRef.
class CustomNonConstRefOverloadServiceImpl : public UnverifiedTestServiceImpl {
 public:
  using UnverifiedTestServiceImpl::SendMixedNonConstRef;

  void SendMixedNonConstRef(Unverified<mojom::MoveOnlyItemPtr> item,
                            NonConstRefItem& mutable_item,
                            SendMixedNonConstRefCallback callback) override {
    auto validated_item = ExtractOrReportBadMessage(std::move(item));
    if (!validated_item.has_value()) {
      return;
    }
    mutable_item.value += 200;
    std::move(callback).Run(validated_item.value()->id + mutable_item.value);
  }
};

using UnverifiedBindingsTest = BindingsTestBase;

TEST_F(UnverifiedBindingsTest, ProposalStringPrimitiveAndEnumEndToEnd) {
  Remote<mojom::UnverifiedTestService> remote;
  UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojom::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

  // Valid request matching the Proposal example.
  ASSERT_EQ("safe:ok", waiter.MyMethod("safe", "ok"));
  ASSERT_EQ(mojom::UnverifiedTestService::Mode::kAllow,
            waiter.SendNestedEnum(mojom::UnverifiedTestService::Mode::kAllow));
  ASSERT_EQ(mojom::UnverifiedTestService::Mode::kDeny,
            waiter.SendNestedEnum(mojom::UnverifiedTestService::Mode::kDeny));

  // One-way primitive valid + invalid.
  {
    base::RunLoop loop;
    service.set_primitive_received_closure(loop.QuitClosure());
    remote->SendPrimitive(42);
    loop.Run();
    ASSERT_EQ(42, service.last_primitive());
  }
  {
    service.SetValidator(AlwaysFail("primitive rejected"));
    BadMessageObserver bad_message;
    remote->SendPrimitive(42);
    ASSERT_EQ("primitive rejected", bad_message.WaitForBadMessage());
  }

  // Request-with-response validation failure reports bad message and closes
  // pipe cleanly.
  {
    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(), AlwaysFail("Too Big"));
    BadMessageObserver bad_message;
    base::RunLoop disconnect_loop;
    fail_remote.set_disconnect_handler(disconnect_loop.QuitClosure());

    fail_remote->MyMethod("safe", "risky", base::DoNothing());
    ASSERT_EQ("Too Big", bad_message.WaitForBadMessage());
    disconnect_loop.Run();
  }
}

TEST_F(UnverifiedBindingsTest,
       NullablesMoveOnlyTypemapsImportedAndPendingRemote) {
  Remote<mojom::UnverifiedTestService> remote;
  UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojom::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

  // Nullable types (both nullopt and engaged), plus validation failure.
  ASSERT_EQ(0, waiter.SendNullables(std::nullopt, std::nullopt));
  ASSERT_EQ(14, waiter.SendNullables(10, "four"));
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(r2.BindNewPipeAndPassReceiver());
    s2.SetValidators({AlwaysPass(), AlwaysFail("nullable text rejected")});
    BadMessageObserver bad_message;
    r2->SendNullables(10, "four", base::DoNothing());
    ASSERT_EQ("nullable text rejected", bad_message.WaitForBadMessage());
  }

  // Copyable typemap valid + invalid.
  ASSERT_EQ(15, waiter.SendCopyableTypemap(CopyableItem{.code = 10, .tag = 5}));
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(r2.BindNewPipeAndPassReceiver(),
                                 AlwaysFail("copyable rejected"));
    BadMessageObserver bad_message;
    r2->SendCopyableTypemap(CopyableItem{.code = 10, .tag = 5},
                            base::DoNothing());
    ASSERT_EQ("copyable rejected", bad_message.WaitForBadMessage());
  }

  // Move-only Mojom StructPtr valid + invalid.
  {
    int32_t out_id = 0;
    std::string out_label;
    waiter.SendMoveOnlyStruct(mojom::MoveOnlyItem::New(7, "seven"), &out_id,
                              &out_label);
    ASSERT_EQ(7, out_id);
    ASSERT_EQ("seven", out_label);
  }
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(r2.BindNewPipeAndPassReceiver(),
                                 AlwaysFail("move-only struct rejected"));
    BadMessageObserver bad_message;
    r2->SendMoveOnlyStruct(mojom::MoveOnlyItem::New(7, "seven"),
                           base::DoNothing());
    ASSERT_EQ("move-only struct rejected", bad_message.WaitForBadMessage());
  }

  // Move-only typemapped type valid + invalid.
  ASSERT_EQ(99, waiter.SendMoveOnlyTypemap(MoveOnlyMappedItem(99)));
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(r2.BindNewPipeAndPassReceiver(),
                                 AlwaysFail("move-only typemap rejected"));
    BadMessageObserver bad_message;
    r2->SendMoveOnlyTypemap(MoveOnlyMappedItem(99), base::DoNothing());
    ASSERT_EQ("move-only typemap rejected", bad_message.WaitForBadMessage());
  }

  // Non-default-constructible typemapped type valid + invalid.
  ASSERT_EQ(
      88, waiter.SendNonDefaultConstructible(NonDefaultConstructibleItem(88)));
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(
        r2.BindNewPipeAndPassReceiver(),
        AlwaysFail("non-default-constructible rejected"));
    BadMessageObserver bad_message;
    r2->SendNonDefaultConstructible(NonDefaultConstructibleItem(88),
                                    base::DoNothing());
    ASSERT_EQ("non-default-constructible rejected",
              bad_message.WaitForBadMessage());
  }

  // Struct containing PendingRemote parameter.
  {
    PendingRemote<mojom::PingTarget> ping_remote;
    PingTargetImpl ping_impl(ping_remote.InitWithNewPipeAndPassReceiver());
    ASSERT_EQ(1023,
              waiter.SendStructWithPendingRemote(
                  mojom::PingTargetHolder::New(std::move(ping_remote)), 23));
  }

  // Imported structs (plain and forward-declared typemap).
  ASSERT_EQ(33, waiter.SendImported(
                    unverified_imported::mojom::ImportedPayload::New(33)));
  EXPECT_EQ(44, waiter.SendImportedForwardDeclared(
                    ImportedForwardDeclared{.value = 44}));
}

TEST_F(UnverifiedBindingsTest, ContainersUnionsAndNullableImported) {
  Remote<mojom::UnverifiedTestService> remote;
  UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());
  mojom::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

  // 1. [Unverified] array<ImportedPayload>.
  {
    std::vector<unverified_imported::mojom::ImportedPayloadPtr> empty;
    ASSERT_EQ(0, waiter.SendImportedArray(std::move(empty)));

    std::vector<unverified_imported::mojom::ImportedPayloadPtr> payloads;
    payloads.push_back(unverified_imported::mojom::ImportedPayload::New(10));
    payloads.push_back(unverified_imported::mojom::ImportedPayload::New(25));
    ASSERT_EQ(35, waiter.SendImportedArray(std::move(payloads)));

    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("imported array rejected"));
    BadMessageObserver bad_message;
    std::vector<unverified_imported::mojom::ImportedPayloadPtr> bad_payloads;
    bad_payloads.push_back(
        unverified_imported::mojom::ImportedPayload::New(10));
    fail_remote->SendImportedArray(std::move(bad_payloads), base::DoNothing());
    ASSERT_EQ("imported array rejected", bad_message.WaitForBadMessage());
  }

  // 2. [Unverified] map<string, ImportedForwardDeclared>.
  {
    base::flat_map<std::string, ImportedForwardDeclared> items{
        {"a", ImportedForwardDeclared{.value = 3}},
        {"b", ImportedForwardDeclared{.value = 7}},
    };
    ASSERT_EQ(10, waiter.SendImportedMap(std::move(items)));

    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("imported map rejected"));
    BadMessageObserver bad_message;
    base::flat_map<std::string, ImportedForwardDeclared> bad_items{
        {"a", ImportedForwardDeclared{.value = 3}},
    };
    fail_remote->SendImportedMap(std::move(bad_items), base::DoNothing());
    ASSERT_EQ("imported map rejected", bad_message.WaitForBadMessage());
  }

  // 3. [Unverified] hash_map<ImportedEnum, ImportedPayload>.
  {
    absl::flat_hash_map<unverified_imported::mojom::ImportedEnum,
                        unverified_imported::mojom::ImportedPayloadPtr>
        entries;
    entries.emplace(unverified_imported::mojom::ImportedEnum::kFirst,
                    unverified_imported::mojom::ImportedPayload::New(4));
    entries.emplace(unverified_imported::mojom::ImportedEnum::kSecond,
                    unverified_imported::mojom::ImportedPayload::New(6));
    ASSERT_EQ(10, waiter.SendImportedHashMap(std::move(entries)));

    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("imported hash_map rejected"));
    BadMessageObserver bad_message;
    absl::flat_hash_map<unverified_imported::mojom::ImportedEnum,
                        unverified_imported::mojom::ImportedPayloadPtr>
        bad_entries;
    bad_entries.emplace(unverified_imported::mojom::ImportedEnum::kFirst,
                        unverified_imported::mojom::ImportedPayload::New(4));
    fail_remote->SendImportedHashMap(std::move(bad_entries), base::DoNothing());
    ASSERT_EQ("imported hash_map rejected", bad_message.WaitForBadMessage());
  }

  // 4. [Unverified] LocalInlineUnion (local inlined union).
  {
    ASSERT_EQ(12, waiter.SendUnion(mojom::LocalInlineUnion::NewNumber(12)));
    ASSERT_EQ(1, waiter.SendUnion(mojom::LocalInlineUnion::NewFlag(true)));
    ASSERT_EQ(0, waiter.SendUnion(mojom::LocalInlineUnion::NewFlag(false)));

    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("local union rejected"));
    BadMessageObserver bad_message;
    fail_remote->SendUnion(mojom::LocalInlineUnion::NewNumber(12),
                           base::DoNothing());
    ASSERT_EQ("local union rejected", bad_message.WaitForBadMessage());
  }

  // 5. [Unverified] ImportedUnion? (nullable imported non-inlined union).
  {
    ASSERT_EQ(0, waiter.SendImportedUnion(nullptr));
    ASSERT_EQ(7, waiter.SendImportedUnion(
                     unverified_imported::mojom::ImportedUnion::NewNumber(7)));
    ASSERT_EQ(5,
              waiter.SendImportedUnion(
                  unverified_imported::mojom::ImportedUnion::NewText("hello")));

    Remote<mojom::UnverifiedTestService> fail_remote;
    UnverifiedTestServiceImpl fail_service(
        fail_remote.BindNewPipeAndPassReceiver(),
        AlwaysFail("imported union rejected"));
    BadMessageObserver bad_message;
    fail_remote->SendImportedUnion(
        unverified_imported::mojom::ImportedUnion::NewNumber(7),
        base::DoNothing());
    ASSERT_EQ("imported union rejected", bad_message.WaitForBadMessage());
  }

  // 6. [Unverified] nullable imported structs (plain & forward-declared) &
  // enum.
  {
    ASSERT_EQ(0,
              waiter.SendNullableImported(nullptr, std::nullopt, std::nullopt));
    ASSERT_EQ(32, waiter.SendNullableImported(
                      unverified_imported::mojom::ImportedPayload::New(10),
                      ImportedForwardDeclared{.value = 20},
                      unverified_imported::mojom::ImportedEnum::kSecond));

    {
      Remote<mojom::UnverifiedTestService> fail_remote;
      UnverifiedTestServiceImpl fail_service(
          fail_remote.BindNewPipeAndPassReceiver());
      fail_service.SetValidators({AlwaysFail("nullable payload rejected")});
      BadMessageObserver bad_message;
      fail_remote->SendNullableImported(
          unverified_imported::mojom::ImportedPayload::New(10), std::nullopt,
          std::nullopt, base::DoNothing());
      ASSERT_EQ("nullable payload rejected", bad_message.WaitForBadMessage());
    }
    {
      Remote<mojom::UnverifiedTestService> fail_remote;
      UnverifiedTestServiceImpl fail_service(
          fail_remote.BindNewPipeAndPassReceiver());
      fail_service.SetValidators(
          {AlwaysPass(), AlwaysFail("nullable typemap rejected")});
      BadMessageObserver bad_message;
      fail_remote->SendNullableImported(nullptr,
                                        ImportedForwardDeclared{.value = 20},
                                        std::nullopt, base::DoNothing());
      EXPECT_EQ("nullable typemap rejected", bad_message.WaitForBadMessage());
    }
  }
}

TEST_F(UnverifiedBindingsTest, NonConstRefAndMultipleUnverifiedParams) {
  // 1. Default non_const_ref forwarding and [Unverified] NonConstRefItem.
  {
    Remote<mojom::UnverifiedTestService> remote;
    UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());
    mojom::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

    ASSERT_EQ(107, waiter.SendNonConstRef(NonConstRefItem{.value = 7}));
    ASSERT_EQ(25, waiter.SendMixedNonConstRef(mojom::MoveOnlyItem::New(5, "x"),
                                              NonConstRefItem{.value = 20}));
  }

  // 2. Custom non_const_ref overload alongside an [Unverified] inlined struct.
  {
    Remote<mojom::UnverifiedTestService> remote;
    CustomNonConstRefOverloadServiceImpl service;
    service.Bind(remote.BindNewPipeAndPassReceiver());
    mojom::UnverifiedTestServiceAsyncWaiter waiter(remote.get());

    ASSERT_EQ(225, waiter.SendMixedNonConstRef(mojom::MoveOnlyItem::New(5, "x"),
                                               NonConstRefItem{.value = 20}));
  }

  // 3. Multiple [Unverified] parameters: first fails (second unextracted),
  // second fails, and both succeed.
  {
    Remote<mojom::UnverifiedTestService> r1;
    UnverifiedTestServiceImpl s1(r1.BindNewPipeAndPassReceiver());
    int validator_calls = 0;
    s1.SetValidators({
        base::BindLambdaForTesting([&]() -> ValidationDecision {
          ++validator_calls;
          return base::unexpected("first invalid");
        }),
        base::BindLambdaForTesting([&]() -> ValidationDecision {
          ++validator_calls;
          return base::ok();
        }),
    });
    BadMessageObserver bad_message;
    r1->SendMultipleUnverified(1, "ok", base::DoNothing());
    ASSERT_EQ("first invalid", bad_message.WaitForBadMessage());
    ASSERT_EQ(1, validator_calls);
  }
  {
    Remote<mojom::UnverifiedTestService> r2;
    UnverifiedTestServiceImpl s2(r2.BindNewPipeAndPassReceiver());
    s2.SetValidators({AlwaysPass(), AlwaysFail("second invalid")});
    BadMessageObserver bad_message;
    r2->SendMultipleUnverified(1, "ok", base::DoNothing());
    ASSERT_EQ("second invalid", bad_message.WaitForBadMessage());
  }
  {
    Remote<mojom::UnverifiedTestService> r3;
    UnverifiedTestServiceImpl s3(r3.BindNewPipeAndPassReceiver());
    mojom::UnverifiedTestServiceAsyncWaiter waiter(r3.get());
    EXPECT_TRUE(waiter.SendMultipleUnverified(1, "valid"));
  }
}

TEST_F(UnverifiedBindingsTest, SyncDirectReturnStubAndRemoteVariants) {
  // 1. Sync method valid + validation failure.
  {
    Remote<mojom::UnverifiedTestService> remote;
    UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());
    int32_t out = 0;
    ASSERT_TRUE(remote->SyncCheck(5, &out));
    ASSERT_EQ(15, out);

    service.SetValidator(AlwaysFail("sync rejected"));
    BadMessageObserver bad_message;
    ASSERT_FALSE(remote->SyncCheck(5, &out));
    ASSERT_EQ("sync rejected", bad_message.WaitForBadMessage());
  }

  // 2. [GenerateDirectReturnStub] interface with [Unverified] parameter.
  {
    DirectReturnServiceImpl direct_stub;
    mojom::DirectReturnUnverifiedServiceBridge bridge(&direct_stub);
    Remote<mojom::DirectReturnUnverifiedService> direct_remote;
    Receiver<mojom::DirectReturnUnverifiedService> direct_receiver(
        &bridge, direct_remote.BindNewPipeAndPassReceiver());

    base::test::TestFuture<base::expected<int32_t, std::string>> future;
    direct_remote->ValidatePositive(9, future.GetCallback());
    ASSERT_THAT(future.Take(), base::test::ValueIs(9));

    direct_stub.SetValidator(AlwaysFail("must be positive"));
    direct_remote->ValidatePositive(9, future.GetCallback());
    ASSERT_THAT(future.Take(), base::test::ErrorIs("must be positive"));

    direct_stub.SetValidator(AlwaysPass());
    direct_remote->ValidatePositiveAsync(9, 3, future.GetCallback());
    ASSERT_THAT(future.Take(), base::test::ValueIs(12));

    direct_stub.SetValidator(AlwaysFail("must be positive"));
    direct_remote->ValidatePositiveAsync(9, 3, future.GetCallback());
    ASSERT_THAT(future.Take(), base::test::ErrorIs("must be positive"));
  }

  // 3. AssociatedRemote, SharedAssociatedRemote, and AssociatedRemoteSet.
  {
    Remote<mojom::UnverifiedTestService> remote;
    UnverifiedTestServiceImpl service(remote.BindNewPipeAndPassReceiver());

    AssociatedRemote<mojom::AssociatedChild> child_remote;
    remote->BindAssociatedChild(child_remote.BindNewEndpointAndPassReceiver());
    mojom::AssociatedChildAsyncWaiter child_waiter(child_remote.get());
    ASSERT_EQ(24, child_waiter.SendChildValue(12));

    SharedAssociatedRemote<mojom::AssociatedChild> shared_child(
        child_remote.Unbind());
    base::test::TestFuture<int32_t> child_future;
    shared_child->SendChildValue(15, child_future.GetCallback());
    ASSERT_EQ(30, child_future.Take());

    PendingAssociatedRemote<mojom::AssociatedChild> assoc_pending;
    AssociatedChildImpl assoc_impl;
    assoc_impl.Bind(assoc_pending.InitWithNewEndpointAndPassReceiver());
    assoc_pending.EnableUnassociatedUsage();
    AssociatedRemoteSet<mojom::AssociatedChild> assoc_set;
    RemoteSetElementId assoc_id = assoc_set.Add(std::move(assoc_pending));
    assoc_set.Get(assoc_id)->SendChildValue(21, child_future.GetCallback());
    ASSERT_EQ(42, child_future.Take());
  }

  // 4. RemoteSet::Get() with an [Unverified] interface.
  {
    PendingRemote<mojom::UnverifiedTestService> pending_remote;
    UnverifiedTestServiceImpl service(
        pending_remote.InitWithNewPipeAndPassReceiver());
    RemoteSet<mojom::UnverifiedTestService> remote_set;
    RemoteSetElementId id = remote_set.Add(std::move(pending_remote));

    base::test::TestFuture<std::string> future;
    remote_set.Get(id)->MyMethod("set", "ok",
                                 future.GetCallback<const std::string&>());
    ASSERT_EQ("set:ok", future.Take());
  }

  // 5. Cross-sequence SharedRemote.
  {
    base::Thread remote_thread("UnverifiedSharedRemoteThread");
    ASSERT_TRUE(remote_thread.Start());

    PendingRemote<mojom::UnverifiedTestService> pending_remote;
    auto pending_receiver = pending_remote.InitWithNewPipeAndPassReceiver();
    std::unique_ptr<UnverifiedTestServiceImpl> remote_impl;
    base::RunLoop bind_loop;
    remote_thread.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&] {
          remote_impl = std::make_unique<UnverifiedTestServiceImpl>(
              std::move(pending_receiver));
          bind_loop.Quit();
        }));
    bind_loop.Run();

    SharedRemote<mojom::UnverifiedTestService> shared_remote(
        std::move(pending_remote), remote_thread.task_runner());
    int32_t sync_out = 0;
    ASSERT_TRUE(shared_remote->SyncCheck(8, &sync_out));
    ASSERT_EQ(18, sync_out);

    base::test::TestFuture<std::string> future;
    shared_remote->MyMethod("thread", "safe",
                            future.GetCallback<const std::string&>());
    EXPECT_EQ("thread:safe", future.Take());

    shared_remote.reset();
    base::RunLoop cleanup_loop;
    remote_thread.task_runner()->PostTask(FROM_HERE,
                                          base::BindLambdaForTesting([&] {
                                            remote_impl.reset();
                                            cleanup_loop.Quit();
                                          }));
    cleanup_loop.Run();
  }

  // 6. SharedRemote, SharedAssociatedRemote, and RemoteSet can be declared as
  // members for forward-declared (incomplete) Interface types.
  struct ForwardDeclaredHolder {
    class IncompleteInterface;
    SharedRemote<IncompleteInterface> shared_remote;
    SharedAssociatedRemote<IncompleteInterface> shared_associated_remote;
    RemoteSet<IncompleteInterface> remote_set;
  };
  static_assert(sizeof(ForwardDeclaredHolder) > 0);
}

TEST_F(UnverifiedBindingsTest, ProxyInterfaceCommonAndDirectAsyncWaiter) {
  using Service = mojom::UnverifiedTestService;
  using Proxy = mojom::UnverifiedTestServiceProxy;
  using Common = mojom::UnverifiedTestServiceInterfaceCommon;
  using Direct = mojom::DirectReturnUnverifiedService;

  // Unverified interfaces share InterfaceCommon; non-unverified keep Proxy.
  static_assert(std::derived_from<mojom::PingTargetProxy, mojom::PingTarget>);
  static_assert(std::derived_from<Proxy, Service::Base_>);
  static_assert(std::derived_from<Service, Common>);
  static_assert(std::derived_from<Proxy, Common>);
  static_assert(std::same_as<Proxy::Mode, Service::Mode>);
  static_assert(std::same_as<Proxy::SendNestedEnumCallback,
                             Service::SendNestedEnumCallback>);
  static_assert(std::same_as<Direct::Proxy_::ValidatePositiveResult,
                             Direct::ValidatePositiveResult>);

  // Single-entity identity for out-of-line definitions & static constants.
  EXPECT_EQ(&Service::Uuid_, &Proxy::Uuid_);
  EXPECT_EQ(&Service::kTestIntConstant, &Proxy::kTestIntConstant);
  EXPECT_EQ(&Service::kTestStringConstant, &Proxy::kTestStringConstant);
  EXPECT_EQ(&Service::MessageToMethodInfo_, &Proxy::MessageToMethodInfo_);
  EXPECT_EQ(&Service::MessageToMethodName_, &Proxy::MessageToMethodName_);

  // MessageToMethodInfo_ keeps resolving to Service::*_Sym for symbolization.
#if !BUILDFLAG(IS_FUCHSIA)
  mojo::Message msg(Proxy::kSyncMethodOrdinals[0], 0, 0, 0, nullptr);
  EXPECT_EQ(&Service::SyncCheck_Sym::IPCStableHash,
            Proxy::MessageToMethodInfo_(msg));
#endif

  // Direct-impl AsyncWaiter covers all pass_async_waiter_params branches.
  UnverifiedTestServiceImpl impl;
  mojom::UnverifiedTestServiceAsyncWaiter waiter(&impl);
  EXPECT_EQ("safe:direct", waiter.MyMethod("safe", "direct"));
  EXPECT_EQ(25, waiter.SendMixedNonConstRef(mojom::MoveOnlyItem::New(5, "x"),
                                            NonConstRefItem{.value = 20}));
}

}  // namespace
}  // namespace mojo::test::unverified
