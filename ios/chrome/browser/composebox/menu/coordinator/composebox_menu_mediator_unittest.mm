// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/menu/coordinator/composebox_menu_mediator.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <set>

#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_item_type.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_selection.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_input_item_source.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_drive_result.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_image_result.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/omnibox_proto/model_mode.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"

@interface FakeComposeboxMenuMediatorDelegate
    : NSObject <ComposeboxMenuMediatorDelegate>

@property(nonatomic, strong) ComposeboxAttachmentSelection* lastAttachments;
@property(nonatomic, assign) NSUInteger didUpdateAttachmentsCount;

@end

@implementation FakeComposeboxMenuMediatorDelegate

- (void)composeboxMenuMediator:(ComposeboxMenuMediator*)mediator
                didTapToolMode:(omnibox::ToolMode)toolMode {
}

- (void)composeboxMenuMediator:(ComposeboxMenuMediator*)mediator
                   didTapModel:(omnibox::ModelMode)model {
}

- (void)composeboxMenuMediator:(ComposeboxMenuMediator*)mediator
          didUpdateAttachments:(ComposeboxAttachmentSelection*)attachments {
  self.lastAttachments = attachments;
  self.didUpdateAttachmentsCount += 1;
}

- (void)composeboxMenuMediatorDidRequestCameraSelection:
    (ComposeboxMenuMediator*)mediator {
}

- (void)composeboxMenuMediatorDidRequestGallerySelection:
    (ComposeboxMenuMediator*)mediator {
}

- (void)composeboxMenuMediatorDidRequestFileSelection:
    (ComposeboxMenuMediator*)mediator {
}

- (void)composeboxMenuMediatorDidRequestTabSelection:
    (ComposeboxMenuMediator*)mediator {
}

- (void)composeboxMenuMediatorDidRequestDriveFileSelection:
    (ComposeboxMenuMediator*)mediator {
}

- (void)composeboxMenuMediatorDidRequestSharedTabs:
    (ComposeboxMenuMediator*)mediator {
}

@end

namespace {

class ComposeboxMenuMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    delegate_ = [[FakeComposeboxMenuMediatorDelegate alloc] init];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    delegate_ = nil;
    PlatformTest::TearDown();
  }

  // Inserts an active FakeWebState into `web_state_list_` and returns its ID.
  web::WebStateID AddActiveWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web::WebStateID web_state_id = web_state->GetUniqueIdentifier();
    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return web_state_id;
  }

  // Creates `mediator_` with the given `preselection`.
  void CreateMediatorWithPreselection(
      ComposeboxAttachmentSelection* preselection) {
    ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
    mediator_ = [[ComposeboxMenuMediator alloc]
            initWithEntrypoint:ComposeboxEntrypoint::kNTPPlusButton
                    inputState:input_state
                  webStateList:&web_state_list_
        preselectedAttachments:preselection
               metricsRecorder:nil];
    mediator_.delegate = delegate_;
  }

  // Verifies that `tab_selection` is empty with valid `std::set` sentinels.
  void ExpectEmptyTabSelection(const ComposeboxTabSelection& tab_selection) {
    EXPECT_TRUE(tab_selection.selected_ids.empty());
    EXPECT_EQ(tab_selection.selected_ids.begin(),
              tab_selection.selected_ids.end());
    EXPECT_TRUE(tab_selection.cached_ids.empty());
    EXPECT_EQ(tab_selection.cached_ids.begin(), tab_selection.cached_ids.end());
  }

  web::WebTaskEnvironment task_environment_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_{&web_state_list_delegate_};
  FakeComposeboxMenuMediatorDelegate* delegate_ = nil;
  ComposeboxMenuMediator* mediator_ = nil;
};

// Tests that picking the current tab when `preselectedAttachments` is nil does
// not crash and notifies the delegate with the active tab selected.
TEST_F(ComposeboxMenuMediatorTest,
       ProcessCurrentTabWithoutPreselectionInsertsActiveTab) {
  web::WebStateID active_tab_id = AddActiveWebState();
  CreateMediatorWithPreselection(nil);

  [mediator_ handleItemPickedWithType:ComposeboxMenuItemType::kCurrentTab];

  EXPECT_EQ(1u, delegate_.didUpdateAttachmentsCount);
  ASSERT_NE(nil, delegate_.lastAttachments);
  std::set<web::WebStateID> expected_ids = {active_tab_id};
  EXPECT_EQ(expected_ids, delegate_.lastAttachments.tabSelection.selected_ids);
}

// Tests that picking the current tab when `preselectedAttachments` has an
// existing tab preserves it alongside the active tab.
TEST_F(ComposeboxMenuMediatorTest,
       ProcessCurrentTabWithPreselectionPreservesExistingTabs) {
  web::WebStateID active_tab_id = AddActiveWebState();
  web::WebStateID existing_tab_id = web::WebStateID::NewUnique();
  ComposeboxTabSelection initial_tabs;
  initial_tabs.selected_ids.insert(existing_tab_id);
  ComposeboxAttachmentSelection* preselection =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:initial_tabs
                                                           images:nil
                                                            files:nil
                                                       driveItems:nil];
  CreateMediatorWithPreselection(preselection);

  [mediator_ handleItemPickedWithType:ComposeboxMenuItemType::kCurrentTab];

  EXPECT_EQ(1u, delegate_.didUpdateAttachmentsCount);
  ASSERT_NE(nil, delegate_.lastAttachments);
  std::set<web::WebStateID> expected_ids = {existing_tab_id, active_tab_id};
  EXPECT_EQ(expected_ids, delegate_.lastAttachments.tabSelection.selected_ids);
}

// Tests that processing image items when `preselectedAttachments` is nil
// produces a valid empty `tabSelection`.
TEST_F(ComposeboxMenuMediatorTest,
       ProcessImageItemsWithoutPreselectionProducesValidEmptyTabSelection) {
  CreateMediatorWithPreselection(nil);
  ComposeboxPickerImageResult* image_result =
      [[ComposeboxPickerImageResult alloc]
          initWithImageProvider:[[NSItemProvider alloc] init]
                        assetID:@"asset-1"
                         source:ComposeboxInputItemSource::kGalleryPicker];

  [mediator_ processImageItems:@[ image_result ]];

  EXPECT_EQ(1u, delegate_.didUpdateAttachmentsCount);
  ASSERT_NE(nil, delegate_.lastAttachments);
  ExpectEmptyTabSelection(delegate_.lastAttachments.tabSelection);
  EXPECT_EQ(1u, delegate_.lastAttachments.images.count);
}

// Tests that processing file URLs when `preselectedAttachments` is nil produces
// a valid empty `tabSelection`.
TEST_F(ComposeboxMenuMediatorTest,
       ProcessFileURLsWithoutPreselectionProducesValidEmptyTabSelection) {
  CreateMediatorWithPreselection(nil);
  NSURL* file_url = [NSURL fileURLWithPath:@"/tmp/test.pdf"];

  [mediator_ processFileURLs:@[ file_url ]];

  EXPECT_EQ(1u, delegate_.didUpdateAttachmentsCount);
  ASSERT_NE(nil, delegate_.lastAttachments);
  ExpectEmptyTabSelection(delegate_.lastAttachments.tabSelection);
  EXPECT_EQ(1u, delegate_.lastAttachments.files.count);
}

// Tests that processing Drive items when `preselectedAttachments` is nil
// produces a valid empty `tabSelection`.
TEST_F(ComposeboxMenuMediatorTest,
       ProcessDriveItemsWithoutPreselectionProducesValidEmptyTabSelection) {
  CreateMediatorWithPreselection(nil);
  ComposeboxPickerDriveResult* drive_result =
      [[ComposeboxPickerDriveResult alloc] init];
  drive_result.identifier = @"drive-1";

  [mediator_ processDriveItems:@[ drive_result ]];

  EXPECT_EQ(1u, delegate_.didUpdateAttachmentsCount);
  ASSERT_NE(nil, delegate_.lastAttachments);
  ExpectEmptyTabSelection(delegate_.lastAttachments.tabSelection);
  EXPECT_EQ(1u, delegate_.lastAttachments.driveItems.count);
}

}  // namespace
