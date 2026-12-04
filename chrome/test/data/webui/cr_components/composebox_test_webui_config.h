// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_DATA_WEBUI_CR_COMPONENTS_COMPOSEBOX_TEST_WEBUI_CONFIG_H_
#define CHROME_TEST_DATA_WEBUI_CR_COMPONENTS_COMPOSEBOX_TEST_WEBUI_CONFIG_H_

namespace content {
class ScopedWebUIConfigRegistration;
}

// Registers a chrome://webui-test `WebUIConfig` configured with the localized
// strings, flags, and Trusted Types CSP needed by composebox WebUI tests.
content::ScopedWebUIConfigRegistration RegisterComposeboxTestConfig();

#endif  // CHROME_TEST_DATA_WEBUI_CR_COMPONENTS_COMPOSEBOX_TEST_WEBUI_CONFIG_H_
