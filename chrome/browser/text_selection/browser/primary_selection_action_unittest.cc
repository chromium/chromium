// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/primary_selection_action.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/composite_selection_classifier.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace text_selection {
namespace {

class RecordingActionProvider : public SelectionActionProvider {
 public:
  explicit RecordingActionProvider(bool eligible) : eligible_(eligible) {}

  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const override {
    if (!eligible_) {
      return {};
    }
    return {SelectionCategory::kForeignTimezone};
  }

  std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) override {
    if (!eligible_) {
      return std::nullopt;
    }
    return SelectionAction(u"6:00 AM PST \u00B7 Copy", u"Copy 6:00 AM PST",
                           u"Copy 6:00 AM PST", *this);
  }

  void ExecuteAction(tabs::TabInterface& source_tab,
                     content::RenderFrameHost& source_frame,
                     const ClassifiedSelection& selection) override {
    ++execute_count_;
    last_tab_handle_ = source_tab.GetHandle();
    last_frame_id_ = source_frame.GetGlobalId();
    last_selection_ = selection;
  }

  void set_eligible(bool eligible) { eligible_ = eligible; }
  int execute_count() const { return execute_count_; }
  tabs::TabHandle last_tab_handle() const { return last_tab_handle_; }
  content::GlobalRenderFrameHostId last_frame_id() const {
    return last_frame_id_;
  }
  const std::optional<ClassifiedSelection>& last_selection() const {
    return last_selection_;
  }

 private:
  bool eligible_ = true;
  int execute_count_ = 0;
  tabs::TabHandle last_tab_handle_;
  content::GlobalRenderFrameHostId last_frame_id_;
  std::optional<ClassifiedSelection> last_selection_;
};

class PrimarySelectionActionTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ON_CALL(tab_, GetContents())
        .WillByDefault(::testing::Return(web_contents()));
    ON_CALL(tab_, GetProfile()).WillByDefault(::testing::Return(profile()));
  }

  void TearDown() override {
    provider_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  RecordingActionProvider* InstallServiceWithProvider(bool eligible) {
    TextSelectionServiceFactory::GetInstance()
        ->SetTestingSubclassFactoryAndUse<TextSelectionService>(
            browser_context(),
            base::BindOnce(
                [](bool is_eligible, raw_ptr<RecordingActionProvider>* out_ptr,
                   content::BrowserContext* context)
                    -> std::unique_ptr<TextSelectionService> {
                  auto provider =
                      std::make_unique<RecordingActionProvider>(is_eligible);
                  *out_ptr = provider.get();
                  std::vector<std::unique_ptr<SelectionActionProvider>>
                      providers;
                  providers.push_back(std::move(provider));
                  return std::make_unique<TextSelectionService>(
                      CompositeSelectionClassifier::CreateDefault(),
                      std::move(providers));
                },
                eligible, &provider_));
    return provider_.get();
  }

  static ClassifiedSelection MakeSelection() {
    return ClassifiedSelection(
        u"3:00 PM CET",
        ForeignTimezoneData{base::Time::FromSecondsSinceUnixEpoch(1768485600)});
  }

  tabs::MockTabInterface tab_;
  raw_ptr<RecordingActionProvider> provider_ = nullptr;
};

TEST_F(PrimarySelectionActionTest, DispatchesToPrimaryProviderForTabAndFrame) {
  NavigateAndCommit(GURL("https://example.com/"));
  RecordingActionProvider* provider =
      InstallServiceWithProvider(/*eligible=*/true);
  ASSERT_NE(provider, nullptr);

  const ClassifiedSelection selection = MakeSelection();

  // Null WebContents or a frame from a different primary page no-ops.
  ON_CALL(tab_, GetContents()).WillByDefault(::testing::Return(nullptr));
  ExecutePrimarySelectionAction(tab_, *main_rfh(), selection);
  EXPECT_EQ(provider->execute_count(), 0);
  ON_CALL(tab_, GetContents()).WillByDefault(::testing::Return(web_contents()));

  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL("https://other.example/"));
  ExecutePrimarySelectionAction(tab_, *other_contents->GetPrimaryMainFrame(),
                                selection);
  EXPECT_EQ(provider->execute_count(), 0);

  ExecutePrimarySelectionAction(tab_, *main_rfh(), selection);
  EXPECT_EQ(provider->execute_count(), 1);
  EXPECT_EQ(provider->last_tab_handle(), tab_.GetHandle());
  EXPECT_EQ(provider->last_frame_id(), main_rfh()->GetGlobalId());
  EXPECT_EQ(provider->last_selection(), selection);

  // Ineligible provider produces no action and does not execute.
  provider->set_eligible(false);
  ExecutePrimarySelectionAction(tab_, *main_rfh(), selection);
  EXPECT_EQ(provider->execute_count(), 1);
}

TEST_F(PrimarySelectionActionTest, IgnoresWhenServiceUnavailable) {
  NavigateAndCommit(GURL("https://example.com/"));
  TextSelectionServiceFactory::GetInstance()->SetTestingFactory(
      browser_context(), BrowserContextKeyedServiceFactory::TestingFactory());
  ASSERT_EQ(TextSelectionServiceFactory::GetForProfile(profile()), nullptr);

  ExecutePrimarySelectionAction(tab_, *main_rfh(), MakeSelection());
}

}  // namespace
}  // namespace text_selection
