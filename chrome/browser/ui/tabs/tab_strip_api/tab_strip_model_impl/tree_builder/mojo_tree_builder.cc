// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/mojo_tree_builder.h"

#include "base/check.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/walker_factory.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"

namespace tabs_api {

MojoTreeBuilder::MojoTreeBuilder(const TabStripModel* model,
                                 std::string window_id)
    : model_(model), window_id_(std::move(window_id)) {}

mojom::ContainerPtr MojoTreeBuilder::Build(
    tabs::TabCollection::Handle collection_root) const {
  auto window_container = mojom::Container::New();
  auto window_data = mojom::Window::New();

  window_data->id = NodeId::FromWindowId(window_id_);
  window_container->data = mojom::Data::NewWindow(std::move(window_data));

  window_container->children.emplace_back(BuildSubtree(collection_root));

  return window_container;
}

mojom::ContainerPtr MojoTreeBuilder::BuildSubtree(
    tabs::TabCollection::Handle collection_root) const {
  const tabs::TabCollection* collection = collection_root.Get();
  CHECK(collection);
  auto factory = WalkerFactory(model_, base::PassKey<MojoTreeBuilder>());
  return factory.WalkerForCollection(collection).Walk();
}

}  // namespace tabs_api
