// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;
import android.provider.Settings;
import android.view.View;
import android.widget.ScrollView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.educational_tip.cards.DefaultBrowserPromoBottomSheetContent;
import org.chromium.chrome.browser.educational_tip.cards.DefaultBrowserPromoCoordinator;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoMetrics.DefaultBrowserPromoSourceType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.widget.ButtonCompat;

/** Test relating to {@link DefaultBrowserPromoCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
public class DefaultBrowserPromoCoordinatorUnitTest {
    private static final String CLICK_HISTOGRAM = "Android.DefaultBrowserPromo.Click";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Runnable mOnModuleClickedCallback;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private EducationTipModuleActionDelegate mActionDelegate;

    private DefaultBrowserPromoCoordinator mDefaultBrowserPromoCoordinator;
    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        when(mActionDelegate.getContext()).thenReturn(mActivity);
        when(mActionDelegate.getBottomSheetController()).thenReturn(mBottomSheetController);

        mDefaultBrowserPromoCoordinator =
                new DefaultBrowserPromoCoordinator(mOnModuleClickedCallback, mActionDelegate);
    }

    @Test
    public void testDefaultBrowserPromoCardBottomSheet() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CLICK_HISTOGRAM, DefaultBrowserPromoSourceType.EDUCATIONAL_TIP_PROMO);

        mDefaultBrowserPromoCoordinator.onCardClicked();

        DefaultBrowserPromoBottomSheetContent content =
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent();
        assertNotNull(content);
        verify(mBottomSheetController).requestShowContent(content, /* animate= */ true);
        verify(mOnModuleClickedCallback, never()).run();

        ButtonCompat bottomSheetButton = content.getContentView().findViewById(R.id.button);
        bottomSheetButton.performClick();

        Intent startedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS, startedIntent.getAction());
        assertEquals(Intent.FLAG_ACTIVITY_NEW_TASK, startedIntent.getFlags());
        verify(mBottomSheetController)
                .hideContent(content, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
        verify(mOnModuleClickedCallback).run();
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnCardClicked_sheetAlreadyShowing_ignoresSecondClick() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CLICK_HISTOGRAM, DefaultBrowserPromoSourceType.EDUCATIONAL_TIP_PROMO);

        mDefaultBrowserPromoCoordinator.onCardClicked();
        DefaultBrowserPromoBottomSheetContent content =
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent();
        assertNotNull(content);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(content);
        clearInvocations(mBottomSheetController);

        mDefaultBrowserPromoCoordinator.onCardClicked();

        assertSame(content, mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent());
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnCardClicked_sheetDismissed_reusesContent() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                CLICK_HISTOGRAM,
                                DefaultBrowserPromoSourceType.EDUCATIONAL_TIP_PROMO,
                                /* times= */ 2)
                        .build();

        mDefaultBrowserPromoCoordinator.onCardClicked();
        DefaultBrowserPromoBottomSheetContent firstContent =
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent();
        assertNotNull(firstContent);
        clearInvocations(mBottomSheetController);

        mDefaultBrowserPromoCoordinator.onCardClicked();

        assertSame(
                firstContent,
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent());
        verify(mBottomSheetController).requestShowContent(firstContent, /* animate= */ true);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDestroy_hidesOpenSheetAndIgnoresClicks() {
        mDefaultBrowserPromoCoordinator.onCardClicked();
        DefaultBrowserPromoBottomSheetContent content =
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent();
        assertNotNull(content);
        ButtonCompat bottomSheetButton = content.getContentView().findViewById(R.id.button);

        mDefaultBrowserPromoCoordinator.destroy();

        verify(mBottomSheetController).hideContent(content, /* animate= */ false);
        assertNull(mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent());

        // Tapping the sheet button or card after destroy should do nothing.
        clearInvocations(mBottomSheetController);
        bottomSheetButton.performClick();
        mDefaultBrowserPromoCoordinator.onCardClicked();
        mDefaultBrowserPromoCoordinator.destroy();
        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(mOnModuleClickedCallback, never()).run();
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testShowHandlebar() {
        mDefaultBrowserPromoCoordinator.onCardClicked();

        DefaultBrowserPromoBottomSheetContent defaultBrowserBottomSheetContent =
                mDefaultBrowserPromoCoordinator.getDefaultBrowserBottomSheetContent();
        assertNotNull(defaultBrowserBottomSheetContent);
        assertTrue(defaultBrowserBottomSheetContent.showHandlebar());

        View contentView = defaultBrowserBottomSheetContent.getContentView();
        assertTrue(contentView instanceof ScrollView);
        ScrollView scrollView = (ScrollView) contentView;
        assertEquals(1, scrollView.getChildCount());
        assertEquals(R.id.scroll_view, scrollView.getChildAt(0).getId());
    }
}
