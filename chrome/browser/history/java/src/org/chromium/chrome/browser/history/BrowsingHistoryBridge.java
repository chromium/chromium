// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.history.HistoryProvider.ClientGroup;
import org.chromium.chrome.browser.history.HistoryProvider.TimePeriodOption;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browsing_data.DeleteBrowsingDataAction;
import org.chromium.components.critical_actions.ActionType;
import org.chromium.components.critical_actions.OpenConversationResult;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** The JNI bridge for Android to fetch and manipulate browsing history. */
@NullMarked
public class BrowsingHistoryBridge implements HistoryProvider {
    @JniType("::BrowsingHistoryBridge")
    interface NativeBrowsingHistoryBridge extends JniTypeToken {}

    // Drops pending openCriticalActionConversation() callbacks on destroy().
    private final CallbackController mCallbackController = new CallbackController();
    private @Nullable BrowsingHistoryObserver mObserver;
    private @Nullable JniUniquePtr<NativeBrowsingHistoryBridge> mNativeHistoryBridge;
    private boolean mRemovingItems;
    private boolean mHasPendingRemoveRequest;

    public BrowsingHistoryBridge(Profile profile) {
        assert !profile.isOffTheRecord();
        mNativeHistoryBridge = BrowsingHistoryBridgeJni.get().init(this, profile);
    }

    @Override
    public void setObserver(BrowsingHistoryObserver observer) {
        mObserver = observer;
    }

    @Override
    public void destroy() {
        if (mNativeHistoryBridge != null) {
            mNativeHistoryBridge.destroy();
            mNativeHistoryBridge = null;
            // Must stay inside the check, as CallbackController#destroy() asserts if called twice.
            mCallbackController.destroy();
        }
    }

    @Override
    public void queryHistory(String query, QueryOptions options) {
        BrowsingHistoryBridgeJni.get()
                .queryHistory(
                        assumeNonNull(mNativeHistoryBridge),
                        new ArrayList<>(),
                        query,
                        options.appId,
                        options.hostName,
                        options.clientIds,
                        options.includeUserVisits,
                        options.includeActorVisits,
                        options.beginTimeMs,
                        options.endTimeMs);
    }

    @Override
    public void queryHistoryContinuation() {
        BrowsingHistoryBridgeJni.get()
                .queryHistoryContinuation(assumeNonNull(mNativeHistoryBridge), new ArrayList<>());
    }

    @Override
    public void retryPendingWebHistoryNow() {
        if (mNativeHistoryBridge == null) return;
        BrowsingHistoryBridgeJni.get().retryPendingWebHistoryNow(mNativeHistoryBridge);
    }

    @Override
    public void queryApps() {
        BrowsingHistoryBridgeJni.get().getAllAppIds(assumeNonNull(mNativeHistoryBridge));
        // Native will call onQueryAppsComplete asynchronously.
    }

    @Override
    public void queryClients() {
        List<ClientGroup> clients =
                BrowsingHistoryBridgeJni.get().getAllClients(assumeNonNull(mNativeHistoryBridge));
        if (mObserver != null) mObserver.onQueryClientsComplete(clients);
    }

    @CalledByNative
    public static ClientGroup createClientGroup(
            @JniType("std::vector<std::string>") List<String> clientIds,
            @JniType("std::string") String clientName) {
        return new ClientGroup(clientIds, clientName);
    }

    @Override
    public void queryTimePeriodOptions() {
        List<TimePeriodOption> options = BrowsingHistoryBridgeJni.get().getTimePeriodOptions();
        if (mObserver != null) mObserver.onQueryTimePeriodOptionsComplete(options);
    }

    @CalledByNative
    public static TimePeriodOption createTimePeriodOption(
            @TimePeriodOptionId int id,
            @JniType("std::u16string") String label,
            long beginTimeMs,
            long endTimeMs) {
        return new TimePeriodOption(id, label, beginTimeMs, endTimeMs);
    }

    @Override
    public void getLastVisitToHostBeforeRecentNavigations(
            String hostName, Callback<Long> callback) {
        BrowsingHistoryBridgeJni.get()
                .getLastVisitToHostBeforeRecentNavigations(
                        assumeNonNull(mNativeHistoryBridge), hostName, callback);
    }

    @Override
    public void markItemForRemoval(HistoryItem item) {
        BrowsingHistoryBridgeJni.get()
                .markItemForRemoval(
                        assumeNonNull(mNativeHistoryBridge),
                        item.getUrl(),
                        item.getAppId(),
                        item.getAllTimestamps());
    }

    @Override
    public void removeItems() {
        // Only one remove request may be in-flight at any given time. If items are currently being
        // removed, queue the new request and return early.
        if (mRemovingItems) {
            mHasPendingRemoveRequest = true;
            return;
        }
        mRemovingItems = true;
        mHasPendingRemoveRequest = false;

        RecordHistogram.recordEnumeratedHistogram(
                "Privacy.DeleteBrowsingData.Action",
                DeleteBrowsingDataAction.HISTORY_PAGE_ENTRIES,
                DeleteBrowsingDataAction.MAX_VALUE + 1);

        BrowsingHistoryBridgeJni.get().removeItems(assumeNonNull(mNativeHistoryBridge));
    }

    @Override
    public void openCriticalActionConversation(
            String criticalActionId,
            @Nullable Tab tab,
            Callback<@OpenConversationResult Integer> callback) {
        // A destroyed or uninitialized tab would reach native as a null TabAndroid*, which means
        // that no tab was requested, so the conversation would open on another window's tab.
        if (mNativeHistoryBridge == null
                || (tab != null && (tab.isDestroyed() || !tab.isInitialized()))) {
            callback.onResult(OpenConversationResult.ERROR_INTERNAL);
            return;
        }
        BrowsingHistoryBridgeJni.get()
                .openCriticalActionConversation(
                        mNativeHistoryBridge,
                        criticalActionId,
                        tab,
                        mCallbackController.makeCancelable(callback));
    }

    @CalledByNative
    public static void createHistoryItemAndAddToList(
            List<HistoryItem> items,
            @JniType("GURL") GURL url,
            @JniType("std::u16string") String domain,
            @JniType("std::u16string") String title,
            @JniType("std::optional<std::string>") @Nullable String appId,
            long mostRecentJavaTimestamp,
            @JniType("std::vector<GURL>") List<GURL> urls,
            @JniType("std::vector<std::vector<int64_t>>") List<long[]> nativeTimestampsList,
            boolean blockedVisit,
            boolean isActorVisit,
            @JniType("std::vector<critical_actions::CriticalActionEntry>")
                    List<CriticalAction> criticalActions) {
        assert urls.size() == nativeTimestampsList.size();
        Map<GURL, long[]> allTimestamps = new HashMap<>();
        for (int i = 0; i < urls.size(); i++) {
            allTimestamps.put(urls.get(i), nativeTimestampsList.get(i));
        }
        items.add(
                new HistoryItem(
                        url,
                        domain,
                        title,
                        appId,
                        mostRecentJavaTimestamp,
                        allTimestamps,
                        blockedVisit,
                        isActorVisit,
                        criticalActions));
    }

    @CalledByNative
    public static CriticalAction createCriticalAction(
            @JniType("std::string") String id,
            @ActionType int actionType,
            @JniType("std::string") String label,
            @JniType("std::string") String tooltip) {
        return new CriticalAction(id, actionType, label, tooltip);
    }

    @CalledByNative
    public void onQueryHistoryComplete(List<HistoryItem> items, boolean hasMorePotentialMatches) {
        if (mObserver != null) mObserver.onQueryHistoryComplete(items, hasMorePotentialMatches);
    }

    @CalledByNative
    public void onQueryAppsComplete(@JniType("std::vector<std::string>") List<String> items) {
        if (mObserver != null) mObserver.onQueryAppsComplete(items);
    }

    @CalledByNative
    public void onRemoveComplete() {
        mRemovingItems = false;
        if (mHasPendingRemoveRequest) removeItems();
    }

    @CalledByNative
    public void onRemoveFailed() {
        mRemovingItems = false;
        if (mHasPendingRemoveRequest) removeItems();
        // TODO(twellington): handle remove failures.
    }

    @CalledByNative
    public void onHistoryDeleted() {
        if (mObserver != null) mObserver.onHistoryDeleted();
    }

    @CalledByNative
    public void hasOtherFormsOfBrowsingData(boolean hasOtherForms) {
        if (mObserver != null) {
            mObserver.hasOtherFormsOfBrowsingData(hasOtherForms);
        }
    }

    public static boolean isBrowsingHistoryFilterByDeviceEnabled() {
        return BrowsingHistoryBridgeJni.get().isBrowsingHistoryFilterByDeviceEnabled();
    }

    /**
     * Queries the native {@code HistoryService} for the cached page title associated with {@code
     * url}, invoking {@code callback} with the title string or an empty string if unavailable.
     *
     * @param profile The {@link Profile} whose history database to query.
     * @param url The {@link GURL} to look up.
     * @param callback Callback invoked asynchronously with the resolved page title.
     */
    public static void getPageTitleForUrl(Profile profile, GURL url, Callback<String> callback) {
        BrowsingHistoryBridgeJni.get().getPageTitleForUrl(profile, url, callback);
    }

    /**
     * Writes a page visit with an explicit timestamp directly to the native {@code HistoryService}
     * for tests (such as WebUI history render tests) that query C++ {@code HistoryService} and
     * require deterministic timestamps.
     */
    public static void addPageToHistoryForTesting(
            Profile profile, GURL url, String title, long visitTimeMs) {
        BrowsingHistoryBridgeJni.get()
                .addPageToHistoryForTesting(profile, url, title, visitTimeMs); // IN-TEST
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeBrowsingHistoryBridge> init(
                BrowsingHistoryBridge self, @JniType("Profile*") Profile profile);

        boolean isBrowsingHistoryFilterByDeviceEnabled();

        void queryHistory(
                JniPtr<NativeBrowsingHistoryBridge> self,
                List<HistoryItem> historyItems,
                @JniType("std::u16string") String query,
                @JniType("std::optional<std::string>") @Nullable String appId,
                @JniType("std::optional<std::string>") @Nullable String hostnameSuffix,
                @JniType("std::vector<std::string>") List<String> clientIds,
                boolean includeUserVisits,
                boolean includeActorVisits,
                long beginTimeMs,
                long endTimeMs);

        void queryHistoryContinuation(
                JniPtr<NativeBrowsingHistoryBridge> self, List<HistoryItem> historyItems);

        void retryPendingWebHistoryNow(JniPtr<NativeBrowsingHistoryBridge> self);

        void getLastVisitToHostBeforeRecentNavigations(
                JniPtr<NativeBrowsingHistoryBridge> self,
                @JniType("std::string") String hostName,
                Callback<Long> callback);

        /**
         * Marks a history item for removal.
         *
         * @param url Primary URL of the history item entry.
         * @param appId ID of the app that generated the item, if any.
         * @param nativeTimestampsMap Map of URLs (primary and any grouped similar visit URLs) to
         *     their native microsecond visit timestamps.
         */
        void markItemForRemoval(
                JniPtr<NativeBrowsingHistoryBridge> self,
                @JniType("GURL") GURL url,
                @JniType("std::optional<std::string>") @Nullable String appId,
                @JniType("std::map<GURL, std::vector<int64_t>>")
                        Map<GURL, long[]> nativeTimestampsMap);

        void removeItems(JniPtr<NativeBrowsingHistoryBridge> self);

        void openCriticalActionConversation(
                JniPtr<NativeBrowsingHistoryBridge> self,
                @JniType("std::string") String criticalActionId,
                @JniType("TabAndroid*") @Nullable Tab tab,
                Callback<@OpenConversationResult Integer> callback);

        void getAllAppIds(JniPtr<NativeBrowsingHistoryBridge> self);

        @JniType("std::vector<history::BrowsingHistoryService::ClientGroup>")
        List<ClientGroup> getAllClients(JniPtr<NativeBrowsingHistoryBridge> self);

        @JniType("std::vector<history::TimePeriodOption>")
        List<TimePeriodOption> getTimePeriodOptions();

        void getPageTitleForUrl(
                @JniType("Profile*") Profile profile,
                @JniType("GURL") GURL url,
                @JniType("base::OnceCallback<void(const std::string&)>") Callback<String> callback);

        void addPageToHistoryForTesting( // IN-TEST
                @JniType("Profile*") Profile profile,
                @JniType("GURL") GURL url,
                @JniType("std::u16string") String title,
                long visitTimeMs);
    }
}
