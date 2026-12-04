// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_SCRIPT_TOOL_REJECTION_HANDLER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_SCRIPT_TOOL_REJECTION_HANDLER_H_

#include "base/containers/span.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"

class Profile;

namespace glic {

// Validates, deduplicates, and surfaces WebMCP script tool rejections reported
// by the Glic web client to the target documents within `profile`.
void ReportScriptToolRejections(
    const Profile& profile,
    base::span<const mojom::ScriptToolRejectionPtr> rejections);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_SCRIPT_TOOL_REJECTION_HANDLER_H_
