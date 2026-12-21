// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/system_web_apps/types/system_web_app_data.h"

namespace ash {

base::Value SystemWebAppData::AsDebugValue() const {
  return base::Value(base::DictValue().Set("system_app_type",
                                           static_cast<int>(system_app_type)));
}

bool operator==(const SystemWebAppData& data1,
                const SystemWebAppData& data2) = default;

}  // namespace ash
