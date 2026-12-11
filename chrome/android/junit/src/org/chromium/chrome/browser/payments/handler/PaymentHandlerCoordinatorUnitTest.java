// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments.handler;

import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.content.WebContentsFactory;
import org.chromium.chrome.browser.payments.handler.PaymentHandlerCoordinator.PaymentHandlerUiObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.payments.PaymentFeatureList;
import org.chromium.components.thinwebview.ThinWebView;
import org.chromium.components.thinwebview.ThinWebViewFactory;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.url_formatter.UrlFormatterJni;
import org.chromium.content.browser.selection.SelectionPopupControllerImpl;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.selection.ActionModeCallbackHelper;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestOrigins;

/** Unit tests for {@link PaymentHandlerCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    PaymentFeatureList.PAYMENT_HANDLER_DIALOG_USE_INITIATOR_IN_URL_LOAD,
    PaymentFeatureList.PAYMENT_HANDLER_DYNAMIC_CUSTOM_SIZE,
})
public class PaymentHandlerCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebContents mPaymentRequestWebContents;
    @Mock private Profile mProfile;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;

    @Mock(extraInterfaces = WebContentsObserver.Observable.class)
    private WebContents mPaymentHandlerWebContents;

    @Mock private PaymentHandlerUiObserver mUiObserver;
    @Mock private NavigationController mNavigationController;
    @Mock private SelectionPopupControllerImpl mSelectionPopupController;
    @Mock private ActionModeCallbackHelper mActionModeCallbackHelper;
    @Mock private ThinWebView mThinWebView;
    @Mock private UrlFormatter.Natives mUrlFormatterJniMock;

    private Activity mActivity;
    private ActivityWindowAndroid mWindowAndroid;
    private PaymentHandlerCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mWindowAndroid =
                new ActivityWindowAndroid(
                        mActivity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(mActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ false);
        when(mPaymentRequestWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        Profile.setProfileFromWebContentsForTesting(mProfile);
        BottomSheetControllerProvider.setInstanceForTesting(mBottomSheetController);
        TabModelSelectorSupplier.setInstanceForTesting(mTabModelSelector);
        WebContentsFactory.setWebContentsForTesting(mPaymentHandlerWebContents);

        mCoordinator = new PaymentHandlerCoordinator();
    }

    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
        mWindowAndroid.destroy();
    }

    private void setUpForBottomSheetShow() {
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mPaymentHandlerWebContents.isDestroyed()).thenReturn(true);
        when(mPaymentHandlerWebContents.getNavigationController())
                .thenReturn(mNavigationController);
        when(mPaymentHandlerWebContents.getOrSetUserData(
                        eq(SelectionPopupControllerImpl.class), any()))
                .thenReturn(mSelectionPopupController);
        when(mSelectionPopupController.getActionModeCallbackHelper())
                .thenReturn(mActionModeCallbackHelper);
        ThinWebViewFactory.setInstanceForTesting(mThinWebView);
        when(mThinWebView.getView()).thenReturn(new View(mActivity));
        UrlFormatterJni.setInstanceForTesting(mUrlFormatterJniMock);
        when(mUrlFormatterJniMock.formatOriginForSecurityDisplay(any(), anyInt()))
                .thenReturn("example.com");
    }

    private @Nullable WebContents showCoordinator() {
        return mCoordinator.show(
                mPaymentRequestWebContents,
                new GURL("https://example.com"),
                JUnitTestOrigins.createTuple("https", "example.com", 443),
                /* preferredHeightCssPx= */ null,
                mUiObserver);
    }

    private BottomSheetObserver captureAddedObserver() {
        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        return observerCaptor.getValue();
    }

    private BottomSheetContent captureRequestedContent() {
        ArgumentCaptor<BottomSheetContent> contentCaptor =
                ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), eq(true));
        return contentCaptor.getValue();
    }

    private void verifyTeardown(BottomSheetObserver observer) {
        verify(mBottomSheetController).removeObserver(observer);
        verify(mUiObserver).onPaymentHandlerUiClosed();
        verify(mThinWebView).destroy();
        verify(mPaymentHandlerWebContents).destroy();
    }

    @Test
    public void testShow_profileShutdownStarted_returnsNullAndCreatesNoWebContents() {
        when(mProfile.shutdownStarted()).thenReturn(true);

        WebContents result = showCoordinator();

        assertNull(result);
        assertNull(mCoordinator.getWebContentsForTest());
        verify(mPaymentHandlerWebContents, never()).getNavigationController();

        ProfileManager.onProfileDestroyed(mProfile);
        verify(mUiObserver, never()).onPaymentHandlerUiClosed();
    }

    @Test
    public void testShow_bottomSheetShown_returnsWebContentsAndHidesContentOnHide() {
        setUpForBottomSheetShow();
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);

        WebContents result = showCoordinator();

        assertSame(mPaymentHandlerWebContents, result);
        BottomSheetObserver observer = captureAddedObserver();
        BottomSheetContent content = captureRequestedContent();
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());

        mCoordinator.hide();

        verify(mBottomSheetController).hideContent(content, /* animate= */ true);
        verifyTeardown(observer);
    }

    @Test
    public void testShow_bottomSheetQueued_retractsImmediatelyAndDoesNotHideAgainOnHide() {
        setUpForBottomSheetShow();
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        WebContents result = showCoordinator();

        assertNull(result);
        BottomSheetObserver observer = captureAddedObserver();
        BottomSheetContent content = captureRequestedContent();
        verify(mBottomSheetController).hideContent(content, /* animate= */ false);
        clearInvocations(mBottomSheetController);

        mCoordinator.hide();

        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyTeardown(observer);
    }

    @Test
    public void testShow_bottomSheetFailed_returnsNullWithoutHidingContent() {
        setUpForBottomSheetShow();
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        WebContents result = showCoordinator();

        assertNull(result);
        BottomSheetObserver observer = captureAddedObserver();
        verify(mBottomSheetController).requestShowContentWithResult(any(), eq(true));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());

        mCoordinator.hide();

        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyTeardown(observer);
    }

    @Test
    public void testShow_bottomSheetShown_synchronousHideDuringShowHidesContent() {
        setUpForBottomSheetShow();
        doAnswer(
                        invocation -> {
                            mCoordinator.hide();
                            return ShowContentResult.SHOWN;
                        })
                .when(mBottomSheetController)
                .requestShowContentWithResult(any(), eq(true));

        WebContents result = showCoordinator();

        assertNull(result);
        BottomSheetObserver observer = captureAddedObserver();
        BottomSheetContent content = captureRequestedContent();
        verify(mBottomSheetController).hideContent(content, /* animate= */ true);
        verifyTeardown(observer);
    }

    @Test
    public void testShow_bottomSheetQueued_synchronousHideDuringShowDoesNotHideTwice() {
        setUpForBottomSheetShow();
        doAnswer(
                        invocation -> {
                            mCoordinator.hide();
                            return ShowContentResult.QUEUED;
                        })
                .when(mBottomSheetController)
                .requestShowContentWithResult(any(), eq(true));

        WebContents result = showCoordinator();

        assertNull(result);
        BottomSheetObserver observer = captureAddedObserver();
        BottomSheetContent content = captureRequestedContent();
        verify(mBottomSheetController).hideContent(content, /* animate= */ true);
        verify(mBottomSheetController, never()).hideContent(any(), eq(false));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyTeardown(observer);
    }

    @Test
    public void testShow_bottomSheetQueued_reentrantHideDuringRetractionDoesNotHideAgain() {
        setUpForBottomSheetShow();
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);
        doAnswer(
                        invocation -> {
                            mCoordinator.hide();
                            return null;
                        })
                .when(mBottomSheetController)
                .hideContent(any(), eq(false));

        WebContents result = showCoordinator();

        assertNull(result);
        BottomSheetObserver observer = captureAddedObserver();
        BottomSheetContent content = captureRequestedContent();
        verify(mBottomSheetController).hideContent(content, /* animate= */ false);
        verify(mBottomSheetController, never()).hideContent(any(), eq(true));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyTeardown(observer);
    }
}
