// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static android.os.Looper.getMainLooper;

import static androidx.browser.customtabs.CustomTabsCallback.ACTIVITY_LAYOUT_STATE_BOTTOM_SHEET;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.refEq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierUnitTestSupport.addVerification;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_BOTTOM_EXTRA;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_CALLBACK;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_LEFT_EXTRA;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_RIGHT_EXTRA;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_STATE_EXTRA;
import static org.chromium.chrome.browser.customtabs.CustomTabsConnection.ON_ACTIVITY_LAYOUT_TOP_EXTRA;

import android.app.PendingIntent;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.net.Network;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.support.customtabs.IAuthTabCallback;
import android.support.customtabs.ICustomTabsCallback;
import android.support.customtabs.ICustomTabsService;

import androidx.browser.auth.AuthTabIntent;
import androidx.browser.auth.AuthTabSessionToken;
import androidx.browser.customtabs.CustomTabsCallback;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.EngagementSignalsCallback;
import androidx.browser.customtabs.PostMessageServiceConnection;
import androidx.browser.customtabs.PrefetchOptions;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBinder;
import org.robolectric.shadows.ShadowProcess;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.TriState;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.browserservices.PostMessageHandler;
import org.chromium.chrome.browser.browserservices.SessionDataHolder;
import org.chromium.chrome.browser.browserservices.SessionHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.ui.splashscreen.trustedwebactivity.SplashImageHolder;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierFactory;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierJni;
import org.chromium.chrome.browser.customtabs.apptabs.TabbedCctServiceApi;
import org.chromium.chrome.browser.customtabs.content.EngagementSignalsHandler;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.metrics.UmaSessionStats;
import org.chromium.chrome.browser.metrics.UmaSessionStatsJni;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.content_relationship_verification.OriginVerifier;
import org.chromium.components.content_relationship_verification.OriginVerifierJni;
import org.chromium.components.content_relationship_verification.OriginVerifierUnitTestSupport;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.content.browser.BrowserStartupControllerImpl;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.List;

/** Tests for some parts of {@link CustomTabsConnection}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabsConnectionUnitTest {
    // getIntentDataProvider() is otherwise only populated during native initialization.
    private static class TestCustomTabActivity extends CustomTabActivity {
        private BrowserServicesIntentDataProvider mIntentDataProvider;
        private int mFinishAndRemoveTaskCount;

        @Override
        public BrowserServicesIntentDataProvider getIntentDataProvider() {
            return mIntentDataProvider;
        }

        @Override
        public void finishAndRemoveTask() {
            mFinishAndRemoveTaskCount++;
            super.finishAndRemoveTask();
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public final TemporaryFolder mTemporaryFolder = new TemporaryFolder();
    @Mock private SessionHandler mSessionHandler;

    @Mock private CustomTabsCallback mCallback;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManager;
    @Mock private EngagementSignalsCallback mEngagementSignalsCallback;
    @Mock private Tab mTab;

    private CustomTabsConnection mConnection;
    private SessionHolder mSessionHolder;
    private CustomTabsSessionToken mSession;
    private PostMessageServiceConnection mPostMessageServiceConnection;
    private PostMessageHandler mPostMessageHandler;

    @Before
    public void setup() {
        CustomTabsConnection.setInstanceForTesting(null);
        mConnection = CustomTabsConnection.getInstance();
        mSession = spy(CustomTabsSessionToken.createMockSessionTokenForTesting());
        mSessionHolder = SessionHolder.of(mSession);
        when(mSession.getCallback()).thenReturn(mCallback);
        doReturn(mSessionHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManager);
        mPostMessageServiceConnection = new PostMessageServiceConnection(mSession) {};
        mPostMessageHandler = new PostMessageHandler(mPostMessageServiceConnection);
    }

    @After
    public void tearDown() {
        CustomTabsConnection.sSkipTabPrewarmingForTesting = false;
        ChromeOriginVerifier.clearCachedVerificationsForTesting();
        RequestThrottler.purgeAllEntriesForTesting();
        ShadowBinder.reset();
        SessionDataHolder.getInstance().removeActiveHandler(mSessionHandler);
    }

    @Test
    public void updateVisuals_BottomBarSwipeUpGesture() {
        var bundle = new Bundle();
        var pendingIntent = mock(PendingIntent.class);
        bundle.putParcelable(
                CustomTabIntentDataProvider.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION, pendingIntent);
        mConnection.updateVisuals(mSession, bundle);
        verify(mSessionHandler).updateSecondaryToolbarSwipeUpPendingIntent(eq(pendingIntent));
    }

    @Test
    public void onActivityLayout_CallbackIsCalledForNamedMethod() {
        int left = 0;
        int top = 0;
        int right = 100;
        int bottom = 200;

        Bundle bundle = new Bundle();
        bundle.putInt(ON_ACTIVITY_LAYOUT_LEFT_EXTRA, left);
        bundle.putInt(ON_ACTIVITY_LAYOUT_TOP_EXTRA, top);
        bundle.putInt(ON_ACTIVITY_LAYOUT_RIGHT_EXTRA, right);
        bundle.putInt(ON_ACTIVITY_LAYOUT_BOTTOM_EXTRA, bottom);
        bundle.putInt(ON_ACTIVITY_LAYOUT_STATE_EXTRA, ACTIVITY_LAYOUT_STATE_BOTTOM_SHEET);

        initSession();
        mConnection.onActivityLayout(
                mSessionHolder, left, top, right, bottom, ACTIVITY_LAYOUT_STATE_BOTTOM_SHEET);

        verify(mCallback).extraCallback(eq(ON_ACTIVITY_LAYOUT_CALLBACK), refEq(bundle));
    }

    @Test
    public void isEngagementSignalsApiAvailable_SupplierSet() {
        initSession();
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(true);
        // Test the supplier takes precedence.
        mConnection.setEngagementSignalsAvailableSupplier(mSession, SupplierUtils.alwaysTrue());
        assertTrue(mConnection.isEngagementSignalsApiAvailable(mSession, Bundle.EMPTY));
        mConnection.setEngagementSignalsAvailableSupplier(mSession, SupplierUtils.alwaysFalse());
        assertFalse(mConnection.isEngagementSignalsApiAvailable(mSession, Bundle.EMPTY));
    }

    @Test
    public void isEngagementSignalsApiAvailable_Fallback() {
        initSession();
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(true);
        assertTrue(mConnection.isEngagementSignalsApiAvailable(mSession, Bundle.EMPTY));
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(false);
        assertFalse(mConnection.isEngagementSignalsApiAvailable(mSession, Bundle.EMPTY));
    }

    @Test
    public void setEngagementSignalsCallback_Available() {
        initSession();
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(true);
        assertTrue(
                mConnection.setEngagementSignalsCallback(
                        mSession, mEngagementSignalsCallback, Bundle.EMPTY));
        assertEquals(
                mEngagementSignalsCallback,
                mConnection.mClientManager.getEngagementSignalsCallbackForSession(mSessionHolder));
    }

    @Test
    public void setEngagementSignalsCallback_NotAvailable() {
        initSession();
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(false);
        assertFalse(
                mConnection.setEngagementSignalsCallback(
                        mSession, mEngagementSignalsCallback, Bundle.EMPTY));
        assertNull(
                mConnection.mClientManager.getEngagementSignalsCallbackForSession(mSessionHolder));
    }

    @Test
    public void testOnMinimized() {
        initSession();
        mConnection.onMinimized(mSessionHolder);
        verify(mCallback).onMinimized(any(Bundle.class));
    }

    @Test
    public void testOnUnminimized() {
        initSession();
        mConnection.onUnminimized(mSessionHolder);
        verify(mCallback).onUnminimized(any(Bundle.class));
    }

    private void initSession() {
        int uid = 111;
        ShadowProcess.setUid(uid);
        shadowOf(RuntimeEnvironment.getApplication().getApplicationContext().getPackageManager())
                .setPackagesForUid(uid, "test.package.name");
        var handler = new EngagementSignalsHandler(mSession);
        mConnection.mClientManager.newSession(
                mSessionHolder,
                uid,
                Process.myPid(),
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                handler);
    }

    @Test
    public void notifyOpenInBrowser() {
        initSession();

        mConnection.notifyOpenInBrowser(mSessionHolder, mTab);

        verify(mCallback)
                .extraCallback(
                        eq(CustomTabsConnection.OPEN_IN_BROWSER_CALLBACK), any(Bundle.class));
    }

    @Test
    public void extractTargetNetwork_hasPermission() {
        initSession();
        Network network = mock(Network.class);
        Intent intent = new Intent();
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);

        var app = RuntimeEnvironment.getApplication();
        shadowOf(app).grantPermissions("android.permission.MAINLINE_NETWORK_STACK");

        assertEquals(network, mConnection.extractTargetNetwork(intent, mSessionHolder));
    }

    @Test
    public void extractTargetNetwork_lacksPermission() {
        initSession();
        Network network = mock(Network.class);
        Intent intent = new Intent();
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);

        assertNull(mConnection.extractTargetNetwork(intent, mSessionHolder));
    }

    @Test
    public void extractTargetNetwork_noNetwork() {
        initSession();
        Intent intent = new Intent();
        assertNull(mConnection.extractTargetNetwork(intent, mSessionHolder));
    }

    /** Content provider that records whether it was opened. */
    public static class TestSplashImageContentProvider extends ContentProvider {
        static boolean sOpened;
        static File sImageFile;

        @Override
        public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            sOpened = true;
            return ParcelFileDescriptor.open(sImageFile, ParcelFileDescriptor.MODE_READ_ONLY);
        }

        @Override
        public boolean onCreate() {
            return false;
        }

        @Override
        public Cursor query(
                Uri uri,
                String[] projection,
                String selection,
                String[] selectionArgs,
                String sortOrder) {
            return null;
        }

        @Override
        public String getType(Uri uri) {
            return null;
        }

        @Override
        public Uri insert(Uri uri, ContentValues values) {
            return null;
        }

        @Override
        public int delete(Uri uri, String selection, String[] selectionArgs) {
            return 0;
        }

        @Override
        public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
            return 0;
        }
    }

    private Uri registerSplashImageProvider() throws IOException {
        TestSplashImageContentProvider.sOpened = false;
        TestSplashImageContentProvider.sImageFile = mTemporaryFolder.newFile("splash.png");
        try (FileOutputStream stream =
                new FileOutputStream(TestSplashImageContentProvider.sImageFile)) {
            stream.write("non-empty".getBytes());
        }
        ProviderInfo info = new ProviderInfo();
        info.authority = "org.chromium.test.splash";
        Robolectric.buildContentProvider(TestSplashImageContentProvider.class).create(info);
        return Uri.parse("content://org.chromium.test.splash/splash.png");
    }

    private void setCallerUriPermission(int result) {
        Context context =
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public int checkUriPermission(Uri uri, int pid, int uid, int modeFlags) {
                        return result;
                    }
                };
        ContextUtils.initApplicationContextForTests(context);
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void receiveFile_CallerWithoutUriPermission() throws IOException {
        Uri uri = registerSplashImageProvider();
        setCallerUriPermission(PackageManager.PERMISSION_DENIED);

        assertFalse(
                mConnection.receiveFile(
                        mSession,
                        uri,
                        CustomTabsService.FILE_PURPOSE_TRUSTED_WEB_ACTIVITY_SPLASH_IMAGE,
                        Bundle.EMPTY));
        assertFalse(TestSplashImageContentProvider.sOpened);
        assertNull(SplashImageHolder.getInstance().takeImage(mSessionHolder));
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void receiveFile_CallerWithUriPermission() throws IOException {
        initSession();
        Uri uri = registerSplashImageProvider();
        setCallerUriPermission(PackageManager.PERMISSION_GRANTED);

        assertTrue(
                mConnection.receiveFile(
                        mSession,
                        uri,
                        CustomTabsService.FILE_PURPOSE_TRUSTED_WEB_ACTIVITY_SPLASH_IMAGE,
                        Bundle.EMPTY));
        assertTrue(TestSplashImageContentProvider.sOpened);
        assertNotNull(SplashImageHolder.getInstance().takeImage(mSessionHolder));
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void receiveFile_SessionNotRegistered() throws IOException {
        Uri uri = registerSplashImageProvider();
        setCallerUriPermission(PackageManager.PERMISSION_GRANTED);

        assertFalse(
                mConnection.receiveFile(
                        mSession,
                        uri,
                        CustomTabsService.FILE_PURPOSE_TRUSTED_WEB_ACTIVITY_SPLASH_IMAGE,
                        Bundle.EMPTY));
        assertFalse(TestSplashImageContentProvider.sOpened);
        assertNull(SplashImageHolder.getInstance().takeImage(mSessionHolder));
    }

    // TODO(https://crrev.com/c/4118209) Add more tests for Feature enabling/disabling.

    private TestCustomTabActivity createCustomTabActivity(
            boolean hasTargetNetwork, SessionHolder session, boolean finishing) {
        TestCustomTabActivity activity =
                Robolectric.buildActivity(TestCustomTabActivity.class).get();
        BrowserServicesIntentDataProvider provider = mock(BrowserServicesIntentDataProvider.class);
        activity.mIntentDataProvider = provider;
        when(provider.hasTargetNetwork()).thenReturn(hasTargetNetwork);
        doReturn(session).when(provider).getSession();
        if (finishing) {
            activity.finish();
        }
        return activity;
    }

    @Test
    public void testCleanUpSession_matchingSessionWithTargetNetwork_finishesAndRemovesTask() {
        TestCustomTabActivity activity =
                createCustomTabActivity(
                        /* hasTargetNetwork= */ true, mSessionHolder, /* finishing= */ false);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        try {
            mConnection.cleanUpSession(mSession);
            assertEquals(1, activity.mFinishAndRemoveTaskCount);
            assertTrue(activity.isFinishing());
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testCleanUpSession_withoutTargetNetwork_doesNotFinish() {
        TestCustomTabActivity activity =
                createCustomTabActivity(
                        /* hasTargetNetwork= */ false, mSessionHolder, /* finishing= */ false);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        try {
            mConnection.cleanUpSession(mSession);
            assertEquals(0, activity.mFinishAndRemoveTaskCount);
            assertFalse(activity.isFinishing());
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testCleanUpSession_differentSession_doesNotFinish() {
        SessionHolder otherSession =
                SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());
        TestCustomTabActivity activity =
                createCustomTabActivity(
                        /* hasTargetNetwork= */ true, otherSession, /* finishing= */ false);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        try {
            mConnection.cleanUpSession(mSession);
            assertEquals(0, activity.mFinishAndRemoveTaskCount);
            assertFalse(activity.isFinishing());
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testCleanUpSession_alreadyFinishing_doesNotFinishAgain() {
        TestCustomTabActivity activity =
                createCustomTabActivity(
                        /* hasTargetNetwork= */ true, mSessionHolder, /* finishing= */ true);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        try {
            mConnection.cleanUpSession(mSession);
            assertEquals(0, activity.mFinishAndRemoveTaskCount);
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }
    }

    @Test
    public void testExtractInternalExtras_returnsNullByDefault() {
        assertNull(mConnection.extractInternalExtras(new Intent()));
    }

    private static CustomTabsSessionToken createPendingSessionToken(
            @Nullable IBinder callbackBinder, PendingIntent sessionId) {
        Bundle extras = new Bundle();
        if (callbackBinder != null) {
            extras.putBinder(CustomTabsIntent.EXTRA_SESSION, callbackBinder);
        }
        Intent intent = new Intent().putExtras(extras);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        return CustomTabsSessionToken.getSessionTokenFromIntent(intent);
    }

    private static AuthTabSessionToken createPendingAuthTabSessionToken(
            @Nullable IBinder callbackBinder, PendingIntent sessionId) {
        Bundle extras = new Bundle();
        if (callbackBinder != null) {
            extras.putBinder(CustomTabsIntent.EXTRA_SESSION, callbackBinder);
        }
        extras.putBoolean(AuthTabIntent.EXTRA_LAUNCH_AUTH_TAB, true);
        Intent intent = new Intent().putExtras(extras);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        return AuthTabSessionToken.createSessionTokenFromIntent(intent);
    }

    private static PendingIntent createSessionIdWithCreatorUid(int requestCode, int creatorUid) {
        PendingIntent sessionId =
                PendingIntent.getActivity(
                        RuntimeEnvironment.getApplication(),
                        requestCode,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(creatorUid);
        return sessionId;
    }

    private static void registerOwnerAndOtherPackages(int ownerUid, int otherUid) {
        var shadowPm =
                shadowOf(
                        RuntimeEnvironment.getApplication()
                                .getApplicationContext()
                                .getPackageManager());
        shadowPm.setPackagesForUid(ownerUid, "org.chromium.owner");
        shadowPm.setPackagesForUid(otherUid, "org.chromium.other");
    }

    @Test
    public void pendingSession_postMessageAndChannelRequireMatchingCallerUid() throws Exception {
        int ownerUid = 10217;
        int otherUid = 10218;
        String ownerPackage = "org.chromium.owner";
        String otherPackage = "org.chromium.other";
        String pageUrl = "https://www.example.com/page";
        Origin origin = Origin.create(pageUrl);

        OriginVerifier.Natives mockOriginVerifierJni = mock(OriginVerifier.Natives.class);
        OriginVerifierJni.setInstanceForTesting(mockOriginVerifierJni);
        ChromeOriginVerifier.Natives mockChromeOriginVerifierJni =
                mock(ChromeOriginVerifier.Natives.class);
        ChromeOriginVerifierJni.setInstanceForTesting(mockChromeOriginVerifierJni);
        Mockito.doAnswer(_ -> JniUniquePtr.createForTesting(100L))
                .when(mockChromeOriginVerifierJni)
                .init(any(), any());
        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(true);
        Mockito.doAnswer(
                        args -> {
                            ((Runnable) args.getArgument(0)).run();
                            return null;
                        })
                .when(mockInitializer)
                .runNowOrAfterFullBrowserStarted(any());
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        WarmupManager.setInstanceForTesting(mock(WarmupManager.class));
        CustomTabsConnection.sSkipTabPrewarmingForTesting = true;
        ChromeOriginVerifier.clearCachedVerificationsForTesting();

        var shadowPm =
                shadowOf(
                        RuntimeEnvironment.getApplication()
                                .getApplicationContext()
                                .getPackageManager());
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowPm, ownerPackage, ownerUid);
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowPm, otherPackage, otherUid);
        addVerification(ownerPackage, origin, CustomTabsService.RELATION_USE_AS_ORIGIN);

        PendingIntent sessionId =
                PendingIntent.getActivity(
                        RuntimeEnvironment.getApplication(),
                        10,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(ownerUid);

        ICustomTabsCallback ownerCallbackStub = mock(ICustomTabsCallback.class);
        Binder ownerBinder = new Binder();
        when(ownerCallbackStub.asBinder()).thenReturn(ownerBinder);
        ownerBinder.attachInterface(ownerCallbackStub, ICustomTabsCallback.DESCRIPTOR);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(ownerBinder, sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);

        // Simulate active Custom Tab launched via setPendingSession (no callback Binder on intent).
        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));
        doReturn(intentHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);

        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(ownerToken) {
                    @Override
                    public boolean bindSessionToPostMessageService(Context appContext) {
                        return true;
                    }
                };
        assertTrue(
                mConnection.mClientManager.newSession(
                        ownerHolder,
                        ownerUid,
                        Process.myPid(),
                        null,
                        MockPostMessageHandler.create(),
                        serviceConnection,
                        new EngagementSignalsHandler(ownerToken)));

        // Even before warmup(), validateRelationship from a non-owner UID must not fire a callback
        // on the owner's session.
        Binder otherBinder = new Binder();
        CustomTabsSessionToken otherToken = createPendingSessionToken(otherBinder, sessionId);
        assertEquals(ownerToken, otherToken);
        ShadowBinder.setCallingUid(otherUid);
        assertFalse(
                mConnection.validateRelationship(
                        otherToken, CustomTabsService.RELATION_USE_AS_ORIGIN, origin, null));
        verify(ownerCallbackStub, never())
                .onRelationshipValidationResult(
                        Mockito.anyInt(), any(), Mockito.anyBoolean(), any());

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.warmup());
        mConnection.onHandledIntent(
                intentHolder, new Intent(Intent.ACTION_VIEW, Uri.parse(pageUrl)));

        // Calls from a different UID using the same PendingIntent session ID must be rejected.
        ShadowBinder.setCallingUid(otherUid);
        assertFalse(mConnection.newSession(otherToken));
        assertFalse(mConnection.requestPostMessageChannel(otherToken, origin, null));
        shadowOf(getMainLooper()).idle();
        assertNull(
                mConnection.mClientManager.getPostMessageOriginForSessionForTesting(ownerHolder));
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                mConnection.postMessage(otherToken, "sample_data", null));
        assertFalse(
                mConnection.validateRelationship(
                        otherToken, CustomTabsService.RELATION_USE_AS_ORIGIN, origin, null));
        shadowOf(getMainLooper()).idle();
        verify(ownerCallbackStub, never())
                .onRelationshipValidationResult(
                        Mockito.anyInt(), any(), Mockito.anyBoolean(), any());

        // Calls from the owning UID succeed and verify against the owner package.
        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.requestPostMessageChannel(ownerToken, origin, null));
        shadowOf(getMainLooper()).idle();
        Uri verifiedOrigin =
                mConnection.mClientManager.getPostMessageOriginForSessionForTesting(ownerHolder);
        assertNotNull(verifiedOrigin);
        assertEquals(IntentUtils.ANDROID_APP_REFERRER_SCHEME, verifiedOrigin.getScheme());
        assertEquals(
                CustomTabsService.RESULT_SUCCESS,
                mConnection.postMessage(ownerToken, "sample_data", null));
        assertTrue(
                mConnection.validateRelationship(
                        ownerToken, CustomTabsService.RELATION_USE_AS_ORIGIN, origin, null));
        shadowOf(getMainLooper()).idle();
        verify(ownerCallbackStub, Mockito.times(2))
                .onRelationshipValidationResult(
                        eq(CustomTabsService.RELATION_USE_AS_ORIGIN),
                        eq(origin.uri()),
                        eq(true),
                        any());

        // Even after the owner's channel is initialized, a different UID still cannot postMessage.
        ShadowBinder.setCallingUid(otherUid);
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                mConnection.postMessage(otherToken, "sample_data", null));
    }

    @Test
    public void pendingSession_postMessageBackgroundCallerRequiresActiveOwnedSession() {
        int ownerUid = 10251;
        int otherUid = 10252;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(true);
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        WarmupManager.setInstanceForTesting(mock(WarmupManager.class));
        CustomTabsConnection.sSkipTabPrewarmingForTesting = true;

        PendingIntent sessionId = createSessionIdWithCreatorUid(13, ownerUid);
        Binder ownerBinder = new Binder();
        CustomTabsSessionToken ownerToken = createPendingSessionToken(ownerBinder, sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);

        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));
        doReturn(intentHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.warmup());

        CustomTabsConnection spyConnection = spy(mConnection);
        // Unattached PendingSession returns RESULT_FAILURE_DISALLOWED for both foreground and
        // background callers.
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                spyConnection.postMessage(ownerToken, "sample_data", null));
        doReturn(false).when(spyConnection).isCallerForegroundOrSelf();
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                spyConnection.postMessage(ownerToken, "sample_data", null));

        // Attach ownerToken with a mock PostMessageHandler that accepts client messages.
        PostMessageHandler mockPostMessageHandler = mock(PostMessageHandler.class);
        when(mockPostMessageHandler.postMessageFromClientApp(any()))
                .thenReturn(CustomTabsService.RESULT_SUCCESS);
        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(ownerToken) {};
        assertTrue(
                spyConnection.mClientManager.newSession(
                        ownerHolder,
                        ownerUid,
                        Process.myPid(),
                        null,
                        mockPostMessageHandler,
                        serviceConnection,
                        new EngagementSignalsHandler(ownerToken)));

        // Background non-owner UID is rejected even when the session is active.
        ShadowBinder.setCallingUid(otherUid);
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                spyConnection.postMessage(otherToken, "sample_data", null));

        // Background owner UID succeeds when the session is active, and fails when inactive.
        ShadowBinder.setCallingUid(ownerUid);
        assertEquals(
                CustomTabsService.RESULT_SUCCESS,
                spyConnection.postMessage(ownerToken, "sample_data", null));

        SessionDataHolder.getInstance().removeActiveHandler(mSessionHandler);
        assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                spyConnection.postMessage(ownerToken, "sample_data", null));
    }

    @Test
    public void pendingSession_validateRelationshipBeforeWarmupAfterCleanupDoesNotCrash() {
        int ownerUid = 10261;
        int otherUid = 10262;
        registerOwnerAndOtherPackages(ownerUid, otherUid);
        Origin origin = Origin.create("https://www.example.com");

        PendingIntent sessionId = createSessionIdWithCreatorUid(14, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));
        mConnection.cleanUpSession(ownerToken);
        assertNull(mConnection.mClientManager.getCallbackForSession(SessionHolder.of(ownerToken)));

        // Calling validateRelationship before warmup() on a disconnected PendingSession must return
        // false cleanly without throwing NullPointerException.
        assertFalse(
                mConnection.validateRelationship(
                        ownerToken, CustomTabsService.RELATION_USE_AS_ORIGIN, origin, null));
    }

    @Test
    public void pendingSession_updateVisualsRequiresMatchingOwnerAndActiveCallback() {
        int ownerUid = 10301;
        int otherUid = 10302;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId = createSessionIdWithCreatorUid(11, ownerUid);
        CustomTabsSessionToken ownerToken1 = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken ownerToken2 = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);

        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));
        doReturn(intentHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);

        when(mSessionHandler.updateSecondaryToolbarSwipeUpPendingIntent(any())).thenReturn(true);
        Bundle visualsBundle = new Bundle();
        PendingIntent swipeIntent = mock(PendingIntent.class);
        visualsBundle.putParcelable(
                CustomTabIntentDataProvider.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION, swipeIntent);

        // Passing a null session token must return false without throwing NullPointerException.
        assertFalse(mConnection.updateVisuals(null, visualsBundle));

        // Before owner attaches, an unattached PendingSession must not allow updateVisuals.
        ShadowBinder.setCallingUid(otherUid);
        assertFalse(mConnection.updateVisuals(otherToken, visualsBundle));
        verify(mSessionHandler, never()).updateSecondaryToolbarSwipeUpPendingIntent(any());

        // Attach session as ownerUid.
        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken1));

        // Different UID is rejected; owning UID with active callback succeeds.
        ShadowBinder.setCallingUid(otherUid);
        assertFalse(mConnection.updateVisuals(otherToken, visualsBundle));
        verify(mSessionHandler, never()).updateSecondaryToolbarSwipeUpPendingIntent(any());

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.updateVisuals(ownerToken1, visualsBundle));
        verify(mSessionHandler).updateSecondaryToolbarSwipeUpPendingIntent(eq(swipeIntent));

        // Re-attaching with ownerToken2 supersedes ownerToken1's callback IBinder.
        assertTrue(mConnection.newSession(ownerToken2));
        assertFalse(mConnection.updateVisuals(ownerToken1, visualsBundle));
        assertTrue(mConnection.updateVisuals(ownerToken2, visualsBundle));
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void pendingSession_receiveFileRequiresMatchingOwner() throws Exception {
        int ownerUid = 10311;
        int otherUid = 10312;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId = createSessionIdWithCreatorUid(15, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));

        Uri splashUri = registerSplashImageProvider();
        setCallerUriPermission(PackageManager.PERMISSION_GRANTED);

        ShadowBinder.setCallingUid(otherUid);
        assertFalse(
                mConnection.receiveFile(
                        otherToken,
                        splashUri,
                        CustomTabsService.FILE_PURPOSE_TRUSTED_WEB_ACTIVITY_SPLASH_IMAGE,
                        Bundle.EMPTY));
        assertFalse(TestSplashImageContentProvider.sOpened);
        assertNull(SplashImageHolder.getInstance().takeImage(ownerHolder));

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(
                mConnection.receiveFile(
                        ownerToken,
                        splashUri,
                        CustomTabsService.FILE_PURPOSE_TRUSTED_WEB_ACTIVITY_SPLASH_IMAGE,
                        Bundle.EMPTY));
        assertNotNull(SplashImageHolder.getInstance().takeImage(ownerHolder));
    }

    @Test
    public void pendingSession_engagementSignalsRequireMatchingOwner() {
        int ownerUid = 10321;
        int otherUid = 10322;
        registerOwnerAndOtherPackages(ownerUid, otherUid);
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(true);

        PendingIntent sessionId = createSessionIdWithCreatorUid(16, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));

        ShadowBinder.setCallingUid(otherUid);
        assertFalse(mConnection.isEngagementSignalsApiAvailable(otherToken, Bundle.EMPTY));
        assertFalse(
                mConnection.setEngagementSignalsCallback(
                        otherToken, mEngagementSignalsCallback, Bundle.EMPTY));
        assertNull(mConnection.mClientManager.getEngagementSignalsCallbackForSession(ownerHolder));

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.isEngagementSignalsApiAvailable(ownerToken, Bundle.EMPTY));
        assertTrue(
                mConnection.setEngagementSignalsCallback(
                        ownerToken, mEngagementSignalsCallback, Bundle.EMPTY));
        assertEquals(
                mEngagementSignalsCallback,
                mConnection.mClientManager.getEngagementSignalsCallbackForSession(ownerHolder));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_NAVIGATIONAL_PREFETCH)
    public void pendingSession_prefetchRequiresMatchingOwner() {
        int ownerUid = 10331;
        int otherUid = 10332;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(true);
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        CustomTabsConnection.sSkipTabPrewarmingForTesting = true;
        WarmupManager mockWarmupManager = mock(WarmupManager.class);
        WarmupManager.setInstanceForTesting(mockWarmupManager);

        PendingIntent sessionId = createSessionIdWithCreatorUid(17, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));
        assertTrue(mConnection.warmup());
        mConnection.onHandledIntent(
                intentHolder,
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.example.com/")));

        ShadowBinder.setCallingUid(otherUid);
        mConnection.prefetch(
                otherToken,
                List.of(Uri.parse("https://www.example.com/prefetch")),
                new PrefetchOptions.Builder().build());
        shadowOf(getMainLooper()).idle();
        verify(mockWarmupManager, never()).startPrefetchFromCct(any(), Mockito.anyBoolean(), any());

        ShadowBinder.setCallingUid(ownerUid);
        mConnection.prefetch(
                ownerToken,
                List.of(Uri.parse("https://www.example.com/prefetch")),
                new PrefetchOptions.Builder().build());
        shadowOf(getMainLooper()).idle();
        verify(mockWarmupManager)
                .startPrefetchFromCct(
                        eq("https://www.example.com/prefetch"), Mockito.anyBoolean(), any());
    }

    @Test
    public void pendingSession_serviceUnlinksRejectedAndSupersededDeathRecipients()
            throws Exception {
        int ownerUid = 10341;
        int otherUid = 10342;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId = createSessionIdWithCreatorUid(18, ownerUid);
        PendingIntent authSessionId = createSessionIdWithCreatorUid(19, ownerUid);

        CustomTabsConnectionService service =
                Robolectric.setupService(CustomTabsConnectionService.class);
        ICustomTabsService binderStub =
                ICustomTabsService.Stub.asInterface(service.onBind(new Intent()));

        // 1. Rejected CustomTab and AuthTab registrations immediately unlink their DeathRecipients.
        Binder rejectedCustomTabBinder = new Binder();
        Bundle rejectedExtras = new Bundle();
        rejectedExtras.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        ShadowBinder.setCallingUid(otherUid);
        assertFalse(
                binderStub.newSessionWithExtras(
                        ICustomTabsCallback.Stub.asInterface(rejectedCustomTabBinder),
                        rejectedExtras));
        assertTrue(shadowOf(rejectedCustomTabBinder).getDeathRecipients().isEmpty());

        Binder rejectedAuthTabBinder = new Binder();
        Bundle rejectedAuthExtras = new Bundle();
        rejectedAuthExtras.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId);
        assertFalse(
                binderStub.newAuthTabSession(
                        IAuthTabCallback.Stub.asInterface(rejectedAuthTabBinder),
                        rejectedAuthExtras));
        assertTrue(shadowOf(rejectedAuthTabBinder).getDeathRecipients().isEmpty());

        // 2. Re-attaching a new callback IBinder to an existing PendingSession unlinks the
        // superseded DeathRecipient for both CustomTab and AuthTab sessions.
        ShadowBinder.setCallingUid(ownerUid);
        Binder ownerBinder1 = new Binder();
        Bundle ownerExtras1 = new Bundle();
        ownerExtras1.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        assertTrue(
                binderStub.newSessionWithExtras(
                        ICustomTabsCallback.Stub.asInterface(ownerBinder1), ownerExtras1));
        assertEquals(1, shadowOf(ownerBinder1).getDeathRecipients().size());

        Binder ownerBinder2 = new Binder();
        Bundle ownerExtras2 = new Bundle();
        ownerExtras2.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        assertTrue(
                binderStub.newSessionWithExtras(
                        ICustomTabsCallback.Stub.asInterface(ownerBinder2), ownerExtras2));
        assertTrue(shadowOf(ownerBinder1).getDeathRecipients().isEmpty());
        assertEquals(1, shadowOf(ownerBinder2).getDeathRecipients().size());

        Binder authOwnerBinder1 = new Binder();
        Bundle authOwnerExtras1 = new Bundle();
        authOwnerExtras1.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId);
        assertTrue(
                binderStub.newAuthTabSession(
                        IAuthTabCallback.Stub.asInterface(authOwnerBinder1), authOwnerExtras1));
        assertEquals(1, shadowOf(authOwnerBinder1).getDeathRecipients().size());

        Binder authOwnerBinder2 = new Binder();
        Bundle authOwnerExtras2 = new Bundle();
        authOwnerExtras2.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId);
        assertTrue(
                binderStub.newAuthTabSession(
                        IAuthTabCallback.Stub.asInterface(authOwnerBinder2), authOwnerExtras2));
        assertTrue(shadowOf(authOwnerBinder1).getDeathRecipients().isEmpty());
        assertEquals(1, shadowOf(authOwnerBinder2).getDeathRecipients().size());

        // 3. Concurrent binderDied() racing with a rejected registration where
        // BinderProxy#unlinkToDeath(null, 0) throws NullPointerException is handled gracefully.
        ShadowBinder.setCallingUid(otherUid);
        IBinder npeCustomTabBinder = mock(IBinder.class);
        ICustomTabsCallback npeCustomTabCallback = mock(ICustomTabsCallback.class);
        when(npeCustomTabCallback.asBinder()).thenReturn(npeCustomTabBinder);
        Mockito.doThrow(new NullPointerException("BinderProxy unlinkToDeath(null)"))
                .when(npeCustomTabBinder)
                .unlinkToDeath(Mockito.isNull(), Mockito.anyInt());
        ArgumentCaptor<IBinder.DeathRecipient> ctDeathCaptor =
                ArgumentCaptor.forClass(IBinder.DeathRecipient.class);
        Bundle npeCtExtras = new Bundle();
        npeCtExtras.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        assertFalse(binderStub.newSessionWithExtras(npeCustomTabCallback, npeCtExtras));
        verify(npeCustomTabBinder).linkToDeath(ctDeathCaptor.capture(), Mockito.anyInt());
        ctDeathCaptor.getValue().binderDied();

        IBinder npeAuthTabBinder = mock(IBinder.class);
        IAuthTabCallback npeAuthTabCallback = mock(IAuthTabCallback.class);
        when(npeAuthTabCallback.asBinder()).thenReturn(npeAuthTabBinder);
        Mockito.doThrow(new NullPointerException("BinderProxy unlinkToDeath(null)"))
                .when(npeAuthTabBinder)
                .unlinkToDeath(Mockito.isNull(), Mockito.anyInt());
        ArgumentCaptor<IBinder.DeathRecipient> authDeathCaptor =
                ArgumentCaptor.forClass(IBinder.DeathRecipient.class);
        Bundle npeAuthExtras = new Bundle();
        npeAuthExtras.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId);
        assertFalse(binderStub.newAuthTabSession(npeAuthTabCallback, npeAuthExtras));
        verify(npeAuthTabBinder).linkToDeath(authDeathCaptor.capture(), Mockito.anyInt());
        authDeathCaptor.getValue().binderDied();
    }

    @Test
    public void pendingSession_cleanUpSessionRequiresActiveCallbackBinder() {
        int ownerUid = 10351;
        int otherUid = 10352;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId = createSessionIdWithCreatorUid(20, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));

        TestCustomTabActivity activity =
                createCustomTabActivity(
                        /* hasTargetNetwork= */ true, intentHolder, /* finishing= */ false);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        try {
            mConnection.cleanUpSession(otherToken);
            assertEquals(0, activity.mFinishAndRemoveTaskCount);
            assertNotNull(mConnection.mClientManager.getCallbackForSession(ownerHolder));

            mConnection.cleanUpSession(ownerToken);
            assertEquals(1, activity.mFinishAndRemoveTaskCount);
            assertNull(mConnection.mClientManager.getCallbackForSession(ownerHolder));
        } finally {
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
        }

        // Verify AuthTabSessionToken cleanup similarly ignores non-matching callback Binders.
        PendingIntent authSessionId = createSessionIdWithCreatorUid(21, ownerUid);
        AuthTabSessionToken ownerAuthToken =
                createPendingAuthTabSessionToken(new Binder(), authSessionId);
        SessionHolder ownerAuthHolder = SessionHolder.of(ownerAuthToken);
        AuthTabSessionToken otherAuthToken =
                createPendingAuthTabSessionToken(new Binder(), authSessionId);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newAuthTabSession(ownerAuthToken));
        assertNotNull(mConnection.mClientManager.getCallbackForSession(ownerAuthHolder));

        mConnection.cleanUpSession(otherAuthToken);
        assertNotNull(mConnection.mClientManager.getCallbackForSession(ownerAuthHolder));

        mConnection.cleanUpSession(ownerAuthToken);
        assertNull(mConnection.mClientManager.getCallbackForSession(ownerAuthHolder));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CCT_VERIFY_SESSION_CALLER_UID)
    public void pendingSession_killSwitchDisabledRestoresLegacyBehavior() {
        int ownerUid = 10401;
        int otherUid = 10402;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId = createSessionIdWithCreatorUid(12, ownerUid);
        CustomTabsSessionToken ownerToken = createPendingSessionToken(new Binder(), sessionId);
        SessionHolder ownerHolder = SessionHolder.of(ownerToken);
        CustomTabsSessionToken otherToken = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken cleanupToken = createPendingSessionToken(new Binder(), sessionId);

        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));
        doReturn(intentHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);
        when(mSessionHandler.updateSecondaryToolbarSwipeUpPendingIntent(any())).thenReturn(true);

        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.newSession(ownerToken));

        // With the kill switch disabled, another UID can attach and invoke session-scoped APIs.
        ShadowBinder.setCallingUid(otherUid);
        assertTrue(mConnection.newSession(otherToken));

        Bundle visualsBundle = new Bundle();
        visualsBundle.putParcelable(
                CustomTabIntentDataProvider.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION,
                mock(PendingIntent.class));
        assertTrue(mConnection.updateVisuals(otherToken, visualsBundle));

        // Cleanup with a non-matching callback Binder clears the callback under legacy behavior,
        // and validateRelationship before warmup() still safely handles the null callback.
        mConnection.cleanUpSession(cleanupToken);
        assertNull(mConnection.mClientManager.getCallbackForSession(ownerHolder));
        assertFalse(
                mConnection.validateRelationship(
                        otherToken,
                        CustomTabsService.RELATION_USE_AS_ORIGIN,
                        Origin.create("https://www.example.com"),
                        null));

        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(true);
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        WarmupManager.setInstanceForTesting(mock(WarmupManager.class));
        CustomTabsConnection.sSkipTabPrewarmingForTesting = true;
        ShadowBinder.setCallingUid(ownerUid);
        assertTrue(mConnection.warmup());

        ShadowBinder.setCallingUid(otherUid);
        assertEquals(
                CustomTabsService.RESULT_FAILURE_MESSAGING_ERROR,
                mConnection.postMessage(otherToken, "sample_data", null));
    }

    @Test
    @DisabledTest(message = "https://crbug.com/591996462")
    public void pendingSession_servicePreservesSharedCallbackBinderDeathRecipient()
            throws Exception {
        int ownerUid = 10411;
        int otherUid = 10412;
        registerOwnerAndOtherPackages(ownerUid, otherUid);

        PendingIntent sessionId1 = createSessionIdWithCreatorUid(22, ownerUid);
        PendingIntent authSessionId1 = createSessionIdWithCreatorUid(23, ownerUid);

        CustomTabsConnectionService service =
                Robolectric.setupService(CustomTabsConnectionService.class);
        ICustomTabsService binderStub =
                ICustomTabsService.Stub.asInterface(service.onBind(new Intent()));

        ShadowBinder.setCallingUid(ownerUid);
        Binder sharedBinder = new Binder();

        // Register a Binder-only CustomTab session, a Pending AuthTab session, and a Pending
        // CustomTab session all sharing the same callback IBinder.
        assertTrue(binderStub.newSession(ICustomTabsCallback.Stub.asInterface(sharedBinder)));
        assertEquals(1, shadowOf(sharedBinder).getDeathRecipients().size());

        Bundle authExtras1 = new Bundle();
        authExtras1.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId1);
        assertTrue(
                binderStub.newAuthTabSession(
                        IAuthTabCallback.Stub.asInterface(sharedBinder), authExtras1));
        assertEquals(2, shadowOf(sharedBinder).getDeathRecipients().size());

        Bundle ctExtras1 = new Bundle();
        ctExtras1.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId1);
        assertTrue(
                binderStub.newSessionWithExtras(
                        ICustomTabsCallback.Stub.asInterface(sharedBinder), ctExtras1));
        assertEquals(3, shadowOf(sharedBinder).getDeathRecipients().size());

        // Re-attaching the Pending CustomTab and Pending AuthTab sessions with new Binders must not
        // unlink sharedBinder's DeathRecipient while the Binder-only session still uses it.
        Binder newCtBinder = new Binder();
        Bundle ctExtras2 = new Bundle();
        ctExtras2.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, sessionId1);
        assertTrue(
                binderStub.newSessionWithExtras(
                        ICustomTabsCallback.Stub.asInterface(newCtBinder), ctExtras2));
        assertEquals(3, shadowOf(sharedBinder).getDeathRecipients().size());
        assertEquals(1, shadowOf(newCtBinder).getDeathRecipients().size());

        Binder newAuthBinder = new Binder();
        Bundle authExtras2 = new Bundle();
        authExtras2.putParcelable(CustomTabsIntent.EXTRA_SESSION_ID, authSessionId1);
        assertTrue(
                binderStub.newAuthTabSession(
                        IAuthTabCallback.Stub.asInterface(newAuthBinder), authExtras2));
        assertEquals(3, shadowOf(sharedBinder).getDeathRecipients().size());
        assertEquals(1, shadowOf(newAuthBinder).getDeathRecipients().size());

        // Firing a DeathRecipient for a superseded token while sharedBinder is still used by the
        // Binder-only session must not unlink sharedBinder's tracked DeathRecipient.
        Bundle binderOnlyBundle = new Bundle();
        binderOnlyBundle.putBinder(CustomTabsIntent.EXTRA_SESSION, sharedBinder);
        CustomTabsSessionToken binderOnlyToken =
                CustomTabsSessionToken.getSessionTokenFromIntent(
                        new Intent().putExtras(binderOnlyBundle));
        assertTrue(mConnection.isSessionValid(SessionHolder.of(binderOnlyToken)));

        shadowOf(sharedBinder).getDeathRecipients().get(2).binderDied();
        shadowOf(getMainLooper()).idle();
        assertEquals(3, shadowOf(sharedBinder).getDeathRecipients().size());
        assertTrue(mConnection.isSessionValid(SessionHolder.of(binderOnlyToken)));

        // When the Binder-only session's DeathRecipient finally fires, sharedBinder is no longer
        // active for any session, so its tracked DeathRecipient is unlinked and the Binder-only
        // session is cleaned up on the UI thread.
        shadowOf(sharedBinder).getDeathRecipients().get(0).binderDied();
        shadowOf(getMainLooper()).idle();

        assertEquals(2, shadowOf(sharedBinder).getDeathRecipients().size());
        assertFalse(mConnection.isSessionValid(SessionHolder.of(binderOnlyToken)));
        assertTrue(
                mConnection.isSessionValid(
                        SessionHolder.of(createPendingSessionToken(newCtBinder, sessionId1))));
        assertTrue(
                mConnection.isSessionValid(
                        SessionHolder.of(
                                createPendingAuthTabSessionToken(newAuthBinder, authSessionId1))));
    }

    @Test
    public void pendingSession_requestPostMessageChannelAbortsWhenDisconnectedOrReattached()
            throws Exception {
        int ownerUid = 10421;
        int otherUid = 10422;
        String ownerPackage = "org.chromium.owner";
        String pageUrl = "https://www.example.com/page";
        Origin origin = Origin.create(pageUrl);

        var shadowPm =
                shadowOf(
                        RuntimeEnvironment.getApplication()
                                .getApplicationContext()
                                .getPackageManager());
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowPm, ownerPackage, ownerUid);
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowPm, "org.chromium.other", otherUid);

        ChromeOriginVerifier mockVerifier = mock(ChromeOriginVerifier.class);
        ChromeOriginVerifierFactory.setInstanceForTesting(mockVerifier);
        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(true);
        Mockito.doAnswer(
                        args -> {
                            ((Runnable) args.getArgument(0)).run();
                            return null;
                        })
                .when(mockInitializer)
                .runNowOrAfterFullBrowserStarted(any());
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        WarmupManager.setInstanceForTesting(mock(WarmupManager.class));
        CustomTabsConnection.sSkipTabPrewarmingForTesting = true;

        PendingIntent sessionId = createSessionIdWithCreatorUid(24, ownerUid);
        SessionHolder intentHolder =
                SessionHolder.of(createPendingSessionToken(/* callbackBinder= */ null, sessionId));
        doReturn(intentHolder).when(mSessionHandler).getSession();
        SessionDataHolder.getInstance().setActiveHandler(mSessionHandler);

        CustomTabsSessionToken ownerToken1 = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken ownerToken2 = createPendingSessionToken(new Binder(), sessionId);
        CustomTabsSessionToken ownerToken3 = createPendingSessionToken(new Binder(), sessionId);
        ICustomTabsCallback ownerCallbackStub4 = mock(ICustomTabsCallback.class);
        Binder ownerBinder4 = new Binder();
        when(ownerCallbackStub4.asBinder()).thenReturn(ownerBinder4);
        ownerBinder4.attachInterface(ownerCallbackStub4, ICustomTabsCallback.DESCRIPTOR);
        CustomTabsSessionToken ownerToken4 = createPendingSessionToken(ownerBinder4, sessionId);

        ShadowBinder.setCallingUid(ownerUid);
        registerPendingSessionWithBindablePostMessage(ownerToken1, ownerUid);
        assertTrue(mConnection.warmup());
        mConnection.onHandledIntent(
                intentHolder, new Intent(Intent.ACTION_VIEW, Uri.parse(pageUrl)));

        // 1. Re-attaching with a new binder before the posted UI task runs aborts the stale
        // requestPostMessageChannel task.
        assertTrue(mConnection.requestPostMessageChannel(ownerToken1, origin, null));
        registerPendingSessionWithBindablePostMessage(ownerToken2, ownerUid);
        shadowOf(getMainLooper()).idle();
        verify(mockVerifier, never()).start(any(), any());
        assertNull(
                mConnection.mClientManager.getPostMessageOriginForSessionForTesting(
                        SessionHolder.of(ownerToken2)));

        // 2. Disconnecting before the posted UI task runs also aborts the stale request.
        assertTrue(mConnection.requestPostMessageChannel(ownerToken2, origin, null));
        mConnection.cleanUpSession(ownerToken2);
        shadowOf(getMainLooper()).idle();
        verify(mockVerifier, never()).start(any(), any());
        assertNull(
                mConnection.mClientManager.getPostMessageOriginForSessionForTesting(
                        SessionHolder.of(ownerToken2)));

        // 3. Re-attaching while async OriginVerifier is in flight cleans up originVerifier and
        // drops the stale completion instead of binding its origin onto the new callback.
        registerPendingSessionWithBindablePostMessage(ownerToken3, ownerUid);
        assertTrue(mConnection.requestPostMessageChannel(ownerToken3, origin, null));
        shadowOf(getMainLooper()).idle();
        ArgumentCaptor<OriginVerifier.OriginVerificationListener> listenerCaptor =
                ArgumentCaptor.forClass(OriginVerifier.OriginVerificationListener.class);
        verify(mockVerifier).start(listenerCaptor.capture(), eq(origin));

        registerPendingSessionWithBindablePostMessage(ownerToken4, ownerUid);
        verify(mockVerifier).cleanUp();

        listenerCaptor.getValue().onOriginVerified(ownerPackage, origin, true, TriState.TRUE);
        verify(ownerCallbackStub4, never())
                .onRelationshipValidationResult(
                        Mockito.anyInt(), any(), Mockito.anyBoolean(), any());
        assertNull(
                mConnection.mClientManager.getPostMessageOriginForSessionForTesting(
                        SessionHolder.of(ownerToken4)));
    }

    @Test
    public void testMayLaunchUrlAfterOnHandledIntentCancelsWarmup() {
        initSession();
        ShadowBinder.setCallingUid(Process.myUid());

        ChromeBrowserInitializer mockInitializer = mock(ChromeBrowserInitializer.class);
        when(mockInitializer.isFullBrowserInitialized()).thenReturn(false);
        ChromeBrowserInitializer.setForTesting(mockInitializer);
        ProfileManager.resetForTesting();
        assertFalse(ProfileManager.isInitialized());

        Uri url = Uri.parse("https://www.example.com");
        assertTrue(
                mConnection.mayLaunchUrl(
                        mSession, url, /* extras= */ null, /* otherLikelyBundles= */ null));

        // Cancel mWarmupTasks before the UI looper drains them.
        mConnection.onHandledIntent(mSessionHolder, new Intent(Intent.ACTION_VIEW, url));

        shadowOf(getMainLooper()).idle();

        verify(mockInitializer, never()).handleSynchronousStartupWithGpuWarmUp();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void extraCommand_isTabbedCctAvailable_flagEnabled() {
        Bundle result =
                mConnection.extraCommand(
                        TabbedCctServiceApi.EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE, Bundle.EMPTY);
        assertNotNull(result);
        assertTrue(result.getBoolean(TabbedCctServiceApi.KEY_IS_AVAILABLE, false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void extraCommand_isTabbedCctAvailable_flagDisabled() {
        Bundle result =
                mConnection.extraCommand(
                        TabbedCctServiceApi.EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE, null);
        assertNotNull(result);
        assertFalse(result.getBoolean(TabbedCctServiceApi.KEY_IS_AVAILABLE, true));
    }

    @Test
    public void extraCommand_isAuthTabSupported_returnsTrue() {
        Bundle result = mConnection.extraCommand(CustomTabsConnection.IS_AUTH_TAB_SUPPORTED, null);
        assertNotNull(result);
        assertTrue(result.getBoolean(CustomTabsConnection.AUTH_TAB_SUPPORTED_KEY, false));
    }

    @Test
    public void extraCommand_unknownCommand_returnsNull() {
        assertNull(mConnection.extraCommand("unknownCommand", Bundle.EMPTY));
    }

    private UmaSessionStats.Natives setUpExperimentIdsSession(
            String packageName, boolean isGoogleSigned) {
        BrowserStartupControllerImpl browserStartupController =
                mock(BrowserStartupControllerImpl.class);
        when(browserStartupController.isFullBrowserStarted()).thenReturn(true);
        BrowserStartupControllerImpl.overrideInstanceForTest(browserStartupController);

        UmaSessionStats.Natives umaSessionStatsJni = mock(UmaSessionStats.Natives.class);
        UmaSessionStatsJni.setInstanceForTesting(umaSessionStatsJni);

        ExternalAuthUtils externalAuthUtils = mock(ExternalAuthUtils.class);
        when(externalAuthUtils.isGoogleSigned(packageName)).thenReturn(isGoogleSigned);
        ExternalAuthUtils.setInstanceForTesting(externalAuthUtils);

        mConnection.newSession(mSession);
        mConnection.overridePackageNameForSessionForTesting(mSessionHolder, packageName);
        return umaSessionStatsJni;
    }

    @Test
    public void enableExperimentIdsIfNecessary_trustedRegularCallerRegistersIds() {
        UmaSessionStats.Natives umaSessionStatsJni =
                setUpExperimentIdsSession("com.google.android.googlequicksearchbox", true);

        int[] ids = {101, 202};
        Bundle extras = new Bundle();
        extras.putIntArray(CustomTabIntentDataProvider.EXPERIMENT_IDS, ids);

        mConnection.enableExperimentIdsIfNecessary(mSessionHolder, extras);
        verify(umaSessionStatsJni).registerExternalExperiment(eq(ids), eq(false));
    }

    @Test
    public void enableExperimentIdsIfNecessary_untrustedCallerIgnored() {
        UmaSessionStats.Natives umaSessionStatsJni =
                setUpExperimentIdsSession("com.example.untrusted", false);

        Bundle extras = new Bundle();
        extras.putIntArray(CustomTabIntentDataProvider.EXPERIMENT_IDS, new int[] {101});

        mConnection.enableExperimentIdsIfNecessary(mSessionHolder, extras);
        verify(umaSessionStatsJni, never()).registerExternalExperiment(any(), eq(false));
    }

    @Test
    public void enableExperimentIdsIfNecessary_incognitoExtraIgnored() {
        UmaSessionStats.Natives umaSessionStatsJni =
                setUpExperimentIdsSession("com.google.android.googlequicksearchbox", true);

        Bundle extras = new Bundle();
        extras.putIntArray(CustomTabIntentDataProvider.EXPERIMENT_IDS, new int[] {101});
        extras.putBoolean(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);

        mConnection.enableExperimentIdsIfNecessary(mSessionHolder, extras);
        verify(umaSessionStatsJni, never()).registerExternalExperiment(any(), eq(false));
    }

    @Test
    public void enableExperimentIdsIfNecessary_ephemeralExtraIgnored() {
        UmaSessionStats.Natives umaSessionStatsJni =
                setUpExperimentIdsSession("com.google.android.googlequicksearchbox", true);

        Bundle extras = new Bundle();
        extras.putIntArray(CustomTabIntentDataProvider.EXPERIMENT_IDS, new int[] {101});
        extras.putBoolean(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);

        mConnection.enableExperimentIdsIfNecessary(mSessionHolder, extras);
        verify(umaSessionStatsJni, never()).registerExternalExperiment(any(), eq(false));
    }

    private void registerPendingSessionWithBindablePostMessage(
            CustomTabsSessionToken token, int uid) {
        SessionHolder holder = SessionHolder.of(token);
        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(token) {
                    @Override
                    public boolean bindSessionToPostMessageService(Context appContext) {
                        return true;
                    }
                };
        assertTrue(
                mConnection.mClientManager.newSession(
                        holder,
                        uid,
                        Process.myPid(),
                        null,
                        MockPostMessageHandler.create(),
                        serviceConnection,
                        new EngagementSignalsHandler(token)));
    }
}
