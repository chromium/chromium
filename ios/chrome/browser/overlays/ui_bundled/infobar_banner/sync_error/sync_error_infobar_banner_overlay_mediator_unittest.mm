// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/infobar_banner/sync_error/sync_error_infobar_banner_overlay_mediator.h"

#import <string>

#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "components/infobars/core/infobar.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_consumer.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/test/fake_infobar_banner_consumer.h"
#import "ios/chrome/browser/overlays/model/public/default/default_infobar_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/settings/model/sync/utils/test/mock_sync_error_infobar_delegate.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/primary_account_reauth_commands.h"
#import "ios/chrome/browser/shared/public/commands/sync_presenter_commands.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {
constexpr char16_t kTitleText[] = u"title_text";
constexpr char16_t kMessageText[] = u"message_text";
constexpr char16_t kButtonLabelText[] = u"button_label_text";
}  // namespace

// Test fixture for SyncErrorInfobarBannerOverlayMediator.
class SyncErrorInfobarBannerOverlayMediatorTest : public PlatformTest {
 public:
  SyncErrorInfobarBannerOverlayMediatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    // Create an InfoBarIOS with a MockSyncErrorInfobarDelegate.
    presenter_ = OCMStrictProtocolMock(@protocol(SyncPresenterCommands));
    primary_account_reauth_handler_ =
        OCMStrictProtocolMock(@protocol(PrimaryAccountReauthCommands));
    std::unique_ptr<MockSyncErrorInfoBarDelegate> delegate =
        std::make_unique<MockSyncErrorInfoBarDelegate>(
            profile_.get(), presenter_, primary_account_reauth_handler_,
            kTitleText, kMessageText, kButtonLabelText,
            /*use_icon_background_tint=*/true);
    infobar_ = std::make_unique<InfoBarIOS>(InfobarType::kInfobarTypeSyncError,
                                            std::move(delegate));
    // Package the infobar into an OverlayRequest, then create a mediator that
    // uses this request in order to set up a fake consumer.
    request_ =
        OverlayRequest::CreateWithConfig<DefaultInfobarOverlayRequestConfig>(
            infobar_.get(), InfobarOverlayType::kBanner);
    mediator_ = [[SyncErrorInfobarBannerOverlayMediator alloc]
        initWithRequest:request_.get()];
    consumer_mock_ = OCMProtocolMock(@protocol(InfobarBannerConsumer));
  }

  ~SyncErrorInfobarBannerOverlayMediatorTest() override {
    EXPECT_OCMOCK_VERIFY((id)presenter_);
    EXPECT_OCMOCK_VERIFY((id)primary_account_reauth_handler_);
    EXPECT_OCMOCK_VERIFY((id)consumer_mock_);
    // Force the mediator to be deallocated before the
    // request is destroyed to avoid undefined behaviour.
    @autoreleasepool {
      mediator_ = nil;
    }
  }

  MockSyncErrorInfoBarDelegate& delegate() {
    return *static_cast<MockSyncErrorInfoBarDelegate*>(infobar_->delegate());
  }

 protected:
  id<SyncPresenterCommands> presenter_;
  id<PrimaryAccountReauthCommands> primary_account_reauth_handler_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<InfoBarIOS> infobar_;
  std::unique_ptr<OverlayRequest> request_;
  SyncErrorInfobarBannerOverlayMediator* mediator_;
  id consumer_mock_;
};

// Tests that a SyncErrorInfobarBannerOverlayMediator correctly sets up its
// consumer with correct messages.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest, SetUpConsumerWithMessages) {
  // Verify that the infobar's text fields was set up properly.
  OCMExpect([consumer_mock_ setTitleText:base::SysUTF16ToNSString(kTitleText)]);
  OCMExpect(
      [consumer_mock_ setSubtitleText:base::SysUTF16ToNSString(kMessageText)]);
  OCMExpect([consumer_mock_
      setButtonText:base::SysUTF16ToNSString(kButtonLabelText)]);
  mediator_.consumer = consumer_mock_;
}

// Tests that a SyncErrorInfobarBannerOverlayMediator correctly sets up its
// consumer's icon using SF symbol.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       SetUpConsumerWithIconSettingsUseSFSymbol) {
  // Verify that the infobar's icon was set up properly.
  OCMExpect([consumer_mock_
      setIconImageTintColor:[UIColor colorNamed:kPrimaryBackgroundColor]]);
  OCMExpect([consumer_mock_
      setIconBackgroundColor:[UIColor colorNamed:kRed500Color]]);
  OCMExpect([consumer_mock_ setUseIconBackgroundTint:true]);
  mediator_.consumer = consumer_mock_;
}

// Tests that when the main button is pressed it calls 'Accept()'.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest, MainAction) {
  mediator_.consumer = consumer_mock_;

  // Verify that the 'Accept()' method is called.
  EXPECT_CALL(delegate(), Accept());
  [mediator_ bannerInfobarButtonWasPressed:nil];
}

// Ensures that calling the -bannerInfobarButtonWasPressed: after the infobar
// has been removed does not cause a crash. This could happen if the infobar is
// removed before the banner has finished appearing.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       BannerInfobarButtonWasPressedAfterRemoval) {
  // Removes the infobar.
  infobar_ = nullptr;

  [mediator_ bannerInfobarButtonWasPressed:nil];
}

TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       BannerDismissAfterTimeoutSetsInfobarTimeoutPref) {
  base::Time startTime = base::Time::Now();

  [mediator_ dismissInfobarBannerForUserInteraction:false];
  EXPECT_GT(profile_->GetPrefs()->GetTime(
                prefs::kIosSyncInfobarErrorLastDismissedTimestamp),
            startTime);
}

// Ensures that calling `-dismissInfobarBannerForUserInteraction:` after the
// `OverlayRequest` has been destroyed does not cause a crash or update the
// timeout pref.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       BannerDismissAfterRequestDestructionDoesNotCrash) {
  request_.reset();

  [mediator_ dismissInfobarBannerForUserInteraction:NO];
  EXPECT_EQ(profile_->GetPrefs()->GetTime(
                prefs::kIosSyncInfobarErrorLastDismissedTimestamp),
            base::Time());
}

// Ensures that calling `-bannerInfobarButtonWasPressed:` after the
// `OverlayRequest` has been destroyed does not cause a crash.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       BannerInfobarButtonWasPressedAfterRequestDestructionDoesNotCrash) {
  request_.reset();

  [mediator_ bannerInfobarButtonWasPressed:nil];
}

// Ensures that setting the consumer after the `OverlayRequest` has been
// destroyed does not cause a crash.
TEST_F(SyncErrorInfobarBannerOverlayMediatorTest,
       ConfigureConsumerAfterRequestDestructionDoesNotCrash) {
  FakeInfobarBannerConsumer* consumer =
      [[FakeInfobarBannerConsumer alloc] init];
  request_.reset();

  mediator_.consumer = consumer;
  EXPECT_NSEQ(consumer.titleText, nil);
  EXPECT_NSEQ(consumer.subtitleText, nil);
  EXPECT_NSEQ(consumer.buttonText, nil);
}
