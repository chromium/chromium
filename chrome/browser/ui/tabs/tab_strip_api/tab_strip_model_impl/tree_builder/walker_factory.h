// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_WALKER_FACTORY_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_WALKER_FACTORY_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/tab_collection_walker.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/tab_walker.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"

namespace ui {
class ColorProvider;
}

namespace tabs_api {

class MojoTreeBuilder;
class TabStripModelAdapter;

class WalkerFactory {
 public:
  // `model` must outlive this object. `adapter` and `color_provider` may be
  // nullptr; if non-null, they must outlive this object.
  WalkerFactory(const TabStripModel* model,
                base::PassKey<MojoTreeBuilder> pass_key,
                const TabStripModelAdapter* adapter = nullptr,
                const ui::ColorProvider* color_provider = nullptr,
                std::optional<float> device_scale_factor = std::nullopt);

  TabWalker WalkerForTab(tabs::TabInterface* tab) const;
  TabCollectionWalker WalkerForCollection(
      const tabs::TabCollection* collection) const;

 private:
  raw_ptr<const TabStripModel> model_;
  base::PassKey<MojoTreeBuilder> pass_key_;
  raw_ptr<const TabStripModelAdapter> adapter_;
  raw_ptr<const ui::ColorProvider> color_provider_;
  std::optional<float> device_scale_factor_;
};

}  // namespace tabs_api

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_WALKER_FACTORY_H_
