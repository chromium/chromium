// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.matcher.ViewMatchers.isAssignableFrom;
import static androidx.test.espresso.matcher.ViewMatchers.isChecked;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.not;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.ViewElement.displayingAtLeastOption;
import static org.chromium.base.test.transit.ViewElement.unscopedOption;
import static org.chromium.base.test.transit.ViewSpec.viewSpec;

import android.content.Context;
import android.view.View;
import android.widget.EditText;

import androidx.annotation.Nullable;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewSpec;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.transit.ChromeActivityTabModelBoundStation;
import org.chromium.chrome.test.transit.SoftKeyboardFacility;
import org.chromium.chrome.test.transit.tabmodel.TabGroupCreatedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabGroupExistsCondition;
import org.chromium.chrome.test.transit.tabmodel.TabGroupUtil;
import org.chromium.chrome.test.util.TabBinningUtil;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.List;

/**
 * Dialog that appears when a new tab group is created to name the group and pick a color.
 *
 * @param <HostStationT> the type of station this is scoped to.
 */
public class NewTabGroupDialogFacility<
                HostStationT extends ChromeActivityTabModelBoundStation<ChromeTabbedActivity>>
        extends Facility<HostStationT> {
    private final @Nullable @TabGroupColorId Integer mSelectedColor;
    private final SoftKeyboardFacility mSoftKeyboard;
    public ViewElement<View> dialogElement;
    public ViewElement<View> titleInputElement;
    public ViewElement<View> colorPickerElement;
    public ViewElement<View>[] colorElements;
    public ViewElement<View> doneButtonElement;
    private @Nullable String mTitle;
    private @Nullable List<Integer> mTabIdsToGroup;

    /** Constructor. Expects no particular title or selected color. */
    public NewTabGroupDialogFacility(SoftKeyboardFacility softKeyboard) {
        this(/* tabIdsToGroup= */ null, /* title= */ null, /* selectedColor= */ null, softKeyboard);
    }

    /** Constructor. Expects no particular title or selected color. */
    public NewTabGroupDialogFacility(
            List<Integer> tabIdsToGroup, SoftKeyboardFacility softKeyboard) {
        this(
                tabIdsToGroup,
                TabGroupUtil.getNumberOfTabsString(tabIdsToGroup.size()),
                /* selectedColor= */ null,
                softKeyboard);
    }

    /** Constructor. Expects a specific title and selected color. */
    public NewTabGroupDialogFacility(
            List<Integer> tabIdsToGroup,
            String title,
            @Nullable @TabGroupColorId Integer selectedColor,
            SoftKeyboardFacility softKeyboard) {
        mTabIdsToGroup = tabIdsToGroup;
        mTitle = title;
        mSelectedColor = selectedColor;
        mSoftKeyboard = softKeyboard;
    }

    @Override
    @SuppressWarnings("unchecked") // Generic array creation for parameterized ViewElement[].
    public void declareExtraElements() {
        // Handles the case for when a new tab group is created on showing this dialog.
        if (mTabIdsToGroup == null) {
            initTabGroupCreatedCondition();
        } else {
            titleInputElement = declareView(createTitleViewSpec());
            declareEnterCondition(
                    new TabGroupExistsCondition(getHostStation().tabModelElement, mTabIdsToGroup));
        }

        dialogElement =
                declareView(withId(R.id.visual_data_dialog_layout), displayingAtLeastOption(80));
        declareView(
                viewSpec(allOf(withId(R.id.visual_data_dialog_title), withText("New tab group"))));

        // TODO(crbug.com/346377124): Partially cut off in android_30_google_apis_x86.textpb
        colorPickerElement = declareView(withId(R.id.color_picker_container));
        @TabGroupColorId List<Integer> colors = TabGroupColorPickerUtils.getTabGroupColorIdList();
        // Only the first 5 colors are displayed reliably when the soft keyboard opens.
        colorElements = new ViewElement[5];
        for (int i = 0; i < 5; i++) {
            @TabGroupColorId Integer color = colors.get(i);
            colorElements[i] =
                    declareView(
                            colorPickerIconSpec(
                                    color,
                                    mSelectedColor != null ? color.equals(mSelectedColor) : null),
                            unscopedOption());
        }

        doneButtonElement = declareView(withId(R.id.positive_button));
    }

    private ViewSpec<View> createTitleViewSpec() {
        return viewSpec(
                withId(R.id.title_input_text), isAssignableFrom(EditText.class), withText(mTitle));
    }

    private void initTabGroupCreatedCondition() {
        Element<TabGroupId> tabGroupIdElement =
                declareEnterConditionAsElement(
                        new TabGroupCreatedCondition(mHostStation.tabModelElement));

        declareElementFactory(
                tabGroupIdElement,
                delayedElements -> {
                    TabModel tabModel = mHostStation.tabModelElement.value();
                    List<Tab> tabsInGroup =
                            runOnUiThreadBlocking(
                                    () -> tabModel.getTabsInGroup(tabGroupIdElement.value()));
                    mTabIdsToGroup = TabModelUtils.getTabIds(tabsInGroup);
                    mTitle = TabGroupUtil.getNumberOfTabsString(mTabIdsToGroup.size());
                    titleInputElement = delayedElements.declareView(createTitleViewSpec());
                });
    }

    private ViewSpec<View> colorPickerIconSpec(
            @TabGroupColorId Integer color, @Nullable Boolean selected) {
        Context context = mHostStation.getActivity();
        String colorName =
                context.getString(
                        TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                                color));
        Matcher<View> matcher = withContentDescription(colorName);
        if (selected != null) {
            matcher = allOf(matcher, selected ? isChecked() : not(isChecked()));
        }
        return colorPickerElement.descendant(matcher);
    }

    /** Input a new tab group name. */
    public NewTabGroupDialogFacility<HostStationT> inputName(String newTabGroupName) {
        // An empty name causes warning text to show up which could push the color picker container
        // out of view for small screen devices, so dismiss the keyboard.
        if (newTabGroupName.isEmpty()) {
            ensureSoftKeyboardClosed();
        }

        return titleInputElement
                .performViewActionTo(replaceText(newTabGroupName))
                .replaceFacility(
                        new NewTabGroupDialogFacility<>(
                                mTabIdsToGroup, newTabGroupName, mSelectedColor, mSoftKeyboard));
    }

    /** Select a color. */
    public NewTabGroupDialogFacility<HostStationT> pickColor(@TabGroupColorId int newColor) {
        // The dialog opens with the title input focused, which raises the soft keyboard and can
        // obscure the color picker icons on smaller or landscape screens.
        ensureSoftKeyboardClosed();
        return colorElements[newColor]
                .clickTo()
                .replaceFacility(
                        new NewTabGroupDialogFacility<>(
                                mTabIdsToGroup, mTitle, newColor, mSoftKeyboard));
    }

    /** Press "Done" to confirm the tab group name and color. */
    public TabSwitcherGroupCardFacility pressDone() {
        ensureSoftKeyboardClosed();
        return doneButtonElement
                .clickTo()
                .waitForAnd(hostWindowFocusedCondition())
                .replaceFacility(createGroupCard());
    }

    /**
     * Press "Done" to confirm the tab group name and color. This method should only be called when
     * a TabGroupDialog will open on clicking 'Done'.
     */
    public TabGroupDialogFacility<HostStationT> pressDoneAsPartOfFlow() {
        ensureSoftKeyboardClosed();

        // The reason we can pass an expected card index is because the tab group has already been
        // created.
        return doneButtonElement
                .clickTo()
                .replaceFacility(new TabGroupDialogFacility<>(mTabIdsToGroup));
    }

    /**
     * Press "Done" to confirm the tab group name and color. This method should only be called when
     * shown as part of a TabGroupListBottomSheet flow.
     */
    public void pressDoneToExit() {
        ensureSoftKeyboardClosed();
        doneButtonElement.clickTo().waitForAnd(hostWindowFocusedCondition()).exitFacility();
    }

    /** Press "Done" to confirm the tab group name and color, but no-op from an invalid title. */
    public NewTabGroupDialogFacility<HostStationT> pressDoneWithInvalidTitle() {
        ensureSoftKeyboardClosed();

        return doneButtonElement
                .clickTo()
                .withPossiblyAlreadyFulfilled()
                .replaceFacility(
                        new NewTabGroupDialogFacility<>(
                                mTabIdsToGroup, mTitle, mSelectedColor, mSoftKeyboard));
    }

    /** Press the system backpress to confirm the tab group name and color. */
    public TabSwitcherGroupCardFacility pressBack() {
        ensureSoftKeyboardClosed();
        return pressBackTo()
                .waitForAnd(hostWindowFocusedCondition())
                .replaceFacility(createGroupCard());
    }

    /** The card of the group created, shown once the dialog closes. */
    private TabSwitcherGroupCardFacility createGroupCard() {
        // The reason we can pass an expected card index is because the tab group has already been
        // created.
        TabModel currentModel = mHostStation.getTabModel();
        int expectedCardIndex =
                runOnUiThreadBlocking(
                        () -> TabBinningUtil.getBinIndex(currentModel, mTabIdsToGroup));
        return new TabSwitcherGroupCardFacility(expectedCardIndex, mTabIdsToGroup, mTitle);
    }

    private void ensureSoftKeyboardClosed() {
        if (mSoftKeyboard.getPhase() == Phase.ACTIVE) {
            mSoftKeyboard.close(dialogElement);
        } else if (mSoftKeyboard.getPhase() == Phase.FINISHED) {
            // Do nothing as the soft keyboard has already been closed
        } else {
            throw new IllegalArgumentException(
                    "SoftKeyboardFacility is in phase " + mSoftKeyboard.getPhase());
        }
    }

    private Condition hostWindowFocusedCondition() {
        ActivityElement<ChromeTabbedActivity> activityElement = mHostStation.getActivityElement();
        assert activityElement != null;
        return SimpleConditions.uiThreadCondition(
                "Host activity window has focus",
                activityElement,
                activity -> whether(activity.getWindow().getDecorView().hasWindowFocus()));
    }
}
