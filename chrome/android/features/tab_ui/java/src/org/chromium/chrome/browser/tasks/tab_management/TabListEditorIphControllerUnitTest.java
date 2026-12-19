// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.ui.widget.AnchoredPopupWindow;

/** Unit tests for {@link TabListEditorIphController}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class TabListEditorIphControllerUnitTest {
    private static final int THUMBNAIL_LEFT = 10;
    private static final int THUMBNAIL_TOP = 20;
    private static final int THUMBNAIL_RIGHT = 110;
    private static final int THUMBNAIL_BOTTOM = 220;
    private static final int THUMBNAIL_HALF_HEIGHT = (THUMBNAIL_BOTTOM - THUMBNAIL_TOP) / 2;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private UserEducationHelper mUserEducationHelper;
    @Captor private ArgumentCaptor<IphCommand> mIphCommandCaptor;

    private FrameLayout mCardView;
    private View mThumbnailView;
    private @Nullable View mFirstTabView;
    private TabListEditorIphController mController;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mCardView = new FrameLayout(activity);
        mThumbnailView = new View(activity);
        mThumbnailView.setId(R.id.tab_thumbnail);
        mCardView.addView(mThumbnailView);
        activity.setContentView(mCardView);

        mFirstTabView = mCardView;
        TabListEditorLayout layout =
                new TabListEditorLayout(
                        activity, Robolectric.getAttributeSetFromXml(R.xml.empty_attribute_set)) {
                    @Override
                    void runOnFirstTabViewAvailable(Callback<@Nullable View> callback) {
                        callback.onResult(mFirstTabView);
                    }
                };
        mController = new TabListEditorIphController(mUserEducationHelper, layout);
    }

    @Test
    public void maybeShowSelectTabsIph_thumbnailViewVisible_showsIphAnchoredToThumbnailCenter() {
        mThumbnailView.layout(THUMBNAIL_LEFT, THUMBNAIL_TOP, THUMBNAIL_RIGHT, THUMBNAIL_BOTTOM);
        int expectedHorizontalInset =
                mThumbnailView
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tab_picker_select_tabs_iph_horizontal_inset);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TabListEditorIphController.RESOLVED_ANCHOR_VIEW_HISTOGRAM, true);

        mController.maybeShowSelectTabsIph();

        histogramWatcher.assertExpected();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());
        IphCommand command = mIphCommandCaptor.getValue();
        assertEquals(FeatureConstants.TAB_PICKER_SELECT_TABS_FEATURE, command.featureName);
        assertEquals(mThumbnailView, command.anchorView);
        assertEquals(R.string.tabpicker_select_tabs_iph, command.stringId);
        assertEquals(
                new Rect(
                        expectedHorizontalInset, 0, expectedHorizontalInset, THUMBNAIL_HALF_HEIGHT),
                command.insetRect);
        assertEquals(
                AnchoredPopupWindow.VerticalOrientation.BELOW,
                command.preferredVerticalOrientation);
        assertEquals(
                AnchoredPopupWindow.HorizontalOrientation.LAYOUT_DIRECTION,
                command.preferredHorizontalOrientation);
        assertTrue(command.horizontalOverlapAnchor);
    }

    @Test
    public void maybeShowSelectTabsIph_nullCardView_dropsIph() {
        mFirstTabView = null;
        assertIphDropped();
    }

    @Test
    public void maybeShowSelectTabsIph_thumbnailViewNotFound_dropsIph() {
        mCardView.removeView(mThumbnailView);
        assertIphDropped();
    }

    @Test
    public void maybeShowSelectTabsIph_thumbnailViewNotShown_dropsIph() {
        mThumbnailView.setVisibility(View.GONE);
        assertIphDropped();
    }

    @Test
    public void destroy_afterIphShown_recordsConvertedFalseAndDismissesIph() {
        showIph();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TabListEditorIphController.SELECT_TABS_IPH_CONVERTED_HISTOGRAM, false);

        mController.destroy();

        histogramWatcher.assertExpected();
        verify(mUserEducationHelper).dismissTextBubble();
    }

    @Test
    public void notifyTabListEditorHidden_dismissesIph() {
        mController.notifyTabListEditorHidden();

        verify(mUserEducationHelper).dismissTextBubble();
    }

    @Test
    public void notifyTabListEditorHidden_afterIphShownWithNewTabConfirmed_recordsConvertedTrue() {
        showIph();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TabListEditorIphController.SELECT_TABS_IPH_CONVERTED_HISTOGRAM, true);

        mController.notifyNewTabsSelected();
        mController.notifyTabListEditorHidden();

        histogramWatcher.assertExpected();
    }

    @Test
    public void notifyTabListEditorHidden_afterIphShownWithoutSelection_recordsConvertedFalse() {
        showIph();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TabListEditorIphController.SELECT_TABS_IPH_CONVERTED_HISTOGRAM, false);

        mController.notifyTabListEditorHidden();

        histogramWatcher.assertExpected();
    }

    @Test
    public void notifyTabListEditorHidden_whenIphNotShown_recordsNothing() {
        mController.maybeShowSelectTabsIph();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                TabListEditorIphController.SELECT_TABS_IPH_CONVERTED_HISTOGRAM)
                        .build();

        mController.notifyNewTabsSelected();
        mController.notifyTabListEditorHidden();

        histogramWatcher.assertExpected();
    }

    private void showIph() {
        mController.maybeShowSelectTabsIph();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());
        mIphCommandCaptor.getValue().onShowCallback.run();
    }

    private void assertIphDropped() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TabListEditorIphController.RESOLVED_ANCHOR_VIEW_HISTOGRAM, false);

        mController.maybeShowSelectTabsIph();

        histogramWatcher.assertExpected();
        verifyNoInteractions(mUserEducationHelper);
    }
}
