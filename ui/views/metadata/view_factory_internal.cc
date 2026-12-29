// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/metadata/view_factory_internal.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/view.h"

namespace views::internal {

namespace {

// Runs `fn` with the view's `ViewAccessibility` when the view is built.
template <typename Fn>
class ViewAccessibilitySetter : public PropertySetterBase {
 public:
  explicit ViewAccessibilitySetter(Fn fn) : fn_(std::move(fn)) {}
  ViewAccessibilitySetter(const ViewAccessibilitySetter&) = delete;
  ViewAccessibilitySetter& operator=(const ViewAccessibilitySetter&) = delete;
  ~ViewAccessibilitySetter() override = default;

  void SetProperty(View* view) override {
    std::move(fn_)(view->GetViewAccessibility());
  }

 private:
  Fn fn_;
};

template <typename Fn>
std::unique_ptr<PropertySetterBase> MakeViewAccessibilitySetter(Fn fn) {
  return std::make_unique<ViewAccessibilitySetter<Fn>>(std::move(fn));
}

}  // namespace

std::unique_ptr<PropertySetterBase> MakeAccessibleNameSetter(
    std::u16string name) {
  return MakeViewAccessibilitySetter(
      [name = std::move(name)](ViewAccessibility& accessibility) mutable {
        accessibility.SetName(std::move(name));
      });
}

std::unique_ptr<PropertySetterBase> MakeAccessibleNameSetter(
    std::u16string name,
    ax::mojom::NameFrom name_from) {
  return MakeViewAccessibilitySetter(
      [name = std::move(name),
       name_from](ViewAccessibility& accessibility) mutable {
        accessibility.SetName(std::move(name), name_from);
      });
}

std::unique_ptr<PropertySetterBase> MakeAccessibleNameSetter(
    View* naming_view) {
  CHECK(naming_view);
  return MakeViewAccessibilitySetter(
      [naming_view](ViewAccessibility& accessibility) {
        accessibility.SetName(*naming_view);
      });
}

std::unique_ptr<PropertySetterBase> MakeAccessibleDescriptionSetter(
    std::u16string description) {
  return MakeViewAccessibilitySetter(
      [description = std::move(description)](ViewAccessibility& accessibility) {
        accessibility.SetDescription(description);
      });
}

std::unique_ptr<PropertySetterBase> MakeAccessibleRoleSetter(
    ax::mojom::Role role) {
  return MakeViewAccessibilitySetter([role](ViewAccessibility& accessibility) {
    accessibility.SetRole(role);
  });
}

ViewBuilderCore::ViewBuilderCore() = default;

ViewBuilderCore::ViewBuilderCore(ViewBuilderCore&&) = default;

ViewBuilderCore::~ViewBuilderCore() = default;

ViewBuilderCore& ViewBuilderCore::operator=(ViewBuilderCore&&) = default;

std::unique_ptr<View> ViewBuilderCore::Build() && {
  return DoBuild();
}

void ViewBuilderCore::AddPropertySetter(
    std::unique_ptr<PropertySetterBase> setter) {
  property_list_.push_back(std::move(setter));
}

void ViewBuilderCore::CreateChildren(View* parent) {
  for (auto& builder : children_) {
    if (builder.second) {
      parent->AddChildViewAt(builder.first->DoBuild(), builder.second.value());
    } else {
      parent->AddChildView(builder.first->DoBuild());
    }
  }
}

void ViewBuilderCore::SetProperties(View* view) {
  for (auto& property : property_list_) {
    property->SetProperty(view);
  }
}

}  // namespace views::internal
