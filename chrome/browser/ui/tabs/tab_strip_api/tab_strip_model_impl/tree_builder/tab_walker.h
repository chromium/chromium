// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_TAB_WALKER_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_TAB_WALKER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"

namespace ui {
class ColorProvider;
}

namespace tabs_api {

class TabStripModelAdapter;

class TabWalker {
 public:
  // `model` and `tab` must outlive this object. `adapter` and `color_provider`
  // may be nullptr; if non-null, they must outlive this object.
  TabWalker(const TabStripModel* model,
            tabs::TabInterface* tab,
            const TabStripModelAdapter* adapter = nullptr,
            const ui::ColorProvider* color_provider = nullptr,
            std::optional<float> device_scale_factor = std::nullopt);

  mojom::ContainerPtr Walk();

 private:
  raw_ptr<const TabStripModel> model_;
  raw_ptr<tabs::TabInterface> target_;
  raw_ptr<const TabStripModelAdapter> adapter_;
  raw_ptr<const ui::ColorProvider> color_provider_;
  std::optional<float> device_scale_factor_;
};

}  // namespace tabs_api

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_TAB_WALKER_H_
