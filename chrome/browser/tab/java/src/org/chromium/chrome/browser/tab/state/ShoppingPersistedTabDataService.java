// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab.state;

import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.PRICE_TRACKING_IDS_FOR_TABS_WITH_PRICE_DROP;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Service to expose ShoppingPersistedTabData with price drop information. TODO(crbug.com/40941391):
 * This service should be moved out of current folder when we finish the ShoppingPersistedTabData
 * refactor that will move it out of current folder.
 */
@NullMarked
public class ShoppingPersistedTabDataService implements Destroyable {
    private static @Nullable ProfileKeyedMap<ShoppingPersistedTabDataService>
            sProfileToPriceDropService;
    private static @Nullable ShoppingPersistedTabDataService sServiceForTesting;

    private final TabObserver mTabObserver =
            new TabObserver() {
                @Override
                public void onDestroyed(Tab tab) {
                    removeTab(tab, tab.isClosing());
                }

                @Override
                public void onActivityAttachmentChanged(Tab tab, @Nullable WindowAndroid window) {
                    // Intentionally do nothing: this Profile-scoped service tracks tabs across
                    // reparenting and detachment; unregistration happens in
                    // onDestroyed()/destroy().
                }
            };

    private final Set<Tab> mTabsWithPriceDrop;
    private boolean mInitialized;
    private final SharedPreferencesManager mSharedPreferencesManager;
    private boolean mIsDestroyed;

    /**
     * Class for a price change item when externtal components ask for price changes from this
     * service.
     */
    public static class PriceChangeItem {
        private final Tab mTab;
        private final ShoppingPersistedTabData mData;

        public PriceChangeItem(Tab tab, ShoppingPersistedTabData data) {
            mTab = tab;
            mData = data;
        }

        /**
         * @return the corresponding {@link Tab} of the price drop.
         */
        public Tab getTab() {
            return mTab;
        }

        /**
         * @return the corresponding {@link ShoppingPersistedTabData} of the price drop.
         */
        public ShoppingPersistedTabData getData() {
            return mData;
        }
    }

    /** Creates a new instance. */
    @VisibleForTesting
    protected ShoppingPersistedTabDataService() {
        mTabsWithPriceDrop = new HashSet<>();
        mSharedPreferencesManager = ChromeSharedPreferences.getInstance();
    }

    /**
     * Creates a new instance or reuses an existing one based on the current {@link Profile}.
     *
     * @param profile the current {@link Profile}.
     * @return {@link ShoppingPersistedTabDataService} instance for the current regular profile.
     */
    public static ShoppingPersistedTabDataService getForProfile(Profile profile) {
        if (sServiceForTesting != null) {
            return sServiceForTesting;
        }
        if (sProfileToPriceDropService == null) {
            sProfileToPriceDropService = ProfileKeyedMap.createMapOfDestroyables();
        }
        return sProfileToPriceDropService.getForProfile(
                profile, _ -> new ShoppingPersistedTabDataService());
    }

    /**
     * Initialize the service by passing in the tabs that could have price drop.
     * TODO(crbug.com/40941391): This method could be part of the constructor once
     * ShoppingPersistedTabData is in a separate target.
     *
     * @param tabs the tabs that could have price drop.
     */
    public void initialize(Set<Tab> tabs) {
        if (mInitialized || mIsDestroyed) {
            return;
        }
        mInitialized = true;
        for (Tab tab : tabs) {
            if (!tab.isDestroyed() && mTabsWithPriceDrop.add(tab)) {
                tab.addObserver(mTabObserver);
            }
        }
    }

    /**
     * Check if the service is initialized.
     *
     * @return whether the service is initialized.
     */
    public boolean isInitialized() {
        return mInitialized;
    }

    /**
     * Called by {@link ShoppingPersistedTabData} to inform the price drop status of given tab.
     *
     * @param tab the {@link Tab} that this notification is about.
     * @param hasDrop whether the tab has price drop or not.
     */
    protected void notifyPriceDropStatus(Tab tab, boolean hasDrop) {
        ThreadUtils.runOnUiThread(
                () -> {
                    if (mIsDestroyed) {
                        return;
                    }
                    // If the service is not initialized at this point, mark the service as
                    // initialized. This usually happens when the service hasn't been initialized
                    // when the deferred initialization of ShoppingPersistedTabData has finished.
                    if (!mInitialized) {
                        mInitialized = true;
                    }
                    if (tab.isDestroyed() || !hasDrop) {
                        removeTab(tab, /* removeFromPreferences= */ true);
                        return;
                    }
                    if (mTabsWithPriceDrop.add(tab)) {
                        tab.addObserver(mTabObserver);
                    }
                    mSharedPreferencesManager.addToStringSet(
                            PRICE_TRACKING_IDS_FOR_TABS_WITH_PRICE_DROP,
                            String.valueOf(tab.getId()));
                });
    }

    private void removeTab(Tab tab, boolean removeFromPreferences) {
        if (mTabsWithPriceDrop.remove(tab)) {
            tab.removeObserver(mTabObserver);
        }
        if (removeFromPreferences) {
            mSharedPreferencesManager.removeFromStringSet(
                    PRICE_TRACKING_IDS_FOR_TABS_WITH_PRICE_DROP, String.valueOf(tab.getId()));
        }
    }

    @Override
    public void destroy() {
        mIsDestroyed = true;
        for (Tab tab : mTabsWithPriceDrop) {
            tab.removeObserver(mTabObserver);
        }
        mTabsWithPriceDrop.clear();
    }

    /**
     * Called by external components to get all the tabs with price drops. The return value is a
     * list of {@link PriceChangeItem} sorted by time that the corresponding Tab was last accessed.
     *
     * @param callback to return the results.
     */
    public void getAllShoppingPersistedTabDataWithPriceDrop(
            Callback<List<PriceChangeItem>> callback) {
        if (mIsDestroyed) {
            return;
        }
        assert mInitialized;
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.PRICE_CHANGE_MODULE)
                || mTabsWithPriceDrop.size() == 0
                || !mInitialized) {
            callback.onResult(new ArrayList<>());
            return;
        }

        Set<Tab> currentTabsWithPriceDrop = new HashSet<>(mTabsWithPriceDrop);
        int tabCount = currentTabsWithPriceDrop.size();
        AtomicInteger counter = new AtomicInteger();
        List<PriceChangeItem> results = new ArrayList<>();

        for (Tab tab : currentTabsWithPriceDrop) {
            ShoppingPersistedTabData.from(
                    tab,
                    result -> {
                        if (mIsDestroyed) {
                            return;
                        }
                        if (isDataEligibleForPriceDrop(result)) {
                            // Do not reuse Tab from outer scope to avoid blocking GC of it.
                            Tab t = result.getTab();
                            if (!t.isDestroyed()) {
                                results.add(new PriceChangeItem(t, result));
                            }
                        }
                        // Return when all the data fetching has finished.
                        if (counter.incrementAndGet() == tabCount) {
                            callback.onResult(sortShoppingPersistedTabDataWithPriceDrops(results));
                        }
                    },
                    ChromeFeatureList.sPriceChangeModuleSkipShoppingPersistedTabDataDelayedInit
                            .getValue());
        }
    }

    private static List<PriceChangeItem> sortShoppingPersistedTabDataWithPriceDrops(
            List<PriceChangeItem> data) {
        Collections.sort(
                data,
                (p1, p2) ->
                        Long.compare(
                                p2.getTab().getTimestampMillis(),
                                p1.getTab().getTimestampMillis()));
        return data;
    }

    /**
     * Check if a {@link ShoppingPersistedTabData} has all information needed to be rendered in a
     * price change module.
     *
     * @param data the {@link ShoppingPersistedTabData} to check.
     * @return whether the data is eligible.
     */
    @Contract("null -> false")
    protected static boolean isDataEligibleForPriceDrop(@Nullable ShoppingPersistedTabData data) {
        return data != null
                && data.getPriceDrop() != null
                && data.getProductImageUrl() != null
                && data.getProductTitle() != null;
    }

    /** Sets the {@link ShoppingPersistedTabDataService} for testing. */
    public static void setServiceForTesting(ShoppingPersistedTabDataService service) {
        sServiceForTesting = service;
        ResettersForTesting.register(() -> sServiceForTesting = null);
    }

    /** Get the current set of tabs with price drop for testing. */
    protected Set<Tab> getTabsWithPriceDropForTesting() {
        return mTabsWithPriceDrop;
    }
}
