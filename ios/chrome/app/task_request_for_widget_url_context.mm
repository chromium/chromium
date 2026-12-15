// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_request_for_widget_url_context.h"

#import <UIKit/UIKit.h>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/stringprintf.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "ios/chrome/app/application_delegate/tab_opening.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/startup/app_launch_metrics.h"
#import "ios/chrome/app/task_request_private.h"
#import "ios/chrome/app/task_request_url_context_private.h"
#import "ios/chrome/browser/default_browser/model/default_browser_interest_signals.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/app_group/widget_constants.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "url/gurl.h"

namespace {

// Histogram helper to log the UMA IOS.WidgetKit.Action histogram.
void LogWidgetKitAction(WidgetKitExtensionAction action) {
  base::UmaHistogramEnumeration(kWidgetKitActionHistogram, action);
}

struct WidgetActionMapping {
  NSString* host;
  NSString* path;  // `nil` matches any path for `host`.
  WidgetKitExtensionAction action;
};

// Looks up the WidgetKitExtensionAction for a given widget URL.
std::optional<WidgetKitExtensionAction> ActionForWidgetURL(NSURL* url) {
  NSString* host = url.host;
  NSString* path = url.path;

  const WidgetActionMapping kWidgetActionMappings[] = {
      {kWidgetKitHostSearchWidget, nil,
       WidgetKitExtensionAction::ACTION_SEARCH_WIDGET_SEARCH},
      {kWidgetKitHostQuickActionsWidget, kWidgetKitActionSearch,
       WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_SEARCH},
      {kWidgetKitHostQuickActionsWidget, kWidgetKitActionIncognito,
       WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_INCOGNITO},
      {kWidgetKitHostQuickActionsWidget, kWidgetKitActionVoiceSearch,
       WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_VOICE_SEARCH},
      {kWidgetKitHostQuickActionsWidget, kWidgetKitActionQRReader,
       WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_QR_READER},
      {kWidgetKitHostQuickActionsWidget, kWidgetKitActionLens,
       WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_LENS},
      {kWidgetKitHostLockscreenLauncherWidget, kWidgetKitActionSearch,
       WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_SEARCH},
      {kWidgetKitHostLockscreenLauncherWidget, kWidgetKitActionIncognito,
       WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_INCOGNITO},
      {kWidgetKitHostLockscreenLauncherWidget, kWidgetKitActionVoiceSearch,
       WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_VOICE_SEARCH},
      {kWidgetKitHostLockscreenLauncherWidget, kWidgetKitActionGame,
       WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_GAME},
      {kWidgetKitHostShortcutsWidget, kWidgetKitActionSearch,
       WidgetKitExtensionAction::ACTION_SHORTCUTS_SEARCH},
      {kWidgetKitHostShortcutsWidget, kWidgetKitActionOpenURL,
       WidgetKitExtensionAction::ACTION_SHORTCUTS_OPEN},
      {kWidgetKitHostSearchPasswordsWidget, nil,
       WidgetKitExtensionAction::
           ACTION_SEARCH_PASSWORDS_WIDGET_SEARCH_PASSWORDS},
      {kWidgetKitHostDinoGameWidget, kWidgetKitActionGame,
       WidgetKitExtensionAction::ACTION_DINO_WIDGET_GAME},
  };

  for (const auto& mapping : kWidgetActionMappings) {
    if ([host isEqualToString:mapping.host]) {
      if (!mapping.path || [path isEqualToString:mapping.path]) {
        return mapping.action;
      }
    }
  }
  return std::nullopt;
}

}  // namespace

@implementation TaskRequestForWidgetURLContext

- (std::optional<WidgetKitExtensionAction>)action {
  return ActionForWidgetURL(self.URLContext.URL);
}

- (void)recordMetrics {
  [super recordMetrics];

  UMA_HISTOGRAM_ENUMERATION(kUMAMobileSessionStartActionHistogram,
                            START_ACTION_WIDGET_KIT_COMMAND,
                            MOBILE_SESSION_START_ACTION_COUNT);

  base::UmaHistogramEnumeration(kAppLaunchSource, AppLaunchSource::WIDGET);

  const std::optional<WidgetKitExtensionAction> action = self.action;
  if (action.has_value()) {
    LogWidgetKitAction(action.value());
    if (action.value() == WidgetKitExtensionAction::
                              ACTION_SEARCH_PASSWORDS_WIDGET_SEARCH_PASSWORDS) {
      base::UmaHistogramEnumeration(
          "PasswordManager.ManagePasswordsReferrer",
          password_manager::ManagePasswordsReferrer::kSearchPasswordsWidget);
      base::RecordAction(base::UserMetricsAction(
          "MobileSearchPasswordsWidgetOpenPasswordManager"));
    }
  }
}

- (void)handleCommandWithSceneState:(SceneState*)sceneState {
  NSURL* url = self.URLContext.URL;
  std::optional<WidgetKitExtensionAction> actionOpt = self.action;
  if (!actionOpt) {
    return;
  }

  WidgetKitExtensionAction action = actionOpt.value();

  GURL externalGURL;
  TabOpeningPostOpeningAction postOpeningAction =
      TabOpeningPostOpeningAction::NO_ACTION;
  ApplicationModeForTabOpening targetMode =
      ApplicationModeForTabOpening::NORMAL;

  switch (action) {
    case WidgetKitExtensionAction::ACTION_SEARCH_WIDGET_SEARCH:
    case WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_SEARCH:
    case WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_SEARCH:
    case WidgetKitExtensionAction::ACTION_SHORTCUTS_SEARCH:
      externalGURL = GURL(kChromeUINewTabURL);
      postOpeningAction = TabOpeningPostOpeningAction::FOCUS_OMNIBOX;
      break;

    case WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_INCOGNITO:
    case WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_INCOGNITO:
      externalGURL = GURL(kChromeUINewTabURL);
      postOpeningAction = TabOpeningPostOpeningAction::FOCUS_OMNIBOX;
      targetMode = ApplicationModeForTabOpening::INCOGNITO;
      break;

    case WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_VOICE_SEARCH:
    case WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_VOICE_SEARCH:
      externalGURL = GURL(kChromeUINewTabURL);
      postOpeningAction =
          TabOpeningPostOpeningAction::START_VOICE_SEARCH_FROM_WIDGET;
      break;

    case WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_QR_READER:
      externalGURL = GURL(kChromeUINewTabURL);
      postOpeningAction = TabOpeningPostOpeningAction::START_QR_CODE_SCANNER;
      break;

    case WidgetKitExtensionAction::ACTION_QUICK_ACTIONS_LENS:
      externalGURL = GURL();
      postOpeningAction =
          TabOpeningPostOpeningAction::START_LENS_FROM_HOME_SCREEN_WIDGET;
      break;

    case WidgetKitExtensionAction::ACTION_SHORTCUTS_OPEN: {
      std::string URLQueryParam;
      if (!net::GetValueForKeyInQuery(net::GURLWithNSURL(url), "url",
                                      &URLQueryParam)) {
        return;
      }
      externalGURL = GURL(URLQueryParam);
      if (!externalGURL.is_valid() || !externalGURL.SchemeIsHTTPOrHTTPS()) {
        return;
      }
      targetMode = ApplicationModeForTabOpening::UNDETERMINED;
      break;
    }

    case WidgetKitExtensionAction::
        ACTION_SEARCH_PASSWORDS_WIDGET_SEARCH_PASSWORDS:
      externalGURL = GURL();
      postOpeningAction = TabOpeningPostOpeningAction::SEARCH_PASSWORDS;
      break;

    case WidgetKitExtensionAction::ACTION_LOCKSCREEN_LAUNCHER_GAME:
    case WidgetKitExtensionAction::ACTION_DINO_WIDGET_GAME:
      externalGURL = GURL(
          base::StringPrintf("%s://%s", kChromeUIScheme, kChromeUIDinoHost));
      break;
  }

  default_browser::NotifyStartWithWidget(
      feature_engagement::TrackerFactory::GetForProfile(
          sceneState.profileState.profile));

  UrlLoadParams urlLoadParams = UrlLoadParams::InNewTab(externalGURL);
  urlLoadParams.from_widget_or_siri = YES;

  const BOOL dismissOmnibox =
      postOpeningAction != TabOpeningPostOpeningAction::FOCUS_OMNIBOX;

  id<TabOpening> tabOpener = sceneState.controller;
  __weak id<TabOpening> weakTabOpener = tabOpener;
  base::OnceClosure completion =
      base::BindOnce(^{
        ProceduralBlock triggerBlock = [weakTabOpener
            completionBlockForTriggeringAction:postOpeningAction];
        if (triggerBlock) {
          triggerBlock();
        }
      }).Then([self deferExecutionCompletion]);

  [tabOpener
      dismissModalsAndMaybeOpenSelectedTabInMode:targetMode
                               withUrlLoadParams:urlLoadParams
                                  dismissOmnibox:dismissOmnibox
                                      completion:base::CallbackToBlock(
                                                     std::move(completion))];
}

@end
