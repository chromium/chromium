// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/autofill/payments/offer_notification_bubble_views.h"

#include <string>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/payments/payments_ui_constants.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/autofill/payments/offer_notification_bubble_views_test_base.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_interactive_test_mixin.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager_test_api.h"
#include "components/autofill/core/browser/test_utils/test_autofill_clock.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/interaction/polling_view_observer.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace autofill {

namespace {

using CloseButtonFocusObserver =
    views::test::PollingViewObserver<bool, OfferNotificationBubbleViews>;
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(CloseButtonFocusObserver,
                                    kCloseButtonFocusObserver);

}  // namespace

class OfferNotificationBubbleViewsInteractiveUiTest
    : public PageActionInteractiveTestMixin<
          InteractiveBrowserTestMixin<OfferNotificationBubbleViewsTestBase>> {
 public:
  OfferNotificationBubbleViewsInteractiveUiTest() = default;
  ~OfferNotificationBubbleViewsInteractiveUiTest() override = default;
  OfferNotificationBubbleViewsInteractiveUiTest(
      const OfferNotificationBubbleViewsInteractiveUiTest&) = delete;
  OfferNotificationBubbleViewsInteractiveUiTest& operator=(
      const OfferNotificationBubbleViewsInteractiveUiTest&) = delete;

 protected:
  auto CheckIconVisible(bool visible) {
    return CheckResult([this]() { return IsIconVisible(); }, visible,
                       "CheckIconVisible()");
  }

  // Sets up an offer for two merchant sites, navigates to the first one and
  // waits for the bubble and the icon to show.
  auto ShowBubbleForOffer() {
    return Steps(Do([this]() {
                   NavigateTo(chrome::ChromeUINewTabPageURLAsGURL());
                   SetUpWalletDirectOfferDataWithDomains(
                       {GetUrl("www.merchantsite1.test", "/"),
                        GetUrl("www.merchantsite2.test", "/")});
                   NavigateTo(GetUrl("www.merchantsite1.test", "/first"));
                 }),
                 WaitForShow(kOfferNotificationBubbleElementId),
                 CheckIconVisible(true));
  }

  // Checks the bubble's body text. As in the bubble, the `BEGIN_LINK` and
  // `END_LINK` placeholders around the link text are replaced with empty
  // strings.
  auto CheckLabelText(int message_id) {
    std::vector<size_t> offsets;
    return CheckViewProperty(
        kOfferNotificationBubbleLabelElementId, &views::StyledLabel::GetText,
        l10n_util::GetStringFUTF16(message_id, std::u16string(),
                                   std::u16string(), &offsets));
  }

  // Clicks the link at the end of the bubble's body text.
  auto ClickLabelLink() {
    return WithView(kOfferNotificationBubbleLabelElementId,
                    [](views::StyledLabel* label) {
                      label->ClickFirstLinkForTesting();
                    })
        .SetMustRemainVisible(false);
  }

  auto CheckActiveTabUrl(GURL url) {
    return CheckResult(
        [this]() { return GetActiveWebContents()->GetVisibleURL(); },
        std::move(url), "CheckActiveTabUrl()");
  }

  void ClearNotificationActiveDomainsForTesting() {
    GetOfferManager()->ClearShownNotificationIdsForTesting();
  }

  TestAutofillClockDeprecated test_clock_;
};

// Verifies the bubble's terms and conditions link, which is replaced by a
// "Manage offers" link when the Offers and loyalty cards settings leaf is
// enabled.
class
    OfferNotificationBubbleViewsWithoutOffersAndLoyaltyCardsSettingsInteractiveUiTest
    : public OfferNotificationBubbleViewsInteractiveUiTest {
 public:
  OfferNotificationBubbleViewsWithoutOffersAndLoyaltyCardsSettingsInteractiveUiTest() {
    offers_and_loyalty_cards_settings_feature_list_.InitAndDisableFeature(
        features::kAutofillEnableOffersAndLoyaltyCardsSettings);
  }

 private:
  base::test::ScopedFeatureList offers_and_loyalty_cards_settings_feature_list_;
};

// TODO(crbug.com/40285326): This fails with the field trial testing config.
class OfferNotificationBubbleViewsInteractiveUiTestNoTestingConfig
    : public OfferNotificationBubbleViewsInteractiveUiTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    OfferNotificationBubbleViewsInteractiveUiTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitch("disable-field-trial-config");
  }
};

// TODO(crbug.com/40817360): Flaky failures.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_Navigation DISABLED_Navigation
#else
#define MAYBE_Navigation Navigation
#endif
IN_PROC_BROWSER_TEST_F(
    OfferNotificationBubbleViewsInteractiveUiTestNoTestingConfig,
    MAYBE_Navigation) {
  const struct {
    GURL url_navigated_to;
    bool bubble_should_be_visible;
  } test_cases[] = {
      // Different page on same domain keeps bubble.
      {GetUrl("www.merchantsite1.test", "/second/"), true},
      // Different domain not in offer's list dismisses bubble.
      {GetUrl("www.about.test", "/"), false},
      // Other subdomain of a domain in the offer's list keeps bubble.
      {GetUrl("support.merchantsite1.test", "/first/"), true},
      // Different domain in the offer's list keeps bubble.
      {GetUrl("www.merchantsite2.test", "/first/"), true},
  };

  // Set the initial origin that the bubble will be displayed on.
  SetUpWalletDirectOfferDataWithDomains(
      {GetUrl("www.merchantsite1.test", "/"),
       GetUrl("www.merchantsite2.test", "/")});

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(base::StrCat(
        {test_case.url_navigated_to.spec(), ", bubble should be=",
         test_case.bubble_should_be_visible ? "visible" : "invisible"}));
    RunTestSequence(
        Do([this]() {
          ClearNotificationActiveDomainsForTesting();
          NavigateTo(chrome::ChromeUINewTabPageURLAsGURL());
          NavigateTo(GetUrl("www.merchantsite1.test", "/first"));
        }),
        WaitForShow(kOfferNotificationBubbleElementId), CheckIconVisible(true),
        // Navigate to a different url, and verify bubble/icon visibility.
        Do([&]() { NavigateTo(test_case.url_navigated_to); }),
        test_case.bubble_should_be_visible
            ? Steps(EnsurePresent(kOfferNotificationBubbleElementId))
            : Steps(WaitForHide(kOfferNotificationBubbleElementId)),
        CheckIconVisible(test_case.bubble_should_be_visible));
  }
}

// Offers are pushed to the client through sync, and so they routinely arrive
// after the user has already navigated to the offer's merchant. The
// notification must show when that happens, not just on navigation.
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsInteractiveUiTest,
                       OfferArrivesAfterNavigation) {
  RunTestSequence(
      Do([this]() { NavigateTo(GetUrl("www.merchantsite1.test", "/first")); }),
      CheckIconVisible(false),
      EnsureNotPresent(kOfferNotificationBubbleElementId), Do([this]() {
        SetUpWalletDirectOfferDataWithDomains(
            {GetUrl("www.merchantsite1.test", "/")});
      }),
      WaitForShow(kOfferNotificationBubbleElementId), CheckIconVisible(true));
}

// Verifies the behavior of the offer notification bubble on different tabs.
// The steps are:
// 1. Creates the offer with two applicable merchant sites
// 2. Creates the setup that foreground tab is a blank website, the first
// background tab is merchant site 1, the second background tab is merchant
// site 2.
// 3. Checks that on the current blank site the offer notification bubble will
// not be shown.
// 4. Switches to the tab of merchant site 1. Makes sure the bubble and the icon
// are both visible.
// 5. Switches to the blank site. Makes sure the bubble and icon will be gone.
// 6. Switches to merchant site 2. Makes sure the icon is visible but the bubble
// is not, since we have shown the offer bubble in the tab of merchant site 1.
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsInteractiveUiTest,
                       CrossTabTracking) {
  auto activate_tab = [this](int index) {
    return Do([this, index]() {
      browser()->GetTabStripModel()->ActivateTabAt(index);
    });
  };

  RunTestSequence(
      Do([this]() {
        SetUpWalletDirectOfferDataWithDomains(
            {GetUrl("www.merchantsite1.test", "/"),
             GetUrl("www.merchantsite2.test", "/")});

        // Makes sure the foreground tab is a blank site.
        NavigateTo(GURL("about:blank"));

        // Creates a merchant website in each of two background tabs.
        for (const char* host :
             {"www.merchantsite1.test", "www.merchantsite2.test"}) {
          ui_test_utils::NavigateToURLWithDisposition(
              browser(), GetUrl(host, "/"),
              ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
              ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
        }
      }),
      // On current page notification should not be active.
      CheckIconVisible(false),
      EnsureNotPresent(kOfferNotificationBubbleElementId),
      // Change to the first background tab. The icon and the bubble should be
      // visible.
      activate_tab(1), WaitForShow(kOfferNotificationBubbleElementId),
      CheckIconVisible(true),
      // Change back to the original tab. The icon and the bubble should not be
      // visible.
      activate_tab(0), WaitForHide(kOfferNotificationBubbleElementId),
      CheckIconVisible(false),
      // Change to the second background tab. The icon should be visible but
      // the bubble should not.
      activate_tab(2), CheckIconVisible(true),
      EnsureNotPresent(kOfferNotificationBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(
    OfferNotificationBubbleViewsWithoutOffersAndLoyaltyCardsSettingsInteractiveUiTest,
    ShowWalletDirectOfferBubble) {
  RunTestSequence(
      ShowBubbleForOffer(),
      CheckView(
          kOfferNotificationBubbleElementId,
          [](views::View* bubble) {
            return bubble->GetWidget()->widget_delegate()->GetWindowTitle();
          },
          base::ASCIIToUTF16(GetDefaultTestOfferShortTitle())),
      CheckLabelText(IDS_AUTOFILL_WALLET_DIRECT_OFFER_REMINDER_BODY_TEXT),
      // The accessible title includes the Google Wallet logo.
      CheckView(
          kOfferNotificationBubbleElementId,
          [](views::View* bubble) {
            return bubble->GetWidget()
                ->widget_delegate()
                ->GetAccessibleWindowTitle();
          },
          l10n_util::GetStringFUTF16(
              IDS_CONCAT_TWO_STRINGS_WITH_COMMA,
              base::ASCIIToUTF16(GetDefaultTestOfferShortTitle()),
              l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_GOOGLE_WALLET_LOGO_ACCESSIBLE_NAME))),
      // Click on the terms and conditions link.
      ClickLabelLink(),
      CheckActiveTabUrl(GURL(GetDefaultTestDetailsUrlString())));
}

// The accessibility shortcut to focus an inactive bubble focuses the bubble's
// close button.
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsInteractiveUiTest,
                       FocusInactivePopupForAccessibility_FocusesBubble) {
  RunTestSequence(
      ShowBubbleForOffer(),
      CheckView(
          kOfferNotificationBubbleElementId,
          [](OfferNotificationBubbleViews* bubble) {
            return bubble->GetBubbleFrameView()->close_button()->HasFocus();
          },
          false),
      PollView(
          kCloseButtonFocusObserver, kOfferNotificationBubbleElementId,
          [](const OfferNotificationBubbleViews* bubble) {
            return bubble->GetBubbleFrameView()->close_button()->HasFocus();
          }),
      Do([this]() { chrome::FocusInactivePopupForAccessibility(browser()); }),
      WaitForState(kCloseButtonFocusObserver, true));
}

IN_PROC_BROWSER_TEST_F(
    OfferNotificationBubbleViewsWithoutOffersAndLoyaltyCardsSettingsInteractiveUiTest,
    ReshowOfferNotificationBubble_OfferDeletedBetweenShows) {
  RunTestSequence(
      ShowBubbleForOffer(),
      // Simulate the user closing the bubble.
      WithView(kOfferNotificationBubbleElementId,
               [](views::View* bubble) {
                 bubble->GetWidget()->CloseWithReason(
                     views::Widget::ClosedReason::kCloseButtonClicked);
               })
          .SetMustRemainVisible(false),
      WaitForHide(kOfferNotificationBubbleElementId), CheckIconVisible(true),
      // Simulate the user clearing server data.
      Do([this]() {
        personal_data()->payments_data_manager().ClearAllServerDataForTesting();
      }),
      // Simulate the user re-showing the bubble by clicking on the icon.
      InvokePageAction(kActionOffersAndRewardsForPage),
      WaitForShow(kOfferNotificationBubbleElementId), CheckIconVisible(true),
      CheckLabelText(IDS_AUTOFILL_WALLET_DIRECT_OFFER_REMINDER_BODY_TEXT),
      // Click on the terms and conditions link.
      ClickLabelLink(),
      CheckActiveTabUrl(GURL(GetDefaultTestDetailsUrlString())));
}

// Payments data changes, e.g. to cards or to offers for other sites, must not
// collapse a showing bubble to its icon.
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsInteractiveUiTest,
                       PaymentsDataChanged_KeepsBubbleShowing) {
  RunTestSequence(
      ShowBubbleForOffer(), Do([this]() {
        test_clock_.Advance(kAutofillBubbleSurviveNavigationTime +
                            base::Seconds(1));
        test_api(personal_data()->payments_data_manager()).NotifyObservers();
      }),
      EnsurePresent(kOfferNotificationBubbleElementId), CheckIconVisible(true));
}

IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsInteractiveUiTest,
                       IconViewAccessibleName) {
  const std::u16string expected_name =
      l10n_util::GetStringUTF16(IDS_AUTOFILL_OFFERS_REMINDER_ICON_TOOLTIP_TEXT);
  RunTestSequence(
      ShowBubbleForOffer(),
      CheckResult(
          [this]() {
            return GetOfferNotificationPageActionView()->GetAccessibleName();
          },
          expected_name, "CheckIconAccessibleName()"),
      CheckResult(
          [this]() {
            return GetOfferNotificationPageActionView()->GetTooltipText();
          },
          expected_name, "CheckIconTooltip()"));
}

class
    OfferNotificationBubbleViewsWithOffersAndLoyaltyCardsSettingsInteractiveUiTest
    : public OfferNotificationBubbleViewsInteractiveUiTest {
 public:
  OfferNotificationBubbleViewsWithOffersAndLoyaltyCardsSettingsInteractiveUiTest() {
    offers_and_loyalty_cards_settings_feature_list_.InitAndEnableFeature(
        features::kAutofillEnableOffersAndLoyaltyCardsSettings);
  }

 private:
  base::test::ScopedFeatureList offers_and_loyalty_cards_settings_feature_list_;
};

// With the Offers and loyalty cards settings leaf enabled, the bubble shows a
// "Manage offers" link which opens that leaf.
IN_PROC_BROWSER_TEST_F(
    OfferNotificationBubbleViewsWithOffersAndLoyaltyCardsSettingsInteractiveUiTest,
    ShowWalletDirectOfferBubble_ManageOffersLink) {
  RunTestSequence(
      ShowBubbleForOffer(),
      CheckLabelText(
          IDS_AUTOFILL_WALLET_DIRECT_OFFER_REMINDER_BODY_TEXT_WITH_MANAGE_OFFERS_LINK),
      // Click on the "Manage offers" link.
      ClickLabelLink(),
      CheckActiveTabUrl(
          chrome::GetSettingsUrl(chrome::kOffersAndLoyaltyCardsSubPage)));
}

}  // namespace autofill
