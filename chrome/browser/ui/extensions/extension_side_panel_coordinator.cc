// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/extension_side_panel_coordinator.h"

#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_native_view.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/extensions/api/side_panel.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_icon_placeholder.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handlers/icons_handler.h"
#include "extensions/common/permissions/api_permission.h"
#include "extensions/common/permissions/permissions_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/layout.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"

#if BUILDFLAG(IS_ANDROID)
#include "ui/base/models/image_model.h"
#endif

namespace extensions {

namespace {

bool IsSidePanelEnabled(const api::side_panel::PanelOptions& options) {
  return options.enabled.has_value() && *options.enabled &&
         options.path.has_value();
}

GURL GetSidePanelURL(const Extension& extension,
                     const api::side_panel::PanelOptions& options) {
  // A side panel URL can be either an external HTTP/HTTPS URL or an extension
  // URL.
  GURL absolute_url = GURL(*options.path);
  if (absolute_url.SchemeIsHTTPOrHTTPS()) {
    return absolute_url;
  }
  return extension.ResolveExtensionURL(*options.path);
}

}  // namespace

ExtensionSidePanelCoordinator::ExtensionSidePanelCoordinator(
    Profile* profile,
    BrowserWindowInterface* browser,
    tabs::TabInterface* tab_interface,
    const Extension* extension,
    SidePanelRegistry* registry,
    bool for_tab)
    : profile_(profile),
      browser_(browser),
      tab_interface_(tab_interface),
      extension_(extension),
      registry_(registry),
      for_tab_(for_tab),
      delegate_(CreateDelegate(this)) {
  // Only one of `browser` or `tab_interface` should be defined when
  // constructing this class.
  CHECK(browser != nullptr ^ tab_interface != nullptr,
        base::NotFatalUntil::M162);

  // The registry should always be available for this class.
  CHECK(registry_, base::NotFatalUntil::M162);

  SidePanelService* service = SidePanelService::Get(profile);
  // `service` can be null for some tests.
  if (service) {
    scoped_service_observation_.Observe(service);
    LoadExtensionIcon();

    auto options =
        IsGlobalCoordinator()
            ? service->GetOptions(*extension, /*tab_id=*/std::nullopt)
            : service->GetSpecificOptionsForTab(
                  *extension,
                  ExtensionTabUtil::GetTabId(tab_interface_->GetContents()));
    if (IsSidePanelEnabled(options)) {
      side_panel_url_ = GetSidePanelURL(*extension, options);
      CreateAndRegisterEntry();
    }
  }

  if (tab_interface_) {
    tab_subscriptions_.push_back(tab_interface_->RegisterWillDiscardContents(
        base::BindRepeating(&ExtensionSidePanelCoordinator::WillDiscardContents,
                            weak_factory_.GetWeakPtr())));
    if (delegate_) {
      tab_subscriptions_.push_back(
          tab_interface_->RegisterWillDetach(base::BindRepeating(
              &Delegate::OnTabWillDetach, base::Unretained(delegate_.get()))));
      tab_subscriptions_.push_back(
          tab_interface_->RegisterDidInsert(base::BindRepeating(
              &Delegate::OnTabDidInsert, base::Unretained(delegate_.get()))));
    }
  }
}

ExtensionSidePanelCoordinator::~ExtensionSidePanelCoordinator() {
  DeregisterEntry();

  // If the panel was active when its coordinator is destroyed (e.g., due to
  // a tab/window closing), fire the onClosed event.
  if (is_panel_active_) {
    OnClosed();
    is_panel_active_ = false;
  }
}

SidePanelType ExtensionSidePanelCoordinator::GetPanelType() {
  return SidePanelType::kContent;
}

content::WebContents*
ExtensionSidePanelCoordinator::GetHostWebContentsForTesting() const {
  CHECK(host_, base::NotFatalUntil::M162);
  return host_->host_contents();
}

SidePanelEntry::Key ExtensionSidePanelCoordinator::GetEntryKey() const {
  return SidePanelEntry::Key(SidePanelEntry::Id::kExtension, extension_->id());
}

SidePanelEntry* ExtensionSidePanelCoordinator::GetEntry() const {
  return registry_->GetEntryForKey(GetEntryKey());
}

bool ExtensionSidePanelCoordinator::IsGlobalCoordinator() const {
  return browser_ != nullptr;
}

void ExtensionSidePanelCoordinator::DeregisterEntry() {
  scoped_entry_observation_.Reset();
  // Deregister synchronously closes the side panel if this entry is showing.
  // Release the action item reference only when an entry was actually removed.
  if (registry_->Deregister(GetEntryKey())) {
    if (delegate_) {
      delegate_->OnEntryDeregistered();
    }
  }
}

void ExtensionSidePanelCoordinator::OnPanelOptionsChanged(
    const ExtensionId& extension_id,
    const api::side_panel::PanelOptions& updated_options) {
  // Ignore all changes that are not for this extension.
  if (extension_id != extension_->id()) {
    return;
  }

  bool should_enable_entry =
      updated_options.enabled.has_value() && *updated_options.enabled;
  bool should_disable_entry =
      updated_options.enabled.has_value() && !(*updated_options.enabled);
  SidePanelEntry* entry = GetEntry();

  // Ignore changes that don't pertain to this tab id.
  std::optional<int> tab_id =
      IsGlobalCoordinator() ? std::nullopt
                            : std::make_optional(ExtensionTabUtil::GetTabId(
                                  tab_interface_->GetContents()));
  if (tab_id != updated_options.tab_id) {
    return;
  }

  // Update the URL if the path was specified.
  GURL previous_url = side_panel_url_;
  if (updated_options.path.has_value()) {
    side_panel_url_ = GetSidePanelURL(*extension_, updated_options);
  }

  // Deregister the SidePanelEntry if `enabled` is false.
  if (should_disable_entry) {
    DeregisterEntry();
    return;
  }

  bool should_create_entry =
      !entry && should_enable_entry && !side_panel_url_.is_empty();
  if (should_create_entry) {
    // Create a global entry if the extension has not disabled its side panel
    // for the current tab.
    CreateAndRegisterEntry();
  } else if (entry && previous_url != side_panel_url_) {
    // Handle changes to the side panel's url if an entry exists.
    if (registry_->GetActiveEntry() == entry) {
      // If this extension's entry is active, navigate the entry's view to the
      // updated URL.
      NavigateIfNecessary();
    } else {
      // Otherwise, invalidate the cached view and reset the host (since the
      // view will be deleted).
      entry->ClearCachedView();
    }
  }
}

void ExtensionSidePanelCoordinator::OnSidePanelServiceShutdown() {
  scoped_service_observation_.Reset();
}

void ExtensionSidePanelCoordinator::OnViewDestroyed() {
  // Reset the panel state to inactive. The panel state should reflect the
  // state of the view and not the visibility of the entry.
  if (is_panel_active_) {
    OnClosed();
    is_panel_active_ = false;
  }

  // Stop observing before destruction to prevent the DCHECK failure inside
  // OnExtensionHostDestroyed when this class initiates the teardown.
  scoped_host_observation_.Reset();

  // When the extension's view inside the side panel is destroyed, reset
  // the ExtensionViewHost so it cannot try to notify a view that no longer
  // exists when its event listeners are triggered. Otherwise, a use after free
  // could occur as documented in crbug.com/40062350.
  host_.reset();
}

void ExtensionSidePanelCoordinator::OnExtensionHostDestroyed(
    ExtensionHost* host) {
  // TODO(crbug.com/591903575): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_EQ(host_.get(), host);
  scoped_host_observation_.Reset();
}

void ExtensionSidePanelCoordinator::OnExtensionHostDidStopFirstLoad(
    const ExtensionHost* host) {
  CHECK_EQ(host_.get(), host, base::NotFatalUntil::M162);
  if (is_panel_active_) {
    OnOpened();
  }
}

void ExtensionSidePanelCoordinator::CreateAndRegisterEntry() {
  // The extension icon should be initialized in the constructor, so this should
  // not be null.
  CHECK(extension_icon_, base::NotFatalUntil::M162);

  if (delegate_) {
    delegate_->OnEntryRegistered();
  }

  // Use a `WeakPtr` for the creation callback to safely handle cases where
  // this coordinator is destroyed before the view is created. Use a
  // `ScopedObservation` to watch the entry, which lets us track when the panel
  // is shown or hidden in order to manage state and dispatch events.
  auto entry = std::make_unique<SidePanelEntry>(
      GetPanelType(), GetEntryKey(),
      base::BindRepeating(
          [](base::WeakPtr<ExtensionSidePanelCoordinator> coordinator,
             SidePanelEntryScope& scope) -> SidePanelNativeView {
            if (!coordinator) {
              return nullptr;
            }
            return coordinator->CreateView(scope);
          },
          weak_factory_.GetWeakPtr()),
      /*default_content_width_callback=*/base::NullCallback());
#if BUILDFLAG(IS_ANDROID)
  entry->SetProperty(kSidePanelTitleKey,
                     base::UTF8ToUTF16(extension_->short_name()));
  entry->SetProperty(kSidePanelIconKey,
                     ui::ImageModel::FromImage(extension_icon_->image()));
#endif

  scoped_entry_observation_.Observe(entry.get());
  // This is only called when no entry is registered for this key, so the
  // reference acquired above always pairs with a registered entry.
  CHECK(registry_->Register(std::move(entry)));
}

SidePanelNativeView ExtensionSidePanelCoordinator::CreateView(
    SidePanelEntryScope& scope) {
  // TODO(crbug.com/590318457): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!host_);
  if (delegate_) {
    host_ = delegate_->CreateHost(side_panel_url_);
  }

  if (host_) {
    // Observe the host to dispatch onOpened after its initial load completes.
    scoped_host_observation_.Observe(host_.get());

    // Handle the containing view calling window.close();
    // The base::Unretained() below is safe because this object owns `host_`, so
    // the callback will never fire if `this` is deleted.
    host_->SetCloseHandler(base::BindOnce(
        &ExtensionSidePanelCoordinator::HandleCloseExtensionSidePanel,
        base::Unretained(this)));
  }

  if (delegate_) {
    return delegate_->CreateView(scope);
  }
  return nullptr;
}

void ExtensionSidePanelCoordinator::OnEntryShown(SidePanelEntry* entry) {
  if (entry->key() != GetEntryKey()) {
    return;
  }

  // Set `is_panel_active_` to true to track the panel’s current state for this
  // context.
  if (!is_panel_active_) {
    OnOpened();
    is_panel_active_ = true;
  }

  // Store the current `window_id_`. If the window later closes, the browser may
  // no longer be retrievable.
  window_id_ = ExtensionTabUtil::GetWindowId(GetBrowser());
}

// There are three scenarios that trigger OnClosed():
//   1. The panel is closed on the tab.
//   2. The panel is replaced by another panel.
//   3. The tab / window itself is closed.
// OnEntryWillHide() handles scenario 2, whereas
// OnViewDestroyed() handles scenario 1 and 3.
void ExtensionSidePanelCoordinator::OnEntryWillHide(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  if (entry->key() != GetEntryKey() ||
      reason != SidePanelEntryHideReason::kReplaced) {
    return;
  }

  // Reset the panel state to inactive.
  if (is_panel_active_) {
    OnClosed();
    is_panel_active_ = false;
  }
}

void ExtensionSidePanelCoordinator::OnOpened() {
  if (on_opened_dispatched_ || !host_ || !host_->has_loaded_once()) {
    return;
  }

  auto* service = SidePanelService::Get(profile_);
  const ExtensionId& extension_id = extension_->id();

  // Retrieve the `tab_id` if this is a contextual panel. Global panels can
  // ignore this field.
  std::optional<int> tab_id;
  if (for_tab_ && tab_interface_) {
    tab_id = ExtensionTabUtil::GetTabId(tab_interface_->GetContents());
  }

  // Dispatch all arguments to reach the router listener.
  service->DispatchOnOpenedEvent(extension_id,
                                 ExtensionTabUtil::GetWindowId(GetBrowser()),
                                 tab_id, side_panel_url_.path());
  on_opened_dispatched_ = true;
}

void ExtensionSidePanelCoordinator::OnClosed() {
  if (!on_opened_dispatched_) {
    return;
  }

  auto* const service = SidePanelService::Get(profile_);
  const ExtensionId& extension_id = extension_->id();

  // Retrieve the `tab_id` if this is a contextual panel. Global panels can
  // ignore this field.
  std::optional<int> tab_id;
  if (for_tab_ && tab_interface_) {
    tab_id = ExtensionTabUtil::GetTabId(tab_interface_->GetContents());
  }

  // Dispatch all arguments to reach the router listener.
  service->DispatchOnClosedEvent(extension_id, window_id_.value(), tab_id,
                                 side_panel_url_.path());
  on_opened_dispatched_ = false;
}

void ExtensionSidePanelCoordinator::HandleCloseExtensionSidePanel(
    ExtensionHost* host) {
  CHECK_EQ(host, host_.get(), base::NotFatalUntil::M162);
  if (delegate_) {
    delegate_->CloseSidePanel(GetEntry());
  }
}

void ExtensionSidePanelCoordinator::NavigateIfNecessary() {
  // Sanity check that this is called when the view exists for this extension's
  // SidePanelEntry.
  CHECK(host_, base::NotFatalUntil::M162);

  auto* host_contents = host_->host_contents();
  CHECK(host_contents, base::NotFatalUntil::M162);
  if (side_panel_url_ != host_contents->GetLastCommittedURL()) {
    // Since the navigation happens automatically when the URL is changed from
    // an API call, this counts as a top level navigation.
    // TODO(crbug.com/40243760): Investigate if LoadURLWithParams() is needed
    // here, and which params should be used.
    host_contents->GetController().LoadURL(side_panel_url_, content::Referrer(),
                                           ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                           /*extra_headers=*/std::string());
  }
}

void ExtensionSidePanelCoordinator::LoadExtensionIcon() {
  // The Android side panel header icon is 24dp (vs. 16dp on desktop), and
  // Android's ImageSkia only preloads the 1x representation before scaling.
#if BUILDFLAG(IS_ANDROID)
  constexpr extension_misc::ExtensionIcons kIconSize =
      extension_misc::EXTENSION_ICON_SMALLISH;
#else
  constexpr extension_misc::ExtensionIcons kIconSize =
      extension_misc::EXTENSION_ICON_BITTY;
#endif
  gfx::Image placeholder_icon =
      ExtensionIconPlaceholder::CreateImage(kIconSize, extension_->name());

  extension_icon_ = std::make_unique<IconImage>(
      profile_, extension_, IconsInfo::GetIcons(extension_), kIconSize,
      placeholder_icon.AsImageSkia(), /*observer=*/nullptr);

  // Triggers actual image loading with all supported scale factors.
  // TODO(crbug.com/40910886): This is a temporary fix since the combobox and
  // its drop down menu currently do not automatically get an image's
  // representation when they are shown. Remove this when the aforementioned
  // crbug has been fixed.
  extension_icon_->image_skia().EnsureRepsForSupportedScales();

  if (delegate_) {
    delegate_->OnIconUpdated();
  }
}

void ExtensionSidePanelCoordinator::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  DeregisterEntry();

  // As this is a tab that is about to be discarded there are not yet any panel
  // options. The entry will be reregistered in OnPanelOptionsChanged if
  // necessary.
}

BrowserWindowInterface* ExtensionSidePanelCoordinator::GetBrowser() {
  return IsGlobalCoordinator() ? browser_.get()
                               : tab_interface_->GetBrowserWindowInterface();
}

}  // namespace extensions
