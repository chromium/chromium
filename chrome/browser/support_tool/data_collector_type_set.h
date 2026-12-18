// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_TYPE_SET_H_
#define CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_TYPE_SET_H_

#include "base/containers/enum_set.h"
#include "chrome/browser/support_tool/data_collection_module.pb.h"

namespace support_tool {

// Note: `DataCollectorType` has reserved gaps (9, 10, 21), so avoid
// `DataCollectorTypeSet::All()` and validate untrusted integers with
// `DataCollectorType_IsValid()` before calling `Put()`.
using DataCollectorTypeSet = base::
    EnumSet<DataCollectorType, DataCollectorType_MIN, DataCollectorType_MAX>;

}  // namespace support_tool

#endif  // CHROME_BROWSER_SUPPORT_TOOL_DATA_COLLECTOR_TYPE_SET_H_
