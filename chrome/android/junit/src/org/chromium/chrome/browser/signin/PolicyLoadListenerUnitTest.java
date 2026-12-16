// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.never;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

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
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowProcess;

import org.chromium.base.Callback;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.components.policy.PolicyService;

/** Unit tests for PolicyLoadListener. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowProcess.class})
// TODO(crbug.com/40182398): Change to use paused loop. See crbug for details.
public class PolicyLoadListenerUnitTest {
    private static final String LOADED_POLICY_READY = "Policy service should be ready to read.";
    private static final String LOADED_NO_POLICY = "Policy should not exist.";
    private static final String LOADING_NOT_FINISHED =
            "Whether policy might exist should be not decided yet.";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Spy
    public OneshotSupplierImpl<PolicyService> mTestPolicyServiceSupplier =
            new OneshotSupplierImpl<>();

    @Spy public Callback<Boolean> mListener;
    @Mock public PolicyService mPolicyService;
    @Mock public AppRestrictionSupplier mTestAppRestrictionInfo;

    private PolicyService.Observer mPolicyServiceObserver;
    private Callback<Boolean> mAppRestrictionsCallback;
    private PolicyLoadListener mPolicyLoadListener;

    @Before
    public void setUp() {
        doCallback((Callback<Boolean> callback) -> mAppRestrictionsCallback = callback)
                .when(mTestAppRestrictionInfo)
                .onAvailable(any());

        mPolicyLoadListener =
                new PolicyLoadListener(mTestAppRestrictionInfo, mTestPolicyServiceSupplier);
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());

        Mockito.verify(mTestAppRestrictionInfo).onAvailable(mAppRestrictionsCallback);
        Mockito.verify(mTestPolicyServiceSupplier).onAvailable(any());
    }

    @Test
    public void testAppRestrictionNotFound() {
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        mAppRestrictionsCallback.onResult(false);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertFalse(LOADED_NO_POLICY, mPolicyLoadListener.get());
        Mockito.verify(mListener).onResult(false);
    }

    @Test
    public void testAppRestrictionFoundAndPolicyLoaded() {
        doCallback((PolicyService.Observer observer) -> mPolicyServiceObserver = observer)
                .when(mPolicyService)
                .addObserver(any());
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        mAppRestrictionsCallback.onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(any());

        mTestPolicyServiceSupplier.set(mPolicyService);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(any());

        setPolicyServiceInitialized();
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertTrue(LOADED_POLICY_READY, mPolicyLoadListener.get());
        Mockito.verify(mListener).onResult(true);
    }

    @Test
    public void testPolicyInitializedWithoutAppRestriction() {
        doCallback((PolicyService.Observer observer) -> mPolicyServiceObserver = observer)
                .when(mPolicyService)
                .addObserver(any());
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        mTestPolicyServiceSupplier.set(mPolicyService);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(any());

        setPolicyServiceInitialized();
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertTrue(LOADED_POLICY_READY, mPolicyLoadListener.get());
        Mockito.verify(mListener).onResult(true);

        mAppRestrictionsCallback.onResult(true);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertTrue(
                "App restriction arrives after policy initialized should be ignored.",
                mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(false);
    }

    @Test
    public void testPolicyInitializedBeforeSupplied() {
        setPolicyServiceInitialized();
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());

        mTestPolicyServiceSupplier.set(mPolicyService);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertTrue(LOADED_POLICY_READY, mPolicyLoadListener.get());
    }

    @Test
    public void testAddListenerAfterFinished() {
        mAppRestrictionsCallback.onResult(false);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertFalse(LOADED_NO_POLICY, mPolicyLoadListener.get());

        Assert.assertFalse(LOADED_NO_POLICY, mPolicyLoadListener.onAvailable(mListener));
        RobolectricUtil.runAllBackgroundAndUi();
        Mockito.verify(mListener).onResult(false);
    }

    @Test
    public void testDestroyAfterStart_AppRestrictions() {
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        mPolicyLoadListener.destroy();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(anyBoolean());

        // Even when no app restrictions were found, listeners will not be informed after #destroy,
        // and the state for PolicyLoadListener should stay at not finished.
        mAppRestrictionsCallback.onResult(false);
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(anyBoolean());
    }

    @Test
    public void testDestroyAfterStart_PolicyInitialized() {
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        mPolicyLoadListener.destroy();
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(anyBoolean());

        // Even when policy service is initialized, listeners will not be informed after #destroy,
        // and the state for PolicyLoadListener should stay at not finished.
        mTestPolicyServiceSupplier.set(mPolicyService);
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.get());
        Mockito.verify(mListener, never()).onResult(anyBoolean());
    }

    @Test
    public void testDestroyAfterStart_PolicyInitializedInterleaved() {
        Assert.assertNull(LOADING_NOT_FINISHED, mPolicyLoadListener.onAvailable(mListener));

        // OneshotSupplierImpl will post to a Handler when it runs callbacks.
        mAppRestrictionsCallback.onResult(false);
        Assert.assertFalse(LOADED_NO_POLICY, mPolicyLoadListener.get());

        // Because #destroy() is called before mListener has been notified (it is posted),
        // the notification should be dropped.
        mPolicyLoadListener.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        Mockito.verify(mListener, never()).onResult(anyBoolean());
    }

    private void setPolicyServiceInitialized() {
        Mockito.when(mPolicyService.isInitializationComplete()).thenReturn(true);
        if (mPolicyServiceObserver != null) mPolicyServiceObserver.onPolicyServiceInitialized();
    }
}
