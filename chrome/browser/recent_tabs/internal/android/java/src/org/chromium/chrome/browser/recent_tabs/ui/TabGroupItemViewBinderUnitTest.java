// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs.ui;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.IS_EXPANDED;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.IS_SELECTED;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.recent_tabs.R;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Tests for {@link TabGroupItemViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
public class TabGroupItemViewBinderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Callback<PropertyModel> mOnExpandClickListener;
    @Mock private Callback<PropertyModel> mOnSelectClickListener;

    private Activity mActivity;
    private View mGroupItemView;
    private @Nullable PropertyModelChangeProcessor<PropertyModel, View, PropertyKey>
            mChangeProcessor;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mGroupItemView = TabGroupItemViewBinder.create(new FrameLayout(mActivity));
    }

    private PropertyModel bindModel(
            @Nullable String title,
            @TabGroupColorId int colorId,
            int tabCount,
            boolean alreadyOpen,
            boolean isSelected) {
        return bindModelWithListeners(
                title,
                colorId,
                tabCount,
                alreadyOpen,
                isSelected,
                mOnExpandClickListener,
                mOnSelectClickListener);
    }

    private PropertyModel bindModelWithListeners(
            @Nullable String title,
            @TabGroupColorId int colorId,
            int tabCount,
            boolean alreadyOpen,
            boolean isSelected,
            Callback<PropertyModel> onExpandClickListener,
            Callback<PropertyModel> onSelectClickListener) {
        if (mChangeProcessor != null) {
            mChangeProcessor.destroy();
        }
        PropertyModel model =
                TabGroupItemProperties.create(
                        title,
                        colorId,
                        tabCount,
                        alreadyOpen,
                        isSelected,
                        onExpandClickListener,
                        onSelectClickListener);
        mChangeProcessor =
                PropertyModelChangeProcessor.create(
                        model, mGroupItemView, TabGroupItemViewBinder::bind);
        return model;
    }

    private AccessibilityNodeInfoCompat getAccessibilityNodeInfo(View view) {
        AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain();
        view.onInitializeAccessibilityNodeInfo(info);
        return AccessibilityNodeInfoCompat.wrap(info);
    }

    @Test
    public void testBindNamedGroup_showsTitleSubtitleColorAndCheckbox() {
        bindModel("Shopping", TabGroupColorId.BLUE, 3, false, true);

        TextView titleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_title);
        TextView subtitleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_subtitle);
        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);
        View alreadyOpenLabel =
                mGroupItemView.findViewById(R.id.restore_tabs_tab_group_already_open_label);
        View colorIcon = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_color_icon);

        Assert.assertEquals("Shopping", titleView.getText());
        Assert.assertEquals("3 tabs", subtitleView.getText());
        Assert.assertEquals(View.VISIBLE, subtitleView.getVisibility());
        Assert.assertEquals(View.VISIBLE, checkBox.getVisibility());
        Assert.assertTrue(checkBox.isChecked());
        Assert.assertEquals("Select tab group Shopping", checkBox.getContentDescription());
        Assert.assertEquals(View.GONE, alreadyOpenLabel.getVisibility());

        AccessibilityNodeInfoCompat info = getAccessibilityNodeInfo(mGroupItemView);
        Assert.assertEquals(
                AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED, info.getExpandedState());
        Assert.assertTrue(info.getActionList().contains(AccessibilityActionCompat.ACTION_EXPAND));

        @ColorInt
        int expectedColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, TabGroupColorId.BLUE, /* isIncognito= */ false);
        GradientDrawable drawable = (GradientDrawable) colorIcon.getBackground();
        Assert.assertEquals(expectedColor, drawable.getColor().getDefaultColor());
    }

    @Test
    public void testBindUntitledGroup_usesSingularTabCountAsTitleAndHidesSubtitle() {
        bindModel("   ", TabGroupColorId.RED, 1, false, true);

        TextView titleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_title);
        TextView subtitleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_subtitle);
        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);

        Assert.assertEquals("1 tab", titleView.getText());
        Assert.assertEquals("", subtitleView.getText());
        Assert.assertEquals(View.GONE, subtitleView.getVisibility());
        Assert.assertEquals("Select tab group 1 tab", checkBox.getContentDescription());
    }

    @Test
    public void testBindAlreadyOpenGroup_hidesCheckboxAndShowsLabel() {
        bindModel("Work", TabGroupColorId.GREEN, 4, true, false);

        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);
        TextView alreadyOpenLabel =
                mGroupItemView.findViewById(R.id.restore_tabs_tab_group_already_open_label);

        Assert.assertEquals(View.GONE, checkBox.getVisibility());
        Assert.assertEquals(View.VISIBLE, alreadyOpenLabel.getVisibility());
        Assert.assertEquals("Already open", alreadyOpenLabel.getText());
    }

    @Test
    public void testExpandCollapse_updatesChevronAndAccessibilityNodeInfo() {
        AccessibilityDelegateCompat initialDelegate =
                ViewCompat.getAccessibilityDelegate(mGroupItemView);
        Assert.assertNotNull(initialDelegate);

        PropertyModel model = bindModel("Work", TabGroupColorId.CYAN, 2, false, true);
        ImageView expandIcon = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_expand_icon);

        Assert.assertSame(initialDelegate, ViewCompat.getAccessibilityDelegate(mGroupItemView));
        Assert.assertEquals(
                R.drawable.ic_expand_more_black_24dp,
                Shadows.shadowOf(expandIcon.getDrawable()).getCreatedFromResId());
        AccessibilityNodeInfoCompat collapsedInfo = getAccessibilityNodeInfo(mGroupItemView);
        Assert.assertEquals(
                AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED,
                collapsedInfo.getExpandedState());
        Assert.assertTrue(
                collapsedInfo.getActionList().contains(AccessibilityActionCompat.ACTION_EXPAND));

        model.set(IS_EXPANDED, true);
        Assert.assertSame(initialDelegate, ViewCompat.getAccessibilityDelegate(mGroupItemView));
        Assert.assertEquals(
                R.drawable.ic_expand_less_black_24dp,
                Shadows.shadowOf(expandIcon.getDrawable()).getCreatedFromResId());
        AccessibilityNodeInfoCompat expandedInfo = getAccessibilityNodeInfo(mGroupItemView);
        Assert.assertEquals(
                AccessibilityNodeInfoCompat.EXPANDED_STATE_FULL, expandedInfo.getExpandedState());
        Assert.assertTrue(
                expandedInfo.getActionList().contains(AccessibilityActionCompat.ACTION_COLLAPSE));

        model.set(IS_EXPANDED, false);
        Assert.assertSame(initialDelegate, ViewCompat.getAccessibilityDelegate(mGroupItemView));
        Assert.assertEquals(
                R.drawable.ic_expand_more_black_24dp,
                Shadows.shadowOf(expandIcon.getDrawable()).getCreatedFromResId());
        Assert.assertEquals(
                AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED,
                getAccessibilityNodeInfo(mGroupItemView).getExpandedState());
    }

    @Test
    public void testAccessibilityExpandCollapseActions_invokeExpandListener() {
        PropertyModel model = bindModel("Work", TabGroupColorId.CYAN, 2, false, true);

        Assert.assertTrue(
                mGroupItemView.performAccessibilityAction(
                        AccessibilityActionCompat.ACTION_EXPAND.getId(), null));
        verify(mOnExpandClickListener).onResult(model);
        verify(mOnSelectClickListener, never()).onResult(any());
    }

    @Test
    public void testClickRow_invokesExpandListenerOnly() {
        PropertyModel model = bindModel("Work", TabGroupColorId.PURPLE, 2, false, true);

        mGroupItemView.performClick();

        verify(mOnExpandClickListener).onResult(model);
        verify(mOnSelectClickListener, never()).onResult(any());
    }

    @Test
    public void testClickCheckbox_revertsWhenListenerDoesNotUpdateModel() {
        PropertyModel model = bindModel("Work", TabGroupColorId.ORANGE, 2, false, true);
        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);

        checkBox.performClick();

        verify(mOnSelectClickListener).onResult(model);
        verify(mOnExpandClickListener, never()).onResult(any());
        Assert.assertTrue(checkBox.isChecked());

        model.set(IS_SELECTED, false);
        Assert.assertFalse(checkBox.isChecked());
    }

    @Test
    public void testClickCheckbox_togglesWhenListenerUpdatesModel() {
        PropertyModel model =
                bindModelWithListeners(
                        "Work",
                        TabGroupColorId.ORANGE,
                        2,
                        false,
                        true,
                        mOnExpandClickListener,
                        (m) -> m.set(IS_SELECTED, !m.get(IS_SELECTED)));
        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);

        checkBox.performClick();

        Assert.assertFalse(model.get(IS_SELECTED));
        Assert.assertFalse(checkBox.isChecked());
    }

    @Test
    public void testRebindRecycledView_resetsAllFieldsAndIsolatesColorDrawable() {
        PropertyModel firstModel = bindModel(null, TabGroupColorId.RED, 2, true, false);
        firstModel.set(IS_EXPANDED, true);

        View secondRow = TabGroupItemViewBinder.create(new FrameLayout(mActivity));
        View secondColorIcon = secondRow.findViewById(R.id.restore_tabs_tab_group_color_icon);
        ColorStateList untouchedColor =
                ((GradientDrawable) secondColorIcon.getBackground()).getColor();

        bindModel("Travel", TabGroupColorId.BLUE, 5, false, true);

        TextView titleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_title);
        TextView subtitleView = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_subtitle);
        ImageView expandIcon = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_expand_icon);
        CheckBox checkBox = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_checkbox);
        View alreadyOpenLabel =
                mGroupItemView.findViewById(R.id.restore_tabs_tab_group_already_open_label);
        View colorIcon = mGroupItemView.findViewById(R.id.restore_tabs_tab_group_color_icon);

        Assert.assertEquals("Travel", titleView.getText());
        Assert.assertEquals("5 tabs", subtitleView.getText());
        Assert.assertEquals(View.VISIBLE, subtitleView.getVisibility());
        Assert.assertEquals(View.VISIBLE, checkBox.getVisibility());
        Assert.assertTrue(checkBox.isChecked());
        Assert.assertEquals(View.GONE, alreadyOpenLabel.getVisibility());
        Assert.assertEquals(
                R.drawable.ic_expand_more_black_24dp,
                Shadows.shadowOf(expandIcon.getDrawable()).getCreatedFromResId());
        Assert.assertEquals(
                AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED,
                getAccessibilityNodeInfo(mGroupItemView).getExpandedState());

        @ColorInt
        int expectedBlue =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, TabGroupColorId.BLUE, /* isIncognito= */ false);
        Assert.assertEquals(
                expectedBlue,
                ((GradientDrawable) colorIcon.getBackground()).getColor().getDefaultColor());
        Assert.assertEquals(
                untouchedColor, ((GradientDrawable) secondColorIcon.getBackground()).getColor());
    }
}
