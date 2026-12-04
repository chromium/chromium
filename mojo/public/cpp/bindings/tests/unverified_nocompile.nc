// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "no compile" test. It's not supposed to build.

#include "mojo/public/cpp/bindings/unverified.h"

#include <stdint.h>

#include <string>
#include <type_traits>
#include <utility>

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
  auto result = std::move(wrapper).Extract(nullptr);  // expected-error {{no matching member function for call to 'Extract'}}
  (void)result;
  mojo::Unverified<int32_t>::Validator null_validator;  // expected-error {{call to deleted constructor of 'mojo::Unverified<int32_t>::Validator'}}
  (void)null_validator;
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

}  // namespace mojo::test::unverified_nocompile
