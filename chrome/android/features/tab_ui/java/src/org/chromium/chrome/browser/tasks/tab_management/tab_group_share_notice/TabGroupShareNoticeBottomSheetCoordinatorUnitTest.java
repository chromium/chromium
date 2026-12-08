// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.view.ContextThemeWrapper;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice.TabGroupShareNoticeBottomSheetCoordinator.TabGroupShareNoticeBottomSheetCoordinatorDelegate;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;

/** Unit tests for {@link TabGroupShareNoticeBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupShareNoticeBottomSheetCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private BottomSheetContent mExistingSheetContent;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    private TabGroupShareNoticeBottomSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);
        Context context =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mCoordinator =
                new TabGroupShareNoticeBottomSheetCoordinator(
                        mBottomSheetController, context, mProfile);
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(true);
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
    }

    @Test
    public void testRequestShowContent() {
        mCoordinator.requestShowContent();
        verify(mTracker).wouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(TabGroupShareNoticeBottomSheetView.class), eq(true));
        verify(mBottomSheetController).addObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testHideContent() {
        mCoordinator.requestShowContent();
        verify(mBottomSheetController).requestShowContentWithResult(any(), anyBoolean());

        TabGroupShareNoticeBottomSheetCoordinatorDelegate delegate = mCoordinator.initDelegate();
        delegate.hide(StateChangeReason.INTERACTION_COMPLETE);

        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupShareNoticeBottomSheetView.class),
                        eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testRequestShowContent_BottomSheetControllerQueues() {
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);
        mCoordinator.requestShowContent();
        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupShareNoticeBottomSheetView.class),
                        eq(true),
                        eq(StateChangeReason.NONE));
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testRequestShowContent_BottomSheetControllerFails() {
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.FAILED);
        mCoordinator.requestShowContent();
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testRequestShowContent_AnotherSheetActive() {
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mExistingSheetContent);
        mCoordinator.requestShowContent();
        verify(mTracker, never()).wouldTriggerHelpUi(any());
        verify(mBottomSheetController, never()).requestShowContentWithResult(any(), anyBoolean());
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testRequestShowContent_WouldTriggerReturnsFalse() {
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(false);
        mCoordinator.requestShowContent();
        verify(mBottomSheetController, never()).requestShowContentWithResult(any(), anyBoolean());
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testRequestShowContent_ShouldTriggerReturnsFalse() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(false);
        mCoordinator.requestShowContent();
        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(TabGroupShareNoticeBottomSheetView.class), eq(true));
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
        verify(mBottomSheetController)
                .hideContent(
                        any(TabGroupShareNoticeBottomSheetView.class),
                        eq(false),
                        eq(StateChangeReason.NONE));
        verify(mBottomSheetController, never()).hideContent(any(), eq(true), anyInt());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mTracker, never()).dismissed(any());
        verify(mTracker, never()).notifyEvent(any());
    }

    @Test
    public void testMarkHasReadNotice() {
        TabGroupShareNoticeBottomSheetCoordinatorDelegate delegate = mCoordinator.initDelegate();
        delegate.onSheetClosed();

        verify(mTracker).notifyEvent("tab_group_share_notice_dismissed");
        verify(mTracker).dismissed(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
    }
}
