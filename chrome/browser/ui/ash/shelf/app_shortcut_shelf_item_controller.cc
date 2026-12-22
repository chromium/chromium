// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/shelf/app_shortcut_shelf_item_controller.h"

#include <stddef.h>

#include <memory>
#include <utility>

#include "ash/public/cpp/shelf_types.h"
#include "ash/wm/window_animations.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/stack_allocated.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ash/app_list/arc/arc_app_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller_util.h"
#include "chrome/browser/ui/ash/shelf/shelf_context_menu.h"
#include "chrome/browser/ui/ash/shelf/shelf_controller_helper.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/extensions/manifest_handlers/app_launch_info.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/browser_delegate/browser_type.h"
#include "components/account_id/account_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/app_window/native_app_window.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/launch_util.h"
#include "extensions/browser/process_manager.h"
#include "ui/aura/window.h"
#include "ui/events/event.h"

using extensions::Extension;
using extensions::ExtensionRegistry;

namespace {

// The time delta between clicks in which clicks to launch V2 apps are ignored.
const int kClickSuppressionInMS = 1000;

// Activate the browser with the given |content| and show the associated tab,
// or minimize the browser if it is already active. Returns the action
// performed by activating the content.
ash::ShelfAction ActivateContentOrMinimize(bool allow_minimize,
                                           content::WebContents* content) {
  ash::BrowserDelegate* browser =
      ash::BrowserController::GetInstance()->GetBrowserForTab(content);
  std::optional<size_t> index = browser->GetIndexOfWebContents(content);
  CHECK(index.has_value());

  const bool is_active = browser->GetActiveWebContents() == content;
  if (!is_active) {
    browser->ActivateWebContentsAt(*index);
  }
  return ChromeShelfController::instance()->ActivateWindowOrMinimizeIfActive(
      &browser->GetWindow(), is_active && allow_minimize);
}

// Tracks items while iterating over an app's browsers or web contents to
// advance to the next item (wrapping around to the first), or bounce the window
// if it is the only item and already active.
template <class T>
class AppAdvancer {
  STACK_ALLOCATED();

 public:
  using IterationDirective = ash::BrowserController::IterationDirective;

  // Visits `item`. Caller must stop iterating once this returns
  // kBreakIteration.
  IterationDirective Visit(T& item,
                           bool is_active,
                           aura::Window* active_window) {
    if (saw_active_) {
      target_ = &item;
      bounce_window_.reset();
      return IterationDirective::kBreakIteration;
    }
    saw_active_ = is_active;
    if (!target_) {
      // First visit: an earlier visit would have set either `target_` or
      // `saw_active_` (handled above).
      if (is_active) {
        bounce_window_ = active_window;
      } else {
        target_ = &item;
      }
    }
    return IterationDirective::kContinueIteration;
  }

  std::optional<ash::ShelfAction> Advance(
      base::FunctionRef<void(T*)> activate) const {
    if (bounce_window_) {
      CHECK(*bounce_window_, base::NotFatalUntil::M162);
      ash::BounceWindow(*bounce_window_);
      return ash::SHELF_ACTION_NONE;
    }
    if (!target_) {
      return std::nullopt;
    }
    activate(target_);
    return ash::SHELF_ACTION_WINDOW_ACTIVATED;
  }

 private:
  // At most one of `target_` and `bounce_window_` is set.
  T* target_ = nullptr;
  std::optional<aura::Window*> bounce_window_;
  bool saw_active_ = false;
};

// AppMatcher is used to determine if various WebContents instances are
// associated with a specific app. Clients should call CanMatchWebContents()
// before iterating through WebContents instances and calling
// WebContentMatchesApp().
class AppMatcher {
 public:
  AppMatcher(Profile* profile,
             const std::string& app_id,
             const URLPattern& refocus_pattern)
      : app_id_(app_id), refocus_pattern_(refocus_pattern) {
    CHECK(profile, base::NotFatalUntil::M162);
    CHECK(!app_id.empty());
    if (web_app::WebAppProvider* provider =
            web_app::WebAppProvider::GetForLocalAppsUnchecked(profile)) {
      if (provider->registrar_unsafe().IsInstallState(
              app_id, {web_app::proto::INSTALLED_WITH_OS_INTEGRATION})) {
        registrar_ = &provider->registrar_unsafe();
      }
    }
    if (!registrar_) {
      extension_ = GetExtensionForAppID(app_id, profile);
    }
  }

  AppMatcher(const AppMatcher&) = delete;
  AppMatcher& operator=(const AppMatcher&) = delete;

  bool CanMatchWebContents() const { return registrar_ || extension_; }

  // Returns true if this app matches the given |web_contents|. If
  // the browser is an app browser, the application gets first checked against
  // its original URL since a windowed app might have navigated away from its
  // app domain.
  // May only be called if CanMatchWebContents() return true.
  bool WebContentMatchesApp(content::WebContents* web_contents,
                            ash::BrowserDelegate* browser) const {
    CHECK(CanMatchWebContents(), base::NotFatalUntil::M162);
    return extension_ ? WebContentMatchesHostedApp(web_contents, browser)
                      : WebContentMatchesWebApp(web_contents, browser);
  }

 private:
  bool WebContentMatchesHostedApp(content::WebContents* web_contents,
                                  ash::BrowserDelegate* browser) const {
    CHECK(extension_, base::NotFatalUntil::M162);
    CHECK(!registrar_, base::NotFatalUntil::M162);
    content::BrowserContext* browser_context =
        web_contents->GetBrowserContext();

    // If the browser is an app window, and the app name matches the extension,
    // then the contents match the app.
    if (IsAppBrowser(*browser)) {
      const Extension* browser_extension =
          ExtensionRegistry::Get(browser_context)
              ->GetExtensionById(browser->GetAppId().value_or(std::string()),
                                 ExtensionRegistry::EVERYTHING);
      return browser_extension == extension_;
    }

    // Apps set to launch in app windows should not match contents running in
    // tabs.
    if (extensions::LaunchesInWindow(browser_context, extension_)) {
      return false;
    }

    // There are three ways to identify the association of a URL with this
    // extension:
    // - The refocus pattern is matched (needed for apps like drive).
    // - The extension's origin + extent gets matched.
    // - The shelf controller knows that the tab got created for this app.
    const GURL tab_url = web_contents->GetURL();
    return ((!refocus_pattern_.match_all_urls() &&
             refocus_pattern_.MatchesURL(tab_url)) ||
            (extension_->OverlapsWithOrigin(tab_url) &&
             extension_->web_extent().MatchesURL(tab_url)) ||
            ChromeShelfController::instance()->IsWebContentHandledByApplication(
                web_contents, app_id_));
  }

  // Returns true if this web app matches the given |web_contents|. If the
  // browser has an app controller, the application gets first checked against
  // its original URL since a windowed app might have navigated away from its
  // app domain.
  bool WebContentMatchesWebApp(content::WebContents* web_contents,
                               ash::BrowserDelegate* browser) const {
    CHECK(registrar_, base::NotFatalUntil::M162);
    CHECK(!extension_, base::NotFatalUntil::M162);

    if (browser->IsWebApp()) {
      return browser->GetAppId() == app_id_;
    }

    // There are three ways to identify the association of a URL with this
    // web app:
    // - The refocus pattern is matched (needed for apps like drive).
    // - The web app's scope gets matched.
    // - The shelf controller knows that the tab got created for this web app.
    const GURL tab_url = web_contents->GetURL();
    std::optional<GURL> app_scope = registrar_->GetAppScope(app_id_);
    CHECK(app_scope.has_value(), base::NotFatalUntil::M162);

    return ((!refocus_pattern_.match_all_urls() &&
             refocus_pattern_.MatchesURL(tab_url)) ||
            (base::StartsWith(tab_url.spec(), app_scope->spec(),
                              base::CompareCase::SENSITIVE)) ||
            ChromeShelfController::instance()->IsWebContentHandledByApplication(
                web_contents, app_id_));
  }

  const std::string app_id_;
  const URLPattern refocus_pattern_;

  // AppMatcher is stack allocated. Pointer members below are not owned.

  // registrar_ is set when app_id_ is a web app.
  raw_ptr<const web_app::WebAppRegistrar> registrar_ = nullptr;

  // extension_ is set when app_id_ is a hosted app.
  raw_ptr<const Extension> extension_ = nullptr;
};

// Invokes `callback` for each browser of the windowed web app `app_id` that
// belongs to the active user and passes `filter_predicate`, in ascending
// creation order, stopping early if `callback` returns `kBreakIteration`.
// `callback` may close browsers: a browser that gets closed before it is
// visited is skipped.
void ForEachAppBrowser(
    const std::string& app_id,
    const ash::ShelfItemDelegate::ItemFilterPredicate& filter_predicate,
    base::FunctionRef<ash::BrowserController::IterationDirective(
        ash::BrowserDelegate&)> callback) {
  ash::BrowserController::GetInstance()->ForEachBrowser(
      ash::BrowserController::BrowserOrder::kAscendingCreationTime,
      [&](ash::BrowserDelegate& browser) {
        if (!filter_predicate.is_null() &&
            !filter_predicate.Run(browser.GetNativeWindow())) {
          return ash::BrowserController::kContinueIteration;
        }
        if (browser.GetAccountId() != GetActiveAccountId()) {
          return ash::BrowserController::kContinueIteration;
        }
        if (!IsAppBrowser(browser)) {
          return ash::BrowserController::kContinueIteration;
        }
        if (browser.GetAppId() == app_id && browser.GetActiveWebContents()) {
          return callback(browser);
        }
        return ash::BrowserController::kContinueIteration;
      });
}

}  // namespace

AppShortcutShelfItemController::AppShortcutShelfItemController(
    const ash::ShelfID& shelf_id)
    : ash::ShelfItemDelegate(shelf_id) {
  CHECK(!app_id().empty());

  browser_controller_observation_.Observe(
      ash::BrowserController::GetInstance());

  // To detect V1 applications we use their domain and match them against the
  // used URL. This will also work with applications like Google Drive.
  const Extension* extension = GetExtensionForAppID(
      shelf_id.app_id, ChromeShelfController::instance()->profile());
  // Some unit tests have no real extension.
  if (extension) {
    set_refocus_url(GURL(
        extensions::AppLaunchInfo::GetLaunchWebURL(extension).spec() + "*"));
  }
}

AppShortcutShelfItemController::~AppShortcutShelfItemController() = default;

// This function is responsible for handling mouse and key events that are
// triggered when Ash is the Chrome browser and when an SWA or PWA icon on
// the shelf is clicked, or when the Alt+N accelerator is triggered for the
// SWA or PWA. For Ash-chrome please refer to
// BrowserShortcutShelfItemController.
void AppShortcutShelfItemController::ItemSelected(
    std::unique_ptr<ui::Event> event,
    int64_t display_id,
    ash::ShelfLaunchSource source,
    ItemSelectedCallback callback,
    const ItemFilterPredicate& filter_predicate) {
  // In case of a keyboard event, we were called by a hotkey. In that case we
  // activate the next item in line if an item of our list is already active.
  //
  // Here we check the implicit assumption that the type of the event that gets
  // passed in is never ui::EventType::kKeyPressed. One may find it strange as
  // usually ui::EventType::kKeyReleased comes in pair with
  // ui::EventType::kKeyPressed, i.e, if we need to handle
  // ui::EventType::kKeyReleased, then we probably need to handle
  // ui::EventType::kKeyPressed too. However this is not the case here. The
  // ui::KeyEvent that gets passed in is manufactured as an
  // ui::EventType::kKeyReleased typed KeyEvent right before being passed in.
  // This is similar to the situations of BrowserShortcutShelfItemController and
  // BrowserAppShelfItemController.
  //
  // One other thing regarding the KeyEvent here that one may find confusing is
  // that even though the code here says EventType::kKeyReleased, one only needs
  // to conduct a press action (e.g., pressing Alt+1 on a physical device
  // without letting go) to trigger this ItemSelected() function call. The
  // subsequent key release action is not required. This naming disparity comes
  // from the fact that while the key accelerator is triggered and handled by
  // ui::AcceleratorManager::Process() with a KeyEvent instance as one of its
  // inputs, further down the callstack, the same KeyEvent instance is not
  // passed over into ash::Shelf::ActivateShelfItemOnDisplay(). Instead, a new
  // KeyEvent instance is fabricated inside
  // ash::Shelf::ActivateShelfItemOnDisplay(), with its type being
  // EventType::kKeyReleased, to represent the original KeyEvent, whose type is
  // EventType::kKeyPressed.
  //
  // The fabrication of the release typed key event was first introduced in this
  // CL in 2013.
  // https://chromiumcodereview.appspot.com/14551002/patch/41001/42001
  //
  // That said, there also exist other UX where the original KeyEvent instance
  // gets passed down intact. And in those UX, we should still expect a
  // EventType::kKeyPressed type. This type of UX can happen when the user keeps
  // pressing the Tab key to move to the next icon, and then presses the Enter
  // key to launch the app. It can also happen in a ChromeVox session, in which
  // the Space key can be used to activate the app. More can be found in this
  // bug. http://b/315364997.
  //
  // A bug is filed to track future works for fixing this confusing naming
  // disparity. https://crbug.com/40279151
  if (event && event->type() == ui::EventType::kKeyReleased) {
    auto optional_action = AdvanceToNextApp(filter_predicate);
    if (optional_action.has_value()) {
      std::move(callback).Run(optional_action.value(), {});
      return;
    }
  }

  AppMenuItems items =
      GetAppMenuItems(event ? event->flags() : ui::EF_NONE, filter_predicate);
  if (items.empty()) {
    // Ideally we come here only once. After that ShellLauncherItemController
    // will take over when the shell window gets opened. However there are apps
    // which take a lot of time for pre-processing (like the files app) before
    // they open a window. Since there is currently no other way to detect if an
    // app was started we suppress any further clicks within a special time out.
    if (IsV2App() && !AllowNextLaunchAttempt()) {
      std::move(callback).Run(ash::SHELF_ACTION_NONE, std::move(items));
      return;
    }

    // LaunchApp may replace and destroy this item controller instance. Run the
    // callback first and copy the id to avoid crashes.
    std::move(callback).Run(ash::SHELF_ACTION_NEW_WINDOW_CREATED, {});

    ChromeShelfController* chrome_shelf_controller =
        ChromeShelfController::instance();
    chrome_shelf_controller->LaunchApp(ash::ShelfID(shelf_id()), source,
                                       ui::EF_NONE, display_id);
    return;
  }

  if (source != ash::LAUNCH_FROM_SHELF || items.size() == 1) {
    const bool can_minimize = source != ash::LAUNCH_FROM_APP_LIST &&
                              source != ash::LAUNCH_FROM_APP_LIST_SEARCH;
    std::move(callback).Run(
        app_menu_cached_by_browsers_
            ? ChromeShelfController::instance()
                  ->ActivateWindowOrMinimizeIfActive(
                      // We don't need to check nullptr here because
                      // we just called GetAppMenuItems() above to update it.
                      &app_menu_browsers_[0]->GetWindow(), can_minimize)
            : ActivateContentOrMinimize(can_minimize,
                                        app_menu_web_contents_[0]),
        {});
  } else {
    // Multiple items, a menu will be shown. No need to activate the most
    // recently active item.
    std::move(callback).Run(ash::SHELF_ACTION_NONE, std::move(items));
  }
}

ash::ShelfItemDelegate::AppMenuItems
AppShortcutShelfItemController::GetAppMenuItems(
    int event_flags,
    const ItemFilterPredicate& filter_predicate) {
  ChromeShelfController* controller = ChromeShelfController::instance();
  AppMenuItems items;
  auto add_menu_item = [&controller,
                        &items](content::WebContents* web_contents) {
    items.push_back({static_cast<int>(items.size()),
                     controller->GetAppMenuTitle(web_contents),
                     controller->GetAppMenuIcon(web_contents).AsImageSkia()});
  };

  if (IsWindowedWebApp() && !(event_flags & ui::EF_SHIFT_DOWN)) {
    app_menu_browsers_.clear();
    ForEachAppBrowser(app_id(), filter_predicate,
                      [&](ash::BrowserDelegate& browser) {
                        app_menu_browsers_.push_back(&browser);
                        add_menu_item(browser.GetActiveWebContents());
                        return ash::BrowserController::kContinueIteration;
                      });
    app_menu_cached_by_browsers_ = true;
  } else {
    app_menu_web_contents_ = GetAppWebContents(filter_predicate);
    app_menu_cached_by_browsers_ = false;
    for (content::WebContents* web_contents : app_menu_web_contents_) {
      add_menu_item(web_contents);
    }
  }

  return items;
}

base::expected<aura::Window*, std::u16string>
AppShortcutShelfItemController::GetAppMenuItemWindow(int command_id) {
  if (command_id < 0 || static_cast<size_t>(command_id) >= AppMenuSize()) {
    return base::unexpected(std::u16string());
  }
  ash::BrowserDelegate* browser = nullptr;
  if (app_menu_cached_by_browsers_) {
    browser = app_menu_browsers_[command_id];
  } else {
    // Cached tabs may have been destroyed while the menu is open; look up the
    // browser without dereferencing them (same as ExecuteCommand()). The
    // browser window only shows its active tab, so other tabs have no window to
    // preview.
    content::WebContents* web_contents = app_menu_web_contents_[command_id];
    browser =
        ash::BrowserController::GetInstance()->GetBrowserForTab(web_contents);
    if (browser && browser->GetActiveWebContents() != web_contents) {
      return base::unexpected(
          ChromeShelfController::instance()->GetAppMenuInactiveTabTooltip(
              *browser));
    }
  }
  aura::Window* window = browser ? browser->GetNativeWindow() : nullptr;
  if (!window) {
    return base::unexpected(std::u16string());
  }
  return window;
}

void AppShortcutShelfItemController::GetContextMenu(
    int64_t display_id,
    GetContextMenuCallback callback) {
  ChromeShelfController* controller = ChromeShelfController::instance();
  const ash::ShelfItem* item = controller->GetItem(shelf_id());
  context_menu_ = ShelfContextMenu::Create(controller, item, display_id);
  context_menu_->GetMenuModel(std::move(callback));
}

void AppShortcutShelfItemController::ExecuteCommand(bool from_context_menu,
                                                    int64_t command_id,
                                                    int32_t event_flags,
                                                    int64_t display_id) {
  CHECK(!from_context_menu, base::NotFatalUntil::M162);

  if (static_cast<size_t>(command_id) >= AppMenuSize()) {
    ClearAppMenu();
    return;
  }

  bool should_close =
      event_flags & (ui::EF_SHIFT_DOWN | ui::EF_MIDDLE_MOUSE_BUTTON);

  if (app_menu_cached_by_browsers_) {
    ash::BrowserDelegate* browser = app_menu_browsers_[command_id];
    if (browser) {
      if (should_close) {
        browser->CloseAllTabs();
      } else {
        ShowAndActivateBrowser(/*move_to_current_desktop=*/true, browser);
      }
    }
  } else {
    // If the web contents was destroyed while the menu was open, then the
    // invalid pointer cached in |app_menu_web_contents_| should yield a null
    // browser or no index.
    content::WebContents* web_contents = app_menu_web_contents_[command_id];
    ash::BrowserDelegate* browser =
        ash::BrowserController::GetInstance()->GetBrowserForTab(web_contents);
    std::optional<size_t> index =
        browser ? browser->GetIndexOfWebContents(web_contents) : std::nullopt;
    if (index.has_value()) {
      if (should_close) {
        browser->CloseWebContentsAt(*index,
                                    ash::BrowserDelegate::UserGesture::kYes);
      } else {
        browser->ActivateWebContentsAt(*index);
        ShowAndActivateBrowser(/*move_to_current_desktop=*/true, browser);
      }
    }
  }

  ClearAppMenu();
}

void AppShortcutShelfItemController::Close() {
  // Close all running 'programs' of this type.
  if (IsWindowedWebApp()) {
    // Closing a browser can synchronously close others, which destroys their
    // delegates. So close the browsers while iterating over them rather than
    // collecting them first. Closing the last one can also destroy `this`, so
    // iterate with a copy of the app ID.
    ForEachAppBrowser(std::string(app_id()), base::NullCallback(),
                      [](ash::BrowserDelegate& browser) {
                        browser.CloseAllTabs();
                        return ash::BrowserController::kContinueIteration;
                      });
  } else {
    for (content::WebContents* item : GetAppWebContents(base::NullCallback())) {
      ash::BrowserDelegate* browser =
          ash::BrowserController::GetInstance()->GetBrowserForTab(item);
      if (!browser || browser->GetAccountId() != GetActiveAccountId()) {
        continue;
      }
      std::optional<size_t> index = browser->GetIndexOfWebContents(item);
      CHECK(index.has_value());
      browser->CloseWebContentsAt(*index,
                                  ash::BrowserDelegate::UserGesture::kNo);
    }
  }
}

void AppShortcutShelfItemController::OnBrowserClosed(
    ash::BrowserDelegate* browser) {
  // Reset pointers to the closed browser, but leave menu indices intact.
  for (auto& it : app_menu_browsers_) {
    if (it == browser) {
      it = nullptr;
    }
  }
}

std::vector<raw_ptr<content::WebContents, DanglingUntriaged>>
AppShortcutShelfItemController::GetAppWebContents(
    const ItemFilterPredicate& filter_predicate) {
  URLPattern refocus_pattern(URLPattern::SCHEME_ALL);
  refocus_pattern.SetMatchAllURLs(true);

  if (!refocus_url_.is_empty()) {
    refocus_pattern.SetMatchAllURLs(false);
    refocus_pattern.Parse(refocus_url_.spec());
  }

  Profile* const profile = ChromeShelfController::instance()->profile();
  AppMatcher matcher(profile, app_id(), refocus_pattern);

  std::vector<raw_ptr<content::WebContents, DanglingUntriaged>> items;
  // It is possible to come here while an app gets loaded.
  if (!matcher.CanMatchWebContents()) {
    return items;
  }

  ash::BrowserController::GetInstance()->ForEachBrowser(
      ash::BrowserController::BrowserOrder::kAscendingCreationTime,
      [&](ash::BrowserDelegate& browser) {
        if (!filter_predicate.is_null() &&
            !filter_predicate.Run(browser.GetNativeWindow())) {
          return ash::BrowserController::kContinueIteration;
        }
        if (browser.GetAccountId() != GetActiveAccountId()) {
          return ash::BrowserController::kContinueIteration;
        }
        for (size_t index = 0; index < browser.GetWebContentsCount(); index++) {
          content::WebContents* web_contents = browser.GetWebContentsAt(index);
          if (matcher.WebContentMatchesApp(web_contents, &browser)) {
            items.push_back(web_contents);
          }
        }
        return ash::BrowserController::kContinueIteration;
      });
  return items;
}

std::optional<ash::ShelfAction>
AppShortcutShelfItemController::AdvanceToNextApp(
    const ItemFilterPredicate& filter_predicate) {
  if (!ash::BrowserController::GetInstance()->GetLastUsedBrowser()) {
    return std::nullopt;
  }

  if (IsWindowedWebApp()) {
    AppAdvancer<ash::BrowserDelegate> advancer;
    ForEachAppBrowser(app_id(), filter_predicate,
                      [&](ash::BrowserDelegate& browser) {
                        const bool is_active = browser.IsActive();
                        return advancer.Visit(
                            browser, is_active,
                            is_active ? browser.GetNativeWindow() : nullptr);
                      });
    return advancer.Advance([](ash::BrowserDelegate* browser) {
      ShowAndActivateBrowser(/*move_to_current_desktop=*/false, browser);
    });
  }

  AppAdvancer<content::WebContents> advancer;
  for (content::WebContents* web_content :
       GetAppWebContents(filter_predicate)) {
    ash::BrowserDelegate* browser =
        ash::BrowserController::GetInstance()->GetBrowserForTab(web_content);
    // The active web contents is on the active browser, and matches the current
    // active tab.
    const bool is_active = browser && browser->IsActive() &&
                           browser->GetActiveWebContents() == web_content;
    if (advancer.Visit(*web_content, is_active,
                       is_active ? browser->GetNativeWindow() : nullptr) ==
        ash::BrowserController::kBreakIteration) {
      break;
    }
  }
  return advancer.Advance([](content::WebContents* web_content) {
    ActivateContentOrMinimize(/*allow_minimize=*/false, web_content);
  });
}

bool AppShortcutShelfItemController::IsV2App() {
  const Extension* extension = GetExtensionForAppID(
      app_id(), ChromeShelfController::instance()->profile());
  return extension && extension->is_platform_app();
}

bool AppShortcutShelfItemController::AllowNextLaunchAttempt() {
  if (last_launch_attempt_.is_null() ||
      last_launch_attempt_ + base::Milliseconds(kClickSuppressionInMS) <
          base::Time::Now()) {
    last_launch_attempt_ = base::Time::Now();
    return true;
  }
  return false;
}

bool AppShortcutShelfItemController::IsWindowedWebApp() {
  if (web_app::WebAppProvider* provider =
          web_app::WebAppProvider::GetForLocalAppsUnchecked(
              ChromeShelfController::instance()->profile())) {
    web_app::WebAppRegistrar& registrar = provider->registrar_unsafe();
    if (registrar.IsInstallState(
            app_id(), {web_app::proto::INSTALLED_WITH_OS_INTEGRATION})) {
      return registrar.GetAppUserDisplayMode(app_id()) !=
             web_app::mojom::UserDisplayMode::kBrowser;
    }
  }
  return false;
}

size_t AppShortcutShelfItemController::AppMenuSize() {
  return app_menu_cached_by_browsers_ ? app_menu_browsers_.size()
                                      : app_menu_web_contents_.size();
}

void AppShortcutShelfItemController::ClearAppMenu() {
  app_menu_browsers_.clear();
  app_menu_web_contents_.clear();
}
