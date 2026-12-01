// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.RelativeLayout;
import android.widget.TextView;

import androidx.test.InstrumentationRegistry;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tasks.tab_management.TabGridDialogView.VisibilityListener;
import org.chromium.chrome.tab_ui.R;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/** BlankUiTestActivity Tests for the {@link TabGridDialogView}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DisableFeatures({ChromeFeatureList.DATA_SHARING, ChromeFeatureList.DATA_SHARING_JOIN_ONLY})
@Batch(Batch.UNIT_TESTS)
public class TabGridDialogViewTest {
    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    // Animation source view geometry, in px relative to the dialog's parent.
    private static final int CLIP_TOP = 100;
    private static final int SOURCE_LEFT = 20;
    private static final int SOURCE_WIDTH = 200;
    private static final int SOURCE_HEIGHT = 300;
    private static final float DELTA = 0.01f;

    private static Activity sActivity;

    private float mCardPadding;
    private int mMinMargin;
    private int mMaxMargin;
    private FrameLayout mTestParent;
    private View mSourceView;
    private View mUngroupBar;
    private View mAnimationCardView;
    private View mBackgroundFrameView;
    private TextView mUngroupBarTextView;
    private RelativeLayout mTabGridDialogContainer;
    private FrameLayout.LayoutParams mContainerParams;
    private TabGridDialogView mTabGridDialogView;
    private ScrimManager mScrimManager;

    @BeforeClass
    public static void setupSuite() {
        sActivity = sActivityTestRule.launchActivity(null);
    }

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTestParent = new FrameLayout(sActivity);
                    sActivity.setContentView(mTestParent);
                    LayoutInflater.from(sActivity)
                            .inflate(R.layout.tab_grid_dialog_layout, mTestParent, true);

                    mTabGridDialogView = mTestParent.findViewById(R.id.dialog_parent_view);
                    mTabGridDialogContainer =
                            mTabGridDialogView.findViewById(R.id.dialog_container_view);
                    mUngroupBar = mTabGridDialogContainer.findViewById(R.id.dialog_ungroup_bar);
                    mUngroupBarTextView = mUngroupBar.findViewById(R.id.dialog_ungroup_bar_text);
                    mContainerParams =
                            (FrameLayout.LayoutParams) mTabGridDialogContainer.getLayoutParams();
                    mAnimationCardView =
                            mTabGridDialogView.findViewById(R.id.dialog_animation_card_view);
                    mBackgroundFrameView = mTabGridDialogView.findViewById(R.id.dialog_frame);
                    mScrimManager = new ScrimManager(sActivity, mTestParent, ScrimClient.NONE);
                    mTabGridDialogView.setupScrimManager(mScrimManager);
                    mTabGridDialogView.setScrimClickRunnable(() -> {});

                    mCardPadding = TabUiThemeProvider.getTabGridCardMargin(sActivity);
                    mMinMargin =
                            sActivity
                                    .getResources()
                                    .getDimensionPixelSize(R.dimen.tab_grid_dialog_min_margin);
                    mMaxMargin =
                            sActivity
                                    .getResources()
                                    .getDimensionPixelSize(R.dimen.tab_grid_dialog_max_margin);

                    View toolbarView =
                            LayoutInflater.from(sActivity)
                                    .inflate(R.layout.tab_grid_dialog_toolbar, null);
                    View recyclerView = new View(sActivity);
                    mTabGridDialogView.resetDialog(toolbarView, recyclerView);
                });
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testUpdateDialogWithOrientation() {
        mockDialogStatus(false);
        int appHeaderHeight = 10;
        mTabGridDialogView.setAppHeaderHeight(appHeaderHeight);

        mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_PORTRAIT);

        assertThat(mContainerParams.topMargin).isAtLeast(mMinMargin);
        assertThat(mContainerParams.topMargin).isAtMost(mMaxMargin);
        assertEquals(mContainerParams.leftMargin, mMinMargin);
        assertEquals(View.GONE, mTabGridDialogView.getVisibility());

        mockDialogStatus(false);

        mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_LANDSCAPE);

        assertThat(mContainerParams.leftMargin).isAtLeast(mMinMargin);
        assertThat(mContainerParams.leftMargin).isAtMost(mMaxMargin);
        assertEquals(mContainerParams.topMargin, mMinMargin + appHeaderHeight);
        assertEquals(View.GONE, mTabGridDialogView.getVisibility());

        mockDialogStatus(true);

        mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_PORTRAIT);

        assertThat(mContainerParams.topMargin).isAtLeast(mMinMargin);
        assertThat(mContainerParams.topMargin).isAtMost(mMaxMargin);
        assertEquals(mContainerParams.leftMargin, mMinMargin);
        assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());

        mockDialogStatus(true);

        mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_LANDSCAPE);

        assertThat(mContainerParams.leftMargin).isAtLeast(mMinMargin);
        assertThat(mContainerParams.leftMargin).isAtMost(mMaxMargin);
        assertEquals(mContainerParams.topMargin, mMinMargin + appHeaderHeight);
        assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction({DeviceFormFactor.PHONE}) // Fails on tablets.
    public void testUpdateDialogWithOrientation_NewOrientationFetchedEachTime() {
        mockDialogStatus(false);
        int appHeaderHeight = 10;
        mTabGridDialogView.setAppHeaderHeight(appHeaderHeight);

        int originalOrientation = sActivity.getResources().getConfiguration().orientation;
        try {
            // Setup the initial orientation and assert the margins are correct.
            sActivity.getResources().getConfiguration().orientation =
                    Configuration.ORIENTATION_PORTRAIT;
            mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_PORTRAIT);
            assertThat(mContainerParams.topMargin).isAtLeast(mMinMargin);
            assertThat(mContainerParams.topMargin).isAtMost(mMaxMargin);
            assertEquals(mContainerParams.leftMargin, mMinMargin);

            // Update the orientation and assert the margins are updated.
            sActivity.getResources().getConfiguration().orientation =
                    Configuration.ORIENTATION_LANDSCAPE;
            mTabGridDialogView.updateDialogWithOrientation(Configuration.ORIENTATION_LANDSCAPE);
            assertThat(mContainerParams.leftMargin).isAtLeast(mMinMargin);
            assertThat(mContainerParams.leftMargin).isAtMost(mMaxMargin);
            assertEquals(mContainerParams.topMargin, mMinMargin + appHeaderHeight);
        } finally {
            sActivity.getResources().getConfiguration().orientation = originalOrientation;
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testResetDialog() {
        View toolbarView =
                LayoutInflater.from(sActivity).inflate(R.layout.tab_grid_dialog_toolbar, null);
        View recyclerView = new View(sActivity);
        recyclerView.setVisibility(View.GONE);

        mTabGridDialogView.resetDialog(toolbarView, recyclerView);

        assertEquals(
                sActivity.findViewById(R.id.tab_grid_dialog_toolbar_container),
                toolbarView.getParent());
        assertEquals(
                sActivity.findViewById(R.id.tab_grid_dialog_recycler_view_container),
                recyclerView.getParent());
        assertEquals(View.VISIBLE, recyclerView.getVisibility());
    }

    @Test
    @MediumTest
    public void testUpdateUngroupBar() {
        AtomicReference<ColorStateList> showTextColorReference = new AtomicReference<>();
        AtomicReference<ColorStateList> hoverTextColorReference = new AtomicReference<>();
        // Initialize the dialog with stand-in views.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View toolbarView = new View(sActivity);
                    View recyclerView = new View(sActivity);
                    mTabGridDialogView.resetDialog(toolbarView, recyclerView);
                });

        // From hide to show.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ColorStateList colorStateList = mUngroupBarTextView.getTextColors();
                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.SHOW);

                    assertNotNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is updated.
                    assertNotEquals(colorStateList, mUngroupBarTextView.getTextColors());
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                    // Initialize text color when the ungroup bar is showing.
                    showTextColorReference.set(mUngroupBarTextView.getTextColors());
                });

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting(),
                                Matchers.nullValue()));

        // From show to hide.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.HIDE);

                    assertNotNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is not updated.
                    assertEquals(showTextColorReference.get(), mUngroupBarTextView.getTextColors());
                    // Ungroup bar is still visible for the hiding animation.
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                });

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting(),
                                Matchers.nullValue()));
        // Ungroup bar is not visible after the hiding animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(View.INVISIBLE, mUngroupBar.getVisibility()));

        // From hide to hover.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ColorStateList colorStateList = mUngroupBarTextView.getTextColors();
                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.HOVERED);

                    assertNotNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is updated.
                    assertNotEquals(colorStateList, mUngroupBarTextView.getTextColors());
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                    // Initialize text color when the ungroup bar is being hovered on.
                    hoverTextColorReference.set(mUngroupBarTextView.getTextColors());
                });

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting(),
                                Matchers.nullValue()));

        // From hover to hide.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.HIDE);

                    assertNotNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is not updated.
                    assertEquals(
                            hoverTextColorReference.get(), mUngroupBarTextView.getTextColors());
                    // Ungroup bar is still visible for the hiding animation.
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                });

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting(),
                                Matchers.nullValue()));
        // Ungroup bar is not visible after the hiding animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(View.INVISIBLE, mUngroupBar.getVisibility()));

        // From show to hover.
        // First, set the ungroup bar state to show.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.SHOW));
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting(),
                                Matchers.nullValue()));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(showTextColorReference.get(), mUngroupBarTextView.getTextColors());

                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.HOVERED);

                    // There should be no animation going on.
                    assertNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is updated.
                    assertEquals(
                            hoverTextColorReference.get(), mUngroupBarTextView.getTextColors());
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                });

        // From hover to show.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            hoverTextColorReference.get(), mUngroupBarTextView.getTextColors());

                    mTabGridDialogView.updateUngroupBar(TabGridDialogView.UngroupBarStatus.SHOW);

                    // There should be no animation going on.
                    assertNull(mTabGridDialogView.getCurrentUngroupBarAnimatorForTesting());
                    // Verify that the ungroup bar textView is updated.
                    assertEquals(showTextColorReference.get(), mUngroupBarTextView.getTextColors());
                    assertEquals(View.VISIBLE, mUngroupBar.getVisibility());
                });
    }

    @Test
    @MediumTest
    public void testDialog_ZoomInZoomOut() {
        // TODO(crbug.com/40687819): figure out a stable way to separate different stages of the
        // animation so that we can verify the alpha and view hierarchy of the animation-related
        // views.
        AtomicReference<ViewGroup> parentViewReference = new AtomicReference<>();
        // Setup the animation with a stand-in animation source view.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSourceView = new View(sActivity);
                    mTestParent.addView(mSourceView, 0, new FrameLayout.LayoutParams(100, 100));
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.setupDialogAnimation(mSourceView);
                    parentViewReference.set((ViewGroup) mTabGridDialogContainer.getParent());
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });
        ViewGroup parent = parentViewReference.get();

        // Show the dialog with zoom-out animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.showDialog();
                    assertNotNull(mTabGridDialogView.getCurrentDialogAnimatorForTesting());
                    assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
                });
        // When the card fades out, the dialog should be brought to the top, and alpha of animation
        // related views should be set to 0.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            parent.getChildAt(parent.getChildCount() - 1),
                            Matchers.is(mTabGridDialogContainer));
                });
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(0f, mAnimationCardView.getAlpha(), 0.0));
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });

        // Hide the dialog with zoom-in animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.hideDialog();
                    assertNotNull(mTabGridDialogView.getCurrentDialogAnimatorForTesting());
                    // PopupWindow is still showing for the hide animation.
                    assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
                });
        // When the dialog fades out, the animation card and the background frame should be brought
        // to the top.
        CriteriaHelper.pollUiThread(
                () ->
                        mAnimationCardView
                                        == ((ViewGroup)
                                                        parent.getChildAt(
                                                                parent.getChildCount() - 1))
                                                .getChildAt(0)
                                && mBackgroundFrameView
                                        == parent.getChildAt(parent.getChildCount() - 2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(0f, mTabGridDialogContainer.getAlpha(), 0.0));
        // When the animation completes, the PopupWindow should be dismissed.
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(View.GONE, mTabGridDialogView.getVisibility());
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertEquals(0f, mTabGridDialogContainer.getTranslationX(), 0.0);
                    assertEquals(0f, mTabGridDialogContainer.getTranslationY(), 0.0);
                    assertEquals(1f, mTabGridDialogContainer.getScaleX(), 0.0);
                    assertEquals(1f, mTabGridDialogContainer.getScaleY(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });
    }

    @Test
    @MediumTest
    public void testDialog_ZoomInFadeOut() {
        // Setup the animation with a stand-in animation source view.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSourceView = new View(sActivity);
                    mTestParent.addView(mSourceView, 0, new FrameLayout.LayoutParams(100, 100));
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.setupDialogAnimation(mSourceView);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });
        // Show the dialog.
        ThreadUtils.runOnUiThreadBlocking(() -> mTabGridDialogView.showDialog());
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));
        // After the zoom in animation, alpha of animation related views should be 0.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });

        // Hide the dialog with basic fade-out animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.setupDialogAnimation(null);
                    mTabGridDialogView.hideDialog();
                    // Alpha of animation related views should remain 0.
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertNotNull(mTabGridDialogView.getCurrentDialogAnimatorForTesting());
                    assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
                });
        // When the animation completes, the PopupWindow should be dismissed. The alpha of animation
        // related views should remain 0.
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(View.GONE, mTabGridDialogView.getVisibility());
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });
    }

    @Test
    @MediumTest
    public void testSetupDialogAnimation_DetachedDialogView_FallsBackToFade() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSourceView = new View(sActivity);
                    mTestParent.addView(mSourceView, 0, new FrameLayout.LayoutParams(100, 100));
                });
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Detach the dialog view so that the zoom animation cannot be computed.
                    mTestParent.removeView(mTabGridDialogView);
                    assertFalse(mTabGridDialogView.isAttachedToWindow());

                    // Should fall back to the basic fade animation instead of throwing an NPE.
                    mTabGridDialogView.setupDialogAnimation(mSourceView);
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                });
    }

    @Test
    @MediumTest
    public void testSetupDialogAnimation_DetachedSourceView_FallsBackToFade() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // The source view has no parent, but the dialog view stays attached.
                    View detachedSourceView = new View(sActivity);
                    assertNull(detachedSourceView.getParent());
                    assertTrue(mTabGridDialogView.isAttachedToWindow());

                    // Should fall back to the basic fade animation instead of throwing an NPE.
                    mTabGridDialogView.setupDialogAnimation(detachedSourceView);
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                });
    }

    @Test
    @MediumTest
    public void testDialog_FadeInFadeOut() {
        // Setup the the basic fade-in and fade-out animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.setupDialogAnimation(null);
                    // Initially alpha of animation related views should be 0.
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });

        // Show the dialog with basic fade-in animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.showDialog();
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertNotNull(mTabGridDialogView.getCurrentDialogAnimatorForTesting());
                    assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
                });
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });

        // Hide the dialog with basic fade-out animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.hideDialog();
                    if (!AccessibilityState.prefersReducedMotion()) {
                        // At the very beginning of hiding animation, alpha of background frame and
                        // animation card should both be set to 0f.
                        assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                        assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    }
                    assertNotNull(mTabGridDialogView.getCurrentDialogAnimatorForTesting());
                    assertEquals(View.VISIBLE, mTabGridDialogView.getVisibility());
                });
        // When the animation completes, the PopupWindow should be dismissed. The alpha of animation
        // related views should remain 0.
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(View.GONE, mTabGridDialogView.getVisibility());
                    assertEquals(0f, mAnimationCardView.getAlpha(), 0.0);
                    assertEquals(0f, mBackgroundFrameView.getAlpha(), 0.0);
                    assertFalse(mTabGridDialogContainer.isFocusable());
                    assertFalse(mTabGridDialogView.getBackButtonForTesting().isFocused());
                });
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_FullyVisible() {
        int sourceTop = CLIP_TOP + 50;
        RectF rect = setupDialogAnimationFromSource(sourceTop, sourceTop + SOURCE_HEIGHT + 50);

        assertSourceRect(rect, sourceTop + mCardPadding);
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_AtClipTop() {
        RectF rect = setupDialogAnimationFromSource(CLIP_TOP, CLIP_TOP + 2 * SOURCE_HEIGHT);

        assertSourceRect(rect, CLIP_TOP + mCardPadding);
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_ClippedAtBottom() {
        int sourceTop = CLIP_TOP + 50;
        RectF rect = setupDialogAnimationFromSource(sourceTop, sourceTop + SOURCE_HEIGHT - 50);

        // The rect is the unclipped card.
        assertSourceRect(rect, sourceTop + mCardPadding);
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_ClippedAtTopLessThanPadding() {
        int clip = Math.max(1, (int) (mCardPadding / 2));
        int sourceTop = CLIP_TOP - clip;
        RectF rect = setupDialogAnimationFromSource(sourceTop, CLIP_TOP + 2 * SOURCE_HEIGHT);

        // The visible part of the top padding is still skipped.
        assertSourceRect(rect, sourceTop + mCardPadding);
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_ClippedAtTopMoreThanPadding() {
        int sourceTop = CLIP_TOP - (int) mCardPadding - 50;
        RectF rect = setupDialogAnimationFromSource(sourceTop, CLIP_TOP + 2 * SOURCE_HEIGHT);

        // The rect starts at the clip bound.
        assertSourceRect(rect, CLIP_TOP);
    }

    @Test
    @MediumTest
    public void testAnimationSourceRect_AtClipTopAndClippedAtBottom() {
        int sourceTop = CLIP_TOP;
        RectF rect = setupDialogAnimationFromSource(sourceTop, sourceTop + SOURCE_HEIGHT - 50);

        // Not taken as clipped at the top just because it touches the clip bound.
        assertSourceRect(rect, sourceTop + mCardPadding);
    }

    /**
     * Adds a SOURCE_WIDTH x SOURCE_HEIGHT source view at {@code sourceTop} inside a container that
     * clips it to [CLIP_TOP, clipBottom), and returns the animation source rect for it.
     */
    private RectF setupDialogAnimationFromSource(int sourceTop, int clipBottom) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FrameLayout clipContainer = new FrameLayout(sActivity);
                    FrameLayout.LayoutParams clipParams =
                            new FrameLayout.LayoutParams(
                                    ViewGroup.LayoutParams.MATCH_PARENT, clipBottom - CLIP_TOP);
                    clipParams.topMargin = CLIP_TOP;
                    mTestParent.addView(clipContainer, 0, clipParams);

                    mSourceView = new View(sActivity);
                    FrameLayout.LayoutParams sourceParams =
                            new FrameLayout.LayoutParams(SOURCE_WIDTH, SOURCE_HEIGHT);
                    sourceParams.leftMargin = SOURCE_LEFT;
                    sourceParams.topMargin = sourceTop - CLIP_TOP;
                    clipContainer.addView(mSourceView, sourceParams);
                });
        CriteriaHelper.pollUiThread(
                () -> mSourceView.isLaidOut() && !mSourceView.isLayoutRequested());

        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AtomicReference<RectF> sourceRect = new AtomicReference<>();
                    TabGridDialogView.setSourceRectCallbackForTesting(sourceRect::set);
                    mTabGridDialogView.setupDialogAnimation(mSourceView);
                    return sourceRect.get();
                });
    }

    private void assertSourceRect(RectF rect, float expectedTop) {
        assertNotNull(rect);
        assertEquals("left", SOURCE_LEFT + mCardPadding, rect.left, DELTA);
        assertEquals("top", expectedTop, rect.top, DELTA);
        assertEquals("width", SOURCE_WIDTH - 2 * mCardPadding, rect.width(), DELTA);
        assertEquals("height", SOURCE_HEIGHT - 2 * mCardPadding, rect.height(), DELTA);
    }

    @Test
    @MediumTest
    public void testInvokeVisibilityListenerOnChange() throws TimeoutException {
        CallbackHelper visibilityCallback = new CallbackHelper();
        mTabGridDialogView.setVisibilityListener(
                new VisibilityListener() {
                    @Override
                    public void finishedHidingDialogView() {
                        visibilityCallback.notifyCalled();
                    }
                });
        mTabGridDialogView.setVisibilityListener(null);
        visibilityCallback.waitForNext();
    }

    @Test
    @MediumTest
    public void testHideDialog_InvokeVisibilityListener() throws TimeoutException {
        CallbackHelper visibilityCallback = new CallbackHelper();
        mTabGridDialogView.setVisibilityListener(
                new VisibilityListener() {
                    @Override
                    public void finishedHidingDialogView() {
                        visibilityCallback.notifyCalled();
                    }
                });
        // Setup the the basic animation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.setupDialogAnimation(null);
                });

        // Show the dialog.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.showDialog();
                });
        // Wait for show to finish.
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mTabGridDialogView.getCurrentDialogAnimatorForTesting(),
                                Matchers.nullValue()));

        // Hide the dialog.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.hideDialog();
                });
        visibilityCallback.waitForNext();
    }

    @Test
    @SmallTest
    public void testDispatchTouchEvent() {
        boolean[] isFocused = new boolean[] {false};
        boolean[] isFocusCleared = new boolean[] {false};
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    EditText textView =
                            new EditText(sActivity) {
                                @Override
                                public boolean isFocused() {
                                    return isFocused[0];
                                }

                                @Override
                                public void clearFocus() {
                                    isFocusCleared[0] = true;
                                }
                            };
                    textView.setId(R.id.title);
                    mTabGridDialogView.addView(textView, 0);
                });

        long time = SystemClock.uptimeMillis();
        MotionEvent event = MotionEvent.obtain(time, time, MotionEvent.ACTION_DOWN, 0.f, 0.f, 0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.dispatchTouchEvent(event);
                });
        assertFalse(isFocusCleared[0]);

        isFocused[0] = true;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.dispatchTouchEvent(event);
                });
        assertTrue(isFocusCleared[0]);
    }

    @Test
    @SmallTest
    public void testSetScrimClickRunnable() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabGridDialogView.showDialog();
                    mTabGridDialogView.setScrimClickRunnable(() -> {});
                    mTabGridDialogView.hideDialog();
                });
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        Criteria.checkThat(
                                mScrimManager.getScrimVisibilitySupplier().get(),
                                Matchers.is(false)));
    }

    private void mockDialogStatus(boolean isShowing) {
        mContainerParams.setMargins(0, 0, 0, 0);
        if (isShowing) {
            mTabGridDialogView.setVisibility(View.VISIBLE);
        } else {
            mTabGridDialogView.setVisibility(View.GONE);
        }
    }
}
