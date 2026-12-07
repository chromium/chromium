// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/content_settings_observer.h"

namespace content_settings {

void Observer::OnContentSettingChanged(
    const ContentSettingsPattern& primary_pattern,
    const ContentSettingsPattern& secondary_pattern,
    ContentSettingsTypeSet content_type_set) {
  OnContentSettingChanged(primary_pattern, secondary_pattern,
                          content_type_set.GetTypeOrDefault());
}

}  // namespace content_settings
