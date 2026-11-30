// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static android.os.Looper.getMainLooper;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierUnitTestSupport.addVerification;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;

import androidx.browser.auth.AuthTabIntent;
import androidx.browser.auth.AuthTabSessionToken;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.PostMessageServiceConnection;
import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.IntentUtils;
import org.chromium.base.TriState;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.UmaRecorderHolder;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.browserservices.PostMessageHandler;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierFactory;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifierJni;
import org.chromium.chrome.browser.customtabs.content.EngagementSignalsHandler;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.content_relationship_verification.OriginVerifier;
import org.chromium.components.content_relationship_verification.OriginVerifierJni;
import org.chromium.components.content_relationship_verification.OriginVerifierUnitTestSupport;
import org.chromium.components.embedder_support.util.Origin;

import java.util.ArrayList;
import java.util.List;

/** Tests for ClientManager. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowPackageManager.class})
public class ClientManagerTest {
    private static final String URL = "https://www.android.com";
    private static final String PACKAGE_NAME = "org.chromium.chrome";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private ClientManager mClientManager;
    private final SessionHolder.CustomTab mSession =
            SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());
    private final int mUid = Process.myUid();
    private final int mPid = Process.myPid();

    private EngagementSignalsHandler mEngagementSignalsHandler;
    private PostMessageServiceConnection mPostMessageServiceConnection;
    private PostMessageHandler mPostMessageHandler;

    @Mock private ClientManager.InstalledAppProviderWrapper mInstalledAppProviderWrapper;

    @Mock private OriginVerifier.Natives mMockOriginVerifierJni;

    @Mock private ChromeOriginVerifier.Natives mMockChromeOriginVerifierJni;

    @Mock private Profile mProfile;

    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;

    @Before
    public void setUp() {

        OriginVerifierJni.setInstanceForTesting(mMockOriginVerifierJni);

        ChromeOriginVerifierJni.setInstanceForTesting(mMockChromeOriginVerifierJni);
        Mockito.doAnswer(_ -> JniUniquePtr.createForTesting(100L))
                .when(mMockChromeOriginVerifierJni)
                .init(Mockito.any(), Mockito.any());

        Mockito.doAnswer(
                        args -> {
                            ((Runnable) args.getArgument(0)).run();
                            return null;
                        })
                .when(mChromeBrowserInitializer)
                .runNowOrAfterFullBrowserStarted(Mockito.any());

        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);
        ProfileManager.setLastUsedProfileForTesting(mProfile);

        RequestThrottler.purgeAllEntriesForTesting();

        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowOf(ApplicationProvider.getApplicationContext().getPackageManager()),
                PACKAGE_NAME,
                mUid);

        mClientManager = new ClientManager(mInstalledAppProviderWrapper);

        ChromeOriginVerifier.clearCachedVerificationsForTesting();
        UmaRecorderHolder.resetForTesting();

        mPostMessageServiceConnection = new PostMessageServiceConnection(mSession.getToken()) {};
        mPostMessageHandler = new PostMessageHandler(mPostMessageServiceConnection);
        mEngagementSignalsHandler = new EngagementSignalsHandler(mSession.getToken());
    }

    @Test
    public void testNoSessionNoWarmup() {
        Assert.assertEquals(
                ClientManager.CalledWarmup.NO_SESSION_NO_WARMUP,
                mClientManager.getWarmupState(null));
    }

    @Test
    public void testNoSessionWarmup() {
        mClientManager.recordUidHasCalledWarmup(mUid);
        Assert.assertEquals(
                ClientManager.CalledWarmup.NO_SESSION_WARMUP, mClientManager.getWarmupState(null));
    }

    @Test
    public void testInvalidSessionNoWarmup() {
        Assert.assertEquals(
                ClientManager.CalledWarmup.NO_SESSION_NO_WARMUP,
                mClientManager.getWarmupState(mSession));
    }

    @Test
    public void testInvalidSessionWarmup() {
        mClientManager.recordUidHasCalledWarmup(mUid);
        Assert.assertEquals(
                ClientManager.CalledWarmup.NO_SESSION_WARMUP,
                mClientManager.getWarmupState(mSession));
    }

    @Test
    public void testValidSessionNoWarmup() {
        mClientManager.newSession(
                mSession,
                mUid,
                mPid,
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                mEngagementSignalsHandler);
        Assert.assertEquals(
                ClientManager.CalledWarmup.SESSION_NO_WARMUP_NOT_CALLED,
                mClientManager.getWarmupState(mSession));
    }

    @Test
    public void testValidSessionOtherWarmup() {
        mClientManager.recordUidHasCalledWarmup(mUid + 1);
        mClientManager.newSession(
                mSession,
                mUid,
                mPid,
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                mEngagementSignalsHandler);
        Assert.assertEquals(
                ClientManager.CalledWarmup.SESSION_NO_WARMUP_ALREADY_CALLED,
                mClientManager.getWarmupState(mSession));
    }

    @Test
    public void testValidSessionWarmup() {
        mClientManager.recordUidHasCalledWarmup(mUid);
        mClientManager.newSession(
                mSession,
                mUid,
                mPid,
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                mEngagementSignalsHandler);
        Assert.assertEquals(
                ClientManager.CalledWarmup.SESSION_WARMUP, mClientManager.getWarmupState(mSession));
    }

    @Test
    public void testValidSessionWarmupSeveralCalls() {
        mClientManager.recordUidHasCalledWarmup(mUid);
        mClientManager.newSession(
                mSession,
                mUid,
                mPid,
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                mEngagementSignalsHandler);
        Assert.assertEquals(
                ClientManager.CalledWarmup.SESSION_WARMUP, mClientManager.getWarmupState(mSession));

        SessionHolder sessionHolder =
                SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());
        mClientManager.newSession(
                sessionHolder,
                mUid,
                mPid,
                null,
                mPostMessageHandler,
                mPostMessageServiceConnection,
                mEngagementSignalsHandler);
        Assert.assertEquals(
                ClientManager.CalledWarmup.SESSION_WARMUP,
                mClientManager.getWarmupState(sessionHolder));
    }

    @Test
    public void testPredictionOutcomeSuccess() {
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        Assert.assertEquals(
                ClientManager.PredictionStatus.GOOD,
                mClientManager.getPredictionOutcome(mSession, URL));
    }

    @Test
    public void testPredictionOutcomeNoPrediction() {
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));
        mClientManager.recordUidHasCalledWarmup(mUid);
        Assert.assertEquals(
                ClientManager.PredictionStatus.NONE,
                mClientManager.getPredictionOutcome(mSession, URL));
    }

    @Test
    public void testPredictionOutcomeBadPrediction() {
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        Assert.assertEquals(
                ClientManager.PredictionStatus.BAD,
                mClientManager.getPredictionOutcome(mSession, URL + "#fragment"));
    }

    @Test
    public void testPredictionOutcomeIgnoreFragment() {
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        mClientManager.setIgnoreFragmentsForSession(mSession, true);
        Assert.assertEquals(
                ClientManager.PredictionStatus.GOOD,
                mClientManager.getPredictionOutcome(mSession, URL + "#fragment"));
    }

    @Test
    public void testPostMessageOriginVerification() {
        final ClientManager cm = mClientManager;

        // TODO(peconn): Get rid of this anonymous class once PostMessageServiceConnection is made
        // non-abstract. Same with the other occurrences below.
        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(mSession.getToken()) {};
        Assert.assertTrue(
                cm.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        MockPostMessageHandler.create(),
                        serviceConnection,
                        mEngagementSignalsHandler));
        // Should always start with no origin.
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));

        // With no prepopulated origins, this verification should fail.
        cm.verifyAndInitializeWithPostMessageOriginForSession(
                mSession, Origin.create(URL), null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));

        // If there is a prepopulated origin, we should get a synchronous verification.
        addVerification(PACKAGE_NAME, Origin.create(URL), CustomTabsService.RELATION_USE_AS_ORIGIN);
        cm.verifyAndInitializeWithPostMessageOriginForSession(
                mSession, Origin.create(URL), null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();

        Assert.assertNotNull(cm.getPostMessageOriginForSessionForTesting(mSession));

        Uri verifiedOrigin = cm.getPostMessageOriginForSessionForTesting(mSession);
        Assert.assertEquals(IntentUtils.ANDROID_APP_REFERRER_SCHEME, verifiedOrigin.getScheme());

        // initializeWithPostMessageOriginForSession should override without checking
        // origin.
        cm.initializeWithPostMessageOriginForSession(mSession, null, null);
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));
        Assert.assertNull(cm.getPostMessageTargetOriginForSessionForTesting(mSession));
    }

    @Test
    public void testPostMessageOriginDifferentRelations() {
        final ClientManager cm = mClientManager;
        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(mSession.getToken()) {};
        Assert.assertTrue(
                cm.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        MockPostMessageHandler.create(),
                        serviceConnection,
                        mEngagementSignalsHandler));

        Origin origin = Origin.create(URL);
        when(mInstalledAppProviderWrapper.isAppInstalledAndAssociatedWithOrigin(any(), eq(origin)))
                .thenReturn(true);

        // Should always start with no origin.
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));

        // With no prepopulated origins, this verification should fail.
        cm.verifyAndInitializeWithPostMessageOriginForSession(
                mSession, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));

        // Prepopulated origins should depend on the relation used.
        addVerification(PACKAGE_NAME, origin, CustomTabsService.RELATION_HANDLE_ALL_URLS);
        // This uses CustomTabsService.RELATION_USE_AS_ORIGIN by default.
        Assert.assertFalse(cm.isFirstPartyOriginForSession(mSession, origin));

        cm.verifyAndInitializeWithPostMessageOriginForSession(
                mSession, origin, null, CustomTabsService.RELATION_HANDLE_ALL_URLS);

        //        ThreadUtils.runOnUiThreadBlocking(() -> {
        Uri verifiedOrigin = cm.getPostMessageOriginForSessionForTesting(mSession);
        Assert.assertEquals(IntentUtils.ANDROID_APP_REFERRER_SCHEME, verifiedOrigin.getScheme());
        // initializeWithPostMessageOriginForSession should override without checking
        // origin.
        cm.initializeWithPostMessageOriginForSession(mSession, null, null);
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));
        //        });
    }

    @Test
    public void testFirstLowConfidencePredictionIsNotThrottled() {
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));

        // Two low confidence in a row is OK.
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        mClientManager.registerLaunch(mSession, URL);

        // Low -> High as well.
        RequestThrottler.purgeAllEntriesForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        mClientManager.registerLaunch(mSession, URL);

        // High -> Low as well.
        RequestThrottler.purgeAllEntriesForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        mClientManager.registerLaunch(mSession, URL);
    }

    @Test
    public void testMayLaunchUrlAccounting() {
        String name = "CustomTabs.MayLaunchUrlType";
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        mPostMessageHandler,
                        mPostMessageServiceConnection,
                        mEngagementSignalsHandler));

        // No prediction;
        mClientManager.registerLaunch(mSession, URL);
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramValueCountForTesting(
                        name, ClientManager.MayLaunchUrlType.NO_MAY_LAUNCH_URL));

        // Low confidence.
        RequestThrottler.purgeAllEntriesForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        mClientManager.registerLaunch(mSession, URL);
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramValueCountForTesting(
                        name, ClientManager.MayLaunchUrlType.LOW_CONFIDENCE));

        // High confidence.
        RequestThrottler.purgeAllEntriesForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        mClientManager.registerLaunch(mSession, URL);
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramValueCountForTesting(
                        name, ClientManager.MayLaunchUrlType.HIGH_CONFIDENCE));

        // Low and High confidence.
        RequestThrottler.purgeAllEntriesForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, false));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, null, true));
        mClientManager.registerLaunch(mSession, URL);
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramValueCountForTesting(
                        name, ClientManager.MayLaunchUrlType.BOTH));

        // Low and High confidence, same call.
        RequestThrottler.purgeAllEntriesForTesting();
        UmaRecorderHolder.resetForTesting();
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(mSession, mUid, URL, true));
        mClientManager.registerLaunch(mSession, URL);
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramValueCountForTesting(
                        name, ClientManager.MayLaunchUrlType.BOTH));
    }

    @Test
    public void testPostMessageWithTargetOrigin() {
        final ClientManager cm = mClientManager;

        PostMessageServiceConnection serviceConnection =
                new PostMessageServiceConnection(mSession.getToken()) {};
        Assert.assertTrue(
                cm.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        MockPostMessageHandler.create(),
                        serviceConnection,
                        mEngagementSignalsHandler));
        // Should always start with no origin.
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));
        Assert.assertNull(cm.getPostMessageTargetOriginForSessionForTesting(mSession));

        // If there is a prepopulated origin, we should get a synchronous verification.
        addVerification(PACKAGE_NAME, Origin.create(URL), CustomTabsService.RELATION_USE_AS_ORIGIN);
        cm.verifyAndInitializeWithPostMessageOriginForSession(
                mSession,
                Origin.create(URL),
                Origin.create(URL),
                CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();

        Assert.assertEquals(
                URL, cm.getPostMessageTargetOriginForSessionForTesting(mSession).toString());

        // initializeWithPostMessageOriginForSession should override without checking
        // origin.
        cm.initializeWithPostMessageOriginForSession(mSession, null, null);
        Assert.assertNull(cm.getPostMessageOriginForSessionForTesting(mSession));
        Assert.assertNull(cm.getPostMessageTargetOriginForSessionForTesting(mSession));
    }

    private static SessionHolder.CustomTab createPendingCustomTabSession(
            Binder callbackBinder, PendingIntent sessionId) {
        Bundle extras = new Bundle();
        extras.putBinder(CustomTabsIntent.EXTRA_SESSION, callbackBinder);
        Intent intent = new Intent().putExtras(extras);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        return SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
    }

    private static SessionHolder.AuthTab createPendingAuthTabSession(
            Binder callbackBinder, PendingIntent sessionId) {
        Bundle extras = new Bundle();
        extras.putBinder(CustomTabsIntent.EXTRA_SESSION, callbackBinder);
        extras.putBoolean(AuthTabIntent.EXTRA_LAUNCH_AUTH_TAB, true);
        Intent intent = new Intent().putExtras(extras);
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        return SessionHolder.of(AuthTabSessionToken.createSessionTokenFromIntent(intent));
    }

    @Test
    public void testPendingSessionRejectsMismatchedOrCancelledCreatorUid() {
        int otherUid = mUid + 1;
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowOf(ApplicationProvider.getApplicationContext().getPackageManager()),
                "org.chromium.other",
                otherUid);

        PendingIntent sessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        1,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(mUid);

        SessionHolder.CustomTab otherCustomTabSession =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection otherConnection =
                new PostMessageServiceConnection(otherCustomTabSession.getToken()) {};
        Assert.assertFalse(mClientManager.canRegisterSession(null, mUid));
        Assert.assertFalse(mClientManager.canRegisterSession(otherCustomTabSession, otherUid));
        Assert.assertFalse(
                mClientManager.newSession(
                        otherCustomTabSession,
                        otherUid,
                        mPid,
                        null,
                        new PostMessageHandler(otherConnection),
                        otherConnection,
                        new EngagementSignalsHandler(otherCustomTabSession.getToken())));
        Assert.assertFalse(mClientManager.isSessionValid(otherCustomTabSession));

        SessionHolder.AuthTab otherAuthTabSession =
                createPendingAuthTabSession(new Binder(), sessionId);
        Assert.assertFalse(mClientManager.canRegisterSession(otherAuthTabSession, otherUid));
        Assert.assertFalse(
                mClientManager.newSession(
                        otherAuthTabSession, otherUid, mPid, null, null, null, null));
        Assert.assertFalse(mClientManager.isSessionValid(otherAuthTabSession));

        // Cancelled PendingIntents return -1 for getCreatorUid() on Android and must be rejected.
        PendingIntent cancelledSessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        2,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(cancelledSessionId).setCreatorUid(-1);
        SessionHolder.CustomTab cancelledSession =
                createPendingCustomTabSession(new Binder(), cancelledSessionId);
        PostMessageServiceConnection cancelledConnection =
                new PostMessageServiceConnection(cancelledSession.getToken()) {};
        Assert.assertFalse(mClientManager.canRegisterSession(cancelledSession, mUid));
        Assert.assertFalse(
                mClientManager.newSession(
                        cancelledSession,
                        mUid,
                        mPid,
                        null,
                        new PostMessageHandler(cancelledConnection),
                        cancelledConnection,
                        new EngagementSignalsHandler(cancelledSession.getToken())));

        SessionHolder.CustomTab ownerCustomTabSession =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection ownerConnection =
                new PostMessageServiceConnection(ownerCustomTabSession.getToken()) {};
        Assert.assertTrue(mClientManager.canRegisterSession(ownerCustomTabSession, mUid));
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerCustomTabSession,
                        mUid,
                        mPid,
                        null,
                        new PostMessageHandler(ownerConnection),
                        ownerConnection,
                        new EngagementSignalsHandler(ownerCustomTabSession.getToken())));
        Assert.assertTrue(mClientManager.verifySessionCaller(ownerCustomTabSession, mUid));
        Assert.assertFalse(mClientManager.verifySessionCaller(ownerCustomTabSession, otherUid));
    }

    @Test
    public void testPendingSessionCallbackUpdateRequiresMatchingUid() throws Exception {
        int otherUid = mUid + 1;
        OriginVerifierUnitTestSupport.registerPackageWithSignature(
                shadowOf(ApplicationProvider.getApplicationContext().getPackageManager()),
                "org.chromium.other",
                otherUid);

        PendingIntent sessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        3,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(mUid);

        Binder ownerBinder1 = new Binder();
        SessionHolder.CustomTab ownerSession1 =
                createPendingCustomTabSession(ownerBinder1, sessionId);
        boolean[] ownerConnection1CleanedUp = new boolean[1];
        PostMessageServiceConnection ownerConnection1 =
                new PostMessageServiceConnection(ownerSession1.getToken()) {
                    @Override
                    public void cleanup(Context context) {
                        ownerConnection1CleanedUp[0] = true;
                        super.cleanup(context);
                    }
                };
        PostMessageHandler ownerHandler1 = new PostMessageHandler(ownerConnection1);
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerSession1,
                        mUid,
                        mPid,
                        null,
                        ownerHandler1,
                        ownerConnection1,
                        new EngagementSignalsHandler(ownerSession1.getToken())));
        var initialCallback = mClientManager.getCallbackForSession(ownerSession1);
        Assert.assertNotNull(initialCallback);
        Assert.assertEquals(mPid, mClientManager.getClientPidForSession(ownerSession1));

        // A different UID attempting to attach with an equal session ID must be rejected without
        // overwriting the existing callback or session owner.
        Binder otherBinder = new Binder();
        SessionHolder.CustomTab otherSession =
                createPendingCustomTabSession(otherBinder, sessionId);
        PostMessageServiceConnection otherConnection =
                new PostMessageServiceConnection(otherSession.getToken()) {};
        Assert.assertFalse(mClientManager.canRegisterSession(otherSession, otherUid));
        Assert.assertFalse(
                mClientManager.newSession(
                        otherSession,
                        otherUid,
                        mPid + 99,
                        null,
                        new PostMessageHandler(otherConnection),
                        otherConnection,
                        new EngagementSignalsHandler(otherSession.getToken())));
        Assert.assertEquals(mUid, mClientManager.getClientUidForSession(ownerSession1));
        Assert.assertEquals(mPid, mClientManager.getClientPidForSession(ownerSession1));
        Assert.assertSame(initialCallback, mClientManager.getCallbackForSession(ownerSession1));
        Assert.assertFalse(mClientManager.isActiveCallbackForSession(otherSession));
        Assert.assertTrue(mClientManager.isActiveCallbackForSession(ownerSession1));

        // Re-attaching from the same owner UID updates the active callback Binder, client PID, and
        // PostMessageServiceConnection while cleaning up the previous connection.
        int reattachedPid = mPid + 10;
        Binder ownerBinder2 = new Binder();
        SessionHolder.CustomTab ownerSession2 =
                createPendingCustomTabSession(ownerBinder2, sessionId);
        boolean[] ownerConnection2Bound = new boolean[1];
        boolean[] ownerConnection2CleanedUp = new boolean[1];
        PostMessageServiceConnection ownerConnection2 =
                new PostMessageServiceConnection(ownerSession2.getToken()) {
                    @Override
                    public boolean bindSessionToPostMessageService(Context appContext) {
                        ownerConnection2Bound[0] = true;
                        return true;
                    }

                    @Override
                    public void cleanup(Context context) {
                        ownerConnection2CleanedUp[0] = true;
                        super.cleanup(context);
                    }
                };
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerSession2,
                        mUid,
                        reattachedPid,
                        null,
                        new PostMessageHandler(ownerConnection2),
                        ownerConnection2,
                        new EngagementSignalsHandler(ownerSession2.getToken())));
        Assert.assertNotSame(initialCallback, mClientManager.getCallbackForSession(ownerSession2));
        Assert.assertEquals(reattachedPid, mClientManager.getClientPidForSession(ownerSession2));
        Assert.assertTrue(ownerConnection1CleanedUp[0]);
        Assert.assertSame(
                ownerConnection2, mClientManager.getServiceConnectionForTesting(ownerSession2));
        Assert.assertSame(ownerConnection2, ownerHandler1.getPostMessageBackendForTesting());
        Assert.assertTrue(mClientManager.bindToPostMessageServiceForSession(ownerSession2));
        Assert.assertTrue(ownerConnection2Bound[0]);

        // Re-attaching replaces the map key so uidToSessions() exposes the latest token.
        List<SessionHolder> ownerSessions = mClientManager.uidToSessions(mUid);
        Assert.assertEquals(1, ownerSessions.size());
        Assert.assertSame(ownerSession2, ownerSessions.get(0));

        // Superseded callback Binder (ownerSession1) is rejected on session-scoped checks, while
        // the newly attached callback Binder (ownerSession2) succeeds.
        Assert.assertFalse(mClientManager.isActiveCallbackForSession(ownerSession1));
        Assert.assertTrue(mClientManager.isActiveCallbackForSession(ownerSession2));
        Assert.assertFalse(mClientManager.verifySessionCaller(ownerSession1, mUid));
        Assert.assertTrue(mClientManager.verifySessionCaller(ownerSession2, mUid));
        Assert.assertFalse(mClientManager.verifyRegisteredSessionCaller(ownerSession1, mUid));
        Assert.assertTrue(mClientManager.verifyRegisteredSessionCaller(ownerSession2, mUid));
        Assert.assertFalse(mClientManager.canCallerAccessActiveSession(ownerSession1, mUid));
        Assert.assertTrue(mClientManager.canCallerAccessActiveSession(ownerSession2, mUid));
        Assert.assertFalse(
                mClientManager.updateStatsAndReturnWhetherAllowed(ownerSession1, mUid, URL, false));
        Assert.assertTrue(
                mClientManager.updateStatsAndReturnWhetherAllowed(ownerSession2, mUid, URL, false));
        Assert.assertEquals(
                CustomTabsService.RESULT_FAILURE_DISALLOWED,
                mClientManager.postMessage(ownerSession1, mUid, "msg"));

        // Re-attaching from a background Binder thread defers cleanup of the previous
        // PostMessageServiceConnection to the UI thread, and cleanupAll() clears the re-attached
        // session using the updated map key.
        SessionHolder.CustomTab ownerSession3 =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection ownerConnection3 =
                new PostMessageServiceConnection(ownerSession3.getToken()) {};
        boolean[] reattachResult = new boolean[1];
        Thread binderThread =
                new Thread(
                        () ->
                                reattachResult[0] =
                                        mClientManager.newSession(
                                                ownerSession3,
                                                mUid,
                                                reattachedPid + 1,
                                                null,
                                                new PostMessageHandler(ownerConnection3),
                                                ownerConnection3,
                                                new EngagementSignalsHandler(
                                                        ownerSession3.getToken())));
        binderThread.start();
        binderThread.join();
        Assert.assertTrue(reattachResult[0]);
        Assert.assertFalse(ownerConnection2CleanedUp[0]);
        shadowOf(getMainLooper()).idle();
        Assert.assertTrue(ownerConnection2CleanedUp[0]);

        // Cleanup from a non-matching callback Binder leaves the active callback intact, while
        // cleanupAll() clears the active callback via the replaced key.
        Assert.assertFalse(mClientManager.cleanupSession(otherSession));
        Assert.assertNotNull(mClientManager.getCallbackForSession(ownerSession3));
        Assert.assertFalse(mClientManager.cleanupSession(ownerSession2));
        Assert.assertNotNull(mClientManager.getCallbackForSession(ownerSession3));
        mClientManager.cleanupAll();
        Assert.assertNull(mClientManager.getCallbackForSession(ownerSession3));
        Assert.assertFalse(mClientManager.verifySessionCaller(ownerSession3, mUid));
    }

    @Test
    public void testPendingAuthTabSessionCleanupRequiresActiveCallbackBinder() {
        PendingIntent sessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        4,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(mUid);

        SessionHolder.AuthTab authTabSession1 =
                createPendingAuthTabSession(new Binder(), sessionId);
        SessionHolder.AuthTab authTabSession2 =
                createPendingAuthTabSession(new Binder(), sessionId);
        Assert.assertTrue(
                mClientManager.newSession(authTabSession1, mUid, mPid, null, null, null, null));
        Assert.assertNotNull(mClientManager.getCallbackForSession(authTabSession1));

        // Non-matching callback Binder does not clear the active AuthTab callback.
        Assert.assertFalse(mClientManager.cleanupSession(authTabSession2));
        Assert.assertNotNull(mClientManager.getCallbackForSession(authTabSession1));

        // Matching callback Binder clears the active AuthTab callback.
        Assert.assertTrue(mClientManager.cleanupSession(authTabSession1));
        Assert.assertNull(mClientManager.getCallbackForSession(authTabSession1));
    }

    @Test
    public void testSameCallbackBinderNewSessionPreservesPostMessageConnection() {
        Origin origin = Origin.create(URL);
        addVerification(PACKAGE_NAME, origin, CustomTabsService.RELATION_USE_AS_ORIGIN);

        // 1. Binder-only session: calling newSession again with the same token/IBinder preserves
        // the existing PostMessageServiceConnection and verified postMessage origin.
        boolean[] binderOnlyCleanedUp = new boolean[1];
        PostMessageServiceConnection binderOnlyConn1 =
                new PostMessageServiceConnection(mSession.getToken()) {
                    @Override
                    public void cleanup(Context context) {
                        binderOnlyCleanedUp[0] = true;
                        super.cleanup(context);
                    }
                };
        PostMessageHandler binderOnlyHandler1 = new PostMessageHandler(binderOnlyConn1);
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        binderOnlyHandler1,
                        binderOnlyConn1,
                        mEngagementSignalsHandler));
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                mSession, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Assert.assertNotNull(mClientManager.getPostMessageOriginForSessionForTesting(mSession));

        PostMessageServiceConnection binderOnlyConn2 =
                new PostMessageServiceConnection(mSession.getToken()) {};
        Assert.assertTrue(
                mClientManager.newSession(
                        mSession,
                        mUid,
                        mPid,
                        null,
                        new PostMessageHandler(binderOnlyConn2),
                        binderOnlyConn2,
                        new EngagementSignalsHandler(mSession.getToken())));
        Assert.assertFalse(binderOnlyCleanedUp[0]);
        Assert.assertSame(binderOnlyConn1, mClientManager.getServiceConnectionForTesting(mSession));
        Assert.assertSame(binderOnlyConn1, binderOnlyHandler1.getPostMessageBackendForTesting());
        Assert.assertNotNull(mClientManager.getPostMessageOriginForSessionForTesting(mSession));

        // 2. PendingSession: calling newSession again with the same callback IBinder similarly
        // preserves the existing PostMessageServiceConnection and verified postMessage origin.
        PendingIntent sessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        5,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(mUid);
        Binder sharedBinder = new Binder();
        SessionHolder.CustomTab pendingSession1 =
                createPendingCustomTabSession(sharedBinder, sessionId);
        SessionHolder.CustomTab pendingSessionSameBinder =
                createPendingCustomTabSession(sharedBinder, sessionId);

        boolean[] pendingCleanedUp = new boolean[1];
        PostMessageServiceConnection pendingConn1 =
                new PostMessageServiceConnection(pendingSession1.getToken()) {
                    @Override
                    public void cleanup(Context context) {
                        pendingCleanedUp[0] = true;
                        super.cleanup(context);
                    }
                };
        PostMessageHandler pendingHandler1 = new PostMessageHandler(pendingConn1);
        Assert.assertTrue(
                mClientManager.newSession(
                        pendingSession1,
                        mUid,
                        mPid,
                        null,
                        pendingHandler1,
                        pendingConn1,
                        new EngagementSignalsHandler(pendingSession1.getToken())));
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                pendingSession1, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Assert.assertNotNull(
                mClientManager.getPostMessageOriginForSessionForTesting(pendingSession1));

        PostMessageServiceConnection pendingConn2 =
                new PostMessageServiceConnection(pendingSessionSameBinder.getToken()) {};
        Assert.assertTrue(
                mClientManager.newSession(
                        pendingSessionSameBinder,
                        mUid,
                        mPid,
                        null,
                        new PostMessageHandler(pendingConn2),
                        pendingConn2,
                        new EngagementSignalsHandler(pendingSessionSameBinder.getToken())));
        Assert.assertFalse(pendingCleanedUp[0]);
        Assert.assertSame(
                pendingConn1, mClientManager.getServiceConnectionForTesting(pendingSession1));
        Assert.assertSame(pendingConn1, pendingHandler1.getPostMessageBackendForTesting());
        Assert.assertNotNull(
                mClientManager.getPostMessageOriginForSessionForTesting(pendingSession1));
    }

    @Test
    public void testOriginVerifierCleanedUpAndStaleCallbackIgnoredOnDisconnectOrReattach() {
        Origin origin = Origin.create(URL);
        ChromeOriginVerifier mockVerifier = Mockito.mock(ChromeOriginVerifier.class);
        ChromeOriginVerifierFactory.setInstanceForTesting(mockVerifier);

        PendingIntent sessionId =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        6,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        shadowOf(sessionId).setCreatorUid(mUid);

        SessionHolder.CustomTab ownerSession1 =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection conn1 =
                new PostMessageServiceConnection(ownerSession1.getToken()) {};
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerSession1,
                        mUid,
                        mPid,
                        null,
                        new PostMessageHandler(conn1),
                        conn1,
                        new EngagementSignalsHandler(ownerSession1.getToken())));

        ArgumentCaptor<OriginVerifier.OriginVerificationListener> listenerCaptor =
                ArgumentCaptor.forClass(OriginVerifier.OriginVerificationListener.class);
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                ownerSession1, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Mockito.verify(mockVerifier).start(listenerCaptor.capture(), eq(origin));
        OriginVerifier.OriginVerificationListener staleDisconnectedListener =
                listenerCaptor.getValue();

        // Disconnecting cleans up originVerifier and ignores the in-flight verification result.
        Assert.assertTrue(mClientManager.cleanupSession(ownerSession1));
        Mockito.verify(mockVerifier, Mockito.times(1)).cleanUp();
        staleDisconnectedListener.onOriginVerified(PACKAGE_NAME, origin, true, TriState.TRUE);
        Assert.assertNull(mClientManager.getPostMessageOriginForSessionForTesting(ownerSession1));

        // Re-attaching while another verification is in flight cleans up originVerifier and
        // prevents the superseded callback's verification from binding onto the new callback.
        SessionHolder.CustomTab ownerSession2 =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection conn2 =
                new PostMessageServiceConnection(ownerSession2.getToken()) {};
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerSession2,
                        mUid,
                        mPid + 1,
                        null,
                        new PostMessageHandler(conn2),
                        conn2,
                        new EngagementSignalsHandler(ownerSession2.getToken())));
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                ownerSession2, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Mockito.verify(mockVerifier, Mockito.times(2)).start(listenerCaptor.capture(), eq(origin));
        OriginVerifier.OriginVerificationListener staleSupersededListener =
                listenerCaptor.getValue();

        SessionHolder.CustomTab ownerSession3 =
                createPendingCustomTabSession(new Binder(), sessionId);
        PostMessageServiceConnection conn3 =
                new PostMessageServiceConnection(ownerSession3.getToken()) {};
        Assert.assertTrue(
                mClientManager.newSession(
                        ownerSession3,
                        mUid,
                        mPid + 2,
                        null,
                        new PostMessageHandler(conn3),
                        conn3,
                        new EngagementSignalsHandler(ownerSession3.getToken())));
        Mockito.verify(mockVerifier, Mockito.times(2)).cleanUp();

        staleSupersededListener.onOriginVerified(PACKAGE_NAME, origin, true, TriState.TRUE);
        Assert.assertNull(mClientManager.getPostMessageOriginForSessionForTesting(ownerSession3));

        // Verification started by the currently active callback (ownerSession3) still succeeds.
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                ownerSession3, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        shadowOf(getMainLooper()).idle();
        Mockito.verify(mockVerifier, Mockito.times(3)).start(listenerCaptor.capture(), eq(origin));
        listenerCaptor.getValue().onOriginVerified(PACKAGE_NAME, origin, true, TriState.TRUE);
        Assert.assertNotNull(
                mClientManager.getPostMessageOriginForSessionForTesting(ownerSession3));

        // Disconnecting while browser initialization is still pending aborts before start() and
        // cleans up the deferred verifier.
        ChromeOriginVerifier mockDeferredVerifier = Mockito.mock(ChromeOriginVerifier.class);
        ChromeOriginVerifierFactory.setInstanceForTesting(mockDeferredVerifier);
        List<Runnable> pendingBrowserInit = new ArrayList<>();
        Mockito.doAnswer(
                        args -> {
                            pendingBrowserInit.add(args.getArgument(0));
                            return null;
                        })
                .when(mChromeBrowserInitializer)
                .runNowOrAfterFullBrowserStarted(Mockito.any());
        mClientManager.verifyAndInitializeWithPostMessageOriginForSession(
                ownerSession3, origin, null, CustomTabsService.RELATION_USE_AS_ORIGIN);
        Assert.assertEquals(1, pendingBrowserInit.size());
        Assert.assertTrue(mClientManager.cleanupSession(ownerSession3));
        pendingBrowserInit.get(0).run();
        shadowOf(getMainLooper()).idle();
        Mockito.verify(mockDeferredVerifier, Mockito.never()).start(any(), any());
        Mockito.verify(mockDeferredVerifier, Mockito.times(2)).cleanUp();
    }
}
