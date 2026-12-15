// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"

#import "base/check.h"
#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_item.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the SF symbols in chips and labeled items.
constexpr CGFloat kIconSize = 16.0;

// Point size of the header button symbols.
constexpr CGFloat kHeaderButtonPointSize = 14.0;

// Accessibility label of the header pause button.
// TODO(crbug.com/573515833): Localize the string.
NSString* const kPauseButtonTitle = @"Pause";

// Title of the minimized header while the user takes over the task.
// TODO(crbug.com/573515833): Localize the string.
NSString* const kTakingOverStatus = @"You're taking over";

// Title of the worklog step shown when the user paused the task.
// TODO(crbug.com/573515833): Localize the string.
NSString* const kTaskPausedTitle = @"Task paused";

// Returns the header button pausing the task.
IntelligenceHeaderItem* PauseHeaderItem() {
  // The mocks use the stop symbol for the pause button.
  return [IntelligenceHeaderItem
           itemWithIdentifier:kActuationHeaderPauseItemIdentifier
                         icon:SymbolWithPointSize(SymbolStopFill,
                                                  kHeaderButtonPointSize)
                        title:kPauseButtonTitle
      accessibilityIdentifier:
          kActuationHeaderPauseButtonAccessibilityIdentifier];
}

// Returns the header button revealing the pending intervention, which is hidden
// while the header is minimized.
IntelligenceHeaderItem* ViewHeaderItem() {
  return [IntelligenceHeaderItem
      callToActionWithIdentifier:kActuationHeaderViewItemIdentifier
                           title:l10n_util::GetNSString(
                                     IDS_IOS_ACTOR_HEADER_VIEW_BUTTON)
         accessibilityIdentifier:
             kActuationHeaderViewButtonAccessibilityIdentifier];
}

// Returns the header button triggering `action` of the pending intervention
// from the minimized header, which hides the intervention.
IntelligenceHeaderItem* InterventionActionHeaderItem(
    ActuationInterventionAction* action) {
  return [IntelligenceHeaderItem
      callToActionWithIdentifier:
          kActuationHeaderInterventionActionItemIdentifier
                           title:action.shortTitle
         accessibilityIdentifier:
             kActuationHeaderInterventionActionButtonAccessibilityIdentifier];
}

// Returns the primary header button for `task_state`: a pausable task shows
// pause, and any other task shows stop.
IntelligenceHeaderItem* PrimaryHeaderItem(actor::ActorTaskState task_state) {
  switch (task_state) {
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
    case actor::ActorTaskState::kWaitingOnUser:
      return PauseHeaderItem();
    case actor::ActorTaskState::kPausedByActor:
    case actor::ActorTaskState::kPausedByUser:
    case actor::ActorTaskState::kCancelled:
    case actor::ActorTaskState::kFinished:
    case actor::ActorTaskState::kFailed:
      return ActuationHeaderCloseItem();
  }
}

// Returns header content with the `status` message above `task_title`, and
// optional `secondary_items` before `primary_item`.
ActuationHeaderContent* ContentWithStatus(
    NSString* status,
    NSString* task_title,
    IntelligenceHeaderItem* primary_item,
    NSArray<IntelligenceHeaderItem*>* secondary_items = nil) {
  return [[ActuationHeaderContent alloc] initWithTitle:status
                                              subtitle:task_title
                                           primaryItem:primary_item
                                        secondaryItems:secondary_items];
}

// Returns header content with the status message of `message_id` above
// `task_title`, and optional `secondary_items` before `primary_item`.
ActuationHeaderContent* ContentWithStatus(
    int message_id,
    NSString* task_title,
    IntelligenceHeaderItem* primary_item,
    NSArray<IntelligenceHeaderItem*>* secondary_items = nil) {
  return ContentWithStatus(l10n_util::GetNSString(message_id), task_title,
                           primary_item, secondary_items);
}

// Returns the header content for the minimized display mode.
ActuationHeaderContent* MinimizedHeaderContent(
    NSString* task_title,
    actor::ActorTaskState task_state,
    NSString* current_step,
    IntelligenceHeaderItem* primary_item) {
  switch (task_state) {
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
    case actor::ActorTaskState::kPausedByUser:
      // TODO(crbug.com/571141885): Show a placeholder subtitle for the `kInit`
      // state, since at that point we don't have a task update yet.
      return [[ActuationHeaderContent alloc] initWithTitle:task_title
                                                  subtitle:current_step
                                               primaryItem:primary_item];
    // The actor only pauses itself while the user takes over.
    case actor::ActorTaskState::kPausedByActor:
      return ContentWithStatus(kTakingOverStatus, task_title, primary_item);
    case actor::ActorTaskState::kWaitingOnUser:
      return ContentWithStatus(IDS_IOS_ACTOR_HEADER_INPUT_NEEDED, task_title,
                               primary_item, @[ ViewHeaderItem() ]);
    case actor::ActorTaskState::kFinished:
      return ContentWithStatus(IDS_IOS_ACTOR_HEADER_TASK_DONE, task_title,
                               primary_item);
    // `kCancelled` covers stops without a completion or failure outcome, e.g.
    // by the user.
    case actor::ActorTaskState::kCancelled:
      return ContentWithStatus(IDS_IOS_ACTOR_HEADER_TASK_STOPPED, task_title,
                               primary_item);
    case actor::ActorTaskState::kFailed:
      return ContentWithStatus(IDS_IOS_ACTOR_HEADER_TASK_FAILED, task_title,
                               primary_item);
  }
}

}  // namespace

ActuationWorklogChip* ActuationWorklogChipForToolType(
    std::optional<actor::ToolType> tool_type) {
  if (!tool_type) {
    return nil;
  }
  switch (*tool_type) {
    case actor::ToolType::kClick:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_CLICKING)
                  icon:SymbolWithPointSize(SymbolCursorArrowRays, kIconSize)];
    case actor::ToolType::kType:
    case actor::ToolType::kAttemptFormFilling:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_CHIP_TYPING)
                  icon:SymbolWithPointSize(SymbolKeyboard, kIconSize)];
    case actor::ToolType::kScroll:
    case actor::ToolType::kScrollTo:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_SCROLLING)
                  icon:SymbolWithPointSize(SymbolCursorArrowMotionLines,
                                           kIconSize)];
    case actor::ToolType::kAttemptLogin:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_FILLING_PASSWORD)
                  icon:SymbolWithPointSize(SymbolKey, kIconSize)];
    case actor::ToolType::kNavigate:
    case actor::ToolType::kBack:
    case actor::ToolType::kForward:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_NAVIGATING)
                  icon:SymbolWithPointSize(SymbolGlobe, kIconSize)];
    case actor::ToolType::kWait:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_WAITING)
                  icon:SymbolWithPointSize(SymbolHourglass, kIconSize)];
    case actor::ToolType::kWaitZeroDuration:
    case actor::ToolType::kUnknown:
      return nil;
    case actor::ToolType::kSelect:
    case actor::ToolType::kDragAndRelease:
    case actor::ToolType::kCloseTab:
    case actor::ToolType::kCreateTab:
    case actor::ToolType::kActivateTab:
      return [[ActuationWorklogChip alloc]
          initWithText:l10n_util::GetNSString(
                           IDS_IOS_ACTOR_WORKLOG_CHIP_DEFAULT)
                  icon:SymbolWithPointSize(SymbolCursorArrow, kIconSize)];
  }
}

IntelligenceHeaderItem* ActuationHeaderCloseItem() {
  return [IntelligenceHeaderItem
           itemWithIdentifier:kActuationHeaderCloseItemIdentifier
                         icon:SymbolWithPointSize(SymbolXMark,
                                                  kHeaderButtonPointSize)
                        title:l10n_util::GetNSString(IDS_CLOSE)
      accessibilityIdentifier:
          kActuationHeaderCloseButtonAccessibilityIdentifier];
}

ActuationHeaderContentVariants* ActuationHeaderContentVariantsForTask(
    NSString* task_title,
    actor::ActorTaskState task_state,
    NSString* current_step,
    ActuationInterventionAction* intervention_action) {
  IntelligenceHeaderItem* primary_item = PrimaryHeaderItem(task_state);
  ActuationHeaderContent* default_content =
      [[ActuationHeaderContent alloc] initWithTitle:task_title
                                           subtitle:nil
                                        primaryItem:primary_item];
  ActuationHeaderContent* minimized_content = MinimizedHeaderContent(
      task_title, task_state, current_step, primary_item);
  if (intervention_action) {
    // The intervention's own action replaces any button revealing it.
    minimized_content = [[ActuationHeaderContent alloc]
             initWithTitle:minimized_content.title
                  subtitle:minimized_content.subtitle
               primaryItem:primary_item
            secondaryItems:@[ InterventionActionHeaderItem(
                               intervention_action) ]
        interventionAction:intervention_action];
  }
  return [[ActuationHeaderContentVariants alloc]
      initWithMinimizedContent:minimized_content
                compactContent:default_content
               expandedContent:default_content];
}

ActuationWorklogItem* ActuationWorklogItemForClarification(NSString* title,
                                                           NSString* question) {
  CHECK(question.length);
  return [ActuationWorklogItem
      labeledFreeformItemWithTitle:title
                              text:question
                              icon:SymbolWithPointSize(SymbolExclamationMark,
                                                       kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForUserResponse(NSString* response) {
  CHECK(response.length);
  return [ActuationWorklogItem
      labeledItemWithTitle:l10n_util::GetNSString(
                               IDS_IOS_ACTOR_WORKLOG_USER_RESPONDED_TITLE)
                  subtitle:l10n_util::GetNSStringF(
                               IDS_IOS_ACTOR_WORKLOG_USER_RESPONSE,
                               base::SysNSStringToUTF16(response))
                      icon:SymbolWithPointSize(SymbolEllipsisMessage,
                                               kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForTaskContinues() {
  return [ActuationWorklogItem
      labeledItemWithTitle:l10n_util::GetNSString(
                               IDS_IOS_ACTOR_WORKLOG_TASK_CONTINUES)
                  subtitle:nil
                      icon:SymbolWithPointSize(SymbolPlayFill, kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForTaskPaused() {
  // Reuses the stop symbol, like the header pause button.
  return [ActuationWorklogItem
      labeledItemWithTitle:kTaskPausedTitle
                  subtitle:nil
                      icon:SymbolWithPointSize(SymbolStopFill, kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForTaskEnded() {
  return [ActuationWorklogItem
      labeledItemWithTitle:l10n_util::GetNSString(
                               IDS_IOS_ACTOR_WORKLOG_TASK_ENDED)
                  subtitle:nil
                      icon:SymbolWithPointSize(SymbolStopFill, kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForTaskDone() {
  return [ActuationWorklogItem
      labeledItemWithTitle:l10n_util::GetNSString(
                               IDS_IOS_ACTOR_WORKLOG_TASK_DONE)
                  subtitle:nil
                      icon:SymbolWithPointSize(SymbolCheckmark, kIconSize)];
}

ActuationWorklogItem* ActuationWorklogItemForTaskFailed(NSString* explanation) {
  CHECK(explanation.length);
  return [ActuationWorklogItem
      labeledItemWithTitle:l10n_util::GetNSString(
                               IDS_IOS_ACTOR_WORKLOG_TASK_FAILED_TITLE)
                  subtitle:explanation
                      icon:SymbolWithPointSize(SymbolExclamationMark,
                                               kIconSize)];
}
