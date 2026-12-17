// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/policy_watcher_browser_agent.h"

#import <Foundation/Foundation.h>

#import <optional>
#import <utility>
#import <vector>

#import "base/apple/backup_util.h"
#import "base/apple/foundation_util.h"
#import "base/barrier_closure.h"
#import "base/check.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/path_service.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/sync/base/pref_names.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/policy/model/policy_watcher_browser_agent_observer.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/policy_change_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/web/public/thread/web_task_traits.h"

namespace {

const std::vector<base::FilePath>* g_app_group_paths_for_testing = nullptr;

// Returns whether `scene_state` has UI enabled and is foreground active, so
// modal prompts can be presented on its browser view controller.
bool IsSceneReadyForPrompt(SceneState* scene_state) {
  return scene_state.UIEnabled &&
         scene_state.activationLevel >= SceneActivationLevelForegroundActive;
}

}  // namespace

// Observes `SceneState` UI enablement and activation level changes and invokes
// a one-shot callback once the scene has UI enabled and reaches
// `SceneActivationLevelForegroundActive`.
@interface PolicyWatcherSceneStateObserver : NSObject <SceneStateObserver>

// Initializes the observer and immediately starts observing `sceneState`.
// `sceneState` must be non-nil and `onSceneReady` must be non-null (enforced
// by `CHECK`).
- (instancetype)initWithSceneState:(SceneState*)sceneState
                      onSceneReady:(base::OnceClosure)onSceneReady
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Unregisters from `SceneState` and drops any pending callback.
- (void)disconnect;

@end

@implementation PolicyWatcherSceneStateObserver {
  // Observed scene state; non-owning, cleared on `-disconnect` or once the
  // scene becomes ready.
  __weak SceneState* _sceneState;

  // One-shot callback invoked when the scene becomes ready, or reset on
  // `-disconnect`.
  base::OnceClosure _onSceneReady;
}

#pragma mark - Public

- (instancetype)initWithSceneState:(SceneState*)sceneState
                      onSceneReady:(base::OnceClosure)onSceneReady {
  CHECK(sceneState);
  CHECK(onSceneReady);
  if ((self = [super init])) {
    _sceneState = sceneState;
    _onSceneReady = std::move(onSceneReady);
    [_sceneState addObserver:self];
  }
  return self;
}

- (void)disconnect {
  [_sceneState removeObserver:self];
  _sceneState = nil;
  _onSceneReady.Reset();
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  [self notifyIfSceneReady:sceneState];
}

- (void)sceneStateDidEnableUI:(SceneState*)sceneState {
  [self notifyIfSceneReady:sceneState];
}

#pragma mark - Private

// Unregisters and invokes `_onSceneReady` once `sceneState` is ready for prompt
// presentation.
- (void)notifyIfSceneReady:(SceneState*)sceneState {
  if (!IsSceneReadyForPrompt(sceneState) || !_onSceneReady) {
    return;
  }
  [_sceneState removeObserver:self];
  _sceneState = nil;
  base::OnceClosure callback = std::move(_onSceneReady);
  std::move(callback).Run();
}

@end

PolicyWatcherBrowserAgent::PolicyWatcherBrowserAgent(Browser* browser)
    : BrowserUserData(browser) {
  DCHECK(!browser->GetProfile()->IsOffTheRecord());
  prefs_change_observer_.Init(GetApplicationContext()->GetLocalState());
  profile_prefs_change_observer_.Init(browser->GetProfile()->GetPrefs());
}

PolicyWatcherBrowserAgent::~PolicyWatcherBrowserAgent() {
  [scene_state_observer_ disconnect];
  scene_state_observer_ = nil;
}

// static
void PolicyWatcherBrowserAgent::SetAppGroupPathsForTesting(
    const std::vector<base::FilePath>* paths) {
  g_app_group_paths_for_testing = paths;
}

void PolicyWatcherBrowserAgent::SignInUIDismissed() {
  // Do nothing if the sign out is still in progress.
  if (sign_out_in_progress_) {
    return;
  }

  [handler_ showForceSignedOutPrompt];
}

void PolicyWatcherBrowserAgent::Initialize(id<PolicyChangeCommands> handler) {
  DCHECK(!handler_);
  DCHECK(handler);
  handler_ = handler;

  identity_manager_ =
      IdentityManagerFactory::GetForProfile(browser_->GetProfile());
  CHECK(identity_manager_);

  auth_service_ =
      AuthenticationServiceFactory::GetForProfile(browser_->GetProfile());
  DCHECK(auth_service_);
  auth_service_observation_.Observe(auth_service_.get());

  // BrowserSignin policy: start observing the kSigninAllowed pref. When the
  // pref becomes false, send a UI command to sign the user out. This requires
  // the given command dispatcher to be fully configured.
  prefs_change_observer_.Add(
      prefs::kBrowserSigninPolicy,
      base::BindRepeating(
          &PolicyWatcherBrowserAgent::ForceSignOutIfSigninDisabled,
          base::Unretained(this)));

  // Try to sign out in case the policy changed since last time. This should be
  // done after the handler is set to make sure the UI can be displayed.
  ForceSignOutIfSigninDisabled();

  // TODO(crbug.com/40265119): Instead of directly accessing internal sync
  // prefs, go through proper APIs (SyncService/SyncUserSettings).
  profile_prefs_change_observer_.Add(
      syncer::prefs::internal::kSyncManaged,
      base::BindRepeating(
          &PolicyWatcherBrowserAgent::ShowSyncDisabledPromptIfNeeded,
          base::Unretained(this)));

  // Try to show the alert in case the policy changed since last time.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&PolicyWatcherBrowserAgent::ShowSyncDisabledPromptIfNeeded,
                     weak_factory_.GetWeakPtr()));

  profile_prefs_change_observer_.Add(
      prefs::kAllowChromeDataInBackups,
      base::BindRepeating(
          &PolicyWatcherBrowserAgent::UpdateAppContainerBackupExclusion,
          base::Unretained(this)));

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &PolicyWatcherBrowserAgent::UpdateAppContainerBackupExclusion,
          weak_factory_.GetWeakPtr()));
}

void PolicyWatcherBrowserAgent::ForceSignOutIfSigninDisabled() {
  DCHECK(handler_);
  DCHECK(auth_service_);
  if (auth_service_->GetServiceStatus() !=
      AuthenticationService::ServiceStatus::SigninDisabledByPolicy) {
    return;
  }
  for (auto& observer : observers_) {
    observer.OnSignInDisallowed(this);
  }
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return;
  }
  sign_out_in_progress_ = true;
  base::UmaHistogramBoolean("Enterprise.BrowserSigninIOS.SignedOutByPolicy",
                            true);
  signin::ProfileSignoutRequest(signin_metrics::ProfileSignout::kPrefChanged)
      .SetShouldRecordMetrics(false)
      .Run(browser_);
}

void PolicyWatcherBrowserAgent::ShowSyncDisabledPromptIfNeeded() {
  auto* profile_prefs = browser_->GetProfile()->GetPrefs();
  BOOL syncDisabledAlertShown =
      profile_prefs->GetBoolean(policy::policy_prefs::kSyncDisabledAlertShown);
  // TODO(crbug.com/40265119): Instead of directly accessing internal sync
  // prefs, go through proper APIs (SyncService/SyncUserSettings).
  BOOL isSyncDisabledByAdministrator =
      profile_prefs->GetBoolean(syncer::prefs::internal::kSyncManaged);

  if (!syncDisabledAlertShown && isSyncDisabledByAdministrator) {
    SceneState* scene_state = browser_->GetSceneState();
    BOOL scene_is_active =
        scene_state.activationLevel >= SceneActivationLevelForegroundActive;
    if (scene_is_active) {
      [handler_ showSyncDisabledPrompt];
      // Will never trigger again unless policy changes.
      profile_prefs->SetBoolean(policy::policy_prefs::kSyncDisabledAlertShown,
                                true);
    }
  } else if (syncDisabledAlertShown && !isSyncDisabledByAdministrator) {
    // Will trigger again, if policy is turned back on.
    profile_prefs->SetBoolean(policy::policy_prefs::kSyncDisabledAlertShown,
                              false);
  }
}

void PolicyWatcherBrowserAgent::UpdateAppContainerBackupExclusion() {
  bool backup_allowed = browser_->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kAllowChromeDataInBackups);
  // TODO(crbug.com/40826035): Update this logic to work with multiple profiles
  // having possibly conflicting preference values.
  std::optional<std::vector<base::FilePath>> test_app_group_paths;
  if (g_app_group_paths_for_testing) {
    test_app_group_paths = *g_app_group_paths_for_testing;
  }

  base::ThreadPool::PostTask(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          [](bool backup_allowed,
             std::optional<std::vector<base::FilePath>> test_app_group_paths) {
            std::vector<base::FilePath> paths = {
                base::apple::GetUserLibraryPath(),
                base::apple::GetUserDocumentPath(),
            };
            if (test_app_group_paths.has_value()) {
              paths.insert(paths.end(), test_app_group_paths->begin(),
                           test_app_group_paths->end());
            } else {
              for (NSString* group_id : {app_group::ApplicationGroup(),
                                         app_group::CommonApplicationGroup()}) {
                if (group_id.length) {
                  NSURL* group_url = [[NSFileManager defaultManager]
                      containerURLForSecurityApplicationGroupIdentifier:
                          group_id];
                  if (group_url) {
                    paths.push_back(base::apple::NSURLToFilePath(group_url));
                  }
                }
              }
            }
            for (const auto& path : paths) {
              if (!base::PathExists(path)) {
                continue;
              }
              if (backup_allowed) {
                base::apple::ClearBackupExclusion(path);
              } else {
                base::apple::SetBackupExclusion(path);
              }
            }
          },
          backup_allowed, std::move(test_app_group_paths)));
}

void PolicyWatcherBrowserAgent::AddObserver(
    PolicyWatcherBrowserAgentObserver* observer) {
  observers_.AddObserver(observer);
}

void PolicyWatcherBrowserAgent::RemoveObserver(
    PolicyWatcherBrowserAgentObserver* observer) {
  observers_.RemoveObserver(observer);
}

void PolicyWatcherBrowserAgent::OnPrimaryAccountRestricted() {
  SceneState* scene_state = browser_->GetSceneState();
  if (IsSceneReadyForPrompt(scene_state)) {
    [scene_state_observer_ disconnect];
    scene_state_observer_ = nil;
    [handler_ showRestrictAccountSignedOutPrompt];
    return;
  }
  if (scene_state && !scene_state_observer_) {
    scene_state_observer_ = [[PolicyWatcherSceneStateObserver alloc]
        initWithSceneState:scene_state
              onSceneReady:
                  base::BindOnce(
                      &PolicyWatcherBrowserAgent::
                          ShowRestrictAccountSignedOutPromptWhenSceneReady,
                      weak_factory_.GetWeakPtr())];
  }
}

void PolicyWatcherBrowserAgent::
    ShowRestrictAccountSignedOutPromptWhenSceneReady() {
  [scene_state_observer_ disconnect];
  scene_state_observer_ = nil;
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    [handler_ showRestrictAccountSignedOutPrompt];
  }
}
