// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.toolbar;

import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_LIGHT;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.ComponentName;
import android.content.Context;
import android.graphics.Color;
import android.graphics.Rect;
import android.net.Uri;
import android.view.ContextThemeWrapper;

import androidx.browser.customtabs.CustomTabColorSchemeParams;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsIntent.ColorScheme;
import androidx.browser.customtabs.CustomTabsSession;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappIcon;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.IncognitoCustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.content.TabCreationMode;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.customtabs.features.toolbar.BrowserServicesThemeColorProvider.ThemeColorSource;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.theme.ThemeColorProvider.TintObserver;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.styles.ChromeColors;

@RunWith(BaseRobolectricTestRunner.class)
public class BrowserServicesThemeColorProviderUnitTest {
    private static final int LIGHT_COLOR = Color.GREEN;
    private static final int DARK_COLOR = Color.BLACK;

    @Rule public MockitoRule mockitoRule = MockitoJUnit.rule();

    @Mock public Tab tab;
    @Mock public ToolbarThemeColorProvider mToolbarThemeColorProvider;
    @Mock public CustomTabActivityTabProvider mCustomTabActivityTabProvider;
    @Mock public DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock public TabObserverRegistrar mTabObserverRegistrar;
    @Mock public ActivityLifecycleDispatcher mActivityLifecycleDispatcher;

    private Context mContext;

    @Before
    public void setup() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
    }

    private BrowserServicesThemeColorProvider createThemeColorProvider(
            BrowserServicesIntentDataProvider intentDataProvider) {
        return new BrowserServicesThemeColorProvider(
                mContext,
                intentDataProvider,
                mToolbarThemeColorProvider,
                mCustomTabActivityTabProvider,
                mTabObserverRegistrar,
                mActivityLifecycleDispatcher,
                mDesktopWindowStateManager);
    }

    private BrowserServicesIntentDataProvider buildCctIntentDataProvider(
            @ColorScheme int colorScheme,
            @Nullable CustomTabColorSchemeParams schemeParams,
            boolean isOpenedByChrome,
            boolean isIncognito) {
        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));
        var builder = new CustomTabsIntent.Builder(session);
        if (schemeParams != null) {
            builder.setColorSchemeParams(colorScheme, schemeParams);
        } else {
            builder.setColorScheme(colorScheme);
        }

        var intent = builder.build().intent;
        IntentUtils.setForceIsTrustedIntentForTesting(isOpenedByChrome);

        if (isIncognito) {
            intent.setData(Uri.parse("http://www.example.com"));
            return new IncognitoCustomTabIntentDataProvider(intent, mContext, colorScheme);
        } else {
            return new CustomTabIntentDataProvider(intent, mContext, colorScheme);
        }
    }

    @Test
    public void testTabOpenedByChromeHasIntentColor_UseDefaultTheme() {
        var colorParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(DARK_COLOR).build();
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        colorParams,
                        /* isOpenedByChrome= */ true,
                        /* isIncognito= */ false);

        assertEquals(
                "Intent theme is expected",
                ThemeColorSource.INTENT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, null));
    }

    @Test
    public void testReparentingTabOpenedByChromeNoIntentColor_UseDefaultTheme() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ true,
                        /* isIncognito= */ false);

        assertEquals(
                "Default theme is expected",
                ThemeColorSource.BROWSER_DEFAULT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, null));
    }

    @Test
    public void testCCTOpenedByChromeNoIntentColor_UsePageTheme() {
        when(tab.isThemingAllowed()).thenReturn(true);
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ true,
                        /* isIncognito= */ false);

        assertEquals(
                "Page theme is expected",
                ThemeColorSource.WEB_PAGE_THEME,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, tab));
    }

    @Test
    public void testFullscreenWebApp_UseDefaultTheme() {
        when(tab.isThemingAllowed()).thenReturn(true);
        BrowserServicesIntentDataProvider webAppIntentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        when(webAppIntentDataProvider.isOpenedByChrome()).thenReturn(false);
        when(webAppIntentDataProvider.getWebappExtras())
                .thenReturn(buildWebAppExtras(DisplayMode.FULLSCREEN));
        assertEquals(
                "Default theme is expected, to keep status bar visible",
                ThemeColorSource.BROWSER_DEFAULT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        webAppIntentDataProvider, false, tab));
    }

    @Test
    public void testUseTabThemeColor() {
        when(tab.isThemingAllowed()).thenReturn(true);
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);

        assertEquals(
                "Default theme is expected by default",
                ThemeColorSource.BROWSER_DEFAULT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, tab));
    }

    @Test
    public void testIntentHasCustomColor() {
        var colorSchemeParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(DARK_COLOR).build();
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ colorSchemeParams,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);

        assertEquals(
                "Intent theme is expected",
                ThemeColorSource.INTENT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, null));
    }

    @Test
    public void testDefaultColorTheme() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);

        assertEquals(
                "Default theme is expected",
                ThemeColorSource.BROWSER_DEFAULT,
                BrowserServicesThemeColorProvider.computeColorSource(
                        intentDataProvider, false, null));
    }

    @Test
    public void testLightColorTabTheme_TabColorWithLightScheme() {
        // emulate not incognito tab with page theme
        when(tab.getThemeColor()).thenReturn(LIGHT_COLOR);
        when(mToolbarThemeColorProvider.getToolbarBackgroundColor(eq(tab))).thenReturn(LIGHT_COLOR);
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.WEB_PAGE_THEME, tab);
        assertEquals("Should be tab color", LIGHT_COLOR, actual.color);
        assertEquals(
                "Should be light scheme",
                BrandedColorScheme.LIGHT_BRANDED_THEME,
                actual.brandedColorScheme);
    }

    @Test
    public void testDarkColorTabTheme_TabColorWithDarkScheme() {
        // emulate not incognito tab with page theme
        when(tab.getThemeColor()).thenReturn(DARK_COLOR);
        when(mToolbarThemeColorProvider.getToolbarBackgroundColor(eq(tab))).thenReturn(DARK_COLOR);
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.WEB_PAGE_THEME, tab);
        assertEquals("Should be tab color", DARK_COLOR, actual.color);
        assertEquals(
                "Should be dark scheme",
                BrandedColorScheme.DARK_BRANDED_THEME,
                actual.brandedColorScheme);
    }

    @Test
    public void testLightColorIntentTheme_IntentColorLightScheme() {
        // emulate not incognito tab with intent theme
        var colorSchemeParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(LIGHT_COLOR).build();
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ colorSchemeParams,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.INTENT, tab);
        assertEquals("Should be intent color", LIGHT_COLOR, actual.color);
        assertEquals(
                "Should be light scheme",
                BrandedColorScheme.LIGHT_BRANDED_THEME,
                actual.brandedColorScheme);
    }

    @Test
    public void testDarkColorIntentTheme_IntentColorDarkScheme() {
        // emulate not incognito tab with intent theme
        var colorSchemeParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(DARK_COLOR).build();
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ colorSchemeParams,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.INTENT, tab);
        assertEquals("Should be intent color", DARK_COLOR, actual.color);
        assertEquals(
                "Should be dark scheme",
                BrandedColorScheme.DARK_BRANDED_THEME,
                actual.brandedColorScheme);
    }

    @Test
    public void testChromeTheme() {
        // emulate not incognito tab with chrome default theme
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.BROWSER_DEFAULT, tab);
        assertEquals(
                "Should be app default color",
                ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ false),
                actual.color);
        assertEquals(
                "Should be chrome default scheme",
                BrandedColorScheme.APP_DEFAULT,
                actual.brandedColorScheme);
    }

    @Test
    public void testSSLStateUpdateRecomputesTheme() {
        when(tab.isThemingAllowed()).thenReturn(true);
        when(mCustomTabActivityTabProvider.get()).thenReturn(tab);
        when(mToolbarThemeColorProvider.getToolbarBackgroundColor(eq(tab))).thenReturn(LIGHT_COLOR);
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);
        themeColorProvider.setUseTabTheme(true);

        assertEquals(
                "Should use the page theme color before the SSL state changes",
                LIGHT_COLOR,
                themeColorProvider.getThemeColor());

        int defaultColor = ChromeColors.getDefaultThemeColor(mContext, false);
        when(mToolbarThemeColorProvider.getToolbarBackgroundColor(eq(tab)))
                .thenReturn(defaultColor);
        themeColorProvider.getTabObserver().onSSLStateUpdated(tab);

        assertEquals(
                "Should refresh the theme color when the SSL state changes",
                defaultColor,
                themeColorProvider.getThemeColor());
        assertEquals(
                "Should refresh the color scheme when the SSL state changes",
                BrandedColorScheme.APP_DEFAULT,
                themeColorProvider.getBrandedColorScheme());
    }

    @Test
    public void testAttachedToInitialTabRecomputesIntentTheme() {
        var colorParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(DARK_COLOR).build();
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        colorParams,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var tabProvider = new CustomTabActivityTabProvider(/* speculatedUrl= */ null);
        var tabObserverRegistrar = new TabObserverRegistrar();
        tabObserverRegistrar.associateWithActivity(mActivityLifecycleDispatcher, tabProvider);
        var themeColorProvider =
                new BrowserServicesThemeColorProvider(
                        mContext,
                        intentDataProvider,
                        mToolbarThemeColorProvider,
                        tabProvider,
                        tabObserverRegistrar,
                        mActivityLifecycleDispatcher,
                        mDesktopWindowStateManager);

        assertEquals(
                "Should use the intent toolbar color before the initial tab is attached",
                DARK_COLOR,
                themeColorProvider.getThemeColor());
        assertEquals(
                "Should use the branded color scheme before the initial tab is attached",
                BrandedColorScheme.DARK_BRANDED_THEME,
                themeColorProvider.getBrandedColorScheme());

        int defaultColor = ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ false);
        when(tab.isThemingAllowed()).thenReturn(false);
        tabProvider.setInitialTab(tab, TabCreationMode.HIDDEN);

        assertEquals(
                "Should fall back to default color when initial tab disallows theming",
                defaultColor,
                themeColorProvider.getThemeColor());
        assertEquals(
                "Should fall back to default color scheme when initial tab disallows theming",
                BrandedColorScheme.APP_DEFAULT,
                themeColorProvider.getBrandedColorScheme());
    }

    @Test
    public void testIncognitoTheme() {
        // emulate incognito tab with chrome default theme
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ true);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        // check
        var actual = themeColorProvider.calculateTheme(ThemeColorSource.BROWSER_DEFAULT, tab);
        assertEquals(
                "Should be incognito color",
                ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ true),
                actual.color);
        assertEquals(
                "Should be incognito scheme",
                BrandedColorScheme.INCOGNITO,
                actual.brandedColorScheme);
    }

    @Test
    public void testDesktopWindowing_ObserverRegisteredAndTriggered() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        verify(mDesktopWindowStateManager).addObserver(themeColorProvider);

        TintObserver tintObserver = mock(TintObserver.class);
        themeColorProvider.addTintObserver(tintObserver);

        // When in desktop windowing mode
        Rect rect = new Rect(0, 0, 800, 40);
        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(new AppHeaderState(rect, rect, true));

        themeColorProvider.onDesktopWindowingModeChanged(true);

        var expectedFocusTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, BrandedColorScheme.APP_DEFAULT, true);
        assertEquals(
                "Focus tint should match active desktop window tint",
                expectedFocusTint,
                themeColorProvider.getActivityFocusTint());
    }

    @Test
    public void testDesktopWindowing_ActivityFocusChanged() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        Rect rect = new Rect(0, 0, 800, 40);
        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(new AppHeaderState(rect, rect, true));

        // When window focus is lost
        themeColorProvider.onTopResumedActivityChanged(false);

        var unfocusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, BrandedColorScheme.APP_DEFAULT, false);
        var focusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, BrandedColorScheme.APP_DEFAULT, true);

        assertEquals(
                "Focus tint should be unfocused tint when activity loses focus",
                unfocusedTint,
                themeColorProvider.getActivityFocusTint());
        assertNotEquals(
                "Unfocused tint should differ from focused tint", focusedTint, unfocusedTint);

        // When window focus is regained
        themeColorProvider.onTopResumedActivityChanged(true);
        assertEquals(
                "Focus tint should be focused tint when activity gains focus",
                focusedTint,
                themeColorProvider.getActivityFocusTint());
    }

    @Test
    public void testDesktopWindowing_ModeChangedWhileUnfocused() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        Rect rect = new Rect(0, 0, 800, 40);
        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(new AppHeaderState(rect, rect, true));
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(true);

        themeColorProvider.onDesktopWindowingModeChanged(true);

        var unfocusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, BrandedColorScheme.APP_DEFAULT, false);
        assertEquals(
                "Focus tint should be unfocused tint when transitioning to DW mode while unfocused",
                unfocusedTint,
                themeColorProvider.getActivityFocusTint());
    }

    @Test
    public void testDesktopWindowing_UnfocusedStartupState() {
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(true);
        Rect rect = new Rect(0, 0, 800, 40);
        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(new AppHeaderState(rect, rect, true));

        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        var unfocusedTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, BrandedColorScheme.APP_DEFAULT, false);
        assertEquals(
                "Initial focus tint should be unfocused if starting in unfocused window",
                unfocusedTint,
                themeColorProvider.getActivityFocusTint());
    }

    @Test
    public void testDestroy_UnregistersDesktopWindowStateManagerObserver() {
        var intentDataProvider =
                buildCctIntentDataProvider(
                        COLOR_SCHEME_LIGHT,
                        /* schemeParams= */ null,
                        /* isOpenedByChrome= */ false,
                        /* isIncognito= */ false);
        var themeColorProvider = createThemeColorProvider(intentDataProvider);

        themeColorProvider.destroy();
        verify(mDesktopWindowStateManager).removeObserver(themeColorProvider);
    }

    private static WebappExtras buildWebAppExtras(final int displayMode) {
        return new WebappExtras(
                /* id= */ "",
                /* url= */ "",
                /* scopeUrl= */ "",
                /* icon= */ new WebappIcon(),
                /* name= */ "",
                /* shortName= */ "",
                /* displayMode= */ displayMode,
                /* orientation= */ 0,
                /* source= */ 0,
                /* backgroundColor= */ 0,
                /* darkBackgroundColor= */ 0,
                /* defaultBackgroundColor= */ 0,
                /* isIconGenerated= */ false,
                /* isIconAdaptive= */ false,
                /* shouldForceNavigation= */ false);
    }
}
