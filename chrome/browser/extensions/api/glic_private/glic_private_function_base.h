// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_FUNCTION_BASE_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_FUNCTION_BASE_H_

#include <string>

#include "extensions/browser/extension_function.h"

namespace extensions {

class GlicPrivateFunction : public ExtensionFunction {
 public:
  GlicPrivateFunction();
  GlicPrivateFunction(const GlicPrivateFunction&) = delete;
  GlicPrivateFunction& operator=(const GlicPrivateFunction&) = delete;

 protected:
  ~GlicPrivateFunction() override;

  // Whether this function may be invoked from the Glic component extension's
  // `tab_picker.html` subframe. Defaults to `false` so existing and future
  // `glicPrivate` functions fail closed to service-worker-only execution unless
  // explicitly opted in.
  virtual bool AllowsTabPickerSubframe() const;

  // ExtensionFunction:
  bool PreRunValidation(std::string* error) override;
};

class GlicPrivateTabSharingFeatureFunction : public GlicPrivateFunction {
 public:
  GlicPrivateTabSharingFeatureFunction();
  GlicPrivateTabSharingFeatureFunction(
      const GlicPrivateTabSharingFeatureFunction&) = delete;
  GlicPrivateTabSharingFeatureFunction& operator=(
      const GlicPrivateTabSharingFeatureFunction&) = delete;

 protected:
  ~GlicPrivateTabSharingFeatureFunction() override;

  // ExtensionFunction:
  bool PreRunValidation(std::string* error) override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_FUNCTION_BASE_H_
