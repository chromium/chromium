// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/app_mode/kiosk_browser_window_handler.h"

#include <memory>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/ash/app_mode/kiosk_policies.h"
#include "chrome/browser/ash/app_mode/kiosk_settings_navigation_throttle.h"
#include "chrome/browser/ash/app_mode/kiosk_troubleshooting_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/browser_delegate/browser_type.h"
#include "components/account_id/account_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

namespace chromeos {

namespace {

constexpr base::TimeDelta kCloseBrowserTimeout = base::Seconds(2);

#define WINDOW_ALLOWED true

void MakeWindowResizable(aura::Window* window) {
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(window);
  if (widget) {
    widget->widget_delegate()->SetCanResize(true);
  }
}

std::string GetUrlOfActiveTab(ash::BrowserDelegate* browser) {
  content::WebContents* active_tab = browser->GetActiveWebContents();
  return active_tab ? active_tab->GetVisibleURL().spec() : std::string();
}

void CloseBrowser(ash::BrowserDelegate* browser) {
  // We prefer to close all tabs individually, because `Close()` can silently
  // fail if the window is currently being dragged. However, closing tabs is a
  // no-op if no tabs are present, so we fall back to `Close()` for that case.
  if (size_t count = browser->GetWebContentsCount(); count > 0) {
    for (size_t i = count; i-- > 0;) {
      browser->CloseWebContentsAt(i, ash::BrowserDelegate::UserGesture::kNo);
    }
  } else {
    browser->Close();
  }
}

size_t GetBrowserCount() {
  size_t browser_count = 0;
  ash::BrowserController::GetInstance()->ForEachBrowser(
      ash::BrowserController::kAscendingCreationTime,
      [&](ash::BrowserDelegate& browser) {
        browser_count++;
        return ash::BrowserController::kContinueIteration;
      });
  return browser_count;
}

}  // namespace

const char kKioskNewBrowserWindowHistogram[] = "Kiosk.NewBrowserWindow";

class NavigationWaiter : public content::WebContentsObserver,
                         public views::WidgetObserver {
 public:
  NavigationWaiter(ash::BrowserDelegate* browser,
                   base::OnceCallback<void(const std::string&)> callback)
      : callback_(std::move(callback)) {
    content::WebContents* web_contents = browser->GetActiveWebContents();
    CHECK(web_contents);
    CHECK(web_contents->GetVisibleURL().is_empty());
    LOG(WARNING)
        << "New browser with empty url detected, Waiting for navigation.";
    Observe(web_contents);
    // Observe the browser's widget visibility changes if someone wants to
    // show it in between.
    if (views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
            browser->GetNativeWindow())) {
      widget_observation_.Observe(widget);
    }
  }

  NavigationWaiter(const NavigationWaiter&) = delete;
  NavigationWaiter& operator=(const NavigationWaiter&) = delete;

 private:
  // content::WebContentsObserver:
  void DidStartNavigation(content::NavigationHandle* navigation) override {
    RunCallback(navigation->GetURL().spec());
  }

  void RunCallback(std::string url) {
    // Stop observing, so that the callback is scheduled only once.
    Observe(nullptr);
    widget_observation_.Reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&NavigationWaiter::Finish,
                       weak_ptr_factory_.GetWeakPtr(), std::move(url)));
  }

  void Finish(const std::string& url) {
    std::move(callback_).Run(url);  // Deletes `this`.
  }

  // views::WidgetObserver:
  void OnWidgetVisibilityChanged(views::Widget* widget,
                                 bool visibility) override {
    // If the browser's widget visibility is changing before the
    // navigation is started, no need to wait for navigation,
    // proceed to the triaging of browser window immediately.
    // This prevents other non-navigation events, such as
    // subsequent tabs, from showing the window before a URL-based
    // decision can be made.
    RunCallback(std::string());
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    widget_observation_.Reset();
  }

  base::ScopedObservation<views::Widget, WidgetObserver> widget_observation_{
      this};
  base::OnceCallback<void(const std::string&)> callback_;
  base::WeakPtrFactory<NavigationWaiter> weak_ptr_factory_{this};
};

KioskBrowserWindowHandler::KioskBrowserWindowHandler(
    Profile* profile,
    const std::optional<webapps::AppId>& web_app_id,
    base::RepeatingCallback<void(bool is_closing)>
        on_browser_window_added_callback,
    base::OnceClosure shutdown_kiosk_browser_session_callback)
    : web_app_id_(web_app_id),
      on_browser_window_added_callback_(on_browser_window_added_callback),
      shutdown_kiosk_browser_session_callback_(
          std::move(shutdown_kiosk_browser_session_callback)),
      kiosk_policies_(profile->GetPrefs()) {
  kiosk_troubleshooting_controller_ =
      std::make_unique<KioskTroubleshootingController>(
          profile->GetPrefs(),
          base::BindOnce(&KioskBrowserWindowHandler::Shutdown,
                         weak_ptr_factory_.GetWeakPtr()));

  CloseAllUnexpectedBrowserWindows();

  browser_controller_observation_.Observe(
      ash::BrowserController::GetInstance());
}

KioskBrowserWindowHandler::~KioskBrowserWindowHandler() = default;

void KioskBrowserWindowHandler::TriageNewSettingsBrowserWindow(
    ash::BrowserDelegate* browser,
    const std::string& url) {
  url_waiters_.erase(browser);
  // It is safe to assume that no other tabs are present in `browser`, because
  // creating a second tab causes the browser window to be shown, which would
  // have caused the window to be closed before getting here.
  std::string url_string = url.empty() ? GetUrlOfActiveTab(browser) : url;

  if (KioskSettingsNavigationThrottle::IsSettingsPage(url_string)) {
    base::UmaHistogramEnumeration(kKioskNewBrowserWindowHistogram,
                                  KioskBrowserWindowType::kSettingsPage);
    HandleNewSettingsWindow(browser, url_string);
    on_browser_window_added_callback_.Run(/*is_closing=*/false);
    return;
  }

  base::UmaHistogramEnumeration(kKioskNewBrowserWindowHistogram,
                                KioskBrowserWindowType::kClosedRegularBrowser);
  LOG(WARNING) << "Force close browser opened in kiosk session"
               << ", url=" << url_string;
  CloseBrowserAndSetTimer(browser);
  on_browser_window_added_callback_.Run(/*is_closing=*/true);
}

bool KioskBrowserWindowHandler::PreTriageNewBrowserWindowWithoutUrl(
    ash::BrowserDelegate* browser) {
  if (IsNewBrowserWindowAllowed(browser)) {
    base::UmaHistogramEnumeration(
        kKioskNewBrowserWindowHistogram,
        KioskBrowserWindowType::kOpenedRegularBrowser);
    LOG(WARNING)
        << "Open additional fullscreen browser window in kiosk session";
    browser->SetFullscreen(true);
    on_browser_window_added_callback_.Run(/*is_closing=*/false);
    return WINDOW_ALLOWED;
  }

  if (IsDevToolsAllowedBrowser(browser)) {
    MakeWindowResizable(browser->GetNativeWindow());
    base::UmaHistogramEnumeration(
        kKioskNewBrowserWindowHistogram,
        KioskBrowserWindowType::kOpenedDevToolsBrowser);
    on_browser_window_added_callback_.Run(/*is_closing=*/false);
    return WINDOW_ALLOWED;
  }

  if (IsNormalTroubleshootingBrowserAllowed(browser)) {
    MakeWindowResizable(browser->GetNativeWindow());
    base::UmaHistogramEnumeration(
        kKioskNewBrowserWindowHistogram,
        KioskBrowserWindowType::kOpenedTroubleshootingNormalBrowser);
    on_browser_window_added_callback_.Run(/*is_closing=*/false);
    return WINDOW_ALLOWED;
  }

  return !WINDOW_ALLOWED;
}

void KioskBrowserWindowHandler::HandleNewSettingsWindow(
    ash::BrowserDelegate* browser,
    const std::string& url_string) {
  if (settings_browser_) {
    // If another settings browser exist, navigate to `url_string` in the
    // existing browser.
    CloseBrowserAndSetTimer(browser);
    // Navigate in the existing browser.
    settings_browser_->LoadUrl(GURL(url_string),
                               ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                               {.show_window = true});
    return;
  }

  bool app_browser = browser->GetType() == ash::BrowserType::kApp ||
                     browser->GetType() == ash::BrowserType::kAppPopup ||
                     browser->GetType() == ash::BrowserType::kPopup;
  if (!app_browser) {
    // If this browser is not an app browser, create a new app browser if none
    // yet exists.
    // Capture the account before `browser` starts closing.
    const AccountId account_id = browser->GetAccountId();
    CloseBrowserAndSetTimer(browser);
    // Create a new app browser.
    ash::BrowserController::GetInstance()->OpenUrl(
        account_id, GURL(url_string),
        {.disposition = ui::mojom::WindowOpenDisposition::kNewPopup,
         .transition = ui::PAGE_TRANSITION_AUTO_TOPLEVEL});

    // We do not save the newly created browser to the `settings_browser_` here
    // because this new browser will be handled by this function after creation,
    // and it will be saved there.
    return;
  }

  settings_browser_ = browser;
  // We have to first call Restore() because the window was created as a
  // fullscreen window, having no prior bounds.
  // TODO(crbug.com/40103687): Figure out how to do it more cleanly.
  browser->GetWindow().Restore();
  browser->GetWindow().Maximize();
  browser->Show();
}

void KioskBrowserWindowHandler::CloseAllUnexpectedBrowserWindows() {
  CloseBrowserWindowsIf([this](const ash::BrowserDelegate& browser) {
    // Do not close the main web app window (if any).
    return !web_app_id_.has_value() || browser.GetAppId() != web_app_id_;
  });
}

void KioskBrowserWindowHandler::OnBrowserCreated(
    ash::BrowserDelegate* browser) {
  // At this point no WebContents has been added to the browser, so we need to
  // post once to ensure we have a WebContents.
  auto [it, inserted] = pending_added_browsers_.try_emplace(
      browser, base::BindOnce(
                   &KioskBrowserWindowHandler::OnCompleteBrowserAdded,
                   weak_ptr_factory_.GetWeakPtr(), base::Unretained(browser)));
  CHECK(inserted);
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, it->second.callback());
}

void KioskBrowserWindowHandler::OnCompleteBrowserAdded(
    ash::BrowserDelegate* browser) {
  pending_added_browsers_.erase(browser);

  // URL may not be properly loaded yet. Pre-triage without it.
  // If the window is allowed to be shown, do not wait for navigation.
  if (PreTriageNewBrowserWindowWithoutUrl(browser)) {
    return;
  }

  // Hide the window until it is triaged.
  browser->GetWindow().Hide();

  content::WebContents* web_contents = browser->GetActiveWebContents();
  if (!web_contents) {
    // If no WebContents is present, we'll continue to triaging without a url.
    // This is more restrictive and will likely result in the browser window
    // being closed.
    // One known case of this is a picture-in-picture browser.
    LOG(WARNING) << "New browser without WebContents detected.";
    TriageNewSettingsBrowserWindow(browser, std::string());
    return;
  }

  if (!web_contents->GetVisibleURL().is_empty()) {
    TriageNewSettingsBrowserWindow(browser,
                                   web_contents->GetVisibleURL().spec());
    return;
  }

  // At this point the URL being opened is still unknown.
  // This URL is required for our triaging, so we'll wait for it.
  url_waiters_[browser] = std::make_unique<NavigationWaiter>(
      browser, base::BindOnce(
                   &KioskBrowserWindowHandler::TriageNewSettingsBrowserWindow,
                   weak_ptr_factory_.GetWeakPtr(), base::Unretained(browser)));
}

void KioskBrowserWindowHandler::OnBrowserClosed(ash::BrowserDelegate* browser) {
  pending_added_browsers_.erase(browser);
  url_waiters_.erase(browser);
  closing_browsers_.erase(browser);

  // Exit the kiosk session if the last browser was closed.
  if (ShouldExitKioskWhenLastBrowserRemoved() && GetBrowserCount() == 0) {
    LOG(WARNING) << "Last browser window closed, ending kiosk session.";
    Shutdown();
  }

  if (browser == settings_browser_) {
    settings_browser_ = nullptr;
  } else if (ShouldExitKioskWhenLastBrowserRemoved() &&
             IsOnlySettingsBrowserRemainOpen()) {
    // Only `settings_browser_` is opened and there are no app browsers anymore.
    // So we should close `settings_browser_` and it will end the kiosk session.
    // Post a task to avoid observer reentrancy.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&KioskBrowserWindowHandler::CloseSettingsBrowser,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

bool KioskBrowserWindowHandler::IsNewBrowserWindowAllowed(
    ash::BrowserDelegate* browser) const {
  return kiosk_policies_.IsWindowCreationAllowed() &&
         browser->GetType() == ash::BrowserType::kAppPopup &&
         web_app_id_.has_value() && browser->GetAppId() == web_app_id_;
}

bool KioskBrowserWindowHandler::IsDevToolsAllowedBrowser(
    ash::BrowserDelegate* browser) const {
  return browser->GetType() == ash::BrowserType::kDevTools &&
         kiosk_troubleshooting_controller_
             ->AreKioskTroubleshootingToolsEnabled();
}

bool KioskBrowserWindowHandler::IsNormalTroubleshootingBrowserAllowed(
    ash::BrowserDelegate* browser) const {
  return browser->GetType() == ash::BrowserType::kNormal &&
         kiosk_troubleshooting_controller_
             ->AreKioskTroubleshootingToolsEnabled();
}

bool KioskBrowserWindowHandler::ShouldExitKioskWhenLastBrowserRemoved() const {
  return web_app_id_.has_value();
}

bool KioskBrowserWindowHandler::IsOnlySettingsBrowserRemainOpen() const {
  return settings_browser_ && GetBrowserCount() == 1 &&
         ash::BrowserController::GetInstance()->GetLastUsedBrowser() ==
             settings_browser_;
}

void KioskBrowserWindowHandler::CloseSettingsBrowser() {
  if (IsOnlySettingsBrowserRemainOpen()) {
    CloseBrowserAndSetTimer(settings_browser_);
  }
}

void KioskBrowserWindowHandler::Shutdown() {
  if (!shutdown_kiosk_browser_session_callback_.is_null()) {
    std::move(shutdown_kiosk_browser_session_callback_).Run();
  }
}

void KioskBrowserWindowHandler::CloseBrowserWindowsIf(
    base::FunctionRef<bool(const ash::BrowserDelegate&)> filter) {
  ash::BrowserController::GetInstance()->ForEachBrowser(
      ash::BrowserController::kAscendingActivationTime,
      [&filter, this](ash::BrowserDelegate& browser) {
        if (filter(browser)) {
          LOG(WARNING) << "kiosk: Closing unexpected browser window with url "
                       << GetUrlOfActiveTab(&browser) << " of app "
                       << browser.GetAppId().value_or("<none>");
          CloseBrowserAndSetTimer(&browser);
        }
        return ash::BrowserController::kContinueIteration;
      });
}

void KioskBrowserWindowHandler::CloseBrowserAndSetTimer(
    ash::BrowserDelegate* browser) {
  closing_browsers_.emplace(std::piecewise_construct, std::make_tuple(browser),
                            std::make_tuple());
  closing_browsers_[browser].Start(
      FROM_HERE, kCloseBrowserTimeout,
      base::BindOnce(&KioskBrowserWindowHandler::OnCloseBrowserTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
  CloseBrowser(browser);
}

void KioskBrowserWindowHandler::OnCloseBrowserTimeout() {
  NOTREACHED() << "Failed to close unexpected browser window.";
}

}  // namespace chromeos
