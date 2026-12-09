// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/feature_engagement/model/event_exporter.h"

#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/test/ios/wait_util.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/feature_engagement/test/test_tracker.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

namespace {
constexpr base::TimeDelta kMoreThan3Day = base::Days(3) + base::Minutes(1);
constexpr base::TimeDelta kMoreThan30Days = base::Days(30) + base::Minutes(1);
}  // namespace

class EventExporterTest : public PlatformTest {
 public:
  EventExporterTest() {}
  ~EventExporterTest() override {}
  base::RepeatingCallback<void(bool)> BoolArgumentQuitClosure() {
    return base::IgnoreArgs<bool>(run_loop_.QuitClosure());
  }

 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearDefaultBrowserPromoData();
  }
  void TearDown() override {
    ClearDefaultBrowserPromoData();
    PlatformTest::TearDown();
  }

  void RequestExportEventsAndVerifyCallback() {
    __block bool callback_called = false;
    feature_engagement::TrackerEventExporter::ExportEventsCallback callback =
        base::BindOnce(
            ^(const std::vector<
                feature_engagement::TrackerEventExporter::EventData> events) {
              export_events_ = events;
              callback_called = true;
            });

    EventExporter* exporter = new EventExporter();
    exporter->ExportEvents(std::move(callback));

    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, ^bool() {
          base::RunLoop().RunUntilIdle();
          return callback_called;
        }));
  }

  int GetExportEventsCount() { return export_events_.size(); }

  // Initializes the feature engagement tracker with the default browser
  // exporter and set basic common conditions for default browser promos.
  void InitTrackerAndSetBasicConditions() {
    // Initialize tracker with the default browser exporter.
    tracker_ = feature_engagement::CreateTestTracker(
        std::make_unique<EventExporter>());

    // Make sure tracker is initialized.
    tracker_->AddOnInitializedCallback(BoolArgumentQuitClosure());
    run_loop_.Run();

    // Promos can be displayed only after Chrome opened 7 times.
    SatisfyChromeOpenCondition();
  }

  void SatisfyChromeOpenCondition() {
    // Promos can be displayed only after Chrome opened 7 times.
    for (int i = 0; i < 7; i++) {
      tracker_->NotifyEvent(feature_engagement::events::kChromeOpened);
    }
  }

  web::WebTaskEnvironment task_environment_;
  base::RunLoop run_loop_;
  std::unique_ptr<feature_engagement::Tracker> tracker_;
  std::vector<feature_engagement::TrackerEventExporter::EventData>
      export_events_;
};

// Checks that the event exporter migrates the events.
TEST_F(EventExporterTest, TestNonModalPromoEventsMigration) {
  // No events to export.
  RequestExportEventsAndVerifyCallback();
  EXPECT_EQ(GetExportEventsCount(), 0);

  ClearDefaultBrowserPromoData();

  // Check when there is only 1 event.
  LogUserInteractionWithNonModalPromo(0);
  RequestExportEventsAndVerifyCallback();
  EXPECT_EQ(GetExportEventsCount(), 1);
  // Check that exporting second time will not have any events.
  RequestExportEventsAndVerifyCallback();
  EXPECT_EQ(GetExportEventsCount(), 0);

  // Check when there is only 2 event.
  ClearDefaultBrowserPromoData();
  LogUserInteractionWithNonModalPromo(2);
  RequestExportEventsAndVerifyCallback();
  EXPECT_EQ(GetExportEventsCount(), 3);
  // Check that exporting second time will not have any events.
  RequestExportEventsAndVerifyCallback();
  EXPECT_EQ(GetExportEventsCount(), 0);
}

// Checks that none of the promos trigger when there are no events exported.
TEST_F(EventExporterTest, TestNonModalMigrationNoEvents) {
  LogUserInteractionWithNonModalPromo(1);

  // Initialize tracker.
  InitTrackerAndSetBasicConditions();

  // None of the promos should trigger.
  EXPECT_FALSE(tracker_->WouldTriggerHelpUI(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature));
}

// Checks that after migration, the promo can be triggered if the last
// interaction isn't in cooldown and the interaction count is less than 10.
TEST_F(EventExporterTest, TestNonModalMigrationConditionsMet) {
  SimulateUserInteractionWithNonModalPromo(kMoreThan30Days,
                                           /*interaction_count=*/1);

  // Initialize tracker.
  InitTrackerAndSetBasicConditions();

  EXPECT_TRUE(tracker_->WouldTriggerHelpUI(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature));
}

// Checks that after migration, the promo cannot be triggered if the last
// interaction is in cooldown and the interaction count is less than 10.
TEST_F(EventExporterTest, TestNonModalMigrationCooldownConditionsNotMet) {
  // Write to user defaults before creating the tracker.
  SimulateUserInteractionWithNonModalPromo(kMoreThan3Day,
                                           /*interaction_count=*/1);

  // Initialize tracker.
  InitTrackerAndSetBasicConditions();

  EXPECT_FALSE(tracker_->WouldTriggerHelpUI(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature));
}

// Checks that after migration, the promo cannot be triggered if the last
// interaction is not in cooldown but the interaction count is more than 10.
TEST_F(EventExporterTest, TestNonModalMigrationInteractionConditionNotMet) {
  // Write to user defaults before creating the tracker.
  SimulateUserInteractionWithNonModalPromo(kMoreThan3Day,
                                           /*interaction_count=*/10);

  // Initialize tracker.
  InitTrackerAndSetBasicConditions();

  EXPECT_FALSE(tracker_->WouldTriggerHelpUI(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature));
}
