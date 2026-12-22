// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/tab_walker.h"

#include <optional>

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/browser_apis/tab_strip/adapters/tab_strip_model_adapter.h"

namespace tabs_api {

TabWalker::TabWalker(const TabStripModel* model,
                     tabs::TabInterface* tab,
                     const TabStripModelAdapter* adapter,
                     const ui::ColorProvider* color_provider,
                     std::optional<float> device_scale_factor)
    : model_(model),
      target_(tab),
      adapter_(adapter),
      color_provider_(color_provider),
      device_scale_factor_(device_scale_factor) {}

mojom::ContainerPtr TabWalker::Walk() {
  const auto idx = model_->GetIndexOfTab(target_);
  CHECK(idx != TabStripModel::kNoTab)
      << "tab disappeared while walking through the model";

  const tabs::TabHandle handle = target_->GetHandle();
  const ui::ColorProvider& provider =
      color_provider_
          ? *color_provider_
          : (adapter_
                 ? adapter_->GetColorProvider()
                 : converters::ResolveColorProvider(
                       target_->GetBrowserWindowInterface(), model_, target_));
  const float device_scale_factor =
      device_scale_factor_.has_value()
          ? *device_scale_factor_
          : (adapter_
                 ? adapter_->GetDeviceScaleFactor()
                 : converters::ResolveDeviceScaleFactor(
                       target_->GetBrowserWindowInterface(), model_, target_));
  const types::TabStates states =
      adapter_ ? adapter_->GetTabStates(handle)
               : types::TabStates{
                     .is_active = target_->IsActivated(),
                     .is_selected = target_->IsSelected(),
                 };
  Tab mojo_tab =
      converters::BuildMojoTab(target_, provider, states, device_scale_factor);
  auto node = tabs_api::mojom::Container::New();
  node->data = mojom::Data::NewTab(std::move(mojo_tab));
  return node;
}

}  // namespace tabs_api
