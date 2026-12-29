// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsetsController;

import androidx.browser.customtabs.CustomTabsIntent;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.ColorProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.intents.WebappExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappIcon;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.content.CustomTabIntentHandler;
import org.chromium.chrome.browser.customtabs.features.WebappInsetsConsumer;
import org.chromium.chrome.browser.customtabs.features.toolbar.BrowserServicesThemeColorProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.SystemBarColorHelper;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.webapk.test.WebApkTestHelper;

/** Unit tests for {@link WebappActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = 33)
public class WebappActivityTest {
    private static class TestWebappActivity extends WebappActivity {
        private @Nullable BrowserServicesIntentDataProvider mMockIntentDataProvider;
        private @Nullable EdgeToEdgeManager mMockEdgeToEdgeManager;
        private @Nullable Window mMockWindow;

        @Override
        public @Nullable EdgeToEdgeManager getEdgeToEdgeManager() {
            return mMockEdgeToEdgeManager != null
                    ? mMockEdgeToEdgeManager
                    : super.getEdgeToEdgeManager();
        }

        @Override
        public Window getWindow() {
            return mMockWindow != null ? mMockWindow : super.getWindow();
        }

        void setNavigationBarTestDependencies(EdgeToEdgeManager manager, Window window) {
            mMockEdgeToEdgeManager = manager;
            mMockWindow = window;
        }

        void callUpdateNavigationBarColor() {
            updateNavigationBarColor();
        }

        void setMockIntentDataProvider(@Nullable BrowserServicesIntentDataProvider provider) {
            mMockIntentDataProvider = provider;
        }

        @Override
        public @Nullable BrowserServicesIntentDataProvider getIntentDataProvider() {
            return mMockIntentDataProvider != null
                    ? mMockIntentDataProvider
                    : super.getIntentDataProvider();
        }

        BrowserServicesIntentDataProvider callBuildIntentDataProvider(Intent intent) {
            return buildIntentDataProvider(intent, CustomTabsIntent.COLOR_SCHEME_LIGHT);
        }

        @Nullable Drawable callGetBackgroundDrawable() {
            return getBackgroundDrawable();
        }
    }

    private static class TestSameTaskWebApkActivity extends SameTaskWebApkActivity {
        private @Nullable BrowserServicesIntentDataProvider mMockIntentDataProvider;

        void setMockIntentDataProvider(@Nullable BrowserServicesIntentDataProvider provider) {
            mMockIntentDataProvider = provider;
        }

        @Override
        public @Nullable BrowserServicesIntentDataProvider getIntentDataProvider() {
            return mMockIntentDataProvider != null
                    ? mMockIntentDataProvider
                    : super.getIntentDataProvider();
        }

        BrowserServicesIntentDataProvider callBuildIntentDataProvider(Intent intent) {
            return buildIntentDataProvider(intent, CustomTabsIntent.COLOR_SCHEME_LIGHT);
        }

        @Nullable Drawable callGetBackgroundDrawable() {
            return getBackgroundDrawable();
        }
    }

    private WebappExtras createWebappExtras(
            @Nullable Integer backgroundColor, int defaultBackgroundColor) {
        return new WebappExtras(
                "id",
                "https://example.com",
                "https://example.com",
                new WebappIcon(),
                "name",
                "shortName",
                DisplayMode.STANDALONE,
                0,
                0,
                backgroundColor,
                null,
                defaultBackgroundColor,
                false,
                false,
                false);
    }

    @Test
    @Features.DisableFeatures(ChromeFeatureList.WEB_APP_SHORT_EDGES_CUTOUT_MODE)
    public void activityTokenWithoutWebappInsetsConsumerUsesManifestNavigationBarColor() {
        TestWebappActivity activity = new TestWebappActivity();
        BrowserServicesIntentDataProvider provider = mock(BrowserServicesIntentDataProvider.class);
        ColorProvider colorProvider = mock(ColorProvider.class);
        EdgeToEdgeManager manager = mock(EdgeToEdgeManager.class);
        EdgeToEdgeSystemBarColorHelper colorHelper = mock(EdgeToEdgeSystemBarColorHelper.class);
        when(provider.getColorProvider()).thenReturn(colorProvider);
        when(colorProvider.getNavigationBarColor()).thenReturn(Color.RED);
        when(manager.getEdgeToEdgeSystemBarColorHelper()).thenReturn(colorHelper);
        activity.setMockIntentDataProvider(provider);
        activity.setNavigationBarTestDependencies(
                manager, Robolectric.buildActivity(Activity.class).get().getWindow());
        ReflectionHelpers.setField(
                activity,
                "mBrowserServicesThemeColorProvider",
                mock(BrowserServicesThemeColorProvider.class));

        activity.callUpdateNavigationBarColor();

        verify(colorHelper).setNavigationBarColor(Color.RED);
    }

    @Test
    public void navigationBarColorFollowsWebappInsetsConsumerTokens() {
        TestWebappActivity activity = new TestWebappActivity();
        BrowserServicesIntentDataProvider provider = mock(BrowserServicesIntentDataProvider.class);
        ColorProvider colorProvider = mock(ColorProvider.class);
        EdgeToEdgeManager manager = mock(EdgeToEdgeManager.class);
        EdgeToEdgeSystemBarColorHelper colorHelper = mock(EdgeToEdgeSystemBarColorHelper.class);
        BrowserServicesThemeColorProvider themeColorProvider =
                mock(BrowserServicesThemeColorProvider.class);
        when(provider.getColorProvider()).thenReturn(colorProvider);
        when(colorProvider.getNavigationBarColor()).thenReturn(Color.RED);
        when(manager.getEdgeToEdgeSystemBarColorHelper()).thenReturn(colorHelper);
        when(themeColorProvider.getThemeColor()).thenReturn(Color.WHITE);
        activity.setMockIntentDataProvider(provider);
        activity.setNavigationBarTestDependencies(
                manager, Robolectric.buildActivity(Activity.class).get().getWindow());
        ReflectionHelpers.setField(
                activity, "mBrowserServicesThemeColorProvider", themeColorProvider);
        WebappInsetsConsumer insetsConsumer = new WebappInsetsConsumer(mock(InsetObserver.class));
        ReflectionHelpers.setField(activity, "mWebappInsetsConsumer", insetsConsumer);

        // No token held: the manifest navigation bar color applies.
        activity.callUpdateNavigationBarColor();
        verify(colorHelper).setNavigationBarColor(Color.RED);

        // A token is held (display cutout controller or immersive mode): the bar goes
        // transparent, with the buttons following the page theme color.
        int token = insetsConsumer.acquireEdgeToEdgeToken();
        activity.callUpdateNavigationBarColor();
        verify(colorHelper).setNavigationBarColor(Color.TRANSPARENT);

        // Token released: back to the manifest color.
        insetsConsumer.releaseEdgeToEdgeToken(token);
        activity.callUpdateNavigationBarColor();
        verify(colorHelper, times(2)).setNavigationBarColor(Color.RED);
    }

    @Test
    public void navigationBarIconAppearanceFollowsTokenTransitions() {
        TestWebappActivity activity = Robolectric.buildActivity(TestWebappActivity.class).get();
        BrowserServicesIntentDataProvider provider = mock(BrowserServicesIntentDataProvider.class);
        ColorProvider colorProvider = mock(ColorProvider.class);
        EdgeToEdgeManager manager = mock(EdgeToEdgeManager.class);
        BrowserServicesThemeColorProvider themeColorProvider =
                mock(BrowserServicesThemeColorProvider.class);
        Window window = activity.getWindow();
        EdgeToEdgeSystemBarColorHelper colorHelper =
                new EdgeToEdgeSystemBarColorHelper(
                        window,
                        ObservableSuppliers.createNonNull(false),
                        new OneshotSupplierImpl<SystemBarColorHelper>(),
                        /* canColorStatusBarColor= */ true);
        // A light manifest navigation bar: dark buttons and the implicit black_alpha_12 divider
        // while fitted.
        when(provider.getColorProvider()).thenReturn(colorProvider);
        when(colorProvider.getNavigationBarColor()).thenReturn(Color.WHITE);
        // Mockito answers boxed types with 0, which getDividerColor() would read as an explicit
        // transparent divider; apps without one report null.
        when(colorProvider.getNavigationBarDividerColor()).thenReturn(null);
        when(manager.getEdgeToEdgeSystemBarColorHelper()).thenReturn(colorHelper);
        when(themeColorProvider.getThemeColor()).thenReturn(Color.WHITE);
        activity.setMockIntentDataProvider(provider);
        activity.setNavigationBarTestDependencies(manager, window);
        ReflectionHelpers.setField(
                activity, "mBrowserServicesThemeColorProvider", themeColorProvider);
        WebappInsetsConsumer insetsConsumer = new WebappInsetsConsumer(mock(InsetObserver.class));
        ReflectionHelpers.setField(activity, "mWebappInsetsConsumer", insetsConsumer);
        // Fitted: dark buttons over the light manifest bar.
        activity.callUpdateNavigationBarColor();
        assertTrue(hasLightNavigationBarAppearance(window));

        // Token acquired: the bar goes transparent, the divider is cleared, and the buttons
        // stay dark over the white page.
        int token = insetsConsumer.acquireEdgeToEdgeToken();
        activity.callUpdateNavigationBarColor();
        assertTrue(hasLightNavigationBarAppearance(window));
        assertEquals(Color.TRANSPARENT, colorHelper.getNavigationBarColor());
        assertEquals(Color.TRANSPARENT, colorHelper.getNavigationBarDividerColor());

        // Still edge-to-edge, but over dark page content: the buttons follow the content.
        when(themeColorProvider.getThemeColor()).thenReturn(Color.BLACK);
        activity.callUpdateNavigationBarColor();
        assertFalse(hasLightNavigationBarAppearance(window));

        // Token released: back to the light manifest bar, so the dark buttons and the implicit
        // divider both return even though the page content is still dark.
        insetsConsumer.releaseEdgeToEdgeToken(token);
        activity.callUpdateNavigationBarColor();
        assertTrue(hasLightNavigationBarAppearance(window));
        assertEquals(Color.WHITE, colorHelper.getNavigationBarColor());
        assertEquals(
                activity.getColor(R.color.black_alpha_12),
                colorHelper.getNavigationBarDividerColor());
        colorHelper.destroy();
    }

    private static boolean hasLightNavigationBarAppearance(Window window) {
        View root = window.getDecorView().getRootView();
        WindowInsetsController controller = root.getWindowInsetsController();
        if (controller != null) {
            return (controller.getSystemBarsAppearance()
                            & WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS)
                    != 0;
        }
        return (root.getSystemUiVisibility() & View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR) != 0;
    }

    @Test
    @Features.DisableFeatures(ChromeFeatureList.WEB_APP_SHORT_EDGES_CUTOUT_MODE)
    public void shortEdgesDisplayModeHelperRequiresFeature() {
        ChromeFeatures.WebAppShortEdgesCutoutModeStandalone.setValueForTesting(true);

        assertFalse(
                BaseCustomTabActivity.isShortEdgesCutoutModeEnabledForDisplayMode(
                        DisplayMode.FULLSCREEN));
        assertFalse(
                BaseCustomTabActivity.isShortEdgesCutoutModeEnabledForDisplayMode(
                        DisplayMode.STANDALONE));
    }

    @Test
    @Config(sdk = 29)
    @Features.EnableFeatures(ChromeFeatureList.WEB_APP_SHORT_EDGES_CUTOUT_MODE)
    public void shortEdgesRequiresEdgeToEdgeEverywhere() {
        // The coordinated paths withhold insets from the edge-to-edge root layout, which does not
        // exist without edge-to-edge everywhere.
        assertFalse(
                BaseCustomTabActivity.isShortEdgesCutoutModeEnabledForDisplayMode(
                        DisplayMode.FULLSCREEN));
        assertFalse(
                BaseCustomTabActivity.isShortEdgesCutoutModeEnabledForDisplayMode(
                        DisplayMode.STANDALONE));
    }

    @Test
    public void testBuildIntentDataProvider_inheritsWebApkPackageNameAndDataUrlForDeepLink() {
        WebApkValidator.setDisableValidationForTesting(true);

        String webApkPackage = "org.chromium.webapk.test_package";
        String startUrl = "https://www.google.com/scope/start";
        String deepLinkUrl = "https://www.google.com/scope/deeplink";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        bundle.putString(WebApkMetaDataKeys.SCOPE, "https://www.google.com/scope/");
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackage, bundle, /* shareTargetMetaData= */ null);

        // Simulate an existing WebApk IntentDataProvider on the running activity.
        BrowserServicesIntentDataProvider existingProvider =
                WebApkIntentDataProviderFactory.create(
                        WebApkTestHelper.createMinimalWebApkIntent(webApkPackage, startUrl));
        assertNotNull(existingProvider);

        TestWebappActivity activity = new TestWebappActivity();
        activity.setMockIntentDataProvider(existingProvider);

        // Send a raw Android VIEW Intent (no Chrome extras, only data URL).
        Intent rawDeepLinkIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));

        BrowserServicesIntentDataProvider result =
                activity.callBuildIntentDataProvider(rawDeepLinkIntent);

        assertNotNull(result);
        assertTrue(result.isWebApkActivity());
        assertNotNull(result.getWebApkExtras());
        assertEquals(webApkPackage, result.getWebApkExtras().webApkPackageName);
        assertEquals(deepLinkUrl, result.getUrlToLoad());
        assertNotNull(result.getWebappExtras());
        assertTrue(result.getWebappExtras().shouldForceNavigation);
    }

    @Test
    public void testBuildIntentDataProvider_withoutExistingProviderReturnsNullForRawIntent() {
        TestWebappActivity activity = new TestWebappActivity();

        // Send a raw Android VIEW Intent when activity has no existing data provider.
        Intent rawDeepLinkIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/scope/deeplink"));

        BrowserServicesIntentDataProvider result =
                activity.callBuildIntentDataProvider(rawDeepLinkIntent);

        // Should return null because raw intent has neither WebAPK package name nor legacy ID.
        org.junit.Assert.assertNull(result);
    }

    @Test
    public void getBackgroundDrawable_withCustomBackgroundColor() {
        TestWebappActivity activity = new TestWebappActivity();
        BrowserServicesIntentDataProvider intentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        // Semi-transparent green (0x8000FF00) should be converted to opaque green (0xFF00FF00).
        WebappExtras webappExtras = createWebappExtras(0x8000FF00, Color.WHITE);
        when(intentDataProvider.getWebappExtras()).thenReturn(webappExtras);
        activity.setMockIntentDataProvider(intentDataProvider);

        Drawable drawable = activity.callGetBackgroundDrawable();
        assertNotNull(drawable);
        assertTrue(drawable instanceof ColorDrawable);
        assertEquals(Color.GREEN, ((ColorDrawable) drawable).getColor());
    }

    @Test
    public void getBackgroundDrawable_withDefaultBackgroundColorFallback() {
        TestWebappActivity activity = new TestWebappActivity();
        BrowserServicesIntentDataProvider intentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        WebappExtras webappExtras = createWebappExtras(null, Color.BLUE);
        when(intentDataProvider.getWebappExtras()).thenReturn(webappExtras);
        activity.setMockIntentDataProvider(intentDataProvider);

        Drawable drawable = activity.callGetBackgroundDrawable();
        assertNotNull(drawable);
        assertTrue(drawable instanceof ColorDrawable);
        assertEquals(Color.BLUE, ((ColorDrawable) drawable).getColor());
    }

    @Test
    @Config(sdk = 30)
    public void getBackgroundDrawable_sameTaskWebApkActivity_preS_returnsNull() {
        TestSameTaskWebApkActivity activity = new TestSameTaskWebApkActivity();
        BrowserServicesIntentDataProvider intentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        WebappExtras webappExtras = createWebappExtras(Color.RED, Color.WHITE);
        when(intentDataProvider.getWebappExtras()).thenReturn(webappExtras);
        activity.setMockIntentDataProvider(intentDataProvider);

        Drawable drawable = activity.callGetBackgroundDrawable();
        org.junit.Assert.assertNull(drawable);
    }

    @Test
    @Config(sdk = 31)
    public void getBackgroundDrawable_sameTaskWebApkActivity_sPlus_returnsColorDrawable() {
        TestSameTaskWebApkActivity activity = new TestSameTaskWebApkActivity();
        BrowserServicesIntentDataProvider intentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        WebappExtras webappExtras = createWebappExtras(Color.RED, Color.WHITE);
        when(intentDataProvider.getWebappExtras()).thenReturn(webappExtras);
        activity.setMockIntentDataProvider(intentDataProvider);

        Drawable drawable = activity.callGetBackgroundDrawable();
        assertNotNull(drawable);
        assertTrue(drawable instanceof ColorDrawable);
        assertEquals(Color.RED, ((ColorDrawable) drawable).getColor());
    }

    @Test
    public void testBuildIntentDataProvider_webApkTargetWithoutPackageNameReturnsNull() {
        TestWebappActivity webappActivity = new TestWebappActivity();

        // WebAPK data URI without EXTRA_WEBAPK_PACKAGE_NAME.
        Intent webApkDataIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://webapk-org.chromium.webapk.a"));
        webApkDataIntent.putExtra(WebappConstants.EXTRA_ID, "forged_id");
        webApkDataIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/forged");
        webApkDataIntent.putExtra(WebappConstants.EXTRA_ICON, "forged_icon");
        webApkDataIntent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        webApkDataIntent.putExtra(WebappConstants.EXTRA_DISPLAY_MODE, DisplayMode.FULLSCREEN);
        assertNull(webappActivity.callBuildIntentDataProvider(webApkDataIntent));

        // WebAPK EXTRA_ID prefix without EXTRA_WEBAPK_PACKAGE_NAME.
        Intent webApkIdIntent = new Intent(Intent.ACTION_VIEW);
        webApkIdIntent.putExtra(WebappConstants.EXTRA_ID, "webapk-org.chromium.webapk.a");
        webApkIdIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/forged");
        webApkIdIntent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        assertNull(webappActivity.callBuildIntentDataProvider(webApkIdIntent));

        // SameTaskWebApkActivity without EXTRA_WEBAPK_PACKAGE_NAME.
        Intent shortcutLikeIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://shortcut"));
        shortcutLikeIntent.putExtra(WebappConstants.EXTRA_ID, "shortcut");
        shortcutLikeIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/forged");
        shortcutLikeIntent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        assertNull(
                new TestSameTaskWebApkActivity().callBuildIntentDataProvider(shortcutLikeIntent));
    }

    @Test
    public void testBuildIntentDataProvider_sameTaskWebApkActivityInheritsPackageNameForDeepLink() {
        WebApkValidator.setDisableValidationForTesting(true);

        String webApkPackage = "org.chromium.webapk.test_package";
        String startUrl = "https://www.google.com/scope/start";
        String deepLinkUrl = "https://www.google.com/scope/deeplink";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        bundle.putString(WebApkMetaDataKeys.SCOPE, "https://www.google.com/scope/");
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackage, bundle, /* shareTargetMetaData= */ null);

        BrowserServicesIntentDataProvider existingProvider =
                WebApkIntentDataProviderFactory.create(
                        WebApkTestHelper.createMinimalWebApkIntent(webApkPackage, startUrl));
        assertNotNull(existingProvider);

        TestSameTaskWebApkActivity activity = new TestSameTaskWebApkActivity();
        activity.setMockIntentDataProvider(existingProvider);

        BrowserServicesIntentDataProvider result =
                activity.callBuildIntentDataProvider(
                        new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl)));
        assertNotNull(result);
        assertTrue(result.isWebApkActivity());
        assertEquals(webApkPackage, result.getWebApkExtras().webApkPackageName);
        assertEquals(deepLinkUrl, result.getUrlToLoad());
    }

    @Test
    public void testBuildIntentDataProvider_legitimateHomescreenShortcutSucceeds() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://shortcut_id"));
        intent.putExtra(WebappConstants.EXTRA_ID, "shortcut_id");
        intent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/");

        BrowserServicesIntentDataProvider result =
                new TestWebappActivity().callBuildIntentDataProvider(intent);
        assertNotNull(result);
        assertFalse(result.isWebApkActivity());
        assertEquals("shortcut_id", result.getWebappExtras().id);
        assertEquals("https://example.com/", result.getUrlToLoad());
    }

    @Test
    public void testOnNewIntent_nullIntentDataProviderIsIgnoredWithoutCrash() {
        TestWebappActivity activity = new TestWebappActivity();
        CustomTabIntentHandler intentHandler = mock(CustomTabIntentHandler.class);
        ReflectionHelpers.setField(activity, "mCustomTabIntentHandler", intentHandler);

        Intent oldIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://shortcut_id"));
        Intent invalidNewIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://webapk-org.chromium.webapk.a"));
        invalidNewIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/forged");

        activity.onNewIntent(invalidNewIntent, oldIntent);

        assertSame(oldIntent, activity.getIntent());
        verifyNoInteractions(intentHandler);
    }

    @Test
    public void testOnNewIntent_validIntentDataProviderForwardsToIntentHandler() {
        TestWebappActivity activity = new TestWebappActivity();
        CustomTabIntentHandler intentHandler = mock(CustomTabIntentHandler.class);
        ReflectionHelpers.setField(activity, "mCustomTabIntentHandler", intentHandler);

        Intent oldIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://old_shortcut"));
        Intent newIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("webapp://shortcut_id"));
        newIntent.putExtra(WebappConstants.EXTRA_ID, "shortcut_id");
        newIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/updated");

        activity.onNewIntent(newIntent, oldIntent);

        assertSame(oldIntent, activity.getIntent());
        ArgumentCaptor<BrowserServicesIntentDataProvider> captor =
                ArgumentCaptor.forClass(BrowserServicesIntentDataProvider.class);
        verify(intentHandler).onNewIntent(captor.capture());
        assertEquals("https://example.com/updated", captor.getValue().getUrlToLoad());
    }
}
