// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_API_BUBBLE_HELPERS_H_
#define CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_API_BUBBLE_HELPERS_H_

#include <memory>

#include "base/auto_reset.h"

struct AutocompleteMatch;
class BrowserWindowInterface;
class ExtensionSettingsOverriddenDialog;
class PrefRegistrySimple;
class Profile;

namespace content {
class WebContents;
}

namespace extensions {

extern const char kNtpOverridingExtensionAcknowledged[];

// Sets whether the NTP post-install UI is enabled for testing purposes.
// TODO(devlin): This would be cooler as a base::AutoReset<>.
void SetNtpPostInstallUiEnabledForTesting(bool enabled);

// Testing-only method to configure if existing NTP extensions are
// auto-acknowledged.
base::AutoReset<bool> SetAcknowledgeExistingNtpExtensionsForTesting(
    bool should_acknowledge);

// Registers prefs related to the settings overridden UI.
void RegisterSettingsOverriddenUiPrefs(PrefRegistrySimple* registry);

// Iterates over existing NTP-overriding extensions installed in the given
// `profile` and marks them as acknowledged. Stores a preference indicating
// the action was completed. Subsequent calls will *not* acknowledge more
// extensions. This is needed to avoid prompting users with existing
// extensions when we expand the warning to new platforms.
void AcknowledgePreExistingNtpExtensions(Profile* profile);

// Shows a bubble notifying the user that the homepage is controlled by an
// extension. This bubble is shown only on the first use of the Home button
// after the controlling extension takes effect.
void MaybeShowExtensionControlledHomeNotification(
    BrowserWindowInterface* browser,
    content::WebContents* web_contents);

// Shows the search-overridden dialog anchored to the top-level window of
// `web_contents` if `match` targets an extension-controlled default search
// engine and the user should be prompted. Intended for post-navigation
// notification flows where navigation has already proceeded and no result
// callback is needed.
void MaybeShowExtensionControlledSearchDialog(
    content::WebContents* web_contents,
    const AutocompleteMatch& match);

// Common entrypoint for deciding whether a search match on an
// extension-controlled default search engine should prompt the user. Returns a
// ready-to-show dialog controller, or nullptr if no dialog should be shown.
// Callers that need to attach a result callback before displaying the dialog
// (such as pre-navigation confirmation flows) can use this directly, while
// post-navigation notification flows can use the helper above.
std::unique_ptr<ExtensionSettingsOverriddenDialog>
CreateExtensionControlledSearchDialogIfNeeded(Profile& profile,
                                              const AutocompleteMatch& match);

// Shows a bubble notifying the user that the new tab page is controlled by an
// extension. This bubble is shown only the first time the new tab page is shown
// after the controlling extension takes effect.
void MaybeShowExtensionControlledNewTabPage(BrowserWindowInterface* browser,
                                            content::WebContents* web_contents);

}  // namespace extensions

#endif  // CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_API_BUBBLE_HELPERS_H_
