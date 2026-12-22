// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.actions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;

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
import org.chromium.base.MathUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ui.actions.button.ButtonState;
import org.chromium.chrome.browser.ui.android.bars_common.IphIntent;
import org.chromium.chrome.browser.ui.android.bars_common.TabSwitcherButtonView;
import org.chromium.chrome.browser.ui.android.bars_common.TabSwitcherDrawable;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Unit tests for {@link ActionButtonBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActionButtonBinderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Callback<View> mOnPressCallback;
    @Mock private Callback<View> mOnLongPressCallback;
    @Mock private IphIntent mIphIntent;
    @Mock private IphIntent mNextIphIntent;
    @Mock private UserEducationHelper mUserEducationHelper;

    private Activity mActivity;
    private ImageView mView;
    private PropertyModel mModel;
    private Drawable mDrawable;

    private static class TestDelegatingView extends ImageView implements DelegatingActionView {
        private final View mTarget;

        public TestDelegatingView(Context context, View target) {
            super(context);
            mTarget = target;
        }

        @Override
        public View getTargetView() {
            return mTarget;
        }
    }

    private static class TestTintedDelegatingView extends ImageView
            implements DelegatingActionView, TintedActionView {
        private final View mTarget;
        private final ColorStateList mDefaultTint;

        public TestTintedDelegatingView(Context context, View target, ColorStateList defaultTint) {
            super(context);
            mTarget = target;
            mDefaultTint = defaultTint;
        }

        @Override
        public View getTargetView() {
            return mTarget;
        }

        @Override
        public ColorStateList getIconTint() {
            return mDefaultTint;
        }
    }

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mView = new ImageView(mActivity);
        mActivity.setContentView(mView);
        mModel = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(mModel, mView, ActionButtonBinder::bind);
        mDrawable = new ColorDrawable(Color.RED);
    }

    @Test
    public void testIconId() {
        int resId = android.R.drawable.ic_delete;
        mModel.set(ActionProperties.ICON_ID, resId);
        assertNotNull(mView.getDrawable());
    }

    @Test
    public void testIconId_NullResId() {
        mModel.set(ActionProperties.ICON_ID, android.R.drawable.ic_delete);
        mModel.set(ActionProperties.ICON_ID, Resources.ID_NULL);
        assertNull(mView.getDrawable());
    }

    @Test
    public void testIconTint() {
        ColorStateList tint = ColorStateList.valueOf(Color.BLUE);
        mModel.set(ActionProperties.ICON_TINT, tint);
        assertEquals(tint, mView.getImageTintList());

        // Verify setting to null clears the tint.
        mModel.set(ActionProperties.ICON_TINT, null);
        assertNull(mView.getImageTintList());
    }

    @Test
    public void testIconDrawable() {
        mModel.set(ActionProperties.ICON_DRAWABLE, mDrawable);
        assertEquals(mView.getDrawable(), mDrawable);
    }

    @Test
    public void testIconDrawable_NullDrawable() {
        mModel.set(ActionProperties.ICON_DRAWABLE, mDrawable);
        mModel.set(ActionProperties.ICON_DRAWABLE, null);
        assertNull(mView.getDrawable());
    }

    @Test
    public void testIconDrawable_OverridesIconId() {
        int resId = android.R.drawable.ic_delete;
        Drawable resDrawable = mActivity.getDrawable(resId);

        assertNotEquals(resDrawable, mDrawable);

        mModel.set(ActionProperties.ICON_ID, resId);
        mModel.set(ActionProperties.ICON_DRAWABLE, mDrawable);

        assertEquals(mDrawable, mView.getDrawable());
        assertNotEquals(resDrawable, mView.getDrawable());
    }

    @Test
    public void testIconDrawable_FallbackToIconIdWhenNull() {
        int resId = android.R.drawable.ic_delete;

        mModel.set(ActionProperties.ICON_ID, resId);
        mModel.set(ActionProperties.ICON_DRAWABLE, mDrawable);
        mModel.set(ActionProperties.ICON_DRAWABLE, null);

        assertNotNull(mView.getDrawable());
    }

    @Test
    public void testContentDescription() {
        String description = "Test description";
        mModel.set(ActionProperties.CONTENT_DESCRIPTION_RESOLVER, context -> description);
        assertEquals(description, mView.getContentDescription());
    }

    @Test
    public void testContentDescription_PluralString() {
        int count = 5;
        int pluralResId = 12345;
        String expectedDescription = "5 items";

        PropertyModel model = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        Resources mockResources = spy(mActivity.getResources());
        doReturn(expectedDescription)
                .when(mockResources)
                .getQuantityString(pluralResId, count, count);
        Context context =
                new ContextWrapper(mActivity) {
                    @Override
                    public Resources getResources() {
                        return mockResources;
                    }
                };
        ImageView view = new ImageView(context);

        PropertyModelChangeProcessor.create(model, view, ActionButtonBinder::bind);

        model.set(
                ActionProperties.CONTENT_DESCRIPTION_RESOLVER,
                new ResourceTextResolver(pluralResId, count));

        assertEquals(expectedDescription, view.getContentDescription());
    }

    @Test
    public void testContentDescription_NullString() {
        mModel.set(ActionProperties.CONTENT_DESCRIPTION_RESOLVER, context -> "Test description");
        mModel.set(ActionProperties.CONTENT_DESCRIPTION_RESOLVER, null);
        assertEquals("", mView.getContentDescription());
    }

    @Test
    public void testTooltipText() {
        String tooltip = "Test tooltip";
        mModel.set(ActionProperties.TOOLTIP_TEXT_RESOLVER, context -> tooltip);
        assertEquals(tooltip, mView.getTooltipText());
    }

    @Test
    public void testTooltipText_NullString() {
        mModel.set(ActionProperties.TOOLTIP_TEXT_RESOLVER, context -> "Test tooltip");
        mModel.set(ActionProperties.TOOLTIP_TEXT_RESOLVER, null);
        assertNull(mView.getTooltipText());
    }

    @Test
    public void testOnPressCallback() {
        mModel.set(ActionProperties.ON_PRESS_CALLBACK, mOnPressCallback);
        mView.performClick();
        verify(mOnPressCallback).onResult(mView);
    }

    @Test
    public void testOnPressCallback_NullCallback() {
        mModel.set(ActionProperties.ON_PRESS_CALLBACK, mOnPressCallback);
        mModel.set(ActionProperties.ON_PRESS_CALLBACK, null);
        assertFalse(mView.isEnabled());
        mView.performClick();
        verify(mOnPressCallback, never()).onResult(mView);
    }

    @Test
    public void testOnLongPressCallback() {
        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, mOnLongPressCallback);
        mView.performLongClick();
        verify(mOnLongPressCallback).onResult(mView);
    }

    @Test
    public void testOnLongPressCallback_NullCallback() {
        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, mOnLongPressCallback);
        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, null);
        mView.performLongClick();
        verify(mOnLongPressCallback, never()).onResult(mView);
    }

    @Test
    public void testButtonEnabledState_ClickListeners() {
        mModel.set(ActionProperties.ON_PRESS_CALLBACK, null);
        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, null);
        assertFalse(mView.isEnabled());

        mModel.set(ActionProperties.ON_PRESS_CALLBACK, mOnPressCallback);
        assertTrue(mView.isEnabled());

        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, mOnLongPressCallback);
        assertTrue(mView.isEnabled());

        mModel.set(ActionProperties.ON_PRESS_CALLBACK, null);
        assertFalse(mView.isEnabled());

        mModel.set(ActionProperties.ON_LONG_PRESS_CALLBACK, null);
        assertFalse(mView.isEnabled());
    }

    @Test
    public void testButtonState() {
        mModel.set(ActionProperties.ON_PRESS_CALLBACK, mOnPressCallback);

        // Default state.
        mModel.set(ActionProperties.BUTTON_STATE, ButtonState.DEFAULT);
        assertEquals(1.0f, mView.getAlpha(), MathUtils.EPSILON);
        assertTrue(mView.isClickable());
        assertTrue(mView.isEnabled());

        // Change state to UNCLICKABLE.
        mModel.set(ActionProperties.BUTTON_STATE, ButtonState.UNCLICKABLE);
        assertEquals(1.0f, mView.getAlpha(), MathUtils.EPSILON);
        assertFalse(mView.isClickable());
        assertTrue(mView.isEnabled()); // Remains enabled to avoid grey-out blink

        // Change to INVISIBLE_AND_CLICKABLE.
        mModel.set(ActionProperties.BUTTON_STATE, ButtonState.INVISIBLE_AND_CLICKABLE);
        assertEquals(0.0f, mView.getAlpha(), MathUtils.EPSILON);
        assertEquals(View.VISIBLE, mView.getVisibility());
        assertTrue(mView.isClickable());
        assertTrue(mView.isEnabled()); // Remains enabled to avoid grey-out blink

        // Change back to DEFAULT.
        mModel.set(ActionProperties.BUTTON_STATE, ButtonState.DEFAULT);
        assertEquals(1.0f, mView.getAlpha(), MathUtils.EPSILON);
        assertTrue(mView.isClickable());
        assertTrue(mView.isEnabled());
    }

    @Test
    public void testIsSelected() {
        mModel.set(ActionProperties.IS_SELECTED, true);
        assertTrue(mView.isSelected());

        mModel.set(ActionProperties.IS_SELECTED, false);
        assertFalse(mView.isSelected());
    }

    @Test
    public void testIphIntent() {
        mModel.set(ActionProperties.USER_EDUCATION_HELPER, mUserEducationHelper);
        mModel.set(ActionProperties.IPH_INTENT, mIphIntent);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIphIntent).tryShow(mView, mUserEducationHelper);
    }

    @Test
    public void testIphIntent_OnlyRequestedWhileShown() {
        FrameLayout parent = new FrameLayout(mActivity);
        ImageView view = new ImageView(mActivity);
        parent.addView(view);
        mActivity.setContentView(parent);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(view.isLaidOut());
        PropertyModel model = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(model, view, ActionButtonBinder::bind);
        model.set(ActionProperties.USER_EDUCATION_HELPER, mUserEducationHelper);

        // A GONE ancestor hides the button, so its IPH is not requested.
        parent.setVisibility(View.GONE);
        model.set(ActionProperties.IPH_INTENT, mIphIntent);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mIphIntent, never()).tryShow(any(), any());

        // Once shown, the next intent is requested. The skipped one is not retried.
        parent.setVisibility(View.VISIBLE);
        model.set(ActionProperties.IPH_INTENT, mNextIphIntent);
        verify(mNextIphIntent).tryShow(view, mUserEducationHelper);
        verify(mIphIntent, never()).tryShow(any(), any());
    }

    @Test
    public void testIphIntent_HiddenBeforePostedRunnableRuns() {
        mModel.set(ActionProperties.USER_EDUCATION_HELPER, mUserEducationHelper);
        assertFalse(mView.isLaidOut());

        mModel.set(ActionProperties.IPH_INTENT, mIphIntent);
        mView.setVisibility(View.GONE);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mIphIntent, never()).tryShow(any(), any());
    }

    @Test(expected = AssertionError.class)
    public void testIphIntent_NullUserEducationHelper() {
        mModel.set(ActionProperties.USER_EDUCATION_HELPER, null);
        mModel.set(ActionProperties.IPH_INTENT, mIphIntent);
    }

    @Test
    public void testIphIntent_NullIphIntent() {
        mModel.set(ActionProperties.USER_EDUCATION_HELPER, mUserEducationHelper);
        mModel.set(ActionProperties.IPH_INTENT, null);

        verify(mIphIntent, never()).tryShow(mView, mUserEducationHelper);
    }

    @Test
    public void testIphIntent_MultipleViews() {
        ImageView view2 = new ImageView(mActivity);
        PropertyModelChangeProcessor.create(mModel, view2, ActionButtonBinder::bind);

        mModel.set(ActionProperties.USER_EDUCATION_HELPER, mUserEducationHelper);
        IphIntent realIphIntent =
                new IphIntent.Builder("TestFeature")
                        .setStringResId(android.R.string.ok)
                        .setAccessibilityResId(android.R.string.ok)
                        .build();
        assertFalse(realIphIntent.hasBeenShown());
        RobolectricUtil.runAllBackgroundAndUi();

        mModel.set(ActionProperties.IPH_INTENT, realIphIntent);
        assertTrue(realIphIntent.hasBeenShown());

        ArgumentCaptor<IphCommand> captor = ArgumentCaptor.forClass(IphCommand.class);
        verify(mUserEducationHelper, times(1)).requestShowIph(captor.capture());

        // Ensure that the IPH intent is only shown on the first view.
        assertEquals(mView, captor.getValue().anchorView);
    }

    @Test
    public void testDelegation() {
        ImageView targetView = new ImageView(mActivity);
        TestDelegatingView delegatingView = new TestDelegatingView(mActivity, targetView);

        PropertyModel model = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(model, delegatingView, ActionButtonBinder::bind);

        assertNull(targetView.getDrawable());
        assertNull(delegatingView.getDrawable());

        int resId = android.R.drawable.ic_delete;
        model.set(ActionProperties.ICON_ID, resId);

        assertNotNull(targetView.getDrawable());
        assertNull(delegatingView.getDrawable());
    }

    @Test
    public void testIconTint_RestoresDefaultTintFromTintedActionView() {
        ImageView targetView = new ImageView(mActivity);
        ColorStateList defaultTint = ColorStateList.valueOf(Color.GREEN);
        TestTintedDelegatingView delegatingView =
                new TestTintedDelegatingView(mActivity, targetView, defaultTint);

        PropertyModel model = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(model, delegatingView, ActionButtonBinder::bind);

        // 1. Apply an override tint.
        ColorStateList overrideTint = ColorStateList.valueOf(Color.BLUE);
        model.set(ActionProperties.ICON_TINT, overrideTint);
        assertEquals(overrideTint, targetView.getImageTintList());

        // 2. Clear the override tint (set to null) -> should restore default tint.
        model.set(ActionProperties.ICON_TINT, null);
        assertEquals(defaultTint, targetView.getImageTintList());
    }

    @Test
    public void testTabSwitcherButtonView_IconTintUpdatesDrawable() throws Exception {
        TabSwitcherButtonView tabSwitcherButtonView = new TabSwitcherButtonView(mActivity, null);
        TabSwitcherDrawable realDrawable =
                TabSwitcherDrawable.createTabSwitcherDrawable(
                        mActivity,
                        BrandedColorScheme.APP_DEFAULT,
                        TabSwitcherDrawable.TabSwitcherDrawableLocation.TAB_TOOLBAR);

        tabSwitcherButtonView.setDrawableForTesting(realDrawable);

        PropertyModel model = new PropertyModel.Builder(ActionProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(model, tabSwitcherButtonView, ActionButtonBinder::bind);

        ColorStateList tint = ColorStateList.valueOf(Color.BLUE);
        model.set(ActionProperties.ICON_TINT, tint);

        assertEquals(tint, tabSwitcherButtonView.getImageTintList());
    }
}
