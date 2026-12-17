// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityOptions;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.PatternMatcher;

import androidx.browser.trusted.TrustedWebActivityIntentBuilder;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTask;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappIcon;
import org.chromium.chrome.browser.browserservices.ui.controller.AuthTabVerifier;
import org.chromium.chrome.browser.browserservices.ui.controller.Verifier;
import org.chromium.chrome.browser.externalnav.ExternalNavigationDelegateImpl;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.init.ChromeActivityNativeDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabWebContentsDelegateAndroid;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.components.security_state.SecurityStateModelJni;
import org.chromium.components.webapps.WebApkDistributor;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.NavigationHandleTestBuilder;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashMap;

/** Tests for {@link CustomTabDelegateFactory} and its internal delegates. */
@RunWith(BaseRobolectricTestRunner.class)
@SuppressWarnings("deprecation")
public class CustomTabDelegateFactoryUnitTest {
    private static final String TEST_WEBAPK_PACKAGE_NAME = "org.chromium.webapk.testpackage";
    private static final String TEST_TWA_PACKAGE_NAME = "org.chromium.twa.testpackage";
    private static final String TEST_TWA_ACTIVITY_CLASS_NAME =
            "org.chromium.twa.testpackage.LauncherActivity";
    private static final String TWA_FOCUS_ACTIVITY_CLASS_NAME =
            "com.google.androidbrowserhelper.trusted.FocusActivity";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private Tab mTab;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Verifier mVerifier;
    @Mock private WindowAndroid mWindowAndroid;
    @Captor private ArgumentCaptor<Intent> mIntentCaptor;

    private Activity mActivity;
    private CustomTabDelegateFactory mFactory;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        shadowOf(mActivity).setInMultiWindowMode(true);
        // Common mocks for activateContents() and navigation delegate creation.
        when(mTab.isIncognito()).thenReturn(false);
        when(mTab.isIncognitoBranded()).thenReturn(false);
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.indexOf(mTab)).thenReturn(0);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mWindowAndroid.isActivityTopResumedSupported()).thenReturn(false);
    }

    /** Installs the TWA package, optionally granting it the REORDER_TASKS permission. */
    private void installTwaPackage(boolean grantReorderTasks) {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = TEST_TWA_PACKAGE_NAME;
        packageInfo.requestedPermissions = new String[] {Manifest.permission.REORDER_TASKS};
        packageInfo.requestedPermissionsFlags =
                new int[] {grantReorderTasks ? PackageInfo.REQUESTED_PERMISSION_GRANTED : 0};
        shadowOf(mActivity.getPackageManager()).installPackage(packageInfo);
    }

    /** Adds the TWA's FocusActivity with the given task affinity. */
    private void addTwaFocusActivity(String taskAffinity) {
        ActivityInfo activityInfo = new ActivityInfo();
        activityInfo.packageName = TEST_TWA_PACKAGE_NAME;
        activityInfo.name = TWA_FOCUS_ACTIVITY_CLASS_NAME;
        activityInfo.taskAffinity = taskAffinity;
        shadowOf(mActivity.getPackageManager()).addOrUpdateActivity(activityInfo);
    }

    private static class TwaIntentFilterBuilder {
        private String mHost = "example.com";
        private @Nullable String mPath;
        private int mPathType = PatternMatcher.PATTERN_LITERAL;
        private boolean mEnabled = true;

        TwaIntentFilterBuilder setHost(String host) {
            mHost = host;
            return this;
        }

        TwaIntentFilterBuilder setPath(String path, int pathType) {
            mPath = path;
            mPathType = pathType;
            return this;
        }

        TwaIntentFilterBuilder setEnabled(boolean enabled) {
            mEnabled = enabled;
            return this;
        }

        void register() {
            ComponentName component =
                    new ComponentName(TEST_TWA_PACKAGE_NAME, TEST_TWA_ACTIVITY_CLASS_NAME);
            ActivityInfo activityInfo = new ActivityInfo();
            activityInfo.packageName = TEST_TWA_PACKAGE_NAME;
            activityInfo.name = TEST_TWA_ACTIVITY_CLASS_NAME;
            activityInfo.enabled = mEnabled;

            ShadowPackageManager shadowPm =
                    shadowOf(ContextUtils.getApplicationContext().getPackageManager());
            shadowPm.addOrUpdateActivity(activityInfo);

            IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
            filter.addCategory(Intent.CATEGORY_DEFAULT);
            filter.addCategory(Intent.CATEGORY_BROWSABLE);
            filter.addDataScheme("https");
            filter.addDataAuthority(mHost, null);
            if (mPath != null) {
                filter.addDataPath(mPath, mPathType);
            }
            shadowPm.addIntentFilterForActivity(component, filter);
        }
    }

    private ExternalNavigationDelegateImpl createNavigationDelegate(
            @ActivityType int activityType, @Nullable String clientPackageName) {
        doReturn(activityType).when(mIntentDataProvider).getActivityType();
        doReturn(clientPackageName).when(mIntentDataProvider).getClientPackageName();
        createFactory(activityType);
        mFactory.createExternalNavigationHandler(mTab);
        ExternalNavigationDelegateImpl delegate = mFactory.getExternalNavigationDelegate();
        Assert.assertNotNull(delegate);
        return delegate;
    }

    private CustomTabDelegateFactory buildFactory(
            @ActivityType int activityType,
            BrowserControlsVisibilityDelegate browserStateVisibilityDelegate) {
        return new CustomTabDelegateFactory(
                mActivity,
                mIntentDataProvider,
                browserStateVisibilityDelegate,
                mVerifier,
                mock(ChromeActivityNativeDelegate.class),
                mock(BrowserControlsStateProvider.class),
                mock(FullscreenManager.class),
                mock(TabCreatorManager.class),
                () -> mTabModelSelector,
                SupplierUtils.ofNull(),
                SupplierUtils.ofNull(),
                SupplierUtils.ofNull(),
                SupplierUtils.ofNull(),
                activityType,
                () -> mock(BottomSheetController.class),
                mock(AuthTabVerifier.class),
                mock(BrowserControlsManager.class),
                SupplierUtils.of(/* value= */ false),
                SupplierUtils.of(/* value= */ false),
                mock(ExclusiveAccessManager.class),
                mock(DesktopWindowStateManager.class));
    }

    private void createFactory(@ActivityType int activityType) {
        mFactory = buildFactory(activityType, new BrowserControlsVisibilityDelegate());
    }

    private WebApkExtras createWebApkExtras(int shellApkVersion, boolean isSplashProvidedByWebApk) {
        return new WebApkExtras(
                TEST_WEBAPK_PACKAGE_NAME,
                new WebappIcon(),
                /* isSplashIconMaskable= */ false,
                shellApkVersion,
                /* manifestUrl= */ null,
                /* manifestStartUrl= */ null,
                /* manifestId= */ null,
                /* appKey= */ null,
                WebApkDistributor.OTHER,
                new HashMap<>(),
                /* shareTarget= */ null,
                isSplashProvidedByWebApk,
                new ArrayList<>(),
                /* webApkVersionCode= */ 0,
                /* lastUpdateTime= */ 0,
                /* hasCustomName= */ false);
    }

    private void verifyBringWebApkToForegroundIntent(
            int shellApkVersion, String expectedActivityClassName, String expectedAction) {
        when(mIntentDataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        createFactory(ActivityType.WEB_APK);
        when(mIntentDataProvider.getWebApkExtras())
                .thenReturn(
                        createWebApkExtras(shellApkVersion, /* isSplashProvidedByWebApk= */ true));

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        // Invoke activateContents() which delegates to bringActivityToForeground().
        delegate.activateContents();

        ShadowActivity.IntentForResult intentForResult =
                shadowOf(mActivity).getNextStartedActivityForResult();
        Assert.assertNotNull(intentForResult);
        Intent intent = intentForResult.intent;
        Assert.assertNotNull(intent);

        Assert.assertEquals(expectedAction, intent.getAction());
        ComponentName component = intent.getComponent();
        Assert.assertNotNull(component);
        Assert.assertEquals(TEST_WEBAPK_PACKAGE_NAME, component.getPackageName());
        Assert.assertEquals(expectedActivityClassName, component.getClassName());

        Assert.assertTrue(
                intent.getBooleanExtra(
                        WebApkConstants.EXTRA_BRING_TO_FRONT, /* defaultValue= */ false));
        Assert.assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        Assert.assertEquals(
                Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS,
                intent.getFlags() & Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            Assert.assertNotNull(intentForResult.options);
            Bundle expectedOptions =
                    ActivityOptions.makeBasic().setShareIdentityEnabled(true).toBundle();
            Assert.assertFalse(expectedOptions.isEmpty());
            for (String key : expectedOptions.keySet()) {
                Assert.assertEquals(expectedOptions.get(key), intentForResult.options.get(key));
            }
        } else {
            Assert.assertNull(intentForResult.options);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_WebApk_LegacyShell() {
        verifyBringWebApkToForegroundIntent(
                CustomTabDelegateFactory.MIN_SHELL_APK_VERSION_TRANSPARENT_BRING_TO_FRONT - 1,
                WebApkConstants.WEBAPK_OPAQUE_MAIN_ACTIVITY_CLASS_NAME,
                /* expectedAction= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_WebApk_TransparentLauncherShell() {
        verifyBringWebApkToForegroundIntent(
                CustomTabDelegateFactory.MIN_SHELL_APK_VERSION_TRANSPARENT_BRING_TO_FRONT,
                WebApkConstants.WEBAPK_TRANSPARENT_LAUNCHER_ACTIVITY_CLASS_NAME,
                WebApkConstants.ACTION_BRING_TO_FRONT);
    }

    private void verifyBringWebApkToForegroundFallsBack(
            int shellApkVersion, boolean isSplashProvidedByWebApk) {
        when(mIntentDataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        createFactory(ActivityType.WEB_APK);
        when(mIntentDataProvider.getWebApkExtras())
                .thenReturn(createWebApkExtras(shellApkVersion, isSplashProvidedByWebApk));

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        delegate.activateContents();

        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_WebApk_NotSplashProvidedByWebApk_FallsBack() {
        verifyBringWebApkToForegroundFallsBack(
                CustomTabDelegateFactory.MIN_SHELL_APK_VERSION_TRANSPARENT_BRING_TO_FRONT,
                /* isSplashProvidedByWebApk= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_WebApk_UnsupportedShell_FallsBack() {
        verifyBringWebApkToForegroundFallsBack(
                CustomTabDelegateFactory.MIN_SHELL_APK_VERSION_BRING_TO_FRONT - 1,
                /* isSplashProvidedByWebApk= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_Twa() {
        installTwaPackage(/* grantReorderTasks= */ true);
        addTwaFocusActivity(/* taskAffinity= */ TEST_TWA_PACKAGE_NAME);

        // Mock TWA configurations using doReturn to bypass final method calls.
        doReturn(ActivityType.TRUSTED_WEB_ACTIVITY).when(mIntentDataProvider).getActivityType();
        doReturn(TEST_TWA_PACKAGE_NAME).when(mIntentDataProvider).getClientPackageName();
        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        // Invoke activateContents() which delegates to bringActivityToForeground().
        delegate.activateContents();

        // Verify the started Intent.
        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        Assert.assertNotNull(intent);

        ComponentName component = intent.getComponent();
        Assert.assertNotNull(component);
        Assert.assertEquals(TEST_TWA_PACKAGE_NAME, component.getPackageName());
        Assert.assertEquals(TWA_FOCUS_ACTIVITY_CLASS_NAME, component.getClassName());

        Assert.assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        Assert.assertEquals(
                Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS,
                intent.getFlags() & Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_Twa_MissingReorderPermission_FallsBack() {
        installTwaPackage(/* grantReorderTasks= */ false);
        addTwaFocusActivity(/* taskAffinity= */ TEST_TWA_PACKAGE_NAME);

        doReturn(ActivityType.TRUSTED_WEB_ACTIVITY).when(mIntentDataProvider).getActivityType();
        doReturn(TEST_TWA_PACKAGE_NAME).when(mIntentDataProvider).getClientPackageName();
        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        delegate.activateContents();

        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_Twa_FocusActivityNotFound_FallsBack() {
        installTwaPackage(/* grantReorderTasks= */ true);

        doReturn(ActivityType.TRUSTED_WEB_ACTIVITY).when(mIntentDataProvider).getActivityType();
        doReturn(TEST_TWA_PACKAGE_NAME).when(mIntentDataProvider).getClientPackageName();
        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        delegate.activateContents();

        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION)
    public void testBringActivityToForeground_Twa_EmptyTaskAffinity_FallsBack() {
        installTwaPackage(/* grantReorderTasks= */ true);
        addTwaFocusActivity(/* taskAffinity= */ "");

        doReturn(ActivityType.TRUSTED_WEB_ACTIVITY).when(mIntentDataProvider).getActivityType();
        doReturn(TEST_TWA_PACKAGE_NAME).when(mIntentDataProvider).getClientPackageName();
        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);

        TabWebContentsDelegateAndroid delegate = mFactory.createWebContentsDelegate(mTab);
        Assert.assertNotNull(delegate);

        delegate.activateContents();

        Assert.assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testEnvironmentQueriesAcrossActivityTypes() {
        // 1. CUSTOM_TAB
        createFactory(ActivityType.CUSTOM_TAB);
        Assert.assertTrue("CUSTOM_TAB should return isCustomTab() = true", mFactory.isCustomTab());
        Assert.assertFalse("CUSTOM_TAB should return isTabInPwa() = false", mFactory.isTabInPwa());
        Assert.assertFalse(
                "CUSTOM_TAB should return isTabInBrowser() = false", mFactory.isTabInBrowser());

        // 2. AUTH_TAB
        createFactory(ActivityType.AUTH_TAB);
        Assert.assertTrue("AUTH_TAB should return isCustomTab() = true", mFactory.isCustomTab());
        Assert.assertFalse("AUTH_TAB should return isTabInPwa() = false", mFactory.isTabInPwa());
        Assert.assertFalse(
                "AUTH_TAB should return isTabInBrowser() = false", mFactory.isTabInBrowser());

        // 3. TRUSTED_WEB_ACTIVITY (TWA)
        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);
        Assert.assertTrue(
                "TRUSTED_WEB_ACTIVITY should return isCustomTab() = true", mFactory.isCustomTab());
        Assert.assertTrue(
                "TRUSTED_WEB_ACTIVITY should return isTabInPwa() = true", mFactory.isTabInPwa());
        Assert.assertFalse(
                "TRUSTED_WEB_ACTIVITY should return isTabInBrowser() = false",
                mFactory.isTabInBrowser());

        // 4. WEB_APK
        createFactory(ActivityType.WEB_APK);
        Assert.assertFalse("WEB_APK should return isCustomTab() = false", mFactory.isCustomTab());
        Assert.assertTrue("WEB_APK should return isTabInPwa() = true", mFactory.isTabInPwa());
        Assert.assertFalse(
                "WEB_APK should return isTabInBrowser() = false", mFactory.isTabInBrowser());

        // 5. TABBED
        createFactory(ActivityType.TABBED);
        Assert.assertFalse("TABBED should return isCustomTab() = false", mFactory.isCustomTab());
        Assert.assertFalse("TABBED should return isTabInPwa() = false", mFactory.isTabInPwa());
        Assert.assertFalse(
                "TABBED should return isTabInBrowser() = false", mFactory.isTabInBrowser());
    }

    @Test
    public void testReparentTabToSamePwa_StripsParentSessionExtras() {
        Intent parentIntent = new Intent();
        parentIntent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_SPLASH_SCREEN_PARAMS, new Bundle());
        parentIntent.putExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID, "session-1");
        parentIntent.putExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB, true);
        when(mIntentDataProvider.getIntent()).thenReturn(parentIntent);

        ReparentingTask reparentingTask = mock(ReparentingTask.class);
        UserDataHost userDataHost = new UserDataHost();
        userDataHost.setUserData(ReparentingTask.class, reparentingTask);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));

        createFactory(ActivityType.TRUSTED_WEB_ACTIVITY);
        mFactory.createExternalNavigationHandler(mTab).reparentTabToSamePwa();

        verify(reparentingTask).begin(any(), mIntentCaptor.capture(), any(), any());
        Intent childIntent = mIntentCaptor.getValue();
        Assert.assertFalse(
                childIntent.hasExtra(TrustedWebActivityIntentBuilder.EXTRA_SPLASH_SCREEN_PARAMS));
        Assert.assertFalse(childIntent.hasExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID));
        Assert.assertFalse(childIntent.hasExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB));
        Assert.assertTrue(
                childIntent.getBooleanExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        Assert.assertTrue(parentIntent.hasExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_MatchingFilter() {
        String url = "https://example.com/page";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(true);
        new TwaIntentFilterBuilder().setHost("example.com").register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertTrue(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_NonMatchingPathFilter() {
        String url = "https://docs.example.com/document/d/123/edit";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(true);
        new TwaIntentFilterBuilder()
                .setHost("docs.example.com")
                .setPath("/document/will-never-match", PatternMatcher.PATTERN_SIMPLE_GLOB)
                .register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_PathScopedFilter() {
        String inScopeUrl = "https://app.example.com/subapp/page";
        String outOfScopeUrl = "https://app.example.com/other/page";
        when(mVerifier.isUrlInVerifiedScope(inScopeUrl)).thenReturn(true);
        when(mVerifier.isUrlInVerifiedScope(outOfScopeUrl)).thenReturn(true);
        new TwaIntentFilterBuilder()
                .setHost("app.example.com")
                .setPath("/subapp/", PatternMatcher.PATTERN_PREFIX)
                .register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertTrue(delegate.isUrlInPwaScope(new GURL(inScopeUrl)));
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(outOfScopeUrl)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_DisabledActivity() {
        String url = "https://example.com/page";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(true);
        new TwaIntentFilterBuilder().setHost("example.com").setEnabled(false).register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_WildcardHostFilter() {
        String url = "https://example.com/page";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(true);
        new TwaIntentFilterBuilder().setHost("*").register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_UnverifiedOrigin() {
        String url = "https://example.com/page";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(false);
        new TwaIntentFilterBuilder().setHost("example.com").register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, TEST_TWA_PACKAGE_NAME);
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_Twa_NullClientPackageName() {
        String url = "https://example.com/page";
        when(mVerifier.isUrlInVerifiedScope(url)).thenReturn(true);
        new TwaIntentFilterBuilder().setHost("example.com").register();

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.TRUSTED_WEB_ACTIVITY, null);
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(url)));
    }

    @Test
    public void testIsUrlInPwaScope_WebApk_VerifiedScope() {
        String inScopeUrl = "https://example.com/app/page";
        String outOfScopeUrl = "https://example.com/other/page";
        when(mVerifier.isUrlInVerifiedScope(inScopeUrl)).thenReturn(true);
        when(mVerifier.isUrlInVerifiedScope(outOfScopeUrl)).thenReturn(false);

        ExternalNavigationDelegateImpl delegate =
                createNavigationDelegate(ActivityType.WEB_APK, TEST_WEBAPK_PACKAGE_NAME);
        Assert.assertTrue(delegate.isUrlInPwaScope(new GURL(inScopeUrl)));
        Assert.assertFalse(delegate.isUrlInPwaScope(new GURL(outOfScopeUrl)));
    }

    /**
     * Test helper: creates a visible {@link MockTab} with a stubbed {@link WebContents} and {@link
     * SecurityStateModel} so the tab's browser controls visibility delegate can initialize.
     */
    private MockTab createTabWithWebContents() {
        SecurityStateModelJni.setInstanceForTesting(mock(SecurityStateModel.Natives.class));
        WebContents webContents = mock(WebContents.class);
        doAnswer(invocation -> mock((Class<?>) invocation.getArgument(0)))
                .when(webContents)
                .getOrSetUserData(any(), any());
        when(webContents.getVisibleUrl()).thenReturn(JUnitTestGURLs.BLUE_1);
        when(webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.BLUE_1);

        MockTab tab =
                new MockTab(1, mock(Profile.class)) {
                    @Override
                    public boolean isHidden() {
                        return false;
                    }
                };
        tab.setUrl(JUnitTestGURLs.BLUE_1);
        tab.setWebContentsOverrideForTesting(webContents);
        return tab;
    }

    @Test
    public void testCreateBrowserControlsVisibilityDelegate_urlBarHidingDisabled() {
        MockTab tab = createTabWithWebContents();
        BrowserControlsVisibilityDelegate browserStateDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        when(mIntentDataProvider.shouldEnableUrlBarHiding()).thenReturn(false);
        CustomTabDelegateFactory factory =
                buildFactory(ActivityType.CUSTOM_TAB, browserStateDelegate);

        BrowserControlsVisibilityDelegate delegate =
                factory.createBrowserControlsVisibilityDelegate(tab);

        // !mShouldHideBrowserControls forces SHOWN when both tab and browser state allow BOTH.
        Assert.assertEquals(BrowserControlsState.SHOWN, (int) delegate.get());

        // HIDDEN (e.g. fullscreen) from browserStateDelegate still overrides SHOWN.
        browserStateDelegate.set(BrowserControlsState.HIDDEN);
        Assert.assertEquals(BrowserControlsState.HIDDEN, (int) delegate.get());
    }

    @Test
    public void testCreateBrowserControlsVisibilityDelegate_urlBarHidingEnabled() {
        MockTab tab = createTabWithWebContents();
        BrowserControlsVisibilityDelegate browserStateDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        when(mIntentDataProvider.shouldEnableUrlBarHiding()).thenReturn(true);
        CustomTabDelegateFactory factory =
                buildFactory(ActivityType.CUSTOM_TAB, browserStateDelegate);

        BrowserControlsVisibilityDelegate delegate =
                factory.createBrowserControlsVisibilityDelegate(tab);

        Assert.assertEquals(BrowserControlsState.BOTH, (int) delegate.get());

        NavigationHandle navigation =
                new NavigationHandleTestBuilder(JUnitTestGURLs.RED_1).setNavigationId(1L).build();
        for (TabObserver observer : tab.getObservers()) {
            observer.onDidStartNavigationInPrimaryMainFrame(tab, navigation);
        }
        Assert.assertEquals(BrowserControlsState.SHOWN, (int) delegate.get());
    }

    @Test
    public void testCreateBrowserControlsVisibilityDelegate_createEmpty() {
        MockTab tab = createTabWithWebContents();
        CustomTabDelegateFactory emptyFactory = CustomTabDelegateFactory.createEmpty();

        BrowserControlsVisibilityDelegate emptyDelegate =
                emptyFactory.createBrowserControlsVisibilityDelegate(tab);
        Assert.assertEquals(BrowserControlsState.SHOWN, (int) emptyDelegate.get());
        int observerCountAfterEmpty = tab.getObservers().size();

        // Start a navigation while the tab uses createEmpty() (e.g., a spare/hidden tab).
        NavigationHandle navigation =
                new NavigationHandleTestBuilder(JUnitTestGURLs.RED_1).setNavigationId(1L).build();
        for (TabObserver observer : tab.getObservers()) {
            observer.onDidStartNavigationInPrimaryMainFrame(tab, navigation);
        }

        // Replacing with an active CustomTabDelegateFactory must reuse the Tab-scoped delegate
        // initialized by createEmpty() and keep the pending-navigation SHOWN lock.
        when(mIntentDataProvider.shouldEnableUrlBarHiding()).thenReturn(true);
        CustomTabDelegateFactory activeFactory =
                buildFactory(
                        ActivityType.CUSTOM_TAB,
                        new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH));
        BrowserControlsVisibilityDelegate activeDelegate =
                activeFactory.createBrowserControlsVisibilityDelegate(tab);
        Assert.assertEquals(BrowserControlsState.SHOWN, (int) activeDelegate.get());
        Assert.assertEquals(observerCountAfterEmpty, tab.getObservers().size());
    }
}
