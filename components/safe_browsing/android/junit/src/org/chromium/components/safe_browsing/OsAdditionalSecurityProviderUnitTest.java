// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.safe_browsing;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.pm.PackageManager;
import android.os.Build;
import android.security.advancedprotection.AdvancedProtectionManager;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link OsAdditionalSecurityProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OsAdditionalSecurityProviderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private OsAdditionalSecurityProvider.Observer mObserver;

    private TestContext mContext;

    // Avoids declaring an AdvancedProtectionManager field on the test class so Robolectric SDK < 36
    // sandboxes do not fail with NoClassDefFoundError during field reflection.
    private static class TestContext extends ContextWrapper {
        private int mPermissionResult = PackageManager.PERMISSION_DENIED;
        private Object mAdvancedProtectionService;
        private boolean mRequestedAdvancedProtectionService;

        TestContext(Context base) {
            super(base);
        }

        void setPermissionResult(int permissionResult) {
            mPermissionResult = permissionResult;
        }

        void setAdvancedProtectionService(Object service) {
            mAdvancedProtectionService = service;
        }

        boolean requestedAdvancedProtectionService() {
            return mRequestedAdvancedProtectionService;
        }

        @Override
        public int checkPermission(String permission, int pid, int uid) {
            if (Manifest.permission.QUERY_ADVANCED_PROTECTION_MODE.equals(permission)) {
                return mPermissionResult;
            }
            return super.checkPermission(permission, pid, uid);
        }

        @Override
        public Object getSystemService(String name) {
            if (Context.ADVANCED_PROTECTION_SERVICE.equals(name)) {
                mRequestedAdvancedProtectionService = true;
                return mAdvancedProtectionService;
            }
            return super.getSystemService(name);
        }
    }

    @Before
    public void setUp() {
        mContext = new TestContext(RuntimeEnvironment.getApplication());
        ContextUtils.initApplicationContextForTests(mContext);
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testBelowBaklava_doesNotQueryManager() {
        mContext.setPermissionResult(PackageManager.PERMISSION_GRANTED);

        var provider = new OsAdditionalSecurityProvider();

        assertFalse(provider.isAdvancedProtectionRequestedByOs());
        assertFalse(mContext.requestedAdvancedProtectionService());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testPermissionDenied_doesNotQueryManager() {
        AdvancedProtectionManager manager = mock(AdvancedProtectionManager.class);
        mContext.setAdvancedProtectionService(manager);
        mContext.setPermissionResult(PackageManager.PERMISSION_DENIED);

        var provider = new OsAdditionalSecurityProvider();

        assertFalse(provider.isAdvancedProtectionRequestedByOs());
        assertFalse(mContext.requestedAdvancedProtectionService());
        verify(manager, never()).isAdvancedProtectionEnabled();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testNullManager_returnsFalseWithoutCrashing() {
        mContext.setAdvancedProtectionService(null);
        mContext.setPermissionResult(PackageManager.PERMISSION_GRANTED);

        var provider = new OsAdditionalSecurityProvider();

        assertFalse(provider.isAdvancedProtectionRequestedByOs());
        assertTrue(mContext.requestedAdvancedProtectionService());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testSecurityExceptionOnQuery_returnsFalseWithoutCrashing() {
        AdvancedProtectionManager manager = mock(AdvancedProtectionManager.class);
        mContext.setAdvancedProtectionService(manager);
        mContext.setPermissionResult(PackageManager.PERMISSION_GRANTED);
        when(manager.isAdvancedProtectionEnabled())
                .thenThrow(
                        new SecurityException(
                                "Access denied, requires:"
                                        + " android.permission.QUERY_ADVANCED_PROTECTION_MODE"));

        var provider = new OsAdditionalSecurityProvider();

        assertFalse(provider.isAdvancedProtectionRequestedByOs());
        verify(manager, never()).registerAdvancedProtectionCallback(any(), any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testSecurityExceptionOnRegisterCallback_preservesQueriedValue() {
        AdvancedProtectionManager manager = mock(AdvancedProtectionManager.class);
        mContext.setAdvancedProtectionService(manager);
        mContext.setPermissionResult(PackageManager.PERMISSION_GRANTED);
        when(manager.isAdvancedProtectionEnabled()).thenReturn(true);
        doThrow(new SecurityException("Access denied"))
                .when(manager)
                .registerAdvancedProtectionCallback(any(), any());

        var provider = new OsAdditionalSecurityProvider();

        assertTrue(provider.isAdvancedProtectionRequestedByOs());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testPermissionGranted_queriesAndNotifiesObserver() {
        AdvancedProtectionManager manager = mock(AdvancedProtectionManager.class);
        mContext.setAdvancedProtectionService(manager);
        mContext.setPermissionResult(PackageManager.PERMISSION_GRANTED);
        when(manager.isAdvancedProtectionEnabled()).thenReturn(true);

        var provider = new OsAdditionalSecurityProvider();
        provider.addObserver(mObserver);
        assertTrue(provider.isAdvancedProtectionRequestedByOs());

        var callbackCaptor = ArgumentCaptor.forClass(AdvancedProtectionManager.Callback.class);
        verify(manager).registerAdvancedProtectionCallback(any(), callbackCaptor.capture());

        callbackCaptor.getValue().onAdvancedProtectionChanged(false);
        ShadowLooper.idleMainLooper();

        assertFalse(provider.isAdvancedProtectionRequestedByOs());
        verify(mObserver).onAdvancedProtectionOsSettingChanged();
    }
}
