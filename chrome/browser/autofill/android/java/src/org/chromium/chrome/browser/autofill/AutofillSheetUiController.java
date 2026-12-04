// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/**
 * Interface to control the UI to show the BottomSheetContent. This interface is a subset of the
 * BottomSheetController interface.
 */
@NullMarked
public interface AutofillSheetUiController {
    /**
     * Requests that {@code content} be shown in the UI.
     *
     * @param content The content to be shown.
     * @param animate Whether the appearance of the UI should be animated, if supported.
     * @return A {@link ShowContentResult} indicating whether the content was shown, queued, or
     *     failed.
     */
    @ShowContentResult
    int requestShowContentWithResult(BottomSheetContent content, boolean animate);

    // TODO(crbug.com/574436138): Remove once all callers migrate to requestShowContentWithResult.
    boolean requestShowContent(BottomSheetContent content, boolean animate);

    void hideContent(
            @Nullable BottomSheetContent content,
            boolean animate,
            @StateChangeReason int hideReason);

    void addObserver(BottomSheetObserver observer);

    void removeObserver(BottomSheetObserver observer);
}
