// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_ai_attribution_verification_sheet_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/ui/android/autofill/autofill_ai_attribution_verification_sheet_bridge_test_api.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

namespace autofill {
namespace {

using Decision = AutofillClient::AutofillAiVerificationDecision;
using DecisionCallback = AutofillClient::AutofillAiVerificationDecisionCallback;
using ::testing::InSequence;

constexpr char16_t kSampleTitle[] = u"Passport filled with Gemini";
constexpr char16_t kSampleSubtitle[] =
    u"From your Photos. To stop seeing this suggestion, remove it from Chrome.";

std::vector<EntityAttributeUpdateDetails> SampleAttributes() {
  return {EntityAttributeUpdateDetails(
              /*attribute_name=*/u"Name",
              /*attribute_value=*/u"Alex Park",
              /*old_attribute_value=*/std::nullopt,
              EntityAttributeUpdateType::kNewEntityAttributeAdded),
          EntityAttributeUpdateDetails(
              /*attribute_name=*/u"Number",
              /*attribute_value=*/u"E12345678",
              /*old_attribute_value=*/std::nullopt,
              EntityAttributeUpdateType::kNewEntityAttributeAdded)};
}

class MainFrameDeletionObserver : public content::WebContentsObserver {
 public:
  MainFrameDeletionObserver(content::WebContents* web_contents,
                            base::OnceClosure on_frame_deleted)
      : content::WebContentsObserver(web_contents),
        on_frame_deleted_(std::move(on_frame_deleted)) {}

  void FrameDeleted(content::FrameTreeNodeId frame_tree_node_id) override {
    if (on_frame_deleted_) {
      std::move(on_frame_deleted_).Run();
    }
  }

 private:
  base::OnceClosure on_frame_deleted_;
};

class AutofillAiAttributionVerificationSheetBridgeTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_ = ui::WindowAndroid::CreateForTesting();
    window_->get()->AddChild(web_contents()->GetNativeView());
    bridge_ = std::make_unique<AutofillAiAttributionVerificationSheetBridge>(
        web_contents());
  }

  void TearDown() override {
    bridge_.reset();
    window_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
  std::unique_ptr<AutofillAiAttributionVerificationSheetBridge> bridge_;
};

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       RequestShowContentWithoutWindowResolvesDismiss) {
  window_.reset();
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss));

  bridge_->RequestShowContent(kSampleTitle, kSampleSubtitle, SampleAttributes(),
                              decision_cb.Get());
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       RequestShowContentWhenWebContentsHiddenResolvesDismiss) {
  web_contents()->WasHidden();
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss));

  bridge_->RequestShowContent(kSampleTitle, kSampleSubtitle, SampleAttributes(),
                              decision_cb.Get());
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       RequestShowContentWhenWebContentsBeingDestroyedResolvesDismiss) {
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss));

  content::WebContents* contents = web_contents();
  MainFrameDeletionObserver observer(
      contents, base::BindLambdaForTesting([&]() {
        ASSERT_TRUE(contents->IsBeingDestroyed());
        bridge_->RequestShowContent(kSampleTitle, kSampleSubtitle,
                                    SampleAttributes(), decision_cb.Get());
        testing::Mock::VerifyAndClearExpectations(&decision_cb);
        bridge_.reset();
      }));

  DeleteContents();
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       RequestShowContentWithoutBottomSheetControllerResolvesDismiss) {
  // The test `WindowAndroid` has no `BottomSheetController` attached, so the
  // Java bridge synchronously notifies dismissal back to native.
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss));

  bridge_->RequestShowContent(kSampleTitle, kSampleSubtitle, SampleAttributes(),
                              decision_cb.Get());
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       OnConfirmedRunsCallbackOnce) {
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kConfirm)).Times(1);

  test_api(*bridge_).SetDecisionCallback(decision_cb.Get());
  bridge_->OnConfirmed();
  bridge_->OnConfirmed();
  bridge_->OnDismissed();
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       OnRemovedRunsCallbackOnce) {
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kHide)).Times(1);

  test_api(*bridge_).SetDecisionCallback(decision_cb.Get());
  bridge_->OnRemoved();
  bridge_->OnRemoved();
  bridge_->OnDismissed();
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       OnDismissedRunsCallbackOnce) {
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss)).Times(1);

  test_api(*bridge_).SetDecisionCallback(decision_cb.Get());
  bridge_->OnDismissed();
  bridge_->OnDismissed();
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       RequestShowContentSupersedesPendingCallback) {
  base::MockCallback<DecisionCallback> first_cb;
  base::MockCallback<DecisionCallback> second_cb;
  {
    InSequence s;
    EXPECT_CALL(first_cb, Run(Decision::kDismiss));
    EXPECT_CALL(second_cb, Run(Decision::kDismiss));
  }

  test_api(*bridge_).SetDecisionCallback(first_cb.Get());
  bridge_->RequestShowContent(kSampleTitle, kSampleSubtitle, SampleAttributes(),
                              second_cb.Get());
}

TEST_F(AutofillAiAttributionVerificationSheetBridgeTest,
       DestructorResolvesPendingCallbackWithDismiss) {
  base::MockCallback<DecisionCallback> decision_cb;
  EXPECT_CALL(decision_cb, Run(Decision::kDismiss));

  test_api(*bridge_).SetDecisionCallback(decision_cb.Get());
  bridge_.reset();
}

}  // namespace
}  // namespace autofill
