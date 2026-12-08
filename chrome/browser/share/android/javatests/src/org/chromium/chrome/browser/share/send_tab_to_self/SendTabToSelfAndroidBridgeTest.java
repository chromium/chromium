// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share.send_tab_to_self;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowPackageManager;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChrome;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.state.PersistedTabDataConfiguration;
import org.chromium.chrome.browser.tab.state.SendTabToSelfTabCardLabelData;
import org.chromium.chrome.browser.tab.state.SendTabToSelfTabCardLabelDataJni;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManagerProvider;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.MessageScopeType;
import org.chromium.components.messages.MessagesFactory;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.sync_device_info.OsType;
import org.chromium.components.sync_device_info.RemoteDeviceInfo;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.List;
import java.util.function.Supplier;

/** Tests for SendTabToSelfAndroidBridge */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowToast.class})
public class SendTabToSelfAndroidBridgeTest {
    // Subclass to supply native-initialized collaborators without running
    // ChromeTabbedActivity#onCreate.
    private static class TestChromeTabbedActivity extends ChromeTabbedActivity {
        private TabModelSelector mTabModelSelector;
        private LayoutManagerChrome mLayoutManager;
        private SnackbarManager mSnackbarManager;
        private boolean mIsInOverviewMode;

        @Override
        public TabModelSelector getTabModelSelector() {
            return mTabModelSelector;
        }

        @Override
        public LayoutManagerChrome getLayoutManager() {
            return mLayoutManager;
        }

        @Override
        public SnackbarManager getSnackbarManager() {
            return mSnackbarManager;
        }

        @Override
        public boolean isInOverviewMode() {
            return mIsInOverviewMode;
        }
    }

    private static final String URL = "https://www.google.com";
    private static final String TITLE = "Google";
    private static final String TARGET_DEVICE_SYNC_CACHE_GUID = "device_guid";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SendTabToSelfAndroidBridge.Natives mNativeMock;
    @Mock private SendTabToSelfTabCardLabelData.Natives mTabCardLabelDataNatives;
    @Mock private SendTabToSelfMetricsRecorder.Natives mMetricsRecorderMock;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ManagedMessageDispatcher mMessageDispatcher;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    private TestChromeTabbedActivity mTabbedActivity;
    private WebContents mWebContents;

    @Before
    public void setUp() {
        // Required to allow SendTabToSelfTabCardLabelData to be initialized.
        PersistedTabDataConfiguration.setUseTestConfig(true);

        ContextUtils.initApplicationContextForTests(RuntimeEnvironment.getApplication());
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(mNativeMock);
        SendTabToSelfTabCardLabelDataJni.setInstanceForTesting(mTabCardLabelDataNatives);
        SendTabToSelfMetricsRecorderJni.setInstanceForTesting(mMetricsRecorderMock);
        mWebContents = mock(WebContents.class);
        mWindowAndroid = mock(WindowAndroid.class);
        mSnackbarManager = mock(SnackbarManager.class);
        mMessageDispatcher = mock(ManagedMessageDispatcher.class);
        mTabbedActivity = Robolectric.buildActivity(TestChromeTabbedActivity.class).get();

        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mWindowAndroid.getContext())
                .thenReturn(new WeakReference<>(RuntimeEnvironment.getApplication()));
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mTabbedActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        SnackbarManagerProvider.attach(mWindowAndroid, mSnackbarManager);
        MessagesFactory.attachMessageDispatcher(mWindowAndroid, mMessageDispatcher);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(mProfile)).thenReturn(mIdentityManager);
        when(mIdentityManager.getPrimaryAccountInfo()).thenReturn(TestAccounts.ACCOUNT1);
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
    }

    /**
     * Installs com.example.app with an activity that handles https://www.example.com/app links.
     * Install any custom PackageInfo for com.example.app before calling this, since installing a
     * package replaces its activities.
     */
    private static void addSpecializedHandler(@Nullable String appLabel) {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());

        ActivityInfo activityInfo = new ActivityInfo();
        activityInfo.packageName = "com.example.app";
        activityInfo.name = "com.example.app.MainActivity";
        activityInfo.nonLocalizedLabel = appLabel;
        shadowPackageManager.addOrUpdateActivity(activityInfo);

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addDataScheme("https");
        filter.addDataAuthority("www.example.com", null);
        filter.addDataPath("/app", android.os.PatternMatcher.PATTERN_PREFIX);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        // NotificationManager resolves the activity with MATCH_DEFAULT_ONLY.
        filter.addCategory(Intent.CATEGORY_DEFAULT);
        shadowPackageManager.addIntentFilterForActivity(
                new ComponentName(activityInfo.packageName, activityInfo.name), filter);
    }

    @Test
    public void testSendTabToDevice() {
        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "device_name",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        any(),
                        eq(ShareEntryPoint.SHARE_SHEET));
    }

    @Test
    public void testMarkEntryOpened() {
        String guid = "guid";
        SendTabToSelfAndroidBridge.markEntryOpened(mProfile, guid);
        verify(mNativeMock).markEntryOpened(eq(mProfile), eq(guid));
    }

    @Test
    public void testDismissEntry() {
        String guid = "guid";
        SendTabToSelfAndroidBridge.dismissEntry(mProfile, guid);
        verify(mNativeMock).dismissEntry(eq(mProfile), eq(guid));
    }

    @Test
    public void testMarkEntryActivated() {
        String guid = "guid";
        SendTabToSelfAndroidBridge.markEntryActivated(
                mProfile, guid, ShareActivatedEntryPoint.MOBILE_NOTIFICATION);
        verify(mNativeMock)
                .markEntryActivated(
                        eq(mProfile), eq(guid), eq(ShareActivatedEntryPoint.MOBILE_NOTIFICATION));
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testGetAllTargetDeviceInfos() {
        List<RemoteDeviceInfo> expected =
                List.of(
                        new RemoteDeviceInfo(
                                "name1",
                                "guid1",
                                FormFactor.DESKTOP,
                                OsType.WINDOWS,
                                "Active today"),
                        new RemoteDeviceInfo(
                                "name2", "guid2", FormFactor.DESKTOP, OsType.MAC, "Active today"),
                        new RemoteDeviceInfo(
                                "name3",
                                "guid3",
                                FormFactor.PHONE,
                                OsType.ANDROID,
                                "Active today"));
        when(mNativeMock.getAllTargetDeviceInfos(eq(mProfile))).thenReturn(expected);

        List<RemoteDeviceInfo> actual =
                SendTabToSelfAndroidBridge.getAllTargetDeviceInfos(mProfile);

        verify(mNativeMock).getAllTargetDeviceInfos(eq(mProfile));
        Assert.assertEquals(3, actual.size());
        Assert.assertEquals(expected, actual);
    }

    @Test
    public void testGetEntryPointDisplayReason() {
        SendTabToSelfAndroidBridge.getEntryPointDisplayReason(mProfile, URL);
        verify(mNativeMock).getEntryPointDisplayReason(eq(mProfile), eq(URL));
    }

    @Test
    public void testIsModelReady() {
        when(mNativeMock.isModelReady(eq(mProfile))).thenReturn(true);
        Assert.assertTrue(SendTabToSelfAndroidBridge.isModelReady(mProfile));
        verify(mNativeMock).isModelReady(eq(mProfile));
    }

    // Tests that adding a target device list waiter invokes the native JNI method and returns the
    // native pointer.
    @Test
    public void testAddTargetDeviceListWaiter() {
        Runnable runnable = mock(Runnable.class);
        JniUniquePtr<SendTabToSelfAndroidBridge.NativeTargetDeviceListWaiter> expectedWaiter =
                JniUniquePtr.createForTesting(12345L);
        try {
            when(mNativeMock.addTargetDeviceListWaiter(eq(mProfile), eq(URL), eq(runnable)))
                    .thenReturn(expectedWaiter);
            JniUniquePtr<SendTabToSelfAndroidBridge.NativeTargetDeviceListWaiter> waiterPtr =
                    SendTabToSelfAndroidBridge.addTargetDeviceListWaiter(mProfile, URL, runnable);
            verify(mNativeMock).addTargetDeviceListWaiter(eq(mProfile), eq(URL), eq(runnable));
            Assert.assertEquals(expectedWaiter, waiterPtr);
        } finally {
            expectedWaiter.destroy();
        }
    }

    // Tests that sending a tab to a device shows a success snackbar with the target device name
    // and user email when the commit succeeds.
    @Test
    public void testSendTabToDevice_ShowsSuccessSnackbar() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that the post-send success snackbar shows the fallback message without an email when
    // the user's primary account email address is not available.
    @Test
    public void testSendTabToDevice_ShowsSuccessSnackbar_NoEmail() {
        when(mIdentityManager.getPrimaryAccountInfo()).thenReturn(null);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10",
                snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that the post-send success snackbar shows the fallback message without an email when
    // the user's primary account email address cannot be displayed (e.g. supervised child account).
    @Test
    public void testSendTabToDevice_ShowsSuccessSnackbar_NonDisplayableEmail() {
        // Supervised child accounts are not allowed to display email addresses in the UI.
        when(mIdentityManager.getPrimaryAccountInfo())
                .thenReturn(TestAccounts.CHILD_ACCOUNT_NON_DISPLAYABLE_EMAIL);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10",
                snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that a throttled send result displays the throttled snackbar message.
    @Test
    public void testSendTabToDevice_ShowsSuccessSnackbar_Throttled() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS_THROTTLED);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Already sent to Chrome on your Pixel 10",
                snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that when `WebContents` is null, the snackbar is displayed using the focused activity's
    // `SnackbarManager`.
    @Test
    public void testSendTabToDevice_ShowsSnackbarFromActivity_WhenWebContentsNull() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        // Set up an activity to be returned from ApplicationStatus.getLastTrackedFocusedActivity()
        // (which is what the bridge uses as a fallback if the WebContents is null).
        mTabbedActivity.mSnackbarManager = mSnackbarManager;

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.STARTED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.RESUMED);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                null,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(null),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                snackbarCaptor.getValue().getTextForTesting().toString());

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
    }

    // Tests that a generic send failure displays the failure snackbar message.
    @Test
    public void testSendTabToDevice_ShowsFailureSnackbar_OnFailure() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.FAILURE_INVALID_URL);

        String expectedMessage =
                ContextUtils.getApplicationContext()
                        .getString(R.string.send_tab_to_self_post_send_failure_toast);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                expectedMessage, snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that a no-internet connection failure displays the offline failure snackbar message.
    @Test
    public void testSendTabToDevice_ShowsNoInternetSnackbar_OnNoInternetConnection() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor
                .getValue()
                .onResult(SendTabToSelfResult.FAILURE_NO_INTERNET_CONNECTION);

        String expectedMessage =
                ContextUtils.getApplicationContext()
                        .getString(R.string.send_tab_to_self_post_send_no_internet_toast);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                expectedMessage, snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that a commit timeout failure displays the offline failure snackbar message.
    @Test
    public void testSendTabToDevice_ShowsNoInternetSnackbar_OnCommitTimeout() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.FAILURE_COMMIT_TIMEOUT);

        String expectedMessage =
                ContextUtils.getApplicationContext()
                        .getString(R.string.send_tab_to_self_post_send_no_internet_toast);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                expectedMessage, snackbarCaptor.getValue().getTextForTesting().toString());
    }

    // Tests that sending multiple URLs via sendTabsToDevice aggregates their results, shows a
    // single post-send UI once all complete, and invokes the completion callback.
    @Test
    public void testSendTabsToDevice_MultipleUrls_ShowsSingleSnackbarAndCallsOnComplete() {
        String url1 = "https://www.example.com/1";
        String url2 = "https://www.example.com/2";
        Runnable onComplete = mock(Runnable.class);

        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(url1, url2),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor1 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor2 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url1),
                        eq(""),
                        callbackCaptor1.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url2),
                        eq(""),
                        callbackCaptor2.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        // First URL succeeds: UI and completion callback should not fire until second URL finishes.
        callbackCaptor1.getValue().onResult(SendTabToSelfResult.SUCCESS);
        verify(mSnackbarManager, never()).showSnackbar(any());
        verify(onComplete, never()).run();

        // Second URL is throttled (e.g. duplicate URL): overall result should still be SUCCESS and
        // show a single snackbar.
        callbackCaptor2.getValue().onResult(SendTabToSelfResult.SUCCESS_THROTTLED);
        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                snackbarCaptor.getValue().getTextForTesting().toString());
        verify(onComplete).run();
    }

    @Test
    public void testSendTabsToDevice_EmptyUrls_CallsOnCompleteImmediately() {
        Runnable onComplete = mock(Runnable.class);

        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        verify(mNativeMock, never())
                .sendTabToDevice(any(), any(), any(), any(), any(), any(), anyInt());
        verify(mSnackbarManager, never()).showSnackbar(any());
        verify(onComplete).run();
    }

    @Test
    public void testSendTabsToDevice_SuccessAndFailure_FailureWins() {
        String url1 = "https://www.example.com/1";
        String url2 = "https://www.example.com/2";
        Runnable onComplete = mock(Runnable.class);

        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(url1, url2),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor1 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor2 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url1),
                        eq(""),
                        callbackCaptor1.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url2),
                        eq(""),
                        callbackCaptor2.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        callbackCaptor1.getValue().onResult(SendTabToSelfResult.SUCCESS);
        callbackCaptor2.getValue().onResult(SendTabToSelfResult.FAILURE_COMMIT_TIMEOUT);

        String expectedMessage =
                ContextUtils.getApplicationContext()
                        .getString(R.string.send_tab_to_self_post_send_no_internet_toast);
        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                expectedMessage, snackbarCaptor.getValue().getTextForTesting().toString());
        verify(onComplete).run();
    }

    @Test
    public void testSendTabsToDevice_AllThrottled_ShowsThrottledSnackbar() {
        String url1 = "https://www.example.com/1";
        String url2 = "https://www.example.com/2";
        Runnable onComplete = mock(Runnable.class);

        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(url1, url2),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor1 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor2 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url1),
                        eq(""),
                        callbackCaptor1.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url2),
                        eq(""),
                        callbackCaptor2.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        callbackCaptor1.getValue().onResult(SendTabToSelfResult.SUCCESS_THROTTLED);
        callbackCaptor2.getValue().onResult(SendTabToSelfResult.SUCCESS_THROTTLED);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Already sent to Chrome on your Pixel 10",
                snackbarCaptor.getValue().getTextForTesting().toString());
        verify(onComplete).run();
    }

    @Test
    public void testSendTabsToDevice_TwoDifferentFailures_FirstFailureWins() {
        String url1 = "https://www.example.com/1";
        String url2 = "https://www.example.com/2";
        Runnable onComplete = mock(Runnable.class);

        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                mWebContents,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(url1, url2),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor1 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor2 =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url1),
                        eq(""),
                        callbackCaptor1.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(mWebContents),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(url2),
                        eq(""),
                        callbackCaptor2.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        callbackCaptor1.getValue().onResult(SendTabToSelfResult.FAILURE_COMMIT_TIMEOUT);
        callbackCaptor2.getValue().onResult(SendTabToSelfResult.FAILURE_INVALID_URL);

        String expectedMessage =
                ContextUtils.getApplicationContext()
                        .getString(R.string.send_tab_to_self_post_send_no_internet_toast);
        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                expectedMessage, snackbarCaptor.getValue().getTextForTesting().toString());
        verify(onComplete).run();
    }

    // Tests that when webContents is null (Direct Share) and a non-SnackbarManageable translucent
    // helper activity is on top of a PAUSED ChromeTabbedActivity, the snackbar is still shown on
    // ChromeTabbedActivity.
    @Test
    public void
            testSendTabsToDevice_NullWebContents_PausedChromeActivityBehindHelper_ShowsSnackbar() {
        mTabbedActivity.mSnackbarManager = mSnackbarManager;
        Activity helperActivity = Robolectric.buildActivity(Activity.class).get();

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.STARTED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.PAUSED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.STARTED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.RESUMED);

        Assert.assertSame(helperActivity, ApplicationStatus.getLastTrackedFocusedActivity());

        Runnable onComplete = mock(Runnable.class);
        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                /* webContents= */ null,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(URL),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(null),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        callbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        callbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                snackbarCaptor.getValue().getTextForTesting().toString());
        verify(onComplete).run();

        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.DESTROYED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
    }

    // Tests that when webContents is null (Direct Share from an external app) and
    // ChromeTabbedActivity is STOPPED in the background, we fall back to showing a Toast rather
    // than attaching a snackbar to the hidden ChromeTabbedActivity.
    @Test
    public void testSendTabsToDevice_NullWebContents_StoppedChromeActivity_ShowsToast() {
        mTabbedActivity.mSnackbarManager = mSnackbarManager;
        Activity helperActivity = Robolectric.buildActivity(Activity.class).get();

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.STOPPED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.STARTED);
        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.RESUMED);

        Runnable onComplete = mock(Runnable.class);
        SendTabToSelfAndroidBridge.sendTabsToDevice(
                mProfile,
                /* webContents= */ null,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                List.of(URL),
                TITLE,
                ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE,
                onComplete);

        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback> callbackCaptor =
                ArgumentCaptor.forClass(
                        SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);
        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(null),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        callbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET_DIRECT_SHARE));

        callbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        verify(mSnackbarManager, never()).showSnackbar(any());
        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                ShadowToast.getTextOfLatestToast());
        verify(onComplete).run();

        ApplicationStatus.onStateChangeForTesting(helperActivity, ActivityState.DESTROYED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
    }

    @Test
    public void testAttachTabLabel() {
        UserDataHost userDataHost = new UserDataHost();
        Tab tab = mock(Tab.class);
        when(tab.getUserDataHost()).thenReturn(userDataHost);

        SendTabToSelfAndroidBridge.attachTabLabel(tab, "guid", "Example Phone");

        SendTabToSelfTabCardLabelData userData =
                userDataHost.getUserData(SendTabToSelfTabCardLabelData.class);
        Assert.assertNotNull(userData);
    }

    @Test
    // Tests that the message banner (which is shown tabs are auto-opened in the background) is
    // shown correctly and that the primary action callback is triggered correctly.
    public void testShowMessageBanner() {
        // Trigger the banner display logic.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(URL));

        // Capture the enqueued PropertyModel to verify its content and action callbacks.
        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        // Verify the static properties of the banner.
        PropertyModel model = messageCaptor.getValue();
        Assert.assertEquals(
                MessageIdentifier.SEND_TAB_TO_SELF,
                model.get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        Assert.assertEquals("Link received", model.get(MessageBannerProperties.TITLE));
        Assert.assertEquals("From Pixel 10", model.get(MessageBannerProperties.DESCRIPTION));
        Assert.assertEquals("Open", model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));
        Assert.assertEquals(
                R.drawable.send_tab, model.get(MessageBannerProperties.ICON_RESOURCE_ID));

        // Verify the ON_PRIMARY_ACTION callback behavior.
        Supplier<Integer> onPrimaryAction = model.get(MessageBannerProperties.ON_PRIMARY_ACTION);

        // Set up a ChromeTabbedActivity and LayoutManager to verify that the action attempts
        // to open the tab switcher.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        mTabbedActivity.mLayoutManager = layoutManager;
        // Register the activity with ApplicationStatus so getLastTrackedFocusedActivity()
        // returns it.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Execute the primary action.
        int result = onPrimaryAction.get();

        // Verify that the banner dismisses immediately and showLayout is called to show the tab
        // switcher.
        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        verify(layoutManager).showLayout(LayoutType.HUB, true);

        // Clean up global static state.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testShowMessageBanner_ClickActionNullSelector_disabledOnDesktop_doesNotShowHub() {
        DeviceInfo.setIsDesktopForTesting(true);

        // Trigger the banner display logic.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(URL));

        // Capture the enqueued PropertyModel to verify its content and action callbacks.
        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        PropertyModel model = messageCaptor.getValue();
        Supplier<Integer> onPrimaryAction = model.get(MessageBannerProperties.ON_PRIMARY_ACTION);

        // Set up a ChromeTabbedActivity and LayoutManager to verify that the action suppresses
        // opening the tab switcher when GTS is disabled on desktop.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = null;
        // Register the activity with ApplicationStatus so getLastTrackedFocusedActivity()
        // returns it.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);
        try {
            // Execute the primary action.
            int result = onPrimaryAction.get();

            // Verify that the banner dismisses immediately and showLayout is NOT called.
            Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
            verify(layoutManager, never()).showLayout(eq(LayoutType.HUB), anyBoolean());
        } finally {
            // Clean up global static state.
            ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
            MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void testShowMessageBanner_ClickActionSingleTab_OpensTab() {
        // Trigger message banner display.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(URL));

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        Supplier<Integer> onPrimaryAction =
                messageCaptor.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION);

        // Mock Activity elements.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);

        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        // Create a single tab matching search criteria.
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(100);
        when(tab.getUrl()).thenReturn(new GURL(URL));
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);
        SendTabToSelfAndroidBridge.attachTabLabel(tab, "guid", "Pixel 10");
        Assert.assertNotNull(SendTabToSelfTabCardLabelData.get(tab));

        when(normalTabModel.getCount()).thenReturn(1);
        when(normalTabModel.getTabAt(0)).thenReturn(tab);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Execute primary action.
        int result = onPrimaryAction.get();

        // Verify result: return immediately to stay on the page.
        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        // Verify tab is selected (index 0 for id 100).
        verify(normalTabModel).setIndex(eq(0), eq(TabSelectionType.FROM_USER));
        // Verify label data was removed and entry was marked as activated.
        Assert.assertNull(SendTabToSelfTabCardLabelData.get(tab));
        verify(mNativeMock)
                .markEntryActivated(
                        eq(mProfile),
                        eq("guid"),
                        eq(ShareActivatedEntryPoint.MOBILE_MESSAGE_BANNER));
        verify(mMetricsRecorderMock, never()).recordOpenedInNativeApp(anyInt());
        // Verify that the tab switcher is not opened.
        verify(layoutManager, never()).showLayout(any(Integer.class), any(Boolean.class));

        // Clean up.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    public void testShowMessageBanner_ClickActionMultipleTabs_OpensNewestTab() {
        // Trigger message banner display.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 2, GURL.emptyGURL());

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        Assert.assertEquals(
                "2 links received", messageCaptor.getValue().get(MessageBannerProperties.TITLE));

        Supplier<Integer> onPrimaryAction =
                messageCaptor.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION);

        // Mock Activity elements.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);

        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        // Create two tabs matching search criteria, with different timestamps.
        // The second tab was added later (higher timestamp).
        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(101);
        when(tab1.getUrl()).thenReturn(new GURL("https://www.example.com/1"));
        UserDataHost userDataHost1 = new UserDataHost();
        when(tab1.getUserDataHost()).thenReturn(userDataHost1);
        SendTabToSelfAndroidBridge.attachTabLabel(tab1, "guid1", "Pixel 10");
        // Manipulate timestamp to make it older (e.g. 10s ago).
        SendTabToSelfTabCardLabelData data1 =
                userDataHost1.getUserData(SendTabToSelfTabCardLabelData.class);
        data1.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 10000);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.getUrl()).thenReturn(new GURL("https://www.example.com/2"));
        UserDataHost userDataHost2 = new UserDataHost();
        when(tab2.getUserDataHost()).thenReturn(userDataHost2);
        SendTabToSelfAndroidBridge.attachTabLabel(tab2, "guid2", "Pixel 10");
        // Maintain a newer timestamp on tab2 (e.g. 5s ago).
        SendTabToSelfTabCardLabelData data2 =
                userDataHost2.getUserData(SendTabToSelfTabCardLabelData.class);
        data2.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 5000);

        when(normalTabModel.getCount()).thenReturn(2);
        when(normalTabModel.getTabAt(0)).thenReturn(tab1);
        when(normalTabModel.getTabAt(1)).thenReturn(tab2);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Execute primary action.
        int result = onPrimaryAction.get();

        // Verify result.
        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        // Verify newest tab is selected (index 1 / id 102).
        verify(normalTabModel).setIndex(eq(1), eq(TabSelectionType.FROM_USER));
        // Verify older tab (id 101) is NEVER selected.
        verify(normalTabModel, never()).setIndex(eq(0), any(Integer.class));
        // Verify newest tab label was removed, while older tab label remains.
        Assert.assertNull(SendTabToSelfTabCardLabelData.get(tab2));
        Assert.assertNotNull(SendTabToSelfTabCardLabelData.get(tab1));
        // Verify newest tab entry was marked as activated via snackbar, but older tab was not.
        verify(mNativeMock)
                .markEntryActivated(
                        eq(mProfile),
                        eq("guid2"),
                        eq(ShareActivatedEntryPoint.MOBILE_MESSAGE_BANNER));
        verify(mNativeMock, never()).markEntryActivated(any(), eq("guid1"), any(Integer.class));
        // Verify that the tab switcher is not opened.
        verify(layoutManager, never()).showLayout(any(Integer.class), any(Boolean.class));

        // Clean up.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    public void testShowMessageBanner_ClickActionMultipleTabs_SameTimestamp_OpensLastTab() {
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 2, GURL.emptyGURL());

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        Supplier<Integer> onPrimaryAction =
                messageCaptor.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION);

        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        long sharedTimestampMs = System.currentTimeMillis();

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(101);
        when(tab1.getUrl()).thenReturn(new GURL("https://www.example.com/1"));
        UserDataHost userDataHost1 = new UserDataHost();
        when(tab1.getUserDataHost()).thenReturn(userDataHost1);
        SendTabToSelfAndroidBridge.attachTabLabel(tab1, "guid1", "Pixel 10");
        userDataHost1
                .getUserData(SendTabToSelfTabCardLabelData.class)
                .setAdditionTimestampMsForTesting(sharedTimestampMs);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.getUrl()).thenReturn(new GURL("https://www.example.com/2"));
        UserDataHost userDataHost2 = new UserDataHost();
        when(tab2.getUserDataHost()).thenReturn(userDataHost2);
        SendTabToSelfAndroidBridge.attachTabLabel(tab2, "guid2", "Pixel 10");
        userDataHost2
                .getUserData(SendTabToSelfTabCardLabelData.class)
                .setAdditionTimestampMsForTesting(sharedTimestampMs);

        Tab tab3 = mock(Tab.class);
        when(tab3.getId()).thenReturn(103);
        when(tab3.getUrl()).thenReturn(new GURL("https://www.example.com/3"));
        UserDataHost userDataHost3 = new UserDataHost();
        when(tab3.getUserDataHost()).thenReturn(userDataHost3);
        SendTabToSelfAndroidBridge.attachTabLabel(tab3, "guid3", "Pixel 10");
        userDataHost3
                .getUserData(SendTabToSelfTabCardLabelData.class)
                .setAdditionTimestampMsForTesting(sharedTimestampMs - 5000);

        when(normalTabModel.getCount()).thenReturn(3);
        when(normalTabModel.getTabAt(0)).thenReturn(tab1);
        when(normalTabModel.getTabAt(1)).thenReturn(tab2);
        when(normalTabModel.getTabAt(2)).thenReturn(tab3);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);
        try {
            int result = onPrimaryAction.get();

            Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
            verify(normalTabModel).setIndex(eq(1), eq(TabSelectionType.FROM_USER));
            verify(normalTabModel, never()).setIndex(eq(0), any(Integer.class));
            verify(normalTabModel, never()).setIndex(eq(2), any(Integer.class));
            Assert.assertNull(SendTabToSelfTabCardLabelData.get(tab2));
            Assert.assertNotNull(SendTabToSelfTabCardLabelData.get(tab1));
            Assert.assertNotNull(SendTabToSelfTabCardLabelData.get(tab3));
            verify(mNativeMock)
                    .markEntryActivated(
                            eq(mProfile),
                            eq("guid2"),
                            eq(ShareActivatedEntryPoint.MOBILE_MESSAGE_BANNER));
            verify(mNativeMock, never()).markEntryActivated(any(), eq("guid1"), any(Integer.class));
            verify(mNativeMock, never()).markEntryActivated(any(), eq("guid3"), any(Integer.class));
        } finally {
            ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
            MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
        }
    }

    @Test
    public void testShowMessageBanner_ClickActionNoMatchingTabs_DoesNothing() {
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(URL));

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        Supplier<Integer> onPrimaryAction =
                messageCaptor.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION);

        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(100);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);
        // No SendTabToSelfTabCardLabelData attached.

        when(normalTabModel.getCount()).thenReturn(1);
        when(normalTabModel.getTabAt(0)).thenReturn(tab);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        int result = onPrimaryAction.get();

        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        verify(normalTabModel, never()).setIndex(any(Integer.class), any(Integer.class));
        verify(mNativeMock, never()).markEntryActivated(any(), any(), any(Integer.class));

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testShowMessageBanner_InOverviewMode_DoesNotShow() {
        mTabbedActivity.mIsInOverviewMode = true;

        // Trigger the banner display logic.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(URL));

        // Verify banner was never enqueued.
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testLabelObservers() {
        Tab tab = mock(Tab.class);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);

        SendTabToSelfAndroidBridge.LabelObjectObserver observer =
                mock(SendTabToSelfAndroidBridge.LabelObjectObserver.class);

        SendTabToSelfAndroidBridge.addLabelObserver(observer);
        try {
            SendTabToSelfAndroidBridge.attachTabLabel(tab, "guid", "Example Phone");
            verify(observer).onLabelAttached(tab);
        } finally {
            SendTabToSelfAndroidBridge.removeLabelObserver(observer);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testLabelObservers_FeatureDisabled() {
        Tab tab = mock(Tab.class);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);

        SendTabToSelfAndroidBridge.LabelObjectObserver observer =
                mock(SendTabToSelfAndroidBridge.LabelObjectObserver.class);

        SendTabToSelfAndroidBridge.addLabelObserver(observer);
        try {
            SendTabToSelfAndroidBridge.attachTabLabel(tab, "guid", "Example Phone");
            verify(observer, never()).onLabelAttached(any());
        } finally {
            SendTabToSelfAndroidBridge.removeLabelObserver(observer);
        }
    }

    // Tests that a fallback `Toast` is displayed on success when no `SnackbarManager` is available.
    @Test
    public void testSendTabToDevice_ShowsToast_WhenSnackbarManagerUnavailable() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                null,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(null),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.SUCCESS);

        Assert.assertEquals(
                "Sent to Chrome on your Pixel 10 • test@gmail.com",
                ShadowToast.getTextOfLatestToast());
    }

    // Tests that a fallback `Toast` is displayed on failure when no `SnackbarManager` is available.
    @Test
    public void testSendTabToDevice_ShowsToast_OnFailure_WhenSnackbarManagerUnavailable() {
        ArgumentCaptor<SendTabToSelfAndroidBridge.CommitConfirmationCallback>
                confirmationCallbackCaptor =
                        ArgumentCaptor.forClass(
                                SendTabToSelfAndroidBridge.CommitConfirmationCallback.class);

        SendTabToSelfAndroidBridge.sendTabToDevice(
                mProfile,
                null,
                TARGET_DEVICE_SYNC_CACHE_GUID,
                "Pixel 10",
                URL,
                TITLE,
                ShareEntryPoint.SHARE_SHEET);

        verify(mNativeMock)
                .sendTabToDevice(
                        eq(mProfile),
                        eq(null),
                        eq(TARGET_DEVICE_SYNC_CACHE_GUID),
                        eq(URL),
                        eq(TITLE),
                        confirmationCallbackCaptor.capture(),
                        eq(ShareEntryPoint.SHARE_SHEET));

        confirmationCallbackCaptor.getValue().onResult(SendTabToSelfResult.FAILURE_INVALID_URL);

        Assert.assertEquals("Something went wrong. Try again.", ShadowToast.getTextOfLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void testShowMessageBanner_ClickAction_OpensNativeAppWhenAvailable() {
        String url = "https://www.example.com/app/path";

        // Register a specialized handler.
        addSpecializedHandler("Example App");

        // Mock Activity elements.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);

        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(100);
        when(tab.getUrl()).thenReturn(new GURL(url));
        when(tab.getProfile()).thenReturn(mProfile);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);
        SendTabToSelfAndroidBridge.attachTabLabel(tab, "guid", "Pixel 10");

        when(normalTabModel.getCount()).thenReturn(1);
        when(normalTabModel.getTabAt(0)).thenReturn(tab);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Trigger message banner display.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 1, new GURL(url));

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        Assert.assertEquals(
                "Open in Example App • From Pixel 10",
                messageCaptor.getValue().get(MessageBannerProperties.DESCRIPTION));
        Assert.assertEquals(
                "Open", messageCaptor.getValue().get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));

        var onPrimaryAction =
                messageCaptor.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION);

        int result = onPrimaryAction.get();

        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        // Verify native app is launched instead of setting tab index.
        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        Assert.assertNotNull(startedIntent);
        Assert.assertEquals(Intent.ACTION_VIEW, startedIntent.getAction());
        Assert.assertEquals(url, startedIntent.getDataString());
        verify(normalTabModel, never()).setIndex(any(Integer.class), any(Integer.class));
        verify(mNativeMock)
                .markEntryActivated(
                        eq(mProfile),
                        eq("guid"),
                        eq(ShareActivatedEntryPoint.MOBILE_MESSAGE_BANNER));
        verify(mMetricsRecorderMock)
                .recordOpenedInNativeApp(NativeAppOpenEntryPoint.LINK_RECEIVED_MESSAGE_BANNER);
        Assert.assertNull(userDataHost.getUserData(SendTabToSelfTabCardLabelData.class));

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void
            testShowMessageBanner_ClickActionMultipleTabs_WithMatchingApp_OpensTabAndShowsSecondaryBanner() {
        String url1 = "https://www.example.com/app/path1";
        String url2 = "https://www.example.com/app/path2";

        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());

        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = "com.example.app";
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = "com.example.app";
        packageInfo.applicationInfo.nonLocalizedLabel = "Example App";
        packageInfo.applicationInfo.icon = android.R.drawable.sym_def_app_icon;
        shadowPackageManager.installPackage(packageInfo);
        addSpecializedHandler(/* appLabel= */ null);

        // Mock Activity elements.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);

        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(101);
        when(tab1.getUrl()).thenReturn(new GURL(url1));
        when(tab1.getProfile()).thenReturn(mProfile);
        UserDataHost userDataHost1 = new UserDataHost();
        when(tab1.getUserDataHost()).thenReturn(userDataHost1);
        SendTabToSelfAndroidBridge.attachTabLabel(tab1, "guid1", "Pixel 10");
        SendTabToSelfTabCardLabelData data1 =
                userDataHost1.getUserData(SendTabToSelfTabCardLabelData.class);
        data1.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 10000);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.getUrl()).thenReturn(new GURL(url2));
        when(tab2.getProfile()).thenReturn(mProfile);
        when(tab2.getWebContents()).thenReturn(mWebContents);
        when(tab2.getWindowAndroid()).thenReturn(mWindowAndroid);
        UserDataHost userDataHost2 = new UserDataHost();
        when(tab2.getUserDataHost()).thenReturn(userDataHost2);
        SendTabToSelfAndroidBridge.attachTabLabel(tab2, "guid2", "Pixel 10");
        SendTabToSelfTabCardLabelData data2 =
                userDataHost2.getUserData(SendTabToSelfTabCardLabelData.class);
        data2.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 5000);

        when(normalTabModel.getCount()).thenReturn(2);
        when(normalTabModel.getTabAt(0)).thenReturn(tab1);
        when(normalTabModel.getTabAt(1)).thenReturn(tab2);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Trigger message banner display for multiple tabs.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 2, GURL.emptyGURL());

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        PropertyModel model = messageCaptor.getValue();
        Assert.assertEquals("2 links received", model.get(MessageBannerProperties.TITLE));
        // Primary button should still say "Open" even though matching app is available.
        Assert.assertEquals("Open", model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));

        Supplier<Integer> onPrimaryAction = model.get(MessageBannerProperties.ON_PRIMARY_ACTION);

        int result = onPrimaryAction.get();

        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        // Verify newest tab is selected (index 1) and native app metric is not recorded yet.
        verify(normalTabModel).setIndex(eq(1), eq(TabSelectionType.FROM_USER));
        verify(mMetricsRecorderMock, never()).recordOpenedInNativeApp(anyInt());
        // Verify secondary message banner was enqueued on WebContents.
        ArgumentCaptor<PropertyModel> secondaryMessageCaptor =
                ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher)
                .enqueueMessage(
                        secondaryMessageCaptor.capture(),
                        eq(mWebContents),
                        eq(MessageScopeType.WEB_CONTENTS),
                        eq(false));
        PropertyModel secondaryModel = secondaryMessageCaptor.getValue();
        Assert.assertEquals(
                MessageIdentifier.SEND_TAB_TO_SELF,
                secondaryModel.get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        Assert.assertEquals(
                "From Pixel 10", secondaryModel.get(MessageBannerProperties.DESCRIPTION));

        // Clicking the secondary banner opens the native app and records the continue-to-app
        // entry point.
        int secondaryResult = secondaryModel.get(MessageBannerProperties.ON_PRIMARY_ACTION).get();
        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, secondaryResult);
        verify(mMetricsRecorderMock)
                .recordOpenedInNativeApp(NativeAppOpenEntryPoint.CONTINUE_TO_APP_MESSAGE_BANNER);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void
            testShowMessageBanner_ClickActionMultipleTabs_WithoutMatchingApp_OpensTabAndShowsNoBanner() {
        String url1 = "https://www.example.com/1";
        String url2 = "https://www.example.com/2";

        // Mock Activity elements.
        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        TabModelSelector tabModelSelector = mock(TabModelSelector.class);
        TabModel normalTabModel = mock(TabModel.class);

        mTabbedActivity.mLayoutManager = layoutManager;
        mTabbedActivity.mTabModelSelector = tabModelSelector;
        when(tabModelSelector.getModel(false)).thenReturn(normalTabModel);
        when(normalTabModel.getProfile()).thenReturn(mProfile);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(101);
        when(tab1.getUrl()).thenReturn(new GURL(url1));
        when(tab1.getProfile()).thenReturn(mProfile);
        UserDataHost userDataHost1 = new UserDataHost();
        when(tab1.getUserDataHost()).thenReturn(userDataHost1);
        SendTabToSelfAndroidBridge.attachTabLabel(tab1, "guid1", "Pixel 10");
        SendTabToSelfTabCardLabelData data1 =
                userDataHost1.getUserData(SendTabToSelfTabCardLabelData.class);
        data1.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 10000);

        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(102);
        when(tab2.getUrl()).thenReturn(new GURL(url2));
        when(tab2.getProfile()).thenReturn(mProfile);
        when(tab2.getWebContents()).thenReturn(mWebContents);
        when(tab2.getWindowAndroid()).thenReturn(mWindowAndroid);
        UserDataHost userDataHost2 = new UserDataHost();
        when(tab2.getUserDataHost()).thenReturn(userDataHost2);
        SendTabToSelfAndroidBridge.attachTabLabel(tab2, "guid2", "Pixel 10");
        SendTabToSelfTabCardLabelData data2 =
                userDataHost2.getUserData(SendTabToSelfTabCardLabelData.class);
        data2.setAdditionTimestampMsForTesting(System.currentTimeMillis() - 5000);

        when(normalTabModel.getCount()).thenReturn(2);
        when(normalTabModel.getTabAt(0)).thenReturn(tab1);
        when(normalTabModel.getTabAt(1)).thenReturn(tab2);

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.CREATED);

        // Trigger message banner display for multiple tabs.
        SendTabToSelfAndroidBridge.showMessageBanner(mWebContents, "Pixel 10", 2, GURL.emptyGURL());

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(messageCaptor.capture(), eq(false));

        PropertyModel model = messageCaptor.getValue();
        Assert.assertEquals("2 links received", model.get(MessageBannerProperties.TITLE));
        Assert.assertEquals("Open", model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));

        Supplier<Integer> onPrimaryAction = model.get(MessageBannerProperties.ON_PRIMARY_ACTION);

        int result = onPrimaryAction.get();

        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);
        // Verify newest tab is selected (index 1).
        verify(normalTabModel).setIndex(eq(1), eq(TabSelectionType.FROM_USER));
        // Verify no secondary message banner was enqueued.
        verify(mMessageDispatcher, never())
                .enqueueMessage(any(), any(), eq(MessageScopeType.WEB_CONTENTS), anyBoolean());

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity, ActivityState.DESTROYED);
        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void testShowOpenInAppMessageBanner() {
        String url = "https://www.example.com/app/path";

        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());

        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = "com.example.app";
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = "com.example.app";
        packageInfo.applicationInfo.nonLocalizedLabel = "Example App";
        packageInfo.applicationInfo.icon = android.R.drawable.sym_def_app_icon;
        shadowPackageManager.installPackage(packageInfo);
        addSpecializedHandler(/* appLabel= */ null);

        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(url));
        when(tab.getWebContents()).thenReturn(mWebContents);
        when(tab.getWindowAndroid()).thenReturn(mWindowAndroid);

        SendTabToSelfAndroidBridge.maybeShowOpenInAppMessageBanner(tab, "Pixel 10");

        ArgumentCaptor<PropertyModel> messageCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher)
                .enqueueMessage(
                        messageCaptor.capture(),
                        eq(mWebContents),
                        eq(MessageScopeType.WEB_CONTENTS),
                        eq(false));

        PropertyModel model = messageCaptor.getValue();
        Assert.assertEquals(
                MessageIdentifier.SEND_TAB_TO_SELF,
                model.get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        Assert.assertEquals("From Pixel 10", model.get(MessageBannerProperties.DESCRIPTION));

        var onPrimaryAction = model.get(MessageBannerProperties.ON_PRIMARY_ACTION);
        int result = onPrimaryAction.get();
        Assert.assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, result);

        Intent startedIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedActivity();
        Assert.assertNotNull(startedIntent);
        Assert.assertEquals(url, startedIntent.getDataString());
        verify(mMetricsRecorderMock)
                .recordOpenedInNativeApp(NativeAppOpenEntryPoint.CONTINUE_TO_APP_MESSAGE_BANNER);

        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP)
    public void testShowOpenInAppMessageBanner_NoMatchingApp_DoesNotShowBanner() {
        String url = "https://www.example.com/no-app";

        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(new GURL(url));
        when(tab.getWebContents()).thenReturn(mWebContents);
        when(tab.getWindowAndroid()).thenReturn(mWindowAndroid);

        SendTabToSelfAndroidBridge.maybeShowOpenInAppMessageBanner(tab, "Pixel 10");

        verify(mMessageDispatcher, never()).enqueueMessage(any(), any(), anyInt(), anyBoolean());

        MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
    }
}
