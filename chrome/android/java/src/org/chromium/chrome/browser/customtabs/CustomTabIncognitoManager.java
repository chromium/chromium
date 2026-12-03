// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import android.app.Activity;

import org.chromium.base.CallbackController;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHost;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;

/**
 * Implements incognito tab host for the given instance of Custom Tab activity. This class exists
 * for every custom tab, but its only active if |isEnabledIncognitoCCT| returns true.
 */
@NullMarked
public class CustomTabIncognitoManager implements DestroyObserver {
    private final Activity mActivity;
    private final CustomTabActivityNavigationController mNavigationController;
    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
    private final CallbackController mCallbackController = new CallbackController();

    private @Nullable IncognitoCustomTabHost mIncognitoTabHost;

    public CustomTabIncognitoManager(
            Activity activity,
            CustomTabActivityNavigationController navigationController,
            BrowserServicesIntentDataProvider intentDataProvider,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        mActivity = activity;
        mIntentDataProvider = intentDataProvider;
        mNavigationController = navigationController;
        mProfileProviderSupplier = profileProviderSupplier;

        lifecycleDispatcher.register(this);

        // Only Activities sharing the primary OTR profile (e.g. incognito popups opened by Chrome)
        // are hosts of incognito tabs; hold it from creation rather than from native init.
        if (mIntentDataProvider.usesPrimaryOtrProfile()) {
            mIncognitoTabHost = new IncognitoCustomTabHost();
            IncognitoTabHostRegistry.getInstance().register(mIncognitoTabHost);
        }
    }

    @Override
    public void onDestroy() {
        mCallbackController.destroy();
        if (mIncognitoTabHost != null) {
            IncognitoTabHostRegistry.getInstance().unregister(mIncognitoTabHost);
        }

        // Do not destroy the profile if the activity is just being recreated (e.g. on
        // configuration change), because the tab and its profile will be reused.
        if (!mActivity.isFinishing()) {
            return;
        }

        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        if (profileProvider == null) return;
        Profile otrProfile = profileProvider.getOffTheRecordProfile();
        if (otrProfile != null
                && !otrProfile.shutdownStarted()
                && (!otrProfile.isPrimaryOtrProfile()
                        || (!IncognitoTabHostUtils.doIncognitoTabsExistForProfile(otrProfile)
                                && !IncognitoTabHostUtils.isIncognitoTabModelActive(otrProfile)))) {
            ProfileManager.destroyWhenAppropriate(otrProfile);
        }
    }

    /**
     * This class registers itself with {@link IncognitoTabHostRegistry} only if the Activity shares
     * the primary OTR profile (see {@link
     * BrowserServicesIntentDataProvider#usesPrimaryOtrProfile()}).
     */
    private class IncognitoCustomTabHost implements IncognitoTabHost {
        @Override
        public boolean hasIncognitoTabs(@Nullable Profile otrProfile) {
            if (mActivity.isFinishing()) {
                return false;
            }
            return otrProfile == null || isActiveModel(otrProfile);
        }

        @Override
        public void closeAllIncognitoTabs(
                @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId) {
            assert originalProfile != null || otrProfileId == null;
            if (otrProfileId != null && !otrProfileId.isPrimaryOtrId()) {
                return;
            }
            if (originalProfile == null) {
                mNavigationController.finish(
                        CustomTabActivityNavigationController.FinishReason.OTHER);
                return;
            }
            mProfileProviderSupplier.runSyncOrOnAvailable(
                    mCallbackController.makeCancelable(
                            profileProvider -> {
                                if (IncognitoTabHostUtils.matchesOriginalProfile(
                                        profileProvider, originalProfile)) {
                                    mNavigationController.finish(
                                            CustomTabActivityNavigationController.FinishReason
                                                    .OTHER);
                                }
                            }));
        }

        @Override
        public void closeAllIncognitoTabsOnInit(
                @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId) {
            closeAllIncognitoTabs(originalProfile, otrProfileId);
        }

        @Override
        public boolean isActiveModel(Profile otrProfile) {
            ProfileProvider profileProvider = mProfileProviderSupplier.get();
            if (profileProvider == null) {
                // Fail closed while ProfileProvider is pending so the shared primary OTR profile
                // is held from creation rather than from native init.
                return otrProfile.isPrimaryOtrProfile();
            }
            return IncognitoTabHostUtils.matchesProfile(profileProvider, otrProfile);
        }
    }
}
