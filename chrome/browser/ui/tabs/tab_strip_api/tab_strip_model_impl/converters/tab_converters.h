// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_TAB_CONVERTERS_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_TAB_CONVERTERS_H_

#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/browser_apis/tab_strip/types/tab_states.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "ui/color/color_provider.h"

class BrowserWindowInterface;
class TabStripModel;

namespace tabs_api::converters {

// Returns true if `tab` is eligible for a per-tab Glic / contextual-task /
// dictation underline (which also suppresses Glic/AI alert icons on the tab).
bool IsTabUnderlineEligible(tabs::TabInterface* tab);

// Computes the model-derived TabStates for `tab`, including SplitTab foreground
// vs active (focused) state, pinned home tab, detachability, and closability.
types::TabStates ComputeTabStates(const TabStripModel* model,
                                  tabs::TabInterface* tab,
                                  BrowserWindowInterface* bwi = nullptr,
                                  TabUnderlineState glic_underline = {});

// Resolves the ColorProvider from `bwi`'s Widget (falling back to `tab`
// WebContents, `model`'s active or first WebContents, and finally
// ColorProviderManager so this never crashes on an empty tab strip). `bwi`,
// `model`, and `tab` may all be nullptr.
const ui::ColorProvider& ResolveColorProvider(
    BrowserWindowInterface* bwi,
    const TabStripModel* model,
    tabs::TabInterface* tab = nullptr);

// Resolves the compositor device scale factor from `bwi`'s Widget (falling back
// to display::Screen, `tab`'s RenderWidgetHostView, `model`'s active or first
// WebContents' RenderWidgetHostView, and finally 1.0f). `bwi`, `model`, and
// `tab` may all be nullptr.
float ResolveDeviceScaleFactor(BrowserWindowInterface* bwi,
                               const TabStripModel* model,
                               tabs::TabInterface* tab = nullptr);

tabs_api::Tab BuildMojoTab(tabs::TabInterface* tab,
                           const ui::ColorProvider& color_provider,
                           const types::TabStates& states,
                           float device_scale_factor = 1.0f);

// Builds a mojom::DataPtr based off a TabCollection.
// Note: Handle must be valid and point to a live TabCollection. There is a
// CHECK to enforce that precondition.
tabs_api::mojom::DataPtr BuildMojoTabCollectionData(
    tabs::TabCollectionHandle handle);

// Builds a field mask based on the internal TabChangeType.
tabs_api::mojom::TabFieldMaskPtr BuildTabFieldMask(TabChangeType type);

// Builds a field mask specifically for active (focused) or selection changes.
tabs_api::mojom::TabFieldMaskPtr BuildTabFieldMaskForSelection(bool active,
                                                               bool selected);

}  // namespace tabs_api::converters

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_CONVERTERS_TAB_CONVERTERS_H_
