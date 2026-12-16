// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/user_education/ios_promo_bubble_view.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/desktop_to_mobile_promos/ios_promo_trigger_service.h"
#include "chrome/browser/ui/desktop_to_mobile_promos/ios_promo_trigger_service_factory.h"
#include "chrome/browser/ui/views/promos/ios_promo_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/desktop_to_mobile_promos/desktop_to_mobile_promos_metrics.h"
#include "components/desktop_to_mobile_promos/features.h"
#include "components/desktop_to_mobile_promos/promos_types.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_preferences/features.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/common/referrer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/link.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

using desktop_to_mobile_promos::BubbleType;
using desktop_to_mobile_promos::PromoType;

namespace {

// Mocking the IOSPromoTriggerService to simulate a synced iOS device.
class MockIOSPromoTriggerService : public IOSPromoTriggerService {
 public:
  explicit MockIOSPromoTriggerService(Profile* profile)
      : IOSPromoTriggerService(profile) {
    syncer::TestDeviceInfoBuilder builder(syncer::DeviceInfo::OsType::kIOS);
    fake_device_info_ = builder.Build();

    // Add a fake iOS device.
    fake_device_info_tracker_.Add(fake_device_info_.get());
  }

  const syncer::DeviceInfo* GetIOSDeviceToRemind() override {
    return fake_device_info_.get();
  }

  MOCK_METHOD(void,
              SetReminderForIOSDevice,
              (PromoType promo_type, const std::string& device_guid),
              (override));

  const syncer::DeviceInfo* GetFakeDeviceInfo() {
    return fake_device_info_.get();
  }

 private:
  syncer::FakeDeviceInfoTracker fake_device_info_tracker_;
  std::unique_ptr<syncer::DeviceInfo> fake_device_info_;
};

std::unique_ptr<KeyedService> CreateMockIOSPromoTriggerService(
    content::BrowserContext* context) {
  return std::make_unique<MockIOSPromoTriggerService>(
      Profile::FromBrowserContext(context));
}

}  // namespace

// Test fixture for IOSPromoBubbleView.
// Uses ChromeViewsTestBase to provide a TestingProfile and support for
// BrowserContextKeyedServiceFactory (needed for IOSPromoTriggerService).
class IOSPromoBubbleViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{kMobilePromoOnDesktopWithReminder,
          {{kMobilePromoOnDesktopPromoTypeParam, "1"}}},
         {sync_preferences::features::kEnableCrossDevicePrefTracker, {}}},
        {});
    profile_ = std::make_unique<TestingProfile>();

    // Register the mock service.
    IOSPromoTriggerServiceFactory::GetInstance()->SetTestingFactory(
        GetProfile(), base::BindRepeating(&CreateMockIOSPromoTriggerService));

    // Create a dummy widget to serve as the anchor.
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_view_ =
        anchor_widget_->SetContentsView(std::make_unique<views::View>());
    anchor_widget_->Show();
  }

  void TearDown() override {
    bubble_view_ = nullptr;
    if (bubble_widget_) {
      bubble_widget_->CloseNow();
      bubble_widget_ = nullptr;
    }
    anchor_view_ = nullptr;
    anchor_widget_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  Profile* GetProfile() { return profile_.get(); }

  // Getter for the histograms tester.
  base::HistogramTester* histograms() { return &histogram_; }

 protected:
  void CreateAndShowBubble(PromoType promo_type = PromoType::kLens,
                           BubbleType bubble_type = BubbleType::kQRCode) {
    auto bubble = std::make_unique<IOSPromoBubbleView>(
        nullptr, GetProfile(), promo_type, bubble_type,
        views::BubbleAnchor(anchor_view_), views::BubbleBorder::TOP_RIGHT);
    bubble_view_ = bubble.get();
    user_action_subscription_ =
        bubble_view_->AddUserActionCallback(user_action_callback_.Get());

    views::Widget* widget =
        views::BubbleDialogDelegateView::CreateBubble(std::move(bubble));
    bubble_widget_ = widget->GetWeakPtr();
    widget->Show();
  }

  base::HistogramTester histogram_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<views::View> anchor_view_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<IOSPromoBubbleView> bubble_view_ = nullptr;
  base::WeakPtr<views::Widget> bubble_widget_ = nullptr;
  base::MockCallback<IOSPromoBubbleView::UserActionCallback>
      user_action_callback_;
  base::CallbackListSubscription user_action_subscription_;
};

// Tests that closing the bubble (e.g. via dismissal) calls NotifyUserAction
// with kDismiss.
TEST_F(IOSPromoBubbleViewTest, OnDismissalCallsNotifyUserAction_QRCode) {
  CreateAndShowBubble(PromoType::kLens, BubbleType::kQRCode);

  base::RunLoop run_loop;
  EXPECT_CALL(user_action_callback_,
              Run(IOSPromoBubbleView::UserAction::kDismiss))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  bubble_view_ = nullptr;
  bubble_widget_->Close();
  run_loop.Run();

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.QRCode.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kDismiss, 1);
}

// Tests that clicking the Cancel button calls NotifyUserAction with kCancel.
TEST_F(IOSPromoBubbleViewTest, CancelCallsNotifyUserAction_QRCode) {
  CreateAndShowBubble(PromoType::kLens, BubbleType::kQRCode);

  EXPECT_CALL(user_action_callback_,
              Run(IOSPromoBubbleView::UserAction::kCancel));

  bubble_view_->Cancel();

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.QRCode.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kCancel, 1);

  bubble_view_ = nullptr;
  bubble_widget_->CloseNow();
}

// Tests the multi-stage behavior of the Reminder promo:
// 1. First "Accept" ("Remind me") sends the reminder and transitions to
// confirmation state.
// 2. Second "Accept" ("Got it") closes the bubble.
TEST_F(IOSPromoBubbleViewTest, AcceptShowsConfirmation_Reminder) {
  ASSERT_TRUE(base::FeatureList::IsEnabled(kMobilePromoOnDesktopWithReminder));
  ASSERT_TRUE(base::FeatureList::IsEnabled(
      sync_preferences::features::kEnableCrossDevicePrefTracker));

  auto* service = static_cast<MockIOSPromoTriggerService*>(
      IOSPromoTriggerServiceFactory::GetForProfile(GetProfile()));
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->GetIOSDeviceToRemind());

  // Expect the trigger service to be called with the correct promo type and
  // device GUID.
  EXPECT_CALL(*service, SetReminderForIOSDevice(PromoType::kLens, "guid"));

  CreateAndShowBubble(PromoType::kLens, BubbleType::kReminder);

  histograms()->ExpectBucketCount(
      "UserEducation.DesktopToIOSPromo.Lens.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kReminder, 1);

  // The bubble should be dismissed after the second accept.
  base::RunLoop run_loop;
  EXPECT_CALL(user_action_callback_,
              Run(IOSPromoBubbleView::UserAction::kDismiss))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  // Click Accept (First time - "Remind me"). Expect it to return false (keep
  // bubble open).
  EXPECT_FALSE(bubble_view_->Accept());
  EXPECT_FALSE(bubble_widget_->IsClosed());

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.Reminder.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);

  histograms()->ExpectBucketCount(
      "UserEducation.DesktopToIOSPromo.Lens.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kReminderConfirmation,
      1);

  // Click Accept (Second time - "Got it"). Now it should be in
  // kReminderConfirmation state. Expect it to return true (close bubble).
  EXPECT_TRUE(bubble_view_->Accept());

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.ReminderConfirmation.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);

  // Close triggers dismissal.
  bubble_view_ = nullptr;
  bubble_widget_->Close();
  run_loop.Run();
}

// Tests that clicking the Accept button for the QR Code promo closes the bubble
// and attempts to open the correct URL.
TEST_F(IOSPromoBubbleViewTest, AcceptOpensUrl_QRCode) {
  CreateAndShowBubble(PromoType::kLens, BubbleType::kQRCode);

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kQRCode, 1);

  base::MockCallback<IOSPromoBubbleView::OpenUrlCallback> mock_callback;
  bubble_view_->SetOpenUrlCallbackForTesting(mock_callback.Get());

  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([](const content::OpenURLParams& params) {
        EXPECT_EQ(params.url.host(), "www.google.com");
        EXPECT_EQ(params.url.path(), "/chrome/go-mobile/");
        EXPECT_TRUE(params.url.query().contains("ios-campaign"));
        EXPECT_TRUE(params.url.query().contains("android-campaign"));
        EXPECT_EQ(params.disposition,
                  ui::mojom::WindowOpenDisposition::kNewForegroundTab);
      });

  // Click Accept. Expect it to return true (close bubble).
  EXPECT_TRUE(bubble_view_->Accept());

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Lens.QRCode.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);

  // Expect dismissal on close.
  base::RunLoop run_loop;
  EXPECT_CALL(user_action_callback_,
              Run(IOSPromoBubbleView::UserAction::kDismiss))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  bubble_view_ = nullptr;
  bubble_widget_->Close();
  run_loop.Run();
}

// Tests that the Safety QR banner bubble has no dialog buttons and activating
// its "Learn more" link opens the Safety QR URL, notifies kAction, and does
// not double-log dismissal when closed.
TEST_F(IOSPromoBubbleViewTest, LearnMoreOpensUrlAndNotifiesAction_SafetyQR) {
  CreateAndShowBubble(PromoType::kSafety, BubbleType::kQRCode);

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_NE(bubble_view_->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_EQ(bubble_view_->buttons(),
            static_cast<int>(ui::mojom::DialogButton::kNone));
  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Safety.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kQRCode, 1);

  base::MockCallback<IOSPromoBubbleView::OpenUrlCallback> mock_callback;
  bubble_view_->SetOpenUrlCallbackForTesting(mock_callback.Get());

  {
    testing::InSequence s;
    EXPECT_CALL(user_action_callback_,
                Run(IOSPromoBubbleView::UserAction::kAction));
    EXPECT_CALL(mock_callback, Run(testing::_))
        .WillOnce([](const content::OpenURLParams& params) {
          EXPECT_EQ(params.url,
                    GURL(IOSPromoConstants::kIOSPromoSafetyQRCodeURL));
          EXPECT_EQ(params.disposition,
                    ui::mojom::WindowOpenDisposition::kNewForegroundTab);
        });
  }
  EXPECT_CALL(user_action_callback_,
              Run(IOSPromoBubbleView::UserAction::kDismiss))
      .Times(0);

  auto* link = views::AsViewClass<views::Link>(
      bubble_view_->GetViewByID(IOSPromoConstants::kLearnMoreLinkID));
  ASSERT_NE(link, nullptr);
  EXPECT_TRUE(link->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_SPACE, ui::EF_NONE)));

  bubble_view_ = nullptr;
  bubble_widget_->Close();
  base::RunLoop().RunUntilIdle();

  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Safety.QRCode.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);
}

// Tests the 2-step Safety reminder flow: the Reminder state has no body image,
// and accepting sends the reminder, clears any banner header, adds the
// confirmation checkmark image and formatted text, and closes on "Got it".
TEST_F(IOSPromoBubbleViewTest, AcceptShowsConfirmation_SafetyReminder) {
  auto* service = static_cast<MockIOSPromoTriggerService*>(
      IOSPromoTriggerServiceFactory::GetForProfile(GetProfile()));
  ASSERT_TRUE(service);
  EXPECT_CALL(*service, SetReminderForIOSDevice(PromoType::kSafety, "guid"));

  CreateAndShowBubble(PromoType::kSafety, BubbleType::kReminder);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_NE(bubble_view_->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_EQ(bubble_view_->GetViewByID(IOSPromoConstants::kImageViewID),
            nullptr);

  // First accept ("Remind me on iOS") transitions to confirmation.
  EXPECT_FALSE(bubble_view_->Accept());
  EXPECT_FALSE(bubble_widget_->IsClosed());
  EXPECT_EQ(bubble_view_->GetBubbleFrameView()->GetHeaderViewForTesting(),
            nullptr);
  EXPECT_NE(bubble_view_->GetViewByID(IOSPromoConstants::kImageViewID),
            nullptr);
  auto* description = views::AsViewClass<views::Label>(
      bubble_view_->GetViewByID(IOSPromoConstants::kDescriptionLabelID));
  ASSERT_NE(description, nullptr);
  EXPECT_TRUE(description->GetText().contains(u"iPhone"));

  histograms()->ExpectBucketCount(
      "UserEducation.DesktopToIOSPromo.Safety.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kReminder, 1);
  histograms()->ExpectBucketCount(
      "UserEducation.DesktopToIOSPromo.Safety.BubbleView.Created",
      desktop_to_mobile_promos::DesktopPromoBubbleType::kReminderConfirmation,
      1);
  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Safety.Reminder.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);

  // Second accept ("Got it") closes the bubble.
  EXPECT_TRUE(bubble_view_->Accept());
  histograms()->ExpectUniqueSample(
      "UserEducation.DesktopToIOSPromo.Safety.ReminderConfirmation.Action",
      desktop_to_mobile_promos::DesktopPromoActionType::kAccept, 1);

  bubble_view_ = nullptr;
  bubble_widget_->CloseNow();
}
