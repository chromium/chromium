// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/badges/ui_bundled/badge_mediator.h"

#import <map>
#import <optional>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/not_fatal_until.h"
#import "base/scoped_observation.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_button.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_button_factory.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_consumer.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_item.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_tappable_item.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_type.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_type_util.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_item_type.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper.h"
#import "ios/chrome/browser/infobars/model/badge_state.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper_delegate.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/infobar_metrics_recorder.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/infobars/model/overlays/default_infobar_overlay_request_factory.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_util.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/badge/model/badge_type.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_configuration.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter_observer_bridge.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper_observer_bridge.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper_observer_bridge.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/list_model/list_model.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/web_state_observer_bridge.h"

namespace {
// Histogram name for when an overflow badge was tapped.
const char kInfobarOverflowBadgeTappedUserAction[] =
    "MobileMessagesOverflowBadgeTapped";
// Histogram name for when the overflow badge is shown
const char kInfobarOverflowBadgeShownUserAction[] =
    "MobileMessagesOverflowBadgeShown";

// Helper method to determine if the `infobarType` is supported in Reader
// Mode.
bool IsInfobarTypeSupportedInReaderMode(InfobarType infobarType) {
  switch (infobarType) {
    case InfobarType::kInfobarTypePermissions:
      return true;
    case InfobarType::kInfobarTypeReaderMode:
    case InfobarType::kInfobarTypeConfirm:
    case InfobarType::kInfobarTypePasswordSave:
    case InfobarType::kInfobarTypePasswordUpdate:
    case InfobarType::kInfobarTypeSaveCard:
    case InfobarType::kInfobarTypeTranslate:
    case InfobarType::kInfobarTypeSaveAutofillAddressProfile:
    case InfobarType::kInfobarTypeTailoredSecurityService:
    case InfobarType::kInfobarTypeSyncError:
    case InfobarType::kInfobarTypeEnhancedSafeBrowsing:
    case InfobarType::kInfobarTypeSignin:
    case InfobarType::kInfobarTypeCollaborationGroup:
    case InfobarType::kInfobarTypeCollaborationOutOfDate:
    case InfobarType::kInfobarTypeSaveCvc:
    case InfobarType::kInfobarTypeContextualCue:
      return IsPageActionMenuEnabled();
    case InfobarType::kInfobarTypeAutofillAiSaveEntity:
      // This infobar is not supported in reader mode since forms are not shown
      // in reader mode, so the user shouldn't be able to submit a form.
      return false;
  }
}

// Helper method to convert a `BadgeType` to a `LocationBarBadgeType. Serves as
// a strict switch case to ensure that there's parity between both types.
LocationBarBadgeType LocationBarBadgeTypeFromBadgeType(BadgeType badgeType) {
  switch (badgeType) {
    case BadgeType::kBadgeTypePasswordSave:
      return LocationBarBadgeType::kPasswordSave;
    case BadgeType::kBadgeTypePasswordUpdate:
      return LocationBarBadgeType::kPasswordUpdate;
    case BadgeType::kBadgeTypeTranslate:
      return LocationBarBadgeType::kTranslate;
    case BadgeType::kBadgeTypeSaveCard:
      return LocationBarBadgeType::kSaveCard;
    case BadgeType::kBadgeTypePermissionsCamera:
      return LocationBarBadgeType::kPermissionsCamera;
    case BadgeType::kBadgeTypePermissionsMicrophone:
      return LocationBarBadgeType::kPermissionsMicrophone;
    case BadgeType::kBadgeTypePermissionsCameraBlocked:
      return LocationBarBadgeType::kPermissionsCameraBlocked;
    case BadgeType::kBadgeTypePermissionsMicrophoneBlocked:
      return LocationBarBadgeType::kPermissionsMicrophoneBlocked;
    case BadgeType::kBadgeTypeSaveAddressProfile:
      return LocationBarBadgeType::kSaveAddressProfile;
    case BadgeType::kBadgeTypeOverflow:
      return LocationBarBadgeType::kOverflow;
    case BadgeType::kBadgeTypeReaderMode:
      return LocationBarBadgeType::kReaderMode;
    // Incognito badge is handled separately.
    case BadgeType::kBadgeTypeIncognito:
    case BadgeType::kBadgeTypeNone:
      return LocationBarBadgeType::kNone;
  }
}

// Returns true if `badges` contains a blocked-permission badge.
bool HasBlockedPermissionsBadge(NSArray<id<BadgeItem>>* badges) {
  for (id<BadgeItem> item in badges) {
    if (IsBlockedPermissionsBadgeType(item.badgeType)) {
      return true;
    }
  }
  return false;
}

// Creates a `BadgeTappableItem` for `badge_type` with `badge_state`. Clears
// `BadgeStateAccepted` on blocked-permission badges because camera and
// microphone share one `kInfobarTypePermissions` infobar, so
// `BadgeStateAccepted` can be set when the other permission is allowed.
BadgeTappableItem* CreateBadgeItem(BadgeType badge_type,
                                   BadgeState badge_state) {
  BadgeTappableItem* item =
      [[BadgeTappableItem alloc] initWithBadgeType:badge_type];
  if (IsBlockedPermissionsBadgeType(badge_type)) {
    badge_state &= ~BadgeStateAccepted;
  }
  item.badgeState = badge_state;
  return item;
}

// Returns true if `permission` is recorded as denied on `tab_helper`.
// Relies on `RecordExplicitlyBlockedPermissions` gating insertions on
// `IsBlockedPermissionsBadgeEnabled()` to avoid unnecessary Finch exposure.
bool IsPermissionDenied(PermissionsTabHelper* tab_helper,
                        web::Permission permission) {
  return tab_helper && tab_helper->denied_permissions().contains(permission);
}

// Appends active or blocked camera and microphone badge items for `web_state`
// to `badges` for multi-badge display under the Page Action Menu.
void AppendPermissionBadges(web::WebState* web_state,
                            BadgeState badge_state,
                            NSMutableArray<id<BadgeItem>>* badges) {
  CHECK(web_state);
  struct PermissionBadgeMapping {
    web::Permission permission;
    BadgeType allowed_type;
    BadgeType blocked_type;
  };
  static constexpr PermissionBadgeMapping kMappings[] = {
      {web::PermissionCamera, kBadgeTypePermissionsCamera,
       kBadgeTypePermissionsCameraBlocked},
      {web::PermissionMicrophone, kBadgeTypePermissionsMicrophone,
       kBadgeTypePermissionsMicrophoneBlocked},
  };
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(web_state);
  for (const PermissionBadgeMapping& mapping : kMappings) {
    const bool denied = IsPermissionDenied(tab_helper, mapping.permission);
    if (!denied && web_state->GetStateForPermission(mapping.permission) !=
                       web::PermissionStateAllowed) {
      continue;
    }
    [badges addObject:CreateBadgeItem(
                          denied ? mapping.blocked_type : mapping.allowed_type,
                          badge_state)];
  }
}

// Returns up to two badges for multi-badge display (first badge plus overflow
// when `badges` has more than two items). If `did_overflow` is non-null, sets
// it to true when the overflow badge was appended.
NSArray<id<BadgeItem>>* BadgesForMultiBadgeDisplay(
    NSArray<id<BadgeItem>>* badges,
    bool* did_overflow) {
  const bool overflow = badges.count > 2;
  if (did_overflow) {
    *did_overflow = overflow;
  }
  if (!overflow) {
    return [badges copy];
  }
  id<BadgeItem> overflow_badge =
      [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeOverflow];
  return @[ badges[0], overflow_badge ];
}

using BadgeSnapshot = std::vector<std::pair<BadgeType, BadgeState>>;

// Returns a value snapshot of `badges` for skipping duplicate refreshes.
BadgeSnapshot CreateBadgeSnapshot(NSArray<id<BadgeItem>>* badges) {
  BadgeSnapshot snapshot;
  snapshot.reserve(badges.count);
  for (id<BadgeItem> item in badges) {
    snapshot.emplace_back(item.badgeType, item.badgeState);
  }
  return snapshot;
}

}  // namespace

@interface BadgeMediator () <CRWWebStateObserver,
                             InfobarBadgeTabHelperDelegate,
                             OverlayPresenterObserving,
                             PermissionsTabHelperObserving,
                             ReaderModeTabHelperObserving,
                             WebStateListObserving> {
  std::unique_ptr<OverlayPresenterObserver> _overlayPresenterObserver;
  std::unique_ptr<ReaderModeTabHelperObserverBridge> _readerModeObserver;
  std::unique_ptr<WebStateListObserver> _webStateListObserver;
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
}

// The WebStateList that this mediator listens for any changes on the active web
// state.
@property(nonatomic, readonly) WebStateList* webStateList;

// The WebStateList's active WebState.
@property(nonatomic, assign) web::WebState* webState;

// The active WebState's badge tab helper.
@property(nonatomic, readonly) InfobarBadgeTabHelper* badgeTabHelper;

// The infobar banner OverlayPresenter.
@property(nonatomic, readonly) OverlayPresenter* overlayPresenter;

// Array of all available badges.
@property(nonatomic, strong, readonly) NSArray<id<BadgeItem>>* badges;

// The correct badge type for permissions infobar.
@property(nonatomic, assign, readonly) BadgeType permissionsBadgeType;

@end

@implementation BadgeMediator {
  // Factory for badge buttons. Used to send badge updates to Location Bar
  // Badge.
  BadgeButtonFactory* _badgeButtonFactory;

  raw_ptr<WebStateList> _webStateList;
  raw_ptr<web::WebState> _webState;
  raw_ptr<OverlayPresenter> _overlayPresenter;
  // `_permissionsObserver` must be declared before `_permissionsObservation` so
  // it outlives the observation holding a raw pointer to it.
  std::unique_ptr<PermissionsTabHelperObserverBridge> _permissionsObserver;
  std::unique_ptr<base::ScopedObservation<PermissionsTabHelper,
                                          PermissionsTabHelper::Observer>>
      _permissionsObservation;
  // Last `(BadgeType, BadgeState)` snapshot emitted by
  // `-updateBadgesShownForWebState:`, used to skip duplicate refreshes in
  // `-permissionsTabHelperDidChangeDeniedPermissions:`.
  std::optional<BadgeSnapshot> _lastBadgeSnapshot;
}

- (instancetype)initWithWebStateList:(WebStateList*)webStateList
                    overlayPresenter:(OverlayPresenter*)overlayPresenter {
  self = [super init];
  if (self) {
    // Set up the OverlayPresenterObserver for the infobar banner presentation.
    _overlayPresenterObserver =
        std::make_unique<OverlayPresenterObserverBridge>(self);
    _overlayPresenter = overlayPresenter;
    _overlayPresenter->AddObserver(_overlayPresenterObserver.get());
    // Set up the WebStateList and its observer.
    _webStateList = webStateList;
    _webState = _webStateList->GetActiveWebState();

    _permissionsObserver =
        std::make_unique<PermissionsTabHelperObserverBridge>(self);
    _permissionsObservation = std::make_unique<base::ScopedObservation<
        PermissionsTabHelper, PermissionsTabHelper::Observer>>(
        _permissionsObserver.get());
    _readerModeObserver =
        std::make_unique<ReaderModeTabHelperObserverBridge>(self);
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _webStateList->AddObserver(_webStateListObserver.get());
    _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);

    if (_webState) {
      if (PermissionsTabHelper* permissionsTabHelper =
              PermissionsTabHelper::FromWebState(_webState)) {
        _permissionsObservation->Observe(permissionsTabHelper);
      }
      if (ReaderModeTabHelper* readerModeTabHelper =
              ReaderModeTabHelper::FromWebState(_webState)) {
        readerModeTabHelper->AddObserver(_readerModeObserver.get());
      }
      _webState->AddObserver(_webStateObserver.get());
    }
    _badgeButtonFactory = [[BadgeButtonFactory alloc] init];
  }
  return self;
}

- (void)dealloc {
  // `-disconnect` must be called before deallocation.
  DCHECK(!_webStateList);
}

- (void)disconnect {
  _lastBadgeSnapshot.reset();
  self.consumer = nil;
  // `-disconnectWebState` sets `self.webState = nullptr`, which resets
  // `_permissionsObservation`, so reset the observation only afterward and
  // reset `_permissionsObserver` last (reverse order of creation).
  [self disconnectWebState];
  _permissionsObservation.reset();
  _permissionsObserver.reset();
  [self disconnectWebStateList];
  [self disconnectOverlayPresenter];
}

#pragma mark - Disconnect helpers

- (void)disconnectWebState {
  if (self.webState) {
    if (ReaderModeTabHelper* readerModeTabHelper =
            ReaderModeTabHelper::FromWebState(self.webState)) {
      readerModeTabHelper->RemoveObserver(_readerModeObserver.get());
    }
    self.webState = nullptr;
    _webStateObserver = nullptr;
  }
}

- (void)disconnectWebStateList {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver = nullptr;
    _webStateList = nullptr;
  }
}

- (void)disconnectOverlayPresenter {
  if (_overlayPresenter) {
    _overlayPresenter->RemoveObserver(_overlayPresenterObserver.get());
    _overlayPresenterObserver = nullptr;
    _overlayPresenter = nullptr;
  }
}

#pragma mark - Accessors

- (WebStateList*)webStateList {
  return _webStateList.get();
}

- (OverlayPresenter*)overlayPresenter {
  return _overlayPresenter.get();
}

- (void)setActive:(BOOL)active {
  if (_active == active) {
    return;
  }
  _active = active;
  if (active) {
    if (self.badgeTabHelper) {
      self.badgeTabHelper->SetDelegate(self);
      [self updateBadgesShownForWebState:self.webState];
    }
  }
}

- (NSArray<id<BadgeItem>>*)badges {
  if (!self.badgeTabHelper) {
    return [NSArray array];
  }

  NSMutableArray<id<BadgeItem>>* badges = [NSMutableArray array];

  // If Reader Mode is active, only show camera and microphone permissions
  // badges.
  BOOL isReaderModeActive = NO;
  if (self.webState) {
    ReaderModeTabHelper* readerModeTabHelper =
        ReaderModeTabHelper::FromWebState(self.webState);
    if (readerModeTabHelper && readerModeTabHelper->IsActive()) {
      isReaderModeActive = YES;
    }
  }

  std::map<InfobarType, BadgeState> badgeStatesForInfobarType =
      self.badgeTabHelper->GetInfobarBadgeStates();
  for (auto& infobarTypeBadgeStatePair : badgeStatesForInfobarType) {
    if (isReaderModeActive &&
        !IsInfobarTypeSupportedInReaderMode(infobarTypeBadgeStatePair.first)) {
      continue;
    }
    BadgeType badgeType =
        BadgeTypeForInfobarType(infobarTypeBadgeStatePair.first);
    // TODO(crbug.com/569998074): Remove this translate badge filtering logic
    // when migrating to LocationBarBadgeViewController.
    if (IsPageActionMenuEnabled()) {
      BadgeState badgeState = infobarTypeBadgeStatePair.second;
      if (badgeType == kBadgeTypeTranslate &&
          !(badgeState & BadgeStateAccepted)) {
        continue;
      }
    }
    // Update BadgeType for permissions to align with current permission states
    // of the web state.
    if (infobarTypeBadgeStatePair.first ==
        InfobarType::kInfobarTypePermissions) {
      // TODO(crbug.com/584804875): Migrate to `LocationBarBadge`.
      if (web::WebState* webState = self.webState;
          webState && IsPageActionMenuEnabled()) {
        AppendPermissionBadges(webState, infobarTypeBadgeStatePair.second,
                               badges);
        continue;
      } else {
        // Fallback to original behavior when the Page Action Menu is disabled.
        badgeType = self.permissionsBadgeType;
      }
    }

    // Add badge at the front of the list if it is the Reader mode badge.
    if (badgeType == kBadgeTypeReaderMode) {
      BadgeTappableItem* readerModeItem =
          [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeReaderMode];
      readerModeItem.badgeState = infobarTypeBadgeStatePair.second;
      [badges insertObject:readerModeItem atIndex:0];
      continue;
    }

    [badges
        addObject:CreateBadgeItem(badgeType, infobarTypeBadgeStatePair.second)];
  }
  return badges;
}

- (void)setConsumer:(id<BadgeConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  [self updateConsumer];
}

- (web::WebState*)webState {
  return _webState.get();
}

- (void)setWebState:(web::WebState*)webState {
  if (_webState == webState) {
    return;
  }
  if (_webState) {
    if (self.active) {
      InfobarBadgeTabHelper::FromWebState(_webState)->SetDelegate(nil);
    }
    _permissionsObservation->Reset();
    if (ReaderModeTabHelper* readerModeTabHelper =
            ReaderModeTabHelper::FromWebState(_webState)) {
      readerModeTabHelper->RemoveObserver(_readerModeObserver.get());
    }
    _webState->RemoveObserver(_webStateObserver.get());
  }
  _webState = webState;
  if (_webState) {
    if (self.active) {
      InfobarBadgeTabHelper::FromWebState(_webState)->SetDelegate(self);
    }
    if (PermissionsTabHelper* permissionsTabHelper =
            PermissionsTabHelper::FromWebState(_webState)) {
      _permissionsObservation->Observe(permissionsTabHelper);
    }
    if (ReaderModeTabHelper* readerModeTabHelper =
            ReaderModeTabHelper::FromWebState(_webState)) {
      readerModeTabHelper->AddObserver(_readerModeObserver.get());
    }
    _webState->AddObserver(_webStateObserver.get());
  }
  [self updateConsumer];
}

- (InfobarBadgeTabHelper*)badgeTabHelper {
  return self.webState ? InfobarBadgeTabHelper::FromWebState(self.webState)
                       : nullptr;
}

- (BadgeType)permissionsBadgeType {
  web::WebState* webState = self.webState;
  CHECK(webState);
  PermissionsTabHelper* tabHelper =
      PermissionsTabHelper::FromWebState(webState);
  // Blocked permissions take precedence over active ones (matching Desktop;
  // iOS still displays its own status-bar indicator for active capture).
  if (IsPermissionDenied(tabHelper, web::PermissionCamera)) {
    return kBadgeTypePermissionsCameraBlocked;
  }
  if (IsPermissionDenied(tabHelper, web::PermissionMicrophone)) {
    return kBadgeTypePermissionsMicrophoneBlocked;
  }
  NSDictionary<NSNumber*, NSNumber*>* permissionStates =
      webState->GetStatesForAllPermissions();
  return permissionStates[@(web::PermissionMicrophone)].unsignedIntValue >
                 permissionStates[@(web::PermissionCamera)].unsignedIntValue
             ? kBadgeTypePermissionsMicrophone
             : kBadgeTypePermissionsCamera;
}

#pragma mark - Accessor helpers

// Updates the consumer for the current active WebState.
- (void)updateConsumer {
  _lastBadgeSnapshot.reset();
  id<BadgeConsumer> consumer = self.consumer;
  if (!consumer) {
    return;
  }
  NSArray<id<BadgeItem>>* badges = self.badges;

  // TODO(crbug.com/598280903): Consider preserving multi-badge display for all
  // badges when `IsPageActionMenuEnabled()` is true and
  // `!IsLocationBarBadgeMigrationEnabled()`, removing the
  // `HasBlockedPermissionsBadge` gate.
  if (HasBlockedPermissionsBadge(badges) && IsPageActionMenuEnabled() &&
      !IsLocationBarBadgeMigrationEnabled()) {
    // Preserve multi-badge display on tab switch, Reader Mode changes, and
    // consumer setup when a blocked-permission badge is present, the Page
    // Action Menu is enabled, and Location Bar Badge migration is disabled, so
    // the blocked badge is not collapsed into a single overflow badge. Pass
    // `nullptr` so these refreshes do not record overflow metrics. Otherwise,
    // fall through to the existing single-badge / overflow setup below.
    [consumer updateDisplayedBadges:BadgesForMultiBadgeDisplay(
                                        badges, /*did_overflow=*/nullptr)];
    return;
  }

  BOOL shouldDisplayOverflowBadge = badges.count > 1;
  id<BadgeItem> displayedBadge = nil;
  if (shouldDisplayOverflowBadge) {
    displayedBadge =
        [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeOverflow];
  } else {
    displayedBadge = [badges firstObject];
  }

  if (IsLocationBarBadgeMigrationEnabled()) {
    // Update Location Bar Badge with a new badge update.
    if (displayedBadge) {
      LocationBarBadgeConfiguration* badgeConfig = [self
          configureLocationBarBadgeConfigurationFromBadgeItem:displayedBadge
                                                      infoBar:nil];
      [self.dispatcher updateBadgeConfig:badgeConfig];
    } else {
      [self.dispatcher updateBadgeConfig:nil];
    }
  } else {
    // Update the consumer with the new badge items.
    [consumer setupWithDisplayedBadge:displayedBadge];
  }
}

#pragma mark - BadgeDelegate

- (NSArray<NSNumber*>*)badgeTypesForOverflowMenu {
  NSMutableArray<NSNumber*>* badgeTypes = [NSMutableArray array];
  for (id<BadgeItem> badgeItem in self.badges) {
    // Skip Reader mode badge.
    if (badgeItem.badgeType == BadgeType::kBadgeTypeReaderMode) {
      continue;
    }
    [badgeTypes addObject:@(badgeItem.badgeType)];
  }
  return badgeTypes;
}

- (void)translateBadgeButtonTapped:(id)sender {
  BadgeButton* badgeButton = base::apple::ObjCCastStrict<BadgeButton>(sender);
  DCHECK_EQ(badgeButton.badgeType, kBadgeTypeTranslate);

  [self handleTappedBadgeButton:badgeButton];
}

- (void)permissionsBadgeButtonTapped:(id)sender {
  BadgeButton* badgeButton = base::apple::ObjCCastStrict<BadgeButton>(sender);
  DCHECK_EQ(InfobarTypeForBadgeType(badgeButton.badgeType),
            InfobarType::kInfobarTypePermissions);

  [self handleTappedBadgeButton:badgeButton];
}

- (void)overflowBadgeButtonTapped:(id)sender {
  // Log overflow badge tap.
  base::RecordAction(
      base::UserMetricsAction(kInfobarOverflowBadgeTappedUserAction));
  [self updateConsumerReadStatus];
}

- (void)showModalForBadgeType:(BadgeType)badgeType {
  [self handleActionForInfobarType:InfobarTypeForBadgeType(badgeType)];
}

#pragma mark - InfobarBadgeTabHelperDelegate

- (BOOL)badgeSupportedForInfobarType:(InfobarType)infobarType {
  if (!self.active) {
    return NO;
  }
  return IsBadgeSupportedForInfobarType(infobarType);
}

- (void)updateBadgesShownForWebState:(web::WebState*)webState {
  if (!self.active) {
    return;
  }
  if (webState != self.webStateList->GetActiveWebState()) {
    // Don't update badges if the update request is not coming from the
    // currently active WebState.
    return;
  }

  NSArray<id<BadgeItem>>* badges = self.badges;

  if (self.webState && IsPageActionMenuEnabled()) {
    [self handleMultiBadgeDisplay:badges];
  } else {
    [self handleSingleBadgeDisplay:badges];
  }

  _lastBadgeSnapshot = CreateBadgeSnapshot(badges);
  [self updateConsumerReadStatus];
}

// Handles the multi badge state when the Page Action Menu is enabled.
- (void)handleMultiBadgeDisplay:(NSArray<id<BadgeItem>>*)badges {
  bool didOverflow = false;
  [self.consumer
      updateDisplayedBadges:BadgesForMultiBadgeDisplay(badges, &didOverflow)];
  if (didOverflow) {
    base::RecordAction(
        base::UserMetricsAction(kInfobarOverflowBadgeShownUserAction));
  }
}

// Handles original single-badge logic.
- (void)handleSingleBadgeDisplay:(NSArray<id<BadgeItem>>*)badges {
  id<BadgeItem> displayedBadge;
  id<BadgeItem> presentingBadge;

  for (id<BadgeItem> item in badges) {
    if (item.badgeState & BadgeStatePresented) {
      presentingBadge = item;
    }
    displayedBadge = item;
  }

  NSInteger count = [badges count];
  if (count > 1) {
    displayedBadge =
        presentingBadge
            ? presentingBadge
            : [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeOverflow];
  } else if (count == 1) {
    [self onBadgeItemRead:displayedBadge];
  }

  if (displayedBadge.badgeType == kBadgeTypeOverflow) {
    // Log that the overflow badge is being shown.
    base::RecordAction(
        base::UserMetricsAction(kInfobarOverflowBadgeShownUserAction));
  }

  InfoBarIOS* infoBar = nil;
  if (displayedBadge.badgeType == kBadgeTypeSaveAddressProfile) {
    infoBar = [self
        infobarWithType:InfobarTypeForBadgeType(displayedBadge.badgeType)];
  }

  [self.consumer updateDisplayedBadge:displayedBadge infoBar:infoBar];
}

#pragma mark - OverlayPresenterObserving

- (void)overlayPresenter:(OverlayPresenter*)presenter
    didShowOverlayForRequest:(OverlayRequest*)request {
  DCHECK_EQ(self.overlayPresenter, presenter);
  InfobarBadgeTabHelper* badgeTabHelper = self.badgeTabHelper;
  if (badgeTabHelper) {
    self.badgeTabHelper->UpdateBadgeForInfobarBannerPresented(
        GetOverlayRequestInfobarType(request));
  }
}

- (void)overlayPresenter:(OverlayPresenter*)presenter
    didHideOverlayForRequest:(OverlayRequest*)request {
  DCHECK_EQ(self.overlayPresenter, presenter);
  InfobarBadgeTabHelper* badgeTabHelper = self.badgeTabHelper;
  if (badgeTabHelper) {
    self.badgeTabHelper->UpdateBadgeForInfobarBannerDismissed(
        GetOverlayRequestInfobarType(request));
  }
}

- (void)overlayPresenterDestroyed:(OverlayPresenter*)presenter {
  DCHECK_EQ(self.overlayPresenter, presenter);
  [self disconnectOverlayPresenter];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  DCHECK_EQ(self.webStateList, webStateList);
  if (status.active_web_state_change()) {
    self.webState = status.new_active_web_state;
  }
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didChangeStateForPermission:(web::Permission)permission {
  DCHECK_EQ(webState, self.webState);
  [self updateBadgesShownForWebState:webState];
}

- (void)webStateDestroyed:(web::WebState*)webState {
  DCHECK_EQ(webState, self.webState);
  [self disconnectWebState];
}

#pragma mark - PermissionsTabHelperObserving

- (void)permissionsTabHelperDidChangeDeniedPermissions:
    (PermissionsTabHelper*)tabHelper {
  web::WebState* webState = self.webState;
  CHECK(webState, base::NotFatalUntil::M166);
  if (!webState) {
    return;
  }
  // Skip when the immediately preceding `AddInfoBar` already refreshed the
  // consumer with the same badges, avoiding duplicate overflow user actions.
  if (_lastBadgeSnapshot &&
      CreateBadgeSnapshot(self.badges) == *_lastBadgeSnapshot) {
    return;
  }
  [self updateBadgesShownForWebState:webState];
}

- (void)permissionsTabHelperDestroyed:(PermissionsTabHelper*)tabHelper {
  _permissionsObservation->Reset();
}

#pragma mark - ReaderModeTabHelperObserving

- (void)readerModeWebStateDidLoadContent:(ReaderModeTabHelper*)tabHelper
                                webState:(web::WebState*)webState {
  [self updateConsumer];
}

- (void)readerModeWebStateWillBecomeUnavailable:(ReaderModeTabHelper*)tabHelper
                                       webState:(web::WebState*)webState
                                         reason:(ReaderModeDeactivationReason)
                                                    reason {
  [self updateConsumer];
}

#pragma mark - Private

// Mark the `item`'s infobar type's read status to YES.
- (void)onBadgeItemRead:(id<BadgeItem>)item {
  item.badgeState |= BadgeStateRead;
  if (self.badgeTabHelper) {
    self.badgeTabHelper->UpdateBadgeForInfobarRead(
        InfobarTypeForBadgeType(item.badgeType));
  }
}

// Directs consumer to update read status depending on the state of the
// non-fullscreen badges.
- (void)updateConsumerReadStatus {
  for (id<BadgeItem> item in self.badges) {
    if (!(item.badgeState & BadgeStateRead)) {
      if (IsLocationBarBadgeMigrationEnabled()) {
        [self.dispatcher markDisplayedBadgeAsUnread:YES];
      } else {
        [self.consumer markDisplayedBadgeAsRead:NO];
      }
      return;
    }
  }

  if (IsLocationBarBadgeMigrationEnabled()) {
    [self.dispatcher markDisplayedBadgeAsUnread:NO];
  } else {
    [self.consumer markDisplayedBadgeAsRead:YES];
  }
}

// Shows the UI when `button` is tapped.
- (void)handleTappedBadgeButton:(BadgeButton*)button {
  InfobarType infobarType = InfobarTypeForBadgeType(button.badgeType);
  [self handleActionForInfobarType:infobarType];
  [self recordMetricsForBadgeButton:button infobarType:infobarType];
}

// Presents the UI associated with the Infobar of `infobarType`.
- (void)handleActionForInfobarType:(InfobarType)infobarType {
  if (infobarType == InfobarType::kInfobarTypePermissions &&
      IsDomainLevelSitePermissionsEnabled()) {
    [self.pageInfoHandler showPageInfo];
    return;
  }
  [self addModalRequestForInfobarType:infobarType];
}

// Adds a modal request for the Infobar of `infobarType`.
- (void)addModalRequestForInfobarType:(InfobarType)infobarType {
  DCHECK(self.webState);
  InfoBarIOS* infobar = [self infobarWithType:infobarType];
  DCHECK(infobar);
  if (infobar) {
    InfobarOverlayRequestInserter::CreateForWebState(
        self.webState, &DefaultInfobarOverlayRequestFactory);
    InsertParams params(infobar);
    params.overlay_type = InfobarOverlayType::kModal;
    params.insertion_index = OverlayRequestQueue::FromWebState(
                                 self.webState, OverlayModality::kInfobarModal)
                                 ->size();
    params.source = InfobarOverlayInsertionSource::kBadge;
    InfobarOverlayRequestInserter::FromWebState(self.webState)
        ->InsertOverlayRequest(params);
  }
}

// Returns the infobar in the active WebState's InfoBarManager with `type`.
- (InfoBarIOS*)infobarWithType:(InfobarType)type {
  InfoBarManagerImpl* manager = InfoBarManagerImpl::FromWebState(self.webState);
  const auto it = std::ranges::find(
      manager->infobars(), type, [](const infobars::InfoBar* infobar) {
        return static_cast<const InfoBarIOS*>(infobar)->infobar_type();
      });
  return it != manager->infobars().cend() ? static_cast<InfoBarIOS*>(*it)
                                          : nullptr;
}

// Records Badge tap Histograms through the InfobarMetricsRecorder and then
// records UserActions.
- (void)recordMetricsForBadgeButton:(BadgeButton*)badgeButton
                        infobarType:(InfobarType)infobarType {
  MobileMessagesBadgeState badgeState =
      badgeButton.accepted ? MobileMessagesBadgeState::Active
                           : MobileMessagesBadgeState::Inactive;

  InfobarMetricsRecorder* metricsRecorder =
      [[InfobarMetricsRecorder alloc] initWithType:infobarType];
  [metricsRecorder recordBadgeTappedInState:badgeState];

  switch (badgeState) {
    case MobileMessagesBadgeState::Active:
      base::RecordAction(
          base::UserMetricsAction("MobileMessagesBadgeAcceptedTapped"));
      break;
    case MobileMessagesBadgeState::Inactive:
      base::RecordAction(
          base::UserMetricsAction("MobileMessagesBadgeNonAcceptedTapped"));
      break;
  }
}

// Helper method to configure a LocationBarBadgeConfiguration from a BadgeItem.
- (LocationBarBadgeConfiguration*)
    configureLocationBarBadgeConfigurationFromBadgeItem:
        (id<BadgeItem>)displayedBadge
                                                infoBar:(InfoBarIOS*)infoBar {
  BadgeButton* button =
      [_badgeButtonFactory badgeButtonForBadgeType:displayedBadge.badgeType
                                      usingInfoBar:infoBar];
  [button setAccepted:displayedBadge.badgeState & BadgeStateAccepted
             animated:NO];

  LocationBarBadgeType badgeType =
      LocationBarBadgeTypeFromBadgeType(button.badgeType);

  LocationBarBadgeConfiguration* buttonConfig =
      [[LocationBarBadgeConfiguration alloc]
           initWithBadgeType:badgeType
          accessibilityLabel:button.accessibilityLabel
                  badgeImage:button.image];
  buttonConfig.active = button.accepted;
  return buttonConfig;
}

@end
