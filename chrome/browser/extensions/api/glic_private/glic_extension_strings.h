// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_STRINGS_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_STRINGS_H_

#include "base/values.h"

namespace extensions {

// Returns localized `$i18n{...}` template replacement strings (plus WebUI
// locale/textdirection defaults) for the Glic component extension.
base::DictValue GetGlicExtensionStrings();

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_EXTENSION_STRINGS_H_
