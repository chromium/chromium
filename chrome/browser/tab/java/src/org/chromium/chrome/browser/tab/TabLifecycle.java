// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import com.google.errorprone.annotations.RestrictedApi;

import org.chromium.build.annotations.MockedInTests;
import org.chromium.build.annotations.NullMarked;

@MockedInTests
@NullMarked
public interface TabLifecycle {
    /**
     * Returns whether this Tab has a live native component. This will be {@code false} prior to
     * {@code initializeNative()} being called or after {@link #destroy()}.
     */
    boolean isInitialized();

    /**
     * @return Whether this Tab has been destroyed.
     */
    boolean isDestroyed();

    /**
     * Prepares the tab to be shown. This method is supposed to be called before the tab is
     * displayed. It restores the ContentView if it is not available after the cold start and
     * reloads the tab if its renderer has crashed.
     *
     * <p>In multi-tab contexts, prefer {@code TabModelUtils.showForegroundTabs()} so all visible
     * panes in a Split View are shown together.
     *
     * @param type Specifies how the tab was activated to be shown.
     */
    @RestrictedApi(
            explanation =
                    "Do not call Tab.show() directly in multi-tab contexts, as Split View can"
                            + " have multiple foreground tabs visible simultaneously. Use"
                            + " TabModelUtils.showForegroundTabs() instead.",
            allowedOnPath =
                    ".*/("
                            + "TabModelSelectorImpl"
                            + "|TabModelUtils"
                            + "|WarmupManager"
                            + "|HiddenTabHolder"
                            + "|CustomTabActivityTabController"
                            + "|CustomTabMinimizationManager"
                            + ")\\.java$"
                            + "|.*/(junit|javatests|test)/.*"
                            + "|.*Test\\.java$")
    void show(@TabSelectionType int type);

    /**
     * Triggers the hiding logic for the view backing the tab.
     *
     * <p>In multi-tab contexts, prefer {@code TabModelUtils.hideForegroundTabs()} so all visible
     * panes in a Split View are hidden together.
     */
    @RestrictedApi(
            explanation =
                    "Do not call Tab.hide() directly in multi-tab contexts, as Split View can"
                            + " have multiple foreground tabs visible simultaneously. Use"
                            + " TabModelUtils.hideForegroundTabs() instead.",
            allowedOnPath =
                    ".*/("
                            + "TabModelSelectorImpl"
                            + "|TabModelUtils"
                            + "|ToolbarSwipeLayout"
                            + "|CustomTabActivityTabController"
                            + "|CustomTabMinimizationManager"
                            + ")\\.java$"
                            + "|.*/(junit|javatests|test)/.*"
                            + "|.*Test\\.java$")
    void hide(@TabHidingType int type);

    /**
     * @return Whether or not the tab is in the closing process.
     * TODO(jinsukkim): isClosing/setClosing are used by TabModel only. Consider removing
     *     them from this interface.
     */
    boolean isClosing();

    /**
     * @param closing Whether or not the tab is in the closing process.
     */
    void setClosing(boolean closing);

    /** Mark the Tab for closure following an async request received while the tab was detached. */
    void setDidCloseWhileDetached();

    /**
     * Returns whether this Tab was closed following an async request received while the tab was
     * detached.
     */
    boolean didCloseWhileDetached();

    /**
     * Returns whether the tab is hidden (either in the background of its window, or hidden because
     * the activity is backgrounded or showing the tab switcher). Note that reparenting does not set
     * {@code isHidden()} to {@code true}; see {@link Tab#isDetachedFromActivity()} for reparenting
     * detachment state.
     */
    boolean isHidden();

    /**
     * Cleans up all internal state, destroying any {@link NativePage} or {@link WebContents}
     * currently associated with this {@link Tab}. This also destroys the native counterpart to this
     * class, which means that all subclasses should erase their native pointers after this method
     * is called. Once this call is made this {@link Tab} should no longer be used.
     */
    @TabDestroyStatus
    int destroy();
}
