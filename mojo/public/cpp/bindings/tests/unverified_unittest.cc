// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/unverified.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/gtest_util.h"
#include "base/types/expected.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mojo::test::unverified_standalone {
namespace {

// Compile-time invariants on mojo::Unverified<T>.
static_assert(!std::is_default_constructible_v<mojo::Unverified<int32_t>>);
static_assert(!std::is_copy_constructible_v<mojo::Unverified<int32_t>>);
static_assert(
    !std::is_constructible_v<mojo::Unverified<std::unique_ptr<int32_t>>,
                             const std::unique_ptr<int32_t>&>);
static_assert(!std::is_copy_assignable_v<mojo::Unverified<int32_t>>);
static_assert(std::is_move_constructible_v<mojo::Unverified<int32_t>>);
static_assert(std::is_move_assignable_v<mojo::Unverified<int32_t>>);
static_assert(std::is_nothrow_move_constructible_v<mojo::Unverified<int32_t>>);
static_assert(std::is_nothrow_move_assignable_v<mojo::Unverified<int32_t>>);
static_assert(!std::is_convertible_v<int32_t, mojo::Unverified<int32_t>>);
static_assert(!std::is_convertible_v<mojo::Unverified<int32_t>, int32_t>);

static_assert(
    std::is_move_constructible_v<mojo::Unverified<std::unique_ptr<int32_t>>>);
static_assert(
    std::is_move_assignable_v<mojo::Unverified<std::unique_ptr<int32_t>>>);
static_assert(std::is_nothrow_move_constructible_v<
              mojo::Unverified<std::unique_ptr<int32_t>>>);
static_assert(std::is_nothrow_move_assignable_v<
              mojo::Unverified<std::unique_ptr<int32_t>>>);

template <typename U>
concept CanExtract =
    requires(U&& u, mojo::Unverified<int32_t>::ValidatorFn validator) {
      std::forward<U>(u).Extract(validator);
    };

static_assert(CanExtract<mojo::Unverified<int32_t>&&>);
static_assert(!CanExtract<mojo::Unverified<int32_t>&>);
static_assert(!CanExtract<const mojo::Unverified<int32_t>&>);
static_assert(!CanExtract<const mojo::Unverified<int32_t>&&>);

base::expected<void, std::string> ValidateNonNegative(const int32_t& value) {
  if (value < 0) {
    return base::unexpected("must be non-negative");
  }
  return base::ok();
}

// This class is used to test Unverified's ability to hold objects that lack a
// way to default construct them.
class NonDefaultConstructible {
 public:
  explicit NonDefaultConstructible(int32_t id) : id_(id) {}
  NonDefaultConstructible() = delete;
  NonDefaultConstructible(const NonDefaultConstructible&) = delete;
  NonDefaultConstructible& operator=(const NonDefaultConstructible&) = delete;
  NonDefaultConstructible(NonDefaultConstructible&&) = default;
  NonDefaultConstructible& operator=(NonDefaultConstructible&&) = default;

  int32_t id() const { return id_; }

 private:
  int32_t id_;
};

// This class is used to test Unverified's ability to hold objects that must be
// moved (cannot be copied or assigned).
class ExplicitMove {
 public:
  explicit ExplicitMove(int32_t id) : id_(id) {}
  ExplicitMove(const ExplicitMove&) = delete;
  ExplicitMove& operator=(const ExplicitMove&) = delete;
  // NOLINTBEGIN(google-explicit-constructor)
  explicit ExplicitMove(ExplicitMove&& other) noexcept
      : id_(std::exchange(other.id_, -1)) {}
  // NOLINTEND(google-explicit-constructor)
  ExplicitMove& operator=(ExplicitMove&&) = delete;

  int32_t id() const { return id_; }

 private:
  int32_t id_;
};

static_assert(std::is_move_constructible_v<mojo::Unverified<ExplicitMove>>);
static_assert(std::is_move_assignable_v<mojo::Unverified<ExplicitMove>>);

// This class is used to test Unverified's memory management approach,
// specifically that we don't see it cause copies, that it minimizes moves, and
// that it does destroy the object when verification fails or it leaves scope.
class MoveTracker {
 public:
  MoveTracker(int32_t value, int* copies, int* moves, bool* destroyed)
      : value_(value), copies_(copies), moves_(moves), destroyed_(destroyed) {}

  MoveTracker(const MoveTracker& other)
      : value_(other.value_),
        copies_(other.copies_),
        moves_(other.moves_),
        destroyed_(nullptr) {
    ++(*copies_);
  }

  MoveTracker(MoveTracker&& other) noexcept
      : value_(other.value_),
        copies_(other.copies_),
        moves_(other.moves_),
        destroyed_(std::exchange(other.destroyed_, nullptr)) {
    ++(*moves_);
  }

  MoveTracker& operator=(const MoveTracker&) = delete;
  MoveTracker& operator=(MoveTracker&&) = delete;

  ~MoveTracker() {
    if (destroyed_) {
      *destroyed_ = true;
    }
  }

  int32_t value() const { return value_; }

 private:
  int32_t value_;
  raw_ptr<int> copies_;
  raw_ptr<int> moves_;
  raw_ptr<bool> destroyed_;
};

static_assert(!std::is_move_assignable_v<MoveTracker>);
static_assert(std::is_move_assignable_v<mojo::Unverified<MoveTracker>>);

class ValidatorHelper {
 public:
  explicit ValidatorHelper(size_t max_size) : max_size_(max_size) {}

  base::expected<void, std::string> ValidateMaxSize(
      const std::string& s) const {
    if (s.size() > max_size_) {
      return base::unexpected("Too Big");
    }
    return base::ok();
  }

 private:
  size_t max_size_;
};

TEST(UnverifiedTest, ExtractSuccessAndFailurePrimitive) {
  mojo::Unverified<int32_t> valid(42);
  EXPECT_THAT(std::move(valid).Extract(&ValidateNonNegative),
              base::test::ValueIs(42));

  mojo::Unverified<int32_t> invalid(-7);
  EXPECT_THAT(std::move(invalid).Extract(&ValidateNonNegative),
              base::test::ErrorIs("must be non-negative"));
}

TEST(UnverifiedTest, ExtractStringWithCapturingLambdaValidator) {
  ValidatorHelper helper(/*max_size=*/5);

  std::string ok_str = "hello";
  mojo::Unverified<std::string> ok_input(ok_str);
  EXPECT_EQ(ok_str, "hello");
  EXPECT_THAT(std::move(ok_input).Extract([&](const std::string& s) {
    return helper.ValidateMaxSize(s);
  }),
              base::test::ValueIs("hello"));

  mojo::Unverified<std::string> bad_input("exceeds_max");
  EXPECT_THAT(std::move(bad_input).Extract([&](const std::string& s) {
    return helper.ValidateMaxSize(s);
  }),
              base::test::ErrorIs("Too Big"));
}

TEST(UnverifiedTest, ExtractMoveOnlyAndNonDefaultConstructible) {
  // Move-only std::unique_ptr extracted from Unverified<T>&&.
  mojo::Unverified<std::unique_ptr<int32_t>> move_only(
      std::make_unique<int32_t>(99));
  base::expected<std::unique_ptr<int32_t>, std::string> result =
      std::move(move_only).Extract([](const std::unique_ptr<int32_t>& ptr)
                                       -> base::expected<void, std::string> {
        if (!ptr || *ptr <= 0) {
          return base::unexpected("invalid pointer");
        }
        return base::ok();
      });
  ASSERT_TRUE(result.has_value());
  ASSERT_NE(result.value(), nullptr);
  EXPECT_EQ(*result.value(), 99);

  // Non-default-constructible move-only type.
  mojo::Unverified<NonDefaultConstructible> non_default(
      NonDefaultConstructible(77));
  base::expected<NonDefaultConstructible, std::string> nd_result =
      std::move(non_default)
          .Extract([](const NonDefaultConstructible& item)
                       -> base::expected<void, std::string> {
            if (item.id() == 77) {
              return base::ok();
            }
            return base::unexpected("unexpected");
          });
  ASSERT_TRUE(nd_result.has_value());
  EXPECT_EQ(nd_result.value().id(), 77);

  // Type with an explicit move constructor and deleted move assignment.
  mojo::Unverified<ExplicitMove> explicit_move(ExplicitMove(55));
  mojo::Unverified<ExplicitMove> explicit_move_ctor(std::move(explicit_move));
  mojo::Unverified<ExplicitMove> explicit_move_assign(ExplicitMove(11));
  explicit_move_assign = std::move(explicit_move_ctor);
  base::expected<ExplicitMove, std::string> em_result =
      std::move(explicit_move_assign)
          .Extract([](const ExplicitMove& item)
                       -> base::expected<void, std::string> {
            if (item.id() == 55) {
              return base::ok();
            }
            return base::unexpected("unexpected");
          });
  ASSERT_TRUE(em_result.has_value());
  EXPECT_EQ(em_result.value().id(), 55);
}

TEST(UnverifiedTest, ZeroCopiesAndCleanupOnFailure) {
  // Verify zero copies and single-move construction/extraction.
  int copies = 0;
  int moves = 0;
  bool destroyed_success = false;
  {
    mojo::Unverified<MoveTracker> wrapped(
        MoveTracker(12, &copies, &moves, &destroyed_success));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 1);
    EXPECT_FALSE(destroyed_success);

    base::expected<MoveTracker, std::string> extracted =
        std::move(wrapped).Extract(
            [](const MoveTracker& item) -> base::expected<void, std::string> {
              if (item.value() > 0) {
                return base::ok();
              }
              return base::unexpected("unexpected");
            });
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 2);
    ASSERT_TRUE(extracted.has_value());
    EXPECT_EQ(extracted.value().value(), 12);
    EXPECT_FALSE(destroyed_success);
  }
  EXPECT_TRUE(destroyed_success);

  // Verify underlying resource is immediately destroyed if validation fails.
  int fail_moves = 0;
  bool destroyed_failure = false;
  {
    mojo::Unverified<MoveTracker> wrapped_fail(
        MoveTracker(-1, &copies, &fail_moves, &destroyed_failure));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(fail_moves, 1);
    EXPECT_FALSE(destroyed_failure);

    EXPECT_THAT(
        std::move(wrapped_fail)
            .Extract(
                [](const MoveTracker&) -> base::expected<void, std::string> {
                  return base::unexpected("rejected");
                }),
        base::test::ErrorIs("rejected"));
    EXPECT_TRUE(destroyed_failure);
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(fail_moves, 2);
  }
}

TEST(UnverifiedTest, UnextractedDestructionIsClean) {
  int copies = 0;
  int moves = 0;
  bool destroyed = false;
  {
    mojo::Unverified<MoveTracker> unused(
        MoveTracker(5, &copies, &moves, &destroyed));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 1);
    EXPECT_FALSE(destroyed);
  }
  EXPECT_TRUE(destroyed);
}

TEST(UnverifiedTest, MoveConstructionAndMoveAssignment) {
  mojo::Unverified<std::unique_ptr<int32_t>> first(
      std::make_unique<int32_t>(123));
  mojo::Unverified<std::unique_ptr<int32_t>> second(std::move(first));
  mojo::Unverified<std::unique_ptr<int32_t>> third(
      std::make_unique<int32_t>(456));
  third = std::move(second);

  base::expected<std::unique_ptr<int32_t>, std::string> result =
      std::move(third).Extract(
          [](const std::unique_ptr<int32_t>&)
              -> base::expected<void, std::string> { return base::ok(); });
  ASSERT_TRUE(result.has_value());
  ASSERT_NE(result.value(), nullptr);
  EXPECT_EQ(*result.value(), 123);

  // Move-assigning onto an already-extracted Unverified replenishes it.
  // NOLINTBEGIN(bugprone-use-after-move)
  third = mojo::Unverified<std::unique_ptr<int32_t>>(
      std::make_unique<int32_t>(789));
  base::expected<std::unique_ptr<int32_t>, std::string> second_result =
      std::move(third).Extract(
          [](const std::unique_ptr<int32_t>&)
              -> base::expected<void, std::string> { return base::ok(); });
  // NOLINTEND(bugprone-use-after-move)
  ASSERT_TRUE(second_result.has_value());
  EXPECT_EQ(*second_result.value(), 789);
}

TEST(UnverifiedTest, MoveNonMoveAssignableTypeAndMoveCounts) {
  int copies = 0;
  int moves = 0;
  bool destroyed_first = false;
  bool destroyed_second = false;
  {
    mojo::Unverified<MoveTracker> first(
        MoveTracker(10, &copies, &moves, &destroyed_first));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 1);
    EXPECT_FALSE(destroyed_first);

    mojo::Unverified<MoveTracker> moved_ctor(std::move(first));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 2);
    EXPECT_FALSE(destroyed_first);

    mojo::Unverified<MoveTracker> target(
        MoveTracker(20, &copies, &moves, &destroyed_second));
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 3);
    EXPECT_FALSE(destroyed_second);

    target = std::move(moved_ctor);
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 4);
    EXPECT_TRUE(destroyed_second);
    EXPECT_FALSE(destroyed_first);

    base::expected<MoveTracker, std::string> extracted =
        std::move(target).Extract(
            [](const MoveTracker& item) -> base::expected<void, std::string> {
              if (item.value() == 10) {
                return base::ok();
              }
              return base::unexpected("unexpected");
            });
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(moves, 5);
    ASSERT_TRUE(extracted.has_value());
    EXPECT_EQ(extracted.value().value(), 10);
    EXPECT_FALSE(destroyed_first);
  }
  EXPECT_TRUE(destroyed_first);
}

TEST(UnverifiedTest, MoveAssignEmptyOntoPopulatedAndSelfMoveAssign) {
  int copies = 0;
  int moves = 0;
  bool destroyed_empty_src = false;
  bool destroyed_populated = false;

  mojo::Unverified<MoveTracker> empty_src(
      MoveTracker(1, &copies, &moves, &destroyed_empty_src));
  ASSERT_TRUE(
      std::move(empty_src)
          .Extract([](const MoveTracker&) -> base::expected<void, std::string> {
            return base::ok();
          })
          .has_value());
  EXPECT_TRUE(destroyed_empty_src);
  EXPECT_EQ(copies, 0);
  EXPECT_EQ(moves, 2);

  mojo::Unverified<MoveTracker> populated(
      MoveTracker(2, &copies, &moves, &destroyed_populated));
  EXPECT_EQ(moves, 3);
  EXPECT_FALSE(destroyed_populated);

  // Move-assigning an already-extracted Unverified onto a populated one
  // immediately destroys the overwritten value with no extra moves.
  // NOLINTBEGIN(bugprone-use-after-move)
  populated = std::move(empty_src);
  // NOLINTEND(bugprone-use-after-move)
  EXPECT_TRUE(destroyed_populated);
  EXPECT_EQ(copies, 0);
  EXPECT_EQ(moves, 3);

  // Self-move-assignment preserves the contained value without extra moves or
  // destruction.
  int self_moves = 0;
  bool destroyed_self = false;
  {
    mojo::Unverified<MoveTracker> self_wrapped(
        MoveTracker(99, &copies, &self_moves, &destroyed_self));
    EXPECT_EQ(self_moves, 1);
    mojo::Unverified<MoveTracker>& self_ref = self_wrapped;
    self_wrapped = std::move(self_ref);
    EXPECT_FALSE(destroyed_self);
    EXPECT_EQ(copies, 0);
    EXPECT_EQ(self_moves, 1);

    base::expected<MoveTracker, std::string> result =
        std::move(self_wrapped)
            .Extract([](const MoveTracker& item)
                         -> base::expected<void, std::string> {
              if (item.value() == 99) {
                return base::ok();
              }
              return base::unexpected("lost value");
            });
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result.value().value(), 99);
    EXPECT_EQ(self_moves, 2);
    EXPECT_FALSE(destroyed_self);
  }
  EXPECT_TRUE(destroyed_self);
}

TEST(UnverifiedTest, ExtractNestedOptional) {
  mojo::Unverified<std::optional<int32_t>> empty_opt(std::nullopt);
  mojo::Unverified<std::optional<int32_t>> moved_opt(std::move(empty_opt));
  mojo::Unverified<std::optional<int32_t>> target_opt(42);
  target_opt = std::move(moved_opt);

  EXPECT_THAT(std::move(target_opt)
                  .Extract([](const std::optional<int32_t>&)
                               -> base::expected<void, std::string> {
                    return base::ok();
                  }),
              base::test::ValueIs(std::nullopt));

  mojo::Unverified<std::optional<int32_t>> engaged_opt(42);
  EXPECT_THAT(std::move(engaged_opt)
                  .Extract([](const std::optional<int32_t>& opt)
                               -> base::expected<void, std::string> {
                    if (opt.has_value()) {
                      return base::ok();
                    }
                    return base::unexpected("missing");
                  }),
              base::test::ValueIs(42));

  mojo::Unverified<std::optional<int32_t>> rejected_opt(std::nullopt);
  EXPECT_THAT(std::move(rejected_opt)
                  .Extract([](const std::optional<int32_t>& opt)
                               -> base::expected<void, std::string> {
                    if (opt.has_value()) {
                      return base::ok();
                    }
                    return base::unexpected("missing");
                  }),
              base::test::ErrorIs("missing"));
}

TEST(UnverifiedTest, ValidatorDestroysUnverifiedDuringExtract) {
  int copies = 0;
  int moves = 0;

  bool destroyed_success = false;
  {
    std::unique_ptr<mojo::Unverified<MoveTracker>> holder =
        std::make_unique<mojo::Unverified<MoveTracker>>(
            MoveTracker(7, &copies, &moves, &destroyed_success));
    base::expected<MoveTracker, std::string> result =
        std::move(*holder).Extract(
            [&](const MoveTracker& item) -> base::expected<void, std::string> {
              holder.reset();
              EXPECT_FALSE(destroyed_success);
              if (item.value() == 7) {
                return base::ok();
              }
              return base::unexpected("bad");
            });
    EXPECT_EQ(holder, nullptr);
    EXPECT_FALSE(destroyed_success);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result.value().value(), 7);
  }
  EXPECT_TRUE(destroyed_success);

  bool destroyed_failure = false;
  std::unique_ptr<mojo::Unverified<MoveTracker>> fail_holder =
      std::make_unique<mojo::Unverified<MoveTracker>>(
          MoveTracker(8, &copies, &moves, &destroyed_failure));
  EXPECT_THAT(
      std::move(*fail_holder)
          .Extract(
              [&](const MoveTracker&) -> base::expected<void, std::string> {
                fail_holder.reset();
                EXPECT_FALSE(destroyed_failure);
                return base::unexpected("rejected");
              }),
      base::test::ErrorIs("rejected"));
  EXPECT_EQ(fail_holder, nullptr);
  EXPECT_TRUE(destroyed_failure);
  EXPECT_EQ(copies, 0);
}

TEST(UnverifiedTest, ValidatorVariantsAndEmptyErrorString) {
  struct RangeValidator {
    int32_t min;
    int32_t max;
    base::expected<void, std::string> operator()(const int32_t& value) const {
      if (value < min || value > max) {
        return base::unexpected("out of range");
      }
      return base::ok();
    }
  };
  mojo::Unverified<int32_t> functor_ok(15);
  EXPECT_THAT(std::move(functor_ok).Extract(RangeValidator{10, 20}),
              base::test::ValueIs(15));

  auto check_positive =
      [](const int32_t& value) -> base::expected<void, std::string> {
    if (value > 0) {
      return base::ok();
    }
    return base::unexpected("non-positive");
  };
  mojo::Unverified<int32_t>::ValidatorFn validator(check_positive);
  mojo::Unverified<int32_t> ref_ok(1);
  EXPECT_THAT(std::move(ref_ok).Extract(validator), base::test::ValueIs(1));

  mojo::Unverified<int32_t> ref_err(0);
  EXPECT_THAT(std::move(ref_err).Extract(validator),
              base::test::ErrorIs("non-positive"));

  // Empty error string is still an error (engaged base::expected<void,
  // std::string>).
  mojo::Unverified<int32_t> empty_err(15);
  EXPECT_THAT(std::move(empty_err).Extract(
                  [](const int32_t&) -> base::expected<void, std::string> {
                    return base::unexpected("");
                  }),
              base::test::ErrorIs(""));
}

TEST(UnverifiedTest, ExtractWithCallback) {
  ValidatorHelper helper(/*max_size=*/5);
  EXPECT_THAT(
      mojo::Unverified<std::string>("hello").Extract(base::BindOnce(
          &ValidatorHelper::ValidateMaxSize, base::Unretained(&helper))),
      base::test::ValueIs("hello"));
  EXPECT_THAT(mojo::Unverified<std::string>("exceeds_max")
                  .Extract(base::BindOnce(&ValidatorHelper::ValidateMaxSize,
                                          base::Unretained(&helper))),
              base::test::ErrorIs("Too Big"));

  // base::RepeatingCallback implicitly converts to ValidatorCb.
  auto repeating_cb = base::BindRepeating(&ValidateNonNegative);
  EXPECT_THAT(mojo::Unverified<int32_t>(7).Extract(repeating_cb),
              base::test::ValueIs(7));
}

TEST(UnverifiedDeathTest, ExtractTwiceAfterSuccessChecks) {
  mojo::Unverified<std::string> wrapped("once");
  EXPECT_THAT(std::move(wrapped).Extract(
                  [](const std::string&) -> base::expected<void, std::string> {
                    return base::ok();
                  }),
              base::test::ValueIs("once"));
  // NOLINTBEGIN(bugprone-use-after-move)
  EXPECT_CHECK_DEATH(
      std::ignore = std::move(wrapped).Extract(
          [](const std::string&) -> base::expected<void, std::string> {
            return base::ok();
          }));
  // NOLINTEND(bugprone-use-after-move)
}

TEST(UnverifiedDeathTest, ExtractTwiceAfterFailureChecks) {
  mojo::Unverified<int32_t> wrapped(-5);
  EXPECT_THAT(std::move(wrapped).Extract(&ValidateNonNegative),
              base::test::ErrorIs("must be non-negative"));
  // NOLINTBEGIN(bugprone-use-after-move)
  EXPECT_CHECK_DEATH(std::ignore =
                         std::move(wrapped).Extract(&ValidateNonNegative));
  // NOLINTEND(bugprone-use-after-move)
}

TEST(UnverifiedDeathTest, ExtractMovedFromChecks) {
  mojo::Unverified<int32_t> original(10);
  mojo::Unverified<int32_t> move_constructed(std::move(original));
  // NOLINTBEGIN(bugprone-use-after-move)
  EXPECT_CHECK_DEATH(std::ignore =
                         std::move(original).Extract(&ValidateNonNegative));
  // NOLINTEND(bugprone-use-after-move)

  mojo::Unverified<int32_t> move_assigned(20);
  move_assigned = std::move(move_constructed);
  // NOLINTBEGIN(bugprone-use-after-move)
  EXPECT_CHECK_DEATH(
      std::ignore = std::move(move_constructed).Extract(&ValidateNonNegative));
  // NOLINTEND(bugprone-use-after-move)
}

TEST(UnverifiedDeathTest, ExtractAfterAssigningEmptyChecks) {
  mojo::Unverified<int32_t> empty_src(10);
  ASSERT_TRUE(std::move(empty_src).Extract(&ValidateNonNegative).has_value());

  mojo::Unverified<int32_t> populated(20);
  // NOLINTBEGIN(bugprone-use-after-move)
  populated = std::move(empty_src);
  // NOLINTEND(bugprone-use-after-move)
  EXPECT_CHECK_DEATH(std::ignore =
                         std::move(populated).Extract(&ValidateNonNegative));
}

TEST(UnverifiedDeathTest, ReentrantExtractInsideValidatorChecks) {
  mojo::Unverified<int32_t> wrapped(10);
  EXPECT_CHECK_DEATH({
    // NOLINTBEGIN(bugprone-use-after-move)
    std::ignore = std::move(wrapped).Extract(
        [&](const int32_t&) -> base::expected<void, std::string> {
          std::ignore = std::move(wrapped).Extract(&ValidateNonNegative);
          return base::ok();
        });
    // NOLINTEND(bugprone-use-after-move)
  });
}

TEST(UnverifiedDeathTest, ExtractWithNullCallbackChecks) {
  EXPECT_CHECK_DEATH(std::ignore = mojo::Unverified<int32_t>(10).Extract(
                         mojo::Unverified<int32_t>::ValidatorCb()));
}

}  // namespace
}  // namespace mojo::test::unverified_standalone
