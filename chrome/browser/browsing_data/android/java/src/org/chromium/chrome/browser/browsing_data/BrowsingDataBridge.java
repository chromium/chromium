// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browsing_data;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.components.browsing_data.content.BrowsingDataModel;

/**
 * Communicates between ClearBrowsingData, ImportantSitesUtils (C++) and ClearBrowsingDataFragment
 * (Java UI).
 */
@NullMarked
public final class BrowsingDataBridge {
    private static final ProfileKeyedMap<BrowsingDataBridge> sProfileMap =
            new ProfileKeyedMap<>(ProfileKeyedMap.noRequiredCleanupAction());

    private final Profile mProfile;

    /**
     * Delegate allowing the archived tabs subsystem to initialize and hold a lease while {@link
     * BrowsingDataType#TABS} browsing data is cleared. Implementations are discovered via {@link
     * ServiceLoaderUtil#maybeCreate} (annotated with {@code @ServiceImpl}).
     */
    public interface ArchivedTabsLeaseDelegate {
        /**
         * Prepares archived tabs for {@code profile} and invokes {@code onReady} strictly once on
         * the UI thread (including on timeout or teardown), transferring ownership of any returned
         * non-null {@link Destroyable} lease (which the caller destroys once native clearing
         * completes) or {@code null} if no lease is needed.
         */
        void runWithArchivedTabsReady(Profile profile, Callback<@Nullable Destroyable> onReady);
    }

    /** Interface for a class that is listening to clear browser data events. */
    public interface OnClearBrowsingDataListener {
        @CalledByNative
        void onBrowsingDataCleared();
    }

    /** Interface for a class that is fetching important site information. */
    public interface ImportantSitesCallback {
        /**
         * Called when the list of important registerable domains has been fetched from cpp. See
         * net/base/registry_controlled_domains/registry_controlled_domain.h for more details on
         * registrable domains and the current list of effective eTLDs.
         *
         * @param domains Important registerable domains.
         * @param exampleOrigins Example origins for each domain. These can be used to retrieve
         *     favicons.
         * @param importantReasons Bitfield of reasons why this domain was selected. Pass this back
         *     to clearBrowinsgData so we can record metrics.
         * @param dialogDisabled If the important dialog has been ignored too many times and should
         *     not be shown.
         */
        @CalledByNative
        void onImportantRegisterableDomainsReady(
                @JniType("std::vector<std::string>") String[] domains,
                @JniType("std::vector<std::string>") String[] exampleOrigins,
                @JniType("std::vector<int32_t>") int[] importantReasons,
                boolean dialogDisabled);
    }

    /**
     * Interface to a class that receives callbacks instructing it to inform the user about other
     * forms of browsing history.
     */
    public interface OtherFormsOfBrowsingHistoryListener {
        /**
         * Called by the web history service when it discovers that other forms of browsing history
         * exist.
         */
        @CalledByNative
        void enableDialogAboutOtherFormsOfBrowsingHistory();
    }

    private BrowsingDataBridge(Profile profile) {
        mProfile = profile;
    }

    /** Return the {@link BrowsingDataBridge} associated with the given {@link Profile}. */
    public static BrowsingDataBridge getForProfile(Profile profile) {
        ThreadUtils.assertOnUiThread();
        return sProfileMap.getForProfile(profile, BrowsingDataBridge::new);
    }

    private static boolean containsTabsDataType(int[] dataTypes) {
        for (int dataType : dataTypes) {
            if (dataType == BrowsingDataType.TABS) return true;
        }
        return false;
    }

    /**
     * Clear the specified types of browsing data asynchronously. |listener| is an object to be
     * notified when clearing completes. It can be null, but many operations (e.g. navigation) are
     * ill-advised while browsing data is being cleared.
     *
     * @param listener A listener to call back when the clearing is finished.
     * @param dataTypes An array of browsing data types to delete, represented as values from the
     *     shared enum {@link BrowsingDataType}.
     * @param timePeriod The time period for which to delete the data.
     */
    public void clearBrowsingData(
            @Nullable OnClearBrowsingDataListener listener,
            int[] dataTypes,
            @TimePeriod int timePeriod) {
        clearBrowsingDataExcludingDomains(
                listener, dataTypes, timePeriod, new String[0], new String[0]);
    }

    /**
     * Same as above, but now we can specify a list of domains to exclude from clearing browsing
     * data. Do not use this method unless caller knows what they're doing. Not all backends are
     * supported yet, and more data than expected could be deleted. See crbug.com/40152186. When
     * {@link BrowsingDataType#TABS} is included for a non-incognito profile (including from
     * Sign-Out), the single native removal call for all requested types may be deferred until
     * archived tab state finishes initializing (or times out) so native per-call metrics and
     * completion callbacks remain atomic.
     *
     * @param listener A listener to call back when the clearing is finished.
     * @param dataTypes An array of browsing data types to delete, represented as values from the
     *     shared enum {@link BrowsingDataType}.
     * @param timePeriod The time period for which to delete the data.
     * @param excludedDomains A list of registerable domains that we don't clear data for.
     * @param ignoredDomains A list of ignored domains that the user chose to not exclude. We use
     *     these to remove important site entries if the user ignores them enough.
     */
    public void clearBrowsingDataExcludingDomains(
            @Nullable OnClearBrowsingDataListener listener,
            int[] dataTypes,
            @TimePeriod int timePeriod,
            String[] excludedDomains,
            String @Nullable [] ignoredDomains) {
        ArchivedTabsLeaseDelegate delegate =
                !mProfile.isOffTheRecord() && containsTabsDataType(dataTypes)
                        ? ServiceLoaderUtil.maybeCreate(ArchivedTabsLeaseDelegate.class)
                        : null;
        if (delegate == null) {
            BrowsingDataBridgeJni.get()
                    .clearBrowsingData(
                            mProfile,
                            listener,
                            dataTypes,
                            timePeriod,
                            excludedDomains,
                            ignoredDomains);
            return;
        }
        if (mProfile.shutdownStarted()) return;
        delegate.runWithArchivedTabsReady(
                mProfile,
                (lease) -> {
                    ThreadUtils.assertOnUiThread();
                    if (mProfile.shutdownStarted()) {
                        // Profile shutdown on Android implies process teardown; release the
                        // lease and skip native removal and UI listener callbacks.
                        if (lease != null) lease.destroy();
                        return;
                    }
                    OnClearBrowsingDataListener wrappedListener =
                            lease == null
                                    ? listener
                                    : () -> {
                                        lease.destroy();
                                        if (listener != null) {
                                            listener.onBrowsingDataCleared();
                                        }
                                    };
                    BrowsingDataBridgeJni.get()
                            .clearBrowsingData(
                                    mProfile,
                                    wrappedListener,
                                    dataTypes,
                                    timePeriod,
                                    excludedDomains,
                                    ignoredDomains);
                });
    }

    /**
     * This method tests clearing of specified types of browsing data for primary Incognito profile.
     *
     * @param dataTypes An array of browsing data types to delete, represented as values from the
     *     shared enum {@link BrowsingDataType}.
     * @param timePeriod The time period for which to delete the data.
     */
    public void clearBrowsingDataIncognitoForTesting(
            OnClearBrowsingDataListener listener, int[] dataTypes, @TimePeriod int timePeriod) {
        BrowsingDataBridgeJni.get()
                .clearBrowsingData(
                        mProfile.getOrCreatePrimaryOtrProfile(),
                        listener,
                        dataTypes,
                        timePeriod,
                        new String[0],
                        new String[0]);
    }

    /**
     * This fetches sites (registerable domains) that we consider important. This combines many
     * pieces of information, including site engagement and permissions. The callback is called with
     * the list of important registerable domains.
     *
     * <p>See net/base/registry_controlled_domains/registry_controlled_domain.h for more details on
     * registrable domains and the current list of effective eTLDs.
     *
     * @param callback The callback that will be used to set the list of important sites.
     */
    public void fetchImportantSites(ImportantSitesCallback callback) {
        BrowsingDataBridgeJni.get().fetchImportantSites(mProfile, callback);
    }

    /**
     * @return The maximum number of important sites that will be returned from the call above. This
     *     is a constant that won't change.
     */
    public static int getMaxImportantSites() {
        return BrowsingDataBridgeJni.get().getMaxImportantSites();
    }

    /** This lets us mark an origin as important for testing. */
    public void markOriginAsImportantForTesting(String origin) {
        BrowsingDataBridgeJni.get().markOriginAsImportantForTesting(mProfile, origin);
    }

    /**
     * Requests that the web history service finds out if we should inform the user about the
     * existence of other forms of browsing history. The response will be asynchronous, through
     * {@link OtherFormsOfBrowsingHistoryListener}.
     */
    public void requestInfoAboutOtherFormsOfBrowsingHistory(
            OtherFormsOfBrowsingHistoryListener listener) {
        BrowsingDataBridgeJni.get().requestInfoAboutOtherFormsOfBrowsingHistory(mProfile, listener);
    }

    /**
     * Checks the state of deletion preference for a certain browsing data type.
     *
     * @param dataType The requested browsing data type (from the shared enum {@link
     *     BrowsingDataType}).
     * @return The state of the corresponding deletion preference.
     */
    public boolean getBrowsingDataDeletionPreference(int dataType) {
        return BrowsingDataBridgeJni.get().getBrowsingDataDeletionPreference(mProfile, dataType);
    }

    /**
     * Sets the state of deletion preference for a certain browsing data type.
     *
     * @param dataType The requested browsing data type (from the shared enum {@link
     *     BrowsingDataType}).
     * @param value The state to be set.
     */
    public void setBrowsingDataDeletionPreference(int dataType, boolean value) {
        BrowsingDataBridgeJni.get().setBrowsingDataDeletionPreference(mProfile, dataType, value);
    }

    /**
     * Gets the time period for which browsing data will be deleted.
     *
     * @return The currently selected browsing data deletion time period.
     */
    public @TimePeriod int getBrowsingDataDeletionTimePeriod() {
        return BrowsingDataBridgeJni.get().getBrowsingDataDeletionTimePeriod(mProfile);
    }

    /**
     * Sets the time period for which browsing data will be deleted.
     *
     * @param timePeriod The selected browsing data deletion time period.
     */
    public void setBrowsingDataDeletionTimePeriod(@TimePeriod int timePeriod) {
        BrowsingDataBridgeJni.get().setBrowsingDataDeletionTimePeriod(mProfile, timePeriod);
    }

    /**
     * Builds the `BrowsingDataModel` from disk and returns the object async.
     *
     * @param callback Callback runs with the BrowsingDataModel object when the model is built.
     */
    public static void buildBrowsingDataModelFromDisk(
            Profile profile, Callback<BrowsingDataModel> callback) {
        BrowsingDataBridgeJni.get().buildBrowsingDataModelFromDisk(profile, callback);
    }

    @CalledByNative
    private static void onBrowsingDataModelBuilt(
            Callback<BrowsingDataModel> callback, BrowsingDataModel model) {
        callback.onResult(model);
    }

    @NativeMethods
    public interface Natives {
        void clearBrowsingData(
                @JniType("Profile*") Profile profile,
                @Nullable OnClearBrowsingDataListener callback,
                @JniType("std::vector<int32_t>") int[] dataTypes,
                int timePeriod,
                @JniType("std::vector<std::string>") String[] excludedDomains,
                @JniType("std::vector<std::string>") String @Nullable [] ignoredDomains);

        void requestInfoAboutOtherFormsOfBrowsingHistory(
                @JniType("Profile*") Profile profile, OtherFormsOfBrowsingHistoryListener listener);

        void fetchImportantSites(
                @JniType("Profile*") Profile profile, ImportantSitesCallback callback);

        int getMaxImportantSites();

        void markOriginAsImportantForTesting(
                @JniType("Profile*") Profile profile, @JniType("std::string") String origin);

        boolean getBrowsingDataDeletionPreference(
                @JniType("Profile*") Profile profile, int dataType);

        void setBrowsingDataDeletionPreference(
                @JniType("Profile*") Profile profile, int dataType, boolean value);

        int getBrowsingDataDeletionTimePeriod(@JniType("Profile*") Profile profile);

        void setBrowsingDataDeletionTimePeriod(
                @JniType("Profile*") Profile profile, int timePeriod);

        void buildBrowsingDataModelFromDisk(
                @JniType("Profile*") Profile profile, Callback<BrowsingDataModel> callback);
    }
}
