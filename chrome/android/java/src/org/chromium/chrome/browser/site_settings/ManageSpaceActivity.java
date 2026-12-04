// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.app.ActivityManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager.NameNotFoundException;
import android.content.res.Resources;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.widget.Button;
import android.widget.TextView;

import androidx.appcompat.app.AlertDialog;

import org.chromium.base.Log;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.about_settings.AboutChromeSettings;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.BrowserParts;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.init.EmptyBrowserParts;
import org.chromium.chrome.browser.notifications.channels.SiteChannelsManager;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityPreferencesManager;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.AllSiteSettings;
import org.chromium.components.browser_ui.site_settings.SingleCategorySettings;
import org.chromium.components.browser_ui.site_settings.SiteSettingsCategory;
import org.chromium.components.browser_ui.site_settings.Website;
import org.chromium.components.browser_ui.site_settings.Website.StoredDataClearedCallback;
import org.chromium.components.browser_ui.site_settings.WebsitePermissionsFetcher;
import org.chromium.components.browsing_data.content.BrowsingDataModel;
import org.chromium.ui.widget.Toast;

import java.util.Collection;

/**
 * This is the target activity for the "Manage Storage" button in the Android Settings UI. This is
 * configured in AndroidManifest.xml by setting android:manageSpaceActivity for the application. The
 * browser process must be started here because this Activity may be started explicitly from Android
 * settings, when Android is restoring ManageSpaceActivity after Chrome was killed, or for tests.
 */
@NullMarked
public class ManageSpaceActivity extends ChromeBaseAppCompatActivity
        implements View.OnClickListener {
    private static final String TAG = "ManageSpaceActivity";

    private TextView mUnimportantSiteDataSizeText;
    private TextView mSiteDataSizeText;
    private Button mClearUnimportantButton;
    private Button mManageSiteDataButton;
    private Button mClearAllDataButton;
    // Stored for testing and cleanup.
    private @Nullable AlertDialog mUnimportantDialog;
    private @Nullable AlertDialog mClearAllDataDialog;

    private static boolean sActivityNotExportedChecked;

    private boolean mIsNativeInitialized;
    private boolean mIsActivityOverlayHidden;
    private @Nullable ChromeSiteSettingsDelegate mChromeSiteSettingsDelegate;
    private @Nullable BrowsingDataModel mBrowsingDataModel;

    @SuppressLint({"ApplySharedPref", "CommitPrefEdits"})
    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        ensureActivityNotExported();

        // Window#setHideOverlayWindows was added in Android 12 (API 31 / S) to hide non-system
        // overlays. On older versions (or if hiding overlays fails), tapjacking is mitigated via
        // touch event filtering for both full and partial obscuration.
        mIsActivityOverlayHidden = hideOverlayWindows(getWindow(), "Activity");

        setContentView(R.layout.manage_space_activity);
        Resources r = getResources();
        setTitle(
                String.format(
                        r.getString(R.string.storage_management_activity_label),
                        r.getString(R.string.app_name)));
        assumeNonNull(getSupportActionBar()).setDisplayHomeAsUpEnabled(true);

        mSiteDataSizeText = findViewById(R.id.site_data_storage_size_text);
        mSiteDataSizeText.setText(R.string.storage_management_computing_size);
        mUnimportantSiteDataSizeText = findViewById(R.id.unimportant_site_data_storage_size_text);
        mUnimportantSiteDataSizeText.setText(R.string.storage_management_computing_size);
        mManageSiteDataButton = findViewById(R.id.manage_site_data_storage);
        mClearUnimportantButton = findViewById(R.id.clear_unimportant_site_data_storage);

        // We initially disable all of our buttons except for the 'Clear All Data' button, and wait
        // until the browser is finished initializing to enable them. We want to make sure the
        // 'Clear All Data' button is enabled so users can do this even if it's taking forever for
        // the Chromium process to boot up.
        mManageSiteDataButton.setEnabled(false);
        mClearUnimportantButton.setEnabled(false);
        mManageSiteDataButton.setOnClickListener(this);
        mClearUnimportantButton.setOnClickListener(this);
        setupFilterTouchForView(mClearUnimportantButton, !mIsActivityOverlayHidden);

        mClearAllDataButton = findViewById(R.id.clear_all_data);
        mClearAllDataButton.setOnClickListener(this);
        setupFilterTouchForView(mClearAllDataButton, !mIsActivityOverlayHidden);
        super.onCreate(savedInstanceState);

        BrowserParts parts =
                new EmptyBrowserParts() {
                    @Override
                    public void finishNativeInitialization() {
                        ManageSpaceActivity.this.finishNativeInitialization();
                    }

                    @Override
                    public void onStartupFailure(@Nullable Exception failureCause) {
                        mSiteDataSizeText.setText(R.string.storage_management_startup_failure);
                        mUnimportantSiteDataSizeText.setText(
                                R.string.storage_management_startup_failure);
                    }
                };

        String productVersion =
                AboutChromeSettings.getApplicationVersion(this, VersionInfo.getProductVersion());
        String failedVersion =
                ChromeSharedPreferences.getInstance()
                        .readString(
                                ChromePreferenceKeys.SETTINGS_WEBSITE_FAILED_BUILD_VERSION, null);
        if (TextUtils.equals(failedVersion, productVersion)) {
            parts.onStartupFailure(null);
            return;
        }

        // If the native library crashes and kills the browser process, there is no guarantee
        // java-side the pref will be written before the process dies. We want to make sure we
        // don't attempt to start the browser process and have it kill chrome. This activity is
        // used to clear data for the chrome app, so it must be particularly error resistant.
        ChromeSharedPreferences.getInstance()
                .writeStringSync(
                        ChromePreferenceKeys.SETTINGS_WEBSITE_FAILED_BUILD_VERSION, productVersion);

        try {
            ChromeBrowserInitializer.getInstance().handlePreNativeStartupAndLoadLibraries(parts);
            ChromeBrowserInitializer.getInstance().handlePostNativeStartup(true, parts);
        } catch (Exception e) {
            // We don't want to exit, as the user should still be able to clear all browsing data.
            Log.e(TAG, "Unable to load native library.", e);
            mSiteDataSizeText.setText(R.string.storage_management_startup_failure);
            mUnimportantSiteDataSizeText.setText(R.string.storage_management_startup_failure);
        }
    }

    /** @see BrowserParts#finishNativeInitialization */
    public void finishNativeInitialization() {
        mIsNativeInitialized = true;
        mManageSiteDataButton.setEnabled(true);
        mClearUnimportantButton.setEnabled(true);
        RecordUserAction.record("Android.ManageSpace");

        // The BrowsingDataModel is fetched at the end of the native initialization to ensure all
        // data is available for use in the UI. It is not explicitly used in this activity, but is
        // used in the WebsitePermissionsFetcher to determine important domains and site storage
        // numbers.
        mChromeSiteSettingsDelegate =
                new ChromeSiteSettingsDelegate(this, ProfileManager.getLastUsedRegularProfile());
        if (mChromeSiteSettingsDelegate.isBrowsingDataModelFeatureEnabled()) {
            mChromeSiteSettingsDelegate.getBrowsingDataModel(
                    model -> {
                        if (isDestroyed()) {
                            model.releaseModel();
                        } else {
                            mBrowsingDataModel = model;
                        }
                    });
        }
        refreshStorageNumbers();
    }

    @Override
    public void onResume() {
        super.onResume();
        if (mIsNativeInitialized) refreshStorageNumbers();
    }

    @Override
    protected void onStop() {
        super.onStop();

        ChromeSharedPreferences.getInstance()
                .writeString(ChromePreferenceKeys.SETTINGS_WEBSITE_FAILED_BUILD_VERSION, null);
    }

    @Override
    public void onDestroy() {
        if (mBrowsingDataModel != null) {
            mBrowsingDataModel.releaseModel();
            mBrowsingDataModel = null;
        }
        if (mUnimportantDialog != null && mUnimportantDialog.isShowing()) {
            mUnimportantDialog.dismiss();
        }
        if (mClearAllDataDialog != null && mClearAllDataDialog.isShowing()) {
            mClearAllDataDialog.dismiss();
        }
        super.onDestroy();
    }

    @Override
    public boolean onSupportNavigateUp() {
        finish();
        return true;
    }

    Button getClearUnimportantButtonForTesting() {
        return mClearUnimportantButton;
    }

    Button getClearAllDataButtonForTesting() {
        return mClearAllDataButton;
    }

    Button getManageSiteDataButtonForTesting() {
        return mManageSiteDataButton;
    }

    @Nullable AlertDialog getUnimportantConfirmDialogForTesting() {
        return mUnimportantDialog;
    }

    @Nullable AlertDialog getClearAllDataDialogForTesting() {
        return mClearAllDataDialog;
    }

    boolean isOverlayWindowsHiddenForTesting() {
        return mIsActivityOverlayHidden;
    }

    void setupFilterTouchForViewForTesting(View view, boolean filterPartiallyObscured) {
        setupFilterTouchForView(view, filterPartiallyObscured);
    }

    /** This refreshes the storage numbers by fetching all site permissions. */
    private void refreshStorageNumbers() {
        ChromeSiteSettingsDelegate delegate = assumeNonNull(mChromeSiteSettingsDelegate);
        WebsitePermissionsFetcher fetcher = new WebsitePermissionsFetcher(delegate);
        fetcher.fetchPreferencesForCategory(
                SiteSettingsCategory.createFromType(
                        delegate.getBrowserContextHandle(), SiteSettingsCategory.Type.USE_STORAGE),
                new SizeCalculator());
    }

    /** Data will be cleared once we fetch all site size and important status info. */
    private void clearUnimportantData() {
        mSiteDataSizeText.setText(R.string.storage_management_computing_size);
        mUnimportantSiteDataSizeText.setText(R.string.storage_management_computing_size);
        mClearUnimportantButton.setEnabled(false);
        mManageSiteDataButton.setEnabled(false);
        UnimportantSiteDataClearer clearer = new UnimportantSiteDataClearer();
        clearer.clearData();
    }

    /** Called after we finish clearing unimportant data. Re-enables our buttons. */
    private void clearUnimportantDataDone() {
        mClearUnimportantButton.setEnabled(true);
        mManageSiteDataButton.setEnabled(true);
    }

    @Override
    public void onClick(View view) {
        if (view == mClearUnimportantButton) {
            if (mUnimportantDialog == null) {
                AlertDialog.Builder builder = new AlertDialog.Builder(this);
                builder.setPositiveButton(
                        R.string.ok,
                        new DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(DialogInterface dialog, int id) {
                                mUnimportantDialog = null;
                                clearUnimportantData();
                            }
                        });
                builder.setNegativeButton(R.string.cancel, null);
                builder.setTitle(R.string.storage_delete_site_storage_title);
                builder.setMessage(R.string.storage_management_clear_unimportant_dialog_text);
                mUnimportantDialog = builder.create();
            }
            showAndProtectDialog(mUnimportantDialog);
        } else if (view == mManageSiteDataButton) {
            Bundle initialArguments = new Bundle();
            initialArguments.putString(
                    SingleCategorySettings.EXTRA_CATEGORY,
                    SiteSettingsCategory.preferenceKey(SiteSettingsCategory.Type.USE_STORAGE));
            initialArguments.putString(
                    SingleCategorySettings.EXTRA_TITLE,
                    getString(R.string.website_settings_storage));
            SettingsNavigation settingsNavigation =
                    SettingsNavigationFactory.createSettingsNavigation();
            settingsNavigation.startSettings(this, AllSiteSettings.class, initialArguments);
        } else if (view == mClearAllDataButton) {
            if (mClearAllDataDialog == null) {
                final ActivityManager activityManager =
                        (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
                AlertDialog.Builder builder = new AlertDialog.Builder(this);
                builder.setPositiveButton(
                        R.string.ok,
                        new DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(DialogInterface dialog, int id) {
                                mClearAllDataDialog = null;
                                SearchActivityPreferencesManager.resetCachedValues();
                                SiteChannelsManager.getInstance().deleteAllSiteChannels();
                                activityManager.clearApplicationUserData();
                            }
                        });
                builder.setNegativeButton(R.string.cancel, null);
                builder.setTitle(R.string.storage_management_reset_app_dialog_title);
                builder.setMessage(R.string.storage_management_reset_app_dialog_text);
                mClearAllDataDialog = builder.create();
            }
            showAndProtectDialog(mClearAllDataDialog);
        }
    }

    /**
     * Attempts to hide non-system overlay windows on Android 12+ (API 31+). Returns true if overlay
     * hiding was successfully enabled on the given window.
     */
    private boolean hideOverlayWindows(@Nullable Window window, String windowName) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && window != null) {
            try {
                window.setHideOverlayWindows(true);
                return true;
            } catch (SecurityException e) {
                Log.w(TAG, "Failed to setHideOverlayWindows on " + windowName + " window", e);
            }
        }
        return false;
    }

    private void showAndProtectDialog(AlertDialog dialog) {
        // On Android 12+, hide non-system overlays over confirmation dialogs as well.
        boolean hideOverlaysEnabled = hideOverlayWindows(dialog.getWindow(), "Dialog");
        boolean filterPartiallyObscured = !hideOverlaysEnabled;
        dialog.setOnShowListener(
                d -> {
                    // Protect the destructive action button against tapjacking across all Android
                    // versions when shown or re-shown.
                    Button btn = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
                    if (btn != null) {
                        setupFilterTouchForView(btn, filterPartiallyObscured);
                    }
                });
        dialog.show();
        // Protect the destructive action button immediately after show() so touch filtering is
        // active synchronously before the OnShowListener handler message is processed.
        Button positiveButton = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
        if (positiveButton != null) {
            setupFilterTouchForView(positiveButton, filterPartiallyObscured);
        }
    }

    // Filters obscured touches to prevent tapjacking, showing a toast to explain the blocked tap.
    // On Android 12+ when Window#setHideOverlayWindows(true) succeeds, non-system overlays are
    // already hidden by the OS, so only FLAG_WINDOW_IS_OBSCURED is filtered to avoid blocking
    // clicks when non-overlay windows (e.g., PiP or multi-window) overlap the activity.
    @SuppressLint("ClickableViewAccessibility")
    private void setupFilterTouchForView(View view, boolean filterPartiallyObscured) {
        int obscuredMask =
                filterPartiallyObscured
                        ? MotionEvent.FLAG_WINDOW_IS_OBSCURED
                                | MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED
                        : MotionEvent.FLAG_WINDOW_IS_OBSCURED;
        view.setOnTouchListener(
                (v, event) -> {
                    if ((event.getFlags() & obscuredMask) != 0) {
                        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                            Toast.makeText(
                                            v.getContext().getApplicationContext(),
                                            R.string.overlay_detected_dialog_message,
                                            Toast.LENGTH_SHORT)
                                    .show();
                        }
                        MotionEvent cancelEvent = MotionEvent.obtain(event);
                        cancelEvent.setAction(MotionEvent.ACTION_CANCEL);
                        v.onTouchEvent(cancelEvent);
                        cancelEvent.recycle();
                        return true;
                    }
                    return false;
                });
    }

    private void onSiteStorageSizeCalculated(long totalSize, long unimportantSize) {
        mSiteDataSizeText.setText(Formatter.formatFileSize(this, totalSize));
        mUnimportantSiteDataSizeText.setText(Formatter.formatFileSize(this, unimportantSize));
    }

    private class SizeCalculator implements WebsitePermissionsFetcher.WebsitePermissionsCallback {
        @Override
        public void onWebsitePermissionsAvailable(Collection<Website> sites) {
            long siteStorageSize = 0;
            long importantSiteStorageTotal = 0;
            for (Website site : sites) {
                siteStorageSize += site.getTotalUsage();
                if (ChromeFeatureList.isEnabled(ChromeFeatureList.BROWSING_DATA_MODEL)) {
                    if (site.isDomainImportant()) {
                        importantSiteStorageTotal += site.getTotalUsage();
                    }
                } else {
                    if (site.getLocalStorageInfo() != null
                            && site.getLocalStorageInfo().isDomainImportant()) {
                        importantSiteStorageTotal += site.getTotalUsage();
                    }
                }
            }
            onSiteStorageSizeCalculated(
                    siteStorageSize, siteStorageSize - importantSiteStorageTotal);
        }
    }

    private class UnimportantSiteDataClearer
            implements WebsitePermissionsFetcher.WebsitePermissionsCallback,
                    StoredDataClearedCallback {
        // We keep track of the number of sites waiting to be cleared, and when it reaches 0 we can
        // set our testing variable.
        private int mNumSitesClearing;

        /**
         * We fetch all the websites and clear all the non-important data. This happens
         * asynchronously, and at the end we update the UI with the new storage numbers.
         */
        public void clearData() {
            ChromeSiteSettingsDelegate delegate = assumeNonNull(mChromeSiteSettingsDelegate);
            WebsitePermissionsFetcher fetcher = new WebsitePermissionsFetcher(delegate, true);
            fetcher.fetchPreferencesForCategory(
                    SiteSettingsCategory.createFromType(
                            delegate.getBrowserContextHandle(),
                            SiteSettingsCategory.Type.USE_STORAGE),
                    this);
        }

        @Override
        public void onStoredDataCleared() {
            mNumSitesClearing--;
            if (mNumSitesClearing <= 0) {
                clearUnimportantDataDone();
            }
        }

        @Override
        public void onWebsitePermissionsAvailable(Collection<Website> sites) {
            ChromeSiteSettingsDelegate delegate = assumeNonNull(mChromeSiteSettingsDelegate);
            long siteStorageLeft = 0;
            for (Website site : sites) {
                if (delegate.isBrowsingDataModelFeatureEnabled()) {
                    if (!site.isDomainImportant()) {
                        mNumSitesClearing++;
                        site.clearAllStoredData(delegate, this);
                    } else {
                        siteStorageLeft += site.getTotalUsage();
                    }
                } else {
                    if (site.getLocalStorageInfo() == null
                            || !site.getLocalStorageInfo().isDomainImportant()) {
                        mNumSitesClearing++;
                        site.clearAllStoredData(delegate, this);
                    } else {
                        siteStorageLeft += site.getTotalUsage();
                    }
                }
            }
            if (mNumSitesClearing == 0) {
                onStoredDataCleared();
            }
            onSiteStorageSizeCalculated(siteStorageLeft, 0);
        }
    }

    // If ManageSpaceActivity is exported, then it's vulnerable to a fragment injection exploit:
    // http://securityintelligence.com/new-vulnerability-android-framework-fragment-injection
    private void ensureActivityNotExported() {
        if (sActivityNotExportedChecked) return;
        sActivityNotExportedChecked = true;
        try {
            ActivityInfo activityInfo = getPackageManager().getActivityInfo(getComponentName(), 0);
            if (activityInfo.exported) {
                throw new IllegalStateException("ManageSpaceActivity must not be exported.");
            }
        } catch (NameNotFoundException ex) {
            // Something terribly wrong has happened.
            throw new RuntimeException(ex);
        }
    }
}
