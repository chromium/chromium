// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Intent;
import android.content.res.AssetManager;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Bundle;
import android.text.TextUtils;

import org.json.JSONArray;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.PathUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ShortcutHelper;
import org.chromium.chrome.browser.background_task_scheduler.ChromeBackgroundTaskFactory;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebApkShareTarget;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.intents.WebappIcon;
import org.chromium.chrome.browser.browserservices.intents.WebappInfo;
import org.chromium.chrome.browser.browserservices.intents.WebappIntentUtils;
import org.chromium.chrome.browser.browserservices.metrics.WebApkUmaRecorder.UpdateReason;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.components.webapps.WebApkDistributor;
import org.chromium.components.webapps.WebApkInstallResult;
import org.chromium.device.mojom.ScreenOrientationLockType;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.util.ColorUtils;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.lib.common.splash.SplashLayout;
import org.chromium.webapk.test.WebApkTestHelper;

import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Unit tests for WebApkUpdateManager. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebApkUpdateManagerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public FakeTimeTestRule mClockRule = new FakeTimeTestRule();

    private static final String WEBAPK_PACKAGE_NAME = "org.chromium.webapk.test_package";
    private static final String UNBOUND_WEBAPK_PACKAGE_NAME = "com.webapk.test_package";

    private static final int REQUEST_UPDATE_FOR_SHELL_APK_VERSION = 100;

    /** Web Manifest URL */
    private static final String WEB_MANIFEST_URL = "https://www.example.com/manifest.json";

    private static final String START_URL = "https://www.example.com/start_url.html";
    private static final String SCOPE_URL = "https://www.example.com/";
    private static final String NAME = "Long Name";
    private static final String SHORT_NAME = "Short Name";
    private static final String MANIFEST_ID = "manifestId";
    private static final String PRIMARY_ICON_URL = "https://www.example.com/icon.png";
    private static final String PRIMARY_ICON_MURMUR2_HASH = "3";
    private static final @DisplayMode.EnumType int DISPLAY_MODE = DisplayMode.UNDEFINED;
    private static final int ORIENTATION = ScreenOrientationLockType.DEFAULT;
    private static final long THEME_COLOR = 1L;
    private static final long BACKGROUND_COLOR = 2L;
    private static final long DARK_THEME_COLOR = 3L;
    private static final long DARK_BACKGROUND_COLOR = 4L;
    private static final int DEFAULT_BACKGROUND_COLOR = 3;
    private static final String SHARE_TARGET_ACTION = "https://www.example.com/share_action.html";
    private static final String SHARE_TARGET_PARAM_TITLE = "share_params_title";
    private static final String SHARE_TARGET_METHOD_GET = "GET";
    private static final String SHARE_TARGET_METHOD_POST = "POST";
    private static final String SHARE_TARGET_ENC_TYPE_MULTIPART = "multipart/form-data";
    private static final String[] SHARE_TARGET_FILE_NAMES = new String[] {"file_1", "file_2"};
    private static final String[][] SHARE_TARGET_ACCEPTS =
            new String[][] {
                new String[] {"file_1_accept_1", "file_1_accept_2"},
                new String[] {"file_2_accept_2", "file_2_accept_2"}
            };

    /** Different values than the ones used in {@link defaultManifestData()}. */
    private static final String DIFFERENT_NAME = "Different Name";

    private static final int DIFFERENT_BACKGROUND_COLOR = 42;

    /** The histograms involved in showing the App Identity update dialog. */
    private static final String HISTOGRAM_NOT_SHOWING = "Webapp.AppIdentityDialog.NotShowing";

    private static final String HISTOGRAM_SHOWING = "Webapp.AppIdentityDialog.Showing";
    private static final String HISTOGRAM_PRE_APPROVED = "Webapp.AppIdentityDialog.AlreadyApproved";

    private Activity mActivity;

    /** Mock {@link WebApkUpdateDataFetcher}. */
    private static class TestWebApkUpdateDataFetcher extends WebApkUpdateDataFetcher {
        private boolean mStarted;

        public boolean wasStarted() {
            return mStarted;
        }

        @Override
        public boolean start(Tab tab, WebappInfo oldInfo, Observer observer) {
            mStarted = true;
            return true;
        }
    }

    private static class TestWebApkUpdateManagerJni implements WebApkUpdateManager.Natives {
        private static WebApkUpdateManager.WebApkUpdateCallback sUpdateCallback;

        public static WebApkUpdateManager.WebApkUpdateCallback getUpdateCallback() {
            return sUpdateCallback;
        }

        @Override
        public void storeWebApkUpdateRequestToFile(
                String updateRequestPath,
                String startUrl,
                String scope,
                String name,
                String shortName,
                boolean hasCustomName,
                String manifestId,
                String appKey,
                String primaryIconUrl,
                byte[] primaryIconData,
                boolean isPrimaryIconMaskable,
                String splashIconUrl,
                byte[] splashIconData,
                boolean isSplashIconMaskable,
                String[] iconUrls,
                String[] iconHashes,
                @DisplayMode.EnumType int displayMode,
                int orientation,
                long themeColor,
                long backgroundColor,
                long darkThemeColor,
                long darkBackgroundColor,
                String shareTargetAction,
                String shareTargetParamTitle,
                String shareTargetParamText,
                boolean shareTargetParamIsMethodPost,
                boolean shareTargetParamIsEncTypeMultipart,
                String[] shareTargetParamFileNames,
                String[][] shareTargetParamAccepts,
                String[][] shortcuts,
                byte[][] shortcutIconData,
                String manifestUrl,
                String webApkPackage,
                int webApkVersion,
                boolean isManifestStale,
                boolean isAppIdentityUpdateSupported,
                int[] updateReasons,
                Callback<Boolean> callback) {}

        @Override
        public void updateWebApkFromFile(
                String updateRequestPath, WebApkUpdateManager.WebApkUpdateCallback callback) {
            sUpdateCallback = callback;
        }

        @Override
        public int getWebApkTargetShellVersion() {
            return REQUEST_UPDATE_FOR_SHELL_APK_VERSION;
        }
    }

    private static class TestWebApkUpdateManager extends WebApkUpdateManager {
        private Callback<Boolean> mStoreUpdateRequestCallback;
        private TestWebApkUpdateDataFetcher mFetcher;
        private String mUpdateName;
        private String mAppKey;
        private boolean mDestroyedFetcher;
        private Boolean mLastDialogIconChanging;
        private int mDialogDismissalCause = DialogDismissalCause.POSITIVE_BUTTON_CLICKED;

        public TestWebApkUpdateManager(Activity activity) {
            super(
                    activity,
                    buildMockTabProvider(),
                    Mockito.mock(ActivityLifecycleDispatcher.class));
        }

        private static ActivityTabProvider buildMockTabProvider() {
            ActivityTabProvider activityTabProvider = new ActivityTabProvider();
            activityTabProvider.setForTesting(Mockito.mock(Tab.class));
            return activityTabProvider;
        }

        /** Returns whether the is-update-needed check has been triggered. */
        public boolean updateCheckStarted() {
            return mFetcher != null && mFetcher.wasStarted();
        }

        /** Returns whether an update has been requested. */
        public boolean updateRequested() {
            return mStoreUpdateRequestCallback != null;
        }

        /** Returns the "name" from the requested update. Null if an update has not been requested. */
        public String requestedUpdateName() {
            return mUpdateName;
        }

        /**
         * Returns the "app_key" from the requested update. Null if an update has not been
         * requested.
         */
        public String requestedAppKey() {
            return mAppKey;
        }

        public boolean destroyedFetcher() {
            return mDestroyedFetcher;
        }

        public Callback<Boolean> getStoreUpdateRequestCallback() {
            return mStoreUpdateRequestCallback;
        }

        public Boolean lastDialogIconChanging() {
            return mLastDialogIconChanging;
        }

        @Override
        protected void showIconOrNameUpdateDialog(
                boolean iconChanging, boolean shortNameChanging, boolean nameChanging) {
            mLastDialogIconChanging = iconChanging;
            // This function is overridden because the parent class can't show the dialog (since
            // WindowAndroid is null in this test) so there not much to do besides auto-approving
            // the update.
            super.onUserApprovedUpdate(mDialogDismissalCause);
        }

        /** Sets how the (simulated) app identity update dialog gets dismissed. */
        public void setDialogDismissalCause(int dismissalCause) {
            mDialogDismissalCause = dismissalCause;
        }

        @Override
        protected void encodeIconsInBackground(
                String updateRequestPath,
                WebappInfo info,
                String primaryIconUrl,
                String splashIconUrl,
                boolean isManifestStale,
                boolean isAppIdentityUpdateSupported,
                List<Integer> updateReasons,
                Callback<Boolean> callback) {
            storeWebApkUpdateRequestToFile(
                    updateRequestPath,
                    info,
                    primaryIconUrl,
                    new byte[] {},
                    splashIconUrl,
                    new byte[] {},
                    isManifestStale,
                    isAppIdentityUpdateSupported,
                    updateReasons,
                    callback);
        }

        @Override
        protected WebApkUpdateDataFetcher buildFetcher() {
            mFetcher = new TestWebApkUpdateDataFetcher();
            return mFetcher;
        }

        @Override
        protected void storeWebApkUpdateRequestToFile(
                String updateRequestPath,
                WebappInfo info,
                String primaryIconUrl,
                byte[] primaryIconData,
                String splashIconUrl,
                byte[] splashIconData,
                boolean isManifestStale,
                boolean isAppIdentityUpdateSupported,
                List<Integer> updateReasons,
                Callback<Boolean> callback) {
            mStoreUpdateRequestCallback = callback;
            mUpdateName = info.name();
            mAppKey = info.appKey();
            writeRandomTextToFile(updateRequestPath);
        }

        @Override
        protected void destroyFetcher() {
            mFetcher = null;
            mDestroyedFetcher = true;
        }
    }

    private static class ManifestData {
        public String startUrl;
        public String scopeUrl;
        public String name;
        public String shortName;
        public boolean hasCustomName;
        public String id;
        public String appKey;
        public Map<String, String> iconUrlToMurmur2HashMap;
        public String primaryIconUrl;
        public Bitmap primaryIcon;
        public boolean isPrimaryIconMaskable;
        public @DisplayMode.EnumType int displayMode;
        public int orientation;
        public long themeColor;
        public long backgroundColor;
        public long darkThemeColor;
        public long darkBackgroundColor;
        public int defaultBackgroundColor;
        public String shareTargetAction;
        public String shareTargetParamTitle;
        public String shareTargetMethod;
        public String shareTargetEncType;
        public String[] shareTargetFileNames;
        public String[][] shareTargetFileAccepts;

        // Injected directly into the resulting WebAPKInfo.
        public List<WebApkExtras.ShortcutItem> shortcuts = new ArrayList<>();
    }

    private static class FakeDefaultBackgroundColorResource extends Resources {
        private static final int ID = 10;
        private final int mColorValue;

        public FakeDefaultBackgroundColorResource(int colorValue) {
            super(new AssetManager(), null, null);
            mColorValue = colorValue;
        }

        @Override
        public int getColor(int id, Resources.Theme theme) {
            if (id != ID) {
                throw new Resources.NotFoundException("id 0x" + Integer.toHexString(id));
            }
            return mColorValue;
        }
    }

    private void registerStorageForWebApkPackage(String webApkPackageName) throws Exception {
        CallbackHelper helper = new CallbackHelper();
        WebappRegistry.getInstance()
                .register(
                        WebappIntentUtils.getIdForWebApkPackage(webApkPackageName),
                        new WebappRegistry.FetchWebappDataStorageCallback() {
                            @Override
                            public void onWebappDataStorageRetrieved(WebappDataStorage storage) {
                                helper.notifyCalled();
                            }
                        });
        RobolectricUtil.runAllBackgroundAndUi();

        helper.waitForOnly();
    }

    private static WebappDataStorage getStorage(String packageName) {
        return WebappRegistry.getInstance()
                .getWebappDataStorage(WebappIntentUtils.getIdForWebApkPackage(packageName));
    }

    /**
     * Create a WebAPK metadata bundle from ManifestData.
     *
     * @param manifestData <meta-data> values for WebAPK's Android Manifest.
     * @param shellApkVersionCode WebAPK's version of the //chrome/android/webapk/shell_apk code.
     */
    private Bundle createWebApkMetadata(ManifestData manifestData, int shellApkVersionCode) {
        Bundle metaData = new Bundle();
        metaData.putInt(WebApkMetaDataKeys.SHELL_APK_VERSION, shellApkVersionCode);
        metaData.putString(WebApkMetaDataKeys.START_URL, manifestData.startUrl);
        metaData.putString(WebApkMetaDataKeys.SCOPE, manifestData.scopeUrl);
        metaData.putString(WebApkMetaDataKeys.NAME, manifestData.name);
        metaData.putString(WebApkMetaDataKeys.SHORT_NAME, manifestData.shortName);
        metaData.putBoolean(WebApkMetaDataKeys.HAS_CUSTOM_NAME, manifestData.hasCustomName);
        metaData.putString(WebApkMetaDataKeys.THEME_COLOR, manifestData.themeColor + "L");
        metaData.putString(WebApkMetaDataKeys.BACKGROUND_COLOR, manifestData.backgroundColor + "L");
        metaData.putString(WebApkMetaDataKeys.DARK_THEME_COLOR, manifestData.darkThemeColor + "L");
        metaData.putString(
                WebApkMetaDataKeys.DARK_BACKGROUND_COLOR, manifestData.darkBackgroundColor + "L");
        metaData.putInt(
                WebApkMetaDataKeys.DEFAULT_BACKGROUND_COLOR_ID,
                FakeDefaultBackgroundColorResource.ID);
        metaData.putString(WebApkMetaDataKeys.WEB_MANIFEST_URL, WEB_MANIFEST_URL);
        metaData.putString(WebApkMetaDataKeys.WEB_MANIFEST_ID, manifestData.id);
        metaData.putString(WebApkMetaDataKeys.APP_KEY, manifestData.appKey);

        String iconUrlsAndIconMurmur2Hashes = "";
        for (Map.Entry<String, String> mapEntry : manifestData.iconUrlToMurmur2HashMap.entrySet()) {
            String murmur2Hash = mapEntry.getValue();
            if (murmur2Hash == null) {
                murmur2Hash = "0";
            }
            iconUrlsAndIconMurmur2Hashes += " " + mapEntry.getKey() + " " + murmur2Hash;
        }
        iconUrlsAndIconMurmur2Hashes = iconUrlsAndIconMurmur2Hashes.trim();
        metaData.putString(
                WebApkMetaDataKeys.ICON_URLS_AND_ICON_MURMUR2_HASHES, iconUrlsAndIconMurmur2Hashes);
        return metaData;
    }

    /**
     * Registers WebAPK with default package name. Overwrites previous registrations.
     *
     * @param packageName Package name for which to register the WebApk.
     * @param manifestData <meta-data> values for WebAPK's Android Manifest.
     * @param shellApkVersionCode WebAPK's version of the //chrome/android/webapk/shell_apk code.
     */
    private void registerWebApk(
            String packageName, ManifestData manifestData, int shellApkVersionCode) {
        Bundle metadata = createWebApkMetadata(manifestData, shellApkVersionCode);
        Bundle shareTargetMetaData = new Bundle();
        shareTargetMetaData.putString(
                WebApkMetaDataKeys.SHARE_ACTION, manifestData.shareTargetAction);
        shareTargetMetaData.putString(
                WebApkMetaDataKeys.SHARE_PARAM_TITLE, manifestData.shareTargetParamTitle);

        shareTargetMetaData.putString(
                WebApkMetaDataKeys.SHARE_METHOD, manifestData.shareTargetMethod);
        shareTargetMetaData.putString(
                WebApkMetaDataKeys.SHARE_ENCTYPE, manifestData.shareTargetEncType);

        shareTargetMetaData.remove(WebApkMetaDataKeys.SHARE_PARAM_NAMES);
        if (manifestData.shareTargetFileNames != null) {
            JSONArray fileNamesJson =
                    new JSONArray(Arrays.asList(manifestData.shareTargetFileNames));
            shareTargetMetaData.putString(
                    WebApkMetaDataKeys.SHARE_PARAM_NAMES, fileNamesJson.toString());
        }

        shareTargetMetaData.remove(WebApkMetaDataKeys.SHARE_PARAM_ACCEPTS);
        if (manifestData.shareTargetFileAccepts != null) {
            JSONArray acceptJson = new JSONArray();

            for (String[] acceptArr : manifestData.shareTargetFileAccepts) {
                acceptJson.put(new JSONArray(Arrays.asList(acceptArr)));
            }
            shareTargetMetaData.putString(
                    WebApkMetaDataKeys.SHARE_PARAM_ACCEPTS, acceptJson.toString());
        }

        WebApkTestHelper.registerWebApkWithMetaData(
                packageName, metadata, new Bundle[] {shareTargetMetaData});
        WebApkTestHelper.setResource(
                packageName,
                new FakeDefaultBackgroundColorResource(manifestData.defaultBackgroundColor));
    }

    private static ManifestData defaultManifestData() {
        ManifestData manifestData = new ManifestData();
        manifestData.startUrl = START_URL;
        manifestData.scopeUrl = SCOPE_URL;
        manifestData.name = NAME;
        manifestData.shortName = SHORT_NAME;
        manifestData.hasCustomName = false;
        manifestData.id = MANIFEST_ID;
        manifestData.appKey = MANIFEST_ID;

        manifestData.iconUrlToMurmur2HashMap = new HashMap<>();
        manifestData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL, PRIMARY_ICON_MURMUR2_HASH);

        manifestData.primaryIconUrl = PRIMARY_ICON_URL;
        manifestData.primaryIcon = createBitmap(Color.GREEN);
        manifestData.displayMode = DISPLAY_MODE;
        manifestData.orientation = ORIENTATION;
        manifestData.themeColor = THEME_COLOR;
        manifestData.backgroundColor = BACKGROUND_COLOR;
        manifestData.darkThemeColor = DARK_THEME_COLOR;
        manifestData.darkBackgroundColor = DARK_BACKGROUND_COLOR;
        manifestData.defaultBackgroundColor = DEFAULT_BACKGROUND_COLOR;
        manifestData.shareTargetAction = SHARE_TARGET_ACTION;
        manifestData.shareTargetParamTitle = SHARE_TARGET_PARAM_TITLE;

        manifestData.shareTargetMethod = SHARE_TARGET_METHOD_GET;
        manifestData.shareTargetEncType = SHARE_TARGET_ENC_TYPE_MULTIPART;
        manifestData.shareTargetFileNames = SHARE_TARGET_FILE_NAMES.clone();
        manifestData.shareTargetFileAccepts =
                Arrays.stream(SHARE_TARGET_ACCEPTS)
                        .map(strings -> strings.clone())
                        .toArray(i -> new String[i][]);
        manifestData.shortcuts = new ArrayList<>();
        return manifestData;
    }

    private static BrowserServicesIntentDataProvider intentDataProviderFromManifestData(
            ManifestData manifestData) {
        if (manifestData == null) return null;

        final String kPackageName = "org.random.webapk";
        WebApkShareTarget shareTarget =
                TextUtils.isEmpty(manifestData.shareTargetAction)
                        ? null
                        : new WebApkShareTarget(
                                manifestData.shareTargetAction,
                                manifestData.shareTargetParamTitle,
                                null,
                                manifestData.shareTargetMethod != null
                                        && manifestData.shareTargetMethod.equals(
                                                SHARE_TARGET_METHOD_POST),
                                manifestData.shareTargetEncType != null
                                        && manifestData.shareTargetEncType.equals(
                                                SHARE_TARGET_ENC_TYPE_MULTIPART),
                                manifestData.shareTargetFileNames,
                                manifestData.shareTargetFileAccepts);
        return WebApkIntentDataProviderFactory.create(
                new Intent(),
                "",
                manifestData.scopeUrl,
                new WebappIcon(manifestData.primaryIcon),
                null,
                manifestData.name,
                manifestData.shortName,
                manifestData.hasCustomName,
                manifestData.displayMode,
                manifestData.orientation,
                -1,
                manifestData.themeColor,
                manifestData.backgroundColor,
                manifestData.darkThemeColor,
                manifestData.darkBackgroundColor,
                manifestData.defaultBackgroundColor,
                manifestData.isPrimaryIconMaskable,
                /* isSplashIconMaskable= */ false,
                kPackageName,
                -1,
                WEB_MANIFEST_URL,
                manifestData.startUrl,
                manifestData.id,
                manifestData.appKey,
                WebApkDistributor.BROWSER,
                manifestData.iconUrlToMurmur2HashMap,
                shareTarget,
                /* forceNavigation= */ false,
                /* isSplashProvidedByWebApk= */ false,
                /* shareData= */ null,
                /* shortcutItems= */ manifestData.shortcuts,
                /* webApkVersionCode= */ 1,
                /* lastUpdateTime= */ TimeUtils.currentTimeMillis());
    }

    /**
     * Creates 1x1 bitmap.
     * @param color The bitmap color.
     */
    private static Bitmap createBitmap(int color) {
        int[] colors = {color};
        return Bitmap.createBitmap(colors, 1, 1, Bitmap.Config.ALPHA_8);
    }

    private static void updateIfNeeded(
            String packageName,
            WebApkUpdateManager updateManager,
            List<WebApkExtras.ShortcutItem> shortcuts) {
        // Use the intent version of {@link WebApkInfo#create()} in order to test default values
        // set by the intent version of {@link WebApkInfo#create()}.
        Intent intent = new Intent();
        intent.putExtra(WebappConstants.EXTRA_URL, "");
        intent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, packageName);
        BrowserServicesIntentDataProvider intentDataProvider =
                WebApkIntentDataProviderFactory.create(intent);
        intentDataProvider.getWebApkExtras().shortcutItems.clear();
        intentDataProvider.getWebApkExtras().shortcutItems.addAll(shortcuts);

        updateManager.updateIfNeeded(getStorage(packageName), intentDataProvider);
    }

    private static void updateIfNeeded(String packageName, WebApkUpdateManager updateManager) {
        updateIfNeeded(packageName, updateManager, new ArrayList<>());
    }

    private static void onGotUnchangedWebManifestData(WebApkUpdateManager updateManager) {
        onGotManifestData(updateManager, defaultManifestData());
    }

    private static void onGotDifferentData(WebApkUpdateManager updateManager) {
        ManifestData manifestData = defaultManifestData();
        // Note: Avoid using name/icon changes just to trigger updates, as there are special
        // considerations involved in updating them (App Identity changes).
        manifestData.backgroundColor = DIFFERENT_BACKGROUND_COLOR;
        onGotManifestData(updateManager, manifestData);
    }

    private static void onGotManifestData(
            WebApkUpdateManager updateManager, ManifestData fetchedManifestData) {
        String primaryIconUrl = randomIconUrl(fetchedManifestData);
        String splashIconUrl = randomIconUrl(fetchedManifestData);
        updateManager.onGotManifestData(
                intentDataProviderFromManifestData(fetchedManifestData),
                primaryIconUrl,
                splashIconUrl);
    }

    /**
     * Tries to complete update request.
     *
     * @param result The result of the update task. Emulates the proto creation as always
     *     succeeding.
     */
    private static void tryCompletingUpdate(
            TestWebApkUpdateManager updateManager,
            WebappDataStorage storage,
            @WebApkInstallResult int result) {
        // Emulate proto creation as always succeeding.
        Callback<Boolean> storeUpdateRequestCallback =
                updateManager.getStoreUpdateRequestCallback();
        if (storeUpdateRequestCallback == null) return;

        storeUpdateRequestCallback.onResult(true);

        WebApkUpdateManager.updateWhileNotRunning(storage, Mockito.mock(Runnable.class));
        WebApkUpdateManager.WebApkUpdateCallback updateCallback =
                TestWebApkUpdateManagerJni.getUpdateCallback();
        if (updateCallback == null) return;

        updateCallback.onResultFromNative(result, /* relaxUpdates= */ false);
    }

    private static void writeRandomTextToFile(String path) {
        File file = new File(path);
        new File(file.getParent()).mkdirs();
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(ApiCompatibilityUtils.getBytesUtf8("something"));
        } catch (Exception e) {
        }
    }

    private static String randomIconUrl(ManifestData fetchedManifestData) {
        if (fetchedManifestData == null || fetchedManifestData.iconUrlToMurmur2HashMap.isEmpty()) {
            return null;
        }
        return fetchedManifestData.iconUrlToMurmur2HashMap.keySet().iterator().next();
    }

    /**
     * Checks whether the WebAPK is updated given data from the WebAPK's Android Manifest and data
     * from the fetched Web Manifest.
     */
    private boolean checkUpdateNeededForFetchedManifest(
            ManifestData androidManifestData, ManifestData fetchedManifestData) {
        return checkUpdateNeededForFetchedManifest(
                androidManifestData,
                fetchedManifestData,
                DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }

    /**
     * Same as above, but dismisses the app identity update dialog (if shown) with {@code
     * dialogDismissalCause}.
     */
    private boolean checkUpdateNeededForFetchedManifest(
            ManifestData androidManifestData,
            ManifestData fetchedManifestData,
            int dialogDismissalCause) {
        registerWebApk(
                WEBAPK_PACKAGE_NAME, androidManifestData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateManager.setDialogDismissalCause(dialogDismissalCause);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager, androidManifestData.shortcuts);
        assertTrue(updateManager.updateCheckStarted());
        updateManager.onGotManifestData(
                intentDataProviderFromManifestData(fetchedManifestData),
                fetchedManifestData.primaryIconUrl,
                null);
        return updateManager.updateRequested();
    }

    @Before
    public void setUp() throws Exception {
        mActivity = Robolectric.buildActivity(Activity.class).get();

        PathUtils.setPrivateDataDirectorySuffix("chrome");

        WebApkUpdateManagerJni.setInstanceForTesting(new TestWebApkUpdateManagerJni());

        WebappRegistry.refreshSharedPrefsForTesting();
        registerWebApk(
                WEBAPK_PACKAGE_NAME, defaultManifestData(), REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        registerStorageForWebApkPackage(WEBAPK_PACKAGE_NAME);

        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.updateTimeOfLastCheckForUpdatedWebManifest();
        storage.updateTimeOfLastWebApkUpdateRequestCompletion();
        storage.updateDidLastWebApkUpdateRequestSucceed(true);

        ChromeBackgroundTaskFactory.setAsDefault();
    }

    /**
     * Test that the is-update-needed check is tried the next time that the WebAPK is launched if
     * Chrome is killed prior to the initial URL finishing loading.
     */
    @Test
    public void testCheckOnNextLaunchIfClosePriorToFirstPageLoad() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);
        {
            TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
            updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
            assertTrue(updateManager.updateCheckStarted());
        }

        // Chrome is killed. {@link WebApkUpdateManager#OnGotManifestData()} is not called.

        {
            // Relaunching the WebAPK should do an is-update-needed check.
            TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
            updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
            assertTrue(updateManager.updateCheckStarted());
            onGotUnchangedWebManifestData(updateManager);
        }

        {
            // Relaunching the WebAPK should not do an is-update-needed-check.
            TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
            updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
            assertFalse(updateManager.updateCheckStarted());
        }
    }

    /**
     * Test that the completion time of the previous WebAPK update is not modified if:
     * - The previous WebAPK update succeeded.
     * AND
     * - A WebAPK update is not required.
     */
    @Test
    public void testUpdateNotNeeded() {
        long initialTime = TimeUtils.currentTimeMillis();
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotUnchangedWebManifestData(updateManager);
        assertFalse(updateManager.updateRequested());

        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        assertTrue(storage.getDidLastWebApkUpdateRequestSucceed());
        assertEquals(initialTime, storage.getLastWebApkUpdateRequestCompletionTimeMs());
    }

    /**
     * Test that the last WebAPK update is marked as having succeeded if:
     * - The previous WebAPK update failed.
     * AND
     * - A WebAPK update is no longer required.
     */
    @Test
    public void testMarkUpdateAsSucceededIfUpdateNoLongerNeeded() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.updateDidLastWebApkUpdateRequestSucceed(false);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotUnchangedWebManifestData(updateManager);
        assertFalse(updateManager.updateRequested());

        assertTrue(storage.getDidLastWebApkUpdateRequestSucceed());
        assertEquals(
                TimeUtils.currentTimeMillis(),
                storage.getLastWebApkUpdateRequestCompletionTimeMs());
    }

    /**
     * Test that the WebAPK update is marked as having failed if Chrome is killed prior to the
     * WebAPK update completing.
     */
    @Test
    public void testMarkUpdateAsFailedIfClosePriorToUpdateCompleting() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());

        // Chrome is killed. {@link WebApkUpdateCallback#onResultFromNative} is never called.

        // Check {@link WebappDataStorage} state.
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        assertFalse(storage.getDidLastWebApkUpdateRequestSucceed());
        assertEquals(
                TimeUtils.currentTimeMillis(),
                storage.getLastWebApkUpdateRequestCompletionTimeMs());
    }

    /**
     * Test that the pending update file is deleted after update completes regardless of whether
     * update succeeded.
     */
    @Test
    public void testPendingUpdateFileDeletedAfterUpdateCompletion() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);

        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        String updateRequestPath = storage.getPendingUpdateRequestPath();
        assertNotNull(updateRequestPath);
        assertTrue(new File(updateRequestPath).exists());

        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.FAILURE);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(storage.getPendingUpdateRequestPath());
        assertFalse(new File(updateRequestPath).exists());
    }

    /**
     * Test that the pending update file is deleted if
     * {@link WebApkUpdateManager#nativeStoreWebApkUpdateRequestToFile} creates the pending update
     * file but fails.
     */
    @Test
    public void testFileDeletedIfStoreWebApkUpdateRequestToFileFails() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);

        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        String updateRequestPath = storage.getPendingUpdateRequestPath();
        assertNotNull(updateRequestPath);
        assertTrue(new File(updateRequestPath).exists());

        updateManager.getStoreUpdateRequestCallback().onResult(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(storage.getPendingUpdateRequestPath());
        assertFalse(new File(updateRequestPath).exists());
    }

    /**
     * Test that an update with data from the WebAPK's Android manifest is done if:
     * - WebAPK's code is out of date
     * AND
     * - WebAPK's start_url does not refer to a Web Manifest.
     *
     * It is good to minimize the number of users with out of date WebAPKs. We try to keep WebAPKs
     * up to date even if the web developer has removed the Web Manifest from their site.
     */
    @Test
    public void testShellApkOutOfDateNoWebManifest() {
        registerWebApk(
                WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(updateManager.updateRequested());
        assertEquals(NAME, updateManager.requestedUpdateName());
        assertEquals(MANIFEST_ID, updateManager.requestedAppKey());

        // Check that the {@link WebApkUpdateDataFetcher} has been destroyed. This prevents
        // {@link #onGotManifestData()} from getting called.
        assertTrue(updateManager.destroyedFetcher());
    }

    /**
     * Test that an update is not done if:
     * - WebAPK's code is out of date
     * AND
     * - WebApkUpdateManager has been destroyed.
     */
    @Test
    public void testDontRequestUpdateAfterManagerDestroyed() {
        registerWebApk(
                WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        updateManager.onDestroy();

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(updateManager.updateRequested());
    }

    /**
     * Test that an update with data from the fetched Web Manifest is done if the WebAPK's code is
     * out of date and the WebAPK's start_url refers to a Web Manifest.
     */
    @Test
    public void testShellApkOutOfDateStillHasWebManifest() {
        registerWebApk(
                WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        onGotManifestData(updateManager, defaultManifestData());
        assertTrue(updateManager.updateRequested());
        assertEquals(NAME, updateManager.requestedUpdateName());
        assertEquals(MANIFEST_ID, updateManager.requestedAppKey());

        assertTrue(updateManager.destroyedFetcher());
    }

    /**
     * Test that an update is requested if:
     * - start_url does not refer to a Web Manifest.
     * AND
     * - The user eventually navigates to a page pointing to a Web Manifest with the correct URL.
     * AND
     * - The Web Manifest has changed.
     */
    @Test
    public void testStartUrlRedirectsToPageWithUpdatedWebManifest() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        // start_url does not have a Web Manifest. {@link #onGotManifestData} is called as a result
        // of update manager timing out. No update should be requested.
        updateManager.onGotManifestData(null, null, null);
        assertFalse(updateManager.updateRequested());
        // {@link WebApkUpdateDataFetcher} should still be alive so that it can get
        // {@link #onGotManifestData} when page with the Web Manifest finishes loading.
        assertFalse(updateManager.destroyedFetcher());

        // User eventually navigates to page with Web Manifest.

        ManifestData manifestData = defaultManifestData();
        manifestData.name = DIFFERENT_NAME;
        onGotManifestData(updateManager, manifestData);
        assertTrue(updateManager.updateRequested());
        assertEquals(DIFFERENT_NAME, updateManager.requestedUpdateName());

        assertTrue(updateManager.destroyedFetcher());
    }

    /**
     * Test that an update is not requested if:
     * - start_url does not refer to a Web Manifest.
     * AND
     * - The user eventually navigates to a page pointing to a Web Manifest with the correct URL.
     * AND
     * - The Web Manifest has not changed.
     */
    @Test
    public void testStartUrlRedirectsToPageWithUnchangedWebManifest() {
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);

        // Update manager times out.
        updateManager.onGotManifestData(null, null, null);
        onGotManifestData(updateManager, defaultManifestData());
        assertFalse(updateManager.updateRequested());

        // We got the Web Manifest. The {@link WebApkUpdateDataFetcher} should be destroyed to stop
        // it from fetching the Web Manifest for subsequent page loads.
        assertTrue(updateManager.destroyedFetcher());
    }

    @Test
    public void testManifestDoesNotUpgrade() {
        assertFalse(
                checkUpdateNeededForFetchedManifest(defaultManifestData(), defaultManifestData()));
    }

    /** Test that a webapk with an unexpected package name does not request updates. */
    @Test
    public void testUnboundWebApkDoesNotUpgrade() {
        ManifestData androidManifestData = defaultManifestData();

        registerWebApk(
                UNBOUND_WEBAPK_PACKAGE_NAME,
                androidManifestData,
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(UNBOUND_WEBAPK_PACKAGE_NAME, updateManager);
        assertFalse(updateManager.updateCheckStarted());
        assertFalse(updateManager.updateRequested());
    }

    /**
     * Test that an upgrade is requested when the share target specified in the Web Manifest
     * changes.
     */
    @Test
    public void testShareTargetChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shareTargetAction = "/action2.html";
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    @Test
    public void testShareTargetV2ChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();

        ManifestData fetchedData1 = defaultManifestData();
        fetchedData1.shareTargetFileNames[0] = "changed";
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData1));

        ManifestData fetchedData2 = defaultManifestData();
        fetchedData2.shareTargetFileAccepts[1] = new String[] {};
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData2));

        ManifestData fetchedData3 = defaultManifestData();
        fetchedData3.shareTargetFileAccepts[1][1] = "changed";
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData3));
    }

    @Test
    public void testShareTargetV2UpgradeFromV1() {
        ManifestData oldNoShareTarget = defaultManifestData();
        oldNoShareTarget.shareTargetAction = null;
        oldNoShareTarget.shareTargetParamTitle = null;
        oldNoShareTarget.shareTargetMethod = null;
        oldNoShareTarget.shareTargetEncType = null;
        oldNoShareTarget.shareTargetFileNames = null;
        oldNoShareTarget.shareTargetFileAccepts = null;

        ManifestData fetchedNoShareTarget2 = defaultManifestData();
        fetchedNoShareTarget2.shareTargetAction = null;
        fetchedNoShareTarget2.shareTargetParamTitle = null;
        fetchedNoShareTarget2.shareTargetMethod = null;
        fetchedNoShareTarget2.shareTargetEncType = null;
        fetchedNoShareTarget2.shareTargetFileNames = null;
        fetchedNoShareTarget2.shareTargetFileAccepts = null;

        assertFalse(checkUpdateNeededForFetchedManifest(oldNoShareTarget, fetchedNoShareTarget2));

        ManifestData oldV1ShareTarget = defaultManifestData();
        oldV1ShareTarget.shareTargetMethod = null;
        oldV1ShareTarget.shareTargetEncType = null;
        oldV1ShareTarget.shareTargetFileNames = null;
        oldV1ShareTarget.shareTargetFileAccepts = null;

        ManifestData fetchedV1ShareTarget = defaultManifestData();
        fetchedV1ShareTarget.shareTargetMethod = null;
        fetchedV1ShareTarget.shareTargetEncType = null;
        fetchedV1ShareTarget.shareTargetFileNames = null;
        fetchedV1ShareTarget.shareTargetFileAccepts = null;
        assertFalse(checkUpdateNeededForFetchedManifest(oldV1ShareTarget, fetchedV1ShareTarget));

        ManifestData oldV2ShareTarget = defaultManifestData();
        ManifestData fetchedV2ShareTarget = defaultManifestData();
        assertFalse(checkUpdateNeededForFetchedManifest(oldV2ShareTarget, fetchedV2ShareTarget));

        assertTrue(checkUpdateNeededForFetchedManifest(oldNoShareTarget, fetchedV1ShareTarget));
        assertTrue(checkUpdateNeededForFetchedManifest(oldNoShareTarget, fetchedV2ShareTarget));
        assertTrue(checkUpdateNeededForFetchedManifest(oldV1ShareTarget, fetchedV2ShareTarget));
        assertTrue(checkUpdateNeededForFetchedManifest(fetchedV2ShareTarget, fetchedV1ShareTarget));
        assertTrue(checkUpdateNeededForFetchedManifest(fetchedV2ShareTarget, oldNoShareTarget));
        assertTrue(checkUpdateNeededForFetchedManifest(fetchedV1ShareTarget, oldNoShareTarget));
    }

    /** Test that an upgrade is requested when the Web Manifest 'scope' changes. */
    @Test
    public void testManifestScopeChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        // webapk_installer.cc sets the scope to the default scope if the scope is empty.
        oldData.scopeUrl = "https://www.example.com/scope1/";
        ManifestData fetchedData = defaultManifestData();
        fetchedData.scopeUrl = "https://www.example.com/scope2/";
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /**
     * Test that an upgrade is not requested when the Web Manifest did not change and the Web
     * Manifest scope is empty.
     */
    @Test
    public void testManifestEmptyScopeShouldNotUpgrade() {
        ManifestData oldData = defaultManifestData();
        // webapk_installer.cc sets the scope to the default scope if the scope is empty.
        oldData.scopeUrl = ShortcutHelper.getScopeFromUrl(oldData.startUrl);
        ManifestData fetchedData = defaultManifestData();
        fetchedData.scopeUrl = "";
        assertTrue(!oldData.scopeUrl.equals(fetchedData.scopeUrl));
        assertFalse(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /**
     * Test that an upgrade is requested when the Web Manifest is updated from using a non-empty
     * scope to an empty scope.
     */
    @Test
    public void testManifestNonEmptyScopeToEmptyScopeShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.startUrl = "https://www.example.com/fancy/scope/special/snowflake.html";
        oldData.scopeUrl = "https://www.example.com/fancy/scope/";
        assertTrue(!oldData.scopeUrl.equals(ShortcutHelper.getScopeFromUrl(oldData.startUrl)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.startUrl = "https://www.example.com/fancy/scope/special/snowflake.html";
        fetchedData.scopeUrl = "";

        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /**
     * Test that an upgrade is requested when: - WebAPK was generated using icon at {@link
     * PRIMARY_ICON_URL} from Web Manifest. - Bitmap at {@link PRIMARY_ICON_URL} has changed.
     */
    @Test
    public void testPrimaryIconChangeShouldUpgrade() {
        WebApkUpdateManager.setIconThresholdForTesting(101);
        ManifestData fetchedData = defaultManifestData();
        fetchedData.iconUrlToMurmur2HashMap.put(
                fetchedData.primaryIconUrl, PRIMARY_ICON_MURMUR2_HASH + "1");
        fetchedData.primaryIcon = createBitmap(Color.BLUE);
        assertTrue(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /**
     * Test that an upgrade is requested when: - WebAPK is generated using icon at {@link
     * PRIMARY_ICON_URL} from Web Manifest. - A new icon URL is added to the Web Manifest. And
     * InstallableManager selects the new icon as the primary icon.
     */
    @Test
    public void testPrimaryIconUrlChangeShouldUpgrade() {
        WebApkUpdateManager.setIconThresholdForTesting(101);
        ManifestData fetchedData = defaultManifestData();
        fetchedData.iconUrlToMurmur2HashMap.put("/icon2.png", "22");
        fetchedData.primaryIconUrl = "/icon2.png";
        assertTrue(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /**
     * Test that an upgrade is not requested if:
     * - icon URL is added to the Web Manifest
     * AND
     * - "best" icon URL for the primary icon did not change.
     * AND
     * - "best" icon URL for the monochrome icon did not change.
     */
    @Test
    public void
            testIconUrlsChangeShouldNotUpgradeIfPrimaryIconUrlAndMonochromeIconUrlDoNotChange() {
        ManifestData fetchedData = defaultManifestData();
        fetchedData.iconUrlToMurmur2HashMap.put("/icon2.png", null);
        assertFalse(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /**
     * Test that an upgrade is not requested if:
     * - the WebAPK's meta data has murmur2 hashes for all of the icons.
     * AND
     * - the Web Manifest has not changed
     * AND
     * - the computed best icon URLs are different from the one stored in the WebAPK's meta data.
     */
    @Test
    public void testWebManifestSameButBestIconUrlChangedShouldNotUpgrade() {
        String iconUrl1 = "/icon1.png";
        String iconUrl2 = "/icon2.png";
        String monochromeUrl1 = "/monochrome1.png";
        String monochromeUrl2 = "/monochrome2.png";
        String hash1 = "11";
        String hash2 = "22";
        String hash3 = "33";
        String hash4 = "44";

        ManifestData androidManifestData = defaultManifestData();
        androidManifestData.primaryIconUrl = iconUrl1;
        androidManifestData.iconUrlToMurmur2HashMap.clear();
        androidManifestData.iconUrlToMurmur2HashMap.put(iconUrl1, hash1);
        androidManifestData.iconUrlToMurmur2HashMap.put(iconUrl2, hash2);
        androidManifestData.iconUrlToMurmur2HashMap.put(monochromeUrl1, hash3);
        androidManifestData.iconUrlToMurmur2HashMap.put(monochromeUrl2, hash4);

        ManifestData fetchedManifestData = defaultManifestData();
        fetchedManifestData.primaryIconUrl = iconUrl2;
        fetchedManifestData.iconUrlToMurmur2HashMap.clear();
        fetchedManifestData.iconUrlToMurmur2HashMap.put(iconUrl1, null);
        fetchedManifestData.iconUrlToMurmur2HashMap.put(iconUrl2, hash2);
        fetchedManifestData.iconUrlToMurmur2HashMap.put(monochromeUrl1, null);
        fetchedManifestData.iconUrlToMurmur2HashMap.put(monochromeUrl2, hash4);

        assertFalse(checkUpdateNeededForFetchedManifest(androidManifestData, fetchedManifestData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'short_name' changes. */
    @Test
    public void testManifestShortNameChangedShouldUpgrade() {
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortName = SHORT_NAME + "2";
        assertTrue(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'name' changes. */
    @Test
    public void testManifestNameChangedShouldUpgrade() {
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = NAME + "2";
        assertTrue(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'display' changes. */
    @Test
    public void testManifestDisplayModeChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.displayMode = DisplayMode.STANDALONE;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.displayMode = DisplayMode.FULLSCREEN;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'orientation' changes. */
    @Test
    public void testManifestOrientationChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.orientation = ScreenOrientationLockType.LANDSCAPE;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.orientation = ScreenOrientationLockType.PORTRAIT;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'theme_color' changes. */
    @Test
    public void testManifestThemeColorChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.themeColor = 1L;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.themeColor = 2L;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'background_color' changes. */
    @Test
    public void testManifestBackgroundColorChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.backgroundColor = 1L;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.backgroundColor = 2L;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'dark_theme_color' changes. */
    @Test
    public void testManifestDarkThemeColorChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.themeColor = 3L;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.themeColor = 4L;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'dark_background_color' changes. */
    @Test
    public void testManifestDarkBackgroundColorChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.backgroundColor = 4L;
        ManifestData fetchedData = defaultManifestData();
        fetchedData.backgroundColor = 5L;
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /**
     * Test that an upgrade is not requested if the AndroidManifest does not have a valid background
     * color and the default background color in the WebAPK's resources is different than
     * {@link SplashLayout#getDefaultBackgroundColor()} (due to a change in the return value of
     * {@link SplashLayout#getDefaultBackgroundColor()} in a new Chrome version).
     */
    @Test
    public void testDefaultBackgroundColorHasChangedShouldNotUpgrade() {
        int oldDefaultBackgroundColor = 3;
        int splashLayoutDefaultBackgroundColor =
                SplashLayout.getDefaultBackgroundColor(RuntimeEnvironment.getApplication());
        assertNotEquals(oldDefaultBackgroundColor, splashLayoutDefaultBackgroundColor);

        ManifestData androidManifestData = defaultManifestData();
        androidManifestData.backgroundColor = ColorUtils.INVALID_COLOR;
        androidManifestData.defaultBackgroundColor = oldDefaultBackgroundColor;

        ManifestData fetchedManifestData = defaultManifestData();
        fetchedManifestData.backgroundColor = ColorUtils.INVALID_COLOR;
        fetchedManifestData.defaultBackgroundColor = splashLayoutDefaultBackgroundColor;

        assertFalse(checkUpdateNeededForFetchedManifest(androidManifestData, fetchedManifestData));
    }

    /** Test that an upgrade is requested when the Web Manifest 'start_url' changes. */
    @Test
    public void testManifestStartUrlChangedShouldUpgrade() {
        ManifestData oldData = defaultManifestData();
        oldData.startUrl = "https://www.example.com/old_start_url.html";
        ManifestData fetchedData = defaultManifestData();
        fetchedData.startUrl = "https://www.example.com/new_start_url.html";
        assertTrue(checkUpdateNeededForFetchedManifest(oldData, fetchedData));
    }

    /**
     * Tests that a WebAPK update is requested immediately if:
     * the Shell APK is out of date,
     * AND
     * there wasn't a previous request for this ShellAPK version.
     */
    @Test
    public void testShellApkOutOfDate() {
        registerWebApk(
                WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);

        // There have not been any update requests for the current ShellAPK version. A WebAPK update
        // should be requested immediately.
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, defaultManifestData());
        assertTrue(updateManager.updateRequested());
        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.FAILURE);

        mClockRule.advanceMillis(1);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertFalse(updateManager.updateCheckStarted());

        // A previous update request was made for the current ShellAPK version. A WebAPK update
        // should be requested after the regular delay.
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL - 1);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, defaultManifestData());
        assertTrue(updateManager.updateRequested());
    }

    /**
     * Tests that a WebAPK update is requested if the Shell APK hasn't been updated for a long time
     * even if is is newer than the requested version.
     */
    @Test
    public void testShellApkOutOfDateInterval() {
        // setUp() registered the WebAPK for REQUEST_UPDATE_FOR_SHELL_APK_VERSION. Mark it as
        // updated now.
        ShadowPackageManager pm =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        pm.getInternalMutablePackageInfo(WEBAPK_PACKAGE_NAME).lastUpdateTime =
                TimeUtils.currentTimeMillis();

        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);

        // Update is not needed when no manifest change and shell version is the same as
        // REQUEST_UPDATE_FOR_SHELL_APK_VERSION.
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, defaultManifestData());
        assertFalse(updateManager.updateRequested());
        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.FAILURE);

        // Update is requested when a shell hasn't been updated for a long time.
        mClockRule.advanceMillis(WebApkUpdateManager.OLD_SHELL_NEEDS_UPDATE_INTERVAL);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, defaultManifestData());
        assertTrue(updateManager.updateRequested());
    }

    /**
     * Tests that a forced update is requested and performed immediately if there is a material
     * change to the manifest.
     */
    @Test
    public void testForcedUpdateSuccess() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.setShouldForceUpdate(true);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.SUCCESS);
        assertFalse(storage.shouldForceUpdate());
    }

    /**
     * Tests that a forced update is requested, but not performed if there is no material change to
     * the manifest.
     */
    @Test
    public void testForcedUpdateNotNeeded() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.setShouldForceUpdate(true);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, defaultManifestData());
        assertFalse(updateManager.updateRequested());
        assertFalse(storage.shouldForceUpdate());
    }

    /** Tests that a forced update handles failure gracefully. */
    @Test
    public void testForcedUpdateFailure() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.setShouldForceUpdate(true);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.FAILURE);
        assertFalse(storage.shouldForceUpdate());
    }

    /** Tests that a forced update handles failing to retrieve the manifest. */
    @Test
    public void testForcedUpdateManifestNotRetrieved() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.setShouldForceUpdate(true);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());
        onGotManifestData(updateManager, null);
        assertFalse(updateManager.updateRequested());
        assertFalse(storage.shouldForceUpdate());
    }

    /** Test that WebappDataStorage#setShouldForceUpdate() is a no-op for unbound WebAPKs. */
    @Test
    public void testForceUpdateUnboundWebApk() throws Exception {
        registerWebApk(
                UNBOUND_WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        registerStorageForWebApkPackage(UNBOUND_WEBAPK_PACKAGE_NAME);
        WebappDataStorage storage = getStorage(UNBOUND_WEBAPK_PACKAGE_NAME);
        storage.updateWebApkPackageNameForTests(UNBOUND_WEBAPK_PACKAGE_NAME);
        // Should no-op for an unbound WebAPK.
        storage.setShouldForceUpdate(true);
        assertFalse(storage.shouldForceUpdate());

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(UNBOUND_WEBAPK_PACKAGE_NAME, updateManager);
        assertFalse(updateManager.updateCheckStarted());
        assertFalse(updateManager.updateRequested());
    }

    /** Test that an update is required if a shortcut has been added. */
    @Test
    public void testUpdateIfShortcutIsAdded() {
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name", "shortName", "launchUrl", "iconUrl", "iconHash", new WebappIcon()));
        assertTrue(checkUpdateNeededForFetchedManifest(defaultManifestData(), fetchedData));
    }

    /** Test that an update is required if a shortcut name has been changed. */
    @Test
    public void testUpdateIfShortcutHasChangedName() {
        ManifestData androidData = defaultManifestData();
        androidData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name1",
                        "shortName",
                        "launchUrl",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon("appName", 42)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name2",
                        "shortName",
                        "launchUrl",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon()));
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    /** Test that an update is required if a shortcut short name has been changed. */
    @Test
    public void testUpdateIfShortcutHasChangedShortName() {
        ManifestData androidData = defaultManifestData();
        androidData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName1",
                        "launchUrl",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon("appName", 42)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName2",
                        "launchUrl",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon()));
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    /** Test that an update is required if a shortcut launch URL has been changed. */
    @Test
    public void testUpdateIfShortcutHasChangedLaunchUrl() {
        ManifestData androidData = defaultManifestData();
        androidData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl1",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon("appName", 42)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl2",
                        "iconUrl",
                        "iconHash",
                        new WebappIcon()));
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    /** Test that an update is required if a shortcut icon hash has been changed. */
    @Test
    public void testUpdateIfShortcutHasChangedIconHash() {
        ManifestData androidData = defaultManifestData();
        androidData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl",
                        "iconUrl",
                        "iconHash1",
                        new WebappIcon("appName", 42)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl",
                        "iconUrl",
                        "iconHash2",
                        new WebappIcon()));
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    /** Test that an update is not required if a shortcut url has changed but the hash hasn't. */
    @Test
    public void testNoUpdateIfShortcutHasOnlyIconUrlChanges() {
        ManifestData androidData = defaultManifestData();
        androidData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl",
                        "iconUrl1",
                        "iconHash",
                        new WebappIcon("appName", 42)));
        ManifestData fetchedData = defaultManifestData();
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name",
                        "shortName",
                        "launchUrl",
                        "iconUrl2",
                        "iconHash",
                        new WebappIcon()));
        assertFalse(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    private void verifyHistograms(String name, int expectedCallCount) {
        assertEquals(
                "Histogram record count doesn't match.",
                expectedCallCount,
                RecordHistogram.getHistogramTotalCountForTesting(name));
    }

    @Test
    public void testDialogSuppressed() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();

        // Try with unchanged manifest data.
        assertFalse(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);

        // Change the app name (and pre-approve the update).
        fetchedData.name = "foo";
        String hash = identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH);
        storage.updateLastWebApkUpdateHashAccepted(hash);
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 1);

        // Revert the name change.
        fetchedData.name = NAME;

        // Now change the short name (and pre-approve the update).
        fetchedData.shortName = "bar";
        hash = identityHash(NAME, "bar", PRIMARY_ICON_MURMUR2_HASH);
        storage.updateLastWebApkUpdateHashAccepted(hash);
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 2);

        // Revert the shortName change.
        fetchedData.shortName = SHORT_NAME;

        // Also change the icon hash (and pre-approve the update), but don't allow updates of the
        // icon (which will cause the old info to be used).
        fetchedData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL, "42");
        hash = identityHash(NAME, SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH);
        storage.updateLastWebApkUpdateHashAccepted(hash);
        assertFalse(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 2);

        WebApkUpdateManager.setIconThresholdForTesting(101);

        // Now try again, but with icon updates allowed.
        hash = identityHash(NAME, SHORT_NAME, "42");
        storage.updateLastWebApkUpdateHashAccepted(hash);
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 3);

        // Now try with both name and icon updates.
        fetchedData.name = "foo";
        fetchedData.shortName = "bar";
        hash = identityHash("foo", "bar", "42");
        storage.updateLastWebApkUpdateHashAccepted(hash);
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 0);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 4);
    }

    private static String identityHash(String name, String shortName, String iconHash) {
        return WebApkUpdateManager.encodeAppIdentityHash(
                name, shortName, iconHash, /* isIconAdaptive= */ false);
    }

    /** Field boundaries in the app identity hash must not be shiftable via embedded delimiters. */
    @Test
    public void testAppIdentityHashIsUnambiguous() {
        assertNotEquals(
                identityHash("Calculator", "Calculator|Bank", "3"),
                identityHash("Calculator|Calculator", "Bank", "3"));
        assertNotEquals(
                identityHash("a", "b|3|NotAdaptive", "3"), identityHash("a|b", "3", "NotAdaptive"));
    }

    /**
     * Updates that don't show the app identity dialog (e.g. only the background color changes) must
     * not record an "accepted" app identity.
     */
    @Test
    public void testSilentUpdateDoesNotRecordAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.backgroundColor = DIFFERENT_BACKGROUND_COLOR;

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 1);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));
    }

    /** Approving the dialog records the same hash that is later used for the pre-approval check. */
    @Test
    public void testDialogApprovalRecordsAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertEquals(
                identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH),
                storage.getLastWebApkUpdateHashAccepted());

        // The same update is now treated as pre-approved.
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 1);
    }

    /**
     * Rejecting the dialog (or otherwise not approving it) must not record an accepted hash, and
     * clears any previously accepted one.
     */
    @Test
    public void testDialogRejectionClearsAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        // Seed a previously accepted (different) identity, which the rejection must clear.
        storage.updateLastWebApkUpdateHashAccepted(
                identityHash("bar", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH));

        assertFalse(
                checkUpdateNeededForFetchedManifest(
                        androidData, fetchedData, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));

        // The rejected identity is not treated as pre-approved on the next check.
        assertFalse(
                checkUpdateNeededForFetchedManifest(
                        androidData, fetchedData, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED));
        verifyHistograms(HISTOGRAM_SHOWING, 2);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
    }

    /**
     * Dismissing the dialog via Back or by touching outside lets the update proceed and records the
     * accepted hash (so the user isn't stuck on an old version of the app).
     */
    @Test
    public void testDialogDismissalRecordsAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();

        fetchedData.name = "foo";
        assertTrue(
                checkUpdateNeededForFetchedManifest(
                        androidData, fetchedData, DialogDismissalCause.NAVIGATE_BACK));
        assertEquals(
                identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH),
                storage.getLastWebApkUpdateHashAccepted());

        fetchedData.name = "bar";
        assertTrue(
                checkUpdateNeededForFetchedManifest(
                        androidData, fetchedData, DialogDismissalCause.TOUCH_OUTSIDE));
        assertEquals(
                identityHash("bar", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH),
                storage.getLastWebApkUpdateHashAccepted());
        verifyHistograms(HISTOGRAM_SHOWING, 2);
    }

    /** Approving an icon change via the dialog records the new icon hash. */
    @Test
    public void testDialogApprovalRecordsNewIconHash() {
        WebApkUpdateManager.setIconThresholdForTesting(101);
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        fetchedData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL, "42");

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertEquals(
                identityHash("foo", SHORT_NAME, "42"), storage.getLastWebApkUpdateHashAccepted());
    }

    /**
     * An approved update whose (unchanged) primary icon URL differs from the installed one only by
     * its fragment is treated as pre-approved on the next check (see crbug.com/40816239).
     */
    @Test
    public void testApprovalWithIconUrlFragmentIsPreApprovedOnRecheck() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        String fragmentIconUrl = PRIMARY_ICON_URL + "#frag";
        fetchedData.iconUrlToMurmur2HashMap.remove(PRIMARY_ICON_URL);
        fetchedData.iconUrlToMurmur2HashMap.put(fragmentIconUrl, PRIMARY_ICON_MURMUR2_HASH);
        fetchedData.primaryIconUrl = fragmentIconUrl;

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertEquals(
                identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH),
                storage.getLastWebApkUpdateHashAccepted());

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 1);
    }

    /**
     * If the primary icon hash can't be determined, no update is treated as pre-approved, even if
     * an identity with an unknown icon was stored previously.
     */
    @Test
    public void testUnknownIconHashIsNeverPreApproved() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        fetchedData.primaryIconUrl = "https://www.example.com/unknown.png";
        storage.updateLastWebApkUpdateHashAccepted(identityHash("foo", SHORT_NAME, "null"));

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
        // Approving the dialog clears the previously accepted hash.
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));

        // Nothing new is recorded, so the dialog is shown again on the next check.
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 2);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
    }

    /**
     * Approving a dialog whose app identity hash can't be computed must not leave a previously
     * accepted identity in place, so that switching back to it later still shows the dialog.
     */
    @Test
    public void testEmptyHashApprovalClearsStaleAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        androidData.name = "B";
        String staleHash = identityHash("B", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH);
        storage.updateLastWebApkUpdateHashAccepted(staleHash);

        // Rename B -> C while the primary icon hash can't be determined.
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "C";
        fetchedData.primaryIconUrl = "https://www.example.com/unknown.png";
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));

        // Switching back from C to B shows the dialog again.
        androidData.name = "C";
        ManifestData revertedData = defaultManifestData();
        revertedData.name = "B";
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, revertedData));
        verifyHistograms(HISTOGRAM_SHOWING, 2);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
    }

    /** A silent update supersedes any pending approved identity update and forgets its hash. */
    @Test
    public void testSilentUpdateClearsAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        storage.updateLastWebApkUpdateHashAccepted(
                identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH));

        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.backgroundColor = DIFFERENT_BACKGROUND_COLOR;
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 1);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));
    }

    /**
     * When the icon is changing, the hash of the exact primary icon URL in the fetched icon map is
     * used, even if sibling entries differ from it only by their fragment (both an unhashed sibling
     * and a sibling hashed as the splash icon).
     */
    @Test
    public void testFetchedIconMapFragmentSiblingsDoNotShadowPrimaryIcon() {
        WebApkUpdateManager.setIconThresholdForTesting(101);
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        fetchedData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL, "42");
        fetchedData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL + "#unhashed", null);
        fetchedData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL + "#splash", "77");

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertEquals(
                identityHash("foo", SHORT_NAME, "42"), storage.getLastWebApkUpdateHashAccepted());

        // The same update is now treated as pre-approved.
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 1);
    }

    /**
     * If multiple entries in the installed icon map match the primary icon URL (ignoring fragments)
     * but disagree on their hash, no identity is treated as pre-approved.
     */
    @Test
    public void testAmbiguousInstalledIconHashIsNeverPreApproved() {
        // Block all icon updates, so the installed icon map is used.
        WebApkUpdateManager.setIconThresholdForTesting(-1);
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        ManifestData androidData = defaultManifestData();
        androidData.iconUrlToMurmur2HashMap.clear();
        androidData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL + "#a", "3");
        androidData.iconUrlToMurmur2HashMap.put(PRIMARY_ICON_URL + "#b", "4");
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        storage.updateLastWebApkUpdateHashAccepted(identityHash("foo", SHORT_NAME, "3"));

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));
    }

    /** Successfully completing an approved update forgets its accepted hash. */
    @Test
    public void testSuccessfulUpdateClearsAcceptedHash() {
        WebappDataStorage storage = getStorage(WEBAPK_PACKAGE_NAME);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);
        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = "foo";
        onGotManifestData(updateManager, fetchedData);
        assertTrue(updateManager.updateRequested());
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        assertEquals(
                identityHash("foo", SHORT_NAME, PRIMARY_ICON_MURMUR2_HASH),
                storage.getLastWebApkUpdateHashAccepted());

        tryCompletingUpdate(updateManager, storage, WebApkInstallResult.SUCCESS);
        assertTrue(TextUtils.isEmpty(storage.getLastWebApkUpdateHashAccepted()));
    }

    /**
     * Regression test for a dialog bypass: a silent update followed by a name/short name update
     * which moves the '|' delimiter between the fields and adds a fragment to the icon URL must
     * still show the app identity dialog.
     */
    @Test
    public void testDialogNotBypassedByDelimiterShiftAndIconFragment() {
        ManifestData androidData = defaultManifestData();
        androidData.name = "Calculator";
        androidData.shortName = "Calculator|Bank";

        // Step 1: only a non-identity field changes.
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = androidData.name;
        fetchedData.shortName = androidData.shortName;
        fetchedData.backgroundColor = DIFFERENT_BACKGROUND_COLOR;
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 0);

        // Step 2: shift the delimiter and add a fragment to the (unchanged) icon.
        fetchedData.name = "Calculator|Calculator";
        fetchedData.shortName = "Bank";
        String fragmentIconUrl = PRIMARY_ICON_URL + "#v2";
        fetchedData.iconUrlToMurmur2HashMap.remove(PRIMARY_ICON_URL);
        fetchedData.iconUrlToMurmur2HashMap.put(fragmentIconUrl, PRIMARY_ICON_MURMUR2_HASH);
        fetchedData.primaryIconUrl = fragmentIconUrl;
        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
    }

    @Test
    public void testEmptyAppIdentityHash() {
        // Setup the test to trigger a null mFetchedInfo within WebApkUpdateManager.
        registerWebApk(
                WEBAPK_PACKAGE_NAME,
                defaultManifestData(),
                REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(updateManager.updateRequested());
        assertEquals(NAME, updateManager.requestedUpdateName());

        // Given a null mFetchedInfo (see above) this path should exercise
        // WebApkUpdateManager#getAppIdentityHash returning a blank hash, which should not be
        // treated as a trigger for the pre-approved path when it comes to AppIdentity updates.
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();

        assertFalse(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 1);
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_PRE_APPROVED, 0);
    }

    /** Test for crashing when IntentDataProvider is null, as per https://crbug.com/40851507. */
    @Test
    public void testDoesntCrashWithNullProvider() {
        ManifestData androidManifestData = defaultManifestData();
        registerWebApk(
                WEBAPK_PACKAGE_NAME, androidManifestData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager, androidManifestData.shortcuts);
        assertTrue(updateManager.updateCheckStarted());
        updateManager.onGotManifestData(
                /* fetchedIntentDataProvider= */ null,
                /* primaryIconUrl= */ null,
                /* splashIconUrl= */ null);
    }

    @Test
    public void testManifestIdChangeShouldNotUpdate() {
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.id = MANIFEST_ID + "1";
        assertFalse(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
    }

    @Test
    public void testAppKeyNotChangeWhenUpdate() {
        ManifestData androidData = defaultManifestData();
        androidData.appKey = WEB_MANIFEST_URL;
        registerWebApk(WEBAPK_PACKAGE_NAME, androidData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        ManifestData fetchedData = defaultManifestData();
        fetchedData.appKey = "another id";
        // Set a different backgroundColor to trigger an update.
        fetchedData.backgroundColor = DIFFERENT_BACKGROUND_COLOR;
        onGotManifestData(updateManager, fetchedData);

        assertTrue(updateManager.updateRequested());
        assertEquals(WEB_MANIFEST_URL, updateManager.requestedAppKey());
    }

    /**
     * Tests that WebAPK updates keeps the default appKey when no value specified from the WebAPK's
     * Android Manifest <meta-data>.
     */
    @Test
    public void testEmptyManifestAppKeyHasDefault() {
        ManifestData androidData = defaultManifestData();
        androidData.id = null;
        androidData.appKey = null;

        registerWebApk(WEBAPK_PACKAGE_NAME, androidData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        assertEquals(WEB_MANIFEST_URL, updateManager.requestedAppKey());
    }

    /**
     * Tests that WebAPK updates keeps the default appKey when no value specified from the WebAPK's
     * Android Manifest <meta-data>.
     */
    @Test
    public void testUpdateWithCustomName() {
        ManifestData androidData = defaultManifestData();
        androidData.name = "custom name";
        androidData.hasCustomName = true;

        registerWebApk(WEBAPK_PACKAGE_NAME, androidData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        onGotDifferentData(updateManager);
        assertTrue(updateManager.updateRequested());
        assertEquals(androidData.name, updateManager.requestedUpdateName());
    }

    @Test
    public void testMaskableIconChangeWithNullBitmapDoesNotShowIconDialog() {
        ManifestData androidData = defaultManifestData();
        registerWebApk(WEBAPK_PACKAGE_NAME, androidData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager);
        assertTrue(updateManager.updateCheckStarted());

        ManifestData fetchedData = defaultManifestData();
        fetchedData.isPrimaryIconMaskable = true;
        onGotManifestData(updateManager, fetchedData);

        assertTrue(updateManager.updateRequested());
        assertNull(updateManager.lastDialogIconChanging());
        verifyHistograms(HISTOGRAM_SHOWING, 0);
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 1);

        // When shortName also changes alongside isPrimaryIconMaskable with null bitmap, the dialog
        // should be shown without icons (iconChanging == false).
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);
        TestWebApkUpdateManager nameChangeUpdateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, nameChangeUpdateManager);
        assertTrue(nameChangeUpdateManager.updateCheckStarted());

        fetchedData.shortName = "New Short Name";
        onGotManifestData(nameChangeUpdateManager, fetchedData);

        assertTrue(nameChangeUpdateManager.updateRequested());
        assertEquals(Boolean.FALSE, nameChangeUpdateManager.lastDialogIconChanging());
        verifyHistograms(HISTOGRAM_SHOWING, 1);
        verifyHistograms(HISTOGRAM_NOT_SHOWING, 1);
    }

    @Test
    public void testUpdateReasonHistogramNoChanges() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.TOTAL)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.NONE)
                        .build();

        assertFalse(
                checkUpdateNeededForFetchedManifest(defaultManifestData(), defaultManifestData()));
        watcher.assertExpected();
    }

    @Test
    public void testUpdateReasonHistogramMultipleReasons() {
        ManifestData androidData = defaultManifestData();
        ManifestData fetchedData = defaultManifestData();
        fetchedData.name = DIFFERENT_NAME;
        fetchedData.shareTargetAction = "/action2.html";
        fetchedData.darkThemeColor = 99L;
        fetchedData.orientation = ScreenOrientationLockType.LANDSCAPE;
        fetchedData.shortcuts.add(
                new WebApkExtras.ShortcutItem(
                        "name", "shortName", "launchUrl", "iconUrl", "iconHash", new WebappIcon()));

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.TOTAL)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.UPDATE_NEEDED)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.NAME_DIFFERS)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.ORIENTATION_DIFFERS)
                        .expectIntRecord(
                                "WebApk.Update.Reason", UpdateReason.WEB_SHARE_TARGET_DIFFERS)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.SHORTCUTS_DIFFER)
                        .expectIntRecord(
                                "WebApk.Update.Reason", UpdateReason.DARK_THEME_COLOR_DIFFERS)
                        .build();

        assertTrue(checkUpdateNeededForFetchedManifest(androidData, fetchedData));
        watcher.assertExpected();
    }

    @Test
    public void testUpdateReasonHistogramFailedManifestFetch() {
        ManifestData androidManifestData = defaultManifestData();
        registerWebApk(
                WEBAPK_PACKAGE_NAME, androidManifestData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager, androidManifestData.shortcuts);
        assertTrue(updateManager.updateCheckStarted());

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("WebApk.Update.Reason").build();
        updateManager.onGotManifestData(
                /* fetchedIntentDataProvider= */ null,
                /* primaryIconUrl= */ null,
                /* splashIconUrl= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testUpdateReasonHistogramFailedManifestFetchOldShellApk() {
        ManifestData androidManifestData = defaultManifestData();
        registerWebApk(
                WEBAPK_PACKAGE_NAME, androidManifestData, REQUEST_UPDATE_FOR_SHELL_APK_VERSION - 1);
        mClockRule.advanceMillis(WebappDataStorage.UPDATE_INTERVAL);

        TestWebApkUpdateManager updateManager = new TestWebApkUpdateManager(mActivity);
        updateIfNeeded(WEBAPK_PACKAGE_NAME, updateManager, androidManifestData.shortcuts);
        assertTrue(updateManager.updateCheckStarted());

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.TOTAL)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.UPDATE_NEEDED)
                        .expectIntRecord("WebApk.Update.Reason", UpdateReason.OLD_SHELL_APK)
                        .build();
        updateManager.onGotManifestData(
                /* fetchedIntentDataProvider= */ null,
                /* primaryIconUrl= */ null,
                /* splashIconUrl= */ null);
        watcher.assertExpected();
    }
}
