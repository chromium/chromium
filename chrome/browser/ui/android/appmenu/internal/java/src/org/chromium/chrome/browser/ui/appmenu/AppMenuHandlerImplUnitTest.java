// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.appmenu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler.AppMenuItemType;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link AppMenuHandlerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class AppMenuHandlerImplUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AppMenuPropertiesDelegate mPropertiesDelegate;
    @Mock private AppMenuDelegate mAppMenuDelegate;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;

    private Activity mActivity;
    private View mAnchorView;
    private AppMenuHandlerImpl mAppMenuHandler;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mAnchorView = new View(mActivity);
        mActivity.setContentView(mAnchorView);
        ShadowLooper.idleMainLooper();

        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);
        when(mBrowserControlsStateProvider.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mPropertiesDelegate.getMenuItems())
                .thenAnswer(
                        _ -> {
                            ModelList menuItems = new ModelList();
                            PropertyModel itemModel =
                                    new PropertyModel.Builder(AppMenuItemProperties.ALL_KEYS)
                                            .with(AppMenuItemProperties.MENU_ITEM_ID, 1)
                                            .with(AppMenuItemProperties.TITLE, "Item")
                                            .with(AppMenuItemProperties.ENABLED, true)
                                            .build();
                            menuItems.add(new ListItem(AppMenuItemType.STANDARD, itemModel));
                            return menuItems;
                        });

        mAppMenuHandler =
                new AppMenuHandlerImpl(
                        mActivity,
                        mPropertiesDelegate,
                        mAppMenuDelegate,
                        mActivity.getWindow().getDecorView(),
                        mActivityLifecycleDispatcher,
                        new View(mActivity),
                        () -> new Rect(0, 0, 1000, 1000),
                        mWindowAndroid,
                        mBrowserControlsStateProvider,
                        /* submenuHeaderMenuId= */ 0);
    }

    @After
    public void tearDown() {
        mAppMenuHandler.destroy();
        mUserActionTester.tearDown();
    }

    @Test
    public void testShowAppMenu_recordsBottomBarUserActionOnlyWhenFromBottomBar() {
        assertTrue(
                mAppMenuHandler.showAppMenu(
                        mAnchorView,
                        /* startDragging= */ false,
                        /* isFromBottomBar= */ true,
                        /* isFromPointer= */ false));
        assertEquals(1, mUserActionTester.getActionCount("MobileMenuShow"));
        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.AppMenu"));

        mAppMenuHandler.hideAppMenu();

        assertTrue(
                mAppMenuHandler.showAppMenu(
                        mAnchorView,
                        /* startDragging= */ false,
                        /* isFromBottomBar= */ false,
                        /* isFromPointer= */ false));
        assertEquals(2, mUserActionTester.getActionCount("MobileMenuShow"));
        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.AppMenu"));
    }
}
