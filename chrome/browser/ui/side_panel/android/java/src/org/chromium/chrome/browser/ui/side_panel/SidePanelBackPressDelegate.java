// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_panel;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;

/** Lets side panel content handle back, e.g. to close an open menu in its web page. */
@NullMarked
public interface SidePanelBackPressDelegate {
    /** Returns whether the content wants to handle back. */
    NonNullObservableSupplier<Boolean> getBackPressStateSupplier();

    /**
     * Handles back. Only called while {@link #getBackPressStateSupplier()} is true.
     *
     * @return Whether back was handled. If not, the rest of the browser handles it.
     */
    boolean onBackPressed();
}
