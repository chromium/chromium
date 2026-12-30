// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/arc/arc_external_protocol_dialog.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "chrome/browser/apps/link_capturing/metrics/intent_handling_metrics.h"
#include "chrome/browser/chromeos/arc/arc_web_contents_data.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/experiences/arc/intent_helper/arc_intent_helper_package.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "url/gurl.h"

using content::WebContents;

namespace arc {

namespace {

struct InitiationContext {
  url::Origin initial_main_frame_origin;
  bool has_initiator_document = false;
  content::WeakDocumentPtr initiator_document;
  // Verified non-opaque origin eligible for per-origin persistence, or
  // std::nullopt if the initiating document is opaque or could not be verified.
  std::optional<url::Origin> persistence_origin;
};

// Returns true if |web_contents| is gone, its primary main frame has navigated
// to a different origin since the external protocol request started, or the
// initiating document (when known) is no longer active.
//
// IntentPickerBubbleView closes itself on cross-origin main-frame navigations
// once shown, but RunArcExternalProtocolDialog() makes asynchronous IPCs to ARC
// (RequestUrlHandlerList and GetActivityIcons) before the bubble exists. A page
// can therefore navigate to a different origin (or a subframe initiator can
// navigate/detach) while those IPCs are in flight, or before acceptance runs;
// callers check this helper to avoid prompting or launching on top of a
// different origin.
bool HasNavigatedAway(WebContents* web_contents,
                      const InitiationContext& initiation_context) {
  if (!web_contents) {
    return true;
  }
  if (!web_contents->GetPrimaryMainFrame()
           ->GetLastCommittedOrigin()
           .IsSameOriginWith(initiation_context.initial_main_frame_origin)) {
    return true;
  }
  if (initiation_context.has_initiator_document) {
    content::RenderFrameHost* rfh =
        initiation_context.initiator_document.AsRenderFrameHostIfValid();
    if (!rfh || !rfh->IsActive()) {
      return true;
    }
  }
  return false;
}

bool CanRememberForOrigin(Profile* profile,
                          base::optional_ref<const url::Origin> origin) {
  if (!profile || profile->IsOffTheRecord() || !profile->GetPrefs() ||
      !origin.has_value()) {
    return false;
  }
  return ExternalProtocolHandler::MayRememberAllowDecisionsForThisOrigin(
      origin.as_ptr());
}

std::optional<std::string_view> GetPreferredPackageForOrigin(
    Profile* profile,
    base::optional_ref<const url::Origin> origin,
    std::string_view scheme) {
  if (!CanRememberForOrigin(profile, origin)) {
    return std::nullopt;
  }
  const base::DictValue& allowed_origins = profile->GetPrefs()->GetDict(
      prefs::kArcExternalProtocolPerOriginAllowedPackages);
  const base::DictValue* allowed_schemes =
      allowed_origins.FindDict(origin->Serialize());
  if (!allowed_schemes) {
    return std::nullopt;
  }
  return allowed_schemes->FindStr(scheme);
}

void SetPreferredPackageForOrigin(Profile* profile,
                                  base::optional_ref<const url::Origin> origin,
                                  std::string_view scheme,
                                  std::string_view package_name) {
  if (!CanRememberForOrigin(profile, origin)) {
    return;
  }
  ScopedDictPrefUpdate update(
      profile->GetPrefs(), prefs::kArcExternalProtocolPerOriginAllowedPackages);
  update->EnsureDict(origin->Serialize())->Set(scheme, package_name);
}

bool IsCapturableLinkNavigation(ui::PageTransition page_transition,
                                bool allow_form_submit,
                                bool is_in_fenced_frame_tree,
                                bool has_user_gesture) {
  // Navigations inside fenced frame trees are marked with
  // PAGE_TRANSITION_AUTO_SUBFRAME in order not to add session history items
  // (see https://crrev.com/c/3265344). So we only check |has_user_gesture|.
  if (is_in_fenced_frame_tree) {
    CHECK(ui::PageTransitionCoreTypeIs(page_transition,
                                       ui::PAGE_TRANSITION_AUTO_SUBFRAME),
          base::NotFatalUntil::M161);
    return has_user_gesture;
  }

  // Mask out any redirect qualifiers
  page_transition = ui::PageTransitionFromInt(
      page_transition & ~ui::PAGE_TRANSITION_IS_REDIRECT_MASK);

  if (!ui::PageTransitionCoreTypeIs(page_transition,
                                    ui::PAGE_TRANSITION_LINK) &&
      !(allow_form_submit &&
        ui::PageTransitionCoreTypeIs(page_transition,
                                     ui::PAGE_TRANSITION_FORM_SUBMIT))) {
    // Do not handle the |url| if this event wasn't spawned by the user clicking
    // on a link.
    return false;
  }

  if (std::to_underlying(ui::PageTransitionGetQualifier(page_transition)) !=
      0) {
    // Qualifiers indicate that this navigation was the result of a click on a
    // forward/back button, or typing in the URL bar. Don't handle any of those
    // types of navigations.
    return false;
  }

  return true;
}

// The proxy activity for launching an ARC IME's settings activity. These names
// have to be in sync with the ones used in ArcInputMethodManagerService.java on
// the container side. Otherwise, the picker dialog might pop up unexpectedly.
constexpr char kPackageForOpeningArcImeSettingsPage[] =
    "org.chromium.arc.applauncher";
constexpr char kActivityForOpeningArcImeSettingsPage[] =
    "org.chromium.arc.applauncher.InputMethodSettingsActivity";

void CloseTabNow(base::WeakPtr<WebContents> web_contents,
                 content::WeakDocumentPtr main_document,
                 bool safe_to_bypass_ui) {
  // HasNavigatedAway() is checked before CloseTabIfNeeded() is called. Require
  // the primary main frame document captured when the close was requested to
  // still be current so a deferred close cannot close a newly committed
  // document (including same-origin commits with no initiator in this tab).
  if (!web_contents || main_document.AsRenderFrameHostIfValid() !=
                           web_contents->GetPrimaryMainFrame()) {
    return;
  }

  if (!web_contents->GetController().IsInitialNavigation() &&
      !safe_to_bypass_ui) {
    return;
  }

  web_contents->ClosePage();
}

// Closes the tab asynchronously. This is reached from intent picker callbacks,
// e.g. when the picker bubble gets deactivated, which run in the middle of
// other browser UI work (activation and focus changes, showing dialogs and
// bubbles, executing context menu commands, ...). ClosePage() may destroy the
// WebContents synchronously, which those callers do not expect. The task is
// non-nestable so that it does not run in a loop nested in such a caller.
void CloseTabIfNeeded(base::WeakPtr<WebContents> web_contents,
                      bool safe_to_bypass_ui) {
  if (!web_contents) {
    return;
  }
  content::WeakDocumentPtr main_document =
      web_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr();
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE,
      base::BindOnce(&CloseTabNow, std::move(web_contents),
                     std::move(main_document), safe_to_bypass_ui));
}

// Tells whether or not Chrome is an app candidate for the current navigation.
bool IsChromeAnAppCandidate(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  for (const auto& handler : handlers) {
    if (handler.package_name == kArcIntentHelperPackageName) {
      return true;
    }
  }
  return false;
}

// Returns true if |handlers| only contains Chrome as an app candidate for the
// current navigation.
bool IsChromeOnlyAppCandidate(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  return handlers.size() == 1 && IsChromeAnAppCandidate(handlers);
}

// Returns true if the |handler| is for opening ARC IME settings page.
bool ForOpeningArcImeSettingsPage(
    const ArcIntentHelperMojoDelegate::IntentHandlerInfo& handler) {
  return (handler.package_name == kPackageForOpeningArcImeSettingsPage) &&
         (handler.activity_name == kActivityForOpeningArcImeSettingsPage);
}

// Shows |url| in the current tab.
void OpenUrlInChrome(base::WeakPtr<WebContents> web_contents, const GURL& url) {
  if (!web_contents) {
    return;
  }

  const ui::PageTransition page_transition_type =
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK);
  const content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          page_transition_type,
          content::Referrer(web_contents->GetLastCommittedURL(),
                            network::mojom::ReferrerPolicy::kDefault));
  web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
}

ArcIntentHelperMojoDelegate::IntentInfo CreateIntentInfo(const GURL& url,
                                                         bool ui_bypassed) {
  // Create an intent with action VIEW, the |url| we are redirecting the user to
  // and a flag that tells whether or not the user interacted with the picker UI

  constexpr char kArcIntentActionView[] = "org.chromium.arc.intent.action.VIEW";
  return ArcIntentHelperMojoDelegate::IntentInfo(
      kArcIntentActionView, /*categories=*/std::nullopt, url.spec(),
      /*type=*/std::nullopt, ui_bypassed, /*extras=*/std::nullopt);
}

// Sends |url| to ARC.
void HandleUrlInArc(base::WeakPtr<WebContents> web_contents,
                    const GurlAndActivityInfo& url_and_activity,
                    bool ui_bypassed,
                    ArcIntentHelperMojoDelegate* mojo_delegate) {
  // ArcIntentHelperMojoDelegate is already varified non-null.
  CHECK(mojo_delegate, base::NotFatalUntil::M161);

  // We want to inform ARC about whether or not the user interacted with the
  // picker UI, also since we want to be more explicit about the package and
  // activity we are using, we are relying in HandleIntent() to comunicate back
  // to ARC.
  if (mojo_delegate->HandleIntent(
          CreateIntentInfo(url_and_activity.first, ui_bypassed),
          ArcIntentHelperMojoDelegate::ActivityName(
              std::move(url_and_activity.second.package_name),
              std::move(url_and_activity.second.activity_name)))) {
    CloseTabIfNeeded(web_contents, ui_bypassed);
  }
}

// A helper function called by GetAction().
GetActionResult GetActionInternal(
    const GURL& original_url,
    const ArcIntentHelperMojoDelegate::IntentHandlerInfo& handler,
    GurlAndActivityInfo* out_url_and_activity_name) {
  if (handler.fallback_url.has_value()) {
    *out_url_and_activity_name =
        GurlAndActivityInfo(GURL(*handler.fallback_url),
                            ArcIntentHelperMojoDelegate::ActivityName(
                                handler.package_name, handler.activity_name));
    if (handler.package_name == kArcIntentHelperPackageName) {
      // Since |package_name| is "Chrome", and |fallback_url| is not null, the
      // URL must be either http or https. Check it just in case, and if not,
      // fallback to HANDLE_URL_IN_ARC;
      if (out_url_and_activity_name->first.SchemeIsHTTPOrHTTPS()) {
        return GetActionResult::OPEN_URL_IN_CHROME;
      }

      LOG(WARNING) << "Failed to handle " << out_url_and_activity_name->first
                   << " in Chrome. Falling back to ARC...";
    }
    // |fallback_url| which Chrome doesn't support is passed (e.g. market:).
    return GetActionResult::HANDLE_URL_IN_ARC;
  }

  // Unlike |handler->fallback_url|, the |original_url| should always be handled
  // in ARC since it's external to Chrome.
  *out_url_and_activity_name = GurlAndActivityInfo(
      original_url, ArcIntentHelperMojoDelegate::ActivityName(
                        handler.package_name, handler.activity_name));
  return GetActionResult::HANDLE_URL_IN_ARC;
}

// Gets an action that should be done when ARC has the |handlers| for the
// |original_url| and the user selects |selected_app_index|. When the user
// hasn't selected any app, |selected_app_index| must be set to
// |handlers.size()|.
//
// When the returned action is either OPEN_URL_IN_CHROME or HANDLE_URL_IN_ARC,
// |out_url_and_activity_name| is filled accordingly.
//
// |in_out_safe_to_bypass_ui| is used to reflect whether or not we should
// display the UI: it initially informs whether or not this navigation was
// initiated within ARC, and then gets double-checked and used to store whether
// or not the user can safely bypass the UI.
GetActionResult GetAction(
    const GURL& original_url,
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>& handlers,
    size_t selected_app_index,
    std::optional<std::string_view> preferred_package_for_origin,
    GurlAndActivityInfo* out_url_and_activity_name,
    bool* in_out_safe_to_bypass_ui) {
  CHECK(out_url_and_activity_name, base::NotFatalUntil::M161);
  CHECK(!handlers.empty(), base::NotFatalUntil::M161);

  if (selected_app_index == handlers.size()) {
    // The user hasn't made the selection yet.
    const bool started_from_arc = *in_out_safe_to_bypass_ui;

    // If |handlers| has only one element and either of the following conditions
    // is met, open the URL in Chrome or ARC without showing the picker UI.
    // 1) its package is "Chrome", open the fallback URL in the current tab
    // without showing the dialog.
    // 2) its package is not "Chrome" but it has been marked as
    // `started_from_arc`, this means that we trust the current tab
    // since its content was originated from ARC.
    // 3) its package and activity are for opening ARC IME settings page. The
    // activity is launched with an explicit user action in chrome://settings.
    if (handlers.size() == 1) {
      const GetActionResult internal_result = GetActionInternal(
          original_url, handlers[0], out_url_and_activity_name);

      if ((internal_result == GetActionResult::HANDLE_URL_IN_ARC &&
           (started_from_arc || ForOpeningArcImeSettingsPage(handlers[0]))) ||
          internal_result == GetActionResult::OPEN_URL_IN_CHROME) {
        // Make sure the |in_out_safe_to_bypass_ui| flag is actually marked, its
        // maybe not important for OPEN_URL_IN_CHROME but just for consistency.
        *in_out_safe_to_bypass_ui = true;
        return internal_result;
      }
    }

    // First check Chrome's origin-and-scheme-scoped preference.
    if (preferred_package_for_origin.has_value()) {
      for (const auto& handler : handlers) {
        if (handler.package_name == *preferred_package_for_origin) {
          *in_out_safe_to_bypass_ui = true;
          return GetActionInternal(original_url, handler,
                                   out_url_and_activity_name);
        }
      }
    }

    // Do not trust ARC's global `is_preferred` flag to silently launch an
    // Android app for web-initiated navigations, as it is not scoped to the
    // initiating origin. Only honor `is_preferred` when the navigation
    // originated from ARC or when the preferred action stays in Chrome.
    *in_out_safe_to_bypass_ui = false;
    for (const auto& handler : handlers) {
      if (!handler.is_preferred) {
        continue;
      }
      GurlAndActivityInfo candidate(
          GURL(), ArcIntentHelperMojoDelegate::ActivityName{
                      /*package=*/std::string(), /*activity=*/std::string()});
      const GetActionResult result =
          GetActionInternal(original_url, handler, &candidate);
      if (started_from_arc || result == GetActionResult::OPEN_URL_IN_CHROME) {
        *out_url_and_activity_name = std::move(candidate);
        *in_out_safe_to_bypass_ui = true;
        return result;
      }
    }
    // Ask the user to pick one.
    return GetActionResult::ASK_USER;
  }

  // The user already made a selection so this should be false.
  *in_out_safe_to_bypass_ui = false;
  return GetActionInternal(original_url, handlers[selected_app_index],
                           out_url_and_activity_name);
}

// Returns true if the |url| is safe to be forwarded to ARC without showing the
// disambig dialog, besides having this flag set we need to check that there is
// only one app candidate, this is enforced via GetAction(). Any navigation
// coming from ARC via ChromeShellDelegate MUST be marked as such.
//
// Mark as not "safe" (aka return false) on the contrary, most likely those
// cases will require the user to pass thru the intent picker UI.
bool GetAndResetSafeToRedirectToArcWithoutUserConfirmationFlag(
    WebContents* web_contents) {
  const char* key =
      arc::ArcWebContentsData::ArcWebContentsData::kArcTransitionFlag;
  arc::ArcWebContentsData* arc_data =
      static_cast<arc::ArcWebContentsData*>(web_contents->GetUserData(key));
  if (!arc_data) {
    return false;
  }

  web_contents->RemoveUserData(key);
  return true;
}

// Handles |url| if possible. Returns true if it is handled (or aborted because
// the initiating page navigated away).
bool HandleUrl(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    const InitiationContext& initiation_context,
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>& handlers,
    size_t selected_app_index,
    std::optional<std::string_view> preferred_package_for_origin,
    GetActionResult* out_result,
    bool safe_to_bypass_ui,
    ArcIntentHelperMojoDelegate* mojo_delegate) {
  if (HasNavigatedAway(web_contents.get(), initiation_context)) {
    LOG(WARNING) << "Aborting ARC external protocol launch because the "
                    "initiating page navigated away.";
    if (out_result) {
      *out_result = GetActionResult::ABORTED;
    }
    return true;
  }

  GurlAndActivityInfo url_and_activity_name(
      GURL(),
      ArcIntentHelperMojoDelegate::ActivityName{/*package=*/std::string(),
                                                /*activity=*/std::string()});

  const GetActionResult result =
      GetAction(url, handlers, selected_app_index, preferred_package_for_origin,
                &url_and_activity_name, &safe_to_bypass_ui);
  if (out_result) {
    *out_result = result;
  }

  switch (result) {
    case GetActionResult::OPEN_URL_IN_CHROME:
      OpenUrlInChrome(web_contents, url_and_activity_name.first);
      return true;
    case GetActionResult::HANDLE_URL_IN_ARC:
      HandleUrlInArc(web_contents, url_and_activity_name, safe_to_bypass_ui,
                     mojo_delegate);
      return true;
    case GetActionResult::ASK_USER:
      break;
    case GetActionResult::ABORTED:
      NOTREACHED();
  }

  return false;
}

// Returns a fallback http(s) in |handlers| which Chrome can handle. Returns
// an empty GURL if none found.
GURL GetUrlToNavigateOnDeactivate(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  const GURL empty_url;
  for (size_t i = 0; i < handlers.size(); ++i) {
    GurlAndActivityInfo url_and_package(
        GURL(),
        ArcIntentHelperMojoDelegate::ActivityName{/*package=*/std::string(),
                                                  /*activity=*/std::string()});
    if (GetActionInternal(empty_url, handlers[i], &url_and_package) ==
        GetActionResult::OPEN_URL_IN_CHROME) {
      CHECK(url_and_package.first.SchemeIsHTTPOrHTTPS(),
            base::NotFatalUntil::M161);
      return url_and_package.first;
    }
  }
  return empty_url;  // nothing found.
}

// Called when the dialog is just deactivated without pressing one of the
// buttons.
void OnIntentPickerDialogDeactivated(
    base::WeakPtr<WebContents> web_contents,
    bool safe_to_bypass_ui,
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  const GURL url_to_open_in_chrome = GetUrlToNavigateOnDeactivate(handlers);
  if (url_to_open_in_chrome.is_empty()) {
    CloseTabIfNeeded(web_contents, safe_to_bypass_ui);
  } else {
    OpenUrlInChrome(web_contents, url_to_open_in_chrome);
  }
}

size_t GetAppIndex(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        app_candidates,
    const std::string& selected_app_package) {
  for (size_t i = 0; i < app_candidates.size(); ++i) {
    if (app_candidates[i].package_name == selected_app_package) {
      return i;
    }
  }
  return app_candidates.size();
}

// Called when the dialog is closed. Note that once we show the UI, we should
// never show the Chrome OS' fallback dialog.
void OnIntentPickerClosed(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    InitiationContext initiation_context,
    bool safe_to_bypass_ui,
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    const std::string& selected_app_package,
    apps::PickerEntryType entry_type,
    apps::IntentPickerCloseReason reason,
    bool should_persist) {
  // ArcIntentHelperMojoDelegate is already varified non-null.
  CHECK(mojo_delegate, base::NotFatalUntil::M161);
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  auto* context = web_contents ? web_contents->GetBrowserContext() : nullptr;

  // If the user selected an app to continue the navigation, confirm that the
  // |package_name| matches a valid option and return the index.
  const size_t selected_app_index = GetAppIndex(handlers, selected_app_package);

  // Make sure ARC intent helper instance is connected.
  if (!mojo_delegate->IsArcAvailable()) {
    reason = apps::IntentPickerCloseReason::ERROR_AFTER_PICKER;
  }

  if (reason == apps::IntentPickerCloseReason::OPEN_APP ||
      reason == apps::IntentPickerCloseReason::STAY_IN_CHROME) {
    if (selected_app_index == handlers.size()) {
      // Selected app does not exist.
      reason = apps::IntentPickerCloseReason::ERROR_AFTER_PICKER;
    }
  }

  switch (reason) {
    case apps::IntentPickerCloseReason::OPEN_APP:
      // Only ARC apps are offered in the external protocol intent picker, so if
      // the user decided to open in app the type must be ARC.
      CHECK_EQ(apps::PickerEntryType::kArc, entry_type,
               base::NotFatalUntil::M161);

      // Defense-in-depth: IntentPickerBubbleView closes on main-frame
      // cross-origin navigations, but guard against accept/close races and
      // subframe |initiator_document| deactivation while the bubble was open.
      if (HasNavigatedAway(web_contents.get(), initiation_context)) {
        return;
      }

      if (should_persist && context) {
        SetPreferredPackageForOrigin(Profile::FromBrowserContext(context),
                                     initiation_context.persistence_origin,
                                     url.scheme(),
                                     handlers[selected_app_index].package_name);
      }

      // Launch the selected app. This may post a task that closes the tab.
      HandleUrl(web_contents, url, initiation_context, handlers,
                selected_app_index,
                /*preferred_package_for_origin=*/std::nullopt,
                /*out_result=*/nullptr, safe_to_bypass_ui, mojo_delegate.get());
      break;
    case apps::IntentPickerCloseReason::PREFERRED_APP_FOUND:
      // We shouldn't be here if a preferred app was found.
      NOTREACHED();
    case apps::IntentPickerCloseReason::STAY_IN_CHROME:
      NOTREACHED() << "Chrome is not a valid option for external protocol URLs";
    case apps::IntentPickerCloseReason::ERROR_BEFORE_PICKER:
      // This can happen since an error could occur right before invoking
      // Show() on the bubble's UI code.
      [[fallthrough]];
    case apps::IntentPickerCloseReason::ERROR_AFTER_PICKER:
      LOG(ERROR) << "IntentPickerBubbleView returned CloseReason::ERROR: "
                 << "selected_app_index=" << selected_app_index
                 << ", handlers.size=" << handlers.size();
      [[fallthrough]];
    case apps::IntentPickerCloseReason::DIALOG_DEACTIVATED:
      // The user didn't select any ARC activity. Do not navigate to a fallback
      // URL or close the tab if the bubble was closed due to navigating away.
      if (!HasNavigatedAway(web_contents.get(), initiation_context)) {
        OnIntentPickerDialogDeactivated(web_contents, safe_to_bypass_ui,
                                        handlers);
      }
      break;
  }

  if (context) {
    apps::IntentHandlingMetrics::RecordExternalProtocolUserInteractionMetrics(
        context, entry_type, reason, should_persist);
  }
}

void ShowArcIntentPicker(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    const std::optional<url::Origin>& initiating_origin,
    InitiationContext initiation_context,
    std::vector<apps::IntentPickerAppInfo> app_info,
    bool show_stay_in_chrome,
    bool show_remember_selection,
    bool safe_to_bypass_ui,
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    base::OnceCallback<void(bool)> handled_cb) {
  // Abort if the tab or initiating document navigated away while waiting on
  // async ARC lookups (before any bubble exists to observe the navigation).
  // Report handled=true so callers do not fall back to another dialog.
  if (HasNavigatedAway(web_contents.get(), initiation_context)) {
    std::move(handled_cb).Run(/*handled=*/true);
    return;
  }

  bool handled = ash::BrowserController::GetInstance()->ShowIntentPicker(
      web_contents, std::move(app_info), show_stay_in_chrome,
      show_remember_selection, apps::IntentPickerBubbleType::kExternalProtocol,
      initiating_origin,
      base::BindOnce(OnIntentPickerClosed, web_contents, url,
                     std::move(initiation_context), safe_to_bypass_ui,
                     std::move(handlers), std::move(mojo_delegate)));
  std::move(handled_cb).Run(handled);
}

// Called when ARC returned activity icons for the |handlers|.
void OnAppIconsReceived(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    const std::optional<url::Origin>& initiating_origin,
    InitiationContext initiation_context,
    bool safe_to_bypass_ui,
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    base::OnceCallback<void(bool)> handled_cb,
    bool show_stay_in_chrome,
    std::unique_ptr<ArcIconCacheDelegate::ActivityToIconsMap> icons) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  using AppInfo = apps::IntentPickerAppInfo;
  std::vector<AppInfo> app_info;

  for (const auto& handler : handlers) {
    const ArcIconCacheDelegate::ActivityName activity(handler.package_name,
                                                      handler.activity_name);
    const auto it = icons->find(activity);
    app_info.emplace_back(apps::PickerEntryType::kArc,
                          it != icons->end()
                              ? ui::ImageModel::FromImage(it->second.icon16)
                              : ui::ImageModel(),
                          handler.package_name, handler.name);
  }

  Profile* profile =
      web_contents
          ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
          : nullptr;
  const bool show_remember_selection =
      CanRememberForOrigin(profile, initiation_context.persistence_origin) &&
      profile->GetPrefs()->GetBoolean(
          prefs::kExternalProtocolDialogShowAlwaysOpenCheckbox);

  ShowArcIntentPicker(web_contents, url, initiating_origin,
                      std::move(initiation_context), std::move(app_info),
                      show_stay_in_chrome, show_remember_selection,
                      safe_to_bypass_ui, std::move(handlers),
                      std::move(mojo_delegate), std::move(handled_cb));
}

void ShowExternalProtocolDialogWithoutApps(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    const std::optional<url::Origin>& initiating_origin,
    InitiationContext initiation_context,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    base::OnceCallback<void(bool)> handled_cb) {
  // Try to show the intent picker and fallback to the default dialog otherwise.
  ShowArcIntentPicker(
      web_contents, url, initiating_origin, std::move(initiation_context),
      /*app_info=*/{}, /*show_stay_in_chrome=*/false,
      /*show_remember_selection=*/false, /*safe_to_bypass_ui=*/false,
      std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>(),
      std::move(mojo_delegate), std::move(handled_cb));
}

// Called when ARC returned a handler list for the |url|.
void OnUrlHandlerList(
    base::WeakPtr<WebContents> web_contents,
    const GURL& url,
    const std::optional<url::Origin>& initiating_origin,
    InitiationContext initiation_context,
    bool safe_to_bypass_ui,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    base::OnceCallback<void(bool)> handled_cb,
    std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo> handlers) {
  // ArcIntentHelperMojoDelegate is already varified non-null.
  CHECK(mojo_delegate, base::NotFatalUntil::M161);
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

  // We only reach here if Chrome doesn't think it can handle the URL. If ARC is
  // not running anymore, or Chrome is the only candidate returned, show the
  // usual Chrome OS dialog that says we cannot handle the URL.
  if (!mojo_delegate->IsArcAvailable() ||
      !ArcIconCacheDelegate::GetInstance() || handlers.empty() ||
      IsChromeOnlyAppCandidate(handlers)) {
    ShowExternalProtocolDialogWithoutApps(
        web_contents, url, initiating_origin, std::move(initiation_context),
        std::move(mojo_delegate), std::move(handled_cb));
    return;
  }

  Profile* profile =
      web_contents
          ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
          : nullptr;
  const std::optional<std::string_view> preferred_package_for_origin =
      GetPreferredPackageForOrigin(profile,
                                   initiation_context.persistence_origin,
                                   url.scheme());

  // Check if the |url| should be handled right away without showing the UI.
  GetActionResult result;
  if (HandleUrl(web_contents, url, initiation_context, handlers,
                handlers.size(), preferred_package_for_origin, &result,
                safe_to_bypass_ui, mojo_delegate.get())) {
    auto* context = web_contents ? web_contents->GetBrowserContext() : nullptr;
    if (context && result == GetActionResult::HANDLE_URL_IN_ARC) {
      apps::IntentHandlingMetrics::RecordExternalProtocolUserInteractionMetrics(
          context, apps::PickerEntryType::kArc,
          apps::IntentPickerCloseReason::PREFERRED_APP_FOUND,
          /*should_persist=*/false);
    }
    return std::move(handled_cb).Run(/*handled=*/true);
  }

  // Otherwise, retrieve icons of the activities. Since this function is for
  // handling external protocols, Chrome is rarely in the list, but if the |url|
  // is intent: with fallback or geo:, for example, it may be. In this case, we
  // remove it from the handler list and show the "Stay in Chrome" button
  // instead.
  bool show_stay_in_chrome = false;
  std::vector<ArcIntentHelperMojoDelegate::ActivityName> activities;
  auto it = handlers.begin();
  while (it != handlers.end()) {
    if (it->package_name == kArcIntentHelperPackageName) {
      it = handlers.erase(it);
      show_stay_in_chrome = true;
    } else {
      activities.emplace_back(it->package_name, it->activity_name);
      ++it;
    }
  }
  ArcIconCacheDelegate::GetInstance()->GetActivityIcons(
      activities,
      base::BindOnce(OnAppIconsReceived, web_contents, url, initiating_origin,
                     std::move(initiation_context), safe_to_bypass_ui,
                     std::move(handlers), std::move(mojo_delegate),
                     std::move(handled_cb), show_stay_in_chrome));
}

}  // namespace

void RunArcExternalProtocolDialog(
    const GURL& url,
    const std::optional<url::Origin>& initiating_origin,
    content::WeakDocumentPtr initiator_document,
    base::WeakPtr<WebContents> web_contents,
    ui::PageTransition page_transition,
    bool has_user_gesture,
    bool is_in_fenced_frame_tree,
    std::unique_ptr<ArcIntentHelperMojoDelegate> mojo_delegate,
    base::OnceCallback<void(bool)> handled_cb) {
  // This function is for external protocols that Chrome cannot handle.
  DCHECK(!url.SchemeIsHTTPOrHTTPS()) << url;

  // For external protocol navigation, always ignore the FROM_API qualifier.
  const ui::PageTransition masked_page_transition = ui::PageTransitionFromInt(
      page_transition & ~ui::PAGE_TRANSITION_FROM_API);

  if (!IsCapturableLinkNavigation(masked_page_transition,
                                  /*allow_form_submit=*/true,
                                  is_in_fenced_frame_tree, has_user_gesture)) {
    LOG(WARNING) << "RunArcExternalProtocolDialog: ignoring " << url
                 << " with PageTransition=" << masked_page_transition
                 << ", is_in_fenced_frame_tree=" << is_in_fenced_frame_tree
                 << ", has_user_gesture=" << has_user_gesture;
    return std::move(handled_cb).Run(false);
  }

  // Check ArcIntentHelperMojoDelegate is set.
  if (!mojo_delegate) {
    LOG(ERROR) << "ArcIntentHelperMojoDelegate is null. "
               << "This is required for mojo connection ."
               << "For testing, set FakeArcIntentHelperMojo.";
    return std::move(handled_cb).Run(false);
  }

  if (!web_contents || !web_contents->GetBrowserContext() ||
      web_contents->GetBrowserContext()->IsOffTheRecord()) {
    return std::move(handled_cb).Run(/*handled=*/false);
  }

  content::RenderFrameHost* initiator_rfh =
      initiator_document.AsRenderFrameHostIfValid();
  // ExternalProtocolHandler::LaunchUrl() transforms opaque initiating origins
  // (e.g., sandboxed iframes) into their precursor origin for UI display. Fail
  // closed: only permit remembering or auto-launching when `initiator_document`
  // is still valid, non-opaque, and matches `initiating_origin`.
  std::optional<url::Origin> persistence_origin;
  if (initiating_origin && initiator_rfh &&
      !initiator_rfh->GetLastCommittedOrigin().opaque() &&
      initiator_rfh->GetLastCommittedOrigin().IsSameOriginWith(
          *initiating_origin)) {
    persistence_origin = *initiating_origin;
  }

  InitiationContext initiation_context{
      .initial_main_frame_origin =
          web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      .has_initiator_document = initiator_rfh != nullptr,
      .initiator_document = std::move(initiator_document),
      .persistence_origin = std::move(persistence_origin),
  };

  // Bail out before mutating ArcWebContentsData or issuing ARC IPCs if the
  // initiating document is already inactive (e.g., BFCached).
  if (HasNavigatedAway(web_contents.get(), initiation_context)) {
    return std::move(handled_cb).Run(/*handled=*/true);
  }

  // Make sure that RequestUrlHandlerList API is supported before resetting
  // user data.
  if (!mojo_delegate->IsRequestUrlHandlerListAvailable()) {
    // RequestUrlHandlerList is either not supported or not yet ready.
    ShowExternalProtocolDialogWithoutApps(
        web_contents, url, initiating_origin, std::move(initiation_context),
        std::move(mojo_delegate), std::move(handled_cb));
    return;
  }

  const bool safe_to_bypass_ui =
      GetAndResetSafeToRedirectToArcWithoutUserConfirmationFlag(
          web_contents.get());

  // Show ARC version of the dialog, which is IntentPickerBubbleView. To show
  // the bubble view, we need to ask ARC for a handler list first.
  mojo_delegate->RequestUrlHandlerList(
      url.spec(),
      base::BindOnce(OnUrlHandlerList, web_contents, url, initiating_origin,
                     std::move(initiation_context), safe_to_bypass_ui,
                     std::move(mojo_delegate), std::move(handled_cb)));
}

GetActionResult GetActionForTesting(
    const GURL& original_url,
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>& handlers,
    size_t selected_app_index,
    GurlAndActivityInfo* out_url_and_activity_name,
    bool* safe_to_bypass_ui) {
  return GetAction(original_url, handlers, selected_app_index,
                   /*preferred_package_for_origin=*/std::nullopt,
                   out_url_and_activity_name, safe_to_bypass_ui);
}

GURL GetUrlToNavigateOnDeactivateForTesting(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  return GetUrlToNavigateOnDeactivate(handlers);
}

bool GetAndResetSafeToRedirectToArcWithoutUserConfirmationFlagForTesting(
    WebContents* web_contents) {
  return GetAndResetSafeToRedirectToArcWithoutUserConfirmationFlag(
      web_contents);
}

bool IsChromeAnAppCandidateForTesting(
    const std::vector<ArcIntentHelperMojoDelegate::IntentHandlerInfo>&
        handlers) {
  return IsChromeAnAppCandidate(handlers);
}

void CloseTabIfNeededForTesting(
    base::WeakPtr<content::WebContents> web_contents,
    bool safe_to_bypass_ui) {
  CloseTabIfNeeded(std::move(web_contents), safe_to_bypass_ui);
}

}  // namespace arc
