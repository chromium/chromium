// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/page_action/chip_selector.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "components/user_education/common/session/user_education_session_manager.h"
#include "components/user_education/product_messaging/product_messaging_controller.h"
#include "components/user_education/product_messaging/product_messaging_policy_impl.h"
#include "components/user_education/product_messaging/product_messaging_types.h"
#include "components/user_education/test/test_user_education_storage_service.h"
#include "components/user_education/test/user_education_session_mocks.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/action_id.h"

const char kActiveChipsHistogram[] =
    "PageActionController.ActiveSuggestionChips";

namespace page_actions {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

class DefaultChipSelectorTest : public testing::Test {
 public:
  void SetUp() override {
    selector = std::make_unique<internal::DefaultChipSelector>(
        base::BindRepeating(&DefaultChipSelectorTest::ShowChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(&DefaultChipSelectorTest::HideChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(
            &DefaultChipSelectorTest::ShowAnchoredMessageCallback,
            base::Unretained(this)),
        base::BindRepeating(
            &DefaultChipSelectorTest::HideAnchoredMessageCallback,
            base::Unretained(this)));
  }

 private:
  void ShowChipCallback(actions::ActionId page_action_id,
                        const SuggestionChipConfig& config) {
    calls.emplace_back("show_chip", page_action_id);
    if (!on_chip_show_.is_null()) {
      on_chip_show_.Run(page_action_id);
    }
  }

  void HideChipCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_chip", page_action_id);
  }

  void ShowAnchoredMessageCallback(actions::ActionId page_action_id,
                                   const AnchoredMessageConfig& config) {
    calls.emplace_back("show_anchored_message", page_action_id);
  }

  void HideAnchoredMessageCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_anchored_message", page_action_id);
    if (!on_anchored_message_hide_.is_null()) {
      on_anchored_message_hide_.Run(page_action_id);
    }
  }

 public:
  std::unique_ptr<internal::DefaultChipSelector> selector;
  std::vector<std::pair<std::string, actions::ActionId>> calls;
  base::RepeatingCallback<void(actions::ActionId)> on_chip_show_;
  base::RepeatingCallback<void(actions::ActionId)> on_anchored_message_hide_;
};

TEST_F(DefaultChipSelectorTest, ShowSingleChip) {
  base::HistogramTester histogram_tester;
  selector->RequestChipShow(0, SuggestionChipConfig{});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 1), 1);
}

TEST_F(DefaultChipSelectorTest, ShowChipTwice) {
  base::HistogramTester histogram_tester;
  selector->RequestChipShow(0, SuggestionChipConfig{});
  selector->RequestChipShow(0, SuggestionChipConfig{});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("show_chip", 0)));
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 1), 1);
}

TEST_F(DefaultChipSelectorTest, ShowTwoChips) {
  base::HistogramTester histogram_tester;
  selector->RequestChipShow(0, SuggestionChipConfig{});
  selector->RequestChipShow(1, SuggestionChipConfig{});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("show_chip", 1)));
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 1), 1);
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 2), 1);
}

TEST_F(DefaultChipSelectorTest, HideUnshownChip) {
  selector->RequestChipHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0)));
}

TEST_F(DefaultChipSelectorTest, HideShownChip) {
  selector->RequestChipShow(0, SuggestionChipConfig{});
  selector->RequestChipHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0)));
}

TEST_F(DefaultChipSelectorTest, HistogramShowHideShow) {
  base::HistogramTester histogram_tester;
  selector->RequestChipShow(0, SuggestionChipConfig{});
  selector->RequestChipHide(0);
  selector->RequestChipShow(0, SuggestionChipConfig{});
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 1), 2);
  EXPECT_EQ(histogram_tester.GetBucketCount(kActiveChipsHistogram, 2), 0);
}

TEST_F(DefaultChipSelectorTest, AnchoredMessageHidesChip) {
  selector->RequestChipShow(0, SuggestionChipConfig{});
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  EXPECT_THAT(
      calls, ElementsAre(Pair("show_chip", 0), Pair("show_anchored_message", 0),
                         Pair("hide_chip", 0)));
}

TEST_F(DefaultChipSelectorTest, ChipHidesAnchoredMessage) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestChipShow(0, SuggestionChipConfig{});
  EXPECT_THAT(
      calls, ElementsAre(Pair("show_anchored_message", 0), Pair("show_chip", 0),
                         Pair("hide_anchored_message", 0)));
}

TEST_F(DefaultChipSelectorTest, OnlyFirstAnchoredMessageShows) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(1, AnchoredMessageConfig{});
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(DefaultChipSelectorTest, AnchoredMessageQueue) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(1, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(2, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageHide(1);
  selector->RequestAnchoredMessageHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("hide_anchored_message", 0),
                                 Pair("show_anchored_message", 2)));
}

TEST_F(DefaultChipSelectorTest, HideUnshownAnchoredMessage) {
  selector->RequestAnchoredMessageHide(0);
  EXPECT_THAT(calls, IsEmpty());
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionAnchoredMessageDowngradesCurrent) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(
      calls, ElementsAre(Pair("show_anchored_message", 0),
                         Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest, UserInteractionAnchoredMessageReplacesChip) {
  selector->RequestChipShow(0, {});
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_anchored_message", 0)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionAnchoredMessageReplacesFrontOfQueue) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(1, AnchoredMessageConfig{});
  calls.clear();

  selector->RequestAnchoredMessageShow(
      2, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 2)));

  // Verify queue state by hiding the current message and checking if the next
  // one shows.
  calls.clear();
  selector->RequestAnchoredMessageHide(2);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 2),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest, OnTabActiveChangedNoOp) {
  selector->OnTabActiveChanged(false);
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(DefaultChipSelectorTest, DowngradeQueuedAnchoredMessageRequests) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(1, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(2, AnchoredMessageConfig{});
  calls.clear();

  selector->DowngradeQueuedAnchoredMessageRequests();
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 2), Pair("show_chip", 1)));

  calls.clear();
  selector->RequestAnchoredMessageHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0)));
}

TEST_F(DefaultChipSelectorTest, UserInteractionDowngradeReentryShowsChip) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  calls.clear();

  // Mirrors FilterUiController::OnPageActionAnchoredMessageHidden(), which
  // synchronously requests a suggestion chip for the hidden anchored message.
  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestChipShow(0, SuggestionChipConfig{});
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));

  calls.clear();
  selector->RequestAnchoredMessageHide(1);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeReentryHidesAnchoredMessage) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageHide(0);
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeQueuedTargetReentryHidesCurrent) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(1, AnchoredMessageConfig{});
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageHide(0);
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));

  // Hiding action 1 must not reveal a duplicate queued entry for action 1.
  calls.clear();
  selector->RequestAnchoredMessageHide(1);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeShowChipReentryHidesCurrent) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  calls.clear();

  on_chip_show_ = base::BindLambdaForTesting([this](actions::ActionId id) {
    if (id == 0) {
      selector->RequestAnchoredMessageHide(0);
    }
  });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeReentryPreservesQueuedMessage) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  selector->RequestAnchoredMessageShow(2, AnchoredMessageConfig{});
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestChipShow(0, SuggestionChipConfig{});
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));

  // Hiding action 1 should advance to the previously queued action 2.
  calls.clear();
  selector->RequestAnchoredMessageHide(1);
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 1),
                                 Pair("show_anchored_message", 2)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeReentryCancelsRequestingAnchoredMessage) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageHide(1);
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0),
                                 Pair("hide_anchored_message", 1),
                                 Pair("show_chip", 0)));
}

TEST_F(DefaultChipSelectorTest,
       UserInteractionDowngradeReentryReshowsPreviousAnchoredMessage) {
  selector->RequestAnchoredMessageShow(0, AnchoredMessageConfig{});
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([this](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageShow(
              0, AnchoredMessageConfig(
                     PageActionPriorityCategory::kUserInteraction));
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0),
                         Pair("hide_anchored_message", 1), Pair("show_chip", 1),
                         Pair("show_anchored_message", 0)));
}

class PriorityChipSelectorTest : public testing::Test {
 public:
  void SetUp() override {
    selector = std::make_unique<internal::PriorityChipSelector>(
        base::BindRepeating(&PriorityChipSelectorTest::IsSuppressedCallback,
                            base::Unretained(this)),
        base::BindRepeating(&PriorityChipSelectorTest::ShowChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(&PriorityChipSelectorTest::HideChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(
            &PriorityChipSelectorTest::ShowAnchoredMessageCallback,
            base::Unretained(this)),
        base::BindRepeating(
            &PriorityChipSelectorTest::HideAnchoredMessageCallback,
            base::Unretained(this)));
  }

 protected:
  bool IsSuppressedCallback(actions::ActionId page_action_id) {
    return suppressed_actions_.contains(page_action_id);
  }

  void ShowChipCallback(actions::ActionId page_action_id,
                        const SuggestionChipConfig& config) {
    calls.emplace_back("show_chip", page_action_id);
    if (!on_chip_show_.is_null()) {
      on_chip_show_.Run(page_action_id);
    }
  }

  void HideChipCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_chip", page_action_id);
    if (!on_chip_hide_.is_null()) {
      on_chip_hide_.Run(page_action_id);
    }
  }

  void ShowAnchoredMessageCallback(actions::ActionId page_action_id,
                                   const AnchoredMessageConfig& config) {
    calls.emplace_back("show_anchored_message", page_action_id);
  }

  void HideAnchoredMessageCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_anchored_message", page_action_id);
    if (!on_anchored_message_hide_.is_null()) {
      on_anchored_message_hide_.Run(page_action_id);
    }
  }

  std::set<actions::ActionId> suppressed_actions_;
  std::unique_ptr<internal::PriorityChipSelector> selector;
  std::vector<std::pair<std::string, actions::ActionId>> calls;
  base::RepeatingCallback<void(actions::ActionId)> on_chip_show_;
  base::RepeatingCallback<void(actions::ActionId)> on_chip_hide_;
  base::RepeatingCallback<void(actions::ActionId)> on_anchored_message_hide_;
};

TEST_F(PriorityChipSelectorTest, ShowSingleChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, HigherPriorityPreemptsLowerPriority) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, LowerPriorityIgnored) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  // Now hide the higher-priority chip; lower one should expand.
  selector->RequestChipHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, SamePriorityIgnored) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, SamePriorityReevalSuppression) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  // Suppress chip 0 and ask to reevaluate priorities; chip 1 should show up.
  suppressed_actions_.insert(0);
  selector->ReevaluateAfterSuppressionChange();

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, ReevalSuppressionReentry) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  // Suppress chip 0 and ask to reevaluate priorities; chip 1 should show up.
  suppressed_actions_.insert(0);

  // ... have a bunch of other chips queued while suppression of 0 is applied.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      for (int i = 2; i < 100; ++i) {
        selector->RequestChipShow(
            i,
            SuggestionChipConfig{
                .priority = PageActionPriorityCategory::kProactiveSuggestion});
      }
    }
  });
  selector->ReevaluateAfterSuppressionChange();

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, ReevalSuppressionReentry2) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      2, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  // Suppress chip 0 and ask to reevaluate priorities; chip 2 should show up.
  suppressed_actions_.insert(0);
  suppressed_actions_.insert(1);
  calls.clear();
  selector->ReevaluateAfterSuppressionChange();

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 2)));

  // Now Unsuppress, but when attempt to re-show 0 is made, hide it and 1.
  suppressed_actions_.clear();
  calls.clear();

  // ... have a bunch of other chips queued while suppression of 0 is applied.
  on_chip_show_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipHide(0);
      selector->RequestChipHide(1);
    }
  });

  selector->RequestChipHide(2);

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 2), Pair("show_chip", 0),
                                 Pair("hide_chip", 0), Pair("show_chip", 1),
                                 Pair("hide_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, HideAllActiveReentryErasesActiveChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});
  calls.clear();

  // Re-enter via ReevaluateAfterSuppressionChange() while HideAllActive() is
  // iterating active chips. Previously this invalidated the `active_chips_`
  // iterator when HideChip(0) erased chip 0.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      suppressed_actions_.insert(0);
      selector->ReevaluateAfterSuppressionChange();
      selector->RequestChipHide(0);
    }
  });

  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, HideAllActiveReentryShowsHigherPriorityChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});
  calls.clear();

  // Re-entrantly show a higher-priority chip while HideAllActive() is running
  // for a lower-priority preemption request.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipShow(
          2, SuggestionChipConfig{
                 .priority =
                     PageActionPriorityCategory::kSecurityTrustAndPermissions});
    }
  });

  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 2)));
}

TEST_F(PriorityChipSelectorTest,
       HideAllActiveReentryShowsSamePriorityNonSecurityChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});
  calls.clear();

  // Re-entrantly show a same-priority non-security chip while HideAllActive()
  // is running. Both chips must not show at once.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipShow(
          2, SuggestionChipConfig{
                 .priority = PageActionPriorityCategory::kProactiveSuggestion});
    }
  });

  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 2)));
}

TEST_F(PriorityChipSelectorTest,
       HideAllActiveReentryShowsLowerPriorityChipDuringSecurityRequest) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});
  calls.clear();

  // Re-entrantly show a lower-priority chip while HideAllActive() is running
  // for a security chip request. The lower-priority chip must be hidden before
  // showing the security chip, and active_priority_ must be updated to
  // security.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipShow(
          2, SuggestionChipConfig{
                 .priority = PageActionPriorityCategory::kProactiveSuggestion});
    }
  });

  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 2),
                                 Pair("hide_chip", 2), Pair("show_chip", 1)));

  // Verify active_priority_ is kSecurityTrustAndPermissions (not stuck at
  // kProactiveSuggestion) by checking that kStrategicPromotion is ignored.
  calls.clear();
  selector->RequestChipShow(
      3, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kStrategicPromotion});
  EXPECT_THAT(calls, IsEmpty());
}

TEST_F(PriorityChipSelectorTest, HideAllActiveReentryCancelsRequestingChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});
  calls.clear();

  // If hiding chip 0 cancels the incoming chip 1 request re-entrantly, chip 1
  // must not be shown after HideAllActive() returns.
  on_chip_hide_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipHide(1);
    }
  });

  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, ShowChipReentryHidesChipResetsPriority) {
  on_chip_show_ = base::BindLambdaForTesting([&](actions::ActionId id) {
    if (id == 0) {
      selector->RequestChipHide(0);
    }
  });

  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  on_chip_show_.Reset();
  calls.clear();

  // Because chip 0 was hidden re-entrantly during ShowChip(), active_priority_
  // must be cleared so a lower-priority chip can now show.
  selector->RequestChipShow(
      1, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest,
       UserInteractionDowngradeReentryHidesAnchoredMessage) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(
             PageActionPriorityCategory::kSecurityTrustAndPermissions));
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([&](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageHide(0);
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest,
       UserInteractionDowngradeReentrySecurityAnchoredMessageDowngradesToChip) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(
             PageActionPriorityCategory::kSecurityTrustAndPermissions));
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([&](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageShow(
              2, AnchoredMessageConfig(
                     PageActionPriorityCategory::kSecurityTrustAndPermissions));
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0),
                                 Pair("show_chip", 2), Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest,
       UserInteractionDowngradeReentryCancelsRequestingAnchoredMessage) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(
             PageActionPriorityCategory::kSecurityTrustAndPermissions));
  calls.clear();

  on_anchored_message_hide_ =
      base::BindLambdaForTesting([&](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageHide(1);
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0),
                                 Pair("hide_anchored_message", 1),
                                 Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, PriorityChangeReevalSuppression) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  // Change priority of action 1; that should make it expand in preference to
  // 0.
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));

  // Suppress chip 1; we should get 0 to expand.
  calls.clear();
  suppressed_actions_.insert(1);
  selector->ReevaluateAfterSuppressionChange();
  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 1), Pair("show_chip", 0)));

  // Unsuppress chip 1, it should be what's expanded, with 0 collapsed again.
  calls.clear();
  suppressed_actions_.erase(1);
  selector->ReevaluateAfterSuppressionChange();
  EXPECT_THAT(calls, ElementsAre(Pair("hide_chip", 0), Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityAllowsMultipleChips) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, AnchoredMessagePreemptsLowerPriorityChip) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityAllowsChipAndMessage) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest,
       ChipDoesntPreemptHigherPriorityAnchoredMessage) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  // ContextualCue is lower than security/trust/permissions, so it should be
  // ignored.
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorTest, HideClearsPriority) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestChipHide(0);

  // Now lower priority should be allowed.
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityChipThenMessage) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityMultipleChipsHideOne) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  selector->RequestChipHide(0);

  // Priority should still be security/trust/permissions because of chip 1.
  selector->RequestChipShow(
      2, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("show_chip", 1),
                                 Pair("hide_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, SamePriorityChipThenMessage) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));

  // Message should be ignored as a chip of the same priority is active.
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest, SecuritySecondAnchoredMessageDowngraded) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, UserInteractionDowngradesAnchoredMessage) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(
      calls, ElementsAre(Pair("show_anchored_message", 0),
                         Pair("hide_anchored_message", 0), Pair("show_chip", 0),
                         Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest, UserInteractionPreemptsLowerPriority) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  // Lower priority (ContextualCue) should be hidden, not downgraded.
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0), Pair("hide_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest, UserInteractionAlongsideSecurityChips) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  // security/trust/permissions chip should remain showing alongside
  // UserInteraction message.
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityChipShownWhileUserInteractionActive) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest,
       SecurityAnchoredMessageDowngradedWhileUserInteractionActive) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorTest, SecurityShowsAfterUserInteractionDismissed) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestAnchoredMessageHide(0);
  selector->RequestAnchoredMessageShow(
      2,
      AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(
      calls, ElementsAre(Pair("show_anchored_message", 0), Pair("show_chip", 1),
                         Pair("hide_anchored_message", 0),
                         Pair("show_anchored_message", 2)));
}

TEST_F(PriorityChipSelectorTest, AnchoredMessageDowngradedOnTabDeactivation) {
  base::test::ScopedFeatureList feature_list(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(true);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));

  selector->OnTabActiveChanged(false);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("hide_anchored_message", 0),
                                 Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest,
       AnchoredMessageNotDowngradedOnTabDeactivationWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(true);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));

  selector->OnTabActiveChanged(false);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorTest,
       AnchoredMessageUserInteractionNotDowngradedOnTabDeactivation) {
  base::test::ScopedFeatureList feature_list(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(true);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));

  selector->OnTabActiveChanged(false);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorTest,
       AnchoredMessageDowngradedWhenRequestedOnInactiveTab) {
  base::test::ScopedFeatureList feature_list(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(false);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorTest,
       AnchoredMessageUserInteractionNotDowngradedWhenRequestedOnInactiveTab) {
  base::test::ScopedFeatureList feature_list(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(false);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(
    PriorityChipSelectorTest,
    AnchoredMessageNotDowngradedWhenRequestedOnInactiveTabWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPageActionAnchoredMessageActiveTabOnly);

  selector->OnTabActiveChanged(false);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

DEFINE_LOCAL_PRODUCT_MESSAGE_KEY(
    kTestBlockingNotice,
    user_education::ProductMessageType::kLegalOrComplianceNotice);

class PriorityChipSelectorPmcTest : public testing::Test {
 public:
  PriorityChipSelectorPmcTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {features::kPageActionsPrioritySelector,
         features::kPageActionsPrioritySelectorProductMessagingController,
         features::kPageActionAnchoredMessageActiveTabOnly},
        /*disabled_features=*/{});
  }

  void SetUp() override {
    pmc_.Init(session_provider_, storage_service_,
              user_education::ProductMessagingPolicyImpl::CreateDefault());
    selector = std::make_unique<internal::PriorityChipSelector>(
        base::BindRepeating([](actions::ActionId) { return false; }),
        base::BindRepeating(&PriorityChipSelectorPmcTest::ShowChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(&PriorityChipSelectorPmcTest::HideChipCallback,
                            base::Unretained(this)),
        base::BindRepeating(
            &PriorityChipSelectorPmcTest::ShowAnchoredMessageCallback,
            base::Unretained(this)),
        base::BindRepeating(
            &PriorityChipSelectorPmcTest::HideAnchoredMessageCallback,
            base::Unretained(this)),
        &pmc_);
  }

  void ShowChipCallback(actions::ActionId page_action_id,
                        const SuggestionChipConfig& config) {
    calls.emplace_back("show_chip", page_action_id);
  }

  void HideChipCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_chip", page_action_id);
  }

  void ShowAnchoredMessageCallback(actions::ActionId page_action_id,
                                   const AnchoredMessageConfig& config) {
    calls.emplace_back("show_anchored_message", page_action_id);
  }

  void HideAnchoredMessageCallback(actions::ActionId page_action_id) {
    calls.emplace_back("hide_anchored_message", page_action_id);
    if (!on_anchored_message_hide_.is_null()) {
      on_anchored_message_hide_.Run(page_action_id);
    }
  }

  user_education::ProductMessagingHandle AcquireBlockingNotice() {
    user_education::ProductMessagingHandle blocking_handle;
    base::RunLoop run_loop;
    pmc().QueueMessage(
        kTestBlockingNotice,
        base::BindOnce(
            [](user_education::ProductMessagingHandle* handle_dest,
               base::RepeatingClosure quit_closure,
               user_education::ProductMessagingHandle h) {
              *handle_dest = std::move(h);
              (*handle_dest)->SetShown();
              quit_closure.Run();
            },
            &blocking_handle, run_loop.QuitClosure()));
    run_loop.Run();
    return blocking_handle;
  }

  user_education::ProductMessagingController& pmc() { return pmc_; }
  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  user_education::test::TestUserEducationSessionProvider session_provider_{
      false};
  user_education::test::TestUserEducationStorageService storage_service_;
  user_education::ProductMessagingController pmc_;
  std::unique_ptr<internal::PriorityChipSelector> selector;
  std::vector<std::pair<std::string, actions::ActionId>> calls;
  base::RepeatingCallback<void(actions::ActionId)> on_anchored_message_hide_;
};

TEST_F(PriorityChipSelectorPmcTest, ShowAnchoredMessage_WaitsForPmcPermission) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kWaiting);

  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kShowing);

  selector->RequestAnchoredMessageHide(0);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("hide_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest,
       ShowAnchoredMessage_TimesOutAfter10sAndDowngradesToChip) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();
  ASSERT_TRUE(blocking_handle);

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());

  task_environment().FastForwardBy(base::Seconds(9));
  EXPECT_THAT(calls, IsEmpty());

  task_environment().FastForwardBy(base::Seconds(1));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest,
       UserInteractionAnchoredMessage_BypassesPmc) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();
  ASSERT_TRUE(blocking_handle);

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest, UserInteraction_CancelsPendingPmcMessage) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 1)));

  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorPmcTest,
       HigherPriorityAnchoredMessage_PreemptsPendingPmcMessage) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kQuietUtility));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  blocking_handle.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorPmcTest,
       HigherPriorityChip_PreemptsPendingPmcMessage) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kQuietUtility));
  selector->RequestChipShow(
      1, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 1)));
}

TEST_F(PriorityChipSelectorPmcTest, LowerPriorityIgnoredWhilePendingPmc) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kQuietUtility));
  selector->RequestChipShow(
      2, SuggestionChipConfig{.priority =
                                  PageActionPriorityCategory::kQuietUtility});

  EXPECT_THAT(calls, IsEmpty());

  blocking_handle.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorPmcTest,
       RequestAnchoredMessageHide_CancelsPendingPmc) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  selector->RequestAnchoredMessageHide(0);

  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);

  blocking_handle.reset();
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, IsEmpty());
}

TEST_F(PriorityChipSelectorPmcTest,
       SecuritySecondAnchoredMessageDowngradedWhileFirstPending) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 1)));

  blocking_handle.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return calls.size() == 2; }));

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 1),
                                 Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorPmcTest, SecurityAlongsideChips_WithPmc) {
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority =
                 PageActionPriorityCategory::kSecurityTrustAndPermissions});
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));

  ASSERT_TRUE(base::test::RunUntil([&]() { return calls.size() == 2; }));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

TEST_F(PriorityChipSelectorPmcTest,
       SameIdLowerPriorityAnchoredMessageReplacesPending) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  // Request higher priority anchored message for ID 0 while PMC is blocked.
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, IsEmpty());

  // Request lower priority anchored message for the same ID 0.
  // Cancelling the pending higher-priority request should reset
  // active_priority_ and queue the lower-priority anchored message.
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());

  // Release the blocking notice and verify the lower-priority anchored message
  // shows.
  blocking_handle.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorPmcTest, SameIdChipReplacesPendingAnchoredMessage) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  // Request higher priority anchored message for ID 0 while PMC is blocked.
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kSecurityTrustAndPermissions));
  EXPECT_THAT(calls, IsEmpty());

  // Request chip show for the same ID 0 with lower priority.
  selector->RequestChipShow(
      0, SuggestionChipConfig{
             .priority = PageActionPriorityCategory::kProactiveSuggestion});

  // Chip shows immediately.
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));

  // Fast forward 10s: PMC timeout should not fire for the cancelled anchored
  // message.
  blocking_handle.reset();
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorPmcTest,
       PendingPmcMessage_DowngradedOnTabDeactivation) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->OnTabActiveChanged(true);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kWaiting);

  // Tab deactivation should cancel pending PMC message and downgrade to chip.
  selector->OnTabActiveChanged(false);
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);

  // Release blocking notice and fast forward: no further calls.
  blocking_handle.reset();
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorPmcTest,
       ActivePmcMessage_DowngradedOnTabDeactivation) {
  selector->OnTabActiveChanged(true);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kShowing);

  // Tab deactivation should hide anchored message, release PMC handle, and show
  // chip.
  selector->OnTabActiveChanged(false);
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0),
                                 Pair("hide_anchored_message", 0),
                                 Pair("show_chip", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest,
       AnchoredMessageRequestedOnInactiveTab_BypassesPmcAndShowsChip) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->OnTabActiveChanged(false);
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));

  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest, FeatureDisabled_ShowsImmediately) {
  feature_list_.Reset();
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{features::kPageActionsPrioritySelector,
                            features::kPageActionAnchoredMessageActiveTabOnly},
      /*disabled_features=*/{
          features::kPageActionsPrioritySelectorProductMessagingController});

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest, ActiveTabOnlyDisabled_ShowsImmediately) {
  feature_list_.Reset();
  feature_list_.InitWithFeatures(
      /*enabled_features=*/
      {features::kPageActionsPrioritySelector,
       features::kPageActionsPrioritySelectorProductMessagingController},
      /*disabled_features=*/{
          features::kPageActionAnchoredMessageActiveTabOnly});

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);
}

TEST_F(PriorityChipSelectorPmcTest, NullPmc_ShowsImmediately) {
  auto null_pmc_selector = std::make_unique<internal::PriorityChipSelector>(
      base::BindRepeating([](actions::ActionId) { return false; }),
      base::BindRepeating(&PriorityChipSelectorPmcTest::ShowChipCallback,
                          base::Unretained(this)),
      base::BindRepeating(&PriorityChipSelectorPmcTest::HideChipCallback,
                          base::Unretained(this)),
      base::BindRepeating(
          &PriorityChipSelectorPmcTest::ShowAnchoredMessageCallback,
          base::Unretained(this)),
      base::BindRepeating(
          &PriorityChipSelectorPmcTest::HideAnchoredMessageCallback,
          base::Unretained(this)),
      nullptr);

  null_pmc_selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));

  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
}

TEST_F(PriorityChipSelectorPmcTest,
       DowngradeQueuedAnchoredMessageRequests_CancelsPendingPmcAndShowsChip) {
  user_education::ProductMessagingHandle blocking_handle =
      AcquireBlockingNotice();

  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(PageActionPriorityCategory::kProactiveSuggestion));
  EXPECT_THAT(calls, IsEmpty());
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kWaiting);

  selector->DowngradeQueuedAnchoredMessageRequests();
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);

  blocking_handle.reset();
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, ElementsAre(Pair("show_chip", 0)));
}

TEST_F(PriorityChipSelectorPmcTest,
       UserInteractionDowngradeReentryWithPmcDowngradesToChip) {
  selector->RequestAnchoredMessageShow(
      0, AnchoredMessageConfig(
             PageActionPriorityCategory::kSecurityTrustAndPermissions));
  ASSERT_TRUE(base::test::RunUntil([&]() { return !calls.empty(); }));
  EXPECT_THAT(calls, ElementsAre(Pair("show_anchored_message", 0)));
  calls.clear();

  // Re-entrantly requesting a security anchored message while downgrading the
  // active anchored message for a UserInteraction request must downgrade to a
  // chip instead of queueing into PMC.
  on_anchored_message_hide_ =
      base::BindLambdaForTesting([&](actions::ActionId id) {
        if (id == 0) {
          selector->RequestAnchoredMessageShow(
              2, AnchoredMessageConfig(
                     PageActionPriorityCategory::kSecurityTrustAndPermissions));
        }
      });

  selector->RequestAnchoredMessageShow(
      1, AnchoredMessageConfig(PageActionPriorityCategory::kUserInteraction));

  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0),
                                 Pair("show_chip", 2), Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
  EXPECT_EQ(pmc().GetMessageStatus(
                internal::PriorityChipSelector::kAnchoredMessageId),
            user_education::ProductMessageStatus::kNone);

  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_THAT(calls, ElementsAre(Pair("hide_anchored_message", 0),
                                 Pair("show_chip", 2), Pair("show_chip", 0),
                                 Pair("show_anchored_message", 1)));
}

}  // namespace
}  // namespace page_actions
