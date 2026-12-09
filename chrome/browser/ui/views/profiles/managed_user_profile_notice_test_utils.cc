// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/managed_user_profile_notice_test_utils.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_handler.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace managed_user_profile_notice_test {

namespace {
// Waits for `button` in the shadow root of `app` to be visible and clicks it.
testing::AssertionResult WaitForAndClickButton(
    content::WebContents* web_contents,
    std::string_view app,
    std::string_view button) {
  if (!content::WaitForLoadStop(web_contents)) {
    return testing::AssertionFailure() << "WebContents failed to load";
  }
  std::string script = content::JsReplace(R"(
    new Promise((resolve) => {
      const interval = setInterval(() => {
        const button =
            document.querySelector($1)?.shadowRoot?.querySelector($2);
        if (button && !button.hidden) {
          clearInterval(interval);
          button.click();
          resolve(true);
        }
      }, 50);
    });
  )",
                                          app, button);

  testing::AssertionResult result = content::ExecJs(web_contents, script);
  if (!result) {
    return testing::AssertionFailure()
           << "WaitForAndClickButton failed for " << app << " -> " << button
           << ": " << result.message();
  }
  return result;
}

}  // namespace

const ManagedUserProfileNoticeSelectors& GetSelectors(bool use_refreshed_ui) {
  static constexpr ManagedUserProfileNoticeSelectors kLegacySelectors = {
      .app = "managed-user-profile-notice-app",
      .disclaimer = "signals-disclaimer",
      .proceed_button = "#proceed-button",
      .cancel_button = "#cancel-button",
  };

  static constexpr ManagedUserProfileNoticeSelectors kRefreshedSelectors = {
      .app = "managed-user-profile-notice-app-refresh",
      .disclaimer = "signals-disclaimer-refresh",
      .proceed_button = "#proceedButton",
      .cancel_button = "#cancelButton",
  };

  return use_refreshed_ui ? kRefreshedSelectors : kLegacySelectors;
}

std::unique_ptr<signin::EnterpriseProfileCreationDialogParams>
CreateOidcDialogParams(signin::SigninChoiceWithConfirmAndRetryCallback
                           process_user_choice_callback,
                       base::OnceClosure done_callback,
                       base::RepeatingClosure retry_callback) {
  return std::make_unique<signin::EnterpriseProfileCreationDialogParams>(
      AccountInfo(),
      /*is_oidc_account=*/true,
      /*user_already_signed_in=*/false,
      /*profile_creation_required_by_policy=*/true,
      /*show_link_data_option=*/false, std::move(process_user_choice_callback),
      std::move(done_callback), std::move(retry_callback));
}

std::string GetStateScreenSelector(
    bool use_refreshed_ui,
    ManagedUserProfileNoticeHandler::State state) {
  using State = ManagedUserProfileNoticeHandler::State;
  std::string legacy_selector;
  switch (state) {
    case State::kProcessing:
      legacy_selector = "#processing";
      break;
    case State::kSuccess:
      legacy_selector = "#success";
      break;
    case State::kTimeout:
      legacy_selector = "#timeout";
      break;
    case State::kError:
      legacy_selector = "#error";
      break;
    case State::kDisclosure:
    case State::kValueProposition:
    case State::kUserDataHandling:
    case State::kSignalsDisclaimer:
      NOTREACHED();
  }
  if (use_refreshed_ui) {
    // The refreshed app uses a single element for all states and reflects the
    // current state as an attribute.
    return base::StrCat(
        {"#state[state=\"", base::NumberToString(state), "\"]"});
  }
  return legacy_selector;
}

testing::AssertionResult WaitForAndClickProceedButton(
    content::WebContents* web_contents,
    const ManagedUserProfileNoticeSelectors& selectors) {
  return WaitForAndClickButton(web_contents, selectors.app,
                               selectors.proceed_button);
}

testing::AssertionResult WaitForAndClickCancelButton(
    content::WebContents* web_contents,
    const ManagedUserProfileNoticeSelectors& selectors) {
  return WaitForAndClickButton(web_contents, selectors.app,
                               selectors.cancel_button);
}

testing::AssertionResult WaitForAndClickLearnMoreLink(
    content::WebContents* web_contents,
    const ManagedUserProfileNoticeSelectors& selectors) {
  if (!content::WaitForLoadStop(web_contents)) {
    return testing::AssertionFailure() << "WebContents failed to load";
  }
  std::string script = content::JsReplace(R"(
    new Promise((resolve) => {
      const interval = setInterval(() => {
        const link = document.querySelector($1)
                         ?.shadowRoot?.querySelector($2)
                         ?.shadowRoot?.querySelector('#learnMoreLink');
        if (link && !link.hidden) {
          clearInterval(interval);
          link.click();
          resolve(true);
        }
      }, 50);
    });
  )",
                                          selectors.app, selectors.disclaimer);

  testing::AssertionResult result = content::ExecJs(web_contents, script);
  if (!result) {
    return testing::AssertionFailure()
           << "WaitForAndClickLearnMoreLink failed: " << result.message();
  }
  return result;
}

testing::AssertionResult WaitForScreenRendered(
    content::WebContents* web_contents,
    std::string_view app,
    std::string_view screen_selector) {
  if (!content::WaitForLoadStop(web_contents)) {
    return testing::AssertionFailure() << "WebContents failed to load";
  }

  std::string script = content::JsReplace(R"(
    new Promise((resolve) => {
      const interval = setInterval(() => {
        const app = document.querySelector($1);
        if (app && app.shadowRoot) {
          const screen = app.shadowRoot.querySelector($2);
          if (screen && screen.shadowRoot) {
            clearInterval(interval);
            Promise.all([
              app.updateComplete,
              screen.updateComplete
            ]).then(() => resolve(true));
          }
        }
      }, 50);
    });
  )",
                                          app, screen_selector);
  testing::AssertionResult result = content::ExecJs(web_contents, script);
  if (!result) {
    return testing::AssertionFailure()
           << "WaitForScreenRendered failed for " << app << " -> "
           << screen_selector << ": " << result.message();
  }
  return result;
}

testing::AssertionResult WaitForWebContentsLoaded(
    content::WebContents* web_contents,
    std::string_view app,
    std::string_view screen_selector) {
  if (!content::WaitForLoadStop(web_contents)) {
    return testing::AssertionFailure() << "WebContents failed to load";
  }
  content::WaitForCopyableViewInWebContents(web_contents);
  return WaitForScreenRendered(web_contents, app, screen_selector);
}

}  // namespace managed_user_profile_notice_test
