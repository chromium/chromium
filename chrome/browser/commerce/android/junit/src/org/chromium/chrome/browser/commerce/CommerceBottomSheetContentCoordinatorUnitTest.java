// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.commerce;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Arrays;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link CommerceBottomSheetContentCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CommerceBottomSheetContentCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private ScrimManager mScrimManager;
    @Mock private CommerceBottomSheetContentProvider mProvider1;
    @Mock private CommerceBottomSheetContentProvider mProvider2;

    @Captor private ArgumentCaptor<BottomSheetContent> mBottomSheetContentCaptor;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;
    @Captor private ArgumentCaptor<Callback<PropertyModel>> mProvider1CallbackCaptor;
    @Captor private ArgumentCaptor<Callback<PropertyModel>> mProvider2CallbackCaptor;

    private Activity mActivity;
    private CommerceBottomSheetContentCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mCoordinator =
                new CommerceBottomSheetContentCoordinator(
                        mActivity,
                        mBottomSheetController,
                        () -> mScrimManager,
                        Arrays.asList(() -> mProvider1, () -> mProvider2));
        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
    }

    @Test
    public void testRequestShowContent_repeatedCallCancelsPreviousRequestAndTimeout() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());
        Callback<PropertyModel> firstCallback1 = mProvider1CallbackCaptor.getValue();
        Callback<PropertyModel> firstCallback2 = mProvider2CallbackCaptor.getValue();

        ShadowLooper.idleMainLooper(150, TimeUnit.MILLISECONDS);
        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();

        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());
        Callback<PropertyModel> secondCallback1 = mProvider1CallbackCaptor.getValue();
        Callback<PropertyModel> secondCallback2 = mProvider2CallbackCaptor.getValue();

        // Stale callbacks from the first request should be ignored.
        firstCallback1.onResult(createPropertyModel(0));
        firstCallback2.onResult(createPropertyModel(1));
        assertEquals(0, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        // Passing the first request's 200ms mark should not cancel the second request.
        ShadowLooper.idleMainLooper(60, TimeUnit.MILLISECONDS);
        secondCallback1.onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        // Timeout for the second request triggers showing with available content and ignores late
        // callbacks.
        ShadowLooper.idleMainLooper(200, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));
        secondCallback2.onResult(createPropertyModel(1));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
    }

    @Test
    public void
            testRequestShowContent_afterPartialNonNullResponse_resetsStateAndAvoidsDuplicateType() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());
        Callback<PropertyModel> firstCallback2 = mProvider2CallbackCaptor.getValue();

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();

        assertEquals(0, mCoordinator.getModelListForTesting().size());
        verify(mProvider1).hideContentView();
        verify(mProvider2).hideContentView();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());
        Callback<PropertyModel> secondCallback1 = mProvider1CallbackCaptor.getValue();
        Callback<PropertyModel> secondCallback2 = mProvider2CallbackCaptor.getValue();

        // Stale callback from the first request must be ignored.
        firstCallback2.onResult(createPropertyModel(1));
        assertEquals(0, mCoordinator.getModelListForTesting().size());

        // Second request can deliver the same ContentType without AssertionError or duplicate rows.
        secondCallback1.onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        secondCallback2.onResult(createPropertyModel(1));
        assertEquals(2, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));
    }

    @Test
    public void testRequestShowContent_afterNullResponse_resetsContentReadyCount() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(null);
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();

        verify(mProvider1).hideContentView();
        verify(mProvider2).hideContentView();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        // One provider responding in the second request must not trigger showing prematurely.
        mProvider1CallbackCaptor.getValue().onResult(null);
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));
    }

    @Test
    public void
            testRequestShowContent_afterSheetShownWithoutClose_hidesPreviousContentAndAllowsTimeout() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        verify(mBottomSheetController, times(1))
                .requestShowContent(mBottomSheetContentCaptor.capture(), eq(true));
        BottomSheetContent firstContent = mBottomSheetContentCaptor.getValue();

        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();

        verify(mBottomSheetController).hideContent(firstContent, false);
        verify(mProvider1).hideContentView();
        verify(mProvider2).hideContentView();
        assertEquals(0, mCoordinator.getModelListForTesting().size());

        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());

        ShadowLooper.idleMainLooper(200, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, times(2)).requestShowContent(any(), eq(true));
    }

    @Test
    public void testRequestShowContent_afterSheetShown_synchronousOnSheetClosedDoesNotDoubleHide() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        verify(mBottomSheetController, times(1))
                .requestShowContent(mBottomSheetContentCaptor.capture(), eq(true));
        BottomSheetContent firstContent = mBottomSheetContentCaptor.getValue();

        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(firstContent);
        doAnswer(
                        invocation -> {
                            mBottomSheetObserverCaptor
                                    .getValue()
                                    .onSheetClosed(StateChangeReason.NONE);
                            return null;
                        })
                .when(mBottomSheetController)
                .hideContent(firstContent, false);

        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();

        verify(mBottomSheetController, times(1)).hideContent(firstContent, false);
        verify(mBottomSheetController, never()).hideContent(any(), eq(true));
        verify(mProvider1, times(1)).hideContentView();
        verify(mProvider2, times(1)).hideContentView();

        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(null);
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());
        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        verify(mBottomSheetController, times(2)).requestShowContent(any(), eq(true));
    }

    @Test
    public void testRequestShowContent_timeoutCancelsPendingCallbacks() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, never()).requestShowContent(any(), eq(true));

        ShadowLooper.idleMainLooper(200, TimeUnit.MILLISECONDS);
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));

        // Late callback after timeout should be canceled and ignored.
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        assertEquals(1, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));
    }

    @Test
    public void testOnSheetClosed_afterShow_cancelsTimeoutAndDoesNotCancelNextRequest() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        verify(mBottomSheetController, times(1))
                .requestShowContent(mBottomSheetContentCaptor.capture(), eq(true));

        ShadowLooper.idleMainLooper(150, TimeUnit.MILLISECONDS);
        when(mBottomSheetController.getCurrentSheetContent())
                .thenReturn(mBottomSheetContentCaptor.getValue());
        mBottomSheetObserverCaptor.getValue().onSheetClosed(StateChangeReason.SWIPE);
        verify(mProvider1).hideContentView();
        verify(mProvider2).hideContentView();
        assertEquals(0, mCoordinator.getModelListForTesting().size());

        clearInvocations(mProvider1, mProvider2);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(null);
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        // Passing the first request's 200ms mark must not cancel the second request.
        ShadowLooper.idleMainLooper(60, TimeUnit.MILLISECONDS);
        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());

        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        assertEquals(2, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(2)).requestShowContent(any(), eq(true));
    }

    @Test
    public void testOnSheetClosed_unrelatedSheet_doesNotAbortActiveRequest() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        assertEquals(1, mCoordinator.getModelListForTesting().size());

        when(mBottomSheetController.getCurrentSheetContent())
                .thenReturn(mock(BottomSheetContent.class));
        mBottomSheetObserverCaptor.getValue().onSheetClosed(StateChangeReason.SWIPE);

        verify(mProvider1, never()).hideContentView();
        verify(mProvider2, never()).hideContentView();
        assertEquals(1, mCoordinator.getModelListForTesting().size());

        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        assertEquals(2, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(1)).requestShowContent(any(), eq(true));
    }

    @Test
    public void
            testRequestShowContent_delayedOnSheetClosedFromSupersededSheet_doesNotAbortNewRequest() {
        mCoordinator.requestShowContent();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        verify(mBottomSheetController, times(1))
                .requestShowContent(mBottomSheetContentCaptor.capture(), eq(true));
        BottomSheetContent firstContent = mBottomSheetContentCaptor.getValue();

        clearInvocations(mProvider1, mProvider2);
        mCoordinator.requestShowContent();
        verify(mProvider1, times(1)).hideContentView();
        verify(mProvider2, times(1)).hideContentView();
        verify(mProvider1).requestContent(mProvider1CallbackCaptor.capture());
        verify(mProvider2).requestContent(mProvider2CallbackCaptor.capture());

        // Delayed onSheetClosed() for the superseded sheet must not cancel the new request.
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(firstContent);
        mBottomSheetObserverCaptor.getValue().onSheetClosed(StateChangeReason.NONE);

        verify(mProvider1, times(1)).hideContentView();
        verify(mProvider2, times(1)).hideContentView();
        mProvider1CallbackCaptor.getValue().onResult(createPropertyModel(0));
        mProvider2CallbackCaptor.getValue().onResult(createPropertyModel(1));
        assertEquals(2, mCoordinator.getModelListForTesting().size());
        verify(mBottomSheetController, times(2)).requestShowContent(any(), eq(true));
    }

    private PropertyModel createPropertyModel(int type) {
        return new PropertyModel.Builder(CommerceBottomSheetContentProperties.ALL_KEYS)
                .with(CommerceBottomSheetContentProperties.TYPE, type)
                .with(CommerceBottomSheetContentProperties.HAS_TITLE, true)
                .with(CommerceBottomSheetContentProperties.HAS_CUSTOM_PADDING, true)
                .with(CommerceBottomSheetContentProperties.TITLE, "title")
                .with(CommerceBottomSheetContentProperties.CUSTOM_VIEW, new View(mActivity))
                .build();
    }
}
