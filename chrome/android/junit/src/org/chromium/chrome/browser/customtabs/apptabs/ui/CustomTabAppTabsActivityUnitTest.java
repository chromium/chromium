// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.widget.FrameLayout;

import androidx.appcompat.app.AppCompatDelegate;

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
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Promise;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeRobolectricTestRunner;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;

import java.util.function.BooleanSupplier;

/** Unit tests for {@link CustomTabAppTabsActivity}. */
@RunWith(ChromeRobolectricTestRunner.class)
public class CustomTabAppTabsActivityUnitTest {
    private static final String CLIENT_PACKAGE = "com.example.client";
    private static final int CURRENT_TAB_ID = 42;
    private static final int PICKED_TAB_ID = 41;
    private static final String ACCOUNT_ID = "account@example.com";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ChromeBrowserInitializer mBrowserInitializer;
    @Mock private Profile mProfile;
    @Mock private CustomTabAppTabModelOrchestrator mOrchestrator;
    @Mock private CustomTabAppTabsCoordinator mCoordinator;
    @Mock private CustomTabAppTabModel mModel;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;

    private static @Nullable CustomTabAppTabModelOrchestrator sOrchestrator;
    private static @Nullable CustomTabAppTabsCoordinator sCoordinator;
    private static CustomTabAppTabsMediator.@Nullable Delegate sDelegate;
    private static @Nullable CustomTabAppTabModel sCoordinatorModel;

    private Promise<CustomTabAppTabModel> mModelPromise;
    private ActivityController<TestCustomTabAppTabsActivity> mController;

    /** Injects the orchestrator and coordinator mocks. */
    public static class TestCustomTabAppTabsActivity extends CustomTabAppTabsActivity {
        @Override
        protected @Nullable CustomTabAppTabModelOrchestrator getOrchestrator(
                String clientPackageName, @Nullable String accountId) {
            assertEquals(CLIENT_PACKAGE, clientPackageName);
            assertEquals(ACCOUNT_ID, accountId);
            return sOrchestrator;
        }

        @Override
        protected CustomTabAppTabsCoordinator createCoordinator(
                CustomTabAppTabModel model, CustomTabAppTabsMediator.Delegate delegate) {
            sCoordinatorModel = model;
            sDelegate = delegate;
            when(sCoordinator.getView()).thenReturn(new FrameLayout(this));
            return sCoordinator;
        }
    }

    @Before
    public void setUp() {
        // SnackbarActivity#onStart() would otherwise query native Glic services.
        ChromeFeatureList.sGlicShowTaskInProgressSnackbar.setForTesting(false);
        ChromeBrowserInitializer.setForTesting(mBrowserInitializer);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        // The intent carries a profile token; resolve it to the test profile.
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mProfile))
                .thenReturn(new byte[] {1, 2, 3});
        doAnswer(
                        invocation -> {
                            invocation.<Callback<Profile>>getArgument(1).onResult(mProfile);
                            return null;
                        })
                .when(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), any());

        mModelPromise = new Promise<>();
        when(mOrchestrator.createTabModel(any(BooleanSupplier.class), anyInt()))
                .thenReturn(mModelPromise);
        sOrchestrator = mOrchestrator;
        sCoordinator = mCoordinator;
    }

    @After
    public void tearDown() {
        if (mController != null) mController.destroy();
        sOrchestrator = null;
        sCoordinator = null;
        sDelegate = null;
        sCoordinatorModel = null;
    }

    private TestCustomTabAppTabsActivity launch(Intent intent) {
        mController = Robolectric.buildActivity(TestCustomTabAppTabsActivity.class, intent);
        mController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        mController.create().start().resume();
        return mController.get();
    }

    private TestCustomTabAppTabsActivity launch() {
        return launch(/* isInNightMode= */ false);
    }

    private TestCustomTabAppTabsActivity launch(boolean isInNightMode) {
        Intent intent =
                CustomTabAppTabsActivity.createIntent(
                        ContextUtils.getApplicationContext(),
                        mProfile,
                        CLIENT_PACKAGE,
                        ACCOUNT_ID,
                        CURRENT_TAB_ID,
                        isInNightMode);
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        intent.setClass(ContextUtils.getApplicationContext(), TestCustomTabAppTabsActivity.class);
        return launch(intent);
    }

    private void fulfillModel() {
        mModelPromise.fulfill(mModel);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
    }

    private static void assertFinishedCanceled(Activity activity) {
        assertTrue(activity.isFinishing());
        assertEquals(Activity.RESULT_CANCELED, Shadows.shadowOf(activity).getResultCode());
    }

    @Test
    public void testNothingToShow_finishesCanceled() {
        // Missing client package.
        Intent intent =
                new Intent(
                        ContextUtils.getApplicationContext(), TestCustomTabAppTabsActivity.class);
        assertFinishedCanceled(launch(intent));
        verify(mOrchestrator, never()).createTabModel(any(BooleanSupplier.class), anyInt());
        mController.destroy();
        mController = null;

        // No orchestrator for the client package.
        sOrchestrator = null;
        assertFinishedCanceled(launch());
    }

    @Test
    public void testTabStateNotReady_finishesCanceled() {
        when(mOrchestrator.createTabModel(any(BooleanSupplier.class), anyInt()))
                .thenThrow(new IllegalStateException("not ready"));
        TestCustomTabAppTabsActivity activity = launch();

        assertFinishedCanceled(activity);
    }

    @Test
    public void testModelReady_showsCoordinatorWithCurrentTabHighlighted() {
        TestCustomTabAppTabsActivity activity = launch();
        verify(mOrchestrator).createTabModel(any(BooleanSupplier.class), eq(CURRENT_TAB_ID));
        assertNull(sCoordinatorModel);

        fulfillModel();

        assertSame(mModel, sCoordinatorModel);
        verify(mCoordinator).show();
        assertFalse(activity.isFinishing());
    }

    @Test
    public void testTabPicked_destroysCoordinatorAndReturnsTabId() {
        TestCustomTabAppTabsActivity activity = launch();
        fulfillModel();

        sDelegate.onTabPicked(PICKED_TAB_ID);

        verify(mCoordinator).destroy();
        assertTrue(activity.isFinishing());
        ShadowActivity shadowActivity = Shadows.shadowOf(activity);
        assertEquals(Activity.RESULT_OK, shadowActivity.getResultCode());
        assertEquals(
                PICKED_TAB_ID,
                CustomTabAppTabsActivity.getSelectedTabId(
                        shadowActivity.getResultCode(), shadowActivity.getResultIntent()));
    }

    @Test
    public void testDismissed_destroysCoordinatorAndCancels() {
        TestCustomTabAppTabsActivity activity = launch();
        fulfillModel();

        sDelegate.onDismissed();

        verify(mCoordinator).destroy();
        assertFinishedCanceled(activity);
    }

    @Test
    public void testBackAfterModelReady_routesToCoordinator() {
        when(mCoordinator.handleBackPressed()).thenReturn(true);
        TestCustomTabAppTabsActivity activity = launch();
        fulfillModel();

        activity.getOnBackPressedDispatcher().onBackPressed();

        verify(mCoordinator).handleBackPressed();
        assertFalse(activity.isFinishing());
    }

    @Test
    public void testBackBeforeModelReady_cancelsAndDestroysLateModel() {
        TestCustomTabAppTabsActivity activity = launch();

        activity.getOnBackPressedDispatcher().onBackPressed();
        assertFinishedCanceled(activity);

        fulfillModel();
        verify(mModel).destroy();
        assertNull(sCoordinatorModel);
    }

    @Test
    public void testDestroyedModel_finishesCanceled() {
        when(mModel.isDestroyed()).thenReturn(true);
        TestCustomTabAppTabsActivity activity = launch();

        fulfillModel();

        assertFinishedCanceled(activity);
        assertNull(sCoordinatorModel);
    }

    @Test
    public void testActivityDestroyed_destroysCoordinator() {
        launch();
        fulfillModel();

        mController.destroy();
        mController = null;

        verify(mCoordinator).destroy();
    }

    @Test
    public void testIsCanceled_trueOnceFinished() {
        TestCustomTabAppTabsActivity activity = launch();
        ArgumentCaptor<BooleanSupplier> isCanceled = ArgumentCaptor.forClass(BooleanSupplier.class);
        verify(mOrchestrator).createTabModel(isCanceled.capture(), eq(CURRENT_TAB_ID));
        assertFalse(isCanceled.getValue().getAsBoolean());

        activity.getOnBackPressedDispatcher().onBackPressed();
        assertTrue(isCanceled.getValue().getAsBoolean());
    }

    @Test
    public void testBackNotHandledByCoordinator_cancels() {
        when(mCoordinator.handleBackPressed()).thenReturn(false);
        TestCustomTabAppTabsActivity activity = launch();
        fulfillModel();

        activity.getOnBackPressedDispatcher().onBackPressed();

        assertFinishedCanceled(activity);
    }

    @Test
    public void testDestroyedWithoutFinishing_destroysLateModelWithoutFinishing() {
        // E.g. recreated for a configuration change while the model loads.
        TestCustomTabAppTabsActivity activity = launch();
        mController.destroy();
        mController = null;

        fulfillModel();

        verify(mModel).destroy();
        assertFalse(activity.isFinishing());
        assertNull(sCoordinatorModel);
    }

    @Test
    public void testOnlyFirstOutcomeIsReported() {
        TestCustomTabAppTabsActivity activity = launch();
        fulfillModel();

        sDelegate.onTabPicked(PICKED_TAB_ID);
        sDelegate.onDismissed();

        verify(mCoordinator, times(1)).destroy();
        ShadowActivity shadowActivity = Shadows.shadowOf(activity);
        assertEquals(Activity.RESULT_OK, shadowActivity.getResultCode());
        assertEquals(
                PICKED_TAB_ID,
                CustomTabAppTabsActivity.getSelectedTabId(
                        shadowActivity.getResultCode(), shadowActivity.getResultIntent()));
    }

    @Test
    public void testHasModalDialogManager() {
        // TabListEditorCoordinator requires a non-null ModalDialogManager.
        assertNotNull(launch().getModalDialogManager());
    }

    @Test
    public void testNightMode_matchesLaunchingCustomTab() {
        assertEquals(
                AppCompatDelegate.MODE_NIGHT_YES,
                launch(/* isInNightMode= */ true).getDelegate().getLocalNightMode());
        mController.destroy();
        mController = null;

        assertEquals(
                AppCompatDelegate.MODE_NIGHT_NO,
                launch(/* isInNightMode= */ false).getDelegate().getLocalNightMode());
    }

    @Test
    public void testGetSelectedTabId_noPick_returnsInvalid() {
        Intent data = new Intent().putExtra(CustomTabAppTabsActivity.EXTRA_SELECTED_TAB_ID, 7);
        assertEquals(
                Tab.INVALID_TAB_ID,
                CustomTabAppTabsActivity.getSelectedTabId(Activity.RESULT_CANCELED, data));
        assertEquals(
                Tab.INVALID_TAB_ID,
                CustomTabAppTabsActivity.getSelectedTabId(Activity.RESULT_OK, null));
        assertEquals(7, CustomTabAppTabsActivity.getSelectedTabId(Activity.RESULT_OK, data));
    }
}
