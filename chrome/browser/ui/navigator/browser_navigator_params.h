// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_PARAMS_H_
#define CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_PARAMS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "components/captive_portal/core/captive_portal_types.h"
#include "components/webapps/browser/navigation_data.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/initiator_navigation_state.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/site_instance.h"
#include "content/public/common/referrer.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/navigation/was_activated_option.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/tab_groups/tab_group_id.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/callback.h"
#endif

class BrowserWindowInterface;
class ChromeNavigationUIData;
class Profile;

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
struct OpenURLParams;
}  // namespace content

// Parameters that tell Navigate() what to do.
//
// Some basic examples:
//
// Simple Navigate to URL in current tab:
// NavigateParams params(browser, GURL("http://www.google.com/"),
//                               ui::PAGE_TRANSITION_LINK);
// Navigate(&params);
//
// Open bookmark in new background tab:
// NavigateParams params(browser, url,
//                               ui::PAGE_TRANSITION_AUTO_BOOKMARK);
// params.disposition = NEW_BACKGROUND_TAB;
// Navigate(&params);
//
// Opens a popup WebContents:
// NavigateParams params(browser, popup_contents);
// params.source_contents = source_contents;
// Navigate(&params);
//
// See browser_navigator_browsertest.cc for more examples.

// TODO(thestig): Split or ifdef out more fields that are not used on Android.
struct NavigateParams {
#if BUILDFLAG(IS_ANDROID)
  explicit NavigateParams(
      std::unique_ptr<content::WebContents> contents_to_insert);
#endif

  NavigateParams(BrowserWindowInterface* a_browser,
                 const GURL& a_url,
                 ui::PageTransition a_transition);
  NavigateParams(BrowserWindowInterface* a_browser,
                 std::unique_ptr<content::WebContents> contents_to_insert);

  NavigateParams(Profile* profile,
                 const GURL& a_url,
                 ui::PageTransition a_transition);

  NavigateParams(const NavigateParams&) = delete;
  NavigateParams& operator=(const NavigateParams&) = delete;

  NavigateParams(NavigateParams&& params);

  ~NavigateParams();

  // Copies fields from |params| struct to |nav_params| struct.
  void FillNavigateParamsFromOpenURLParams(
      const content::OpenURLParams& params);

  // Returns true if this navigation targets `target_contents`'s primary main
  // frame, mirroring
  // `NavigationControllerImpl::GetTargetFrameTreeNodeForNavigation()`:
  // - If `frame_tree_node_id` is non-null, returns whether it matches the
  //   primary main frame's `FrameTreeNodeId` (`frame_name` is ignored).
  // - If `frame_tree_node_id` is null and `frame_name` is non-empty, searches
  //   the primary `FrameTree` (excluding inner frame trees) for a frame with
  //   that name; returns false if a subframe matches, and true if the primary
  //   main frame matches or no frame matches (which falls back to the primary
  //   main frame).
  // - If both are unset, returns true.
  bool TargetsPrimaryMainFrameOf(content::WebContents& target_contents) const;

  // The URL/referrer to be loaded. Ignored if |contents_to_insert| is non-NULL.
  GURL url;
  content::Referrer referrer;

  // The frame token of the initiator of the navigation. This is best effort: it
  // is only defined for some renderer-initiated navigations (e.g., not drag and
  // drop), and the frame with the corresponding frame token may have been
  // deleted before the navigation begins. It is defined if and only if
  // |initiator_process_id| below is.
  std::optional<blink::LocalFrameToken> initiator_frame_token;

  // ID of the renderer process of the frame host that initiated the navigation.
  // This is defined if and only if |initiator_frame_token| above is, and it is
  // only valid in conjunction with it.
  int initiator_process_id = content::ChildProcessHost::kInvalidUniqueID;

  // The origin of the initiator of the navigation.
  std::optional<url::Origin> initiator_origin;

  // The base url of the initiator of the navigation. This is only set if the
  // url is about:blank or about:srcdoc.
  std::optional<GURL> initiator_base_url;

  // A record of the state of the navigation initiator when the navigation
  // started. This should be non-null for all web contents initiated
  // navigations.
  scoped_refptr<content::InitiatorNavigationState> initiator_navigation_state;

  // The frame name to be used for the main frame.
  std::string frame_name;

  // The browser-global ID of the frame to navigate. The default invalid value
  // denotes the primary main frame; the primary main frame may also be
  // designated by its explicit ID (e.g. by
  // `OpenURLParams::FromNavigationHandle()`).
  content::FrameTreeNodeId frame_tree_node_id;

  // Any redirect URLs that occurred for this navigation before |url|.
  // Usually empty.
  std::vector<GURL> redirect_chain;

  // The post data when the navigation uses POST.
  scoped_refptr<network::ResourceRequestBody> post_data;

  // Extra headers to add to the request for this page.  Headers are
  // represented as "<name>: <value>" and separated by \r\n.  The entire string
  // is terminated by \r\n.  May be empty if no extra headers are needed.
  std::string extra_headers;

  // If true, any extra headers provided will be removed on a cross-origin
  // redirect.
  bool remove_extra_headers_on_cross_origin_redirect = false;

  // Input parameter.
  // WebContents to be inserted into the target Browser's tabstrip. If NULL,
  // |url| or the homepage will be used instead. When non-NULL, Navigate()
  // assumes it has already been navigated to its intended destination and will
  // not load any URL in it (i.e. |url| is ignored). Default is NULL.
  std::unique_ptr<content::WebContents> contents_to_insert;

  // Input parameter.
  // Only used by Singleton tabs. Causes a tab-switch in addition to navigation.
  raw_ptr<content::WebContents, AcrossTasksDanglingUntriaged>
      switch_to_singleton_tab = nullptr;

  // Output parameter.
  // The WebContents in which the navigation occurred or that was inserted.
  // Guaranteed non-NULL except for note below:
  //
  // Note: If this field is set to NULL by the caller and Navigate() creates a
  // new WebContents, this field will remain NULL and the WebContents deleted if
  // the WebContents it created is not added to a TabStripModel before
  // Navigate() returns.
  raw_ptr<content::WebContents, DanglingUntriaged>
      navigated_or_inserted_contents = nullptr;

  // [in]  The WebContents that initiated the Navigate() request if such
  //       context is necessary. Default is NULL, i.e. no context.
  // [out] If NULL, this value will be set to the selected WebContents in
  //       the originating browser prior to the operation performed by
  //       Navigate(). However, if the originating page is from a different
  //       profile (e.g. an OFF_THE_RECORD page originating from a non-OTR
  //       window), then |source_contents| is reset to NULL.
  raw_ptr<content::WebContents, AcrossTasksDanglingUntriaged> source_contents =
      nullptr;

  // The disposition requested by the navigation source. Default is
  // CURRENT_TAB. What follows is a set of coercions that happen to this value
  // when other factors are at play:
  //
  // [in]:                Condition:                        [out]:
  // NEW_BACKGROUND_TAB   target browser tabstrip is empty  NEW_FOREGROUND_TAB
  // CURRENT_TAB          "     "     "                     NEW_FOREGROUND_TAB
  // NEW_BACKGROUND_TAB   target browser is an app browser  NEW_FOREGROUND_TAB
  // OFF_THE_RECORD       target browser profile is incog.  NEW_FOREGROUND_TAB
  //
  // If disposition is NEW_BACKGROUND_TAB, AddTabTypes::ADD_ACTIVE is
  // removed from |tabstrip_add_types| automatically.
  // If disposition is one of NEW_WINDOW, NEW_POPUP, NEW_FOREGROUND_TAB or
  // SINGLETON_TAB, then AddTabTypes::ADD_ACTIVE is automatically added to
  // |tabstrip_add_types|.
  //
  // On Android there are additional coercions that may occur if the target
  // browser cannot open new tabs (e.g. app browsers, popups) or if
  // params.browser is not provided. If no suitable fallback browser is found,
  // the disposition is coerced to NEW_WINDOW:
  //
  // [in]:                Condition:                        [out]:
  // NEW_BACKGROUND_TAB   no fallback browser               NEW_WINDOW
  // NEW_FOREGROUND_TAB   no fallback browser               NEW_WINDOW
  // SWITCH_TO_TAB        no fallback & no params.browser   NEW_WINDOW
  //                        & no matching tab
  // CURRENT_TAB          no params.browser                 DCHECK FAILURE
  //                        & no params.source_contents
  ui::mojom::WindowOpenDisposition disposition =
      ui::mojom::WindowOpenDisposition::kCurrentTab;

  // Allows setting the opener for the case when new WebContents are created
  // (i.e. when |disposition| asks for a new tab or window).
  raw_ptr<content::RenderFrameHost> opener = nullptr;

  // Sets browser->is_trusted_source.
  bool trusted_source = false;

  // The transition type of the navigation.
  ui::PageTransition transition = ui::PAGE_TRANSITION_LINK;

  // Whether this navigation was initiated by the renderer process.
  bool is_renderer_initiated = false;

  // The index the caller would like the tab to be positioned at in the
  // TabStrip. The actual index will be determined by the TabHandler in
  // accordance with |add_types|. The default allows the TabHandler to decide.
  int tabstrip_index = -1;

  // A bitmask of values defined in TabStripModel::AddTabTypes. Helps
  // determine where to insert a new tab and whether or not it should be
  // selected, among other properties.
  int tabstrip_add_types = AddTabTypes::ADD_ACTIVE;

  // If non-empty, the new tab is an app tab.
  std::string app_id;

  // Specifies the desired window features if `disposition` is NEW_POPUP.
  blink::mojom::WindowFeatures window_features;

  // Determines if and how the target window should be made visible at the end
  // of the call to Navigate().
  enum class WindowAction {
    // Do not show or activate the browser window after navigating.
    kNoAction,
    // Show and activate the browser window after navigating.
    kShowWindow,
    // Show the browser window after navigating but do not activate.
    // Note: This may cause a space / virtual desktop switch if the window is
    // being shown on a display which is currently showing a fullscreen app.
    // (crbug.com/40221919).
    kShowWindowInactive
  };
  // WARNING: Default depends on the constructor used.
  // If disposition is NEW_WINDOW or NEW_POPUP, and |window_action| is set to
  // kNoAction, |window_action| will be set to kShowWindow.
  WindowAction window_action = WindowAction::kNoAction;

  // Captive portal type for this browser window.
  captive_portal::CaptivePortalWindowType captive_portal_window_type =
      captive_portal::CaptivePortalWindowType::kNone;

  // If false then the navigation was not initiated by a user gesture. This
  // variable will be set to true for popups to get windows focus even if
  // the navigation was not triggered by user gesture.
  bool user_gesture = true;

  // Whether the navigation was initiated by a user gesture. Unlike
  // `user_gesture`, this value will not change during the course of the
  // navigation.
  // TODO(https://crbug.com/394614633): remove this once the user gesture hack
  // is fixed.
  bool original_user_gesture = true;

  // Returns whether this navigation should be treated as initiated by a user
  // gesture when creating browser windows, accounting for both `user_gesture`
  // and `original_user_gesture` (which stays false when `user_gesture` is
  // forced true after clearing the popup blocker).
  bool IsFromUserGesture() const {
    return user_gesture && original_user_gesture;
  }

  // What to do with the path component of the URL for singleton navigations.
  enum PathBehavior {
    // Two URLs with differing paths are different.
    RESPECT,
    // Ignore path when finding existing tab, navigate to new URL.
    IGNORE_AND_NAVIGATE,
  };
  PathBehavior path_behavior = RESPECT;

  // [in]  Specifies a BrowserWindowInterface object where the navigation
  //       could occur or the tab could be added. Navigate() is not obliged to
  //       use this BrowserWindowInterface if it is not compatible with the
  //       operation being performed. This can be NULL, in which case
  //       |initiating_profile| must be provided.
  // [out] Specifies the BrowserWindowInterface object where the navigation
  //       occurred or the tab was added. Guaranteed non-NULL unless the
  //       disposition did not require a navigation, in which case this is set
  //       to NULL (SAVE_TO_DISK, IGNORE_ACTION).
  // Note: If |show_window| is set to false and a new BrowserWindowInterface is
  //       created by Navigate(), the caller is responsible for showing it so
  //       that its window can assume responsibility for the Browser's lifetime
  //       (Browser objects are deleted when the user closes a visible browser
  //       window).
  raw_ptr<BrowserWindowInterface, AcrossTasksDanglingUntriaged> browser;

#if !BUILDFLAG(IS_ANDROID)
  // The group the caller would like the tab to be added to.
  std::optional<tab_groups::TabGroupId> group;

  // True if the navigation was initiated in response to a sync message. This is
  // used in tab group sync to identify the sync initiated navigations and
  // blocking them from sending back to sync which would otherwise cause
  // ping-pong issue. They will still be allowed to load locally like a normal
  // navigation.
  bool navigation_initiated_from_sync = false;
#endif

#if BUILDFLAG(IS_ANDROID)
  // Called with the navigation's handle as soon as the navigation starts, while
  // callers can still change it (e.g. its NavigationUIData). Unlike the
  // asynchronous Navigate() callback, this doesn't wait for a new window to be
  // ready, by which time the navigation may have finished. Not called if no
  // navigation starts.
  base::OnceCallback<void(content::NavigationHandle&)>
      navigation_handle_callback;
#endif

  // If true, opening a new window for this navigation can trigger session
  // restore (if no browser windows were open and session restore is enabled).
  // If false, the new window will not trigger session restore.
  bool should_trigger_session_restore = true;

  // The profile that is initiating the navigation. If there is a non-NULL
  // browser passed in via |browser|, it's profile will be used instead.
  raw_ptr<Profile> initiating_profile = nullptr;

  // Indicates whether this navigation  should replace the current
  // navigation entry.
  bool should_replace_current_entry = false;

  // Indicates whether |contents_to_insert| is being created by another window,
  // and thus can be closed via window.close(). This may be true even when
  // "noopener" was used.
  bool opened_by_another_window = false;

  // Whether or not the related navigation was started in the context menu.
  bool started_from_context_menu = false;

  // SiteInstance of the frame that initiated the navigation or null if we
  // don't know it. This should be assigned from the OpenURLParams of the
  // WebContentsDelegate::OpenURLFromTab implementation and is used to determine
  // the SiteInstance that will be used for the resulting frame in the case of
  // an about:blank or a data url navigation.
  scoped_refptr<content::SiteInstance> source_site_instance;

  // Optional URLLoaderFactory to facilitate blob URL loading.
  scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory;

  // Indicates that this is a service worker openWindow() call targeting a new
  // window.
  bool is_service_worker_open_window = false;

  // The time when the input which led to the navigation occurred. Currently
  // only set when a link is clicked or the navigation takes place from the
  // desktop omnibox.
  base::TimeTicks input_start;

  // Indicates that the new page should have a propagated user activation.
  // This should be used when we want to pass an activation that occurred
  // outside of the page and pass it to the page as if it happened on a prior
  // page. For example, if the assistant opens a page we should treat the
  // user's interaction with the assistant as a previous user activation.
  blink::mojom::WasActivatedOption was_activated =
      blink::mojom::WasActivatedOption::kUnknown;

  // If this navigation was initiated from a link that specified the
  // hrefTranslate attribute, this contains the attribute's value (a BCP47
  // language code). Empty otherwise.
  std::string href_translate;

  // Indicates the reload type of this navigation.
  content::ReloadType reload_type = content::ReloadType::NONE;

  // True if the navigation was initiated by typing in the omnibox but the typed
  // text didn't have a scheme such as http or https (e.g. google.com), and
  // https was used as the default scheme for the navigation. This is used by
  // TypedNavigationUpgradeThrottle to determine if the navigation should be
  // observed and fall back to using http scheme if necessary.
  //
  // TODO(https://crbug.com/517725655): Consider replacing this standalone
  // field with `ChromeNavigationUIData::is_using_https_as_default_scheme()`.
  bool is_using_https_as_default_scheme = false;

  // True if the navigation was initiated by typing in the omnibox and the typed
  // text had an explicit http scheme.
  bool url_typed_with_http_scheme = false;

  // A text fragment selector (that uses the syntax defined in
  // https://wicg.github.io/scroll-to-text-fragment/#syntax) to scroll the
  // matched text into the viewport without applying the standard highlight
  // styling. This is used for cross-device scroll restoration and is expected
  // to be set only for trusted navigations .
  // The string should contain only the selector value (the part after
  // "text=" in a URL directive), not the "text=" prefix itself.
  std::optional<std::string> internal_scroll_to_text_fragment;

  // Indicates whether this navigation was started by an ad.
  bool started_by_ad = false;

  // An optional struct containing data webapps needs for navigation. Usually
  // nullopt.
  std::optional<webapps::NavigationData> web_app_navigation_data;

  // Optional upfront `ChromeNavigationUIData` to forward to the main-frame
  // navigation. Must be unbound (before `PopulateFromNavigationHandle()` is
  // called). Only used for main-frame navigations, and serves as the single
  // place to supply upfront `ChromeNavigationUIData` inputs to a `Navigate()`
  // call.
  std::unique_ptr<ChromeNavigationUIData> navigation_ui_data;

 private:
  NavigateParams();
};

#endif  // CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_PARAMS_H_
