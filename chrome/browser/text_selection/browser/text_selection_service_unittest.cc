// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_service.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

class FakeClassifier : public SelectionClassifier {
 public:
  void ClassifySelection(
      std::u16string_view surrounding_text,
      gfx::Range selection_range,
      const base::flat_set<SelectionCategory>& eligible_categories,
      std::string_view default_region_code,
      ClassifyCallback callback) override {
    std::move(callback).Run(std::nullopt);
  }
};

class FakeActionProvider : public SelectionActionProvider {
 public:
  FakeActionProvider(base::flat_set<SelectionCategory> categories,
                     bool enabled,
                     std::optional<std::u16string> label,
                     std::vector<std::u16string>* executed_log,
                     int* build_calls = nullptr)
      : categories_(std::move(categories)),
        enabled_(enabled),
        label_(std::move(label)),
        executed_log_(executed_log),
        build_calls_(build_calls) {}

  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const override {
    return enabled_ ? categories_ : base::flat_set<SelectionCategory>{};
  }

  std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) override {
    if (build_calls_) {
      ++(*build_calls_);
    }
    if (!label_.has_value()) {
      return std::nullopt;
    }
    return SelectionAction(*label_, *label_, *label_, *this);
  }

  void ExecuteAction(tabs::TabInterface& source_tab,
                     content::RenderFrameHost& source_frame,
                     const ClassifiedSelection& selection) override {
    executed_log_->push_back(selection.matched_text + (label_.has_value()
                                                           ? u":labeled"
                                                           : u":unlabeled"));
  }

 private:
  base::flat_set<SelectionCategory> categories_;
  bool enabled_;
  std::optional<std::u16string> label_;
  raw_ptr<std::vector<std::u16string>> executed_log_;
  raw_ptr<int> build_calls_;
};

class TextSelectionServiceTest : public ChromeRenderViewHostTestHarness {};

TEST_F(TextSelectionServiceTest,
       GetEligibleCategoriesAggregatesOnlyEnabledProviders) {
  std::vector<std::u16string> executed;
  std::vector<std::unique_ptr<SelectionActionProvider>> providers;
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      /*enabled=*/true, u"Timezone Action", &executed));
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kStreetAddress},
      /*enabled=*/false, u"Disabled Maps Action", &executed));
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
      /*enabled=*/true, u"Unit Action", &executed));

  TextSelectionService service(std::make_unique<FakeClassifier>(),
                               std::move(providers));
  tabs::MockTabInterface tab;

  EXPECT_THAT(service.GetEligibleCategories(tab),
              UnorderedElementsAre(SelectionCategory::kForeignTimezone,
                                   SelectionCategory::kMeasurementUnit));
}

TEST_F(TextSelectionServiceTest,
       BuildActionsPreservesOrderFiltersDisabledAndDispatchesToOwningProvider) {
  std::vector<std::u16string> first_executed;
  std::vector<std::u16string> second_executed;
  int disabled_build_calls = 0;
  int wrong_category_build_calls = 0;
  int nullopt_build_calls = 0;
  int secondary_build_calls = 0;

  std::vector<std::unique_ptr<SelectionActionProvider>> providers;
  // Leading disabled, wrong-category, and nullopt-returning providers ensure
  // `BuildPrimaryAction` exercises fallthrough before finding the primary hit.
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      /*enabled=*/false, u"Disabled Action", &first_executed,
      &disabled_build_calls));
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kStreetAddress},
      /*enabled=*/true, u"Maps Action", &first_executed,
      &wrong_category_build_calls));
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      /*enabled=*/true, std::nullopt, &first_executed, &nullopt_build_calls));
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      /*enabled=*/true, u"Primary Action", &first_executed));
  // Second enabled matching provider preserves 1-to-Many ordering and verifies
  // `BuildPrimaryAction` short-circuits before calling it.
  providers.push_back(std::make_unique<FakeActionProvider>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      /*enabled=*/true, u"Secondary Action", &second_executed,
      &secondary_build_calls));

  TextSelectionService service(std::make_unique<FakeClassifier>(),
                               std::move(providers));
  tabs::MockTabInterface tab;
  const ClassifiedSelection selection(
      u"3:00 PM CET",
      ForeignTimezoneData{base::Time::FromSecondsSinceUnixEpoch(1768485600)});

  std::optional<SelectionAction> primary =
      service.BuildPrimaryAction(tab, selection);
  ASSERT_TRUE(primary.has_value());
  EXPECT_EQ(primary->pill_label, u"Primary Action");
  EXPECT_EQ(disabled_build_calls, 0);
  EXPECT_EQ(wrong_category_build_calls, 0);
  EXPECT_EQ(nullopt_build_calls, 1);
  EXPECT_EQ(secondary_build_calls, 0);

  std::vector<SelectionAction> actions = service.BuildActions(tab, selection);
  ASSERT_EQ(actions.size(), 2u);
  EXPECT_EQ(actions[0].pill_label, u"Primary Action");
  EXPECT_EQ(actions[1].pill_label, u"Secondary Action");
  EXPECT_EQ(disabled_build_calls, 0);
  EXPECT_EQ(wrong_category_build_calls, 0);
  EXPECT_EQ(nullopt_build_calls, 2);
  EXPECT_EQ(secondary_build_calls, 1);

  const ClassifiedSelection unmatched(u"180°C", MeasurementUnitData{u"356°F"});
  EXPECT_FALSE(service.BuildPrimaryAction(tab, unmatched).has_value());
  EXPECT_THAT(service.BuildActions(tab, unmatched), IsEmpty());

  actions[1].provider->ExecuteAction(tab, *main_rfh(), selection);
  EXPECT_THAT(first_executed, IsEmpty());
  EXPECT_THAT(second_executed, UnorderedElementsAre(u"3:00 PM CET:labeled"));
}

TEST_F(TextSelectionServiceTest,
       FactoryReturnsIsolatedServicesForRegularAndIncognitoProfiles) {
  TextSelectionService* service =
      TextSelectionServiceFactory::GetForProfile(profile());
  ASSERT_NE(service, nullptr);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  TextSelectionService* otr_service =
      TextSelectionServiceFactory::GetForProfile(otr_profile);
  ASSERT_NE(otr_service, nullptr);
  EXPECT_NE(otr_service, service);

  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  EXPECT_EQ(TextSelectionServiceFactory::GetForProfile(guest_profile.get()),
            nullptr);

  tabs::MockTabInterface tab;
  EXPECT_THAT(service->GetEligibleCategories(tab), IsEmpty());
}

}  // namespace
}  // namespace text_selection
