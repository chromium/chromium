// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_MOJO_TREE_BUILDER_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_MOJO_TREE_BUILDER_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/tabs/public/tab_collection.h"

namespace tabs_api {

class TabStripModelAdapter;

class MojoTreeBuilder {
 public:
  // `model` must outlive this object. `adapter` may be nullptr; if non-null,
  // it must outlive this object.
  explicit MojoTreeBuilder(const TabStripModel* model,
                           std::string window_id,
                           const TabStripModelAdapter* adapter = nullptr);
  MojoTreeBuilder(const MojoTreeBuilder&&) = delete;
  MojoTreeBuilder& operator=(const MojoTreeBuilder&) = delete;
  ~MojoTreeBuilder() = default;

  // Builds the full window-rooted tree wrapping `root` in a Data::Window
  // container.
  mojom::ContainerPtr Build(tabs::TabCollection::Handle root) const;

  // Builds the subtree rooted directly at `collection_root` without wrapping it
  // in a Data::Window container (used when inserting a detached collection).
  mojom::ContainerPtr BuildSubtree(
      tabs::TabCollection::Handle collection_root) const;

 private:
  const raw_ptr<const TabStripModel> model_;
  const std::string window_id_;
  const raw_ptr<const TabStripModelAdapter> adapter_;
};

}  // namespace tabs_api

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TREE_BUILDER_MOJO_TREE_BUILDER_H_
