// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_TEST_AUTOFILL_POPUP_CONTROLLER_AUTOFILL_CLIENT_H_
#define CHROME_BROWSER_UI_AUTOFILL_TEST_AUTOFILL_POPUP_CONTROLLER_AUTOFILL_CLIENT_H_

#include <concepts>

#include "chrome/browser/ui/autofill/autofill_popup_controller_impl.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl_test_api.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller_test_base.h"
#include "chrome/browser/ui/autofill/mock_autofill_popup_view.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace autofill {

// A modified `TestContentAutofillClient` that simulates the production behavior
// of the popup controller and popup view lifetimes on Desktop platforms.
template <typename Controller = AutofillSuggestionControllerForTest>
  requires(std::derived_from<Controller, AutofillPopupControllerImpl>)
class TestAutofillPopupControllerAutofillClient
    : public TestContentAutofillClient {
 public:
  explicit TestAutofillPopupControllerAutofillClient(
      content::WebContents* web_contents)
      : TestContentAutofillClient(web_contents) {
    ON_CALL(popup_view_, CreateSubPopupView)
        .WillByDefault(::testing::Return(sub_popup_view_.GetWeakPtr()));
    ON_CALL(popup_view_, OnSuggestionsChanged)
        .WillByDefault(::testing::Return(true));
  }

  ~TestAutofillPopupControllerAutofillClient() override { DoHide(); }

  // Returns the current controller. Controllers are specific to the `manager`'s
  // AutofillExternalDelegate. Therefore, when there are two consecutive
  // `suggestion_controller(x)` and `suggestion_controller(y)`, the second call
  // hides the old and creates a new controller iff `x` and `y` are distinct.
  Controller& suggestion_controller(BrowserAutofillManagerForPopupTest& manager,
                                    AutofillDriver* anchor_driver = nullptr) {
    if (!anchor_driver) {
      anchor_driver = &manager.driver();
    }
    // In production code, `anchor_driver` must be identical to or a descendant
    // of `manager`'s driver. This CHECK validates that tests are realistic.
    CHECK([&] {
      for (AutofillDriver* ancestor = anchor_driver; ancestor;
           ancestor = ancestor->GetParent()) {
        if (ancestor == &manager.driver()) {
          return true;
        }
      }
      return false;
    }());
    if (manager_of_last_controller_.get() != &manager ||
        (suggestion_controller_ &&
         suggestion_controller_->GetAnchorFrameToken() !=
             anchor_driver->GetFrameToken())) {
      DoHide();
      CHECK(!suggestion_controller_);
    }
    if (!suggestion_controller_) {
      suggestion_controller_ =
          (new Controller(manager.external_delegate().GetWeakPtrForTest(),
                          &GetWebContents(), anchor_driver->GetFrameToken(),
                          gfx::RectF()))
              ->GetWeakPtr();
      test_api(cast_suggestion_controller()).SetView(popup_view_.GetWeakPtr());
      manager_of_last_controller_ = manager.GetWeakPtr();
      ON_CALL(cast_suggestion_controller(), Hide)
          .WillByDefault(
              [this](SuggestionHidingReason reason) { DoHide(reason); });
    }
    return cast_suggestion_controller();
  }

  MockAutofillPopupView* popup_view() { return &popup_view_; }

  MockAutofillPopupView* sub_popup_view() { return &sub_popup_view_; }

 private:
  void DoHide(SuggestionHidingReason reason) {
    if (suggestion_controller_) {
      cast_suggestion_controller().DoHide(reason);
    }
  }

  void DoHide() {
    if (suggestion_controller_) {
      cast_suggestion_controller().DoHide();
    }
  }

  Controller& cast_suggestion_controller() {
    return static_cast<Controller&>(*suggestion_controller_);
  }

  base::WeakPtr<AutofillSuggestionController> suggestion_controller_;
  base::WeakPtr<AutofillManager> manager_of_last_controller_;

  ::testing::NiceMock<MockAutofillPopupView> popup_view_;
  ::testing::NiceMock<MockAutofillPopupView> sub_popup_view_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_TEST_AUTOFILL_POPUP_CONTROLLER_AUTOFILL_CLIENT_H_
