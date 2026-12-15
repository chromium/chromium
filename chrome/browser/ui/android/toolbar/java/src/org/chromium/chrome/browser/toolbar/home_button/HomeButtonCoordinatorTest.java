// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.home_button;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.content.res.ColorStateList;
import android.view.ContextThemeWrapper;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.actions.ActionRegistry;
import org.chromium.chrome.browser.ui.actions.HomeActionProperties;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.ClickWithMetaStateCallback;

/** Unit tests for HomeButtonCoordinator. */
@RunWith(BaseRobolectricTestRunner.class)
public class HomeButtonCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private Context mContext;
    private HomeButton mHomeButton;
    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private ColorStateList mColorStateList;
    @Mock private ClickWithMetaStateCallback mClickCallback;
    @Mock private Callback<Context> mOnMenuClickCallback;

    private boolean mIsHomeButtonMenuDisabled;
    private HomeButtonCoordinator mHomeButtonCoordinator;
    private ActionRegistry mActionRegistry;
    private PropertyModel mPropertyModel;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mHomeButton = new HomeButton(mContext, null);
        mHomeButton.setAttachedToWindowForTesting();

        mIsHomeButtonMenuDisabled = false;
        mActionRegistry = new ActionRegistry();
        mPropertyModel = new PropertyModel.Builder(HomeActionProperties.ALL_KEYS).build();
        mActionRegistry.register(ActionId.HOME_BUTTON, mPropertyModel);

        mHomeButtonCoordinator =
                new HomeButtonCoordinator(
                        mContext,
                        mHomeButton,
                        mClickCallback,
                        mOnMenuClickCallback,
                        () -> mIsHomeButtonMenuDisabled,
                        mThemeColorProvider,
                        mIncognitoStateProvider,
                        mActionRegistry);
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
        mHomeButtonCoordinator.destroy();
    }

    @Test
    public void testListMenu() {
        assertTrue(mHomeButtonCoordinator.onLongClickHomeButton(mHomeButton));

        var delegate = mPropertyModel.get(HomeActionProperties.LONG_PRESS_MENU_DELEGATE);
        assertNotNull(delegate);
        delegate.getListMenu();

        assertNotNull(mHomeButtonCoordinator.getMenuForTesting());
        assertEquals(1, mHomeButtonCoordinator.getMenuForTesting().size());
    }

    @Test
    public void testListMenuDisabled() {
        mIsHomeButtonMenuDisabled = true;
        assertFalse(mHomeButtonCoordinator.onLongClickHomeButton(mHomeButton));

        assertNull(mHomeButtonCoordinator.getMenuForTesting());
    }

    @Test
    public void testOnTintChanged() {
        mHomeButtonCoordinator.onTintChanged(
                mColorStateList,
                mColorStateList,
                /* unfocusedAlpha= */ 1.0f,
                BrandedColorScheme.APP_DEFAULT);
        assertEquals(mColorStateList, mHomeButton.getImageTintList());
    }

    @Test
    public void testModelUpdates() {
        ClickWithMetaStateCallback callback =
                mPropertyModel.get(HomeActionProperties.CLICK_WITH_META_CALLBACK);
        assertNotNull(callback);
        assertNotNull(mPropertyModel.get(HomeActionProperties.LONG_PRESS_MENU_DELEGATE));

        callback.onClickWithMeta(/* metaState= */ 1, /* buttonState= */ 2);
        verify(mClickCallback).onClickWithMeta(1, 2);
        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.Home"));

        mHomeButton.performClick();
        verify(mClickCallback).onClickWithMeta(0, 0);
        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.Home"));
    }
}
