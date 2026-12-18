// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.keyboard_accessory.button_group_component;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.CoreMatchers.is;
import static org.hamcrest.CoreMatchers.not;
import static org.hamcrest.CoreMatchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.junit.Assert.assertThrows;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import static org.chromium.chrome.browser.keyboard_accessory.button_group_component.KeyboardAccessoryButtonGroupProperties.ACTIVE_TAB;
import static org.chromium.chrome.browser.keyboard_accessory.button_group_component.KeyboardAccessoryButtonGroupProperties.SELECTED_BUTTON;
import static org.chromium.chrome.browser.keyboard_accessory.button_group_component.KeyboardAccessoryButtonGroupProperties.TABS;

import android.content.Context;
import android.widget.ImageButton;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.keyboard_accessory.R;
import org.chromium.chrome.browser.keyboard_accessory.bar_component.KeyboardAccessoryCoordinator.TabSwitchingDelegate;
import org.chromium.chrome.browser.keyboard_accessory.data.KeyboardAccessoryData;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyObservable.PropertyObserver;

/** Controller tests for the keyboard accessory tab layout component. */
@RunWith(BaseRobolectricTestRunner.class)
public class KeyboardAccessoryButtonGroupControllerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PropertyObserver<PropertyKey> mMockPropertyObserver;
    @Mock private ListObservable.ListObserver<Void> mMockTabListObserver;

    @Mock
    private KeyboardAccessoryButtonGroupCoordinator.AccessoryTabObserver mMockAccessoryTabObserver;

    private final KeyboardAccessoryData.Tab mTestTab =
            new KeyboardAccessoryData.Tab("Passwords", 0, null, 0, 0, null);

    private KeyboardAccessoryButtonGroupCoordinator mCoordinator;
    private PropertyModel mModel;
    private KeyboardAccessoryButtonGroupMediator mMediator;

    @Before
    public void setUp() {
        mCoordinator = new KeyboardAccessoryButtonGroupCoordinator();
        mMediator = mCoordinator.getMediatorForTesting();
        mModel = mCoordinator.getModelForTesting();
        mCoordinator.setTabObserver(mMockAccessoryTabObserver);
    }

    @Test
    public void testCreatesValidSubComponents() {
        assertThat(mCoordinator, is(notNullValue()));
        assertThat(mMediator, is(notNullValue()));
        assertThat(mModel, is(notNullValue()));
    }

    @Test
    public void testChangingTabsNotifiesTabObserver() {
        mModel.get(TABS).addObserver(mMockTabListObserver);

        // Calling addTab on the coordinator should make the model propagate that it has a new tab.
        mCoordinator.getTabSwitchingDelegate().setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});
        verify(mMockTabListObserver).onItemRangeInserted(mModel.get(TABS), 0, 1);
        assertThat(mModel.get(TABS).size(), is(1));
        assertThat(mModel.get(TABS).get(0), is(mTestTab));
    }

    @Test
    public void testModelDoesntNotifyUnchangedActiveTab() {
        mModel.addObserver(mMockPropertyObserver);

        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        mModel.set(ACTIVE_TAB, null);
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        verify(mMockPropertyObserver, never()).onPropertyChanged(mModel, ACTIVE_TAB);

        mModel.set(ACTIVE_TAB, 0);
        assertThat(mModel.get(ACTIVE_TAB), is(0));
        verify(mMockPropertyObserver).onPropertyChanged(mModel, ACTIVE_TAB);

        mModel.set(ACTIVE_TAB, 0);
        assertThat(mModel.get(ACTIVE_TAB), is(0));
        verify(mMockPropertyObserver).onPropertyChanged(mModel, ACTIVE_TAB);
    }

    @Test
    public void testClosingTabDismissesOpenSheet() {
        mModel.set(ACTIVE_TAB, 0);
        mModel.addObserver(mMockPropertyObserver);
        assertThat(mModel.get(ACTIVE_TAB), is(0));

        // Closing the active tab should reset the tab which should trigger the visibility delegate.
        mCoordinator.getTabSwitchingDelegate().closeActiveTab();
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        verify(mMockPropertyObserver).onPropertyChanged(mModel, ACTIVE_TAB);
        verify(mMockAccessoryTabObserver).onActiveTabChanged(null);
    }

    @Test
    public void testClosingTabIsNoOpForAlreadyClosedTab() {
        mModel.set(ACTIVE_TAB, null);
        mModel.addObserver(mMockPropertyObserver);

        mCoordinator.getTabSwitchingDelegate().closeActiveTab();
        verifyNoMoreInteractions(
                mMockPropertyObserver, mMockTabListObserver, mMockAccessoryTabObserver);
    }

    @Test
    public void testSetActiveTab() {
        mModel.addObserver(mMockPropertyObserver);
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        mCoordinator.getTabSwitchingDelegate().setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});

        // Set the active tab type to 0 which is the recording_type of `mTestTab`.
        mCoordinator.getTabSwitchingDelegate().setActiveTab(0);

        verify(mMockPropertyObserver).onPropertyChanged(mModel, ACTIVE_TAB);
        assertThat(mModel.get(ACTIVE_TAB), is(0));
    }

    @Test
    public void testSetTabsResetsActiveTab() {
        TabSwitchingDelegate delegate = mCoordinator.getTabSwitchingDelegate();
        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});
        delegate.setActiveTab(0);
        assertThat(delegate.getActiveTab(), is(mTestTab));

        delegate.setTabs(new KeyboardAccessoryData.Tab[0]);
        assertThat(delegate.getActiveTab(), is(nullValue()));
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        verify(mMockAccessoryTabObserver).onActiveTabChanged(null);
    }

    @Test
    public void testSetActiveTab_tabTypeNotFound_throwsException() {
        mModel.addObserver(mMockPropertyObserver);
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        TabSwitchingDelegate delegate = mCoordinator.getTabSwitchingDelegate();
        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});

        // Set the active tab type to 1 which is different from the recording_type of `mTestTab`.
        assertThrows(AssertionError.class, () -> delegate.setActiveTab(1));
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));
        assertThat(delegate.getActiveTab(), is(nullValue()));
        verify(mMockPropertyObserver, never()).onPropertyChanged(mModel, ACTIVE_TAB);
    }

    @Test
    public void testGetButtonCount() {
        TabSwitchingDelegate delegate = mCoordinator.getTabSwitchingDelegate();
        assertThat(delegate.getButtonCount(), is(0));

        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});
        assertThat(delegate.getButtonCount(), is(1));
    }

    @Test
    public void testSetAndResetSelectedButton() {
        TabSwitchingDelegate delegate = mCoordinator.getTabSwitchingDelegate();
        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});
        assertThat(delegate.getSelectedButton(), is(nullValue()));

        delegate.setSelectedButton(0);
        assertThat(delegate.getSelectedButton(), is(0));
        assertThat(mModel.get(SELECTED_BUTTON), is(0));

        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});
        assertThat(delegate.getSelectedButton(), is(nullValue()));
    }

    @Test
    public void testClickSelectedButton() {
        TabSwitchingDelegate delegate = mCoordinator.getTabSwitchingDelegate();
        delegate.setTabs(new KeyboardAccessoryData.Tab[] {mTestTab});

        // Nothing selected.
        assertThat(delegate.clickSelectedButton(), is(false));
        assertThat(mModel.get(ACTIVE_TAB), is(nullValue()));

        delegate.setSelectedButton(0);
        assertThat(delegate.clickSelectedButton(), is(true));
        assertThat(delegate.getSelectedButton(), is(nullValue()));
        assertThat(mModel.get(ACTIVE_TAB), is(0));
    }

    @Test
    public void testSelectionSurvivesButtonRebuild() {
        KeyboardAccessoryData.Tab otherTab =
                new KeyboardAccessoryData.Tab("Addresses", 0, null, 0, 1, null);
        mCoordinator
                .getTabSwitchingDelegate()
                .setTabs(new KeyboardAccessoryData.Tab[] {mTestTab, otherTab});
        KeyboardAccessoryButtonGroupView view = createBoundView();

        mCoordinator.getTabSwitchingDelegate().setSelectedButton(1);
        assertThat(view.getButtons().get(0).isHovered(), is(false));
        assertThat(view.getButtons().get(1).isHovered(), is(true));

        // Changing an icon recreates all buttons.
        ImageButton oldButton = view.getButtons().get(1);
        otherTab.setIconId(R.drawable.search_spark);
        assertThat(view.getButtons().get(1), is(not(oldButton)));
        assertThat(view.getButtons().get(0).isHovered(), is(false));
        assertThat(view.getButtons().get(1).isHovered(), is(true));
    }

    @Test
    public void testTappingButtonClearsSelection() {
        KeyboardAccessoryData.Tab otherTab =
                new KeyboardAccessoryData.Tab("Addresses", 0, null, 0, 1, null);
        mCoordinator
                .getTabSwitchingDelegate()
                .setTabs(new KeyboardAccessoryData.Tab[] {mTestTab, otherTab});
        KeyboardAccessoryButtonGroupView view = createBoundView();

        // Tapping a tab that is not selected opens it and clears the selection.
        mCoordinator.getTabSwitchingDelegate().setSelectedButton(0);
        view.getButtons().get(1).performClick();
        assertThat(mModel.get(ACTIVE_TAB), is(1));
        assertThat(mModel.get(SELECTED_BUTTON), is(nullValue()));
        assertThat(view.getButtons().get(0).isHovered(), is(false));
    }

    private KeyboardAccessoryButtonGroupView createBoundView() {
        Context context = ApplicationProvider.getApplicationContext();
        context.setTheme(R.style.Theme_BrowserUI_DayNight);
        KeyboardAccessoryButtonGroupView view = new KeyboardAccessoryButtonGroupView(context, null);
        mCoordinator.getSheetOpenerCallbacks().onViewBound(view);
        return view;
    }
}
