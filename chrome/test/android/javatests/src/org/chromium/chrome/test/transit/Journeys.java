// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import static org.junit.Assert.assertTrue;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.transit.Triggers.noopTo;
import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.content.Intent;
import android.util.Pair;

import org.chromium.base.Log;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.TravelException;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.transit.hub.NewTabGroupDialogFacility;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherGroupCardFacility;
import org.chromium.chrome.test.transit.hub.TabSwitcherListEditorFacility;
import org.chromium.chrome.test.transit.hub.TabSwitcherStation;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabGroupExistsCondition;
import org.chromium.chrome.test.transit.tabmodel.TabThumbnailCondition;
import org.chromium.chrome.test.util.TabBinningUtil;
import org.chromium.chrome.test.util.tabmodel.TabBinList;
import org.chromium.chrome.test.util.tabmodel.TabBinList.TabBinPosition;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/* Helper class for extended multi-stage Trips. */
public class Journeys {
    public static final String TAG = "Journeys";

    /**
     * Make Chrome have {@code numRegularTabs} of regular Tabs and {@code numIncognitoTabs} of
     * incognito tabs with {@code url}. Intermediate tabs are created lazily without renderer
     * initialization (except the first tab on a cross-model switch), and the final tab of each
     * model is loaded in the foreground. Incognito tabs are opened in the same window.
     *
     * @param <T> specific type of {@link CtaPageStation} for all opened tabs.
     * @param startingStation The current active station.
     * @param numRegularTabs The number of regular tabs.
     * @param numIncognitoTabs The number of incognito tabs.
     * @param url The URL to load.
     * @param pageStationFactory A factory method to create the PageStations for each tab.
     * @return the last opened tab's PageStation.
     */
    public static <T extends CtaPageStation> T prepareTabs(
            CtaPageStation startingStation,
            int numRegularTabs,
            int numIncognitoTabs,
            String url,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        return prepareTabsFast(
                startingStation, numRegularTabs, numIncognitoTabs, url, pageStationFactory);
    }

    /**
     * Make Chrome have {@code numRegularTabs} of regular Tabs and {@code numIncognitoTabs} of
     * incognito tabs with {@code url} loaded. Incognito tabs are opened in a separate window.
     *
     * @param <T> specific type of {@link CtaPageStation} for all opened tabs.
     * @param startingStation The current active station.
     * @param numRegularTabs The number of regular tabs.
     * @param numIncognitoTabs The number of incognito tabs.
     * @param url The URL to load.
     * @param pageStationFactory A factory method to create the PageStations for each tab.
     * @return A pair of the last opened regular and incognito tabs' PageStations.
     */
    public static <T extends CtaPageStation> Pair<T, T> prepareTabsSeparateWindows(
            CtaPageStation startingStation,
            int numRegularTabs,
            int numIncognitoTabs,
            String url,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        assertTrue(
                "This method should only be used when incognito tabs are opened in separate window",
                IncognitoUtils.shouldOpenIncognitoAsWindow());
        List<String> regularTabs = getListOfIdenticalUrls(numRegularTabs, url);
        List<String> incognitoTabs = getListOfIdenticalUrls(numIncognitoTabs, url);

        return doPrepareTabs(
                startingStation,
                regularTabs,
                incognitoTabs,
                pageStationFactory,
                /* captureThumbnails= */ false);
    }

    /**
     * Same as {@link #prepareTabs(CtaPageStation, int, int, String, Supplier)}, but loads all tabs
     * and ensures tab thumbnails are captured to disk.
     */
    public static <T extends CtaPageStation> T prepareTabsWithThumbnails(
            CtaPageStation startingStation,
            int numRegularTabs,
            int numIncognitoTabs,
            String url,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        List<String> regularTabs = getListOfIdenticalUrls(numRegularTabs, url);
        List<String> incognitoTabs = getListOfIdenticalUrls(numIncognitoTabs, url);

        Pair<T, T> stations =
                doPrepareTabs(
                        startingStation,
                        regularTabs,
                        incognitoTabs,
                        pageStationFactory,
                        /* captureThumbnails= */ true);
        return stations.second != null ? stations.second : stations.first;
    }

    /**
     * Same as {@link #prepareTabsSeparateWindows(CtaPageStation, int, int, String, Supplier)}, but
     * ensures tab thumbnails are captured to disk.
     */
    public static <T extends CtaPageStation> Pair<T, T> prepareTabsWithThumbnailsSeparateWindows(
            CtaPageStation startingStation,
            int numRegularTabs,
            int numIncognitoTabs,
            String url,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        assertTrue(
                "This method should only be used when incognito tabs are opened in separate window",
                IncognitoUtils.shouldOpenIncognitoAsWindow());
        List<String> regularTabs = getListOfIdenticalUrls(numRegularTabs, url);
        List<String> incognitoTabs = getListOfIdenticalUrls(numIncognitoTabs, url);

        return doPrepareTabs(
                startingStation,
                regularTabs,
                incognitoTabs,
                pageStationFactory,
                /* captureThumbnails= */ true);
    }

    /**
     * Open and display multiple web pages in regular tabs, return the last page.
     *
     * <p>The first URL will be opened in the current active tab, the rest of the URLs will be
     * opened in new tabs.
     */
    public static WebPageStation prepareRegularTabsWithWebPages(
            WebPageStation webPageStation, List<String> urlsToOpen) {
        return doPrepareTabs(
                        webPageStation,
                        urlsToOpen,
                        List.of(),
                        WebPageStation::newBuilder,
                        /* captureThumbnails= */ false)
                .first;
    }

    /**
     * Create {@code numTabs} of {@link Tab}s with {@code url} loaded to Chrome.
     *
     * @param <T> specific type of {@link CtaPageStation} for all opened tabs.
     * @param startingPage The current active station.
     * @param urls The URLs to load.
     * @param isIncognito Whether to open an incognito tab.
     * @param pageStationFactory A factory method to create the PageStations for each tab.
     * @return the last opened tab's {@link CtaPageStation}.
     */
    @SuppressWarnings("unused")
    private static <T extends CtaPageStation> T createTabs(
            final CtaPageStation startingPage,
            List<String> urls,
            boolean isIncognito,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        return doCreateTabs(
                startingPage,
                urls,
                isIncognito,
                pageStationFactory,
                /* captureThumbnails= */ false);
    }

    /** Creates identical tabs and ensures tab thumbnails are captured to disk. */
    public static <T extends CtaPageStation> T createTabsWithThumbnails(
            final CtaPageStation startingPage,
            int numTabs,
            String url,
            boolean isIncognito,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        List<String> urls = getListOfIdenticalUrls(numTabs, url);
        return doCreateTabs(
                startingPage, urls, isIncognito, pageStationFactory, /* captureThumbnails= */ true);
    }

    /** Open and display multiple web pages in regular tabs, return the last page. */
    public static WebPageStation createRegularTabsWithWebPages(
            final CtaPageStation startingPage, List<String> urls) {
        return doCreateTabs(
                startingPage,
                urls,
                /* isIncognito= */ false,
                WebPageStation::newBuilder,
                /* captureThumbnails= */ false);
    }

    /** Open and display multiple web pages in incognito tabs, return the last page. */
    public static WebPageStation createIncognitoTabsWithWebPages(
            final CtaPageStation startingPage, List<String> urls) {
        return doCreateTabs(
                startingPage,
                urls,
                /* isIncognito= */ true,
                () -> WebPageStation.newBuilder().withIncognito(true),
                /* captureThumbnails= */ false);
    }

    /**
     * Create multiple tabs fast by executing all {@link TabCreator#launchUrl} calls in a single UI
     * thread block, completing in one single Public Transit trip. Intermediate tabs are created
     * lazily in the background without renderer initialization (except the first tab on a
     * cross-model switch), and the final tab is opened and loaded in the foreground.
     *
     * @param <T> specific type of {@link CtaPageStation} for all opened tabs.
     * @param startingPage The current active station.
     * @param urls The URLs to load.
     * @param isIncognito Whether to open incognito tabs.
     * @param pageStationFactory A factory method to create the PageStations for each tab.
     * @return the last opened tab's {@link CtaPageStation}.
     */
    public static <T extends CtaPageStation> T createTabsFast(
            CtaPageStation startingPage,
            List<String> urls,
            boolean isIncognito,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        assert !urls.isEmpty();
        int numTabsToOpen = urls.size();
        String lastUrl = urls.get(numTabsToOpen - 1);

        BasePageStation.Builder<T> builder =
                pageStationFactory
                        .get()
                        .withIsOpeningTabs(numTabsToOpen)
                        .withIsSelectingTabs(1)
                        .withIncognito(isIncognito)
                        .withExpectedUrlSubstring(lastUrl);

        return startingPage
                .runOnUiThreadTo(
                        () -> {
                            var tabCreator = startingPage.getActivity().getTabCreator(isIncognito);
                            boolean isCrossModel = isIncognito != startingPage.isIncognito();
                            Intent noRendererIntent = new Intent();
                            noRendererIntent.putExtra(
                                    IntentHandler.EXTRA_DISABLE_INITIALIZE_RENDERER, true);
                            // Use FROM_CHROME_UI without EXTRA_DISABLE_INITIALIZE_RENDERER on a
                            // cross-model first tab (where willOpenInForeground is true, so a
                            // frozen lazy-load tab would have initiallyHidden=false and skip
                            // loadIfNeeded() in TabImpl.show()) and on the final tab (so
                            // !shouldOpenAdjacent appends at the end rather than currentIndex + 1).
                            for (int i = 0; i < numTabsToOpen - 1; i++) {
                                if (i == 0 && isCrossModel) {
                                    tabCreator.launchUrl(urls.get(0), TabLaunchType.FROM_CHROME_UI);
                                } else {
                                    tabCreator.launchUrl(
                                            urls.get(i),
                                            TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND,
                                            noRendererIntent,
                                            /* intentTimestamp= */ 0);
                                }
                            }
                            tabCreator.launchUrl(lastUrl, TabLaunchType.FROM_CHROME_UI);
                        })
                .arriveAt(builder.build());
    }

    /**
     * Make Chrome have {@code numRegularTabs} of regular Tabs and {@code numIncognitoTabs} of
     * incognito tabs with {@code url} fast in a minimal number of Public Transit trips.
     * Intermediate tabs are created lazily without renderer initialization (except the first tab on
     * a cross-model switch), and the final tab of each model is loaded in the foreground.
     *
     * @param <T> specific type of {@link CtaPageStation} for all opened tabs.
     * @param startingStation The current active station.
     * @param numRegularTabs The number of regular tabs.
     * @param numIncognitoTabs The number of incognito tabs.
     * @param url The URL to load.
     * @param pageStationFactory A factory method to create the PageStations for each tab.
     * @return the last opened tab's PageStation.
     */
    public static <T extends CtaPageStation> T prepareTabsFast(
            CtaPageStation startingStation,
            int numRegularTabs,
            int numIncognitoTabs,
            String url,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        List<String> regularTabs = getListOfIdenticalUrls(numRegularTabs, url);
        List<String> incognitoTabs = getListOfIdenticalUrls(numIncognitoTabs, url);

        Pair<T, T> stations =
                doPrepareTabsFast(startingStation, regularTabs, incognitoTabs, pageStationFactory);
        return stations.second != null ? stations.second : stations.first;
    }

    private static <T extends CtaPageStation> Pair<T, T> doPrepareTabsFast(
            CtaPageStation startingStation,
            List<String> urlsForRegularTabs,
            List<String> urlsForIncognitoTabs,
            Supplier<BasePageStation.Builder<T>> pageStationFactory) {
        assert urlsForRegularTabs.size() >= 1;
        TabModelSelector tabModelSelector = startingStation.getTabModelSelector();
        int currentTabCount =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ false));
        int currentIncognitoTabCount =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ true));
        T station =
                startingStation.loadPageProgrammatically(
                        urlsForRegularTabs.get(0), pageStationFactory.get());
        T stationIncognito = null;
        // One tab already exists.
        if (urlsForRegularTabs.size() > 1) {
            List<String> urlsForRegularTabsMinusFirst =
                    urlsForRegularTabs.subList(1, urlsForRegularTabs.size());
            station =
                    createTabsFast(
                            station,
                            urlsForRegularTabsMinusFirst,
                            /* isIncognito= */ false,
                            pageStationFactory);
        }
        if (urlsForIncognitoTabs.size() > 0) {
            stationIncognito =
                    createTabsFast(
                            station,
                            urlsForIncognitoTabs,
                            /* isIncognito= */ true,
                            pageStationFactory);
        }
        return new Pair<>(station, stationIncognito);
    }

    // TODO(crbug.com/411430975): Open all tabs at once instead of one by one.
    private static <T extends CtaPageStation> Pair<T, T> doPrepareTabs(
            CtaPageStation startingStation,
            List<String> urlsForRegularTabs,
            List<String> urlsForIncognitoTabs,
            Supplier<BasePageStation.Builder<T>> pageStationFactory,
            boolean captureThumbnails) {
        assert urlsForRegularTabs.size() >= 1;
        TabModelSelector tabModelSelector = startingStation.getTabModelSelector();
        int currentTabCount =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ false));
        int currentIncognitoTabCount =
                getTabCountOnUiThread(tabModelSelector.getModel(/* incognito= */ true));
        assert currentTabCount == 1;
        assert currentIncognitoTabCount == 0;
        T station =
                startingStation.loadPageProgrammatically(
                        urlsForRegularTabs.get(0), pageStationFactory.get());
        T stationIncognito = null;
        // One tab already exists.
        if (urlsForRegularTabs.size() > 1) {
            var urlsForRegularTabsMinusFirst = new ArrayList<>(urlsForRegularTabs);
            urlsForRegularTabsMinusFirst.remove(0);
            station =
                    doCreateTabs(
                            station,
                            urlsForRegularTabsMinusFirst,
                            /* isIncognito= */ false,
                            pageStationFactory,
                            captureThumbnails);
        }
        if (urlsForIncognitoTabs.size() > 0) {
            stationIncognito =
                    doCreateTabs(
                            station,
                            urlsForIncognitoTabs,
                            /* isIncognito= */ true,
                            pageStationFactory,
                            captureThumbnails);
        }
        return new Pair<>(station, stationIncognito);
    }

    // Each assignment to currentPage in the loop uses pageStationFactory, which produces T.
    @SuppressWarnings("unchecked")
    private static <T extends CtaPageStation> T doCreateTabs(
            final CtaPageStation startingPage,
            List<String> urls,
            boolean isIncognito,
            Supplier<BasePageStation.Builder<T>> pageStationFactory,
            boolean captureThumbnails) {
        assert !urls.isEmpty();

        TabModelSelector tabModelSelector = startingPage.getTabModelSelector();

        CtaPageStation currentPage = startingPage;
        for (int i = 0; i < urls.size(); i++) {
            String url = urls.get(i);
            CtaPageStation previousPage = currentPage;
            Tab previousTab = previousPage.loadedTabElement.value();
            if (i == 0 && startingPage.isIncognito() && !isIncognito) {
                currentPage =
                        currentPage
                                .openNewTabFast()
                                .loadPageProgrammatically(url, pageStationFactory.get());
            } else if (i == 0 && !startingPage.isIncognito() && isIncognito) {
                currentPage =
                        currentPage
                                .openNewIncognitoTabOrWindowFast()
                                .loadPageProgrammatically(url, pageStationFactory.get());
            } else {
                currentPage = currentPage.openFakeLink(url, pageStationFactory.get());
            }

            if (!captureThumbnails || previousTab.isIncognitoBranded() != isIncognito) {
                continue;
            }

            boolean tryToFixThumbnail = false;
            try {
                noopTo().waitFor(
                                TabThumbnailCondition.etc1(tabModelSelector, previousTab),
                                TabThumbnailCondition.jpeg(tabModelSelector, previousTab));
            } catch (TravelException e) {
                tryToFixThumbnail = true;
            }

            if (tryToFixThumbnail) {
                Log.w(
                        TAG,
                        "Missing previous tab's thumbnail (index %d, id %d), try to fix by"
                                + " selecting it",
                        i,
                        previousTab.getId());

                Tab tabToComeBackTo = currentPage.loadedTabElement.value();
                CtaPageStation previousPageAgain =
                        currentPage.selectTabFast(previousTab, CtaPageStation::newGenericBuilder);
                currentPage = previousPageAgain.selectTabFast(tabToComeBackTo, pageStationFactory);

                noopTo().waitFor(
                                TabThumbnailCondition.etc1(tabModelSelector, previousTab),
                                TabThumbnailCondition.jpeg(tabModelSelector, previousTab));
            }
        }
        return (T) currentPage;
    }

    /**
     * Merge all tabs in the current TabModel from a TabSwitcherStation into a single tab group.
     *
     * @param tabSwitcher the TabSwitcherStation we will be merging tabs for.
     * @return the facility representing the tab group card created as a result of merging tabs.
     */
    public static TabSwitcherGroupCardFacility mergeAllTabsToNewGroup(
            TabSwitcherStation tabSwitcher) {
        TabModel tabModel = tabSwitcher.tabModelElement.value();
        List<Tab> tabs =
                runOnUiThreadBlocking(() -> TabModelUtils.convertTabListToListOfTabs(tabModel));
        return mergeTabsToNewGroup(tabSwitcher, tabs);
    }

    /**
     * Merge a list of tabs in the current TabModel from a TabSwitcherStation into a single tab
     * group.
     *
     * @param tabSwitcher the TabSwitcherStation we will be merging tabs for.
     * @param tabs a list of tabs to be merged.
     * @return the facility representing the tab group card created as a result of merging tabs.
     */
    public static TabSwitcherGroupCardFacility mergeTabsToNewGroup(
            TabSwitcherStation tabSwitcher, List<Tab> tabs) {
        return mergeTabsToNewGroup(tabSwitcher, tabs, /* groupTitle= */ null);
    }

    /**
     * Merges a list of tabs into a new tab group with an optional custom title.
     *
     * @param tabSwitcher the TabSwitcherStation we will be merging tabs for.
     * @param tabs a list of tabs to be merged.
     * @param groupTitle optional custom title to input in the NewTabGroupDialogFacility.
     * @return the facility representing the tab group card created as a result of merging tabs.
     */
    public static TabSwitcherGroupCardFacility mergeTabsToNewGroup(
            TabSwitcherStation tabSwitcher, List<Tab> tabs, @Nullable String groupTitle) {
        assert !tabs.isEmpty();
        TabModel currentModel = tabSwitcher.tabModelElement.value();
        TabSwitcherListEditorFacility editor = tabSwitcher.openAppMenu().clickSelectTabs();

        TabBinList tabBinList =
                runOnUiThreadBlocking(() -> TabBinningUtil.binTabsByCard(currentModel));
        for (Tab tab : tabs) {
            TabBinPosition tabPosition = tabBinList.tabIdToPositionMap.get(tab.getId());
            assert tabPosition != null;

            int tabCardIndex = tabPosition.cardIndexInTabSwitcher;
            int tabId = tab.getId();
            editor = editor.addTabToSelection(tabCardIndex, tabId);
        }

        NewTabGroupDialogFacility<?> dialog = editor.openAppMenuWithEditor().groupTabs();
        if (groupTitle != null) {
            dialog = dialog.inputName(groupTitle);
        }
        TabSwitcherGroupCardFacility groupCard = dialog.pressDone();

        verifyTabGroupMergeSuccessful(tabs, currentModel);
        return groupCard;
    }

    /**
     * Same as {@link #mergeTabsToGroupProgrammatically(CtaPageStation, List)}, merging {@code
     * sourceTab} (or its whole tab group) into {@code destinationTab}'s tab group.
     */
    public static void mergeTabsToGroupProgrammatically(
            CtaPageStation page, Tab sourceTab, Tab destinationTab) {
        mergeTabsToGroupProgrammatically(page, List.of(destinationTab, sourceTab));
    }

    /**
     * Merges {@code tabs} (and any tab groups they belong to) into the first tab's group
     * programmatically, without going through the UI or showing an undo snackbar, and waits for the
     * merged group to exist.
     *
     * <p>Passing a single-element list creates a single-tab group containing that tab.
     *
     * <p>Use this for tests where grouping tabs is only setup. Use {@link
     * #mergeTabsToNewGroup(TabSwitcherStation, List)} to group tabs through the tab switcher UI.
     *
     * @param page The current active station.
     * @param tabs Non-empty list of tabs (or groups) to merge into {@code tabs.get(0)}'s group.
     */
    public static void mergeTabsToGroupProgrammatically(CtaPageStation page, List<Tab> tabs) {
        assert !tabs.isEmpty();
        Tab destinationTab = tabs.get(0);
        assert destinationTab.isIncognitoBranded() == page.isIncognito();
        for (int i = 1; i < tabs.size(); i++) {
            assert tabs.get(i).isIncognitoBranded() == destinationTab.isIncognitoBranded();
        }
        TabModel tabModel = page.getTabModel();
        List<Tab> tabsToMerge = new ArrayList<>();
        Set<Integer> expectedTabIdSet = new HashSet<>();
        runOnUiThreadBlocking(
                () -> {
                    for (Tab tab : getTabsInGroupOrSelf(tabModel, destinationTab)) {
                        expectedTabIdSet.add(tab.getId());
                    }
                    for (int i = 1; i < tabs.size(); i++) {
                        for (Tab tab : getTabsInGroupOrSelf(tabModel, tabs.get(i))) {
                            if (expectedTabIdSet.add(tab.getId())) {
                                tabsToMerge.add(tab);
                            }
                        }
                    }
                });
        List<Integer> expectedTabIds = new ArrayList<>(expectedTabIdSet);
        Collections.sort(expectedTabIds);

        page.runOnUiThreadTo(
                        () ->
                                tabModel.mergeListOfTabsToGroup(
                                        tabsToMerge,
                                        destinationTab,
                                        TabGroupMergeNotificationType.DONT_NOTIFY))
                .waitFor(new TabGroupExistsCondition(page.tabModelElement, expectedTabIds));
    }

    private static List<Tab> getTabsInGroupOrSelf(TabModel tabModel, Tab tab) {
        TabGroupId tabGroupId = tab.getTabGroupId();
        return tabGroupId != null ? tabModel.getTabsInGroup(tabGroupId) : List.of(tab);
    }

    /**
     * Outcome: the new tab group creation UI flow begins, showing the new tab group dialog and the
     * soft keyboard. See {@link TabGroupCreationUiDelegate}.
     *
     * @param <HostStationT> The type of station this is scoped to.
     */
    public static <HostStationT extends ChromeActivityTabModelBoundStation<ChromeTabbedActivity>>
            Outcome<NewTabGroupDialogFacility<HostStationT>> newTabGroupUiFlow() {
        SoftKeyboardFacility softKeyboard = new SoftKeyboardFacility();
        return Outcome.enter(new NewTabGroupDialogFacility<HostStationT>(softKeyboard))
                .and(softKeyboard);
    }

    /**
     * Creates a tab group of {@code numTabs} new tabs with the given title and closes (hides) it so
     * it remains saved in {@code TabGroupSyncService} with no local tab group ID.
     *
     * @param startPage The starting {@link CtaPageStation}.
     * @param groupTitle The title to assign to the saved tab group.
     * @param numTabs The number of tabs to create and merge into the group.
     * @return The {@link RegularTabSwitcherStation} after the group closure has been committed.
     */
    public static RegularTabSwitcherStation createAndHideSavedTabGroup(
            CtaPageStation startPage, String groupTitle, int numTabs) {
        assert numTabs >= 1;
        CtaPageStation currentPage = startPage;
        List<Tab> tabsToGroup = new ArrayList<>(numTabs);
        for (int i = 0; i < numTabs; i++) {
            currentPage = currentPage.openNewTabFast();
            tabsToGroup.add(currentPage.loadedTabElement.value());
        }

        RegularTabSwitcherStation tabSwitcher = currentPage.openRegularTabSwitcher();
        TabSwitcherGroupCardFacility groupCard =
                mergeTabsToNewGroup(tabSwitcher, tabsToGroup, groupTitle);
        groupCard.openAppMenu().closeRegularTabGroup().dismissProgrammatically();

        return tabSwitcher;
    }

    /**
     * Verifies that the merger of several tabs into a tab group is correct.
     *
     * @param tabs the list of tabs that have been merged.
     * @param currentModel the TabModel containing the list of tabs that have been merged.
     */
    private static void verifyTabGroupMergeSuccessful(List<Tab> tabs, TabModel currentModel) {
        List<TabGroupId> tabGroupIdsOfGroupedTabs = new ArrayList<>();
        for (Tab tab : tabs) {
            int id = tab.getId();
            Tab tabById = runOnUiThreadBlocking(() -> currentModel.getTabById(id));
            if (tabById != null) {
                TabGroupId tabGroupId = tabById.getTabGroupId();
                tabGroupIdsOfGroupedTabs.add(tabGroupId);
            }
        }

        assert tabGroupIdsOfGroupedTabs.size() == tabs.size();

        // Assert all group IDs are the same.
        TabGroupId baseTabGroupId = tabGroupIdsOfGroupedTabs.get(0);
        for (TabGroupId tabGroupId : tabGroupIdsOfGroupedTabs) {
            assert Objects.equals(baseTabGroupId, tabGroupId);
        }
    }

    private static List<String> getListOfIdenticalUrls(int n, String url) {
        List<String> regularTabs = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            regularTabs.add(url);
        }
        return regularTabs;
    }
}
