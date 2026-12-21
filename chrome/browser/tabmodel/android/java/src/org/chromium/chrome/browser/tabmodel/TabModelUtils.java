// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.base.Callback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Objects;
import java.util.function.Predicate;

/**
 * A set of convenience methods used for interacting with {@link TabList}s and {@link TabModel}s.
 */
@NullMarked
public class TabModelUtils {
    private TabModelUtils() {}

    /** Returns the non-incognito instance of the {@link EmptyTabModel}. */
    public static TabModel getEmptyTabModel() {
        return EmptyTabModel.getInstance(/* isIncognito= */ false);
    }

    /**
     * Find the index of the {@link Tab} with the specified id.
     *
     * @param model The {@link TabModel} to act on.
     * @param tabId The id of the {@link Tab} to find.
     * @return Specified {@link Tab} index or {@link TabList#INVALID_TAB_INDEX} if the {@link Tab}
     *     is not found
     */
    public static int getTabIndexById(TabModel model, int tabId) {
        Tab tab = model.getTabById(tabId);
        return tab == null ? TabModel.INVALID_TAB_INDEX : model.indexOf(tab);
    }

    /**
     * Find the {@link Tab} index whose URL matches the specified URL.
     *
     * @param model The {@link TabList} to act on.
     * @param url The URL to search for.
     * @return Specified {@link Tab} index or {@link TabList#INVALID_TAB_INDEX} if the {@link Tab}
     *     is not found
     */
    public static int getTabIndexByUrl(TabList model, String url) {
        int index = 0;
        for (Tab tab : model) {
            if (tab.getUrl().getSpec().contentEquals(url)) return index;
            index++;
        }

        return TabList.INVALID_TAB_INDEX;
    }

    /**
     * Gets the current (active) {@link Tab} id.
     *
     * @param model The {@link TabList} to act on.
     * @return The id of the current (active) {@link Tab}, or {@link Tab#INVALID_TAB_ID} if no
     *     {@link Tab} is active.
     */
    public static int getCurrentTabId(TabList model) {
        Tab tab = getCurrentTab(model);
        if (tab == null) return Tab.INVALID_TAB_ID;

        return tab.getId();
    }

    /**
     * Gets the current (active) {@link Tab}.
     *
     * @param model The {@link TabList} to act on.
     * @return The current {@link Tab} or {@code null} if no {@link Tab} is active.
     */
    public static @Nullable Tab getCurrentTab(TabList model) {
        int index = model.index();
        if (index == TabList.INVALID_TAB_INDEX) return null;

        return model.getTabAt(index);
    }

    /**
     * @param model The {@link TabList} to act on.
     * @return The currently active {@link WebContents}, or {@code null} if no {@link Tab} is active
     *     or the current {@link Tab} has no {@link WebContents}.
     */
    public static @Nullable WebContents getCurrentWebContents(TabList model) {
        Tab tab = getCurrentTab(model);
        if (tab == null) return null;

        return tab.getWebContents();
    }

    /**
     * Activates a tab by its ID in the tab model selector (setting it as the current tab).
     *
     * @param selector The {@link TabModelSelector} to act on.
     * @param tabId The tab ID to activate.
     * @param tabSelectionType {@link TabSelectionType} how the tab activation was initiated.
     */
    public static void selectTabById(
            TabModelSelector selector, int tabId, @TabSelectionType int tabSelectionType) {
        if (tabId == Tab.INVALID_TAB_ID) return;

        selectTabById(selector.getModelForTabId(tabId), tabId, tabSelectionType);
    }

    /**
     * Activates a tab by its ID in the tab model (setting it as the current tab).
     *
     * @param model The {@link TabModel} to act on.
     * @param tabId The tab ID to activate.
     * @param tabSelectionType {@link TabSelectionType} how the tab activation was initiated.
     */
    public static void selectTabById(
            @Nullable TabModel model, int tabId, @TabSelectionType int tabSelectionType) {
        if (model == null || tabId == Tab.INVALID_TAB_ID) return;

        int index = getTabIndexById(model, tabId);
        if (index == TabList.INVALID_TAB_INDEX) return;
        model.setIndex(index, tabSelectionType);
    }

    /**
     * Activates a tab by its index (setting it as the current tab) and automatically passes {@link
     * TabSelectionType#FROM_USER} as the selection type to {@link TabModel#setIndex(int,
     * TabSelectionType)}.
     *
     * @param model The {@link TabModel} to act on.
     * @param index The index of the {@link Tab} to activate.
     */
    public static void setIndex(TabModel model, int index) {
        model.setIndex(index, TabSelectionType.FROM_USER);
    }

    /**
     * Activates the next or previous non-null tab in {@code model} that does not belong to a
     * collapsed tab group, wrapping around the ends of the model. No-ops if fewer than two tabs
     * exist, the active index is out of bounds, or no other eligible tab exists.
     *
     * @param model The {@link TabModel} to act on.
     * @param forward Whether to advance forward ({@code true}) or backward ({@code false}).
     */
    public static void selectRelativeTab(TabModel model, boolean forward) {
        int tabCount = model.getCount();
        if (tabCount <= 1) return;

        int startIndex = model.index();
        if (startIndex < 0 || startIndex >= tabCount) return;

        int delta = forward ? 1 : -1;
        int nextIndex = Math.floorMod(startIndex + delta, tabCount);
        @Nullable TabGroupId lastCollapsedGroupId = null;
        while (nextIndex != startIndex) {
            @Nullable Tab tab = model.getTabAt(nextIndex);
            if (tab != null) {
                @Nullable TabGroupId tabGroupId = tab.getTabGroupId();
                if (tabGroupId == null) break;
                if (!Objects.equals(tabGroupId, lastCollapsedGroupId)) {
                    if (!model.getTabGroupCollapsed(tabGroupId)) break;
                    lastCollapsedGroupId = tabGroupId;
                }
            }
            nextIndex = Math.floorMod(nextIndex + delta, tabCount);
        }
        if (nextIndex == startIndex) return;

        setIndex(model, nextIndex);
    }

    /**
     * Activates the tab at {@code targetVisibleIndex} among non-null tabs in {@code model} that do
     * not belong to a collapsed tab group. No-ops if {@code targetVisibleIndex} is negative or
     * greater than or equal to the number of eligible tabs.
     *
     * @param model The {@link TabModel} to act on.
     * @param targetVisibleIndex Zero-based index counting only non-null, non-collapsed tabs.
     */
    public static void selectTabByVisibleIndex(TabModel model, int targetVisibleIndex) {
        int tabCount = model.getCount();
        if (targetVisibleIndex < 0 || targetVisibleIndex >= tabCount) return;

        int visibleIndex = 0;
        @Nullable TabGroupId lastGroupId = null;
        boolean lastGroupCollapsed = false;
        for (int i = 0; i < tabCount; i++) {
            @Nullable Tab tab = model.getTabAt(i);
            if (tab == null) continue;
            @Nullable TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId != null) {
                if (!Objects.equals(tabGroupId, lastGroupId)) {
                    lastGroupId = tabGroupId;
                    lastGroupCollapsed = model.getTabGroupCollapsed(tabGroupId);
                }
                if (lastGroupCollapsed) continue;
            }
            if (visibleIndex == targetVisibleIndex) {
                setIndex(model, i);
                return;
            }
            visibleIndex++;
        }
    }

    /**
     * Activates the last non-null tab in {@code model} that does not belong to a collapsed tab
     * group. No-ops if the model is empty or no eligible tab exists.
     *
     * @param model The {@link TabModel} to act on.
     */
    public static void selectLastTab(TabModel model) {
        @Nullable TabGroupId lastCollapsedGroupId = null;
        for (int i = model.getCount() - 1; i >= 0; i--) {
            @Nullable Tab tab = model.getTabAt(i);
            if (tab == null) continue;
            @Nullable TabGroupId tabGroupId = tab.getTabGroupId();
            if (tabGroupId != null) {
                if (Objects.equals(tabGroupId, lastCollapsedGroupId)) continue;
                if (model.getTabGroupCollapsed(tabGroupId)) {
                    lastCollapsedGroupId = tabGroupId;
                    continue;
                }
            }
            setIndex(model, i);
            return;
        }
    }

    /**
     * Returns the most recently visited Tab in the specified TabList that is not in {@code
     * tabsToSkip}.
     *
     * @param model The {@link TabList} to act on.
     * @param tabsToSkip The {@link Tab}s to skip or an empty list.
     * @return the most recently visited Tab or null if none can be found.
     */
    public static @Nullable Tab getMostRecentTab(TabList model, List<Tab> tabsToSkip) {
        @Nullable Tab mostRecentTab = null;
        long mostRecentTabTime = 0;
        for (final Tab tab : model) {
            if (tab.isClosing() || tabsToSkip.contains(tab)) continue;

            final long timestamp = tab.getTimestampMillis();
            if (timestamp != Tab.INVALID_TIMESTAMP && mostRecentTabTime < timestamp) {
                mostRecentTabTime = timestamp;
                mostRecentTab = tab;
            }
        }
        return mostRecentTab;
    }

    /**
     * Executes a {@link Callback} when {@link TabModelSelector#isTabStateInitialized()} becomes
     * true. This will happen immediately and synchronously if the tab state is already initialized.
     *
     * @param tabModelSelector The {@link TabModelSelector} to act on.
     * @param callback The callback to be run once tab state is initialized, receiving a
     *     tabModelSelector.
     */
    public static void runOnTabStateInitialized(
            TabModelSelector tabModelSelector, Callback<TabModelSelector> callback) {
        if (tabModelSelector.isTabStateInitialized()) {
            callback.onResult(tabModelSelector);
        } else {
            TabModelSelectorObserver observer =
                    new TabModelSelectorObserver() {
                        @Override
                        public void onTabStateInitialized() {
                            tabModelSelector.removeObserver(this);
                            callback.onResult(tabModelSelector);
                        }

                        @Override
                        public void onDestroyed() {
                            tabModelSelector.removeObserver(this);
                        }
                    };

            tabModelSelector.addObserver(observer);
        }
    }

    /**
     * Similar to the above function, but waits for all provided {@link TabModelSelector}s to
     * initialize (in series).
     *
     * @param callback The callback to be run once all selectors are initialized.
     * @param tabModelSelectors The {@link TabModelSelector}s to wait for.
     */
    public static void runOnTabStateInitialized(
            Runnable callback, TabModelSelector... tabModelSelectors) {
        runOnTabStateInitializedImpl(callback, /* currentIndex= */ 0, tabModelSelectors);
    }

    private static void runOnTabStateInitializedImpl(
            Runnable callback, int currentIndex, TabModelSelector... tabModelSelectors) {
        if (currentIndex >= tabModelSelectors.length) {
            callback.run();
            return;
        }
        runOnTabStateInitialized(
                tabModelSelectors[currentIndex],
                (selector) -> {
                    runOnTabStateInitializedImpl(callback, currentIndex + 1, tabModelSelectors);
                });
    }

    /**
     * Similar to {@link #runOnTabStateInitialized(TabModelSelector, Callback)} but instead of
     * taking a callback, it exposes a {@link OneshotSupplier}. This can be convenient for callers
     * that want to combine multiple suppliers with something like {@link
     * SupplierUtils#waitForAll(Runnable, Supplier[])}.
     *
     * <p>Note that, unlike {@link #runOnTabStateInitialized(TabModelSelector, Callback)}, this
     * approach does not take care to ensure synchronous execution even when things are already
     * satisfied. Depending on the input supplier type, this approach is likely to get stuck on the
     * resulting post from adding the {@link OneShotCallback} observer.
     *
     * @param tabModelSelectorSupplier A supplier of a maybe initialized tab model selector.
     * @return A oneshot supplier that will only be set when initialization is done.
     */
    public static OneshotSupplier<TabModelSelector> onInitializedTabModelSelector(
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier) {
        OneshotSupplierImpl<TabModelSelector> delegate = new OneshotSupplierImpl<>();
        new OneShotCallback<>(
                tabModelSelectorSupplier,
                (tabModelSelector) -> {
                    if (tabModelSelector.isTabStateInitialized()) {
                        delegate.set(tabModelSelector);
                    } else {
                        tabModelSelector.addObserver(
                                new TabModelSelectorObserver() {
                                    @Override
                                    public void onTabStateInitialized() {
                                        tabModelSelector.removeObserver(this);
                                        delegate.set(tabModelSelector);
                                    }
                                });
                    }
                });
        return delegate;
    }

    /**
     * @param tab The {@link Tab} to find the {@link TabModel} for.
     * @return the associated {@link TabModel} if found or null.
     */
    public static @Nullable TabModel getTabModelByTab(Tab tab) {
        final WindowAndroid windowAndroid = tab.getWindowAndroid();
        if (windowAndroid == null) return null;

        // Support archived tab model querying
        final TabModelSelector archivedTabModelSelector =
                ArchivedTabModelSelectorHolder.getInstance(tab.getProfile());
        if (archivedTabModelSelector != null
                && archivedTabModelSelector.getTabById(tab.getId()) != null) {
            return archivedTabModelSelector.getModel(/* incognito= */ false);
        }

        final MonotonicObservableSupplier<TabModelSelector> supplier =
                TabModelSelectorSupplier.from(windowAndroid);
        if (supplier == null) return null;

        final TabModelSelector selector = supplier.get();
        if (selector == null) return null;

        return selector.getModel(tab.isIncognito());
    }

    /** Converts a {@link TabList} to a {@link List} of {@link Tab}s. */
    public static List<Tab> convertTabListToListOfTabs(@Nullable TabList tabList) {
        if (tabList == null) return new ArrayList<>();

        List<Tab> list = new ArrayList<>(tabList.getCount());
        for (Tab tab : tabList) {
            list.add(tab);
        }
        return list;
    }

    /**
     * @param tabIds Tabs IDs to retrieve.
     * @param tabModel Tab model to get them from.
     * @param allowClosing Whether to include tabs when tab.isClosing() == true.
     * @return The list of {@link Tab}s matching the given IDs.
     */
    public static List<Tab> getTabsById(
            Collection<Integer> tabIds, TabModel tabModel, boolean allowClosing) {
        return getTabsById(tabIds, tabModel, allowClosing, null);
    }

    /**
     * @param tabIds Tabs IDs to retrieve.
     * @param tabModel Tab model to get them from.
     * @param allowClosing Whether to include tabs when tab.isClosing() == true.
     * @param predicate An additional condition to filter by.
     * @return The list of {@link Tab}s matching the given IDs and predicate. Invalid IDs are
     *     ignored.
     */
    public static List<Tab> getTabsById(
            Collection<Integer> tabIds,
            TabModel tabModel,
            boolean allowClosing,
            @Nullable Predicate<Tab> predicate) {
        List<Tab> ret = new ArrayList<>(tabIds.size());
        for (Integer tabId : tabIds) {
            Tab tab = tabModel.getTabById(tabId);
            if (tab != null
                    && (allowClosing || !tab.isClosing())
                    && (predicate == null || predicate.test(tab))) {
                ret.add(tab);
            }
        }
        return ret;
    }

    /**
     * @param tabs The {@link Tab}s to get the IDs for.
     * @return The list of tab IDs.
     */
    public static List<Integer> getTabIds(Collection<Tab> tabs) {
        List<Integer> ret = new ArrayList<>(tabs.size());
        for (Tab tab : tabs) {
            ret.add(tab.getId());
        }
        return ret;
    }

    /**
     * Returns an unmodifiable snapshot containing {@code tab} and any foreground partner tabs in
     * the given {@code selector}'s current {@link TabModel}.
     *
     * <p>If {@code selector} is {@code null} or {@code tab} is not among {@code selector}'s
     * foreground tabs (e.g., an early Custom Tab before it is added to a {@link TabModel}, or a
     * non-foreground tab), returns {@code List.of(tab)}.
     *
     * @param tab The {@link Tab} to query.
     * @param selector The {@link TabModelSelector} to query, or {@code null} if not yet
     *     initialized.
     * @return An unmodifiable snapshot list containing {@code tab} and its foreground partners, if
     *     any.
     */
    public static List<Tab> getTabWithForegroundPartners(
            Tab tab, @Nullable TabModelSelector selector) {
        if (selector == null) {
            return List.of(tab);
        }

        List<Tab> foregroundTabs = selector.getForegroundTabsSupplier().get();
        return foregroundTabs.contains(tab) ? List.copyOf(foregroundTabs) : List.of(tab);
    }

    /**
     * Shows all foreground tabs in the current {@link TabModel} of the given {@code selector}.
     *
     * <p>Prefer this over calling {@link Tab#show(int)} directly so all visible panes in a Split
     * View are shown together.
     *
     * @param selector The {@link TabModelSelector} whose current model's foreground tabs should be
     *     shown.
     * @param type The {@link TabSelectionType} passed to {@link Tab#show(int)}.
     */
    public static void showForegroundTabs(TabModelSelector selector, @TabSelectionType int type) {
        showTabs(selector.getForegroundTabsSupplier().get(), type);
    }

    /**
     * Shows {@code tab} and any foreground partner tabs.
     *
     * <p>Prefer this over calling {@link Tab#show(int)} directly when operating on a specific tab
     * that may be detached or in a Split View.
     *
     * @param tab The {@link Tab} to show.
     * @param selector The {@link TabModelSelector} to query, or {@code null} if not yet
     *     initialized.
     * @param type The {@link TabSelectionType} passed to {@link Tab#show(int)}.
     * @see #getTabWithForegroundPartners(Tab, TabModelSelector)
     */
    public static void showTabWithForegroundPartners(
            Tab tab, @Nullable TabModelSelector selector, @TabSelectionType int type) {
        showTabs(getTabWithForegroundPartners(tab, selector), type);
    }

    /**
     * Hides all foreground tabs in the current {@link TabModel} of the given {@code selector}.
     *
     * <p>Prefer this over calling {@link Tab#hide(int)} directly so all visible panes in a Split
     * View are hidden together.
     *
     * @param selector The {@link TabModelSelector} whose current model's foreground tabs should be
     *     hidden.
     * @param type The {@link TabHidingType} passed to {@link Tab#hide(int)}.
     */
    public static void hideForegroundTabs(TabModelSelector selector, @TabHidingType int type) {
        hideTabs(selector.getForegroundTabsSupplier().get(), type);
    }

    /**
     * Hides {@code tab} and any foreground partner tabs.
     *
     * <p>Prefer this over calling {@link Tab#hide(int)} directly when operating on a specific tab
     * that may be detached or in a Split View.
     *
     * @param tab The {@link Tab} to hide.
     * @param selector The {@link TabModelSelector} to query, or {@code null} if not yet
     *     initialized.
     * @param type The {@link TabHidingType} passed to {@link Tab#hide(int)}.
     * @see #getTabWithForegroundPartners(Tab, TabModelSelector)
     */
    public static void hideTabWithForegroundPartners(
            Tab tab, @Nullable TabModelSelector selector, @TabHidingType int type) {
        hideTabs(getTabWithForegroundPartners(tab, selector), type);
    }

    /**
     * Returns whether the given {@link TabModel} contains at least one unpinned tab.
     *
     * @param tabModel The {@link TabModel} to check.
     * @return True if {@code tabModel} has one or more unpinned tabs, false otherwise.
     */
    public static boolean hasUnpinnedTabs(TabModel tabModel) {
        return tabModel.getCount() > tabModel.getPinnedTabsCount();
    }

    /**
     * Returns all unpinned tabs in {@code tabModel}.
     *
     * @param tabModel The {@link TabModel} to enumerate.
     * @return A list of unpinned {@link Tab}s in {@code tabModel}.
     */
    public static List<Tab> getUnpinnedTabs(TabModel tabModel) {
        int count = tabModel.getCount();
        int unpinnedCount = Math.max(0, count - tabModel.getPinnedTabsCount());
        List<Tab> tabs = new ArrayList<>(unpinnedCount);
        for (int i = 0; i < count; i++) {
            Tab tab = tabModel.getTabAt(i);
            if (tab != null && !tab.getIsPinned()) {
                tabs.add(tab);
            }
        }
        return tabs;
    }

    private static void showTabs(List<Tab> tabs, @TabSelectionType int type) {
        for (Tab tab : tabs) {
            if (!tab.isDestroyed() && tab.isHidden()) {
                tab.show(type);
            }
        }
    }

    private static void hideTabs(List<Tab> tabs, @TabHidingType int type) {
        for (Tab tab : tabs) {
            if (!tab.isDestroyed() && !tab.isHidden()) {
                tab.hide(type);
            }
        }
    }
}
