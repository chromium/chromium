// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/test/actor_app_interface.h"

#import <memory>
#import <vector>

#import "base/base64.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/no_destructor.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/actor/core/task_source_info.h"
#import "components/autofill/core/browser/foundations/autofill_manager.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/tab_observation_controller.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/page_stability_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/app/tab_test_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

NSString* const kActorAppInterfaceErrorDomain = @"ActorAppInterfaceErrorDomain";

namespace {

constexpr base::TimeDelta kApcFetchingTimeout = base::Seconds(10);

constexpr autofill::FormRendererId kSimulatedFormRendererId(12345);

// Returns the list of task IDs created by this app interface.
std::vector<actor::ActorTaskId>& GetCreatedTaskIds() {
  static base::NoDestructor<std::vector<actor::ActorTaskId>> task_ids;
  return *task_ids;
}

// Enqueues a stop of all tasks previously created via `ActorAppInterface` and
// clears the tracked list.
void StopCreatedTasks(actor::ActorService* service) {
  if (service) {
    for (actor::ActorTaskId task_id : GetCreatedTaskIds()) {
      service->StopTask(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);
    }
  }
  GetCreatedTaskIds().clear();
}

// The tab observation started by `observeCurrentTabScreenshotWithCompletion:`.
std::unique_ptr<actor::TabObservationController>& GetObservationController() {
  static base::NoDestructor<std::unique_ptr<actor::TabObservationController>>
      controller;
  return *controller;
}

// Returns an `ActorTabObservationFailed` error with `description`.
NSError* TabObservationError(NSString* description) {
  return [NSError errorWithDomain:kActorAppInterfaceErrorDomain
                             code:ActorTabObservationFailed
                         userInfo:@{NSLocalizedDescriptionKey : description}];
}

// Ends the observation started by `observeCurrentTabScreenshotWithCompletion:`
// and calls `completion` with the decoded screenshot, or with an error that
// carries the `PageContextWrapperError` so failures are diagnosable.
void OnTabObservationComplete(
    TabScreenshotCompletion completion,
    std::unique_ptr<actor::TabObservationResponse> response) {
  NSData* screenshot = nil;
  NSError* error = nil;
  if (!response) {
    error = TabObservationError(@"No tab observation response.");
  } else if (!response->page_context_response.has_value()) {
    error = TabObservationError([NSString
        stringWithFormat:@"Page context extraction failed with "
                         @"PageContextWrapperError %d.",
                         static_cast<int>(
                             response->page_context_response.error())]);
  } else if (!response->page_context_response.value()) {
    error = TabObservationError(@"Page context extraction returned no data.");
  } else {
    std::optional<std::vector<uint8_t>> decoded = base::Base64Decode(
        response->page_context_response.value()->tab_screenshot());
    if (decoded) {
      screenshot = [NSData dataWithBytes:decoded->data()
                                  length:decoded->size()];
    } else {
      error = TabObservationError(@"Failed to decode the tab screenshot.");
    }
  }
  GetObservationController().reset();
  completion(screenshot, error);
}

// Returns storage for the opt-out policy checker used by EG test tasks. Reset
// in `stopAllTasks` so `WeakPtrFactory` state does not outlive test runs.
std::unique_ptr<actor::NullEnterprisePolicyChecker>& GetPolicyCheckerStorage() {
  static base::NoDestructor<std::unique_ptr<actor::NullEnterprisePolicyChecker>>
      policy_checker;
  return *policy_checker;
}

// Returns a weak pointer to the opt-out policy checker for EG test tasks.
base::WeakPtr<actor::EnterprisePolicyChecker> GetPolicyChecker() {
  std::unique_ptr<actor::NullEnterprisePolicyChecker>& policy_checker =
      GetPolicyCheckerStorage();
  if (!policy_checker) {
    policy_checker = std::make_unique<actor::NullEnterprisePolicyChecker>();
  }

  return policy_checker->GetWeakPtr();
}

// Returns the intervention delegate for tests. Retained statically because
// both `ActorTask` and `ActorTaskFormFillingHandler` hold a weak reference
// to the delegate.
id<ActorTaskInterventionDelegate> GetTestInterventionDelegate() {
  static FakeActorTaskInterventionDelegate* delegate = []() {
    FakeActorTaskInterventionDelegate* d =
        [[FakeActorTaskInterventionDelegate alloc] init];
    d.autoConfirmInterventions = YES;
    d.autoSelectFirstSuggestion = YES;
    return d;
  }();
  return delegate;
}

// Returns the active WebState's main frame AutofillDriverIOS, or nullptr if
// unavailable.
autofill::AutofillDriverIOS* GetMainFrameAutofillDriver() {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  if (!web_state) {
    return nullptr;
  }
  web::WebFramesManager* frames_manager =
      autofill::AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state);
  if (!frames_manager) {
    return nullptr;
  }
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  if (!main_frame) {
    return nullptr;
  }
  return autofill::AutofillDriverIOS::FromWebStateAndWebFrame(web_state,
                                                              main_frame);
}

}  // namespace

@implementation ActorAppInterface

+ (void)executeActionWithProto:(NSData*)actionProto
                    completion:(void (^)(NSError* error))completion {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  if (!profile) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoProfile
               userInfo:@{NSLocalizedDescriptionKey : @"No profile"}]);
    return;
  }

  actor::ActorService* service =
      actor::ActorServiceFactory::GetForProfile(profile);
  if (!service) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoService
               userInfo:@{NSLocalizedDescriptionKey : @"No service"}]);
    return;
  }

  optimization_guide::proto::Action action;
  if (!action.ParseFromArray([actionProto bytes], [actionProto length])) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultInvalidProto
               userInfo:@{NSLocalizedDescriptionKey : @"Invalid proto"}]);
    return;
  }

  StopCreatedTasks(service);
  actor::ActorTaskId task_id = service->CreateTask(actor::ActorTaskOptions(
      "EG Test Task",
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest),
      GetPolicyChecker()));
  GetCreatedTaskIds().push_back(task_id);
  service->SetTaskInterventionDelegate(task_id, GetTestInterventionDelegate());

  std::vector<optimization_guide::proto::Action> actions = {action};

  auto action_performed_callback =
      base::BindOnce(^(actor::PerformActionsResult result) {
        [ActorAppInterface handleActionResults:std::move(result.action_results)
                                    completion:completion];
      });

  service->PerformActions(task_id, std::move(actions),
                          "Executing EG Test action",
                          /*added_writable_mainframe_origins=*/{},
                          std::move(action_performed_callback));
}

+ (void)executeActionsWithProto:(NSData*)actionsProto
                     completion:(void (^)(NSError* error))completion {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  if (!profile) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoProfile
               userInfo:@{NSLocalizedDescriptionKey : @"No profile"}]);
    return;
  }

  actor::ActorService* service =
      actor::ActorServiceFactory::GetForProfile(profile);
  if (!service) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoService
               userInfo:@{NSLocalizedDescriptionKey : @"No service"}]);
    return;
  }

  optimization_guide::proto::Actions actions_proto;
  if (!actions_proto.ParseFromArray([actionsProto bytes],
                                    [actionsProto length])) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultInvalidProto
               userInfo:@{NSLocalizedDescriptionKey : @"Invalid proto"}]);
    return;
  }

  StopCreatedTasks(service);
  actor::ActorTaskId task_id = service->CreateTask(actor::ActorTaskOptions(
      "EG Test Tasks",
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest),
      GetPolicyChecker()));
  GetCreatedTaskIds().push_back(task_id);
  service->SetTaskInterventionDelegate(task_id, GetTestInterventionDelegate());

  std::vector<optimization_guide::proto::Action> actions;
  actions.reserve(actions_proto.actions_size());
  for (const auto& action : actions_proto.actions()) {
    actions.push_back(action);
  }

  auto action_performed_callback =
      base::BindOnce(^(actor::PerformActionsResult result) {
        [ActorAppInterface handleActionResults:std::move(result.action_results)
                                    completion:completion];
      });

  absl::flat_hash_set<url::Origin> addedOrigins;
  for (const std::string& originString :
       actions_proto.task_metadata()
           .security()
           .added_writable_mainframe_origins()) {
    GURL URL(originString);
    if (!URL.is_valid()) {
      continue;
    }
    url::Origin origin = url::Origin::Create(URL);
    if (!origin.opaque()) {
      addedOrigins.insert(std::move(origin));
    }
  }

  service->PerformActions(task_id, std::move(actions),
                          "Executing EG Test actions", std::move(addedOrigins),
                          std::move(action_performed_callback));
}

+ (void)handleActionResults:(std::vector<actor::ActionResult>)results
                 completion:(void (^)(NSError* error))completion {
  if (results.empty()) {
    NSError* error = [NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoActuationResults
               userInfo:@{
                 NSLocalizedDescriptionKey : @"No action results returned"
               }];
    completion(error);
    return;
  }

  for (const actor::ActionResult& result : results) {
    if (!result.tool_result.IsOk()) {
      NSString* errorMsg = base::SysUTF8ToNSString(
          GetToolExecutionResultMessage(result.tool_result));
      NSError* error =
          [NSError errorWithDomain:@"mojom::ActionResultCode"
                              code:(NSInteger)result.tool_result.code()
                          userInfo:@{NSLocalizedDescriptionKey : errorMsg}];
      completion(error);
      return;
    }
  }
  completion(nil);
}

+ (void)fetchLatestAPCWithCompletion:(void (^)(NSData* apcData))completion {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  if (!web_state) {
    completion(nil);
    return;
  }

  // Mirrors the tab observation config in `tab_observation_controller.mm`.
  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder()
          .SetDefaultRichExtraction(true)
          .SetUseRichExtractionWithActionable(true)
          .SetIncludeSameSiteOnly(
              !IsActorTabObservationIncludeCrossSiteFramesEnabled())
          .SetExtractAutofill(true)
          .SetSnapshotCachePolicy(
              PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache)
          .Build();

  // The completion callback keeps `wrapper` alive until extraction ends, then
  // releases it in a posted task, after the callback has returned.
  __block PageContextWrapper* wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state
                  config:config
      completionCallback:base::BindOnce(^(
                             PageContextWrapperCallbackResponse response) {
        NSData* resultData = nil;
        if (response.has_value()) {
          std::string serialized;
          response.value()->SerializeToString(&serialized);
          resultData = [NSData dataWithBytes:serialized.data()
                                      length:serialized.length()];
        }
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(^{
              wrapper = nil;
            }));
        completion(resultData);
      })];
  // Like the tab observation, takes a snapshot: `screenshot_info` is sent only
  // with one. The snapshot completes asynchronously, so this method must not
  // block the main thread while it waits.
  wrapper.shouldGetAnnotatedPageContent = YES;
  wrapper.shouldGetSnapshot = YES;
  [wrapper populatePageContextFieldsAsyncWithTimeout:kApcFetchingTimeout];
}

+ (void)observeCurrentTabScreenshotWithCompletion:
    (TabScreenshotCompletion)completion {
  CHECK(completion);
  web::WebState* webState = chrome_test_util::GetCurrentWebState();
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  actor::ActorService* service =
      profile ? actor::ActorServiceFactory::GetForProfile(profile) : nullptr;
  if (!webState || !service) {
    completion(nil, TabObservationError(@"No WebState or ActorService."));
    return;
  }

  actor::ActorTaskId taskID = service->CreateTask(actor::ActorTaskOptions(
      "EG Test Observation",
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest,
                            /*id=*/std::nullopt),
      GetPolicyChecker()));
  GetCreatedTaskIds().push_back(taskID);

  // Kept alive until the observation completes. Only one observation may be
  // in flight.
  std::unique_ptr<actor::TabObservationController>& controller =
      GetObservationController();
  CHECK(!controller);
  controller = actor::TabObservationController::ObserveTab(
      taskID, service->GetJournal(), webState,
      base::BindOnce(&OnTabObservationComplete, completion));
}

+ (void)waitForPageStabilityWithCompletion:
    (void (^)(NSError* error))completion {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  if (!web_state) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoWebState
               userInfo:@{NSLocalizedDescriptionKey : @"No web state"}]);
    return;
  }

  web::WebFramesManager* frames_manager =
      actor::PageStabilityJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state);
  if (!frames_manager || !frames_manager->GetMainWebFrame()) {
    completion([NSError
        errorWithDomain:kActorAppInterfaceErrorDomain
                   code:ActorToolExecutionResultNoMainFrame
               userInfo:@{NSLocalizedDescriptionKey : @"No main frame"}]);
    return;
  }
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();

  auto callback = base::BindOnce(^(actor::ToolExecutionResult result) {
    if (result.IsOk()) {
      completion(nil);
    } else {
      NSString* errorMsg =
          base::SysUTF8ToNSString(GetToolExecutionResultMessage(result));
      NSError* error =
          [NSError errorWithDomain:@"mojom::ActionResultCode"
                              code:(NSInteger)result.code()
                          userInfo:@{NSLocalizedDescriptionKey : errorMsg}];
      completion(error);
    }
  });

  actor::PageStabilityJavaScriptFeature::GetInstance()->WaitForStability(
      main_frame->AsWeakPtr(), std::move(callback));
}

+ (void)setControlState:(actor::ActorControlState)controlState
     forWebStateAtIndex:(int)index {
  Browser* browser = chrome_test_util::GetMainBrowser();
  if (!browser || !browser->GetWebStateList()) {
    return;
  }
  WebStateList* webStateList = browser->GetWebStateList();
  if (index < 0 || index >= webStateList->count()) {
    return;
  }
  web::WebState* webState = webStateList->GetWebStateAt(index);
  if (!webState) {
    return;
  }
  if (ActorTabHelper* tabHelper = ActorTabHelper::FromWebState(webState)) {
    tabHelper->SetControlState(controlState);
  }
}

+ (void)simulateInFlightAutofillPredictions {
  autofill::AutofillDriverIOS* driver = GetMainFrameAutofillDriver();
  if (!driver) {
    return;
  }
  const autofill::FormGlobalId forms[] = {autofill::FormGlobalId(
      driver->GetFrameToken(), kSimulatedFormRendererId)};
  driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnBeforeLoadedServerPredictions,
      forms);
}

+ (void)resolveInFlightAutofillPredictions {
  autofill::AutofillDriverIOS* driver = GetMainFrameAutofillDriver();
  if (!driver) {
    return;
  }
  const autofill::FormGlobalId forms[] = {autofill::FormGlobalId(
      driver->GetFrameToken(), kSimulatedFormRendererId)};
  driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnAfterLoadedServerPredictions,
      forms);
}

+ (void)stopAllTasks {
  // Drops an observation that outlived its test, e.g. after a timeout.
  GetObservationController().reset();
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  if (!profile) {
    return;
  }
  StopCreatedTasks(actor::ActorServiceFactory::GetForProfile(profile));
  GetPolicyCheckerStorage().reset();
}

+ (int32_t)currentWindowID {
  Browser* browser = chrome_test_util::GetCurrentBrowser();
  if (!browser) {
    return -1;
  }
  ActorBrowserAgent* agent = ActorBrowserAgent::FromBrowser(browser);
  if (!agent) {
    return -1;
  }
  return agent->browser_id().id();
}
@end
