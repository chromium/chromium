// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"

#import <Foundation/Foundation.h>

#import <cmath>
#import <cstdint>
#import <memory>
#import <optional>
#import <set>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/barrier_closure.h"
#import "base/base64.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/containers/flat_map.h"
#import "base/containers/span.h"
#import "base/functional/bind.h"
#import "base/logging.h"
#import "base/memory/weak_ptr.h"
#import "base/not_fatal_until.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "base/token.h"
#import "base/values.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/optimization_guide/core/page_content_proto_serializer.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/frame_grafter.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_utils.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_metrics.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frame_user_data.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "net/base/schemeful_site.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

// TODO(crbug.com/458081684): Move away from all autofill dependencies once
// the migration in ios/web is done for frame registration.
namespace {

// The default Page Context execution timeout.
base::TimeDelta kDefaultPageContextTimeout = base::Seconds(1);

// Url used for for data urls.
constexpr const char kDataUrl[] = "data:";

// The timeout for waiting for remote frame registration.
base::TimeDelta kRegistrationTimeout = base::Milliseconds(200);

// The key for whether the PageContext should be detached. The value is a
// bool.
constexpr const char kShouldDetachPageContext[] = "shouldDetachPageContext";

// The key for whether a frame returned only eligibility meta tags without
// extracted page content. The value is a bool.
constexpr const char kEligibilityMetaTagsOnlyKey[] = "eligibilityMetaTagsOnly";

// The key for the current node's innerText in the JavaScript object. The
// value is a string.
constexpr const char kCurrentNodeInnerTextDictKey[] = "currentNodeInnerText";

// The key for the children frames in the JavaScript object. The value is an
// array of objects.
constexpr const char kChildrenFramesDictKey[] = "children";

// The key for the PageInteractionInfo of the main frame.
constexpr const char kPageInteractionInfoDictKey[] = "pageInteractionInfo";

// The key for the ViewportGeometry of the main frame.
constexpr const char kViewportGeometryDictKey[] = "viewportGeometry";

// The key for the links of the frame in the JavaScript object. The value is
// an array of objects.
constexpr const char kFrameLinksDictKey[] = "links";

// The key for a link's HREF/URL field in the JavaScript object. The value is
// a string.
constexpr const char kLinkHREFDictKey[] = "href";

// The key for a link's innerText in the JavaScript object. The value is a
// string.
constexpr const char kLinkTextDictKey[] = "linkText";

// The key for the remote frame token.
constexpr const char kRemoteFrameTokenKey[] = "remoteToken";

// The current version of `AnnotatedPageContent` produced by Chrome.
// LINT.IfChange(AnnotatedPageContentVersion)
constexpr optimization_guide::proto::AnnotatedPageContentVersion
    kAnnotatedPageContentVersion = optimization_guide::proto::
        AnnotatedPageContentVersion::ANNOTATED_PAGE_CONTENT_VERSION_1_0;
// LINT.ThenChange(//components/optimization_guide/core/optimization_guide_proto_util.h:AnnotatedPageContentVersion)

// We match Blue*'s PDF size limit of 64 MB.
// TODO(crbug.com/485311221): make this configurable per-provider, e.g.
// via Gemini's configurable params, instead of hardcoding it here.
const NSUInteger kMaxPDFByteLimit = 64 * 1024 * 1024;

// Holds the main frame `DocumentIdentifier` token for the life of the
// document, like `DocumentIdentifierUserData` on desktop, since the actor
// server keys element IDs on it across turns. Unlike desktop, a back/forward
// cache restore gets a new token. The server keeps IDs only for the latest
// document, so this does not change its behavior today.
class MainFrameDocumentIdentifier
    : public web::WebFrameUserData<MainFrameDocumentIdentifier> {
 public:
  MainFrameDocumentIdentifier(const MainFrameDocumentIdentifier&) = delete;
  MainFrameDocumentIdentifier& operator=(const MainFrameDocumentIdentifier&) =
      delete;
  ~MainFrameDocumentIdentifier() override = default;

  // Returns the token of the document in `web_frame`. Creates it on first use.
  static autofill::RemoteFrameToken GetOrCreateToken(web::WebFrame& web_frame) {
    CreateForWebFrame(&web_frame);
    return FromWebFrame(&web_frame)->token_;
  }

 private:
  friend class web::WebFrameUserData<MainFrameDocumentIdentifier>;

  explicit MainFrameDocumentIdentifier(web::WebFrame* web_frame) {}

  const autofill::RemoteFrameToken token_ =
      autofill::RemoteFrameToken(base::UnguessableToken::Create());
};

// Returns the unique ID of the last committed `NavigationItem` of
// `web_state`, or 0 if there is none. Uses the const overload of
// `GetNavigationManager()`, which does not force realization.
int LastCommittedNavigationItemID(const web::WebState& web_state) {
  const web::NavigationManager* navigation_manager =
      web_state.GetNavigationManager();
  const web::NavigationItem* item =
      navigation_manager ? navigation_manager->GetLastCommittedItem() : nullptr;
  return item ? item->GetUniqueID() : 0;
}

// CSS-pixel outset applied to screenshot redaction boxes before scaling so
// fractional-zoom viewport snapping and integer box rounding cannot leave a
// sensitive field edge unredacted.
constexpr CGFloat kRedactionBoxOutsetCssPx = 1.0;

// Scales `box` by `zoom_scale` using `floor` on minimum edges and `ceil` on
// maximum edges, zeroing both dimensions if either is non-positive. Assumes
// `box` is non-null and `zoom_scale` is finite and positive.
void ScaleIframeBoundingBoxFailClosed(
    optimization_guide::proto::BoundingRect* box,
    CGFloat zoom_scale) {
  const double scale{zoom_scale};
  const double x = base::strict_cast<double>(box->x());
  const double y = base::strict_cast<double>(box->y());
  const double min_x = std::floor(x * scale);
  const double min_y = std::floor(y * scale);
  box->set_x(base::saturated_cast<int32_t>(min_x));
  box->set_y(base::saturated_cast<int32_t>(min_y));
  if (box->width() <= 0 || box->height() <= 0) {
    box->set_width(0);
    box->set_height(0);
    return;
  }

  const double max_x =
      std::ceil((x + base::strict_cast<double>(box->width())) * scale);
  const double max_y =
      std::ceil((y + base::strict_cast<double>(box->height())) * scale);
  box->set_width(base::saturated_cast<int32_t>(max_x - min_x));
  box->set_height(base::saturated_cast<int32_t>(max_y - min_y));
}

// Returns the primary signed-in account email for `web_state`'s profile, or
// an empty string when signed out or unavailable.
std::string GetActiveAccountEmail(const web::WebState* web_state) {
  if (!web_state) {
    return std::string();
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  if (!profile) {
    return std::string();
  }
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return std::string();
  }
  return identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
      .email;
}

// Returns true if `url` has not yet been inspected in `checked_urls` and fails
// URL-level `IsPageContextEligible()` with `std::nullopt` meta tags for
// `active_account_email`.
bool IsUncheckedUrlIneligible(const GURL& url,
                              std::string_view active_account_email,
                              std::set<GURL>& checked_urls) {
  if (!checked_urls.insert(url).second) {
    return false;
  }
  return !ios::provider::IsPageContextEligible(url, /*meta_tags=*/std::nullopt,
                                               active_account_email);
}

}  // namespace

@implementation PageContextWrapper {
  base::WeakPtr<web::WebState> _webState;

  // The amount of async tasks this specific instance of the PageContext wrapper
  // needs to complete before executing the `completionCallback`.
  NSInteger _asyncTasksToComplete;

  // The timer which keeps track of the overall execution timeout.
  base::OneShotTimer _timeoutTimer;

  // The timer which keeps track of the registration timeout.
  base::OneShotTimer _registrationTimeoutTimer;

  // The root node of the PageContext's AnnotatedPageContent (APC) tree. This
  // tree is constructed on the fly as values are returned from JavaScript.
  std::unique_ptr<optimization_guide::proto::AnnotatedPageContent> _rootAPCNode;

  // The string which aggregates all iframes' innerTexts.
  std::unique_ptr<std::string> _innerText;

  // Whether the PageContext should be detached. Likely a protected page.
  BOOL _forceDetachPageContext;

  // Whether `PageContextTask::kAnnotatedPageContent` or `kInnerText` metrics
  // timers have been started.
  BOOL _APCOrInnerTextTasksStarted;

  // Whether the PageContext is not extractable.
  BOOL _notExtractable;

  // Whether the PageContext was blocked because it's an unsafe/insecure page.
  BOOL _unsafePageBlocked;

  // The callback to execute once all async work is complete, whichs
  // relinquishes ownership of the PageContext proto to the callback's handler.
  base::OnceCallback<void(PageContextWrapperCallbackResponse)>
      _completionCallback;

  // Unique pointer to the PageContext proto.
  std::unique_ptr<optimization_guide::proto::PageContext> _pageContext;

  // The boxes to redact over the screenshot.
  std::vector<CGRect> _universalBoundingBoxesForRedaction;

  // Raw screenshot image before redaction masking is applied.
  UIImage* _rawScreenshotImage;
  // The current PageContext instance's metrics logger. Only created when async
  // tasks execution is started.
  PageContextWrapperMetrics* _pageContextMetrics;

  // Configuration for page context extraction. Using optional avoids using
  // the constructor.
  std::optional<PageContextWrapperConfig> _config;

  // The SchemefulSite of the main frame, captured synchronously at the start
  // of extraction to prevent TOCTOU race conditions.
  net::SchemefulSite _mainFrameSite;

  // Unique ID of the last committed `NavigationItem` when this wrapper was
  // constructed (i.e. when the `PageContext` url/title were latched). A
  // different ID when extraction starts or completes means that another
  // history entry committed, so the content might not match the url/title.
  int _constructionNavigationItemID;

  // Graft frames across origins.
  FrameGrafter _grafter;

  // TODO(crbug.com/507879464): Add a metric to record the number of focused
  // frames per request to detect anomalies.
  // The identifiers of the traversed frames that reported being focused.
  std::vector<FrameFocusInfo> _focusedFrameInfos;

  // Caches string representations of autofill sections to integers during
  // extraction to ensure consistency across the APC proto.
  base::flat_map<std::string, uint32_t> _autofillSectionNumbers;

  // Whether the registration wait has completed or timed out.
  BOOL _registrationCompletedOrTimedOut;

  // Enforces that execution only happens once.
  BOOL _executionStarted;

  // Primary signed-in account email for `_webState`'s profile, latched when
  // async extraction begins.
  std::string _activeAccountEmail;

  // Maps each frame ID whose DOM metadata passed `IsPageContextEligible()` to
  // the eligibility URL inspected for that frame.
  base::flat_map<std::string, GURL> _inspectedFrameURLs;

  // Eligibility URL of the main frame once its DOM metadata has been inspected
  // and passed `IsPageContextEligible()`.
  std::optional<GURL> _inspectedMainFrameURL;
}

- (instancetype)initWithWebState:(web::WebState*)webState
                          config:(PageContextWrapperConfig)config
              completionCallback:
                  (base::OnceCallback<void(PageContextWrapperCallbackResponse)>)
                      completionCallback {
  CHECK(webState);

  self = [super init];
  if (self) {
    _asyncTasksToComplete = 0;
    _webState = webState->GetWeakPtr();
    _config = config;
    _mainFrameSite = net::SchemefulSite(webState->GetLastCommittedURL());
    _constructionNavigationItemID = LastCommittedNavigationItemID(*webState);
    _completionCallback = std::move(completionCallback);

    // Create the PageContext proto/object.
    _pageContext = std::make_unique<optimization_guide::proto::PageContext>();
    GURL url = _webState->GetLastCommittedURL();
    if (url.SchemeIs(url::kDataScheme)) {
      _pageContext->set_url(kDataUrl);
    } else {
      _pageContext->set_url(url.spec());
    }
    _pageContext->set_title(base::UTF16ToUTF8(_webState->GetTitle()));
  }
  return self;
}

- (instancetype)initWithWebState:(web::WebState*)webState
              completionCallback:
                  (base::OnceCallback<void(PageContextWrapperCallbackResponse)>)
                      completionCallback {
  return [self initWithWebState:webState
                         config:PageContextWrapperConfigBuilder().Build()
             completionCallback:std::move(completionCallback)];
}

- (PageContextWrapperConfig)config {
  return *_config;
}

- (void)dealloc {
  _timeoutTimer.Stop();
  _registrationTimeoutTimer.Stop();
}

- (void)populatePageContextFieldsAsync {
  [self populatePageContextFieldsAsyncWithTimeout:kDefaultPageContextTimeout];
}

- (void)populatePageContextFieldsAsyncWithTimeout:(base::TimeDelta)timeout {
  CHECK(!_executionStarted) << "A PageContextWrapper should only be used once.";
  _executionStarted = YES;

  if (_isLowPriorityExtraction) {
    __weak PageContextWrapper* weakSelf = self;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^{
          [weakSelf populateAsyncFields:timeout];
        }));
    return;
  }

  [self populateAsyncFields:timeout];
}

#pragma mark - Setters

// Sets the flag to enabled/disabled, and increments/decrements accordingly the
// total amount of async tasks gating the completion callback.
- (void)setShouldGetSnapshot:(BOOL)shouldGetSnapshot {
  if (_shouldGetSnapshot == shouldGetSnapshot) {
    return;
  }

  _shouldGetSnapshot = shouldGetSnapshot;
  _asyncTasksToComplete += shouldGetSnapshot ? 1 : -1;
}

// Sets the flag to enabled/disabled, and increments/decrements accordingly the
// total amount of async tasks gating the completion callback.
- (void)setShouldGetFullPagePDF:(BOOL)shouldGetFullPagePDF {
  if (_shouldGetFullPagePDF == shouldGetFullPagePDF) {
    return;
  }

  _shouldGetFullPagePDF = shouldGetFullPagePDF;
  _asyncTasksToComplete += shouldGetFullPagePDF ? 1 : -1;
}

// Sets the flag to enabled/disabled, and increments/decrements accordingly the
// total amount of async tasks gating the completion callback.
- (void)setShouldGetAnnotatedPageContent:(BOOL)shouldGetAnnotatedPageContent {
  if (_shouldGetAnnotatedPageContent == shouldGetAnnotatedPageContent) {
    return;
  }

  _shouldGetAnnotatedPageContent = shouldGetAnnotatedPageContent;

  // Only update `_asyncTasksToComplete` if `_shouldGetInnerText` is false,
  // since they both affect the same async task.
  if (!_shouldGetInnerText) {
    _asyncTasksToComplete += shouldGetAnnotatedPageContent ? 1 : -1;
  }
}

// Sets the flag to enabled/disabled, and increments/decrements accordingly the
// total amount of async tasks gating the completion callback.
- (void)setShouldGetInnerText:(BOOL)shouldGetInnerText {
  if (shouldGetInnerText == _shouldGetInnerText) {
    return;
  }

  _shouldGetInnerText = shouldGetInnerText;

  // Only update `_asyncTasksToComplete` if `_shouldGetAnnotatedPageContent` is
  // false, since they both affect the same async task.
  if (!_shouldGetAnnotatedPageContent) {
    _asyncTasksToComplete += shouldGetInnerText ? 1 : -1;
  }
}

#pragma mark - Private

// Cancels the registration timeout.
- (void)cancelRegistrationTimeout {
  _registrationTimeoutTimer.Stop();
}

// Completes the registration wait then calls `barrier`.
- (void)completeRegistrationWaitWithBarrier:(base::RepeatingClosure)barrier {
  if (_registrationCompletedOrTimedOut) {
    // Avoid double completion.
    return;
  }
  _registrationCompletedOrTimedOut = YES;
  [self cancelRegistrationTimeout];
  barrier.Run();
}

// Returns the registrar.
- (autofill::ChildFrameRegistrar*)frameRegistrar {
  // Returns nullptr if the WebState has been destroyed during async operations.
  if (!_webState) {
    return nullptr;
  }
  return autofill::ChildFrameRegistrar::GetOrCreateForWebState(_webState.get());
}

// Returns the WebFramesManager to use for executing Page Context script on
// frames.
- (web::WebFramesManager*)webFramesManager {
  if (!_webState) {
    return nullptr;
  }
  return _webState->GetWebFramesManager(
      PageContextExtractorJavaScriptFeature::GetInstance()
          ->GetSupportedContentWorld());
}

// Returns YES if the WebState's committed URL, visible URL, or any of its
// WebFrames' URLs is protected.
- (BOOL)hasProtectedURL {
  if (!_webState) {
    return NO;
  }
  if (ios::provider::IsProtectedUrl(_webState->GetLastCommittedURL()) ||
      ios::provider::IsProtectedUrl(_webState->GetVisibleURL())) {
    return YES;
  }
  web::WebFramesManager* manager = [self webFramesManager];
  if (!manager) {
    return NO;
  }
  for (web::WebFrame* webFrame : manager->GetAllWebFrames()) {
    if (webFrame && ios::provider::IsProtectedUrl(webFrame->GetUrl())) {
      return YES;
    }
  }
  return NO;
}

// Returns YES if any uninspected WebState URL (different origin from
// `_inspectedMainFrameURL`) or uninspected WebFrame eligibility URL fails
// URL-level `IsPageContextEligible()` with `std::nullopt` meta tags for
// `_activeAccountEmail`.
- (BOOL)hasUninspectedIneligibleURL {
  if (!_webState) {
    return NO;
  }
  std::set<GURL> checkedURLs;
  const GURL& committedURL = _webState->GetLastCommittedURL();
  const bool committedURLUninspected =
      !_inspectedMainFrameURL.has_value() ||
      !url::IsSameOriginWith(committedURL, *_inspectedMainFrameURL);
  if (committedURLUninspected &&
      IsUncheckedUrlIneligible(committedURL, _activeAccountEmail,
                               checkedURLs)) {
    return YES;
  }
  const GURL& visibleURL = _webState->GetVisibleURL();
  const bool visibleURLUninspected =
      !_inspectedMainFrameURL.has_value() ||
      !url::IsSameOriginWith(visibleURL, *_inspectedMainFrameURL);
  if (visibleURLUninspected &&
      IsUncheckedUrlIneligible(visibleURL, _activeAccountEmail, checkedURLs)) {
    return YES;
  }
  web::WebFramesManager* manager = [self webFramesManager];
  if (!manager) {
    return NO;
  }
  for (web::WebFrame* webFrame : manager->GetAllWebFrames()) {
    if (!webFrame) {
      continue;
    }
    const GURL frameURL =
        PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
            webFrame);
    const auto it = _inspectedFrameURLs.find(webFrame->GetFrameId());
    const bool frameURLUninspected =
        it == _inspectedFrameURLs.end() || it->second != frameURL;
    if (frameURLUninspected &&
        IsUncheckedUrlIneligible(frameURL, _activeAccountEmail, checkedURLs)) {
      return YES;
    }
  }
  return NO;
}

// Records completion status for whichever of APC and InnerText tasks are
// enabled on this wrapper.
- (void)recordAPCAndInnerTextTasksFinishedWithStatus:
    (PageContextCompletionStatus)status {
  if (_shouldGetAnnotatedPageContent) {
    [_pageContextMetrics
        executionFinishedForTask:PageContextTask::kAnnotatedPageContent
            withCompletionStatus:status];
  }
  if (_shouldGetInnerText) {
    [_pageContextMetrics executionFinishedForTask:PageContextTask::kInnerText
                             withCompletionStatus:status];
  }
}

// Marks the page context as force-detached and records `kProtected` metrics
// for started APC/InnerText tasks once.
- (void)markForceDetachPageContext {
  if (_forceDetachPageContext) {
    return;
  }
  _forceDetachPageContext = YES;

  if (_APCOrInnerTextTasksStarted) {
    [self recordAPCAndInnerTextTasksFinishedWithStatus:
              PageContextCompletionStatus::kProtected];
  }
}

// Populates the fields of the PageContext proto which necessitate async
// calls.
- (void)populateAsyncFields:(base::TimeDelta)timeout {
  CHECK_GE(_asyncTasksToComplete, 0);
  _pageContextMetrics = [[PageContextWrapperMetrics alloc]
      initWithAPCConfigVariant:_config->GetApcConfigVariant()];

  if (!_webState || [self hasNavigatedSinceConstruction]) {
    [self asyncWorkCompletedForPageContext];
    return;
  }

  _activeAccountEmail = GetActiveAccountEmail(_webState.get());

  const BOOL allowPDF =
      _shouldGetFullPagePDF ||
      (_shouldGetAnnotatedPageContent && _config->allow_pdf_apc());
  if (_asyncTasksToComplete > 0 &&
      !CanExtractPageContextForWebState(_webState.get(), allowPDF)) {
    _notExtractable = YES;
    [self asyncWorkCompletedForPageContext];
    return;
  }

  if (_config->block_unsafe_pages() &&
      IsWebStateSecurityLevelDangerous(_webState.get())) {
    _unsafePageBlocked = YES;
    [self asyncWorkCompletedForPageContext];
    return;
  }

  if ([self hasProtectedURL]) {
    [self markForceDetachPageContext];
    [self asyncWorkCompletedForPageContext];
    return;
  }

  __weak PageContextWrapper* weakSelf = self;

  // Start the timer.
  _timeoutTimer.Start(FROM_HERE, timeout, base::BindOnce(^{
                        [weakSelf onTimeout];
                      }));

  const BOOL needsStandaloneDetachCheck =
      !_shouldGetAnnotatedPageContent && !_shouldGetInnerText;
  const NSInteger totalAsyncTasks =
      _asyncTasksToComplete + (needsStandaloneDetachCheck ? 1 : 0);

  // Use a `BarrierClosure` to ensure all async tasks are completed before
  // executing the overall completion callback. The BarrierClosure will wait
  // until the `pageContextBarrier` callback is itself run `totalAsyncTasks`
  // times, then post the completion handler to execute on the next loop of the
  // current sequence.
  base::RepeatingClosure pageContextBarrier = base::BarrierClosure(
      totalAsyncTasks,
      base::BindPostTask(base::SequencedTaskRunner::GetCurrentDefault(),
                         base::BindOnce(^{
                           [weakSelf asyncWorkCompletedForPageContext];
                         })));

  // Asynchronous work. *IMPORTANT NOTES*:
  // When adding async tasks below, an accompanying setter should also be
  // created to follow the disabled-by-default pattern (which
  // increments/decrements `_asyncTasksToComplete` accordingly). Also, if a
  // given task is enabled, every code path for that task should eventually
  // execute the `pageContextBarrier` callback, otherwise the `BarrierClosure`
  // will never execute its completion block.

  if (_shouldGetSnapshot) {
    [self processSnapshotWithBarrier:pageContextBarrier];
  }

  if (_shouldGetAnnotatedPageContent || _shouldGetInnerText) {
    [self processAnnotatedPageContentWithBarrier:pageContextBarrier];
  } else {
    [self processDetachCheckWithBarrier:pageContextBarrier];
  }

  // Create full page PDF representation of the WebState, if enabled.
  if (_shouldGetFullPagePDF) {
    [_pageContextMetrics executionStartedForTask:PageContextTask::kPDF];

    _webState->CreatePdf(
        {}, base::BindOnce(^(NSData* PDFData) {
          [weakSelf encodeAndSetFullPagePDF:PDFData barrier:pageContextBarrier];
        }));
  }
}

// Retrieve WebState snapshot. The barrier's callback will be executed for all
// codepaths in this method.
- (void)processSnapshotWithBarrier:(base::RepeatingClosure)barrier {
  [_pageContextMetrics executionStartedForTask:PageContextTask::kScreenshot];

  // Capture a live snapshot if the WebState is visible or the cache is
  // bypassed; otherwise retrieve the cached snapshot.
  const bool shouldBypassCache =
      _config->snapshot_cache_policy() ==
      PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache;
  if (_webState->IsVisible() || shouldBypassCache) {
    [self updateSnapshotWithBarrier:barrier];
    return;
  }

  __weak PageContextWrapper* weakSelf = self;
  auto retrieveSnapshotCallback = ^(UIImage* image) {
    __strong __typeof(weakSelf) strongSelf = weakSelf;
    if (!strongSelf) {
      return;
    }

    if ([strongSelf shouldUpdateSnapshotWithImage:image]) {
      [strongSelf updateSnapshotWithBarrier:barrier];
      return;
    }

    [strongSelf stashRawScreenshotImage:image];
    barrier.Run();
  };

  SnapshotTabHelper* snapshotTabHelper =
      SnapshotTabHelper::FromWebState(_webState.get());
  if (snapshotTabHelper) {
    snapshotTabHelper->RetrieveColorSnapshot(retrieveSnapshotCallback);
  } else {
    retrieveSnapshotCallback(nil);
  }
}

// Helper to extract page context for a given frame.
- (void)extractPageContextForFrame:(web::WebFrame*)frame
                       isMainFrame:(BOOL)isMainFrame
                             nonce:(const std::string&)nonce
       annotatedPageContentBarrier:
           (base::RepeatingClosure)annotatedPageContentBarrier {
  PageContextExtractorJavaScriptFeature* extractorFeature =
      PageContextExtractorJavaScriptFeature::GetInstance();

  __weak PageContextWrapper* weakSelf = self;

  // Use a timeout for the JS call larger than the wrapper's timer timeout
  // since this is the preferred way of timing out the dispatched jobs
  // (which will return a PageContextWrapperError::kTimeout error instead of
  // empty results).
  base::TimeDelta jsTimeout = _timeoutTimer.GetCurrentDelay() * 2;

  // Callback to aggregate values from the JS execution via JSON string parsing.
  auto callback = [](PageContextWrapper* weakWrapper,
                     base::RepeatingClosure barrier, BOOL isMainFrame,
                     const GURL& frameURL, const std::string& frameIDString,
                     const url::Origin& securityOrigin,
                     std::optional<autofill::LocalFrameToken> frameId,
                     std::optional<base::Value> value) {
    [weakWrapper aggregateJavaScriptValue:value ? &value.value() : nullptr
                              isMainFrame:isMainFrame
                                 frameURL:frameURL
                            frameIDString:frameIDString
                           securityOrigin:securityOrigin
                          localFrameToken:frameId];
    barrier.Run();

    // Defer destruction of the base::DictValue to a background thread to
    // prevent blocking the main thread. The object is self-contained and
    // thread-safe.
    if (value) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::TaskPriority::BEST_EFFORT},
          base::BindOnce([](base::Value v) {}, std::move(*value)));
    }
  };

  extractorFeature->ExtractPageContext(
      frame, _config->graft_cross_origin_frame_content(),
      _config->use_rich_extraction(),
      _config->use_rich_extraction_with_actionable(),
      _config->extract_paid_content(),
      _config->attempt_paid_content_json_fixing(),
      _config->include_sensitive_payments_for_redaction(),
      _config->extract_autofill_otp_redactions(),
      _config->extract_password_screenshot_redactions(), nonce, jsTimeout,
      base::BindOnce(
          callback, weakSelf, annotatedPageContentBarrier, isMainFrame,
          PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
              frame),
          frame->GetFrameId(), frame->GetSecurityOrigin(),
          DeserializeFrameIdAsLocalFrameToken(frame->GetFrameId())));
}

// Processes the JS detach check result and forces PageContext detachment if
// requested or if native eligibility fails (passing `std::nullopt` meta tags
// when JS execution returns no result).
- (void)handleDetachCheckResult:
            (std::optional<
                PageContextExtractorJavaScriptFeature::DetachCheckResult>)result
                    isMainFrame:(BOOL)isMainFrame
                       frameURL:(const GURL&)frameURL
                        frameID:(const std::string&)frameID {
  if (!_webState || _forceDetachPageContext) {
    return;
  }
  if (result.has_value() && result->should_detach) {
    [self markForceDetachPageContext];
    return;
  }
  std::optional<base::span<const ios::provider::PageContextMetaTag>> metaTags;
  if (result.has_value()) {
    metaTags = base::span(result->meta_tags);
  }
  if (!ios::provider::IsPageContextEligible(frameURL, metaTags,
                                            _activeAccountEmail)) {
    [self markForceDetachPageContext];
    return;
  }
  if (result.has_value()) {
    _inspectedFrameURLs[frameID] = frameURL;
    if (isMainFrame) {
      _inspectedMainFrameURL = frameURL;
    }
  }
}

// Runs the JS detach check on `frame` and marks force-detach if it returns
// true or native eligibility fails. Always invokes `barrier`.
- (void)checkShouldDetachForFrame:(web::WebFrame*)frame
                          barrier:(base::RepeatingClosure)barrier {
  PageContextExtractorJavaScriptFeature* extractorFeature =
      PageContextExtractorJavaScriptFeature::GetInstance();
  __weak PageContextWrapper* weakSelf = self;
  base::TimeDelta jsTimeout = _timeoutTimer.GetCurrentDelay() * 2;
  const GURL frameURL =
      PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(frame);
  std::string frameID = frame ? frame->GetFrameId() : std::string();
  BOOL isMainFrame = frame ? frame->IsMainFrame() : NO;

  auto callback =
      [](PageContextWrapper* weakWrapper, BOOL isMainFrame,
         const GURL& frameURL, const std::string& frameID,
         std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
             result) {
        [weakWrapper handleDetachCheckResult:std::move(result)
                                 isMainFrame:isMainFrame
                                    frameURL:frameURL
                                     frameID:frameID];
      };

  extractorFeature->CheckShouldDetach(
      frame, jsTimeout,
      base::BindOnce(callback, weakSelf, isMainFrame, frameURL,
                     std::move(frameID))
          .Then(std::move(barrier)));
}

// Evaluates detach signals across all WebFrames when APC/InnerText extraction
// is not enabled. Always invokes `barrier`.
- (void)processDetachCheckWithBarrier:(base::RepeatingClosure)barrier {
  web::WebFramesManager* manager = [self webFramesManager];
  std::set<web::WebFrame*> webFrames =
      manager ? manager->GetAllWebFrames() : std::set<web::WebFrame*>();
  if (webFrames.empty()) {
    barrier.Run();
    return;
  }

  base::RepeatingClosure detachBarrier =
      base::BarrierClosure(webFrames.size(), barrier);

  for (web::WebFrame* webFrame : webFrames) {
    if (!webFrame) {
      detachBarrier.Run();
      continue;
    }

    [self checkShouldDetachForFrame:webFrame barrier:detachBarrier];
  }
}

// Get the WebState's AnnotatedPageContent filled with innerTexts. The
// barrier's callback will be executed for all codepaths in this method.
- (void)processAnnotatedPageContentWithBarrier:(base::RepeatingClosure)barrier {
  if (_shouldGetAnnotatedPageContent) {
    [_pageContextMetrics
        executionStartedForTask:PageContextTask::kAnnotatedPageContent];
  }

  if (_shouldGetInnerText) {
    [_pageContextMetrics executionStartedForTask:PageContextTask::kInnerText];
  }
  _APCOrInnerTextTasksStarted = YES;

  web::WebFramesManager* manager = [self webFramesManager];
  std::set<web::WebFrame*> webFrames;
  web::WebFrame* mainFrame = nullptr;
  if (manager) {
    webFrames = manager->GetAllWebFrames();
    mainFrame = manager->GetMainWebFrame();
  }

  if (webFrames.empty() || !mainFrame) {
    [self recordAPCAndInnerTextTasksFinishedWithStatus:
              PageContextCompletionStatus::kFailure];

    barrier.Run();
    return;
  }

  // Create the root node of the APC tree and its first root ContentNode.
  _rootAPCNode =
      std::make_unique<optimization_guide::proto::AnnotatedPageContent>();
  _rootAPCNode->set_version(kAnnotatedPageContentVersion);
  if (_config->use_rich_extraction_with_actionable()) {
    _rootAPCNode->set_mode(optimization_guide::proto::AnnotatedPageContentMode::
                               ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  } else {
    _rootAPCNode->set_mode(optimization_guide::proto::AnnotatedPageContentMode::
                               ANNOTATED_PAGE_CONTENT_MODE_DEFAULT);
  }
  // Only rich extraction runs the whitespace walker; light extraction uses the
  // legacy path.
  if (_config->use_rich_extraction() &&
      IsPageContextPreserveRenderedWhitespaceEnabled()) {
    _rootAPCNode->set_emits_rendered_whitespace(true);
  }
  _rootAPCNode->mutable_root_node()
      ->mutable_content_attributes()
      ->set_attribute_type(optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  CHECK(_webState);
  _rootAPCNode->set_tab_id(_webState->GetUniqueIdentifier().identifier());

  // Create the aggregated innerText string.
  _innerText = std::make_unique<std::string>();

  // Use a `BarrierClosure` to ensure the JavaScript is done executing in
  // all WebFrames before executing the page context barrier `barrier`,
  // which in turn signals to the PageContextWrapper that the APC is done
  // being processed. The BarrierClosure will wait until the
  // `annotatedPageContentBarrier` callback is itself run once per WebFrame
  // (+1 since we execute the JS explicitly on the main frame first).
  __weak PageContextWrapper* weakSelf = self;
  base::RepeatingClosure annotatedPageContentBarrier = base::BarrierClosure(
      webFrames.size() + 1, base::BindOnce(^{
        [weakSelf handlePageContentExtractionCompletedWithBarrier:barrier];
      }));

  std::string nonce = base::Token::CreateRandom().ToString();

  // Autofill information is only needed when extracting detailed annotated
  // page content. It is not needed when extracting inner text.
  // TODO(crbug.com/493904351): Add kill switch by using autofill config bit.
  if (_shouldGetAnnotatedPageContent) {
    optimization_guide::proto::AutofillInformation* autofillInformation =
        _rootAPCNode->mutable_profile_information()
            ->mutable_autofill_information();
    PopulateAutofillInformation(_webState.get(), autofillInformation);
  }

  [self extractPageContextForFrame:mainFrame
                       isMainFrame:YES
                             nonce:nonce
       annotatedPageContentBarrier:annotatedPageContentBarrier];

  // Execute the JavaScript on each other WebFrame and pass in the callback
  // (which executes the barrier when run).
  for (web::WebFrame* webFrame : webFrames) {
    // Skip if it's the main frame since it was already processed above.
    if (!webFrame || webFrame->IsMainFrame()) {
      annotatedPageContentBarrier.Run();
      continue;
    }

    if (_config->include_same_site_only()) {
      net::SchemefulSite childSite(webFrame->GetSecurityOrigin());
      if (_mainFrameSite != childSite) {
        [self checkShouldDetachForFrame:webFrame
                                barrier:annotatedPageContentBarrier];
        continue;
      }
    }

    [self extractPageContextForFrame:webFrame
                         isMainFrame:NO
                               nonce:nonce
         annotatedPageContentBarrier:annotatedPageContentBarrier];
  }
}

// All async tasks are complete, execute the overall completion callback.
// Relinquish ownership to the callback handler.
- (void)asyncWorkCompletedForPageContext {
  _timeoutTimer.Stop();

  if (!_completionCallback) {
    return;
  }

  // Re-check the security level because the page may have become dangerous
  // while its context was being extracted.
  if (_webState && _config->block_unsafe_pages() &&
      IsWebStateSecurityLevelDangerous(_webState.get())) {
    _unsafePageBlocked = YES;
  }

  // Re-check protected URLs and the signed-in primary account email in case a
  // frame navigated or account state changed while extraction was in flight,
  // unless the request is already failing for another reason.
  if (_webState && !_forceDetachPageContext && !_notExtractable &&
      !_unsafePageBlocked && ![self hasNavigatedSinceConstruction] &&
      ([self hasProtectedURL] || [self hasUninspectedIneligibleURL] ||
       GetActiveAccountEmail(_webState.get()) != _activeAccountEmail)) {
    [self markForceDetachPageContext];
  }

  PageContextWrapperCallbackResponse response;
  PageContextCompletionStatus completionStatus;

  // Construct the response and completion status, either with the expected
  // value or an error.
  if (!_webState) {
    response = base::unexpected(PageContextWrapperError::kGenericError);
    completionStatus = PageContextCompletionStatus::kFailure;
  } else if ([self hasNavigatedSinceConstruction]) {
    // The asynchronously captured content (innerText/APC/screenshot) may come
    // from a different document than the url/title latched at construction.
    response = base::unexpected(PageContextWrapperError::kGenericError);
    completionStatus = PageContextCompletionStatus::kFailure;
  } else if (_notExtractable) {
    response =
        base::unexpected(PageContextWrapperError::kPageNotExtractableError);
    completionStatus = PageContextCompletionStatus::kNotExtractable;
  } else if (_unsafePageBlocked) {
    response = base::unexpected(PageContextWrapperError::kPageUnsafeError);
    completionStatus = PageContextCompletionStatus::kPageUnsafe;
  } else if (_forceDetachPageContext) {
    response = base::unexpected(PageContextWrapperError::kForceDetachError);
    completionStatus = PageContextCompletionStatus::kProtected;
  } else if (_shouldGetAnnotatedPageContent &&
             !_pageContext->has_annotated_page_content()) {
    response = base::unexpected(PageContextWrapperError::kAPCError);
    completionStatus = PageContextCompletionStatus::kFailure;
  } else if (_shouldGetInnerText && !_pageContext->has_inner_text()) {
    response = base::unexpected(PageContextWrapperError::kInnerTextError);
    completionStatus = PageContextCompletionStatus::kFailure;
  } else if (_shouldGetFullPagePDF && !_pageContext->has_pdf_data()) {
    response = base::unexpected(PageContextWrapperError::kPDFDataError);
    completionStatus = PageContextCompletionStatus::kFailure;
  } else {
    // TODO(crbug.com/509589346): CHECK `registrar` since it is known here that
    // there is a `_webState`.
    // Set the focused frame based on the collected data on the same origin and
    // cross-origin frames.
    autofill::ChildFrameRegistrar* registrar = [self frameRegistrar];
    if (_config->use_rich_extraction() && registrar) {
      ResolveFocusedFrame(_focusedFrameInfos, _grafter.GetRemoteFrames(),
                          registrar,
                          _pageContext->mutable_annotated_page_content());
    }

    const bool shouldGraft =
        _config->graft_cross_origin_frame_content() && registrar;
    if (shouldGraft) {
      ResolveCrossSiteFrameContent(
          _grafter, registrar, _config->include_same_site_only(),
          _pageContext->mutable_annotated_page_content(),
          [self webFramesManager]);
    }
    // `FrameGrafter` reads the translated geometry for `iframe_info` and
    // screenshot redaction boxes, so translate exactly once, after grafting.
    if (_pageContext->has_annotated_page_content()) {
      TranslateIframeNodeGeometries(
          _pageContext->mutable_annotated_page_content());
    }
    // Always runs after `ResolveCrossSiteFrameContent()`: it releases the
    // grafter's raw pointers into `_pageContext` before `_pageContext` moves.
    if (shouldGraft && _shouldGetAnnotatedPageContent && _rawScreenshotImage) {
      // `screenshot_info` describes the tab screenshot, so it is written only
      // when a screenshot was captured, like desktop's
      // `screenshot_result.has_value()` gate. `_rawScreenshotImage` is set
      // only when `_shouldGetSnapshot` is YES, and if encoding then fails,
      // the result is `kScreenshotError`. So `screenshot_info` is never sent
      // without a tab screenshot.
      _grafter.PopulateScreenshotInfo(
          _pageContext->mutable_annotated_page_content(),
          IsPageContextScreenshotIframeInfoForAllFramesEnabled());
    } else if (shouldGraft) {
      // A null APC skips the tree walk and only releases the records.
      _grafter.PopulateScreenshotInfo(nullptr, /*all_frames=*/false);
    }
    if (_rawScreenshotImage) {
      [self applyRedactionsAndEncodeScreenshot:_rawScreenshotImage];
    }
    if (_shouldGetSnapshot && !_pageContext->has_tab_screenshot()) {
      response = base::unexpected(PageContextWrapperError::kScreenshotError);
      completionStatus = PageContextCompletionStatus::kFailure;
    } else {
      response = base::ok(std::move(_pageContext));
      completionStatus = PageContextCompletionStatus::kSuccess;
    }
  }

  [_pageContextMetrics executionFinishedForTask:PageContextTask::kOverall
                           withCompletionStatus:completionStatus];

  std::move(_completionCallback).Run(std::move(response));
}

// Returns YES if the stored snapshot is nil and the configured policy falls
// back to capturing a live snapshot when missing.
- (BOOL)shouldUpdateSnapshotWithImage:(UIImage*)image {
  return !image &&
         _config->snapshot_cache_policy() !=
             PageContextWrapperConfig::SnapshotCachePolicy::kUseCacheWhenHidden;
}

// Returns the visible web viewport rect in GetView() coordinates, insetting
// by adjustedContentInset so DOM (0, 0) matches the snapshot origin.
- (CGRect)visibleWebViewportRect {
  if (!_webState || !_webState->GetView()) {
    return CGRectZero;
  }
  CGRect bounds = _webState->GetView().bounds;
  id<CRWWebViewProxy> webViewProxy = _webState->GetWebViewProxy();
  if (webViewProxy && webViewProxy.scrollViewProxy) {
    UIEdgeInsets insets = webViewProxy.scrollViewProxy.adjustedContentInset;
    CGRect insetRect = UIEdgeInsetsInsetRect(bounds, insets);
    if (!CGRectIsEmpty(insetRect) && insetRect.size.width > 0 &&
        insetRect.size.height > 0) {
      return insetRect;
    }
  }
  return bounds;
}

// Generates a fallback snapshot directly from the WebState view using UIKit
// rendering when WebKit's out-of-process snapshot returns an empty image (e.g.
// before layout passes complete in headless test environments or rapid
// navigations).
- (UIImage*)fallbackSnapshotFromView {
  if (!_webState || !_webState->GetView()) {
    return nil;
  }
  UIView* view = _webState->GetView();
  CGRect bounds = [self visibleWebViewportRect];
  if (bounds.size.width <= 0 || bounds.size.height <= 0) {
    bounds = view.bounds;
  }
  if (bounds.size.width <= 0 || bounds.size.height <= 0) {
    return nil;
  }
  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat defaultFormat];
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:bounds.size format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [view drawViewHierarchyInRect:CGRectMake(-bounds.origin.x, -bounds.origin.y,
                                             view.bounds.size.width,
                                             view.bounds.size.height)
               afterScreenUpdates:NO];
  }];
}

// Updates the snapshot for the given WebState, and executes the `barrier`
// callback when finished.
- (void)updateSnapshotWithBarrier:(base::RepeatingClosure)barrier {
  __weak PageContextWrapper* weakSelf = self;
  [self updateSnapshotWithCallback:^(UIImage* image) {
    __strong __typeof(weakSelf) strongSelf = weakSelf;
    if (!strongSelf) {
      return;
    }
    [strongSelf stashRawScreenshotImage:image];
    barrier.Run();
  }];
}

// Updates the current WebState's snapshot with the given callback.
- (void)updateSnapshotWithCallback:(void (^)(UIImage*))callback {
  if (!callback) {
    return;
  }
  if (_webState && _webState->CanTakeSnapshot()) {
    __weak PageContextWrapper* weakSelf = self;
    _webState->TakeSnapshot(
        [self visibleWebViewportRect], base::BindRepeating(^(UIImage* image) {
          __strong __typeof(weakSelf) strongSelf = weakSelf;
          if (!strongSelf) {
            callback(nil);
            return;
          }
          if (!image || image.size.width <= 0 || image.size.height <= 0) {
            image = [strongSelf fallbackSnapshotFromView];
          }
          callback(image);
        }));
  } else {
    callback(nil);
  }
}

// Returns YES for any RedactionDecision enums that require screenshot
// redaction.
- (BOOL)shouldRedactDecisionForScreenshot:
    (optimization_guide::proto::RedactionDecision)decision {
  switch (decision) {
    case optimization_guide::proto::
        REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD:
    case optimization_guide::proto::
        REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_CSS:
    case optimization_guide::proto::
        REDACTION_DECISION_REDACTED_CUSTOM_PASSWORD_JS:
      return _config->extract_password_screenshot_redactions();
    case optimization_guide::proto::
        REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD:
      return _config->include_sensitive_payments_for_redaction();
    case optimization_guide::proto::REDACTION_DECISION_REDACTED_IS_OTP:
      return _config->extract_autofill_otp_redactions();
    case optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY:
    case optimization_guide::proto::
        REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD:
    case optimization_guide::proto::
        REDACTION_DECISION_UNREDACTED_EMPTY_CUSTOM_PASSWORD:
    case optimization_guide::proto::
        REDACTION_DECISION_UNREDACTED_EMPTY_PAYMENT_FIELD:
    case optimization_guide::proto::
        REDACTION_DECISION_UNREDACTED_EMPTY_OTP_FIELD:
      return NO;
    default:
      return NO;
  }
}

// Clears pending screenshot state and records a screenshot task failure without
// populating `tab_screenshot`.
- (void)dropRawScreenshot {
  _universalBoundingBoxesForRedaction.clear();
  _rawScreenshotImage = nil;
  [_pageContextMetrics
      executionFinishedForTask:PageContextTask::kScreenshot
          withCompletionStatus:PageContextCompletionStatus::kFailure];
}

// Applies form-control redactions to `image`, updates `screenshot_info`, and
// encodes the screenshot (using the config's screenshot format) into
// `_pageContext`. Assumes `image` is non-nil.
- (void)applyRedactionsAndEncodeScreenshot:(UIImage*)image {
  if (_pageContext && _pageContext->has_annotated_page_content()) {
    _grafter.CollectFormControlRedactionBoxesFromTree(
        _pageContext->annotated_page_content().root_node());
  }

  // If the page has a non-standard zoomScale, we scale the extracted DOM layout
  // coordinates by zoomScale so that they align 1:1 with the pixels in the
  // screenshot bitmap captured from WKWebView.
  CGFloat zoomScale = 1.0;
  CRWWebViewScrollViewProxy* scrollViewProxy =
      _webState ? _webState->GetWebViewProxy().scrollViewProxy : nil;
  if (scrollViewProxy) {
    zoomScale = scrollViewProxy.zoomScale;
  }

  const BOOL hasValidZoomScale = std::isfinite(zoomScale) && zoomScale > 0;
  _universalBoundingBoxesForRedaction.clear();

  for (const auto& entry : _grafter.universal_bounding_boxes_for_redaction()) {
    if (![self shouldRedactDecisionForScreenshot:entry.decision]) {
      continue;
    }
    if (!hasValidZoomScale) {
      [self dropRawScreenshot];
      return;
    }
    if (entry.visible_box.size.width <= 0 ||
        entry.visible_box.size.height <= 0) {
      continue;
    }
    const CGRect outsetBox =
        CGRectInset(entry.visible_box, -kRedactionBoxOutsetCssPx,
                    -kRedactionBoxOutsetCssPx);
    _universalBoundingBoxesForRedaction.push_back(CGRectMake(
        outsetBox.origin.x * zoomScale, outsetBox.origin.y * zoomScale,
        outsetBox.size.width * zoomScale, outsetBox.size.height * zoomScale));
  }

  const BOOL hasScreenshotInfo = _pageContext &&
                                 _pageContext->has_annotated_page_content() &&
                                 _pageContext->annotated_page_content()
                                     .gemini_in_chrome_page_metadata()
                                     .has_screenshot_info();
  if (hasScreenshotInfo) {
    optimization_guide::proto::ScreenshotInfo* screenshotInfo =
        _pageContext->mutable_annotated_page_content()
            ->mutable_gemini_in_chrome_page_metadata()
            ->mutable_screenshot_info();
    const BOOL hasIframeBoxes = !screenshotInfo->iframe_info().empty();
    if (hasIframeBoxes && !hasValidZoomScale) {
      [self dropRawScreenshot];
      return;
    }

    // Centralize screenshot_size to match the captured screenshot image size.
    screenshotInfo->mutable_screenshot_size()->set_width(
        base::saturated_cast<int32_t>(image.size.width));
    screenshotInfo->mutable_screenshot_size()->set_height(
        base::saturated_cast<int32_t>(image.size.height));

    // Scale iframe bounding boxes fail-closed by zoomScale to align with the
    // screenshot image.
    if (hasIframeBoxes) {
      for (optimization_guide::proto::IframeInfo& info :
           *screenshotInfo->mutable_iframe_info()) {
        ScaleIframeBoundingBoxFailClosed(info.mutable_bounding_box(),
                                         zoomScale);
      }
    }
  }

  if (!_universalBoundingBoxesForRedaction.empty()) {
    UIGraphicsImageRendererFormat* format =
        [UIGraphicsImageRendererFormat defaultFormat];
    format.scale = image.scale;
    format.opaque = NO;

    UIGraphicsImageRenderer* renderer =
        [[UIGraphicsImageRenderer alloc] initWithSize:image.size format:format];
    image =
        [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
          [image drawAtPoint:CGPointZero];
          [[UIColor blackColor] setFill];
          for (const CGRect& rect : _universalBoundingBoxesForRedaction) {
            [[UIBezierPath bezierPathWithRect:rect] fill];
          }
        }];
  }

  NSData* imageData = nil;
  switch (_config->screenshot_format()) {
    case PageContextWrapperConfig::ScreenshotFormat::kPng:
      imageData = UIImagePNGRepresentation(image);
      break;
    case PageContextWrapperConfig::ScreenshotFormat::kJpeg:
      imageData = UIImageJPEGRepresentation(
          image, _config->screenshot_quality().value_or(1.0f));
      break;
  }
  if (!imageData) {
    [self dropRawScreenshot];
    DLOG(WARNING) << "Failed to encode the screenshot.";
    return;
  }

  NSString* base64String = [imageData base64EncodedStringWithOptions:0];
  _pageContext->set_tab_screenshot(base::SysNSStringToUTF8(base64String));

  _universalBoundingBoxesForRedaction.clear();
  _rawScreenshotImage = nil;

  [_pageContextMetrics
      executionFinishedForTask:PageContextTask::kScreenshot
          withCompletionStatus:PageContextCompletionStatus::kSuccess];
}

// Temporarily saves the raw screenshot image captured from the WebState so that
// redactions can be applied and the screenshot encoded after APC extraction and
// iframe coordinate grafting complete.
- (void)stashRawScreenshotImage:(UIImage*)image {
  if (!image) {
    [_pageContextMetrics
        executionFinishedForTask:PageContextTask::kScreenshot
            withCompletionStatus:PageContextCompletionStatus::kFailure];
    DLOG(WARNING) << "Failed to fetch webpage screenshot.";
    return;
  }

  _rawScreenshotImage = image;
}

// If it exists, convert the PDF data to base64 encoded string and set it in
// the PageContext proto.
- (void)setEncodedPDFData:(std::string)base64PDFData {
  if (_forceDetachPageContext) {
    return;
  }
  _pageContext->set_pdf_data(std::move(base64PDFData));

  [_pageContextMetrics
      executionFinishedForTask:PageContextTask::kPDF
          withCompletionStatus:PageContextCompletionStatus::kSuccess];
}

// If it exists, convert the PDF data to base64 encoded string and set it in
// the PageContext proto.
- (void)encodeAndSetFullPagePDF:(NSData*)PDFData
                        barrier:(base::RepeatingClosure)barrier {
  if (_forceDetachPageContext) {
    barrier.Run();
    return;
  }

  if (!PDFData || PDFData.length > kMaxPDFByteLimit) {
    [_pageContextMetrics
        executionFinishedForTask:PageContextTask::kPDF
            withCompletionStatus:PageContextCompletionStatus::kFailure];
    DLOG(WARNING)
        << "Failed to fetch webpage PDF data (or size limit exceeded).";
    barrier.Run();
    return;
  }

  __weak PageContextWrapper* weakSelf = self;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          ^(NSData* data) {
            return base::Base64Encode(base::apple::NSDataToSpan(data));
          },
          PDFData),
      base::BindOnce(^(std::string base64_str) {
        PageContextWrapper* strongSelf = weakSelf;
        if (strongSelf) {
          [strongSelf setEncodedPDFData:std::move(base64_str)];
        }
        barrier.Run();
      }));
}

// Adds a frame's focus info to the flat array if it is focused.
- (void)addFrameFocusInfo:(bool)isFocused
               documentId:(const std::string&)documentId {
  if (isFocused) {
    FrameFocusInfo info;
    info.document_id = documentId;
    _focusedFrameInfos.push_back(std::move(info));
  }
}

// If a corresponding Blink APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(ConvertAIPageContentToProto)

// Helper to populate the Rich Extraction content for both the main frame and
// iframes.
- (void)populateForRichExtractionWithValue:(const base::DictValue&)value
                            securityOrigin:(const url::Origin&)securityOrigin
                               isMainFrame:(BOOL)isMainFrame
                           localFrameToken:
                               (std::optional<autofill::LocalFrameToken>)
                                   localFrameToken {
  // Populate the annotated page content for main frame including
  // frame data.
  const base::DictValue* rootNodeValue = value.FindDict("rootNode");
  if (!rootNodeValue) {
    // There is no point in processing content if there is no root node.
    return;
  }
  const base::DictValue* frameDataValue = value.FindDict("frameData");

  optimization_guide::proto::ContentNode* destinationContentNode = nullptr;
  optimization_guide::proto::FrameData* destinationFrameData = nullptr;

  // Pick the destinations for the APC node content and frame data.
  if (isMainFrame) {
    // Main frame: Use the root node as the destination.
    if (!_rootAPCNode) {
      _rootAPCNode =
          std::make_unique<optimization_guide::proto::AnnotatedPageContent>();
    }
    destinationContentNode = _rootAPCNode->mutable_root_node();
    destinationFrameData = _rootAPCNode->mutable_main_frame_data();

    // Populate DocumentIdentifier for the Main Frame. It is not provided from
    // the renderer. Reuse the token of the frame's document so that it stays
    // the same across extractions. Look the frame up by `localFrameToken`, so
    // a result that arrives after a navigation gets a one-off token instead of
    // the new document's token.
    web::WebFrame* mainFrame = _webState && localFrameToken
                                   ? [self webFramesManager]->GetFrameWithId(
                                         localFrameToken->ToString())
                                   : nullptr;
    CHECK(!mainFrame || mainFrame->IsMainFrame());
    autofill::RemoteFrameToken token =
        mainFrame
            ? MainFrameDocumentIdentifier::GetOrCreateToken(*mainFrame)
            : autofill::RemoteFrameToken(base::UnguessableToken::Create());
    destinationFrameData->mutable_document_identifier()->set_serialized_token(
        token.ToString());

    // Register the Main Frame token to allow lookups (e.g. for actions).
    // Skip stale results whose `mainFrame` is already gone so they do not
    // leak an entry in the registrar.
    autofill::ChildFrameRegistrar* registrar = [self frameRegistrar];
    if (registrar && mainFrame) {
      registrar->RegisterMapping(token, *localFrameToken);
    }

  } else if (localFrameToken) {
    // Grafting possible: Use the content node directly from the grafter.
    FrameGrafter::FrameContent* content =
        _grafter.DeclareContent(*localFrameToken);
    if (!content) {
      // Content already declared or invalid, skip processing.
      return;
    }
    destinationContentNode = &content->content;
    destinationFrameData = &content->frame_data;
  } else {
    // Grafting not possible: Drop the frame content to avoid duplicate
    // node_id collisions and untranslated local coordinate distortion.
    return;
  }

  // Destination placeholders must be set to something even if their content
  // won't be set.
  CHECK(destinationContentNode);
  CHECK(destinationFrameData);

  // Having root node content is a must at this point.
  CHECK(rootNodeValue);

  // Callback to collect the focus status of each traversed frame (same-origin
  // nested frames and the current frame) into the flat array.
  __weak __typeof(self) weakSelf = self;
  base::RepeatingCallback<void(bool is_focused, const std::string& document_id)>
      on_frame_extracted = base::BindRepeating(
          ^(bool isFocusedChild, const std::string& documentId) {
            [weakSelf addFrameFocusInfo:isFocusedChild documentId:documentId];
          });

  std::optional<AutofillExtractionContext> autofill_context;
  if (_config->extract_autofill() ||
      _config->extract_autofill_credit_card_redactions() ||
      _config->include_sensitive_payments_for_redaction() ||
      _config->extract_autofill_otp_redactions()) {
    autofill_context.emplace(_webState, localFrameToken,
                             _config->extract_autofill_credit_card_redactions(),
                             _config->extract_autofill_otp_redactions(),
                             &_autofillSectionNumbers);
  }

  PopulateAPCNodeFromContentTree(
      *rootNodeValue, securityOrigin, _grafter,
      autofill_context ? &*autofill_context : nullptr, destinationContentNode,
      on_frame_extracted);

  // Populate the frame data for this frame and determine whether it is focused.
  bool isFocused = false;
  if (frameDataValue) {
    isFocused = PopulateFrameDataNode(*frameDataValue, securityOrigin,
                                      destinationFrameData)
                    .is_focused;
  }

  // Record focus status for later resolution if focused unless the frame is
  // the main frame which can be resolved right away.
  if (isFocused) {
    FrameFocusInfo info;
    info.local_token = localFrameToken;
    if (isMainFrame) {
      info.document_id =
          destinationFrameData->document_identifier().serialized_token();
    }
    _focusedFrameInfos.push_back(std::move(info));
  }

  // Populate the page data extracted from the main frame.
  if (isMainFrame) {
    const base::DictValue* pageInteractionInfoValue =
        value.FindDict(kPageInteractionInfoDictKey);
    if (pageInteractionInfoValue) {
      PopulatePageInteractionInfoNode(
          *pageInteractionInfoValue,
          _rootAPCNode->mutable_page_interaction_info());
    }

    if (const base::DictValue* viewportGeometryValue =
            value.FindDict(kViewportGeometryDictKey)) {
      PopulateViewportGeometryNode(*viewportGeometryValue,
                                   _rootAPCNode->mutable_viewport_geometry());
    }
  }
}
// LINT.ThenChange(//components/optimization_guide/content/browser/page_content_proto_util.cc:ConvertAIPageContentToProto)

// Helper to populate the main frame's content for light extraction.
- (void)populateMainFrameForLightExtractionWithValue:
            (const base::DictValue&)value
                                      securityOrigin:
                                          (const url::Origin&)securityOrigin {
  // Light Extraction: Populate the annotated page content for main frame.
  [self populateMainFrameSubtreeForLightExtractionWithValue:value
                                                     origin:securityOrigin];

  // Recursively populate the ContentNode subtree
  // for any of the main WebFrame's children iframes. Children can be remote
  //  or same origin frames.
  const base::ListValue* childrenFrames =
      value.FindList(kChildrenFramesDictKey);
  if (childrenFrames && !childrenFrames->empty()) {
    for (const auto& childFrame : *childrenFrames) {
      if (!childFrame.is_dict()) {
        continue;
      }
      // Note: We need `node` to hold until extraction is done because it
      // is part of the root APC node content.
      optimization_guide::proto::ContentNode* node =
          _rootAPCNode->mutable_root_node()->add_children_nodes();
      [self populateIframeSubtreeWithValue:childFrame.GetDict()
                                    origin:securityOrigin
                                      node:node];
    }
  }
}

// Helper to populate an iframe's content for light extraction.
- (void)populateIframeForLightExtractionWithValue:(const base::DictValue&)value
                                   securityOrigin:
                                       (const url::Origin&)securityOrigin
                                  localFrameToken:
                                      (std::optional<autofill::LocalFrameToken>)
                                          localFrameToken {
  optimization_guide::proto::ContentNode* destinationContentNode;

  // Pick a destination ContentNode to fill with the iframe content.
  if (_config->graft_cross_origin_frame_content()) {
    if (!localFrameToken) {
      return;
    }
    // Grafting possible: Populate iframe content by respecting the DOM
    // structure.

    // In ApcV1, all the frame data is stored in the `content` field.
    destinationContentNode =
        &_grafter.DeclareContent(*localFrameToken)->content;
  } else {
    // Grafting not possible: Add new child to the root node as the default
    // location for the iframe node.
    destinationContentNode =
        _rootAPCNode->mutable_root_node()->add_children_nodes();
  }

  CHECK(destinationContentNode);

  [self populateIframeSubtreeWithValue:value
                                origin:securityOrigin
                                  node:destinationContentNode];
}

// If it exists, parse the returned JavaScript value from the WebFrame,
// construct its ContentNode subtree and insert it into the APC tree.
- (void)aggregateJavaScriptValue:(const base::Value*)value
                     isMainFrame:(BOOL)isMainFrame
                        frameURL:(const GURL&)frameURL
                   frameIDString:(const std::string&)frameIDString
                  securityOrigin:(const url::Origin&)securityOrigin
                 localFrameToken:
                     (std::optional<autofill::LocalFrameToken>)localFrameToken {
  if (!_webState || _forceDetachPageContext) {
    return;
  }

  if (!value || !value->is_dict()) {
    if (!ios::provider::IsPageContextEligible(
            frameURL, /*meta_tags=*/std::nullopt, _activeAccountEmail)) {
      [self markForceDetachPageContext];
    }
    return;
  }

  const base::DictValue& valueAsDict = value->GetDict();

  // Check if PageContext should be force detached.
  std::optional<bool> shouldDetachPageContext =
      valueAsDict.FindBool(kShouldDetachPageContext);
  if (shouldDetachPageContext.has_value() && shouldDetachPageContext.value()) {
    [self markForceDetachPageContext];
    return;
  }

  std::vector<ios::provider::PageContextMetaTag> metaTags =
      PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
          valueAsDict);
  if (!ios::provider::IsPageContextEligible(frameURL, base::span(metaTags),
                                            _activeAccountEmail)) {
    [self markForceDetachPageContext];
    return;
  }
  _inspectedFrameURLs[frameIDString] = frameURL;
  if (isMainFrame) {
    _inspectedMainFrameURL = frameURL;
  }

  // Frames returning only eligibility meta tags carry no page content to
  // aggregate into the PageContext proto.
  if (valueAsDict.FindBool(kEligibilityMetaTagsOnlyKey).value_or(false)) {
    return;
  }
  if (_config->graft_cross_origin_frame_content() &&
      valueAsDict.FindString(kRemoteFrameTokenKey)) {
    // Do not aggregate the results if they contain a remote frame token as the
    // root content from frame extraction which is unexpected and shouldn't be
    // handled.
    // TODO(crbug.com/464473686): Measure this via a metric.
    return;
  }

  // Create a special subtree for the mainframe, and then recursively populate
  // its children iframe subtrees. Else, recursively populate cross-origin
  // iframes.
  if (isMainFrame) {
    // Populate main frame root node.

    if (_config->use_rich_extraction()) {
      [self populateForRichExtractionWithValue:valueAsDict
                                securityOrigin:securityOrigin
                                   isMainFrame:YES
                               localFrameToken:localFrameToken];
    } else {
      [self populateMainFrameForLightExtractionWithValue:valueAsDict
                                          securityOrigin:securityOrigin];
    }
    return;
  }

  // Populate iframes nodes from the root.

  if (_config->use_rich_extraction()) {
    [self populateForRichExtractionWithValue:valueAsDict
                              securityOrigin:securityOrigin
                                 isMainFrame:NO
                             localFrameToken:localFrameToken];
  } else {
    [self populateIframeForLightExtractionWithValue:valueAsDict
                                     securityOrigin:securityOrigin
                                    localFrameToken:localFrameToken];
  }
}

// Called when all JS extraction tasks are completed. Fails early with
// `kFailure` (skipping attachment, size metrics, and remote-frame registration
// waiting) when `main_frame_data` is unset; otherwise handles remote frame
// registration waiting before finalizing the APC tree.
- (void)handlePageContentExtractionCompletedWithBarrier:
    (base::RepeatingClosure)barrier {
  if (_forceDetachPageContext) {
    barrier.Run();
    return;
  }

  if (!_rootAPCNode->has_main_frame_data()) {
    [self recordAPCAndInnerTextTasksFinishedWithStatus:
              PageContextCompletionStatus::kFailure];
    barrier.Run();
    return;
  }

  [self webFramesAnnotatedPageContentFetchCompleted];

  if (!_config->graft_cross_origin_frame_content()) {
    barrier.Run();
    return;
  }

  std::vector<autofill::RemoteFrameToken> discoveredRemoteTokens =
      _grafter.GetRemoteFrames();
  if (discoveredRemoteTokens.empty()) {
    barrier.Run();
    return;
  }

  // TODO(crbug.com/475858687): Measure registration time.

  autofill::ChildFrameRegistrar* registrar = [self frameRegistrar];
  if (!registrar) {
    barrier.Run();
    return;
  }

  // Reset the flag for the new wait cycle.
  _registrationCompletedOrTimedOut = NO;

  // TODO(crbug.com/475854782): Measure registration timeouts.
  __weak PageContextWrapper* weakSelf = self;
  auto run_barrier_once = base::BindRepeating(
      [](base::RepeatingClosure barrier, __weak PageContextWrapper* weakSelf) {
        [weakSelf completeRegistrationWaitWithBarrier:barrier];
      },
      std::move(barrier), weakSelf);

  // Start the global registration timer.
  _registrationTimeoutTimer.Start(FROM_HERE, kRegistrationTimeout,
                                  run_barrier_once);

  // The barrier that waits for all registrations.
  base::RepeatingClosure registrationBarrier =
      base::BarrierClosure(discoveredRemoteTokens.size(), run_barrier_once);

  for (const auto& token : discoveredRemoteTokens) {
    registrar->DeclareNewRemoteToken(
        token, base::BindOnce([](base::RepeatingClosure barrier,
                                 autofill::LocalFrameToken) { barrier.Run(); },
                              registrationBarrier));
  }
}

// Set the constructed APC tree on the PageContext proto.
- (void)webFramesAnnotatedPageContentFetchCompleted {
  if (_shouldGetInnerText) {
    _pageContext->set_allocated_inner_text(_innerText.release());

    [_pageContextMetrics
        executionFinishedForTask:PageContextTask::kInnerText
            withCompletionStatus:PageContextCompletionStatus::kSuccess];
  }

  if (_shouldGetAnnotatedPageContent) {
    size_t sizeInBytes = _rootAPCNode->ByteSizeLong();

    _pageContext->set_allocated_annotated_page_content(_rootAPCNode.release());

    [_pageContextMetrics
        executionFinishedForTask:PageContextTask::kAnnotatedPageContent
            withCompletionStatus:PageContextCompletionStatus::kSuccess];
    int sizeInBytesInt = base::saturated_cast<int>(sizeInBytes);
    [_pageContextMetrics logAnnotatedPageContentSize:sizeInBytesInt];
    [_pageContextMetrics
        logAnnotatedPageContentHighRangeSizeInKb:sizeInBytesInt];
  }
}

// Populate the main frame's ContentNode subtree with the correct nodes and
// their values. Adds Main Frame data and the root text ContentNode.
- (void)populateMainFrameSubtreeForLightExtractionWithValue:
            (const base::DictValue&)value
                                                     origin:(const url::Origin&)
                                                                origin {
  // Set the main frame's security origin.
  PopulateFrameDataNode(value, origin, _rootAPCNode->mutable_main_frame_data());

  // Set its child text node.
  [self populateTextInfoNodeWithValue:value
                               origin:origin
                           parentNode:_rootAPCNode->mutable_root_node()];

  // Set its children anchor nodes.
  [self populateAnchorNodeChildrenWithValue:value
                                 parentNode:_rootAPCNode->mutable_root_node()];
}

// Populate a ContentNode with a TextInfo node and its correct values.
- (void)populateTextInfoNodeWithValue:(const base::DictValue&)value
                               origin:(const url::Origin&)origin
                           parentNode:(optimization_guide::proto::ContentNode*)
                                          parentNode {
  if (!parentNode) {
    return;
  }

  // Early return if there is no text to add.
  const std::string* innerTextPtr =
      value.FindString(kCurrentNodeInnerTextDictKey);
  if (!innerTextPtr) {
    return;
  }
  std::string_view trimmedText =
      base::TrimWhitespaceASCII(*innerTextPtr, base::TRIM_ALL);
  if (trimmedText.empty()) {
    return;
  }

  // Create and add the text node.
  optimization_guide::proto::ContentNode* childTextNode =
      parentNode->add_children_nodes();
  childTextNode->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  childTextNode->mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content(trimmedText);

  if (_shouldGetInnerText) {
    _innerText->append(trimmedText);
  }
}

// Populate the ContentNode subtree for an iframe with the correct values.
// Also recursively populates the subtrees for all of this iframe's children.
- (void)populateIframeSubtreeWithValue:(const base::DictValue&)value
                                origin:(const url::Origin&)origin
                                  node:(optimization_guide::proto::ContentNode*)
                                           node {
  const std::string* remoteTokenString =
      _config->graft_cross_origin_frame_content()
          ? value.FindString(kRemoteFrameTokenKey)
          : nullptr;

  if (remoteTokenString) {
    // Register a placeholder for the frame content when the frame is on a
    // different origin from the parent frame.
    std::optional<autofill::RemoteFrameToken> remote =
        DeserializeFrameIdAsRemoteFrameToken(*remoteTokenString);
    if (remote) {
      _grafter.RegisterPlaceholder(*remote, node);
    }

    return;
  }

  // Create the child iframe node.
  node->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  // Set its FrameData values.
  optimization_guide::proto::FrameData* nodeFrameData =
      node->mutable_content_attributes()
          ->mutable_iframe_data()
          ->mutable_frame_data();
  PopulateFrameDataNode(value, origin, nodeFrameData);

  // Create the nested root child ContentNode.
  optimization_guide::proto::ContentNode* childRootNode =
      node->add_children_nodes();
  childRootNode->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

  // Create the nested text node.
  [self populateTextInfoNodeWithValue:value
                               origin:origin
                           parentNode:childRootNode];

  // Create the children anchor nodes.
  [self populateAnchorNodeChildrenWithValue:value parentNode:childRootNode];

  // Recursively populate the ContentNode subtree for any children iframes.
  // Child frame content will either be filled immediately or claimed for
  // later.
  const base::ListValue* childrenFrames =
      value.FindList(kChildrenFramesDictKey);
  if (childrenFrames && !childrenFrames->empty()) {
    for (const auto& childFrame : *childrenFrames) {
      if (childFrame.is_dict()) {
        optimization_guide::proto::ContentNode* childNode =
            childRootNode->add_children_nodes();
        [self populateIframeSubtreeWithValue:childFrame.GetDict()
                                      origin:origin
                                        node:childNode];
      }
    }
  }
  return;
}

// Populate all anchor tags as AnchorData nodes which are direct children
// of `parentNode`.
- (void)populateAnchorNodeChildrenWithValue:(const base::DictValue&)value
                                 parentNode:
                                     (optimization_guide::proto::ContentNode*)
                                         parentNode {
  if (!parentNode) {
    return;
  }

  const base::ListValue* links = value.FindList(kFrameLinksDictKey);
  if (!links || links->empty()) {
    return;
  }

  for (const auto& linkValue : *links) {
    [self populateAnchorNodeWithValue:&linkValue parentNode:parentNode];
  }
}

// Creates an AnchorData node (with the corresponding URL) with one child
// TextInfo node (with the corresponding innerText). Set the AnchorData node
// as direct child of `parentNode`.
- (void)populateAnchorNodeWithValue:(const base::Value*)linkData
                         parentNode:(optimization_guide::proto::ContentNode*)
                                        parentNode {
  if (!linkData || !linkData->is_dict() || !parentNode) {
    return;
  }

  const std::string* href = linkData->GetDict().FindString(kLinkHREFDictKey);
  if (!href || href->empty()) {
    return;
  }

  // Create the anchor node.
  optimization_guide::proto::ContentNode* anchorNode =
      parentNode->add_children_nodes();
  anchorNode->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);

  // Set the anchor data (the HREF).
  anchorNode->mutable_content_attributes()->mutable_anchor_data()->set_url(
      *href);

  // Create a child text node for the anchor's innerText.
  const std::string* linkText =
      linkData->GetDict().FindString(kLinkTextDictKey);
  if (!linkText || linkText->empty() ||
      base::TrimWhitespaceASCII(*linkText, base::TRIM_ALL).empty()) {
    return;
  }

  // Set the child text node's text value.
  optimization_guide::proto::ContentNode* textNode =
      anchorNode->add_children_nodes();
  textNode->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  textNode->mutable_content_attributes()->mutable_text_data()->set_text_content(
      *linkText);
}

// Returns YES if a different `NavigationItem` committed since construction.
// Navigations that keep the construction-time item are not detected: a
// back/forward round trip to it (`A -> B -> A`), a same-URL reload, and
// `history.replaceState()`. Navigations that create a new item, including
// `history.pushState()` and fragment navigations, are detected.
- (BOOL)hasNavigatedSinceConstruction {
  CHECK(_webState);
  return LastCommittedNavigationItemID(*_webState) !=
         _constructionNavigationItemID;
}

// Called when the overall execution times out. Cancels the timer and executes
// the completion callback with `kTimeout`.
- (void)onTimeout {
  if (!_completionCallback) {
    return;
  }

  DLOG(WARNING) << "PageContextWrapper execution timed out.";

  [_pageContextMetrics
      executionFinishedForTask:PageContextTask::kOverall
          withCompletionStatus:PageContextCompletionStatus::kTimeout];

  std::move(_completionCallback)
      .Run(base::unexpected(PageContextWrapperError::kTimeout));
}

#pragma mark - Testing

// Test-only hooks to allow synchronous unit testing of the screenshot masking
// and redaction bounding box collection engine without requiring an
// asynchronous WKWebView E2E snapshot round-trip.
- (void)encodeImageAndSetTabScreenshotForTesting:(UIImage*)image {
  [self stashRawScreenshotImage:image];
  if (_rawScreenshotImage) {
    [self applyRedactionsAndEncodeScreenshot:_rawScreenshotImage];
  }
}

- (void)setBoxesToRedactForTesting:(const std::vector<CGRect>&)boxes {
  _universalBoundingBoxesForRedaction = boxes;
}

- (const std::vector<CGRect>&)boxesToRedactForTesting {
  return _universalBoundingBoxesForRedaction;
}

- (optimization_guide::proto::PageContext*)pageContextForTesting {
  if (_rootAPCNode) {
    _pageContext->mutable_annotated_page_content()->CopyFrom(*_rootAPCNode);
  }
  return _pageContext.get();
}

- (optimization_guide::proto::AnnotatedPageContent*)rootAPCNodeForTesting {
  if (!_rootAPCNode) {
    _rootAPCNode =
        std::make_unique<optimization_guide::proto::AnnotatedPageContent>();
  }
  return _rootAPCNode.get();
}

- (FrameGrafter&)grafterForTesting {
  return _grafter;
}

- (CGRect)visibleWebViewportRectForTesting {
  return [self visibleWebViewportRect];
}

@end
