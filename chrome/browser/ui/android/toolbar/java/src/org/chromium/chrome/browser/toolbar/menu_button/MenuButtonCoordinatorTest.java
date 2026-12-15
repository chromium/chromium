// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.toolbar.menu_button;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.LayoutInflater;
import android.widget.FrameLayout;
import android.widget.ImageButton;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.ui.appmenu.AppMenuButtonHelper;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for ToolbarAppMenuManager. */
@RunWith(BaseRobolectricTestRunner.class)
public class MenuButtonCoordinatorTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Runnable mClearOmniboxFocus;
    @Mock private AppMenuCoordinator mAppMenuCoordinator;
    @Mock private AppMenuHandler mAppMenuHandler;
    @Mock private AppMenuButtonHelper mAppMenuButtonHelper;
    @Mock private AppMenuPropertiesDelegate mAppMenuPropertiesDelegate;
    @Mock private Runnable mRequestRenderRunnable;
    @Mock ThemeColorProvider mThemeColorProvider;
    @Mock IncognitoStateProvider mIncognitoStateProvider;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private MenuButtonCoordinator.VisibilityDelegate mVisibilityDelegate;

    private Activity mActivity;
    private ImageButton mImageButton;
    private BrowserStateBrowserControlsVisibilityDelegate mControlsVisibilityDelegate;
    private MenuUiState mMenuUiState;
    private OneshotSupplierImpl<AppMenuCoordinator> mAppMenuSupplier;
    private MenuButtonCoordinator mMenuButtonCoordinator;

    @Before
    public void setUp() {
        mControlsVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        ObservableSuppliers.alwaysFalse());
        doReturn(mAppMenuHandler).when(mAppMenuCoordinator).getAppMenuHandler();
        doReturn(mAppMenuButtonHelper).when(mAppMenuHandler).createAppMenuButtonHelper();
        doReturn(mAppMenuPropertiesDelegate)
                .when(mAppMenuCoordinator)
                .getAppMenuPropertiesDelegate();
        mAppMenuSupplier = new OneshotSupplierImpl<>();
        mMenuUiState = new MenuUiState();
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        FrameLayout contentView = new FrameLayout(mActivity);
        mActivity.setContentView(contentView);
        LayoutInflater.from(mActivity).inflate(R.layout.menu_button, contentView, true);
        MenuButton menuButton = mActivity.findViewById(R.id.menu_button_wrapper);
        mImageButton = menuButton.getImageButton();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        doReturn(mKeyboardDelegate).when(mWindowAndroid).getKeyboardDelegate();

        initMenuButtonCoordinator(null);
    }

    @After
    public void tearDown() {
        if (mMenuButtonCoordinator != null) {
            mMenuButtonCoordinator.destroy();
        }
    }

    @Test
    public void testEnterKeyPress() {
        mAppMenuSupplier.set(mAppMenuCoordinator);
        RobolectricUtil.runAllBackgroundAndUi();

        mMenuButtonCoordinator.onEnterKeyPress();
        verify(mAppMenuButtonHelper).onEnterKeyPress(mImageButton);

        mMenuButtonCoordinator.destroy();
        mMenuButtonCoordinator.onEnterKeyPress();
        verify(mAppMenuButtonHelper, times(1)).onEnterKeyPress(mImageButton);
    }

    @Test
    public void testSetHighlight() {
        mAppMenuSupplier.set(mAppMenuCoordinator);
        RobolectricUtil.runAllBackgroundAndUi();

        mMenuButtonCoordinator.highlightMenuItemOnShow(R.id.close_all_tabs_menu_id);
        verify(mAppMenuButtonHelper).highlightMenuItemOnShow(R.id.close_all_tabs_menu_id);
    }

    @Test
    public void testVisibilityDelegate_isVisible() {
        mVisibilityDelegate = mock(MenuButtonCoordinator.VisibilityDelegate.class);
        initMenuButtonCoordinator(mVisibilityDelegate);

        when(mVisibilityDelegate.isMenuButtonVisible()).thenReturn(true);
        assertTrue(
                "Should return visibility from VisibilityDelegate",
                mMenuButtonCoordinator.isVisible());

        when(mVisibilityDelegate.isMenuButtonVisible()).thenReturn(false);
        assertFalse(
                "Should return visibility from VisibilityDelegate",
                mMenuButtonCoordinator.isVisible());
    }

    @Test
    public void testVisibilityDelegate_disable() {
        mVisibilityDelegate = mock(MenuButtonCoordinator.VisibilityDelegate.class);
        initMenuButtonCoordinator(mVisibilityDelegate);

        mMenuButtonCoordinator.disableMenuButton();
        verify(mVisibilityDelegate).setMenuButtonVisible(false);
    }

    private void initMenuButtonCoordinator(
            MenuButtonCoordinator.VisibilityDelegate visibilityDelegate) {
        // clang-format off
        mMenuButtonCoordinator =
                new MenuButtonCoordinator(
                        mActivity,
                        mAppMenuSupplier,
                        mControlsVisibilityDelegate,
                        mWindowAndroid,
                        mClearOmniboxFocus,
                        mRequestRenderRunnable,
                        true,
                        SupplierUtils.alwaysFalse(),
                        mThemeColorProvider,
                        mIncognitoStateProvider,
                        SupplierUtils.ofNull(),
                        () -> {},
                        R.id.menu_button_wrapper,
                        visibilityDelegate,
                        /* isWebApp= */ false);
        // clang-format on
    }
}
