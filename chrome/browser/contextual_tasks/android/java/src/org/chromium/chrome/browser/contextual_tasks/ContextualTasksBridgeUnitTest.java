// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.Rect;
import android.view.Display;

import org.jni_zero.JniPtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature.InitInfo;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManagerProvider;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ActivityWindowAndroid;

import java.lang.ref.WeakReference;

@RunWith(BaseRobolectricTestRunner.class)
public class ContextualTasksBridgeUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ContextualTasksBridge.Natives mMockJni;
    @Mock private HelpAndFeedbackLauncher mMockHelpAndFeedbackLauncher;
    @Mock private WebContents mWebContents;
    @Mock private FeedbackPolicyManager mFeedbackPolicyManager;
    @Mock private JniPtr<NativeBrowserWindowInterface> mBrowserWindow;

    private Activity mActivity;
    private ContextualTasksBridge mBridge;
    private final UnownedUserDataHost mUserDataHost = new UnownedUserDataHost();

    private static final String TEST_URL = "https://example.com";
    private static final long TEST_NATIVE_BRIDGE_PTR = 1234L;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        ContextualTasksBridgeJni.setInstanceForTesting(mMockJni);
        when(mMockJni.init(any(), eq(mBrowserWindow), eq(mProfile)))
                .thenReturn(TEST_NATIVE_BRIDGE_PTR);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        mBridge =
                new ContextualTasksBridge(mProfile, mWindowAndroid, CallbackUtils.emptyCallback());
        mBridge.onAddedToTask(
                new InitInfo(
                        /* nativeBrowserWindowPtr= */ 0,
                        mBrowserWindow,
                        /* isVisible= */ true,
                        new Rect(),
                        new Rect(),
                        Display.DEFAULT_DISPLAY));

        HelpAndFeedbackLauncherFactory.setInstanceForTesting(mMockHelpAndFeedbackLauncher);
        FeedbackPolicyManager.setInstanceForTesting(mFeedbackPolicyManager);
        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(true);
    }

    @Test
    public void testShowUndoSnackbar() {
        SnackbarManagerProvider.attach(mWindowAndroid, mSnackbarManager);

        mBridge.showUndoSnackbar();

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testUndoActionCallsNative() {
        SnackbarManagerProvider.attach(mWindowAndroid, mSnackbarManager);

        mBridge.showUndoSnackbar();

        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());

        Snackbar snackbar = snackbarCaptor.getValue();
        snackbar.getController().onAction(snackbar.getActionData());

        verify(mMockJni).undoClose(eq(TEST_NATIVE_BRIDGE_PTR));
    }

    @Test
    public void testShowPageInfo() {
        @SuppressWarnings("unchecked")
        Callback<WebContents> showPageInfoCallback = mock(Callback.class);
        ContextualTasksBridge bridge =
                new ContextualTasksBridge(mProfile, mWindowAndroid, showPageInfoCallback);

        bridge.showPageInfo(mWebContents);

        verify(showPageInfoCallback).onResult(mWebContents);
    }

    @Test
    public void testOpenFeedbackUi() {
        mBridge.openFeedbackUi(TEST_URL);

        verify(mMockHelpAndFeedbackLauncher)
                .showFeedback(eq(mActivity), eq(TEST_URL), eq("cobrowse"));
    }

    @Test
    public void testOpenFeedbackUi_PolicyDisabled() {
        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(false);
        mBridge.openFeedbackUi(TEST_URL);

        verify(mMockHelpAndFeedbackLauncher, never()).showFeedback(any(), any(), any());
    }

    @Test
    public void testUndoActionClickedAfterBridgeDestroyed() {
        SnackbarManagerProvider.attach(mWindowAndroid, mSnackbarManager);
        mBridge.showUndoSnackbar();

        mBridge.onFeatureRemoved();

        // Trigger action after clearing.
        ArgumentCaptor<Snackbar> snackbarCaptor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManager).showSnackbar(snackbarCaptor.capture());
        Snackbar snackbar = snackbarCaptor.getValue();
        snackbar.getController().onAction(snackbar.getActionData());

        // Should NOT call native.
        verify(mMockJni, never()).undoClose(anyLong());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testGetTaskTitleForTab() {
        Tab tab = mock(Tab.class);
        when(tab.getWebContents()).thenReturn(mWebContents);
        Callback<String> callback = mock(Callback.class);

        ContextualTasksBridge.getTaskTitleForTab(tab, callback);

        verify(mMockJni).getTaskTitleForTab(eq(mWebContents), eq(callback));
    }

    @Test
    public void testOnAddedToTask_regular_setsSupplier() {
        assertEquals(mBridge, ContextualTasksBridge.getSupplier(mWindowAndroid).get());
    }

    @Test
    public void testOnAddedToTask_incognito_doesNotSetSupplier() {
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        ContextualTasksBridge incognitoBridge =
                new ContextualTasksBridge(
                        incognitoProfile, mWindowAndroid, CallbackUtils.emptyCallback());

        // Add an incognito bridge to the same Activity as the regular bridge from setUp().
        incognitoBridge.onAddedToTask(
                new InitInfo(
                        /* nativeBrowserWindowPtr= */ 0,
                        mBrowserWindow,
                        /* isVisible= */ true,
                        new Rect(),
                        new Rect(),
                        Display.DEFAULT_DISPLAY));

        // The native bridge is still created, but the Activity-scoped supplier keeps the regular
        // bridge.
        verify(mMockJni).init(eq(incognitoBridge), eq(mBrowserWindow), eq(incognitoProfile));
        assertEquals(mBridge, ContextualTasksBridge.getSupplier(mWindowAndroid).get());
    }
}
