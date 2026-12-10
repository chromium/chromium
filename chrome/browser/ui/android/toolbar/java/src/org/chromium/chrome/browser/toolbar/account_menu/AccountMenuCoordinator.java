// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import org.chromium.build.annotations.NullMarked;

/** Coordinator for displaying the Account Menu. */
@NullMarked
public interface AccountMenuCoordinator {
    /** Shows the account menu, or dismisses it if it is already showing. */
    void toggleVisibility();

    /** Destroys and cleans up the account menu coordinator. */
    void destroy();
}
