// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"

#include <string>
#include <string_view>

namespace blink {

AssociatedInterfaceRegistry::AssociatedInterfaceRegistry() = default;

AssociatedInterfaceRegistry::~AssociatedInterfaceRegistry() = default;

void AssociatedInterfaceRegistry::AddInterface(std::string_view name,
                                               const Binder& binder) {
  auto result = interfaces_.emplace(std::string(name), binder);
  DCHECK(result.second);
}

void AssociatedInterfaceRegistry::RemoveInterface(std::string_view name) {
  auto it = interfaces_.find(name);
  if (it != interfaces_.end()) {
    interfaces_.erase(it);
  }
}

bool AssociatedInterfaceRegistry::TryBindInterface(
    std::string_view name,
    mojo::ScopedInterfaceEndpointHandle* handle) {
  auto it = interfaces_.find(name);
  if (it == interfaces_.end()) {
    return false;
  }
  it->second.Run(std::move(*handle));
  return true;
}

base::WeakPtr<AssociatedInterfaceRegistry>
AssociatedInterfaceRegistry::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace blink
