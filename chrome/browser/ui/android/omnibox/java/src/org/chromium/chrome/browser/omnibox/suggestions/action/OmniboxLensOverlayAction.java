// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import androidx.annotation.DrawableRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.action.ActionPresentationMode;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.components.omnibox.action.OmniboxActionId;
import org.chromium.ui.mojom.WindowOpenDisposition;

/**
 * Omnibox action for opening the Lens Overlay / Contextual Search. Corresponds to
 * ContextualSearchOpenLensAction in C++.
 */
@NullMarked
public class OmniboxLensOverlayAction extends OmniboxAction {
    public OmniboxLensOverlayAction(long nativeInstance, String hint, String accessibilityHint) {
        super(
                OmniboxActionId.CONTEXTUAL_SEARCH_OPEN_LENS,
                nativeInstance,
                hint,
                accessibilityHint,
                new ActionIcon(getIconResourceId(), /* tintWithTextColor= */ true),
                R.style.TextAppearance_ChipText,
                ActionPresentationMode.CHIP,
                WindowOpenDisposition.CURRENT_TAB);
    }

    private static @DrawableRes int getIconResourceId() {
        if (OmniboxCapabilities.isDesktopPlatform()
                && ChromeFeatureList.sContextualTasksEntryPoints.isEnabled()
                && ChromeFeatureList.sContextualTasksEntryPointsOmnibox.getValue()) {
            return R.drawable.search_spark_black_24dp;
        }
        return LensController.getInstance().getLensIconResourceId();
    }

    @Override
    public boolean execute(OmniboxActionDelegate delegate) {
        delegate.openLensOverlay();
        return true;
    }
}
