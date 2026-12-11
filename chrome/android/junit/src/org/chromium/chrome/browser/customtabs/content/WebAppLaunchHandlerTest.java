// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static android.content.Intent.FLAG_ACTIVITY_MULTIPLE_TASK;
import static android.content.Intent.FLAG_ACTIVITY_NEW_TASK;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.ComponentCaller;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PathPermission;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.PatternMatcher;
import android.os.Process;
import android.text.TextUtils;

import androidx.annotation.Nullable;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.FileHandlingData;
import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.browser.trusted.sharing.ShareData;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Promise;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ShortcutHelper;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappIcon;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier;
import org.chromium.chrome.browser.browserservices.ui.controller.Verifier;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.webapps.WebApkDistributor;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.Consumer;

/** Tests for {@link WebAppLaunchHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebAppLaunchHandlerTest {
    // Robolectric does not shadow ContextImpl#checkUriPermission(Uri, int, int, int), and
    // Activity#attach initializes mInitialCaller to a non-null ComponentCaller with uid 0.
    private static class TestActivity extends Activity {
        private final Map<Uri, Integer> mGrantedUriModes = new HashMap<>();
        private final Map<Uri, Integer> mGrantedFullUriModes = new HashMap<>();
        private final Set<Uri> mSelfGrantedReadUris = new HashSet<>();
        private final Set<Uri> mSelfThrowingUris = new HashSet<>();
        private boolean mAllowSelfUriChecks;
        private @Nullable Integer mExpectedPid;
        private int mExpectedUid = -1;
        private @Nullable ComponentCaller mCaller;

        void setAllowSelfUriChecks(boolean allow) {
            mAllowSelfUriChecks = allow;
        }

        void grantSelfReadUriPermission(Uri uri) {
            mSelfGrantedReadUris.add(uri);
        }

        void throwOnSelfUriCheck(Uri uri) {
            mSelfThrowingUris.add(uri);
        }

        void setUriPermission(Uri uri, int grantedModeFlags) {
            mGrantedUriModes.put(uri, grantedModeFlags);
        }

        void setFullUriPermission(Uri uri, int grantedModeFlags) {
            mGrantedFullUriModes.put(uri, grantedModeFlags);
        }

        void denyUriPermission(Uri uri) {
            mGrantedUriModes.put(uri, /* grantedModeFlags= */ 0);
        }

        @Override
        public int checkUriPermission(Uri uri, int pid, int uid, int modeFlags) {
            if (modeFlags == 0) {
                return PackageManager.PERMISSION_DENIED;
            }
            if (mAllowSelfUriChecks && pid == Process.myPid() && uid == Process.myUid()) {
                if (mSelfThrowingUris.contains(uri)) {
                    throw new SecurityException("Simulated self check failure");
                }
                return modeFlags == Intent.FLAG_GRANT_READ_URI_PERMISSION
                                && mSelfGrantedReadUris.contains(uri)
                        ? PackageManager.PERMISSION_GRANTED
                        : PackageManager.PERMISSION_DENIED;
            }
            if (mExpectedPid != null && pid != mExpectedPid) {
                return PackageManager.PERMISSION_DENIED;
            }
            if (mExpectedUid != -1 && uid != mExpectedUid) {
                return PackageManager.PERMISSION_DENIED;
            }
            Integer grantedModes = mGrantedUriModes.get(uri);
            if (grantedModes == null) {
                return PackageManager.PERMISSION_GRANTED;
            }
            return (grantedModes & modeFlags) == modeFlags
                    ? PackageManager.PERMISSION_GRANTED
                    : PackageManager.PERMISSION_DENIED;
        }

        @Override
        public int checkContentUriPermissionFull(Uri uri, int pid, int uid, int modeFlags) {
            if (modeFlags == 0) {
                return PackageManager.PERMISSION_DENIED;
            }
            if (mExpectedPid != null && pid != mExpectedPid) {
                return PackageManager.PERMISSION_DENIED;
            }
            if (mExpectedUid != -1 && uid != mExpectedUid) {
                return PackageManager.PERMISSION_DENIED;
            }
            Integer grantedFullModes = mGrantedFullUriModes.get(uri);
            if (grantedFullModes != null) {
                return (grantedFullModes & modeFlags) == modeFlags
                        ? PackageManager.PERMISSION_GRANTED
                        : PackageManager.PERMISSION_DENIED;
            }
            return checkUriPermission(uri, pid, uid, modeFlags);
        }

        @Override
        public @Nullable ComponentCaller getInitialCaller() {
            return mCaller;
        }

        @Override
        public @Nullable ComponentCaller getCurrentCaller() {
            return mCaller;
        }
    }

    static final int WRONG_CLIENT_MODE = 65;

    public static final String INITIAL_URL = JUnitTestGURLs.INITIAL_URL.getSpec();
    public static final String OTHER_URL = JUnitTestGURLs.EXAMPLE_URL.getSpec();
    public static final String CONTENT_URI = "content://com.a.b.c/a";
    public static final String TEST_PACKAGE_NAME = "com.test";

    @Rule public MockitoRule mockitoRule = MockitoJUnit.rule();
    @Mock MockWebContents mWebContentsMock;
    @Mock CustomTabActivityNavigationController mNavigationControllerMock;
    @Mock Verifier mVerifierMock;
    @Mock CurrentPageVerifier mCurrentPageVerifierMock;
    @Mock WebAppLaunchHandler.Natives mWebAppLaunchHandlerJniMock;
    @Mock CustomTabsConnection mCustomTabsConnectionMock;
    @Mock CustomTabActivityTabProvider mTabProviderMock;

    private final SessionHolder.CustomTab mSessionHolder =
            SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());
    private TestActivity mActivity;
    private FileHandlingData mFileHandlingData;
    private String[] mExpectedFileList = new String[0];
    private boolean[] mExpectedCanWriteList = new boolean[0];

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        WebAppLaunchHandlerJni.setInstanceForTesting(mWebAppLaunchHandlerJniMock);
        CustomTabsConnection.setInstanceForTesting(mCustomTabsConnectionMock);

        when(mVerifierMock.verify(any())).thenReturn(Promise.fulfilled(true));
        when(mVerifierMock.wasPreviouslyVerified(any())).thenReturn(true);
        when(mVerifierMock.getVerifiedScope(any()))
                .thenAnswer(
                        invocation -> {
                            String url = invocation.getArgument(0);
                            Origin origin = Origin.create(url);
                            return origin != null ? origin.toString() : url;
                        });
        when(mCurrentPageVerifierMock.getState())
                .thenReturn(
                        new CurrentPageVerifier.VerificationState(
                                Origin.createOrThrow(INITIAL_URL).toString(),
                                INITIAL_URL,
                                CurrentPageVerifier.VerificationStatus.SUCCESS));

        when(mCustomTabsConnectionMock.getClientUidForSession(any())).thenReturn(12345);
        when(mCustomTabsConnectionMock.getClientPidForSession(any())).thenReturn(67890);
        when(mWebContentsMock.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.INITIAL_URL);
        when(mTabProviderMock.getInitialTabCreationMode()).thenReturn(TabCreationMode.DEFAULT);
        when(mTabProviderMock.getSpeculatedUrl()).thenReturn(null);

        // Mock PackageManager to resolve our test providers
        Context context = ContextUtils.getApplicationContext();
        PackageManager pm = context.getPackageManager();
        String packageName = context.getPackageName();

        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = packageName;
        packageInfo.applicationInfo = new ApplicationInfo(context.getApplicationInfo());

        ProviderInfo fileProvider = new ProviderInfo();
        fileProvider.packageName = packageName;
        fileProvider.authority = packageName + ".FileProvider";

        ProviderInfo exactProvider = new ProviderInfo();
        exactProvider.packageName = packageName;
        exactProvider.authority = packageName;

        packageInfo.providers = new ProviderInfo[] {fileProvider, exactProvider};
        shadowOf(pm).installPackage(packageInfo);
    }

    @After
    public void tearDown() {
        WebAppLaunchHandler.clearVerifiedDataForTesting();
    }

    @Test
    public void getClientMode() {
        int clientMode =
                WebAppLaunchHandler.getClientMode(LaunchHandlerClientMode.NAVIGATE_EXISTING);
        Assert.assertEquals(LaunchHandlerClientMode.NAVIGATE_EXISTING, clientMode);

        clientMode = WebAppLaunchHandler.getClientMode(LaunchHandlerClientMode.FOCUS_EXISTING);
        Assert.assertEquals(LaunchHandlerClientMode.FOCUS_EXISTING, clientMode);

        clientMode = WebAppLaunchHandler.getClientMode(LaunchHandlerClientMode.NAVIGATE_NEW);
        Assert.assertEquals(LaunchHandlerClientMode.NAVIGATE_NEW, clientMode);

        clientMode = WebAppLaunchHandler.getClientMode(LaunchHandlerClientMode.AUTO);
        Assert.assertEquals(LaunchHandlerClientMode.NAVIGATE_EXISTING, clientMode);

        clientMode = WebAppLaunchHandler.getClientMode(WRONG_CLIENT_MODE);
        Assert.assertEquals(LaunchHandlerClientMode.NAVIGATE_EXISTING, clientMode);
    }

    private WebAppLaunchHandler createWebAppLaunchHandler() {
        return WebAppLaunchHandler.create(
                mVerifierMock,
                mCurrentPageVerifierMock,
                mNavigationControllerMock,
                mWebContentsMock,
                mActivity,
                mTabProviderMock);
    }

    private CustomTabIntentDataProvider createIntentDataProvider(
            @LaunchHandlerClientMode.ClientMode int clientMode, String url) {
        return createIntentDataProvider(clientMode, url, null, false);
    }

    private CustomTabIntentDataProvider createIntentDataProvider(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            @Nullable Intent intent,
            boolean isTrusted) {
        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getLaunchHandlerClientMode()).thenReturn(clientMode);
        when(dataProvider.getUrlToLoad()).thenReturn(url);
        when(dataProvider.getClientPackageName()).thenReturn(TEST_PACKAGE_NAME);
        when(dataProvider.getFileHandlingData()).thenReturn(mFileHandlingData);
        when(dataProvider.getSession()).thenReturn(mSessionHolder);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.isTrustedIntent()).thenReturn(isTrusted);
        return dataProvider;
    }

    private void doTestHandleIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            boolean expectedLoadUrl,
            boolean expectedNotifyQueue) {
        doTestHandleIntent(
                clientMode,
                url,
                expectedLoadUrl,
                expectedNotifyQueue,
                true,
                /* hasSpeculativeNavigation= */ false);
    }

    private void doTestHandleIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            boolean expectedLoadUrl,
            boolean expectedNotifyQueue,
            boolean expectedVerificationSuccess) {
        doTestHandleIntent(
                clientMode,
                url,
                expectedLoadUrl,
                expectedNotifyQueue,
                expectedVerificationSuccess,
                /* hasSpeculativeNavigation= */ false);
    }

    private void doTestHandleIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            boolean expectedLoadUrl,
            boolean expectedNotifyQueue,
            boolean expectedVerificationSuccess,
            boolean hasSpeculativeNavigation) {
        doTestHandleIntent(
                clientMode,
                url,
                expectedLoadUrl,
                expectedNotifyQueue,
                expectedVerificationSuccess,
                hasSpeculativeNavigation,
                null);
    }

    private void doTestHandleIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            boolean expectedLoadUrl,
            boolean expectedNotifyQueue,
            boolean expectedVerificationSuccess,
            boolean hasSpeculativeNavigation,
            @Nullable Intent intent) {
        doTestHandleIntent(
                clientMode,
                url,
                expectedLoadUrl,
                expectedNotifyQueue,
                expectedVerificationSuccess,
                hasSpeculativeNavigation,
                intent,
                /* isTrusted= */ false);
    }

    private void doTestHandleIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            String url,
            boolean expectedLoadUrl,
            boolean expectedNotifyQueue,
            boolean expectedVerificationSuccess,
            boolean hasSpeculativeNavigation,
            @Nullable Intent intent,
            boolean isTrusted) {
        clearInvocations(mWebAppLaunchHandlerJniMock, mNavigationControllerMock);
        if (hasSpeculativeNavigation) {
            when(mTabProviderMock.getInitialTabCreationMode()).thenReturn(TabCreationMode.HIDDEN);
            when(mTabProviderMock.getSpeculatedUrl()).thenReturn(url);
        } else {
            when(mTabProviderMock.getInitialTabCreationMode()).thenReturn(TabCreationMode.DEFAULT);
            when(mTabProviderMock.getSpeculatedUrl()).thenReturn(null);
        }
        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();

        CustomTabIntentDataProvider dataProvider =
                createIntentDataProvider(clientMode, url, intent, isTrusted);

        if (Objects.equals(url, INITIAL_URL)) {
            launchHandler.handleInitialIntent(dataProvider);
        } else {
            launchHandler.handleNewIntent(dataProvider);
        }

        RobolectricUtil.runAllBackgroundAndUi();

        if (expectedLoadUrl) {
            verify(mNavigationControllerMock, times(1))
                    .navigate(argThat(params -> url.equals(params.getUrl())), any());
        } else {
            verifyNoInteractions(mNavigationControllerMock);
        }

        String expectedScope = ShortcutHelper.getScopeFromUrl(url);
        if (TextUtils.isEmpty(expectedScope)) {
            expectedScope = Uri.parse(url).buildUpon().path("").clearQuery().build().toString();
        }

        if (expectedNotifyQueue) {
            boolean expectedWaitNavigation = Objects.equals(url, INITIAL_URL) || expectedLoadUrl;
            if (expectedWaitNavigation) {
                verify(mWebAppLaunchHandlerJniMock, times(1))
                        .prepareForLaunch(
                                any(),
                                anyLong(),
                                eq(url),
                                eq(TEST_PACKAGE_NAME),
                                eq(mExpectedFileList),
                                eq(mExpectedCanWriteList),
                                eq(expectedScope),
                                eq(hasSpeculativeNavigation));
                verify(mWebAppLaunchHandlerJniMock, times(1))
                        .onLaunchVerified(any(), anyLong(), eq(expectedVerificationSuccess));
                verify(mWebAppLaunchHandlerJniMock, never())
                        .enqueueNonNavigating(any(), any(), any(), any(), any(), any());
            } else {
                verify(mWebAppLaunchHandlerJniMock, times(1))
                        .enqueueNonNavigating(
                                any(),
                                eq(url),
                                eq(TEST_PACKAGE_NAME),
                                eq(mExpectedFileList),
                                eq(mExpectedCanWriteList),
                                eq(expectedScope));
                verify(mWebAppLaunchHandlerJniMock, never())
                        .prepareForLaunch(
                                any(), anyLong(), any(), any(), any(), any(), any(), anyBoolean());
                verify(mWebAppLaunchHandlerJniMock, never())
                        .onLaunchVerified(any(), anyLong(), anyBoolean());
            }
        } else {
            verifyNoInteractions(mWebAppLaunchHandlerJniMock);
        }
    }

    @Test
    public void navigateExisting() {
        doTestHandleIntent(
                LaunchHandlerClientMode.NAVIGATE_EXISTING,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.NAVIGATE_EXISTING,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void focusExisting() {
        doTestHandleIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void focusExisting_inScopeVerified_enqueuesNonNavigating() {
        String committedUrl = "https://initial.com/app/index.html";
        String targetUrl = "https://initial.com/app/open?item=1";
        when(mWebContentsMock.getLastCommittedUrl()).thenReturn(new GURL(committedUrl));
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI)));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};

        doTestHandleIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING,
                targetUrl,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        verify(mVerifierMock, times(1)).wasPreviouslyVerified(eq(committedUrl));
        verify(mVerifierMock, times(1)).wasPreviouslyVerified(eq(targetUrl));
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void focusExisting_verifiedScopeMismatch_navigatesAndVerifiesTarget() {
        String committedUrl = "https://www.example.com/app/index.html";
        String targetUrl = "https://www.example.com/app/open?item=1";
        when(mWebContentsMock.getLastCommittedUrl()).thenReturn(new GURL(committedUrl));
        // CurrentPageVerifier state still reflects INITIAL_URL's origin instead of committedUrl.
        when(mCurrentPageVerifierMock.getState())
                .thenReturn(
                        new CurrentPageVerifier.VerificationState(
                                Origin.createOrThrow(INITIAL_URL).toString(),
                                INITIAL_URL,
                                CurrentPageVerifier.VerificationStatus.SUCCESS));
        when(mVerifierMock.verify(targetUrl)).thenReturn(Promise.fulfilled(false));
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI)));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(
                createIntentDataProvider(LaunchHandlerClientMode.FOCUS_EXISTING, targetUrl));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mWebAppLaunchHandlerJniMock, never())
                .enqueueNonNavigating(any(), any(), any(), any(), any(), any());
        verify(mVerifierMock, times(1)).verify(eq(targetUrl));
        verify(mWebAppLaunchHandlerJniMock, times(1))
                .prepareForLaunch(
                        any(),
                        anyLong(),
                        eq(targetUrl),
                        eq(TEST_PACKAGE_NAME),
                        eq(mExpectedFileList),
                        eq(mExpectedCanWriteList),
                        eq("https://www.example.com/app/"),
                        eq(false));
        verify(mWebAppLaunchHandlerJniMock, times(1)).onLaunchVerified(any(), anyLong(), eq(false));
        verify(mNavigationControllerMock, times(1)).navigate(any(), any());
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void focusExisting_unverifiedCommittedOrigin_navigatesAndVerifiesTarget() {
        String committedUrl = "https://www.example.com/app/index.html";
        String targetUrl = "https://www.example.com/app/open?item=1";
        when(mWebContentsMock.getLastCommittedUrl()).thenReturn(new GURL(committedUrl));
        when(mCurrentPageVerifierMock.getState())
                .thenReturn(
                        new CurrentPageVerifier.VerificationState(
                                Origin.createOrThrow(committedUrl).toString(),
                                committedUrl,
                                CurrentPageVerifier.VerificationStatus.SUCCESS));
        when(mVerifierMock.wasPreviouslyVerified(committedUrl)).thenReturn(false);
        when(mVerifierMock.verify(targetUrl)).thenReturn(Promise.fulfilled(false));

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(
                createIntentDataProvider(LaunchHandlerClientMode.FOCUS_EXISTING, targetUrl));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mWebAppLaunchHandlerJniMock, never())
                .enqueueNonNavigating(any(), any(), any(), any(), any(), any());
        verify(mVerifierMock, times(1)).verify(eq(targetUrl));
        verify(mWebAppLaunchHandlerJniMock, times(1)).onLaunchVerified(any(), anyLong(), eq(false));
        verify(mNavigationControllerMock, times(1)).navigate(any(), any());
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void focusExisting_nonHttpCommittedUrl_navigatesInsteadOfReusing() {
        String targetUrl = "https://initial.com/app/open?item=1";
        when(mWebContentsMock.getLastCommittedUrl()).thenReturn(new GURL("about:blank"));

        doTestHandleIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING,
                targetUrl,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
        verify(mWebAppLaunchHandlerJniMock, never())
                .enqueueNonNavigating(any(), any(), any(), any(), any(), any());
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void navigateExisting_nonHttpTargetUrl_skipsLaunchQueue() {
        String targetUrl = "about:blank";

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(
                createIntentDataProvider(LaunchHandlerClientMode.NAVIGATE_EXISTING, targetUrl));
        RobolectricUtil.runAllBackgroundAndUi();

        verifyNoInteractions(mWebAppLaunchHandlerJniMock);
        verifyNoInteractions(mVerifierMock);
        verify(mWebContentsMock, never()).getLastCommittedUrl();
        verify(mNavigationControllerMock, times(1)).navigate(any(), any());
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void focusExisting_emptyTargetUrl_doesNotEnqueue() {
        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(
                createIntentDataProvider(LaunchHandlerClientMode.FOCUS_EXISTING, ""));
        RobolectricUtil.runAllBackgroundAndUi();

        verifyNoInteractions(mWebAppLaunchHandlerJniMock);
        verifyNoInteractions(mNavigationControllerMock);
        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void navigateExisting_canonicalizesTargetUrlForVerification() {
        String rawUrl = "HTTPS://WWW.EXAMPLE.COM:443/app/open";
        String canonicalUrl = "https://www.example.com/app/open";

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(
                createIntentDataProvider(LaunchHandlerClientMode.NAVIGATE_EXISTING, rawUrl));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mVerifierMock, times(1)).verify(eq(canonicalUrl));
        verify(mWebAppLaunchHandlerJniMock, times(1))
                .prepareForLaunch(
                        any(),
                        anyLong(),
                        eq(canonicalUrl),
                        eq(TEST_PACKAGE_NAME),
                        eq(mExpectedFileList),
                        eq(mExpectedCanWriteList),
                        eq("https://www.example.com/app/"),
                        eq(false));
        verify(mWebAppLaunchHandlerJniMock, times(1)).onLaunchVerified(any(), anyLong(), eq(true));
    }

    @Test
    public void navigateNew() {
        doTestHandleIntent(
                LaunchHandlerClientMode.NAVIGATE_NEW,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.NAVIGATE_NEW,
                OTHER_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ false);
    }

    @Test
    public void auto() {
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void wrongClientMode() {
        final int wrongClientMode = 65;
        doTestHandleIntent(
                wrongClientMode,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                wrongClientMode,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void verifierFailed() {
        when(mVerifierMock.verify(any())).thenReturn(Promise.fulfilled(false));
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ false);
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ false);
    }

    @Test
    public void filePath() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI)));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void multipleFilePaths() {
        final String secondUri = "content://com.a.b.c/second";
        final String thirdUri = "content://com.a.b.c/third";
        mFileHandlingData =
                new FileHandlingData(
                        Arrays.asList(
                                Uri.parse(CONTENT_URI), Uri.parse(secondUri), Uri.parse(thirdUri)));
        mExpectedFileList = new String[] {CONTENT_URI, secondUri, thirdUri};
        mExpectedCanWriteList = new boolean[] {true, true, true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                OTHER_URL,
                /* expectedLoadUrl= */ true,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_invalidScheme() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse("file:///foo/bar")));
        mExpectedFileList = new String[0]; // Expect empty because file:// is invalid
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_chromePrivateData() {
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        Uri privateUri = Uri.parse("content://" + packageName + ".FileProvider/foo");
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI), privateUri));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_chromePrivateDataBypass() {
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        // Bypass using exactly package name as authority (no trailing dot in prefix check)
        Uri bypassUri1 = Uri.parse("content://" + packageName + "/foo");
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI), bypassUri1));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_chromePrivateDataBypassUserInfo() {
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        // Bypass using userinfo
        Uri bypassUri1 = Uri.parse("content://user@" + packageName + ".FileProvider/foo");
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI), bypassUri1));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_emptyPath() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse("")));
        mExpectedFileList = new String[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_absolutePath() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse("/absolute/path")));
        mExpectedFileList = new String[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_parentReference() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse("relative/../path")));
        mExpectedFileList = new String[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_relativePath() {
        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse("relative/path")));
        mExpectedFileList = new String[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void filePath_sensitiveRelativePath() {
        mFileHandlingData =
                new FileHandlingData(
                        Arrays.asList(Uri.parse("data/data/com.android.chrome/cookies")));
        mExpectedFileList = new String[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    private void doTestNavigateNewInitialIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode) {
        clearInvocations(mWebAppLaunchHandlerJniMock, mNavigationControllerMock);
        CustomTabIntentDataProvider dataProvider =
                createIntentDataProvider(clientMode, INITIAL_URL);
        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleInitialIntent(dataProvider);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
        verifyNoInteractions(mNavigationControllerMock);

        String expectedScope = ShortcutHelper.getScopeFromUrl(INITIAL_URL);
        if (TextUtils.isEmpty(expectedScope)) {
            expectedScope =
                    Uri.parse(INITIAL_URL).buildUpon().path("").clearQuery().build().toString();
        }
        verify(mWebAppLaunchHandlerJniMock, times(1))
                .prepareForLaunch(
                        any(),
                        anyLong(),
                        eq(INITIAL_URL),
                        any(),
                        any(),
                        eq(mExpectedCanWriteList),
                        eq(expectedScope),
                        eq(false));
        verify(mWebAppLaunchHandlerJniMock, times(1)).onLaunchVerified(any(), anyLong(), eq(true));
    }

    private void doTestNavigateNewNewIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode, int expectedStartActivityTimes) {
        doTestNavigateNewNewIntent(
                clientMode, expectedStartActivityTimes, /* hasSpeculativeNavigation= */ false);
    }

    private void doTestNavigateNewNewIntent(
            @LaunchHandlerClientMode.ClientMode int clientMode,
            int expectedStartActivityTimes,
            boolean hasSpeculativeNavigation) {
        clearInvocations(mWebAppLaunchHandlerJniMock, mNavigationControllerMock);
        if (hasSpeculativeNavigation) {
            when(mTabProviderMock.getSpeculatedUrl()).thenReturn(OTHER_URL);
        } else {
            when(mTabProviderMock.getSpeculatedUrl()).thenReturn(null);
        }

        CustomTabIntentDataProvider dataProvider = createIntentDataProvider(clientMode, OTHER_URL);
        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleNewIntent(dataProvider);
        RobolectricUtil.runAllBackgroundAndUi();

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        if (expectedStartActivityTimes == 0) {
            Assert.assertNull(startedIntent);
        } else {
            Assert.assertEquals(1, expectedStartActivityTimes);
            Assert.assertNotNull(startedIntent);
            Assert.assertEquals(Intent.ACTION_VIEW, startedIntent.getAction());
            Assert.assertEquals(Uri.parse(OTHER_URL), startedIntent.getData());
            Assert.assertNotEquals(0, startedIntent.getFlags() & FLAG_ACTIVITY_MULTIPLE_TASK);
            Assert.assertNotEquals(0, startedIntent.getFlags() & FLAG_ACTIVITY_NEW_TASK);
            if (mExpectedFileList.length > 0) {
                Bundle fileBundle =
                        startedIntent.getBundleExtra(
                                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA);
                Assert.assertNotNull(fileBundle);
                Assert.assertEquals(
                        Arrays.stream(mExpectedFileList).map(Uri::parse).toList(),
                        FileHandlingData.fromBundle(fileBundle).uris);
            }
            Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
        }

        final int expectedOtherTimes = expectedStartActivityTimes == 0 ? 1 : 0;
        verify(mNavigationControllerMock, times(expectedOtherTimes)).navigate(any(), any());
        String expectedScopeOther = ShortcutHelper.getScopeFromUrl(OTHER_URL);
        if (TextUtils.isEmpty(expectedScopeOther)) {
            expectedScopeOther =
                    Uri.parse(OTHER_URL).buildUpon().path("").clearQuery().build().toString();
        }

        if (expectedOtherTimes == 1) {
            verify(mWebAppLaunchHandlerJniMock, times(1))
                    .prepareForLaunch(
                            any(),
                            anyLong(),
                            eq(OTHER_URL),
                            any(),
                            any(),
                            eq(mExpectedCanWriteList),
                            eq(expectedScopeOther),
                            eq(hasSpeculativeNavigation));
            verify(mWebAppLaunchHandlerJniMock, times(1))
                    .onLaunchVerified(any(), anyLong(), eq(true));
        } else {
            verify(mWebAppLaunchHandlerJniMock, never())
                    .prepareForLaunch(
                            any(),
                            anyLong(),
                            eq(OTHER_URL),
                            any(),
                            any(),
                            any(),
                            any(),
                            anyBoolean());
        }
    }

    @Test
    public void navigateNewStartNewTask() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_NEW);
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_NEW, /* expectedStartActivityTimes= */ 1);
    }

    @Test
    public void navigateNewStartNewTask_autoClientMode() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.AUTO);
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.AUTO, /* expectedStartActivityTimes= */ 0);
    }

    @Test
    public void navigateNewStartNewTask_anotherClientMode() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_EXISTING);
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_EXISTING, /* expectedStartActivityTimes= */ 0);
    }

    @Test
    public void navigateNewSpeculativeNewIntent() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_EXISTING);
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_EXISTING,
                /* expectedStartActivityTimes= */ 0,
                /* hasSpeculativeNavigation= */ true);
    }

    @Test
    public void navigateNewStartNewTask_fileData() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_NEW);

        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI)));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_NEW, /* expectedStartActivityTimes= */ 1);
    }

    @Test
    public void navigateNewStartNewTask_fileData_chromePrivateData() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_NEW);

        final Uri pwCsv =
                Uri.parse(
                        "content://com.android.chrome.FileProvider/passwords/"
                                + "Chrome%20Passwords.csv");

        mActivity.denyUriPermission(pwCsv);

        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI), pwCsv));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_NEW, /* expectedStartActivityTimes= */ 1);
    }

    @Test
    public void testFileHandling_maliciousAppBlocked() {
        final Uri sensitiveUri = Uri.parse("content://com.victim.app/secret_document.docx");
        mFileHandlingData = new FileHandlingData(Arrays.asList(sensitiveUri));
        mExpectedFileList = new String[0]; // Empty array because unauthorized URI is dropped

        mActivity.denyUriPermission(sensitiveUri);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void testFileHandling_legitimateAppAllowed() {
        // A content:// URI is required here because Android blocks file:// URIs across app
        // boundaries (FileUriExposedException), and Android's URI permission grant system
        // (FLAG_GRANT_READ_URI_PERMISSION) only functions on ContentProvider-backed URIs.
        final Uri authorizedUri =
                Uri.parse("content://com.android.externalstorage.documents/photo.png");
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[] {authorizedUri.toString()};
        mExpectedCanWriteList = new boolean[] {true};

        mActivity.setUriPermission(
                authorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void testFileHandling_stashedDataUsed() {
        final Uri authorizedUri =
                Uri.parse("content://com.android.externalstorage.documents/photo.png");
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[] {authorizedUri.toString()};
        mExpectedCanWriteList = new boolean[] {true};

        Intent intent = new Intent();
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                intent, Arrays.asList(authorizedUri), new boolean[] {true});

        // Deny URI permission to prove we use the stashed data instead.
        mActivity.denyUriPermission(authorizedUri);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                intent,
                /* isTrusted= */ false);
    }

    @Test
    public void currentPageVerifierFailed() {
        when(mCurrentPageVerifierMock.getState())
                .thenReturn(
                        new CurrentPageVerifier.VerificationState(
                                "", "", CurrentPageVerifier.VerificationStatus.FAILURE));
        doTestHandleIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);

        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.FOCUS_EXISTING, /* expectedStartActivityTimes= */ 1);
    }

    @Test
    public void currentPageVerifierFailed_fileData() {
        doTestNavigateNewInitialIntent(LaunchHandlerClientMode.NAVIGATE_EXISTING);

        when(mCurrentPageVerifierMock.getState())
                .thenReturn(
                        new CurrentPageVerifier.VerificationState(
                                "", "", CurrentPageVerifier.VerificationStatus.FAILURE));

        mFileHandlingData = new FileHandlingData(Arrays.asList(Uri.parse(CONTENT_URI)));
        mExpectedFileList = new String[] {CONTENT_URI};
        mExpectedCanWriteList = new boolean[] {true};
        doTestNavigateNewNewIntent(
                LaunchHandlerClientMode.NAVIGATE_EXISTING, /* expectedStartActivityTimes= */ 1);
    }

    @Test
    public void jniPrepareCalledBeforeVerification() {
        Promise<Boolean> promise = new Promise<>();
        when(mVerifierMock.verify(any())).thenReturn(promise);

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        CustomTabIntentDataProvider dataProvider =
                createIntentDataProvider(LaunchHandlerClientMode.FOCUS_EXISTING, INITIAL_URL);
        launchHandler.handleInitialIntent(dataProvider);
        RobolectricUtil.runAllBackgroundAndUi();

        String expectedScope = ShortcutHelper.getScopeFromUrl(INITIAL_URL);
        if (TextUtils.isEmpty(expectedScope)) {
            expectedScope =
                    Uri.parse(INITIAL_URL).buildUpon().path("").clearQuery().build().toString();
        }

        verify(mWebAppLaunchHandlerJniMock, times(1))
                .prepareForLaunch(
                        any(),
                        anyLong(),
                        eq(INITIAL_URL),
                        any(),
                        any(),
                        eq(mExpectedCanWriteList),
                        eq(expectedScope),
                        eq(false));
        verify(mWebAppLaunchHandlerJniMock, never())
                .onLaunchVerified(any(), anyLong(), anyBoolean());

        promise.fulfill(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mWebAppLaunchHandlerJniMock, times(1)).onLaunchVerified(any(), anyLong(), eq(true));
    }

    @Test
    public void testFileHandling_readOnlyPermission() {
        final Uri authorizedUri =
                Uri.parse("content://com.android.externalstorage.documents/photo.png");
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[] {authorizedUri.toString()};
        mExpectedCanWriteList = new boolean[] {false};

        // Grant read, deny write
        mActivity.setUriPermission(authorizedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testFileHandling_trampolineFallback() {
        ComponentCaller callerMock = mock(ComponentCaller.class);
        when(callerMock.getUid()).thenReturn(Process.myUid());
        mActivity.mCaller = callerMock;

        final Uri authorizedUri =
                Uri.parse("content://com.android.externalstorage.documents/photo.png");
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[] {authorizedUri.toString()};
        mExpectedCanWriteList = new boolean[] {true};

        mActivity.mExpectedPid = 67890;
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(
                authorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testFileHandling_trampolineFallback_denied() {
        ComponentCaller callerMock = mock(ComponentCaller.class);
        when(callerMock.getUid()).thenReturn(Process.myUid());
        mActivity.mCaller = callerMock;

        final Uri authorizedUri =
                Uri.parse("content://com.android.externalstorage.documents/photo.png");
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[0];
        mExpectedCanWriteList = new boolean[0];

        mActivity.mExpectedPid = 67890;
        mActivity.mExpectedUid = 12345;
        mActivity.denyUriPermission(authorizedUri);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true);
    }

    @Test
    public void testFilterShareData_StashedDataUsed() {
        Intent intent = new Intent();
        Uri fileUri = Uri.parse("content://com.example/file.jpg");
        ShareData verifiedData = new ShareData("title", "text", Arrays.asList(fileUri));
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(intent, verifiedData);

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);

        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertEquals("title", result.title);
        Assert.assertEquals(fileUri, result.uris.get(0));
    }

    @Test
    public void testFilterShareData_RawDataFiltered() {
        Intent intent = new Intent();
        Uri authorizedUri = Uri.parse("content://com.example/authorized.jpg");
        Uri unauthorizedUri = Uri.parse("content://com.example/unauthorized.jpg");
        ShareData rawData =
                new ShareData("title", "text", Arrays.asList(authorizedUri, unauthorizedUri));

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData()).thenReturn(rawData);
        when(dataProvider.getSession()).thenReturn(mSessionHolder);

        mActivity.setUriPermission(authorizedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.denyUriPermission(unauthorizedUri);

        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertEquals("title", result.title);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(authorizedUri, result.uris.get(0));
    }

    @Test
    public void testFilterShareData_InvalidUrisFiltered() {
        Intent intent = new Intent();
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri fileSchemeUri = Uri.parse("file:///sdcard/sample.txt");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");
        ShareData rawData =
                new ShareData("title", "text", Arrays.asList(internalUri, fileSchemeUri, validUri));

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData()).thenReturn(rawData);
        when(dataProvider.getSession()).thenReturn(mSessionHolder);

        mActivity.setUriPermission(validUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertEquals("title", result.title);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(validUri, result.uris.get(0));
    }

    @Test
    public void testFilterShareData_WebApk_AuthorizedUriKept() throws Exception {
        Intent intent = new Intent();
        Uri authorizedUri = Uri.parse("content://org.chromium.webapk.test/file.jpg");
        ShareData rawData = new ShareData("title", "text", Arrays.asList(authorizedUri));

        BrowserServicesIntentDataProvider dataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        WebApkExtras webApkExtras = createWebApkExtras("org.chromium.webapk.test");

        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData()).thenReturn(rawData);
        when(dataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        when(dataProvider.getWebApkExtras()).thenReturn(webApkExtras);
        when(dataProvider.getSession()).thenReturn(null);

        shadowOf(mActivity.getPackageManager())
                .setPackagesForUid(10123, "org.chromium.webapk.test");
        mActivity.mExpectedUid = 10123;
        mActivity.setUriPermission(authorizedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertEquals("title", result.title);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(authorizedUri, result.uris.get(0));
    }

    @Test
    public void testFilterShareData_WebApk_UnauthorizedUriFiltered() throws Exception {
        Intent intent = new Intent();
        Uri unauthorizedUri = Uri.parse("content://com.victim.downloads/sensitive.pdf");
        ShareData rawData = new ShareData("title", "text", Arrays.asList(unauthorizedUri));

        BrowserServicesIntentDataProvider dataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        WebApkExtras webApkExtras = createWebApkExtras("org.chromium.webapk.test");

        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData()).thenReturn(rawData);
        when(dataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        when(dataProvider.getWebApkExtras()).thenReturn(webApkExtras);
        when(dataProvider.getSession()).thenReturn(null);

        shadowOf(mActivity.getPackageManager())
                .setPackagesForUid(10123, "org.chromium.webapk.test");
        mActivity.mExpectedUid = 10123;
        mActivity.denyUriPermission(unauthorizedUri);

        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertTrue(result.uris.isEmpty());
    }

    @Test
    public void testFilterFileHandlingData_InvalidUrisFiltered() {
        Intent intent = new Intent();
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri fileSchemeUri = Uri.parse("file:///sdcard/sample.txt");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");
        FileHandlingData rawData =
                new FileHandlingData(Arrays.asList(internalUri, fileSchemeUri, validUri));

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getFileHandlingData()).thenReturn(rawData);
        when(dataProvider.getSession()).thenReturn(mSessionHolder);
        when(dataProvider.getUrlToLoad()).thenReturn(INITIAL_URL);
        when(dataProvider.getClientPackageName()).thenReturn(TEST_PACKAGE_NAME);

        mActivity.setUriPermission(validUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        WebAppLaunchHandler launchHandler = createWebAppLaunchHandler();
        launchHandler.handleInitialIntent(dataProvider);

        verify(mWebAppLaunchHandlerJniMock)
                .prepareForLaunch(
                        any(),
                        anyLong(),
                        eq(INITIAL_URL),
                        eq(TEST_PACKAGE_NAME),
                        eq(new String[] {validUri.toString()}),
                        any(),
                        any(),
                        anyBoolean());
    }

    @Test
    public void testCopyShareDataPermissions_InvalidUrisFiltered() {
        Intent sourceIntent = new Intent();
        IBinder sessionBinder = mock(IBinder.class);
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri fileSchemeUri = Uri.parse("file:///sdcard/sample.txt");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");
        ShareData rawData =
                new ShareData("title", "text", Arrays.asList(internalUri, fileSchemeUri, validUri));
        sourceIntent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, rawData.toBundle());

        mActivity.setUriPermission(validUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent targetIntent = new Intent();
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                targetIntent,
                new ShareData("sample_title", "sample_text", Arrays.asList(internalUri)));
        WebAppLaunchHandler.copyShareDataPermissions(mActivity, sourceIntent, targetIntent);

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(validUri, result.uris.get(0));
    }

    /** Returns a TWA share intent from a client app, as received by ChromeLauncherActivity. */
    private Intent createShareIntentToSelf(Uri... uris) {
        Intent intent = new Intent();
        intent.putExtra(CustomTabsIntent.EXTRA_SESSION, mock(IBinder.class));
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA,
                new ShareData("title", "text", Arrays.asList(uris)).toBundle());
        return intent;
    }

    private static boolean hasPreFreToken(Intent intent) {
        return intent.hasExtra(WebAppLaunchHandler.EXTRA_PRE_FRE_SHARE_DATA_TOKEN);
    }

    /** Returns the share data verified for |intent| as Chrome relaunches it after the FRE. */
    private ShareData verifyAfterFirstRun(Intent intent) {
        Intent targetIntent = new Intent();
        WebAppLaunchHandler.copyShareDataPermissions(mActivity, intent, targetIntent);
        Assert.assertFalse(hasPreFreToken(targetIntent));
        ShareData result = getVerifiedShareData(targetIntent);
        Assert.assertNotNull(result);
        return result;
    }

    private static @Nullable ShareData getVerifiedShareData(Intent intent) {
        return WebAppLaunchHandler.getVerifiedShareDataForTesting(intent);
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_RelaunchUsesPreVerifiedData() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = createShareIntentToSelf(uri);
        mActivity.setUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        // Before the FRE, the caller (the client app) can read the URI.
        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);
        Assert.assertTrue(hasPreFreToken(intent));
        // The external intent is not marked as trusted.
        Assert.assertFalse(IntentUtils.isTrustedIntentFromSelf(intent));

        // After the FRE, Chrome relaunches the intent, and the client app's access has lapsed.
        mActivity.denyUriPermission(uri);
        Assert.assertEquals(Arrays.asList(uri), verifyAfterFirstRun(intent).uris);
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_TokenIsSingleUse() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = createShareIntentToSelf(uri);
        mActivity.setUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);
        mActivity.denyUriPermission(uri);
        Assert.assertEquals(Arrays.asList(uri), verifyAfterFirstRun(intent).uris);

        // Replaying the same intent does not reuse the earlier verification.
        Assert.assertTrue(verifyAfterFirstRun(intent).uris.isEmpty());
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_UnauthorizedUriNotKept() {
        Uri uri = Uri.parse("content://com.victim/secret.pdf");
        Intent intent = createShareIntentToSelf(uri);
        mActivity.denyUriPermission(uri);

        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);

        Assert.assertFalse(hasPreFreToken(intent));
        Assert.assertTrue(verifyAfterFirstRun(intent).uris.isEmpty());
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_TextOnlyShareNotKept() {
        Intent intent = createShareIntentToSelf();

        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);

        Assert.assertFalse(hasPreFreToken(intent));
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_NonTwaIntentNotKept() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = createShareIntentToSelf(uri);
        intent.removeExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY);
        mActivity.setUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);

        Assert.assertFalse(hasPreFreToken(intent));
    }

    @Test
    public void testVerifyShareDataBeforeFirstRun_KeepsEarlierVerification() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = createShareIntentToSelf(uri);
        mActivity.setUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);

        // Chrome relaunches the intent on the way to the FRE (e.g. to add NEW_TASK), by when the
        // URI can no longer be verified. The earlier verification is kept.
        mActivity.denyUriPermission(uri);
        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);

        Assert.assertEquals(Arrays.asList(uri), verifyAfterFirstRun(intent).uris);
    }

    @Test
    public void testCopyShareDataPermissions_ForgedTokenIgnored() {
        // An external app cannot bypass verification by setting a token itself.
        Uri uri = Uri.parse("content://com.victim/secret.pdf");
        Intent intent = createShareIntentToSelf(uri);
        intent.putExtra(WebAppLaunchHandler.EXTRA_PRE_FRE_SHARE_DATA_TOKEN, "forged");
        mActivity.denyUriPermission(uri);

        Assert.assertTrue(verifyAfterFirstRun(intent).uris.isEmpty());
    }

    private static void assertShareUriReadGrants(Intent intent, Uri... expectedUris) {
        int allGrantFlags =
                Intent.FLAG_GRANT_READ_URI_PERMISSION
                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION;
        ClipData clipData = intent.getClipData();
        if (expectedUris.length == 0) {
            Assert.assertNull(clipData);
            Assert.assertEquals(0, intent.getFlags() & allGrantFlags);
            return;
        }
        Assert.assertNotNull(clipData);
        Assert.assertEquals(expectedUris.length, clipData.getItemCount());
        for (int i = 0; i < expectedUris.length; i++) {
            Assert.assertEquals(expectedUris[i], clipData.getItemAt(i).getUri());
        }
        Assert.assertEquals(
                Intent.FLAG_GRANT_READ_URI_PERMISSION, intent.getFlags() & allGrantFlags);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_InvalidUrisFiltered() throws Exception {
        Intent sourceIntent = new Intent();
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri fileSchemeUri = Uri.parse("file:///sdcard/sample.txt");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");
        sourceIntent.putExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(Arrays.asList(internalUri, fileSchemeUri, validUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(validUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.grantSelfReadUriPermission(validUri);

        Intent targetIntent = new Intent();
        assertTrue(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(validUri, result.uris.get(0));
        assertShareUriReadGrants(targetIntent, validUri);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_UnauthorizedUrisFiltered() throws Exception {
        Intent sourceIntent = new Intent();
        Uri unauthorizedUri = Uri.parse("content://com.victim/secret.pdf");
        sourceIntent.putExtra(Intent.EXTRA_STREAM, new ArrayList<>(Arrays.asList(unauthorizedUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.denyUriPermission(unauthorizedUri);

        Intent targetIntent = new Intent();
        targetIntent.setClipData(ClipData.newRawUri("stale", Uri.parse("content://stale/item")));
        targetIntent.addFlags(
                Intent.FLAG_GRANT_READ_URI_PERMISSION
                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        assertFalse(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertTrue(result.uris.isEmpty());
        assertShareUriReadGrants(targetIntent);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_PartialFiltering() throws Exception {
        Intent sourceIntent = new Intent();
        Uri authorizedUri = Uri.parse("content://com.example/public.jpg");
        Uri unauthorizedUri = Uri.parse("content://com.victim/secret.pdf");
        sourceIntent.putExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(Arrays.asList(authorizedUri, unauthorizedUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(authorizedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.grantSelfReadUriPermission(authorizedUri);
        mActivity.denyUriPermission(unauthorizedUri);

        Intent targetIntent = new Intent();
        assertTrue(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(authorizedUri, result.uris.get(0));
        assertShareUriReadGrants(targetIntent, authorizedUri);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_TextOnly() {
        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(Intent.EXTRA_SUBJECT, "Shared Title");
        sourceIntent.putExtra(Intent.EXTRA_TEXT, "Shared Text");

        Intent targetIntent = new Intent();
        targetIntent.setClipData(ClipData.newRawUri("stale", Uri.parse("content://stale/item")));
        targetIntent.addFlags(
                Intent.FLAG_GRANT_READ_URI_PERMISSION
                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        assertFalse(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        Assert.assertFalse(
                targetIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        Assert.assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent));
        assertShareUriReadGrants(targetIntent);
    }

    @Test
    public void testCopyShareDataPermissions_TextOnlyNotStashed() {
        for (ShareData textOnlyData :
                new ShareData[] {
                    new ShareData("title", "text", null),
                    new ShareData("title", "text", new ArrayList<>())
                }) {
            Intent sourceIntent = new Intent();
            sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION, mock(IBinder.class));
            sourceIntent.putExtra(
                    TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, textOnlyData.toBundle());

            Intent targetIntent = new Intent();
            WebAppLaunchHandler.copyShareDataPermissions(mActivity, sourceIntent, targetIntent);

            Assert.assertFalse(
                    targetIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
            Assert.assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent));

            CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
            when(dataProvider.getIntent()).thenReturn(targetIntent);
            when(dataProvider.getShareData()).thenReturn(textOnlyData);
            ShareData filtered =
                    WebAppLaunchHandler.filterShareData(
                            dataProvider, mActivity, /* caller= */ null);
            Assert.assertSame(textOnlyData, filtered);
        }
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_NameNotFoundExceptionFallback() {
        Intent sourceIntent = new Intent();
        Uri uri = Uri.parse("content://com.example/file.jpg");
        sourceIntent.putExtra(Intent.EXTRA_STREAM, new ArrayList<>(Arrays.asList(uri)));

        Intent targetIntent = new Intent();
        assertFalse(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, "unknown.pkg"));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertTrue(result.uris.isEmpty());
        assertShareUriReadGrants(targetIntent);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_MultipleUrisDeduplicatesAndDetaches() {
        Intent sourceIntent = new Intent();
        Uri firstUri = Uri.parse("content://com.example/first.jpg");
        Uri secondUri = Uri.parse("content://com.example/second.jpg");
        sourceIntent.putExtra(
                Intent.EXTRA_STREAM, new ArrayList<>(Arrays.asList(firstUri, secondUri, firstUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(firstUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(secondUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.grantSelfReadUriPermission(firstUri);
        mActivity.grantSelfReadUriPermission(secondUri);

        Intent targetIntent = new Intent();
        assertTrue(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(Arrays.asList(firstUri, secondUri, firstUri), result.uris);
        assertShareUriReadGrants(targetIntent, firstUri, secondUri);

        WebAppLaunchHandler.detachShareUriReadGrants(targetIntent);
        assertShareUriReadGrants(targetIntent);
        Assert.assertNotNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent));
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_MixedSelfReadability() {
        Uri readableUri = Uri.parse("content://com.example/readable.jpg");
        Uri unreadableByChromeUri = Uri.parse("content://com.example/webapk_only.jpg");
        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(Arrays.asList(readableUri, unreadableByChromeUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(readableUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.grantSelfReadUriPermission(readableUri);
        mActivity.setUriPermission(unreadableByChromeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        // One readable URI and one Chrome-unreadable URI: both stay in verifiedShareData, but only
        // the readable URI gets ClipData + FLAG_GRANT_READ_URI_PERMISSION.
        Intent targetIntent = new Intent();
        assertTrue(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(Arrays.asList(readableUri, unreadableByChromeUri), result.uris);
        assertShareUriReadGrants(targetIntent, readableUri);

        // Neither URI readable by Chrome: verifiedShareData stays intact, no grants attached.
        Uri firstWebApkOnlyUri = Uri.parse("content://com.example/webapk_only_1.jpg");
        Uri secondWebApkOnlyUri = Uri.parse("content://com.example/webapk_only_2.jpg");
        mActivity.setUriPermission(firstWebApkOnlyUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(secondWebApkOnlyUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        Intent noneGrantableSource = new Intent();
        noneGrantableSource.putExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(Arrays.asList(firstWebApkOnlyUri, secondWebApkOnlyUri)));
        Intent noneGrantableTarget = new Intent();
        assertFalse(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, noneGrantableSource, noneGrantableTarget, TEST_PACKAGE_NAME));

        ShareData noneGrantableResult =
                WebAppLaunchHandler.getVerifiedShareDataForTesting(noneGrantableTarget);
        Assert.assertNotNull(noneGrantableResult);
        Assert.assertEquals(
                Arrays.asList(firstWebApkOnlyUri, secondWebApkOnlyUri), noneGrantableResult.uris);
        assertShareUriReadGrants(noneGrantableTarget);
    }

    @Test
    public void testCopyShareDataPermissionsForWebApk_SelfCheckExceptionSkipsOnlyFailingUri() {
        Uri readableUri = Uri.parse("content://com.example/readable.jpg");
        Uri throwingUri = Uri.parse("content://com.example/throwing.jpg");
        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(
                Intent.EXTRA_STREAM, new ArrayList<>(Arrays.asList(throwingUri, readableUri)));

        shadowOf(mActivity.getPackageManager()).setPackagesForUid(12345, TEST_PACKAGE_NAME);
        mActivity.setAllowSelfUriChecks(true);
        mActivity.mExpectedUid = 12345;
        mActivity.setUriPermission(throwingUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.setUriPermission(readableUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.throwOnSelfUriCheck(throwingUri);
        mActivity.grantSelfReadUriPermission(readableUri);

        Intent targetIntent = new Intent();
        assertTrue(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        mActivity, sourceIntent, targetIntent, TEST_PACKAGE_NAME));

        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(Arrays.asList(throwingUri, readableUri), result.uris);
        assertShareUriReadGrants(targetIntent, readableUri);
    }

    @Test
    public void testCopyFilePermissions_InvalidUrisFiltered() {
        Intent sourceIntent = new Intent();
        IBinder sessionBinder = mock(IBinder.class);
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION, sessionBinder);
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri fileSchemeUri = Uri.parse("file:///sdcard/sample.txt");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");
        FileHandlingData rawData =
                new FileHandlingData(Arrays.asList(internalUri, fileSchemeUri, validUri));
        sourceIntent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA, rawData.toBundle());

        mActivity.setUriPermission(
                validUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        mActivity.setUriPermission(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent targetIntent = new Intent();
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                targetIntent, Arrays.asList(internalUri), new boolean[] {true});
        WebAppLaunchHandler.copyFilePermissions(mActivity, sourceIntent, targetIntent);

        FileHandlingData result =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(1, result.uris.size());
        Assert.assertEquals(validUri, result.uris.get(0));

        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(targetIntent);
        Assert.assertNotNull(canWrite);
        Assert.assertEquals(1, canWrite.length);
        Assert.assertTrue(canWrite[0]);
    }

    @Test
    public void testIsValidLaunchUri() {
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        assertFalse(WebAppLaunchHandler.isValidLaunchUri(null));
        assertFalse(
                WebAppLaunchHandler.isValidLaunchUri(Uri.parse("CONTENT://com.example/valid.jpg")));
        assertFalse(WebAppLaunchHandler.isValidLaunchUri(Uri.parse("content:///valid.jpg")));
        assertFalse(WebAppLaunchHandler.isValidLaunchUri(Uri.parse("content://10@/valid.jpg")));
        assertFalse(
                WebAppLaunchHandler.isValidLaunchUri(
                        Uri.parse("content://com.example\\private/restricted.pdf")));
        assertFalse(
                WebAppLaunchHandler.isValidLaunchUri(
                        Uri.parse("content://" + packageName + ".FileProvider/downloads/a.pdf")));
        assertTrue(
                WebAppLaunchHandler.isValidLaunchUri(Uri.parse("content://com.example/valid.jpg")));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testCopyFilePermissions_ComponentCallerThrowsForBundleUri_ChecksFullPermission() {
        Uri driveUri =
                registerExternalProvider(
                        "com.google.android.apps.docs.storage.legacy",
                        /* providerUid= */ Process.myUid() + 500,
                        /* exported= */ true,
                        /* customizer= */ null);

        // Case A: standard TWA launch without setShareIdentityEnabled (INVALID_UID caller);
        // falls back to bound session UID/PID (12345 / 67890) and checkContentUriPermissionFull.
        ComponentCaller callerMock = mock(ComponentCaller.class);
        when(callerMock.getUid()).thenReturn(Process.INVALID_UID);
        when(callerMock.checkContentUriPermission(eq(driveUri), anyInt()))
                .thenThrow(
                        new IllegalArgumentException("URI not in getData/EXTRA_STREAM/ClipData"));
        mActivity.mCaller = callerMock;
        mActivity.setFullUriPermission(driveUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.mExpectedUid = 12345;
        mActivity.mExpectedPid = 67890;

        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION, mock(IBinder.class));
        sourceIntent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                new FileHandlingData(Arrays.asList(driveUri)).toBundle());

        Intent targetIntent = new Intent();
        WebAppLaunchHandler.copyFilePermissions(mActivity, sourceIntent, targetIntent);
        assertVerifiedSingleFile(targetIntent, driveUri, /* expectedCanWrite= */ false);

        // Case B: caller opted into setShareIdentityEnabled (known callerUid) with unbound session
        // UID (-1) while session PID stub still returns 67890; verifies callerUid is adopted and
        // clientPid is overwritten to -1.
        when(callerMock.getUid()).thenReturn(12345);
        when(mCustomTabsConnectionMock.getClientUidForSession(any())).thenReturn(-1);
        mActivity.mExpectedUid = 12345;
        mActivity.mExpectedPid = -1;
        mActivity.setFullUriPermission(
                driveUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        Intent targetIntentWithIdentity = new Intent();
        WebAppLaunchHandler.copyFilePermissions(mActivity, sourceIntent, targetIntentWithIdentity);
        assertVerifiedSingleFile(targetIntentWithIdentity, driveUri, /* expectedCanWrite= */ true);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testDoesCallerHavePermissionForUri_PostV_Checks() {
        Uri uri =
                registerExternalProvider(
                        "com.example.public", Process.myUid() + 800, /* exported= */ true, null);

        // Post-V returns checkContentUriPermissionFull result directly without provider fallback.
        mActivity.setFullUriPermission(uri, /* grantedModeFlags= */ 0);
        Assert.assertFalse(hasReadPerm(12345, uri));

        mActivity.setFullUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        // Mismatched callerUid vs session clientUid fails closed even if ComponentCaller grants.
        ComponentCaller mismatchCaller = mock(ComponentCaller.class);
        when(mismatchCaller.getUid()).thenReturn(99999);
        when(mismatchCaller.checkContentUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION))
                .thenReturn(PackageManager.PERMISSION_GRANTED);
        Assert.assertFalse(
                hasUriPerm(mismatchCaller, 12345, uri, Intent.FLAG_GRANT_READ_URI_PERMISSION));

        // SecurityException from ComponentCaller (Chrome lacks access) fails closed immediately.
        ComponentCaller securityExceptionCaller = mock(ComponentCaller.class);
        when(securityExceptionCaller.getUid()).thenReturn(Process.INVALID_UID);
        when(securityExceptionCaller.checkContentUriPermission(
                        uri, Intent.FLAG_GRANT_READ_URI_PERMISSION))
                .thenThrow(new SecurityException("Chrome lacks access"));
        Assert.assertFalse(
                hasUriPerm(
                        securityExceptionCaller,
                        12345,
                        uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testCopyFilePermissions_PreV_ExportedProviderReadOnlyAllowed() {
        Uri uri =
                registerExternalProvider(
                        "com.example.worldreadable",
                        Process.myUid() + 500,
                        /* exported= */ true,
                        pi -> pi.writePermission = "com.example.WRITE_PERM");

        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION, mock(IBinder.class));
        sourceIntent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                new FileHandlingData(Arrays.asList(uri)).toBundle());

        Intent targetIntent = new Intent();
        WebAppLaunchHandler.copyFilePermissions(mActivity, sourceIntent, targetIntent);
        assertVerifiedSingleFile(targetIntent, uri, /* expectedCanWrite= */ false);

        // Pinned to API 33 (TIRAMISU) to also exercise the pre-API 34 isIsolatedUid range fallback
        // (both app-zygote 90000..98999 and isolated 99000..99999).
        Assert.assertFalse(hasReadPerm(90001, uri));
        Assert.assertFalse(hasReadPerm(99001, uri));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testDoesCallerHavePermissionForUri_PreV_ProviderAndBoundaryChecks() {
        Uri publicUri =
                registerExternalProvider(
                        "com.example.public", Process.myUid() + 800, /* exported= */ true, null);
        Assert.assertTrue(hasReadPerm(12345, publicUri));

        // forceUriPermissions requires an explicit dynamic grant.
        Uri mediaUri =
                registerExternalProvider(
                        "media",
                        Process.myUid() + 600,
                        /* exported= */ true,
                        pi -> pi.forceUriPermissions = true);
        Assert.assertFalse(hasReadPerm(12345, mediaUri));

        // Non-exported provider: allowed for owner UID (12345), denied for other UIDs (54321).
        Uri clientOwnedUri =
                registerExternalProvider("com.twa.files", 12345, /* exported= */ false, null);
        Assert.assertTrue(hasReadPerm(12345, clientOwnedUri));
        Assert.assertFalse(hasReadPerm(54321, clientOwnedUri));

        // Exported Chrome-owned provider is always blocked.
        Uri chromeExportedUri =
                registerExternalProvider(
                        "com.chrome.exported", Process.myUid(), /* exported= */ true, null);
        Assert.assertFalse(hasReadPerm(12345, chromeExportedUri));

        // Any non-null pathPermissions array fails closed without a dynamic grant.
        Uri pathPermUri =
                registerExternalProvider(
                        "com.example.pathperm",
                        Process.myUid() + 700,
                        /* exported= */ true,
                        pi ->
                                pi.pathPermissions =
                                        new PathPermission[] {
                                            new PathPermission(
                                                    "/secret",
                                                    PatternMatcher.PATTERN_PREFIX,
                                                    "perm.R",
                                                    "perm.W")
                                        });
        Assert.assertFalse(hasReadPerm(12345, pathPermUri));

        // Non-null readPermission: denied until granted to (pid=67890, uid=12345).
        Uri readPermUri =
                registerExternalProvider(
                        "com.example.readperm",
                        Process.myUid() + 900,
                        /* exported= */ true,
                        pi -> pi.readPermission = "com.example.READ_PERM");
        Assert.assertFalse(hasReadPerm(12345, readPermUri));
        shadowOf(mActivity).grantPermissions(67890, 12345, "com.example.READ_PERM");
        Assert.assertTrue(hasReadPerm(12345, readPermUri));

        // URI, UID, and modeFlags boundary checks.
        Uri crossUserAuthUri = Uri.parse("content://10@com.example.public/doc.txt");
        Uri opaqueUri = Uri.fromParts("content", "//com.example.public/doc.txt", null);
        mActivity.denyUriPermission(crossUserAuthUri);
        mActivity.denyUriPermission(opaqueUri);

        Assert.assertFalse(hasReadPerm(12345, null));
        Assert.assertFalse(hasReadPerm(12345, Uri.parse("https://com.example.public/doc.txt")));
        Assert.assertFalse(hasReadPerm(12345, Uri.parse("CONTENT://com.example.public/doc.txt")));
        Assert.assertFalse(hasReadPerm(12345, crossUserAuthUri));
        Assert.assertFalse(hasReadPerm(12345, opaqueUri));
        Assert.assertFalse(hasReadPerm(10 * 100000 + 12345, publicUri));
        Assert.assertFalse(hasReadPerm(99001, publicUri));
        Assert.assertFalse(hasUriPerm(null, 12345, publicUri, /* modeFlags= */ 0));
        Assert.assertFalse(
                hasUriPerm(
                        null,
                        12345,
                        publicUri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION
                                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION));
    }

    private boolean hasUriPerm(
            @Nullable ComponentCaller caller, int uid, @Nullable Uri uri, int modeFlags) {
        return WebAppLaunchHandler.doesCallerHavePermissionForUri(
                mActivity, caller, uid, /* clientPid= */ 67890, uri, modeFlags);
    }

    private boolean hasReadPerm(int uid, @Nullable Uri uri) {
        return hasUriPerm(/* caller= */ null, uid, uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    private static void assertVerifiedSingleFile(
            Intent targetIntent, Uri expectedUri, boolean expectedCanWrite) {
        FileHandlingData result =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(targetIntent);
        Assert.assertNotNull(result);
        Assert.assertEquals(Arrays.asList(expectedUri), result.uris);
        boolean[] canWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(targetIntent);
        Assert.assertArrayEquals(new boolean[] {expectedCanWrite}, canWrite);
    }

    @Test
    public void testFilterShareData_ForgedTokenFailsClosed() {
        Uri internalUri =
                Uri.parse(
                        "content://"
                                + ContextUtils.getApplicationContext().getPackageName()
                                + ".FileProvider/net_export/sample.txt");
        Uri unauthorizedUri = Uri.parse("content://com.victim/secret.pdf");
        Uri validUri = Uri.parse("content://com.example/valid.jpg");

        Intent intent = new Intent();
        intent.putExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN, "forged-share-token");

        ShareData rawData =
                new ShareData(
                        "title", "text", Arrays.asList(internalUri, unauthorizedUri, validUri));
        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData()).thenReturn(rawData);
        when(dataProvider.getSession()).thenReturn(mSessionHolder);

        mActivity.setUriPermission(internalUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        mActivity.denyUriPermission(unauthorizedUri);
        mActivity.setUriPermission(validUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        // Even though validUri is permitted for the session UID, a forged token extra must fail
        // closed and drop all URIs while preserving title/text.
        ShareData result =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(result);
        Assert.assertEquals("title", result.title);
        Assert.assertEquals("text", result.text);
        Assert.assertTrue(result.uris.isEmpty());
    }

    @Test
    public void testFileHandling_ForgedTokenFailsClosed() {
        Uri authorizedUri = Uri.parse("content://com.example/authorized.txt");

        Intent intent = new Intent();
        intent.putExtra(
                WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN, "forged-file-token");

        // Even though authorizedUri is permitted for the session UID, a forged token extra must
        // fail closed (NO_FILES) instead of falling back to UID-only checks.
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[0];
        mExpectedCanWriteList = new boolean[0];
        mActivity.setUriPermission(
                authorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                intent,
                /* isTrusted= */ false);
    }

    @Test
    public void testLegacyRawVerifiedExtrasIgnored() {
        Uri spoofedUri = Uri.parse("content://com.victim/spoofed.pdf");
        Uri rawReadOnlyUri = Uri.parse("content://com.example/raw_readonly.txt");

        // Legacy share extra must be ignored; raw ShareData is filtered instead.
        Intent shareIntent = new Intent();
        shareIntent.putExtra(
                "org.chromium.chrome.browser.customtabs.EXTRA_VERIFIED_SHARE_DATA",
                new ShareData("spoofed", "spoofed", Arrays.asList(spoofedUri)).toBundle());
        CustomTabIntentDataProvider shareProvider = mock(CustomTabIntentDataProvider.class);
        when(shareProvider.getIntent()).thenReturn(shareIntent);
        when(shareProvider.getShareData())
                .thenReturn(new ShareData("raw", "raw", Arrays.asList(spoofedUri)));
        when(shareProvider.getSession()).thenReturn(mSessionHolder);
        mActivity.denyUriPermission(spoofedUri);

        ShareData shareResult =
                WebAppLaunchHandler.filterShareData(shareProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(shareResult);
        Assert.assertEquals("raw", shareResult.title);
        Assert.assertTrue(shareResult.uris.isEmpty());

        // Legacy file-handling and canWrite extras must be ignored; raw FileHandlingData is
        // filtered and write permissions are checked against the caller.
        Intent fileIntent = new Intent();
        fileIntent.putExtra(
                "org.chromium.chrome.browser.customtabs.EXTRA_VERIFIED_FILE_HANDLING_DATA",
                new FileHandlingData(Arrays.asList(spoofedUri)).toBundle());
        fileIntent.putExtra(
                "org.chromium.chrome.browser.customtabs.EXTRA_VERIFIED_FILE_CAN_WRITE",
                new boolean[] {true});

        mFileHandlingData = new FileHandlingData(Arrays.asList(spoofedUri, rawReadOnlyUri));
        mExpectedFileList = new String[] {rawReadOnlyUri.toString()};
        mExpectedCanWriteList = new boolean[] {false};
        mActivity.setUriPermission(rawReadOnlyUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                fileIntent,
                /* isTrusted= */ false);
    }

    @Test
    public void testVerifiedDataStores_BoundedEvictionFailsClosed() {
        Uri unauthorizedUri = Uri.parse("content://com.victim/secret.pdf");
        Uri authorizedUri = Uri.parse("content://com.example/authorized.txt");
        mActivity.denyUriPermission(unauthorizedUri);
        mActivity.setUriPermission(
                authorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        // 1. Share data bounded eviction: evicted token fails closed even when raw URI is
        // permitted by clientUid.
        Intent oldestShareIntent = new Intent();
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                oldestShareIntent,
                new ShareData("spoofed", "spoofed", Arrays.asList(unauthorizedUri)));
        Intent newestShareIntent = null;
        for (int i = 0; i < WebAppLaunchHandler.MAX_VERIFIED_DATA_ENTRIES; i++) {
            newestShareIntent = new Intent();
            WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                    newestShareIntent, new ShareData("title_" + i, "text_" + i, new ArrayList<>()));
        }

        Assert.assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(oldestShareIntent));
        Assert.assertNotNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(newestShareIntent));

        CustomTabIntentDataProvider evictedShareProvider = mock(CustomTabIntentDataProvider.class);
        when(evictedShareProvider.getIntent()).thenReturn(oldestShareIntent);
        when(evictedShareProvider.getShareData())
                .thenReturn(new ShareData("raw_title", "raw_text", Arrays.asList(authorizedUri)));
        when(evictedShareProvider.getSession()).thenReturn(mSessionHolder);

        ShareData evictedShareResult =
                WebAppLaunchHandler.filterShareData(
                        evictedShareProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(evictedShareResult);
        Assert.assertEquals("raw_title", evictedShareResult.title);
        Assert.assertEquals("raw_text", evictedShareResult.text);
        Assert.assertTrue(evictedShareResult.uris.isEmpty());

        // 2. File handling data bounded eviction: evicted token fails closed (NO_FILES) even when
        // raw URI is permitted by clientUid.
        Intent oldestFileIntent = new Intent();
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                oldestFileIntent, Arrays.asList(unauthorizedUri), new boolean[] {true});
        Intent newestFileIntent = null;
        for (int i = 0; i < WebAppLaunchHandler.MAX_VERIFIED_DATA_ENTRIES; i++) {
            newestFileIntent = new Intent();
            WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                    newestFileIntent,
                    Arrays.asList(Uri.parse("content://com.example/" + i)),
                    new boolean[] {false});
        }

        Assert.assertNull(
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(oldestFileIntent));
        Assert.assertNotNull(
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(newestFileIntent));

        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[0];
        mExpectedCanWriteList = new boolean[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                oldestFileIntent,
                /* isTrusted= */ false);
    }

    @Test
    public void testVerifiedTokens_NonStringExtrasFailClosedSafely() {
        Uri authorizedUri = Uri.parse("content://com.example/authorized.txt");
        mActivity.setUriPermission(
                authorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        // Non-String share token fails closed safely without throwing.
        Intent shareIntent = new Intent();
        shareIntent.putExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN, 12345);
        CustomTabIntentDataProvider shareProvider = mock(CustomTabIntentDataProvider.class);
        when(shareProvider.getIntent()).thenReturn(shareIntent);
        when(shareProvider.getShareData())
                .thenReturn(new ShareData("title", "text", Arrays.asList(authorizedUri)));
        when(shareProvider.getSession()).thenReturn(mSessionHolder);

        ShareData shareResult =
                WebAppLaunchHandler.filterShareData(shareProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(shareResult);
        Assert.assertEquals("title", shareResult.title);
        Assert.assertEquals("text", shareResult.text);
        Assert.assertTrue(shareResult.uris.isEmpty());

        // Non-String file-handling token fails closed safely (NO_FILES) without throwing.
        Intent fileIntent = new Intent();
        fileIntent.putExtra(WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN, 12345);
        mFileHandlingData = new FileHandlingData(Arrays.asList(authorizedUri));
        mExpectedFileList = new String[0];
        mExpectedCanWriteList = new boolean[0];

        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                fileIntent,
                /* isTrusted= */ false);
    }

    @Test
    public void testCopyShareDataPermissions_SameSourceAndTargetIntent_PreservesPreFreData() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = createShareIntentToSelf(uri);
        mActivity.setUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        WebAppLaunchHandler.verifyShareDataBeforeFirstRun(mActivity, intent);
        Assert.assertTrue(hasPreFreToken(intent));

        mActivity.denyUriPermission(uri);
        WebAppLaunchHandler.copyShareDataPermissions(mActivity, intent, intent);

        Assert.assertFalse(hasPreFreToken(intent));
        ShareData result = WebAppLaunchHandler.getVerifiedShareDataForTesting(intent);
        Assert.assertNotNull(result);
        Assert.assertEquals(Arrays.asList(uri), result.uris);
    }

    @Test
    public void testFilterShareData_MutatingReturnedUrisDoesNotMutateStoredData() {
        Uri uri = Uri.parse("content://com.example/shared.jpg");
        Intent intent = new Intent();
        List<Uri> callerUris = new ArrayList<>(Arrays.asList(uri));
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                intent, new ShareData("title", "text", callerUris));

        // Mutating the caller's list after stashing must not affect the stored entry.
        callerUris.clear();
        callerUris.add(Uri.parse("content://mutated/caller"));

        // Mutating the list returned by the non-destructive peek helper must not affect the
        // stored entry either.
        ShareData peeked = WebAppLaunchHandler.getVerifiedShareDataForTesting(intent);
        Assert.assertNotNull(peeked);
        Assert.assertEquals(Arrays.asList(uri), peeked.uris);
        peeked.uris.clear();
        peeked.uris.add(Uri.parse("content://mutated/peeked"));

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);

        ShareData consumed =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(consumed);
        Assert.assertEquals(Arrays.asList(uri), consumed.uris);
    }

    @Test
    public void testFilterFileHandlingData_MutatingReturnedDataDoesNotMutateStoredData() {
        Uri uri = Uri.parse("content://com.example/file.txt");
        Intent intent = new Intent();
        List<Uri> callerUris = new ArrayList<>(Arrays.asList(uri));
        boolean[] callerCanWrite = new boolean[] {true};
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                intent, callerUris, callerCanWrite);

        // Mutating caller inputs after stashing must not affect the stored entry.
        callerUris.clear();
        callerUris.add(Uri.parse("content://mutated/caller"));
        callerCanWrite[0] = false;

        // Mutating objects returned by non-destructive peek helpers must not affect the stored
        // entry either.
        FileHandlingData firstData =
                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(intent);
        boolean[] firstCanWrite = WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(intent);
        Assert.assertNotNull(firstData);
        Assert.assertNotNull(firstCanWrite);
        Assert.assertEquals(Arrays.asList(uri), firstData.uris);
        Assert.assertArrayEquals(new boolean[] {true}, firstCanWrite);
        firstData.uris.clear();
        firstData.uris.add(Uri.parse("content://mutated/evil"));
        firstCanWrite[0] = false;

        mExpectedFileList = new String[] {uri.toString()};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                intent,
                /* isTrusted= */ false);
    }

    @Test
    public void testFilterShareData_TokenIsSingleUse() {
        Uri stashedUri = Uri.parse("content://com.example/stashed.jpg");
        Uri rawAuthorizedUri = Uri.parse("content://com.example/raw_authorized.jpg");
        mActivity.denyUriPermission(stashedUri);
        mActivity.setUriPermission(rawAuthorizedUri, Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent intent = new Intent();
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                intent, new ShareData("stashed_title", "stashed_text", Arrays.asList(stashedUri)));

        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getIntent()).thenReturn(intent);
        when(dataProvider.getShareData())
                .thenReturn(
                        new ShareData("raw_title", "raw_text", Arrays.asList(rawAuthorizedUri)));
        when(dataProvider.getSession()).thenReturn(mSessionHolder);

        // First call consumes and returns the stashed verified entry.
        ShareData first =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(first);
        Assert.assertEquals("stashed_title", first.title);
        Assert.assertEquals("stashed_text", first.text);
        Assert.assertEquals(Arrays.asList(stashedUri), first.uris);
        Assert.assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(intent));

        // Second call with the same intent must fail closed instead of falling back to UID checks.
        ShareData second =
                WebAppLaunchHandler.filterShareData(dataProvider, mActivity, /* caller= */ null);
        Assert.assertNotNull(second);
        Assert.assertEquals("raw_title", second.title);
        Assert.assertEquals("raw_text", second.text);
        Assert.assertTrue(second.uris.isEmpty());
    }

    @Test
    public void testFilterFileHandlingData_TokenIsSingleUse() {
        Uri stashedUri = Uri.parse("content://com.example/stashed.txt");
        Uri rawAuthorizedUri = Uri.parse("content://com.example/raw_authorized.txt");
        mActivity.denyUriPermission(stashedUri);
        mActivity.setUriPermission(
                rawAuthorizedUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        Intent intent = new Intent();
        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                intent, Arrays.asList(stashedUri), new boolean[] {true});

        // First call consumes and returns the stashed verified entry.
        mFileHandlingData = new FileHandlingData(Arrays.asList(rawAuthorizedUri));
        mExpectedFileList = new String[] {stashedUri.toString()};
        mExpectedCanWriteList = new boolean[] {true};
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                intent,
                /* isTrusted= */ false);

        Assert.assertNull(WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(intent));
        Assert.assertNull(WebAppLaunchHandler.getVerifiedFileCanWriteForTesting(intent));

        // Second call with the same intent must fail closed (NO_FILES) instead of falling back to
        // UID checks.
        mExpectedFileList = new String[0];
        mExpectedCanWriteList = new boolean[0];
        doTestHandleIntent(
                LaunchHandlerClientMode.AUTO,
                INITIAL_URL,
                /* expectedLoadUrl= */ false,
                /* expectedNotifyQueue= */ true,
                /* expectedVerificationSuccess= */ true,
                /* hasSpeculativeNavigation= */ false,
                intent,
                /* isTrusted= */ false);
    }

    private Uri registerExternalProvider(
            String authority,
            int providerUid,
            boolean exported,
            @Nullable Consumer<ProviderInfo> customizer) {
        PackageManager pm = ContextUtils.getApplicationContext().getPackageManager();
        String packageName = "pkg." + authority;
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = packageName;
        ApplicationInfo appInfo = new ApplicationInfo();
        appInfo.packageName = packageName;
        appInfo.uid = providerUid;
        packageInfo.applicationInfo = appInfo;

        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.packageName = packageName;
        providerInfo.authority = authority;
        providerInfo.applicationInfo = appInfo;
        providerInfo.exported = exported;
        if (customizer != null) {
            customizer.accept(providerInfo);
        }
        packageInfo.providers = new ProviderInfo[] {providerInfo};
        shadowOf(pm).installPackage(packageInfo);

        Uri uri = Uri.parse("content://" + authority + "/doc.txt");
        mActivity.denyUriPermission(uri);
        return uri;
    }

    private static WebApkExtras createWebApkExtras(String packageName) {
        return new WebApkExtras(
                packageName,
                new WebappIcon(),
                /* isSplashIconMaskable= */ false,
                /* shellApkVersion= */ 0,
                /* manifestUrl= */ null,
                /* manifestStartUrl= */ null,
                /* manifestId= */ null,
                /* appKey= */ null,
                WebApkDistributor.OTHER,
                new HashMap<>(),
                /* shareTarget= */ null,
                /* isSplashProvidedByWebApk= */ false,
                new ArrayList<>(),
                /* webApkVersionCode= */ 0,
                /* lastUpdateTime= */ 0,
                /* hasCustomName= */ false);
    }
}
