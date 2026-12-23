// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/history/history_tab_helper.h"

#include <optional>
#include <string>

#include "base/metrics/histogram_macros.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/complex_tasks/task_tab_helper.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/no_state_prefetch_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "components/actor/core/task_id.h"
#include "components/history/content/browser/history_context_helper.h"
#include "components/history/core/browser/history_constants.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/sessions/content/navigation_task_id.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/http/http_response_headers.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/jni_string.h"
#include "chrome/browser/android/background_tab_manager.h"
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/flags/android/chrome_session_state.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "components/feed/core/v2/public/feed_api.h"  // nogncheck crbug.com/40147906
#include "components/feed/core/v2/public/feed_service.h"  // nogncheck crbug.com/40147906
#include "content/public/browser/web_contents.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/history/jni_headers/HistoryTabHelper_jni.h"
#else
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif

namespace {

using content::NavigationEntry;
using content::WebContents;
#if BUILDFLAG(IS_ANDROID)
using chrome::android::BackgroundTabManager;
#endif

#if BUILDFLAG(IS_ANDROID)
bool IsNavigationFromFeed(content::WebContents& web_contents, const GURL& url) {
  feed::FeedService* feed_service =
      feed::FeedServiceFactory::GetForBrowserContext(
          web_contents.GetBrowserContext());
  if (!feed_service) {
    return false;
  }

  return feed_service->GetStream()->WasUrlRecentlyNavigatedFromFeed(url);
}
#endif  // BUILDFLAG(IS_ANDROID)

bool ShouldConsiderForNtpMostVisited(
    content::WebContents& web_contents,
    content::NavigationHandle* navigation_handle) {
#if BUILDFLAG(IS_ANDROID)
  // Clicks on content suggestions on the NTP should not contribute to the
  // Most Visited tiles in the NTP.
  CHECK(!navigation_handle->GetRedirectChain().empty(),
        base::NotFatalUntil::M161);
  if (ui::PageTransitionCoreTypeIs(navigation_handle->GetPageTransition(),
                                   ui::PAGE_TRANSITION_AUTO_BOOKMARK) &&
      IsNavigationFromFeed(web_contents,
                           navigation_handle->GetRedirectChain()[0])) {
    return false;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  return true;
}

// Returns the page associated with `opener_web_contents`.
std::optional<history::Opener> GetHistoryOpenerFromWebContents(
    content::WebContents* opener_web_contents) {
  if (!opener_web_contents) {
    return std::nullopt;
  }

  // The last committed entry could hypothetically change from when the opener
  // was set on `HistoryTabHelper` to when this function gets called. It is
  // unlikely that it will change since we should only be calling this on
  // the first navigation this tab helper observes, but we are fine with that
  // edge case.
  auto* last_committed_entry =
      opener_web_contents->GetController().GetLastCommittedEntry();
  if (!last_committed_entry) {
    return std::nullopt;
  }

  return history::Opener(history::ContextIDForWebContents(opener_web_contents),
                         last_committed_entry->GetUniqueID(),
                         opener_web_contents->GetLastCommittedURL());
}

// A helper function for when the `WebContents` is a weak pointer.
std::optional<history::Opener> GetHistoryOpenerFromWeakWebContents(
    base::WeakPtr<content::WebContents> weak_web_contents) {
  if (!weak_web_contents) {
    return std::nullopt;
  }
  return GetHistoryOpenerFromWebContents(weak_web_contents.get());
}

const actor::ActorTask* GetActingActorTask(content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  auto* actor_service =
      actor::ActorKeyedService::Get(web_contents->GetBrowserContext());
  return actor_service
             ? actor_service->GetActingActorTaskForWebContents(web_contents)
             : nullptr;
}

// Returns the TaskId associated with an active actor task on the given
// `web_contents` or from `chrome_ui_data`.
//
// `chrome_ui_data` captures the actor task at navigation start time, but is
// null for same-document navigations and in tests. In those cases, we fall back
// to checking the active actor task on `web_contents`.
//
// TODO(crbug.com/545069770): Unify actor attribution across navigation types
// so a fallback is not needed.
actor::TaskId GetActorTaskId(content::WebContents* web_contents,
                             const ChromeNavigationUIData* chrome_ui_data) {
  if (chrome_ui_data) {
    return chrome_ui_data->actor_task_id();
  }
  const actor::ActorTask* task = GetActingActorTask(web_contents);
  return task ? task->id() : actor::TaskId();
}

// Returns whether history recording should be skipped for an active actor task
// on `web_contents` or from `chrome_ui_data`.
//
// `chrome_ui_data` captures the task's setting at navigation start time, but
// is null for same-document navigations and in tests. In those cases, we fall
// back to checking the active actor task on `web_contents`.
//
// TODO(crbug.com/545069770): Unify actor attribution across navigation types
//   so a fallback is not needed.
bool ShouldSkipActorHistoryRecording(
    content::WebContents* web_contents,
    const ChromeNavigationUIData* chrome_ui_data) {
  if (chrome_ui_data) {
    return chrome_ui_data->skip_actor_history_recording();
  }
  const actor::ActorTask* task = GetActingActorTask(web_contents);
  return task && task->skip_history_recording();
}

history::VisitContextAnnotations::BrowserType GetBrowserType(
    WebContents* web_contents) {
#if BUILDFLAG(IS_ANDROID)
  TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
  if (!tab_model) {
    return history::VisitContextAnnotations::BrowserType::kUnknown;
  }
  switch (tab_model->activity_type()) {
    case chrome::android::ActivityType::kTabbed:
      return history::VisitContextAnnotations::BrowserType::kTabbed;
    case chrome::android::ActivityType::kCustomTab:
      return history::VisitContextAnnotations::BrowserType::kCustomTab;
    case chrome::android::ActivityType::kAuthTab:
      return history::VisitContextAnnotations::BrowserType::kAuthTab;
    case chrome::android::ActivityType::kTrustedWebActivity:
    case chrome::android::ActivityType::kWebapp:
    case chrome::android::ActivityType::kWebApk:
    case chrome::android::ActivityType::kPreFirstTab:
    case chrome::android::ActivityType::kDevTools:
      return history::VisitContextAnnotations::BrowserType::kUnknown;
  }
#else
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    return history::VisitContextAnnotations::BrowserType::kUnknown;
  }
  switch (browser->GetType()) {
    case BrowserWindowInterface::Type::TYPE_NORMAL:
      return history::VisitContextAnnotations::BrowserType::kTabbed;
    case BrowserWindowInterface::Type::TYPE_POPUP:
    case BrowserWindowInterface::Type::TYPE_APP:
    case BrowserWindowInterface::Type::TYPE_APP_POPUP:
    case BrowserWindowInterface::Type::TYPE_FLOATING:
      return history::VisitContextAnnotations::BrowserType::kPopup;
    case BrowserWindowInterface::Type::TYPE_DEVTOOLS:
      return history::VisitContextAnnotations::BrowserType::kUnknown;
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

history::VisitContentAnnotations::PasswordState
ConvertSessionsPasswordStateToHistory(
    sessions::SerializedNavigationEntry::PasswordState password_state) {
  switch (password_state) {
    case sessions::SerializedNavigationEntry::PASSWORD_STATE_UNKNOWN:
      return history::VisitContentAnnotations::PasswordState::kUnknown;
    case sessions::SerializedNavigationEntry::NO_PASSWORD_FIELD:
      return history::VisitContentAnnotations::PasswordState::kNoPasswordField;
    case sessions::SerializedNavigationEntry::HAS_PASSWORD_FIELD:
      return history::VisitContentAnnotations::PasswordState::kHasPasswordField;
  }
}

}  // namespace

HistoryTabHelper::HistoryTabHelper(WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<HistoryTabHelper>(*web_contents) {
  // A translate client is not always attached to web contents (e.g. tests).
  if (ChromeTranslateClient* translate_client =
          ChromeTranslateClient::FromWebContents(web_contents)) {
    translate_observation_.Observe(translate_client->GetTranslateDriver());
  }
}

HistoryTabHelper::~HistoryTabHelper() = default;

base::CallbackListSubscription
HistoryTabHelper::RegisterOnUpdatedHistoryForNavigationCallback(
    OnUpdatedHistoryForNavigationCallbackList::CallbackType callback) {
  return on_updated_history_for_navigation_callbacks_.Add(std::move(callback));
}

void HistoryTabHelper::UpdateHistoryForNavigation(
    const history::HistoryAddPageArgs& add_page_args) {
  history::HistoryService* history_service = GetHistoryService();
  if (!history_service) {
    return;
  }

  // Update the previous navigation's end time.
  if (cached_navigation_state_) {
    history_service->UpdateWithPageEndTime(
        history::ContextIDForWebContents(web_contents()),
        cached_navigation_state_->nav_entry_id, cached_navigation_state_->url,
        base::Time::Now());
  }
  // Cache the relevant fields of the current navigation, so we can later update
  // its end time too.
  cached_navigation_state_ = {add_page_args.nav_entry_id, add_page_args.url};

  // Now, actually add the new navigation to history.
  history_service->AddPage(add_page_args);
}

history::HistoryAddPageArgs HistoryTabHelper::CreateHistoryAddPageArgs(
    const GURL& virtual_url,
    base::Time timestamp,
    int nav_entry_id,
    content::NavigationHandle* navigation_handle) {
  const ui::PageTransition page_transition =
      navigation_handle->GetPageTransition();
  // Response headers can be null for navigations that don't commit or that
  // bypass the network (e.g., about:blank).
  int http_response_code =
      navigation_handle->GetResponseHeaders()
          ? navigation_handle->GetResponseHeaders()->response_code()
          : 0;
  const bool status_code_is_error =
      (http_response_code >= 400) && (http_response_code < 600);
  // Top-level frame navigations are visible; everything else is hidden.
  // Also hide top-level navigations that result in an error in order to
  // prevent the omnibox from suggesting URLs that have never been navigated
  // to successfully.  (If a top-level navigation to the URL succeeds at some
  // point, the URL will be unhidden and thus eligible to be suggested by the
  // omnibox.)
  const bool hidden =
      !ui::PageTransitionIsMainFrame(navigation_handle->GetPageTransition()) ||
      status_code_is_error;

  // If the full referrer URL is provided, use that. Otherwise, we probably have
  // an incomplete referrer due to referrer policy (empty or origin-only).
  // Fall back to the previous main frame URL if the referrer policy required
  // that only the origin be sent as the referrer and it matches the previous
  // main frame URL.
  GURL referrer_url = navigation_handle->GetReferrer().url;
  if (navigation_handle->IsInPrimaryMainFrame() && !referrer_url.is_empty() &&
      referrer_url == referrer_url.DeprecatedGetOriginAsURL() &&
      referrer_url.DeprecatedGetOriginAsURL() ==
          navigation_handle->GetPreviousPrimaryMainFrameURL()
              .DeprecatedGetOriginAsURL()) {
    referrer_url = navigation_handle->GetPreviousPrimaryMainFrameURL();
  }

  history::VisitContextAnnotations::OnVisitFields context_annotations;

  context_annotations.browser_type = GetBrowserType(web_contents());

  context_annotations.window_id =
      sessions::SessionTabHelper::IdForWindowContainingTab(web_contents());
  context_annotations.tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents());

  // Note: We can't use TaskTabHelper::get_task_id_for_navigation() here - that
  // wants the ID of a NavigationEntry, but we have a NavigationHandle which has
  // a different ID.
  const sessions::NavigationTaskId* nav_task_id =
      tasks::TaskTabHelper::GetCurrentTaskId(web_contents());
  if (nav_task_id) {
    context_annotations.task_id = nav_task_id->id();
    context_annotations.root_task_id = nav_task_id->root_id();
    context_annotations.parent_task_id = nav_task_id->parent_id();
  }

  context_annotations.response_code = http_response_code;

  ChromeNavigationUIData* chrome_ui_data = static_cast<ChromeNavigationUIData*>(
      navigation_handle->GetNavigationUIData());

  // (crbug.com/365922169) When generating the HistoryAddPageArgs below,
  // we must calculate the value for its member `visit_context_ephemerality`.
  // This member represents whether our navigation came from a credentialless
  // iframe (which is an ephemeral context). Our goal is to use this
  // information to avoid storing ephemeral navigations from
  // credentialless iframes in the history backend. Currently, this is
  // behavior which will be tested behind the partitioned :visited links
  // experiments flag (
  // PartitionVisitedLinkDatabaseWithSelfLinks). HOWEVER, due to layering
  // constraints, we do not have the ability to check these blink::feature
  // flags in any code found in components/history/core/ (which is where
  // most history DB code lives).

  // Instead, we check the values of these flags here - setting
  // `visit_context_ephemerality` to `kNotEphemeral` if neither of these
  // experimental flags are enabled. Once the experiments have completed,
  // `visit_context_ephemerality` will go back to being a pure check of whether
  // the navigation is from a credentialless iframe.
  const bool are_partitioned_visited_links_enabled =
      base::FeatureList::IsEnabled(
          blink::features::kPartitionVisitedLinkDatabaseWithSelfLinks);
  const history::VisitContextEphemerality visit_context_ephemerality =
      are_partitioned_visited_links_enabled &&
              navigation_handle->GetRenderFrameHost() &&
              navigation_handle->GetRenderFrameHost()
                  ->GetStorageKey()
                  .nonce()
                  .has_value()
          ? history::VisitContextEphemerality::kEphemeral
          : history::VisitContextEphemerality::kNotEphemeral;

  const actor::TaskId actor_task_id =
      GetActorTaskId(web_contents(), chrome_ui_data);

  // If the visit was initiated by an actor, it should not contribute to the
  // Most Visited tiles in the NTP. We also don't want to count 404 navigations
  // as visits when calculating the Most Visited.
  const bool should_consider_for_ntp_most_visited =
      !actor_task_id && http_response_code != 404 &&
      ShouldConsiderForNtpMostVisited(*web_contents(), navigation_handle);

  // Reloads do not result in calling TitleWasSet() (which normally sets
  // the title), so a reload needs to set the title. This is
  // important for a reload after clearing history.
  const std::optional<std::u16string> title =
      navigation_handle->IsSameDocument() ||
              navigation_handle->GetReloadType() != content::ReloadType::NONE
          ? std::optional<std::u16string>(
                navigation_handle->GetWebContents()->GetTitle())
          : std::nullopt;

  // Only compute the opener page if it's the first committed page for this
  // WebContents.
  const std::optional<history::Opener> opener =
      navigation_handle->GetPreviousPrimaryMainFrameURL().is_empty()
          ? GetHistoryOpenerFromWeakWebContents(opener_web_contents_)
          // Or use the opener for same-document navigations to connect these
          // visits.
          : (navigation_handle->IsSameDocument()
                 ? std::make_optional(history::Opener(
                       history::ContextIDForWebContents(web_contents()),
                       nav_entry_id,
                       navigation_handle->GetPreviousPrimaryMainFrameURL()))
                 : std::nullopt);

  // Top-level URL is used to calculate the triple-key for partitioned :visited
  // links. When a navigation occurs, the top-level url is the previous primary
  // main frame. However, sometimes this information is not available to us; for
  // example, a navigation may open in a new tab or have a severed opener
  // relationship. For `LINK` type navigations, this may be a context click to
  // open a link in a new tab or a link with target="_blank". Since we want to
  // construct an accurate triple key for all links, we populate their top-level
  // url with either opener URL or live original opener chain URL, whichever
  // is available.
  std::optional<GURL> top_level_url =
      navigation_handle->GetPreviousPrimaryMainFrameURL();
  // If there is not a valid previous primary main frame, attempt to replace it.
  if (!top_level_url.has_value() || !top_level_url->is_valid()) {
    // We support the use of opener or opener chain URL for `LINK` types only.
    if (ui::PageTransitionCoreTypeIs(page_transition,
                                     ui::PAGE_TRANSITION_LINK)) {
      // If available and valid, use opener URL.
      if (opener.has_value() && opener->url.is_valid()) {
        top_level_url = opener->url;
      } else if (web_contents()->HasLiveOriginalOpenerChain()) {
        // Otherwise, check for a valid URL at the root of our opener chain.
        const std::optional<history::Opener> root =
            GetHistoryOpenerFromWebContents(
                web_contents()->GetFirstWebContentsInLiveOriginalOpenerChain());
        // If available and valid, use the root opener URL.
        if (root.has_value() && root->url.is_valid()) {
          top_level_url = root->url;
        }
      }
    }
  }

  // Frame URL is used to calculate the triple-key for partitioned :visited
  // links. When a navigation occurs, this value is typically the initiator
  // URL, obtained from the `initiator_origin` member of CommonNavigationParams.
  // However, there are some cases where initiator origin is not provided.
  // In those cases, we will fallback on the referrer URL, if present.
  std::optional<GURL> frame_url;
  if (navigation_handle->GetInitiatorOrigin().has_value()) {
    // The VisitedLinkDatabase stores the triple keys via URL to be efficient.
    // However, in practice, the triple-partiton key is only concerned about
    // frame origin. So while we persist keys across sessions via URL, we do not
    // care about persisting the entire URL path. Therefore, it is okay to use
    // url::Origin::GetURL() here.
    frame_url = navigation_handle->GetInitiatorOrigin()->GetURL();
  }
  if (!frame_url.has_value() || !frame_url->is_valid()) {
    // If valid, use referrer URL to replace an invalid initiator frame URL.
    if (referrer_url.is_valid()) {
      frame_url = referrer_url;
    }
  }

  const history::VisitResponseCodeCategory response_code_category =
      http_response_code == 404 ? history::VisitResponseCodeCategory::k404
                                : history::VisitResponseCodeCategory::kNot404;

  // TODO(crbug.com/434976953): Move TaskId to be accessible by
  // HistoryAddPageArgs, so we can pass actor_task_id() directly without getting
  // int32 value.
  history::HistoryAddPageArgs add_page_args(
      navigation_handle->GetURL(), timestamp,
      history::ContextIDForWebContents(web_contents()), nav_entry_id,
      navigation_handle->GetNavigationId(), referrer_url,
      navigation_handle->GetRedirectChain(), page_transition, hidden,
      actor_task_id ? history::SOURCE_ACTOR : history::SOURCE_BROWSED,
      response_code_category, navigation_handle->DidReplaceEntry(),
      should_consider_for_ntp_most_visited, visit_context_ephemerality, title,
      top_level_url, frame_url, opener,
      chrome_ui_data == nullptr ? std::nullopt : chrome_ui_data->bookmark_id(),
      app_id_, std::move(context_annotations),
      actor_task_id ? std::make_optional(actor_task_id.value()) : std::nullopt);

  if (ui::PageTransitionIsMainFrame(page_transition) &&
      virtual_url != navigation_handle->GetURL()) {
    // Hack on the "virtual" URL so that it will appear in history. For some
    // types of URLs, we will display a magic URL that is different from where
    // the page is actually navigated. We want the user to see in history what
    // they saw in the URL bar, so we add the virtual URL as a redirect.  This
    // only applies to the main frame, as the virtual URL doesn't apply to
    // sub-frames.
    add_page_args.url = virtual_url;
    if (!add_page_args.redirects.empty()) {
      add_page_args.redirects.back() = virtual_url;
    }
  }
  return add_page_args;
}

void HistoryTabHelper::OnURLVisited(
    history::HistoryService* history_service,
    const history::VisitedURLInfo& visited_url_info) {
  if (clear_app_id_after_first_commit_) {
    app_id_ = std::nullopt;
  }
  history_service_observation_.Reset();
}

void HistoryTabHelper::HistoryServiceBeingDeleted(
    history::HistoryService* history_service) {
  history_service_observation_.Reset();
}

void HistoryTabHelper::OnPasswordStateUpdated(
    sessions::SerializedNavigationEntry::PasswordState password_state) {
  if (actor_skips_history_for_current_page_) {
    return;
  }

  if (history::HistoryService* hs = GetHistoryService()) {
    NavigationEntry* entry =
        web_contents()->GetController().GetLastCommittedEntry();
    if (entry) {
      hs->SetPasswordStateForVisit(
          history::ContextIDForWebContents(web_contents()),
          entry->GetUniqueID(), web_contents()->GetLastCommittedURL(),
          ConvertSessionsPasswordStateToHistory(password_state));
    }
  }
}

void HistoryTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted()) {
    return;
  }

  if (navigation_handle->IsInPrimaryMainFrame()) {
    is_loading_ = true;
    num_title_changes_ = 0;
  } else if (!navigation_handle->IsInMainFrame() &&
             !navigation_handle->HasSubframeNavigationEntryCommitted()) {
    // Filter out unwanted URLs. We don't add auto-subframe URLs that don't
    // change which NavigationEntry is current. They are a large part of history
    // (think iframes for ads) and we never display them in history UI. We will
    // still add manual subframes, which are ones the user has clicked on to
    // get.
    return;
  }

  // Before some error navigations are filtered out with ShouldUpdateHistory(),
  // we need to estimate the proportion of navigatons with [4XX - 5XX] HTTP
  // status codes.
  int http_response_code = 0;
  if (navigation_handle->GetResponseHeaders()) {
    http_response_code =
        navigation_handle->GetResponseHeaders()->response_code();
  }
  UMA_HISTOGRAM_BOOLEAN(
      "History.Is4XXOr5XXStatusCode",
      (http_response_code >= 400) && (http_response_code < 600));

  // Update history. Note that this needs to happen after the entry is complete,
  // which WillNavigate[Main,Sub]Frame will do before this function is called.
  UMA_HISTOGRAM_BOOLEAN("History.ShouldUpdateHistory",
                        navigation_handle->ShouldUpdateHistory());

  // Update before returning on !ShouldUpdateHistory() so cross-document
  // navigations like error pages still update the flag, while same-document
  // navigations that do not update history (e.g. non-gesture replaceState)
  // leave it unchanged. A history-updating same-document navigation after an
  // actor task stops acting on the tab is recorded and clears the flag.
  const bool should_skip_for_actor = ShouldSkipActorHistoryRecording(
      web_contents(), static_cast<const ChromeNavigationUIData*>(
                          navigation_handle->GetNavigationUIData()));
  if (navigation_handle->IsInPrimaryMainFrame() &&
      (!navigation_handle->IsSameDocument() ||
       navigation_handle->ShouldUpdateHistory())) {
    actor_skips_history_for_current_page_ = should_skip_for_actor;
  }

  if (!navigation_handle->ShouldUpdateHistory()) {
    return;
  }

  // No-state prefetch should not update history. The prefetch will have its own
  // WebContents with all observers (including |this|), and go through the
  // normal flow of a navigation, including commit.
  prerender::NoStatePrefetchManager* no_state_prefetch_manager =
      prerender::NoStatePrefetchManagerFactory::GetForBrowserContext(
          web_contents()->GetBrowserContext());
  if (no_state_prefetch_manager &&
      no_state_prefetch_manager->IsWebContentsPrefetching(web_contents())) {
    return;
  }

  if (should_skip_for_actor) {
    return;
  }

  CHECK(navigation_handle->GetRenderFrameHost()->GetPage().IsPrimary(),
        base::NotFatalUntil::M161);

  // Most of the time, the displayURL matches the loaded URL, but for about:
  // URLs, we use a data: URL as the real value.  We actually want to save the
  // about: URL to the history db and keep the data: URL hidden. This is what
  // the WebContents' URL getter does.
  NavigationEntry* last_committed =
      web_contents()->GetController().GetLastCommittedEntry();
  base::Time timestamp = last_committed->GetTimestamp();
  history::HistoryAddPageArgs add_page_args = CreateHistoryAddPageArgs(
      web_contents()->GetLastCommittedURL(), timestamp,
      last_committed->GetUniqueID(), navigation_handle);

  if (!IsEligibleTab(add_page_args)) {
    return;
  }

  UpdateHistoryForNavigation(add_page_args);

  if (add_page_args.response_code_category ==
      history::VisitResponseCodeCategory::k404) {
    // Don't notify observers for 404 visits, since those navigations aren't
    // relevant.
    return;
  }

  on_updated_history_for_navigation_callbacks_.Notify(
      navigation_handle->GetNavigationId(),
      navigation_handle->IsInPrimaryMainFrame(), timestamp, add_page_args.url);
}

void HistoryTabHelper::DidFinishLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& validated_url) {
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    return;
  }

  is_loading_ = false;
  last_load_completion_ = base::TimeTicks::Now();
}

void HistoryTabHelper::DidOpenRequestedURL(
    content::WebContents* new_contents,
    content::RenderFrameHost* source_render_frame_host,
    const GURL& url,
    const content::Referrer& referrer,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    bool started_from_context_menu,
    bool renderer_initiated) {
  HistoryTabHelper* new_history_tab_helper =
      HistoryTabHelper::FromWebContents(new_contents);
  if (!new_history_tab_helper) {
    return;
  }

  // This should only be set once on a new tab helper.
  // TODO(crbug.com/571276287): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!new_history_tab_helper->opener_web_contents_);
  new_history_tab_helper->opener_web_contents_ = web_contents()->GetWeakPtr();
}

void HistoryTabHelper::OnLanguageDetermined(
    const translate::LanguageDetectionDetails& details) {
  if (actor_skips_history_for_current_page_) {
    return;
  }

  if (history::HistoryService* hs = GetHistoryService()) {
    NavigationEntry* entry =
        web_contents()->GetController().GetLastCommittedEntry();
    if (entry) {
      hs->SetPageLanguageForVisit(
          history::ContextIDForWebContents(web_contents()),
          entry->GetUniqueID(), web_contents()->GetLastCommittedURL(),
          details.adopted_language);
    }
  }
}

void HistoryTabHelper::TitleWasSet(NavigationEntry* entry) {
  if (!entry || actor_skips_history_for_current_page_) {
    return;
  }

  // Protect against pages changing their title too often.
  if (num_title_changes_ >= history::kMaxTitleChanges) {
    return;
  }

  // Only store page titles into history if they were set while the page was
  // loading or during a brief span after load is complete. This fixes the case
  // where a page uses a title change to alert a user of a situation but that
  // title change ends up saved in history.
  if (is_loading_ || (base::TimeTicks::Now() - last_load_completion_ <
                      history::GetTitleSettingWindow())) {
    history::HistoryService* hs = GetHistoryService();
    if (hs) {
      hs->SetPageTitle(entry->GetVirtualURL(), entry->GetTitleForDisplay());
      ++num_title_changes_;
    }
  }
}

history::HistoryService* HistoryTabHelper::GetHistoryService() {
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (profile->IsOffTheRecord()) {
    return nullptr;
  }

  return HistoryServiceFactory::GetForProfile(
      profile, ServiceAccessType::IMPLICIT_ACCESS);
}

void HistoryTabHelper::WebContentsDestroyed() {
  translate_observation_.Reset();

  history::HistoryService* history_service = GetHistoryService();
  if (!history_service) {
    return;
  }

  history::ContextID context_id =
      history::ContextIDForWebContents(web_contents());

  // If there is a current history-eligible navigation in this tab (i.e.
  // `cached_navigation_state_` exists), that visit is concluded now, so update
  // its end time.
  if (cached_navigation_state_) {
    history_service->UpdateWithPageEndTime(
        context_id, cached_navigation_state_->nav_entry_id,
        cached_navigation_state_->url, base::Time::Now());
  }

  history_service->ClearCachedDataForContextID(context_id);
}

bool HistoryTabHelper::IsEligibleTab(
    const history::HistoryAddPageArgs& add_page_args) const {
  if (force_eligible_tab_for_testing_) {
    return true;
  }

#if BUILDFLAG(IS_ANDROID)
  if (web_contents()) {
    auto* background_tab_manager =
        BackgroundTabManager::FromWebContents(web_contents());
    if (background_tab_manager) {
      // No history insertion is done for now since this is a tab that
      // speculates future navigations. Just caching and returning for now.
      background_tab_manager->CacheHistory(add_page_args);
      return false;
    }
  }
  return true;
#else
  // Don't update history if this web contents isn't associated with a tab.
  return GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
             web_contents()) != nullptr;
#endif
}

#if BUILDFLAG(IS_ANDROID)
void HistoryTabHelper::SetClearAppIdAfterFirstCommit() {
  history::HistoryService* history_service = GetHistoryService();
  if (!history_service) {
    return;
  }
  clear_app_id_after_first_commit_ = true;
  if (!history_service_observation_.IsObserving()) {
    history_service_observation_.Observe(history_service);
  }
}

static void JNI_HistoryTabHelper_SetAppIdNative(
    const std::optional<std::string>& app_id,
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  auto* web_contents = content::WebContents::FromJavaWebContents(jweb_contents);
  auto* history_tab_helper = HistoryTabHelper::FromWebContents(web_contents);
  history_tab_helper->SetAppId(app_id);
}
static void JNI_HistoryTabHelper_SetAppIdForViewIntentNative(
    const std::optional<std::string>& app_id,
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  auto* web_contents = content::WebContents::FromJavaWebContents(jweb_contents);
  auto* history_tab_helper = HistoryTabHelper::FromWebContents(web_contents);
  history_tab_helper->SetClearAppIdAfterFirstCommit();
  history_tab_helper->SetAppId(app_id);
}
static std::optional<std::string> JNI_HistoryTabHelper_GetAppIdForTestingNative(
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  auto* web_contents = content::WebContents::FromJavaWebContents(jweb_contents);
  auto* history_tab_helper = HistoryTabHelper::FromWebContents(web_contents);
  return history_tab_helper->GetAppId();
}
#endif
WEB_CONTENTS_USER_DATA_KEY_IMPL(HistoryTabHelper);

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(HistoryTabHelper)
#endif
