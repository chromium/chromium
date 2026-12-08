// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/example_descriptor.h"

#include <utility>

#include "ui/base/l10n/l10n_util.h"

namespace views::examples {

ExampleTitle::ExampleTitle(int title_id) : title_(title_id) {}

ExampleTitle::ExampleTitle(std::string title) : title_(std::move(title)) {}

ExampleTitle::ExampleTitle(const ExampleTitle&) = default;

ExampleTitle& ExampleTitle::operator=(const ExampleTitle&) = default;

ExampleTitle::ExampleTitle(ExampleTitle&&) noexcept = default;

ExampleTitle& ExampleTitle::operator=(ExampleTitle&&) noexcept = default;

ExampleTitle::~ExampleTitle() = default;

std::string ExampleTitle::Get() const {
  if (const int* title_id = std::get_if<int>(&title_)) {
    return l10n_util::GetStringUTF8(*title_id);
  }
  return std::get<std::string>(title_);
}

ExampleDescriptor::ExampleDescriptor(ExampleTitle title, CreateFn create_fn)
    : title(std::move(title)), create_fn(std::move(create_fn)) {}

ExampleDescriptor::ExampleDescriptor(const ExampleDescriptor&) = default;

ExampleDescriptor& ExampleDescriptor::operator=(const ExampleDescriptor&) =
    default;

ExampleDescriptor::ExampleDescriptor(ExampleDescriptor&&) noexcept = default;

ExampleDescriptor& ExampleDescriptor::operator=(ExampleDescriptor&&) noexcept =
    default;

ExampleDescriptor::~ExampleDescriptor() = default;

}  // namespace views::examples
