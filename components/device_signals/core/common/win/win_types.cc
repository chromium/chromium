// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/device_signals/core/common/win/win_types.h"

#include "base/values.h"

namespace device_signals {

bool AvProduct::operator==(const AvProduct& other) const = default;

base::Value AvProduct::ToValue() const {
  base::DictValue values;
  values.Set("displayName", display_name);
  values.Set("state", static_cast<int>(state));
  return base::Value(std::move(values));
}

bool InstalledHotfix::operator==(const InstalledHotfix& other) const = default;

base::Value InstalledHotfix::ToValue() const {
  base::DictValue values;
  values.Set("hotfixId", hotfix_id);
  return base::Value(std::move(values));
}

}  // namespace device_signals
