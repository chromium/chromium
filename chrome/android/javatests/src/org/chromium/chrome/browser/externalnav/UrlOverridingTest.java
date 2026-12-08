// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.externalnav;

import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static com.google.common.truth.Truth.assertThat;

import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.Instrumentation;
import android.app.Instrumentation.ActivityMonitor;
import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Build;
import android.os.PatternMatcher;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.Base64;
import android.util.Pair;
import android.widget.TextView;

import androidx.annotation.IntDef;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.espresso.Espresso;
import androidx.test.filters.LargeTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ActivityState;
import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Holder;
import org.chromium.base.IntentUtils;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisableLeakChecks;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.PackageManagerWrapper;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.LaunchIntentDispatcher;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.browserservices.TrustedWebActivityTestUtil;
import org.chromium.chrome.browser.browserservices.TwaValidator;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabActivityTestRule;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils;
import org.chromium.chrome.browser.customtabs.CustomTabsTestUtils;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.InterceptNavigationDelegateClientImpl;
import org.chromium.chrome.browser.tab.InterceptNavigationDelegateTabHelper;
import org.chromium.chrome.browser.tab.RedirectHandlerTabHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tabmodel.TabModelJniBridge;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.webapps.TestFetchStorageCallback;
import org.chromium.chrome.browser.webapps.WebappRegistry;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.PageHitTestDataCondition;
import org.chromium.chrome.test.transit.page.PageInteractableOrHiddenCondition;
import org.chromium.chrome.test.transit.page.PageLoadStoppedCondition;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.browser.webapps.WebApkIntentDataProviderBuilder;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.external_intents.ExternalIntentsFeatures;
import org.chromium.components.external_intents.ExternalNavigationHandler;
import org.chromium.components.external_intents.ExternalNavigationHandler.OverrideUrlLoadingResult;
import org.chromium.components.external_intents.ExternalNavigationHandler.OverrideUrlLoadingResultType;
import org.chromium.components.external_intents.InterceptNavigationDelegateImpl;
import org.chromium.components.external_intents.RedirectHandler;
import org.chromium.components.external_intents.TestChildFrameNavigationObserver;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.MessageStateHandler;
import org.chromium.components.messages.MessagesTestHelper;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.net.NetError;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Test suite for verifying the behavior of various URL overriding actions. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
// TODO(crbug.com/423465927): Explore a better approach to make the
// existing tests run with the prewarm feature enabled.
@DisableFeatures({ChromeFeatureList.CCT_DESTROY_TAB_WHEN_MODEL_IS_EMPTY, "Prewarm"})
@DisableLeakChecks("crbug.com/527131099")
public class UrlOverridingTest {
    @Rule
    public FreshCtaTransitTestRule mTabbedActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public CustomTabActivityTestRule mCustomTabActivityRule = new CustomTabActivityTestRule();

    private static final String BASE_PATH = "/chrome/test/data/android/url_overriding/";
    private static final int PRE_CLICK_LOAD_TIMEOUT_MS = 20_000;
    private static final String HELLO_PAGE = BASE_PATH + "hello.html";
    // Real installed test WebAPK (JavatestsWebApk.apk), passes WebApkValidator.
    private static final String TEST_WEBAPK_PACKAGE_NAME = "org.chromium.webapk.test";
    private static final String NAVIGATION_FROM_TIMEOUT_PAGE =
            BASE_PATH + "navigation_from_timer.html";
    private static final String NAVIGATION_FROM_TIMEOUT_WITH_FALLBACK_PAGE =
            BASE_PATH + "navigation_from_timer_with_fallback.html";
    private static final String NAVIGATION_FROM_TIMEOUT_PARENT_FRAME_PAGE =
            BASE_PATH + "navigation_from_timer_parent_frame.html";
    private static final String NAVIGATION_FROM_USER_GESTURE_PAGE =
            BASE_PATH + "navigation_from_user_gesture.html";
    private static final String NAVIGATION_FROM_USER_GESTURE_PARENT_FRAME_PAGE =
            BASE_PATH + "navigation_from_user_gesture_parent_frame.html";
    private static final String NAVIGATION_FROM_XHR_CALLBACK_PAGE =
            BASE_PATH + "navigation_from_xhr_callback.html";
    private static final String NAVIGATION_FROM_XHR_CALLBACK_PARENT_FRAME_PAGE =
            BASE_PATH + "navigation_from_xhr_callback_parent_frame.html";
    private static final String NAVIGATION_FROM_XHR_CALLBACK_AND_SHORT_TIMEOUT_PAGE =
            BASE_PATH + "navigation_from_xhr_callback_and_short_timeout.html";
    private static final String NAVIGATION_FROM_XHR_CALLBACK_AND_LOST_ACTIVATION_PAGE =
            BASE_PATH + "navigation_from_xhr_callback_lost_activation.html";
    private static final String NAVIGATION_WITH_FALLBACK_URL_PAGE =
            BASE_PATH + "navigation_with_fallback_url.html";
    private static final String NAVIGATION_WITH_FALLBACK_URL_VALID_SCHEME_PAGE =
            BASE_PATH + "navigation_with_fallback_url_valid_scheme.html";
    private static final String FALLBACK_LANDING_PATH = BASE_PATH + "hello.html";
    private static final String OPEN_WINDOW_FROM_USER_GESTURE_PAGE =
            BASE_PATH + "open_window_from_user_gesture.html";
    private static final String NAVIGATION_FROM_TARGET_SELF_LINK =
            BASE_PATH + "navigation_from_target_self.html";
    private static final String NAVIGATION_FROM_TARGET_BLANK_LINK =
            BASE_PATH + "navigation_from_target_blank.html";
    private static final String NAVIGATION_FROM_TARGET_BLANK_REL_OPENER_LINK =
            BASE_PATH + "navigation_from_target_blank_rel_opener.html";
    private static final String OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE =
            BASE_PATH + "open_window_from_link_user_gesture.html";
    private static final String OPEN_WINDOW_FROM_SVG_USER_GESTURE_PAGE =
            BASE_PATH + "open_window_from_svg_user_gesture.html";
    private static final String NAVIGATION_FROM_JAVA_REDIRECTION_PAGE =
            BASE_PATH + "navigation_from_java_redirection.html";
    private static final String NAVIGATION_TO_CCT_FROM_INTENT_URI =
            BASE_PATH + "navigation_to_cct_via_intent_uri.html";
    private static final String SUBFRAME_REDIRECT_WITH_PLAY_FALLBACK =
            BASE_PATH + "subframe_navigation_with_play_fallback_parent.html";
    private static final String REDIRECT_TO_OTHER_BROWSER =
            BASE_PATH + "redirect_to_other_browser.html";
    private static final String NAVIGATION_FROM_BFCACHE =
            BASE_PATH + "navigation_from_bfcache-1.html";
    private static final String NAVIGATION_FROM_PRERENDER =
            BASE_PATH + "navigation_from_prerender.html";
    private static final String NAVIGATION_FROM_LONG_TIMEOUT =
            BASE_PATH + "navigation_from_long_timeout.html";
    private static final String NAVIGATION_FROM_PAGE_SHOW =
            BASE_PATH + "navigation_from_page_show.html";
    private static final String SUBFRAME_NAVIGATION_PARENT =
            BASE_PATH + "subframe_navigation_parent.html";
    private static final String SUBFRAME_NAVIGATION_PARENT_SANDBOX =
            BASE_PATH + "subframe_navigation_parent_sandbox.html";
    private static final String SUBFRAME_NAVIGATION_PARENT_CSP_SANDBOX =
            BASE_PATH + "subframe_navigation_parent_csp_sandbox.html";
    private static final String SUBFRAME_NAVIGATION_CHILD =
            BASE_PATH + "subframe_navigation_child.html";
    private static final String NAVIGATION_FROM_RENAVIGATE_FRAME =
            BASE_PATH + "renavigate_frame.html";
    private static final String NAVIGATION_FROM_RENAVIGATE_FRAME_BLANK =
            BASE_PATH + "renavigate_frame_blank.html";
    private static final String NAVIGATION_FROM_RENAVIGATE_FRAME_WITH_REDIRECT =
            BASE_PATH + "renavigate_frame_with_redirect.html";
    private static final String NAVIGATION_FROM_WINDOW_REDIRECT =
            BASE_PATH + "navigation_from_window_redirect.html";

    private static final String EXTERNAL_APP_URL =
            "intent://test/#Intent;scheme=externalappscheme;end;";

    private static final String OTHER_BROWSER_PACKAGE = "com.other.browser";
    private static final String TRUSTED_CCT_PACKAGE = "com.trusted.cct";

    private static final String EXTERNAL_APP_SCHEME = "externalappscheme";

    private static final String INTENT_LAUNCH_FROM_TAB_CREATION =
            "Android.Intent.IntentLaunchFromTabCreation";

    @IntDef({NavigationType.SELF, NavigationType.BLANK, NavigationType.TOP})
    @Retention(RetentionPolicy.SOURCE)
    public @interface NavigationType {
        int SELF = 0;
        int BLANK = 1;
        int TOP = 2;
    }

    @IntDef({SandboxType.NONE, SandboxType.FRAME, SandboxType.CSP})
    @Retention(RetentionPolicy.SOURCE)
    public @interface SandboxType {
        int NONE = 0;
        int FRAME = 1;
        int CSP = 2;
    }

    @Mock private RedirectHandler mRedirectHandler;

    @Spy private RedirectHandler mSpyRedirectHandler;

    private static class TestTabObserver implements TabObserver {
        private final CallbackHelper mFinishCallback;
        private final CallbackHelper mDestroyedCallback;
        private final CallbackHelper mFailCallback;
        private final CallbackHelper mLoadCallback;

        TestTabObserver(
                CallbackHelper finishCallback,
                CallbackHelper destroyedCallback,
                CallbackHelper failCallback,
                CallbackHelper loadCallback) {
            mFinishCallback = finishCallback;
            mDestroyedCallback = destroyedCallback;
            mFailCallback = failCallback;
            mLoadCallback = loadCallback;
        }

        @Override
        public void onPageLoadStarted(Tab tab, GURL url) {
            mLoadCallback.notifyCalled();
        }

        @Override
        public void onPageLoadFinished(Tab tab, GURL url) {
            mFinishCallback.notifyCalled();
        }

        @Override
        public void onPageLoadFailed(Tab tab, @NetError int errorCode) {
            mFailCallback.notifyCalled();
        }

        @Override
        public void onDestroyed(Tab tab) {
            // A new tab is destroyed when loading is overridden while opening it.
            mDestroyedCallback.notifyCalled();
        }
    }

    private static ResolveInfo newResolveInfo(String packageName) {
        ActivityInfo ai = new ActivityInfo();
        ai.packageName = packageName;
        ai.name = "Name: " + packageName;
        ai.applicationInfo = new ApplicationInfo();
        ai.exported = true;
        ResolveInfo ri = new ResolveInfo();
        ri.activityInfo = ai;
        return ri;
    }

    private static class TestContext extends ContextWrapper {
        private boolean mResolveToNonBrowserPackage;
        private boolean mResolveToTrustedCaller;
        private final String mNonBrowserPackageName;
        private String mHostToMatch;
        private @Nullable String mHostPathToMatch;
        private @Nullable String mHostTargetPackage;
        private String mSchemeToMatch;
        private IntentFilter mFilterForHostMatch;
        private IntentFilter mFilterForSchemeMatch;
        private String mNonDefaultOnlyHostToMatch;
        private IntentFilter mFilterForNonDefaultOnlyHostMatch;
        private String mNonDefaultOnlyTargetPackage;
        private String mNonDefaultOnlyPathToMatch;

        TestContext(Context baseContext, String nonBrowserPackageName) {
            super(baseContext);
            mNonBrowserPackageName = nonBrowserPackageName;
        }

        public void setResolveBrowserIntentToNonBrowserPackage(boolean toNonBrowser) {
            mResolveToNonBrowserPackage = toNonBrowser;
        }

        public void setResolveToTrustedCaller(boolean toTrustedCaller) {
            mResolveToTrustedCaller = toTrustedCaller;
        }

        private boolean targetsPlay(Intent intent) {
            if (intent.getPackage() != null
                    && intent.getPackage().equals(ExternalNavigationHandler.PLAY_APP_PACKAGE)) {
                return true;
            }
            if (intent.getScheme() != null && intent.getScheme().equals("market")) return true;
            return false;
        }

        private void setIntentFilterForHost(
                String host,
                @Nullable String path,
                IntentFilter filter,
                @Nullable String targetPackage) {
            mHostToMatch = host;
            mHostPathToMatch = path;
            mFilterForHostMatch = filter;
            mHostTargetPackage = targetPackage;
        }

        private void setIntentFilterForHost(String host, IntentFilter filter) {
            setIntentFilterForHost(host, null, filter, null);
        }

        private void setIntentFilterForScheme(String scheme, IntentFilter filter) {
            mSchemeToMatch = scheme;
            mFilterForSchemeMatch = filter;
        }

        private void setNonDefaultOnlyIntentFilterForHost(
                String host, String path, IntentFilter filter, String targetPackage) {
            mNonDefaultOnlyHostToMatch = host;
            mNonDefaultOnlyPathToMatch = path;
            mFilterForNonDefaultOnlyHostMatch = filter;
            mNonDefaultOnlyTargetPackage = targetPackage;
        }

        @Override
        public PackageManager getPackageManager() {
            return new PackageManagerWrapper(super.getPackageManager()) {
                @Override
                public List<ResolveInfo> queryIntentActivities(Intent intent, int flags) {
                    if ((intent.getPackage() != null
                                    && intent.getPackage().equals(OTHER_BROWSER_PACKAGE))
                            || intent.filterEquals(PackageManagerUtils.BROWSER_INTENT)) {
                        return Arrays.asList(newResolveInfo(OTHER_BROWSER_PACKAGE));
                    }

                    String targetPackage =
                            mResolveToTrustedCaller ? TRUSTED_CCT_PACKAGE : mNonBrowserPackageName;

                    // Behave as though play store is not installed - this matches bot emulator
                    // images.
                    if (targetsPlay(intent)) return null;

                    if (mHostToMatch != null
                            && intent.getData() != null
                            && mHostToMatch.equals(intent.getData().getHost())
                            && (mHostPathToMatch == null
                                    || mHostPathToMatch.equals(intent.getData().getPath()))) {
                        ResolveInfo info =
                                newResolveInfo(
                                        mHostTargetPackage != null
                                                ? mHostTargetPackage
                                                : targetPackage);
                        info.filter = mFilterForHostMatch;
                        return Arrays.asList(info);
                    }

                    if ((flags & PackageManager.MATCH_DEFAULT_ONLY) == 0
                            && mNonDefaultOnlyHostToMatch != null
                            && intent.getData() != null
                            && mNonDefaultOnlyHostToMatch.equals(intent.getData().getHost())
                            && (mNonDefaultOnlyPathToMatch == null
                                    || mNonDefaultOnlyPathToMatch.equals(
                                            intent.getData().getPath()))) {
                        String nonDefaultPackage =
                                mNonDefaultOnlyTargetPackage != null
                                        ? mNonDefaultOnlyTargetPackage
                                        : targetPackage;
                        ResolveInfo info = newResolveInfo(nonDefaultPackage);
                        info.filter = mFilterForNonDefaultOnlyHostMatch;
                        return Arrays.asList(info);
                    }

                    if (mSchemeToMatch != null
                            && intent.getScheme() != null
                            && intent.getScheme().equals(mSchemeToMatch)) {
                        ResolveInfo info = newResolveInfo(targetPackage);
                        info.filter = mFilterForSchemeMatch;
                        return Arrays.asList(info);
                    }

                    return TestContext.super
                            .getPackageManager()
                            .queryIntentActivities(intent, flags);
                }

                @Override
                public ResolveInfo resolveActivity(Intent intent, int flags) {
                    if (intent.getPackage() != null
                            && intent.getPackage().equals(OTHER_BROWSER_PACKAGE)) {
                        if (mResolveToNonBrowserPackage) {
                            return newResolveInfo(mNonBrowserPackageName);
                        }
                        return newResolveInfo(OTHER_BROWSER_PACKAGE);
                    }

                    String targetPackage =
                            mResolveToTrustedCaller ? TRUSTED_CCT_PACKAGE : mNonBrowserPackageName;

                    if (mSchemeToMatch != null
                            && intent.getScheme() != null
                            && intent.getScheme().equals(mSchemeToMatch)) {
                        ResolveInfo info = newResolveInfo(targetPackage);
                        info.filter = mFilterForSchemeMatch;
                        return info;
                    }

                    // Behave as though play store is not installed - this matches bot emulator
                    // images.
                    if (targetsPlay(intent)) return null;

                    return TestContext.super.getPackageManager().resolveActivity(intent, flags);
                }
            };
        }
    }

    private ActivityMonitor mActivityMonitor;
    private EmbeddedTestServer mTestServer;
    private TestContext mTestContext;
    private String mNonBrowserPackageName;

    @Before
    public void setUp() throws Exception {
        mTabbedActivityTestRule.getEmbeddedTestServerRule().setServerUsesHttps(true);
        mNonBrowserPackageName = getNonBrowserPackageName();
        mTestContext =
                new TestContext(ContextUtils.getApplicationContext(), mNonBrowserPackageName);
        ContextUtils.initApplicationContextForTests(mTestContext);
        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataScheme(EXTERNAL_APP_SCHEME);
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestServer = mTabbedActivityTestRule.getTestServer();
        mTestContext.setIntentFilterForScheme(EXTERNAL_APP_SCHEME, filter);
        ModalDialogView.disableButtonTapProtectionForTesting();
    }

    @After
    public void tearDown() {
        // Remove the monitor so Instrumentation's mActivityMonitors list no longer retains
        // the ActivityMonitor (which holds onto the last matched CustomTabActivity via
        // mLastActivity, leaking the destroyed Activity through the JUnit runner).
        if (mActivityMonitor != null) {
            InstrumentationRegistry.getInstrumentation().removeMonitor(mActivityMonitor);
            mActivityMonitor = null;
        }
        // Tests that register a WebAPK (e.g. testNonDefaultOnlyWebApkLaunchesOnRendererNavigation)
        // leave it in WebappRegistry's in-memory map, which would leak into subsequent batched
        // tests. Reset the registry so each test starts from a clean state.
        ThreadUtils.runOnUiThreadBlocking(WebappRegistry::refreshSharedPrefsForTesting);
    }

    private void registerTestWebApk(String webappId, String startUrl, String scope)
            throws Exception {
        TestFetchStorageCallback callback = new TestFetchStorageCallback();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebappRegistry.refreshSharedPrefsForTesting();
                    WebappRegistry.getInstance().register(webappId, callback);
                });
        callback.waitForCallback(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    callback.getStorage()
                            .updateFromWebappIntentDataProvider(
                                    new WebApkIntentDataProviderBuilder(
                                                    TEST_WEBAPK_PACKAGE_NAME, startUrl)
                                            .setScope(scope)
                                            .build());
                });
    }

    private Origin createExampleOrigin() {
        org.chromium.url.internal.mojom.Origin origin =
                new org.chromium.url.internal.mojom.Origin();
        origin.scheme = "https";
        origin.host = "example.com";
        origin.port = 80;
        return new Origin(origin);
    }

    private Intent getCustomTabFromChromeIntent(final String url, final boolean targetChrome) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                    intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    if (targetChrome) {
                        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
                    }
                    intent =
                            LaunchIntentDispatcher.createCustomTabActivityIntent(
                                    ApplicationProvider.getApplicationContext(), intent);
                    IntentUtils.addTrustedIntentExtras(intent);
                    return intent;
                });
    }

    private static class TestParams {
        public final String url;
        public final boolean needClick;
        public final boolean shouldLaunchExternalIntent;
        public boolean createsNewTab;
        public String expectedFinalUrl;
        public boolean shouldFailNavigation = true;
        public String clickTargetId;
        public @PageTransition int transition = PageTransition.LINK;
        public boolean willNavigateTwice;
        public boolean willLoadSubframe;

        TestParams(String url, boolean needClick, boolean shouldLaunchExternalIntent) {
            this.url = url;
            this.needClick = needClick;
            this.shouldLaunchExternalIntent = shouldLaunchExternalIntent;
            expectedFinalUrl = url;
        }
    }

    private OverrideUrlLoadingResult loadUrlAndWaitForIntentUrl(
            TestParams params, CtaPageStation sourcePage) throws Exception {
        AtomicReference<TabModelSelectorTabModelObserver> tabModelObserver =
                new AtomicReference<>();
        try {
            return loadUrlAndWaitForIntentUrlInternal(params, sourcePage, tabModelObserver);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        TabModelSelectorTabModelObserver observer = tabModelObserver.get();
                        if (observer != null) {
                            observer.destroy();
                        }
                    });
        }
    }

    private OverrideUrlLoadingResult loadUrlAndWaitForIntentUrlInternal(
            TestParams params,
            CtaPageStation sourcePage,
            AtomicReference<TabModelSelectorTabModelObserver> tabModelObserver)
            throws Exception {
        final CallbackHelper finishCallback = new CallbackHelper();
        final CallbackHelper failCallback = new CallbackHelper();
        final CallbackHelper destroyedCallback = new CallbackHelper();
        final CallbackHelper newTabCallback = new CallbackHelper();
        final CallbackHelper loadCallback = new CallbackHelper();

        final Tab tab = sourcePage.getTab();
        final Holder<@Nullable Tab> latestTabHolder = new Holder<>(null);

        AtomicReference<OverrideUrlLoadingResult> lastResultValue = new AtomicReference<>();

        latestTabHolder.value = tab;

        Callback<Pair<GURL, OverrideUrlLoadingResult>> resultCallback =
                (Pair<GURL, OverrideUrlLoadingResult> result) -> {
                    if (result.first.getSpec().equals(params.url)) return;
                    // Ignore the NO_OVERRIDE that comes asynchronously after clobbering the tab.
                    if (lastResultValue.get() != null
                            && lastResultValue.get().getResultType()
                                    == OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB
                            && result.second.getResultType()
                                    == OverrideUrlLoadingResultType.NO_OVERRIDE) {
                        return;
                    }
                    lastResultValue.set(result.second);
                };

        InterceptNavigationDelegateImpl.setResultCallbackForTesting(resultCallback);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(
                            new TestTabObserver(
                                    finishCallback, destroyedCallback, failCallback, loadCallback));

                    tabModelObserver.set(
                            new TabModelSelectorTabModelObserver(
                                    sourcePage.getActivity().getTabModelSelector()) {
                                @Override
                                public void didAddTab(
                                        Tab newTab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    Assert.assertTrue(params.createsNewTab);
                                    latestTabHolder.value = newTab;
                                    newTabCallback.notifyCalled();
                                    loadCallback.notifyCalled();
                                    newTab.addObserver(
                                            new TestTabObserver(
                                                    finishCallback,
                                                    destroyedCallback,
                                                    failCallback,
                                                    loadCallback));
                                    TestChildFrameNavigationObserver
                                            .createAndAttachToNativeWebContents(
                                                    newTab.getWebContents(),
                                                    failCallback,
                                                    finishCallback,
                                                    loadCallback);
                                }
                            });

                    TestChildFrameNavigationObserver.createAndAttachToNativeWebContents(
                            tab.getWebContents(), failCallback, finishCallback, loadCallback);
                });

        LoadUrlParams loadParams = new LoadUrlParams(params.url, params.transition);
        if (params.transition == PageTransition.LINK
                || params.transition == PageTransition.FORM_SUBMIT) {
            loadParams.setIsRendererInitiated(true);
            loadParams.setInitiatorOrigin(createExampleOrigin());
        }
        int preClickFinishTarget = params.willLoadSubframe ? 2 : 1;
        sourcePage
                .runOnUiThreadTo(() -> tab.loadUrl(loadParams))
                .withTimeout(PRE_CLICK_LOAD_TIMEOUT_MS)
                .reach(
                        WebPageStation.newBuilder()
                                .inSameTab(sourcePage)
                                .andWaitFor(
                                        new PageLoadStoppedCondition(
                                                tab, /* expectedUrl= */ null)));
        if (finishCallback.getCallCount() < preClickFinishTarget) {
            finishCallback.waitForCallback(0, preClickFinishTarget, 20, TimeUnit.SECONDS);
        }

        if (params.needClick) {
            int loadCount = loadCallback.getCallCount();
            doClick(params.clickTargetId, tab);
            try {
                // Some tests have a long delay before starting the load.
                loadCallback.waitForCallback(loadCount, 1, 20, TimeUnit.SECONDS);
            } catch (TimeoutException ex) {
                // Non-subframe clicks shouldn't be flaky.
                if (!params.willLoadSubframe) {
                    throw ex;
                }
                // Subframe clicks are flaky so re-try them if nothing started loading.
                doClick(params.clickTargetId, tab);
            }
        }

        if (params.willNavigateTwice && finishCallback.getCallCount() < preClickFinishTarget + 1) {
            finishCallback.waitForCallback(preClickFinishTarget, 1, 20, TimeUnit.SECONDS);
        }

        if (params.createsNewTab) {
            newTabCallback.waitForCallback("New Tab was not created.", 0, 1, 20, TimeUnit.SECONDS);
        }

        if (params.createsNewTab && !params.shouldLaunchExternalIntent) {
            // The new tab URL is sometimes empty and not strictly linked to the interactable state.
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                GURL.isEmptyOrInvalid(latestTabHolder.value.getUrl()),
                                Matchers.is(false));
                    });
            Tab newTab = latestTabHolder.value;
            Outcome.waitFor(
                            new PageInteractableOrHiddenCondition(() -> newTab),
                            new PageHitTestDataCondition(() -> newTab))
                    .await();
        }

        if (params.shouldFailNavigation) {
            failCallback.waitForCallback("Navigation didn't fail.", 0, 1, 20, TimeUnit.SECONDS);
        }

        boolean hasFallbackUrl =
                params.expectedFinalUrl != null
                        && !TextUtils.equals(params.url, params.expectedFinalUrl);

        int finalFinishTarget =
                preClickFinishTarget + (params.willNavigateTwice || hasFallbackUrl ? 1 : 0);
        if (hasFallbackUrl && finishCallback.getCallCount() < finalFinishTarget) {
            finishCallback.waitForCallback(
                    "Fallback URL is not loaded", finalFinishTarget - 1, 1, 20, TimeUnit.SECONDS);
        }

        // For sub frames, the |loadFailCallback| run through different threads
        // from the ExternalNavigationHandler. As a result, there is no guarantee
        // when url override result would come.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(lastResultValue.get(), Matchers.notNullValue());
                    // Note that we do not distinguish between OVERRIDE_WITH_NAVIGATE_TAB
                    // and NO_OVERRIDE since tab clobbering will eventually lead to NO_OVERRIDE.
                    // in the tab. Rather, we check the final URL to distinguish between
                    // fallback and normal navigation. See crbug.com/40417893 for more.
                    Tab latestTab = latestTabHolder.value;
                    if (params.shouldLaunchExternalIntent) {
                        Criteria.checkThat(
                                lastResultValue.get().getResultType(),
                                Matchers.is(
                                        OverrideUrlLoadingResultType
                                                .OVERRIDE_WITH_EXTERNAL_INTENT));
                    } else {
                        Criteria.checkThat(
                                lastResultValue.get().getResultType(),
                                Matchers.not(
                                        OverrideUrlLoadingResultType
                                                .OVERRIDE_WITH_EXTERNAL_INTENT));
                    }
                    if (params.expectedFinalUrl == null) return;
                    if (params.createsNewTab && params.shouldLaunchExternalIntent) {
                        Criteria.checkThat(
                                tab.getUrl().getSpec(), Matchers.is(params.expectedFinalUrl));
                    } else {
                        Criteria.checkThat(
                                latestTab.getUrl().getSpec(), Matchers.is(params.expectedFinalUrl));
                    }
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        if (params.createsNewTab && params.shouldLaunchExternalIntent) {
            destroyedCallback.waitForCallback(
                    "Intercepted new tab wasn't destroyed.", 0, 1, 20, TimeUnit.SECONDS);
        }

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityMonitor.getHits(),
                            Matchers.is(params.shouldLaunchExternalIntent ? 1 : 0));
                    Criteria.checkThat(
                            finishCallback.getCallCount(), Matchers.is(finalFinishTarget));
                });
        Assert.assertEquals(params.shouldFailNavigation ? 1 : 0, failCallback.getCallCount());

        return lastResultValue.get();
    }

    private void doClick(String targetId, Tab tab) throws Exception {
        if (targetId == null) {
            TouchCommon.singleClickView(tab.getView());
        } else {
            DOMUtils.clickNode(mTabbedActivityTestRule.getWebContents(), targetId);
        }
    }

    private PropertyModel getCurrentExternalNavigationMessage() throws Exception {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeActivity activity = mTabbedActivityTestRule.getActivity();
                    if (activity == null) activity = mCustomTabActivityRule.getActivity();
                    MessageDispatcher messageDispatcher =
                            MessageDispatcherProvider.from(activity.getWindowAndroid());
                    List<MessageStateHandler> messages =
                            MessagesTestHelper.getEnqueuedMessages(
                                    messageDispatcher, MessageIdentifier.EXTERNAL_NAVIGATION);
                    if (messages.isEmpty()) return null;
                    Assert.assertEquals(1, messages.size());
                    return MessagesTestHelper.getCurrentMessage(messages.get(0));
                });
    }

    private void assertMessagePresent() throws Exception {
        PackageManager pm = ContextUtils.getApplicationContext().getPackageManager();
        ApplicationInfo applicationInfo = pm.getApplicationInfo(mNonBrowserPackageName, 0);
        CharSequence label = pm.getApplicationLabel(applicationInfo);

        PropertyModel message = getCurrentExternalNavigationMessage();
        Assert.assertNotNull(message);
        assertThat(
                message.get(MessageBannerProperties.TITLE),
                Matchers.containsString(label.toString()));
        assertThat(
                message.get(MessageBannerProperties.DESCRIPTION).toString(),
                Matchers.containsString(label.toString()));
        Assert.assertNotNull(message.get(MessageBannerProperties.ICON));
    }

    private String getSubframeNavigationUrl(
            String subframeTargetUrl,
            @NavigationType int navigationType,
            @SandboxType int sandboxType) {
        // The replace_text parameters for SUBFRAME_NAVIGATION_CHILD, which is loaded in
        // the iframe in SUBFRAME_NAVIGATION_PARENT, have to go through the
        // embedded test server twice and, as such, have to be base64-encoded twice.
        byte[] paramBase64Name = ApiCompatibilityUtils.getBytesUtf8("PARAM_BASE64_NAME");
        byte[] base64ParamSubframeUrl =
                Base64.encode(
                        ApiCompatibilityUtils.getBytesUtf8("PARAM_SUBFRAME_URL"), Base64.URL_SAFE);
        byte[] paramBase64Value = ApiCompatibilityUtils.getBytesUtf8("PARAM_BASE64_VALUE");
        byte[] base64SubframeUrl =
                Base64.encode(
                        ApiCompatibilityUtils.getBytesUtf8(subframeTargetUrl), Base64.URL_SAFE);

        byte[] paramNavType = ApiCompatibilityUtils.getBytesUtf8("PARAM_BLANK");
        byte[] valBlank = ApiCompatibilityUtils.getBytesUtf8("_blank");
        byte[] valTop = ApiCompatibilityUtils.getBytesUtf8("_top");

        String url = SUBFRAME_NAVIGATION_PARENT;
        if (sandboxType == SandboxType.FRAME) {
            url = SUBFRAME_NAVIGATION_PARENT_SANDBOX;
        } else if (sandboxType == SandboxType.CSP) {
            url = SUBFRAME_NAVIGATION_PARENT_CSP_SANDBOX;
        }

        String navType = "";
        if (navigationType == NavigationType.BLANK) {
            navType = Base64.encodeToString(valBlank, Base64.URL_SAFE);
        } else if (navigationType == NavigationType.TOP) {
            navType = Base64.encodeToString(valTop, Base64.URL_SAFE);
        }

        return mTestServer.getURL(
                url
                        + "?replace_text="
                        + Base64.encodeToString(paramBase64Name, Base64.URL_SAFE)
                        + ":"
                        + Base64.encodeToString(base64ParamSubframeUrl, Base64.URL_SAFE)
                        + "&replace_text="
                        + Base64.encodeToString(paramBase64Value, Base64.URL_SAFE)
                        + ":"
                        + Base64.encodeToString(base64SubframeUrl, Base64.URL_SAFE)
                        + "&replace_text="
                        + Base64.encodeToString(paramNavType, Base64.URL_SAFE)
                        + ":"
                        + navType);
    }

    private String getUrlWithParam(String url, String paramNewUrl) {
        byte[] paranName = ApiCompatibilityUtils.getBytesUtf8("PARAM_URL");
        byte[] value = ApiCompatibilityUtils.getBytesUtf8(paramNewUrl);
        return mTestServer.getURL(url)
                + "?replace_text="
                + Base64.encodeToString(paranName, Base64.URL_SAFE | Base64.NO_WRAP)
                + ":"
                + Base64.encodeToString(value, Base64.URL_SAFE | Base64.NO_WRAP);
    }

    private String getNonBrowserPackageName() {
        List<PackageInfo> packages =
                ContextUtils.getApplicationContext().getPackageManager().getInstalledPackages(0);
        if (packages == null || packages.isEmpty()) {
            return "";
        }

        return packages.get(0).packageName;
    }

    private void maybeCleanupIncognitoWindow(ChromeTabbedActivity activity) {
        if (activity.isIncognitoWindow()) {
            ApplicationTestUtils.finishActivity(activity);
        }
    }

    @Test
    @SmallTest
    public void testNavigationFromTimer() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        loadUrlAndWaitForIntentUrl(
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_TIMEOUT_PAGE), false, false),
                ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromTimerInSubFrame() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_TIMEOUT_PARENT_FRAME_PAGE),
                        false,
                        false);
        params.willLoadSubframe = true;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromUserGesture() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        loadUrlAndWaitForIntentUrl(
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_USER_GESTURE_PAGE), true, true),
                ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromUserGestureInSubFrame() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_USER_GESTURE_PARENT_FRAME_PAGE),
                        true,
                        true);
        params.willLoadSubframe = true;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromXHRCallback() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        loadUrlAndWaitForIntentUrl(
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_XHR_CALLBACK_PAGE), true, true),
                ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromXHRCallbackInSubFrame() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_XHR_CALLBACK_PARENT_FRAME_PAGE),
                        true,
                        true);
        params.willLoadSubframe = true;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromXHRCallbackAndShortTimeout() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        loadUrlAndWaitForIntentUrl(
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_XHR_CALLBACK_AND_SHORT_TIMEOUT_PAGE),
                        true,
                        true),
                ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationFromXHRCallbackAndLostActivation() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        loadUrlAndWaitForIntentUrl(
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_XHR_CALLBACK_AND_LOST_ACTIVATION_PAGE),
                        true,
                        true),
                ctaPage);
    }

    @Test
    @SmallTest
    // https://crbug.com/427139583: Disabled on Desktop because this test expects an async
    // navigation
    // prompt for a same-tab navigation, which is silently blocked in Desktop mode.
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testNavigationFromXHRCallbackAndLostActivationLongTimeout() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        final Tab tab = mTabbedActivityTestRule.getActivityTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> RedirectHandlerTabHelper.swapHandlerForTesting(tab, mSpyRedirectHandler));
        // This is a little fragile to code changes, but better than waiting 15 real seconds.
        Mockito.doReturn(SystemClock.elapsedRealtime()) // Initial Navigation create
                .doReturn(SystemClock.elapsedRealtime()) // Initial Navigation shouldOverride
                .doReturn(SystemClock.elapsedRealtime()) // XHR Navigation create
                .doReturn(
                        SystemClock.elapsedRealtime()
                                + RedirectHandler.NAVIGATION_CHAIN_TIMEOUT_MILLIS
                                + 1) // xhr callback
                .when(mSpyRedirectHandler)
                .currentRealtime();

        OverrideUrlLoadingResult result =
                loadUrlAndWaitForIntentUrl(
                        new TestParams(
                                mTestServer.getURL(
                                        NAVIGATION_FROM_XHR_CALLBACK_AND_LOST_ACTIVATION_PAGE),
                                true,
                                false),
                        ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_ASYNC_ACTION, result.getResultType());

        assertMessagePresent();
    }

    @Test
    @SmallTest
    public void testNavigationWithFallbackURL() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        String originalUrl =
                mTestServer.getURL(
                        NAVIGATION_WITH_FALLBACK_URL_PAGE
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_FALLBACK_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(fallbackUrl),
                                        Base64.URL_SAFE));
        TestParams params = new TestParams(originalUrl, true, false);
        params.expectedFinalUrl = fallbackUrl;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    @EnableFeatures({ChromeFeatureList.GLIC})
    public void testNavigationWithFallbackURL_ActorTaskShouldBlock() throws Exception {
        GlicEnabling.setEnabledForTesting(true);
        ActorKeyedService mockActorService = Mockito.mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(mockActorService);
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        // The current tab is attached to an active ActorTask.
        when(mockActorService.getActiveTaskIdOnTab(ctaPage.getTab().getId())).thenReturn(123);

        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        // Load a URL with a valid intent scheme and a fallback URL.
        String originalUrl =
                mTestServer.getURL(
                        NAVIGATION_WITH_FALLBACK_URL_VALID_SCHEME_PAGE
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_FALLBACK_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(fallbackUrl),
                                        Base64.URL_SAFE));
        // Because the tab is being used by ActorTask we shouldn't launch an external intent.
        TestParams params =
                new TestParams(
                        originalUrl,
                        /* needClick= */ true,
                        /* shouldLaunchExternalIntent= */ false);
        // We should open the fallback URL instead.
        params.expectedFinalUrl = fallbackUrl;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testNavigationWithFallbackURLInSubFrame() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        String subframeUrl =
                "intent://test/#Intent;scheme=badscheme;S.browser_fallback_url="
                        + fallbackUrl
                        + ";end";
        String originalUrl =
                getSubframeNavigationUrl(subframeUrl, NavigationType.SELF, SandboxType.NONE);

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final CallbackHelper subframeRedirect = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        Assert.assertEquals(originalUrl, navigation.getUrl().getSpec());
                    }

                    @Override
                    public void onDidRedirectNavigation(Tab tab, NavigationHandle navigation) {
                        Assert.assertFalse(navigation.isInPrimaryMainFrame());
                        Assert.assertEquals(fallbackUrl, navigation.getUrl().getSpec());
                        subframeRedirect.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                });

        // Fallback URL from a subframe will not trigger main navigation.
        TestParams params = new TestParams(originalUrl, true, false);
        params.willLoadSubframe = true;
        params.shouldFailNavigation = false;
        params.willNavigateTwice = true;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
        subframeRedirect.waitForOnly();
    }

    @Test
    @SmallTest
    public void testOpenWindowFromUserGesture() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(mTestServer.getURL(OPEN_WINDOW_FROM_USER_GESTURE_PAGE), true, true);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testOpenWindowFromLinkUserGesture() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(
                        getUrlWithParam(OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE, EXTERNAL_APP_URL),
                        true,
                        true);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testOpenWindowFromSvgUserGesture() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(
                        mTestServer.getURL(OPEN_WINDOW_FROM_SVG_USER_GESTURE_PAGE), true, true);
        params.createsNewTab = true;
        params.clickTargetId = "link";
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @SmallTest
    public void testRedirectionFromIntentColdNoTask() throws Exception {
        Context context = ContextUtils.getApplicationContext();
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse(mTestServer.getURL(NAVIGATION_FROM_JAVA_REDIRECTION_PAGE)));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        ChromeTabbedActivity activity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> context.startActivity(intent));
        mTabbedActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);
    }

    @Test
    @SmallTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511287942
    public void testRedirectionFromIntentColdWithTask() throws Exception {
        // Set up task with finished ChromeActivity.
        Context context = ContextUtils.getApplicationContext();
        mTabbedActivityTestRule.startOnBlankPage();
        mTabbedActivityTestRule.getActivity().finish();
        ApplicationTestUtils.waitForActivityState(
                mTabbedActivityTestRule.getActivity(), Stage.DESTROYED);

        // Fire intent into existing task.
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse(mTestServer.getURL(NAVIGATION_FROM_JAVA_REDIRECTION_PAGE)));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        ChromeTabbedActivity activity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> context.startActivity(intent));
        mTabbedActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        CriteriaHelper.pollUiThread(
                () -> AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
    }

    @Test
    @SmallTest
    public void testRedirectionFromIntentWarm() throws Exception {
        HistogramWatcher redirectWatcher =
                HistogramWatcher.newSingleRecordWatcher(INTENT_LAUNCH_FROM_TAB_CREATION, true);
        Context context = ContextUtils.getApplicationContext();
        mTabbedActivityTestRule.startOnBlankPage();

        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse(mTestServer.getURL(NAVIGATION_FROM_JAVA_REDIRECTION_PAGE)));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        context.startActivity(intent);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        redirectWatcher.assertExpected();
        CriteriaHelper.pollUiThread(
                () -> AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
    }

    @Test
    @LargeTest
    public void testCctRedirectFromIntentUriStaysInChrome_InIncognito() throws Exception {
        var initialCtaPage = mTabbedActivityTestRule.startOnBlankPage();
        // This will cause getActivityTab() in loadUrlAndWaitForIntentUrl to return an incognito tab
        // instead.
        IncognitoNewTabPageStation incognitoPage = initialCtaPage.openNewIncognitoTabOrWindowFast();
        ChromeTabbedActivity incognitoActivity = incognitoPage.getActivity();

        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        String fallbackUrlWithoutScheme = fallbackUrl.replace("https://", "");
        String originalUrl =
                mTestServer.getURL(
                        NAVIGATION_TO_CCT_FROM_INTENT_URI
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_FALLBACK_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(
                                                fallbackUrlWithoutScheme),
                                        Base64.URL_SAFE));
        TestParams params = new TestParams(originalUrl, true, false);
        params.expectedFinalUrl = fallbackUrl;
        loadUrlAndWaitForIntentUrl(params, incognitoPage);

        // Cleanup newly created incognito window when applicable.
        maybeCleanupIncognitoWindow(incognitoActivity);
    }

    @Test
    @LargeTest
    public void testIntentURIWithFileSchemeDoesNothing() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String targetUrl =
                "intent:///x.mhtml#Intent;package=org.chromium.chrome.tests;"
                        + "action=android.intent.action.VIEW;scheme=file;end;";
        String url = getUrlWithParam(OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE, targetUrl);
        TestParams params = new TestParams(url, true, false);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testIntentURIWithMixedCaseFileSchemeDoesNothing() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String targetUrl =
                "intent:///x.mhtml#Intent;package=org.chromium.chrome.tests;"
                        + "action=android.intent.action.VIEW;scheme=FiLe;end;";
        String url = getUrlWithParam(OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE, targetUrl);
        TestParams params = new TestParams(url, true, false);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testIntentURIWithNoSchemeDoesNothing() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String targetUrl =
                "intent:///x.mhtml#Intent;package=org.chromium.chrome.tests;"
                        + "action=android.intent.action.VIEW;end;";
        String url = getUrlWithParam(OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE, targetUrl);
        TestParams params = new TestParams(url, true, false);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testIntentURIWithEmptySchemeDoesNothing() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String targetUrl =
                "intent:///x.mhtml#Intent;package=org.chromium.chrome.tests;"
                        + "action=android.intent.action.VIEW;scheme=;end;";
        String url = getUrlWithParam(OPEN_WINDOW_FROM_LINK_USER_GESTURE_PAGE, targetUrl);
        TestParams params = new TestParams(url, true, false);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testSubframeLoadCannotLaunchPlayApp() throws Exception {
        String fallbackUrl = "https://play.google.com/store/apps/details?id=com.android.chrome";
        String mainUrl = mTestServer.getURL(SUBFRAME_REDIRECT_WITH_PLAY_FALLBACK);
        String redirectUrl = mTestServer.getURL(HELLO_PAGE);
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final CallbackHelper subframeExternalProtocol = new CallbackHelper();
        final CallbackHelper subframeRedirect = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        Assert.assertEquals(mainUrl, navigation.getUrl().getSpec());
                    }

                    @Override
                    public void onDidRedirectNavigation(Tab tab, NavigationHandle navigation) {
                        Assert.assertFalse(navigation.isInPrimaryMainFrame());
                        Assert.assertEquals(redirectUrl, navigation.getUrl().getSpec());
                        subframeRedirect.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);

                    InterceptNavigationDelegateClientImpl client =
                            InterceptNavigationDelegateClientImpl.createForTesting(tab);
                    InterceptNavigationDelegateImpl delegate =
                            new InterceptNavigationDelegateImpl(client) {
                                @Override
                                public GURL handleSubframeExternalProtocol(
                                        GURL escapedUrl,
                                        @PageTransition int transition,
                                        boolean hasUserGesture,
                                        Origin initiatorOrigin) {
                                    GURL target =
                                            super.handleSubframeExternalProtocol(
                                                    escapedUrl,
                                                    transition,
                                                    hasUserGesture,
                                                    initiatorOrigin);
                                    Assert.assertEquals(fallbackUrl, target.getSpec());
                                    subframeExternalProtocol.notifyCalled();
                                    // We can't actually load the play store URL in tests.
                                    return new GURL(redirectUrl);
                                }
                            };
                    client.initializeWithDelegate(delegate);
                    delegate.setExternalNavigationHandler(
                            new ExternalNavigationHandler(new ExternalNavigationDelegateImpl(tab)));
                    delegate.associateWithWebContents(tab.getWebContents());
                    InterceptNavigationDelegateTabHelper.setDelegateForTesting(tab, delegate);
                });

        TestParams params = new TestParams(mainUrl, false, false);
        params.willNavigateTwice = true;
        params.willLoadSubframe = true;
        params.shouldFailNavigation = false;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
        subframeExternalProtocol.waitForOnly();
        subframeRedirect.waitForOnly();
    }

    private void runRedirectToOtherBrowserTest(Instrumentation.ActivityResult chooserResult) {
        Context context = ContextUtils.getApplicationContext();
        String targetUrl = getRedirectToOtherBrowserUrl();
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(targetUrl));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        IntentFilter filter = new IntentFilter(Intent.ACTION_PICK_ACTIVITY);
        Instrumentation.ActivityMonitor monitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(filter, chooserResult, true);

        ChromeTabbedActivity activity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> context.startActivity(intent));
        mTabbedActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(monitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        InstrumentationRegistry.getInstrumentation().removeMonitor(monitor);
    }

    private String getRedirectToOtherBrowserUrl() {
        // Strip off the "https:" for intent scheme formatting.
        String redirectUrl = mTestServer.getURL(HELLO_PAGE).substring(6);
        byte[] param = ApiCompatibilityUtils.getBytesUtf8("PARAM_URL");
        byte[] value = ApiCompatibilityUtils.getBytesUtf8(redirectUrl);
        return mTestServer.getURL(REDIRECT_TO_OTHER_BROWSER)
                + "?replace_text="
                + Base64.encodeToString(param, Base64.URL_SAFE)
                + ":"
                + Base64.encodeToString(value, Base64.URL_SAFE);
    }

    private IntentFilter createHelloIntentFilter() {
        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addDataScheme(UrlConstants.HTTPS_SCHEME);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataAuthority("127.0.0.1", null);
        filter.addDataPath(HELLO_PAGE, PatternMatcher.PATTERN_LITERAL);
        return filter;
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @EnableFeatures(ExternalIntentsFeatures.WEBAPK_SELF_OWNED_RENDERER_NAV_LAUNCH_NAME)
    // Same-tab navigations are not overridden in desktop windowing mode, so the WebAPK is not
    // launched and the navigation does not fail as this test expects. See crbug.com/481445778.
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testNonDefaultOnlyWebApkLaunchesOnRendererNavigation() throws Exception {
        runWebApkLaunchesOnRendererNavigationTest(/* targetBlankNotSelf= */ false);
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    @EnableFeatures(ExternalIntentsFeatures.WEBAPK_SELF_OWNED_RENDERER_NAV_LAUNCH_NAME)
    public void testNonDefaultOnlyWebApkLaunchesOnRendererNavigationInNewTab() throws Exception {
        runWebApkLaunchesOnRendererNavigationTest(/* targetBlankNotSelf= */ true);
    }

    // Shared body for the self-owned WebAPK renderer-navigation launch tests. Verifies that a
    // same-host renderer navigation from an out-of-scope page to an in-scope URL whose sole handler
    // is an unverified WebAPK (present only on the non-default resolve list, as on Android S+)
    // launches the WebAPK. The sole handler resolves to a real installed WebAPK
    // (org.chromium.webapk.test) so it passes WebApkValidator; the link-handling user toggle is
    // stubbed because the device has not verified the domain on Android S+. The non-default mock is
    // path-specific so the WebAPK resolves ONLY for the destination path (hello.html), NOT for the
    // source page path, making isNewSoleSelfOwnedWebApk true.
    //
    // When targetBlankNotSelf is true a new-tab (target=_blank) navigation is used instead of a
    // same-tab (target=_self) one.
    private void runWebApkLaunchesOnRendererNavigationTest(boolean targetBlankNotSelf)
            throws Exception {
        WebApkValidator.setDisableValidationForTesting(true);
        ExternalNavigationDelegateImpl.setIsWebApkLinkHandlingAllowedForTesting(true);
        registerTestWebApk("webapk-test", mTestServer.getURL(HELLO_PAGE), mTestServer.getURL("/"));

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addDataScheme(UrlConstants.HTTPS_SCHEME);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataAuthority("127.0.0.1", null);
        filter.addDataPath(HELLO_PAGE, PatternMatcher.PATTERN_LITERAL);
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setNonDefaultOnlyIntentFilterForHost(
                "127.0.0.1", HELLO_PAGE, filter, TEST_WEBAPK_PACKAGE_NAME);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        String urlExternal = mTestServer.getURL(HELLO_PAGE);
        String linkPage =
                targetBlankNotSelf
                        ? NAVIGATION_FROM_TARGET_BLANK_LINK
                        : NAVIGATION_FROM_TARGET_SELF_LINK;
        String url = getUrlWithParam(linkPage, urlExternal);
        TestParams testParams = new TestParams(url, true, true);
        testParams.createsNewTab = targetBlankNotSelf;
        testParams.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testRedirectToOtherBrowser_ChooseSelf() throws Exception {
        mTestContext.setResolveBrowserIntentToNonBrowserPackage(false);
        Intent result = new Intent(Intent.ACTION_CREATE_SHORTCUT);

        runRedirectToOtherBrowserTest(
                new Instrumentation.ActivityResult(Activity.RESULT_OK, result));

        // Wait for the target (data) URL to load in the tab.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mTabbedActivityTestRule.getActivityTab().getUrl().getSpec(),
                            Matchers.is(mTestServer.getURL(HELLO_PAGE)));
                });
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            RedirectHandlerTabHelper.getOrCreateHandlerFor(
                                            mTabbedActivityTestRule.getActivityTab())
                                    .shouldNotOverrideUrlLoading());
                });
    }

    @Test
    @LargeTest
    public void testRedirectToOtherBrowser_ChooseOther() throws Exception {
        mTestContext.setResolveBrowserIntentToNonBrowserPackage(false);
        IntentFilter filter = createHelloIntentFilter();
        Instrumentation.ActivityMonitor monitor =
                InstrumentationRegistry.getInstrumentation().addMonitor(filter, null, true);

        Intent result = new Intent(Intent.ACTION_VIEW);
        result.setComponent(new ComponentName(OTHER_BROWSER_PACKAGE, "activity"));

        runRedirectToOtherBrowserTest(
                new Instrumentation.ActivityResult(Activity.RESULT_OK, result));

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(monitor.getHits(), Matchers.is(1));
                });

        InstrumentationRegistry.getInstrumentation().removeMonitor(monitor);
    }

    @Test
    @LargeTest
    public void testRedirectToOtherBrowser_DefaultNonBrowserPackage() throws Exception {
        mTestContext.setResolveBrowserIntentToNonBrowserPackage(true);
        IntentFilter filter = createHelloIntentFilter();
        Instrumentation.ActivityMonitor viewMonitor =
                InstrumentationRegistry.getInstrumentation().addMonitor(filter, null, true);

        Context context = ContextUtils.getApplicationContext();
        String targetUrl = getRedirectToOtherBrowserUrl();
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(targetUrl));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        IntentFilter filter2 = new IntentFilter(Intent.ACTION_PICK_ACTIVITY);
        Instrumentation.ActivityMonitor pickActivityMonitor =
                InstrumentationRegistry.getInstrumentation().addMonitor(filter2, null, true);

        ChromeTabbedActivity activity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> context.startActivity(intent));
        mTabbedActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(viewMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        Assert.assertEquals(0, pickActivityMonitor.getHits());
        InstrumentationRegistry.getInstrumentation().removeMonitor(pickActivityMonitor);
        InstrumentationRegistry.getInstrumentation().removeMonitor(viewMonitor);
    }

    @Test
    @LargeTest
    @EnableFeatures({"BackForwardCache", "BackForwardCacheNoTimeEviction"})
    @DisableFeatures({"BackForwardCacheMemoryControls"})
    public void testNoRedirectWithBFCache() throws Exception {
        final CallbackHelper finishCallback = new CallbackHelper();
        final CallbackHelper pageLoadCallback = new CallbackHelper();
        final List<NavigationHandle> navigationHandles = new CopyOnWriteArrayList<>();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidFinishNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        navigationHandles.add(navigation);
                        finishCallback.notifyCalled();
                    }

                    @Override
                    public void onPageLoadFinished(Tab tab, GURL url) {
                        pageLoadCallback.notifyCalled();
                    }
                };
        String url = mTestServer.getURL(NAVIGATION_FROM_BFCACHE);
        mTabbedActivityTestRule.startOnUrl(url);

        // This test uses the back/forward cache, so return early if it's not enabled.
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.BACK_FORWARD_CACHE)) return;

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final RedirectHandler spyHandler =
                Mockito.spy(
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> RedirectHandlerTabHelper.getOrCreateHandlerFor(tab)));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                    RedirectHandlerTabHelper.swapHandlerForTesting(tab, spyHandler);
                });

        // Click link to go to second page and wait for its load to settle before navigating back.
        DOMUtils.clickNode(tab.getWebContents(), "link");
        finishCallback.waitForCallback(0);
        pageLoadCallback.waitForCallback(0);

        final CallbackHelper resultCallback = new CallbackHelper();
        AtomicInteger lastResultValue = new AtomicInteger(-1);
        InterceptNavigationDelegateImpl.setResultCallbackForTesting(
                (Pair<GURL, OverrideUrlLoadingResult> result) -> {
                    if (result.first.getSpec().equals(url)) return;
                    lastResultValue.set(result.second.getResultType());
                    resultCallback.notifyCalled();
                });

        // Press back to go back to first page with BFCache.
        ThreadUtils.runOnUiThreadBlocking(
                mTabbedActivityTestRule.getActivity().getOnBackPressedDispatcher()::onBackPressed);
        finishCallback.waitForCallback(1);
        Assert.assertTrue(navigationHandles.get(1).isPageActivation());
        Assert.assertTrue(navigationHandles.get(1).hasCommitted());
        // Page activations should clear the RedirectHandler so future navigations aren't part of
        // the same navigation chain.
        Mockito.verify(spyHandler, Mockito.times(1)).clear();

        // Page redirects to intent: URL.
        finishCallback.waitForCallback(2);
        resultCallback.waitForCallback(0);

        // With RedirectHandler state cleared, this should be treated as a navigation without a
        // user gesture, which will use a Message to ask the user if they would like to follow the
        // external navigation.
        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_ASYNC_ACTION, lastResultValue.get());
        Assert.assertTrue(navigationHandles.get(2).getUrl().getSpec().startsWith("intent://"));

        CriteriaHelper.pollInstrumentationThread(
                () -> getCurrentExternalNavigationMessage() != null);
    }

    @Test
    @LargeTest
    @EnableFeatures({BlinkFeatures.PRERENDER2})
    @DisableFeatures({BlinkFeatures.PRERENDER2_MEMORY_CONTROLS})
    public void testClearRedirectHandlerOnPageActivation() throws Exception {
        mTabbedActivityTestRule.startOnBlankPage();

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final CallbackHelper prerenderFinishCallback = new CallbackHelper();
        WebContentsObserver observer =
                new WebContentsObserver() {
                    @Override
                    public void didStopLoading(GURL url, boolean isKnownValid) {
                        prerenderFinishCallback.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    observer.observe(tab.getWebContents());
                });

        mTabbedActivityTestRule.loadUrl(mTestServer.getURL(NAVIGATION_FROM_PRERENDER));

        prerenderFinishCallback.waitForCallback(0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    RedirectHandlerTabHelper.swapHandlerForTesting(tab, mRedirectHandler);
                    observer.observe(null);
                });

        // Click page to load prerender.
        TouchCommon.singleClickView(tab.getView());

        // Page activations should clear the RedirectHandler so future navigations aren't part of
        // the same navigation chain.
        Mockito.verify(
                        mRedirectHandler,
                        Mockito.timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(1))
                .clear();
    }

    @Test
    @LargeTest
    public void testServerRedirectionFromIntent() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        final String redirectTargetUrl =
                "intent://test/#Intent;scheme=" + EXTERNAL_APP_SCHEME + ";end";
        final String redirectUrl = webServer.setRedirect("/302.html", redirectTargetUrl);

        Context context = ContextUtils.getApplicationContext();
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(redirectUrl));
        intent.setClassName(context, ChromeLauncherActivity.class.getName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        ChromeTabbedActivity activity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> context.startActivity(intent));
        mTabbedActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);
    }

    private void doTestIntentWithRedirectToApp(boolean targetsChrome, boolean addAllowLeaveExtra)
            throws Exception {
        final String redirectUrl = "https://example.com/path";
        final String initialUrl =
                mTestServer.getURL(
                        "/chrome/test/data/android/redirect/js_redirect.html"
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(redirectUrl),
                                        Base64.URL_SAFE));

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataAuthority("example.com", null);
        filter.addDataScheme("https");
        ActivityMonitor monitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("example.com", filter);

        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        AtomicInteger lastResultValue = new AtomicInteger();
        final CallbackHelper redirectTaken = new CallbackHelper();
        InterceptNavigationDelegateImpl.setResultCallbackForTesting(
                (Pair<GURL, OverrideUrlLoadingResult> result) -> {
                    if (!result.first.getSpec().equals(redirectUrl)) return;
                    lastResultValue.set(result.second.getResultType());
                    redirectTaken.notifyCalled();
                });

        Intent intent = getCustomTabFromChromeIntent(initialUrl, targetsChrome);

        if (addAllowLeaveExtra) {
            intent.putExtra(CustomTabsIntent.EXTRA_SEND_TO_EXTERNAL_DEFAULT_HANDLER, true);
        }

        mCustomTabActivityRule.launchActivity(intent);

        if (!targetsChrome || addAllowLeaveExtra) {
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(monitor.getHits(), Matchers.is(1));
                    },
                    10000L,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            CriteriaHelper.pollUiThread(
                    () -> AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
        } else {
            redirectTaken.waitForOnly(10, TimeUnit.SECONDS);
            Assert.assertEquals(OverrideUrlLoadingResultType.NO_OVERRIDE, lastResultValue.get());
            Assert.assertFalse(
                    AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
            Assert.assertEquals(0, monitor.getHits());
        }
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    public void testIntentWithRedirectToApp_TargetsChrome() throws Exception {
        doTestIntentWithRedirectToApp(true, false);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testIntentWithRedirectToApp_TargetsChrome_AllowedToLeave() throws Exception {
        doTestIntentWithRedirectToApp(true, true);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testIntentWithRedirectToApp() throws Exception {
        doTestIntentWithRedirectToApp(false, false);
    }

    @Test
    @LargeTest
    public void testExternalNavigationMessage() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        TestParams params =
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_LONG_TIMEOUT), true, false);
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_ASYNC_ACTION, result.getResultType());

        assertMessagePresent();
    }

    @Test
    @LargeTest
    public void testRedirectFromBookmark() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String url = mTestServer.getURL(NAVIGATION_FROM_TIMEOUT_PAGE);
        TestParams params = new TestParams(url, false, false);
        params.transition = PageTransition.AUTO_BOOKMARK;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_ASYNC_ACTION, result.getResultType());
        assertMessagePresent();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TextView button =
                            mTabbedActivityTestRule
                                    .getActivity()
                                    .findViewById(R.id.message_primary_button);
                    button.performClick();
                });
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                    Criteria.checkThat(
                            mTabbedActivityTestRule
                                    .getActivityTab()
                                    .getUrl()
                                    .getSpec(),
                            Matchers.is("about:blank"));
                });
    }

    @Test
    @LargeTest
    public void testRedirectFromBookmarkWithFallback() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        String originalUrl =
                mTestServer.getURL(
                        NAVIGATION_FROM_TIMEOUT_WITH_FALLBACK_PAGE
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_FALLBACK_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(fallbackUrl),
                                        Base64.URL_SAFE));

        TestParams params = new TestParams(originalUrl, false, false);
        params.transition = PageTransition.AUTO_BOOKMARK;
        params.expectedFinalUrl = fallbackUrl;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
        Assert.assertNull(getCurrentExternalNavigationMessage());
    }

    @Test
    @LargeTest
    public void testRedirectFromCctSpeculation() throws Exception {
        final String url = mTestServer.getURL(NAVIGATION_FROM_PAGE_SHOW);
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ContextUtils.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        final var sessionHolder =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(sessionHolder.getToken()));

        connection.setCanUseHiddenTabForSession(sessionHolder, true);
        Assert.assertTrue(
                connection.mayLaunchUrl(sessionHolder.getToken(), Uri.parse(url), null, null));
        CustomTabsTestUtils.ensureCompletedSpeculationForUrl(url);

        // Can't wait for Activity startup as we close so fast the polling is flaky.
        mCustomTabActivityRule.launchActivity(intent);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testRedirectFromCctEarlyNav() throws Exception {
        final String url = mTestServer.getURL(NAVIGATION_FROM_JAVA_REDIRECTION_PAGE);
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ContextUtils.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);

        final var sessionHolder =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(sessionHolder.getToken()));

        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        // Can't wait for Activity startup as we close so fast the polling is flaky.
        mCustomTabActivityRule.launchActivity(intent);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        CriteriaHelper.pollUiThread(
                () -> AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
    }

    @Test
    @LargeTest
    public void testRedirectToTrustedCaller() throws Exception {
        final String url = mTestServer.getURL(HELLO_PAGE);
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        Context context = ContextUtils.getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, url);
        final var sessionHolder =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        Assert.assertTrue(connection.newSession(sessionHolder.getToken()));
        connection.overridePackageNameForSessionForTesting(sessionHolder, TRUSTED_CCT_PACKAGE);

        mCustomTabActivityRule.startCustomTabActivityWithIntent(intent);

        final Tab tab = mCustomTabActivityRule.getActivityTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> RedirectHandlerTabHelper.swapHandlerForTesting(tab, mSpyRedirectHandler));

        mCustomTabActivityRule.loadUrl(
                mTestServer.getURL(NAVIGATION_FROM_XHR_CALLBACK_AND_SHORT_TIMEOUT_PAGE));

        // This is a little fragile to code changes, but better than waiting 15 real seconds.
        Mockito.doReturn(SystemClock.elapsedRealtime()) // XHR Navigation create
                .doReturn(SystemClock.elapsedRealtime()) // XHR callback navigation create
                .doReturn(
                        SystemClock.elapsedRealtime()
                                + RedirectHandler.NAVIGATION_CHAIN_TIMEOUT_MILLIS
                                + 1) // xhr callback
                .doReturn(SystemClock.elapsedRealtime()) // XHR Navigation create
                .doReturn(SystemClock.elapsedRealtime()) // XHR callback navigation create
                .doReturn(
                        SystemClock.elapsedRealtime()
                                + RedirectHandler.NAVIGATION_CHAIN_TIMEOUT_MILLIS
                                + 1) // xhr callback
                .when(mSpyRedirectHandler)
                .currentRealtime();

        TouchCommon.singleClickView(tab.getView());
        // Wait for blocked Message to show.
        CriteriaHelper.pollInstrumentationThread(
                () -> getCurrentExternalNavigationMessage() != null);
        Assert.assertEquals(0, mActivityMonitor.getHits());

        mTestContext.setResolveToTrustedCaller(true);
        TouchCommon.singleClickView(tab.getView());

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testSubframeNavigationToSelf() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String targetUrl = mTestServer.getURL(HELLO_PAGE);
        // Strip off the https: from the URL.
        String strippedTargetUrl = targetUrl.substring(6);
        String subframeTarget =
                "intent:"
                        + strippedTargetUrl
                        + "#Intent;scheme=https;package="
                        + ContextUtils.getApplicationContext().getPackageName()
                        + ";S.browser_fallback_url="
                        + "https%3A%2F%2Fplay.google.com%2Fstore%2Fapps%2Fdetails"
                        + "%3Fid%3Dcom.android.chrome"
                        + ";end";

        String originalUrl =
                getSubframeNavigationUrl(subframeTarget, NavigationType.SELF, SandboxType.NONE);

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final CallbackHelper subframeRedirect = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        Assert.assertEquals(originalUrl, navigation.getUrl().getSpec());
                    }

                    @Override
                    public void onDidRedirectNavigation(Tab tab, NavigationHandle navigation) {
                        Assert.assertFalse(navigation.isInPrimaryMainFrame());
                        if (targetUrl.equals(navigation.getUrl().getSpec())) {
                            subframeRedirect.notifyCalled();
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                });

        // Fallback URL from a subframe will not trigger main navigation.
        TestParams params = new TestParams(originalUrl, true, false);
        params.willLoadSubframe = true;
        params.willNavigateTwice = true;
        params.shouldFailNavigation = false;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
        subframeRedirect.waitForOnly();
    }

    void doTestIncognitoSubframeExternalNavigation(boolean acceptPrompt) throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        // This will cause getActivityTab() in loadUrlAndWaitForIntentUrl to return an incognito tab
        // instead.
        IncognitoNewTabPageStation incognitoPage = ctaPage.openNewIncognitoTabOrWindowFast();
        ChromeTabbedActivity incognitoActivity = incognitoPage.getActivity();

        String fallbackUrl = mTestServer.getURL(FALLBACK_LANDING_PATH);
        String subframeUrl =
                "intent://test/#Intent;scheme=externalappscheme;S.browser_fallback_url="
                        + fallbackUrl
                        + ";end";
        String originalUrl =
                getSubframeNavigationUrl(subframeUrl, NavigationType.SELF, SandboxType.NONE);

        final Tab tab = incognitoPage.getTab();

        final CallbackHelper subframeRedirect = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        Assert.assertEquals(originalUrl, navigation.getUrl().getSpec());
                    }

                    @Override
                    public void onDidRedirectNavigation(Tab tab, NavigationHandle navigation) {
                        if (acceptPrompt) Assert.fail();
                        Assert.assertFalse(navigation.isInPrimaryMainFrame());
                        if (fallbackUrl.equals(navigation.getUrl().getSpec())) {
                            subframeRedirect.notifyCalled();
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                });

        TestParams params = new TestParams(originalUrl, true, false);
        params.willLoadSubframe = true;
        params.shouldFailNavigation = false;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, incognitoPage);

        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_ASYNC_ACTION, result.getResultType());

        if (acceptPrompt) {
            Espresso.onView(withId(R.id.positive_button)).perform(click());
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                        Criteria.checkThat(tab.getUrl().getSpec(), Matchers.is(originalUrl));
                    });
        } else {
            Espresso.onView(withId(R.id.negative_button)).perform(click());
            subframeRedirect.waitForOnly();
            Assert.assertEquals(0, mActivityMonitor.getHits());
        }

        // Cleanup newly created incognito window when applicable.
        maybeCleanupIncognitoWindow(incognitoActivity);
    }

    @Test
    @LargeTest
    public void testIncognitoSubframeExternalNavigation_Rejected() throws Exception {
        doTestIncognitoSubframeExternalNavigation(false);
    }

    @Test
    @LargeTest
    public void testIncognitoSubframeExternalNavigation_Accepted() throws Exception {
        doTestIncognitoSubframeExternalNavigation(true);
    }

    @Test
    @LargeTest
    public void testWindowOpenRedirect() throws Exception {
        mTabbedActivityTestRule.startOnBlankPage();
        ChromeActivity activity = mTabbedActivityTestRule.getActivity();
        TabModelJniBridge tabModel =
                (TabModelJniBridge) activity.getTabModelSelector().getModel(false);
        GURL url = new GURL(EXTERNAL_APP_URL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Called when a popup window is allowed.
                    tabModel.openNewTab(
                            activity.getActivityTab(),
                            url,
                            createExampleOrigin(),
                            null,
                            null,
                            WindowOpenDisposition.NEW_FOREGROUND_TAB,
                            true,
                            true,
                            false,
                            /* additionalNavigationParams= */ null);
                });

        assertMessagePresent();
    }

    @Test
    @LargeTest
    @RequiresRestart // Avoid having multiple windows mess up the other tests
    public void testFromLinkCreatingNewWindow() throws Exception {
        final boolean expectReparent = MultiWindowUtils.isMultiInstanceApi31Enabled();
        if (expectReparent) {
            InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);
        }

        mTabbedActivityTestRule.startOnBlankPage();
        ChromeActivity activity = mTabbedActivityTestRule.getActivity();
        GURL url = new GURL(mTestServer.getURL(HELLO_PAGE));

        final AtomicReference<OverrideUrlLoadingResult> resultValue = new AtomicReference<>();
        final CallbackHelper callbackHelper = new CallbackHelper();

        Callback<Pair<GURL, OverrideUrlLoadingResult>> callback =
                (result) -> {
                    // The initial navigation in a new tab is to about:blank, which we should
                    // ignore.
                    if (!result.first.getSpec().equals("about:blank")) {
                        resultValue.set(result.second);
                        callbackHelper.notifyCalled();
                    }
                };
        InterceptNavigationDelegateImpl.setResultCallbackForTesting(callback);

        Runnable createNewTab =
                () -> {
                    LoadUrlParams loadUrlParams = new LoadUrlParams(url);
                    loadUrlParams.setHasUserGesture(true);
                    loadUrlParams.setIsRendererInitiated(true);
                    loadUrlParams.setInitiatorOrigin(createExampleOrigin());

                    activity.getTabCreator(false)
                            .createNewTab(
                                    loadUrlParams,
                                    TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW,
                                    activity.getActivityTab());
                };

        ChromeTabbedActivity activity2 =
                expectReparent
                        ? ApplicationTestUtils.waitForActivityWithClass(
                                ChromeTabbedActivity.class, Stage.CREATED, createNewTab)
                        : null;
        if (!expectReparent) {
            ThreadUtils.runOnUiThreadBlocking(createNewTab);
        }

        callbackHelper.waitForCallback(0, 1, 20, TimeUnit.SECONDS);
        Assert.assertNotNull(resultValue.get());
        Assert.assertEquals(
                expectReparent
                        ? OverrideUrlLoadingResultType.OVERRIDE_WITH_REPARENT_TO_NEW_WINDOW
                        : OverrideUrlLoadingResultType.NO_OVERRIDE,
                resultValue.get().getResultType());
        Assert.assertNull(getCurrentExternalNavigationMessage());

        if (expectReparent) {
            CriteriaHelper.pollUiThread(
                    () -> {
                        if (activity2.getActivityTab() == null) return false;
                        return activity2.getActivityTab().getUrl().equals(url);
                    });
        }
    }

    @Test
    @LargeTest
    @RequiresRestart // Avoid having multiple windows mess up the other tests
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/574600173
    public void testRedirectFromLinkCreatingNewWindow() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        GURL redirectTargetUrl = new GURL(mTestServer.getURL(HELLO_PAGE));
        final String redirectUrl3 =
                webServer.setRedirect("/redirect3.html", redirectTargetUrl.getSpec());
        final String redirectUrl2 = webServer.setRedirect("/redirect2.html", redirectUrl3);
        final String redirectUrl1 = webServer.setRedirect("/redirect1.html", redirectUrl2);
        final boolean expectReparent = MultiWindowUtils.isMultiInstanceApi31Enabled();
        if (expectReparent) {
            InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);
        }

        mTabbedActivityTestRule.startOnBlankPage();
        ChromeActivity activity = mTabbedActivityTestRule.getActivity();

        final CallbackHelper callbackHelper = new CallbackHelper();

        Callback<Pair<GURL, OverrideUrlLoadingResult>> callback =
                (result) -> {
                    if (result.first.getSpec().equals(redirectUrl1) && expectReparent) {
                        Assert.assertEquals(
                                OverrideUrlLoadingResultType.OVERRIDE_WITH_REPARENT_TO_NEW_WINDOW,
                                result.second.getResultType());
                    } else {
                        Assert.assertEquals(
                                OverrideUrlLoadingResultType.NO_OVERRIDE,
                                result.second.getResultType());
                    }
                    if (result.first.equals(redirectTargetUrl)) {
                        callbackHelper.notifyCalled();
                    }
                };
        InterceptNavigationDelegateImpl.setResultCallbackForTesting(callback);

        Runnable createNewTab =
                () -> {
                    LoadUrlParams loadUrlParams = new LoadUrlParams(redirectUrl1);
                    loadUrlParams.setHasUserGesture(true);
                    loadUrlParams.setIsRendererInitiated(true);
                    loadUrlParams.setInitiatorOrigin(createExampleOrigin());

                    activity.getTabCreator(false)
                            .createNewTab(
                                    loadUrlParams,
                                    TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW,
                                    activity.getActivityTab());
                };

        ChromeTabbedActivity activity2 =
                expectReparent
                        ? ApplicationTestUtils.waitForActivityWithClass(
                                ChromeTabbedActivity.class, Stage.CREATED, createNewTab)
                        : null;
        if (!expectReparent) {
            ThreadUtils.runOnUiThreadBlocking(createNewTab);
        }

        callbackHelper.waitForCallback(0, 1, 20, TimeUnit.SECONDS);
        Assert.assertNull(getCurrentExternalNavigationMessage());
        if (expectReparent) {
            CriteriaHelper.pollUiThread(
                    () -> {
                        if (activity2.getActivityTab() == null) return false;
                        return activity2.getActivityTab().getUrl().equals(redirectTargetUrl);
                    });
        }
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.RFH_HIDDEN_WHEN_HIDDEN_BUT_PAINTING})
    public void testWindowRenavigation() throws Exception {
        String finalUrl = mTestServer.getURL(HELLO_PAGE);
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        TestParams params =
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_RENAVIGATE_FRAME), true, false);
        params.createsNewTab = true;
        params.willNavigateTwice = true;
        params.expectedFinalUrl = finalUrl;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(OverrideUrlLoadingResultType.NO_OVERRIDE, result.getResultType());
        Assert.assertNull(getCurrentExternalNavigationMessage());
    }

    @Test
    @LargeTest
    public void testWindowRenavigation_blankFrame() throws Exception {
        String finalUrl = mTestServer.getURL(HELLO_PAGE);
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String url = getUrlWithParam(NAVIGATION_FROM_RENAVIGATE_FRAME_BLANK, EXTERNAL_APP_URL);
        TestParams params = new TestParams(url, true, true);
        params.createsNewTab = true;
        params.willNavigateTwice = true;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testWindowRenavigation_blankFrame_reparentToBrowser() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        ChromeActivity newActivity =
                launchTwaAndClick(
                        getUrlWithParam(
                                NAVIGATION_FROM_RENAVIGATE_FRAME_BLANK, "https://example.com"));

        Tab tab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertFalse(tab.isTabInPWA());
        Assert.assertTrue(tab.getWebContents().hasOpener());
    }

    @Test
    @LargeTest
    @EnableFeatures({ChromeFeatureList.RFH_HIDDEN_WHEN_HIDDEN_BUT_PAINTING})
    public void testWindowRenavigationServerRedirect() throws Exception {
        String finalUrl = mTestServer.getURL(HELLO_PAGE);
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        TestParams params =
                new TestParams(
                        mTestServer.getURL(NAVIGATION_FROM_RENAVIGATE_FRAME_WITH_REDIRECT),
                        true,
                        false);
        params.createsNewTab = true;
        params.willNavigateTwice = true;
        params.expectedFinalUrl = finalUrl;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);

        Assert.assertEquals(OverrideUrlLoadingResultType.NO_OVERRIDE, result.getResultType());
        Assert.assertNull(getCurrentExternalNavigationMessage());
    }

    @Test
    @LargeTest
    public void testWindowServerRedirect() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params =
                new TestParams(mTestServer.getURL(NAVIGATION_FROM_WINDOW_REDIRECT), true, true);
        params.createsNewTab = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testNavigateTopFrame() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String subframeUrl = "intent://test/#Intent;scheme=externalappscheme;end";
        String originalUrl =
                getSubframeNavigationUrl(subframeUrl, NavigationType.TOP, SandboxType.NONE);

        TestParams params = new TestParams(originalUrl, true, true);
        params.willLoadSubframe = true;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testIntentToSelf() throws Exception {
        String targetUrl = mTestServer.getURL(HELLO_PAGE);
        // Strip off the https: from the URL.
        String strippedTargetUrl = targetUrl.substring(6);
        String link =
                "intent:"
                        + strippedTargetUrl
                        + "#Intent;scheme=https;package="
                        + ContextUtils.getApplicationContext().getPackageName()
                        + ";end";

        byte[] paramName = ApiCompatibilityUtils.getBytesUtf8("PARAM_SUBFRAME_URL");
        byte[] paramValue = ApiCompatibilityUtils.getBytesUtf8(link);

        String url =
                mTestServer.getURL(
                        SUBFRAME_NAVIGATION_CHILD
                                + "?replace_text="
                                + Base64.encodeToString(paramName, Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(paramValue, Base64.URL_SAFE));

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();
        TestParams params = new TestParams(url, true, false);
        params.willNavigateTwice = true;
        params.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(params, ctaPage);
    }

    @Test
    @LargeTest
    public void testIntentToSelfWithFallback() throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String targetUrl = mTestServer.getURL(HELLO_PAGE);
        // Strip off the https: from the URL.
        String strippedTargetUrl = targetUrl.substring(6);
        String subframeTarget =
                "intent:"
                        + strippedTargetUrl
                        + "#Intent;scheme=https;package="
                        + ContextUtils.getApplicationContext().getPackageName()
                        + ";S.browser_fallback_url="
                        + "https%3A%2F%2Fplay.google.com%2Fstore%2Fapps%2Fdetails"
                        + "%3Fid%3Dcom.android.chrome"
                        + ";end";

        String originalUrl =
                getSubframeNavigationUrl(subframeTarget, NavigationType.BLANK, SandboxType.NONE);

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final AtomicInteger navCount = new AtomicInteger(0);
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        int count = navCount.getAndIncrement();
                        if (count == 0) {
                            Assert.assertEquals(originalUrl, navigation.getUrl().getSpec());
                        } else if (count == 1) {
                            Assert.assertEquals(subframeTarget, navigation.getUrl().getSpec());
                        } else if (count == 2) {
                            Assert.assertEquals(targetUrl, navigation.getUrl().getSpec());
                        } else {
                            Assert.fail();
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                });

        TestParams params = new TestParams(originalUrl, true, false);
        params.createsNewTab = true;
        params.expectedFinalUrl = targetUrl;
        params.willLoadSubframe = true;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);
        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
    }

    private void doTestIntentToSelfWithFallback_Sandboxed(boolean useCSP) throws Exception {
        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String targetUrl = mTestServer.getURL(HELLO_PAGE);
        // Strip off the https: from the URL.
        String strippedTargetUrl = targetUrl.substring(6);
        String subframeTarget =
                "intent:"
                        + strippedTargetUrl
                        + "#Intent;scheme=https;package="
                        + ContextUtils.getApplicationContext().getPackageName()
                        + ";S.browser_fallback_url="
                        + "https%3A%2F%2Fplay.google.com%2Fstore%2Fapps%2Fdetails"
                        + "%3Fid%3Dcom.android.chrome"
                        + ";end";

        @SandboxType int sandboxType = useCSP ? SandboxType.CSP : SandboxType.FRAME;
        String originalUrl =
                getSubframeNavigationUrl(subframeTarget, NavigationType.BLANK, sandboxType);

        final Tab tab = mTabbedActivityTestRule.getActivityTab();

        final AtomicInteger navCount = new AtomicInteger(0);
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        int count = navCount.getAndIncrement();
                        if (count == 0) {
                            Assert.assertEquals(originalUrl, navigation.getUrl().getSpec());
                        } else if (count == 1) {
                            Assert.assertEquals(subframeTarget, navigation.getUrl().getSpec());
                        } else {
                            Assert.fail();
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.addObserver(observer);
                });

        TestParams params = new TestParams(originalUrl, true, false);
        params.createsNewTab = true;
        params.willLoadSubframe = true;
        params.expectedFinalUrl = null;
        OverrideUrlLoadingResult result = loadUrlAndWaitForIntentUrl(params, ctaPage);
        // Navigation to self is blocked, ExternalNavigationHandler asks to navigate to the
        // fallback URL.
        Assert.assertEquals(
                OverrideUrlLoadingResultType.OVERRIDE_WITH_NAVIGATE_TAB, result.getResultType());
        // Fallback URL is blocked by InterceptNavigationDelegateImpl, no URL is loading and the
        // final URL is the subframe's target.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab newTab = mTabbedActivityTestRule.getActivityTab();
                    Assert.assertEquals(subframeTarget, newTab.getUrl().getSpec());
                    Assert.assertFalse(newTab.getWebContents().isLoading());
                });
    }

    // Ensures that for a sandboxed main frame, we block both intents to ourself, and fallback URLs
    // that would escape the sandbox by clobbering the main frame.
    @Test
    @LargeTest
    public void testIntentToSelfWithFallback_Sandboxed() throws Exception {
        doTestIntentToSelfWithFallback_Sandboxed(false);
    }

    // Same as testIntentToSelfWithFallback_Sandboxed but with CSP sandbox.
    @Test
    @LargeTest
    public void testIntentToSelfWithFallback_CSPSandboxed() throws Exception {
        doTestIntentToSelfWithFallback_Sandboxed(true);
    }

    @Test
    @LargeTest
    public void testAuxiliaryNavigationShouldStayInBrowser() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", filter);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String urlExternal = mTestServer.getURL(HELLO_PAGE);
        String url = getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_REL_OPENER_LINK, urlExternal);
        TestParams testParams = new TestParams(url, true, false);
        testParams.createsNewTab = true;
        testParams.expectedFinalUrl = null;
        testParams.shouldFailNavigation = false;
        testParams.willNavigateTwice = true;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        ChromeTabbedActivity activity = mTabbedActivityTestRule.getActivity();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(0));
                    Criteria.checkThat(
                            ChromeTabUtils.getNumOpenTabs(mTabbedActivityTestRule.getActivity()),
                            Matchers.is(2));
                    Criteria.checkThat(
                            activity.getActivityTab().getUrl().getSpec(),
                            Matchers.equalTo(new GURL(urlExternal).getSpec()));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    @EnableFeatures(ChromeFeatureList.DESKTOP_ANDROID_LINK_CAPTURING)
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testTopLevelNavigationNotInterceptedForNativeAppOnDesktop() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", HELLO_PAGE, filter, null);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String urlExternal = mTestServer.getURL(HELLO_PAGE);
        String url = getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_LINK, urlExternal);
        TestParams testParams = new TestParams(url, true, false);
        testParams.createsNewTab = true;
        testParams.expectedFinalUrl = null;
        testParams.shouldFailNavigation = false;
        testParams.willNavigateTwice = true;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        ChromeTabbedActivity activity = mTabbedActivityTestRule.getActivity();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(0));
                    Criteria.checkThat(
                            ChromeTabUtils.getNumOpenTabs(mTabbedActivityTestRule.getActivity()),
                            Matchers.is(2));
                    Criteria.checkThat(
                            activity.getActivityTab().getUrl().getSpec(),
                            Matchers.equalTo(new GURL(urlExternal).getSpec()));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    @EnableFeatures(ChromeFeatureList.DESKTOP_ANDROID_LINK_CAPTURING)
    public void testTopLevelNavigationInterceptedForTwa() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);
        TwaValidator.setTwaInstalledOverrideForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", HELLO_PAGE, filter, null);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String urlExternal = mTestServer.getURL(HELLO_PAGE);
        String url = getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_LINK, urlExternal);
        TestParams testParams = new TestParams(url, true, true);
        testParams.createsNewTab = true;
        testParams.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    @EnableFeatures(ChromeFeatureList.DESKTOP_ANDROID_LINK_CAPTURING)
    public void testTopLevelNavigationInterceptedForWebApk() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);
        WebApkValidator.setDisableValidationForTesting(true);
        ExternalNavigationDelegateImpl.setIsWebApkLinkHandlingAllowedForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost(
                "127.0.0.1", HELLO_PAGE, filter, TEST_WEBAPK_PACKAGE_NAME);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String urlExternal = mTestServer.getURL(HELLO_PAGE);
        String url = getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_LINK, urlExternal);
        TestParams testParams = new TestParams(url, true, true);
        testParams.createsNewTab = true;
        testParams.expectedFinalUrl = null;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(1));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testSelfNavigationInAuxiliaryPage() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", filter);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String pageWithSelfLink =
                getUrlWithParam(NAVIGATION_FROM_TARGET_SELF_LINK, mTestServer.getURL(HELLO_PAGE));
        String pageWithBlankOpenerLink =
                getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_REL_OPENER_LINK, pageWithSelfLink);

        // open first tab and new auxiliary tab
        TestParams testParams = new TestParams(pageWithBlankOpenerLink, true, false);
        testParams.createsNewTab = true;
        testParams.expectedFinalUrl = new GURL(pageWithSelfLink).getSpec();
        testParams.shouldFailNavigation = false;
        testParams.willNavigateTwice = true;
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);

        Tab tab = mTabbedActivityTestRule.getActivityTab();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            ChromeTabUtils.getNumOpenTabs(mTabbedActivityTestRule.getActivity()),
                            Matchers.is(2));
                    Criteria.checkThat(tab.getWebContents().hasOpener(), Matchers.is(true));
                });

        TouchCommon.singleClickView(tab.getView());

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            ChromeTabUtils.getNumOpenTabs(mTabbedActivityTestRule.getActivity()),
                            Matchers.is(2));
                    Criteria.checkThat(mActivityMonitor.getHits(), Matchers.is(0));
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testSameTabLinkNavigationInDesktopWindowingMode() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", filter);

        WebPageStation ctaPage = mTabbedActivityTestRule.startOnBlankPage();

        String pageWithSelfLink =
                getUrlWithParam(NAVIGATION_FROM_TARGET_SELF_LINK, mTestServer.getURL(HELLO_PAGE));

        TestParams testParams = new TestParams(pageWithSelfLink, true, false);
        testParams.shouldFailNavigation = false;
        testParams.expectedFinalUrl = mTestServer.getURL(HELLO_PAGE);
        loadUrlAndWaitForIntentUrl(testParams, ctaPage);
    }

    private void launchTwa(String twaPackageName, String url) throws TimeoutException {
        Intent intent = TrustedWebActivityTestUtil.createTrustedWebActivityIntent(url);
        TrustedWebActivityTestUtil.spoofVerification(twaPackageName, url);
        TrustedWebActivityTestUtil.createSession(intent, twaPackageName);
        mCustomTabActivityRule.startCustomTabActivityWithIntent(intent);
    }

    private ChromeActivity launchTwaAndClick(String url) throws TimeoutException {
        launchTwa("com.foo.bar", url);
        ChromeActivity activity = mCustomTabActivityRule.getActivity();
        Tab tab = activity.getActivityTab();
        CctPageStation.newBuilder().withExpectedUrlSubstring(url).shownIn(tab).await();

        Assert.assertTrue(tab.isTabInPWA());
        Assert.assertFalse(tab.getWebContents().hasOpener());

        ChromeTabbedActivity newActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.STARTED,
                        () -> TouchCommon.singleClickView(tab.getView()));

        ApplicationTestUtils.waitForActivityState(newActivity, Stage.RESUMED);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(newActivity.getActivityTab(), Matchers.notNullValue());
                },
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return newActivity;
    }

    @Test
    @LargeTest
    public void testAuxiliaryNavigationWasReparented() throws TimeoutException {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        ChromeActivity newActivity =
                launchTwaAndClick(
                        getUrlWithParam(
                                NAVIGATION_FROM_TARGET_BLANK_REL_OPENER_LINK,
                                "https://example.com"));

        Tab tab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertFalse(tab.isTabInPWA());
        Assert.assertTrue(tab.getWebContents().hasOpener());
    }

    @Test
    @LargeTest
    public void testTopLevelNavigationWasReparented() throws TimeoutException {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        ChromeActivity newActivity =
                launchTwaAndClick(
                        getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_LINK, "https://example.com"));

        Tab tab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertFalse(tab.isTabInPWA());
        Assert.assertFalse(tab.getWebContents().hasOpener());
    }

    @Test
    @LargeTest
    public void testNavigationsToSelfPWALaunchHandler() throws Exception {
        InterceptNavigationDelegateClientImpl.setIsDesktopWindowingModeForTesting(true);

        IntentFilter filter = createHelloIntentFilter();
        mActivityMonitor =
                InstrumentationRegistry.getInstrumentation()
                        .addMonitor(
                                filter,
                                new Instrumentation.ActivityResult(Activity.RESULT_OK, null),
                                true);
        mTestContext.setIntentFilterForHost("127.0.0.1", filter);

        mTabbedActivityTestRule.startOnBlankPage();

        String url2 = mTestServer.getURL(HELLO_PAGE);
        String url1 = getUrlWithParam(NAVIGATION_FROM_TARGET_BLANK_LINK, url2);

        launchTwa("com.foo.bar", url1);

        ChromeActivity activity = mCustomTabActivityRule.getActivity();

        TouchCommon.singleClickView(activity.getActivityTab().getView());

        // The TWA is still displaying the initial web page
        Assert.assertEquals(new GURL(url1).getSpec(), activity.getActivityTab().getUrl().getSpec());

        // url1 and url2 are in the scope of the same TWA but an intent was generated anyway
        Assert.assertFalse(mActivityMonitor.getHits() == 1);
    }

    private void doTestInitialIntentToApp(boolean allowInitialIntentToLeave, boolean prewarm)
            throws Exception {
        final String initialUrl = "https://example.com/path";

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataAuthority("example.com", null);
        filter.addDataScheme("https");

        mTestContext.setIntentFilterForHost("example.com", filter);

        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        AtomicInteger lastResultValue = new AtomicInteger();
        final CallbackHelper navigated = new CallbackHelper();
        InterceptNavigationDelegateImpl.setResultCallbackForTesting(
                (Pair<GURL, OverrideUrlLoadingResult> result) -> {
                    Assert.assertEquals(initialUrl, result.first.getSpec());
                    lastResultValue.set(result.second.getResultType());
                    navigated.notifyCalled();
                });

        if (prewarm) {
            CustomTabsTestUtils.warmUpAndWait();
        }

        Intent intent = getCustomTabFromChromeIntent(initialUrl, false);

        if (allowInitialIntentToLeave) {
            intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_NAVIGATION_CAN_LEAVE_BROWSER, true);
        }

        ActivityMonitor[] monitor = new ActivityMonitor[1];
        ActivityStateListener[] stateListenerHolder = new ActivityStateListener[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ActivityStateListener stateListener =
                            new ActivityStateListener() {
                                @Override
                                public void onActivityStateChange(Activity activity, int newState) {
                                    assertThat(activity.getClass())
                                            .isAssignableTo(CustomTabActivity.class);
                                    if (newState == ActivityState.CREATED) {
                                        // We need to add the ActivityMonitor after the activity
                                        // starts or we'll block the intent, as the filter matches
                                        // both the intent that starts Chrome and the one that
                                        // Chrome sends.
                                        monitor[0] =
                                                InstrumentationRegistry.getInstrumentation()
                                                        .addMonitor(
                                                                filter,
                                                                new Instrumentation.ActivityResult(
                                                                        Activity.RESULT_OK, null),
                                                                true);
                                    }
                                }
                            };
                    stateListenerHolder[0] = stateListener;
                    ApplicationStatus.registerStateListenerForAllActivities(stateListener);
                });

        try {
            mCustomTabActivityRule.launchActivity(intent);

            if (allowInitialIntentToLeave) {
                CriteriaHelper.pollUiThread(
                        () -> {
                            Criteria.checkThat(monitor[0].getHits(), Matchers.is(1));
                        },
                        10000L,
                        CriteriaHelper.DEFAULT_POLLING_INTERVAL);
                CriteriaHelper.pollUiThread(
                        () -> AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
            } else {
                navigated.waitForOnly(10, TimeUnit.SECONDS);
                Assert.assertEquals(
                        OverrideUrlLoadingResultType.NO_OVERRIDE, lastResultValue.get());
                Assert.assertFalse(
                        AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
                Assert.assertEquals(0, monitor[0].getHits());
            }
        } finally {
            // Remove the monitor and unregister the state listener so neither
            // Instrumentation.mActivityMonitors nor ApplicationStatus retains the
            // destroyed CustomTabActivity (the monitor holds mLastActivity once it
            // matches the launch intent).
            if (monitor[0] != null) {
                InstrumentationRegistry.getInstrumentation().removeMonitor(monitor[0]);
            }
            ActivityStateListener listenerToRemove = stateListenerHolder[0];
            if (listenerToRemove != null) {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> ApplicationStatus.unregisterActivityStateListener(listenerToRemove));
            }
        }
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    public void testInitialIntentToApp() throws Exception {
        doTestInitialIntentToApp(false, false);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testInitialIntentToApp_allowToLeave() throws Exception {
        doTestInitialIntentToApp(true, false);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    public void testInitialIntentToApp_prewarmed() throws Exception {
        doTestInitialIntentToApp(false, true);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testInitialIntentToApp_allowToLeave_prewarmed() throws Exception {
        doTestInitialIntentToApp(true, true);
    }

    @Test
    @Feature("CustomTabFromChrome")
    @LargeTest
    @EnableFeatures(ChromeFeatureList.CCT_DESTROY_TAB_WHEN_MODEL_IS_EMPTY)
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testInitialIntentToApp_CctFinishesAfterHandoff() throws Exception {
        final String initialUrl = "https://example.com/path";
        final CallbackHelper onHandedOffCallback = new CallbackHelper();

        CustomTabActivity.setOnFinishCallbackForTesting(onHandedOffCallback::notifyCalled);

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addCategory(Intent.CATEGORY_BROWSABLE);
        filter.addDataAuthority("example.com", null);
        filter.addDataScheme("https");
        mTestContext.setIntentFilterForHost("example.com", filter);

        ActivityMonitor[] monitor = new ActivityMonitor[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.registerStateListenerForAllActivities(
                            new ActivityStateListener() {
                                @Override
                                public void onActivityStateChange(Activity activity, int newState) {
                                    if (activity instanceof CustomTabActivity
                                            && newState == ActivityState.CREATED) {
                                        monitor[0] =
                                                InstrumentationRegistry.getInstrumentation()
                                                        .addMonitor(
                                                                filter,
                                                                new Instrumentation.ActivityResult(
                                                                        Activity.RESULT_OK, null),
                                                                true);
                                        ApplicationStatus.unregisterActivityStateListener(this);
                                    }
                                }
                            });
                });

        Intent intent = getCustomTabFromChromeIntent(initialUrl, false);
        intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_NAVIGATION_CAN_LEAVE_BROWSER, true);
        Context context = ContextUtils.getApplicationContext();

        try {
            CustomTabActivity activity =
                    ApplicationTestUtils.waitForActivityWithClass(
                            CustomTabActivity.class,
                            Stage.CREATED,
                            () -> context.startActivity(intent));
            mCustomTabActivityRule.setActivity(activity);

            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                "ActivityMonitor was not set", monitor[0], Matchers.notNullValue());
                        Criteria.checkThat(
                                "External app was not launched",
                                monitor[0].getHits(),
                                Matchers.is(1));
                    },
                    10000L,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);

            ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);

            Assert.assertEquals(
                    "onNavigationHandedOffToExternalApp was not called.",
                    1,
                    onHandedOffCallback.getCallCount());
        } finally {
            // Remove the monitor so Instrumentation.mActivityMonitors does not retain
            // the destroyed CustomTabActivity via ActivityMonitor.mLastActivity.
            if (monitor[0] != null) {
                InstrumentationRegistry.getInstrumentation().removeMonitor(monitor[0]);
            }
        }
    }
}
