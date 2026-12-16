// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/ax_style_data.h"

namespace ui {

AXStyleData::AXStyleData() = default;
AXStyleData::AXStyleData(AXStyleData&&) = default;

AXStyleData::~AXStyleData() = default;

AXStyleData& AXStyleData::operator=(AXStyleData&&) = default;

}  // namespace ui
