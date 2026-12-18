// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.handoff.HandoffController.HANDOFF_INTENT_DISPATCHER_CLASS_NAME;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ComponentCaller;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.Process;
import android.provider.Browser;

import androidx.browser.auth.AuthTabIntent;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.FileHandlingData;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.browser.trusted.sharing.ShareData;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowContextImpl;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browserservices.SessionDataHolder;
import org.chromium.chrome.browser.browserservices.SessionHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.handoff.HandoffUtils;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.externalauth.ExternalAuthUtils;

import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;

/** Unit tests for {@link LaunchIntentDispatcher}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE,
    ChromeFeatureList.GLIC_BACKGROUND_TRIGGERING,
    ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
    ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING
})
public class LaunchIntentDispatcherTest {
    /** Robolectric can't grant URI permissions to the client, or set the initial caller. */
    private static class TestActivity extends Activity {
        // URI permission mode flags granted to the client (TEST_PID / TEST_UID).
        private final Map<Uri, Integer> mClientUriPermissions = new HashMap<>();
        private final Map<Uri, Integer> mClientFullUriPermissions = new HashMap<>();
        private ComponentCaller mMockInitialCaller;

        @Override
        public int checkUriPermission(Uri uri, int pid, int uid, int modeFlags) {
            return checkPermissionMap(
                    mClientUriPermissions, uri, pid == TEST_PID && uid == TEST_UID, modeFlags);
        }

        @Override
        public int checkContentUriPermissionFull(Uri uri, int pid, int uid, int modeFlags) {
            return checkPermissionMap(
                    mClientFullUriPermissions,
                    uri,
                    (pid == TEST_PID || pid == -1) && uid == TEST_UID,
                    modeFlags);
        }

        private static int checkPermissionMap(
                Map<Uri, Integer> permissions, Uri uri, boolean isClient, int modeFlags) {
            int grantedFlags = isClient ? permissions.getOrDefault(uri, 0) : 0;
            return modeFlags != 0 && (grantedFlags & modeFlags) == modeFlags
                    ? PackageManager.PERMISSION_GRANTED
                    : PackageManager.PERMISSION_DENIED;
        }

        @Override
        public ComponentCaller getInitialCaller() {
            return mMockInitialCaller != null ? mMockInitialCaller : super.getInitialCaller();
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public TemporaryFolder mTempFolder = new TemporaryFolder();

    @Mock private CustomTabsConnection mCustomTabsConnection;
    @Mock private SessionDataHolder mSessionDataHolder;
    @Mock private SessionHandler mSessionHandler;
    @Mock private ActivityManager mActivityManager;
    @Mock IntentHandler.Natives mIntentHandlerNativeMock;
    @Mock ExternalIntentUrlChecker.Natives mExternalIntentUrlCheckerNativeMock;
    @Mock private ExternalAuthUtils mExternalAuthUtils;
    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;
    @Mock private Profile mProfile;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;
    @Mock private ActorKeyedService mActorKeyedService;

    private TestActivity mActivity;

    @Before
    public void setUp() {
        ExternalIntentUrlCheckerJni.setInstanceForTesting(mExternalIntentUrlCheckerNativeMock);
        doReturn(true).when(mExternalIntentUrlCheckerNativeMock).validateUrl(any());
        IntentHandlerJni.setInstanceForTesting(mIntentHandlerNativeMock);

        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtils);
        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);

        mActivity = Robolectric.buildActivity(TestActivity.class).get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        // Differs from both RESULT_OK and RESULT_CANCELED, so that asserting either is meaningful.
        mActivity.setResult(Activity.RESULT_FIRST_USER);

        CustomTabsConnection.setInstanceForTesting(mCustomTabsConnection);
        doReturn(-1).when(mCustomTabsConnection).getClientUidForSession(any());
        doReturn(-1).when(mCustomTabsConnection).getClientPidForSession(any());
        SessionDataHolder.setInstanceForTesting(mSessionDataHolder);
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER);
    }

    @After
    public void tearDown() {
        WebAppLaunchHandler.clearVerifiedDataForTesting();
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER);
        ActorKeyedServiceFactory.setForTesting(null);
        ActorForegroundServiceController.setInstanceForTesting(null);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(null);
        MultiWindowTestUtils.resetInstanceInfo();
    }

    @Test
    public void testDispatchToCustomTabActivity_DelegatesToExistingHandler() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        doReturn(mSessionHandler).when(mSessionDataHolder).getActiveHandlerForIntent(any());
        doReturn(true).when(mSessionHandler).handleIntent(any());
        int taskId = 123;
        doReturn(taskId).when(mSessionHandler).getTaskId();

        useMockActivityManager();

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        verify(mSessionHandler).handleIntent(intent);
        verify(mActivityManager).moveTaskToFront(eq(taskId), anyInt());
    }

    @Test
    public void testDispatchToCustomTabActivity_StartsNewActivityIfNoHandler() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
        verifyNoInteractions(mSessionHandler);
    }

    @Test
    public void testDispatchToCustomTabActivity_CrossTaskTwaRouting_DelegatesToExistingHandler() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);
        intent.putExtra(IntentHandler.EXTRA_CCT_EARLY_NAV, true);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.spoofed.app");

        doReturn(null).when(mSessionDataHolder).getActiveHandlerClassInCurrentTask(any(), any());
        doReturn(mSessionHandler).when(mSessionDataHolder).getHandlerForIntent(any());
        doReturn(true).when(mSessionHandler).handleIntent(any());
        int taskId = 456;
        doReturn(taskId).when(mSessionHandler).getTaskId();

        useMockActivityManager();
        Uri referrer = Uri.parse("android-app://com.example.referrer");
        mActivity.setIntent(new Intent().putExtra(Intent.EXTRA_REFERRER, referrer));
        shadowOf(mActivity).setCallingPackage("com.example.caller");

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        verify(mActivityManager).moveTaskToFront(eq(taskId), anyInt());
        assertNull(shadowOf(mActivity).getNextStartedActivity());

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mSessionHandler).handleIntent(intentCaptor.capture());
        Intent forwardedIntent = intentCaptor.getValue();
        assertFalse(forwardedIntent.hasExtra(IntentHandler.EXTRA_CCT_EARLY_NAV));
        assertEquals(
                referrer.toString(),
                forwardedIntent.getStringExtra(IntentHandler.EXTRA_ACTIVITY_REFERRER));
        assertEquals(
                "com.example.caller",
                forwardedIntent.getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
        assertTrue(
                forwardedIntent.getBooleanExtra(
                        TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, false));
    }

    @Test
    public void testDispatchToCustomTabActivity_CrossTaskTwaRouting_StartsNewActivityIfNoHandler() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerClassInCurrentTask(any(), any());
        doReturn(null).when(mSessionDataHolder).getHandlerForIntent(any());

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
        verifyNoInteractions(mSessionHandler);
    }

    @Test
    public void
            testDispatchToCustomTabActivity_CrossTaskTwaRouting_StartsNewActivityIfHandlerReturnsFalse() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerClassInCurrentTask(any(), any());
        doReturn(mSessionHandler).when(mSessionDataHolder).getHandlerForIntent(any());
        doReturn(false).when(mSessionHandler).handleIntent(any());

        useMockActivityManager();

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        verify(mSessionHandler).handleIntent(any());
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testDispatchToCustomTabActivity_NonTwa_BypassesCrossTaskRouting() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        verify(mSessionDataHolder, never()).getActiveHandlerClassInCurrentTask(any(), any());
        verify(mSessionDataHolder, never()).getHandlerForIntent(any());
        assertNotNull(shadowOf(mActivity).getNextStartedActivity());
        verifyNoInteractions(mSessionHandler);
    }

    @Test
    public void testDispatchToCustomTabActivity_TwaHandlerInCurrentTask_UsesClearTopLaunch() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);

        doReturn(CustomTabActivity.class)
                .when(mSessionDataHolder)
                .getActiveHandlerClassInCurrentTask(any(), any());

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        verify(mSessionDataHolder, never()).getHandlerForIntent(any());
        verifyNoInteractions(mSessionHandler);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
        assertTrue((launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TOP) != 0);
        assertTrue((launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_SINGLE_TOP) != 0);
    }

    private static final int TEST_UID = 12345;
    private static final int TEST_PID = 6789;

    private void mockSessionUid() {
        doReturn(TEST_UID).when(mCustomTabsConnection).getClientUidForSession(any());
        doReturn(TEST_PID).when(mCustomTabsConnection).getClientPidForSession(any());
    }

    @Test
    public void testFileHandling_StashesDataIfPermissionGranted() {
        Uri fileUri = Uri.parse("content://com.example/file.txt");
        FileHandlingData fileHandlingData = new FileHandlingData(Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                fileHandlingData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            // Grant read and write permissions
            mActivity.mClientUriPermissions.put(
                    fileUri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        }

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        // Verify stashed data
        FileHandlingData stashedData =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals(1, stashedData.uris.size());
        assertEquals(fileUri, stashedData.uris.get(0));

        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent);
        assertNotNull(canWrite);
        assertEquals(1, canWrite.length);
        assertEquals(true, canWrite[0]);
    }

    @Test
    public void testFileHandling_StashesReadOnlyIfWriteDenied() {
        Uri fileUri = Uri.parse("content://com.example/file.txt");
        FileHandlingData fileHandlingData = new FileHandlingData(Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                fileHandlingData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            doReturn(PackageManager.PERMISSION_DENIED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            // Grant read but deny write
            mActivity.mClientUriPermissions.put(fileUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        FileHandlingData stashedData =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals(1, stashedData.uris.size());
        assertEquals(fileUri, stashedData.uris.get(0));

        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent);
        assertNotNull(canWrite);
        assertEquals(1, canWrite.length);
        assertEquals(false, canWrite[0]);
    }

    @Test
    public void testFileHandling_StashesEmptyIfReadDenied() {
        Uri fileUri = Uri.parse("content://com.example/file.txt");
        FileHandlingData fileHandlingData = new FileHandlingData(Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                fileHandlingData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_DENIED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            // Deny read, by not granting anything.
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        FileHandlingData stashedData =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals(0, stashedData.uris.size());

        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent);
        assertNull(canWrite);
    }

    @Test
    public void testFileHandling_WorldReadableProviderWithoutGrantRecord_StashesData() {
        Uri fileUri = Uri.parse("content://com.google.android.apps.docs.storage.legacy/doc.txt");
        FileHandlingData fileHandlingData = new FileHandlingData(Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                fileHandlingData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());
        mockSessionUid();

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(TEST_UID).when(mockCaller).getUid();
            // ComponentCaller#checkContentUriPermission throws IllegalArgumentException for URIs
            // passed inside EXTRA_FILE_HANDLING_DATA rather than getData/EXTRA_STREAM/ClipData.
            when(mockCaller.checkContentUriPermission(eq(fileUri), anyInt()))
                    .thenThrow(new IllegalArgumentException("URI not in getData/ClipData"));
            mActivity.mMockInitialCaller = mockCaller;
            mActivity.mClientFullUriPermissions.put(fileUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } else {
            PackageManager pm = mActivity.getPackageManager();
            PackageInfo packageInfo = new PackageInfo();
            packageInfo.packageName = "com.google.android.apps.docs";
            ApplicationInfo appInfo = new ApplicationInfo();
            appInfo.packageName = packageInfo.packageName;
            appInfo.uid = TEST_UID + 100;
            packageInfo.applicationInfo = appInfo;

            ProviderInfo providerInfo = new ProviderInfo();
            providerInfo.packageName = packageInfo.packageName;
            providerInfo.authority = "com.google.android.apps.docs.storage.legacy";
            providerInfo.applicationInfo = appInfo;
            providerInfo.exported = true;
            providerInfo.writePermission = "com.google.android.apps.docs.WRITE";

            packageInfo.providers = new ProviderInfo[] {providerInfo};
            shadowOf(pm).installPackage(packageInfo);
        }

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);
        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        FileHandlingData stashedData =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals(1, stashedData.uris.size());
        assertEquals(fileUri, stashedData.uris.get(0));

        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent);
        assertNotNull(canWrite);
        assertEquals(1, canWrite.length);
        assertEquals(false, canWrite[0]);
    }

    @Test
    public void testFileHandling_NoExtrasIfNoData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        assertFalse(
                launchedIntent.hasExtra(
                        WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent));
        assertNull(WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent));
    }

    @Test
    public void testFileHandling_StripsSpoofedVerifiedData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                intent, Arrays.asList(Uri.parse("content://spoofed/data")), new boolean[] {true});

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        assertFalse(
                launchedIntent.hasExtra(
                        WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(launchedIntent));
        assertNull(WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(launchedIntent));
    }

    @Test
    public void testFileHandling_DelegatedToExistingHandler_StripsSpoofedVerifiedData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        FileHandlingData clientData =
                new FileHandlingData(Arrays.asList(Uri.parse("content://client/data")));
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA, clientData.toBundle());
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                intent, Arrays.asList(Uri.parse("content://spoofed/data")), new boolean[] {true});

        doReturn(mSessionHandler).when(mSessionDataHolder).getActiveHandlerForIntent(any());
        doReturn(true).when(mSessionHandler).handleIntent(any());
        doReturn(123).when(mSessionHandler).getTaskId();

        useMockActivityManager();

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mSessionHandler).handleIntent(intentCaptor.capture());
        Intent deliveredIntent = intentCaptor.getValue();

        assertFalse(
                deliveredIntent.hasExtra(
                        WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(deliveredIntent));
        assertNull(WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(deliveredIntent));
        assertTrue(
                deliveredIntent.hasExtra(TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA));
    }

    @Test
    public void testShareTarget_CallerHasReadPermission_StashesVerifiedShareData() {
        Uri fileUri = Uri.parse("content://com.example/shared_file.jpg");
        ShareData shareData = new ShareData("share_title", "share_text", Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, shareData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            mActivity.mClientUriPermissions.put(fileUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        ShareData stashedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals("share_title", stashedData.title);
        assertEquals("share_text", stashedData.text);
        assertEquals(1, stashedData.uris.size());
        assertEquals(fileUri, stashedData.uris.get(0));
    }

    @Test
    public void testShareTarget_CallerDeniedReadPermission_StashesEmptyUris() {
        Uri fileUri = Uri.parse("content://com.example/secret_file.pdf");
        ShareData shareData = new ShareData("share_title", "share_text", Arrays.asList(fileUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, shareData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_DENIED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(fileUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            // Deny read, by not granting anything.
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        ShareData stashedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals("share_title", stashedData.title);
        assertEquals("share_text", stashedData.text);
        assertEquals(0, stashedData.uris.size());
    }

    @Test
    public void testShareTarget_NoExtrasIfNoShareData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        assertFalse(launchedIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent));
    }

    @Test
    public void testShareTarget_StripsSpoofedVerifiedData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        ShareData spoofedData =
                new ShareData("title", "text", Arrays.asList(Uri.parse("content://spoofed/data")));
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(intent, spoofedData);

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        assertFalse(launchedIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent));
    }

    @Test
    public void testShareTarget_DelegatedToExistingHandler_StripsSpoofedVerifiedData() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        ShareData clientData =
                new ShareData("title", "text", Arrays.asList(Uri.parse("content://client/data")));
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, clientData.toBundle());
        ShareData spoofedData =
                new ShareData("title", "text", Arrays.asList(Uri.parse("content://spoofed/data")));
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(intent, spoofedData);

        doReturn(mSessionHandler).when(mSessionDataHolder).getActiveHandlerForIntent(any());
        doReturn(true).when(mSessionHandler).handleIntent(any());
        doReturn(123).when(mSessionHandler).getTaskId();

        useMockActivityManager();

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mSessionHandler).handleIntent(intentCaptor.capture());
        Intent deliveredIntent = intentCaptor.getValue();

        assertFalse(deliveredIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(deliveredIntent));
        assertTrue(deliveredIntent.hasExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA));
    }

    @Test
    public void testShareTarget_MixedPermissions_StashesOnlyGranted() {
        Uri grantedUri = Uri.parse("content://com.example/granted.jpg");
        Uri deniedUri = Uri.parse("content://com.example/denied.jpg");
        ShareData shareData =
                new ShareData("share_title", "share_text", Arrays.asList(grantedUri, deniedUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, shareData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(grantedUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            doReturn(PackageManager.PERMISSION_DENIED)
                    .when(mockCaller)
                    .checkContentUriPermission(
                            eq(deniedUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            // Grant read for only one of the URIs.
            mActivity.mClientUriPermissions.put(grantedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        ShareData stashedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals("share_title", stashedData.title);
        assertEquals("share_text", stashedData.text);
        assertEquals(1, stashedData.uris.size());
        assertEquals(grantedUri, stashedData.uris.get(0));
    }

    @Test
    public void testShareTarget_InvalidUris_StashesEmptyUris() {
        Uri fileUri = Uri.parse("file:///sdcard/file.jpg");
        String authority = "org.chromium.chrome.testprovider";
        Uri internalUri = Uri.parse("content://" + authority + "/file.txt");

        PackageManager pm = mActivity.getPackageManager();
        android.content.pm.PackageInfo packageInfo = new android.content.pm.PackageInfo();
        packageInfo.packageName = mActivity.getPackageName();
        packageInfo.applicationInfo = new ApplicationInfo(mActivity.getApplicationInfo());

        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.packageName = mActivity.getPackageName();
        providerInfo.authority = authority;

        packageInfo.providers = new ProviderInfo[] {providerInfo};
        shadowOf(pm).installPackage(packageInfo);

        ShareData shareData =
                new ShareData("share_title", "share_text", Arrays.asList(fileUri, internalUri));
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        IBinder sessionBinder = mock(IBinder.class);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, shareData.toBundle());

        doReturn(null).when(mSessionDataHolder).getActiveHandlerForIntent(any());

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            ComponentCaller mockCaller = mock(ComponentCaller.class);
            doReturn(Process.myUid() + 1).when(mockCaller).getUid();
            doReturn(PackageManager.PERMISSION_GRANTED)
                    .when(mockCaller)
                    .checkContentUriPermission(any(), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            mActivity.mMockInitialCaller = mockCaller;
        } else {
            mockSessionUid();
            mActivity.mClientUriPermissions.put(fileUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            mActivity.mClientUriPermissions.put(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();

        ShareData stashedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchedIntent);
        assertNotNull(stashedData);
        assertEquals("share_title", stashedData.title);
        assertEquals("share_text", stashedData.text);
        assertEquals(0, stashedData.uris.size());
    }

    private static final String GLIC_EXTERNAL_TRIGGERING_ACTION =
            GlicIntentConstants.ACTION_EXTERNAL_TRIGGERING;

    @Test
    public void testDispatchGlicExternalTrigger_WrongAction() {
        Intent intent = new Intent(Intent.ACTION_VIEW);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.CONTINUE, result);
        verifyNoInteractions(mExternalAuthUtils);
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();
    }

    @Test
    public void testDispatchGlicExternalTrigger_NotGoogleSigned() {
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.untrusted.app");
        doReturn(false).when(mExternalAuthUtils).isGoogleSigned("com.untrusted.app");

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_CANCELED, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();
    }

    @Test
    public void testDispatchGlicExternalTrigger_GlicDisabledForProfile() {
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(false).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_CANCELED, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();
    }

    @Test
    public void testDispatchGlicExternalTrigger_ConsentRequired() {
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
        doReturn(true).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertEquals(Intent.ACTION_VIEW, launchedIntent.getAction());
        assertEquals(UrlConstants.NTP_URL, launchedIntent.getDataString());
        assertTrue(launchedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, false));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(launchedIntent));
    }

    @Test
    public void
            testDispatchGlicExternalTrigger_ConsentNotRequired_AddsExternalTriggerPendingTask() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
        doReturn(false).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService).addExternalTriggerPendingTask();
    }

    @Test
    public void testDispatchGlicExternalTrigger_NotificationsDisabled_OpensNewTab() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
        doReturn(false).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertEquals(Intent.ACTION_VIEW, launchedIntent.getAction());
        assertEquals(UrlConstants.NTP_URL, launchedIntent.getDataString());
        assertTrue(launchedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, false));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(launchedIntent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_TRIGGERING)
    public void testDispatchGlicExternalTrigger_FeatureDisabled() {
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
        doReturn(false).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.CONTINUE, result);
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();
    }

    private static Intent createGlicInterruptIntent(String conversationId) {
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        intent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, conversationId);
        return intent;
    }

    private void setUpTrustedGlicCaller() {
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
    }

    private ActorTask setUpGlicInterrupt(
            String conversationId, int taskId, @TabId int targetTabId) {
        setUpTrustedGlicCaller();

        ActorKeyedService actorKeyedService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(actorKeyedService);

        ActorTask task = mock(ActorTask.class);
        when(task.getId()).thenReturn(taskId);
        when(task.getTargetTabId()).thenReturn(targetTabId);
        when(task.getGlicConversationId()).thenReturn(conversationId);
        when(actorKeyedService.getTaskByConversationId(conversationId)).thenReturn(task);
        return task;
    }

    private ActorForegroundServiceController setUpInterruptController(ActorTask task) {
        ActorForegroundServiceController controller = mock(ActorForegroundServiceController.class);
        ActorForegroundServiceController.setInstanceForTesting(controller);
        Intent bringToFront =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        task.getTargetTabId(), IntentHandler.BringToFrontSource.NOTIFICATION);
        bringToFront.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        bringToFront.putExtra(
                GlicIntentConstants.EXTRA_CONVERSATION_ID, task.getGlicConversationId());
        bringToFront.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, task.getId());
        bringToFront.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_STATE, task.getState());
        when(controller.createTrustedBringTabToFrontIntent(
                        task.getId(),
                        task.getTargetTabId(),
                        task.getGlicConversationId(),
                        task.getState(),
                        ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER))
                .thenReturn(bringToFront);
        return controller;
    }

    @Test
    public void testDispatchGlicExternalTrigger_WithConversationId_RoutesToTabbedActivity() {
        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, 789);
        ActorForegroundServiceController controller = setUpInterruptController(task);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(controller)
                .createTrustedBringTabToFrontIntent(
                        task.getId(),
                        task.getTargetTabId(),
                        task.getGlicConversationId(),
                        task.getState(),
                        ActorForegroundServiceController.ActorRoutingSource.EXTERNAL_TRIGGER);
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertTrue(IntentHandler.wasIntentSenderChrome(launchedIntent));
        assertEquals("conv_123", IntentHandler.getGlicConversationId(launchedIntent));
        assertEquals(789, IntentHandler.getBringTabToFrontId(launchedIntent));
        assertEquals(
                456,
                IntentUtils.safeGetIntExtra(
                        launchedIntent, NotificationConstants.EXTRA_ACTOR_TASK_ID, -1));
        assertTrue(
                IntentUtils.safeGetBooleanExtra(
                        launchedIntent, ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, false));
        assertFalse(
                "No window could be resolved, so none should be stamped.",
                launchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
    }

    @Test
    public void
            testDispatchGlicExternalTrigger_WithConversationId_TaskNotFound_FallsBackGracefully() {
        Intent intent = createGlicInterruptIntent("conv_123");
        setUpTrustedGlicCaller();

        ActorKeyedService actorKeyedService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(actorKeyedService);
        when(actorKeyedService.getTaskByConversationId("conv_123")).thenReturn(null);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_CANCELED, shadowOf(mActivity).getResultCode());
        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(actorKeyedService, never()).addExternalTriggerPendingTask();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_INTENT_ROUTING)
    public void testDispatchGlicExternalTrigger_RoutingDisabled_AddsExternalTriggerPendingTask() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        Intent intent = createGlicInterruptIntent("conv_123");
        setUpTrustedGlicCaller();
        doReturn(false).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(mActorKeyedService).addExternalTriggerPendingTask();
    }

    @Test
    public void testDispatchGlicExternalTrigger_WithConversationId_ConsentRequired_OpensNewTab() {
        Intent intent = createGlicInterruptIntent("conv_123");
        setUpTrustedGlicCaller();
        doReturn(true).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertEquals(Intent.ACTION_VIEW, launchedIntent.getAction());
        assertEquals(UrlConstants.NTP_URL, launchedIntent.getDataString());
        assertTrue(launchedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, false));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(launchedIntent));
    }

    @Test
    public void testDispatchGlicExternalTrigger_TabInOtherWindow_RoutesToThatWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 5,
                /* url= */ "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ 57);

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, 789);
        setUpInterruptController(task);

        TabModel tabModel = mock(TabModel.class);
        when(tabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(
                        /* windowId= */ 5, mock(TabModelSelector.class), tabModel, mock(Tab.class));
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        when(tabWindowManager.getTabWindowInfoById(789)).thenReturn(tabWindowInfo);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                "The window hosting the tab should be reused.",
                5,
                IntentUtils.safeGetIntExtra(
                        launchedIntent,
                        BrowserIntentUtils.EXTRA_WINDOW_ID,
                        TabWindowManager.INVALID_WINDOW_ID));
    }

    @Test
    public void testDispatchGlicExternalTrigger_TabInInactiveWindow_StampsNoWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        // The instance is still persisted, but its task is gone from Android Recents.
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 5,
                /* url= */ "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ -1);

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, 789);
        setUpInterruptController(task);

        TabModel tabModel = mock(TabModel.class);
        when(tabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        TabWindowInfo tabWindowInfo =
                new TabWindowInfo(
                        /* windowId= */ 5, mock(TabModelSelector.class), tabModel, mock(Tab.class));
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        when(tabWindowManager.getTabWindowInfoById(789)).thenReturn(tabWindowInfo);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertFalse(
                "A window with no live task should not be resurrected.",
                launchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
    }

    @Test
    public void testDispatchGlicExternalTrigger_BackgroundTask_RoutesToRecordedWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 3,
                /* url= */ "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ 57);
        AppTask persistedAppTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(persistedAppTask);

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, Tab.INVALID_TAB_ID);
        ActorForegroundServiceController controller = setUpInterruptController(task);
        when(controller.getWindowIdForTask(456)).thenReturn(3);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(persistedAppTask).finishAndRemoveTask();
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                "The window recorded for the background task should be reused.",
                3,
                IntentUtils.safeGetIntExtra(
                        launchedIntent,
                        BrowserIntentUtils.EXTRA_WINDOW_ID,
                        TabWindowManager.INVALID_WINDOW_ID));
        assertTrue((launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0);
    }

    @Test
    public void testDispatchGlicExternalTrigger_BackgroundTask_ClosedWindow_StampsNoWindow() {
        MultiWindowTestUtils.enableMultiInstance();

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, Tab.INVALID_TAB_ID);
        ActorForegroundServiceController controller = setUpInterruptController(task);
        // The window was closed after the task was handed off to background actuation.
        when(controller.getWindowIdForTask(456)).thenReturn(3);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertFalse(
                "A closed window should not be resurrected.",
                launchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
    }

    @Test
    public void testDispatchGlicExternalTrigger_BackgroundTask_InactiveWindow_StampsNoWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        // The instance is still persisted, but its task is gone from Android Recents.
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 3,
                /* url= */ "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ -1);

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, Tab.INVALID_TAB_ID);
        ActorForegroundServiceController controller = setUpInterruptController(task);
        when(controller.getWindowIdForTask(456)).thenReturn(3);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertFalse(
                "A window with no live task should not be resurrected.",
                launchedIntent.hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
    }

    @Test
    public void testDispatchGlicExternalTrigger_LaunchedInExistingInstance_SkipsNewLaunch() {
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 3,
                /* url= */ "https://www.example.com",
                /* tabCount= */ 1,
                /* taskId= */ 57);
        MultiWindowUtils.setActivityByWindowIdForTesting(
                3, Robolectric.buildActivity(ChromeTabbedActivity.class).get());
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        Intent intent = createGlicInterruptIntent("conv_123");
        ActorTask task = setUpGlicInterrupt("conv_123", /* taskId= */ 456, Tab.INVALID_TAB_ID);
        ActorForegroundServiceController controller = setUpInterruptController(task);
        when(controller.getWindowIdForTask(456)).thenReturn(3);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        assertNull(shadowOf(mActivity).getNextStartedActivity());
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(appTask).startActivity(any(), intentCaptor.capture(), any());
        assertFalse(intentCaptor.getValue().hasExtra(BrowserIntentUtils.EXTRA_WINDOW_ID));
        verify(appTask, never()).finishAndRemoveTask();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_OverridesToTabbedActivity() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        UserActionTester userActionTester = new UserActionTester();
        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                ChromeTabbedActivity.class.getName(), launchedIntent.getComponent().getClassName());
        assertEquals(1, userActionTester.getActionCount("CustomTabs.AlwaysOpenInBrowserOverride"));
        userActionTester.tearDown();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_FeatureDisabled() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_PrefDisabled() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, false);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_FromChrome() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.setPackage(mActivity.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_AuthTab() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(AuthTabIntent.EXTRA_LAUNCH_AUTH_TAB, true);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_Twa() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER,
        ChromeFeatureList.CCT_INCOGNITO_AVAILABLE_TO_THIRD_PARTY
    })
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_Incognito() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.example");

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_NonDefaultUiType() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.MEDIA_VIEWER);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_ALWAYS_OPEN_IN_BROWSER)
    public void testDispatchToCustomTabActivity_AlwaysOpenInBrowser_NetworkBound() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.CUSTOM_TABS_ALWAYS_OPEN_IN_BROWSER, true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        android.net.Network mockNetwork = mock(android.net.Network.class);
        doReturn(mockNetwork).when(mCustomTabsConnection).extractTargetNetwork(any(), any());

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                CustomTabActivity.class.getName(), launchedIntent.getComponent().getClassName());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testDispatchGlicExternalTrigger_BackgroundActuationDisabled_OpensNewTab() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        Intent intent = new Intent(GLIC_EXTERNAL_TRIGGERING_ACTION);
        shadowOf(mActivity).setCallingPackage("com.google.android.apps.googlequicksearchbox");
        doReturn(true)
                .when(mExternalAuthUtils)
                .isGoogleSigned("com.google.android.apps.googlequicksearchbox");
        doReturn(true).when(mGlicEnablingJniMock).isEnabledForProfile(mProfile);
        doReturn(false).when(mGlicEnablingJniMock).experimentalOptInIsNeeded(mProfile);

        int result = LaunchIntentDispatcher.dispatchGlicExternalTrigger(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
        assertEquals(Activity.RESULT_OK, shadowOf(mActivity).getResultCode());
        verify(mActorKeyedService, never()).addExternalTriggerPendingTask();

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertEquals(Intent.ACTION_VIEW, launchedIntent.getAction());
        assertEquals(UrlConstants.NTP_URL, launchedIntent.getDataString());
        assertTrue(launchedIntent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        GlicIntentConstants.EXTRA_GLIC_PENDING_ACTOR_TASK, false));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(launchedIntent));
    }

    @Test
    public void testDispatchToCustomTabActivity_DoesNotLaunchJavaScriptUrls() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("javascript: alert('Hello');"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);

        int result = LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        assertEquals(LaunchIntentDispatcher.Action.CONTINUE, result);
        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testDispatchToCustomTabActivity_CallingActivityExtra() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "spoofed");
        shadowOf(mActivity).setCallingPackage("com.foo.bar");

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(
                "com.foo.bar",
                launchedIntent.getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
    }

    @Test
    public void testDispatchToCustomTabActivity_CallingActivityExtra_NotSet() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "spoofed");
        assertNull(mActivity.getCallingPackage());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNull(launchedIntent.getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
    }

    @Test
    public void testDispatchToCustomTabActivity_FromNewIntent_DoesNotUseStaleCallingPackage() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "spoofed");
        intent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, "spoofed");
        shadowOf(mActivity).setCallingPackage("com.initial.caller");

        LaunchIntentDispatcher.dispatchToCustomTabActivity(
                mActivity, intent, /* fromNewIntent= */ true);

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNull(launchedIntent.getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
        assertNull(launchedIntent.getStringExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE));
    }

    private static class TestTabbedCustomTabActivity extends CustomTabActivity {
        private final int mTaskId;
        private boolean mOpenedTabSwitcherForEmbedder;
        private boolean mMoveTaskToBackOnCancel;

        TestTabbedCustomTabActivity(int taskId) {
            mTaskId = taskId;
        }

        @Override
        public int getTaskId() {
            return mTaskId;
        }

        @Override
        public void openTabSwitcherForEmbedder(boolean moveTaskToBackOnCancel) {
            mOpenedTabSwitcherForEmbedder = true;
            mMoveTaskToBackOnCancel = moveTaskToBackOnCancel;
        }
    }

    private static Intent createTabSwitcherLaunchIntent(String accountId) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:blank"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, accountId);
        return intent;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void testDispatchToCustomTabActivity_TabSwitcherLaunch_ReusesLiveCustomTab()
            throws Exception {
        TabStateDirectory.setBaseStateDirectoryForTests(mTempFolder.newFolder("tabs"));
        TestTabbedCustomTabActivity customTab =
                new TestTabbedCustomTabActivity(mActivity.getTaskId() + 1);
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        customTab, "com.foo.bar", "a@example.com");
        try {
            useMockActivityManager();
            shadowOf(mActivity).setCallingPackage("com.foo.bar");

            int result =
                    LaunchIntentDispatcher.dispatchToCustomTabActivity(
                            mActivity, createTabSwitcherLaunchIntent("a@example.com"));

            assertEquals(LaunchIntentDispatcher.Action.FINISH_ACTIVITY, result);
            assertNull(shadowOf(mActivity).getNextStartedActivity());
            verify(mActivityManager).moveTaskToFront(customTab.getTaskId(), 0);
            assertTrue(customTab.mOpenedTabSwitcherForEmbedder);
            assertTrue(customTab.mMoveTaskToBackOnCancel);
        } finally {
            orchestrator.destroy();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void testDispatchToCustomTabActivity_TabSwitcherLaunch_StripsSpoofedCallingPackage()
            throws Exception {
        TabStateDirectory.setBaseStateDirectoryForTests(mTempFolder.newFolder("tabs"));
        TestTabbedCustomTabActivity customTab =
                new TestTabbedCustomTabActivity(mActivity.getTaskId() + 1);
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        customTab, "com.victim.app", "a@example.com");
        try {
            useMockActivityManager();
            Intent intent = createTabSwitcherLaunchIntent("a@example.com");
            intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.victim.app");

            LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

            assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
            verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
            Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
            assertNotNull(launchedIntent);
            assertNull(launchedIntent.getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
        } finally {
            orchestrator.destroy();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void
            testDispatchToCustomTabActivity_TabSwitcherLaunchFromNewIntent_DoesNotMatchStaleCaller()
                    throws Exception {
        TabStateDirectory.setBaseStateDirectoryForTests(mTempFolder.newFolder("tabs"));
        TestTabbedCustomTabActivity customTab =
                new TestTabbedCustomTabActivity(mActivity.getTaskId() + 1);
        CustomTabAppTabModelOrchestrator orchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(
                        customTab, "com.initial.caller", "a@example.com");
        try {
            useMockActivityManager();
            shadowOf(mActivity).setCallingPackage("com.initial.caller");

            LaunchIntentDispatcher.dispatchToCustomTabActivity(
                    mActivity,
                    createTabSwitcherLaunchIntent("a@example.com"),
                    /* fromNewIntent= */ true);

            assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
            verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
            assertNotNull(shadowOf(mActivity).getNextStartedActivity());
        } finally {
            orchestrator.destroy();
        }
    }

    @Test
    public void testDispatchToCustomTabActivity_EarlyNavReceivesVerifiedCallingActivityExtra() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "spoofed");
        shadowOf(mActivity).setCallingPackage("com.foo.bar");

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        ArgumentCaptor<Intent> earlyNavIntentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mCustomTabsConnection)
                .startEarlyNavigationInHiddenTab(eq(mProfile), earlyNavIntentCaptor.capture());
        assertEquals(
                "com.foo.bar",
                earlyNavIntentCaptor
                        .getValue()
                        .getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
    }

    @Test
    public void testDispatchToCustomTabActivity_EarlyNavStripsSpoofedCallingActivityExtra() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, (IBinder) null);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "spoofed");
        assertNull(mActivity.getCallingPackage());

        LaunchIntentDispatcher.dispatchToCustomTabActivity(mActivity, intent);

        ArgumentCaptor<Intent> earlyNavIntentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mCustomTabsConnection)
                .startEarlyNavigationInHiddenTab(eq(mProfile), earlyNavIntentCaptor.capture());
        assertNull(
                earlyNavIntentCaptor
                        .getValue()
                        .getStringExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
    }

    @Test
    @Config(sdk = HandoffUtils.HANDOFF_SDK_VERSION)
    public void
            testDispatchToTabbedActivity_HandoffIntentDispatcher_AttachesTrustTokenAndKeepsOuterUntrusted() {
        Intent incomingIntent = createHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME);
        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(ChromeLauncherActivity.class, incomingIntent).get();
        LaunchIntentDispatcher.dispatchToTabbedActivity(launcherActivity, incomingIntent);

        Intent launchedIntent = shadowOf(launcherActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertEquals(
                "AQIDBA==",
                launchedIntent.getStringExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));
        Intent trustToken =
                IntentUtils.safeGetParcelableExtra(
                        launchedIntent, IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN);
        assertTrue(IntentUtils.isTrustedIntentFromSelf(trustToken));
        assertFalse(IntentUtils.isTrustedIntentFromSelf(launchedIntent));
    }

    private static Intent dispatchIncognitoRedirect(Intent sourceIntent) {
        ChromeLauncherActivity launcherActivity =
                Robolectric.buildActivity(ChromeLauncherActivity.class, sourceIntent).get();
        shadowOf((PowerManager) launcherActivity.getSystemService(Context.POWER_SERVICE))
                .turnScreenOn(true);
        Intent redirectIntent =
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                        launcherActivity, sourceIntent);
        assertNotNull(redirectIntent);
        LaunchIntentDispatcher.dispatchToTabbedActivity(launcherActivity, redirectIntent);
        Intent launchedIntent = shadowOf(launcherActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        return launchedIntent;
    }

    @Test
    public void testDispatchToTabbedActivity_RedirectToIncognitoWindow_PreservesRoutingAndOrigin() {
        Intent untrustedViewIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"))
                        .putExtra("org.example.UNTRUSTED_EXTRA", "value")
                        .addFlags(Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);
        Intent launchedIntent = dispatchIncognitoRedirect(untrustedViewIntent);
        assertTrue((launchedIntent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0);
        assertTrue(launchedIntent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertEquals(
                mActivity.getPackageName(),
                launchedIntent.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertTrue(
                launchedIntent.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));
        assertEquals(
                Integer.valueOf(TabLaunchType.FROM_EXTERNAL_APP),
                IntentHandler.getTabLaunchType(launchedIntent));
        assertEquals(
                BrowserIntentUtils.TabOpenType.OPEN_NEW_INCOGNITO_TAB,
                IntentHandler.getTabOpenType(launchedIntent));
        assertFalse(launchedIntent.hasExtra("org.example.UNTRUSTED_EXTRA"));
        assertTrue(
                IntentHandler.createLoadUrlParamsForIntent("https://example.com", launchedIntent, 0)
                        .getInitiatorOrigin()
                        .isOpaque());
    }

    @Test
    @Config(sdk = HandoffUtils.HANDOFF_SDK_VERSION)
    public void testDispatchToTabbedActivity_UntrustedHandoffPaths_StripTrustTokenAndPageContext() {
        // 1. Exported IntentDispatcher alias.
        assertLauncherStripsHandoffExtras(
                createForgedHandoffLaunchIntent(
                        BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME));

        // 2. HandoffIntentDispatcher without EXTRA_INVOKED_FROM_HANDOFF.
        Intent nonHandoffIntent =
                createForgedHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME);
        nonHandoffIntent.removeExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF);
        assertLauncherStripsHandoffExtras(nonHandoffIntent);

        // 3. Self-trusted Chrome intent cloning external extras onto HandoffIntentDispatcher
        // (e.g. createBaseTrustedNewWindowIntent) does not mint a Handoff token.
        Intent selfClonedIntent =
                createForgedHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME);
        IntentUtils.addTrustedIntentExtras(selfClonedIntent);
        assertLauncherStripsHandoffExtras(selfClonedIntent);

        // 4. Direct ChromeLauncherActivity component (not HandoffIntentDispatcher).
        assertLauncherStripsHandoffExtras(
                createForgedHandoffLaunchIntent(ChromeLauncherActivity.class.getName()));

        // 5. Non-ChromeLauncherActivity hosting the HandoffIntentDispatcher component.
        Intent nonLauncherIntent =
                createForgedHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME);
        assertDispatchStripsHandoffExtras(
                Robolectric.buildActivity(TestActivity.class, nonLauncherIntent).get(),
                nonLauncherIntent);
    }

    @Test
    @Config(sdk = HandoffUtils.HANDOFF_SDK_VERSION)
    public void
            testDispatchToTabbedActivity_HandoffIntentDispatcherWithoutPageContext_DoesNotAttachTrustToken() {
        Intent noPageContextIntent =
                createForgedHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME);
        noPageContextIntent.removeExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);
        assertLauncherStripsHandoffExtras(noPageContextIntent);
    }

    @Test
    @Config(sdk = HandoffUtils.HANDOFF_SDK_VERSION - 1)
    public void testDispatchToTabbedActivity_PreHandoffSdk_StripsTrustTokenAndPageContext() {
        assertLauncherStripsHandoffExtras(
                createForgedHandoffLaunchIntent(HANDOFF_INTENT_DISPATCHER_CLASS_NAME));
    }

    private static Intent createHandoffLaunchIntent(String className) {
        return new Intent()
                .setComponent(
                        new ComponentName(
                                ContextUtils.getApplicationContext().getPackageName(), className))
                .putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true)
                .putExtra(Browser.EXTRA_CREATE_NEW_TAB, true)
                .putExtra(IntentHandler.EXTRA_HANDOFF_URL, "https://example.com/form")
                .putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, "AQIDBA==");
    }

    private static Intent createForgedHandoffLaunchIntent(String className) {
        Intent forgedToken =
                new Intent().setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(forgedToken);
        return createHandoffLaunchIntent(className)
                .putExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN, forgedToken);
    }

    private static void assertLauncherStripsHandoffExtras(Intent intent) {
        assertDispatchStripsHandoffExtras(
                Robolectric.buildActivity(ChromeLauncherActivity.class, intent).get(), intent);
    }

    private static void assertDispatchStripsHandoffExtras(Activity activity, Intent intent) {
        LaunchIntentDispatcher.dispatchToTabbedActivity(activity, intent);
        Intent launchedIntent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertFalse(launchedIntent.hasExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN));
        assertFalse(launchedIntent.hasExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));
    }

    private void useMockActivityManager() {
        ShadowContextImpl shadowContext = Shadow.extract(mActivity.getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
    }
}
