// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.download.home;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Intent;
import android.os.Bundle;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.SnackbarActivity;
import org.chromium.chrome.browser.back_press.BackPressHelper;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.download.home.DownloadManagerCoordinator;
import org.chromium.chrome.browser.download.home.DownloadManagerUiConfig;
import org.chromium.chrome.browser.download.home.DownloadManagerUiConfigHelper;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorNotificationBridgeUiFactory;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.permissions.ActivityAndroidPermissionDelegate;
import org.chromium.ui.permissions.AndroidPermissionDelegate;

import java.lang.ref.WeakReference;
import java.util.Objects;

/** Activity for managing downloads handled through Chrome. */
@NullMarked
public class DownloadActivity extends SnackbarActivity {
    private static final String BUNDLE_KEY_CURRENT_URL = "current_url";

    private @Nullable DownloadManagerCoordinator mDownloadCoordinator;
    private @Nullable AndroidPermissionDelegate mPermissionDelegate;

    /** Caches the current URL for the filter being applied. */
    private @Nullable String mCurrentUrl;

    private final DownloadManagerCoordinator.Observer mUiObserver =
            new DownloadManagerCoordinator.Observer() {
                @Override
                public void onUrlChanged(String url) {
                    mCurrentUrl = url;
                }
            };

    @Override
    protected void onCreateInternal(@Nullable Bundle savedInstanceState) {
        super.onCreateInternal(savedInstanceState);

        mCurrentUrl =
                savedInstanceState == null
                        ? UrlConstants.DOWNLOADS_URL
                        : savedInstanceState.getString(BUNDLE_KEY_CURRENT_URL);
    }

    @Override
    protected void initProfile(Callback<@Nullable Profile> profileCallback) {
        if (!ProfileTokenUtils.hasProfileToken(getIntent())) {
            // Legacy intent fallback for intents created before ProfileTokenUtils was used.
            // TODO(crbug.com/585922618): Remove once legacy intents have expired.
            if (!DownloadUtils.doesProfileExistFromIntent(getIntent())) {
                profileCallback.onResult(null);
                return;
            }
            OtrProfileId legacyOtrProfileId = DownloadUtils.getOtrProfileIdFromIntent(getIntent());
            if (legacyOtrProfileId != null) {
                profileCallback.onResult(
                        ProfileManager.getLastUsedRegularProfile()
                                .getOffTheRecordProfile(
                                        legacyOtrProfileId, /* createIfNeeded= */ false));
                return;
            }
        }
        super.initProfile(profileCallback);
    }

    @Override
    protected void onProfileAvailable(Profile profile) {
        super.onProfileAvailable(profile);

        // Loads offline pages and prefetch downloads.
        OfflineContentAggregatorNotificationBridgeUiFactory.instance();
        boolean showPrefetchContent =
                DownloadActivityLauncher.shouldShowPrefetchContent(getIntent());
        mPermissionDelegate = new ActivityAndroidPermissionDelegate(new WeakReference<>(this));
        OtrProfileId otrProfileId = profile.getOtrProfileId();

        DownloadManagerUiConfig config =
                DownloadManagerUiConfigHelper.fromFlags(this)
                        .setOtrProfileId(otrProfileId)
                        .setIsSeparateActivity(true)
                        .setShowPaginationHeaders(DownloadUtils.shouldShowPaginationHeaders())
                        .setStartWithPrefetchedContent(showPrefetchContent)
                        .setEdgeToEdgePadAdjusterGenerator(
                                view ->
                                        EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                                                view, getEdgeToEdgeSupplier()))
                        .build();

        ModalDialogManager modalDialogManager = assertNonNull(getModalDialogManager());
        mDownloadCoordinator =
                DownloadManagerCoordinatorFactoryHelper.create(
                        this, profile, config, getSnackbarManager(), modalDialogManager);
        setContentView(mDownloadCoordinator.getView());
        assumeNonNull(mCurrentUrl);
        if (!showPrefetchContent) mDownloadCoordinator.updateForUrl(mCurrentUrl);
        mDownloadCoordinator.addObserver(mUiObserver);
        BackPressHelper.create(
                this, getOnBackPressedDispatcher(), mDownloadCoordinator.getBackPressHandlers());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (isFinishing() || isDestroyed()) return;

        // TODO(crbug.com/598623346): Also relaunch when the Profile of this activity was destroyed
        // and the intent is for a new Profile with an equal token.
        String incomingToken = ProfileTokenUtils.getProfileToken(intent);
        String currentToken = ProfileTokenUtils.getProfileToken(getIntent());
        if (incomingToken != null || currentToken != null) {
            if (!Objects.equals(incomingToken, currentToken)) {
                relaunchWithIntent(intent);
            }
            return;
        }

        // Legacy intents without a Profile token: compare EXTRA_OTR_PROFILE_ID.
        String incomingOtrId =
                IntentUtils.safeGetStringExtra(intent, DownloadUtils.EXTRA_OTR_PROFILE_ID);
        String currentOtrId =
                IntentUtils.safeGetStringExtra(getIntent(), DownloadUtils.EXTRA_OTR_PROFILE_ID);
        if (!OtrProfileId.areEqual(incomingOtrId, currentOtrId)) {
            relaunchWithIntent(intent);
        }
    }

    private void relaunchWithIntent(Intent intent) {
        // Start a new instance for the other Profile instead of reusing this one, so that no state
        // of this Profile (e.g. the search text or the selected filter) carries over.
        // TODO(crbug.com/598616511): Reuse an existing instance for the Profile, if there is one.
        Intent relaunchIntent = new Intent(intent);
        // The intent carries trusted extras, so make sure it can only be delivered to this class.
        relaunchIntent.setClass(this, DownloadActivity.class);
        relaunchIntent.removeFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        startActivity(relaunchIntent);
        finish();
    }

    @Override
    protected ModalDialogManager createModalDialogManager() {
        return new ModalDialogManager(
                new AppModalPresenter(this), ModalDialogManager.ModalDialogType.APP);
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        if (mCurrentUrl != null) outState.putString(BUNDLE_KEY_CURRENT_URL, mCurrentUrl);
    }

    @Override
    protected void onDestroy() {
        if (mDownloadCoordinator != null) {
            mDownloadCoordinator.removeObserver(mUiObserver);
            mDownloadCoordinator.destroy();
        }
        super.onDestroy();
    }

    @Override
    @SuppressWarnings("MissingSuperCall")
    public void onRequestPermissionsResult(
            int requestCode, String[] permissions, int[] grantResults) {
        if (mPermissionDelegate != null) {
            mPermissionDelegate.handlePermissionResult(requestCode, permissions, grantResults);
        }
    }
}
