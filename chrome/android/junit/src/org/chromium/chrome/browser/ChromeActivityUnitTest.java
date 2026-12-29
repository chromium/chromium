// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.ui.base.KeyEventPreHandleResult.HANDLED;
import static org.chromium.ui.base.KeyEventPreHandleResult.NOT_HANDLED;

import android.app.Activity;
import android.app.PictureInPictureUiState;
import android.app.assist.AssistContent;
import android.content.Intent;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.Pair;
import android.view.Display;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.window.OnBackInvokedDispatcher;

import androidx.annotation.Nullable;
import androidx.appcompat.app.ActionBar;

import org.json.JSONException;
import org.json.JSONObject;
import org.json.JSONTokener;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.ArgumentMatchers;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.CallbackUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.InputHintChecker;
import org.chromium.base.InputHintCheckerJni;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.app.appmenu.AppMenuPropertiesDelegateImpl;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.app.tab_activity_glue.TabReparentingController;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.media.FullscreenVideoPictureInPictureController;
import org.chromium.chrome.browser.night_mode.WebContentsDarkModeController;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileManagerJni;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsPage;
import org.chromium.chrome.browser.shortcuts.BrowserShortcutManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.ui.BottomContainer;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.ukm.UkmRecorderJni;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.ui.base.KeyEventPreHandleResult;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.theme.ThemeResourceWrapper;
import org.chromium.ui.theme.ThemeResourceWrapperProvider;
import org.chromium.ui.util.KeyEventUtils;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for ChromeActivity. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeActivityUnitTest {
    private static final int INITIAL_DENSITY_DPI = 260;
    private static final int MOVED_DENSITY_DPI = 138;
    private static final int INITIAL_SMALLEST_SCREEN_WIDTH_DP = 700;
    private static final int PHONE_SMALLEST_SCREEN_WIDTH_DP = 500;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    Activity mActivity;

    @Mock RootUiCoordinator mRootUiCoordinatorMock;
    @Mock TabModel mTabModel;
    @Mock Profile mProfile;
    @Mock Tab mActivityTab;
    @Mock TabModelSelector mTabModelSelector;
    @Mock TabReparentingController mReparentingController;
    @Mock TabCreator mTabCreator;
    @Mock ReadAloudController mReadAloudController;
    @Mock ReaderModeManager mReaderModeManager;
    @Mock FullscreenVideoPictureInPictureController mFullscreenVideoPictureInPictureController;
    @Mock PictureInPictureUiState mPictureInPictureUiState;
    @Mock ExclusiveAccessManager mExclusiveAccessManager;
    @Mock FullscreenManager mFullscreenManager;
    @Mock EnterpriseInfo mEnterpriseInfo;
    @Mock UkmRecorder.Natives mUkmRecorderJniMock;
    @Mock WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock InputHintChecker.Natives mInputHintCheckerJni;
    @Mock ProfileManager.Natives mProfileManagerJni;
    @Mock private TabStateThemeResourceProvider mThemeResourceProvider;
    @Mock LayoutManagerImpl mLayoutManagerMock;
    @Mock TabReparentingController mTabReparentingController;
    @Mock WebContentsDarkModeController.Impl mDarkModeImpl;
    @Mock Tracker mTracker;
    @Mock ModalDialogManager mModalDialogManagerMock;
    @Mock WebContents mWebContents;
    @Captor ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;

    private final SettableMonotonicObservableSupplier<ReadAloudController>
            mReadAloudControllerSupplier = ObservableSuppliers.createMonotonic();

    class TestChromeActivity extends ChromeActivity {
        private @ActivityType int mActivityType = ActivityType.TABBED;
        private boolean mIsInOverviewMode;
        private boolean mAreTabModelsInitialized;
        private boolean mIsTablet;
        private boolean mIsFinishing;
        private boolean mStubDoRecreateActivity;
        private int mDoRecreateActivityCount;
        private boolean mConsumeOnKeyDown;
        private boolean mNativeInitialized;
        private @Nullable Intent mStartedActivityIntent;
        private @Nullable View mCurrentFocus;
        private @Nullable Resources mResources;
        private boolean mIsFinishingOrDestroyed;
        private int mRecreateCount;
        private @Nullable ModalDialogManager mModalDialogManager;

        public TestChromeActivity() {
            mRootUiCoordinator = mRootUiCoordinatorMock;
            setShowContentRunnableForTesting(CallbackUtils.emptyRunnable());
        }

        @Override
        public Tab getActivityTab() {
            return mActivityTab;
        }

        @Override
        public TabModel getCurrentTabModel() {
            return mTabModel;
        }

        @Override
        public TabCreator getTabCreator(boolean incognito) {
            return mTabCreator;
        }

        @Override
        public TabModelSelector getTabModelSelector() {
            return mTabModelSelector;
        }

        @Override
        protected TabModelOrchestrator createTabModelOrchestrator() {
            return null;
        }

        @Override
        protected void createTabModels() {}

        @Override
        protected @TabDestroyStatus int destroyTabModels() {
            return TabDestroyStatus.NO_SHUTDOWN;
        }

        @Override
        protected Pair<? extends TabCreator, ? extends TabCreator> createTabCreators() {
            return null;
        }

        @Override
        protected LaunchCauseMetrics createLaunchCauseMetrics() {
            return null;
        }

        @Override
        public AppMenuPropertiesDelegate createAppMenuPropertiesDelegate() {
            return null;
        }

        @Override
        public @ActivityType int getActivityType() {
            return mActivityType;
        }

        @Override
        public boolean isInOverviewMode() {
            return mIsInOverviewMode;
        }

        @Override
        public boolean areTabModelsInitialized() {
            return mAreTabModelsInitialized;
        }

        @Override
        public boolean isTablet() {
            return mIsTablet;
        }

        @Override
        public String getPackageName() {
            return ContextUtils.getApplicationContext().getPackageName();
        }

        @Override
        public void startActivity(Intent intent, @Nullable Bundle options) {
            mStartedActivityIntent = intent;
        }

        @Override
        public OnBackInvokedDispatcher getOnBackInvokedDispatcher() {
            return mock(OnBackInvokedDispatcher.class);
        }

        @Override
        protected OneshotSupplier<ProfileProvider> createProfileProvider() {
            return null;
        }

        @Override
        protected RootUiCoordinator createRootUiCoordinator() {
            return null;
        }

        @Override
        protected @Nullable FullscreenVideoPictureInPictureController
                ensureFullscreenVideoPictureInPictureController() {
            if (!ChromeFeatures.FullscreenVideoPictureInPicture.isEnabled()) {
                return null;
            }
            return mFullscreenVideoPictureInPictureController;
        }

        @Override
        protected void onPreCreate() {
            // Override the method in test so it can be accessible in test body.
            super.onPreCreate();
        }

        @Override
        public Window getWindow() {
            return mActivity.getWindow();
        }

        @Override
        public Profile getOriginalProfile() {
            return mProfile;
        }

        @Override
        protected void startUmaSession() {}

        @Override
        protected void endUmaSession() {}

        @Override
        public boolean isFinishing() {
            return mIsFinishing;
        }

        @Override
        public TabletMode getTabletMode() {
            return getSavedConfigurationForTesting() != null
                    ? super.getTabletMode()
                    : mock(TabletMode.class);
        }

        @Override
        public Resources getResources() {
            // The bare test activity has no base context, so serve the resources injected by the
            // test, if any.
            return mResources != null ? mResources : super.getResources();
        }

        @Override
        public Display getDisplay() {
            // Backs getCurrentDisplayId() for the bare test activity.
            return mActivity.getDisplay();
        }

        @Override
        public boolean isActivityFinishingOrDestroyed() {
            return mIsFinishingOrDestroyed || super.isActivityFinishingOrDestroyed();
        }

        @Override
        public boolean isUiContext() {
            return true;
        }

        @Override
        protected void recreateActivity() {
            super.recreateActivity();
        }

        @Override
        protected boolean doRecreateActivity() {
            mDoRecreateActivityCount++;
            if (mStubDoRecreateActivity) {
                return true;
            }
            return super.doRecreateActivity();
        }

        @Override
        public @Nullable View getCurrentFocus() {
            return mCurrentFocus;
        }

        @Override
        public @Nullable ActionBar getSupportActionBar() {
            return null;
        }

        @Override
        public boolean onKeyDown(int keyCode, KeyEvent event) {
            // Avoid Activity#onKeyDown dereferencing null mWindow on unattached TestChromeActivity.
            return mConsumeOnKeyDown;
        }

        @Override
        public boolean didFinishNativeInitialization() {
            return mNativeInitialized;
        }

        @Override
        public FullscreenManager getFullscreenManager() {
            return mFullscreenManager;
        }

        @Override
        @SuppressWarnings("MissingSuperCall")
        public void recreate() {
            // Skip super.recreate() since TestChromeActivity is not attached to an ActivityThread.
            mRecreateCount++;
        }

        public void setModalDialogManagerForTesting(ModalDialogManager modalDialogManager) {
            mModalDialogManager = modalDialogManager;
        }

        @Override
        public @Nullable ModalDialogManager getModalDialogManager() {
            return mModalDialogManager != null
                    ? mModalDialogManager
                    : super.getModalDialogManager();
        }
    }

    @Before
    public void setup() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
    }

    @Test
    public void testCreateWindowErrorSnackbar() {
        String errorString = "Some error.";
        ViewGroup viewGroup = new BottomContainer(mActivity, /* attrs= */ null);
        SnackbarManager snackbarManager =
                Mockito.spy(new SnackbarManager(mActivity, viewGroup, null, null, null));
        ChromeActivity.createWindowErrorSnackbar(errorString, snackbarManager);
        Snackbar snackbar = snackbarManager.getCurrentSnackbarForTesting();
        Mockito.verify(snackbarManager).showSnackbar(ArgumentMatchers.any());
        assertNull("Snackbar controller should be null.", snackbar.getController());
        Assert.assertEquals(
                "Snackbar text should match.", errorString, snackbar.getTextForTesting());
        Assert.assertEquals(
                "Snackbar identifier should match.",
                Snackbar.UMA_WINDOW_ERROR,
                snackbar.getIdentifierForTesting());
        Assert.assertEquals(
                "Snackbar dismiss duration is incorrect.",
                SnackbarManager.DEFAULT_SNACKBAR_DURATION_LONG_MS,
                snackbar.getDuration());
        snackbarManager.dismissSnackbars(null);
    }

    @Test
    public void testReadAloudAppMenuItemClicked() {
        TestChromeActivity chromeActivity = new TestChromeActivity();

        when(mTabModel.getProfile()).thenReturn(mProfile);
        mReadAloudControllerSupplier.set(mReadAloudController);
        when(mRootUiCoordinatorMock.getReadAloudControllerSupplier())
                .thenReturn(mReadAloudControllerSupplier);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.readaloud_menu_id, /* fromMenu= */ true));
        verify(mReadAloudController)
                .playTab(eq(mActivityTab), eq(ReadAloudController.Entrypoint.OVERFLOW_MENU));
    }

    @Test
    @Config(sdk = 31)
    @EnableFeatures(ChromeFeatureList.FULLSCREEN_VIDEO_PICTURE_IN_PICTURE)
    public void testPictureInPictureStashing() {
        // Verify that ChromeActivity reports `isStashed` correctly to the controller.
        TestChromeActivity chromeActivity = new TestChromeActivity();

        // Test "not stashed".
        when(mPictureInPictureUiState.isStashed()).thenReturn(false);
        chromeActivity.onPictureInPictureUiStateChanged(mPictureInPictureUiState);
        Mockito.verify(mFullscreenVideoPictureInPictureController).onStashReported(false);

        // Test "is stashed".
        when(mPictureInPictureUiState.isStashed()).thenReturn(true);
        chromeActivity.onPictureInPictureUiStateChanged(mPictureInPictureUiState);
        Mockito.verify(mFullscreenVideoPictureInPictureController).onStashReported(true);
    }

    @Test
    @Config(sdk = 31)
    @DisableFeatures(ChromeFeatureList.FULLSCREEN_VIDEO_PICTURE_IN_PICTURE)
    public void testPictureInPictureStashing_Disabled() {
        // Verify that ChromeActivity does not report `isStashed` when the feature is disabled.
        TestChromeActivity chromeActivity = new TestChromeActivity();

        when(mPictureInPictureUiState.isStashed()).thenReturn(true);
        chromeActivity.onPictureInPictureUiStateChanged(mPictureInPictureUiState);
        Mockito.verify(mFullscreenVideoPictureInPictureController, Mockito.never())
                .onStashReported(Mockito.anyBoolean());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testPictureInPictureTransition_hidesExclusiveAccessBubble() {
        // Verify that the fullscreen notice is hidden before the window animates into PiP.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        when(mRootUiCoordinatorMock.getExclusiveAccessManager())
                .thenReturn(mExclusiveAccessManager);

        when(mPictureInPictureUiState.isTransitioningToPip()).thenReturn(false);
        chromeActivity.onPictureInPictureUiStateChanged(mPictureInPictureUiState);
        verify(mExclusiveAccessManager, never()).hideExclusiveAccessBubble();

        when(mPictureInPictureUiState.isTransitioningToPip()).thenReturn(true);
        chromeActivity.onPictureInPictureUiStateChanged(mPictureInPictureUiState);
        verify(mExclusiveAccessManager).hideExclusiveAccessBubble();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.FULLSCREEN_VIDEO_PICTURE_IN_PICTURE)
    public void testEnterPictureInPicture_hidesExclusiveAccessBubble() {
        // Verify that the fullscreen notice is hidden once in PiP, also when no transition was
        // reported beforehand.
        TestChromeActivity chromeActivity =
                new TestChromeActivity() {
                    // The actor PiP controller requires a profile, which is not needed here.
                    @Override
                    public void maybeCreateActorPipController() {}
                };
        when(mRootUiCoordinatorMock.getExclusiveAccessManager())
                .thenReturn(mExclusiveAccessManager);

        chromeActivity.onPictureInPictureModeChanged(/* inPicture= */ true, new Configuration());
        verify(mExclusiveAccessManager).hideExclusiveAccessBubble();
    }

    @Test
    public void testInPictureInPictureModeSupplierUpdated() {
        TestChromeActivity chromeActivity =
                new TestChromeActivity() {
                    @Override
                    public OneshotSupplier<ProfileProvider> getProfileProviderSupplier() {
                        return new OneshotSupplierImpl<>();
                    }
                };
        Configuration config = new Configuration();
        assertFalse(chromeActivity.getInPictureInPictureModeSupplier().get());

        chromeActivity.onPictureInPictureModeChanged(true, config);
        assertTrue(chromeActivity.getInPictureInPictureModeSupplier().get());

        chromeActivity.onPictureInPictureModeChanged(false, config);
        assertFalse(chromeActivity.getInPictureInPictureModeSupplier().get());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.PAGE_CONTENT_PROVIDER})
    public void testPageContentStructuredData() throws JSONException {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.getActivityTabProvider().setForTesting(mActivityTab);
        when(mActivityTab.getUrl()).thenReturn(JUnitTestGURLs.GOOGLE_URL);
        WebContents webContents = mock(WebContents.class);
        when(mActivityTab.getWebContents()).thenReturn(webContents);
        UkmRecorderJni.setInstanceForTesting(mUkmRecorderJniMock);

        // Set enterprise info to report as enterprise owned.
        EnterpriseInfo.setInstanceForTest(mEnterpriseInfo);
        EnterpriseInfo.OwnedState enterpriseInfoState =
                new EnterpriseInfo.OwnedState(
                        /* isDeviceOwned= */ true, /* isProfileOwned= */ true);
        when(mEnterpriseInfo.getDeviceEnterpriseInfoSync()).thenReturn(enterpriseInfoState);

        AssistContent result =
                ActivityAssistContentUnitTest.assertOnProvideAssistContentSanitizesIntent(
                        chromeActivity);

        assertEquals(Uri.parse(JUnitTestGURLs.GOOGLE_URL.getSpec()), result.getWebUri());
        assertNotNull(result.getStructuredData());

        JSONObject jsonObject =
                (JSONObject) new JSONTokener(result.getStructuredData()).nextValue();
        var pageMetadata = jsonObject.getJSONObject("page_metadata");
        var isWorkProfile = pageMetadata.getBoolean("is_work_profile");
        var contentUri = pageMetadata.getString("content_uri");
        assertTrue(isWorkProfile);
        assertEquals("content", Uri.parse(contentUri).getScheme());
    }

    @Test
    public void testOnProvideAssistContent_clearsIntentExtrasWithoutTab() {
        mActivityTab = null;
        TestChromeActivity chromeActivity = new TestChromeActivity();
        AssistContent result =
                ActivityAssistContentUnitTest.assertOnProvideAssistContentSanitizesIntent(
                        chromeActivity);
        assertNull(result.getWebUri());
        assertNull(result.getIntent().getData());
        assertNull(result.getIntent().getType());

        result.setWebUri(Uri.parse("https://example.com"));
        chromeActivity.onProvideAssistContent(result);
        assertNull(result.getWebUri());
    }

    @Test
    public void testReaderModeMenuItemClicked_ShowReadingMode() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        UserDataHost userDataHost = new UserDataHost();
        userDataHost.setUserData(ReaderModeManager.class, mReaderModeManager);

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mActivityTab.getUserDataHost()).thenReturn(userDataHost);
        when(mActivityTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.reader_mode_menu_id, /* fromMenu= */ true));
        verify(mReaderModeManager).activateReaderMode(ReaderModeManager.EntryPoint.APP_MENU);
        assertEquals(1, userActionTester.getActionCount("MobileMenuShowReaderMode"));
    }

    @Test
    public void testReaderModeMenuItemClicked_HideReadingMode() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        UserDataHost userDataHost = new UserDataHost();
        userDataHost.setUserData(ReaderModeManager.class, mReaderModeManager);

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mActivityTab.getUserDataHost()).thenReturn(userDataHost);
        when(mActivityTab.getUrl()).thenReturn(JUnitTestGURLs.CHROME_DISTILLER_EXAMPLE_URL);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.reader_mode_menu_id, /* fromMenu= */ true));
        verify(mReaderModeManager).hideReaderMode();
        assertEquals(1, userActionTester.getActionCount("MobileMenuHideReaderMode"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testThemeResourceProvider_enabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.onPreCreate();
        assertNotNull(
                "ThemeResourceProvider should be created.",
                chromeActivity.getThemeResourceProviderForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testThemeResourceProvider_disabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.onPreCreate();
        assertNull(
                "ThemeResourceProvider should not be created.",
                chromeActivity.getThemeResourceProviderForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testThemeResourceProvider_wrongActivityType() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mActivityType = ActivityType.CUSTOM_TAB;
        chromeActivity.onPreCreate();
        assertNull(
                "ThemeResourceProvider should not be created.",
                chromeActivity.getThemeResourceProviderForTesting());
    }

    // Bare minimum test to ensure #getResource call is delegate to the theme resource provider.
    // Real use case covered by java integration test.
    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testGetResources() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.setThemeResourceProviderForTesting(mThemeResourceProvider);
        chromeActivity.getResources();

        verify(mThemeResourceProvider).getResources();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testHasThemeResourceWrapper() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.setThemeResourceProviderForTesting(mThemeResourceProvider);
        Assert.assertTrue(
                "Should be changeable with a provider.", chromeActivity.hasThemeResourceWrapper());

        chromeActivity.setThemeResourceProviderForTesting(null);
        Assert.assertFalse(
                "Should not be changeable without a provider.",
                chromeActivity.hasThemeResourceWrapper());

        assertEquals(chromeActivity, ThemeResourceWrapperProvider.getFromContext(chromeActivity));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_THEME_RESOURCE_PROVIDER)
    public void testAttachThemeObserver() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.setThemeResourceProviderForTesting(mThemeResourceProvider);

        ThemeResourceWrapper.ThemeObserver observer =
                mock(ThemeResourceWrapper.ThemeObserver.class);
        chromeActivity.attachThemeObserver(observer);
        verify(mThemeResourceProvider).addObserver(observer);

        chromeActivity.detachThemeObserver(observer);
        verify(mThemeResourceProvider).removeObserver(observer);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    public void testExitOverviewModeOnActorPiPExpand() {
        TestChromeActivity chromeActivity = new TestChromeActivity();

        ((SettableMonotonicObservableSupplier<LayoutManagerImpl>)
                        chromeActivity.getLayoutManagerSupplier())
                .set(mLayoutManagerMock);

        chromeActivity.mIsInOverviewMode = true;
        chromeActivity.exitOverviewModeOnActorPiPExpand();
        verify(mLayoutManagerMock).showLayout(eq(LayoutType.BROWSING), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testPreferencesMenuItem_SettingsInTabEnabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mAreTabModelsInitialized = true;

        when(mTabModel.getProfile()).thenReturn(mProfile);

        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(0);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(R.id.preferences_id, /* fromMenu= */ true));

        // Verify that createNewTab was called with the settings URL.
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTabCreator)
                .createNewTab(
                        paramsCaptor.capture(), eq(TabLaunchType.FROM_CHROME_UI), eq(mActivityTab));
        assertEquals(UrlConstants.SETTINGS_URL, paramsCaptor.getValue().getUrl());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testPreferencesMenuItem_SettingsInTabEnabled_ExistingSettingsTabActivated() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mAreTabModelsInitialized = true;

        when(mTabModel.getProfile()).thenReturn(mProfile);

        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);

        Tab settingsTab = mock(Tab.class);
        when(settingsTab.getNativePage()).thenReturn(mock(SettingsPage.class));
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(settingsTab);
        when(mTabModel.indexOf(settingsTab)).thenReturn(0);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(R.id.preferences_id, /* fromMenu= */ true));

        // Verify that createNewTab was NOT called because the existing settings tab was activated.
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any());
        verify(mTabModel).setIndex(eq(0), eq(TabSelectionType.FROM_USER));
    }

    @Test
    public void testPreferencesMenuItem_Phone() {
        TestChromeActivity chromeActivity = new TestChromeActivity();

        when(mTabModel.getProfile()).thenReturn(mProfile);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(R.id.preferences_id, /* fromMenu= */ true));

        // Verify that the standard settings activity was launched.
        assertSettingsActivityStarted(chromeActivity);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    public void testPreferencesMenuItem_SettingsInTabFoldable_PhoneMode() {
        DeviceInfo.setIsFoldableForTesting(true);
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mIsTablet = false;

        when(mTabModel.getProfile()).thenReturn(mProfile);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(R.id.preferences_id, /* fromMenu= */ true));

        // Verify that the standard settings activity was launched. Foldables in phone mode
        // open SettingsActivity rather than a settings tab.
        assertSettingsActivityStarted(chromeActivity);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
    @Config(qualifiers = "sw600dp")
    public void testPreferencesMenuItem_SettingsInTabFoldable_TabletMode() {
        DeviceInfo.setIsFoldableForTesting(true);
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mIsTablet = true;

        when(mTabModel.getProfile()).thenReturn(mProfile);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(R.id.preferences_id, /* fromMenu= */ true));

        // Verify that createNewTab was called with the settings URL.
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTabCreator)
                .createNewTab(
                        paramsCaptor.capture(), eq(TabLaunchType.FROM_CHROME_UI), eq(mActivityTab));
        assertEquals(UrlConstants.SETTINGS_URL, paramsCaptor.getValue().getUrl());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testSelectTabFromGroup_CrossWindowOperationsEnabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.isIncognito()).thenReturn(false);

        Bundle menuItemData = new Bundle();
        menuItemData.putInt(AppMenuPropertiesDelegateImpl.TAB_ID_BUNDLE_KEY, 123);
        menuItemData.putString(
                AppMenuPropertiesDelegateImpl.TAB_URL_BUNDLE_KEY, JUnitTestGURLs.URL_1.getSpec());

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.tab_group_tab_menu_item,
                        /* fromMenu= */ true,
                        menuItemData,
                        /* triggeringMotion= */ null));

        verify(mTabCreator)
                .createNewTab(
                        mLoadUrlParamsCaptor.capture(), eq(TabLaunchType.FROM_LINK), eq(null));
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mLoadUrlParamsCaptor.getValue().getUrl());
        assertEquals(1, userActionTester.getActionCount("MobileMenuSelectTabFromGroup"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testSelectTabFromGroup_CrossWindowOperationsEnabled_Incognito() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.isIncognito()).thenReturn(true);

        Bundle menuItemData = new Bundle();
        menuItemData.putInt(AppMenuPropertiesDelegateImpl.TAB_ID_BUNDLE_KEY, 123);
        menuItemData.putString(
                AppMenuPropertiesDelegateImpl.TAB_URL_BUNDLE_KEY, JUnitTestGURLs.URL_1.getSpec());

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.tab_group_tab_menu_item,
                        /* fromMenu= */ true,
                        menuItemData,
                        /* triggeringMotion= */ null));

        verify(mTabCreator)
                .createNewTab(
                        mLoadUrlParamsCaptor.capture(), eq(TabLaunchType.FROM_LINK), eq(null));
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mLoadUrlParamsCaptor.getValue().getUrl());
        assertEquals(1, userActionTester.getActionCount("MobileMenuSelectTabFromGroup"));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testSelectTabFromGroup_CrossWindowOperationsDisabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        when(mTabModel.getProfile()).thenReturn(mProfile);

        int tabId = 123;
        Tab targetTab = mock(Tab.class);

        when(mTabModelSelector.getModelForTabId(tabId)).thenReturn(mTabModel);
        when(mTabModel.getTabById(tabId)).thenReturn(targetTab);
        when(mTabModel.indexOf(targetTab)).thenReturn(1);

        Bundle menuItemData = new Bundle();
        menuItemData.putInt(AppMenuPropertiesDelegateImpl.TAB_ID_BUNDLE_KEY, tabId);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.tab_group_tab_menu_item,
                        /* fromMenu= */ true,
                        menuItemData,
                        /* triggeringMotion= */ null));

        verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);
        assertEquals(1, userActionTester.getActionCount("MobileMenuSelectTabFromGroup"));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)
    public void testInputHintCheckerViewRetainedAcrossPause() {
        InputHintChecker.setAllowSetViewForTesting(true);
        ResettersForTesting.register(() -> InputHintChecker.setAllowSetViewForTesting(false));
        InputHintCheckerJni.setInstanceForTesting(mInputHintCheckerJni);
        ProfileManagerJni.setInstanceForTesting(mProfileManagerJni);

        TestChromeActivity chromeActivity = new TestChromeActivity();
        View decorView = chromeActivity.getWindow().getDecorView();

        chromeActivity.onTopResumedActivityChangedWithNative(/* isTopResumedActivity= */ true);
        verify(mInputHintCheckerJni).setView(decorView);

        chromeActivity.onTopResumedActivityChangedWithNative(/* isTopResumedActivity= */ false);
        verifyNoMoreInteractions(mInputHintCheckerJni);
    }

    @Test
    public void testDoRecreateActivity_SkipsPrepareWhenFinishing() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.setTabReparentingControllerForTesting(mTabReparentingController);
        chromeActivity.mIsFinishing = true;

        assertFalse(chromeActivity.doRecreateActivity());
        verify(mRootUiCoordinatorMock, never()).prepareUiState();
        verify(mTabReparentingController, never()).prepareTabsForReparenting(anyLong());
    }

    @Test
    public void testRecreateActivity_delegatesToDoRecreateActivity() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mStubDoRecreateActivity = true;
        chromeActivity.setTabReparentingControllerForTesting(mTabReparentingController);

        chromeActivity.mIsFinishing = true;
        chromeActivity.recreateActivity();
        assertEquals(0, chromeActivity.mDoRecreateActivityCount);

        chromeActivity.mIsFinishing = false;
        chromeActivity.recreateActivity();
        assertEquals(1, chromeActivity.mDoRecreateActivityCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDispatchKeyEvent_EscapeForwardedWhenNonContentViewFocused() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mCurrentFocus = new View(mActivity);
        when(mRootUiCoordinatorMock.getExclusiveAccessManager())
                .thenReturn(mExclusiveAccessManager);
        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        when(mExclusiveAccessManager.preHandleEscapeKeyEvent(escDown)).thenReturn(true);

        assertTrue(chromeActivity.dispatchKeyEvent(escDown));
        verify(mExclusiveAccessManager).preHandleEscapeKeyEvent(escDown);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testDispatchKeyEvent_EscapeNotForwardedWhenContentViewFocused() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mCurrentFocus =
                ContentView.createContentView(mActivity, /* webContents= */ null);
        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);

        chromeActivity.dispatchKeyEvent(escDown);
        verify(mExclusiveAccessManager, never()).preHandleEscapeKeyEvent(any());
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE,
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS
    })
    public void testDispatchKeyEvent_EscapeNotForwardedWhenFeatureDisabled() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mCurrentFocus = null;
        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);

        chromeActivity.dispatchKeyEvent(escDown);
        verify(mRootUiCoordinatorMock, never()).getExclusiveAccessManager();
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
        ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING
    })
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testEscapePreHandle_unifiedShortcuts() {
        TestChromeActivity activity = new TestChromeActivity();
        activity.mNativeInitialized = true;
        BrowserShortcutManager shortcutManager = mock(BrowserShortcutManager.class);
        activity.setBrowserShortcutManagerForTesting(shortcutManager);
        KeyEvent esc = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        when(shortcutManager.preHandleKeyEvent(esc)).thenReturn(HANDLED);
        when(mRootUiCoordinatorMock.getExclusiveAccessManager())
                .thenReturn(mExclusiveAccessManager);
        when(mExclusiveAccessManager.preHandleEscapeKeyEvent(esc))
                .thenReturn(true, false, true, false);

        assertTrue(activity.dispatchKeyEvent(esc));
        verify(shortcutManager, never()).preHandleKeyEvent(any());
        assertTrue(activity.dispatchKeyEvent(esc));
        verify(shortcutManager, times(1)).preHandleKeyEvent(esc);

        assertEquals(HANDLED, activity.preHandleKeyboardEvent(esc));
        verify(shortcutManager, times(1)).preHandleKeyEvent(esc);
        assertEquals(HANDLED, activity.preHandleKeyboardEvent(esc));
        verify(shortcutManager, times(2)).preHandleKeyEvent(esc);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    @DisableFeatures({
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
        ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING
    })
    public void testEscapePreHandle_zoomImmersiveOnly() {
        TestChromeActivity activity = new TestChromeActivity();
        activity.mNativeInitialized = true;
        KeyEvent esc = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        assertEquals(NOT_HANDLED, activity.preHandleKeyboardEvent(esc));
        verify(mRootUiCoordinatorMock, never()).getExclusiveAccessManager();
    }

    @Test
    public void
            testPerformOnConfigurationChanged_densityChangeBeforeNative_recreatesOnceTabStateInitialized() {
        // Seed the initial configuration before native initialization.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        assertEquals(0, chromeActivity.mRecreateCount);
        assertEquals(
                INITIAL_DENSITY_DPI, chromeActivity.getSavedConfigurationForTesting().densityDpi);

        // Mutate initialConfig in place to also verify that performOnConfigurationChanged() saved a
        // defensive copy rather than aliasing the passed-in Configuration instance.
        initialConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(initialConfig);
        assertEquals(0, chromeActivity.mRecreateCount);
        assertEquals(
                INITIAL_DENSITY_DPI, chromeActivity.getSavedConfigurationForTesting().densityDpi);

        // Verify that the deferred check recreates the activity once tab state is initialized.
        setActivityResourcesConfiguration(chromeActivity, initialConfig);
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(1, chromeActivity.mRecreateCount);
        verify(mReparentingController).prepareTabsForReparenting(anyLong());
    }

    @Test
    public void
            testPerformOnConfigurationChanged_densityChangeBeforeNative_waitsForTabStateInitialized() {
        // Seed the initial configuration and simulate a pre-native density change.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(movedConfig);
        assertEquals(0, chromeActivity.mRecreateCount);

        // Run the deferred check while tab state is not yet initialized and verify that neither it
        // nor an intermediate configuration change recreates prematurely.
        setActivityResourcesConfiguration(chromeActivity, movedConfig);
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        Configuration rotatedMovedConfig = new Configuration(movedConfig);
        rotatedMovedConfig.orientation = Configuration.ORIENTATION_LANDSCAPE;
        chromeActivity.performOnConfigurationChanged(rotatedMovedConfig);
        ShadowLooper.idleMainLooper();
        assertEquals(0, chromeActivity.mRecreateCount);
        verify(mReparentingController, never()).prepareTabsForReparenting(anyLong());

        // Notify that tab state is initialized and verify the deferred recreation runs once and
        // cleans up its observer.
        ArgumentCaptor<TabModelSelectorObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        verify(mTabModelSelector).addObserver(observerCaptor.capture());
        TabModelSelectorObserver observer = observerCaptor.getValue();
        observer.onTabStateInitialized();
        ShadowLooper.idleMainLooper();
        assertEquals(1, chromeActivity.mRecreateCount);
        verify(mReparentingController).prepareTabsForReparenting(anyLong());
        verify(mTabModelSelector).removeObserver(observer);
    }

    @Test
    public void
            testPerformOnConfigurationChanged_tabletModeChangeBeforeNative_recreatesOnceTabStateInitialized() {
        // Seed the initial tablet-sized configuration before native initialization.
        CommandLine.getInstance().removeSwitch(ContentSwitches.USE_MOBILE_UA);
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        assertEquals(0, chromeActivity.mRecreateCount);
        assertEquals(
                INITIAL_SMALLEST_SCREEN_WIDTH_DP,
                chromeActivity.getSavedConfigurationForTesting().smallestScreenWidthDp);

        // Simulate a tablet-to-phone transition before native initialization and verify the saved
        // configuration preserves the inflation-time smallestScreenWidthDp without mutating the UA
        // switch yet.
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.smallestScreenWidthDp = PHONE_SMALLEST_SCREEN_WIDTH_DP;
        DisplayUtil.setCurrentSmallestScreenWidthForTesting(PHONE_SMALLEST_SCREEN_WIDTH_DP);
        chromeActivity.performOnConfigurationChanged(movedConfig);
        assertEquals(0, chromeActivity.mRecreateCount);
        assertFalse(CommandLine.getInstance().hasSwitch(ContentSwitches.USE_MOBILE_UA));
        assertEquals(
                INITIAL_SMALLEST_SCREEN_WIDTH_DP,
                chromeActivity.getSavedConfigurationForTesting().smallestScreenWidthDp);

        // Verify that the deferred check replays maybeOnTabletModeChange() end-to-end once native
        // and tab state are initialized.
        setActivityResourcesConfiguration(chromeActivity, movedConfig);
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(1, chromeActivity.mRecreateCount);
        verify(mReparentingController).prepareTabsForReparenting(anyLong());
        assertTrue(chromeActivity.recreatingForTabletModeChangeForTesting());
        assertTrue(CommandLine.getInstance().hasSwitch(ContentSwitches.USE_MOBILE_UA));
    }

    @Test
    public void
            testPerformOnConfigurationChanged_configurationBouncesBackBeforeNative_doesNotRecreate() {
        // Seed the initial configuration and simulate a pre-native density change followed by a
        // bounce back to the initial density.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(movedConfig);
        chromeActivity.performOnConfigurationChanged(new Configuration(initialConfig));
        assertEquals(0, chromeActivity.mRecreateCount);

        // Verify that the bounce-back cleared mHasDeferredConfigChange so the deferred check does
        // not schedule an observer or recreate.
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(0, chromeActivity.mRecreateCount);
        verify(mReparentingController, never()).prepareTabsForReparenting(anyLong());
        verify(mTabModelSelector, never()).isTabStateInitialized();
    }

    @Test
    public void
            testMaybeRecreateForDeferredConfigChange_recreatedBeforePostedTaskRuns_doesNotRecreateAgain() {
        // Queue a deferred recreation task after a pre-native density change.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(movedConfig);
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();

        // Trigger a synchronous recreation (e.g. night mode) before the posted UI task executes,
        // and verify the posted task bails out on mIsTabReparentingPrepared instead of recreating a
        // second time.
        chromeActivity.onNightModeStateChanged();
        assertEquals(1, chromeActivity.mRecreateCount);
        ShadowLooper.idleMainLooper();
        assertEquals(1, chromeActivity.mRecreateCount);
        verify(mReparentingController).prepareTabsForReparenting(anyLong());
    }

    @Test
    public void testMaybeRecreateForDeferredConfigChange_noConfigurationChange_isNoOp() {
        // Seed the initial configuration without any subsequent configuration change that requires
        // recreation.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        seedInitialConfiguration(chromeActivity);
        assertEquals(0, chromeActivity.mRecreateCount);

        // Verify that the deferred check is a no-op when no recreation was deferred.
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(0, chromeActivity.mRecreateCount);
        verify(mTabModelSelector, never()).isTabStateInitialized();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DENSITY_CHANGE_RECREATION_RACE_FIX)
    public void testMaybeRecreateForDeferredConfigChange_featureDisabled_isNoOp() {
        // Seed the initial configuration and simulate a pre-native density change with the feature
        // disabled.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(movedConfig);
        assertEquals(0, chromeActivity.mRecreateCount);
        assertEquals(
                INITIAL_DENSITY_DPI, chromeActivity.getSavedConfigurationForTesting().densityDpi);

        // Verify that the deferred check is a no-op when the feature flag is disabled.
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(0, chromeActivity.mRecreateCount);
        verify(mReparentingController, never()).prepareTabsForReparenting(anyLong());
        verify(mTabModelSelector, never()).isTabStateInitialized();
    }

    @Test
    public void testMaybeRecreateForDeferredConfigChange_activityFinishing_doesNotRecreate() {
        // Seed the initial configuration and simulate a pre-native density change.
        TestChromeActivity chromeActivity = new TestChromeActivity();
        Configuration initialConfig = seedInitialConfiguration(chromeActivity);
        Configuration movedConfig = new Configuration(initialConfig);
        movedConfig.densityDpi = MOVED_DENSITY_DPI;
        chromeActivity.performOnConfigurationChanged(movedConfig);
        assertEquals(0, chromeActivity.mRecreateCount);

        // Mark the activity as finishing and verify that the deferred check does not recreate it.
        chromeActivity.setTabReparentingControllerForTesting(mReparentingController);
        chromeActivity.mIsFinishingOrDestroyed = true;
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        chromeActivity.maybeRecreateForDeferredConfigChangeForTesting();
        ShadowLooper.idleMainLooper();
        assertEquals(0, chromeActivity.mRecreateCount);
        verify(mReparentingController, never()).prepareTabsForReparenting(anyLong());
    }

    private void assertSettingsActivityStarted(TestChromeActivity chromeActivity) {
        assertNotNull(chromeActivity.mStartedActivityIntent);
        assertNotNull(chromeActivity.mStartedActivityIntent.getComponent());
        assertEquals(
                SettingsActivity.class.getName(),
                chromeActivity.mStartedActivityIntent.getComponent().getClassName());
    }

    private static Configuration seedInitialConfiguration(TestChromeActivity chromeActivity) {
        Configuration config = new Configuration();
        config.densityDpi = INITIAL_DENSITY_DPI;
        config.smallestScreenWidthDp = INITIAL_SMALLEST_SCREEN_WIDTH_DP;
        DisplayUtil.setCurrentSmallestScreenWidthForTesting(INITIAL_SMALLEST_SCREEN_WIDTH_DP);
        chromeActivity.performOnConfigurationChanged(config);
        return config;
    }

    private static void setActivityResourcesConfiguration(
            TestChromeActivity chromeActivity, Configuration config) {
        Resources resources = mock(Resources.class);
        when(resources.getConfiguration()).thenReturn(config);
        chromeActivity.mResources = resources;
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testUnifiedShortcuts_DispatchIgnoresSystemKeysAndConsumesPreNativeSearchMenu() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mConsumeOnKeyDown = true;
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);

        assertTrue(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_A)));
        assertFalse(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TV)));
        assertFalse(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F1)));
        assertFalse(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F11)));
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        assertTrue(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F1)));
        assertTrue(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F11)));

        chromeActivity.mConsumeOnKeyDown = false;
        assertFalse(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_A)));
        assertTrue(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_SEARCH)));
        assertTrue(
                chromeActivity.dispatchKeyEvent(
                        new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_MENU)));
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
        ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE
    })
    public void testUnifiedShortcuts_PreNativeEscapeForwardsToExclusiveAccessManager() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mCurrentFocus = new View(mActivity);
        when(mRootUiCoordinatorMock.getExclusiveAccessManager())
                .thenReturn(mExclusiveAccessManager);
        KeyEvent escDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        when(mExclusiveAccessManager.preHandleEscapeKeyEvent(escDown)).thenReturn(true);

        assertTrue(chromeActivity.dispatchKeyEvent(escDown));
        verify(mExclusiveAccessManager).preHandleEscapeKeyEvent(escDown);
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
        ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING
    })
    public void testUnifiedShortcuts_SystemKeysAndPreHandleRouteToBrowserShortcutManager() {
        BrowserShortcutManager shortcutManager = mock(BrowserShortcutManager.class);
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.setBrowserShortcutManagerForTesting(shortcutManager);
        chromeActivity.mCurrentFocus =
                ContentView.createContentView(mActivity, /* webContents= */ null);
        chromeActivity.mNativeInitialized = true;

        KeyEvent searchDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_SEARCH);
        KeyEvent menuDown = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MENU);
        KeyEvent ctrlT =
                new KeyEvent(
                        0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_T, 0, KeyEvent.META_CTRL_ON);
        when(shortcutManager.preHandleKeyEvent(searchDown))
                .thenReturn(KeyEventPreHandleResult.HANDLED);
        when(shortcutManager.preHandleKeyEvent(menuDown))
                .thenReturn(KeyEventPreHandleResult.HANDLED);
        when(shortcutManager.preHandleKeyEvent(ctrlT))
                .thenReturn(KeyEventPreHandleResult.NOT_HANDLED);

        assertTrue(chromeActivity.dispatchKeyEvent(searchDown));
        assertTrue(chromeActivity.dispatchKeyEvent(menuDown));
        chromeActivity.dispatchKeyEvent(ctrlT);
        verify(shortcutManager, never()).preHandleKeyEvent(ctrlT);

        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED, chromeActivity.preHandleKeyboardEvent(ctrlT));
        verify(shortcutManager).preHandleKeyEvent(ctrlT);

        chromeActivity.setBrowserShortcutManagerForTesting(null);
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                chromeActivity.preHandleKeyboardEvent(searchDown));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING)
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testHandleKeyboardEvent_LegacyIgnoresNonAlphabeticF11() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        chromeActivity.mNativeInitialized = true;
        chromeActivity.mConsumeOnKeyDown = true;

        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);
        assertFalse(
                chromeActivity.handleKeyboardEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F11)));

        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        assertTrue(
                chromeActivity.handleKeyboardEvent(
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F11)));
    }

    @Test
    public void testManagedByMenuAction() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        when(mTabModel.getProfile()).thenReturn(mProfile);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.managed_by_menu_id, /* fromMenu= */ false));
        assertEquals(0, userActionTester.getActionCount("MobileMenuManagedBy"));

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.managed_by_menu_id, /* fromMenu= */ true));
        verify(mTabCreator, times(2))
                .createNewTab(
                        mLoadUrlParamsCaptor.capture(),
                        eq(TabLaunchType.FROM_CHROME_UI),
                        eq(mActivityTab));
        assertEquals(UrlConstants.MANAGEMENT_URL, mLoadUrlParamsCaptor.getValue().getUrl());
        assertEquals(1, userActionTester.getActionCount("MobileMenuManagedBy"));
    }

    @Test
    public void testAutoDarkWebContentsMenuAction() {
        TestChromeActivity chromeActivity = new TestChromeActivity();
        UserActionTester userActionTester = new UserActionTester();

        WebContentsDarkModeController.setInstanceForTesting(mDarkModeImpl);
        TrackerFactory.setTrackerForTests(mTracker);
        chromeActivity.setModalDialogManagerForTesting(mModalDialogManagerMock);

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mActivityTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        // Unhandled early-return when WebContents is null does not record the user action.
        when(mActivityTab.getWebContents()).thenReturn(null);
        assertFalse(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.auto_dark_web_contents_id, /* fromMenu= */ true));
        assertEquals(0, userActionTester.getActionCount("MobileMenuAutoDark"));

        when(mActivityTab.getWebContents()).thenReturn(mWebContents);
        when(mDarkModeImpl.isEnabledForUrl(mProfile, JUnitTestGURLs.EXAMPLE_URL)).thenReturn(false);

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.auto_dark_web_contents_id, /* fromMenu= */ false));
        assertEquals(0, userActionTester.getActionCount("MobileMenuAutoDark"));

        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.auto_dark_web_contents_id, /* fromMenu= */ true));
        verify(mDarkModeImpl, times(2))
                .setEnabledForUrl(mProfile, JUnitTestGURLs.EXAMPLE_URL, true);
        assertEquals(1, userActionTester.getActionCount("MobileMenuAutoDark"));

        when(mDarkModeImpl.isEnabledForUrl(mProfile, JUnitTestGURLs.EXAMPLE_URL)).thenReturn(true);
        assertTrue(
                chromeActivity.onMenuOrKeyboardAction(
                        R.id.auto_dark_web_contents_check_id, /* fromMenu= */ true));
        verify(mDarkModeImpl).setEnabledForUrl(mProfile, JUnitTestGURLs.EXAMPLE_URL, false);
        assertEquals(2, userActionTester.getActionCount("MobileMenuAutoDark"));
    }
}
