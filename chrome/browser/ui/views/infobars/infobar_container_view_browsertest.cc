// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/infobars/infobar_container_view.h"

#include <memory>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/infobars/confirm_infobar_creation_allowlist.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/infobars/confirm_infobar.h"
#include "chrome/browser/ui/views/infobars/infobar_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_manager.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace {

class PriorityInfoBarDelegate : public ConfirmInfoBarDelegate {
 public:
  PriorityInfoBarDelegate(infobars::InfoBarDelegate::InfobarPriority priority,
                          const std::u16string& message,
                          bool closeable = true)
      : priority_(priority), message_(message), closeable_(closeable) {}

  infobars::InfoBarDelegate::InfoBarIdentifier GetIdentifier() const override {
    return infobars::InfoBarDelegate::TEST_INFOBAR;
  }

  infobars::InfoBarDelegate::InfobarPriority GetPriority() const override {
    return priority_;
  }

  std::u16string GetMessageText() const override { return message_; }

  bool IsCloseable() const override { return closeable_; }

  // Ensure each infobar is treated as unique.
  bool EqualsDelegate(infobars::InfoBarDelegate* delegate) const override {
    return false;
  }

 private:
  const infobars::InfoBarDelegate::InfobarPriority priority_;
  const std::u16string message_;
  const bool closeable_;
};

}  // namespace

class InfoBarContainerViewBrowserTest : public InProcessBrowserTest {
 protected:
  InfoBarContainerViewBrowserTest() {
    // Disable animations to avoid flaky tests.
    animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  }

  InfoBarContainerView* GetInfoBarContainer() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->infobar_container();
  }

  infobars::InfoBarManager* GetInfoBarManager() {
    return infobars::ContentInfoBarManager::FromWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  infobars::InfoBar* AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority priority,
      const std::string& message,
      bool closeable = true) {
    auto delegate = std::make_unique<PriorityInfoBarDelegate>(
        priority, base::UTF8ToUTF16(message), closeable);
    return GetInfoBarManager()->AddInfoBar(ConfirmInfoBar::Create(
        ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
        std::move(delegate)));
  }

  infobars::InfoBar* AddNonCloseableInfoBar(
      infobars::InfoBarDelegate::InfobarPriority priority,
      const std::string& message) {
    return AddInfoBar(priority, message, /*closeable=*/false);
  }

  // Returns the message text of all currently visible infobar views.
  std::vector<std::string> GetVisibleInfoBarMessages() {
    std::vector<std::string> messages;
    InfoBarContainerView* container = GetInfoBarContainer();
    for (views::View* child : container->children()) {
      if (auto* infobar_view = AsViewClass<InfoBarView>(child);
          infobar_view && child->GetVisible()) {
        if (auto* delegate =
                infobar_view->delegate()->AsConfirmInfoBarDelegate()) {
          messages.push_back(base::UTF16ToUTF8(delegate->GetMessageText()));
        }
      }
    }
    return messages;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
};

//
// Tests for priority-based behavior.
//
class InfoBarContainerPriorityTest : public InfoBarContainerViewBrowserTest {
 protected:
  InfoBarContainerPriorityTest() {
    feature_list_.InitAndEnableFeature(features::kInfoBarQueuedCountPill);
  }

  // Helper to get the currently focused or stored view. On Wayland, the focused
  // view may be null. In that case, we return the stored view.
  views::View* GetFocusedOrStoredView(views::FocusManager* focus_manager) {
    views::View* focused_view = focus_manager->GetFocusedView();
    return focused_view ? focused_view : focus_manager->GetStoredFocusView();
  }

  // Returns the queued sequence indicator of `infobar`, or null if it was never
  // created.
  views::Label* GetQueuedCountPill(infobars::InfoBar* infobar) {
    views::View* indicator =
        static_cast<InfoBarView*>(infobar)->GetViewByElementId(
            InfoBarView::kQueuedIndicatorElementId);
    return indicator ? views::AsViewClass<views::Label>(indicator) : nullptr;
  }

  // Returns true if `infobar` currently shows the queued-count pill.
  bool IsPillVisibleOn(infobars::InfoBar* infobar) {
    views::Label* pill = GetQueuedCountPill(infobar);
    return pill && pill->GetVisible();
  }

  // Returns the indicator's label text, e.g. u"1 of 3". The label must exist.
  std::u16string PillTextOn(infobars::InfoBar* infobar) {
    return std::u16string(GetQueuedCountPill(infobar)->GetText());
  }
};

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountPillTracksQueue) {
  infobars::InfoBar* visible_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  // Nothing queued: no indicator.
  EXPECT_FALSE(IsPillVisibleOn(visible_infobar));

  infobars::InfoBar* queued_infobar =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
                 "Default 2 (Queued)");
  ASSERT_TRUE(IsPillVisibleOn(visible_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(visible_infobar));
  // Indicator is plain text without button-like pill containment.
  views::Label* indicator = GetQueuedCountPill(visible_infobar);
  EXPECT_EQ(nullptr, indicator->GetBackground());
  EXPECT_EQ(nullptr, indicator->GetBorder());

  // Force layout so `Label::OnBoundsChanged()` runs, verifying custom tooltip
  // text persists across layout passes and screen readers receive both the
  // "1 of 2" name and remaining-count description.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->LayoutRootViewIfNecessary();
  EXPECT_EQ(u"1 more infobar will appear when this one is closed",
            indicator->GetRenderedTooltipText(gfx::Point()));
  ui::AXNodeData ax_data;
  indicator->GetViewAccessibility().GetAccessibleNodeData(&ax_data);
  EXPECT_EQ(ax::mojom::Role::kStatus, ax_data.role);
  EXPECT_EQ(u"1 of 2",
            ax_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(
      u"1 more infobar will appear when this one is closed",
      ax_data.GetString16Attribute(ax::mojom::StringAttribute::kDescription));

  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kLow, "Low (Queued)");
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->LayoutRootViewIfNecessary();
  EXPECT_EQ(u"1 of 3", PillTextOn(visible_infobar));
  EXPECT_EQ(u"2 more infobars will appear when this one is closed",
            indicator->GetRenderedTooltipText(gfx::Point()));

  // Removing an infobar straight out of the queue updates the total.
  GetInfoBarManager()->RemoveInfoBar(queued_infobar);
  EXPECT_TRUE(IsPillVisibleOn(visible_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(visible_infobar));

  // Dismissing the host promotes the final queued infobar, showing "2 of 2".
  GetInfoBarManager()->RemoveInfoBar(visible_infobar);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Low (Queued)", GetVisibleInfoBarMessages()[0]);
  infobars::InfoBar* final_infobar = GetInfoBarManager()->infobars()[0];
  ASSERT_TRUE(IsPillVisibleOn(final_infobar));
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->LayoutRootViewIfNecessary();
  EXPECT_EQ(u"2 of 2", PillTextOn(final_infobar));
  EXPECT_EQ(
      u"Last queued infobar",
      GetQueuedCountPill(final_infobar)->GetRenderedTooltipText(gfx::Point()));
  ui::AXNodeData final_ax_data;
  GetQueuedCountPill(final_infobar)
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&final_ax_data);
  EXPECT_EQ(u"2 of 2", final_ax_data.GetString16Attribute(
                           ax::mojom::StringAttribute::kName));
  EXPECT_EQ(u"Last queued infobar",
            final_ax_data.GetString16Attribute(
                ax::mojom::StringAttribute::kDescription));

  // Closing the final bar resets the sequence so a subsequent standalone
  // infobar shows no indicator.
  GetInfoBarManager()->RemoveInfoBar(final_infobar);
  infobars::InfoBar* standalone = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Standalone");
  EXPECT_FALSE(IsPillVisibleOn(standalone));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountSurvivesMovingTabToNewWindow) {
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);

  infobars::InfoBar* infobar_1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* infobar_2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  infobars::InfoBar* infobar_3 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 3");
  ASSERT_EQ(u"1 of 3", PillTextOn(infobar_1));

  // Advance to "2 of 3" in the first browser window.
  GetInfoBarManager()->RemoveInfoBar(infobar_1);
  ASSERT_TRUE(IsPillVisibleOn(infobar_2));
  ASSERT_EQ(u"2 of 3", PillTextOn(infobar_2));

  // Detach Tab 1 into a brand-new browser window; sequence state lives on the
  // tab's InfoBarManager so the new window's InfoBarContainerView preserves
  // "2 of 3" and advances to "3 of 3".
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(browser(), {1});
  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);

  ASSERT_TRUE(IsPillVisibleOn(infobar_2));
  EXPECT_EQ(u"2 of 3", PillTextOn(infobar_2));

  infobars::InfoBarManager* moved_manager =
      infobars::ContentInfoBarManager::FromWebContents(
          new_browser->GetTabStripModel()->GetActiveWebContents());
  moved_manager->RemoveInfoBar(infobar_2);
  ASSERT_TRUE(IsPillVisibleOn(infobar_3));
  EXPECT_EQ(u"3 of 3", PillTextOn(infobar_3));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountHidesWhenQueueDrainsBeforeFirstAdvance) {
  infobars::InfoBar* visible_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* queued_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  ASSERT_TRUE(IsPillVisibleOn(visible_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(visible_infobar));

  // If the queued infobar disappears before the user ever advances, do not
  // leave "1 of 1" on the sole remaining infobar.
  GetInfoBarManager()->RemoveInfoBar(queued_infobar);
  EXPECT_FALSE(IsPillVisibleOn(visible_infobar));
}

IN_PROC_BROWSER_TEST_F(
    InfoBarContainerPriorityTest,
    QueuedCountProgressesThroughThreeBarsAndSurvivesTabSwitch) {
  infobars::InfoBar* infobar_1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* infobar_2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  infobars::InfoBar* infobar_3 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 3");
  ASSERT_TRUE(IsPillVisibleOn(infobar_1));
  EXPECT_EQ(u"1 of 3", PillTextOn(infobar_1));

  // Advance to 2 of 3 on Tab 0.
  GetInfoBarManager()->RemoveInfoBar(infobar_1);
  ASSERT_TRUE(IsPillVisibleOn(infobar_2));
  EXPECT_EQ(u"2 of 3", PillTextOn(infobar_2));

  // Open Tab 1 with its own 2-bar queue ("1 of 2").
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);
  infobars::InfoBar* tab1_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Tab1 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault, "Tab1 2");
  ASSERT_TRUE(IsPillVisibleOn(tab1_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(tab1_infobar));

  // Switch back to Tab 0: "2 of 3" is preserved.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(IsPillVisibleOn(infobar_2));
  EXPECT_EQ(u"2 of 3", PillTextOn(infobar_2));

  // Advance to 3 of 3 on Tab 0 and verify it also survives a tab round-trip.
  GetInfoBarManager()->RemoveInfoBar(infobar_2);
  ASSERT_TRUE(IsPillVisibleOn(infobar_3));
  EXPECT_EQ(u"3 of 3", PillTextOn(infobar_3));

  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_EQ(u"1 of 2", PillTextOn(tab1_infobar));

  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(IsPillVisibleOn(infobar_3));
  EXPECT_EQ(u"3 of 3", PillTextOn(infobar_3));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountPillSuppressedOnCriticalInfoBars) {
  infobars::InfoBar* critical_1 =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
                 "Critical 1");
  infobars::InfoBar* critical_2 =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
                 "Critical 2");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 1 (Queued)");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 2 (Queued)");

  // Both visible bars are security warnings: no indicator anywhere, even though
  // two infobars are queued.
  EXPECT_FALSE(IsPillVisibleOn(critical_1));
  EXPECT_FALSE(IsPillVisibleOn(critical_2));

  // After the warnings drain, the promoted default still has one queued
  // behind it and starts at "1 of 2".
  GetInfoBarManager()->RemoveInfoBar(critical_1);
  GetInfoBarManager()->RemoveInfoBar(critical_2);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Default 1 (Queued)", GetVisibleInfoBarMessages()[0]);
  infobars::InfoBar* promoted = GetInfoBarManager()->infobars()[0];
  EXPECT_TRUE(IsPillVisibleOn(promoted));
  EXPECT_EQ(u"1 of 2", PillTextOn(promoted));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountPillSuppressedOnNonClosableInfoBars) {
  infobars::InfoBar* default_1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 2 (Queued)");
  ASSERT_TRUE(IsPillVisibleOn(default_1));

  infobars::InfoBar* non_closable_1 = AddNonCloseableInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Non closable 1");
  infobars::InfoBar* non_closable_2 = AddNonCloseableInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Non closable 2");

  // Non-closeable bars bypass the queue and sit at the bottom: no indicator
  // anywhere, even though an infobar is queued.
  EXPECT_FALSE(IsPillVisibleOn(default_1));
  EXPECT_FALSE(IsPillVisibleOn(non_closable_1));
  EXPECT_FALSE(IsPillVisibleOn(non_closable_2));

  // After the non-closeable bars are removed, the visible default still has
  // one queued behind it and re-hosts "1 of 2".
  GetInfoBarManager()->RemoveInfoBar(non_closable_1);
  GetInfoBarManager()->RemoveInfoBar(non_closable_2);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Default 1", GetVisibleInfoBarMessages()[0]);
  ASSERT_TRUE(IsPillVisibleOn(default_1));
  EXPECT_EQ(u"1 of 2", PillTextOn(default_1));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountPillHidesWhenCriticalArrives) {
  infobars::InfoBar* default_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kLow, "Low (Queued)");
  ASSERT_TRUE(IsPillVisibleOn(default_infobar));

  // A critical infobar is admitted below the indicator's host. The bottom-most
  // bar is now a warning, so the indicator disappears entirely.
  infobars::InfoBar* critical_infobar =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
                 "Critical");
  EXPECT_EQ(2u, GetVisibleInfoBarMessages().size());
  EXPECT_FALSE(IsPillVisibleOn(default_infobar));

  // Resolving the warning makes the default bar bottom-most again; the
  // indicator returns because an infobar is still queued behind it.
  GetInfoBarManager()->RemoveInfoBar(critical_infobar);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_TRUE(IsPillVisibleOn(default_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(default_infobar));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       QueuedCountPillSurvivesEqualQueueTabSwitch) {
  // Tab 0: one visible default, one queued.
  infobars::InfoBar* tab0_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Tab0 Default");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Tab0 Queued");
  ASSERT_TRUE(IsPillVisibleOn(tab0_infobar));

  // Tab 1: the same shape. Equal pending counts across the switch must not
  // suppress the indicator on the newly attached tab.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);
  infobars::InfoBar* tab1_infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Tab1 Default");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Tab1 Queued");
  EXPECT_TRUE(IsPillVisibleOn(tab1_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(tab1_infobar));

  // Switch back: tab 0's bar re-attaches with the same count as tab 1 had.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(IsPillVisibleOn(tab0_infobar));
  EXPECT_EQ(u"1 of 2", PillTextOn(tab0_infobar));
}

IN_PROC_BROWSER_TEST_F(
    InfoBarContainerPriorityTest,
    ReplaceVisibleDefaultWithLowPromotesQueuedDefaultAndPreservesPillMetrics) {
  base::HistogramTester histogram_tester;

  infobars::InfoBar* default_1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* default_2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  ASSERT_TRUE(IsPillVisibleOn(default_1));
  ASSERT_EQ(u"1 of 2", PillTextOn(default_1));
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.Shown",
                                      infobars::InfoBarDelegate::TEST_INFOBAR,
                                      1);
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.CountAtShow", 1,
                                      1);
  histogram_tester.ExpectTotalCount("InfoBar.PendingIndicator.HostResolveTime",
                                    0);

  // Replacing the visible default with a low while a default is queued must
  // promote the queued default and move the indicator without a new Shown
  // sample.
  auto low_delegate = std::make_unique<PriorityInfoBarDelegate>(
      infobars::InfoBarDelegate::InfobarPriority::kLow, u"Low 1");
  infobars::InfoBar* low_1 = GetInfoBarManager()->ReplaceInfoBar(
      default_1, ConfirmInfoBar::Create(
                     ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
                     std::move(low_delegate)));

  EXPECT_EQ(std::vector<std::string>({"Default 2"}),
            GetVisibleInfoBarMessages());
  EXPECT_TRUE(IsPillVisibleOn(default_2));
  EXPECT_EQ(u"1 of 2", PillTextOn(default_2));
  EXPECT_FALSE(IsPillVisibleOn(low_1));
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.Shown",
                                      infobars::InfoBarDelegate::TEST_INFOBAR,
                                      1);
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.CountAtShow", 1,
                                      1);
  histogram_tester.ExpectTotalCount("InfoBar.PendingIndicator.HostResolveTime",
                                    0);

  // HostResolveTime is recorded once, when the pending queue drains; the
  // promoted final bar shows "2 of 2" without recording a pending sample.
  GetInfoBarManager()->RemoveInfoBar(default_2);
  EXPECT_EQ(std::vector<std::string>({"Low 1"}), GetVisibleInfoBarMessages());
  EXPECT_TRUE(IsPillVisibleOn(low_1));
  EXPECT_EQ(u"2 of 2", PillTextOn(low_1));
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.Shown",
                                      infobars::InfoBarDelegate::TEST_INFOBAR,
                                      1);
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.CountAtShow", 1,
                                      1);
  histogram_tester.ExpectTotalCount("InfoBar.PendingIndicator.HostResolveTime",
                                    1);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       ReplaceVisibleDefaultInPlacePreservesPillMetrics) {
  base::HistogramTester histogram_tester;

  infobars::InfoBar* default_1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* default_2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  ASSERT_TRUE(IsPillVisibleOn(default_1));
  ASSERT_EQ(u"1 of 2", PillTextOn(default_1));
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.Shown",
                                      infobars::InfoBarDelegate::TEST_INFOBAR,
                                      1);
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.CountAtShow", 1,
                                      1);

  auto replacement_delegate = std::make_unique<PriorityInfoBarDelegate>(
      infobars::InfoBarDelegate::InfobarPriority::kDefault,
      u"Default Replacement");
  infobars::InfoBar* replacement = GetInfoBarManager()->ReplaceInfoBar(
      default_1, ConfirmInfoBar::Create(
                     ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
                     std::move(replacement_delegate)));

  EXPECT_EQ(std::vector<std::string>({"Default Replacement"}),
            GetVisibleInfoBarMessages());
  EXPECT_TRUE(IsPillVisibleOn(replacement));
  EXPECT_EQ(u"1 of 2", PillTextOn(replacement));
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.Shown",
                                      infobars::InfoBarDelegate::TEST_INFOBAR,
                                      1);
  histogram_tester.ExpectUniqueSample("InfoBar.PendingIndicator.CountAtShow", 1,
                                      1);
  histogram_tester.ExpectTotalCount("InfoBar.PendingIndicator.HostResolveTime",
                                    0);

  GetInfoBarManager()->RemoveInfoBar(replacement);
  EXPECT_EQ(std::vector<std::string>({"Default 2"}),
            GetVisibleInfoBarMessages());
  EXPECT_TRUE(IsPillVisibleOn(default_2));
  EXPECT_EQ(u"2 of 2", PillTextOn(default_2));
  histogram_tester.ExpectTotalCount("InfoBar.PendingIndicator.HostResolveTime",
                                    1);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest, CriticalStacksUpToCap) {
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical 2");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical 3 (Queued)");

  // Only the first two critical infobars should be visible.
  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  EXPECT_EQ(2u, visible.size());
  EXPECT_EQ("Critical 1", visible[0]);
  EXPECT_EQ("Critical 2", visible[1]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest, DefaultIsSingleVisible) {
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 2 (Queued)");

  // Only the first default infobar should be visible.
  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  EXPECT_EQ(1u, visible.size());
  EXPECT_EQ("Default 1", visible[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       CriticalBlocksDefaultAndLow) {
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default (Queued)");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kLow, "Low (Queued)");

  // While a critical infobar is visible, no lower-priority ones are shown.
  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  EXPECT_EQ(1u, visible.size());
  EXPECT_EQ("Critical 1", visible[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       PromotionAfterCriticalRemoved) {
  infobars::InfoBar* critical_infobar =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
                 "Critical 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kLow, "Low (Queued)");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default (Queued)");

  // Initial state: Only critical is visible.
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Critical 1", GetVisibleInfoBarMessages()[0]);

  GetInfoBarManager()->RemoveInfoBar(critical_infobar);

  // After critical is removed, default should be promoted (higher priority
  // than low).
  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  EXPECT_EQ(1u, visible.size());
  EXPECT_EQ("Default (Queued)", visible[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest, FIFOWithinSamePriority) {
  infobars::InfoBar* default1 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  infobars::InfoBar* default2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 2");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 3");

  // Remove the first default infobar, the second one should appear.
  GetInfoBarManager()->RemoveInfoBar(default1);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Default 2", GetVisibleInfoBarMessages()[0]);

  // Remove the second, the third should appear.
  GetInfoBarManager()->RemoveInfoBar(default2);
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Default 3", GetVisibleInfoBarMessages()[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       DefaultQueuedIfLowIsVisible) {
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kLow, "Low 1");
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Low 1", GetVisibleInfoBarMessages()[0]);

  // Adding a default infobar will queue it because a low-priority one is
  // already occupying the single non-critical slot.
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default (Queued)");
  EXPECT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Low 1", GetVisibleInfoBarMessages()[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       TabSwitchingPreservesState) {
  // Setup Tab 1 with a visible critical and a queued default infobar.
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default (Queued)");
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  ASSERT_EQ("Critical", GetVisibleInfoBarMessages()[0]);

  // Open and switch to a new tab.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);

  // The new tab should have an existing, but empty, infobar container.
  ASSERT_TRUE(GetInfoBarContainer()->IsEmpty());

  // Switch back to the first tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // The state should be preserved.
  EXPECT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Critical", GetVisibleInfoBarMessages()[0]);
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       PromotionRestoresFocusWhenFocusWasInInfobars) {
  // Ensure the browser window is active to avoid focus races.
  views::Widget* widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  widget->Activate();
  views::test::WaitForWidgetActive(widget, true);

  infobars::InfoBar* first = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 2 (Queued)");

  views::FocusManager* focus_manager = GetInfoBarContainer()->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  InfoBarContainerView* container = GetInfoBarContainer();

  auto* close_button = static_cast<InfoBarView*>(first)->GetViewByElementId(
      InfoBarView::kDismissButtonElementId);
  ASSERT_TRUE(close_button);

  close_button->RequestFocus();

  focus_manager = close_button->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  EXPECT_EQ(close_button, GetFocusedOrStoredView(focus_manager));
  ASSERT_TRUE(container->Contains(GetFocusedOrStoredView(focus_manager)));

  GetInfoBarManager()->RemoveInfoBar(first);

  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  ASSERT_EQ(1u, visible.size());
  EXPECT_EQ("Default 2 (Queued)", visible[0]);

  EXPECT_TRUE(container->Contains(GetFocusedOrStoredView(focus_manager)));
}

IN_PROC_BROWSER_TEST_F(InfoBarContainerPriorityTest,
                       PromotionDoesNotStealFocusWhenFocusWasOutsideInfobars) {
  infobars::InfoBar* first = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Default 1");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default 2 (Queued)");

  InfoBarContainerView* container = GetInfoBarContainer();
  ASSERT_TRUE(container);

  // Put focus in web contents (outside infobars).
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(contents);
  contents->Focus();

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  views::FocusManager* focus_manager =
      browser_view->GetWidget()->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  EXPECT_FALSE(container->Contains(GetFocusedOrStoredView(focus_manager)));

  // Remove visible infobar -> queued one promoted.
  GetInfoBarManager()->RemoveInfoBar(first);

  std::vector<std::string> visible = GetVisibleInfoBarMessages();
  ASSERT_EQ(1u, visible.size());
  EXPECT_EQ("Default 2 (Queued)", visible[0]);

  EXPECT_FALSE(container->Contains(GetFocusedOrStoredView(focus_manager)));
}

//
// Tests for split tab behavior, parameterized by whether prioritization is
// enabled.
//
class InfoBarContainerSplitTabTest : public InfoBarContainerViewBrowserTest {
 protected:
  InfoBarContainerSplitTabTest() = default;

  // Splits the tab at `index_to_split` with the currently active tab.
  void SplitTabWithActive(int index_to_split) {
    browser()->GetTabStripModel()->AddToNewSplit(
        {index_to_split},
        split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                       0.5f),
        split_tabs::SplitTabCreatedSource::kToolbarButton);
  }

  // Switches focus between the two panes of the active split tab.
  void SwitchSplitTabFocus() {
    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    ASSERT_TRUE(tab_strip_model->GetActiveTab()->IsSplit());

    // In this test setup with exactly two tabs (0 and 1) involved in a split,
    // switching focus simply means activating the other index.
    const int active_index = tab_strip_model->active_index();
    const int next_index = (active_index == 0) ? 1 : 0;

    tab_strip_model->ActivateTabAt(
        next_index, TabStripUserGestureDetails(
                        TabStripUserGestureDetails::GestureType::kOther));
  }
};

IN_PROC_BROWSER_TEST_F(InfoBarContainerSplitTabTest,
                       InfobarsAreIndependentInSplitTabs) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();

  // 1. Set up two tabs. The browser starts with one tab, so navigate it and
  // add one more.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL("chrome://version"), ui::PAGE_TRANSITION_TYPED));
  tab_strip_model->ActivateTabAt(1);
  ASSERT_EQ(2, tab_strip_model->count());

  // 2. Add infobars to the active tab (index 1).
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kCriticalSecurity,
             "Critical on Tab 2");
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default on Tab 2");

  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Critical on Tab 2", GetVisibleInfoBarMessages()[0]);

  // 3. Split tab 0 with the active tab (tab 1).
  SplitTabWithActive(0);
  // The tabs are now split but remain as distinct indices in the model.
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_TRUE(tab_strip_model->GetActiveTab()->IsSplit());

  // 4. Verify the infobars are still visible in the active pane (Tab 1).
  EXPECT_EQ(GURL("chrome://version"),
            tab_strip_model->GetActiveWebContents()->GetURL());
  EXPECT_EQ(1u, GetVisibleInfoBarMessages().size());

  // 5. Switch focus to the other pane (which was tab 0).
  SwitchSplitTabFocus();
  EXPECT_EQ(GURL("about:blank"),
            tab_strip_model->GetActiveWebContents()->GetURL());

  // 6. Verify this pane has no infobars.
  EXPECT_TRUE(GetInfoBarContainer()->IsEmpty());
  EXPECT_TRUE(GetVisibleInfoBarMessages().empty());

  // 7. Add an infobar to this second pane.
  AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault,
             "Default on Tab 1");
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Default on Tab 1", GetVisibleInfoBarMessages()[0]);

  // 8. Switch focus back to the first pane and verify its state is unchanged.
  SwitchSplitTabFocus();
  EXPECT_EQ(GURL("chrome://version"),
            tab_strip_model->GetActiveWebContents()->GetURL());
  ASSERT_EQ(1u, GetVisibleInfoBarMessages().size());
  EXPECT_EQ("Critical on Tab 2", GetVisibleInfoBarMessages()[0]);
}

namespace {

class VisibilityChangeRecorder : public views::ViewObserver {
 public:
  explicit VisibilityChangeRecorder(views::View* view) {
    observation_.Observe(view);
  }

  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override {
    visibility_changes_.push_back(visible);
  }

  const std::vector<bool>& visibility_changes() const {
    return visibility_changes_;
  }

 private:
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
  std::vector<bool> visibility_changes_;
};

}  // namespace

// Regression test: adding an animated infobar to an empty container must not
// transiently make the container visible at height 0 before BrowserViewLayout
// hides it again, which aborts InteractionSequence::WaitForShow() with
// kElementHiddenDuringStep.
IN_PROC_BROWSER_TEST_F(InfoBarContainerViewBrowserTest,
                       AnimatedAddDoesNotFlashVisibleBeforeLayout) {
  animation_mode_reset_.reset();
  animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ASSERT_TRUE(gfx::Animation::ShouldRenderRichAnimation());

  InfoBarContainerView* container = GetInfoBarContainer();
  ASSERT_FALSE(container->GetVisible());
  ASSERT_TRUE(container->IsEmpty());

  VisibilityChangeRecorder recorder(container);

  infobars::InfoBar* infobar = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Animated");
  ASSERT_TRUE(infobar);

  // Immediately after AddInfoBar(), the slide-in animation starts at height 0,
  // so the container must remain hidden and must not have flashed visible.
  EXPECT_TRUE(container->IsEmpty());
  EXPECT_FALSE(container->GetVisible());
  EXPECT_TRUE(recorder.visibility_changes().empty());

  // Once the animation progresses to non-zero height, the container should
  // transition to visible once and stay visible.
  ASSERT_TRUE(base::test::RunUntil([&]() { return container->GetVisible(); }));
  EXPECT_EQ(recorder.visibility_changes(), std::vector<bool>{true});
}

// Regression test: adding an animated infobar while a previously dismissed
// infobar has reached height 0 but not yet finished its close animation must
// not transiently make the container visible (via a separator between two 0px
// infobars) and then hide it again when the closing infobar's AnimationEnded()
// deletes it.
IN_PROC_BROWSER_TEST_F(
    InfoBarContainerViewBrowserTest,
    AnimatedAddWhilePreviousClosingAtZeroHeightDoesNotFlash) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  animation_mode_reset_.reset();
  animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ASSERT_TRUE(gfx::Animation::ShouldRenderRichAnimation());

  InfoBarContainerView* container = GetInfoBarContainer();
  infobars::InfoBarManager* manager = GetInfoBarManager();
  ASSERT_TRUE(manager);

  // Add the first infobar and fast-forward its slide-in animation to settled
  // full height.
  infobars::InfoBar* infobar_1 =
      AddInfoBar(infobars::InfoBarDelegate::InfobarPriority::kDefault, "First");
  ASSERT_TRUE(infobar_1);
  infobar_1->animation_for_testing()->End();
  ASSERT_GT(infobar_1->computed_height(), 0);
  ASSERT_TRUE(container->GetVisible());

  // Dismiss the first infobar and step just shy of completion so its height
  // rounds to 0 (hiding the container) while it is still animating and remains
  // a child of `container`.
  base::WeakPtr<infobars::InfoBar> infobar_1_weak = infobar_1->AsWeakPtr();
  manager->RemoveInfoBar(infobar_1);
  gfx::SlideAnimation* anim_1 = infobar_1->animation_for_testing();
  ASSERT_TRUE(anim_1->is_animating());
  {
    gfx::AnimationTestApi anim_api_1(anim_1);
    const base::TimeTicks start = base::TimeTicks::Now();
    anim_api_1.SetStartTime(start);
    anim_api_1.Step(start + anim_1->GetSlideDuration() -
                    base::Microseconds(100));
  }
  ASSERT_TRUE(anim_1->is_animating());
  ASSERT_EQ(0, infobar_1->computed_height());
  ASSERT_FALSE(container->GetVisible());
  EXPECT_FALSE(static_cast<InfoBarView*>(infobar_1)->GetVisible());

  VisibilityChangeRecorder recorder(container);

  // Adding a second animated infobar while `infobar_1` is still closing at
  // height 0 must keep the container hidden until `infobar_2` reaches non-zero
  // height.
  infobars::InfoBar* infobar_2 = AddInfoBar(
      infobars::InfoBarDelegate::InfobarPriority::kDefault, "Second");
  ASSERT_TRUE(infobar_2);
  EXPECT_TRUE(container->IsEmpty());
  EXPECT_FALSE(container->GetVisible());
  EXPECT_TRUE(recorder.visibility_changes().empty());

  // Finishing `infobar_1`'s hide animation deletes `infobar_1` and must not
  // cause a visible->hidden flash.
  anim_1->End();
  EXPECT_FALSE(infobar_1_weak);
  EXPECT_FALSE(container->GetVisible());
  EXPECT_TRUE(recorder.visibility_changes().empty());

  // Once `infobar_2` animates to non-zero height, the container becomes visible
  // once and stays visible.
  ASSERT_TRUE(base::test::RunUntil([&]() { return container->GetVisible(); }));
  EXPECT_EQ(recorder.visibility_changes(), std::vector<bool>{true});
}
