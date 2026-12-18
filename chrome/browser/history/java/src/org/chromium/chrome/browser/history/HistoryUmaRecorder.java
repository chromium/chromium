// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;

/** UMA/Histogram recorder for history UI. */
@NullMarked
public class HistoryUmaRecorder {
    private static final String METRICS_PREFIX = "Android.HistoryPage.";

    protected void recordUserAction(String action) {
        RecordUserAction.record(getPrefix() + action);
    }

    /** Records the given action, prepending "Search." if addSearchPrefix is true. */
    private void recordActionWithCorrectSearchPrefix(boolean addSearchPrefix, String action) {
        StringBuilder name = new StringBuilder();
        if (addSearchPrefix) name.append("Search.");
        name.append(action);
        recordUserAction(name.toString());
    }

    /** Returns the string to be prefixed to the action to build the right name. */
    public String getPrefix() {
        return METRICS_PREFIX;
    }

    /** Record the action that opens history UI surface. */
    public void recordOpenHistory() {
        recordUserAction("Show");
    }

    /** Record the action that taps on search from history. */
    public void recordSearchHistory() {
        recordUserAction("Search");
    }

    /**
     * Record the action that opens a history item.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordOpenItem(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "OpenItem");
    }

    /**
     * Record the action that removes a history item.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordRemoveItem(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "RemoveItem");
    }

    /**
     * Record the action that links are selected.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordSelectionEstablished(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "SelectionEstablished");
    }

    /**
     * Record the action that selected links are deleted.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordRemoveSelected(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "RemoveSelected");
    }

    /**
     * Record the action that user copies the selected link.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordCopyLink(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "CopyLink");
    }

    /**
     * Record the action that the selected links are being opened to new tabs.
     *
     * @param isSearching Whether the UI is in search mode.
     * @param isIncognito Whether the action is triggered for incognito tab.
     */
    public void recordOpenInTabs(boolean isSearching, boolean isIncognito) {
        recordActionWithCorrectSearchPrefix(
                isSearching, "OpenSelected" + (isIncognito ? "Incognito" : ""));
    }

    /**
     * Record that action that UI is scrolled to load more entries.
     *
     * @param isSearching Whether the UI is in search mode.
     */
    public void recordLoadMoreOnScroll(boolean isSearching) {
        recordActionWithCorrectSearchPrefix(isSearching, "LoadMoreOnScroll");
    }

    /** Record the action that navigates to Chrome BrApp history from in-app history. */
    public void recordOpenFullHistory() {
        // Do nothing for browser history UI.
    }

    /** Record the action for clear browsing data. */
    public void recordClearBrowsingData() {
        recordUserAction("ClearBrowsingData");
    }

    /**
     * Record the time taken to query app list to the local database.
     *
     * @param timeMs Query time.
     */
    public void recordQueryAppDuration(long timeMs) {
        RecordHistogram.recordTimesHistogram("History.QueryAppDuration", timeMs);
    }

    /** Record the user action of opening the app filter sheet. */
    public void recordAppFilterSheetOpened() {
        recordUserAction("OpenAppFilterSheet");
    }

    /** Record the user action of selecting an app filter. */
    public void recordAppFilterSelected() {
        recordUserAction("AppFilterSelected");
    }

    /** Record the user action of opening the host filter sheet. */
    public void recordHostFilterSheetOpened() {
        recordUserAction("OpenHostFilterSheet");
    }

    /** Record the user action of selecting a host filter. */
    public void recordHostFilterSelected() {
        recordUserAction("HostFilterSelected");
    }

    /** Record the user action of opening the device filter sheet. */
    public void recordDeviceFilterSheetOpened() {
        recordUserAction("OpenDeviceFilterSheet");
    }

    /** Record the user action of selecting a device filter. */
    public void recordDeviceFilterSelected() {
        recordUserAction("DeviceFilterSelected");
    }

    /** Record the user action of opening the actor filter sheet. */
    public void recordActorFilterSheetOpened() {
        recordUserAction("OpenActorFilterSheet");
    }

    /** Record the user action of selecting an actor filter. */
    public void recordActorFilterSelected() {
        recordUserAction("ActorFilterSelected");
    }

    /** Record the user action of clearing all applied filters. */
    public void recordClearAllFilters() {
        recordUserAction("ClearAllFilters");
    }

    /**
     * Record the user action of clicking the header of a visit's critical actions to open their
     * Gemini conversation.
     */
    public void recordCriticalActionsGoToGeminiChat() {
        recordUserAction("CriticalActionsGoToGeminiChat");
    }

    /**
     * Record the user action of clicking the header of a visit's critical actions to open Gemini
     * Apps Activity, when chat linkouts are disabled.
     */
    public void recordCriticalActionsReviewGeminiActivity() {
        recordUserAction("CriticalActionsReviewGeminiActivity");
    }

    /** Record the user action of opening the time period filter sheet. */
    public void recordTimePeriodFilterSheetOpened() {
        recordUserAction("OpenTimePeriodFilterSheet");
    }

    /**
     * Record the time period option the user selected in the time period filter.
     *
     * @param optionId The selected option, or {@link TimePeriodOptionId#ALL_TIME} if the filter was
     *     deselected.
     */
    public void recordTimePeriodFilterSelected(@TimePeriodOptionId int optionId) {
        RecordHistogram.recordEnumeratedHistogram(
                METRICS_PREFIX + "TimePeriodFilterSelected",
                optionId,
                TimePeriodOptionId.MAX_VALUE + 1);
    }

    /**
     * Record the duration in milliseconds to query browsing history entries.
     *
     * @param durationMs The query duration in milliseconds.
     */
    public void recordQueryDuration(long durationMs) {
        RecordHistogram.recordTimesHistogram(getPrefix() + "QueryDuration", durationMs);
    }

    /**
     * Record the time to first visible content for browsing history in milliseconds.
     *
     * @param durationMs The time to first visible content in milliseconds.
     */
    public void recordTimeToFirstVisibleContent(long durationMs) {
        RecordHistogram.recordTimesHistogram(getPrefix() + "TimeToFirstVisibleContent", durationMs);
    }
}
