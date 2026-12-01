// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/search_with/ui_bundled/search_with_mediator.h"

#import <memory>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "components/contextual_search/contextual_search_context_controller.h"
#import "components/contextual_search/contextual_search_metrics_recorder.h"
#import "components/contextual_search/contextual_search_service.h"
#import "components/contextual_search/contextual_search_session_handle.h"
#import "components/enterprise/data_controls/core/browser/features.h"
#import "components/lens/lens_overlay_invocation_source.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_edit_menu_utils.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_util.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/web_selection/model/web_selection_response.h"
#import "ios/chrome/browser/web_selection/model/web_selection_tab_helper.h"
#import "ios/chrome/grit/ios_strings.h"
#import "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {
typedef void (^ProceduralBlockWithItemArray)(NSArray<UIMenuElement*>*);
typedef void (^ProceduralBlockWithBlockWithItemArray)(
    ProceduralBlockWithItemArray);

// Character limit for the search with feature.
const NSUInteger kSearchWithCharacterLimit = 200;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class SearchWithContext {
  kNormalGoogle = 0,
  kNormalOther = 1,
  kIncognitoGoogle = 2,
  kIncognitoOther = 3,
  kMaxValue = kIncognitoOther
};

// Log an event when user triggers search with.
void LogTrigger(bool incognito, bool search_engine_google) {
  SearchWithContext context;
  if (incognito) {
    context = search_engine_google ? SearchWithContext::kIncognitoGoogle
                                   : SearchWithContext::kIncognitoOther;
  } else {
    context = search_engine_google ? SearchWithContext::kNormalGoogle
                                   : SearchWithContext::kNormalOther;
  }
  base::UmaHistogramEnumeration("IOS.SearchWith.Trigger", context);
}

// Log the number of characters selected.
void LogSelectedNumberChar(NSUInteger textLength) {
  base::UmaHistogramCounts1000("IOS.SearchWith.CharSelected", textLength);
}

}  // namespace

@interface SearchWithMediator ()

// Whether the mediator is handling search with for an incognito tab.
@property(nonatomic, assign) BOOL incognito;

@end

@implementation SearchWithMediator {
  // The service to retrieve default search engine URL.
  raw_ptr<TemplateURLService> _templateURLService;
  // The service to determine AIM eligibility.
  raw_ptr<AimEligibilityService> _aimEligibilityService;
  // The browser agent for cobrowse.
  raw_ptr<CobrowseBrowserAgent> _cobrowseBrowserAgent;
  // The service for creating contextual search sessions.
  raw_ptr<contextual_search::ContextualSearchService> _contextualSearchService;
  // The profile preference service.
  raw_ptr<PrefService> _prefService;
  // The contextual search session handle for generating the AIM search URL.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      _contextualSearchSession;
}

- (instancetype)
    initWithTemplateURLService:(TemplateURLService*)templateURLService
         aimEligibilityService:(AimEligibilityService*)aimEligibilityService
          cobrowseBrowserAgent:(CobrowseBrowserAgent*)cobrowseBrowserAgent
       contextualSearchService:
           (contextual_search::ContextualSearchService*)contextualSearchService
                   prefService:(PrefService*)prefService
                     incognito:(BOOL)incognito {
  if ((self = [super init])) {
    _incognito = incognito;
    _templateURLService = templateURLService;
    _aimEligibilityService = aimEligibilityService;
    _cobrowseBrowserAgent = cobrowseBrowserAgent;
    _contextualSearchService = contextualSearchService;
    _prefService = prefService;
  }
  return self;
}

- (void)shutdown {
  _contextualSearchSession.reset();
  _templateURLService = nullptr;
  _aimEligibilityService = nullptr;
  _cobrowseBrowserAgent = nullptr;
  _contextualSearchService = nullptr;
  _prefService = nullptr;
}

#pragma mark - Private

// Whether a search can be performed on the current page presented in
// `webState`.
- (BOOL)canPerformSearchInWebState:(web::WebState*)webState {
  if (!webState) {
    return NO;
  }

  data_controls::DataControlsTabHelper* dataControlsTabHelper =
      data_controls::DataControlsTabHelper::FromWebState(webState);
  CHECK(dataControlsTabHelper);
  if (!dataControlsTabHelper->IsSearchWithAllowed()) {
    return NO;
  }

  WebSelectionTabHelper* tabHelper =
      WebSelectionTabHelper::FromWebState(webState);
  if (!tabHelper || !tabHelper->CanRetrieveSelectedText() ||
      !self.sceneHandler || !_templateURLService ||
      !_templateURLService->GetDefaultSearchProvider()) {
    return NO;
  }
  return YES;
}

// The title for the `Search with` button.
- (NSString*)buttonTitle {
  if (ExplainGeminiEditMenuPosition() ==
      PositionForExplainGeminiEditMenu::kAdjacent) {
    return l10n_util::GetNSStringF(
        IDS_IOS_SEARCH_WITH_TITLE_PROVIDER_SEARCH,
        _templateURLService->GetDefaultSearchProvider()->short_name());
  }
  return l10n_util::GetNSStringF(
      IDS_IOS_SEARCH_WITH_TITLE_SEARCH_WITH,
      _templateURLService->GetDefaultSearchProvider()->short_name());
}

// Fetches the selection in the web page. On success, trigger a search on the
// selection. This is used on iOS26 where the action must be added before the
// selection is retrieved.
- (void)fetchSelectionForWebState:(base::WeakPtr<web::WebState>)weakWebState {
  if (!weakWebState) {
    return;
  }
  web::WebState* webState = weakWebState.get();
  if (![self canPerformSearchInWebState:webState]) {
    return;
  }
  WebSelectionTabHelper* tabHelper =
      WebSelectionTabHelper::FromWebState(webState);
  __weak __typeof(self) weakSelf = self;
  tabHelper->GetSelectedText(base::BindOnce(^(WebSelectionResponse* response) {
    if (weakSelf && response.valid && response.selectedText.length) {
      [weakSelf maybeTriggerSearchForText:response.selectedText
                                 webState:weakWebState];
    }
  }));
}

// Fetches the selection in the web page. On success, add the action in the menu
// to trigger a search.
- (void)addItemForWebState:(base::WeakPtr<web::WebState>)weakWebState
            withCompletion:(ProceduralBlockWithItemArray)completion {
  if (!weakWebState) {
    completion(@[]);
    return;
  }
  web::WebState* webState = weakWebState.get();
  if (![self canPerformSearchInWebState:webState]) {
    completion(@[]);
    return;
  }
  WebSelectionTabHelper* tabHelper =
      WebSelectionTabHelper::FromWebState(webState);

  __weak __typeof(self) weakSelf = self;
  tabHelper->GetSelectedText(base::BindOnce(^(WebSelectionResponse* response) {
    if (weakSelf) {
      [weakSelf addItemWithResponse:response
                           webState:weakWebState
                         completion:completion];
    } else {
      completion(@[]);
    }
  }));
}

// Adds the search button if the selection is valid.
- (void)addItemWithResponse:(WebSelectionResponse*)response
                   webState:(base::WeakPtr<web::WebState>)weakWebState
                 completion:(ProceduralBlockWithItemArray)completion {
  if (!response.valid || !_templateURLService ||
      !_templateURLService->GetDefaultSearchProvider()) {
    completion(@[]);
    return;
  }
  NSString* text = response.selectedText;
  NSString* searchWithMenuTitle = [self buttonTitle];
  if ([[text
          stringByTrimmingCharactersInSet:[NSCharacterSet
                                              whitespaceAndNewlineCharacterSet]]
          length] == 0u ||
      [text length] > kSearchWithCharacterLimit ||
      [searchWithMenuTitle length] == 0) {
    completion(@[]);
    return;
  }

  __weak __typeof(self) weakSelf = self;
  UIAction* action = [self actionWithHandler:^(UIAction* a) {
    [weakSelf maybeTriggerSearchForText:text webState:weakWebState];
  }];
  completion(@[ action ]);
}

// Performs an async data controls check, and triggers the search if allowed.
- (void)maybeTriggerSearchForText:(NSString*)text
                         webState:(base::WeakPtr<web::WebState>)weakWebState {
  __weak __typeof(self) weakSelf = self;
  auto on_allowed = base::BindOnce(^(bool allowed) {
    [weakSelf executeSearchForText:text
        allowedByDataControlsRulesPolicy:allowed];
  });

  if (!data_controls::DataControlsTabHelper::IsSearchWithFeatureEnabled()) {
    std::move(on_allowed).Run(true);
    return;
  }

  if (!weakWebState) {
    // Feature is enabled but the web state is destroyed.
    // Block to prevent potential data exfiltration.
    return;
  }

  data_controls::DataControlsTabHelper* tabHelper =
      data_controls::DataControlsTabHelper::FromWebState(weakWebState.get());
  CHECK(tabHelper);
  tabHelper->ShouldAllowSearchWith(text.length, std::move(on_allowed));
}

// Executes a search for `text` if `allowedByDataControlsRulesPolicy` is YES.
- (void)executeSearchForText:(NSString*)text
    allowedByDataControlsRulesPolicy:(BOOL)allowedByDataControlsRulesPolicy {
  if (!allowedByDataControlsRulesPolicy) {
    return;
  }
  if (!_templateURLService ||
      !_templateURLService->GetDefaultSearchProvider()) {
    return;
  }
  GURL searchURL =
      _templateURLService->GenerateSearchURLForDefaultSearchProvider(
          base::SysNSStringToUTF16(text));
  if (!searchURL.is_valid()) {
    return;
  }
  const TemplateURL* defaultSearchEngine =
      _templateURLService->GetDefaultSearchProvider();
  const BOOL isDefaultSearchEngineGoogle =
      defaultSearchEngine->GetEngineType(
          _templateURLService->search_terms_data()) ==
      SearchEngineType::SEARCH_ENGINE_GOOGLE;

  BOOL incognito = self.incognito;
  LogTrigger(incognito, isDefaultSearchEngineGoogle);
  LogSelectedNumberChar([text length]);

  if (isDefaultSearchEngineGoogle && !incognito && _cobrowseBrowserAgent &&
      _contextualSearchService &&
      IsAimCobrowseWebSelectionSearchEligible(_aimEligibilityService,
                                              _prefService)) {
    [self startCobrowseSearchForText:text];
    return;
  }

  OpenNewTabCommand* command =
      [[OpenNewTabCommand alloc] initWithURL:searchURL
                                    referrer:web::Referrer()
                                 inIncognito:incognito
                                inBackground:NO
                                    appendTo:OpenPosition::kCurrentTab];
  [self.sceneHandler openURLInNewTab:command];
}

// Creates a contextual search session and generates the AIM URL for `text`.
- (void)startCobrowseSearchForText:(NSString*)text {
  auto configParams = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  configParams->send_lns_surface = false;
  configParams->enable_viewport_images = true;
  configParams->prioritize_suggestions_for_the_first_attached_document = true;

  _contextualSearchSession = _contextualSearchService->CreateSession(
      std::move(configParams),
      contextual_search::ContextualSearchSource::kContextualTasks,
      lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
  if (!_contextualSearchSession) {
    return;
  }
  _contextualSearchSession->NotifySessionStarted();

  auto searchURLRequestInfo =
      std::make_unique<contextual_search::ContextualSearchContextController::
                           CreateSearchUrlRequestInfo>();
  searchURLRequestInfo->search_url_type =
      contextual_search::ContextualSearchContextController::SearchUrlType::kAim;
  searchURLRequestInfo->query_text = base::SysNSStringToUTF8(text);
  searchURLRequestInfo->query_start_time = base::Time::Now();
  searchURLRequestInfo->aim_entry_point =
      omnibox::IOS_CHROME_COBROWSE_SEARCH_WITH;

  __weak __typeof(self) weakSelf = self;
  _contextualSearchSession->CreateSearchUrl(
      std::move(searchURLRequestInfo), base::BindOnce(^(GURL URL) {
        [weakSelf didCreateCobrowseSearchURL:std::move(URL)];
      }));
}

// Invokes the Assistant with a new Cobrowse session once `URL` is generated.
- (void)didCreateCobrowseSearchURL:(GURL)URL {
  if (!_cobrowseBrowserAgent || !URL.is_valid()) {
    return;
  }
  CobrowseContext* context = [[CobrowseContext alloc] initWithURL:URL];
  context.entrypoint = AssistantAimEntrypoint::kWebSelectionSearchWith;
  [context setContextualSearchSession:std::move(_contextualSearchSession)];
  _cobrowseBrowserAgent->SetCobrowseContext(context);
  _cobrowseBrowserAgent->SetSessionActive(true);
  [self.sceneHandler showAssistantWithNewSession];
}

// Returns the action to trigger the search with feature. Calls `handler` on
// activation.
- (UIAction*)actionWithHandler:(void (^)(UIAction*))handler {
  return
      [UIAction actionWithTitle:[self buttonTitle]
                          image:SymbolWithPointSize(SymbolMagnifyingglassCircle,
                                                    kSymbolActionPointSize)
                     identifier:@"chromeAction.searchWith"
                        handler:handler];
}

#pragma mark - EditMenuBuilder

- (void)buildEditMenuWithBuilder:(id<UIMenuBuilder>)builder
                      inWebState:(web::WebState*)webState {
  if (!webState) {
    return;
  }
  if (![self canPerformSearchInWebState:webState]) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  base::WeakPtr<web::WebState> weakWebState = webState->GetWeakPtr();
  if (ShouldShowEditMenuItemsSynchronously()) {
    UIAction* action = [self actionWithHandler:^(UIAction* a) {
      [weakSelf fetchSelectionForWebState:weakWebState];
    }];
    edit_menu::AddElementToChromeMenu(builder, action,
                                      /*primary*/ YES);
  } else {
    ProceduralBlockWithBlockWithItemArray provider =
        ^(ProceduralBlockWithItemArray completion) {
          [weakSelf addItemForWebState:weakWebState withCompletion:completion];
        };
    UIDeferredMenuElement* deferredMenuElement =
        [UIDeferredMenuElement elementWithProvider:provider];
    edit_menu::AddElementToChromeMenu(builder, deferredMenuElement,
                                      /*primary*/ YES);
  }
}

@end
