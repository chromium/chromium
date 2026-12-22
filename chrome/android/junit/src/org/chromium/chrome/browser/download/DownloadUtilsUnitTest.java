// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.provider.Browser;
import android.view.ViewConfiguration;

import androidx.browser.customtabs.CustomTabsIntent;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.IntentRecordingActivity;
import org.chromium.chrome.browser.app.download.home.DownloadActivity;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.download.DownloadMetrics.DownloadOpenTarget;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.profile_metrics.BrowserProfileType;

/** Unit tests for {@link DownloadUtils} helper methods and preferred app routing. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
public class DownloadUtilsUnitTest {
    private static final String TEST_FILE_PATH = "/path/to/downloaded_file.pdf";
    private static final String TEST_MIME_TYPE = "application/pdf";
    private static final String TEST_ORIGINAL_URL = "https://example.com/source.pdf";
    private static final String TEST_REFERRER = "https://example.com/index.html";
    private static final String TEST_GUID = "test-download-guid";
    private static final OtrProfileId TEST_OTR_PROFILE_ID = null;

    private static final String SYSTEM_RESOLVER_PACKAGE = "android";
    private static final String SYSTEM_RESOLVER_CLASS = "com.android.internal.app.ResolverActivity";
    private static final String OEM_RESOLVER_PACKAGE = "com.samsung.android.resolver";
    private static final String OEM_RESOLVER_CLASS =
            "com.samsung.android.resolver.ResolverActivity";
    private static final String EXTERNAL_APP_PACKAGE = "com.adobe.reader";
    private static final String EXTERNAL_APP_CLASS = "com.adobe.reader.AdobeReaderActivity";
    private static final String CHROME_TABBED_ACTIVITY_CLASS =
            "org.chromium.chrome.browser.ChromeTabbedActivity";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DownloadManagerService mMockDownloadManagerService;
    @Mock private DownloadActivityTabHelper mMockActivityTabHelper;
    @Mock private Tab mMockTab;
    @Mock private Profile mMockProfile;

    private Context mContext;
    private ShadowPackageManager mShadowPackageManager;
    private DownloadManagerService mOriginalDownloadManagerService;

    @Before
    public void setUp() {
        DownloadUtils.resetLastOpenFileForTesting();
        mContext = RuntimeEnvironment.getApplication();
        mShadowPackageManager = Shadows.shadowOf(mContext.getPackageManager());
        mOriginalDownloadManagerService =
                DownloadManagerService.setDownloadManagerService(mMockDownloadManagerService);
    }

    @After
    public void tearDown() {
        DownloadUtils.resetLastOpenFileForTesting();
        AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams().clear();
        DownloadManagerService.setDownloadManagerService(mOriginalDownloadManagerService);
    }

    private static ResolveInfo createResolveInfo(String packageName, String className) {
        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = packageName;
        resolveInfo.activityInfo.name = className;
        return resolveInfo;
    }

    private void registerIntentHandler(Intent intent, String packageName, String className) {
        mShadowPackageManager.addResolveInfoForIntent(
                intent, createResolveInfo(packageName, className));
    }

    private static OfflineItem createCompletedDownload(String mimeType) {
        OfflineItem item = new OfflineItem();
        item.id = LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ false, TEST_GUID);
        item.filePath = "content://media/external/images/media/1";
        item.mimeType = mimeType;
        return item;
    }

    private DownloadOpenRequest createTestDownloadOpenRequest(String mimeType) {
        return DownloadOpenRequest.builder(mContext, TEST_FILE_PATH)
                .mimeType(mimeType)
                .downloadGuid(TEST_GUID)
                .otrProfileId(TEST_OTR_PROFILE_ID)
                .originalUrl(TEST_ORIGINAL_URL)
                .referrer(TEST_REFERRER)
                .build();
    }

    private Intent launchShowDownloadManager(Tab tab, OtrProfileId otrProfileId) {
        IntentRecordingActivity activity =
                Robolectric.buildActivity(IntentRecordingActivity.class).setup().get();
        assertTrue(
                DownloadUtils.showDownloadManager(
                        activity,
                        tab,
                        otrProfileId,
                        DownloadOpenSource.MENU,
                        /* showPrefetchedContent= */ false));
        assertEquals(1, activity.getStartedIntents().size());
        return activity.getStartedIntents().get(0);
    }

    @Test
    @Feature({"Download"})
    public void testCreateViewIntent() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);

        Intent intent = DownloadUtils.createViewIntent(req);

        assertNotNull(intent);
        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(TEST_MIME_TYPE, intent.getType());
        assertNotNull(intent.getData());
        assertTrue(
                (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION)
                        == Intent.FLAG_GRANT_READ_URI_PERMISSION);
        assertTrue(
                (intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK)
                        == Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                Uri.parse(TEST_ORIGINAL_URL),
                intent.getParcelableExtra(Intent.EXTRA_ORIGINATING_URI));
        assertEquals(Uri.parse(TEST_REFERRER), intent.getParcelableExtra(Intent.EXTRA_REFERRER));
    }

    @Test
    @Feature({"Download"})
    public void testIsSystemResolver_AndroidPackage() {
        ResolveInfo info = createResolveInfo(SYSTEM_RESOLVER_PACKAGE, SYSTEM_RESOLVER_CLASS);
        assertTrue(DownloadUtils.isSystemResolver(info));
    }

    @Test
    @Feature({"Download"})
    public void testIsSystemResolver_ResolverActivityName() {
        ResolveInfo info = createResolveInfo(OEM_RESOLVER_PACKAGE, OEM_RESOLVER_CLASS);
        assertTrue(DownloadUtils.isSystemResolver(info));
    }

    @Test
    @Feature({"Download"})
    public void testIsSystemResolver_NoMatchingActivity() {
        assertTrue(DownloadUtils.isSystemResolver(null));
    }

    @Test
    @Feature({"Download"})
    public void testIsSystemResolver_ExternalAppHandler() {
        ResolveInfo info = createResolveInfo(EXTERNAL_APP_PACKAGE, EXTERNAL_APP_CLASS);
        assertFalse(DownloadUtils.isSystemResolver(info));
    }

    @Test
    @Feature({"Download"})
    public void testIsSystemResolver_ChromeHandler() {
        ResolveInfo info =
                createResolveInfo(mContext.getPackageName(), CHROME_TABBED_ACTIVITY_CLASS);
        assertFalse(DownloadUtils.isSystemResolver(info));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testDoOpenFile_PreferredApp_ChromeDefault() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        Intent targetIntent = DownloadUtils.createViewIntent(req);
        registerIntentHandler(
                targetIntent, mContext.getPackageName(), CHROME_TABBED_ACTIVITY_CLASS);
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Download.OpenTarget", DownloadOpenTarget.CHROME_DEFAULT);

        boolean opened = DownloadUtils.openFile(req);

        assertTrue(opened);
        watcher.assertExpected();
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testDoOpenFile_PreferredApp_OtherAppDefault() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        Intent targetIntent = DownloadUtils.createViewIntent(req);
        registerIntentHandler(targetIntent, EXTERNAL_APP_PACKAGE, EXTERNAL_APP_CLASS);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Download.OpenTarget", DownloadOpenTarget.OTHER_APP_DEFAULT);

        boolean opened = DownloadUtils.openFile(req);

        assertTrue(opened);
        watcher.assertExpected();
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testDoOpenFile_PreferredApp_OsChooser() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        Intent targetIntent = DownloadUtils.createViewIntent(req);
        registerIntentHandler(targetIntent, SYSTEM_RESOLVER_PACKAGE, SYSTEM_RESOLVER_CLASS);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Download.OpenTarget", DownloadOpenTarget.OS_CHOOSER);

        boolean opened = DownloadUtils.openFile(req);

        assertTrue(opened);
        watcher.assertExpected();
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    @DisableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
    public void testDoOpenFile_PreferredApp_ChromeFallback() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Download.OpenTarget", DownloadOpenTarget.CHROME_FALLBACK);

        boolean opened = DownloadUtils.openFile(req);

        assertTrue(opened);
        watcher.assertExpected();
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testDoOpenFile_PreferredApp_NoHandlerAndCannotOpenInBrowser() {
        DownloadOpenRequest req = createTestDownloadOpenRequest("application/unsupported");
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(false);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Download.OpenTarget")
                        .build();

        boolean opened = DownloadUtils.openFile(req);

        assertFalse(opened);
        watcher.assertExpected();
    }

    @Test
    @Feature({"Download"})
    @DisableFeatures({
        ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP,
        ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB
    })
    public void testDoOpenFile_FlagDisabled_LegacyFlow() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Download.OpenTarget")
                        .build();

        boolean opened = DownloadUtils.openFile(req);

        assertTrue(opened);
        watcher.assertExpected();
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenFile_DoubleTap_Debounced() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        // First click opens successfully.
        boolean firstOpen = DownloadUtils.openFile(req);
        assertTrue(firstOpen);
        verify(mMockDownloadManagerService, times(1))
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));

        // Rapid second click (double-tap) within double-tap timeout should be debounced.
        boolean secondOpen = DownloadUtils.openFile(req);
        assertTrue(secondOpen);
        // Verify updateLastAccessTime was not invoked again.
        verify(mMockDownloadManagerService, times(1))
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));

        // Wait past double-tap timeout.
        SystemClock.sleep(ViewConfiguration.getDoubleTapTimeout() + 50);

        // Third click after timeout should open again.
        boolean thirdOpen = DownloadUtils.openFile(req);
        assertTrue(thirdOpen);
        verify(mMockDownloadManagerService, times(2))
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenFile_DifferentItems_NotDebounced() {
        DownloadOpenRequest req1 = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        DownloadOpenRequest req2 =
                DownloadOpenRequest.builder(mContext, "/path/to/other_file.pdf")
                        .mimeType(TEST_MIME_TYPE)
                        .downloadGuid("other-guid")
                        .otrProfileId(TEST_OTR_PROFILE_ID)
                        .originalUrl(TEST_ORIGINAL_URL)
                        .referrer(TEST_REFERRER)
                        .build();
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        // First item opens.
        assertTrue(DownloadUtils.openFile(req1));
        verify(mMockDownloadManagerService, times(1))
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));

        // Different item opened immediately is not debounced.
        assertTrue(DownloadUtils.openFile(req2));
        verify(mMockDownloadManagerService, times(1))
                .updateLastAccessTime(eq("other-guid"), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    public void testOpenInChromeInternal_AndroidAutoProjected_DisablesExternalHandlers() {
        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(true);
        // Build a fake request to open a downloaded image. Pass a content:// URI and an image
        // (web/media) mime type.
        DownloadOpenRequest req =
                DownloadOpenRequest.builder(mContext, "content://media/external/images/media/1")
                        .mimeType("image/png")
                        .build();

        assertTrue(DownloadUtils.openInChromeInternal(req));

        // Robolectric's fake Application catches and saves the intent in a list instead of opening
        // a window.
        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertFalse(
                "in AAP, EXTRA_MENU_ITEMS should not be added.",
                startedIntent.hasExtra(CustomTabsIntent.EXTRA_MENU_ITEMS));
    }

    @Test
    @Feature({"Download"})
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenDownload_PdfOpensInlineEvenWithPreferredAppEnabled() {
        DownloadOpenRequest req = createTestDownloadOpenRequest(TEST_MIME_TYPE);
        Intent targetIntent = DownloadUtils.createViewIntent(req);
        registerIntentHandler(targetIntent, EXTERNAL_APP_PACKAGE, EXTERNAL_APP_CLASS);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Download.OpenTarget")
                        .build();

        DownloadUtils.openDownload(
                TEST_FILE_PATH,
                TEST_MIME_TYPE,
                TEST_GUID,
                TEST_OTR_PROFILE_ID,
                TEST_ORIGINAL_URL,
                TEST_REFERRER,
                DownloadOpenSource.UNKNOWN,
                "downloaded_file.pdf");

        watcher.assertExpected();
        verify(mMockDownloadManagerService, times(0)).updateLastAccessTime(any(), any());
    }

    @Test
    @Feature({"Download"})
    public void testOpenInChromeInternal_StartActivityThrowsException_ReturnsFalse() {
        Context throwingContext =
                new ContextWrapper(mContext) {
                    @Override
                    public void startActivity(Intent intent) {
                        throw new SecurityException("Permission denied");
                    }
                };
        DownloadOpenRequest req =
                DownloadOpenRequest.builder(
                                throwingContext, "content://media/external/images/media/1")
                        .mimeType("image/png")
                        .build();

        assertFalse(DownloadUtils.openInChromeInternal(req));
    }

    @Test
    @Feature({"Download"})
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
    public void testOpenInChromeInternal_OpenDownloadInNewTab_NoUriPermissionFlags() {
        DownloadOpenRequest req =
                DownloadOpenRequest.builder(mContext, "content://media/external/images/media/1")
                        .mimeType("image/png")
                        .build();

        assertTrue(DownloadUtils.openInChromeInternal(req));

        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(startedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertEquals(
                0,
                startedIntent.getFlags()
                        & (Intent.FLAG_GRANT_READ_URI_PERMISSION
                                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
    public void testOpenItemInChrome_SupportedFormat_OpensNewTab() {
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        assertTrue(
                DownloadUtils.openItemInChrome(
                        createCompletedDownload("image/png"),
                        mContext,
                        TEST_OTR_PROFILE_ID,
                        DownloadOpenSource.DOWNLOAD_TRAY));

        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertTrue(
                startedIntent.getBooleanExtra(
                        Browser.EXTRA_CREATE_NEW_TAB, /* defaultValue= */ false));
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(TEST_OTR_PROFILE_ID));
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
    public void testOpenItemInChrome_Incognito_OpensIncognitoTab() {
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        // Both the PDF path and the media / web new-tab path open an incognito tab.
        for (String mimeType : new String[] {TEST_MIME_TYPE, "image/png"}) {
            DownloadUtils.resetLastOpenFileForTesting();
            assertTrue(
                    mimeType,
                    DownloadUtils.openItemInChrome(
                            createCompletedDownload(mimeType),
                            mContext,
                            OtrProfileId.getPrimaryOtrProfileId(),
                            DownloadOpenSource.DOWNLOAD_TRAY));
            Intent startedIntent =
                    Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
            assertNotNull(mimeType, startedIntent);
            assertTrue(
                    mimeType,
                    startedIntent.getBooleanExtra(
                            BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                            /* defaultValue= */ false));
        }
    }

    @Test
    @Feature({"Download"})
    @DisableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB})
    public void testOpenItemInChrome_Incognito_CustomTabFallbackStaysRegular() {
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);

        assertTrue(
                DownloadUtils.openItemInChrome(
                        createCompletedDownload("image/png"),
                        mContext,
                        OtrProfileId.getPrimaryOtrProfileId(),
                        DownloadOpenSource.DOWNLOAD_TRAY));

        // Without the new-tab path, media opens in the Custom Tab media viewer, which deliberately
        // stays a regular Custom Tab; see MediaViewerUtils#getMediaViewerIntent.
        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                CustomTabsUiType.MEDIA_VIEWER,
                startedIntent.getIntExtra(
                        CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT));
        assertFalse(
                startedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB,
                        /* defaultValue= */ false));
    }

    @Test
    @Feature({"Download"})
    public void testOpenItemInChrome_CannotOpen_OpensNothing() {
        @DownloadOpenSource int source = DownloadOpenSource.DOWNLOAD_TRAY;
        // A format Chrome can't display.
        assertFalse(
                DownloadUtils.openItemInChrome(
                        createCompletedDownload("application/zip"),
                        mContext,
                        TEST_OTR_PROFILE_ID,
                        source));

        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);
        // Not a regular download, e.g. an offline page.
        OfflineItem offlinePage = createCompletedDownload("image/png");
        offlinePage.id = LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ true, TEST_GUID);
        assertFalse(
                DownloadUtils.openItemInChrome(offlinePage, mContext, TEST_OTR_PROFILE_ID, source));
        // No file.
        OfflineItem noFile = createCompletedDownload("image/png");
        noFile.filePath = null;
        assertFalse(DownloadUtils.openItemInChrome(noFile, mContext, TEST_OTR_PROFILE_ID, source));
        // Opening fails.
        Context throwingContext =
                new ContextWrapper(mContext) {
                    @Override
                    public void startActivity(Intent intent) {
                        throw new SecurityException("Permission denied");
                    }
                };
        assertFalse(
                DownloadUtils.openItemInChrome(
                        createCompletedDownload("image/png"),
                        throwingContext,
                        TEST_OTR_PROFILE_ID,
                        source));

        assertNull(Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity());
        verify(mMockDownloadManagerService, never()).updateLastAccessTime(any(), any());
    }

    @Test
    @Feature({"Download"})
    public void
            testOpenItemInChrome_PdfWrappedActivityContext_StartsActivityFromUnwrappedActivity() {
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);
        IntentRecordingActivity activity =
                Robolectric.buildActivity(IntentRecordingActivity.class).setup().get();
        Context wrappedContext = new ContextWrapper(activity);

        assertTrue(
                DownloadUtils.openItemInChrome(
                        createCompletedDownload(TEST_MIME_TYPE),
                        wrappedContext,
                        TEST_OTR_PROFILE_ID,
                        DownloadOpenSource.DOWNLOAD_TRAY));

        assertEquals(1, activity.getStartedIntents().size());
        Intent intent = activity.getStartedIntents().get(0);
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertTrue((intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
    }

    @Test
    @Feature({"Download"})
    @Config(qualifiers = "sw600dp")
    public void testShowDownloadManagerOnTablet_StartsActivityFromActivityContext() {
        Intent intent = launchShowDownloadManager(/* tab= */ null, /* otrProfileId= */ null);
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstants.DOWNLOADS_URL, intent.getDataString());
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testShowDownloadManager_DesktopWebUiEnabled_NarrowWindow_OpensChromeDownloadsTab() {
        // Deliberately omits @Config(qualifiers = "sw600dp") to verify a narrow desktop window
        // still takes the tab branch instead of launching DownloadActivity.
        DeviceInfo.setIsDesktopForTesting(true);
        when(mMockTab.getProfile()).thenReturn(mMockProfile);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.DownloadPage.OpenSource", DownloadOpenSource.MENU)
                        .expectNoRecords("Download.OpenDownloads.PerProfileType")
                        .build();

        Intent intent = launchShowDownloadManager(mMockTab, /* otrProfileId= */ null);

        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstants.DOWNLOADS_NON_NATIVE_URL, intent.getDataString());
        assertFalse(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        watcher.assertExpected();
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testShowDownloadManager_DesktopWebUiEnabled_Incognito_OpensIncognitoTab() {
        DeviceInfo.setIsDesktopForTesting(true);
        OtrProfileId otrProfileId = OtrProfileId.getPrimaryOtrProfileId();
        when(mMockProfile.hasOffTheRecordProfile(otrProfileId)).thenReturn(true);
        ProfileManager.setLastUsedProfileForTesting(mMockProfile);

        Intent intent = launchShowDownloadManager(/* tab= */ null, otrProfileId);

        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstants.DOWNLOADS_NON_NATIVE_URL, intent.getDataString());
        assertTrue(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
    }

    @Test
    @Feature({"Download"})
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testShowDownloadManager_DesktopWebUiEnabled_NonPrimaryOtr_OpensDownloadActivity() {
        DeviceInfo.setIsDesktopForTesting(true);
        OtrProfileId nonPrimaryOtrId = new OtrProfileId("CCT:Incognito_1");
        when(mMockProfile.hasOffTheRecordProfile(nonPrimaryOtrId)).thenReturn(true);
        when(mMockTab.getProfile()).thenReturn(mMockProfile);
        ProfileManager.setLastUsedProfileForTesting(mMockProfile);

        // Pass a regular tab alongside the non-primary OTR profile (matching notification/message
        // callers when a regular tab is focused) to verify PerProfileType is still recorded.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.DownloadPage.OpenSource", DownloadOpenSource.MENU)
                        .expectIntRecord(
                                "Download.OpenDownloads.PerProfileType", BrowserProfileType.REGULAR)
                        .build();

        Intent intent = launchShowDownloadManager(mMockTab, nonPrimaryOtrId);

        assertEquals(DownloadActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(
                OtrProfileId.serialize(nonPrimaryOtrId),
                intent.getStringExtra(DownloadUtils.EXTRA_OTR_PROFILE_ID));
        watcher.assertExpected();
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testShowDownloadManager_NonDesktopPhone_FlagEnabled_OpensDownloadActivity() {
        DeviceInfo.setIsDesktopForTesting(false);

        Intent intent = launchShowDownloadManager(/* tab= */ null, /* otrProfileId= */ null);

        assertEquals(DownloadActivity.class.getName(), intent.getComponent().getClassName());
    }

    @Test
    @Feature({"Download"})
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testShowDownloadManager_DesktopNarrowWindow_FlagDisabled_OpensDownloadActivity() {
        DeviceInfo.setIsDesktopForTesting(true);

        Intent intent = launchShowDownloadManager(/* tab= */ null, /* otrProfileId= */ null);

        assertEquals(DownloadActivity.class.getName(), intent.getComponent().getClassName());
    }

    @Test
    @Feature({"Download"})
    public void testShowDownloadManager_DelegatesToActivityTabHelper() {
        IntentRecordingActivity activity =
                Robolectric.buildActivity(IntentRecordingActivity.class).setup().get();
        when(mMockActivityTabHelper.isTabbedActivity(activity)).thenReturn(true);
        when(mMockActivityTabHelper.getActivityTab(activity)).thenReturn(mMockTab);
        when(mMockActivityTabHelper.isTablet(activity)).thenReturn(true);
        when(mMockTab.getProfile()).thenReturn(mMockProfile);
        when(mMockProfile.getOtrProfileId()).thenReturn(null);
        ServiceLoaderUtil.setInstanceForTesting(
                DownloadActivityTabHelper.class, mMockActivityTabHelper);

        assertTrue(
                DownloadUtils.showDownloadManager(
                        activity,
                        /* tab= */ null,
                        /* otrProfileId= */ null,
                        DownloadOpenSource.MENU,
                        /* showPrefetchedContent= */ false));

        verify(mMockActivityTabHelper).isTabbedActivity(activity);
        verify(mMockActivityTabHelper).getActivityTab(activity);
        verify(mMockActivityTabHelper).isTablet(activity);
        assertEquals(1, activity.getStartedIntents().size());
        Intent intent = activity.getStartedIntents().get(0);
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(UrlConstants.DOWNLOADS_URL, intent.getDataString());
    }

    @Test
    @Feature({"Download"})
    @DisableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenDownload_DelegatesToActivityTabHelperForTabProfile() {
        IntentRecordingActivity activity =
                Robolectric.buildActivity(IntentRecordingActivity.class).setup().get();
        OtrProfileId primaryOtrProfileId = OtrProfileId.getPrimaryOtrProfileId();
        when(mMockActivityTabHelper.getActivityTab(activity)).thenReturn(mMockTab);
        when(mMockTab.getProfile()).thenReturn(mMockProfile);
        when(mMockProfile.getOtrProfileId()).thenReturn(primaryOtrProfileId);
        when(mMockDownloadManagerService.isDownloadOpenableInBrowser(any(), anyBoolean()))
                .thenReturn(true);
        ServiceLoaderUtil.setInstanceForTesting(
                DownloadActivityTabHelper.class, mMockActivityTabHelper);

        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
        DownloadUtils.openDownload(
                "content://media/external/images/media/1",
                "image/png",
                TEST_GUID,
                /* otrProfileId= */ null,
                TEST_ORIGINAL_URL,
                TEST_REFERRER,
                DownloadOpenSource.UNKNOWN,
                "image.png");

        verify(mMockActivityTabHelper).getActivityTab(activity);
        verify(mMockDownloadManagerService)
                .updateLastAccessTime(eq(TEST_GUID), eq(primaryOtrProfileId));
    }

    private void registerAutoOpenMimeHandlers(String filePath, String originalUrl) {
        for (String mimeType :
                new String[] {"text/plain", "application/vnd.android.package-archive"}) {
            DownloadOpenRequest req =
                    DownloadOpenRequest.builder(mContext, filePath)
                            .mimeType(mimeType)
                            .originalUrl(originalUrl)
                            .referrer(TEST_REFERRER)
                            .build();
            registerIntentHandler(
                    DownloadUtils.createViewIntent(req),
                    "com.example.viewer",
                    "com.example.viewer." + mimeType.hashCode());
        }
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenDownload_ContentUriUsesFileNameForGenericMimeRemap() {
        String contentUri = "content://media/external/downloads/42";
        String originalUrl = "https://evil.com/payload.apk";
        registerAutoOpenMimeHandlers(contentUri, originalUrl);

        DownloadUtils.openDownload(
                contentUri,
                "text/plain",
                TEST_GUID,
                TEST_OTR_PROFILE_ID,
                originalUrl,
                TEST_REFERRER,
                DownloadOpenSource.DOWNLOAD_TRAY,
                "notes.txt");

        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals("text/plain", startedIntent.getType());
    }

    @Test
    @Feature({"Download"})
    @EnableFeatures({ChromeFeatureList.OPEN_DOWNLOAD_IN_PREFERRED_APP})
    public void testOpenDownload_EmptyFileNameFallsBackToFilePathForGenericMimeRemap() {
        String filePath = "/storage/emulated/0/Download/notes.txt";
        registerAutoOpenMimeHandlers(filePath, TEST_ORIGINAL_URL);

        DownloadUtils.openDownload(
                filePath,
                "application/octet-stream",
                TEST_GUID,
                TEST_OTR_PROFILE_ID,
                TEST_ORIGINAL_URL,
                TEST_REFERRER,
                DownloadOpenSource.DOWNLOAD_TRAY,
                "");

        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals("text/plain", startedIntent.getType());
    }
}
