// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/element_tracker_android.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/types/pass_key.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/tracked_element_android.h"
#include "ui/gfx/geometry/rect.h"

namespace ui {

namespace internal {
ElementTrackerAndroidProxy::ElementTrackerAndroidProxy() = default;
ElementTrackerAndroidProxy::~ElementTrackerAndroidProxy() = default;
}  // namespace internal

namespace {

ElementTrackerAndroid& GetElementTrackerAndroidInstance() {
  static base::NoDestructor<ElementTrackerAndroid> the_instance;
  return *the_instance;
}

}  // namespace

struct ElementTrackerAndroid::ElementDataAndroid {
  std::map<std::string, std::unique_ptr<TrackedElementAndroid>> elements;
};

// static
ElementTrackerAndroid* ElementTrackerAndroid::GetInstance() {
  return &GetElementTrackerAndroidInstance();
}

TrackedElementAndroid* ElementTrackerAndroid::GetUniqueElement(
    ui::ElementIdentifier id,
    ui::ElementContext context,
    std::optional<std::string> secondary_id,
    bool require_visible) {
  TrackedElementAndroid* el = nullptr;
  if (secondary_id) {
    if ((el = GetElement(id, *secondary_id))) {
      if (require_visible && !el->visible()) {
        el = nullptr;
      } else if (el->context() != context) {
        el = nullptr;
      }
    }
  } else {
    if (auto* const data = base::FindOrNull(element_data_, id)) {
      for (auto& [_, ptr] : data->elements) {
        if (ptr->context() == context && (!require_visible || ptr->visible())) {
          CHECK(!el);
          el = ptr.get();
        }
      }
    }
  }
  return el;
}

TrackedElementAndroid* ElementTrackerAndroid::GetFirstMatchingElement(
    ui::ElementIdentifier id,
    ui::ElementContext context,
    bool require_visible) {
  TrackedElementAndroid* el = nullptr;
  if (auto* const data = base::FindOrNull(element_data_, id)) {
    for (auto& [_, ptr] : data->elements) {
      if (ptr->context() == context && (!require_visible || ptr->visible())) {
        el = ptr.get();
        break;
      }
    }
  }
  return el;
}

TrackedElementAndroid*
ElementTrackerAndroid::GetFirstMatchingElementInAnyContext(
    ui::ElementIdentifier id,
    bool require_visible) {
  TrackedElementAndroid* el = nullptr;
  if (auto* const data = base::FindOrNull(element_data_, id)) {
    for (auto& [_, ptr] : data->elements) {
      if (!require_visible || ptr->visible()) {
        el = ptr.get();
        break;
      }
    }
  }
  return el;
}

std::vector<TrackedElementAndroid*>
ElementTrackerAndroid::GetAllMatchingElements(ui::ElementIdentifier id,
                                              ui::ElementContext context,
                                              bool require_visible) {
  std::vector<TrackedElementAndroid*> elements;
  if (auto* const data = base::FindOrNull(element_data_, id)) {
    for (auto& [_, ptr] : data->elements) {
      if (ptr->context() == context && (!require_visible || ptr->visible())) {
        elements.push_back(ptr.get());
      }
    }
  }
  return elements;
}

std::vector<TrackedElementAndroid*>
ElementTrackerAndroid::GetAllMatchingElementsInAnyContext(
    ui::ElementIdentifier id,
    bool require_visible) {
  std::vector<TrackedElementAndroid*> elements;
  if (auto* const data = base::FindOrNull(element_data_, id)) {
    for (auto& [_, ptr] : data->elements) {
      if (!require_visible || ptr->visible()) {
        elements.push_back(ptr.get());
      }
    }
  }
  return elements;
}

ElementTrackerAndroid::ScopedDelegateHandle
ElementTrackerAndroid::SetProxyForTesting(
    internal::ElementTrackerAndroidProxy& proxy) {
  CHECK_EQ(nullptr, proxy_);
  proxy_ = &proxy;
  proxy_->set_delegate(this);
  return ScopedDelegateHandle(base::BindOnce(
      [](ElementTrackerAndroid* tracker) {
        tracker->proxy_->set_delegate(nullptr);
        tracker->proxy_ = nullptr;
        tracker->element_data_.clear();
      },
      base::Unretained(this)));
}

base::ScopedClosureRunner
ElementTrackerAndroid::ForceElementVisibilityForTesting(
    ui::ElementIdentifier id) {
  CHECK_NE(nullptr, proxy_);
  return proxy_->ForceElementVisibilityForTesting(id);  // IN-TEST
}

ElementTrackerAndroid::ElementTrackerAndroid() = default;
ElementTrackerAndroid::~ElementTrackerAndroid() = default;

void ElementTrackerAndroid::InstallProxy(
    base::PassKey<ElementTrackerAndroidJniProxy>,
    internal::ElementTrackerAndroidProxy* proxy) {
  CHECK_EQ(nullptr, proxy_);
  proxy_ = proxy;
  proxy_->set_delegate(this);
}

ui::ElementContext ElementTrackerAndroid::GetDefaultContextForTesting() const {
  CHECK(proxy_);
  return proxy_->GetDefaultContextForTesting();  // IN-TEST
}

bool ElementTrackerAndroid::ClickElementForTesting(TrackedElementAndroid* el) {
  CHECK(proxy_);
  CHECK(el);
  return proxy_->ClickElementForTesting(  // IN-TEST
      el->identifier(), el->GetSecondaryIdentifier());
}

void ElementTrackerAndroid::OnElementRegistered(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    ui::ElementContext context,
    bool initially_visible) {
  CHECK(native_identifier);
  CHECK(!secondary_identifier.empty());
  CHECK(context);
  auto& data = GetOrCreateData(native_identifier);
  auto result = data.elements.emplace(
      secondary_identifier,
      base::WrapUnique(new TrackedElementAndroid(native_identifier, context,
                                                 secondary_identifier)));
  CHECK(result.second);
  result.first->second->SetVisible(initially_visible);
}

void ElementTrackerAndroid::OnElementUnregistered(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  auto it = element_data_.find(native_identifier);
  CHECK(it != element_data_.end());
  auto it2 = it->second.elements.find(std::string(secondary_identifier));
  CHECK(it2 != it->second.elements.end());
  it->second.elements.erase(it2);
  if (it->second.elements.empty()) {
    element_data_.erase(it);
  }
}

void ElementTrackerAndroid::OnElementVisibilityChanged(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    bool visible) {
  auto* const el = GetElement(native_identifier, secondary_identifier);
  CHECK_NE(nullptr, el);
  el->SetVisible(visible);
}

void ElementTrackerAndroid::OnElementActivated(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  auto* const el = GetElement(native_identifier, secondary_identifier);
  CHECK_NE(nullptr, el);
  ElementTracker::GetFrameworkDelegate()->NotifyElementActivated(el);
}

void ElementTrackerAndroid::OnCustomEvent(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier,
    ui::CustomElementEventType event) {
  auto* const el = GetElement(native_identifier, secondary_identifier);
  CHECK_NE(nullptr, el);
  ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(el, event);
}

ElementTrackerAndroid::ElementDataAndroid&
ElementTrackerAndroid::GetOrCreateData(ui::ElementIdentifier id) {
  ElementDataAndroid* data = base::FindOrNull(element_data_, id);
  if (!data) {
    data = &element_data_.emplace(id, ElementDataAndroid()).first->second;
  }
  return *data;
}

TrackedElementAndroid* ElementTrackerAndroid::GetElement(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  auto it = element_data_.find(native_identifier);
  if (it == element_data_.end()) {
    return nullptr;
  }
  auto it2 = it->second.elements.find(std::string(secondary_identifier));
  if (it2 == it->second.elements.end()) {
    return nullptr;
  }
  return it2->second.get();
}

gfx::Rect ElementTrackerAndroid::GetScreenBounds(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) const {
  CHECK(proxy_);
  return proxy_->GetScreenBounds(native_identifier, secondary_identifier);
}

}  // namespace ui
