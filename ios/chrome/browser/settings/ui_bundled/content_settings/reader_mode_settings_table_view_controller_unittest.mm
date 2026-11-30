// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/content_settings/reader_mode_settings_table_view_controller.h"

#import "base/apple/foundation_util.h"
#import "components/prefs/pref_service.h"
#import "components/web_distiller/core/distilled_page_prefs.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"

namespace {

class ReaderModeSettingsTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  ReaderModeSettingsTableViewControllerTest() {
    profile_ = TestProfileIOS::Builder().Build();
    distilled_page_prefs_ = std::make_unique<web_distiller::DistilledPagePrefs>(
        profile_->GetPrefs());
  }

  void TearDown() override {
    [base::apple::ObjCCastStrict<ReaderModeSettingsTableViewController>(
        controller()) disconnect];
    LegacyChromeTableViewControllerTest::TearDown();
  }

  LegacyChromeTableViewController* InstantiateController() override {
    return [[ReaderModeSettingsTableViewController alloc]
        initWithDistilledPagePrefs:distilled_page_prefs_.get()
                       prefService:profile_->GetPrefs()];
  }

  web_distiller::DistilledPagePrefs* distilled_page_prefs() {
    return distilled_page_prefs_.get();
  }

  PrefService* pref_service() { return profile_->GetPrefs(); }

  void ResetPrefsAndProfile() {
    distilled_page_prefs_.reset();
    profile_.reset();
  }

 private:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web_distiller::DistilledPagePrefs> distilled_page_prefs_;
};

// Tests that the Reading Mode settings model is correctly loaded.
TEST_F(ReaderModeSettingsTableViewControllerTest, TestModel) {
  CreateController();
  CheckController();
  CheckTitleWithId(IDS_IOS_READER_MODE_CONTENT_SETTINGS_TITLE);

  ASSERT_EQ(2, NumberOfSections());
  ASSERT_EQ(1, NumberOfItemsInSection(0));
  ASSERT_EQ(1, NumberOfItemsInSection(1));
}

// Tests that dismissal disconnects observers and C++ references before prefs
// and profile teardown.
TEST_F(ReaderModeSettingsTableViewControllerTest, TestDisconnectOnDismissal) {
  CreateController();
  ReaderModeSettingsTableViewController* settings_controller =
      base::apple::ObjCCastStrict<ReaderModeSettingsTableViewController>(
          controller());
  TableViewSwitchItem* suggestion_item =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(GetTableViewItem(0, 0));
  TableViewSwitchItem* hyperlinks_item =
      base::apple::ObjCCastStrict<TableViewSwitchItem>(GetTableViewItem(1, 0));
  BOOL initial_suggestion = suggestion_item.on;
  BOOL initial_hyperlinks = hyperlinks_item.on;

  // Removing from parent invokes `settingsWillBeDismissed`, which disconnects
  // observers and clears C++ pointers.
  [settings_controller didMoveToParentViewController:nil];

  // Pref changes after dismissal must not update the disconnected controller.
  pref_service()->SetBoolean(prefs::kIosReaderModeShowAvailability,
                             !initial_suggestion);
  distilled_page_prefs()->SetLinksEnabled(!initial_hyperlinks);
  EXPECT_EQ(initial_suggestion, suggestion_item.on);
  EXPECT_EQ(initial_hyperlinks, hyperlinks_item.on);

  // Destroying prefs and profile while the controller is still retained must
  // not fail `CheckedObserver` or dangling `raw_ptr` checks.
  ResetPrefsAndProfile();

  // Post-disconnect calls must safely no-op.
  [settings_controller loadModel];
  [settings_controller disconnect];
}

}  // namespace
