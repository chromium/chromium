// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.incognito;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.view.View;
import android.widget.ImageView;
import android.widget.ListView;
import android.widget.TextView;

import androidx.core.widget.ImageViewCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHost;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.util.function.Supplier;

/** Unit tests for {@link IncognitoIndicatorCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
})
public class IncognitoIndicatorCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private UserEducationHelper mUserEducationHelper;
    @Mock private Supplier<@Nullable Tracker> mTrackerSupplier;
    @Mock private Tracker mTracker;
    @Mock private ToolbarDataProvider mToolbarDataProvider;
    @Mock private Profile mRegularProfile;
    @Mock private Profile mOtrProfile;
    @Mock private IncognitoTabHost mIncognitoTabHost;

    private Activity mActivity;
    private int mDefaultFallbackWidth;
    private IncognitoIndicatorCoordinator mCoordinator;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        ToolbarLayout parentToolbar =
                (ToolbarLayout)
                        mActivity.getLayoutInflater().inflate(R.layout.toolbar_tablet, null);
        parentToolbar.setToolbarDataProviderForTesting(mToolbarDataProvider);
        mActivity.setContentView(parentToolbar);
        when(mTrackerSupplier.get()).thenReturn(mTracker);
        mDefaultFallbackWidth =
                3 * mActivity.getResources().getDimensionPixelSize(R.dimen.toolbar_button_width);

        mCoordinator =
                new IncognitoIndicatorCoordinator(
                        parentToolbar,
                        mUserEducationHelper,
                        mTrackerSupplier,
                        mThemeColorProvider,
                        mIncognitoStateProvider,
                        () ->
                                MultiWindowUtils.getInstanceCount(
                                        PersistedInstanceType.OFF_THE_RECORD),
                        /* visible= */ false);
        assertNull(
                "Indicator should not be inflated initially.",
                mCoordinator.getIncognitoIndicatorView());
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
        IncognitoTabHostRegistry.getInstance().clearForTesting();
    }

    @Test
    public void testOnIncognitoStateChanged_TogglesVisibility() {
        mCoordinator.setVisibility(/* visible= */ true);

        // Start not in incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ false);
        assertNull(
                "Indicator should not be inflated when not in incognito.",
                mCoordinator.getIncognitoIndicatorView());

        // Transition to incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        View indicator = mCoordinator.getIncognitoIndicatorView();
        assertNotNull("Indicator should be inflated.", indicator);
        assertEquals(View.VISIBLE, indicator.getVisibility());

        // Transition back out of incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ false);
        assertEquals(View.GONE, indicator.getVisibility());
    }

    @Test
    public void testSetVisibility_TogglesVisibility() {
        // Start in incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        View indicator = mCoordinator.getIncognitoIndicatorView();
        assertNotNull("Indicator should be inflated.", indicator);
        assertEquals(View.GONE, indicator.getVisibility());

        // Show toolbar buttons.
        mCoordinator.setVisibility(/* visible= */ true);
        assertSame(indicator, mCoordinator.getIncognitoIndicatorView());
        assertEquals(View.VISIBLE, indicator.getVisibility());

        // Hide toolbar buttons.
        mCoordinator.setVisibility(/* visible= */ false);
        assertEquals(View.GONE, indicator.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testUpdateVisibility_TabStripMigrationDisabled() {
        assertEquals(0, mCoordinator.updateVisibility(300));
        assertNull("Indicator should not be inflated.", mCoordinator.getIncognitoIndicatorView());
    }

    @Test
    public void testUpdateVisibility_ToggleIncognito() {
        // Start not in incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ false);
        assertEquals(0, mCoordinator.updateVisibility(500));
        assertNull("Indicator should not be inflated.", mCoordinator.getIncognitoIndicatorView());

        // Switch to incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        View indicator = mCoordinator.getIncognitoIndicatorView();
        assertNotNull("Indicator should be inflated.", indicator);
        // Force the indicator to measure to a width of 0 so that the fallback width is used.
        indicator.getLayoutParams().width = 0;
        assertEquals(
                "The coordinator should have consumed 3 times the button width by default.",
                mDefaultFallbackWidth,
                mCoordinator.updateVisibility(500));
        assertEquals(View.VISIBLE, indicator.getVisibility());

        assertEquals(
                "The coordinator should still consume 3 times the button width.",
                mDefaultFallbackWidth,
                mCoordinator.updateVisibility(500));
        assertEquals(View.VISIBLE, indicator.getVisibility());

        // Update the indicator's measured width.
        indicator.getLayoutParams().width = 100;

        assertEquals(
                "The coordinator should now consume the previously measured width of the"
                        + " indicator.",
                100,
                mCoordinator.updateVisibility(500));
        assertEquals(View.VISIBLE, indicator.getVisibility());

        // Hide the indicator when there isn't enough available width.
        assertEquals(
                "The coordinator should consume the remaining width, but not show.",
                50,
                mCoordinator.updateVisibility(50));
        assertEquals(View.GONE, indicator.getVisibility());
    }

    @Test
    @DisableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testCreateAndShowMenu() {
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        assertNotNull("Indicator should be inflated.", mCoordinator.getIncognitoIndicatorView());

        MultiWindowUtils.setInstanceCountForTesting(1);
        registerIncognitoTabHostForProfile();

        ModelList modelList = mCoordinator.buildMenuItems(mActivity);
        mCoordinator.createAndShowMenu(mActivity, modelList);
        AnchoredPopupWindow popup = mCoordinator.getMenuWindowForTesting();
        assertNotNull(popup);
        assertTrue(popup.isShowing());

        ListView menuList = popup.getContentView().findViewById(R.id.menu_list);
        assertNotNull(menuList);
        View itemView = menuList.getAdapter().getView(0, null, menuList);
        assertTrue(itemView.performClick());

        verify(mIncognitoTabHost)
                .closeAllIncognitoTabs(mRegularProfile, OtrProfileId.getPrimaryOtrProfileId());
        assertFalse(popup.isShowing());
    }

    @Test
    public void testBuildMenuItems() {
        MultiWindowUtils.setInstanceCountForTesting(5);

        ModelList items = mCoordinator.buildMenuItems(mActivity);
        assertEquals(1, items.size());
        assertEquals(
                R.id.close_all_incognito_windows_menu_id,
                items.get(0).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                "Menu item title is incorrect.",
                "Close 5 Incognito windows",
                items.get(0).model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testSetVisibility_TriggersIPH() {
        // Start in incognito.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);

        // Show coordinator. This should trigger IPH.
        mCoordinator.setVisibility(/* visible= */ true);

        ArgumentCaptor<IphCommand> captor = ArgumentCaptor.forClass(IphCommand.class);
        verify(mUserEducationHelper).requestShowIph(captor.capture());
        IphCommand command = captor.getValue();
        assertEquals(
                FeatureConstants.IPH_INCOGNITO_INDICATOR_CLOSE_ALL_WINDOWS, command.featureName);
        assertEquals(mCoordinator.getIncognitoIndicatorView(), command.anchorView);

        // Hiding and showing again should trigger it again (though BE might block it,
        // coordinator should still request it).
        mCoordinator.setVisibility(/* visible= */ false);
        mCoordinator.setVisibility(/* visible= */ true);
        verify(mUserEducationHelper, times(2)).requestShowIph(any());
    }

    @Test
    public void testOnClick_NotifiesUsedEvent() {
        // Make it visible so onClick doesn't early return.
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        mCoordinator.setVisibility(/* visible= */ true);

        // Trigger click.
        mCoordinator.getIncognitoIndicatorView().performClick();

        // Verify event notified.
        verify(mTracker).notifyEvent(EventConstants.INCOGNITO_INDICATOR_CLOSE_ALL_WINDOWS_USED);
    }

    @Test
    public void testOnClick_IncognitoCardMenu() {
        DeviceInfo.setIsDesktopForTesting(true);
        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        mCoordinator.setVisibility(/* visible= */ true);

        final int windowCount = 1;
        MultiWindowUtils.setInstanceCountForTesting(windowCount);

        mCoordinator.getIncognitoIndicatorView().performClick();

        AnchoredPopupWindow popup = mCoordinator.getMenuWindowForTesting();
        assertNotNull(popup);
        assertTrue(popup.isShowing());

        View contentView = popup.getContentView();
        assertNotNull(contentView);
        assertNotNull(contentView.findViewById(R.id.incognito_menu_card));

        TextView closeButton = contentView.findViewById(R.id.close_all_incognito_windows_button);
        assertNotNull(closeButton);
        assertNotNull(closeButton.getBackground());
        registerIncognitoTabHostForProfile();

        assertEquals("Close 1 Incognito window", closeButton.getText().toString());
        closeButton.performClick();

        verify(mIncognitoTabHost)
                .closeAllIncognitoTabs(mRegularProfile, OtrProfileId.getPrimaryOtrProfileId());
        assertTrue(
                mUserActionTester.getActions().contains("MobileIncognitoIndicatorCloseAllWindows"));
        assertFalse(popup.isShowing());
        assertNull(mCoordinator.getMenuWindowForTesting());
    }

    @Test
    public void testOnTintChanged_UpdatesIconAndTextTint() {
        ColorStateList focusedTint = ColorStateList.valueOf(Color.WHITE);
        ColorStateList unfocusedTint = ColorStateList.valueOf(Color.GRAY);
        when(mThemeColorProvider.getActivityFocusTint()).thenReturn(focusedTint);

        mCoordinator.onIncognitoStateChanged(/* isIncognito= */ true);
        mCoordinator.setVisibility(/* visible= */ true);
        View indicator = mCoordinator.getIncognitoIndicatorView();
        assertNotNull(indicator);

        ImageView icon = indicator.findViewById(R.id.incognito_indicator_icon);
        TextView text = indicator.findViewById(R.id.incognito_indicator_text);
        assertNotNull(icon);
        assertNotNull(text);
        assertEquals(focusedTint, ImageViewCompat.getImageTintList(icon));
        assertEquals(focusedTint, text.getTextColors());

        mCoordinator.onTintChanged(focusedTint, unfocusedTint, 0.4f, BrandedColorScheme.INCOGNITO);
        assertEquals(unfocusedTint, ImageViewCompat.getImageTintList(icon));
        assertEquals(unfocusedTint, text.getTextColors());

        mCoordinator.onTintChanged(focusedTint, focusedTint, 1.0f, BrandedColorScheme.INCOGNITO);
        assertEquals(focusedTint, ImageViewCompat.getImageTintList(icon));
        assertEquals(focusedTint, text.getTextColors());
    }

    private void registerIncognitoTabHostForProfile() {
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mOtrProfile.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(mToolbarDataProvider.getProfile()).thenReturn(mOtrProfile);
        IncognitoTabHostRegistry.getInstance().register(mIncognitoTabHost);
    }
}
