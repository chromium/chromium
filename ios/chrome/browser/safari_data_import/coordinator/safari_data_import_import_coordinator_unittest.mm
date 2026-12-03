// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_import_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/data_import/ui/data_import_import_stage_transition_handler.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_stage.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/webdata_services/model/web_data_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

// Test fixture for `SafariDataImportImportCoordinator`.
class SafariDataImportImportCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    // Services that the coordinator hands to its mediator and that a
    // `TestProfileIOS` does not create by default.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::WebDataServiceFactory::GetInstance(),
                              ios::WebDataServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    navigation_controller_ = [[UINavigationController alloc] init];
    coordinator_ = [[SafariDataImportImportCoordinator alloc]
        initWithBaseNavigationController:navigation_controller_
                                 browser:browser_.get()];
    [coordinator_ start];
    // The view controller sets up its initial import stage and content when
    // its view loads, so this needs to happen before any stage transition.
    [navigation_controller_.topViewController loadViewIfNeeded];

    ASSERT_TRUE([coordinator_
        conformsToProtocol:@protocol(DataImportImportStageTransitionHandler)]);
    stage_transition_handler_ =
        static_cast<id<DataImportImportStageTransitionHandler>>(coordinator_);
  }

  void TearDown() override {
    [coordinator_ stop];
    stage_transition_handler_ = nil;
    coordinator_ = nil;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UINavigationController* navigation_controller_;
  SafariDataImportImportCoordinator* coordinator_;
  // The coordinator, as the handler that drives its import stage.
  id<DataImportImportStageTransitionHandler> stage_transition_handler_;
};

// Tests that the import stage is reset when requested while a file is loading.
TEST_F(SafariDataImportImportCoordinatorTest, ResetWhileFileLoading) {
  [stage_transition_handler_ transitionToNextImportStage];
  ASSERT_EQ(coordinator_.importStage, SafariDataImportStage::kFileLoading);

  [stage_transition_handler_
      resetToInitialImportStage:DataImportResetReason::kUserInitiated];

  EXPECT_EQ(coordinator_.importStage, SafariDataImportStage::kNotStarted);
}

// Tests that a reset requested once the selected file is loaded is ignored. The
// file picker may request one late, and the view controller cannot return to
// the initial stage once the import table is displayed.
TEST_F(SafariDataImportImportCoordinatorTest, ResetIgnoredWhenReadyForImport) {
  [stage_transition_handler_ transitionToNextImportStage];
  [stage_transition_handler_ transitionToNextImportStage];
  ASSERT_EQ(coordinator_.importStage, SafariDataImportStage::kReadyForImport);

  [stage_transition_handler_
      resetToInitialImportStage:DataImportResetReason::kUserInitiated];

  EXPECT_EQ(coordinator_.importStage, SafariDataImportStage::kReadyForImport);
}
