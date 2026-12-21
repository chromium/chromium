// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.selection;

import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.ui.base.Clipboard;

import java.util.Objects;

/**
 * Stores text selection state and corresponding menu items for caching purposes. The {@link
 * #canReuseResult} method handles cache checking logic. We want to check all possible scenarios for
 * {@link #mClassificationResult}:
 *
 * <ol>
 *   <li>when it's null for only one state, for e.g. current selection state but not the cached one.
 *   <li>when it's null for both states. In that case compare other params to determine equivalency.
 *   <li>when it contains result in both states. Then access the text inside it, compare it, and
 *       compare other params.
 * </ol>
 */
@NullMarked
public class SelectionMenuCachedResult {
    private final SelectionClient.@Nullable Result mClassificationResult;
    private final int mSelectionOffset;
    private final PendingSelectionMenu mLastSelectionMenu;
    private final boolean mHasClipboardItemToPaste;

    public SelectionMenuCachedResult(
            SelectionClient.@Nullable Result classificationResult,
            int selectionOffset,
            PendingSelectionMenu lastSelectionMenu) {
        mClassificationResult = classificationResult;
        mSelectionOffset = selectionOffset;
        mLastSelectionMenu = lastSelectionMenu;
        mHasClipboardItemToPaste = Clipboard.getInstance().canPaste();
    }

    public PendingSelectionMenu getResult() {
        return mLastSelectionMenu;
    }

    public boolean isSameSelection(
            String selectedText,
            int selectionOffset,
            boolean isSelectionPassword,
            boolean isSelectionReadOnly,
            @MenuType int menuType) {
        return mSelectionOffset == selectionOffset
                && mLastSelectionMenu.isPassword() == isSelectionPassword
                && mLastSelectionMenu.isReadOnly() == isSelectionReadOnly
                && Objects.equals(mLastSelectionMenu.getSelectedText(), selectedText)
                && mLastSelectionMenu.getType() == menuType;
    }

    SelectionClient.@Nullable Result getClassificationResult() {
        return mClassificationResult;
    }

    /**
     * @return whether the cached classification result can stand in for a new classification
     *     request. This is not the case when there is no result, or when the result is empty, which
     *     is what gets delivered when classification failed or timed out.
     */
    boolean canSkipClassification() {
        return mClassificationResult != null && !isEmptyResult(mClassificationResult);
    }

    private static boolean isEmptyResult(SelectionClient.Result result) {
        return result.text == null
                && result.textClassification == null
                && result.textSelection == null;
    }

    /**
     * Handles caching logic by comparing the last selection state (params) with the current one so
     * we can utilise the cached result (menu items), if there is one.
     *
     * @param classificationResult the text classification result.
     * @param isSelectionPassword true if the selection is password.
     * @param isSelectionReadOnly true if the selection is non-editable.
     * @param selectedText the current selected text.
     * @param selectionActionMenuDelegate delegate implementation to decide if cached result can be
     *     reused.
     * @return true if params are equivalent otherwise false.
     */
    public boolean canReuseResult(
            SelectionClient.@Nullable Result classificationResult,
            boolean isSelectionPassword,
            boolean isSelectionReadOnly,
            String selectedText,
            @MenuType int menuType,
            SelectionActionMenuDelegate selectionActionMenuDelegate) {
        if (selectionActionMenuDelegate != mLastSelectionMenu.getDelegate()) {
            return false;
        }
        if (!selectionActionMenuDelegate.canReuseCachedSelectionMenu(menuType)) {
            return false;
        }
        if (mLastSelectionMenu.isPassword() != isSelectionPassword
                || mLastSelectionMenu.isReadOnly() != isSelectionReadOnly
                || !Objects.equals(mLastSelectionMenu.getSelectedText(), selectedText)
                || mLastSelectionMenu.getType() != menuType) {
            return false;
        }
        if (Clipboard.getInstance().canPaste() != mHasClipboardItemToPaste) {
            return false;
        }
        if ((mClassificationResult == null) != (classificationResult == null)) {
            return false;
        }
        if (mClassificationResult == null) {
            return true;
        }
        // An empty cached result comes from a failed or timed out classification. Do not let it
        // stand in for a result that has content, otherwise it would stay in the cache.
        if (isEmptyResult(mClassificationResult) && !isEmptyResult(classificationResult)) {
            return false;
        }
        if ((mClassificationResult.textClassification == null)
                != (classificationResult.textClassification == null)) {
            return false;
        }
        if (mClassificationResult.textClassification == null) {
            return true;
        } else {
            return Objects.equals(
                    mClassificationResult.textClassification.getText(),
                    classificationResult.textClassification.getText());
        }
    }
}
