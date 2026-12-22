// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_ONE_TIME_TOKENS_GMAIL_OTP_OPT_IN_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_AUTOFILL_ONE_TIME_TOKENS_GMAIL_OTP_OPT_IN_BUBBLE_CONTROLLER_H_

#include <string>

#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/autofill/autofill_bubble_controller_base.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace autofill {

class AutofillBubbleBase;
enum class GmailOtpOptInResult;

// Controller for the bubble asking the user to opt in to fetching one-time
// verification codes from Gmail.
//
// Owned by `tabs::TabFeatures` (one instance per tab) and retrieved via
// `GmailOtpOptInBubbleController::From(tab_interface)`.
class GmailOtpOptInBubbleController : public AutofillBubbleControllerBase {
 public:
  DECLARE_USER_DATA(GmailOtpOptInBubbleController);

  using ResultCallback = base::OnceCallback<void(GmailOtpOptInResult)>;
  using BubbleViewFactory = base::RepeatingCallback<AutofillBubbleBase*(
      content::WebContents* web_contents,
      GmailOtpOptInBubbleController* controller)>;

  explicit GmailOtpOptInBubbleController(tabs::TabInterface* tab);
  GmailOtpOptInBubbleController(const GmailOtpOptInBubbleController&) = delete;
  GmailOtpOptInBubbleController& operator=(
      const GmailOtpOptInBubbleController&) = delete;
  ~GmailOtpOptInBubbleController() override;

  static GmailOtpOptInBubbleController* From(tabs::TabInterface& tab);

  // Configures the bubble with `account_email` and `callback`, and requests
  // `BubbleManager` to show or queue it with `force_show = false`. Returns a
  // closure that cancels this request (hiding the bubble if showing or
  // removing it from `BubbleManager`'s pending queue, and running `callback`
  // with `GmailOtpOptInResult::kDiscarded`), or a null closure if the request
  // was immediately discarded. Running the returned closure after the request
  // has already completed is a no-op.
  base::OnceClosure SetUpAndShowBubble(const std::u16string& account_email,
                                       ResultCallback callback);

  // Called by the bubble view when its widget is closing.
  void OnBubbleClosed(GmailOtpOptInResult result);

  // Called by the bubble view each time the user clicks the "Learn more" link.
  // Only records metrics; the view itself opens settings in a new tab.
  void OnLearnMoreLinkClicked();

  const std::u16string& account_email() const { return account_email_; }
  tabs::TabInterface& tab() { return CHECK_DEREF(GetTabInterface()); }
  using AutofillBubbleControllerBase::bubble_view;

  // Overrides the factory used to create and show the bubble view in tests so
  // the controller can be unit-tested without instantiating `views` widgets.
  void SetBubbleViewFactoryForTesting(BubbleViewFactory factory);
  void SetAccountEmailForTesting(const std::u16string& account_email);

  base::WeakPtr<GmailOtpOptInBubbleController> GetWeakPtr();

  // AutofillBubbleControllerBase:
  void OnBubbleDiscarded() override;
  BubbleType GetBubbleType() const override;
  bool ShouldReshowOnTabVisible() const override;
  base::WeakPtr<BubbleControllerBase> GetBubbleControllerBaseWeakPtr() override;

 private:
  // AutofillBubbleControllerBase:
  AutofillBubbleBase* DoShowBubble() override;

  // Cancels the in-flight bubble request, hiding the bubble if showing or
  // removing it from `BubbleManager`'s pending queue, and running `callback_`
  // with `GmailOtpOptInResult::kDiscarded`.
  void CancelBubbleRequest();

  ui::ScopedUnownedUserData<GmailOtpOptInBubbleController>
      scoped_unowned_user_data_;

  std::u16string account_email_;
  ResultCallback callback_;
  BubbleViewFactory bubble_view_factory_;

  // Invalidated whenever the in-flight bubble request finishes so stale
  // cancellation closures returned by `SetUpAndShowBubble()` become no-ops.
  base::WeakPtrFactory<GmailOtpOptInBubbleController> cancel_weak_ptr_factory_{
      this};
  base::WeakPtrFactory<GmailOtpOptInBubbleController> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_ONE_TIME_TOKENS_GMAIL_OTP_OPT_IN_BUBBLE_CONTROLLER_H_
