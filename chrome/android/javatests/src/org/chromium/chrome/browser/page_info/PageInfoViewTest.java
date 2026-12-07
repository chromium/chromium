// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.Visibility.GONE;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.hasSibling;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withEffectiveVisibility;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.containsString;
import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.components.content_settings.PrefNames.COOKIE_CONTROLS_MODE;
import static org.chromium.components.content_settings.PrefNames.IN_CONTEXT_COOKIE_CONTROLS_OPENED;
import static org.chromium.components.permissions.PermissionUtil.getGeolocationType;
import static org.chromium.ui.test.util.ViewUtils.hasBackgroundColor;
import static org.chromium.ui.test.util.ViewUtils.onViewWaiting;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.text.format.DateUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.espresso.Root;
import androidx.test.filters.MediumTest;

import org.hamcrest.Description;
import org.hamcrest.Matcher;
import org.hamcrest.TypeSafeMatcher;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.FederatedIdentityTestUtils;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.history.HistoryContentManager;
import org.chromium.chrome.browser.history.StubbedHistoryProvider;
import org.chromium.chrome.browser.notifications.channels.SiteChannelsManager;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.privacy_sandbox.FakePrivacySandboxBridge;
import org.chromium.chrome.browser.privacy_sandbox.PrivacySandboxBridgeJni;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.safe_browsing.SafeBrowsingSuspiciousSiteDialogBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.components.browser_ui.site_settings.ContentSettingException;
import org.chromium.components.browser_ui.site_settings.GeolocationSetting;
import org.chromium.components.browser_ui.site_settings.RwsCookieInfo;
import org.chromium.components.browser_ui.site_settings.Website;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.browser_ui.util.date.CalendarUtils;
import org.chromium.components.browser_ui.util.date.StringUtils;
import org.chromium.components.browser_ui.widget.FadingEdgeScrollView;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.content_settings.CookieControlsMode;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.location.LocationUtils;
import org.chromium.components.page_info.PageInfoContainer;
import org.chromium.components.page_info.PageInfoController;
import org.chromium.components.page_info.PageInfoCookiesController;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.components.permissions.PermissionsAndroidFeatureMap;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.GURLUtils;
import org.chromium.net.test.EmbeddedTestServerRule;
import org.chromium.net.test.ServerCertificate;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.url.GURL;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.Iterator;
import java.util.List;
import java.util.Random;
import java.util.concurrent.TimeoutException;
import java.util.function.Supplier;

/**
 * Tests for PageInfoView. Uses pixel tests to ensure the UI handles different configurations
 * correctly.
 */
// TODO(crbug.com/344672095): Failing when batched, batch this again.
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_STARTUP_PROMOS,
    ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1"
})
public class PageInfoViewTest {
    private static final String sSimpleHtml = "/chrome/test/data/android/simple.html";
    private static final String sSiteDataHtml = "/content/test/data/browsing_data/site_data.html";

    private static final String[] sCookieDataTypes = {
        "Cookie", "LocalStorage", "ServiceWorker", "CacheStorage", "IndexedDb", "FileSystem"
    };

    // June 4, 2021 12:00:00 GMT+00:00
    private static final long TIMESTAMP_JUNE_4 = 1622808000000L;
    // April 4, 2021 12:00:00 GMT+00:00
    private static final long TIMESTAMPE_APRIL_4 = 1617537600000L;

    /**
     * Parameter provider for testing the different timestamps for the history section's "last
     * visited" text.
     */
    public static class HistorySummaryTestParams implements ParameterProvider {
        @Override
        public Iterable<ParameterSet> getParameters() {
            Resources res = ApplicationProvider.getApplicationContext().getResources();
            Random random = new Random();
            long timestamp;

            List<ParameterSet> parameters = new ArrayList<>();
            // ParameterSet = {timestamp, string}
            timestamp = CalendarUtils.getStartOfDay(TIMESTAMP_JUNE_4).getTime().getTime();
            parameters.add(
                    new ParameterSet()
                            .value(
                                    timestamp,
                                    res.getString(R.string.page_info_history_last_visit_today))
                            .name("Today"));
            timestamp = TIMESTAMP_JUNE_4 - 1 * DateUtils.DAY_IN_MILLIS;
            parameters.add(
                    new ParameterSet()
                            .value(
                                    timestamp,
                                    res.getString(R.string.page_info_history_last_visit_yesterday))
                            .name("Yesterday"));
            int offset = random.nextInt(6) + 2;
            timestamp = TIMESTAMP_JUNE_4 - offset * DateUtils.DAY_IN_MILLIS;
            parameters.add(
                    new ParameterSet()
                            .value(
                                    timestamp,
                                    res.getString(
                                            R.string.page_info_history_last_visit_days, offset))
                            .name("XDaysAgo"));
            parameters.add(
                    new ParameterSet()
                            .value(
                                    TIMESTAMPE_APRIL_4,
                                    res.getString(
                                            R.string.page_info_history_last_visit_date,
                                            StringUtils.dateToHeaderString(
                                                    new Date(TIMESTAMPE_APRIL_4))))
                            .name("ExactDay"));
            return parameters;
        }
    }

    private FakePrivacySandboxBridge mFakePrivacySandboxBridge;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule public EmbeddedTestServerRule mTestServerRule = new EmbeddedTestServerRule();

    @Rule
    public RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(11)
                    .setDescription("Ligatures and contextual alternates disabled in UI text")
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_BUBBLES_PAGE_INFO)
                    .build();

    private boolean mIsSystemLocationSettingEnabled = true;

    private class TestLocationUtils extends LocationUtils {
        @Override
        public boolean isSystemLocationSettingEnabled() {
            return mIsSystemLocationSettingEnabled;
        }
    }

    private void loadUrlAndOpenPageInfo(String url) {
        loadUrlAndOpenPageInfoWithPermission(url, PageInfoController.NO_HIGHLIGHTED_PERMISSION);
    }

    private void loadUrlAndOpenPageInfoWithPermission(
            String url, @ContentSettingsType.EnumType int highlightedPermission) {
        mActivityTestRule.loadUrl(url);
        openPageInfo(highlightedPermission);
    }

    private void openPageInfo(@ContentSettingsType.EnumType int highlightedPermission) {
        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = mActivityTestRule.getActivityTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    new ChromePageInfo(
                                    activity.getModalDialogManagerSupplier(),
                                    null,
                                    PageInfoController.OpenedFromSource.TOOLBAR,
                                    null,
                                    null,
                                    null)
                            .show(
                                    tab,
                                    ChromePageInfoHighlight.highlightPermission(
                                            highlightedPermission));
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_url_wrapper), isDisplayed()),
                ViewElement.newOptions().inDialog().allowDisabled().build());
    }

    private static class TestChromePageInfoControllerDelegate
            extends ChromePageInfoControllerDelegate {
        private Callback<Drawable> mFaviconCallback;

        public TestChromePageInfoControllerDelegate(
                Context context,
                WebContents webContents,
                Supplier<ModalDialogManager> modalDialogManagerSupplier,
                OfflinePageUtils.TabOfflinePageLoadUrlDelegate offlinePageLoadUrlDelegate) {
            super(
                    context,
                    webContents,
                    modalDialogManagerSupplier,
                    offlinePageLoadUrlDelegate,
                    /* storeInfoActionHandlerSupplier= */ null,
                    /* ephemeralTabCoordinatorSupplier= */ null,
                    ChromePageInfoHighlight.noHighlight(),
                    /* tabCreator= */ null,
                    /* packageName= */ null);
        }

        @Override
        public void getFavicon(GURL url, Callback<Drawable> callback) {
            mFaviconCallback = callback;
        }

        public Callback<Drawable> getCapturedFaviconCallback() {
            return mFaviconCallback;
        }
    }

    private TestChromePageInfoControllerDelegate loadUrlAndOpenPageInfoWithCustomDelegate(
            String url) {
        mActivityTestRule.loadUrl(url);
        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = mActivityTestRule.getActivityTab();
        WebContents webContents = tab.getWebContents();
        TestChromePageInfoControllerDelegate[] delegateHolder =
                new TestChromePageInfoControllerDelegate[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestChromePageInfoControllerDelegate delegate =
                            new TestChromePageInfoControllerDelegate(
                                    activity,
                                    webContents,
                                    activity.getModalDialogManagerSupplier(),
                                    new OfflinePageUtils.TabOfflinePageLoadUrlDelegate(tab));
                    delegateHolder[0] = delegate;
                    PageInfoController.show(
                            activity,
                            webContents,
                            null,
                            PageInfoController.OpenedFromSource.TOOLBAR,
                            delegate,
                            ChromePageInfoHighlight.noHighlight(),
                            Gravity.TOP);
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_url_wrapper), isDisplayed()),
                ViewElement.newOptions().inDialog().allowDisabled().build());
        return delegateHolder[0];
    }

    private View getPageInfoView() {
        PageInfoController controller = PageInfoController.getLastPageInfoController();
        assertNotNull(controller);
        View view = controller.getPageInfoView();
        assertNotNull(view);
        return view;
    }

    private void waitForPageChangeFinished() {
        CriteriaHelper.pollUiThread(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    if (controller == null) return false;
                    PageInfoContainer container = (PageInfoContainer) controller.getPageInfoView();
                    return !container.isPageChangeInProgress() && !container.isLayoutRequested();
                });
        RecyclerView recyclerView = getPageInfoView().findViewById(R.id.recycler_view);
        if (recyclerView == null) {
            recyclerView = getPageInfoView().findViewById(R.id.history_page_recycler_view);
        }
        if (recyclerView != null) {
            // Subpages populate their RecyclerView asynchronously after the transition animation,
            // which grows the Gravity.CENTER dialog and shifts its top coordinate upward.
            RecyclerViewTestUtils.waitForView(recyclerView, 0);
            RecyclerViewTestUtils.waitForFrameCommitted(recyclerView);
        }
    }

    private RwsCookieInfo getRwsCookieInfo(String url) {
        Website rwsOwnerWebsite =
                new Website(
                        WebsiteAddress.create(
                                mTestServerRule.getServer().getURLWithHostName(url, "/")),
                        null);
        Website rwsMemberWebsite =
                new Website(
                        WebsiteAddress.create(
                                mTestServerRule
                                        .getServer()
                                        .getURLWithHostName(("prefix." + url), "/")),
                        null);
        RwsCookieInfo rwsInfo =
                new RwsCookieInfo(
                        rwsOwnerWebsite.getAddress().getDomainAndRegistry(),
                        List.of(rwsOwnerWebsite, rwsMemberWebsite));
        rwsOwnerWebsite.setRwsCookieInfo(rwsInfo);
        rwsMemberWebsite.setRwsCookieInfo(rwsInfo);
        return rwsInfo;
    }

    private PageInfoCookiesController getCookiesController() {
        PageInfoController controller = PageInfoController.getLastPageInfoController();
        assertNotNull(controller);
        return controller.getCookiesController();
    }

    private void setRwsInfo(String url) {
        getCookiesController().setRwsInfoForTesting(getRwsCookieInfo(url).getMembers());
    }

    private void setThirdPartyCookieBlocking(@CookieControlsMode int value) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(ProfileManager.getLastUsedRegularProfile())
                            .setInteger(COOKIE_CONTROLS_MODE, value);
                });
    }

    private String runJavascriptAsync(String type) throws TimeoutException {
        return JavaScriptUtils.runJavascriptWithAsyncResult(
                mActivityTestRule.getWebContents(), type);
    }

    private void expectHasCookies(boolean hasData) throws TimeoutException {
        for (String type : sCookieDataTypes) {
            assertEquals(hasData ? "true" : "false", runJavascriptAsync("has" + type + "Async()"));
        }
    }

    private void createCookies() throws TimeoutException {
        for (String type : sCookieDataTypes) {
            runJavascriptAsync("set" + type + "Async()");
        }
    }

    private void addSomePermissions(String urlString) {
        GURL url = new GURL(urlString);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (PermissionsAndroidFeatureMap.isEnabled(
                            PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)) {
                        WebsitePreferenceBridgeJni.get()
                                .setGeolocationSettingForOrigin(
                                        ProfileManager.getLastUsedRegularProfile(),
                                        ContentSettingsType.GEOLOCATION_WITH_OPTIONS,
                                        urlString,
                                        urlString,
                                        ContentSetting.ALLOW,
                                        ContentSetting.ALLOW);
                    } else {
                        WebsitePreferenceBridge.setContentSettingDefaultScope(
                                ProfileManager.getLastUsedRegularProfile(),
                                ContentSettingsType.GEOLOCATION,
                                url,
                                url,
                                ContentSetting.ALLOW);
                    }
                    WebsitePreferenceBridge.setContentSettingDefaultScope(
                            ProfileManager.getLastUsedRegularProfile(),
                            ContentSettingsType.NOTIFICATIONS,
                            url,
                            url,
                            ContentSetting.BLOCK);
                });
    }

    private void expectHasPermissions(String url, boolean hasPermissions) {
        // The default value for these types is ask.
        @ContentSetting
        int expectAllow = hasPermissions ? ContentSetting.ALLOW : ContentSetting.ASK;
        @ContentSetting
        int expectBlock = hasPermissions ? ContentSetting.BLOCK : ContentSetting.ASK;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            expectBlock,
                            WebsitePreferenceBridge.getContentSettingWithEmbargo(
                                    ProfileManager.getLastUsedRegularProfile(),
                                    ContentSettingsType.NOTIFICATIONS,
                                    url,
                                    url));
                    if (PermissionsAndroidFeatureMap.isEnabled(
                            PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)) {
                        assertEquals(
                                new GeolocationSetting(expectAllow, expectAllow),
                                WebsitePreferenceBridge.getGeolocationSettingForOrigin(
                                        ProfileManager.getLastUsedRegularProfile(), url, "*"));
                    } else {
                        assertEquals(
                                expectAllow,
                                WebsitePreferenceBridge.getContentSettingWithEmbargo(
                                        ProfileManager.getLastUsedRegularProfile(),
                                        ContentSettingsType.GEOLOCATION,
                                        url,
                                        "*"));
                    }
                });
    }

    private void addDefaultSettingPermissions(String urlString) {
        GURL url = new GURL(urlString);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingDefaultScope(
                            ProfileManager.getLastUsedRegularProfile(),
                            ContentSettingsType.MEDIASTREAM_MIC,
                            url,
                            url,
                            ContentSetting.DEFAULT);
                    WebsitePreferenceBridge.setContentSettingDefaultScope(
                            ProfileManager.getLastUsedRegularProfile(),
                            ContentSettingsType.MEDIASTREAM_CAMERA,
                            url,
                            url,
                            ContentSetting.ASK);
                });
    }

    private void clearPermissions() throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowsingDataBridge.getForProfile(ProfileManager.getLastUsedRegularProfile())
                            .clearBrowsingData(
                                    helper::notifyCalled,
                                    new int[] {BrowsingDataType.SITE_SETTINGS},
                                    TimePeriod.ALL_TIME);
                });
        helper.waitForCallback(0);
    }

    private List<ContentSettingException> getNonWildcardContentSettingExceptions(
            @ContentSettingsType.EnumType int type) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<ContentSettingException> exceptions = new ArrayList<>();
                    WebsitePreferenceBridgeJni.get()
                            .getContentSettingsExceptions(
                                    ProfileManager.getLastUsedRegularProfile(), type, exceptions);
                    Iterator<ContentSettingException> exceptionIt = exceptions.iterator();
                    while (exceptionIt.hasNext()) {
                        ContentSettingException exception = exceptionIt.next();
                        if (WebsitePreferenceBridge.SITE_WILDCARD.equals(
                                        exception.getPrimaryPattern())
                                && WebsitePreferenceBridge.SITE_WILDCARD.equals(
                                        exception.getSecondaryPattern())) {
                            exceptionIt.remove();
                        }
                    }
                    return exceptions;
                });
    }

    private void addSomeHistoryEntries() {
        StubbedHistoryProvider historyProvider = new StubbedHistoryProvider();
        // Need to always have the same dates for render tests.
        historyProvider.addItem(StubbedHistoryProvider.createHistoryItem(1, TIMESTAMPE_APRIL_4));
        historyProvider.addItem(StubbedHistoryProvider.createHistoryItem(1, TIMESTAMP_JUNE_4));
        HistoryContentManager.setProviderForTests(historyProvider);
        PageInfoHistoryController.setProviderForTests(historyProvider);
    }

    @Before
    public void setUp() throws InterruptedException {
        // Some test devices have geolocation disabled. Override LocationUtils for a
        // stable result.
        LocationUtils.setFactory(TestLocationUtils::new);

        // Choose a fixed, "random" port to create stable screenshots.
        mTestServerRule.setServerPort(424242);
        mTestServerRule.setServerUsesHttps(true);

        mFakePrivacySandboxBridge = new FakePrivacySandboxBridge();
        PrivacySandboxBridgeJni.setInstanceForTesting(mFakePrivacySandboxBridge);
    }

    @After
    public void tearDown() throws TimeoutException {
        LocationUtils.setFactory(null);
        // Notification channels don't get cleaned up automatically.
        // TODO(crbug.com/41452182): Find a general solution to avoid leaking channels
        // between
        // tests.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SiteChannelsManager manager = SiteChannelsManager.getInstance();
                    manager.deleteAllSiteChannels();
                });

        setThirdPartyCookieBlocking(CookieControlsMode.INCOGNITO_ONLY);
        clearPermissions();
    }

    /** Tests that PageInfoController converts safe URLs to Unicode. */
    @Test
    @MediumTest
    @Feature({"PageInfoController"})
    public void testPageInfoUrl() {
        String testUrl =
                mTestServerRule.getServer().getURLWithHostName("xn--allestrungen-9ib.ch", "/");
        loadUrlAndOpenPageInfo(testUrl);
        onView(withText(allOf(containsString("allestörungen.ch"), not(containsString("https://")))))
                .check(matches(isDisplayed()));
        // Expand to full URL.
        onView(withId(R.id.page_info_url_wrapper)).perform(click());
        onView(withText(allOf(containsString("allestörungen.ch"), containsString("https://"))))
                .check(matches(isDisplayed()));
    }

    /** Tests PageInfo on an insecure website. */
    @Test
    @MediumTest
    public void testShowOnInsecureHttpWebsite() throws IOException {
        mTestServerRule.setServerUsesHttps(false);
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.VERIFY_QWACS)) {
            onViewWaiting(
                    allOf(withId(R.id.security_description_details), isDisplayed()),
                    ViewElement.allowDisabledOption());
        } else {
            onViewWaiting(
                    allOf(withId(R.id.page_info_connection_row), isDisplayed()),
                    ViewElement.allowDisabledOption());
        }
        onView(withText("Connection is not secure")).check(matches(isDisplayed()));
    }

    /** Tests PageInfo on a secure website. */
    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/591329764
    public void testShowOnSecureWebsite() throws IOException {
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onViewWaiting(
                allOf(withId(R.id.page_info_connection_row), isDisplayed()),
                ViewElement.allowDisabledOption());
        onViewWaiting(
                allOf(withText("Connection is secure"), isDisplayed()),
                ViewElement.allowDisabledOption());
    }

    /** Tests PageInfo on a suspicious website. */
    @Test
    @MediumTest
    public void testShowOnSuspiciousWebsite() throws IOException {
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.setSecurityDescription(
                            "Be careful on this site",
                            "Chrome has detected details that are common on sites associated"
                                    + " with phishing, malware, or scams. <link>Learn more</link>",
                            true);
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_back_to_safety_button), isDisplayed()),
                ViewElement.allowDisabledOption());
        onView(withId(R.id.page_info_mark_as_safe_button)).check(matches(isDisplayed()));
        onView(withText("Be careful on this site")).check(matches(isDisplayed()));
        onView(withText("Back to safety")).check(matches(isDisplayed()));
        onView(withText("Mark as safe")).check(matches(isDisplayed()));
    }

    /**
     * Tests that a delayed favicon callback does not overwrite the warning icon on suspicious
     * sites.
     */
    @Test
    @MediumTest
    public void testShowOnSuspiciousWebsiteFaviconNotOverwritten() throws IOException {
        TestChromePageInfoControllerDelegate delegate =
                loadUrlAndOpenPageInfoWithCustomDelegate(
                        mTestServerRule.getServer().getURL(sSimpleHtml));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.setSecurityDescription(
                            "Be careful on this site",
                            "Chrome has detected details that are common on sites associated"
                                    + " with phishing, malware, or scams. <link>Learn more</link>",
                            true);

                    Callback<Drawable> faviconCallback = delegate.getCapturedFaviconCallback();
                    assertNotNull(faviconCallback);

                    TextView truncatedUrlView =
                            controller.getPageInfoView().findViewById(R.id.page_info_truncated_url);
                    Drawable warningIcon = truncatedUrlView.getCompoundDrawablesRelative()[0];
                    assertNotNull(warningIcon);

                    Drawable fakeFavicon = new ColorDrawable(Color.RED);

                    // Simulate the internal favicon fetch callback resolving after
                    // setSecurityDescription has put PageInfo in the suspicious site warning state.
                    faviconCallback.onResult(fakeFavicon);

                    // The internal callback should return early without replacing the warning icon.
                    Drawable currentIcon = truncatedUrlView.getCompoundDrawablesRelative()[0];
                    assertEquals(warningIcon, currentIcon);
                    assertNotEquals(fakeFavicon, currentIcon);
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_back_to_safety_button), isDisplayed()),
                ViewElement.allowDisabledOption());
        onView(withId(R.id.page_info_mark_as_safe_button)).check(matches(isDisplayed()));
        onView(withText("Be careful on this site")).check(matches(isDisplayed()));
    }

    /** Tests clicking "Back to safety" button on suspicious site warning. */
    @Test
    @MediumTest
    public void testSuspiciousSiteBackToSafetyButtonClick() throws IOException {
        String safeUrl = mTestServerRule.getServer().getURL(sSimpleHtml);
        String suspiciousUrl =
                mTestServerRule.getServer().getURL("/chrome/test/data/android/about.html");
        mActivityTestRule.loadUrl(safeUrl);
        loadUrlAndOpenPageInfo(suspiciousUrl);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.setSecurityDescription(
                            "Be careful on this site",
                            "Chrome has detected details that are common on sites associated"
                                    + " with phishing, malware, or scams.",
                            true);
                    SafeBrowsingSuspiciousSiteDialogBridge.createControllerForTesting(
                            mActivityTestRule.getActivityTab().getWebContents());
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_back_to_safety_button), isDisplayed()),
                ViewElement.allowDisabledOption());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
                        /* sample=kAdhered */ 2);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getPageInfoView()
                                .findViewById(R.id.page_info_back_to_safety_button)
                                .performClick());
        histogramWatcher.pollInstrumentationThreadUntilSatisfied();

        CriteriaHelper.pollUiThread(
                () ->
                        safeUrl.equals(mActivityTestRule.getActivityTab().getUrl().getSpec())
                                || UrlConstants.NTP_URL.equals(
                                        mActivityTestRule.getActivityTab().getUrl().getSpec()));
    }

    /** Tests clicking "Mark as safe" button on suspicious site warning. */
    @Test
    @MediumTest
    public void testSuspiciousSiteMarkAsSafeButtonClick() throws IOException {
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.setSecurityDescription(
                            "Be careful on this site",
                            "Chrome has detected details that are common on sites associated"
                                    + " with phishing, malware, or scams.",
                            true);
                    SafeBrowsingSuspiciousSiteDialogBridge.createControllerForTesting(
                            mActivityTestRule.getActivityTab().getWebContents());
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_mark_as_safe_button), isDisplayed()),
                ViewElement.allowDisabledOption());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome",
                        /* sample=kBypassed */ 1);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getPageInfoView()
                                .findViewById(R.id.page_info_mark_as_safe_button)
                                .performClick());
        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
        // The PageInfo popup dismisses asynchronously (it plays an exit animation), so asserting on
        // the view hierarchy with Espresso races with the window teardown and intermittently still
        // sees the button (crbug.com/563720805). Poll the controller's own dialog state on the UI
        // thread instead, which is only cleared once the dialog has been fully destroyed.
        CriteriaHelper.pollUiThread(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    return controller == null || !controller.isDialogShowing();
                },
                "PageInfo dialog was not dismissed after clicking \"Mark as safe\"");
    }

    /** Tests dismissing suspicious site warning without explicit action. */
    @Test
    @MediumTest
    public void testSuspiciousSiteDismissedBySystem() throws IOException {
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.setSecurityDescription(
                            "Be careful on this site",
                            "Chrome has detected details that are common on sites associated"
                                    + " with phishing, malware, or scams.",
                            true);
                });
        onViewWaiting(
                allOf(withId(R.id.page_info_back_to_safety_button), isDisplayed()),
                ViewElement.allowDisabledOption());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("SafeBrowsing.SuspiciousSiteWarning.WarningOutcome")
                        .build();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController controller = PageInfoController.getLastPageInfoController();
                    assertNotNull(controller);
                    controller.dismiss();
                });
        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    /** Tests PageInfo on a website with expired certificate. */
    @Test
    @MediumTest
    public void testShowOnExpiredCertificateWebsite() throws IOException {
        mTestServerRule.setCertificateType(ServerCertificate.CERT_EXPIRED);
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.VERIFY_QWACS)) {
            onViewWaiting(
                    allOf(withId(R.id.security_description_details), isDisplayed()),
                    ViewElement.allowDisabledOption());
        } else {
            onViewWaiting(
                    allOf(withId(R.id.page_info_connection_row), isDisplayed()),
                    ViewElement.allowDisabledOption());
        }
        onView(withText("Connection is not secure")).check(matches(isDisplayed()));
    }

    /** Tests PageInfo on internal page. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testChromePage() throws IOException {
        loadUrlAndOpenPageInfo("chrome://version/");
        mRenderTestRule.render(getPageInfoView(), "PageInfo_InternalSite");
    }

    /**
     * Tests PageInfo on a website with permissions. Geolocation is blocked system wide in this
     * test.
     */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowWithPermissionsTurnedOffForDevice() throws IOException {
        mIsSystemLocationSettingEnabled = false;
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_PermissionsTurnedOffForDevice");
    }

    /** Tests PageInfo on a website with cookie controls and permissions. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowWithPermissionsAndCookieBlocking() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_Permissions");
    }

    /**
     * Tests PageInfo on a website with cookie controls and permissions with User Bypass enabled.
     */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowWithPermissionsAndCookieBlockingUserBypass() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_Permissions_UserBypass");
    }

    /** Tests PageInfo on a website with default setting permissions. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowWithDefaultSettingPermissions() throws IOException {
        addDefaultSettingPermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_DefaultSettingPermissions");
    }

    /** Tests PageInfo on a website with previous history entries. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowWithHistory() throws IOException {
        addSomeHistoryEntries();
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_History");
    }

    /** Tests the connection info page of the PageInfo UI - insecure website. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisabledTest(message = "Icon rendering blurry at times: crbug.com/40935939")
    public void testShowConnectionInfoSubpageInsecure() throws IOException {
        mTestServerRule.setServerUsesHttps(false);
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onView(withId(R.id.page_info_connection_row)).perform(click());
        onViewWaiting(
                allOf(
                        withText(containsString("The identity of this website isn't verified.")),
                        isDisplayed()));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_ConnectionInfoSubpageInsecure");
    }

    /** Tests the permissions page of the PageInfo UI with permissions. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @Features.EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testShowPermissionsSubpage() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();
        mRenderTestRule.render(getPageInfoView(), "PageInfo_PermissionsSubpage");
    }

    /** Tests the permissions page of the PageInfo UI with sound permissions. */
    @Test
    @MediumTest
    public void testShowPermissionsSubpageWithSound() throws IOException {
        GURL url = new GURL(mTestServerRule.getServer().getURL("/"));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingDefaultScope(
                            ProfileManager.getLastUsedRegularProfile(),
                            ContentSettingsType.SOUND,
                            url,
                            url,
                            ContentSetting.BLOCK);
                });
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();
        onView(withText(containsString("Sound"))).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @Features.EnableFeatures({
        ContentFeatureList.ONE_TIME_PERMISSION,
        PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION
    })
    public void testShowPermissionsSubpageWithEphemeralGrantAndPersistentGrant()
            throws IOException {
        GURL url = new GURL(mTestServerRule.getServer().getURL("/"));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridgeJni.get()
                            .setGeolocationEphemeralGrantForTesting(
                                    ProfileManager.getLastUsedRegularProfile(),
                                    url,
                                    new GeolocationSetting(
                                            /* approximate= */ ContentSetting.ALLOW,
                                            /* precise= */ ContentSetting.ALLOW));
                    WebsitePreferenceBridge.setContentSettingDefaultScope(
                            ProfileManager.getLastUsedRegularProfile(),
                            ContentSettingsType.MEDIASTREAM_CAMERA,
                            url,
                            url,
                            ContentSetting.ALLOW);
                });
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();
        onView(withText("Location"))
                .check(matches(hasSibling(withText("Allowed this time • Precise"))));
        onView(withText("Camera")).check(matches(hasSibling(withText("Allowed"))));
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void showRwsButtonWhenRwsEnabled() throws IOException {
        String hostName = "example.com";
        String url = mTestServerRule.getServer().getURLWithHostName(hostName, "/");
        loadUrlAndOpenPageInfo(url);
        setRwsInfo(hostName);
        onView(withId(R.id.page_info_cookies_row)).perform(click());
        onViewWaiting(
                allOf(withText(R.string.cookie_info_rws_title), isDisplayed()),
                ViewElement.allowDisabledOption());
        mRenderTestRule.render(getPageInfoView(), "PageInfo_CookiesSubpage_RwsEnabled");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void showRwsButtonWhenRwsEnabledAndCurrentSetManaged() throws IOException {
        mFakePrivacySandboxBridge.setIsRwsManaged(true);
        String hostName = "example.com";
        String url = mTestServerRule.getServer().getURLWithHostName(hostName, "/");
        loadUrlAndOpenPageInfo(url);
        setRwsInfo(hostName);
        onView(withId(R.id.page_info_cookies_row)).perform(click());
        onViewWaiting(
                allOf(withText(R.string.cookie_info_rws_title), isDisplayed()),
                ViewElement.allowDisabledOption());
        mRenderTestRule.render(getPageInfoView(), "PageInfo_CookiesSubpage_RwsEnabledAndManaged");
    }

    /** Tests the cookies page of the PageInfo UI with the Cookie Controls UI enabled. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462750864
    public void testShowCookiesSubpageUserBypassOn() throws IOException {
        setThirdPartyCookieBlocking(CookieControlsMode.BLOCK_THIRD_PARTY);
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onView(withId(R.id.page_info_cookies_row)).perform(click());

        onViewWaiting(
                allOf(
                        withText(containsString("Cookies and other site data are used")),
                        isDisplayed()));
        // Verify that the pref was recorded successfully.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            UserPrefs.get(ProfileManager.getLastUsedRegularProfile())
                                    .getBoolean(IN_CONTEXT_COOKIE_CONTROLS_OPENED));
                });
        mRenderTestRule.render(getPageInfoView(), "PageInfo_CookiesSubpage_Toggle_Off");
        // Check that the cookie toggle is displayed and try clicking it.
        onViewWaiting(allOf(withText(containsString("Third-party cookies")), isDisplayed()));
        onView(withText(containsString("Third-party cookies"))).perform(click());
        mRenderTestRule.render(getPageInfoView(), "PageInfo_CookiesSubpage_Toggle_On");
    }

    /** Tests the history page of the PageInfo UI. */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowHistorySubpage() throws IOException {
        addSomeHistoryEntries();
        loadUrlAndOpenPageInfo(
                mTestServerRule.getServer().getURLWithHostName("www.example.com", "/"));
        onViewWaiting(allOf(withText(containsString("Last visited")), isDisplayed()));
        onView(withId(PageInfoHistoryController.HISTORY_ROW_ID)).perform(click());
        onViewWaiting(allOf(withText(containsString("Jun 4, 2021")), isDisplayed()));
        mRenderTestRule.render(getPageInfoView(), "PageInfo_HistorySubpage");
    }

    /**
     * Tests that the permissions page of the PageInfo UI is gone when there are no permissions set.
     */
    @Test
    @MediumTest
    public void testNoPermissionsSubpage() throws IOException {
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onView(withId(R.id.page_info_permissions_row))
                .check(matches(withEffectiveVisibility(GONE)));
    }

    /** Tests clearing cookies on the cookies page of the PageInfo UI. */
    @Test
    @MediumTest
    public void clearCookiesOnSubpage() throws Exception {
        mActivityTestRule.loadUrl(mTestServerRule.getServer().getURL(sSiteDataHtml));
        // Create cookies.
        expectHasCookies(false);
        createCookies();
        expectHasCookies(true);
        // Go to cookies subpage.
        openPageInfo(PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onView(withId(R.id.page_info_cookies_row)).perform(click());
        // Check that cookies usage is displayed.
        onViewWaiting(allOf(withText(containsString("stored data")), isDisplayed()));
        waitForPageChangeFinished();
        // Clear cookies in page info.
        onView(withText(containsString("stored data"))).perform(click());
        onViewWaiting(allOf(withText("Delete"), isDisplayed())).perform(click());
        // Wait until the UI navigates back and check cookies are deleted.
        onViewWaiting(allOf(withId(R.id.page_info_cookies_row), isDisplayed()));
        expectHasCookies(false);
    }

    /** Tests clearing cookies on the cookies page of the PageInfo UI with User Bypass enabled. */
    @Test
    @MediumTest
    public void clearCookiesOnSubpageUserBypass() throws Exception {
        setThirdPartyCookieBlocking(CookieControlsMode.BLOCK_THIRD_PARTY);
        mActivityTestRule.loadUrl(mTestServerRule.getServer().getURL(sSiteDataHtml));
        // Create cookies.
        expectHasCookies(false);
        createCookies();
        expectHasCookies(true);
        // Go to cookies subpage.
        openPageInfo(PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onView(withId(R.id.page_info_cookies_row)).perform(click());
        // Check that cookies usage is displayed.
        onViewWaiting(allOf(withText(containsString("stored data")), isDisplayed()));
        // Check that the cookie toggle is displayed and try clicking it.
        onViewWaiting(allOf(withText(containsString("Third-party cookies")), isDisplayed()));
        onView(withText(containsString("Third-party cookies"))).perform(click());
        // Clear cookies in page info.
        onView(withText(containsString("stored data"))).perform(click());
        onViewWaiting(
                allOf(
                        withText(R.string.page_info_cookies_clear_confirmation_button),
                        isDisplayed()));
        onView(withText(R.string.page_info_cookies_clear_confirmation_button)).perform(click());
        // Wait until the UI navigates back and check cookies are deleted.
        onViewWaiting(allOf(withId(R.id.page_info_cookies_row), isDisplayed()));
        expectHasCookies(false);
    }

    static Matcher<View> hasAccessibilityLiveRegion(int liveRegionState) {
        return new TypeSafeMatcher<>() {
            @Override
            protected boolean matchesSafely(View view) {
                return view.getAccessibilityLiveRegion() == liveRegionState;
            }

            @Override
            public void describeTo(Description description) {
                description.appendText("View has live region state " + liveRegionState);
            }
        };
    }

    /** Tests that the User Bypass has an accessibility live region set up correctly. */
    @Test
    @MediumTest
    // Automotive: crbug.com/462750864. Desktop: https://crbug.com/578060914.
    @DisableIf.Device({DeviceFormFactor.AUTOMOTIVE, DeviceFormFactor.DESKTOP})
    public void a11yLiveRegionInUserBypass() throws Exception {
        setThirdPartyCookieBlocking(CookieControlsMode.BLOCK_THIRD_PARTY);
        mActivityTestRule.loadUrl(mTestServerRule.getServer().getURL(sSiteDataHtml));
        // Create cookies.
        expectHasCookies(false);
        createCookies();
        expectHasCookies(true);
        // Go to cookies subpage.
        openPageInfo(PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onView(withId(R.id.page_info_cookies_row)).perform(click());
        // Check that cookies usage is displayed.
        onViewWaiting(allOf(withText(containsString("stored data")), isDisplayed()));
        // Check that the cookie toggle is displayed.
        onViewWaiting(
                allOf(
                        withText(R.string.page_info_tracking_protection_toggle_blocked),
                        isDisplayed()));
        // Verify the a11y live region.
        onView(withText(R.string.page_info_cookies_site_not_working_description))
                .check(matches(hasAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE)));
        // Click on the toggle for the content to change.
        onView(withText(R.string.page_info_tracking_protection_toggle_blocked)).perform(click());
        // Verify the a11y live region.
        Context context = ApplicationProvider.getApplicationContext();
        int resId = R.string.page_info_tracking_protection_cookies_permanent_allowed_description;
        onView(withText(context.getString(resId)))
                .check(matches(hasAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE)));
    }

    /** Tests resetting permissions on the permissions page of the PageInfo UI. */
    @Test
    @MediumTest
    public void testResetPermissionsOnSubpage() throws Exception {
        mActivityTestRule.loadUrl(mTestServerRule.getServer().getURL(sSiteDataHtml));
        String url = mTestServerRule.getServer().getURL("/");
        // Create permissions.
        expectHasPermissions(url, false);
        addSomePermissions(url);
        expectHasPermissions(url, true);
        // Go to permissions subpage.
        openPageInfo(PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        waitForPageChangeFinished();
        // Clear permissions in page info.
        onViewWaiting(allOf(withText("Reset permissions"), isDisplayed())).perform(click());
        onViewWaiting(allOf(withText("Reset"), isDisplayed())).perform(click());
        // Wait until the UI navigates back and check permissions are reset.
        onViewWaiting(allOf(withId(R.id.page_info_row_wrapper), isDisplayed()));
        waitForPageChangeFinished();
        // Make sure that the permission section is gone because there are no longer
        // exceptions.
        onView(withId(R.id.page_info_permissions_row))
                .check(matches(withEffectiveVisibility(GONE)));
        expectHasPermissions(url, false);
    }

    /**
     * Test that enabling the federated identity permission in the PageInfo UI clears the embargo.
     */
    @Test
    @MediumTest
    public void testClearFederatedIdentityEmbargoOnSubpage() throws Exception {
        String rpUrl = mTestServerRule.getServer().getURL(sSimpleHtml);
        mActivityTestRule.loadUrl(rpUrl);

        assertTrue(
                getNonWildcardContentSettingExceptions(ContentSettingsType.FEDERATED_IDENTITY_API)
                        .isEmpty());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FederatedIdentityTestUtils.embargoFedCmForRelyingParty(new GURL(rpUrl));
                });
        {
            List<ContentSettingException> exceptions =
                    getNonWildcardContentSettingExceptions(
                            ContentSettingsType.FEDERATED_IDENTITY_API);
            assertEquals(1, exceptions.size());
            assertEquals(GURLUtils.getOrigin(rpUrl), exceptions.get(0).getPrimaryPattern() + "/");
            assertEquals(ContentSetting.BLOCK, exceptions.get(0).getContentSetting());
        }

        // Toggle the federated identity permission.
        openPageInfo(PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        waitForPageChangeFinished();
        onViewWaiting(allOf(withId(R.id.switchWidget), isDisplayed())).perform(click());

        {
            List<ContentSettingException> exceptions =
                    getNonWildcardContentSettingExceptions(
                            ContentSettingsType.FEDERATED_IDENTITY_API);
            assertEquals(1, exceptions.size());
            assertEquals(GURLUtils.getOrigin(rpUrl), exceptions.get(0).getPrimaryPattern() + "/");
            assertEquals(ContentSetting.ALLOW, exceptions.get(0).getContentSetting());
        }
    }

    /** Tests PageInfo on a website with permissions and no particular row highlight. */
    @Test
    @MediumTest
    public void testShowWithPermissionsAndWithoutHighlight() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfoWithPermission(
                mTestServerRule.getServer().getURL(sSimpleHtml),
                PageInfoController.NO_HIGHLIGHTED_PERMISSION);
        onView(withId(R.id.page_info_permissions_row))
                .inRoot(isDialog())
                .check(matches(not(hasBackgroundColor(R.color.menu_highlight_color))));
    }

    /**
     * Tests PageInfo on a website with permissions and a particular permission row highlight.
     * Geolocation is blocked system wide in this test.
     */
    @Test
    @MediumTest
    public void testShowWithPermissionsAndHighlight() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfoWithPermission(
                mTestServerRule.getServer().getURL(sSimpleHtml), getGeolocationType());
        onView(withId(R.id.page_info_permissions_row))
                .check(matches(hasBackgroundColor(R.color.menu_highlight_color)));
    }

    /** Tests the location permission subpage of the PageInfo UI. */
    @Test
    @MediumTest
    @Features.EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testShowLocationPermissionSubpage() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();

        onViewWaiting(allOf(withText("Location"), isDisplayed())).perform(click());
        onViewWaiting(
                allOf(
                        withId(R.id.page_info_subpage_title),
                        withText(R.string.website_settings_device_location),
                        isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();
        onViewWaiting(
                allOf(
                        withText(
                                "Sites usually use your location for relevant features or info,"
                                        + " like local news or nearby shops"),
                        isDisplayed()));
    }

    /**
     * Tests the permissions page of the PageInfo UI with permissions and a particular permission
     * row highlight.
     */
    @Test
    @MediumTest
    public void testShowPermissionsSubpageWithHighlight() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfoWithPermission(
                mTestServerRule.getServer().getURL(sSimpleHtml), getGeolocationType());
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();
        Context context = ApplicationProvider.getApplicationContext();
        // Find the preference and check its background color.
        onView(
                        allOf(
                                withParent(withId(R.id.recycler_view)),
                                hasDescendant(
                                        withText(
                                                context.getString(
                                                        R.string
                                                                .website_settings_device_location)))))
                .check(matches(hasBackgroundColor(R.color.menu_highlight_color)));
    }

    /**
     * Tests that a close button is shown with accessibility enabled and that it closes the dialog.
     */
    @Test
    @MediumTest
    public void testCloseButton() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true);
                });
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        PageInfoController controller = PageInfoController.getLastPageInfoController();
        assertTrue(controller.isDialogShowing());
        onView(withId(R.id.page_info_close)).perform(click());
        assertFalse(controller.isDialogShowing());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.uninitializeForTesting();
                });
    }

    /** Tests that navigation between nested subpages works as expected. */
    @Test
    @MediumTest
    @Features.EnableFeatures(PermissionsAndroidFeatureList.APPROXIMATE_GEOLOCATION_PERMISSION)
    public void testNestedSubpageNavigation() throws IOException {
        addSomePermissions(mTestServerRule.getServer().getURL("/"));
        loadUrlAndOpenPageInfo(mTestServerRule.getServer().getURL(sSimpleHtml));
        PageInfoController controller = PageInfoController.getLastPageInfoController();

        // Open first subpage.
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()))
                .perform(click());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();

        // Open second subpage
        onViewWaiting(allOf(withText("Location"), isDisplayed())).perform(click());
        onViewWaiting(
                allOf(
                        withId(R.id.page_info_subpage_title),
                        withText(R.string.website_settings_device_location),
                        isDisplayed()),
                ViewElement.allowDisabledOption());
        waitForPageChangeFinished();

        // Verify back button press takes you back to the first subpage.
        ThreadUtils.runOnUiThreadBlocking(() -> controller.exitSubpage());
        onViewWaiting(
                allOf(withText("Control this site's access to your device"), isDisplayed()),
                ViewElement.allowDisabledOption());

        // Verify another back button press takes you back to the main page info view.
        controller.exitSubpage();
        onViewWaiting(allOf(withId(R.id.page_info_permissions_row), isDisplayed()));
    }

    /** Tests the summary string of the history page of the PageInfo UI. */
    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(HistorySummaryTestParams.class)
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/591329764
    public void testHistorySummaryText(long timestamp, String expectedSummary) throws IOException {
        StubbedHistoryProvider historyProvider = new StubbedHistoryProvider();
        historyProvider.addItem(StubbedHistoryProvider.createHistoryItem(1, timestamp));
        PageInfoHistoryController.setProviderForTests(historyProvider);
        PageInfoHistoryController.setClockForTesting(
                () -> {
                    return TIMESTAMP_JUNE_4;
                });

        loadUrlAndOpenPageInfo(
                mTestServerRule.getServer().getURLWithHostName("www.example.com", "/"));
        onViewWaiting(allOf(withText(containsString(expectedSummary)), isDisplayed()));
    }

    /** Tests clicking on a history item from the history page of the PageInfo UI. */
    @Test
    @MediumTest
    public void testHistorySubpageItemClick() throws Exception {
        StubbedHistoryProvider historyProvider = new StubbedHistoryProvider();
        historyProvider.addItem(StubbedHistoryProvider.createHistoryItem(1, TIMESTAMP_JUNE_4));
        HistoryContentManager.setProviderForTests(historyProvider);
        PageInfoHistoryController.setProviderForTests(historyProvider);
        loadUrlAndOpenPageInfo(
                mTestServerRule.getServer().getURLWithHostName("www.example.com", "/"));

        final CallbackHelper onDidStartNavigationHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return new WebContentsObserver(mActivityTestRule.getWebContents()) {
                        @Override
                        public void didStartNavigationInPrimaryMainFrame(
                                NavigationHandle navigationHandle) {
                            if (navigationHandle.getUrl().getHost().equals("www.example.com")) {
                                onDidStartNavigationHelper.notifyCalled();
                            }
                        }
                    };
                });
        onViewWaiting(allOf(withText(containsString("Last visited")), isDisplayed()));
        onView(withId(PageInfoHistoryController.HISTORY_ROW_ID)).perform(click());
        onViewWaiting(allOf(withText(containsString("Jun 4, 2021")), isDisplayed()));
        waitForPageChangeFinished();
        int callCount = onDidStartNavigationHelper.getCallCount();
        onView(
                        allOf(
                                withText("www.example.com"),
                                isDescendantOfA(withId(R.id.history_page_recycler_view))))
                .perform(click());
        onDidStartNavigationHelper.waitForCallback(callCount);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testBottomGravity() {
        float cornerRadius =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeActivity activity = mActivityTestRule.getActivity();
                            BrowserControlsManager browserControlsManager =
                                    BrowserControlsManagerSupplier.getValueOrNullFrom(
                                            activity.getWindowAndroid());
                            browserControlsManager.setControlsPosition(
                                    ControlsPosition.BOTTOM,
                                    0,
                                    0,
                                    0,
                                    browserControlsManager.getTopControlsHeight(),
                                    0,
                                    0);
                            return activity.getResources()
                                    .getDimension(R.dimen.page_info_popup_corners_radius);
                        });

        loadUrlAndOpenPageInfo(
                mTestServerRule.getServer().getURLWithHostName("example.com", sSimpleHtml));
        Matcher<Root> isBottomMatcher =
                new TypeSafeMatcher<>() {
                    @Override
                    protected boolean matchesSafely(Root root) {
                        return (root.getWindowLayoutParams().get().gravity & Gravity.BOTTOM) != 0;
                    }

                    @Override
                    public void describeTo(Description description) {
                        description.appendText("Root view with bottom gravity");
                    }
                };
        onViewWaiting(instanceOf(FadingEdgeScrollView.class))
                .inRoot(allOf(isDialog(), isBottomMatcher))
                .check(
                        matches(
                                new TypeSafeMatcher<>() {
                                    private final float[] mCornerRadii =
                                            new float[] {
                                                cornerRadius,
                                                cornerRadius,
                                                cornerRadius,
                                                cornerRadius,
                                                0,
                                                0,
                                                0,
                                                0
                                            };

                                    @Override
                                    public void describeTo(Description description) {
                                        description.appendText(
                                                "View with bg drawable with top rounded"
                                                        + " corners");
                                    }

                                    @Override
                                    protected boolean matchesSafely(View view) {
                                        Drawable bg = view.getBackground();
                                        if (!(bg instanceof GradientDrawable drawable)) {
                                            return false;
                                        }

                                        return Arrays.equals(
                                                drawable.getCornerRadii(), mCornerRadii);
                                    }

                                    @Override
                                    public void describeMismatchSafely(
                                            View view, Description description) {
                                        Drawable bg = view.getBackground();
                                        if (!(bg instanceof GradientDrawable drawable)) {
                                            description.appendText("Bg not a GradientDrawable");
                                            return;
                                        }

                                        description.appendText(
                                                "Expected corner radii "
                                                        + Arrays.toString(mCornerRadii)
                                                        + " but received "
                                                        + Arrays.toString(
                                                                drawable.getCornerRadii()));
                                    }
                                }));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testBottomGravityTablets() {
        NonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeActivity activity = mActivityTestRule.getActivity();
                            BrowserControlsManager browserControlsManager =
                                    BrowserControlsManagerSupplier.getValueOrNullFrom(
                                            activity.getWindowAndroid());
                            browserControlsManager.setControlsPosition(
                                    ControlsPosition.BOTTOM,
                                    0,
                                    0,
                                    0,
                                    browserControlsManager.getTopControlsHeight(),
                                    0,
                                    0);
                            return activity.getModalDialogManagerSupplier().asNonNull();
                        });

        loadUrlAndOpenPageInfo(
                mTestServerRule.getServer().getURLWithHostName("example.com", sSimpleHtml));
        assertTrue(modalDialogManagerSupplier.get().isShowing());
        assertEquals(
                PageInfoController.getLastPageInfoController(),
                modalDialogManagerSupplier
                        .get()
                        .getCurrentDialogForTest()
                        .get(ModalDialogProperties.CONTROLLER));
    }

    // TODO(crbug.com/40685274): Add tests for preview pages, offline pages, offline
    // state and other
    // states.
}
