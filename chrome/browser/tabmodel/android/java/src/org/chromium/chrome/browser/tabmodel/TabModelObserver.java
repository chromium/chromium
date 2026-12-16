// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;

import java.util.List;

/**
 * An interface to be notified about changes to a TabModel.
 *
 * <p>NOTE: Any changes to this interface including the addition of new methods should be applied to
 * {@link TabModel} and {@link TabModelObserverJniBridge}.
 *
 * <p>TODO(crbug.com/476144237): Merge this interface with TabGroupObserver.
 */
@NullMarked
public interface TabModelObserver {
    // Tab Addition

    /**
     * Called before a tab will be added to the {@link TabModel}.
     *
     * @param tab The tab about to be added.
     * @param type The type of tab launch.
     */
    default void willAddTab(Tab tab, @TabLaunchType int type) {}

    /**
     * Called after a tab has been added to the {@link TabModel}.
     *
     * @param tab The newly added tab.
     * @param type The type of tab launch.
     * @param creationState How the tab was created.
     * @param markedForSelection Indicates whether the added tab will become the current (active)
     *     tab.
     */
    default void didAddTab(
            Tab tab,
            @TabLaunchType int type,
            @TabCreationState int creationState,
            boolean markedForSelection) {}

    // Tab Selection

    /**
     * Called when a tab is activated to become the current tab in this model. This may not be
     * called in some cases if this model is not the active model. If observing the current tab in
     * this model is desired consider using {@link TabModel#getCurrentTabSupplier()} and observing
     * that instead.
     *
     * @param tab The newly activated (current) tab.
     * @param type The type of selection.
     * @param lastId The ID of the last activated (current) tab, or {@link Tab#INVALID_TAB_ID} if no
     *     tab was active.
     */
    default void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {}

    /** Called when the set of multi-selected tabs has changed. */
    default void onTabsSelectionChanged() {}

    /**
     * Called immediately <i>before</i> the active status of the given {@link TabModel} changes
     * (e.g. when switching between standard and incognito tab models). At this point, the current
     * model returned by {@link TabModelSelector#getCurrentModel()} hasn't changed.
     *
     * @param tabModel The tab model observed by this observer.
     * @param active Whether the tab model is about to become active.
     */
    default void onWillActiveStateChange(TabModel tabModel, boolean active) {}

    /**
     * Called immediately <i>after</i> the active status of the given {@link TabModel} changes (e.g.
     * when switching between standard and incognito tab models). At this point, the current model
     * returned by {@link TabModelSelector#getCurrentModel()} has changed.
     *
     * @param tabModel The tab model observed by this observer.
     * @param active Whether the tab model has become active.
     */
    default void onDidActiveStateChange(TabModel tabModel, boolean active) {}

    // Tab Movement and Attributes

    /**
     * Called after a tab has been moved from one position in the {@link TabModel} to another.
     *
     * @param tab The tab which has been moved.
     * @param newIndex The new index of the tab in the model.
     * @param curIndex The old index of the tab in the model.
     */
    default void didMoveTab(Tab tab, int newIndex, int curIndex) {}

    /**
     * Called when a tab's pin state has changed.
     *
     * @param tab The tab whose pin state has changed.
     */
    default void didChangePinState(Tab tab) {}

    // Tab Removal

    /**
     * Called after a tab has been removed. At this point, the tab is no longer in the tab model.
     *
     * @param tab The tab that has been removed.
     */
    default void tabRemoved(Tab tab) {}

    // Tab Closure

    /**
     * Called before one or more tabs are removed from the {@link TabModel} for closure. It is
     * called once per closure operation while the tabs are still present in the tab model.
     *
     * @param tabs The list of {@link Tab}s about to be closed.
     * @param isAllTabs Whether this closure operation will leave 0 tabs in the model.
     * @param allowUndo Whether undo is allowed for this tab closure operation.
     */
    default void willCloseTabs(List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {}

    /**
     * Called after the tab has been removed from the tab model for tab closure. This is called
     * regardless of whether the tab closure is undoable or not and will always be called before a
     * tab closure is finalized.
     *
     * <p>Note the tab will also be removed from its tab group at this point, but will still have
     * the correct tab group id.
     *
     * @param tab The tab that was removed.
     */
    default void didRemoveTabForClosure(Tab tab) {}

    /**
     * Called right before when tabs are pending closure, i.e. the user has just closed them, but it
     * can still be undone.
     *
     * @param tabs The list of {@link Tab}s that are pending closure.
     * @param isAllTabs Whether tabs are all the tabs.
     * @param closingSource The tab closing source, e.g. the tablet tab strip.
     */
    default void onTabClosePending(
            List<Tab> tabs, boolean isAllTabs, @TabClosingSource int closingSource) {}

    /**
     * Called before the {@code tabs} have been reinserted into the model by an undo action.
     *
     * @param tabs The list of {@link Tab}s that has been reopened.
     * @param isAllTabs Whether tabs are all the tabs.
     */
    default void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {}

    /**
     * Called when a tab closure is undone.
     *
     * @param tab The tab that has been reopened.
     */
    default void tabClosureUndone(Tab tab) {}

    /**
     * Called after the {@code tabs} have been reinserted into the model by an undo action, but
     * before the restoration is fully complete. Some updates, such as setting the index, if
     * applicable, may still be in-flight
     *
     * @param tabs The list of {@link Tab}s that has been reopened.
     * @param isAllTabs Whether tabs are all the tabs.
     */
    default void onTabCloseUndone(List<Tab> tabs, boolean isAllTabs) {}

    /**
     * Called right before {@code tabs} closure is committed permanently and cannot be undone.
     * This is called for both synchronous immediate closures (e.g. non-undoable, incognito)
     * and deferred commits after the pending undo window expires.
     *
     * <p>TODO(crbug.com/381471263): Method in development. For
     * finalized closures, this replaces {@link #onFinishingTabClosure}, {@link
     * #onFinishingMultipleTabClosure}, {@link #tabClosureCommitted}, and {@link
     * #allTabsClosureCommitted}.
     *
     * @param tabs The list of {@link Tab}s that are closed.
     * @param isAllTabs Whether tabs are all the tabs.
     * @param canRestore Whether the closed tabs can be restored to the TabRestoreService.
     * @param closingSource The tab closing source, e.g. the tablet tab strip.
     */
    default void onTabCloseCommitted(
            List<Tab> tabs,
            boolean isAllTabs,
            boolean canRestore,
            @TabClosingSource int closingSource) {}

    /**
     * Called when a tab closure is committed and can't be undone anymore.
     *
     * @param tab The tab that has been closed.
     */
    default void tabClosureCommitted(Tab tab) {}

    /**
     * Called when all pending tab closures have been committed and can't be undone anymore, or when
     * {@link TabModel#commitAllTabClosures()} is invoked to dismiss any active undo affordances
     * even if no closures were pending.
     *
     * @param isIncognito Indicates whether the committed closures are from the incognito model.
     */
    default void allTabsClosureCommitted(boolean isIncognito) {}

    /**
     * Called right before {@code tab} will be destroyed. Called for each tab.
     *
     * @param tab The {@link Tab} that was closed.
     */
    default void onFinishingTabClosure(Tab tab) {}

    /**
     * Called right before {@code tab} will be destroyed. Called for each tab.
     *
     * @param tab The {@link Tab} that was closed.
     * @param closingSource The tab closing source, e.g. the tablet tab strip.
     */
    default void onFinishingTabClosure(Tab tab, @TabClosingSource int closingSource) {}

    /**
     * Called right before each of {@code tabs} will be destroyed. Called as each closure event is
     * committed. Will be called per closure event i.e. {@link TabModel#closeTab()}, {@link
     * TabModel#closeAllTabs()}, and {@link TabModel#closeMultipleTabs()} will all trigger one event
     * when the tabs associated with a particular closure commit to closing.
     *
     * <p>TODO(crbug.com/557182836): Remove this overload once observers migrate to {@link
     * #onFinishingMultipleTabClosure(List, boolean, int, UndoClosureCallback, boolean, boolean)}
     * and {@link #onTabCloseCommitted}.
     *
     * @param tabs The list of {@link Tab} that were closed.
     * @param canRestore Whether the closed tabs can be restored to the TabRestoreService.
     */
    default void onFinishingMultipleTabClosure(List<Tab> tabs, boolean canRestore) {}

    /**
     * Called right before each of {@code tabs} will be destroyed, with additional details about the
     * closure event. Fired by tab models in place of {@link #onFinishingMultipleTabClosure(List,
     * boolean)}; the default implementation delegates to that method so observers that only
     * override it keep receiving the event.
     *
     * <p>TODO(crbug.com/381471263): Consolidate with {@link #onTabCloseCommitted}.
     *
     * @param tabs The list of {@link Tab} that were closed.
     * @param canRestore Whether the closed tabs can be restored to the TabRestoreService.
     * @param closingSource The tab closing source, e.g. the tablet tab strip, or {@link
     *     TabClosingSource#UNKNOWN} if not known when the closure is finalized.
     * @param undoCallback The {@link UndoClosureCallback} supplied with the closure to run if it is
     *     undone (receiving a mapping from pre-close tab IDs to restored tab IDs), or null if none
     *     was supplied or it is not known when the closure is finalized.
     * @param isAllTabs Whether the closure was a close-all; false if not known when the closure is
     *     finalized.
     * @param isUndoable Whether the closure is undoable and is being finalized while {@code tabs}
     *     are still in the model, so that it can be undone by restoring them.
     */
    default void onFinishingMultipleTabClosure(
            List<Tab> tabs,
            boolean canRestore,
            @TabClosingSource int closingSource,
            @Nullable UndoClosureCallback undoCallback,
            boolean isAllTabs,
            boolean isUndoable) {
        onFinishingMultipleTabClosure(tabs, canRestore);
    }

    // Split View

    /**
     * Called when a Split View is added to the {@link TabModel}.
     *
     * @param splitId The {@link SplitTabId} identifying the newly-added Split View.
     * @param tabs The {@link Tab}s in the Split View, ordered by pane position (matching their
     *     contiguous index order in the {@link TabModel}).
     * @param visualData The initial {@link SplitTabVisualData}.
     */
    default void onSplitTabAdded(
            SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {}

    /**
     * Called when a Split View is removed from the {@link TabModel}.
     *
     * <p>When removal is triggered by closing or removing one or more of the Split View's tabs,
     * this is invoked before {@link #didRemoveTabForClosure(Tab)} or {@link #tabRemoved(Tab)},
     * after the removed tab(s) have already been detached from the {@link TabModel} (though they
     * have not yet been destroyed).
     *
     * @param splitId The {@link SplitTabId} of the removed Split View.
     * @param tabs The {@link Tab}s that belonged to the Split View, ordered by their pane position
     *     prior to removal (matching their prior contiguous index order in the {@link TabModel}).
     */
    default void onSplitTabRemoved(SplitTabId splitId, List<Tab> tabs) {}

    /**
     * Called when the tabs inside an existing Split View change (for example, when panes are
     * reversed or swapped).
     *
     * <p>Observers must not mutate Split Views in this method.
     *
     * @param splitId The {@link SplitTabId} of the Split View whose contents changed.
     * @param prevTabs The Split View's {@link Tab}s before the change, ordered by pane position
     *     (matching their contiguous index order in the {@link TabModel} before the change).
     * @param newTabs The Split View's {@link Tab}s after the change, ordered by pane position
     *     (matching their contiguous index order in the {@link TabModel} after the change).
     */
    default void onSplitTabContentsChanged(
            SplitTabId splitId, List<Tab> prevTabs, List<Tab> newTabs) {}

    /**
     * Called when the visual data of a Split View in the {@link TabModel} changes.
     *
     * <p>Observers must not mutate Split Views in this method.
     *
     * @param splitId The {@link SplitTabId} of the Split View whose visual data changed.
     * @param oldVisualData The {@link SplitTabVisualData} before the change.
     * @param newVisualData The {@link SplitTabVisualData} after the change.
     */
    default void onSplitTabVisualsChanged(
            SplitTabId splitId,
            SplitTabVisualData oldVisualData,
            SplitTabVisualData newVisualData) {}

    // Misc

    /**
     * Called after all {@link org.chromium.chrome.browser.tab.TabState}s within {@link TabModel}
     * are loaded from storage.
     */
    default void restoreCompleted() {}

    /**
     * Called when the TabModel is destroyed. Note that for the incognito tab model this may be
     * called multiple times as the observer is registered to the outer tab model, but the inner
     * delegate model will be destroyed whenever the tab count becomes zero, and recreated if the
     * tab count becomes non-zero.
     */
    default void onDestroy() {}
}
