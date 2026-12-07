// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_NETWORK_REQUEST_TOAST_H_
#define CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_NETWORK_REQUEST_TOAST_H_

class Profile;

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace enterprise_data_protection {

// Returns true if the network request monitoring toast has already been shown
// for `profile` during the current browser session.
bool HasShownNetworkRequestToast(Profile* profile);

// Shows the network request monitoring toast for `tab_interface` if it has not
// already been shown for the tab's profile during the current browser session.
// Returns true if the toast was shown.
bool MaybeShowNetworkRequestToast(tabs::TabInterface* tab_interface);

}  // namespace enterprise_data_protection

#endif  // CHROME_BROWSER_ENTERPRISE_DATA_PROTECTION_NETWORK_REQUEST_TOAST_H_
