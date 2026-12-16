// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TAB_SHARING_TAB_SHARING_UI_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_TAB_SHARING_TAB_SHARING_UI_VIEWS_H_

#include <map>
#include <set>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/media/webrtc/same_origin_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tab_sharing/tab_sharing_infobar_delegate.h"
#include "chrome/browser/ui/tab_sharing/tab_sharing_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/screen_sharing_util.h"
#include "chrome/browser/ui/views/tab_sharing/tab_capture_contents_border_helper.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/infobars/core/infobar_manager.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/models/image_model.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/policy/dlp/dlp_content_manager_observer.h"
#endif

namespace content {
class WebContents;
}
namespace infobars {
class InfoBar;
}
namespace tabs {
class TabInterface;
}

class Profile;

class TabSharingUIViews : public TabSharingUI,
                          public BrowserCollectionObserver,
                          public TabStripModelObserver,
                          public infobars::InfoBarManager::Observer,
#if BUILDFLAG(IS_CHROMEOS)
                          public policy::DlpContentManagerObserver,
#endif
                          public content::WebContentsObserver {
 public:
  // See TabSharingUI::Create() for |request_origin|.
  TabSharingUIViews(content::GlobalRenderFrameHostId capturer,
                    const content::DesktopMediaID& media_id,
                    const std::u16string& capturer_name,
                    bool app_preferred_current_tab,
                    TabSharingInfoBarDelegate::TabShareType capture_type,
                    bool captured_surface_control_active,
                    const std::optional<url::Origin>& request_origin);
  ~TabSharingUIViews() override;

  // MediaStreamUI:
  // Called when tab sharing has started. Creates infobars on all tabs.
  gfx::NativeViewId OnStarted(
      base::OnceClosure stop_callback,
      content::MediaStreamUI::SourceCallback source_callback,
      const std::vector<content::DesktopMediaID>& media_ids) override;
  void OnRegionCaptureRectChanged(
      const std::optional<gfx::Rect>& region_capture_rect) override;

  // TabSharingUI:
  // Runs |source_callback_| to start sharing the tab containing |infobar|.
  // Removes infobars on all tabs; OnStarted() will recreate the infobars with
  // updated title and buttons.
  void StartSharing(infobars::InfoBar* infobar) override;

  // Runs `stop_callback_` to stop sharing `web_contents()`. Removes infobars on
  // all tabs.
  void StopSharing(std::string_view reason) override;

  // TabSharingUI:
  // Returns the object that coordinates UMA logging from multiple infobars,
  // so that if the user interacts with one infobar, this would suppress
  // recording "no-interaction" by the others.
  ScreensharingControlsHistogramLogger& GetUmaLogger() override;
  bool IsSharedTabBlocked() const override;
  base::WeakPtr<TabSharingUI> GetWeakPtr() override;

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

  // InfoBarManager::Observer:
  void OnInfoBarRemoved(infobars::InfoBar* infobar, bool animate) override;
  void OnInfoBarReplaced(infobars::InfoBar* old_infobar,
                         infobars::InfoBar* new_infobar) override;

  // WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void WebContentsDestroyed() override;

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  // DlpContentManagerObserver:
  void OnConfidentialityChanged(
      policy::DlpRulesManager::Level old_restriction_level,
      policy::DlpRulesManager::Level new_restriction_level,
      content::WebContents* web_contents) override;
#endif

 private:
  using InfoBars = std::map<content::WebContents*, raw_ptr<infobars::InfoBar>>;
  friend class TabSharingUIViewsBrowserTestBase;

  // Used to identify |TabSharingUIViews| instances to
  // |TabCaptureContentsBorderHelper|, without passing pointers,
  // which is less robust lifetime-wise.
  using CaptureSessionId = TabCaptureContentsBorderHelper::CaptureSessionId;

  // Observes the first invocation of a Captured Surface Control API by the
  // capturing tab and executes a once-callback.
  class CapturedSurfaceControlObserver : public content::WebContentsObserver {
   public:
    CapturedSurfaceControlObserver(content::WebContents* web_contents,
                                   base::OnceClosure callback);
    ~CapturedSurfaceControlObserver() override;

    // content::WebContentsObserver:
    void OnCapturedSurfaceControl() override;

   private:
    base::OnceClosure callback_;
  };

  enum class TabCaptureUpdate {
    kCaptureAdded,
    kCaptureRemoved,
    kCapturedVisibilityUpdated
  };

#if BUILDFLAG(IS_CHROMEOS)
  // Allows to test the DLP functionality of TabSharingUIViews even if the user
  // is not managed and without the need to initialize DlpRulesManager in tests.
  static void ApplyDlpForAllUsersForTesting();
#endif

  void StartObservingTab(tabs::TabInterface* tab);
  void StopObservingTab(tabs::TabInterface* tab);
  void MaybeCreateInfobarForTab(tabs::TabInterface* tab);
  void CreateInfobarsForAllTabs();
  void CreateInfobarForWebContents(content::WebContents* contents);
  infobars::InfoBar* CreateMigratedInfobarForWebContents(
      content::WebContents* contents,
      infobars::InfoBar* old_infobar,
      TabSharingInfoBarDelegate::TabRole role,
      TabSharingInfoBarDelegate::ButtonState
          share_this_tab_instead_button_state);
  void RefreshAllTabSharingInfoBars(bool recreate_shared_tab);
  void RemoveInfobar(infobars::InfoBar* infobar);
  void RemoveInfobarsForAllTabs();
  void UntrackInfoBar(infobars::InfoBar* infobar, std::string_view reason);

  void CreateTabCaptureIndicator();

  void StopCaptureDueToPolicy(content::WebContents* contents);

  void UpdateTabCaptureData(content::WebContents* contents,
                            TabCaptureUpdate update);

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  void RegisterScreenshotProtectionObserver(content::WebContents* contents);
  void OnScreenshotAllowedUpdated(content::WebContents* contents, bool allowed);
#endif

  // Whether the share-this-tab-instead button may be shown for |web_contents|.
  bool IsShareInsteadButtonPossible(content::WebContents* web_contents) const;

  // Tabs eligible for capture include:
  // * Tabs from the same profile.
  // * Tabs from an incognito profile may capture the original profile's tabs,
  //   and vice versa.
  // * Guest tabs may only capture other guest tabs. (Note that a guest tab's
  //   "original" session might be an arbitrary non-guest session.)
  bool IsCapturableByCapturer(const Profile* profile) const;

  // Invoked when the app in the capturing tab, which is observed by
  // `csc_observer_`, invokes a Captured Surface Control API for the first time
  // within the lifetime of `this` object.
  //
  // Note that `OnCapturedSurfaceControl()` is *NOT* overridden by
  // `TabSharingUIViews`, as `this` observes the captured tab,
  // whereas `csc_observer_` observes the capturing tab.
  void OnCapturedSurfaceControlByCapturer();

  // As for the purpose of this identification:
  // Assume a tab is captured twice, and both sessions use Region Capture.
  // The blue border falls back on its viewport-encompassing form. But when
  // one of these captures terminates, the blue border should track the
  // remaining session's crop-target.
  static CaptureSessionId next_capture_session_id_;
  const CaptureSessionId capture_session_id_;

  // The capturer's profile.
  base::WeakPtr<Profile> profile_;

  InfoBars infobars_;
  std::map<tabs::TabInterface*, base::CallbackListSubscription>
      tab_ui_change_subscriptions_;
  std::map<content::WebContents*, std::unique_ptr<SameOriginObserver>>
      same_origin_observers_;
  const content::GlobalRenderFrameHostId capturer_;
  // The origin on whose behalf the tab is captured, which capture policy
  // applies to. This is the origin of the frame that requested the capture,
  // which is not necessarily the origin of |capturer_|.
  const url::Origin capturer_origin_;
  const bool can_focus_capturer_;
  const bool capturer_restricted_to_same_origin_ = false;
  content::DesktopMediaID shared_tab_media_id_;

  // Represents the web app name or the sink name receiving the captured stream.
  const std::u16string capturer_name_;

  const url_formatter::SchemeDisplay shared_tab_scheme_display_;
  std::u16string shared_tab_name_;
  std::unique_ptr<content::MediaStreamUI> tab_capture_indicator_ui_;

  content::MediaStreamUI::SourceCallback source_callback_;
  base::OnceClosure stop_callback_;
  base::RepeatingCallback<void(const std::string&)> log_message_callback_;

  const bool app_preferred_current_tab_;

  // Indicates whether this instance is used for casting or capturing.
  const TabSharingInfoBarDelegate::TabShareType capture_type_;

  bool captured_surface_control_active_ = false;
  std::unique_ptr<CapturedSurfaceControlObserver> csc_observer_;

  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observer_{this};

  ScreensharingControlsHistogramLogger uma_logger_;

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  std::map<content::WebContents*, base::CallbackListSubscription>
      screenshot_allowed_subscriptions_;
#endif

  base::WeakPtrFactory<TabSharingUIViews> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TAB_SHARING_TAB_SHARING_UI_VIEWS_H_
