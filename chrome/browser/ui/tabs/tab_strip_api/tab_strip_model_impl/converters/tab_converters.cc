// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_favicon_theming.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/ui/window_close/tab_close_policy.h"
#include "chrome/common/chrome_features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/grit/components_scaled_resources.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/base_window.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_provider_manager.h"
#include "ui/compositor/compositor.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/widget/widget.h"

namespace tabs_api::converters {

namespace {

views::Widget* GetWidgetFromBrowserWindowInterface(
    BrowserWindowInterface* bwi) {
  if (!bwi) {
    return nullptr;
  }
  ui::BaseWindow* window = bwi->GetWindow();
  if (!window) {
    return nullptr;
  }
  gfx::NativeWindow native_window = window->GetNativeWindow();
  if (!native_window) {
    return nullptr;
  }
  return views::Widget::GetWidgetForNativeWindow(native_window);
}

// Materializes `image` into a single-rep ImageSkia at `scale_factor` so that
// Mojo image serialization preserves the compositor DSF instead of downgrading
// to 1x.
gfx::ImageSkia RasterizeImageAtScale(const gfx::ImageSkia& image,
                                     float scale_factor) {
  if (image.isNull()) {
    return gfx::ImageSkia();
  }
  const float effective_scale = scale_factor > 0.0f ? scale_factor : 1.0f;
  const gfx::ImageSkiaRep& rep = image.GetRepresentation(effective_scale);
  if (rep.is_null()) {
    return gfx::ImageSkia();
  }
  const SkBitmap& bitmap = rep.GetBitmap();
  if (bitmap.isNull() || bitmap.drawsNothing()) {
    return gfx::ImageSkia();
  }
  return gfx::ImageSkia::CreateFromBitmap(
      bitmap, rep.scale() > 0.0f ? rep.scale() : effective_scale);
}

// Rasterizes `favicon_model` against `color_provider` at `device_scale_factor`
// and, mirroring TabIcon::UpdateThemedFavicon(), recolors default / chrome://
// favicons and monochrome (e.g. web app) favicons so they stay visible against
// the tab background.
gfx::ImageSkia RasterizeThemedFavicon(TabUIHelper* tab_ui_helper,
                                      const ui::ImageModel& favicon_model,
                                      bool is_non_default_favicon,
                                      const ui::ColorProvider& color_provider,
                                      const types::TabStates& states,
                                      float device_scale_factor) {
  gfx::ImageSkia rasterized = favicon_model.Rasterize(&color_provider);
  if (rasterized.isNull()) {
    return gfx::ImageSkia();
  }

  // Default globe and chrome:// page favicons must be recolored for the active
  // theme. Branch on `is_non_default_favicon` (matching
  // TabIcon::UpdateThemedFavicon()) rather than FaviconDriver::FaviconIsValid()
  // so monochrome tabbed-PWA home icons and pending-navigation site favicons
  // are not mis-themed.
  if (!is_non_default_favicon || tab_ui_helper->ShouldThemifyFavicon()) {
    // TODO(crbug.com/599383511): ThemeFaviconForTab() only checks active-frame
    // colors and can invert an inactive-frame default globe chosen by
    // Rasterize(). This intentionally mirrors TabIcon::UpdateThemedFavicon()
    // for now.
    return RasterizeImageAtScale(
        tabs::ThemeFaviconForTab(rasterized, color_provider),
        device_scale_factor);
  }

  // Monochrome favicons (e.g. web app icons) are recolored to contrast with the
  // tab background of the tab's focused/activated state.
  if (tab_ui_helper->IsMonochromeFavicon()) {
    return RasterizeImageAtScale(
        tabs::ThemeMonochromeFaviconForTab(rasterized, color_provider,
                                           states.is_active),
        device_scale_factor);
  }

  return RasterizeImageAtScale(rasterized, device_scale_factor);
}

}  // namespace

bool IsTabUnderlineEligible(tabs::TabInterface* tab) {
  if (!tab) {
    return false;
  }
  BrowserWindowInterface* const browser_window_interface =
      tab->GetBrowserWindowInterface();
  if (!browser_window_interface) {
    return false;
  }
  Profile* const profile = browser_window_interface->GetProfile();
  if (!profile) {
    return false;
  }
  if (base::FeatureList::IsEnabled(features::kGlicMultitabUnderlines) &&
      glic::GlicEnabling::IsProfileEligible(profile) &&
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile) != nullptr) {
    return true;
  }
  return contextual_tasks::IsContextualTasksUIEnabled() ||
         dictation::DictationKeyedService::Get(profile) != nullptr;
}

types::TabStates ComputeTabStates(const TabStripModel* model,
                                  tabs::TabInterface* tab,
                                  BrowserWindowInterface* bwi,
                                  TabUnderlineState glic_underline) {
  CHECK(tab);
  types::TabStates states;
  states.is_active = tab->IsActivated();
  states.is_selected = tab->IsSelected();
  states.glic_underline = glic_underline;

  if (model) {
    states.is_detachable = !web_app::IsPinnedHomeTab(model, tab);
    states.can_close =
        model->IsTabClosable(tab) && web_app::IsTabClosable(model, tab);
  }

  BrowserWindowInterface* const effective_bwi =
      bwi ? bwi : tab->GetBrowserWindowInterface();
  if (TabClosePolicy::IsBlockedByChromeOSLock(effective_bwi)) {
    states.can_close = false;
    states.is_detachable = false;
  }
  return states;
}

const ui::ColorProvider& ResolveColorProvider(BrowserWindowInterface* bwi,
                                              const TabStripModel* model,
                                              tabs::TabInterface* tab) {
  BrowserWindowInterface* const effective_bwi =
      bwi ? bwi : (tab ? tab->GetBrowserWindowInterface() : nullptr);
  if (views::Widget* widget =
          GetWidgetFromBrowserWindowInterface(effective_bwi)) {
    if (const ui::ColorProvider* provider = widget->GetColorProvider()) {
      return *provider;
    }
  }
  if (tab) {
    if (content::WebContents* contents = tab->GetContents()) {
      return contents->GetColorProvider();
    }
  }
  if (model) {
    if (content::WebContents* active_contents = model->GetActiveWebContents()) {
      return active_contents->GetColorProvider();
    }
    if (!model->empty()) {
      if (content::WebContents* first_contents = model->GetWebContentsAt(0)) {
        return first_contents->GetColorProvider();
      }
    }
  }
  const ui::ColorProvider* fallback =
      ui::ColorProviderManager::Get().GetColorProviderFor(
          ui::NativeTheme::GetInstanceForNativeUi()->GetColorProviderKey(
              nullptr));
  CHECK(fallback);
  return *fallback;
}

float ResolveDeviceScaleFactor(BrowserWindowInterface* bwi,
                               const TabStripModel* model,
                               tabs::TabInterface* tab) {
  BrowserWindowInterface* const effective_bwi =
      bwi ? bwi : (tab ? tab->GetBrowserWindowInterface() : nullptr);
  if (views::Widget* widget =
          GetWidgetFromBrowserWindowInterface(effective_bwi)) {
    if (ui::Compositor* compositor = widget->GetCompositor()) {
      const float dsf = compositor->device_scale_factor();
      if (dsf > 0.0f) {
        return dsf;
      }
    }
  }
  if (effective_bwi && effective_bwi->GetWindow()) {
    if (gfx::NativeWindow native_window =
            effective_bwi->GetWindow()->GetNativeWindow()) {
      if (display::Screen* screen = display::Screen::Get()) {
        const float dsf = screen->GetDisplayNearestWindow(native_window)
                              .device_scale_factor();
        if (dsf > 0.0f) {
          return dsf;
        }
      }
    }
  }
  if (tab && tab->GetContents()) {
    if (content::RenderWidgetHostView* rwhv =
            tab->GetContents()->GetRenderWidgetHostView()) {
      const float dsf = rwhv->GetDeviceScaleFactor();
      if (dsf > 0.0f) {
        return dsf;
      }
    }
  }
  if (model && model->GetActiveWebContents()) {
    if (content::RenderWidgetHostView* rwhv =
            model->GetActiveWebContents()->GetRenderWidgetHostView()) {
      const float dsf = rwhv->GetDeviceScaleFactor();
      if (dsf > 0.0f) {
        return dsf;
      }
    }
  }
  if (model && !model->empty()) {
    if (content::WebContents* first_contents = model->GetWebContentsAt(0)) {
      if (content::RenderWidgetHostView* rwhv =
              first_contents->GetRenderWidgetHostView()) {
        const float dsf = rwhv->GetDeviceScaleFactor();
        if (dsf > 0.0f) {
          return dsf;
        }
      }
    }
  }
  return 1.0f;
}

tabs_api::mojom::TabFieldMaskPtr BuildTabFieldMask(TabChangeType type) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  // These mappings should match the signals dispatched from TabStripModel.
  // Note that kAll specifically excludes the other TabChangeTypes. It acts as
  // catch-all for the non granular updates.
  switch (type) {
    case TabChangeType::kAll:
      mask->title = true;
      mask->url = true;
      mask->favicon = true;
      mask->crashed_favicon = true;
      mask->alert_states = true;
      mask->is_detachable = true;
      mask->can_close = true;
      mask->is_blocked = true;
      mask->is_crashed = true;
      mask->needs_attention = true;
      mask->favicon_kind = true;
      mask->should_hide_throbber = true;
      mask->should_render_loading_title = true;
      mask->should_show_discard_status = true;
      mask->accessible_name = true;
      mask->last_active = true;
      break;
    case TabChangeType::kLoadingOnly:
      mask->network_state = true;
      mask->should_hide_throbber = true;
      mask->should_render_loading_title = true;
      mask->accessible_name = true;
      break;
    case TabChangeType::kResourceUsageOnly:
      mask->accessible_name = true;
      break;
  }
  return mask;
}

tabs_api::mojom::TabFieldMaskPtr BuildTabFieldMaskForSelection(bool active,
                                                               bool selected) {
  auto mask = tabs_api::mojom::TabFieldMask::New();
  mask->is_active = active;
  mask->is_selected = selected;
  return mask;
}

tabs_api::Tab BuildMojoTab(tabs::TabInterface* tab,
                           const ui::ColorProvider& color_provider,
                           const types::TabStates& states,
                           float device_scale_factor) {
  tabs_api::Tab result;
  TabUIHelper* tab_ui_helper = TabUIHelper::From(tab);
  CHECK(tab_ui_helper);

  result.id =
      tabs_api::NodeId(tabs_api::NodeId::Type::kContent,
                       base::NumberToString(tab->GetHandle().raw_value()));
  result.title = tab_ui_helper->GetTitle();
  const ui::ImageModel favicon_model = tab_ui_helper->GetFavicon();
  const bool is_non_default_favicon =
      !favicon_model.IsEmpty() && !favicon_model.IsImageGenerator();
  result.favicon = RasterizeThemedFavicon(
      tab_ui_helper, favicon_model, is_non_default_favicon, color_provider,
      states, device_scale_factor);
  result.url = tab_ui_helper->GetVisibleURL();
  result.network_state = tab_ui_helper->GetTabNetworkState();
  if (tabs::TabInterface* live_tab = tab->GetHandle().Get()) {
    if (tabs::TabAlertController* alert_controller =
            tabs::TabAlertController::From(live_tab)) {
      result.alert_states = alert_controller->GetAllActiveAlerts();
    }
  }

  result.is_active = states.is_active;
  result.is_selected = states.is_selected;
  result.is_detachable = states.is_detachable;
  result.can_close = states.can_close;
  result.is_blocked = tab->IsBlocked();
  result.is_crashed = tab_ui_helper->IsCrashed();
  if (result.is_crashed && ui::ResourceBundle::HasSharedInstance()) {
    const gfx::ImageSkia* sad_favicon =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            IDR_CRASH_SAD_FAVICON);
    if (sad_favicon && !sad_favicon->isNull()) {
      result.crashed_favicon = RasterizeImageAtScale(
          tabs::ThemeFaviconForTab(*sad_favicon, color_provider),
          device_scale_factor);
    }
  }
  result.needs_attention = tab_ui_helper->needs_attention();
  const bool should_display_favicon =
      tab->IsPinned() || tab_ui_helper->ShouldDisplayFavicon();
  result.favicon_kind = !should_display_favicon
                            ? FaviconKind::kHidden
                            : (is_non_default_favicon ? FaviconKind::kCustom
                                                      : FaviconKind::kDefault);
  result.should_hide_throbber = tab_ui_helper->ShouldHideThrobber();
  result.should_render_loading_title =
      tab_ui_helper->ShouldRenderLoadingTitle();
  result.should_show_discard_status = tab_ui_helper->ShouldShowDiscardStatus();

  result.glic_underline = states.glic_underline;

  result.accessible_name =
      tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true);

  if (content::WebContents* contents = tab->GetContents()) {
    result.last_active = std::max(contents->GetLastActiveTimeTicks(),
                                  contents->GetLastInteractionTimeTicks());
  }
  return result;
}

tabs_api::mojom::DataPtr BuildMojoTabCollectionData(
    tabs::TabCollectionHandle handle) {
  const tabs::TabCollection* collection = handle.Get();
  CHECK(collection);
  auto node_id = tabs_api::NodeId(
      tabs_api::NodeId::Type::kCollection,
      base::NumberToString(collection->GetHandle().raw_value()));
  switch (collection->type()) {
    case tabs::TabCollection::Type::TABSTRIP: {
      auto mojo_tab_strip = tabs_api::mojom::TabStrip::New();
      mojo_tab_strip->id = node_id;
      return tabs_api::mojom::Data::NewTabStrip(std::move(mojo_tab_strip));
    }
    case tabs::TabCollection::Type::PINNED: {
      auto mojo_pinned_tabs = tabs_api::mojom::PinnedTabs::New();
      mojo_pinned_tabs->id = node_id;
      return tabs_api::mojom::Data::NewPinnedTabs(std::move(mojo_pinned_tabs));
    }
    case tabs::TabCollection::Type::UNPINNED: {
      auto mojo_unpinned_tabs = tabs_api::mojom::UnpinnedTabs::New();
      mojo_unpinned_tabs->id = node_id;
      return tabs_api::mojom::Data::NewUnpinnedTabs(
          std::move(mojo_unpinned_tabs));
    }
    case tabs::TabCollection::Type::GROUP: {
      auto mojo_tab_group = tabs_api::mojom::TabGroup::New();
      mojo_tab_group->id = node_id;
      const tabs::TabGroupTabCollection* group_collection =
          static_cast<const tabs::TabGroupTabCollection*>(collection);
      const TabGroup* tab_group = group_collection->GetTabGroup();
      CHECK(tab_group);
      mojo_tab_group->data = *tab_group->visual_data();
      mojo_tab_group->is_ephemeral = tab_group->is_ephemeral();
      return tabs_api::mojom::Data::NewTabGroup(std::move(mojo_tab_group));
    }
    case tabs::TabCollection::Type::SPLIT: {
      auto mojo_split_tab = tabs_api::mojom::SplitTab::New();
      mojo_split_tab->id = node_id;
      const tabs::SplitTabCollection* split_collection =
          static_cast<const tabs::SplitTabCollection*>(collection);
      split_tabs::SplitTabData* split_data = split_collection->data();
      CHECK(split_data);
      split_tabs::SplitTabVisualData* visual_data = split_data->visual_data();
      CHECK(visual_data);
      mojo_split_tab->data = *visual_data;
      return tabs_api::mojom::Data::NewSplitTab(std::move(mojo_split_tab));
    }
  }
  NOTREACHED();
}

}  // namespace tabs_api::converters
