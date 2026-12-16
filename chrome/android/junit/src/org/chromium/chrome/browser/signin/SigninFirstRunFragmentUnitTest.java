// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.firstrun.FirstRunPageDelegate;
import org.chromium.chrome.browser.firstrun.FirstRunUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.policy.EnterpriseInfo.OwnedState;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link SigninFirstRunFragment}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninFirstRunFragmentUnitTest {
    /** Subclass providing a mock {@link FirstRunPageDelegate} while attached to a host activity. */
    public static class TestSigninFirstRunFragment extends SigninFirstRunFragment {
        private @Nullable FirstRunPageDelegate mDelegate;

        void setPageDelegate(FirstRunPageDelegate delegate) {
            mDelegate = delegate;
        }

        @Override
        public @Nullable FirstRunPageDelegate getPageDelegate() {
            return getActivity() == null ? null : mDelegate;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private FirstRunPageDelegate mDelegateMock;
    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManagerMock;
    @Mock private EnterpriseInfo mEnterpriseInfoMock;

    private @Nullable ActivityController<BlankUiTestActivity> mActivityController;

    @After
    public void tearDown() {
        if (mActivityController != null) {
            mActivityController.pause().stop().destroy();
            mActivityController = null;
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.FRE_STRING_CHANGES)
    public void testFreStrings_flagDisabled() {
        assertEquals(R.string.signin_fre_title, SigninFirstRunFragment.getTitleStringId());
        assertEquals(R.string.signin_fre_subtitle, SigninFirstRunFragment.getSubtitleStringId());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.FRE_STRING_CHANGES)
    public void testFreStrings_flagEnabledWithoutParams() {
        assertEquals(R.string.signin_fre_title, SigninFirstRunFragment.getTitleStringId());
        assertEquals(R.string.signin_fre_subtitle, SigninFirstRunFragment.getSubtitleStringId());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_PERSONALIZED
                    + "/true")
    public void testFreStrings_personalizedArm() {
        assertEquals(
                R.string.signin_fre_personalized_title, SigninFirstRunFragment.getTitleStringId());
        assertEquals(
                R.string.signin_fre_experiment_subtitle,
                SigninFirstRunFragment.getSubtitleStringId());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_SAFETY
                    + "/true")
    public void testFreStrings_safetyArm() {
        assertEquals(R.string.signin_fre_safety_title, SigninFirstRunFragment.getTitleStringId());
        assertEquals(
                R.string.signin_fre_experiment_subtitle,
                SigninFirstRunFragment.getSubtitleStringId());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.FRE_STRING_CHANGES
                    + ":"
                    + ChromeFeatureList.FRE_STRING_CHANGES_SEAMLESSNESS
                    + "/true")
    public void testFreStrings_seamlessnessArm() {
        assertEquals(
                R.string.signin_fre_seamlessness_title, SigninFirstRunFragment.getTitleStringId());
        assertEquals(
                R.string.signin_fre_experiment_subtitle,
                SigninFirstRunFragment.getSubtitleStringId());
    }

    @Test
    public void testExitFirstRun_afterActivityDestroyed_doesNotCrashOrExit() {
        SigninFirstRunFragment fragment = launchFragmentForTosSkip();
        BlankUiTestActivity activity = mActivityController.get();

        activity.finish();
        mActivityController.pause().stop().destroy();
        mActivityController = null;

        assertFalse(fragment.isDetached());
        assertFalse(fragment.isAdded());
        assertNull(fragment.getPageDelegate());

        assertDelayedExitSkipped(fragment);
    }

    @Test
    public void testExitFirstRun_whileActivityFinishing_doesNotExit() {
        SigninFirstRunFragment fragment = launchFragmentForTosSkip();
        BlankUiTestActivity activity = mActivityController.get();

        activity.finish();

        assertTrue(fragment.isAdded());
        assertNotNull(fragment.getPageDelegate());
        assertTrue(activity.isFinishing());

        assertDelayedExitSkipped(fragment);
    }

    @Test
    public void testExitFirstRun_whenFragmentDetached_doesNotExit() {
        SigninFirstRunFragment fragment = launchFragmentForTosSkip();
        BlankUiTestActivity activity = mActivityController.get();

        activity.getSupportFragmentManager().beginTransaction().detach(fragment).commitNow();

        assertTrue(fragment.isDetached());
        assertFalse(fragment.isAdded());
        assertNotNull(fragment.getPageDelegate());
        assertFalse(activity.isFinishing());

        assertDelayedExitSkipped(fragment);
    }

    @Test
    public void testExitFirstRun_whenStillAttached_exitsFirstRun() {
        SigninFirstRunFragment fragment = launchFragmentForTosSkip();

        assertFalse(fragment.getDelayedExitFirstRunCalledForTesting());
        ShadowLooper.idleMainLooper(FirstRunUtils.getSkipTosExitDelayMs(), TimeUnit.MILLISECONDS);
        assertTrue(fragment.getDelayedExitFirstRunCalledForTesting());
        verify(mDelegateMock).exitFirstRun();
    }

    private SigninFirstRunFragment launchFragmentForTosSkip() {
        AccountManagerFacadeProvider.setInstanceForTests(new FakeAccountManagerFacade());
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManagerMock);
        EnterpriseInfo.setInstanceForTest(mEnterpriseInfoMock);
        FirstRunUtils.setCctTosDialogEnabledForTesting(false);

        OneshotSupplierImpl<Boolean> policyLoadListener = new OneshotSupplierImpl<>();
        when(mDelegateMock.isLaunchedFromCct()).thenReturn(true);
        when(mDelegateMock.getPolicyLoadListener()).thenReturn(policyLoadListener);
        when(mDelegateMock.getNativeInitializationPromise()).thenReturn(new Promise<>());
        when(mDelegateMock.getProfileProviderSupplier()).thenReturn(new OneshotSupplierImpl<>());
        when(mDelegateMock.getChildAccountStatusSupplier()).thenReturn(new OneshotSupplierImpl<>());
        doCallback(
                        (Callback<OwnedState> callback) ->
                                callback.onResult(
                                        new OwnedState(
                                                /* isDeviceOwned= */ true,
                                                /* isProfileOwned= */ false)))
                .when(mEnterpriseInfoMock)
                .getDeviceEnterpriseInfo(any());

        mActivityController = Robolectric.buildActivity(BlankUiTestActivity.class).setup();

        TestSigninFirstRunFragment fragment = new TestSigninFirstRunFragment();
        fragment.setPageDelegate(mDelegateMock);
        mActivityController
                .get()
                .getSupportFragmentManager()
                .beginTransaction()
                .add(android.R.id.content, fragment)
                .commitNow();

        policyLoadListener.set(true);
        ShadowLooper.idleMainLooper();
        return fragment;
    }

    private void assertDelayedExitSkipped(SigninFirstRunFragment fragment) {
        assertFalse(fragment.getDelayedExitFirstRunCalledForTesting());
        ShadowLooper.idleMainLooper(FirstRunUtils.getSkipTosExitDelayMs(), TimeUnit.MILLISECONDS);
        assertTrue(fragment.getDelayedExitFirstRunCalledForTesting());
        verify(mDelegateMock, never()).exitFirstRun();
    }
}
