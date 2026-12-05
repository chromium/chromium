// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.drawable.ColorDrawable;
import android.view.ContextThemeWrapper;
import android.widget.FrameLayout;

import androidx.annotation.StringDef;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.WarmupManager.SpareTabFinalStatus;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.WebContentsUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.test.util.DeviceRestriction;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

/** Tests for {@link WarmupManager} */
@RunWith(ParameterizedRunner.class)
@Batch(Batch.PER_CLASS)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
public class WarmupManagerTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @StringDef({
        ProfileType.REGULAR_PROFILE,
        ProfileType.PRIMARY_OTR_PROFILE,
        ProfileType.NON_PRIMARY_OTR_PROFILE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ProfileType {
        String REGULAR_PROFILE = "REGULAR_PROFILE";
        String PRIMARY_OTR_PROFILE = "PRIMARY_OTR_PROFILE";
        String NON_PRIMARY_OTR_PROFILE = "NON_PRIMARY_OTR_PROFILE";
    }

    private static final String HISTOGRAM_SPARE_TAB_FINAL_STATUS = "Android.SpareTab.FinalStatus";
    private static final String MAIN_FRAME_FILE = "/main_frame.html";

    /** Provides parameter for testPreconnect to run it with both regular and incognito profiles. */
    public static class ProfileParams implements ParameterProvider {
        @Override
        public Iterable<ParameterSet> getParameters() {
            return Arrays.asList(
                    new ParameterSet()
                            .value(ProfileType.PRIMARY_OTR_PROFILE)
                            .name("PrimaryIncognitoProfile"),
                    new ParameterSet()
                            .value(ProfileType.NON_PRIMARY_OTR_PROFILE)
                            .name("NonPrimaryIncognitoProfile"),
                    new ParameterSet().value(ProfileType.REGULAR_PROFILE).name("RegularProfile"));
        }
    }

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    private WarmupManager mWarmupManager;
    private Context mContext;

    private TestWebServer mWebServer;
    private TabModel mTabModel;

    @Before
    public void setUp() throws Exception {
        mTabModel = mActivityTestRule.getActivity().getTabModelSelector().getModel(false);

        // Unlike most of Chrome, the WarmupManager inflates layouts with the application context.
        // This is because the inflation happens before an activity exists. If you're trying to fix
        // a failing test, it's important to not add extra theme/style information to this context
        // in this test because it could hide a real production issue. See
        // https://crbug.com/40196491
        // for an example.
        mContext =
                InstrumentationRegistry.getInstrumentation()
                        .getTargetContext()
                        .getApplicationContext();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeBrowserInitializer.getInstance().handleSynchronousStartup();
                    mWarmupManager = WarmupManager.getInstance();
                });
        mWebServer = TestWebServer.start();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWarmupManager.destroySpareTab();
                    WarmupManager.deInitForTesting();
                });
        mWebServer.shutdown();
    }

    /**
     * Helper methods to create tabs, adding new tabs, and getting current tabs in the tab model.
     */
    private WebPageStation prepareTabs(WebPageStation page, List<Integer> tabsPerGroup) {
        for (int tabsToCreate : tabsPerGroup) {
            page =
                    Journeys.createTabsFast(
                            page,
                            Collections.nCopies(tabsToCreate, "about:blank"),
                            /* isIncognito= */ false,
                            WebPageStation::newBuilder);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        List<Tab> tabs = new ArrayList<>();
                        for (int i = mTabModel.getCount() - tabsToCreate;
                                i < mTabModel.getCount();
                                i++) {
                            tabs.add(mTabModel.getTabAt(i));
                        }
                        mTabModel.mergeListOfTabsToGroup(
                                tabs, tabs.get(0), TabGroupMergeNotificationType.DONT_NOTIFY);
                    });
        }
        return page;
    }

    private WebPageStation addTabAt(WebPageStation page, int index, Tab parent) {
        final String data = "<html><head></head><body><p>Hello World</p></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);

        return page.runOnUiThreadTo(
                        () -> {
                            @TabLaunchType
                            int type =
                                    parent != null
                                            ? TabLaunchType.FROM_TAB_GROUP_UI
                                            : TabLaunchType.FROM_CHROME_UI;
                            TabCreator tabCreator =
                                    page.getActivity().getTabCreator(/* incognito= */ false);
                            tabCreator.createNewTab(new LoadUrlParams(url), type, parent, index);
                        })
                .reach(WebPageStation.at(url).inNewTab());
    }

    private List<Tab> getCurrentTabs() {
        List<Tab> tabs = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int i = 0; i < mTabModel.getCount(); i++) {
                        tabs.add(mTabModel.getTabAt(i));
                    }
                });
        return tabs;
    }

    private static Profile getNonPrimaryOtrProfile() {
        return ThreadUtils.runOnUiThreadBlocking(
                (Callable<Profile>)
                        () -> {
                            OtrProfileId otrProfileId = OtrProfileId.createUniqueIncognitoCctId();
                            return ProfileManager.getLastUsedRegularProfile()
                                    .getOffTheRecordProfile(
                                            otrProfileId, /* createIfNeeded= */ true);
                        });
    }

    private static Profile getPrimaryOtrProfile() {
        return ThreadUtils.runOnUiThreadBlocking(
                (Callable<Profile>)
                        () ->
                                ProfileManager.getLastUsedRegularProfile()
                                        .getPrimaryOtrProfile(/* createIfNeeded= */ true));
    }

    private static Profile getRegularProfile() {
        return ThreadUtils.runOnUiThreadBlocking(
                (Callable<Profile>) () -> ProfileManager.getLastUsedRegularProfile());
    }

    private static Profile getProfile(@ProfileType String profileType) {
        switch (profileType) {
            case ProfileType.NON_PRIMARY_OTR_PROFILE:
                return getNonPrimaryOtrProfile();
            case ProfileType.PRIMARY_OTR_PROFILE:
                return getPrimaryOtrProfile();
            default:
                return getRegularProfile();
        }
    }

    /** Checks that the View inflation works. */
    @Test
    @SmallTest
    @UiThreadTest
    public void testInflateLayout() {
        int layoutId = R.layout.custom_tabs_control_container;
        int toolbarId = R.layout.new_custom_tab_toolbar;
        mWarmupManager.initializeViewHierarchy(mContext, layoutId, toolbarId);
        Assert.assertTrue(mWarmupManager.hasViewHierarchyWithToolbar(layoutId, mContext));
    }

    /** Checks that transferring a pre-inflated view hierarchy updates the compositor background. */
    @Test
    @SmallTest
    @UiThreadTest
    public void testTransferViewHierarchyRefreshesCompositorBackground() {
        Configuration lightConfig = new Configuration(mContext.getResources().getConfiguration());
        lightConfig.uiMode =
                (lightConfig.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                        | Configuration.UI_MODE_NIGHT_NO;
        Context lightContext =
                new ContextThemeWrapper(
                        mContext.createConfigurationContext(lightConfig),
                        ActivityUtils.getThemeId());

        Configuration darkConfig = new Configuration(lightConfig);
        darkConfig.uiMode =
                (darkConfig.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                        | Configuration.UI_MODE_NIGHT_YES;
        Context darkContext =
                new ContextThemeWrapper(
                        mContext.createConfigurationContext(darkConfig),
                        ActivityUtils.getThemeId());

        int lightBg = ChromeColors.getPrimaryBackgroundColor(lightContext, false);
        int darkBg = ChromeColors.getPrimaryBackgroundColor(darkContext, false);
        assertNotEquals(lightBg, darkBg);

        int layoutId = R.layout.custom_tabs_control_container;
        int toolbarId = R.layout.new_custom_tab_toolbar;
        mWarmupManager.initializeViewHierarchy(lightContext, layoutId, toolbarId);

        FrameLayout destination = new FrameLayout(darkContext);
        mWarmupManager.transferViewHierarchyTo(destination);

        CompositorViewHolder viewHolder = destination.findViewById(R.id.compositor_view_holder);
        Assert.assertNotNull(viewHolder);
        ColorDrawable bgDrawable = (ColorDrawable) viewHolder.getCompositorView().getBackground();
        Assert.assertNotNull(bgDrawable);
        assertEquals(darkBg, bgDrawable.getColor());
    }

    /**
     * Tests that pre-connects can be initiated from the Java side.
     *
     * @param profileParameter String value to indicate which profile to use for pre-connect. This
     *     is passed by {@link ProfileParams}.
     * @throws InterruptedException May come from tryAcquire method call.
     */
    @Test
    @SmallTest
    @UseMethodParameter(ProfileParams.class)
    public void testPreconnect(String profileParameter) throws InterruptedException {
        @ProfileType String profileType = profileParameter;
        Profile profile = getProfile(profileType);
        EmbeddedTestServer server = new EmbeddedTestServer();
        // The predictor prepares 1 or 2 connections when asked to preconnect. Initializes the
        // semaphore to be unlocked after 1 or 2 connections.
        int expectedConnections =
                ChromeFeatureList.isEnabled(
                                ChromeFeatureList.LOADING_PREDICTOR_LIMIT_PRECONNECT_SOCKET_COUNT)
                        ? 1
                        : 2;
        final Semaphore connectionsSemaphore = new Semaphore(1 - expectedConnections);
        // Cannot use EmbeddedTestServer#createAndStartServer(), as we need to add the
        // connection listener.
        server.initializeNative(mContext, EmbeddedTestServer.ServerHTTPSSetting.USE_HTTP);
        server.addDefaultHandlers("");
        server.setConnectionListener(
                new EmbeddedTestServer.ConnectionListener() {
                    @Override
                    public void acceptedSocket(long socketId) {
                        connectionsSemaphore.release();
                    }
                });
        server.start();
        final String url = server.getURL("/hello_world.html");
        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    mWarmupManager.maybePreconnectUrlAndSubResources(profile, url);
                });
        boolean isAcquired = connectionsSemaphore.tryAcquire(5, TimeUnit.SECONDS);
        if (ProfileType.REGULAR_PROFILE.equals(profileType) && !isAcquired) {
            // Starts at -1.
            int actualConnections = connectionsSemaphore.availablePermits() + 1;
            Assert.fail(
                    String.format(
                            "Pre-connect failed for regular profile: Expected %d connections, got"
                                    + " %d",
                            expectedConnections, actualConnections));
        } else if (!ProfileType.REGULAR_PROFILE.equals(profileType) && isAcquired) {
            Assert.fail("Pre-connect should fail for incognito profiles.");
        }
    }

    // Test to check the functionality of spare tab creation with initializing renderer.
    // TODO(crbug.com/40255340): Add tests to track navigation related WebContentsObserver events
    // with spare tab creation.
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    public void testCreateAndTakeSpareTabWithInitializeRenderer() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
                    mWarmupManager.createRegularSpareTab(profile);
                    Assert.assertTrue(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                    Tab tab =
                            mWarmupManager.takeSpareTab(
                                    profile, false, TabLaunchType.FROM_CHROME_UI);
                    WebContents webContents = tab.getWebContents();
                    Assert.assertNotNull(tab);
                    Assert.assertNotNull(webContents);
                    Assert.assertFalse(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                    Assert.assertEquals(TabLaunchType.FROM_CHROME_UI, tab.getLaunchType());

                    // RenderFrame should become live synchronously during WebContents creation when
                    // SPARE_TAB_INITIALIZE_RENDERER is set.
                    Assert.assertTrue(webContents.getMainFrame().isRenderFrameLive());
                    tab.destroy();
                });
    }

    /** Tests that taking a spare Tab makes it unavailable to subsequent callers. */
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    @UiThreadTest
    public void testTakeSpareTab() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_SPARE_TAB_FINAL_STATUS, SpareTabFinalStatus.TAB_USED);
        Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
        mWarmupManager.createRegularSpareTab(profile);
        Tab tab = mWarmupManager.takeSpareTab(profile, false, TabLaunchType.FROM_CHROME_UI);
        Assert.assertNotNull(tab);
        Assert.assertFalse(mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
        Assert.assertEquals(TabLaunchType.FROM_CHROME_UI, tab.getLaunchType());
        histogramWatcher.assertExpected();
        tab.destroy();
    }

    /**
     * Tests that deleting a spare Tab makes it unavailable to subsequent callers and record correct
     * metrics.
     */
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    @UiThreadTest
    public void testDestroySpareTab() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_SPARE_TAB_FINAL_STATUS, SpareTabFinalStatus.TAB_DESTROYED);

        Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
        mWarmupManager.createRegularSpareTab(profile);
        Assert.assertTrue(mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
        Assert.assertFalse(
                mWarmupManager.hasSpareTab(
                        getProfile(ProfileType.PRIMARY_OTR_PROFILE), /* targetsNetwork= */ false));

        // Destroy the created spare tab.
        mWarmupManager.destroySpareTab();
        Assert.assertFalse(mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));

        histogramWatcher.assertExpected();
    }

    /** Tests that when SpareTab is not destroyed when the renderer is killed. */
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    @UiThreadTest
    public void testDontDestroySpareTabWhenRendererKilled() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_SPARE_TAB_FINAL_STATUS, SpareTabFinalStatus.TAB_USED);

        Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
        mWarmupManager.createRegularSpareTab(profile);

        // Kill the renderer process, this shouldn't kill the associated spare tab and record
        // TAB_CREATED status.
        WebContentsUtils.simulateRendererKilled(mWarmupManager.mSpareTab.getWebContents());
        Tab tab = mWarmupManager.takeSpareTab(profile, false, TabLaunchType.FROM_CHROME_UI);
        Assert.assertNotNull(tab);
        histogramWatcher.assertExpected();
        tab.destroy();
    }

    /** Tests that we are able to load url in the spare tab once it is created. */
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    public void testLoadURLInSpareTab() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_SPARE_TAB_FINAL_STATUS, SpareTabFinalStatus.TAB_USED);
        Assert.assertNotNull(mActivityTestRule.getActivity().getCurrentTabCreator());

        WebPageStation page =
                prepareTabs(
                        mActivityTestRule.startOnBlankPage(), Arrays.asList(new Integer[] {3, 1}));
        List<Tab> tabs = getCurrentTabs();

        Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
        // Create spare tab so that it can be used for navigation from TAB_GROUP_UI.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWarmupManager.createRegularSpareTab(profile);
                    Assert.assertTrue(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                });

        // Tab 0
        // Tab (tab added here), 1, 2, 3
        // Tab 4 - this uses spare tab.
        Tab tab = addTabAt(page, /* index= */ 0, /* parent= */ tabs.get(1)).getTab();
        tabs.add(1, tab);
        assertEquals(tabs, getCurrentTabs());
        Assert.assertEquals(TabLaunchType.FROM_TAB_GROUP_UI, tab.getLaunchType());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                });
        histogramWatcher.assertExpected();
    }

    /** Tests that page load metrics are recorded when the spare tab is used for navigation */
    @Test
    @MediumTest
    @Feature({"SpareTab"})
    public void testMetricsRecordedWithSpareTab() {
        Assert.assertNotNull(mActivityTestRule.getActivity().getCurrentTabCreator());

        WebPageStation page =
                prepareTabs(
                        mActivityTestRule.startOnBlankPage(), Arrays.asList(new Integer[] {1, 1}));
        List<Tab> tabs = getCurrentTabs();

        Profile profile = getProfile(ProfileType.REGULAR_PROFILE);
        // Create spare tab so that it can be used for navigation from TAB_GROUP_UI.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWarmupManager.createRegularSpareTab(profile);
                    Assert.assertTrue(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                });

        // Check that the First Paint (FP) and First Contentful Paint (FCP) metrics are recorded
        // correctly when using the SpareTab feature.
        var pageLoadHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes("PageLoad.PaintTiming.NavigationToFirstPaint", 1)
                        .expectAnyRecordTimes(
                                "PageLoad.PaintTiming.NavigationToFirstContentfulPaint", 1)
                        .build();

        // Navigate and this should record PageLoadMetrics.
        Tab tab = addTabAt(page, /* index= */ 0, /* parent= */ tabs.get(1)).getTab();
        tabs.add(1, tab);
        Assert.assertEquals(TabLaunchType.FROM_TAB_GROUP_UI, tab.getLaunchType());

        // PageLoadMetrics should be recorded when SpareTab is used for navigation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(
                            mWarmupManager.hasSpareTab(profile, /* targetsNetwork= */ false));
                });
        pageLoadHistogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @SmallTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testApplyContextOverridesOnNonAutomotive() {
        Context baseContext = mContext.getApplicationContext();
        Context updatedContext = WarmupManager.applyContextOverrides(baseContext);

        assertEquals(
                "The updated context should be the same as the original context.",
                baseContext,
                updatedContext);
    }

    @Test
    @SmallTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_AUTO})
    public void testApplyContextOverridesOnAutomotive() {
        // UI scaling is turned off by default in integration tests, so it needs to explicitly be
        // applied here.
        DisplayUtil.setUiScalingFactorForAutomotiveForTesting(1.34f);
        // Tests opt in to display compatibility by default, which skips Chrome's UI scaling on
        // CaRMA-compliant devices. Opt out so this test exercises Chrome's UI scaling.
        DisplayUtil.setIsDisplayCompatAppForTesting(false);

        Context baseContext = mContext.getApplicationContext();
        int baseDensityDpi = baseContext.getResources().getDisplayMetrics().densityDpi;
        Context updatedContext = WarmupManager.applyContextOverrides(baseContext);
        int updatedDensityDpi = updatedContext.getResources().getDisplayMetrics().densityDpi;

        assertNotEquals(
                "The updated context should be different from the original context.",
                baseContext,
                updatedContext);
        assertTrue(
                "The updated context should have a higher densityDpi.",
                updatedDensityDpi > baseDensityDpi);
        assertEquals(
                "The updated context should have a scaled up densityDpi",
                DisplayUtil.getUiDensityForAutomotive(baseContext, baseDensityDpi),
                updatedDensityDpi);
    }
}
