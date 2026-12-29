// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/coordinator/lens_view_finder_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "components/lens/lens_overlay_dismissal_source.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_entrypoint.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/search_image_with_lens_command.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/lens/test_lens.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

// Fake `LensOverlayCommands` handler that records image search invocations.
@interface FakeLensOverlayCommands : NSObject <LensOverlayCommands>

@property(nonatomic, assign, readonly) NSUInteger searchImageCallCount;
@property(nonatomic, strong, readonly) UIImage* lastImage;
@property(nonatomic, assign, readonly) LensOverlayEntrypoint lastEntrypoint;
@property(nonatomic, weak, readonly) UIViewController* lastPresentationBase;

@end

@implementation FakeLensOverlayCommands

- (void)createAndShowLensUI:(BOOL)animated
                 entrypoint:(LensOverlayEntrypoint)entrypoint
                 completion:(void (^)(BOOL))completion {
}

- (void)searchImageWithLens:(UIImage*)image
               rawImageData:(NSData*)rawImageData
                 entrypoint:(LensOverlayEntrypoint)entrypoint
    initialPresentationBase:(UIViewController*)initialPresentationBase
    resultsPresenterFactory:(LensResultsPresenterFactory)presenterFactory
                 completion:(void (^)(BOOL))completion {
  _searchImageCallCount++;
  _lastImage = image;
  _lastEntrypoint = entrypoint;
  _lastPresentationBase = initialPresentationBase;
}

- (void)searchWithLensImageMetadata:(id<LensImageMetadata>)metadata
                         entrypoint:(LensOverlayEntrypoint)entrypoint
            initialPresentationBase:(UIViewController*)initialPresentationBase
                         completion:(void (^)(BOOL))completion {
}

- (void)showLensUI:(BOOL)animated {
}

- (void)hideLensUI:(BOOL)animated completion:(void (^)())completion {
}

- (void)destroyLensUI:(BOOL)animated
               reason:(lens::LensOverlayDismissalSource)dismissalSource {
}

- (void)destroyLensUI:(BOOL)animated
               reason:(lens::LensOverlayDismissalSource)dismissalSource
           completion:(void (^)())completion {
  if (completion) {
    completion();
  }
}

- (void)prepareLensUIForBackgroundTabChange {
}

@end

namespace {

class LensViewFinderCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET) {
      GTEST_SKIP() << "Requires tablet form factor.";
    }
    previous_shortcut_items_ =
        [[UIApplication sharedApplication].shortcutItems copy];
    NSString* widget_key =
        base::SysUTF8ToNSString(app_group::kChromeAppGroupEnableLensInWidget);
    previous_widget_value_ = base::apple::ObjCCast<NSNumber>(
        [app_group::GetGroupUserDefaults() objectForKey:widget_key]);
    saved_shared_state_ = true;

    scoped_feature_list_.InitAndEnableFeature(kEnableLensOnIPad);
    lens_supported_ =
        std::make_unique<ios::provider::test::ScopedLensSupported>(true);

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    fake_lens_overlay_handler_ = [[FakeLensOverlayCommands alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:fake_lens_overlay_handler_
                     forProtocol:@protocol(LensOverlayCommands)];

    coordinator_ =
        [[LensViewFinderCoordinator alloc] initWithBrowser:browser_.get()];
    coordinator_.baseViewController = base_view_controller_;
    [coordinator_ start];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    browser_.reset();
    profile_.reset();
    lens_supported_.reset();
    if (saved_shared_state_) {
      NSString* widget_key =
          base::SysUTF8ToNSString(app_group::kChromeAppGroupEnableLensInWidget);
      NSUserDefaults* shared_defaults = app_group::GetGroupUserDefaults();
      if (previous_widget_value_) {
        [shared_defaults setObject:previous_widget_value_ forKey:widget_key];
      } else {
        [shared_defaults removeObjectForKey:widget_key];
      }
      [UIApplication sharedApplication].shortcutItems =
          previous_shortcut_items_;
    }
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ios::provider::test::ScopedLensSupported> lens_supported_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_ = nil;
  FakeLensOverlayCommands* fake_lens_overlay_handler_ = nil;
  LensViewFinderCoordinator* coordinator_ = nil;
  NSArray<UIApplicationShortcutItem*>* previous_shortcut_items_ = nil;
  NSNumber* previous_widget_value_ = nil;
  bool saved_shared_state_ = false;
};

// Tests that searching an image with Lens from the context menu routes directly
// to `LensOverlayCommands` with `kSearchImageContextMenu` on tablet.
TEST_F(LensViewFinderCoordinatorTest,
       SearchImageWithLensForwardsToLensOverlayWithContextMenuEntrypoint) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(10, 10), UIColor.whiteColor);
  SearchImageWithLensCommand* command = [[SearchImageWithLensCommand alloc]
      initWithImage:image
         entryPoint:LensEntrypoint::ContextMenu];
  id<LensCommands> lens_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), LensCommands);

  [lens_handler searchImageWithLens:command];

  EXPECT_EQ(1u, fake_lens_overlay_handler_.searchImageCallCount);
  EXPECT_EQ(image, fake_lens_overlay_handler_.lastImage);
  EXPECT_EQ(LensOverlayEntrypoint::kSearchImageContextMenu,
            fake_lens_overlay_handler_.lastEntrypoint);
  EXPECT_EQ(base_view_controller_,
            fake_lens_overlay_handler_.lastPresentationBase);
}

}  // namespace
