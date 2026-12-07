// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_coordinator.h"

#import <memory>
#import <utility>
#import <variant>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/strings/sys_string_conversions.h"
#import "components/collaboration/public/collaboration_controller_delegate.h"
#import "components/collaboration/public/collaboration_flow_entry_point.h"
#import "components/collaboration/public/collaboration_flow_type.h"
#import "components/collaboration/public/collaboration_service.h"
#import "components/strings/grit/components_strings.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/collaboration/model/collaboration_service_factory.h"
#import "ios/chrome/browser/collaboration/model/ios_collaboration_controller_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_mediator.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_action_type.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/tab_group_confirmation_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"

using collaboration::CollaborationControllerDelegate;
using collaboration::CollaborationServiceLeaveOrDeleteEntryPoint;
using collaboration::CreateControllerDelegateParamsFromProfile;
using collaboration::FlowType;
using collaboration::IOSCollaborationControllerDelegate;
using ResultCallback =
    collaboration::CollaborationControllerDelegate::ResultCallback;

@implementation TabGroupConfirmationCoordinator {
  // The action type that a tab group is going to take.
  TabGroupActionType _actionType;
  // The identifier of the target tab group.
  tab_groups::EitherGroupID _groupID;
  // The source view where the confirmation dialog anchors to.
  UIView* _sourceView;
  // Resolves and mutates the target tab group.
  TabGroupConfirmationMediator* _mediator;
  // The resolved title of the tab group, used in shared-group confirmation
  // messages.
  NSString* _tabGroupName;
  // The action sheet coordinator, if one is currently being shown.
  ActionSheetCoordinator* _actionSheetCoordinator;
  // Pending callback to inform `CollaborationService` of the user's choice for
  // a shared-group leave/delete flow.
  ResultCallback _leaveOrDeleteResultCallback;
  // Whether `-stop` has been called on this coordinator.
  BOOL _stopped;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                actionType:(TabGroupActionType)actionType
                                   groupID:(tab_groups::EitherGroupID)groupID
                                sourceView:(UIView*)sourceView {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _actionType = actionType;
    _groupID = std::move(groupID);
    _sourceView = sourceView;
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  ProfileIOS* profile = self.profile;
  _mediator = [[TabGroupConfirmationMediator alloc]
      initWithWebStateList:self.browser->GetWebStateList()
               browserList:BrowserListFactory::GetForProfile(profile)
       tabGroupSyncService:tab_groups::TabGroupSyncServiceFactory::
                               GetForProfile(profile)
                 incognito:profile->IsOffTheRecord()];

  switch (_actionType) {
    case TabGroupActionType::kUngroupTabGroup:
      // Ungroup keeps the group's tabs open without the group, so it needs the
      // group to be open locally, identified by its `TabGroupId`.
      CHECK(std::holds_alternative<tab_groups::TabGroupId>(_groupID));
      [[fallthrough]];
    case TabGroupActionType::kDeleteTabGroup:
      if (![_mediator hasGroupWithID:_groupID]) {
        [self completeWithConfirmed:NO];
        return;
      }
      [self showActionSheet];
      break;
    case TabGroupActionType::kLeaveSharedTabGroup:
    case TabGroupActionType::kDeleteSharedTabGroup:
      [self startLeaveOrDeleteSharedGroupFlow];
      break;
  }
}

- (void)stop {
  _stopped = YES;
  // Clear `completion` before dismissing so direct `-stop` calls from the
  // parent coordinator do not re-enter the completion block.
  self.completion = nil;
  [self dismissActionSheetCoordinator];
  [self runLeaveOrDeleteResultCallbackWithOutcome:
            CollaborationControllerDelegate::Outcome::kCancel];
  [_mediator disconnect];
  _mediator = nil;
}

#pragma mark - TabGroupConfirmationCommands

- (void)dismissTabGroupConfirmation {
  [self handleCancelAction];
}

#pragma mark - Private

// Starts the `CollaborationService` leave/delete flow for `_groupID`.
- (void)startLeaveOrDeleteSharedGroupFlow {
  _tabGroupName = [_mediator titleForGroupWithID:_groupID];
  collaboration::CollaborationService* collaborationService =
      collaboration::CollaborationServiceFactory::GetForProfile(self.profile);
  if (!_tabGroupName || !collaborationService) {
    [self completeWithConfirmed:NO];
    return;
  }

  __weak TabGroupConfirmationCoordinator* weakSelf = self;
  base::OnceCallback<void(ResultCallback)> confirmationCallback =
      base::BindOnce(
          [](TabGroupConfirmationCoordinator* strongSelf,
             ResultCallback resultCallback) {
            if (!strongSelf) {
              std::move(resultCallback)
                  .Run(CollaborationControllerDelegate::Outcome::kCancel);
              return;
            }
            [strongSelf handleLeaveOrDeleteConfirmationWithResultCallback:
                            std::move(resultCallback)];
          },
          weakSelf);

  std::unique_ptr<IOSCollaborationControllerDelegate> delegate =
      std::make_unique<IOSCollaborationControllerDelegate>(
          self.browser,
          CreateControllerDelegateParamsFromProfile(
              self.profile, self.baseViewController, FlowType::kLeaveOrDelete));
  delegate->SetLeaveOrDeleteConfirmationCallback(
      std::move(confirmationCallback));

  // If `CollaborationService` ends the flow without requesting confirmation
  // (e.g. sign-in cancelled or error), `completion` is not called and the
  // parent keeps this coordinator until it stops it.
  // TODO(crbug.com/545566706): Notify `completion` when the flow ends without
  // confirmation.
  collaborationService->StartLeaveOrDeleteFlow(
      std::move(delegate), _groupID,
      CollaborationServiceLeaveOrDeleteEntryPoint::kUnknown);
}

// Handles the `CollaborationService` callback requesting user confirmation.
- (void)handleLeaveOrDeleteConfirmationWithResultCallback:
    (ResultCallback)resultCallback {
  if (_stopped) {
    std::move(resultCallback)
        .Run(CollaborationControllerDelegate::Outcome::kCancel);
    return;
  }
  _leaveOrDeleteResultCallback = std::move(resultCallback);
  _tabGroupName = [_mediator titleForGroupWithID:_groupID];
  if (!_tabGroupName) {
    [self runLeaveOrDeleteResultCallbackWithOutcome:
              CollaborationControllerDelegate::Outcome::kCancel];
    [self completeWithConfirmed:NO];
    return;
  }
  [self showActionSheet];
}

// Presents the confirmation `ActionSheetCoordinator`.
- (void)showActionSheet {
  _actionSheetCoordinator = [[ActionSheetCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                           title:[self sheetTitle]
                         message:[self sheetMessage]
                            rect:_sourceView.bounds
                            view:_sourceView];
  _actionSheetCoordinator.popoverArrowDirection =
      UIPopoverArrowDirectionDown | UIPopoverArrowDirectionUp;
  // Accessing `alertController` creates it, so it must be done after the
  // style and the popover arrow direction are set.
  _actionSheetCoordinator.alertController.view.accessibilityIdentifier =
      kTabGroupConfirmationDialogIdentifier;

  __weak TabGroupConfirmationCoordinator* weakSelf = self;
  [_actionSheetCoordinator addItemWithTitle:[self primaryItemTitle]
                                     action:^{
                                       [weakSelf handlePrimaryAction];
                                     }
                                      style:UIAlertActionStyleDestructive];
  [_actionSheetCoordinator addItemWithTitle:l10n_util::GetNSString(IDS_CANCEL)
                                     action:^{
                                       [weakSelf handleCancelAction];
                                     }
                                      style:UIAlertActionStyleCancel];
  [_actionSheetCoordinator start];
}

// Executes the confirmed action and finishes the coordinator.
- (void)handlePrimaryAction {
  [self dismissActionSheetCoordinator];

  // Capture `completion` before mutating the `WebStateList` so a synchronous
  // observer that calls `-stop` does not swallow the completion callback.
  TabGroupConfirmationCompletionBlock completion = self.completion;
  self.completion = nil;
  // Retain the mediator, as a synchronous `-stop` would otherwise release it
  // while it is mutating the `WebStateList`.
  TabGroupConfirmationMediator* mediator = _mediator;

  BOOL executed = NO;
  switch (_actionType) {
    case TabGroupActionType::kUngroupTabGroup:
      executed = [mediator
          ungroupGroupWithID:std::get<tab_groups::TabGroupId>(_groupID)];
      break;
    case TabGroupActionType::kDeleteTabGroup:
      executed = [mediator deleteGroupWithID:_groupID];
      break;
    case TabGroupActionType::kLeaveSharedTabGroup:
    case TabGroupActionType::kDeleteSharedTabGroup:
      executed = _leaveOrDeleteResultCallback ? YES : NO;
      [self runLeaveOrDeleteResultCallbackWithOutcome:
                CollaborationControllerDelegate::Outcome::kSuccess];
      break;
  }

  if (completion) {
    completion(executed);
  }
}

// Cancels the confirmation flow and notifies `completion`.
- (void)handleCancelAction {
  [self dismissActionSheetCoordinator];
  [self runLeaveOrDeleteResultCallbackWithOutcome:
            CollaborationControllerDelegate::Outcome::kCancel];
  [self completeWithConfirmed:NO];
}

// Invokes and clears `_leaveOrDeleteResultCallback` with `outcome` if pending.
- (void)runLeaveOrDeleteResultCallbackWithOutcome:
    (CollaborationControllerDelegate::Outcome)outcome {
  if (_leaveOrDeleteResultCallback) {
    std::move(_leaveOrDeleteResultCallback).Run(outcome);
  }
}

// Invokes and clears `self.completion` with `confirmed`.
- (void)completeWithConfirmed:(BOOL)confirmed {
  TabGroupConfirmationCompletionBlock completion = self.completion;
  self.completion = nil;
  if (completion) {
    completion(confirmed);
  }
}

// Stops the action sheet coordinator currently shown and nullifies the
// instance.
- (void)dismissActionSheetCoordinator {
  [_actionSheetCoordinator stop];
  _actionSheetCoordinator = nil;
}

// Returns a string used in the first item of the action sheet.
- (NSString*)primaryItemTitle {
  switch (_actionType) {
    case TabGroupActionType::kUngroupTabGroup:
      return l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_UNGROUP);
    case TabGroupActionType::kDeleteTabGroup:
      return l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP);
    case TabGroupActionType::kLeaveSharedTabGroup:
      return l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP);
    case TabGroupActionType::kDeleteSharedTabGroup:
      return l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP);
  }
}

// Returns a string used in the action sheet as a title.
- (NSString*)sheetTitle {
  switch (_actionType) {
    case TabGroupActionType::kUngroupTabGroup:
      return l10n_util::GetNSString(
          IDS_IOS_TAB_GROUP_CONFIRMATION_UNGROUP_TITLE);
    case TabGroupActionType::kDeleteTabGroup:
      return l10n_util::GetNSString(
          IDS_IOS_TAB_GROUP_CONFIRMATION_DELETE_TITLE);
    case TabGroupActionType::kLeaveSharedTabGroup:
      return l10n_util::GetNSString(
          IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_LEAVE_TITLE);
    case TabGroupActionType::kDeleteSharedTabGroup:
      return l10n_util::GetNSString(
          IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_DELETE_TITLE);
  }
}

// Returns a string used in the action sheet as a message.
- (NSString*)sheetMessage {
  // Show a user's email in the message if it's not incognito and a user is
  // signed in.
  NSString* userEmail = nil;
  if (!self.profile->IsOffTheRecord()) {
    AuthenticationService* authenticationService =
        AuthenticationServiceFactory::GetForProfile(self.profile);
    id<SystemIdentity> identity = authenticationService->GetPrimaryIdentity();
    userEmail = identity.userEmail;
  }

  switch (_actionType) {
    case TabGroupActionType::kUngroupTabGroup:
      if (userEmail) {
        return l10n_util::GetNSStringF(
            IDS_IOS_TAB_GROUP_CONFIRMATION_UNGROUP_MESSAGE_WITH_EMAIL,
            base::SysNSStringToUTF16(userEmail));
      } else {
        return l10n_util::GetNSString(
            IDS_IOS_TAB_GROUP_CONFIRMATION_UNGROUP_MESSAGE_WITHOUT_EMAIL);
      }
    case TabGroupActionType::kDeleteTabGroup:
      if (userEmail) {
        return l10n_util::GetNSStringF(
            IDS_IOS_TAB_GROUP_CONFIRMATION_DELETE_MESSAGE_WITH_EMAIL,
            base::SysNSStringToUTF16(userEmail));
      } else {
        return l10n_util::GetNSString(
            IDS_IOS_TAB_GROUP_CONFIRMATION_DELETE_MESSAGE_WITHOUT_EMAIL);
      }
    case TabGroupActionType::kLeaveSharedTabGroup: {
      CHECK(_tabGroupName);
      return l10n_util::GetNSStringF(
          IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_LEAVE_MESSAGE,
          base::SysNSStringToUTF16(_tabGroupName));
    }
    case TabGroupActionType::kDeleteSharedTabGroup: {
      CHECK(_tabGroupName);
      return l10n_util::GetNSStringF(
          IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_DELETE_MESSAGE,
          base::SysNSStringToUTF16(_tabGroupName));
    }
  }
}

@end
