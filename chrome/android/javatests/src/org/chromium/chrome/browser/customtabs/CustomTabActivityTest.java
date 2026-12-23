// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_WIDTH_PX;
import static androidx.browser.customtabs.CustomTabsIntent.SHARE_STATE_ON;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.platform.app.InstrumentationRegistry.getInstrumentation;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.Matchers.empty;
import static org.hamcrest.Matchers.equalTo;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;

import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.customtabs.CustomTabsTestUtils.createTestBitmap;
import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;
import static org.chromium.components.content_settings.PrefNames.COOKIE_CONTROLS_MODE;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.os.Bundle;
import android.os.SystemClock;
import android.provider.Browser;
import android.util.DisplayMetrics;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.RemoteViews;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.appcompat.widget.ContentFrameLayout;
import androidx.browser.customtabs.CustomTabColorSchemeParams;
import androidx.browser.customtabs.CustomTabsCallback;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.customtabs.CustomTabsSession;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.PrefetchOptions;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTask;
import org.chromium.chrome.browser.browserservices.SessionDataHolder;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.Layout;
import org.chromium.chrome.browser.contextmenu.ContextMenuCoordinator;
import org.chromium.chrome.browser.customtabs.CustomTabActivityLifecycleUmaTracker.ClientIdentifierType;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils.OnFinishedForTest;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.customtabs.features.partialcustomtab.PartialCustomTabBaseStrategy;
import org.chromium.chrome.browser.customtabs.features.partialcustomtab.PartialCustomTabDisplayManager;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbar;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.history.BrowsingHistoryBridge;
import org.chromium.chrome.browser.history.HistoryItem;
import org.chromium.chrome.browser.history.TestBrowsingHistoryObserver;
import org.chromium.chrome.browser.lifecycle.InflationObserver;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.night_mode.SystemNightModeMonitor;
import org.chromium.chrome.browser.page_load_metrics.PageLoadMetrics;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.Tab.LoadUrlResult;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.test.ScreenShooter;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButton;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.chrome.test.transit.CctTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.page.ReferrerCondition;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.EdgeToEdgeTestUtils;
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.components.browser_ui.widget.CoordinatorLayoutForPointer;
import org.chromium.components.browser_ui.widget.TintedDrawable;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.OnSystemNavigationObserver;
import org.chromium.components.content_settings.CookieControlsMode;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.page_info.PageInfoController;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.ClickUtils;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.PrefetchTestUtil;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.NetError;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.base.AcceleratorManager;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/** Instrumentation tests for app menu, context menu, and toolbar of a {@link CustomTabActivity}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class CustomTabActivityTest {
    private static final int TIMEOUT_PAGE_LOAD_SECONDS = 10;
    private static final String TEST_PACKAGE = "org.chromium.chrome.tests";
    private static final String TEST_PAGE = "/chrome/test/data/android/google.html";
    private static final String TEST_PAGE_2 = "/chrome/test/data/android/test.html";
    private static final String FRAGMENT_TEST_PAGE = "/chrome/test/data/android/fragment.html";
    private static final String TARGET_BLANK_TEST_PAGE =
            "/chrome/test/data/android/cct_target_blank.html";
    private static final String ONLOAD_TITLE_CHANGE =
            "<!DOCTYPE html><html><body>"
                    + "    <script>"
                    + "        window.onload = function () {"
                    + "            document.title = \"nytimes.com\";"
                    + "        }"
                    + "   </script>"
                    + "</body></html>";
    private static final String DELAYED_TITLE_CHANGE =
            "<!DOCTYPE html><html><body>"
                    + "    <script>"
                    + "        window.onload = function () {"
                    + "           setTimeout(function (){ document.title = \"nytimes.com\"}, 200);"
                    + "        }"
                    + "   </script>"
                    + "</body></html>";

    @Rule public CctTransitTestRule mCustomTabActivityTestRule = new CctTransitTestRule();

    @Rule
    public FreshCtaTransitTestRule mChromeTabbedActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public OverrideContextWrapperTestRule mAutomotiveRule = new OverrideContextWrapperTestRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static int sIdToIncrement = 1;

    private String mTestPage;
    private String mTestPage2;
    private EmbeddedTestServer mTestServer;

    @Captor ArgumentCaptor<Intent> mIntentCaptor;

    private static class CustomTabsExtraCallbackHelper<T> extends CallbackHelper {
        private T mValue;

        public T getValue() {
            assertThat(getCallCount()).isGreaterThan(0);
            return mValue;
        }

        public void notifyCalled(T value) {
            mValue = value;
            notifyCalled();
        }
    }

    @Rule public final ScreenShooter mScreenShooter = new ScreenShooter();

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
        mAutomotiveRule.setIsAutomotive(false);
        Context appContext = getInstrumentation().getTargetContext().getApplicationContext();
        mTestServer = EmbeddedTestServer.createAndStartServer(appContext);
        mTestPage = mTestServer.getURL(TEST_PAGE);
        mTestPage2 = mTestServer.getURL(TEST_PAGE_2);
        LibraryLoader.getInstance().ensureInitialized();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));
        // The test class is batched, so clear the prefs that a Custom Tab launch records.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (!ProfileManager.isInitialized()) return;
                    for (Profile profile : ProfileManager.getLoadedProfiles()) {
                        PrefService prefs = UserPrefs.get(profile);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_TASK_ID);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_URL);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_REFERRER);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION);
                        prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP);
                    }
                });

        // finish() is called on a non-UI thread by the testing harness. Must hide the menu
        // first, otherwise the UI is manipulated on a non-UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (getActivity() == null) return;
                    AppMenuCoordinator coordinator =
                            mCustomTabActivityTestRule.getAppMenuCoordinator();
                    // CCT doesn't always have a menu (ex. in the media viewer).
                    if (coordinator == null) return;
                    AppMenuHandler handler = coordinator.getAppMenuHandler();
                    if (handler != null) handler.hideAppMenu();
                });

        CustomTabsTestUtils.cleanupSessions();
        if (mTestServer != null) {
            mTestServer.stopAndDestroyServer();
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WarmupManager.getInstance().destroySpareTab();
                });
        if (getActivity() != null) {
            ActivityTestUtils.clearActivityOrientation(getActivity());
        }
    }

    private CustomTabActivity getActivity() {
        return mCustomTabActivityTestRule.getActivity();
    }

    /**
     * @see CustomTabsIntentTestUtils#createMinimalCustomTabIntent(Context, String).
     */
    private Intent createMinimalCustomTabIntent() {
        return CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                ApplicationProvider.getApplicationContext(), mTestPage);
    }

    @Test
    @SmallTest
    public void testAllowedHeadersReceivedWhenConnectionVerified() throws Exception {
        final Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage2);

        Bundle headers = new Bundle();
        headers.putString("bearer-token", "Some token");
        headers.putString("redirect-url", "https://www.google.com");
        intent.putExtra(Browser.EXTRA_HEADERS, headers);

        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "app1");
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        ChromeOriginVerifier.addVerificationOverride(
                                "app1",
                                Origin.create(IntentHandler.getUrlFromIntent(intent)),
                                CustomTabsService.RELATION_USE_AS_ORIGIN));

        final var session = warmUpAndLaunchUrlWithSession(intent);
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);

        final Tab tab = getActivity().getActivityTab();
        final CallbackHelper pageLoadFinishedHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(
                            new TabObserver() {
                                @Override
                                public void onLoadUrl(
                                        Tab tab,
                                        LoadUrlParams params,
                                        LoadUrlResult loadUrlResult) {
                                    assertTrue(
                                            params.getVerbatimHeaders()
                                                    .contains("bearer-token: Some token"));
                                    assertTrue(
                                            params.getVerbatimHeaders()
                                                    .contains(
                                                            "redirect-url:"
                                                                    + " https://www.google.com"));
                                    pageLoadFinishedHelper.notifyCalled();
                                }
                            });
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> SessionDataHolder.getInstance().handleIntent(intent));
        pageLoadFinishedHelper.waitForCallback(0);
    }

    private void addToolbarColorToIntent(Intent intent, int color) {
        intent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_COLOR, color);
    }

    private Bundle makeBottomBarBundle(Bitmap icon, String description) {
        Bundle bundle = new Bundle();
        PendingIntent pi =
                PendingIntent.getBroadcast(
                        ApplicationProvider.getApplicationContext(),
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(false));

        bundle.putInt(CustomTabsIntent.KEY_ID, sIdToIncrement++);
        bundle.putString(CustomTabsIntent.KEY_DESCRIPTION, description);
        bundle.putParcelable(CustomTabsIntent.KEY_PENDING_INTENT, pi);
        bundle.putParcelable(CustomTabsIntent.KEY_ICON, icon);
        return bundle;
    }

    private Bundle makeUpdateVisualsBundle(int id, Bitmap icon, String description) {
        Bundle bundle = new Bundle();
        bundle.putInt(CustomTabsIntent.KEY_ID, id);
        bundle.putParcelable(CustomTabsIntent.KEY_ICON, icon);
        bundle.putString(CustomTabsIntent.KEY_DESCRIPTION, description);
        return bundle;
    }

    private void openAppMenuAndAssertMenuShown() {
        CustomTabsTestUtils.openAppMenuAndAssertMenuShown(mCustomTabActivityTestRule.getActivity());
    }

    private Bitmap createVectorDrawableBitmap(@DrawableRes int resId, int widthDp, int heightDp) {
        Context context = ApplicationProvider.getApplicationContext();
        Drawable vectorDrawable = AppCompatResources.getDrawable(context, resId);
        Bitmap bitmap = createTestBitmap(widthDp, heightDp);
        Canvas canvas = new Canvas(bitmap);
        float density = context.getResources().getDisplayMetrics().density;
        int widthPx = (int) (density * widthDp);
        int heightPx = (int) (density * heightDp);
        vectorDrawable.setBounds(0, 0, widthPx, heightPx);
        vectorDrawable.draw(canvas);
        return bitmap;
    }

    private void setCanUseHiddenTabForSession(SessionHolder token, boolean useHiddenTab) {
        CustomTabsConnection.getInstance().setCanUseHiddenTabForSession(token, useHiddenTab);
    }

    @Test
    @SmallTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/394668480
    @DisabledTest(message = "https://crbug.com/584456889")
    public void testContextMenuEntriesBeforeFirstRun() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(createMinimalCustomTabIntent());
        // Mark the first run as not completed. This has to be done after we start the intent,
        // otherwise we are going to hit the FRE.
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));

        // The context menu for images should not be built when the first run is not completed.
        ContextMenuCoordinator imageMenu =
                ContextMenuUtils.openContextMenu(
                        mCustomTabActivityTestRule.getActivity().getActivityTab(), "logo");
        assertNull(
                "Context menu for images should not be built when first run is not finished.",
                imageMenu);

        // Options on the context menu for links should be limited when the first run is not
        // completed.
        ContextMenuCoordinator linkMenu =
                ContextMenuUtils.openContextMenu(
                        mCustomTabActivityTestRule.getActivity().getActivityTab(), "aboutLink");
        final int expectedMenuItems = 4;
        Assert.assertEquals(
                "Menu item count does not match expectation.",
                expectedMenuItems,
                linkMenu.getCount());

        Assert.assertNotNull(linkMenu.findItem(R.id.contextmenu_copy_link_text));
        Assert.assertNotNull(linkMenu.findItem(R.id.contextmenu_copy_link_address));
    }

    @Test
    @SmallTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/394668480
    @DisabledTest(message = "https://crbug.com/584456889")
    public void testContextMenuPreviewPage() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(createMinimalCustomTabIntent());
        ContextMenuUtils.selectContextMenuItem(
                getInstrumentation(),
                null,
                mCustomTabActivityTestRule.getActivity().getActivityTab(),
                "aboutLink",
                R.id.contextmenu_open_in_ephemeral_tab);
        var ephemeralTabCoordinator =
                mCustomTabActivityTestRule.getActivity().getEphemeralTabCoordinatorSupplier().get();
        CriteriaHelper.pollUiThread(ephemeralTabCoordinator::isOpened);
        ThreadUtils.runOnUiThreadBlocking(ephemeralTabCoordinator::close);
    }

    /**
     * Test whether the color of the toolbar is correctly customized. For L or later releases,
     * status bar color is also tested.
     */
    @Test
    @SmallTest
    @Feature({"StatusBar"})
    public void testToolbarColor() {
        Intent intent = createMinimalCustomTabIntent();
        final int expectedColor = Color.RED;
        addToolbarColorToIntent(intent, expectedColor);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        View toolbarView = mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        Assert.assertTrue(
                "A custom tab toolbar is never shown", toolbarView instanceof CustomTabToolbar);
        CustomTabToolbar toolbar = (CustomTabToolbar) toolbarView;
        assertEquals(expectedColor, toolbar.getBackground().getColor());
        Assert.assertFalse(
                mCustomTabActivityTestRule
                        .getActivity()
                        .getToolbarManager()
                        .getLocationBarModelForTesting()
                        .shouldEmphasizeHttpsScheme());
        // Status bar color is constantly black on automotive. See b/285208454.
        int expectedStatusBarColor = DeviceInfo.isAutomotive() ? Color.BLACK : expectedColor;
        EdgeToEdgeTestUtils.assertStatusBarColor(
                mCustomTabActivityTestRule.getActivity(), expectedStatusBarColor);
        // TODO(crbug.com/40588353): Use helper class to determine whether dark status icons
        // are supported.

        MenuButton menuButtonView = toolbarView.findViewById(R.id.menu_button_wrapper);
        assertEquals(
                ColorUtils.shouldUseLightForegroundOnBackground(expectedColor)
                        ? BrandedColorScheme.DARK_BRANDED_THEME
                        : BrandedColorScheme.LIGHT_BRANDED_THEME,
                menuButtonView.getBrandedColorSchemeForTesting());
    }

    @Test
    @SmallTest
    public void testOptionalButton_supportedOnDefaultType() {
        Intent intent = createMinimalCustomTabIntent();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        var dataProvider = mCustomTabActivityTestRule.getActivity().getIntentDataProvider();
        assertTrue(
                "Normal CCT should support optional button",
                dataProvider.isOptionalButtonSupported());
    }

    @Test
    @SmallTest
    @EnableFeatures({ChromeFeatureList.ENABLE_DISCOUNT_INFO_API})
    public void testOptionalButton_SupportedTypes() {
        Intent intent = createMinimalCustomTabIntent();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        var uiCoordinator =
                mCustomTabActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getAdaptiveToolbarUiCoordinatorForTesting();
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                uiCoordinator.getAdaptiveToolbarButtonControllerForTesting(),
                                Matchers.notNullValue()));
        var supportedTypes =
                uiCoordinator
                        .getAdaptiveToolbarButtonControllerForTesting()
                        .getAllSupportedTypesForTesting();
        var expectedTypes =
                Set.of(
                        AdaptiveToolbarButtonVariant.SHARE,
                        AdaptiveToolbarButtonVariant.PRICE_TRACKING,
                        AdaptiveToolbarButtonVariant.READER_MODE,
                        AdaptiveToolbarButtonVariant.TRANSLATE,
                        AdaptiveToolbarButtonVariant.READ_ALOUD,
                        AdaptiveToolbarButtonVariant.PRICE_INSIGHTS,
                        AdaptiveToolbarButtonVariant.DISCOUNTS,
                        AdaptiveToolbarButtonVariant.OPEN_IN_BROWSER);
        assertEquals(
                "Supported types don't match. Please check out the note in"
                        + " AdaptiveToolbarUiCoordinator#initialize.",
                expectedTypes,
                supportedTypes);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add({"--reader-mode-heuristics=alwaystrue"})
    @EnableFeatures({ChromeFeatureList.CONTEXTUAL_PAGE_ACTIONS})
    public void testOptionalButton_ReaderModeContextualPageActionShown() {
        String readerModeUrl =
                mTestServer.getURL("/chrome/test/data/reader_mode/simple_article.html");
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(), readerModeUrl);
        var shownHistogram =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "CustomTabs.AdaptiveToolbarButton.Shown",
                                AdaptiveToolbarButtonVariant.READER_MODE)
                        .allowExtraRecordsForHistogramsAbove()
                        .build();

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        CustomTabToolbar toolbar =
                mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        CriteriaHelper.pollUiThread(
                () -> {
                    View optionalButton = toolbar.findViewById(R.id.optional_button);
                    Criteria.checkThat(optionalButton, Matchers.notNullValue());
                    Criteria.checkThat(optionalButton.getVisibility(), is(View.VISIBLE));
                });
        shownHistogram.pollInstrumentationThreadUntilSatisfied();
    }

    /**
     * Test if an action button is shown with correct image and size, and clicking it sends the
     * correct {@link PendingIntent}.
     */
    @Test
    @SmallTest
    @Feature({"UiCatalogue"})
    @DisabledTest(message = "https://crbug.com/40898152")
    public void testActionButton() throws TimeoutException {
        Bitmap expectedIcon = createVectorDrawableBitmap(R.drawable.ic_credit_card_black, 77, 48);
        Intent intent = createMinimalCustomTabIntent();
        final PendingIntent pi =
                CustomTabsIntentTestUtils.addActionButtonToIntent(
                        intent, expectedIcon, "Good test", sIdToIncrement++);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        final OnFinishedForTest onFinished = new OnFinishedForTest(pi);
        getActivity()
                .getCustomTabToolbarCoordinator()
                .setCustomButtonPendingIntentOnFinishedForTesting(onFinished);

        View toolbarView = mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        Assert.assertTrue(
                "A custom tab toolbar is never shown", toolbarView instanceof CustomTabToolbar);
        CustomTabToolbar toolbar = (CustomTabToolbar) toolbarView;
        final ImageButton actionButton = toolbar.getCustomActionButtonForTest(0);

        Assert.assertNotNull(actionButton);
        Assert.assertNotNull(actionButton.getDrawable());
        Assert.assertTrue(
                "Action button's background is not a BitmapDrawable.",
                actionButton.getDrawable() instanceof BitmapDrawable);

        Assert.assertTrue(
                "Action button does not have the correct bitmap.",
                expectedIcon.sameAs(((BitmapDrawable) actionButton.getDrawable()).getBitmap()));

        mScreenShooter.shoot("Action Buttons");

        ThreadUtils.runOnUiThreadBlocking((Runnable) actionButton::performClick);

        onFinished.waitForCallback("Pending Intent was not sent.");
        assertThat(onFinished.getCallbackIntent().getDataString(), equalTo(mTestPage));
    }

    /**
     * Test if an action button is shown with correct image and size, and clicking it sends the
     * correct {@link PendingIntent}.
     */
    @Test
    @SmallTest
    @Feature({"UiCatalogue"})
    @DisabledTest(message = "https://crbug.com/40898152")
    public void testMultipleActionButtons() throws TimeoutException {
        Bitmap expectedIcon1 = createVectorDrawableBitmap(R.drawable.ic_content_copy, 48, 48);
        Bitmap expectedIcon2 =
                createVectorDrawableBitmap(R.drawable.ic_email_googblue_36dp, 48, 48);
        Intent intent = createMinimalCustomTabIntent();

        // Mark the intent as trusted so it can show more than one action button.
        IntentUtils.addTrustedIntentExtras(intent);
        Assert.assertTrue(IntentHandler.wasIntentSenderChrome(intent));

        ArrayList<Bundle> toolbarItems = new ArrayList<>(2);
        final PendingIntent pi1 = CustomTabsIntentTestUtils.createMutableBroadcastPendingIntent(0);
        final OnFinishedForTest onFinished1 = new OnFinishedForTest(pi1);
        toolbarItems.add(
                CustomTabsIntentTestUtils.makeToolbarItemBundle(
                        expectedIcon1, "Good test", pi1, sIdToIncrement++));
        final PendingIntent pi2 = CustomTabsIntentTestUtils.createMutableBroadcastPendingIntent(1);
        assertThat(pi2, not(equalTo(pi1)));
        final OnFinishedForTest onFinished2 = new OnFinishedForTest(pi2);
        toolbarItems.add(
                CustomTabsIntentTestUtils.makeToolbarItemBundle(
                        expectedIcon2, "Even gooder test", pi2, sIdToIncrement++));
        intent.putParcelableArrayListExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, toolbarItems);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        // Forward the onFinished event to both objects.
        getActivity()
                .getCustomTabToolbarCoordinator()
                .setCustomButtonPendingIntentOnFinishedForTesting(
                        (pendingIntent, openedIntent, resultCode, resultData, resultExtras) -> {
                            onFinished1.onSendFinished(
                                    pendingIntent,
                                    openedIntent,
                                    resultCode,
                                    resultData,
                                    resultExtras);
                            onFinished2.onSendFinished(
                                    pendingIntent,
                                    openedIntent,
                                    resultCode,
                                    resultData,
                                    resultExtras);
                        });

        View toolbarView = mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        Assert.assertTrue(
                "A custom tab toolbar is never shown", toolbarView instanceof CustomTabToolbar);
        CustomTabToolbar toolbar = (CustomTabToolbar) toolbarView;
        final ImageButton actionButton = toolbar.getCustomActionButtonForTest(1);

        Assert.assertNotNull("Action button not found", actionButton);
        Assert.assertNotNull(actionButton.getDrawable());
        Assert.assertTrue(
                "Action button's background is not a BitmapDrawable.",
                actionButton.getDrawable() instanceof BitmapDrawable);

        Assert.assertTrue(
                "Action button does not have the correct bitmap.",
                expectedIcon1.sameAs(((BitmapDrawable) actionButton.getDrawable()).getBitmap()));

        mScreenShooter.shoot("Multiple Action Buttons");

        ThreadUtils.runOnUiThreadBlocking((Runnable) actionButton::performClick);

        onFinished1.waitForCallback("Pending Intent was not sent.");
        assertThat(onFinished1.getCallbackIntent().getDataString(), equalTo(mTestPage));
        assertNull(onFinished2.getCallbackIntent());

        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        int id = toolbarItems.get(0).getInt(CustomTabsIntent.KEY_ID);
        Bundle updateActionButtonBundle =
                makeUpdateVisualsBundle(id, expectedIcon2, "Bestest testest");
        Bundle updateVisualsBundle = new Bundle();
        updateVisualsBundle.putParcelableArrayList(
                CustomTabsIntent.EXTRA_TOOLBAR_ITEMS,
                new ArrayList<>(Arrays.asList(updateActionButtonBundle)));
        CustomTabsSessionToken token = CustomTabsSessionToken.getSessionTokenFromIntent(intent);
        Assert.assertTrue(connection.updateVisuals(token, updateVisualsBundle));

        assertEquals("Bestest testest", actionButton.getContentDescription());
    }

    /**
     * Test the case that the action button should not be shown, given a bitmap with unacceptable
     * height/width ratio.
     */
    @Test
    @SmallTest
    public void testActionButtonBadRatio() {
        Bitmap expectedIcon = createTestBitmap(60, 20);
        Intent intent = createMinimalCustomTabIntent();
        CustomTabsIntentTestUtils.setShareState(intent, CustomTabsIntent.SHARE_STATE_OFF);
        CustomTabsIntentTestUtils.addActionButtonToIntent(
                intent, expectedIcon, "Good test", sIdToIncrement++);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        View toolbarView = mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        Assert.assertTrue(
                "A custom tab toolbar is never shown", toolbarView instanceof CustomTabToolbar);
        CustomTabToolbar toolbar = (CustomTabToolbar) toolbarView;
        final ImageButton actionButton = toolbar.getCustomActionButtonForTest(0);

        assertNull("Action button should not be shown", actionButton);

        BrowserServicesIntentDataProvider dataProvider = getActivity().getIntentDataProvider();
        assertThat(dataProvider.getCustomButtonsOnToolbar(), is(empty()));
    }

    @Test
    @SmallTest
    public void testBottomBar() {
        final int numItems = 3;
        final Bitmap expectedIcon = createTestBitmap(48, 24);
        final int barColor = Color.GREEN;

        Intent intent = createMinimalCustomTabIntent();
        ArrayList<Bundle> bundles = new ArrayList<>();
        for (int i = 1; i <= numItems; i++) {
            Bundle bundle = makeBottomBarBundle(expectedIcon, Integer.toString(i));
            bundles.add(bundle);
        }
        intent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, bundles);
        intent.putExtra(CustomTabsIntent.EXTRA_SECONDARY_TOOLBAR_COLOR, barColor);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        ViewGroup bottomBar =
                mCustomTabActivityTestRule
                        .getActivity()
                        .findViewById(R.id.custom_tab_bottom_bar_wrapper);
        Assert.assertNotNull(bottomBar);
        Assert.assertTrue(
                "Bottom Bar wrapper is not visible.",
                bottomBar.getVisibility() == View.VISIBLE
                        && bottomBar.getHeight() > 0
                        && bottomBar.getWidth() > 0);
        assertEquals(
                "Bottom Bar showing incorrect number of buttons.",
                numItems,
                bottomBar.getChildCount());
        assertEquals(
                "Bottom bar not showing correct color",
                barColor,
                ((ColorDrawable) bottomBar.getBackground()).getColor());
        for (int i = 0; i < numItems; i++) {
            ImageButton button = (ImageButton) bottomBar.getChildAt(i);
            Assert.assertFalse(button.getDrawable() instanceof TintedDrawable);
            Assert.assertTrue(
                    "Bottom Bar button does not have the correct bitmap.",
                    expectedIcon.sameAs(((BitmapDrawable) button.getDrawable()).getBitmap()));
            Assert.assertNull(
                    "Bottom Bar button has color filter.",
                    ((BitmapDrawable) button.getDrawable()).getColorFilter());
            Assert.assertTrue(
                    "Bottom Bar button is not visible.",
                    button.getVisibility() == View.VISIBLE
                            && button.getHeight() > 0
                            && button.getWidth() > 0);
            assertEquals(
                    "Bottom Bar button does not have correct content description",
                    Integer.toString(i + 1),
                    button.getContentDescription());
        }
    }

    @Test
    @SmallTest
    public void testBottomBar_withTint() {
        final int numItems = 3;
        final Bitmap expectedIcon = createTestBitmap(48, 24);

        Intent intent = createMinimalCustomTabIntent();
        ArrayList<Bundle> bundles = new ArrayList<>();
        for (int i = 1; i <= numItems; i++) {
            Bundle bundle = makeBottomBarBundle(expectedIcon, Integer.toString(i));
            bundles.add(bundle);
        }
        intent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, bundles);
        intent.putExtra(CustomTabsIntent.EXTRA_SECONDARY_TOOLBAR_COLOR, Color.GREEN);
        // Request tinting.
        intent.putExtra(CustomTabsIntent.EXTRA_TINT_ACTION_BUTTON, true);

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        ViewGroup bottomBar =
                mCustomTabActivityTestRule
                        .getActivity()
                        .findViewById(R.id.custom_tab_bottom_bar_wrapper);
        for (int i = 0; i < numItems; i++) {
            ImageButton button = (ImageButton) bottomBar.getChildAt(i);
            Assert.assertTrue(button.getDrawable() instanceof TintedDrawable);
            Assert.assertTrue(
                    "Bottom Bar button does not have the correct bitmap.",
                    expectedIcon.sameAs(((BitmapDrawable) button.getDrawable()).getBitmap()));
            Assert.assertNotNull(
                    "Bottom Bar button does not have color filter.",
                    ((BitmapDrawable) button.getDrawable()).getColorFilter());
        }
    }

    @Test
    @SmallTest
    @Feature({"UiCatalogue"})
    public void testRemoteViews() {
        Intent intent = createMinimalCustomTabIntent();

        Bitmap expectedIcon = createVectorDrawableBitmap(R.drawable.ic_credit_card_black, 77, 48);
        CustomTabsIntentTestUtils.addActionButtonToIntent(
                intent, expectedIcon, "Good test", sIdToIncrement++);

        // Create a RemoteViews. The layout used here is pretty much arbitrary, but with the
        // constraint that a) it already exists in production code, and b) it only contains views
        // with the @RemoteView annotation.
        RemoteViews remoteViews =
                new RemoteViews(
                        ApplicationProvider.getApplicationContext().getPackageName(),
                        R.layout.share_sheet_item);
        remoteViews.setTextViewText(R.id.text, "Kittens!");
        remoteViews.setTextViewText(R.id.display_new, "So fluffy");
        remoteViews.setImageViewResource(R.id.icon, R.drawable.ic_email_googblue_36dp);
        intent.putExtra(CustomTabsIntent.EXTRA_REMOTEVIEWS, remoteViews);
        intent.putExtra(CustomTabsIntent.EXTRA_REMOTEVIEWS_VIEW_IDS, new int[] {R.id.icon});
        PendingIntent pi2 = CustomTabsIntentTestUtils.createMutableBroadcastPendingIntent(0);
        intent.putExtra(CustomTabsIntent.EXTRA_REMOTEVIEWS_PENDINGINTENT, pi2);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        mScreenShooter.shoot("Remote Views");
    }

    @Test
    @SmallTest
    public void testLaunchWithSession() throws Exception {
        var session = warmUpAndLaunchUrlWithSession();
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.M)
    public void testNetworkBoundCustomTabIntent() throws Exception {
        CustomTabsConnection realConnection = CustomTabsConnection.getInstance();
        CustomTabsConnection mockConnection = Mockito.spy(realConnection);
        CustomTabsConnection.setInstanceForTesting(mockConnection);

        // This Network object has to be sent via an Intent extra. With that in mind, it's much
        // easier to create a "real" Network object, instead of mocking it. This requires a bit of
        // "magic".
        long fakeNetId = 99999;
        long magic = 0xcafed00dL;
        long fakeNetworkHandle = (fakeNetId << 32) | magic;
        android.net.Network network = android.net.Network.fromNetworkHandle(fakeNetworkHandle);
        doReturn(network).when(mockConnection).extractTargetNetwork(any(), any());

        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(), mTestPage);
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);

        // We need a session to make it valid.
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        realConnection.newSession(token.getToken());

        // Launch. It should attempt to load mTestPage but fail due to invalid network.
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        Tab tab = getActivity().getActivityTab();
        assertTrue(tab.isShowingErrorPage());
    }

    @Test
    @SmallTest
    public void testRecordRetainableSession_WithCctSession() throws Exception {
        Activity emptyActivity = startBlankUiTestActivity();

        Intent intent =
                CustomTabsIntentTestUtils.createCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        mTestPage,
                        false,
                        CallbackUtils.emptyCallback());
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        CustomTabsSessionToken token = CustomTabsSessionToken.getSessionTokenFromIntent(intent);
        connection.newSession(token);
        intent.setData(Uri.parse(mTestPage));

        // Launch a first CCT with the session, so that it is recorded as the previous launch.
        CustomTabActivity cctActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.CREATED,
                        () -> emptyActivity.startActivity(intent));
        mCustomTabActivityTestRule.setActivity(cctActivity);
        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();
        PrefService prefs =
                ThreadUtils.runOnUiThreadBlocking(() -> getOriginalProfilePrefs(getActivity()));
        cctActivity.finish();
        ApplicationTestUtils.waitForActivityState(cctActivity, Stage.DESTROYED);

        // Write prefs as if the last CCT session saw tab interactions.
        ThreadUtils.runOnUiThreadBlocking(
                () -> prefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, true));

        // Start another CCT with the same intent right away.
        Intent newIntent = new Intent(intent);
        cctActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.CREATED,
                        () -> emptyActivity.startActivity(newIntent));
        mCustomTabActivityTestRule.setActivity(cctActivity);
        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();

        assertLastLaunchedClientAppRecorded(
                ClientIdentifierType.PACKAGE_NAME,
                TEST_PACKAGE,
                mTestPage,
                cctActivity.getTaskId(),
                true);
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.TIRAMISU,
            message = "crbug.com/350394860")
    public void testRecordRetainableSession_WithoutWarmupAndSession() {
        Context context = ApplicationProvider.getApplicationContext();
        Activity emptyActivity = startBlankUiTestActivity();

        Intent intent =
                CustomTabsIntentTestUtils.createCustomTabIntent(
                                context,
                                mTestPage,
                                /* launchAsNewTask= */ false,
                                CallbackUtils.emptyCallback())
                        .putExtra(IntentHandler.EXTRA_ACTIVITY_REFERRER, context.getPackageName());

        CustomTabActivity cctActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.CREATED,
                        () -> emptyActivity.startActivity(intent));
        mCustomTabActivityTestRule.setActivity(cctActivity);
        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();

        assertLastLaunchedClientAppRecorded(
                ClientIdentifierType.REFERRER, "", mTestPage, cctActivity.getTaskId(), false);

        Activity activity = getActivity();
        PrefService prefs =
                ThreadUtils.runOnUiThreadBlocking(() -> getOriginalProfilePrefs(getActivity()));
        activity.finish();
        ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);

        // Write prefs as if the last CCT session saw tab interactions.
        ThreadUtils.runOnUiThreadBlocking(
                () -> prefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, true));

        // Start another CCT with same intent right away.
        Intent newIntent = new Intent(intent);
        cctActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.CREATED,
                        () -> emptyActivity.startActivity(newIntent));
        mCustomTabActivityTestRule.setActivity(cctActivity);
        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();
        assertLastLaunchedClientAppRecorded(
                ClientIdentifierType.REFERRER, "", mTestPage, getActivity().getTaskId(), true);
    }

    @Test
    @SmallTest
    public void testLoadNewUrlWithSession() throws Exception {
        final Context context = ApplicationProvider.getApplicationContext();
        final Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        var session = warmUpAndLaunchUrlWithSession(intent);
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);
        Assert.assertFalse(
                "CustomTabContentHandler handled intent with wrong session",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return SessionDataHolder.getInstance()
                                    .handleIntent(
                                            CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                                                    context, mTestPage2));
                        }));
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(
                            ChromeTabUtils.getUrlStringOnUiThread(getActivity().getActivityTab()),
                            is(mTestPage));
                });
        intent.setData(Uri.parse(mTestPage2));
        Assert.assertTrue(
                "CustomTabContentHandler can't handle intent with same session",
                handleIntentAndWaitForPageLoad(getActivity().getActivityTab(), intent));
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(
                            ChromeTabUtils.getUrlStringOnUiThread(getActivity().getActivityTab()),
                            is(mTestPage2));
                });
    }

    @Test
    @SmallTest
    @DisableIf.Build(sdk_equals = VERSION_CODES.UPSIDE_DOWN_CAKE, message = "crbug.com/350394860")
    public void testCreateNewTab() throws Exception {
        final String testUrl =
                mTestServer.getURL("/chrome/test/data/android/customtabs/test_window_open.html");
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(), testUrl));
        final TabModelSelector tabSelector =
                mCustomTabActivityTestRule.getActivity().getTabModelSelector();

        final CallbackHelper openTabHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabSelector
                            .getModel(false)
                            .addObserver(
                                    new TabModelObserver() {
                                        @Override
                                        public void didAddTab(
                                                Tab tab,
                                                @TabLaunchType int type,
                                                @TabCreationState int creationState,
                                                boolean markedForSelection) {
                                            openTabHelper.notifyCalled();
                                        }
                                    });
                });
        DOMUtils.clickNodeWithJavaScript(mCustomTabActivityTestRule.getWebContents(), "new_window");

        openTabHelper.waitForCallback(0, 1);
        assertEquals(
                "A new tab should have been created.",
                2,
                getTabCountOnUiThread(tabSelector.getModel(false)));
    }

    @Test
    @SmallTest
    public void testReferrerAddedAutomatically() throws Exception {
        final Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage2);
        final var session = warmUpAndLaunchUrlWithSession(intent);
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        String packageName = context.getPackageName();
        final String referrer =
                IntentHandler.constructValidReferrerForAuthority(packageName).getUrl();
        assertEquals(referrer, connection.getDefaultReferrerForSession(session).getUrl());

        final Tab tab = getActivity().getActivityTab();
        final CallbackHelper pageLoadFinishedHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(
                            new TabObserver() {
                                @Override
                                public void onLoadUrl(
                                        Tab tab,
                                        LoadUrlParams params,
                                        LoadUrlResult loadUrlResult) {
                                    assertEquals(referrer, params.getReferrer().getUrl());
                                }

                                @Override
                                public void onPageLoadFinished(Tab tab, GURL url) {
                                    pageLoadFinishedHelper.notifyCalled();
                                }
                            });
                });
        Assert.assertTrue(
                "CustomTabContentHandler can't handle intent with same session",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> SessionDataHolder.getInstance().handleIntent(intent)));
        pageLoadFinishedHelper.waitForCallback(0);
    }

    @Test
    @SmallTest
    public void testVerifiedReferrer() throws Exception {
        final Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage2);
        String referrer = "https://example.com";
        intent.putExtra(Intent.EXTRA_REFERRER_NAME, referrer);
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "app1");
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        ChromeOriginVerifier.addVerificationOverride(
                                "app1",
                                Origin.create(referrer),
                                CustomTabsService.RELATION_USE_AS_ORIGIN));

        final var session = warmUpAndLaunchUrlWithSession(intent);
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);

        final Tab tab = getActivity().getActivityTab();
        final CallbackHelper pageLoadFinishedHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(
                            new TabObserver() {
                                @Override
                                public void onLoadUrl(
                                        Tab tab,
                                        LoadUrlParams params,
                                        LoadUrlResult loadUrlResult) {
                                    assertEquals(referrer, params.getReferrer().getUrl());
                                }

                                @Override
                                public void onPageLoadFinished(Tab tab, GURL url) {
                                    pageLoadFinishedHelper.notifyCalled();
                                }
                            });
                });
        Assert.assertTrue(
                "CustomTabContentHandler can't handle intent with same session",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> SessionDataHolder.getInstance().handleIntent(intent)));
        pageLoadFinishedHelper.waitForCallback(0);
    }

    /** Tests that the navigation callbacks are sent. */
    @Test
    @SmallTest
    public void testCallbacksAreSent() throws Exception {
        final Semaphore tabShownSemaphore = new Semaphore(0);
        final Semaphore navigationStartSemaphore = new Semaphore(0);
        final Semaphore navigationFinishedSemaphore = new Semaphore(0);
        Intent intent =
                createIntentWithCallback(
                        tabShownSemaphore, navigationStartSemaphore, navigationFinishedSemaphore);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Assert.assertTrue(
                tabShownSemaphore.tryAcquire(TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
        Assert.assertTrue(
                navigationStartSemaphore.tryAcquire(TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
        Assert.assertTrue(
                navigationFinishedSemaphore.tryAcquire(
                        TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
    }

    /** Tests that the navigation callbacks are sent for pre-warmed CCT. */
    @Test
    @SmallTest
    public void testCallbacksAreSentForPreWarmedCCT() throws Exception {
        final Semaphore tabShownSemaphore = new Semaphore(0);
        final Semaphore navigationStartSemaphore = new Semaphore(0);
        final Semaphore navigationFinishedSemaphore = new Semaphore(0);
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Intent intent =
                createIntentWithCallback(
                        tabShownSemaphore, navigationStartSemaphore, navigationFinishedSemaphore);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(token.getToken()));
        Assert.assertTrue(
                connection.mayLaunchUrl(token.getToken(), Uri.parse(mTestPage), null, null));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        Assert.assertTrue(
                tabShownSemaphore.tryAcquire(TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
        Assert.assertTrue(
                navigationStartSemaphore.tryAcquire(TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
        Assert.assertTrue(
                navigationFinishedSemaphore.tryAcquire(
                        TIMEOUT_PAGE_LOAD_SECONDS, TimeUnit.SECONDS));
    }

    private Intent createIntentWithCallback(
            Semaphore tabShownSemaphore,
            Semaphore navigationStartSemaphore,
            Semaphore navigationFinishedSemaphore)
            throws Exception {
        CustomTabsSession session =
                CustomTabsTestUtils.bindWithCallback(
                                new CustomTabsCallback() {
                                    @Override
                                    public void onNavigationEvent(
                                            int navigationEvent, Bundle extras) {
                                        Assert.assertNotEquals(
                                                CustomTabsCallback.NAVIGATION_FAILED,
                                                navigationEvent);
                                        Assert.assertNotEquals(
                                                CustomTabsCallback.NAVIGATION_ABORTED,
                                                navigationEvent);
                                        if (navigationEvent == CustomTabsCallback.TAB_SHOWN) {
                                            tabShownSemaphore.release();
                                        } else if (navigationEvent
                                                == CustomTabsCallback.NAVIGATION_STARTED) {
                                            navigationStartSemaphore.release();
                                        } else if (navigationEvent
                                                == CustomTabsCallback.NAVIGATION_FINISHED) {
                                            navigationFinishedSemaphore.release();
                                        }
                                    }
                                })
                        .session;
        Intent intent = new CustomTabsIntent.Builder(session).build().intent;
        intent.setData(Uri.parse(mTestPage));
        intent.setComponent(
                new ComponentName(
                        ApplicationProvider.getApplicationContext(), ChromeLauncherActivity.class));
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return intent;
    }

    /** Tests that page load metrics are sent. */
    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/584456889")
    public void testPageLoadMetricsAreSent() throws Exception {
        checkPageLoadMetrics(true);
    }

    /** Tests that page load metrics are not sent when the client is not allowlisted. */
    @Test
    @MediumTest
    public void testPageLoadMetricsAreNotSentByDefault() throws Exception {
        checkPageLoadMetrics(false);
    }

    /** Tests that TITLE_ONLY state works as expected with a title getting set onload. */
    @Test
    @SmallTest
    public void testToolbarTitleOnlyStateWithProperTitle() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        final String url = webServer.setResponse("/test.html", ONLOAD_TITLE_CHANGE, null);
        hideDomainAndEnsureTitleIsSet(url, false, "nytimes.com");
        webServer.shutdown();
    }

    /**
     * Tests that TITLE_ONLY state works as expected with a title getting set during prerendering.
     */
    @Test
    @SmallTest
    public void testToolbarTitleOnlyStateWithProperTitleHiddenTab() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        final String url = webServer.setResponse("/test.html", ONLOAD_TITLE_CHANGE, null);
        hideDomainAndEnsureTitleIsSet(url, true, "nytimes.com");
        webServer.shutdown();
    }

    /**
     * Tests that TITLE_ONLY state works as expected with a title getting set delayed after load.
     */
    @Test
    @SmallTest
    public void testToolbarTitleOnlyStateWithDelayedTitle() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        final String url = webServer.setResponse("/test.html", DELAYED_TITLE_CHANGE, null);
        hideDomainAndEnsureTitleIsSet(url, false, "nytimes.com");
        webServer.shutdown();
    }

    private void hideDomainAndEnsureTitleIsSet(
            final String url, boolean useHiddenTab, final String expectedTitle) throws Exception {
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        intent.putExtra(
                CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE, CustomTabsIntent.SHOW_PAGE_TITLE);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(token.getToken()));
        connection.mClientManager.setHideDomainForSession(token, true);

        if (useHiddenTab) {
            setCanUseHiddenTabForSession(token, true);
            Assert.assertTrue(
                    connection.mayLaunchUrl(token.getToken(), Uri.parse(url), null, null));
            CustomTabsTestUtils.ensureCompletedSpeculationForUrl(url);
        }

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        CriteriaHelper.pollUiThread(
                () -> {
                    final Tab currentTab =
                            mCustomTabActivityTestRule.getActivity().getActivityTab();
                    Criteria.checkThat(ChromeTabUtils.getUrlStringOnUiThread(currentTab), is(url));
                });
        CriteriaHelper.pollUiThread(
                () -> {
                    CustomTabToolbar toolbar =
                            mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
                    TextView titleBar = toolbar.findViewById(R.id.title_bar);
                    Criteria.checkThat(titleBar, Matchers.notNullValue());
                    Criteria.checkThat(titleBar.isShown(), is(true));
                    Criteria.checkThat(titleBar.getText().toString(), is(expectedTitle));
                });
    }

    /**
     * Tests that when we use a pre-created renderer, the page loaded is the only one in the
     * navigation history.
     */
    @Test
    @SmallTest
    @RequiresRestart("Testing CCT startup/warmup behavior")
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/574149885
    public void testPrecreatedRenderer() throws Exception {
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("PageLoad.PaintTiming.NavigationToFirstPaint")
                        .expectAnyRecord("PageLoad.PaintTiming.NavigationToFirstContentfulPaint")
                        .expectNoRecords(
                                "PageLoad.PaintTiming.NavigationToFirstContentfulPaint.Background")
                        .build();
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(token.getToken()));
        // Forcing no hidden tab implies falling back to simply creating a spare WebContents.
        setCanUseHiddenTabForSession(token, false);
        Assert.assertTrue(
                connection.mayLaunchUrl(token.getToken(), Uri.parse(mTestPage), null, null));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    final Tab currentTab =
                            mCustomTabActivityTestRule.getActivity().getActivityTab();
                    Criteria.checkThat(
                            ChromeTabUtils.getUrlStringOnUiThread(currentTab), is(mTestPage));
                });

        Assert.assertFalse(mCustomTabActivityTestRule.getActivity().getActivityTab().canGoBack());
        Assert.assertFalse(
                mCustomTabActivityTestRule.getActivity().getActivityTab().canGoForward());

        List<HistoryItem> history =
                getHistory(mCustomTabActivityTestRule.getActivity().getActivityTab());
        assertEquals(1, history.size());
        assertEquals(mTestPage, history.get(0).getUrl().getSpec());
        histograms.pollInstrumentationThreadUntilSatisfied();
    }

    /** Tests that we don't leak the tab when finishing early. */
    @Test
    @SmallTest
    public void testEarlyFinish() throws Exception {
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.registerStateListenerForAllActivities(
                            new ActivityStateListener() {
                                @Override
                                public void onActivityStateChange(
                                        Activity activity, @ActivityState int state) {
                                    if (!(activity instanceof CustomTabActivity)) return;
                                    if (state == ActivityState.CREATED) {
                                        ((CustomTabActivity) activity)
                                                .getLifecycleDispatcher()
                                                .register(
                                                        new InflationObserver() {
                                                            @Override
                                                            public void onPreInflationStartup() {
                                                                activity.finish();
                                                            }

                                                            @Override
                                                            public void onPostInflationStartup() {}
                                                        });
                                    }
                                    if (state == ActivityState.DESTROYED) {
                                        Assert.assertTrue(
                                                ((CustomTabActivity) activity)
                                                        .getActivityTab()
                                                        .isDestroyed());
                                        helper.notifyCalled();
                                    }
                                }
                            });
                });

        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(token.getToken()));
        mCustomTabActivityTestRule.launchActivity(intent);

        helper.waitForNext();
    }

    /**
     * Regression test for b/595475709: when an early-created Custom Tab is reparented to another
     * activity before {@code finishNativeInitialization()} runs, {@code CustomTabActivity} must
     * finish cleanly without re-inserting the reparented tab into its {@code TabModel}.
     */
    @Test
    @SmallTest
    public void testEarlyTabReparentedBeforeFinishNativeInit() {
        mChromeTabbedActivityTestRule.startOnBlankPage();
        ChromeTabbedActivity cta = mChromeTabbedActivityTestRule.getActivity();

        AtomicReference<Tab> reparentedTabRef = new AtomicReference<>();
        ActivityStateListener listener =
                (activity, state) -> {
                    if (!(activity instanceof CustomTabActivity cctActivity)) return;
                    if (state != ActivityState.CREATED) return;
                    cctActivity
                            .getLifecycleDispatcher()
                            .register(
                                    new InflationObserver() {
                                        @Override
                                        public void onPreInflationStartup() {}

                                        @Override
                                        public void onPostInflationStartup() {
                                            Tab earlyCreatedTab = cctActivity.getActivityTab();
                                            assertNotNull(earlyCreatedTab);
                                            assertFalse(
                                                    cctActivity.didFinishNativeInitialization());
                                            ReparentingTask.from(earlyCreatedTab).detach();
                                            ReparentingTask.from(earlyCreatedTab)
                                                    .finish(
                                                            cta.getCompositorViewHolderForTesting(),
                                                            cta.getWindowAndroid(),
                                                            cta.getTabCreator(false)
                                                                    .createDefaultTabDelegateFactory(),
                                                            /* finalizeCallback= */ null);
                                            cta.getTabModelSelector()
                                                    .getModel(false)
                                                    .addTab(
                                                            earlyCreatedTab,
                                                            TabModel.INVALID_TAB_INDEX,
                                                            TabLaunchType.FROM_REPARENTING,
                                                            TabCreationState.LIVE_IN_FOREGROUND);
                                            reparentedTabRef.set(earlyCreatedTab);
                                        }
                                    });
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> ApplicationStatus.registerStateListenerForAllActivities(listener));
        try {
            CustomTabActivity cctActivity =
                    mCustomTabActivityTestRule.launchActivity(createMinimalCustomTabIntent());
            ApplicationTestUtils.waitForActivityState(cctActivity, Stage.DESTROYED);

            Tab reparentedTab = reparentedTabRef.get();
            assertNotNull(reparentedTab);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(reparentedTab.isDestroyed());
                        assertEquals(
                                reparentedTab,
                                cta.getTabModelSelector()
                                        .getModel(false)
                                        .getTabById(reparentedTab.getId()));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> ApplicationStatus.unregisterActivityStateListener(listener));
        }
    }

    /** Tests that calling warmup() is optional without prerendering. */
    @Test
    @SmallTest
    public void testMayLaunchUrlWithoutWarmupNoSpeculation() {
        mayLaunchUrlWithoutWarmup(false);
    }

    /** Tests that calling mayLaunchUrl() without warmup() succeeds. */
    @Test
    @SmallTest
    public void testMayLaunchUrlWithoutWarmupHiddenTab() {
        mayLaunchUrlWithoutWarmup(true);
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.CCT_NAVIGATIONAL_PREFETCH})
    public void testNavigationalPrefetch() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);

        CustomTabsConnection connection = CustomTabsTestUtils.setUpConnection();
        CustomTabsSessionToken token = CustomTabsSessionToken.getSessionTokenFromIntent(intent);
        connection.newSession(token);

        // Start prefetch and wait until the prefetch request is completed.
        connection.prefetch(
                token, List.of(Uri.parse(mTestPage)), new PrefetchOptions.Builder().build());
        PrefetchTestUtil.waitUntilPrefetchResponseCompleted(new GURL(mTestPage));

        // Open custom tabs, and check prefetch result is served as expected.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Preloading.Prefetch.Attempt.ChromeCustomTabs.TriggeringOutcome",
                                /* content::PreloadingTriggeringOutcome::kSuccess */ 5)
                        .expectIntRecord(
                                "Preloading.Prefetch.Attempt.ChromeCustomTabs.Recall",
                                /* content::PredictorConfusionMatrix::kTruePositive */ 0)
                        .build();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Tab tab = mCustomTabActivityTestRule.getActivity().getActivityTab();
        assertEquals(mTestPage, ChromeTabUtils.getUrlStringOnUiThread(tab));
        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.CCT_NAVIGATIONAL_PREFETCH})
    public void testNavigationalPrefetchNotServed() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage2);

        CustomTabsConnection connection = CustomTabsTestUtils.setUpConnection();
        CustomTabsSessionToken token = CustomTabsSessionToken.getSessionTokenFromIntent(intent);
        connection.newSession(token);

        // Start prefetch for mTestPage.
        connection.prefetch(
                token, List.of(Uri.parse(mTestPage)), new PrefetchOptions.Builder().build());
        PrefetchTestUtil.waitUntilPrefetchResponseCompleted(new GURL(mTestPage));

        // Open mTestPage2 via Custom Tabs. Prefetch result is not served.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Preloading.Prefetch.Attempt.ChromeCustomTabs.TriggeringOutcome",
                                /* content::PreloadingTriggeringOutcome::kReady */ 4)
                        .expectIntRecord(
                                "Preloading.Prefetch.Attempt.ChromeCustomTabs.Recall",
                                /* content::PredictorConfusionMatrix::kFalseNegative */ 3)
                        .build();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Tab tab = mCustomTabActivityTestRule.getActivity().getActivityTab();
        assertEquals(mTestPage2, ChromeTabUtils.getUrlStringOnUiThread(tab));
        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.CCT_NAVIGATIONAL_PREFETCH})
    public void testNavigationalPrefetchFalseNegative() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);

        CustomTabsConnection connection = CustomTabsTestUtils.setUpConnection();
        CustomTabsSessionToken token = CustomTabsSessionToken.getSessionTokenFromIntent(intent);
        connection.newSession(token);

        // Open mTestPage via Custom Tabs.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Preloading.Prefetch.Attempt.ChromeCustomTabs.Recall",
                                /* content::PredictorConfusionMatrix::kFalseNegative */ 3)
                        .build();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        Tab tab = mCustomTabActivityTestRule.getActivity().getActivityTab();
        assertEquals(mTestPage, ChromeTabUtils.getUrlStringOnUiThread(tab));
        histogramWatcher.assertExpected();
    }

    /**
     * Tests that launching a regular Chrome tab after warmup() gives the right layout.
     *
     * <p>About the restrictions and switches: No FRE and no document mode to get a
     * ChromeTabbedActivity, and no tablets to have the tab switcher button.
     *
     * <p>Non-regression test for crbug.com/40441671.
     */
    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
    @RequiresRestart("Testing CCT warmup and regular Chrome launch")
    public void testWarmupAndLaunchRegularChrome() throws Exception {
        CustomTabsTestUtils.warmUpAndWait();
        Intent intent =
                new Intent(
                        ApplicationProvider.getApplicationContext(), ChromeLauncherActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        ChromeTabbedActivity tabbedActivity =
                ActivityTestUtils.waitForActivityWithTimeout(
                        getInstrumentation(),
                        ChromeTabbedActivity.class,
                        () -> {
                            Activity activity = getInstrumentation().startActivitySync(intent);
                            Assert.assertNotNull("Main activity did not start", activity);
                            return null;
                        },
                        CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG);
        try {
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                "Should have a tab switcher button.",
                                tabbedActivity.findViewById(R.id.tab_switcher_button),
                                Matchers.notNullValue());
                    });
        } finally {
            ApplicationTestUtils.finishActivity(tabbedActivity);
        }
    }

    /**
     * Tests that launching a Custom Tab after warmup() gives the right layout.
     *
     * <p>Non-regression test for crbug.com/40441671.
     */
    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
    @RequiresRestart("Testing CCT warmup layout")
    public void testWarmupAndLaunchRightToolbarLayout() throws Exception {
        CustomTabsTestUtils.warmUpAndWait();
        mCustomTabActivityTestRule.startActivityCompletely(createMinimalCustomTabIntent());
        assertNull(
                "Should not have a tab switcher button.",
                getActivity().findViewById(R.id.tab_switcher_button));
    }

    /**
     * Tests the following scenario: - warmup() +
     * mayLaunchUrl("http://example.com/page.html#first-fragment") -
     * loadUrl("http://example.com/page.html#other-fragment")
     *
     * <p>The expected behavior is that the hidden tab shouldn't be dropped, and that the fragment
     * is updated.
     */
    @Test
    @SmallTest
    public void testHiddenTabAndChangingFragmentIgnoreFragments() throws Exception {
        startHiddenTabAndChangeFragment(true, true);
    }

    /** Same as above, but the hidden tab matching should not ignore the fragment. */
    @Test
    @SmallTest
    public void testHiddenTabAndChangingFragmentDontIgnoreFragments() throws Exception {
        startHiddenTabAndChangeFragment(false, true);
    }

    /** Same as above, hidden tab matching ignores the fragment, don't wait. */
    @Test
    @SmallTest
    public void testHiddenTabAndChangingFragmentDontWait() throws Exception {
        startHiddenTabAndChangeFragment(true, false);
    }

    /** Same as above, hidden tab matching doesn't ignore the fragment, don't wait. */
    @Test
    @SmallTest
    public void testHiddenTabAndChangingFragmentDontWaitDrop() throws Exception {
        startHiddenTabAndChangeFragment(false, false);
    }

    @Test
    @SmallTest
    public void testParallelRequest() throws Exception {
        Uri requestUri = Uri.parse(mTestServer.getURL("/set-cookie?acookie"));

        final Context context = ApplicationProvider.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));

        // warmup(), create session, allow parallel requests, allow origin.
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        final Origin origin = Origin.create(requestUri);
        Assert.assertTrue(connection.newSession(token.getToken()));
        connection.mClientManager.setAllowParallelRequestForSession(token, true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeOriginVerifier.addVerificationOverride(
                            context.getPackageName(),
                            origin,
                            CustomTabsService.RELATION_USE_AS_ORIGIN);
                });

        // The detached parallel request runs concurrently with the main-frame navigation, so wait
        // for the detached request to finish before reading the cookie jar via document.cookie.
        HistogramWatcher finalStatusWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "CustomTabs.DetachedResourceRequest.FinalStatus", NetError.OK);
        intent.putExtra(CustomTabsConnection.PARALLEL_REQUEST_URL_KEY, requestUri);
        intent.putExtra(
                CustomTabsConnection.PARALLEL_REQUEST_REFERRER_KEY, Uri.parse(origin.toString()));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        finalStatusWatcher.pollInstrumentationThreadUntilSatisfied();

        Tab tab = mCustomTabActivityTestRule.getActivity().getActivityTab();
        String cookie =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        tab.getWebContents(), "document.cookie");
        assertEquals("\"acookie\"", cookie);
    }

    /**
     * Tests the following scenario: - warmup() +
     * mayLaunchUrl("http://example.com/page.html#first-fragment") -
     * loadUrl("http://example.com/page.html#other-fragment")
     *
     * <p>There are two parameters changing the behavior:
     *
     * @param ignoreFragments Whether the hidden tab should be kept.
     * @param wait Whether to wait for the hidden tab to load.
     */
    private void startHiddenTabAndChangeFragment(boolean ignoreFragments, boolean wait)
            throws Exception {
        String testUrl = mTestServer.getURL(FRAGMENT_TEST_PAGE);
        String initialFragment = "#test";
        String initialUrl = testUrl + initialFragment;
        String fragment = "#yeah";
        String urlWithFragment = testUrl + fragment;

        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, urlWithFragment);
        final var token =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        connection.newSession(token.getToken());
        connection.setIgnoreUrlFragmentsForSession(token, ignoreFragments);
        setCanUseHiddenTabForSession(token, true);
        Assert.assertTrue(
                connection.mayLaunchUrl(token.getToken(), Uri.parse(initialUrl), null, null));

        if (wait) {
            CustomTabsTestUtils.ensureCompletedSpeculationForUrl(initialUrl);
        }

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        final Tab tab = getActivity().getActivityTab();

        if (wait) {
            ElementContentCriteria initialVisibilityCriteria =
                    new ElementContentCriteria(
                            tab, "visibility", ignoreFragments ? "hidden" : "visible");
            ElementContentCriteria initialFragmentCriteria =
                    new ElementContentCriteria(
                            tab, "initial-fragment", ignoreFragments ? initialFragment : fragment);
            ElementContentCriteria fragmentCriteria =
                    new ElementContentCriteria(tab, "fragment", fragment);
            // The tab hasn't been reloaded.
            CriteriaHelper.pollInstrumentationThread(initialVisibilityCriteria, 2000, 200);
            // No reload (initial fragment is correct).
            CriteriaHelper.pollInstrumentationThread(initialFragmentCriteria, 2000, 200);
            if (ignoreFragments) {
                CriteriaHelper.pollInstrumentationThread(fragmentCriteria, 2000, 200);
            }
        } else {
            waitForFragmentNavigation(
                    tab, ignoreFragments, initialFragment, fragment, urlWithFragment);
        }

        Assert.assertFalse(tab.canGoForward());
        Assert.assertFalse(tab.canGoBack());

        // TODO(crbug.com/40276951):
        // Fragment misses will trigger two history entries
        // - url#speculated and url#actual are both inserted
        // This should ideally not be the case.
    }

    private static void waitForFragmentNavigation(
            Tab tab, boolean ignoreFragments, String initialFragment, String fragment, String url) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(ChromeTabUtils.getUrlStringOnUiThread(tab), is(url));
                    String initial = getElementInnerHtml(tab, "initial-fragment");
                    if (ignoreFragments && ("\"" + initialFragment + "\"").equals(initial)) {
                        Criteria.checkThat(
                                getElementInnerHtml(tab, "fragment"), is("\"" + fragment + "\""));
                    } else {
                        Criteria.checkThat(initial, is("\"" + fragment + "\""));
                    }
                });
    }

    /**
     * Test whether the url shown on hidden tab gets updated from about:blank when it completes in
     * the background.
     */
    @Test
    @SmallTest
    public void testHiddenTabCorrectUrl() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        var sessionHolder = SessionHolder.of(token);
        connection.newSession(token);
        setCanUseHiddenTabForSession(sessionHolder, true);
        Assert.assertTrue(connection.mayLaunchUrl(token, Uri.parse(mTestPage), null, null));
        CustomTabsTestUtils.ensureCompletedSpeculationForUrl(mTestPage);

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));
        assertEquals(
                Uri.parse(mTestPage).getHost() + ":" + Uri.parse(mTestPage).getPort(),
                ((EditText) getActivity().findViewById(R.id.url_bar)).getText().toString());
    }

    /** Test that hidden tab speculation is not performed if 3rd party cookies are blocked. */
    @Test
    @SmallTest
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
    public void testHiddenTabThirdPartyCookiesBlocked() throws Exception {
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        final CustomTabsSessionToken token =
                CustomTabsSessionToken.createMockSessionTokenForTesting();
        var sessionHolder = SessionHolder.of(token);
        connection.newSession(token);
        setCanUseHiddenTabForSession(sessionHolder, true);
        connection.warmup();

        // Needs the browser process to be initialized.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefs = UserPrefs.get(ProfileManager.getLastUsedRegularProfile());
                    int oldBlockPref = prefs.getInteger(COOKIE_CONTROLS_MODE);
                    prefs.setInteger(COOKIE_CONTROLS_MODE, CookieControlsMode.OFF);
                    Assert.assertTrue(connection.maySpeculate(sessionHolder));
                    prefs.setInteger(COOKIE_CONTROLS_MODE, CookieControlsMode.BLOCK_THIRD_PARTY);
                    Assert.assertFalse(connection.maySpeculate(sessionHolder));
                    prefs.setInteger(COOKIE_CONTROLS_MODE, oldBlockPref);
                });
    }

    /** Test whether invalid urls are avoided for hidden tab. */
    @Test
    @SmallTest
    public void testHiddenTabInvalidUrl() throws Exception {
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        var sessionHolder = SessionHolder.of(token);
        connection.newSession(token);
        setCanUseHiddenTabForSession(sessionHolder, true);
        Assert.assertFalse(
                connection.mayLaunchUrl(token, Uri.parse("chrome://version"), null, null));
    }

    /**
     * Tests that the activity knows there is already a child process when warmup() has been called.
     */
    @Test
    @SmallTest
    @RequiresRestart("Testing child connection allocation with warmup")
    public void testAllocateChildConnectionWithWarmup() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        connection.newSession(token);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertFalse(
                                "Warmup() should have allocated a child connection",
                                getActivity().shouldAllocateChildConnection()));
    }

    /** Tests that the activity knows there is no child process. */
    @Test
    @SmallTest
    @RequiresRestart("Testing child connection allocation without warmup")
    public void testAllocateChildConnectionNoWarmup() {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final CustomTabsConnection connection = CustomTabsConnection.getInstance();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        connection.newSession(token);

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage2));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertTrue(
                                "No spare renderer available, should allocate a child connection.",
                                getActivity().shouldAllocateChildConnection()));
    }

    /** Tests that the activity knows there is already a child process with a hidden tab. */
    @Test
    @SmallTest
    @RequiresRestart("Testing child connection allocation with hidden tab")
    public void testAllocateChildConnectionWithHiddenTab() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        var sessionHolder = SessionHolder.of(token);
        connection.newSession(token);
        setCanUseHiddenTabForSession(sessionHolder, true);
        Assert.assertTrue(connection.mayLaunchUrl(token, Uri.parse(mTestPage), null, null));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertFalse(
                                "Prerendering should have allocated a child connection",
                                getActivity().shouldAllocateChildConnection()));
    }

    @Test
    @SmallTest
    @RequiresRestart("Testing spare renderer creation on tab close")
    public void testRecreateSpareRendererOnTabClose() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        CustomTabsTestUtils.warmUpAndWait();

        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));
        Profile profile =
                mCustomTabActivityTestRule.getActivityTestRule().getProfile(/* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            WarmupManager.getInstance()
                                    .hasSpareTab(profile, /* targetsNetwork= */ false));
                    final CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
                    activity.getCustomTabActivityNavigationController().finish(FinishReason.OTHER);
                });
        CriteriaHelper.pollUiThread(
                () -> WarmupManager.getInstance().hasSpareTab(profile, /* targetsNetwork= */ false),
                "No new spare tab");
    }

    @Test
    @SmallTest
    @RequiresRestart("Checks exact total histogram count from clean process start")
    public void testInteractionRecordedOnClose() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));

        PrefService prefs =
                ThreadUtils.runOnUiThreadBlocking(() -> getOriginalProfilePrefs(getActivity()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
                    activity.finish();
                });
        CriteriaHelper.pollUiThread(() -> getActivity().isDestroyed());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION not recorded.",
                            prefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
                    Assert.assertTrue(
                            "CUSTOM_TABS_LAST_CLOSE_TIMESTAMP not recorded.",
                            prefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
                });
        Assert.assertEquals(
                1,
                RecordHistogram.getHistogramTotalCountForTesting(
                        "CustomTabs.HadInteractionOnClose.Form"));
    }

    /**
     * Tests that hidden tab accepts a referrer, and that this is not lost when launching the Custom
     * Tab.
     */
    @Test
    @SmallTest
    public void testHiddenTabWithReferrer() throws Exception {
        String referrer = "android-app://com.foo.me/";
        maybeSpeculateAndLaunchWithReferrers(
                mTestServer.getURL(FRAGMENT_TEST_PAGE), true, referrer, referrer);

        Tab tab = getActivity().getActivityTab();
        // The tab hasn't been reloaded.
        CriteriaHelper.pollInstrumentationThread(
                new ElementContentCriteria(tab, "visibility", "hidden"), 2000, 200);
        // The Referrer is correctly set.
        Triggers.noopTo().waitFor(new ReferrerCondition(() -> tab, referrer));
    }

    /**
     * Tests that hidden tab accepts a referrer, and that this is dropped when the tab is launched
     * with a mismatched referrer.
     */
    @Test
    @SmallTest
    public void testHiddenTabWithMismatchedReferrers() throws Exception {
        String prerenderReferrer = "android-app://com.foo.me/";
        String launchReferrer = "android-app://com.foo.me.i.changed.my.mind/";
        maybeSpeculateAndLaunchWithReferrers(
                mTestServer.getURL(FRAGMENT_TEST_PAGE), true, prerenderReferrer, launchReferrer);

        Tab tab = getActivity().getActivityTab();
        // Prerender has been dropped.
        CriteriaHelper.pollInstrumentationThread(
                new ElementContentCriteria(tab, "visibility", "visible"), 2000, 200);
        // The Referrer is correctly set.
        Triggers.noopTo().waitFor(new ReferrerCondition(() -> tab, launchReferrer));
    }

    /** Tests that a client can set a referrer, without speculating. */
    @Test
    @SmallTest
    public void testClientCanSetReferrer() throws Exception {
        String referrerUrl = "android-app://com.foo.me/";
        maybeSpeculateAndLaunchWithReferrers(mTestPage, false, null, referrerUrl);

        Tab tab = getActivity().getActivityTab();
        // The Referrer is correctly set.
        Triggers.noopTo().waitFor(new ReferrerCondition(() -> tab, referrerUrl));
    }

    @Test
    @MediumTest
    @DisabledTest(message = "see crbug.com/40863747")
    public void testLaunchIncognitoURL() throws Exception {
        Intent intent = createMinimalCustomTabIntent();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        final CustomTabActivity cctActivity = mCustomTabActivityTestRule.getActivity();
        final CallbackHelper cctHiddenCallback = new CallbackHelper();
        final CallbackHelper tabbedModeShownCallback = new CallbackHelper();
        final AtomicReference<ChromeTabbedActivity> tabbedActivity = new AtomicReference<>();

        ActivityStateListener listener =
                (activity, newState) -> {
                    if (activity == cctActivity
                            && (newState == ActivityState.STOPPED
                                    || newState == ActivityState.DESTROYED)) {
                        cctHiddenCallback.notifyCalled();
                    }

                    if (activity instanceof ChromeTabbedActivity
                            && newState == ActivityState.RESUMED) {
                        tabbedModeShownCallback.notifyCalled();
                        tabbedActivity.set((ChromeTabbedActivity) activity);
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> ApplicationStatus.registerStateListenerForAllActivities(listener));

        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    TabTestUtils.openNewTab(
                            cctActivity.getActivityTab(),
                            new GURL("about:blank"),
                            null,
                            null,
                            WindowOpenDisposition.OFF_THE_RECORD,
                            false);
                });

        cctHiddenCallback.waitForCallback("CCT not hidden.", 0);
        tabbedModeShownCallback.waitForCallback("Tabbed mode not shown.", 0);

        CriteriaHelper.pollUiThread(() -> tabbedActivity.get().areTabModelsInitialized());

        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab = tabbedActivity.get().getActivityTab();
                    Criteria.checkThat("Tab is null", tab, Matchers.notNullValue());
                    Criteria.checkThat("Incognito tab not selected", tab.isIncognito(), is(true));
                    Criteria.checkThat(
                            "Wrong URL loaded in incognito tab",
                            ChromeTabUtils.getUrlStringOnUiThread(tab),
                            is("about:blank"));
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> ApplicationStatus.unregisterActivityStateListener(listener));
    }

    /** Maybe prerenders a URL with a referrer, then launch it with another one. */
    private void maybeSpeculateAndLaunchWithReferrers(
            String url, boolean useHiddenTab, String speculationReferrer, String launchReferrer)
            throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        if (useHiddenTab) {
            CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
            var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
            connection.newSession(token.getToken());
            setCanUseHiddenTabForSession(token, true);
            Bundle extras = null;
            if (speculationReferrer != null) {
                extras = new Bundle();
                extras.putParcelable(Intent.EXTRA_REFERRER, Uri.parse(speculationReferrer));
            }
            Assert.assertTrue(
                    connection.mayLaunchUrl(token.getToken(), Uri.parse(url), extras, null));
            CustomTabsTestUtils.ensureCompletedSpeculationForUrl(url);
        }

        if (launchReferrer != null) {
            intent.putExtra(Intent.EXTRA_REFERRER, Uri.parse(launchReferrer));
        }
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
    }

    /**
     * Test intended to verify the way we test history is correct. Start an activity and then
     * navigate to a different url. We test NavigationController behavior through canGoBack/Forward
     * as well as browser history through an HistoryProvider.
     */
    @Test
    @SmallTest
    @RequiresRestart("Requires empty profile history database")
    public void testHistoryNoSpeculation() throws Exception {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        CctPageStation page = mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        page = page.loadPageProgrammatically(mTestPage2);
        final Tab tab = page.getTab();

        Assert.assertTrue(tab.canGoBack());
        Assert.assertFalse(tab.canGoForward());

        List<HistoryItem> history = getHistory(tab);
        assertEquals(2, history.size());
        assertEquals(mTestPage2, history.get(0).getUrl().getSpec());
        assertEquals(mTestPage, history.get(1).getUrl().getSpec());
    }

    /**
     * The following test that history only has a single final page after speculation, whether it
     * was a hit or a miss.
     */
    @Test
    @SmallTest
    @RequiresRestart("Requires empty profile history database")
    public void testHistoryAfterHiddenTabHit() throws Exception {
        verifyHistoryAfterHiddenTab(true);
    }

    @Test
    @SmallTest
    @RequiresRestart("Requires empty profile history database")
    public void testHistoryAfterHiddenTabMiss() throws Exception {
        verifyHistoryAfterHiddenTab(false);
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/40731347")
    public void closeButton_navigatesToLandingPage() throws TimeoutException {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        context, mTestServer.getURL(TARGET_BLANK_TEST_PAGE));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
        Assert.assertEquals(1, activity.getCurrentTabModel().getCount());

        // The link we click will take us to another page. Set the initial page as the landing page.
        activity.getCustomTabActivityNavigationController()
                .setLandingPageOnCloseCriterion(url -> url.contains(TARGET_BLANK_TEST_PAGE));

        DOMUtils.clickNode(activity.getActivityTab().getWebContents(), "target_blank_link");
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(activity.getCurrentTabModel().getCount(), is(2)));

        ClickUtils.clickButton(activity.findViewById(R.id.close_button));

        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(activity.getCurrentTabModel().getCount(), is(1)));
        assertFalse(activity.isFinishing());
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/584456889")
    public void closeButton_closesActivityIfNoLandingPage() throws TimeoutException {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        context, mTestServer.getURL(TARGET_BLANK_TEST_PAGE));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
        Assert.assertEquals(1, mCustomTabActivityTestRule.tabsCount(false));

        DOMUtils.clickNode(mCustomTabActivityTestRule.getWebContents(), "target_blank_link");
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(activity.getCurrentTabModel().getCount(), is(2)));

        ClickUtils.clickButton(activity.findViewById(R.id.close_button));

        CriteriaHelper.pollUiThread(activity::isFinishing);
    }

    // The flag is necessary to ensure the experiment id 101 is honored.
    @Test
    @SmallTest
    @CommandLineFlags.Add({
        "enable-features=ExternalExperimentAllowlist:101/x",
    })
    public void testExperimentIds() throws Exception {
        ExternalAuthUtils externalAuthUtils = Mockito.spy(ExternalAuthUtils.getInstance());
        doReturn(true)
                .when(externalAuthUtils)
                .isGoogleSigned("com.google.android.googlequicksearchbox");
        ExternalAuthUtils.setInstanceForTesting(externalAuthUtils);

        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        intent.setData(Uri.parse(mTestPage));
        int[] ids = {101};
        intent.putExtra(CustomTabIntentDataProvider.EXPERIMENT_IDS, ids);
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(
                token, "com.google.android.googlequicksearchbox");
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(CustomTabsTestUtils.hasVariationId(101));
                });
    }

    // The flag is necessary to ensure the experiment id 101 is honored.
    @Test
    @SmallTest
    @CommandLineFlags.Add({
        "enable-features=ExternalExperimentAllowlist:101/x",
    })
    public void testExperimentIdsFromMayLaunchUrl() throws Exception {
        ExternalAuthUtils externalAuthUtils = Mockito.spy(ExternalAuthUtils.getInstance());
        doReturn(true)
                .when(externalAuthUtils)
                .isGoogleSigned("com.google.android.googlequicksearchbox");
        ExternalAuthUtils.setInstanceForTesting(externalAuthUtils);

        CallbackHelper warmupHelper = new CallbackHelper();
        CustomTabsSession session =
                CustomTabsTestUtils.bindWithCallback(
                                new CustomTabsCallback() {
                                    @Override
                                    public void onWarmupCompleted(Bundle extras) {
                                        warmupHelper.notifyCalled();
                                    }
                                })
                        .session;
        Intent intent = new CustomTabsIntent.Builder(session).build().intent;
        intent.setData(Uri.parse(mTestPage));
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(
                token, "com.google.android.googlequicksearchbox");
        Bundle extrasBundle = new Bundle();
        int[] ids = {101};
        extrasBundle.putIntArray(CustomTabIntentDataProvider.EXPERIMENT_IDS, ids);
        Assert.assertTrue(
                connection.mayLaunchUrl(
                        token.getToken(), Uri.parse("https://www.google.com"), extrasBundle, null));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(CustomTabsTestUtils.hasVariationId(101));
                });

        warmupHelper.waitForCallback(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WarmupManager.getInstance().destroySpareTab();
                });
    }

    @Test
    @SmallTest
    @CommandLineFlags.Add({
        ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
        "ignore-certificate-errors",
        "ignore-google-port-numbers"
    })
    public void testMayLaunchUrlAddsClientDataHeader() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        webServer.setServerHost("www.google.com");
        final String expectedHeader = "test-header";
        String url = webServer.setResponse("/ok.html", "<html>ok</html>", null);
        ServiceLoaderUtil.setInstanceForTesting(
                CustomTabsConnection.class,
                new CustomTabsConnection() {
                    @Override
                    public void setClientDataHeaderForNewTab(
                            SessionHolder session, WebContents webContents) {
                        setClientDataHeader(webContents, expectedHeader);
                    }
                });
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        connection.newSession(token.getToken());
        setCanUseHiddenTabForSession(token, true);
        Assert.assertTrue(connection.mayLaunchUrl(token.getToken(), Uri.parse(url), null, null));
        CustomTabsTestUtils.ensureCompletedSpeculationForUrl(url);
        String actualHeader = webServer.getLastRequest("/ok.html").headerValue("X-CCT-Client-Data");
        assertEquals(expectedHeader, actualHeader);
        webServer.shutdown();
    }

    @Test
    @SmallTest
    @RequiresRestart("Testing CCT warmup session activity type")
    public void testActivityTypeForWarmupSession() throws Exception {
        var session = warmUpAndLaunchUrlWithSession();
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);
        assertEquals(
                ActivityType.CUSTOM_TAB,
                getActivity().getCurrentTabModel().getActivityTypeForTesting());
    }

    @Test
    @SmallTest
    public void testCanHideBrowserControls_notPartial() throws Exception {
        var session = warmUpAndLaunchUrlWithSession();
        assertEquals(getActivity().getIntentDataProvider().getSession(), session);
        assertOverlayPanelCanHideAndroidBrowserControls(true);
    }

    @Test
    @SmallTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures({ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES})
    // TODO(crbug.com/428281172): Fails on Android 17 Desktop (window height is MATCH_PARENT).
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281172")
    public void testLaunchPartialCustomTabActivity_BottomSheet() throws Exception {
        Intent intent = createMinimalCustomTabIntent();
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "org.chromium.testapp");
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 50);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        // A Normal CCT height is set to MATCH_PARENT while Partial CCT has non-zero value.
        int fullHeight = ViewGroup.LayoutParams.MATCH_PARENT;
        WindowManager.LayoutParams attrs = getActivity().getWindow().getAttributes();
        assertNotEquals("The window should have non-full height", fullHeight, attrs.height);

        assertThat(mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting())
                .isInstanceOf(BaseCustomTabRootUiCoordinator.class);

        BaseCustomTabRootUiCoordinator coordinator =
                (BaseCustomTabRootUiCoordinator)
                        mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting();

        PartialCustomTabDisplayManager displayManager =
                (PartialCustomTabDisplayManager) coordinator.getCustomTabSizeStrategyForTesting();
        assertEquals(
                "Incorrect strategy type with display manager.",
                PartialCustomTabBaseStrategy.PartialCustomTabType.BOTTOM_SHEET,
                displayManager.getActiveStrategyType());

        // Verify the hierarchy of the enclosing layouts that PCCT relies on for its operation.
        CallbackHelper eventHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    getActivity()
                            .getCompositorViewHolderSupplier()
                            .addSyncObserverAndPostIfNonNull(
                                    cvh -> {
                                        if (cvh == null) return;
                                        assertPartialCustomTabViewHierarchy(cvh);
                                        assertNotEquals(
                                                "The window should have non-zero y", 0, attrs.y);
                                        eventHelper.notifyCalled();
                                    });
                });
        eventHelper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures({ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES})
    // https://crbug.com/350394860
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET)
    public void testLaunchPartialCustomTabActivity_SideSheet() throws Exception {
        Intent intent = createMinimalCustomTabIntent();
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "org.chromium.testapp");
        intent.putExtra(EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, 100);
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 300);
        intent.putExtra(EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION, true);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        rotateCustomTabActivity(
                mCustomTabActivityTestRule.getActivity(), Layout.Orientation.LANDSCAPE);

        assertThat(mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting())
                .isInstanceOf(BaseCustomTabRootUiCoordinator.class);

        BaseCustomTabRootUiCoordinator coordinator =
                (BaseCustomTabRootUiCoordinator)
                        mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        assertThat(coordinator.getCustomTabSizeStrategyForTesting())
                .isInstanceOf(PartialCustomTabDisplayManager.class);

        PartialCustomTabDisplayManager displayManager =
                (PartialCustomTabDisplayManager) coordinator.getCustomTabSizeStrategyForTesting();
        if (displayManager.getActiveStrategyType()
                != PartialCustomTabBaseStrategy.PartialCustomTabType.SIDE_SHEET) {
            return;
        }

        waitForView(withId(R.id.custom_tabs_sidepanel_maximize));
        View toolbarView = mCustomTabActivityTestRule.getActivity().findViewById(R.id.toolbar);
        CustomTabToolbar toolbar = (CustomTabToolbar) toolbarView;
        ImageButton maximizeButton = toolbar.getMaximizeButtonForTest();
        Assert.assertNotNull(maximizeButton);

        // A Normal CCT width is set to MATCH_PARENT while Partial CCT has non-zero value.
        int fullWidth = ViewGroup.LayoutParams.MATCH_PARENT;
        WindowManager.LayoutParams attrs = getActivity().getWindow().getAttributes();
        assertNotEquals("The window should have non-full width", fullWidth, attrs.width);

        int maxWidth = getActivity().getResources().getDisplayMetrics().widthPixels;
        ThreadUtils.runOnUiThreadBlocking((Runnable) maximizeButton::performClick);
        assertEquals("The window should be max width", maxWidth, attrs.width);

        ThreadUtils.runOnUiThreadBlocking((Runnable) maximizeButton::performClick);
        waitForView(withId(R.id.custom_tabs_sidepanel_maximize));

        CriteriaHelper.pollInstrumentationThread(
                () ->
                        Criteria.checkThat(
                                "The window should not be max width", attrs.width, not(maxWidth)));
    }

    @Test
    @SmallTest
    @EnableFeatures({ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES})
    // Screen rotation is not relevant on automotive.
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    // Bug in O that's been fixed in 8.1
    // https://issuetracker.google.com/issues/68427483
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511287346
    public void testLaunchPartialCustomTabActivity_Transition() throws Exception {
        Intent intent = createMinimalCustomTabIntent();
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "org.chromium.testapp");
        intent.putExtra(EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, 600);
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 300);
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 300);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        rotateCustomTabActivity(
                mCustomTabActivityTestRule.getActivity(), Layout.Orientation.PORTRAIT);

        DisplayMetrics displayMetrics = getActivity().getResources().getDisplayMetrics();
        int devicePortraitWidthDp = (int) (displayMetrics.widthPixels / displayMetrics.density);
        int deviceLandscapeWidthDp = (int) (displayMetrics.heightPixels / displayMetrics.density);

        assertThat(mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting())
                .isInstanceOf(BaseCustomTabRootUiCoordinator.class);

        BaseCustomTabRootUiCoordinator coordinator =
                (BaseCustomTabRootUiCoordinator)
                        mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        assertThat(coordinator.getCustomTabSizeStrategyForTesting())
                .isInstanceOf(PartialCustomTabDisplayManager.class);

        PartialCustomTabDisplayManager displayManager =
                (PartialCustomTabDisplayManager) coordinator.getCustomTabSizeStrategyForTesting();

        assertSideSheetOrBottomSheet(displayManager, devicePortraitWidthDp);
        rotateCustomTabActivity(
                mCustomTabActivityTestRule.getActivity(), Layout.Orientation.LANDSCAPE);
        assertSideSheetOrBottomSheet(displayManager, deviceLandscapeWidthDp);
        rotateCustomTabActivity(
                mCustomTabActivityTestRule.getActivity(), Layout.Orientation.PORTRAIT);
        assertSideSheetOrBottomSheet(displayManager, devicePortraitWidthDp);
    }

    @Test
    @SmallTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures({ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES})
    public void testLaunchPartialCustomTabActivity_FullSize() throws Exception {
        Intent intent = createMinimalCustomTabIntent();
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        connection.newSession(token.getToken());
        connection.overridePackageNameForSessionForTesting(token, "org.chromium.testapp");
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 300);
        MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        assertThat(mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting())
                .isInstanceOf(BaseCustomTabRootUiCoordinator.class);

        BaseCustomTabRootUiCoordinator coordinator =
                (BaseCustomTabRootUiCoordinator)
                        mCustomTabActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        assertThat(coordinator.getCustomTabSizeStrategyForTesting())
                .isInstanceOf(PartialCustomTabDisplayManager.class);

        PartialCustomTabDisplayManager displayManager =
                (PartialCustomTabDisplayManager) coordinator.getCustomTabSizeStrategyForTesting();
        int fullWidth = ViewGroup.LayoutParams.MATCH_PARENT;
        int fullHeight = ViewGroup.LayoutParams.MATCH_PARENT;
        WindowManager.LayoutParams attrs = getActivity().getWindow().getAttributes();
        assertEquals("The window should have full width", fullWidth, attrs.width);
        assertEquals("The window should have full height", fullHeight, attrs.height);
        assertEquals(
                "Incorrect strategy type",
                PartialCustomTabBaseStrategy.PartialCustomTabType.FULL_SIZE,
                displayManager.getActiveStrategyType());
    }

    @Test
    @SmallTest
    // See crbug.com/350394860 and crbug.com/415104768
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures({ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES})
    public void testLaunchPartialCustomTabActivity_startActivityForResult() {
        CustomTabsIntent customTabsIntent =
                new CustomTabsIntent.Builder().setInitialActivityHeightPx(200).build();
        Intent intent = customTabsIntent.intent;
        intent.setData(Uri.parse("https://example.com"));
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        intent.setPackage(packageName);
        intent.putExtra(EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 300);
        intent.putExtra(EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, 600);
        mChromeTabbedActivityTestRule.startOnBlankPage();

        CustomTabActivity resultActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.CREATED,
                        () -> {
                            mChromeTabbedActivityTestRule
                                    .getActivity()
                                    .startActivityForResult(intent, 0);
                        });

        rotateCustomTabActivity(resultActivity, Layout.Orientation.PORTRAIT);

        DisplayMetrics displayMetrics = resultActivity.getResources().getDisplayMetrics();
        int devicePortraitWidthDp = (int) (displayMetrics.widthPixels / displayMetrics.density);

        assertThat(resultActivity.getRootUiCoordinatorForTesting())
                .isInstanceOf(BaseCustomTabRootUiCoordinator.class);

        BaseCustomTabRootUiCoordinator coordinator =
                (BaseCustomTabRootUiCoordinator) resultActivity.getRootUiCoordinatorForTesting();
        assertThat(coordinator.getCustomTabSizeStrategyForTesting())
                .isInstanceOf(PartialCustomTabDisplayManager.class);

        PartialCustomTabDisplayManager displayManager =
                (PartialCustomTabDisplayManager) coordinator.getCustomTabSizeStrategyForTesting();

        assertSideSheetOrBottomSheet(displayManager, devicePortraitWidthDp);

        Drawable windowBackground = resultActivity.getWindow().getDecorView().getBackground();
        int windowBackgroundColor = ((ColorDrawable) windowBackground).getColor();
        boolean isTranslucent = Color.alpha(windowBackgroundColor) < 255;
        assertTrue(isTranslucent);
    }

    private void doOpaqueOriginTest(boolean prefetch) throws Exception {
        TestWebServer webServer = TestWebServer.start();
        String url = webServer.setResponse("/ok.html", "<html>ok</html>", null);
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        connection.newSession(token.getToken());

        if (prefetch) {
            setCanUseHiddenTabForSession(token, true);
            Assert.assertTrue(
                    connection.mayLaunchUrl(token.getToken(), Uri.parse(url), null, null));
            CustomTabsTestUtils.ensureCompletedSpeculationForUrl(url);
        } else {
            mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        }
        String actualHeader = webServer.getLastRequest("/ok.html").headerValue("Sec-Fetch-Site");
        assertEquals("cross-site", actualHeader);
        webServer.shutdown();
    }

    @Test
    @LargeTest
    public void testOpaqueOriginFromPrefetch_Enabled() throws Exception {
        doOpaqueOriginTest(true);
    }

    @Test
    @LargeTest
    public void testOpaqueOriginFromIntent_Enabled() throws Exception {
        doOpaqueOriginTest(false);
    }

    /** Asserts that the Overlay Panel is set to allow or not allow ever hiding the Toolbar. */
    private void assertOverlayPanelCanHideAndroidBrowserControls(boolean canEverHide) {
        // Wait for CS to get initialized.
        CriteriaHelper.pollUiThread(
                () -> getActivity().getContextualSearchManagerForTesting() != null);

        // The toolbar cannot go away for Partial Height Custom Tabs, but can for full height ones.
        CriteriaHelper.pollUiThread(
                () ->
                        getActivity()
                                        .getContextualSearchManagerForTesting()
                                        .getCanHideAndroidBrowserControls()
                                == canEverHide);
    }

    private void verifyHistoryAfterHiddenTab(boolean speculationWasAHit) throws Exception {
        String speculationUrl = mTestPage;
        String navigationUrl = speculationWasAHit ? mTestPage : mTestPage2;
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, navigationUrl);
        var token = SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        connection.newSession(token.getToken());
        setCanUseHiddenTabForSession(token, true);

        Assert.assertTrue(
                connection.mayLaunchUrl(token.getToken(), Uri.parse(speculationUrl), null, null));
        CustomTabsTestUtils.ensureCompletedSpeculationForUrl(speculationUrl);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        Tab tab = getActivity().getActivityTab();
        Assert.assertFalse(tab.canGoBack());
        Assert.assertFalse(tab.canGoForward());

        List<HistoryItem> history = getHistory(tab);
        assertEquals(1, history.size());
        assertEquals(navigationUrl, history.get(0).getUrl().getSpec());
    }

    private void mayLaunchUrlWithoutWarmup(boolean useHiddenTab) {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        CustomTabsConnection connection = CustomTabsTestUtils.setUpConnection();
        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        var sessionHolder = SessionHolder.of(token);
        connection.newSession(token);
        Bundle extras = null;
        setCanUseHiddenTabForSession(sessionHolder, useHiddenTab);
        Assert.assertTrue(connection.mayLaunchUrl(token, Uri.parse(mTestPage), extras, null));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage));
        Tab tab = mCustomTabActivityTestRule.getActivity().getActivityTab();
        assertEquals(mTestPage, ChromeTabUtils.getUrlStringOnUiThread(tab));
    }

    private void checkPageLoadMetrics(boolean allowMetrics) throws TimeoutException {
        CustomTabsExtraCallbackHelper<Long> firstContentfulPaintCallback =
                new CustomTabsExtraCallbackHelper<>();
        CustomTabsExtraCallbackHelper<Long> largestContentfulPaintCallback =
                new CustomTabsExtraCallbackHelper<>();
        CustomTabsExtraCallbackHelper<Long> loadEventStartCallback =
                new CustomTabsExtraCallbackHelper<>();
        CustomTabsExtraCallbackHelper<Float> layoutShiftScoreCallback =
                new CustomTabsExtraCallbackHelper<>();
        CustomTabsExtraCallbackHelper<Boolean> sawNetworkQualityEstimatesCallback =
                new CustomTabsExtraCallbackHelper<>();

        final AtomicReference<Long> activityStartTimeMs = new AtomicReference<>(-1L);

        CustomTabsCallback cb =
                new CustomTabsCallback() {
                    @Override
                    public void extraCallback(String callbackName, Bundle args) {
                        if (callbackName.equals(CustomTabsConnection.ON_WARMUP_COMPLETED)) return;

                        // Check if the callback name is either the Bottom Bar Scroll, or Page Load
                        // Metrics.
                        // See https://crbug.com/41459067 for why it might be either.
                        if (!CustomTabsConnection.BOTTOM_BAR_SCROLL_STATE_CALLBACK.equals(
                                callbackName)) {
                            assertEquals(
                                    CustomTabsConnection.PAGE_LOAD_METRICS_CALLBACK, callbackName);
                        }
                        if (-1 != args.getLong(PageLoadMetrics.EFFECTIVE_CONNECTION_TYPE, -1)) {
                            sawNetworkQualityEstimatesCallback.notifyCalled(true);
                        }

                        float layoutShiftScoreValue =
                                args.getFloat(PageLoadMetrics.LAYOUT_SHIFT_SCORE, -1f);
                        if (layoutShiftScoreValue >= 0f) {
                            layoutShiftScoreCallback.notifyCalled(layoutShiftScoreValue);
                        }

                        long navigationStart = args.getLong(PageLoadMetrics.NAVIGATION_START, -1);
                        if (navigationStart == -1) {
                            // Untested metric callback.
                            return;
                        }
                        long current = SystemClock.uptimeMillis();
                        Assert.assertTrue(navigationStart <= current);
                        Assert.assertTrue(navigationStart >= activityStartTimeMs.get());

                        long firstContentfulPaint =
                                args.getLong(PageLoadMetrics.FIRST_CONTENTFUL_PAINT, -1);
                        if (firstContentfulPaint > 0) {
                            Assert.assertTrue(firstContentfulPaint <= (current - navigationStart));
                            firstContentfulPaintCallback.notifyCalled(firstContentfulPaint);
                        }

                        long largestContentfulPaint =
                                args.getLong(PageLoadMetrics.LARGEST_CONTENTFUL_PAINT, -1);
                        if (largestContentfulPaint > 0) {
                            Assert.assertTrue(
                                    largestContentfulPaint <= (current - navigationStart));
                            largestContentfulPaintCallback.notifyCalled(largestContentfulPaint);
                        }

                        long loadEventStart = args.getLong(PageLoadMetrics.LOAD_EVENT_START, -1);
                        if (loadEventStart > 0) {
                            Assert.assertTrue(loadEventStart <= (current - navigationStart));
                            loadEventStartCallback.notifyCalled(loadEventStart);
                        }
                    }
                };

        CustomTabsSession session = CustomTabsTestUtils.bindWithCallback(cb).session;
        Intent intent = new CustomTabsIntent.Builder(session).build().intent;

        if (allowMetrics) {
            var token = SessionHolder.getSessionHolderFromIntent(intent);
            CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
            connection.mClientManager.setShouldGetPageLoadMetricsForSession(token, true);
        }

        intent.setData(Uri.parse(mTestPage));
        intent.setComponent(
                new ComponentName(
                        ApplicationProvider.getApplicationContext(), ChromeLauncherActivity.class));
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        activityStartTimeMs.set(SystemClock.uptimeMillis());
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        if (allowMetrics) {
            firstContentfulPaintCallback.waitForCallback(0);
            loadEventStartCallback.waitForCallback(0);
            sawNetworkQualityEstimatesCallback.waitForCallback(0);

            assertTrue(firstContentfulPaintCallback.getValue() > 0);
            assertTrue(firstContentfulPaintCallback.getValue() > 0);
            assertTrue(sawNetworkQualityEstimatesCallback.getValue());
        } else {
            try {
                firstContentfulPaintCallback.waitForCallback(0);
                assertTrue(firstContentfulPaintCallback.getValue() > 0);
            } catch (TimeoutException e) {
                // Expected.
            }
            assertEquals(0, firstContentfulPaintCallback.getCallCount());

            try {
                largestContentfulPaintCallback.waitForCallback(0);
                assertTrue(largestContentfulPaintCallback.getValue() > 0);
            } catch (TimeoutException e) {
                // Expected.
            }

            assertEquals(0, largestContentfulPaintCallback.getCallCount());
        }

        // Navigate to a new page, as metrics like LCP are only reported at the end of the page load
        // lifetime.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
                    activity.getCustomTabActivityNavigationController()
                            .navigate(new LoadUrlParams("about:blank"), intent);
                });

        if (allowMetrics) {
            largestContentfulPaintCallback.waitForCallback(0, 1, 15, TimeUnit.SECONDS);
            assertTrue((long) largestContentfulPaintCallback.getValue() > 0);

            layoutShiftScoreCallback.waitForCallback(0);
            assertNotNull(layoutShiftScoreCallback.getValue());
        }
    }

    private SessionHolder warmUpAndLaunchUrlWithSession(Intent intentWithSession) throws Exception {
        CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        var token =
                SessionHolder.of(
                        CustomTabsSessionToken.getSessionTokenFromIntent(intentWithSession));
        connection.newSession(token.getToken());
        intentWithSession.setData(Uri.parse(mTestPage));
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intentWithSession);
        return token;
    }

    private boolean handleIntentAndWaitForPageLoad(Tab tab, Intent intent) throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onPageLoadFinished(Tab t, GURL url) {
                        t.removeObserver(this);
                        helper.notifyCalled();
                    }
                };
        boolean handled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            tab.addObserver(observer);
                            if (SessionDataHolder.getInstance().handleIntent(intent)) return true;
                            tab.removeObserver(observer);
                            return false;
                        });
        if (handled) helper.waitForCallback(0);
        return handled;
    }

    private SessionHolder warmUpAndLaunchUrlWithSession() throws Exception {
        return warmUpAndLaunchUrlWithSession(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(), mTestPage));
    }

    private Activity startBlankUiTestActivity() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent emptyIntent = new Intent(context, BlankUiTestActivity.class);
        emptyIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return getInstrumentation().startActivitySync(emptyIntent);
    }

    private static String getElementInnerHtml(Tab tab, String elementId) {
        if (tab.getWebContents() == null) {
            throw new CriteriaNotSatisfiedException("WebContents is null");
        }
        try {
            String js =
                    "(function () { return document.getElementById(\""
                            + elementId
                            + "\").innerHTML; })()";
            String jsonText =
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(tab.getWebContents(), js);
            return jsonText.equalsIgnoreCase("null") ? "" : jsonText;
        } catch (TimeoutException e) {
            throw new CriteriaNotSatisfiedException(e);
        }
    }

    private static class ElementContentCriteria implements Runnable {
        private final Tab mTab;
        private final String mElementId;
        private final String mExpected;

        public ElementContentCriteria(Tab tab, String elementId, String expected) {
            mTab = tab;
            mElementId = elementId;
            mExpected = "\"" + expected + "\"";
        }

        @Override
        public void run() {
            Criteria.checkThat(
                    "Page element is not as expected.",
                    getElementInnerHtml(mTab, mElementId),
                    is(mExpected));
        }
    }

    private static List<HistoryItem> getHistory(Tab tab) throws TimeoutException {
        final TestBrowsingHistoryObserver historyObserver = new TestBrowsingHistoryObserver();
        BrowsingHistoryBridge historyService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile profile = Profile.fromWebContents(tab.getWebContents());
                            BrowsingHistoryBridge service = new BrowsingHistoryBridge(profile);
                            service.setObserver(historyObserver);
                            String historyQueryFilter = "";
                            service.queryHistory(historyQueryFilter);
                            return service;
                        });
        try {
            historyObserver.getQueryCallback().waitForCallback(0);
            return historyObserver.getHistoryQueryResults();
        } finally {
            ThreadUtils.runOnUiThreadBlocking(historyService::destroy);
        }
    }

    private void assertLastLaunchedClientAppRecorded(
            String histogramSuffix,
            String clientPackage,
            String url,
            int taskId,
            boolean umaRecorded) {
        String histogramName =
                "CustomTabs.RetainableSessionsV2.TimeBetweenLaunch" + histogramSuffix;

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PrefService prefs = getOriginalProfilePrefs(getActivity());
                    Assert.assertEquals(
                            "Client package name in prefs is different.",
                            clientPackage,
                            prefs.getString(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE));
                    Assert.assertEquals(
                            "Url in prefs is different.",
                            url,
                            prefs.getString(Pref.CUSTOM_TABS_LAST_URL));
                    Assert.assertEquals(
                            "Task id in prefs is different.",
                            taskId,
                            prefs.getInteger(Pref.CUSTOM_TABS_LAST_TASK_ID));
                });
        Assert.assertEquals(
                String.format("<%s> not recorded correctly.", histogramName),
                umaRecorded ? 1 : 0,
                RecordHistogram.getHistogramTotalCountForTesting(histogramName));
    }

    /** Returns the prefs of the regular profile used by the given Custom Tab activity. */
    private static PrefService getOriginalProfilePrefs(CustomTabActivity activity) {
        return UserPrefs.get(activity.getProfileProviderSupplier().get().getOriginalProfile());
    }

    @Test
    @SmallTest
    public void testAppMenuDoesNotShowReadAloud() {
        // TODO(b/292134067): Update when Read Aloud supports Custom Tabs.
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(createMinimalCustomTabIntent());
        openAppMenuAndAssertMenuShown();
        Assert.assertNull(
                mCustomTabActivityTestRule.getActivity().findViewById(R.id.readaloud_menu_id));
    }

    @Test
    @SmallTest
    public void testBackPressNavigationFailure() {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        mCustomTabActivityTestRule
                .startCustomTabActivityWithIntent(intent)
                .loadPageProgrammatically(mTestPage2);

        BackPressHandler navigationHandler =
                getActivity()
                        .getBackPressManagerForTesting()
                        .getHandlersForTesting()[BackPressHandler.Type.TAB_HISTORY];
        SettableNonNullObservableSupplier<Boolean> handleBackPressChangedSupplier =
                (SettableNonNullObservableSupplier<Boolean>)
                        navigationHandler.getHandleBackPressChangedSupplier();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    handleBackPressChangedSupplier.set(false);
                    try {
                        getActivity().getOnBackPressedDispatcher().onBackPressed();
                    } catch (AssertionError ignored) {
                        if (!ignored.getMessage().contains("-1")) throw ignored;
                    }
                });

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(
                            "Tab should not be navigated when tab handler fails without recover",
                            ChromeTabUtils.getUrlStringOnUiThread(getActivity().getActivityTab()),
                            is(mTestPage2));
                });
    }

    @Test
    @SmallTest
    public void
            testBackPressManagerAddsSystemNavigationObserver_WhenPredictiveBackGestureIsSupported() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        ObserverList<OnSystemNavigationObserver> onSystemNavigationObservers =
                getActivity().getBackPressManagerForTesting().getObserverListForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            onSystemNavigationObservers.hasObserver(
                                    getActivity().getCustomTabActivityNavigationController()));
                });
    }

    @Test
    @SmallTest
    public void disableShareEntriesForAutomotive() {
        mAutomotiveRule.setIsAutomotive(true);
        Intent intent = createMinimalCustomTabIntent();
        CustomTabsIntentTestUtils.setShareState(intent, SHARE_STATE_ON);
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        Activity activity = mCustomTabActivityTestRule.getActivity();
        ViewGroup buttons = activity.findViewById(R.id.action_buttons);
        Assert.assertEquals(
                "No action buttons should be added.",
                0,
                CustomTabToolbar.getCustomActionButtonCountForTesting(buttons));

        openAppMenuAndAssertMenuShown();
        Assert.assertNull(
                "Share option should be hidden.", activity.findViewById(R.id.share_menu_id));
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.R)
    public void titleAndUrlActionTest() throws ExecutionException {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(createMinimalCustomTabIntent());

        var titleBar =
                mCustomTabActivityTestRule.getActivity().findViewById(R.id.title_url_container);
        Assert.assertTrue(
                "Title bar should have a click listener.", titleBar.hasOnClickListeners());
        Assert.assertTrue(
                "Title bar should have a long press listener.", titleBar.hasOnLongClickListeners());

        var title = mCustomTabActivityTestRule.getActivity().findViewById(R.id.title_bar);
        Assert.assertNotNull(
                "Title should have an accessibility delegate.", title.getAccessibilityDelegate());

        var url = mCustomTabActivityTestRule.getActivity().findViewById(R.id.url_bar);
        Assert.assertNotNull(
                "Url bar should have an accessibility delegate.", url.getAccessibilityDelegate());

        assertNull(
                "Page info hasn't been shown, so PageInfoController should be null.",
                PageInfoController.getLastPageInfoController());
        ThreadUtils.runOnUiThreadBlocking(() -> titleBar.performClick());
        assertNotNull(
                "Page info should have been shown.",
                PageInfoController.getLastPageInfoController());
    }

    @Test
    @MediumTest
    public void testTabReparentedOnDensityChange() {
        // Start the initial activity and get its tab.
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(createMinimalCustomTabIntent());
        CustomTabActivity initialActivity = mCustomTabActivityTestRule.getActivity();
        Tab tab1 = initialActivity.getActivityTab();
        Assert.assertNotNull("Initial tab should not be null", tab1);

        // Trigger the recreation via onConfigurationChanged and wait for the new activity instance
        // to be resumed.
        Configuration currentConfig = initialActivity.getResources().getConfiguration();
        Configuration newConfig = new Configuration(currentConfig);
        newConfig.densityDpi += 20;

        CustomTabActivity recreatedActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.RESUMED,
                        () -> initialActivity.onConfigurationChanged(newConfig));
        mCustomTabActivityTestRule.setActivity(recreatedActivity);

        // Wait for the old activity to be destroyed.
        ApplicationTestUtils.waitForActivityState(initialActivity, Stage.DESTROYED);

        // Verify that the tab was re-parented.
        Tab tab2 = recreatedActivity.getActivityTab();
        Assert.assertNotNull("Tab in new activity should not be null", tab2);
        Assert.assertSame("Tab should be the same instance after recreation", tab1, tab2);
    }

    private void rotateCustomTabActivity(CustomTabActivity activity, int orientation) {
        ActivityTestUtils.rotateActivityToOrientation(activity, orientation);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getResources().getConfiguration().orientation,
                            is(orientation));
                });
    }

    private void assertSideSheetOrBottomSheet(
            PartialCustomTabDisplayManager displayManager, int deviceWidthDp) {
        if (deviceWidthDp >= 600) {
            assertEquals(
                    "Incorrect strategy type",
                    PartialCustomTabBaseStrategy.PartialCustomTabType.SIDE_SHEET,
                    displayManager.getActiveStrategyType());
        } else {
            assertEquals(
                    "Incorrect strategy type",
                    PartialCustomTabBaseStrategy.PartialCustomTabType.BOTTOM_SHEET,
                    displayManager.getActiveStrategyType());
        }
    }

    @Test
    @MediumTest
    public void testDisableLoadDrops() {
        Intent intent = createMinimalCustomTabIntent();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        var tab = getActivity().getActivityTab();
        assertFalse(tab.getWebContents().getCanAcceptLoadDropsForTesting());
    }

    @Test
    @SmallTest
    public void testAcceleratorManagerInitialized() {
        Intent intent = createMinimalCustomTabIntent();
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);
        CustomTabActivity activity = mCustomTabActivityTestRule.getActivity();
        var manager =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> AcceleratorManager.fromForTesting(activity.getWindowAndroid()));
        assertNotNull("AcceleratorManager should be initialized for CustomTabActivity", manager);
    }

    @Test
    @MediumTest
    public void testActivityRecreation() {
        SystemNightModeMonitor systemNightModeMonitor = Mockito.mock(SystemNightModeMonitor.class);
        ArgumentCaptor<SystemNightModeMonitor.Observer> observerCaptor =
                ArgumentCaptor.forClass(SystemNightModeMonitor.Observer.class);
        Mockito.doNothing().when(systemNightModeMonitor).addObserver(observerCaptor.capture());
        doReturn(false).when(systemNightModeMonitor).isSystemNightModeOn();
        ThreadUtils.runOnUiThreadBlocking(
                () -> SystemNightModeMonitor.setInstanceForTesting(systemNightModeMonitor));

        CustomTabColorSchemeParams lightParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(Color.RED).build();
        CustomTabColorSchemeParams darkParams =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(Color.BLUE).build();
        Intent intent =
                CustomTabsIntentTestUtils.createCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        mTestPage,
                        /* launchAsNewTask= */ true,
                        builder -> {
                            builder.setShowTitle(true)
                                    .setColorScheme(CustomTabsIntent.COLOR_SCHEME_SYSTEM)
                                    .setColorSchemeParams(
                                            CustomTabsIntent.COLOR_SCHEME_LIGHT, lightParams)
                                    .setColorSchemeParams(
                                            CustomTabsIntent.COLOR_SCHEME_DARK, darkParams);
                        });
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        CustomTabActivity initialActivity = getActivity();
        int initialTabId = initialActivity.getActivityTab().getId();
        BrowserServicesIntentDataProvider initialDataProvider =
                initialActivity.getIntentDataProvider();
        SessionHolder initialSession = initialDataProvider.getSession();
        assertNotNull(initialSession);
        assertFalse(initialActivity.getCustomTabNightModeStateController().isInNightMode());
        assertEquals(Color.RED, initialDataProvider.getColorProvider().getToolbarColor());

        doReturn(true).when(systemNightModeMonitor).isSystemNightModeOn();
        CustomTabActivity recreatedActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        CustomTabActivity.class,
                        Stage.RESUMED,
                        () -> {
                            for (SystemNightModeMonitor.Observer observer :
                                    observerCaptor.getAllValues()) {
                                observer.onSystemNightModeChanged();
                            }
                        });
        mCustomTabActivityTestRule.setActivity(recreatedActivity);
        mCustomTabActivityTestRule.waitForActivityNativeInitializationComplete();

        BrowserServicesIntentDataProvider dataProvider = recreatedActivity.getIntentDataProvider();
        assertNotNull(dataProvider);
        assertEquals(ActivityType.CUSTOM_TAB, dataProvider.getActivityType());
        assertEquals(CustomTabsUiType.DEFAULT, dataProvider.getUiType());
        assertEquals(CustomTabProfileType.REGULAR, dataProvider.getCustomTabMode());
        assertFalse(dataProvider.isOffTheRecord());
        assertEquals(CustomTabsIntent.SHOW_PAGE_TITLE, dataProvider.getTitleVisibilityState());
        assertEquals(initialSession, dataProvider.getSession());
        assertTrue(recreatedActivity.getCustomTabNightModeStateController().isInNightMode());
        assertEquals(Color.BLUE, dataProvider.getColorProvider().getToolbarColor());
        assertEquals(initialTabId, recreatedActivity.getActivityTab().getId());
        assertEquals(
                mTestPage,
                ChromeTabUtils.getUrlStringOnUiThread(recreatedActivity.getActivityTab()));
        waitForView(withId(R.id.toolbar))
                .check(
                        (view, e) -> {
                            ColorDrawable toolbarBg = (ColorDrawable) view.getBackground();
                            assertEquals(Color.BLUE, toolbarBg.getColor());
                        });
        waitForView(withId(R.id.title_bar));
    }

    private static void assertPartialCustomTabViewHierarchy(CompositorViewHolder cvh) {
        ViewParent parent = cvh.getParent();
        assertTrue(
                "CoordinatorLayoutForPointer should be the parent of CompositorViewHolder",
                parent instanceof CoordinatorLayoutForPointer);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            parent = parent.getParent();
            assertTrue(
                    "FrameLayout should be the parent of CoordinatorLayoutForPointer",
                    parent instanceof FrameLayout);
        }
        parent = parent.getParent();
        assertTrue(
                "ContentFrameLayout should be the parent of"
                        + (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                                ? " FrameLayout"
                                : " CoordinatorLayoutForPointer"),
                parent instanceof ContentFrameLayout);
    }
}
