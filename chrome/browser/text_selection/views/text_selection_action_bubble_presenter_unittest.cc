// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/views/text_selection_action_bubble_presenter.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/composite_selection_classifier.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/text_selection/views/text_selection_action_bubble_view.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace text_selection {
namespace {

constexpr char16_t kDefaultPillLabel[] = u"6:00 AM PST \u00B7 Copy";
constexpr char16_t kDefaultAccessibleName[] = u"Copy 6:00 AM PST";

void ClickActionButton(views::MdTextButton* button) {
  const ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(button).NotifyClick(click);
}

class RecordingSelectionActionProvider : public SelectionActionProvider {
 public:
  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const override {
    return {SelectionCategory::kForeignTimezone};
  }

  std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) override {
    return SelectionAction(kDefaultPillLabel, kDefaultAccessibleName,
                           kDefaultAccessibleName, *this);
  }

  void ExecuteAction(tabs::TabInterface& source_tab,
                     content::RenderFrameHost& source_frame,
                     const ClassifiedSelection& selection) override {
    ++execute_count_;
    last_tab_handle_ = source_tab.GetHandle();
    last_frame_id_ = source_frame.GetGlobalId();
  }

  int execute_count() const { return execute_count_; }
  tabs::TabHandle last_tab_handle() const { return last_tab_handle_; }
  content::GlobalRenderFrameHostId last_frame_id() const {
    return last_frame_id_;
  }

 private:
  int execute_count_ = 0;
  tabs::TabHandle last_tab_handle_;
  content::GlobalRenderFrameHostId last_frame_id_;
};

class TextSelectionActionBubblePresenterTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    TextSelectionServiceFactory::GetInstance()
        ->SetTestingSubclassFactoryAndUse<TextSelectionService>(
            profile_.get(),
            base::BindOnce(
                [](raw_ptr<RecordingSelectionActionProvider>* out_ptr,
                   content::BrowserContext* context)
                    -> std::unique_ptr<TextSelectionService> {
                  auto provider =
                      std::make_unique<RecordingSelectionActionProvider>();
                  *out_ptr = provider.get();
                  std::vector<std::unique_ptr<SelectionActionProvider>>
                      providers;
                  providers.push_back(std::move(provider));
                  return std::make_unique<TextSelectionService>(
                      CompositeSelectionClassifier::CreateDefault(),
                      std::move(providers));
                },
                &provider_));

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("https://example.com/"));

    ON_CALL(tab_, GetContents())
        .WillByDefault(::testing::Return(web_contents_.get()));
    ON_CALL(tab_, GetProfile())
        .WillByDefault(::testing::Return(profile_.get()));
    ON_CALL(tab_, GetWeakPtr()).WillByDefault([this]() {
      return tab_weak_factory_.GetWeakPtr();
    });

    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    parent_widget_->SetBounds(gfx::Rect(50, 50, 600, 400));
    web_view_ = parent_widget_->SetContentsView(
        std::make_unique<views::WebView>(profile_.get()));
    web_view_->SetWebContents(web_contents_.get());
    parent_widget_->Show();
    parent_widget_->LayoutRootViewIfNecessary();

    presenter_ = std::make_unique<TextSelectionActionBubblePresenter>();
  }

  void TearDown() override {
    presenter_.reset();
    tab_weak_factory_.InvalidateWeakPtrs();
    if (web_view_) {
      web_view_->SetWebContents(nullptr);
      web_view_ = nullptr;
    }
    if (parent_widget_) {
      parent_widget_->CloseNow();
      parent_widget_.reset();
    }
    provider_ = nullptr;
    web_contents_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  static ClassifiedSelection MakeSelection() {
    return ClassifiedSelection(
        u"3:00 PM CET",
        ForeignTimezoneData{base::Time::FromSecondsSinceUnixEpoch(1768485600)});
  }

  SelectionAction MakeAction(std::u16string pill_label = kDefaultPillLabel) {
    return SelectionAction(std::move(pill_label), kDefaultAccessibleName,
                           kDefaultAccessibleName, *provider_);
  }

  views::MdTextButton* FindVisibleActionButton() {
    const views::ElementTrackerViews::ViewList views =
        views::ElementTrackerViews::GetInstance()
            ->GetAllMatchingViewsInAnyContext(
                TextSelectionActionBubbleView::kActionButtonElementId,
                /*require_visible=*/true);
    return views.empty() ? nullptr
                         : static_cast<views::MdTextButton*>(views[0]);
  }

  size_t CountVisibleActionButtons() {
    return views::ElementTrackerViews::GetInstance()
        ->GetAllMatchingViewsInAnyContext(
            TextSelectionActionBubbleView::kActionButtonElementId,
            /*require_visible=*/true)
        .size();
  }

  content::RenderViewHostTestEnabler rvh_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<RecordingSelectionActionProvider> provider_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  tabs::MockTabInterface tab_;
  base::WeakPtrFactory<tabs::TabInterface> tab_weak_factory_{&tab_};
  std::unique_ptr<views::Widget> parent_widget_;
  raw_ptr<views::WebView> web_view_ = nullptr;
  std::unique_ptr<TextSelectionActionBubblePresenter> presenter_;
};

TEST_F(TextSelectionActionBubblePresenterTest,
       ShowsReplacesHidesAndExecutesPrimaryActionOnClick) {
  const gfx::Rect anchor(120, 140, 120, 20);
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor,
                   MakeAction(), MakeSelection());
  EXPECT_EQ(CountVisibleActionButtons(), 1u);

  // Second Show() replaces the prior bubble instead of stacking widgets.
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor,
                   MakeAction(), MakeSelection());
  EXPECT_EQ(CountVisibleActionButtons(), 1u);

  // Hide() closes the live bubble synchronously.
  presenter_->Hide();
  EXPECT_EQ(CountVisibleActionButtons(), 0u);

  // Clicking a presented pill dispatches to the primary provider.
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor,
                   MakeAction(), MakeSelection());
  views::MdTextButton* button = FindVisibleActionButton();
  ASSERT_NE(button, nullptr);
  ClickActionButton(button);
  EXPECT_EQ(provider_->execute_count(), 1);
  EXPECT_EQ(provider_->last_tab_handle(), tab_.GetHandle());
  EXPECT_EQ(provider_->last_frame_id(),
            web_contents_->GetPrimaryMainFrame()->GetGlobalId());
  EXPECT_EQ(CountVisibleActionButtons(), 0u);
}

TEST_F(TextSelectionActionBubblePresenterTest,
       RejectsInvalidInputsCrossPageFrameAndStaleDocumentClicks) {
  const gfx::Rect anchor(120, 140, 120, 20);
  const SelectionAction action = MakeAction();
  const ClassifiedSelection selection = MakeSelection();

  // Null WebContents, empty anchor, empty pill label, and cross-page frame
  // return early without creating a bubble.
  ON_CALL(tab_, GetContents()).WillByDefault(::testing::Return(nullptr));
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor, action,
                   selection);
  EXPECT_EQ(CountVisibleActionButtons(), 0u);
  ON_CALL(tab_, GetContents())
      .WillByDefault(::testing::Return(web_contents_.get()));

  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), gfx::Rect(),
                   action, selection);
  EXPECT_EQ(CountVisibleActionButtons(), 0u);

  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor,
                   MakeAction(std::u16string()), selection);
  EXPECT_EQ(CountVisibleActionButtons(), 0u);

  std::unique_ptr<content::WebContents> other_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL("https://other.example/"));
  presenter_->Show(tab_, *other_contents->GetPrimaryMainFrame(), anchor, action,
                   selection);
  EXPECT_EQ(CountVisibleActionButtons(), 0u);

  // Unattached WebContents (no top-level native window) no-ops cleanly.
  web_view_->SetWebContents(nullptr);
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor, action,
                   selection);
  EXPECT_EQ(CountVisibleActionButtons(), 0u);
  web_view_->SetWebContents(web_contents_.get());

  // Stale primary document after navigation does not execute on click.
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor, action,
                   selection);
  views::MdTextButton* nav_button = FindVisibleActionButton();
  ASSERT_NE(nav_button, nullptr);
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://navigated.example/"));
  ClickActionButton(nav_button);
  EXPECT_EQ(provider_->execute_count(), 0);

  // Detached subframe does not execute on click even while primary frame lives.
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_NE(child, nullptr);
  presenter_->Show(tab_, *child, anchor, action, selection);
  views::MdTextButton* child_button = FindVisibleActionButton();
  ASSERT_NE(child_button, nullptr);
  content::RenderFrameHostTester::For(child)->Detach();
  ClickActionButton(child_button);
  EXPECT_EQ(provider_->execute_count(), 0);

  // Destroyed WebContents does not execute on click.
  presenter_->Show(tab_, *web_contents_->GetPrimaryMainFrame(), anchor, action,
                   selection);
  views::MdTextButton* destroyed_button = FindVisibleActionButton();
  ASSERT_NE(destroyed_button, nullptr);
  web_view_->SetWebContents(nullptr);
  web_contents_.reset();
  ON_CALL(tab_, GetContents()).WillByDefault(::testing::Return(nullptr));
  ClickActionButton(destroyed_button);
  EXPECT_EQ(provider_->execute_count(), 0);
}

}  // namespace
}  // namespace text_selection
