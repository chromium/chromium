// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/browser_delegate/browser_controller_impl.h"

#include <memory>
#include <unordered_map>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ash/browser_delegate/browser_delegate_impl.h"
#include "chrome/browser/ash/browser_delegate/browser_type_conversion.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/initial_webui/window_creation.h"
#include "chrome/browser/ui/intent_picker_tab_helper.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/simple_web_view_dialog.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_delegate/browser_type.h"
#include "components/account_id/account_id.h"
#include "components/captive_portal/core/captive_portal_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/blink/public/mojom/navigation/was_activated_option.mojom.h"
#include "ui/aura/window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

namespace {

bool BrowserMatchesURL(BrowserWindowInterface* browser, const GURL& url) {
  return browser->GetTabStripModel()
      ->GetActiveWebContents()
      ->GetVisibleURL()
      .EqualsIgnoringRef(url);
}

bool BrowserMatches(BrowserWindowInterface* browser,
                    Profile* profile,
                    webapps::AppId app_id,
                    BrowserWindowInterface::Type type,
                    const GURL& url) {
  return browser->GetProfile() == profile && browser->GetType() == type &&
         web_app::GetAppIdFromApplicationName(
             BrowserInitState::From(browser)->create_params().app_name) ==
             app_id &&
         (url.is_empty() || BrowserMatchesURL(browser, url));
}

// Returns the most recently activated tabbed browser for |profile| that is on
// the current workspace (virtual desk), or nullptr if none exists.
BrowserWindowInterface* FindTabbedBrowserOnCurrentWorkspace(Profile* profile) {
  BrowserWindowInterface* match = nullptr;
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&match](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        BrowserWindow* browser_window = BrowserWindow::FromBrowser(browser);
        if (!browser_window || !browser_window->IsOnCurrentWorkspace()) {
          return true;
        }
        match = browser;
        return false;  // stop iterating
      },
      BrowserCollection::Order::kActivation);
  return match;
}

}  // namespace

namespace ash {

// Restores the most recently closed entry once the TabRestoreService has
// finished loading. Owned by BrowserControllerImpl via `tab_restore_helper_`,
// which it clears when done (destroying itself).
class BrowserControllerImpl::TabRestoreHelper
    : public sessions::TabRestoreServiceObserver {
 public:
  // Both `controller` and `service` must outlive this helper.
  TabRestoreHelper(BrowserControllerImpl* controller,
                   sessions::TabRestoreService* service)
      : controller_(CHECK_DEREF(controller)), service_(CHECK_DEREF(service)) {}
  TabRestoreHelper(const TabRestoreHelper&) = delete;
  TabRestoreHelper& operator=(const TabRestoreHelper&) = delete;
  ~TabRestoreHelper() override = default;

  // Triggers the restore: restores immediately if the service is already
  // loaded, otherwise waits for it to finish loading. Either way the helper
  // destroys itself once the restore has been triggered.
  void Start() {
    if (service_->IsLoaded()) {
      Restore();  // Destroys `this`.
      return;
    }
    observation_.Observe(&service_.get());
    service_->LoadTabsFromLastSession();
  }

  // sessions::TabRestoreServiceObserver:
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override {
  }
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override {
    controller_->tab_restore_helper_.reset();  // Destroys `this`.
  }
  void TabRestoreServiceLoaded(sessions::TabRestoreService* service) override {
    Restore();  // Destroys `this`.
  }

 private:
  void Restore() {
    service_->RestoreMostRecentEntry(nullptr);
    controller_->tab_restore_helper_.reset();  // Destroys `this`; must be last.
  }

  const raw_ref<BrowserControllerImpl> controller_;
  const raw_ref<sessions::TabRestoreService> service_;
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      observation_{this};
};

BrowserControllerImpl::BrowserControllerImpl() {
  observation_.Observe(GlobalBrowserCollection::GetInstance());
  GlobalBrowserCollection::GetInstance()->ForEach(
      [this](BrowserWindowInterface* browser) {
        browser->GetTabStripModel()->AddObserver(this);
        return true;
      });
}

BrowserControllerImpl::~BrowserControllerImpl() {
  GlobalBrowserCollection::GetInstance()->ForEach(
      [this](BrowserWindowInterface* browser) {
        browser->GetTabStripModel()->RemoveObserver(this);
        return true;
      });
}

BrowserDelegate* BrowserControllerImpl::GetDelegate(
    BrowserWindowInterface* bwi) {
  if (!bwi) {
    return nullptr;
  }

  auto it = browsers_.find(bwi);
  if (it == browsers_.end()) {
    it = browsers_.emplace(bwi, std::make_unique<BrowserDelegateImpl>(bwi))
             .first;
  }
  return it->second.get();
}

BrowserDelegate* BrowserControllerImpl::GetLastUsedBrowser() {
  return GetDelegate(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
}

BrowserDelegate* BrowserControllerImpl::GetLastUsedVisibleBrowser() {
  BrowserDelegate* browser_delegate = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetWindow()->IsVisible()) {
          browser_delegate = GetDelegate(browser);
          return false;  // stop iterating
        }
        return true;  // continue iterating
      },
      BrowserCollection::Order::kActivation);
  return browser_delegate;
}

BrowserDelegate* BrowserControllerImpl::GetLastUsedVisibleOnTheRecordBrowser() {
  BrowserDelegate* browser_delegate = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!browser->GetProfile()->IsOffTheRecord() &&
            browser->GetWindow()->IsVisible()) {
          browser_delegate = GetDelegate(browser);
          return false;  // stop iterating
        }
        return true;  // continue iterating
      },
      BrowserCollection::Order::kActivation);
  return browser_delegate;
}

void BrowserControllerImpl::ForEachBrowser(
    BrowserOrder order,
    base::FunctionRef<IterationDirective(BrowserDelegate&)> callback) {
  BrowserCollection::Order collection_order;
  switch (order) {
    case BrowserOrder::kAscendingCreationTime:
      collection_order = BrowserCollection::Order::kCreation;
      break;
    case BrowserOrder::kAscendingActivationTime:
      collection_order = BrowserCollection::Order::kActivation;
      break;
  }

  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        return callback(*GetDelegate(browser)) != kBreakIteration;
      },
      collection_order);
}

BrowserDelegate* BrowserControllerImpl::GetBrowserForWindow(
    aura::Window* window) {
  // TODO(crbug.com/369688254): We'd like to use
  // BrowserView::GetBrowserViewForNativeWindow followed by BrowserView::browser
  // here but this can CHECK-fail during shutdown. Find a solution.
  return GetDelegate(
      GlobalBrowserCollection::GetInstance()->FindBrowserWithWindow(window));
}

BrowserDelegate* BrowserControllerImpl::GetBrowserForTab(
    content::WebContents* contents) {
  // TODO(crbug.com/369688254): We'd like to use
  // tabs::TabInterface::MaybeGetFromContents followed by
  // tabs::TabInterface::GetBrowserWindowInterface here but this can CHECK-fail
  // during shutdown. Find a solution.
  BrowserWindowInterface* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&found, contents](BrowserWindowInterface* browser) {
        TabStripModel* model = browser->GetTabStripModel();
        if (model->GetIndexOfWebContents(contents) != TabStripModel::kNoTab) {
          found = browser;
        }
        return !found;
      });
  return GetDelegate(found);
}

BrowserDelegate* BrowserControllerImpl::FindWebApp(const AccountId& account_id,
                                                   webapps::AppId app_id,
                                                   BrowserType browser_type,
                                                   const GURL& url) {
  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  CHECK(profile);

  CHECK(browser_type == BrowserType::kApp ||
        browser_type == BrowserType::kAppPopup);
  BrowserWindowInterface::Type internal_type =
      ToInternalBrowserType(browser_type);

  BrowserDelegate* browser_delegate = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (!browser->IsDeleteScheduled() &&
            BrowserMatches(browser, profile, app_id, internal_type, url)) {
          browser_delegate = GetDelegate(browser);
          return false;  // stop iterating
        }
        return true;  // continue iterating
      },
      BrowserCollection::Order::kActivation);

  return browser_delegate;
}

content::WebContents* BrowserControllerImpl::OpenUrl(
    const AccountId& account_id,
    const GURL& url,
    const OpenUrlParams& params) {
  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  CHECK(profile);

  NavigateParams nav_params(profile, url, params.transition);
  nav_params.disposition = params.disposition;
  if (params.user_activation) {
    nav_params.was_activated = blink::mojom::WasActivatedOption::kYes;
  }
  if (params.initiating_origin.has_value()) {
    nav_params.is_renderer_initiated = true;
    nav_params.initiator_origin = *params.initiating_origin;
  }
  if (params.popup_has_trusted_source) {
    CHECK_EQ(params.disposition, ui::mojom::WindowOpenDisposition::kNewPopup);
    nav_params.trusted_source = true;
  }
  if (params.ignore_path_for_tab_reuse) {
    CHECK(params.disposition ==
              ui::mojom::WindowOpenDisposition::kSingletonTab ||
          params.disposition == ui::mojom::WindowOpenDisposition::kSwitchToTab);
    nav_params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  }
  Navigate(&nav_params);
  return nav_params.navigated_or_inserted_contents.get();
}

content::WebContents* BrowserControllerImpl::OpenCaptivePortalSignin(
    const AccountId& account_id,
    const GURL& url,
    CaptivePortalWindowMode mode) {
  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  CHECK(profile);

  switch (mode) {
    case CaptivePortalWindowMode::kPopup: {
      // In Guest mode, the active profile is OTR. Since creating an OTR profile
      // from another OTR profile is not supported, use the active profile
      // directly. Otherwise, use a dedicated captive-portal OTR profile to
      // avoid passing existing OTR cookies to the captive portal sign-in page
      // (see b/245578628).
      if (!profile->IsOffTheRecord()) {
        static const base::NoDestructor<Profile::OTRProfileID> otr_profile_id(
            Profile::OTRProfileID::CreateUniqueForCaptivePortal());
        profile = profile->GetOffTheRecordProfile(*otr_profile_id,
                                                  /*create_if_needed=*/true);
        CHECK(profile);
      }
      NavigateParams nav_params(profile, url,
                                ui::PAGE_TRANSITION_AUTO_BOOKMARK);
      nav_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
      nav_params.captive_portal_window_type =
          captive_portal::CaptivePortalWindowType::kPopup;
      Navigate(&nav_params);
      return nav_params.navigated_or_inserted_contents.get();
    }
    case CaptivePortalWindowMode::kTab: {
      NavigateParams nav_params(profile, url, ui::PAGE_TRANSITION_LINK);
      nav_params.disposition =
          ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      nav_params.captive_portal_window_type =
          captive_portal::CaptivePortalWindowType::kTab;
      Navigate(&nav_params);
      return nav_params.navigated_or_inserted_contents.get();
    }
  }
  NOTREACHED();
}

BrowserDelegate* BrowserControllerImpl::NewTabWithPostData(
    const AccountId& account_id,
    const GURL& url,
    base::span<const uint8_t> post_data,
    std::string_view extra_headers) {
  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  CHECK(profile);

  NavigateParams navigate_params(
      profile, url,
      // TODO(crbug.com/369688254): The page transition was chosen to satisfy
      // some obsolete condition and should be revisited.
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_API |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  navigate_params.post_data =
      network::ResourceRequestBody::CreateFromCopyOfBytes(post_data);
  navigate_params.extra_headers = std::string(extra_headers);

  navigate_params.browser = FindTabbedBrowserOnCurrentWorkspace(profile);
  if (!navigate_params.browser &&
      GetBrowserWindowCreationStatusForProfile(*profile) ==
          BrowserWindowInterface::CreationStatus::kOk) {
    BrowserWindowCreateParams create_params(profile,
                                            navigate_params.user_gesture);
    create_params.should_trigger_session_restore = false;
    navigate_params.browser =
        initial_webui::CreateBrowserWindowAndRecordCreationSource(
            std::move(create_params),
            initial_webui::NewWindowCreationSource::kNavigation);
  }

  Navigate(&navigate_params);
  return GetDelegate(navigate_params.browser);
}

BrowserDelegate* BrowserControllerImpl::CreateWebApp(
    const AccountId& account_id,
    webapps::AppId app_id,
    BrowserType browser_type,
    const CreateParams& params) {
  CHECK(browser_type == BrowserType::kApp ||
        browser_type == BrowserType::kAppPopup)
      << "Unexpected BrowserType: " << static_cast<int>(browser_type);
  const bool popup = browser_type == BrowserType::kAppPopup;

  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  CHECK(profile);

  if (GetBrowserWindowCreationStatusForProfile(*profile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    LOG(WARNING) << "Cannot create browser for given profile";
    return nullptr;
  }

  BrowserWindowCreateParams cparams =
      web_app::CreateParamsForApp(app_id, popup,
                                  /*trusted_source=*/true,
                                  /*window_bounds=*/gfx::Rect(), profile,
                                  /*user_gesture=*/true);
  cparams.restore_id = params.restore_id;
  cparams.omit_from_session_restore = true;
  cparams.initial_show_state = ui::mojom::WindowShowState::kDefault;
  cparams.can_resize = params.allow_resize;
  cparams.can_maximize = params.allow_maximize;
  cparams.can_fullscreen = params.allow_fullscreen;
  return GetDelegate(
      web_app::CreateWebAppWindowMaybeWithHomeTab(app_id, std::move(cparams)));
}

void BrowserControllerImpl::RestoreTab(const AccountId& account_id) {
  if (tab_restore_helper_) {
    // A previous request is still waiting for the service to load; it will
    // perform the restore once ready.
    return;
  }
  Profile* profile = Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(profile);
  if (!service) {
    return;
  }
  tab_restore_helper_ = std::make_unique<TabRestoreHelper>(this, service);
  tab_restore_helper_->Start();
}

void BrowserControllerImpl::MayCloseAllBrowsers() {
  return chrome::CloseAllBrowsers();
}

void BrowserControllerImpl::MayCloseAllBrowsersAndQuit() {
  return chrome::CloseAllBrowsersAndQuit();
}

bool BrowserControllerImpl::IsTryingToQuit() {
  return browser_shutdown::IsTryingToQuit();
}

bool BrowserControllerImpl::HasShutdownStarted() {
  return browser_shutdown::HasShutdownStarted();
}

void BrowserControllerImpl::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void BrowserControllerImpl::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void BrowserControllerImpl::AddTabObserver(TabObserver* observer) {
  tab_observers_.AddObserver(observer);
}

void BrowserControllerImpl::RemoveTabObserver(TabObserver* observer) {
  tab_observers_.RemoveObserver(observer);
}

void BrowserControllerImpl::OnBrowserCreated(BrowserWindowInterface* browser) {
  ash::BrowserDelegate* browser_delegate = GetDelegate(browser);
  for (auto& observer : observers_) {
    observer.OnBrowserCreated(browser_delegate);
  }

  browser->GetTabStripModel()->AddObserver(this);
  for (size_t i = 0; i < browser_delegate->GetWebContentsCount(); ++i) {
    content::WebContents* contents = browser_delegate->GetWebContentsAt(i);
    for (auto& observer : tab_observers_) {
      observer.OnTabInserted(browser_delegate, contents);
    }
  }
}

void BrowserControllerImpl::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  ash::BrowserDelegate* browser_delegate = GetDelegate(browser);
  for (auto& observer : observers_) {
    observer.OnBrowserActivated(browser_delegate);
  }
}

void BrowserControllerImpl::OnBrowserClosed(BrowserWindowInterface* browser) {
  ash::BrowserDelegate* browser_delegate = GetDelegate(browser);

  for (size_t i = browser_delegate->GetWebContentsCount(); i-- > 0;) {
    content::WebContents* contents = browser_delegate->GetWebContentsAt(i);
    for (auto& observer : tab_observers_) {
      observer.OnTabRemoved(browser_delegate, contents, /*will_delete=*/true);
    }
  }
  browser->GetTabStripModel()->RemoveObserver(this);

  for (auto& observer : observers_) {
    observer.OnBrowserClosed(browser_delegate);
    if (GlobalBrowserCollection::GetInstance()->IsEmpty()) {
      observer.OnLastBrowserClosed();
    }
  }

  browsers_.erase(browser);
  // `browser_delegate` is now dead.
}

void BrowserControllerImpl::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  BrowserDelegate* browser =
      GetDelegate(tab_strip_model->delegate()->GetBrowserWindowInterface());

  switch (change.type()) {
    case TabStripModelChange::kInserted:
      for (const auto& item : change.GetInsert()->contents) {
        for (auto& observer : tab_observers_) {
          observer.OnTabInserted(browser, item.contents);
        }
      }
      break;
    case TabStripModelChange::kRemoved:
      for (const auto& item : change.GetRemove()->contents) {
        bool will_delete =
            TabRemoveReasonUtils::WillDeleteTab(item.remove_reason);
        for (auto& observer : tab_observers_) {
          observer.OnTabRemoved(browser, item.contents, will_delete);
        }
      }
      break;
    case TabStripModelChange::kReplaced: {
      auto* replace = change.GetReplace();
      for (auto& observer : tab_observers_) {
        observer.OnTabReplaced(browser, replace->old_contents,
                               replace->new_contents);
      }
      break;
    }
    case TabStripModelChange::kMoved:
    case TabStripModelChange::kSelectionOnly:
      break;
  }

  if (selection.active_tab_changed() && !tab_strip_model->empty()) {
    content::WebContents* const old_contents =
        change.type() == TabStripModelChange::kReplaced
            ? change.GetReplace()->old_contents.get()
            : (selection.old_state.active_tab()
                   ? selection.old_state.active_tab()->GetContents()
                   : nullptr);
    content::WebContents* const new_contents =
        selection.new_state.active_tab()
            ? selection.new_state.active_tab()->GetContents()
            : nullptr;
    const bool selection_only =
        change.type() == TabStripModelChange::kSelectionOnly;
    for (auto& observer : tab_observers_) {
      observer.OnActiveWebContentsChanged(browser, old_contents, new_contents,
                                          selection_only);
    }
  }
}

void BrowserControllerImpl::OnTabChanged(tabs::TabHandle tab,
                                         TabChangeType change_type) {
  // Every loading state change is reported synchronously as kLoadingOnly (see
  // BrowserUiController::ScheduleUIUpdate). kAll is the deferred notification
  // for tab, title and audio changes, so there is no need to forward it.
  if (change_type != TabChangeType::kLoadingOnly) {
    return;
  }
  tabs::TabInterface* tab_interface = tab.Get();
  if (!tab_interface) {
    return;
  }
  BrowserDelegate* browser =
      GetDelegate(tab_interface->GetBrowserWindowInterface());
  for (auto& observer : tab_observers_) {
    observer.OnTabLoadingStateChanged(browser, tab_interface->GetContents());
  }
}

void BrowserControllerImpl::CreateAutofillClientForWebContents(
    content::WebContents* web_contents) {
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents);
}

std::unique_ptr<views::SimpleWebView>
BrowserControllerImpl::CreateSimpleWebViewForSigninScreen(
    views::SimpleWebViewDialogDelegate* delegate) {
  return std::make_unique<SimpleWebViewDialog>(
      ash::ProfileHelper::GetSigninProfile(), delegate);
}

bool BrowserControllerImpl::ShowIntentPicker(
    base::WeakPtr<content::WebContents> web_contents,
    std::vector<apps::IntentPickerAppInfo> app_info,
    bool show_stay_in_chrome,
    bool show_remember_selection,
    apps::IntentPickerBubbleType bubble_type,
    base::optional_ref<const url::Origin> initiating_origin,
    IntentPickerResponse callback) {
  BrowserDelegate* browser =
      web_contents ? GetBrowserForTab(web_contents.get()) : nullptr;
  if (!browser || app_info.empty()) {
    return false;
  }

  auto* browser_window = BrowserWindow::FromBrowser(&browser->GetBrowser());
  if (!browser_window) {
    return false;
  }

  IntentPickerTabHelper::ShowOrHideIcon(web_contents.get(),
                                        /*should_show_icon=*/true);

  auto wrapped_callback = base::BindOnce(
      [](base::WeakPtr<content::WebContents> web_contents,
         IntentPickerResponse callback, const std::string& launch_name,
         apps::PickerEntryType entry_type,
         apps::IntentPickerCloseReason close_reason, bool should_persist) {
        if (web_contents) {
          IntentPickerTabHelper::ShowOrHideIcon(web_contents.get(),
                                                /*should_show_icon=*/false);
        }
        std::move(callback).Run(launch_name, entry_type, close_reason,
                                should_persist);
      },
      web_contents, std::move(callback));

  browser_window->ShowIntentPickerBubble(
      std::move(app_info), show_stay_in_chrome, show_remember_selection,
      bubble_type, initiating_origin.CopyAsOptional(),
      std::move(wrapped_callback));
  return true;
}

}  // namespace ash
