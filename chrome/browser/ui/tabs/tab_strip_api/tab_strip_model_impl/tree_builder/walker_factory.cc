// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/walker_factory.h"

#include <optional>

#include "chrome/browser/ui/tabs/tab_strip_model.h"

namespace tabs_api {

WalkerFactory::WalkerFactory(const TabStripModel* model,
                             base::PassKey<MojoTreeBuilder> pass_key,
                             const TabStripModelAdapter* adapter,
                             const ui::ColorProvider* color_provider,
                             std::optional<float> device_scale_factor)
    : model_(model),
      pass_key_(pass_key),
      adapter_(adapter),
      color_provider_(color_provider),
      device_scale_factor_(device_scale_factor) {}

TabWalker WalkerFactory::WalkerForTab(tabs::TabInterface* tab) const {
  return TabWalker(model_, tab, adapter_, color_provider_,
                   device_scale_factor_);
}

TabCollectionWalker WalkerFactory::WalkerForCollection(
    const tabs::TabCollection* collection) const {
  return TabCollectionWalker(this, pass_key_, collection);
}

}  // namespace tabs_api
