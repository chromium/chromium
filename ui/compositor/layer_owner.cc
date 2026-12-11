// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/compositor/layer_owner.h"

#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_observer.h"

namespace ui {

LayerOwner::LayerOwner() = default;

LayerOwner::LayerOwner(std::unique_ptr<Layer> layer) {
  if (layer)
    SetLayer(std::move(layer));
}

LayerOwner::~LayerOwner() {
  CHECK(!recreating_layer_);
}

void LayerOwner::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void LayerOwner::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void LayerOwner::SetLayer(std::unique_ptr<Layer> layer) {
  CHECK(!OwnsLayer(), base::NotFatalUntil::M163);
  layer_owner_ = std::move(layer);
  layer_ = layer_owner_.get();
  layer_->owner_ = this;
}

std::unique_ptr<Layer> LayerOwner::AcquireLayer() {
  if (layer_owner_)
    layer_owner_->owner_ = nullptr;
  return std::move(layer_owner_);
}

std::unique_ptr<Layer> LayerOwner::ReleaseLayer() {
  layer_ = nullptr;
  return AcquireLayer();
}

void LayerOwner::Reset(std::unique_ptr<Layer> layer) {
  ReleaseLayer();
  SetLayer(std::move(layer));
}

std::unique_ptr<Layer> LayerOwner::RecreateLayer() {
  CHECK(!recreating_layer_);
  base::AutoReset<bool> auto_reset(&recreating_layer_, true);

  std::unique_ptr<ui::Layer> old_layer(AcquireLayer());
  if (!old_layer) {
    return old_layer;
  }

  // Ban deleting `old_layer` (e.g., in OnLayerRecreated) while owned here.
  Layer::ScopedDeleteBlocker old_layer_blocker(old_layer.get());

  LayerDelegate* old_delegate = old_layer->delegate();
  old_layer->set_delegate(nullptr);

  SetLayer(old_layer->Clone());
  // Ban deleting `layer_` from child-migration or OnLayerRecreated callbacks.
  Layer::ScopedDeleteBlocker new_layer_blocker(layer_);

  if (old_layer->parent()) {
    // Install new layer as a sibling of the old layer, stacked below it.
    old_layer->parent()->Add(layer_);
    old_layer->parent()->StackBelow(layer_, old_layer.get());
  } else if (old_layer->GetCompositor()) {
    // If old_layer was the layer tree root then we need to move the Compositor
    // over to the new root.
    old_layer->GetCompositor()->SetRootLayer(layer_);
  }

  // Migrate all the child layers over to the new layer. Copy the list because
  // the items are removed during iteration.
  if (!old_layer->children().empty()) {
    std::vector<raw_ptr<ui::Layer, DanglingUntriaged>> children_copy =
        old_layer->children();
    // Ban deleting migrating children from animation or scale-factor callbacks
    // triggered by `layer_->Add(child)`.
    Layer::ScopedDeleteBlocker children_blocker(children_copy);
    for (ui::Layer* child : children_copy) {
      layer_->Add(child);
    }
  }

  // Install the delegate last so that the delegate isn't notified as we copy
  // state to the new layer.
  layer_->set_delegate(old_delegate);

  old_layer->observer_list_.Notify(&LayerObserver::OnLayerRecreated,
                                   old_layer.get(), layer_.get());
  observers_.Notify(&Observer::OnLayerRecreated, old_layer.get());

  return old_layer;
}

void LayerOwner::DestroyLayer() {
  layer_ = nullptr;
  layer_owner_.reset();
}

bool LayerOwner::OwnsLayer() const {
  return !!layer_owner_;
}

}  // namespace ui
