// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;

/**
 * Mediator for the Tabbed Custom Tabs tab switcher. Reports at most one outcome (tab picked or
 * dismissed) to the {@link Delegate}. Does not own the model.
 */
@NullMarked
public class CustomTabAppTabsMediator {
    /** Receives the mediator's UI and navigation decisions. */
    public interface Delegate {
        /** Shows or hides the empty state shown when there are no app tabs. */
        void setEmptyStateVisible(boolean visible);

        /** Called once when the user picks a valid tab. */
        void onTabPicked(@TabId int tabId);

        /** Called once when the user closes the switcher without picking a tab. */
        void onDismissed();
    }

    private final CustomTabAppTabModel mModel;
    private final Delegate mDelegate;
    private boolean mFinished;

    /**
     * @param model The app tab snapshot shown in the switcher. Owned by the caller.
     * @param delegate Receives the mediator's decisions.
     */
    public CustomTabAppTabsMediator(CustomTabAppTabModel model, Delegate delegate) {
        mModel = model;
        mDelegate = delegate;
        mDelegate.setEmptyStateVisible(model.getCount() == 0);
    }

    /**
     * Handles a tap on a tab card. Ignored if the tab is not in the model, the model was destroyed,
     * or the switcher already finished.
     */
    public void onTabCardClicked(@TabId int tabId) {
        if (mFinished || mModel.isDestroyed()) return;
        Tab tab = mModel.getTabById(tabId);
        if (tab == null) return;
        mFinished = true;
        mDelegate.onTabPicked(tabId);
    }

    /** Handles Back or the close button. Ignored if the switcher already finished. */
    public void onBackOrCloseRequested() {
        if (mFinished) return;
        mFinished = true;
        mDelegate.onDismissed();
    }
}
