// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_STANDARD_MANAGEMENT_POLICY_PROVIDER_H_
#define CHROME_BROWSER_EXTENSIONS_STANDARD_MANAGEMENT_POLICY_PROVIDER_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/management_policy.h"
#include "extensions/buildflags/buildflags.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

class Extension;
class ExtensionManagement;

// The standard management policy provider, which takes into account the
// extension block/allowlists and admin block/allowlists.
class StandardManagementPolicyProvider : public ManagementPolicy::Provider {
 public:
  explicit StandardManagementPolicyProvider(ExtensionManagement* settings,
                                            Profile* profile);
  ~StandardManagementPolicyProvider() override;

  // ManagementPolicy::Provider implementation.
  std::string GetDebugPolicyProviderName() const override;
  bool UserMayLoad(const Extension* extension,
                   std::u16string* error) const override;
  void UserMayInstall(scoped_refptr<const Extension> extension,
                      base::OnceCallback<void(ManagementPolicy::Decision)>
                          callback) const override;
  bool UserMayModifySettings(const Extension* extension,
                             std::u16string* error) const override;
  bool ExtensionMayModifySettings(const Extension* source_extension,
                                  const Extension* extension,
                                  std::u16string* error) const override;
  bool MustRemainEnabled(const Extension* extension,
                         std::u16string* error) const override;
  bool MustRemainDisabled(const Extension* extension,
                          disable_reason::DisableReason* reason) const override;
  bool MustRemainInstalled(const Extension* extension,
                           std::u16string* error) const override;
  bool ShouldForceUninstall(const Extension* extension,
                            std::u16string* error) const override;
  bool MustRemainIsolatedModeEnabled(const Extension* extension,
                                     std::u16string* error) const override;
  bool MustRemainIsolatedModeDisabled(const Extension* extension,
                                      std::u16string* error) const override;

 private:
  std::u16string GetLoadErrorMessage(
      const extensions::Extension* extension) const;

  raw_ptr<Profile> profile_;
  raw_ptr<ExtensionManagement> settings_;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_STANDARD_MANAGEMENT_POLICY_PROVIDER_H_
