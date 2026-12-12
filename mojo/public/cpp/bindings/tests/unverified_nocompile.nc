// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "no compile" test. It's not supposed to build.

#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom-test-utils.h"
#include "mojo/public/cpp/bindings/tests/unverified_unittest.test-mojom.h"
#include "mojo/public/cpp/bindings/unverified.h"

#include <stdint.h>

#include <string>
#include <type_traits>
#include <utility>

#include "base/functional/callback.h"
#include "base/types/expected.h"

namespace mojo::test::unverified_nocompile {

void CannotDefaultConstruct() {
  mojo::Unverified<int32_t> empty;  // expected-error {{call to deleted constructor of 'mojo::Unverified<int32_t>'}}
  (void)empty;
}

void CannotImplicitlyConstructFromValue() {
  auto take_unverified = [](mojo::Unverified<std::string>) {};
  take_unverified(std::string("raw"));  // expected-error {{no matching function for call to object of type}}
}

void CannotImplicitlyConvertToUnderlyingValue(
    const mojo::Unverified<std::string>& wrapper) {
  std::string direct = wrapper;  // expected-error {{no viable conversion from 'const mojo::Unverified<std::string>'}}
  (void)direct;
}

void CannotCopyOrCopyAssign(mojo::Unverified<int32_t> a,
                            mojo::Unverified<int32_t> b) {
  mojo::Unverified<int32_t> copy(a);  // expected-error {{call to deleted constructor of 'mojo::Unverified<int32_t>'}}
  a = b;  // expected-error {{overload resolution selected deleted operator '='}}
  (void)copy;
}

void CannotDiscardExtractResult(mojo::Unverified<int32_t> wrapper) {
  std::move(wrapper).Extract(  // expected-error {{ignoring return value of type 'expected<int, std::string>' declared with 'nodiscard' attribute}}
      [](const int32_t&) -> base::expected<void, std::string> {
        return base::ok();
      });
}

void CannotExtractFromLvalue(mojo::Unverified<int32_t>& wrapper) {
  auto result = wrapper.Extract(  // expected-error {{call to deleted member function 'Extract'}}
      [](const int32_t&) -> base::expected<void, std::string> {
        return base::ok();
      });
  (void)result;
}

void CannotExtractFromConstLvalue(const mojo::Unverified<int32_t>& wrapper) {
  auto result = wrapper.Extract(  // expected-error {{call to deleted member function 'Extract'}}
      [](const int32_t&) -> base::expected<void, std::string> {
        return base::ok();
      });
  (void)result;
}

void CannotExtractFromConstRvalue(const mojo::Unverified<int32_t> wrapper) {
  auto result = std::move(wrapper).Extract(  // expected-error {{call to deleted member function 'Extract'}}
      [](const int32_t&) -> base::expected<void, std::string> {
        return base::ok();
      });
  (void)result;
}

void CannotPassNullValidator(mojo::Unverified<int32_t> wrapper) {
  auto result = std::move(wrapper).Extract(nullptr);  // expected-error {{conversion function from 'std::nullptr_t' to 'ValidatorCb'}}
  (void)result;
  mojo::Unverified<int32_t>::ValidatorFn null_validator;  // expected-error {{call to deleted constructor of 'mojo::Unverified<int32_t>::ValidatorFn'}}
  (void)null_validator;
}

void CannotMisuseCallbackValidator(
    mojo::Unverified<int32_t>& lvalue,
    mojo::Unverified<int32_t>::ValidatorCb cb,
    base::OnceCallback<void(const int32_t&)> wrong_sig_cb) {
  (void)lvalue.Extract(mojo::Unverified<int32_t>::ValidatorCb());  // expected-error {{call to deleted member function 'Extract'}}
  (void)mojo::Unverified<int32_t>(1).Extract(cb);  // expected-error {{call to deleted constructor of 'ValidatorCb'}}
  (void)mojo::Unverified<int32_t>(1).Extract(std::move(wrong_sig_cb));  // expected-error {{no matching member function for call to 'Extract'}}
}

struct NonMovable {
  NonMovable() = default;
  NonMovable(const NonMovable&) = delete;
  NonMovable& operator=(const NonMovable&) = delete;
  NonMovable(NonMovable&&) = delete;
  NonMovable& operator=(NonMovable&&) = delete;
};

void InvalidTemplateArguments() {
  (void)sizeof(mojo::Unverified<int32_t&>);       // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<int32_t&&>);      // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<const int32_t>);  // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<volatile int32_t>);  // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<void>);              // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<void()>);            // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)sizeof(mojo::Unverified<int32_t[4]>);        // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
  (void)std::is_move_constructible_v<mojo::Unverified<NonMovable>>;  // expected-error@*:* {{mojo::Unverified<T> requires a non-cv-qualified, move-constructible, non-array object type.}}
}

void CannotConvertUnverifiedRemoteGetToInterface(
    mojo::Remote<mojo::test::unverified::mojom::UnverifiedTestService>& remote) {
  mojo::test::unverified::mojom::UnverifiedTestService* iface = remote.get();  // expected-error {{cannot initialize a variable of type 'mojo::test::unverified::mojom::UnverifiedTestService *' with an rvalue of type 'typename mojo::test::unverified::mojom::UnverifiedTestService::Proxy_ *' (aka 'UnverifiedTestServiceProxy *')}}
  (void)iface;
}

void CannotPassUnverifiedWrapperToRemote(
    mojo::Remote<mojo::test::unverified::mojom::UnverifiedTestService>& remote) {
  remote->MyMethod("safe", mojo::Unverified<std::string>("risky"), {});  // expected-error {{no viable conversion from 'mojo::Unverified<std::string>' (aka 'mojo::Unverified<basic_string<char>>') to 'const std::string' (aka 'const basic_string<char>')}}
}

void CannotMisuseUnverifiedProxyCommonOrAsyncWaiter(
    mojo::test::unverified::mojom::UnverifiedTestService* impl,
    mojo::test::unverified::mojom::UnverifiedTestServiceInterfaceCommon* common,
    int32_t* out) {
  namespace mojom = mojo::test::unverified::mojom;
  [[maybe_unused]] mojom::UnverifiedTestServiceProxy* proxy = impl;  // expected-error {{cannot initialize a variable of type 'mojom::UnverifiedTestServiceProxy *' with an lvalue of type 'mojo::test::unverified::mojom::UnverifiedTestService *'}}
  delete common;  // expected-error {{calling a protected destructor of class 'mojo::test::unverified::mojom::UnverifiedTestServiceInterfaceCommon'}}
  common->MyMethod("safe", "risky", {});  // expected-error {{no member named 'MyMethod' in 'mojo::test::unverified::mojom::UnverifiedTestServiceInterfaceCommon'}}
  impl->SyncCheck(1, out);  // expected-error {{no viable conversion from 'int' to '::mojo::Unverified<int32_t>'}}
  mojom::UnverifiedTestServiceAsyncWaiter waiter(nullptr);  // expected-error {{call to deleted constructor of 'mojom::UnverifiedTestServiceAsyncWaiter'}}
}

}  // namespace mojo::test::unverified_nocompile
