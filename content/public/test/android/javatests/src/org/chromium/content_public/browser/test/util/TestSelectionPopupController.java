// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.util;

import android.view.textclassifier.TextClassifier;

import org.chromium.content_public.browser.selection.ActionModeCallback;
import org.chromium.content_public.browser.selection.ActionModeCallbackHelper;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.content_public.browser.selection.SelectionDropdownMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionPopupController;

/**
 * An empty {@link SelectionPopupController} implementation that can be overridden by tests to
 * customize behavior.
 */
public class TestSelectionPopupController implements SelectionPopupController {
    private static final SelectionActionMenuDelegate DEFAULT_SELECTION_ACTION_MENU_DELEGATE =
            new TestSelectionActionMenuDelegate();

    public TestSelectionPopupController() {}

    @Override
    public void setActionModeCallback(ActionModeCallback callback) {}

    @Override
    public SelectionClient.ResultCallback getResultCallback() {
        return null;
    }

    @Override
    public String getSelectedText() {
        return null;
    }

    @Override
    public boolean isFocusedNodeEditable() {
        return false;
    }

    @Override
    public boolean hasSelection() {
        return false;
    }

    @Override
    public void destroySelectActionMode() {}

    @Override
    public boolean isSelectActionBarShowing() {
        return false;
    }

    @Override
    public ActionModeCallbackHelper getActionModeCallbackHelper() {
        return null;
    }

    @Override
    public void clearSelection() {}

    @Override
    public void handleTextReplacementAction(String text) {}

    @Override
    public void setSelectionClient(SelectionClient selectionClient) {}

    @Override
    public SelectionClient getSelectionClient() {
        return null;
    }

    @Override
    public void setTextClassifier(TextClassifier textClassifier) {}

    @Override
    public TextClassifier getTextClassifier() {
        return null;
    }

    @Override
    public TextClassifier getCustomTextClassifier() {
        return null;
    }

    @Override
    public void setPreserveSelectionOnNextLossOfFocus(boolean preserve) {}

    @Override
    public void hidePopupsAndPreserveSelection() {}

    @Override
    public void updateTextSelectionUI(boolean focused) {}

    @Override
    public void setDropdownMenuDelegate(SelectionDropdownMenuDelegate dropdownMenuDelegate) {}

    @Override
    public void setSelectionActionMenuDelegate(SelectionActionMenuDelegate delegate) {}

    @Override
    public SelectionActionMenuDelegate getSelectionActionMenuDelegate() {
        return DEFAULT_SELECTION_ACTION_MENU_DELEGATE;
    }
}
