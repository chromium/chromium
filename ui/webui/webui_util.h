// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_WEBUI_WEBUI_UTIL_H_
#define UI_WEBUI_WEBUI_UTIL_H_

#include "base/containers/span.h"
#include "build/build_config.h"
#include "ui/base/webui/resource_path.h"

namespace content {
class WebUIDataSource;
}

namespace webui {

inline constexpr char kDefaultTrustedTypesPolicies[] =
    "trusted-types parse-html-subset sanitize-inner-html static-types "
    // Add TrustedTypes policies for cr-lottie.
    "lottie-worker-script-loader "
    // Add TrustedTypes policies used during tests.
    "webui-test-script webui-test-html "
    // Add TrustedTypes policies necessary for using Polymer.
    "polymer-html-literal polymer-template-event-attribute-policy "
    // Add TrustedTypes policies necessary for using Desktop's Lit bundle.
    "lit-html-desktop";

// Performs common setup steps for a |source| using JS modules: optionally
// enabling i18n string replacements in JS (when |enable_replace_i18n_in_js| is
// true), adding test resources, and configuring script-src CSP headers to allow
// tests to work.
// UIs that don't have a dedicated grd file should generally use this utility.
void SetJSModuleDefaults(content::WebUIDataSource* source,
                         bool enable_replace_i18n_in_js = true);

// Calls SetJSModuleDefaults(), and additionally adds all resources in the
// resource map to |source| and sets |default_resource| as the default resource.
// UIs that have a dedicated grd file should generally use this utility.
void SetupWebUIDataSource(content::WebUIDataSource* source,
                          base::span<const ResourcePath> resources,
                          int default_resource,
                          bool enable_replace_i18n_in_js = true);

// Enables the 'trusted-types' CSP for the given WebUIDataSource. This is the
// default behavior when calling SetupWebUIDataSource().
void EnableTrustedTypesCSP(content::WebUIDataSource* source);

// Computes the SHA-256 CSP hash of the inline `<script type="importmap">` tag
// in `html_resource_id` (if present) and overrides `ScriptSrc` on `source` to
// include `'sha256-<base64>'` alongside the default `script-src` sources.
// Called automatically by `SetupWebUIDataSource()` for `default_resource`.
// Note: Calling `source->OverrideContentSecurityPolicy()` for `ScriptSrc`
// after `SetupWebUIDataSource()` or `EnableImportMapCSP()` will overwrite the
// `script-src` directive and drop the import map hash.
void EnableImportMapCSP(content::WebUIDataSource* source, int html_resource_id);

// Adds string for |id| to |source| and removes & from the string to allow for
// reuse of generic strings.
void AddLocalizedString(content::WebUIDataSource* source,
                        const std::string& message,
                        int id);

}  // namespace webui

#endif  // UI_WEBUI_WEBUI_UTIL_H_
