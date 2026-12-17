// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import android.app.Activity;
import android.os.Bundle;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;

import java.util.List;

/**
 * Class that orchestrates and provides for common tasks applicable to all windows in a multi-window
 * environment.
 */
@NullMarked
public interface MultiInstanceOrchestrator {
    /**
     * Tracks {@link Activity} / {@link MultiInstanceManager} associations when an activity-scoped
     * {@link MultiInstanceManager} is fully initialized. This is expected to be invoked during
     * {@link MultiInstanceManager#initialize(int, int, int)}.
     *
     * @param activity The {@link Activity} that was started.
     * @param multiInstanceManager The {@link MultiInstanceManager} created for {@code activity}.
     */
    void onInitialize(Activity activity, MultiInstanceManager multiInstanceManager);

    /**
     * Responds to foreground browser process initialization, and handles process-level tasks. For
     * example, recovery of windows from a previous session that ended due to an unclean exit.
     */
    void onForegroundBrowserProcessInitialized();

    /**
     * Returns whether any unloaded Chrome tabbed task in Android Recents may still hold incognito
     * tabs. Complements IncognitoTabHostRegistry, which only knows about loaded tasks.
     *
     * <p>A tabbed task is unloaded if either:
     *
     * <ul>
     *   <li>It has no live ChromeTabbedActivity, e.g. it was reclaimed in the background or not yet
     *       restored after a restart.
     *   <li>Its live ChromeTabbedActivity has not finished restoring tab state, so its
     *       IncognitoTabHost may not yet report persisted incognito tabs. Such a task counts even
     *       if it is not yet listed in Recents.
     * </ul>
     *
     * <p>Tasks whose last ChromeTabbedActivity already finished in this process are ignored, even
     * if they linger in Recents. Returns {@code true} (fails safe) when persisted window state is
     * unavailable.
     */
    boolean mayHaveUnloadedIncognitoTabs();

    /**
     * Creates a new ChromeTabbedActivity instance.
     *
     * @param sourceActivity The activity used to launch the intent.
     * @param profile The {@link Profile} to bind the new window to, or {@code null} to use the
     *     default regular profile. Opens an incognito window when {@code profile} is
     *     off-the-record.
     * @param additionalIntentExtras An optional bundle specifying extras to add to the intent used
     *     to create the new window.
     * @param startActivityOptions An optional bundle that will be used to start the activity.
     * @param source The new window creation source used for metrics.
     * @return true if the window was successfully created, false otherwise.
     */
    boolean createNewWindow(
            Activity sourceActivity,
            @Nullable Profile profile,
            @Nullable Bundle additionalIntentExtras,
            @Nullable Bundle startActivityOptions,
            @NewWindowAppSource int source);

    /**
     * Focuses the most recently accessed live {@code ChromeTabbedActivity} matching {@code
     * profile}, or creates a new window for {@code profile} if none is currently open.
     *
     * <p>{@code profile} must be a regular (non-off-the-record) {@link Profile}. If incognito
     * windows are forced by policy for {@code profile}, its primary off-the-record profile is
     * targeted instead; otherwise incognito windows are ignored. When multi-profile or
     * multi-instance API 31+ support is disabled, this delegates directly to {@link
     * #createNewWindow}.
     *
     * @param sourceActivity The activity initiating the request.
     * @param profile The target regular {@link Profile}. Must not be off-the-record.
     * @param source The new window creation source used for metrics if a new window is created.
     * @return {@code true} if an existing window was matched (and moved to the front if in a
     *     different task than {@code sourceActivity}) or a new window was successfully created,
     *     {@code false} otherwise.
     */
    boolean focusExistingWindowOrCreateNewForProfile(
            Activity sourceActivity, Profile profile, @NewWindowAppSource int source);

    /**
     * Creates a new ChromeTabbedActivity instance from an existing {@link WebContents}.
     *
     * @param sourceActivity The activity used to launch the intent.
     * @param profile The {@link Profile} associated with the web contents.
     * @param webContents The {@link WebContents} to use in the new window.
     * @param additionalIntentExtras An optional bundle specifying extras to add to the intent used
     *     to create the new window.
     * @param startActivityOptions An optional bundle that will be used to start the activity.
     * @param source The new window creation source used for metrics.
     * @return true if the window was successfully created, false otherwise.
     *     <p>Note: The caller transfers ownership of {@code webContents} to this method. If window
     *     creation fails, {@code webContents} is destroyed. Do not use {@code webContents} after
     *     calling this method.
     */
    boolean createNewWindowFromWebContents(
            Activity sourceActivity,
            Profile profile,
            WebContents webContents,
            @Nullable Bundle additionalIntentExtras,
            @Nullable Bundle startActivityOptions,
            @NewWindowAppSource int source);

    /**
     * Moves the specified tabs to a new ChromeTabbedActivity instance.
     *
     * @param sourceActivity The activity that should be used to launch the intent.
     * @param tabs The list of tabs to move.
     * @param finalizeCallback A runnable that will be invoked after the tabs have finished
     *     reparenting to the new window.
     * @param source The new window creation source used for metrics.
     */
    void moveTabsToNewWindow(
            @Nullable Activity sourceActivity,
            List<Tab> tabs,
            @Nullable Runnable finalizeCallback,
            @NewWindowAppSource int source);

    /**
     * Moves the specified tabs to the specified ChromeTabbedActivity instance. This accepts inputs
     * to determine the position of the moved tabs in the destination window. The operation will
     * fail if the instance is not found.
     *
     * @param destWindowId The id of the destination window.
     * @param tabs The list of tabs to move.
     * @param destTabIndex The tab index in the destination window where the tabs will be
     *     positioned. This will be ignored if {@code destGroupTabId} is set. To use the default tab
     *     index, set this to {@code TabList.INVALID_TAB_INDEX}.
     * @param destGroupTabId The {@link TabId} of a tab in the destination tab group, if the tabs
     *     moved to a specific tab group in the destination window. The tabs will be added to the
     *     end of the destination tab group. A tab with this id must exist in the destination
     *     window, otherwise this operation will fail. If there is no tab group to move the
     *     specified tabs to, set this to {@link Tab#INVALID_TAB_ID}.
     * @param bringToFront Whether the destination window should be brought to the front.
     */
    void moveTabsToWindowByIdChecked(
            int destWindowId,
            List<Tab> tabs,
            int destTabIndex,
            @TabId int destGroupTabId,
            boolean bringToFront);

    /**
     * Moves the specified tabs to a selected ChromeTabbedActivity instance. If there is no other
     * eligible window currently, tabs will be moved to a new window. Otherwise, the user will be
     * presented with a UI to select a window to move the tabs to.
     *
     * @param tabs The list of tabs to move.
     * @param source The new window creation source used for metrics.
     */
    void moveTabsToOtherWindow(List<Tab> tabs, @NewWindowAppSource int source);

    /**
     * Moves the specified tab group to a new ChromeTabbedActivity instance.
     *
     * @param tabGroupMetadata The {@link TabGroupMetadata} describing the tab group being moved.
     * @param source The new window creation source used for metrics.
     */
    void moveTabGroupToNewWindow(TabGroupMetadata tabGroupMetadata, @NewWindowAppSource int source);

    /**
     * Moves a tab group to the specified position in the specified ChromeTabbedActivity instance.
     * The operation will fail if the instance is not found.
     *
     * @param destWindowId The id of the destination window.
     * @param tabGroupMetadata The {@link TabGroupMetadata} describing the tab group being moved.
     * @param destTabIndex The tab index in the destination window where the tab group will be
     *     positioned. To use the default tab index, set this to {@code TabList.INVALID_TAB_INDEX}.
     * @param bringToFront Whether the destination window should be brought to the front.
     */
    void moveTabGroupToWindowByIdChecked(
            int destWindowId,
            TabGroupMetadata tabGroupMetadata,
            int destTabIndex,
            boolean bringToFront);

    /**
     * Moves the specified tab group to a selected ChromeTabbedActivity instance. If there are no
     * other eligible windows currently, the tab group will be moved to a new window. Otherwise, the
     * user will be presented with a UI to select a window to move the tab group to.
     *
     * @param tabGroupMetadata The {@link TabGroupMetadata} describing the tab group being moved.
     * @param source The new window creation source used for metrics.
     */
    void moveTabGroupToOtherWindow(
            TabGroupMetadata tabGroupMetadata, @NewWindowAppSource int source);

    /**
     * Opens a URL in an existing window or a new window with profile type determined by {@code
     * isIncognito}.
     *
     * @param sourceActivity The activity initiating the url launch request.
     * @param loadUrlParams The {@link LoadUrlParams} describing the url to open.
     * @param parentTabId The ID of the parent tab, or {@link Tab#INVALID_TAB_ID}.
     * @param preferNew Whether we should prioritize launching the tab in a new window.
     * @param isIncognito Whether the target window should be an incognito window when supported.
     * @return {@code true} if the url launch request was successful, {@code false} otherwise.
     */
    boolean openUrlInOtherWindow(
            Activity sourceActivity,
            LoadUrlParams loadUrlParams,
            int parentTabId,
            boolean preferNew,
            boolean isIncognito);

    /**
     * Open a URL along with additional URLs in another window.
     *
     * @param sourceActivity The activity initiating the url launch request.
     * @param loadUrlParams The {@link LoadUrlParams} describing the primary url to open.
     * @param additionalUrls Optional list of additional URLs to open in tabs.
     * @param parentTabId The ID of the parent tab, or {@link Tab#INVALID_TAB_ID}.
     * @param preferNew Whether we should prioritize launching the tab in a new window.
     * @param isIncognito Whether the target window should be an incognito window when supported.
     * @param openInTabGroup Whether additional URLs should be opened in a tab group with the
     *     primary URL.
     * @return {@code true} if the url launch request was successful, {@code false} otherwise.
     */
    boolean openUrlsInOtherWindow(
            Activity sourceActivity,
            LoadUrlParams loadUrlParams,
            @Nullable List<String> additionalUrls,
            int parentTabId,
            boolean preferNew,
            boolean isIncognito,
            boolean openInTabGroup);
}
