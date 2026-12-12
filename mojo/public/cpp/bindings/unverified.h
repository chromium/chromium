// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_UNVERIFIED_H_
#define MOJO_PUBLIC_CPP_BINDINGS_UNVERIFIED_H_

#include <concepts>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/functional/is_callback.h"
#include "base/types/expected.h"

namespace mojo {

// Wraps an `[Unverified]` Mojom method request parameter on the receiving C++
// interface boundary (passed by value), requiring explicit validation via
// `std::move(param).Extract(...)` before the underlying value can be accessed.
// Destroying Unverified<T> without calling Extract() is explicitly allowed and
// will deallocate T.
template <typename T>
class Unverified final {
  static_assert(std::is_object_v<T> && !std::is_array_v<T> &&
                    !std::is_const_v<T> && !std::is_volatile_v<T> &&
                    std::is_move_constructible_v<T>,
                "mojo::Unverified<T> requires a non-cv-qualified, "
                "move-constructible, non-array object type.");

 public:
  using ValidatorFn =
      base::FunctionRef<base::expected<void, std::string>(const T&)>;
  using ValidatorCb =
      base::OnceCallback<base::expected<void, std::string>(const T&)>;

  explicit Unverified(T&& value) : value_(std::in_place, std::move(value)) {}
  explicit Unverified(const T& value)
    requires std::is_copy_constructible_v<T>
      : value_(std::in_place, value) {}

  Unverified() = delete;
  Unverified(const Unverified&) = delete;
  Unverified& operator=(const Unverified&) = delete;

  Unverified(Unverified&& other) noexcept(
      std::is_nothrow_move_constructible_v<T>)
      : value_(std::exchange(other.value_, std::nullopt)) {}

  Unverified& operator=(Unverified&& other) noexcept(
      std::is_nothrow_move_constructible_v<T>) {
    if (this != &other) {
      value_.reset();
      if (other.value_.has_value()) {
        value_.emplace(std::move(*other.value_));
        other.value_.reset();
      }
    }
    return *this;
  }

  ~Unverified() = default;

  // Non-consuming `Extract()` is disallowed; callers must move from `this`
  // (e.g., `std::move(param).Extract(...)`).
  template <typename F>
    requires(!base::IsBaseCallback<F> && std::convertible_to<F &&, ValidatorFn>)
  base::expected<T, std::string> Extract(F&& validator) const& = delete;
  base::expected<T, std::string> Extract(ValidatorCb validator) const& = delete;

  // Synchronously runs `validator` against a const reference to the underlying
  // value. If `validator` returns `base::ok()`, ownership of the underlying
  // value is transferred to the caller via `base::expected<T, std::string>`.
  // Otherwise, the underlying value is immediately destroyed and
  // `base::unexpected("...")` is returned.
  //
  // Accepts any callable convertible to `ValidatorFn` (e.g., lambda, function
  // pointer, functor, or `base::FunctionRef`) or a non-null `ValidatorCb`
  // (including `base::RepeatingCallback`).
  //
  // Consumes `this` and can only be called a single time; `CHECK`s if called on
  // an already-extracted or moved-from instance, or if `validator` is a null
  // callback.
  //
  // Note that Extract() does not call mojo::ReportBadMessage() on failure
  // (callers remain responsible for rejecting invalid IPC).
  // TODO(crbug.com/570738039): Consider adding a variant that does call
  // mojo::ReportBadMessage() on failure
  template <typename F>
    requires(!base::IsBaseCallback<F> && std::convertible_to<F &&, ValidatorFn>)
  base::expected<T, std::string> Extract(F&& validator) && {
    return ExtractImpl(ValidatorFn(std::forward<F>(validator)));
  }

  base::expected<T, std::string> Extract(ValidatorCb validator) && {
    CHECK(validator) << "mojo::Unverified::Extract() called with a null "
                        "validator callback";
    return ExtractImpl([&validator](const T& value) {
      return std::move(validator).Run(value);
    });
  }

 private:
  base::expected<T, std::string> ExtractImpl(ValidatorFn validator) {
    CHECK(value_.has_value()) << "mojo::Unverified::Extract() called twice or "
                                 "on a moved-from instance";
    base::expected<T, std::string> out(std::in_place, std::move(*value_));
    value_.reset();
    if (base::expected<void, std::string> result = validator(*out);
        !result.has_value()) {
      out = base::unexpected(std::move(result).error());
    }
    return out;
  }

  std::optional<T> value_;
};

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_UNVERIFIED_H_
