// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.HandoffActivityData;
import android.app.HandoffActivityDataRequestInfo;
import android.app.HandoffActivityParams;
import android.app.admin.DevicePolicyManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.os.UserManager;
import android.provider.Browser;
import android.util.Base64;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.blink.mojom.TextFragmentReceiver;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ExternalIntentUrlChecker;
import org.chromium.chrome.browser.ExternalIntentUrlCheckerJni;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.share.send_tab_to_self.PageContextBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.PageContextBridgeJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link HandoffController}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = HandoffUtils.HANDOFF_SDK_VERSION)
@EnableFeatures(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF)
public class HandoffControllerUnitTest {
    private static final String FORM_URL = "https://example.com/form";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public final FakeTimeTestRule mFakeTime = new FakeTimeTestRule();

    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private Tab mTab;
    @Mock private ExternalIntentUrlChecker.Natives mExternalIntentUrlCheckerJni;
    @Mock private HandoffBridge.Natives mHandoffBridgeJni;
    @Mock private PageContextBridge.Natives mPageContextBridgeJni;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mMainFrame;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TextFragmentReceiver.Proxy mTextFragmentReceiver;
    @Mock private RenderCoordinatesImpl mRenderCoordinates;
    @Mock private GestureListenerManagerImpl mGestureListenerManager;

    private Activity mActivity;
    private ActivityTabProvider mActivityTabProvider;
    private HandoffController mController;
    private UserActionTester mUserActionTester;

    @Before
    // Spying real Activity to verify final setHandoffEnabled calls (Activity shadows are
    // disallowed).
    @SuppressWarnings("DoNotMock")
    public void setUp() {
        mUserActionTester = new UserActionTester();

        ExternalIntentUrlCheckerJni.setInstanceForTesting(mExternalIntentUrlCheckerJni);
        HandoffBridgeJni.setInstanceForTesting(mHandoffBridgeJni);
        PageContextBridgeJni.setInstanceForTesting(mPageContextBridgeJni);
        RenderCoordinatesImpl.setInstanceForTesting(mRenderCoordinates);
        GestureListenerManagerImpl.setInstanceForTesting(mGestureListenerManager);

        mActivity = spy(Robolectric.buildActivity(Activity.class).get());
        mActivityTabProvider = new ActivityTabProvider();

        lenient().when(mTab.getUrl()).thenReturn(new GURL("https://example.com"));

        // By default, standard web URLs are safe.
        lenient()
                .when(mExternalIntentUrlCheckerJni.validateUrl(any()))
                .thenAnswer(
                        invocation -> {
                            GURL url = invocation.getArgument(0);
                            return url.getScheme().equals("https")
                                    || url.getScheme().equals("http");
                        });

        mActivityTabProvider.setForTesting(mTab);
    }

    private void initializeController() {
        mController =
                new HandoffController(
                        mActivity, mActivityLifecycleDispatcher, mActivityTabProvider);
        ShadowLooper.idleMainLooper();
    }

    private void setUpExtractableWebContents() {
        when(mTab.isHidden()).thenReturn(false);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.isDestroyed()).thenReturn(false);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        when(mWebContents.getMainFrame()).thenReturn(mMainFrame);
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(50);
        when(mMainFrame.isRenderFrameLive()).thenReturn(true);
        when(mMainFrame.getInterfaceToRendererFrame(TextFragmentReceiver.MANAGER))
                .thenReturn(mTextFragmentReceiver);
    }

    private void simulateExtractedTextFragment(String selector) {
        ShadowLooper.idleMainLooper(
                HandoffScrollDelegate.FETCH_TEXT_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        ArgumentCaptor<TextFragmentReceiver.RequestSelectorForViewportCenter_Response> captor =
                ArgumentCaptor.forClass(
                        TextFragmentReceiver.RequestSelectorForViewportCenter_Response.class);
        verify(mTextFragmentReceiver, atLeastOnce())
                .requestSelectorForViewportCenter(captor.capture());
        captor.getValue().call(selector, /* error= */ 0, /* readyStatus= */ 0);
    }

    private void disallowHandoffByPolicy() {
        DevicePolicyManager devicePolicyManager =
                mActivity.getSystemService(DevicePolicyManager.class);
        ComponentName admin = new ComponentName(mActivity, "TestDeviceAdminReceiver");
        shadowOf(devicePolicyManager).setActiveAdmin(admin);
        devicePolicyManager.addUserRestriction(admin, UserManager.DISALLOW_TASK_CONTINUITY_HANDOFF);
    }

    private void allowHandoffByPolicy() {
        DevicePolicyManager devicePolicyManager =
                mActivity.getSystemService(DevicePolicyManager.class);
        ComponentName admin = new ComponentName(mActivity, "TestDeviceAdminReceiver");
        devicePolicyManager.clearUserRestriction(
                admin, UserManager.DISALLOW_TASK_CONTINUITY_HANDOFF);
    }

    @Test
    public void testUpdateHandoffState_Initialization_Enabled() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher("Android.Handoff.Enabled.TabSwitch", true);
        initializeController();

        ArgumentCaptor<HandoffActivityParams> paramsCaptor =
                ArgumentCaptor.forClass(HandoffActivityParams.class);
        verify(mActivity, times(1)).setHandoffEnabled(eq(true), paramsCaptor.capture());
        verify(mActivity, times(1)).setHandoffEnabled(anyBoolean(), any());
        assertNotNull(paramsCaptor.getValue());
        assertTrue(paramsCaptor.getValue().isAllowHandoffWithoutPackageInstalled());
        assertTrue(mActivity.isHandoffEnabled());
        watcher.assertExpected();
    }

    @Test
    public void testUpdateHandoffState_StandardWebUrl_Enabled() {
        when(mTab.getUrl()).thenReturn(new GURL("https://google.com"));
        initializeController();

        verifySingleHandoffUpdate(true);
    }

    @Test
    public void testUpdateHandoffState_Initialization_Incognito_Disabled() {
        when(mTab.isIncognitoBranded()).thenReturn(true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Handoff.Enabled.TabSwitch")
                        .build();
        initializeController();

        verifySingleHandoffUpdate(false);
        watcher.assertExpected();
    }

    @Test
    public void testUpdateHandoffState_Initialization_Policy_Disabled() {
        disallowHandoffByPolicy();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Handoff.Enabled.TabSwitch")
                        .build();
        initializeController();

        verifySingleHandoffUpdate(false);
        watcher.assertExpected();
    }

    @Test
    public void testOnObservingDifferentTab_Enabled() {
        when(mTab.isIncognitoBranded()).thenReturn(true);
        initializeController();
        assertFalse(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        Tab tabB = mock(Tab.class);
        when(tabB.isIncognitoBranded()).thenReturn(false);
        when(tabB.getUrl()).thenReturn(new GURL("https://google.com"));

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher("Android.Handoff.Enabled.TabSwitch", true);

        mActivityTabProvider.setForTesting(tabB);
        ShadowLooper.idleMainLooper();

        verifySingleHandoffUpdate(true);
        watcher.assertExpected();
    }

    @Test
    public void testUpdateHandoffState_UnsafeUrl_Disabled() {
        when(mTab.getUrl()).thenReturn(new GURL("chrome://settings"));
        initializeController();

        verifySingleHandoffUpdate(false);
    }

    @Test
    public void testUpdateHandoffState_SafeInternalUrl_Enabled() {
        when(mTab.getUrl()).thenReturn(new GURL("chrome://dino"));
        initializeController();

        verifySingleHandoffUpdate(true);
    }

    @Test
    public void testUpdateHandoffState_FileUrl_Disabled() {
        when(mTab.getUrl()).thenReturn(new GURL("file:///sdcard/test.html"));
        initializeController();

        verifySingleHandoffUpdate(false);
    }

    @Test
    public void testUpdateHandoffState_ContentUrl_Disabled() {
        when(mTab.getUrl()).thenReturn(new GURL("content://com.example.provider/file"));
        initializeController();

        verifySingleHandoffUpdate(false);
    }

    @Test
    public void testUpdateHandoffState_PdfUrl_Disabled() {
        when(mTab.getUrl())
                .thenReturn(
                        new GURL(
                                "chrome-native://pdf/"
                                    + "link?url=content%3A%2F%2Fcom.example.provider%2Ffile.pdf"));
        initializeController();

        verifySingleHandoffUpdate(false);
    }

    @Test
    public void testOnHandoffActivityDataRequested_UnsafeUrl_ReturnsNull() {
        initializeController();
        when(mTab.getUrl()).thenReturn(new GURL("chrome://flags"));

        assertNull(requestHandoffData());
    }

    @Test
    public void testOnHandoffActivityDataRequested_Success() {
        initializeController();
        HandoffActivityData data = requestHandoffData();

        verifyHandoffDataWithoutPageContext(data, "https://example.com/");
        assertTrue(mUserActionTester.getActions().contains("HandoffDataRequested"));
    }

    @Test
    public void testOnHandoffActivityDataRequested_WithFormFields_PassesPageContext() {
        initializeController();
        byte[] expectedPageContext = new byte[IntentHandler.MAX_HANDOFF_PAGE_CONTEXT_BYTES];
        expectedPageContext[0] = 42;
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mHandoffBridgeJni.extractPageContext(mWebContents)).thenReturn(expectedPageContext);

        HandoffActivityData data = requestHandoffData();

        PersistableBundle extras =
                assertBaseHandoffData(
                        data,
                        HandoffController.HANDOFF_INTENT_DISPATCHER_CLASS_NAME,
                        "https://example.com/");
        assertEquals(
                Base64.encodeToString(expectedPageContext, Base64.NO_WRAP),
                extras.getString(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));

        Intent receivedIntent = new Intent().putExtras(new Bundle(extras));
        assertArrayEquals(expectedPageContext, IntentHandler.getHandoffPageContext(receivedIntent));
    }

    @Test
    public void testOnHandoffActivityDataRequested_EmptyFormFields_PassesNullPageContext() {
        initializeController();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mHandoffBridgeJni.extractPageContext(mWebContents)).thenReturn(new byte[0]);

        HandoffActivityData data = requestHandoffData();

        verifyHandoffDataWithoutPageContext(data, "https://example.com/");
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF_PROPAGATE_FORM_FIELDS)
    public void testOnHandoffActivityDataRequested_PropagateFormFieldsDisabled_SkipsExtraction() {
        setUpExtractableWebContents();
        initializeController();
        simulateExtractedTextFragment("hello%20world");

        HandoffActivityData data = requestHandoffData();

        verify(mHandoffBridgeJni, never()).extractPageContext(any());
        verifyHandoffDataWithoutPageContext(data, "https://example.com/#:~:text=hello%20world");
    }

    @Test
    public void testOnHandoffActivityDataRequested_ExceedsMaxPayloadSize_PassesNullPageContext() {
        initializeController();
        byte[] oversizedPageContext = new byte[IntentHandler.MAX_HANDOFF_PAGE_CONTEXT_BYTES + 1];
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mHandoffBridgeJni.extractPageContext(mWebContents)).thenReturn(oversizedPageContext);

        HandoffActivityData data = requestHandoffData();

        verifyHandoffDataWithoutPageContext(data, "https://example.com/");
    }

    @Test
    public void testExtractPageContext_DestroyedOrNullWebContents_SkipsJni() {
        assertNull(HandoffBridge.extractPageContext(null));

        when(mWebContents.isDestroyed()).thenReturn(true);
        assertNull(HandoffBridge.extractPageContext(mWebContents));
        verify(mHandoffBridgeJni, never()).extractPageContext(any());
    }

    @Test
    public void testOnHandoffActivityDataRequested_WithTextFragment_AppendsFragment() {
        // 1. Simulate a scrolled tab (scrollY = 50) where Blink extracts "hello%20world".
        setUpExtractableWebContents();
        initializeController();
        simulateExtractedTextFragment("hello%20world");

        // 2. Request Handoff payload and verify "#:~:text=hello%20world" is appended to the URL.
        HandoffActivityData data = requestHandoffData();

        verifyHandoffDataWithoutPageContext(data, "https://example.com/#:~:text=hello%20world");
    }

    @Test
    public void testDestroy_CleansUpRetentionDelegates() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        initializeController();

        mController.destroy();

        verify(mGestureListenerManager).removeListener(any());
    }

    @Test
    public void testOnHandoffActivityDataRequested_IncognitoTab_ReturnsNull() {
        initializeController();
        when(mTab.isIncognitoBranded()).thenReturn(true);

        assertNull(requestHandoffData());
    }

    @Test
    public void testOnHandoffActivityDataRequested_Policy_Disabled_ReturnsNull() {
        initializeController();
        disallowHandoffByPolicy();

        assertNull(requestHandoffData());
    }

    @Test
    public void testOnHandoffActivityDataRequested_NoTab_ReturnsNull() {
        initializeController();
        mActivityTabProvider.setForTesting(null);

        assertNull(requestHandoffData());
    }

    @Test
    public void testTabSwitchToIncognito_DisablesHandoff() {
        initializeController();
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        Tab incognitoTab = mock(Tab.class);
        when(incognitoTab.isIncognitoBranded()).thenReturn(true);

        mActivityTabProvider.setForTesting(incognitoTab);
        ShadowLooper.idleMainLooper();

        verifySingleHandoffUpdate(false);
        assertTrue(mUserActionTester.getActions().contains("HandoffDisabled"));
    }

    @Test
    public void testTabSwitchBetweenDisabledTabs_SkipsRedundantIpc() {
        when(mTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        initializeController();
        assertFalse(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        Tab secondInternalTab = mock(Tab.class);
        when(secondInternalTab.isIncognitoBranded()).thenReturn(false);
        when(secondInternalTab.getUrl()).thenReturn(new GURL("chrome://settings"));

        mActivityTabProvider.setForTesting(secondInternalTab);
        ShadowLooper.idleMainLooper();

        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testUpdateHandoffState_Initialization_NullTab_SyncsDisabled() {
        mActivityTabProvider.setForTesting(null);
        initializeController();

        verifySingleHandoffUpdate(false);
        clearInvocations(mActivity);

        Tab internalTab = mock(Tab.class);
        when(internalTab.isIncognitoBranded()).thenReturn(false);
        when(internalTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        mActivityTabProvider.setForTesting(internalTab);
        ShadowLooper.idleMainLooper();

        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testOnUrlUpdated_MultipleTimes_SameUrl_TriggersOnlyOneUpdate() {
        when(mTab.getUrl()).thenReturn(new GURL("chrome://settings"));
        initializeController();
        assertFalse(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        GURL newUrl = new GURL("https://new.url");
        when(mTab.getUrl()).thenReturn(newUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.Enabled.UrlNavigation", true);
        mController.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        ShadowLooper.idleMainLooper();
        watcher.assertExpected();

        mController.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        ShadowLooper.idleMainLooper();

        // Now, multiple onUrlUpdated calls with same URL should only trigger one update.
        verifySingleHandoffUpdate(true);
    }

    @Test
    public void testOnUrlUpdated_AfterTabSwitch_TriggersOnlyOneUpdate() {
        initializeController();
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // 2. Switch to Tab B (URL: google.com)
        Tab tabB = mock(Tab.class);
        when(tabB.getUrl()).thenReturn(new GURL("https://google.com"));

        mActivityTabProvider.setForTesting(tabB);
        ShadowLooper.idleMainLooper();

        // Verify toggle - Force a state reset by toggling to false before re-enabling Handoff.
        // Handoff is already enabled, so it should reset.
        InOrder inOrder = inOrder(mActivity);
        inOrder.verify(mActivity).setHandoffEnabled(false, null);
        inOrder.verify(mActivity).setHandoffEnabled(eq(true), any(HandoffActivityParams.class));
        verify(mActivity, times(2)).setHandoffEnabled(anyBoolean(), any());
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // 3. onUrlUpdated fires for Tab B.
        // It should be deduplicated because onObservingDifferentTab already set mTabLastUrlSeen to
        // google.com.
        mController.getActiveTabObserverForTesting().onUrlUpdated(tabB);
        ShadowLooper.idleMainLooper();
        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testOnUrlUpdated_AfterIncognitoToggle_NotTriggered() {
        initializeController();
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // 2. Switch to an incognito tab (disables handoff).
        Tab incognitoTab = mock(Tab.class);
        when(incognitoTab.isIncognitoBranded()).thenReturn(true);
        mActivityTabProvider.setForTesting(incognitoTab);
        ShadowLooper.idleMainLooper();
        verifySingleHandoffUpdate(false);
        clearInvocations(mActivity);

        // 3. Switch back to regular tab (enables handoff).
        mActivityTabProvider.setForTesting(mTab);
        ShadowLooper.idleMainLooper();
        verifySingleHandoffUpdate(true);
        clearInvocations(mActivity);

        // 4. onUrlUpdated fires with same URL. Should be deduplicated.
        mController.getActiveTabObserverForTesting().onUrlUpdated(mTab);
        ShadowLooper.idleMainLooper();
        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testOnUrlUpdated_InIncognito_NotTriggered() {
        initializeController();
        // 1. Setup an incognito tab
        Tab incognitoTab = mock(Tab.class);
        when(incognitoTab.isIncognitoBranded()).thenReturn(true);
        when(incognitoTab.getUrl()).thenReturn(new GURL("https://incognito.com"));

        // 2. Switch to it (this will call onObservingDifferentTab and disable handoff)
        mActivityTabProvider.setForTesting(incognitoTab);
        ShadowLooper.idleMainLooper();
        assertFalse(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // 3. Trigger URL update on the incognito tab
        mController.getActiveTabObserverForTesting().onUrlUpdated(incognitoTab);
        ShadowLooper.idleMainLooper();

        // 4. Verify that updateHandoffState was NEVER called
        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testPolicyRestrictionCache_ExpiresAfterTtlAndInvalidatesOnResume() {
        initializeController();
        verify(mActivityLifecycleDispatcher).register(mController);
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // Policy changes while cached; within 60s TTL the cached allowed result still applies.
        disallowHandoffByPolicy();
        mFakeTime.advanceMillis(30_000);
        Tab tab2 = mock(Tab.class);
        when(tab2.getUrl()).thenReturn(new GURL("https://example.org"));
        mActivityTabProvider.setForTesting(tab2);
        ShadowLooper.idleMainLooper();
        verify(mActivity, times(1)).setHandoffEnabled(eq(true), any(HandoffActivityParams.class));
        assertTrue(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        // After TTL expires, the new disallowed restriction takes effect.
        mFakeTime.advanceMillis(30_000);
        Tab tab3 = mock(Tab.class);
        when(tab3.getUrl()).thenReturn(new GURL("https://chromium.org"));
        mActivityTabProvider.setForTesting(tab3);
        ShadowLooper.idleMainLooper();
        verifySingleHandoffUpdate(false);
        clearInvocations(mActivity);

        // Re-allowing policy and resuming the activity immediately invalidates the cache.
        allowHandoffByPolicy();
        mController.onResumeWithNative();
        mActivityTabProvider.setForTesting(mTab);
        ShadowLooper.idleMainLooper();
        verifySingleHandoffUpdate(true);
    }

    @Test
    public void testScheduleHandoffStateUpdate_CoalescesWithinSameLooperTurn() {
        when(mTab.getUrl()).thenReturn(new GURL("chrome://settings"));
        initializeController();
        assertFalse(mActivity.isHandoffEnabled());
        clearInvocations(mActivity);

        Tab tab2 = mock(Tab.class);
        when(tab2.getUrl()).thenReturn(new GURL("https://example.org"));
        Tab tab3 = mock(Tab.class);
        when(tab3.getUrl()).thenReturn(new GURL("https://chromium.org"));

        mActivityTabProvider.setForTesting(tab2);
        mActivityTabProvider.setForTesting(tab3);
        when(tab3.getUrl()).thenReturn(new GURL("https://chromium.org/next"));
        mController.getActiveTabObserverForTesting().onUrlUpdated(tab3);

        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher("Android.Handoff.Enabled.TabSwitch", true);
        ShadowLooper.idleMainLooper();
        watcher.assertExpected();
        verifySingleHandoffUpdate(true);
    }

    @Test
    public void testDestroy_CancelsPendingHandoffUpdate() {
        initializeController();
        clearInvocations(mActivity);

        Tab tab2 = mock(Tab.class);
        when(tab2.getUrl()).thenReturn(new GURL("https://example.org"));
        mActivityTabProvider.setForTesting(tab2);
        mController.destroy();
        ShadowLooper.idleMainLooper();

        verify(mActivityLifecycleDispatcher).unregister(mController);
        verify(mActivity, never()).setHandoffEnabled(anyBoolean(), any());
    }

    @Test
    public void testIneligibleTab_SkipsUserManagerPolicyQuery() {
        int[] userServiceQueries = new int[1];
        ContextWrapper trackingContext =
                new ContextWrapper(mActivity) {
                    @Override
                    public Object getSystemService(String name) {
                        if (Context.USER_SERVICE.equals(name)) {
                            userServiceQueries[0]++;
                        }
                        return super.getSystemService(name);
                    }
                };

        Tab internalTab = mock(Tab.class);
        when(internalTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        assertFalse(HandoffUtils.isHandoffEnabled(trackingContext, internalTab));
        assertFalse(HandoffUtils.isHandoffEnabled(trackingContext, null));
        assertEquals(0, userServiceQueries[0]);
    }

    @Test
    public void testMaybeRestoreHandoffState_ValidIntent_FillsAndRemovesExtra() {
        when(mTab.getContext()).thenReturn(mActivity);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        String url = FORM_URL + "?#sec:~:text=hello%20world";
        Intent intent = createTrustedHandoffIntent(url);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.FormPropagation.ReceivedWithPageContext", true);

        HandoffController.maybeRestoreHandoffState(mTab, intent, new LoadUrlParams(url));

        histogramWatcher.assertExpected();
        verify(mPageContextBridgeJni)
                .fillWebContents(
                        eq(mWebContents),
                        eq(new byte[] {1, 2, 3, 4}),
                        eq(new GURL(FORM_URL + "?")));
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN));
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));

        // Replaying the same Intent after scrubbing must not fill again. Checked after
        // histogramWatcher because production does not replay scrubbed Handoff intents through
        // processUrlViewIntent.
        HandoffController.maybeRestoreHandoffState(mTab, intent, new LoadUrlParams(url));
        verify(mPageContextBridgeJni, times(1)).fillWebContents(any(), any(), any());
    }

    @Test
    public void testMaybeRestoreHandoffState_WithoutPageContext_RecordsFalseAndDoesNotFill() {
        when(mTab.getContext()).thenReturn(mActivity);
        Intent intent = createHandoffIntent(FORM_URL);
        intent.removeExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.FormPropagation.ReceivedWithPageContext", false);

        HandoffController.maybeRestoreHandoffState(mTab, intent, new LoadUrlParams(FORM_URL));

        histogramWatcher.assertExpected();
        verify(mPageContextBridgeJni, never()).fillWebContents(any(), any(), any());
        verify(mTab, never()).addObserver(any());
    }

    @Test
    public void testMaybeRestoreHandoffState_NonHandoffIntent_DoesNotRecordOrFill() {
        Intent intent = createHandoffIntent(FORM_URL);
        intent.removeExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF);
        intent.removeExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_UntrustedIntent_RecordsFalseAndDoesNotFill() {
        when(mTab.getContext()).thenReturn(mActivity);
        Intent[] untrustedIntents = {
            // 1. Missing EXTRA_HANDOFF_TRUST_TOKEN (e.g. direct launch of ChromeTabbedActivity).
            createHandoffIntent(FORM_URL),
            // 2. Forged untrusted EXTRA_HANDOFF_TRUST_TOKEN from a third-party app.
            createHandoffIntent(FORM_URL)
                    .putExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN, new Intent()),
            // 3. Non-Intent Parcelable token must not throw ClassCastException.
            createHandoffIntent(FORM_URL)
                    .putExtra(
                            IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN,
                            Uri.parse("https://evil.example")),
        };
        for (Intent intent : untrustedIntents) {
            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.Handoff.FormPropagation.ReceivedWithPageContext", false);
            HandoffController.maybeRestoreHandoffState(mTab, intent, new LoadUrlParams(FORM_URL));
            histogramWatcher.assertExpected();
            assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN));
            assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));
        }
        verify(mPageContextBridgeJni, never()).fillWebContents(any(), any(), any());
        verify(mTab, never()).addObserver(any());
    }

    @Test
    public void testMaybeRestoreHandoffState_UrlMismatch_DoesNotFillAndRemovesExtra() {
        when(mTab.getContext()).thenReturn(mActivity);
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, "https://evil.example/phish");
    }

    @Test
    public void testMaybeRestoreHandoffState_IncognitoTab_DoesNotFillAndRemovesExtra() {
        when(mTab.isOffTheRecord()).thenReturn(true);
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF_PROPAGATE_FORM_FIELDS)
    public void
            testMaybeRestoreHandoffState_PropagateFormFieldsDisabled_DoesNotFillAndRemovesExtra() {
        when(mTab.getContext()).thenReturn(mActivity);
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_PolicyDisabled_DoesNotFillAndRemovesExtra() {
        when(mTab.getContext()).thenReturn(mActivity);
        disallowHandoffByPolicy();
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_MissingCreateNewTab_DoesNotFillAndRemovesExtra() {
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        intent.removeExtra(Browser.EXTRA_CREATE_NEW_TAB);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_NullTab_DoesNotThrowAndRemovesExtras() {
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        assertRestoreSkippedAndExtrasRemoved(null, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_NonOpenNewTab_DoesNotFillAndRemovesExtra() {
        Intent intent = createTrustedHandoffIntent(FORM_URL);
        intent.putExtra(WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, true);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, FORM_URL);
    }

    @Test
    public void testMaybeRestoreHandoffState_NonHttpScheme_DoesNotFillAndRemovesExtra() {
        when(mTab.getContext()).thenReturn(mActivity);
        String fileUrl = "file:///etc/passwd";
        Intent intent = createTrustedHandoffIntent(fileUrl);
        assertRestoreSkippedAndExtrasRemoved(mTab, intent, fileUrl);
    }

    private static Intent createHandoffIntent(String url) {
        return new Intent()
                .putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true)
                .putExtra(Browser.EXTRA_CREATE_NEW_TAB, true)
                .putExtra(IntentHandler.EXTRA_HANDOFF_URL, url)
                .putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, "AQIDBA==");
    }

    private static Intent createTrustedHandoffIntent(String url) {
        Intent trustToken =
                new Intent().setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(trustToken);
        return createHandoffIntent(url)
                .putExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN, trustToken);
    }

    private void assertRestoreSkippedAndExtrasRemoved(
            @Nullable Tab tab, Intent intent, String url) {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Handoff.FormPropagation.ReceivedWithPageContext")
                        .build();
        HandoffController.maybeRestoreHandoffState(tab, intent, new LoadUrlParams(url));
        histogramWatcher.assertExpected();
        verify(mPageContextBridgeJni, never()).fillWebContents(any(), any(), any());
        verify(mTab, never()).addObserver(any());
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_TRUST_TOKEN));
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));
    }

    private @Nullable HandoffActivityData requestHandoffData() {
        return mController.onHandoffActivityDataRequested(new HandoffActivityDataRequestInfo(true));
    }

    private void verifySingleHandoffUpdate(boolean expectedEnabled) {
        if (expectedEnabled) {
            verify(mActivity, times(1))
                    .setHandoffEnabled(eq(true), any(HandoffActivityParams.class));
        } else {
            verify(mActivity, times(1)).setHandoffEnabled(false, null);
        }
        verify(mActivity, times(1)).setHandoffEnabled(anyBoolean(), any());
        assertEquals(expectedEnabled, mActivity.isHandoffEnabled());
    }

    private PersistableBundle assertBaseHandoffData(
            @Nullable HandoffActivityData data, String targetClassName, String expectedUrl) {
        assertNotNull(data);
        assertEquals(new ComponentName(mActivity, targetClassName), data.getComponentName());
        assertEquals(Uri.parse(expectedUrl), data.getFallbackUri());
        PersistableBundle extras = data.getExtras();
        assertNotNull(extras);
        assertTrue(extras.getBoolean(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF));
        assertEquals(expectedUrl, extras.getString(IntentHandler.EXTRA_HANDOFF_URL));
        assertEquals(mActivity.getPackageName(), extras.getString(Browser.EXTRA_APPLICATION_ID));
        assertTrue(extras.getBoolean(Browser.EXTRA_CREATE_NEW_TAB));
        return extras;
    }

    private void verifyHandoffDataWithoutPageContext(
            @Nullable HandoffActivityData data, String expectedUrl) {
        PersistableBundle extras =
                assertBaseHandoffData(
                        data, BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME, expectedUrl);
        assertFalse(extras.containsKey(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT));
    }
}
