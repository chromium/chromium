// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_earl_grey_app_interface.h"

#import <Intents/Intents.h>
#import <WebKit/WebKit.h>

#import <algorithm>
#import <memory>
#import <string>

#import "GREYElementFilter.h"
#import "base/apple/foundation_util.h"
#import "base/barrier_closure.h"
#import "base/command_line.h"
#import "base/files/file.h"
#import "base/files/file_util.h"
#import "base/ios/ios_util.h"
#import "base/json/json_writer.h"
#import "base/logging.h"
#import "base/no_destructor.h"
#import "base/path_service.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/threading/thread_restrictions.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/browsing_data/core/pref_names.h"
#import "components/collaboration/public/messaging/messaging_backend_service.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/metrics/demographics/demographic_metrics_provider.h"
#import "components/metrics/dwa/dwa_recorder.h"
#import "components/password_manager/core/common/password_manager_features.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/search_engines/template_url_service.h"
#import "components/send_tab_to_self/send_tab_to_self_entry.h"
#import "components/send_tab_to_self/send_tab_to_self_model.h"
#import "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#import "components/sync/base/pref_names.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/sync/test/fake_server_http_post_provider.h"
#import "components/unified_consent/unified_consent_service.h"
#import "components/variations/service/variations_service.h"
#import "components/variations/variations_associated_data.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/main_controller.h"
#import "ios/chrome/browser/autofill/model/personal_data_manager_factory.h"
#import "ios/chrome/browser/collaboration/model/messaging/messaging_backend_service_factory.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/first_run/coordinator/first_run_screen_provider.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/first_run/public/first_run_util.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intents/model/intents_constants.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "ios/chrome/browser/search_engines/model/search_engines_util.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/paths/paths.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/omnibox_util.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/sync/model/send_tab_to_self_sync_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tips_notifications/model/utils.h"
#import "ios/chrome/browser/tracing/ios_tracing_controller.h"
#import "ios/chrome/browser/unified_consent/model/unified_consent_service_factory.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/intents/AddBookmarkToChromeIntent.h"
#import "ios/chrome/test/app/browsing_data_test_util.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/app/navigation_test_util.h"
#import "ios/chrome/test/app/signin_test_util.h"
#import "ios/chrome/test/app/sync_test_util.h"
#import "ios/chrome/test/app/tab_test_util.h"
#import "ios/chrome/test/app/window_test_util.h"
#import "ios/chrome/test/earl_grey/accessibility_util.h"
#import "ios/chrome/test/earl_grey/duo_simulator_util.h"
#import "ios/public/provider/chrome/browser/lens/lens_api.h"
#import "ios/public/provider/chrome/browser/primes/primes_api.h"
#import "ios/public/provider/chrome/browser/signin/choice_api.h"
#import "ios/testing/earl_grey/earl_grey_app.h"
#import "ios/testing/hardware_keyboard_util.h"
#import "ios/testing/nserror_util.h"
#import "ios/testing/open_url_context.h"
#import "ios/testing/verify_custom_webkit.h"
#import "ios/web/common/features.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/common/user_agent.h"
#import "ios/web/public/browser_state_utils.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/navigation_util.h"
#import "ios/web/public/session/proto/storage.pb.h"
#import "ios/web/public/test/element_selector.h"
#import "ios/web/public/test/url_test_util.h"
#import "ios/web/public/test/web_view_content_test_util.h"
#import "ios/web/public/test/web_view_interaction_test_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_client.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "services/metrics/public/cpp/ukm_recorder.h"
#import "third_party/perfetto/include/perfetto/tracing/tracing.h"
#import "ui/base/device_form_factor.h"

using base::test::ios::kSpinDelaySeconds;
using base::test::ios::kWaitForActionTimeout;
using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using collaboration::messaging::MessagingBackendService;
using collaboration::messaging::MessagingBackendServiceFactory;

namespace {

struct ManualTracingState {
  std::unique_ptr<perfetto::TracingSession> session;
  base::FilePath trace_file_path;
};

ManualTracingState& GetManualTracingState() {
  static base::NoDestructor<ManualTracingState> state;
  return *state;
}

// The timeout for the MessagingBackendService initialization. This is taking
// a long time on the bots, so the value is pretty large.
constexpr base::TimeDelta kWaitForMessagingBackend = base::Seconds(60);

// Returns a JSON-encoded string representing the given `pref`. If `pref` is
// nullptr, returns a string representing a base::Value of type NONE.
NSString* SerializedPref(const PrefService::Preference* pref) {
  base::Value none_value(base::Value::Type::NONE);

  const base::Value* value = pref ? pref->GetValue() : &none_value;
  DCHECK(value);

  return base::SysUTF8ToNSString(
      base::WriteJson(*value).value_or(std::string()));
}
// Returns a JSON-encoded string representing the given `value`. If `value` is
// nullptr, returns a string representing a base::Value of type NONE.
NSString* SerializedValue(const base::Value* value) {
  base::Value none_value(base::Value::Type::NONE);
  const base::Value* result = value ? value : &none_value;
  DCHECK(result);

  return base::SysUTF8ToNSString(
      base::WriteJson(*result).value_or(std::string()));
}

NSString* GetIdForWebState(web::WebState* web_state) {
  return base::SysUTF8ToNSString(base::NumberToString(
      web_state->GetUniqueIdentifier().ToSessionID().id()));
}

// Returns the first child of `root` of type `BrowserViewController`.
// TODO(crbug.com/505357710): once the tests have been refactored to not
// depend on BrowserViewController, remove this function.
UIViewController* FindBrowserViewController(UIViewController* root) {
  if (!root) {
    return nil;
  }

  Class bvc_class = NSClassFromString(@"BrowserViewController");
  NSMutableArray<UIViewController*>* queue =
      [[NSMutableArray alloc] initWithObjects:root, nil];

  while (queue.count > 0) {
    UIViewController* current = queue.firstObject;
    [queue removeObjectAtIndex:0];

    if ([current isKindOfClass:bvc_class]) {
      return current;
    }

    for (UIViewController* child in current.childViewControllers) {
      [queue addObject:child];
    }
  }

  return nil;
}

// Interval between polling attempts for UI element waits. UI hierarchy walks
// and matcher evaluation are relatively expensive compared to simple state
// boolean checks, so 50ms provides low latency with minimal CPU contention.
constexpr base::TimeDelta kUIElementPollInterval = base::Milliseconds(50);

// Manages an in-app condition wait on the main thread so the test process does
// not need to poll across EDO on every spin iteration.
class InAppWaiter {
 public:
  // Returns the singleton `InAppWaiter` for the main thread.
  static InAppWaiter& Get() {
    CHECK([NSThread isMainThread]);
    static base::NoDestructor<InAppWaiter> instance;
    return *instance;
  }

  // Evaluates `condition` immediately on the app's main thread. If not yet
  // satisfied, stores `condition` and `poll_interval` for
  // `StartWithCompletion()` and returns YES. Returns NO if `condition` is
  // already satisfied and no wait is needed.
  BOOL PrepareCondition(ConditionBlock condition,
                        base::TimeDelta poll_interval = kSpinDelaySeconds) {
    CHECK(!condition_);
    CHECK(!timer_);
    if (condition()) {
      return NO;
    }
    condition_ = [condition copy];
    poll_interval_ = poll_interval;
    return YES;
  }

  // Starts a non-blocking repeating timer on the app's main runloop that polls
  // `condition_` in-memory and invokes `completion` once satisfied.
  void StartWithCompletion(ProceduralBlock completion) {
    CHECK(condition_);
    CHECK(completion);
    CHECK(!timer_);
    completion_ = [completion copy];
    timer_ = [NSTimer timerWithTimeInterval:poll_interval_.InSecondsF()
                                    repeats:YES
                                      block:^(NSTimer*) {
                                        InAppWaiter::Get().OnTimerFired();
                                      }];
    [[NSRunLoop currentRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
  }

  // Invalidates any active wait timer and releases the pending condition and
  // completion blocks.
  void Cancel() {
    [timer_ invalidate];
    timer_ = nil;
    condition_ = nil;
    completion_ = nil;
    poll_interval_ = kSpinDelaySeconds;
  }

 private:
  // Evaluates `condition_` on each timer tick and invokes `completion_` once
  // satisfied.
  void OnTimerFired() {
    CHECK(condition_);
    CHECK(completion_);
    if (!condition_()) {
      return;
    }
    ProceduralBlock completion = completion_;
    Cancel();
    completion();
  }

  NSTimer* timer_ = nil;
  ConditionBlock condition_ = nil;
  ProceduralBlock completion_ = nil;
  base::TimeDelta poll_interval_ = kSpinDelaySeconds;
};

// Verifies that `scene_state` exists, is not displaying the Tab Grid, and that
// `current_web_state` is non-null. Returns `nil` on success, or an `NSError*`
// describing why navigation cannot be performed. When `window_number` is
// non-negative, the error description mentions the window number.
NSError* CanStartLoadingURL(SceneState* scene_state,
                            web::WebState* current_web_state,
                            int window_number = -1) {
  if (!scene_state) {
    NSString* description =
        window_number >= 0
            ? [NSString stringWithFormat:@"No window with number %d exists",
                                         window_number]
            : @"No active scene exists";
    return testing::NSErrorWithLocalizedDescription(description);
  }

  if (scene_state.controller.isTabGridVisible) {
    NSString* description =
        window_number >= 0
            ? [NSString stringWithFormat:
                            @"Tab Grid is visible in window %d instead of an "
                            @"active tab",
                            window_number]
            : @"Tab Grid is visible instead of an active tab";
    return testing::NSErrorWithLocalizedDescription(description);
  }

  if (!current_web_state) {
    NSString* description =
        window_number >= 0
            ? [NSString stringWithFormat:@"No active tab exists in window %d",
                                         window_number]
            : @"No active tab exists";
    return testing::NSErrorWithLocalizedDescription(description);
  }

  return nil;
}

// Accessibility identifier assigned to the kept primary window so subsequent
// new windows receive unique sequential identifiers.
NSString* const kPrimaryWindowAccessibilityIdentifier = @"0";

// Returns the scene with an attached `UIWindowScene` from `scenes`, preferring
// the primary window (`kPrimaryWindowAccessibilityIdentifier`), or `nil` if no
// scene in `scenes` has an attached `UIWindowScene`.
SceneState* SelectAttachedScene(NSArray<SceneState*>* scenes) {
  SceneState* fallback = nil;
  for (SceneState* state in scenes) {
    if (!state.scene) {
      continue;
    }
    if ([state.window.accessibilityIdentifier
            isEqualToString:kPrimaryWindowAccessibilityIdentifier]) {
      return state;
    }
    if (!fallback) {
      fallback = state;
    }
  }
  return fallback;
}

// Selects the scene to keep when closing extra windows, preferring the
// foreground active scene, then foreground scenes (primary window first), then
// any connected scene with an attached `UIWindowScene`, or `nil` if none
// exists.
SceneState* SelectSceneToKeep(AppState* app_state) {
  if (app_state.foregroundActiveScene.scene) {
    return app_state.foregroundActiveScene;
  }
  return SelectAttachedScene(app_state.foregroundScenes)
             ?: SelectAttachedScene(app_state.connectedScenes);
}

// Collects all `UISceneSession`s from both `openSessions` and
// `connectedScenes`. On iOS 26 iPad devices, `openSessions` has been observed
// to omit a connected scene's session.
NSSet<UISceneSession*>* AllSceneSessions() {
  NSMutableSet<UISceneSession*>* sessions =
      [NSMutableSet setWithSet:UIApplication.sharedApplication.openSessions];
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (scene.session) {
      [sessions addObject:scene.session];
    }
  }
  return sessions;
}

// Appends every `UIContextMenuInteraction` attached to `view` or its
// descendants (including hidden views, such as `ContextMenuPresenter`'s anchor
// button) to `interactions`.
void CollectContextMenuInteractions(
    UIView* view,
    NSMutableArray<UIContextMenuInteraction*>* interactions) {
  for (id<UIInteraction> interaction in view.interactions) {
    if (UIContextMenuInteraction* context_menu_interaction =
            base::apple::ObjCCast<UIContextMenuInteraction>(interaction)) {
      [interactions addObject:context_menu_interaction];
    }
  }
  for (UIView* subview in view.subviews) {
    CollectContextMenuInteractions(subview, interactions);
  }
}

// Returns the presented view (e.g. popover or sheet) containing `view`, or
// `view` if it isn't in a presented view controller.
UIView* PresentedContainerView(UIView* view) {
  // Find the first view controller in the responder chain which is presented.
  for (UIResponder* responder = view; responder;
       responder = responder.nextResponder) {
    if (![responder isKindOfClass:[UIViewController class]]) {
      continue;
    }
    UIViewController* controller =
        base::apple::ObjCCastStrict<UIViewController>(responder);
    if (!controller.presentingViewController) {
      continue;
    }
    UIView* container = controller.presentationController.presentedView;
    return container.window == view.window ? container : view;
  }
  return view;
}

}  // namespace

@implementation JavaScriptExecutionResult

- (instancetype)initWithResult:(NSString*)result
           successfulExecution:(BOOL)outcome {
  self = [super init];
  if (self) {
    _result = result;
    _success = outcome;
  }
  return self;
}
@end

@interface FakeUserActivity : NSUserActivity
@property(nonatomic, strong) INInteraction* mockInteraction;
@end

@implementation FakeUserActivity
- (INInteraction*)interaction {
  return self.mockInteraction;
}
@end

@implementation ChromeEarlGreyAppInterface

+ (BOOL)isRTL {
  return UseRTLLayout();
}

+ (NSString*)stopStartupTracing {
  if (IOSTracingController::HasInstance()) {
    base::FilePath path =
        IOSTracingController::GetInstance().StopStartupTracingForTesting();
    return base::apple::FilePathToNSString(path);
  }
  return nil;
}

+ (BOOL)startManualTracing {
  return [self startManualTracingWithCategoryFilter:nil];
}

+ (BOOL)startManualTracingWithCategoryFilter:(NSString*)categoryFilter {
  ManualTracingState& state = GetManualTracingState();
  if (state.session) {
    return NO;
  }

  base::ScopedAllowBlockingForTesting allow_blocking;

  perfetto::TraceConfig config =
      categoryFilter.length > 0
          ? IOSTracingController::GetInstance().CreateDeveloperTraceConfig(
                base::SysNSStringToUTF8(categoryFilter))
          : IOSTracingController::GetInstance().CreateDeveloperTraceConfig();
  state.trace_file_path =
      base::apple::GetUserDocumentPath().AppendASCII("manual_trace.pftrace");

  // Remove any stale trace file from a previous session.
  base::DeleteFile(state.trace_file_path);

  base::File file(state.trace_file_path,
                  base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    return NO;
  }

  state.session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kInProcessBackend);
  state.session->Setup(config, file.TakePlatformFile());
  state.session->StartBlocking();
  return YES;
}

+ (NSString*)stopManualTracing {
  ManualTracingState& state = GetManualTracingState();
  if (!state.session) {
    return nil;
  }

  base::ScopedAllowBlockingForTesting allow_blocking;

  state.session->FlushBlocking(/*timeout_ms=*/10000);
  state.session->StopBlocking();

  state.session.reset();
  return base::apple::FilePathToNSString(state.trace_file_path);
}

+ (BOOL)isTraceFileReadyAtPath:(NSString*)filePathString {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath path = base::apple::NSStringToFilePath(filePathString);
  std::optional<int64_t> file_size = base::GetFileSize(path);
  return base::PathExists(path) && file_size.has_value() &&
         file_size.value() > 0;
}

+ (NSData*)traceDataForPath:(NSString*)filePathString {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath path = base::apple::NSStringToFilePath(filePathString);
  std::string content;
  if (!base::ReadFileToString(path, &content)) {
    return nil;
  }
  return [NSData dataWithBytes:content.data() length:content.size()];
}

+ (BOOL)removeTraceFileAtPath:(NSString*)filePathString {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath path = base::apple::NSStringToFilePath(filePathString);
  return base::DeleteFile(path);
}

+ (BOOL)isWindowedMode {
  return IsWindowedMode([self keyWindow]);
}

+ (NSError*)clearBrowsingHistory {
  if (chrome_test_util::ClearBrowsingHistory()) {
    return nil;
  }

  [self killWebKitNetworkProcess];
  return testing::NSErrorWithLocalizedDescription(
      @"Clearing browser history timed out");
}

+ (void)killWebKitNetworkProcess {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wundeclared-selector"
  WKWebsiteDataStore* dataStore =
      web::GetDataStoreForBrowserState(chrome_test_util::GetOriginalProfile());
  [dataStore performSelector:@selector(_terminateNetworkProcess)];
#pragma clang diagnostic pop
}

+ (NSInteger)browsingHistoryEntryCountWithError:
    (NSError* __autoreleasing*)error {
  return chrome_test_util::GetBrowsingHistoryEntryCount(error);
}

+ (NSInteger)navigationBackListItemsCount {
  web::WebState* webState = chrome_test_util::GetCurrentWebState();

  if (!webState) {
    return -1;
  }

  return webState->GetNavigationManager()->GetBackwardItems().size();
}

+ (NSError*)removeBrowsingCache {
  if (chrome_test_util::RemoveBrowsingCache()) {
    return nil;
  }

  return testing::NSErrorWithLocalizedDescription(
      @"Clearing browser cache for main tabs timed out");
}

+ (void)saveSessionImmediately {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();

  SessionRestorationService* service =
      SessionRestorationServiceFactory::GetForProfile(profile);

  SessionRestorationService* otrService = nullptr;
  if (profile->HasOffTheRecordProfile()) {
    otrService = SessionRestorationServiceFactory::GetForProfile(
        profile->GetOffTheRecordProfile());
  }

  const size_t expected_calls = 3u + (otrService ? 1u : 0u);
  dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
  base::RepeatingClosure closure =
      base::BarrierClosure(expected_calls, base::BindRepeating(^{
                             dispatch_semaphore_signal(semaphore);
                           }));

  service->SaveSessions();
  service->InvokeClosureWhenBackgroundProcessingDone(closure);
  if (otrService) {
    otrService->SaveSessions();
    otrService->InvokeClosureWhenBackgroundProcessingDone(closure);
  }

  GetApplicationContext()->GetLocalState()->CommitPendingWrite(
      base::OnceClosure(), closure);
  profile->GetPrefs()->CommitPendingWrite(base::OnceClosure(), closure);

  dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);
}

+ (NSError*)clearAllWebStateBrowsingData {
  if (chrome_test_util::ClearAllWebStateBrowsingData()) {
    return nil;
  }

  return testing::NSErrorWithLocalizedDescription(
      @"Clearing web state browsing data for main tabs timed out");
}

+ (void)sceneOpenURL:(NSString*)spec {
  NSURL* url = [NSURL URLWithString:spec];
  TestOpenURLContext* context = [[TestOpenURLContext alloc] init];
  context.URL = url;

  UIApplication* application = UIApplication.sharedApplication;
  UIScene* scene = application.connectedScenes.anyObject;

  [scene.delegate scene:scene openURLContexts:[NSSet setWithObject:context]];
}

+ (void)sceneContinueUserActivityWithType:(NSString*)activityType
                                      url:(NSString*)urlString {
  FakeUserActivity* fakeActivity =
      [[FakeUserActivity alloc] initWithActivityType:activityType];

  if (urlString) {
    fakeActivity.webpageURL = [NSURL URLWithString:urlString];
  }

  Class intentClass = NSClassFromString(activityType);
  id intent = [[intentClass alloc] init];

  if (urlString && [intent respondsToSelector:@selector(setUrl:)]) {
    NSArray* urls = @[ [NSURL URLWithString:urlString] ];
    [intent performSelector:@selector(setUrl:) withObject:urls];
  }

  INInteraction* interaction = [[INInteraction alloc] initWithIntent:intent
                                                            response:nil];
  fakeActivity.mockInteraction = interaction;

  UIApplication* application = UIApplication.sharedApplication;
  UIScene* scene = application.connectedScenes.anyObject;

  [scene.delegate scene:scene continueUserActivity:fakeActivity];
}

// Initiates loading the URL `spec` in the current `WebState` without waiting
// for the load to finish. Returns `nil` on success, or an `NSError*` describing
// why navigation failed (e.g., if Chrome is not on an active tab, such as when
// the Tab Grid is visible or no active tab exists).
+ (NSError*)startLoadingURL:(NSString*)spec {
  NSError* error =
      CanStartLoadingURL(chrome_test_util::GetForegroundActiveScene(),
                         chrome_test_util::GetCurrentWebState());
  if (error) {
    return error;
  }

  chrome_test_util::LoadUrl(GURL(base::SysNSStringToUTF8(spec)));
  return nil;
}

+ (bool)isLoading {
  return chrome_test_util::IsLoading();
}

+ (BOOL)isAnyWebStateLoading {
  WebStateList* web_state_list =
      chrome_test_util::GetMainBrowser()->GetWebStateList();
  if (!web_state_list) {
    return NO;
  }
  for (int i = 0; i < web_state_list->count(); ++i) {
    web::WebState* web_state = web_state_list->GetWebStateAt(i);
    if (web_state && web_state->IsLoading()) {
      return YES;
    }
  }
  return NO;
}

+ (void)startPendingWaitWithCompletion:(ProceduralBlock)completion {
  InAppWaiter::Get().StartWithCompletion(completion);
}

+ (void)cancelPendingWait {
  InAppWaiter::Get().Cancel();
}

+ (BOOL)prepareConditionForUIElementWithMatcher:(id<GREYMatcher>)matcher
                                    rootMatcher:(id<GREYMatcher>)rootMatcher
                               assertionMatcher:
                                   (id<GREYMatcher>)assertionMatcher {
  id<GREYMatcher> effectiveMatcher = matcher;
  if (rootMatcher) {
    effectiveMatcher = [[GREYAllOf alloc]
        initWithMatchers:@[ matcher, grey_ancestor(rootMatcher) ]];
  }
  GREYElementFinder* elementFinder =
      [[GREYElementFinder alloc] initWithMatcher:effectiveMatcher];
  return InAppWaiter::Get().PrepareCondition(
      ^bool {
        NSArray<id>* elements =
            [elementFinder elementsMatchedInAllWindowsIncludingStatusBar:NO];
        if (elements.count > 1) {
          elements = [GREYElementFilter filterElements:elements];
        }
        if ([assertionMatcher matches:nil]) {
          for (id element in elements) {
            if (![assertionMatcher matches:element]) {
              return false;
            }
          }
          return true;
        }
        if (elements.count > 1) {
          return false;
        }
        return [assertionMatcher matches:elements.firstObject];
      },
      kUIElementPollInterval);
}

+ (BOOL)prepareConditionForPageToFinishLoading {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return ![self isLoading];
  });
}

+ (BOOL)prepareConditionForAllWebStatesToFinishLoading {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return ![self isAnyWebStateLoading];
  });
}

+ (void)startReloading {
  WebNavigationBrowserAgent::FromBrowser(chrome_test_util::GetMainBrowser())
      ->Reload();
}

+ (void)dismissSettings {
  [chrome_test_util::HandlerForActiveBrowser() closePresentedViews];
}

+ (void)primesStopLogging {
  ios::provider::PrimesStopLogging();
}

+ (void)primesTakeMemorySnapshot:(NSString*)eventName {
  ios::provider::PrimesTakeMemorySnapshot(eventName);
}

#pragma mark - Profile Utilities (EG2)

+ (NSString*)currentProfileName {
  return base::SysUTF8ToNSString(
      chrome_test_util::GetOriginalProfile()->GetProfileName());
}

+ (NSString*)personalProfileName {
  return base::SysUTF8ToNSString(GetApplicationContext()
                                     ->GetProfileManager()
                                     ->GetProfileAttributesStorage()
                                     ->GetPersonalProfileName());
}

+ (BOOL)prepareConditionForCurrentProfileName:(NSString*)profileName {
  NSString* expectedProfileName = [profileName copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    Browser* browser = chrome_test_util::GetMainBrowser();
    // The main browser or its profile may be temporarily null during scene
    // initialization or profile switching transitions.
    if (!browser || !browser->GetProfile()) {
      return false;
    }
    return [base::SysUTF8ToNSString(browser->GetProfile()->GetProfileName())
        isEqualToString:expectedProfileName];
  });
}

#pragma mark - Tab Utilities (EG2)

+ (void)selectTabAtIndex:(NSUInteger)index {
  chrome_test_util::SelectTabAtIndexInCurrentMode(index);
}

+ (BOOL)isIncognitoMode {
  return chrome_test_util::IsIncognitoMode();
}

+ (void)closeTabAtIndex:(NSUInteger)index {
  chrome_test_util::CloseTabAtIndex(index);
}

+ (NSUInteger)mainTabCount {
  return chrome_test_util::GetMainTabCount();
}

+ (NSUInteger)inactiveTabCount {
  return chrome_test_util::GetInactiveTabCount();
}

+ (NSUInteger)incognitoTabCount {
  return chrome_test_util::GetIncognitoTabCount();
}

+ (NSInteger)realizedWebStatesCount {
  int count = 0;
  int tab_count = chrome_test_util::GetMainTabCount();
  for (int i = 0; i < tab_count; i++) {
    if (chrome_test_util::GetWebStateAtIndexInCurrentMode(i)->IsRealized()) {
      count++;
    }
  }
  return count;
}

+ (NSUInteger)evictedMainTabCount {
  return chrome_test_util::GetEvictedMainTabCount();
}

+ (void)evictOtherBrowserTabs {
  chrome_test_util::EvictOtherBrowserTabs();
}

+ (NSError*)simulateTabsBackgrounding {
  if (!chrome_test_util::SimulateTabsBackgrounding()) {
    return testing::NSErrorWithLocalizedDescription(
        @"Fail to simulate tab backgrounding.");
  }
  return nil;
}

+ (NSError*)setCurrentTabsToBeColdStartTabs {
  if (!chrome_test_util::SetCurrentTabsToBeColdStartTabs()) {
    return testing::NSErrorWithLocalizedDescription(
        @"Fail to state tabs as cold start tabs");
  }
  return nil;
}

+ (NSError*)resetTabUsageRecorder {
  if (!chrome_test_util::ResetTabUsageRecorder()) {
    return testing::NSErrorWithLocalizedDescription(
        @"Fail to reset the TabUsageRecorder");
  }
  return nil;
}

+ (void)openNewTab {
  chrome_test_util::OpenNewTab();
}

+ (void)openNewTabWithURL:(NSString*)url textFragment:(NSString*)textFragment {
  OpenNewTabCommand* command = [OpenNewTabCommand
      commandWithURLFromChrome:GURL(base::SysNSStringToUTF8(url))];
  command.textFragment = textFragment;

  id<SceneCommands> handler = HandlerForProtocol(
      chrome_test_util::GetCurrentBrowser()->GetCommandDispatcher(),
      SceneCommands);
  [handler openURLInNewTab:command];
}

+ (void)insertUnrealizedTabsWithURL:(NSString*)URL count:(NSUInteger)count {
  Browser* browser = chrome_test_util::GetMainBrowser();
  WebStateList* webStateList = browser->GetWebStateList();
  SessionRestorationService* service =
      SessionRestorationServiceFactory::GetForProfile(browser->GetProfile());
  const GURL gurl(base::SysNSStringToUTF8(URL));

  auto lock = webStateList->StartBatchOperation();
  for (NSUInteger i = 0; i < count; ++i) {
    // Unrealized WebStates must be created by `SessionRestorationService` so
    // that it saves their storage, as it cannot serialize them itself.
    web::proto::WebStateStorage storage = web::CreateWebStateStorage(
        web::NavigationManager::WebLoadParams(gurl),
        base::UTF8ToUTF16(gurl.spec()), /*created_with_opener=*/false,
        web::UserAgentType::MOBILE, base::Time::Now());
    webStateList->InsertWebState(
        service->CreateUnrealizedWebState(browser, std::move(storage)),
        WebStateList::InsertionParams::AtIndex(webStateList->count()));
  }
}

+ (void)openSendTabToSelfNewTabWithURL:(NSString*)url
                          textFragment:(NSString*)textFragment
                             entryGUID:(NSString*)guid {
  const GURL gurl = GURL(base::SysNSStringToUTF8(url));
  OpenNewTabCommand* command =
      [OpenNewTabCommand commandWithURLFromChrome:gurl];
  command.textFragment = textFragment;
  command.sendTabToSelfEntryGUID = guid;

  id<SceneCommands> handler = HandlerForProtocol(
      chrome_test_util::GetCurrentBrowser()->GetCommandDispatcher(),
      SceneCommands);
  [handler openURLInNewTab:command];
}

+ (void)openSendTabToSelfNewBackgroundTabWithURL:(NSString*)url
                                    textFragment:(NSString*)textFragment
                                       entryGUID:(NSString*)guid {
  const GURL gurl = GURL(base::SysNSStringToUTF8(url));
  OpenNewTabCommand* command =
      [[OpenNewTabCommand alloc] initWithURL:gurl
                                    referrer:web::Referrer()
                                 inIncognito:NO
                                inBackground:YES
                                    appendTo:OpenPosition::kLastTab];
  command.textFragment = textFragment;
  command.sendTabToSelfEntryGUID = guid;

  id<SceneCommands> handler = HandlerForProtocol(
      chrome_test_util::GetCurrentBrowser()->GetCommandDispatcher(),
      SceneCommands);
  [handler openURLInNewTab:command];
}

+ (void)simulateExternalAppURLOpeningWithURL:(NSURL*)URL {
  chrome_test_util::SimulateExternalAppURLOpeningWithURL(URL);
}

+ (void)closeCurrentTab {
  chrome_test_util::CloseCurrentTab();
}

+ (void)pinCurrentTab {
  chrome_test_util::PinCurrentTab();
}

+ (void)openNewIncognitoTab {
  chrome_test_util::OpenNewIncognitoTab();
}

+ (NSString*)currentTabTitle {
  return chrome_test_util::GetCurrentTabTitle();
}

+ (NSString*)nextTabTitle {
  return chrome_test_util::GetNextTabTitle();
}

+ (void)closeAllTabsInCurrentMode {
  chrome_test_util::CloseAllTabsInCurrentMode();
}

+ (NSError*)closeAllNormalTabs {
  bool success = chrome_test_util::CloseAllNormalTabs();
  if (!success) {
    return testing::NSErrorWithLocalizedDescription(
        @"Could not close all normal tabs");
  }
  return nil;
}

+ (NSError*)closeAllIncognitoTabs {
  bool success = chrome_test_util::CloseAllIncognitoTabs();
  if (!success) {
    return testing::NSErrorWithLocalizedDescription(
        @"Could not close all Incognito tabs");
  }
  return nil;
}

+ (void)closeAllTabs {
  chrome_test_util::CloseAllTabs();
}

+ (void)startGoingBack {
  WebNavigationBrowserAgent::FromBrowser(chrome_test_util::GetMainBrowser())
      ->GoBack();
}

+ (void)startGoingForward {
  WebNavigationBrowserAgent::FromBrowser(chrome_test_util::GetMainBrowser())
      ->GoForward();
}

+ (NSString*)currentTabID {
  return GetIdForWebState(chrome_test_util::GetCurrentWebState());
}

+ (NSString*)nextTabID {
  return GetIdForWebState(chrome_test_util::GetNextWebState());
}

+ (NSUInteger)indexOfActiveNormalTab {
  return chrome_test_util::GetIndexOfActiveNormalTab();
}

+ (BOOL)isCurrentTabNTP {
  return IsVisibleURLNewTabPage(chrome_test_util::GetCurrentWebState());
}

+ (BOOL)prepareConditionForCurrentTabTitle:(NSString*)tabTitle {
  NSString* expectedTabTitle = [tabTitle copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [[self currentTabTitle] isEqualToString:expectedTabTitle];
  });
}

+ (BOOL)prepareConditionForMainTabCount:(NSUInteger)count {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self mainTabCount] == count;
  });
}

+ (BOOL)prepareConditionForInactiveTabCount:(NSUInteger)count {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self inactiveTabCount] == count;
  });
}

+ (BOOL)prepareConditionForIncognitoTabCount:(NSUInteger)count {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self incognitoTabCount] == count;
  });
}

#pragma mark - Window utilities (EG2)

+ (SceneState*)sceneStateWithNumber:(int)windowNumber {
  NSArray<SceneState*>* connectedScenes =
      chrome_test_util::GetMainController().appState.connectedScenes;
  NSString* accessibilityIdentifier =
      [NSString stringWithFormat:@"%ld", (long)windowNumber];
  for (SceneState* state in connectedScenes) {
    if ([state.window.accessibilityIdentifier
            isEqualToString:accessibilityIdentifier]) {
      return state;
    }
  }
  return nil;
}

// Returns screen position of the given `windowNumber`
+ (CGRect)screenPositionOfScreenWithNumber:(int)windowNumber {
  NSArray<SceneState*>* connectedScenes =
      chrome_test_util::GetMainController().appState.connectedScenes;
  NSString* accessibilityIdentifier =
      [NSString stringWithFormat:@"%ld", (long)windowNumber];
  for (SceneState* state in connectedScenes) {
    if ([state.window.accessibilityIdentifier
            isEqualToString:accessibilityIdentifier]) {
      return
          [state.window convertRect:state.window.frame
                  toCoordinateSpace:state.window.screen.fixedCoordinateSpace];
    }
  }
  return CGRectZero;
}

+ (NSUInteger)windowCount [[nodiscard]] {
  // Returns the count of all tracked sessions and connected scenes.
  return AllSceneSessions().count;
}

+ (NSUInteger)foregroundWindowCount [[nodiscard]] {
  // If the scene API is in use, look at all the connected scenes and count
  // those in the foreground.
  NSUInteger count = 0;
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (scene.activationState == UISceneActivationStateForegroundActive ||
        scene.activationState == UISceneActivationStateForegroundInactive) {
      count++;
    }
  }
  return count;
}

+ (BOOL)prepareConditionForWindowCount:(NSUInteger)count {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self windowCount] == count;
  });
}

+ (BOOL)prepareConditionForForegroundWindowCount:(NSUInteger)count {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self foregroundWindowCount] == count;
  });
}

+ (NSError*)openNewWindow {
  if (!base::ios::IsMultipleScenesSupported()) {
    return testing::NSErrorWithLocalizedDescription(
        @"Multiwindow not supported");
  }

  NSUserActivity* activity =
      [[NSUserActivity alloc] initWithActivityType:@"EG2NewWindow"];
  UIWindowSceneActivationRequestOptions* options =
      [[UIWindowSceneActivationRequestOptions alloc] init];
  if (@available(iOS 26.0, *)) {
    // For iOS26 windowing, ensure the new window doesn't fully overlap the
    // prior window.
    options.placement = [UIWindowSceneProminentPlacement prominentPlacement];
  }

  [UIApplication.sharedApplication
      requestSceneSessionActivation:nil /* make a new scene */
                       userActivity:activity
                            options:options
                       errorHandler:nil];
  return nil;
}

+ (void)openNewTabInWindowWithNumber:(int)windowNumber {
  chrome_test_util::OpenNewTabInWindowWithNumber(windowNumber);
}

+ (void)changeWindowWithNumber:(int)windowNumber
                   toNewNumber:(int)newWindowNumber {
  NSArray<SceneState*>* connectedScenes =
      chrome_test_util::GetMainController().appState.connectedScenes;
  NSString* accessibilityIdentifier =
      [NSString stringWithFormat:@"%ld", (long)windowNumber];
  NSString* newAccessibilityIdentifier =
      [NSString stringWithFormat:@"%ld", (long)newWindowNumber];
  for (SceneState* state in connectedScenes) {
    if ([state.window.accessibilityIdentifier
            isEqualToString:accessibilityIdentifier]) {
      state.window.accessibilityIdentifier = newAccessibilityIdentifier;
      break;
    }
  }
}

+ (void)closeWindowWithNumber:(int)windowNumber {
  NSArray<SceneState*>* connectedScenes =
      chrome_test_util::GetMainController().appState.connectedScenes;
  NSString* accessibilityIdentifier =
      [NSString stringWithFormat:@"%ld", (long)windowNumber];
  for (SceneState* state in connectedScenes) {
    if ([state.window.accessibilityIdentifier
            isEqualToString:accessibilityIdentifier]) {
      UIWindowSceneDestructionRequestOptions* options =
          [[UIWindowSceneDestructionRequestOptions alloc] init];
      options.windowDismissalAnimation =
          UIWindowSceneDismissalAnimationStandard;
      [UIApplication.sharedApplication
          requestSceneSessionDestruction:state.scene.session
                                 options:options
                            errorHandler:nil];
    }
  }
}

+ (NSString*)windowStateDebugDescription {
  NSMutableArray<NSString*>* scene_descriptions = [NSMutableArray array];
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    UIWindowScene* window_scene = base::apple::ObjCCast<UIWindowScene>(scene);
    UIWindow* window = window_scene.windows.firstObject;
    [scene_descriptions
        addObject:[NSString stringWithFormat:
                                @"%@ winID=%@ wins=%lu hidden=%d frame=%@",
                                scene, window.accessibilityIdentifier,
                                static_cast<unsigned long>(
                                    window_scene.windows.count),
                                window.hidden,
                                NSStringFromCGRect(window.frame)]];
  }
  NSMutableArray<NSString*>* session_descriptions = [NSMutableArray array];
  for (UISceneSession* session in UIApplication.sharedApplication
           .openSessions) {
    [session_descriptions
        addObject:[NSString stringWithFormat:@"%@(%p)",
                                             session.persistentIdentifier,
                                             session.scene]];
  }
  return [NSString
      stringWithFormat:@"connectedScenes=[%@] openSessions=[%@]",
                       [scene_descriptions componentsJoinedByString:@"; "],
                       [session_descriptions componentsJoinedByString:@", "]];
}

+ (void)closeAllExtraWindows {
  if (!base::ios::IsMultipleScenesSupported()) {
    return;
  }
  SceneState* scene_to_keep =
      SelectSceneToKeep(chrome_test_util::GetMainController().appState);
  if (!scene_to_keep.scene) {
    return;
  }
  // New windows get an accessibilityIdentifier equal to the number of windows
  // when they are created.
  // Renumber the remaining window to avoid conflicts with future windows.
  scene_to_keep.window.accessibilityIdentifier =
      kPrimaryWindowAccessibilityIdentifier;
  NSSet<UISceneSession*>* sessions = AllSceneSessions();
  if (sessions.count <= 1) {
    return;
  }
  for (UISceneSession* session in sessions) {
    if (scene_to_keep.scene.session == session) {
      continue;
    }
    NSString* session_id = session.persistentIdentifier;
    UIWindowSceneDestructionRequestOptions* options =
        [[UIWindowSceneDestructionRequestOptions alloc] init];
    options.windowDismissalAnimation = UIWindowSceneDismissalAnimationStandard;
    [UIApplication.sharedApplication
        requestSceneSessionDestruction:session
                               options:options
                          errorHandler:^(NSError* error) {
                            if (error) {
                              LOG(ERROR)
                                  << "closeAllExtraWindows "
                                     "requestSceneSessionDestruction("
                                  << base::SysNSStringToUTF8(session_id)
                                  << ") error: "
                                  << base::SysNSStringToUTF8(error.description);
                            }
                          }];
  }
}

// Initiates loading the URL `spec` in the current `WebState` of the window with
// number `windowNumber` without waiting for the load to finish. Returns `nil`
// on success, or an `NSError*` describing why navigation failed (e.g., if the
// window does not exist, the Tab Grid is visible, or no active tab exists in
// that window).
+ (NSError*)startLoadingURL:(NSString*)spec
         inWindowWithNumber:(int)windowNumber {
  NSError* error = CanStartLoadingURL(
      [self sceneStateWithNumber:windowNumber],
      chrome_test_util::GetCurrentWebStateForWindowWithNumber(windowNumber),
      windowNumber);
  if (error) {
    return error;
  }

  chrome_test_util::LoadUrlInWindowWithNumber(
      GURL(base::SysNSStringToUTF8(spec)), windowNumber);
  return nil;
}

+ (BOOL)isLoadingInWindowWithNumber:(int)windowNumber {
  return chrome_test_util::IsLoadingInWindowWithNumber(windowNumber);
}

+ (BOOL)webStateContainsText:(NSString*)text
          inWindowWithNumber:(int)windowNumber {
  web::WebState* webState =
      chrome_test_util::GetCurrentWebStateForWindowWithNumber(windowNumber);
  return webState ? web::test::IsWebViewContainingText(
                        webState, base::SysNSStringToUTF8(text))
                  : NO;
}

+ (NSUInteger)mainTabCountInWindowWithNumber:(int)windowNumber {
  return chrome_test_util::GetMainTabCountForWindowWithNumber(windowNumber);
}

+ (NSUInteger)incognitoTabCountInWindowWithNumber:(int)windowNumber {
  return chrome_test_util::GetIncognitoTabCountForWindowWithNumber(
      windowNumber);
}

+ (BOOL)prepareConditionForPageToFinishLoadingInWindowWithNumber:
    (int)windowNumber {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return ![self isLoadingInWindowWithNumber:windowNumber];
  });
}

+ (BOOL)prepareConditionForMainTabCount:(NSUInteger)count
                     inWindowWithNumber:(int)windowNumber {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self mainTabCountInWindowWithNumber:windowNumber] == count;
  });
}

+ (BOOL)prepareConditionForIncognitoTabCount:(NSUInteger)count
                          inWindowWithNumber:(int)windowNumber {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self incognitoTabCountInWindowWithNumber:windowNumber] == count;
  });
}

+ (UIWindow*)keyWindow {
  NSSet<UIScene*>* scenes = UIApplication.sharedApplication.connectedScenes;
  for (UIScene* scene in scenes) {
    UIWindowScene* windowScene =
        base::apple::ObjCCastStrict<UIWindowScene>(scene);

    for (UIWindow* window in windowScene.windows) {
      if (window.keyWindow) {
        return window;
      }
    }
  }

  return nil;
}

+ (UIInterfaceOrientation)interfaceOrientation {
  return GetInterfaceOrientation();
}

+ (BOOL)isDuoSimulator {
  return IsDuoSimulator();
}

+ (BOOL)isDuoFoldedLayout {
  UIWindow* window = [self keyWindow];
  return window && IsDuoFoldedLayout(window.traitCollection);
}

+ (BOOL)prepareForSimulatedDuoHingeAngle:(double)angleInDegrees {
  return PrepareForSimulatedDuoHingeAngle(angleInDegrees);
}

+ (BOOL)dispatchSimulatedDuoHingeAngle:(double)angleInDegrees {
  return DispatchSimulatedDuoHingeAngle(angleInDegrees);
}

+ (BOOL)isSimulatedDuoHingePostureSettled:(double)angleInDegrees {
  return IsSimulatedDuoHingePostureSettled(angleInDegrees);
}

+ (BOOL)dispatchSimulatedDuoOrientation:(UIDeviceOrientation)orientation {
  return DispatchSimulatedDuoOrientation(orientation);
}

+ (BOOL)isSimulatedDuoOrientationSettled:(UIDeviceOrientation)orientation {
  return IsSimulatedDuoOrientationSettled(orientation);
}

#pragma mark - WebState Utilities (EG2)

+ (NSError*)tapWebStateElementInIFrameWithID:(NSString*)elementID {
  bool success = web::test::TapWebViewElementWithIdInIframe(
      chrome_test_util::GetCurrentWebState(),
      base::SysNSStringToUTF8(elementID));
  if (!success) {
    return testing::NSErrorWithLocalizedDescription([NSString
        stringWithFormat:@"Failed to tap element with ID=%@", elementID]);
  }

  return nil;
}

+ (NSError*)tapWebStateElementWithID:(NSString*)elementID {
  NSError* error = nil;
  bool success = web::test::TapWebViewElementWithId(
      chrome_test_util::GetCurrentWebState(),
      base::SysNSStringToUTF8(elementID), &error);
  if (!success || error) {
    NSString* errorDescription =
        [NSString stringWithFormat:
                      @"Failed to tap web state element with ID=%@! Error: %@",
                      elementID, error];
    return testing::NSErrorWithLocalizedDescription(errorDescription);
  }
  return nil;
}

+ (BOOL)webStateContainsTextInIFrame:(NSString*)text {
  return web::test::IsWebViewContainingTextInFrame(
      chrome_test_util::GetCurrentWebState(), base::SysNSStringToUTF8(text));
}

+ (NSError*)submitWebStateFormWithID:(NSString*)formID {
  bool success = web::test::SubmitWebViewFormWithId(
      chrome_test_util::GetCurrentWebState(), base::SysNSStringToUTF8(formID));

  if (!success) {
    NSString* errorString =
        [NSString stringWithFormat:@"Failed to submit form with ID=%@", formID];
    return testing::NSErrorWithLocalizedDescription(errorString);
  }

  return nil;
}

+ (BOOL)webStateContainsElement:(ElementSelector*)selector {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  return web_state &&
         web::test::IsWebViewContainingElement(web_state, selector);
}

+ (BOOL)webStateContainsText:(NSString*)text {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  return web_state && web::test::IsWebViewContainingText(
                          web_state, base::SysNSStringToUTF8(text));
}

+ (BOOL)webStateContainsLoadedImage:(NSString*)imageID {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  return web_state && web::test::IsWebViewContainingImage(
                          base::SysNSStringToUTF8(imageID), web_state,
                          web::test::IMAGE_STATE_LOADED);
}

+ (BOOL)webStateContainsBlockedImage:(NSString*)imageID {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  return web_state && web::test::IsWebViewContainingImage(
                          base::SysNSStringToUTF8(imageID), web_state,
                          web::test::IMAGE_STATE_BLOCKED);
}

+ (BOOL)webStateZoomScaleCloseTo:(CGFloat)scale {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  if (!web_state) {
    return NO;
  }

  CGFloat current_scale =
      [[web_state->GetWebViewProxy() scrollViewProxy] zoomScale];
  return (current_scale > (scale - 0.05)) && (current_scale < (scale + 0.05));
}

+ (BOOL)prepareConditionForWebStateZoomScale:(CGFloat)scale {
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self webStateZoomScaleCloseTo:scale];
  });
}

+ (void)signOutAndClearIdentitiesWithCompletion:(ProceduralBlock)completion {
  chrome_test_util::SignOutAndClearIdentities(completion);
}

+ (BOOL)hasIdentities {
  return chrome_test_util::HasIdentities();
}

+ (NSString*)webStateVisibleURL {
  return base::SysUTF8ToNSString(
      chrome_test_util::GetCurrentWebState()->GetVisibleURL().spec());
}

+ (BOOL)prepareConditionForWebStateVisibleURL:(NSString*)spec {
  GURL expectedURL(base::SysNSStringToUTF8(spec));
  return InAppWaiter::Get().PrepareCondition(^bool {
    web::WebState* webState = chrome_test_util::GetCurrentWebState();
    return webState && webState->GetVisibleURL() == expectedURL;
  });
}

+ (NSString*)webStateLastCommittedURL {
  return base::SysUTF8ToNSString(
      chrome_test_util::GetCurrentWebState()->GetLastCommittedURL().spec());
}

+ (NSError*)purgeCachedWebViewPages {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  web_state->SetWebUsageEnabled(false);
  if (!chrome_test_util::RemoveBrowsingCache()) {
    return testing::NSErrorWithLocalizedDescription(
        @"Fail to purge cached web view pages.");
  }

  // Attempt to deflake WebKit sometimes still holding on to the browser cache
  // with a larger hammer.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath library_dir = base::apple::GetUserLibraryPath();
  base::FilePath webkit_cache_dir = library_dir.Append("WebKit");
  DeletePathRecursively(webkit_cache_dir);

  web_state->SetWebUsageEnabled(true);
  web_state->GetNavigationManager()->LoadIfNecessary();

  return nil;
}

+ (void)stopAllWebStatesLoading {
  if (!chrome_test_util::GetForegroundActiveScene()) {
    return;
  }
  WebStateList* web_state_list =
      chrome_test_util::GetForegroundActiveScene()
          .browserProviderInterface.currentBrowser->GetWebStateList();
  for (int index = 0; index < web_state_list->count(); ++index) {
    web::WebState* web_state = web_state_list->GetWebStateAt(index);
    if (web_state->IsLoading()) {
      web_state->Stop();
    }
  }
}

+ (void)openSettingsInWindowWithNumber:(int)windowNumber {
  SceneState* scene = [self sceneStateWithNumber:windowNumber];
  Browser* browser = scene.browserProviderInterface.mainBrowser;
  id<SceneCommands> handler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  [handler showSettingsFromViewController:nil];
}

+ (void)showTabSwitcherInWindowWithNumber:(int)windowNumber {
  SceneState* scene = [self sceneStateWithNumber:windowNumber];
  Browser* browser = scene.browserProviderInterface.mainBrowser;
  id<SceneCommands> handler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  [handler displayTabGridInMode:TabGridOpeningMode::kDefault];
}

#pragma mark - URL Utilities (EG2)

+ (NSString*)displayTitleForURL:(NSString*)URL {
  return base::SysUTF16ToNSString(
      web::GetDisplayTitleForUrl(GURL(base::SysNSStringToUTF8(URL))));
}

#pragma mark - Sync Utilities (EG2)

+ (int)numberOfSyncEntitiesWithType:(syncer::DataType)type {
  return chrome_test_util::GetNumberOfSyncEntities(type);
}

+ (void)disconnectFakeSyncServerNetwork {
  fake_server::FakeServerHttpPostProvider::DisableNetwork();
}

+ (void)connectFakeSyncServerNetwork {
  fake_server::FakeServerHttpPostProvider::EnableNetwork();
}

+ (void)addFakeSyncServerBookmarkWithURL:(NSString*)URL title:(NSString*)title {
  chrome_test_util::AddBookmarkToFakeSyncServer(base::SysNSStringToUTF8(URL),
                                                base::SysNSStringToUTF8(title));
}

+ (void)addFakeSyncServerLegacyBookmarkWithURL:(NSString*)URL
                                         title:(NSString*)title
                     originator_client_item_id:
                         (NSString*)originator_client_item_id {
  chrome_test_util::AddLegacyBookmarkToFakeSyncServer(
      base::SysNSStringToUTF8(URL), base::SysNSStringToUTF8(title),
      base::SysNSStringToUTF8(originator_client_item_id));
}

+ (void)addFakeSyncServerHistoryVisit:(NSURL*)URL {
  chrome_test_util::AddHistoryVisitToFakeSyncServer(net::GURLWithNSURL(URL));
}

+ (void)addFakeSyncServerDeviceInfo:(NSString*)deviceName
               lastUpdatedTimestamp:(base::Time)lastUpdatedTimestamp {
  chrome_test_util::AddDeviceInfoToFakeSyncServer(
      base::SysNSStringToUTF8(deviceName), lastUpdatedTimestamp);
}

+ (void)addFakeSyncServerSendTabToSelfEntryWithURL:(NSString*)URL
                                             title:(NSString*)title
                                        deviceName:(NSString*)deviceName
                                  targetDeviceGUID:(NSString*)targetDeviceGUID {
  chrome_test_util::AddSendTabToSelfEntryToFakeSyncServer(
      GURL(base::SysNSStringToUTF8(URL)), base::SysNSStringToUTF8(title),
      base::SysNSStringToUTF8(deviceName),
      base::SysNSStringToUTF8(targetDeviceGUID));
}

+ (NSString*)addFakeSendTabToSelfEntryWithURL:(NSString*)url
                                        title:(NSString*)title
                                formFieldData:
                                    (NSDictionary<NSString*, NSString*>*)
                                        formFieldData {
  std::map<std::string, std::string> formFields;
  for (NSString* key in formFieldData) {
    formFields[base::SysNSStringToUTF8(key)] =
        base::SysNSStringToUTF8(formFieldData[key]);
  }

  std::string guid = chrome_test_util::AddSendTabToSelfEntryToFakeSyncServer(
      GURL(base::SysNSStringToUTF8(url)), base::SysNSStringToUTF8(title),
      "target_device", "cache_guid_target_device", formFields);

  return base::SysUTF8ToNSString(guid);
}

+ (NSString*)addFakeSendTabToSelfEntryWithURL:(NSString*)url
                                        title:(NSString*)title
                                 textFragment:(NSString*)textFragment {
  std::string guid = chrome_test_util::AddSendTabToSelfEntryToFakeSyncServer(
      GURL(base::SysNSStringToUTF8(url)), base::SysNSStringToUTF8(title),
      "target_device", "cache_guid_target_device", /*form_fields=*/{},
      base::SysNSStringToUTF8(textFragment));

  return base::SysUTF8ToNSString(guid);
}

+ (BOOL)hasSendTabToSelfEntryWithGUID:(NSString*)guid {
  ProfileIOS* original_profile = chrome_test_util::GetOriginalProfile();
  send_tab_to_self::SendTabToSelfSyncService* service =
      SendTabToSelfSyncServiceFactory::GetForProfile(original_profile);
  if (!service || !service->GetSendTabToSelfModel()) {
    return NO;
  }
  send_tab_to_self::SendTabToSelfModel* model =
      service->GetSendTabToSelfModel();
  return model->GetEntryByGUID(base::SysNSStringToUTF8(guid)) != nullptr;
}

+ (BOOL)hasSendTabToSelfTargetDevice:(NSString*)deviceName {
  if (!deviceName.length) {
    return NO;
  }
  ProfileIOS* original_profile = chrome_test_util::GetOriginalProfile();
  if (!original_profile) {
    return NO;
  }
  send_tab_to_self::SendTabToSelfSyncService* service =
      SendTabToSelfSyncServiceFactory::GetForProfile(original_profile);
  if (!service) {
    return NO;
  }
  send_tab_to_self::SendTabToSelfModel* model =
      service->GetSendTabToSelfModel();
  if (!model || !model->IsReady()) {
    return NO;
  }
  const std::string target_device_name = base::SysNSStringToUTF8(deviceName);
  for (const auto& device : model->GetTargetDeviceInfoSortedList()) {
    if (device.device_name == target_device_name) {
      return YES;
    }
  }
  return NO;
}

+ (BOOL)prepareConditionForSendTabToSelfEntryWithGUID:(NSString*)guid {
  NSString* expectedGUID = [guid copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self hasSendTabToSelfEntryWithGUID:expectedGUID];
  });
}

+ (BOOL)prepareConditionForSendTabToSelfTargetDevice:(NSString*)deviceName {
  NSString* expectedDeviceName = [deviceName copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    return [self hasSendTabToSelfTargetDevice:expectedDeviceName];
  });
}

+ (NSString*)textFragmentForSendTabToSelfEntryWithURL:(NSString*)URL {
  send_tab_to_self::SendTabToSelfSyncService* service =
      SendTabToSelfSyncServiceFactory::GetForProfile(
          chrome_test_util::GetOriginalProfile());
  if (!service || !service->GetSendTabToSelfModel()) {
    return nil;
  }

  send_tab_to_self::SendTabToSelfModel* model =
      service->GetSendTabToSelfModel();
  std::string target_url = base::SysNSStringToUTF8(URL);

  for (const std::string& guid : model->GetAllGuids()) {
    const send_tab_to_self::SendTabToSelfEntry* entry =
        model->GetEntryByGUID(guid);

    if (!entry || entry->GetURL().spec() != target_url) {
      continue;
    }

    const std::string& text_start =
        entry->GetPageContext().scroll_position.text_fragment.text_start;

    if (!text_start.empty()) {
      return base::SysUTF8ToNSString(text_start);
    }
  }

  return nil;
}

+ (void)addHistoryServiceTypedURL:(NSString*)URL {
  chrome_test_util::AddTypedURLToClient(GURL(base::SysNSStringToUTF8(URL)));
}

+ (void)addHistoryServiceTypedURL:(NSString*)URL
                   visitTimestamp:(base::Time)visitTimestamp {
  chrome_test_util::AddTypedURLToClient(GURL(base::SysNSStringToUTF8(URL)),
                                        visitTimestamp);
}

+ (void)setHistoryServiceTitle:(NSString*)title forPage:(NSString*)URL {
  chrome_test_util::SetPageTitle(GURL(base::SysNSStringToUTF8(URL)),
                                 base::SysNSStringToUTF16(title));
}

+ (void)deleteHistoryServiceTypedURL:(NSString*)URL {
  chrome_test_util::DeleteTypedUrlFromClient(
      GURL(base::SysNSStringToUTF8(URL)));
}

+ (BOOL)isURL:(NSString*)spec presentOnClient:(BOOL)expectPresent {
  NSError* error = nil;
  GURL URL(base::SysNSStringToUTF8(spec));
  BOOL success =
      chrome_test_util::IsUrlPresentOnClient(URL, expectPresent, &error);
  return success && !error;
}

+ (void)
    addUserDemographicsToSyncServerWithBirthYear:(int)rawBirthYear
                                          gender:
                                              (metrics::UserDemographicsProto::
                                                   Gender)gender {
  chrome_test_util::AddUserDemographicsToSyncServer(rawBirthYear, gender);
}

+ (void)clearAutofillProfileWithGUID:(NSString*)GUID {
  std::string utfGUID = base::SysNSStringToUTF8(GUID);
  chrome_test_util::ClearAutofillProfile(utfGUID);
}

+ (void)addAutofillProfileToFakeSyncServerWithGUID:(NSString*)GUID
                               autofillProfileName:(NSString*)fullName {
  std::string utfGUID = base::SysNSStringToUTF8(GUID);
  std::string utfFullName = base::SysNSStringToUTF8(fullName);
  chrome_test_util::AddAutofillProfileToFakeSyncServer(utfGUID, utfFullName);
}

+ (BOOL)isAutofillProfilePresentWithGUID:(NSString*)GUID
                     autofillProfileName:(NSString*)fullName {
  std::string utfGUID = base::SysNSStringToUTF8(GUID);
  std::string utfFullName = base::SysNSStringToUTF8(fullName);
  return chrome_test_util::IsAutofillProfilePresent(utfGUID, utfFullName);
}

+ (NSError*)waitForSyncTransportStateActiveWithTimeout:
    (base::TimeDelta)timeout {
  bool success = WaitUntilConditionOrTimeout(timeout, ^{
    ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
    DCHECK(profile);
    syncer::SyncService* syncService =
        SyncServiceFactory::GetForProfile(profile);
    return syncService->GetTransportState() ==
           syncer::SyncService::TransportState::ACTIVE;
  });
  if (!success) {
    ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
    syncer::SyncService* syncService =
        SyncServiceFactory::GetForProfile(profile);
    int state = (int)syncService->GetTransportState();
    NSString* errorDescription = [NSString
        stringWithFormat:
            @"Sync transport must be active, but actual state was: %d", state];
    return testing::NSErrorWithLocalizedDescription(errorDescription);
  }
  return nil;
}

+ (NSString*)syncCacheGUID {
  return base::SysUTF8ToNSString(chrome_test_util::GetSyncCacheGuid());
}

+ (NSError*)waitForSyncInvalidationFields {
  const bool success = WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^{
    return chrome_test_util::VerifySyncInvalidationFieldsPopulated();
  });
  if (!success) {
    return testing::NSErrorWithLocalizedDescription(
        @"The local DeviceInfo doesn't have invalidation fields");
  }
  return nil;
}

+ (BOOL)isFakeSyncServerSetUp {
  return chrome_test_util::IsFakeSyncServerSetUp();
}

+ (void)setUpFakeSyncServer {
  chrome_test_util::SetUpFakeSyncServer();
}

+ (void)tearDownFakeSyncServer {
  chrome_test_util::TearDownFakeSyncServer();
}

+ (void)clearFakeSyncServerData {
  chrome_test_util::ClearFakeSyncServerData();
}

+ (void)flushFakeSyncServerToDisk {
  chrome_test_util::FlushFakeSyncServerToDisk();
}

+ (NSError*)verifyNumberOfSyncEntitiesWithType:(NSUInteger)type
                                          name:(NSString*)name
                                         count:(NSUInteger)count {
  std::string UTF8Name = base::SysNSStringToUTF8(name);
  NSError* __autoreleasing tempError = nil;
  bool success = chrome_test_util::VerifyNumberOfSyncEntitiesWithName(
      (syncer::DataType)type, UTF8Name, count, &tempError);
  NSError* error = tempError;

  if (!success and !error) {
    NSString* errorString =
        [NSString stringWithFormat:@"Expected %zu entities of the %d type.",
                                   count, (syncer::DataType)type];
    return testing::NSErrorWithLocalizedDescription(errorString);
  }

  return error;
}

+ (BOOL)prepareConditionForSyncServerEntitiesWithType:(NSUInteger)type
                                                 name:(NSString*)name
                                                count:(NSUInteger)count {
  NSString* expectedName = [name copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    return ![self verifyNumberOfSyncEntitiesWithType:type
                                                name:expectedName
                                               count:count];
  });
}

+ (NSError*)verifySessionsOnSyncServerWithSpecs:(NSArray<NSString*>*)specs {
  std::multiset<std::string> multisetSpecs;
  for (NSString* spec in specs) {
    multisetSpecs.insert(base::SysNSStringToUTF8(spec));
  }

  NSError* __autoreleasing tempError = nil;
  bool success =
      chrome_test_util::VerifySessionsOnSyncServer(multisetSpecs, &tempError);
  NSError* error = tempError;
  if (!success && !error) {
    error = testing::NSErrorWithLocalizedDescription(
        @"Error occurred during verification sessions.");
  }
  return error;
}

+ (NSError*)verifyHistoryOnSyncServerWithURLs:(NSArray<NSURL*>*)URLs {
  std::multiset<GURL> multisetUrls;
  for (NSURL* url in URLs) {
    multisetUrls.insert(net::GURLWithNSURL(url));
  }

  NSError* __autoreleasing tempError = nil;
  bool success =
      chrome_test_util::VerifyHistoryOnSyncServer(multisetUrls, &tempError);
  NSError* error = tempError;
  if (!success && !error) {
    error = testing::NSErrorWithLocalizedDescription(
        @"Error occurred during verifying history URLs.");
  }
  return error;
}

+ (void)addBookmarkWithSyncPassphrase:(NSString*)syncPassphrase {
  chrome_test_util::AddBookmarkWithSyncPassphrase(
      base::SysNSStringToUTF8(syncPassphrase));
}

+ (void)addSyncPassphrase:(NSString*)syncPassphrase {
  chrome_test_util::AddSyncPassphrase(base::SysNSStringToUTF8(syncPassphrase));
}

+ (BOOL)isSyncHistoryDataTypeSelected {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  DCHECK(profile);
  syncer::SyncService* syncService = SyncServiceFactory::GetForProfile(profile);
  return syncService->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory);
}

#pragma mark - JavaScript Utilities (EG2)

+ (JavaScriptExecutionResult*)executeJavaScript:(NSString*)javaScript {
  return [ChromeEarlGreyAppInterface
      executeJavaScript:javaScript
                inWorld:static_cast<int>(web::ContentWorld::kPageContentWorld)];
}

+ (JavaScriptExecutionResult*)executeJavaScript:(NSString*)javaScript
                                        inWorld:(int)world {
  __block web::WebFrame* main_frame = nullptr;
  bool completed =
      WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
        main_frame =
            chrome_test_util::GetCurrentWebState()
                ->GetWebFramesManager(static_cast<web::ContentWorld>(world))
                ->GetMainWebFrame();
        return main_frame != nullptr;
      });

  if (!main_frame) {
    DLOG(ERROR) << "No main web frame exists.";
    return [[JavaScriptExecutionResult alloc] initWithResult:nil
                                         successfulExecution:NO];
  }

  std::u16string script = base::SysNSStringToUTF16(javaScript);
  __block bool handlerCalled = false;
  __block NSString* blockResult = nil;
  __block NSError* blockError = nil;
  main_frame->ExecuteJavaScript(
      script, base::BindOnce(^(const base::Value* value, NSError* error) {
        handlerCalled = true;
        blockError = error;
        blockResult = SerializedValue(value);
      }));

  completed = WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return handlerCalled;
  });

  DLOG_IF(ERROR, !completed) << "JavaScript execution timed out.";
  DLOG_IF(ERROR, blockError) << "JavaScript execution of:\n"
                             << script << "\nfailed with error:\n"
                             << base::SysNSStringToUTF8(blockError.description);

  BOOL success = completed && !blockError;
  JavaScriptExecutionResult* result =
      [[JavaScriptExecutionResult alloc] initWithResult:blockResult
                                    successfulExecution:success];
  return result;
}

+ (NSString*)mobileUserAgentString {
  return base::SysUTF8ToNSString(
      web::GetWebClient()->GetUserAgent(web::UserAgentType::MOBILE));
}

#pragma mark - Accessibility Utilities (EG2)

+ (NSError*)verifyAccessibilityForCurrentScreen {
  NSError* error = nil;
  BOOL success = chrome_test_util::VerifyAccessibilityForCurrentScreen(&error);
  if (!success || error) {
    NSString* errorDescription = [NSString
        stringWithFormat:@"Accessibility checks failed! Error: %@", error];
    return testing::NSErrorWithLocalizedDescription(errorDescription);
  }
  return nil;
}

#pragma mark - Check features (EG2)

+ (BOOL)isVariationEnabled:(int)variationID {
  variations::VariationsIdsProvider* provider =
      variations::VariationsIdsProvider::GetInstance();
  std::vector<variations::VariationID> ids = provider->GetVariationsVector(
      {variations::GOOGLE_WEB_PROPERTIES_ANY_CONTEXT,
       variations::GOOGLE_WEB_PROPERTIES_FIRST_PARTY});
  return std::ranges::contains(ids, variationID);
}

+ (BOOL)isTriggerVariationEnabled:(int)variationID {
  variations::VariationsIdsProvider* provider =
      variations::VariationsIdsProvider::GetInstance();
  std::vector<variations::VariationID> ids = provider->GetVariationsVector(
      {variations::GOOGLE_WEB_PROPERTIES_TRIGGER_ANY_CONTEXT,
       variations::GOOGLE_WEB_PROPERTIES_TRIGGER_FIRST_PARTY});
  return std::ranges::contains(ids, variationID);
}

+ (BOOL)isUKMEnabled {
  return base::FeatureList::IsEnabled(ukm::kUkmFeature);
}

+ (BOOL)isTestFeatureEnabled {
  return base::FeatureList::IsEnabled(kTestFeature);
}

+ (BOOL)isDemographicMetricsReportingEnabled {
  return base::FeatureList::IsEnabled(metrics::kDemographicMetricsReporting);
}

+ (BOOL)isPageActionMenuEnabled {
  return IsPageActionMenuEnabled();
}

+ (BOOL)appHasLaunchSwitch:(NSString*)launchSwitch {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      base::SysNSStringToUTF8(launchSwitch));
}

+ (BOOL)isCustomWebKitLoadedIfRequested {
  return IsCustomWebKitLoadedIfRequested();
}

+ (BOOL)isMobileModeByDefault {
  web::UserAgentType webClientUserAgent =
      web::GetWebClient()->GetDefaultUserAgent(
          chrome_test_util::GetCurrentWebState(), GURL());

  return webClientUserAgent == web::UserAgentType::MOBILE;
}

+ (BOOL)areMultipleWindowsSupported {
  if (!base::ios::IsMultipleScenesSupported()) {
    return NO;
  }
  SceneState* sceneState = chrome_test_util::GetMainController()
                               .appState.connectedScenes.firstObject;
  return sceneState.multipleScenesAvailable;
}

+ (BOOL)isUseLensToSearchForImageEnabled {
  TemplateURLService* service = ios::TemplateURLServiceFactory::GetForProfile(
      chrome_test_util::GetOriginalProfile());
  return ios::provider::IsLensSupported() &&
         ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET &&
         search_engines::SupportsSearchImageWithLens(service);
}

+ (BOOL)isLensAvailable {
  return lens_availability::IsLensAvailable(
      ios::TemplateURLServiceFactory::GetForProfile(
          chrome_test_util::GetOriginalProfile()));
}

+ (BOOL)isCurrentLayoutBottomOmnibox {
  return IsCurrentLayoutBottomOmnibox(chrome_test_util::GetCurrentBrowser());
}

+ (BOOL)isGlassToolbarEnabled {
  return IsGlassToolbarEnabled();
}

+ (BOOL)isPinnedTabsEnabled {
  return IsPinnedTabsEnabled();
}

+ (BOOL)isAimCobrowseWebSelectionSearchEnabled {
  return IsAimCobrowseWebSelectionSearchEnabled();
}

#pragma mark - ContentSettings

+ (ContentSetting)popupPrefValue {
  return ios::HostContentSettingsMapFactory::GetForProfile(
             chrome_test_util::GetOriginalProfile())
      ->GetDefaultContentSetting(ContentSettingsType::POPUPS, NULL);
}

+ (void)setPopupPrefValue:(ContentSetting)value {
  ios::HostContentSettingsMapFactory::GetForProfile(
      chrome_test_util::GetOriginalProfile())
      ->SetDefaultContentSetting(ContentSettingsType::POPUPS, value);
}

+ (void)resetDesktopContentSetting {
  ios::HostContentSettingsMapFactory::GetForProfile(
      chrome_test_util::GetOriginalProfile())
      ->SetDefaultContentSetting(ContentSettingsType::REQUEST_DESKTOP_SITE,
                                 CONTENT_SETTING_BLOCK);
}

+ (void)setContentSetting:(ContentSetting)setting
    forContentSettingsType:(ContentSettingsType)type {
  ios::HostContentSettingsMapFactory::GetForProfile(
      chrome_test_util::GetOriginalProfile())
      ->SetDefaultContentSetting(type, setting);
}

#pragma mark - Default Utilities (EG2)

+ (void)setUserDefaultsObject:(id)value forKey:(NSString*)defaultName {
  [[NSUserDefaults standardUserDefaults] setObject:value forKey:defaultName];
  [[NSUserDefaults standardUserDefaults] synchronize];
}

+ (void)removeUserDefaultsObjectForKey:(NSString*)key {
  [[NSUserDefaults standardUserDefaults] removeObjectForKey:key];
  [[NSUserDefaults standardUserDefaults] synchronize];
}

+ (id)userDefaultsObjectForKey:(NSString*)key {
  return [[NSUserDefaults standardUserDefaults] objectForKey:key];
}

+ (void)setAppGroupCommandToSearchText:(NSString*)text {
  NSDictionary* searchTextCommand = @{
    @"CommandTime" : [NSDate date],
    @"SourceApp" : @"testApp",
    @"Command" : @"searchtext",
    @"Text" : text,
  };
  NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();
  [sharedDefaults setObject:searchTextCommand
                     forKey:base::SysUTF8ToNSString(
                                app_group::kChromeAppGroupCommandPreference)];
}

+ (void)setAppGroupCommandToIncognitoSearchText:(NSString*)text {
  NSMutableDictionary* searchTextCommand =
      [NSMutableDictionary dictionaryWithDictionary:@{
        @"CommandTime" : [NSDate date],
        @"SourceApp" : @"testApp",
        @"Command" : @"incognitosearchtext",
        @"Text" : text,
      }];
  NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();
  [sharedDefaults setObject:searchTextCommand
                     forKey:base::SysUTF8ToNSString(
                                app_group::kChromeAppGroupCommandPreference)];
}

#pragma mark - Pref Utilities (EG2)

+ (NSString*)localStatePrefValue:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  const PrefService::Preference* pref =
      GetApplicationContext()->GetLocalState()->FindPreference(path);
  return SerializedPref(pref);
}

+ (void)setIntegerValue:(int)value forLocalStatePref:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = GetApplicationContext()->GetLocalState();
  prefService->SetInteger(path, value);
}

+ (void)setTimeValue:(base::Time)value forLocalStatePref:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = GetApplicationContext()->GetLocalState();
  prefService->SetTime(path, value);
}

+ (void)setTimeValue:(base::Time)value forUserPref:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = chrome_test_util::GetOriginalProfile()->GetPrefs();
  prefService->SetTime(path, value);
}

+ (void)setStringValue:(NSString*)value forLocalStatePref:(NSString*)prefName {
  std::string UTF8Value = base::SysNSStringToUTF8(value);
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = GetApplicationContext()->GetLocalState();
  prefService->SetString(path, UTF8Value);
}

+ (void)setStringValue:(NSString*)value forUserPref:(NSString*)prefName {
  std::string UTF8Value = base::SysNSStringToUTF8(value);
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = chrome_test_util::GetOriginalProfile()->GetPrefs();
  prefService->SetString(path, UTF8Value);
}

+ (void)setBoolValue:(BOOL)value forLocalStatePref:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = GetApplicationContext()->GetLocalState();
  prefService->SetBoolean(path, value);
}

+ (NSString*)userPrefValue:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  const PrefService::Preference* pref =
      chrome_test_util::GetOriginalProfile()->GetPrefs()->FindPreference(path);
  return SerializedPref(pref);
}

+ (void)setBoolValue:(BOOL)value forUserPref:(NSString*)prefName {
  chrome_test_util::SetBooleanUserPref(
      chrome_test_util::GetOriginalProfile(),
      base::SysNSStringToUTF8(prefName).c_str(), value);
}

+ (void)setIntegerValue:(int)value forUserPref:(NSString*)prefName {
  chrome_test_util::SetIntegerUserPref(
      chrome_test_util::GetOriginalProfile(),
      base::SysNSStringToUTF8(prefName).c_str(), value);
}

+ (void)setDoubleValue:(double)value forUserPref:(NSString*)prefName {
  chrome_test_util::SetDoubleUserPref(chrome_test_util::GetOriginalProfile(),
                                      base::SysNSStringToUTF8(prefName).c_str(),
                                      value);
}

+ (BOOL)prefWithNameIsDefaultValue:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  const PrefService::Preference* pref =
      GetApplicationContext()->GetLocalState()->FindPreference(path);
  return pref->IsDefaultValue();
}

+ (void)clearUserPrefWithName:(NSString*)prefName {
  PrefService* prefs = chrome_test_util::GetOriginalProfile()->GetPrefs();
  prefs->ClearPref(base::SysNSStringToUTF8(prefName));
}

+ (void)commitPendingUserPrefsWrite {
  PrefService* prefs = chrome_test_util::GetOriginalProfile()->GetPrefs();
  prefs->CommitPendingWrite();
}

+ (void)resetBrowsingDataPrefs {
  PrefService* prefs = chrome_test_util::GetOriginalProfile()->GetPrefs();
  prefs->ClearPref(browsing_data::prefs::kDeleteTimePeriod);
  prefs->ClearPref(browsing_data::prefs::kDeleteBrowsingHistory);
  prefs->ClearPref(browsing_data::prefs::kCloseTabs);
  prefs->ClearPref(browsing_data::prefs::kDeleteCookies);
  prefs->ClearPref(browsing_data::prefs::kDeleteCache);
  prefs->ClearPref(browsing_data::prefs::kDeletePasswords);
  prefs->ClearPref(browsing_data::prefs::kDeleteFormData);
}

+ (void)resetDataForLocalStatePref:(NSString*)prefName {
  std::string path = base::SysNSStringToUTF8(prefName);
  PrefService* prefService = GetApplicationContext()->GetLocalState();
  prefService->ClearPref(path);
}

#pragma mark - Unified Consent utilities

+ (void)setURLKeyedAnonymizedDataCollectionEnabled:(BOOL)enabled {
  UnifiedConsentServiceFactory::GetForProfile(
      chrome_test_util::GetOriginalProfile())
      ->SetUrlKeyedAnonymizedDataCollectionEnabled(enabled);
}

#pragma mark - Keyboard Command Utilities

+ (NSInteger)registeredKeyCommandCount {
  UIViewController* browserViewController = FindBrowserViewController(
      chrome_test_util::GetForegroundActiveScene().window.rootViewController);

  // The BVC delegates its key commands to its next responder,
  // KeyCommandsProvider.
  return browserViewController.nextResponder.keyCommands.count;
}

+ (void)simulatePhysicalKeyboardEvent:(NSString*)input
                                flags:(UIKeyModifierFlags)flags {
  chrome_test_util::SimulatePhysicalKeyboardEvent(flags, input);
}

#pragma mark - Pasteboard utilities

+ (void)clearPasteboardURLs {
  [[UIPasteboard generalPasteboard] setURLs:nil];
}

+ (void)clearPasteboard {
  [[UIPasteboard generalPasteboard] setItems:@[]];
}

+ (BOOL)pasteboardHasImages {
  return [UIPasteboard.generalPasteboard hasImages];
}

+ (NSArray<NSString*>*)pasteboardStrings {
  return [UIPasteboard generalPasteboard].strings;
}

+ (NSString*)pasteboardURLSpec {
  return [UIPasteboard generalPasteboard].URL.absoluteString;
}

+ (void)copyTextToPasteboard:(NSString*)text {
  [UIPasteboard.generalPasteboard setString:text];
}

+ (void)copyLinkAsURLToPasteBoard:(NSString*)link {
  [UIPasteboard.generalPasteboard setURL:[NSURL URLWithString:link]];
}

+ (void)copyImageToPasteboard:(NSData*)imageData {
  [UIPasteboard.generalPasteboard setImage:[UIImage imageWithData:imageData]];
}

#pragma mark - Watcher utilities

+ (void)stopWatcher {
}

#pragma mark - Default Browser Promo Utilities

+ (void)clearDefaultBrowserPromoData {
  ClearDefaultBrowserPromoData();
}

#pragma mark - First Run Utilities

+ (void)writeFirstRunSentinel {
  base::ScopedAllowBlockingForTesting allow_blocking;
  FirstRun::RemoveSentinel();
  base::File::Error fileError;
  FirstRun::CreateSentinel(&fileError);
  FirstRun::LoadSentinelInfo();
  FirstRun::ClearStateForTesting();
  FirstRun::IsChromeFirstRun();
}

+ (void)removeFirstRunSentinel {
  base::ScopedAllowBlockingForTesting allow_blocking;
  if (FirstRun::RemoveSentinel()) {
    FirstRun::LoadSentinelInfo();
    FirstRun::ClearStateForTesting();
    FirstRun::IsChromeFirstRun();
  }
}

+ (bool)hasFirstRunSentinel {
  base::ScopedAllowBlockingForTesting allow_blocking;
  return HasFirstRunSentinel();
}

#pragma mark - Post Restore Utilities

+ (void)writeDeviceRestoreSentinel {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath user_data_path;
  CHECK(base::PathService::Get(ios::DIR_USER_DATA, &user_data_path));
  base::FilePath backed_up_path =
      user_data_path.Append(FILE_PATH_LITERAL("BackedUpSentinel"));
  CHECK(base::WriteFile(backed_up_path, ""));
}

+ (void)removeDeviceRestoreSentinel {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath user_data_path;
  CHECK(base::PathService::Get(ios::DIR_USER_DATA, &user_data_path));
  base::FilePath backed_up_path =
      user_data_path.Append(FILE_PATH_LITERAL("BackedUpSentinel"));
  base::FilePath not_backed_up_path =
      user_data_path.Append(FILE_PATH_LITERAL("NotBackedUpSentinel"));
  base::DeleteFile(backed_up_path);
  base::DeleteFile(not_backed_up_path);
}

#pragma mark - Notification Utilities

+ (void)requestTipsNotification:(TipsNotificationType)type {
  UNUserNotificationCenter* center =
      UNUserNotificationCenter.currentNotificationCenter;

  std::string_view profileName =
      chrome_test_util::GetOriginalProfile()->GetProfileName();
  UNNotificationRequest* request = [UNNotificationRequest
      requestWithIdentifier:kTipsNotificationId
                    content:ContentForTipsNotificationType(type, false,
                                                           profileName)
                    trigger:nil];

  [center addNotificationRequest:request withCompletionHandler:nil];
}

#pragma mark - Shared Tab Groups Utilities

+ (NSError*)waitForMessagingBackendServiceInitialized {
  bool success = WaitUntilConditionOrTimeout(kWaitForMessagingBackend, ^bool {
    ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
    CHECK(profile);
    MessagingBackendService* service =
        MessagingBackendServiceFactory::GetForProfile(profile);
    CHECK(service);
    return service->IsInitialized();
  });
  if (!success) {
    NSString* NSErrorDescription = [NSString
        stringWithFormat:
            @"Failed waiting for MessagingBackendService to initialize"];
    return testing::NSErrorWithLocalizedDescription(NSErrorDescription);
  }
  return nil;
}

+ (UIView*)viewWithAccessibilityID:(NSString*)accessibilityID
                           inViews:(NSArray<UIView*>*)views {
  for (UIView* view in views) {
    if ([view.accessibilityIdentifier isEqualToString:accessibilityID]) {
      return view;
    }
    UIView* subview = [self viewWithAccessibilityID:accessibilityID
                                            inViews:view.subviews];
    if (subview) {
      return subview;
    }
  }
  return nil;
}

+ (UIView*)viewWithAccessibilityID:(NSString*)accessibilityID {
  NSMutableArray<UIWindow*>* windows = [[NSMutableArray alloc] init];
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    UIWindowScene* windowScene =
        base::apple::ObjCCastStrict<UIWindowScene>(scene);
    [windows addObjectsFromArray:windowScene.windows];
  }
  return [self viewWithAccessibilityID:accessibilityID inViews:windows];
}

+ (BOOL)isViewAnimatingWithAccessibilityID:(NSString*)accessibilityID {
  UIView* view = [self viewWithAccessibilityID:accessibilityID];
  if (!view) {
    return NO;
  }
  UIView* current = view;
  while (current) {
    if (current.layer.animationKeys.count > 0) {
      return YES;
    }
    current = current.superview;
  }
  return NO;
}

+ (BOOL)prepareConditionForViewToStopAnimatingWithAccessibilityID:
    (NSString*)accessibilityID {
  NSString* expectedID = [accessibilityID copy];
  return InAppWaiter::Get().PrepareCondition(^bool {
    return ![self isViewAnimatingWithAccessibilityID:expectedID];
  });
}

#pragma mark - UI Utilities

+ (id<GREYAction>)actionToReadScreenFrame:(EDORemoteVariable*)outFrame
                                 safeArea:(EDORemoteVariable*)outSafeArea
                       presentedContainer:(BOOL)presentedContainer {
  return [GREYActionBlock
      actionWithName:@"Read view screen bounds"
         constraints:grey_kindOfClass([UIView class])
        performBlock:^BOOL(id element, __strong NSError** errorOrNil) {
          UIView* view = base::apple::ObjCCastStrict<UIView>(element);
          if (presentedContainer) {
            view = PresentedContainerView(view);
          }
          UIWindow* window = view.window;
          if (!window || !window.screen || CGRectIsEmpty(window.bounds)) {
            if (errorOrNil) {
              *errorOrNil = testing::NSErrorWithLocalizedDescription(
                  @"Matched view has no valid window or screen.");
            }
            return NO;
          }
          CGRect safeBounds =
              UIEdgeInsetsInsetRect(window.bounds, window.safeAreaInsets);
          if (CGRectIsEmpty(safeBounds)) {
            if (errorOrNil) {
              *errorOrNil = testing::NSErrorWithLocalizedDescription(
                  @"Owning window has an empty safe area.");
            }
            return NO;
          }
          CGRect viewBounds = [view convertRect:view.bounds toView:window];
          if (CGRectIsNull(viewBounds) || CGRectIsEmpty(viewBounds)) {
            if (errorOrNil) {
              *errorOrNil = testing::NSErrorWithLocalizedDescription(
                  @"Matched view has an empty frame.");
            }
            return NO;
          }
          id<UICoordinateSpace> screenSpace = window.screen.coordinateSpace;
          outFrame.object =
              [NSValue valueWithCGRect:[window convertRect:viewBounds
                                           toCoordinateSpace:screenSpace]];
          outSafeArea.object =
              [NSValue valueWithCGRect:[window convertRect:safeBounds
                                           toCoordinateSpace:screenSpace]];
          return YES;
        }];
}

+ (id<GREYAction>)actionToDismissContextMenu {
  return [GREYActionBlock
      actionWithName:@"Dismiss context menu"
         constraints:grey_kindOfClass([UIView class])
        performBlock:^BOOL(id element, __strong NSError** errorOrNil) {
          UIView* view = base::apple::ObjCCastStrict<UIView>(element);
          UIWindow* window = view.window;
          if (!window) {
            if (errorOrNil) {
              *errorOrNil = testing::NSErrorWithLocalizedDescription(
                  @"Matched view has no valid window.");
            }
            return NO;
          }
          NSArray<UIWindow*>* windows =
              window.windowScene ? window.windowScene.windows : @[ window ];
          NSMutableArray<UIContextMenuInteraction*>* interactions =
              [[NSMutableArray alloc] init];
          for (UIWindow* sceneWindow in windows) {
            CollectContextMenuInteractions(sceneWindow, interactions);
          }
          if (interactions.count == 0) {
            if (errorOrNil) {
              *errorOrNil = testing::NSErrorWithLocalizedDescription(
                  @"No UIContextMenuInteraction found in window scene.");
            }
            return NO;
          }
          for (UIContextMenuInteraction* interaction in interactions) {
            [interaction dismissMenu];
          }
          return YES;
        }];
}

@end
