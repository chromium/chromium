// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.policy;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Bundle;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Robolectric tests for CombinedPolicyProvider */
@RunWith(BaseRobolectricTestRunner.class)
public class CombinedPolicyProviderTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private static final int NATIVE_POINTER = 1234;
    @Mock private PolicyConverter mPolicyConverter;
    @Mock private CombinedPolicyProvider.Natives mCombinedPolicyConverterJniMock;
    @Mock private PolicyMap mPolicyMap;

    @Before
    public void setup() {
        CombinedPolicyProviderJni.setInstanceForTesting(mCombinedPolicyConverterJniMock);
        CombinedPolicyProvider.setForTesting(new CombinedPolicyProvider());
    }

    /**
     * Dummy concrete class. Needed because PolicyProvider has final functions that cannot be
     * stubbed and is abstract so can't be directly instantiated to be spied upon.
     */
    static class DummyPolicyProvider extends PolicyProvider {
        public DummyPolicyProvider() {}

        @Override
        public void refresh() {
            // Do nothing
        }
    }

    @Test
    public void testRegisterProvider() {
        // Have to spy not mock here so that the real constructor gets called, hence avoiding
        // an assert in PolicyProvider.setManagerAndSource.
        PolicyProvider provider = spy(new DummyPolicyProvider());
        CombinedPolicyProvider.get().registerProvider(provider);
        // Can't verify PolicyProvider.setManagerAndSource directly because it is final.
        // This, at least, demonstrates that it has been called.
        verify(provider).startListeningForPolicyChanges();
        verify(provider, never()).refresh();
        assertEquals(
                CombinedPolicyProvider.get(),
                CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter));
        verify(provider).refresh();
        PolicyProvider provider2 = spy(new DummyPolicyProvider());
        CombinedPolicyProvider.get().registerProvider(provider2);
        verify(provider2).startListeningForPolicyChanges();
        verify(provider2).refresh();
    }

    @Test
    public void testOnSettingsAvailable_noNative() {
        // No native policy manager
        PolicyProvider provider = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider);
        Bundle b = new Bundle();
        b.putBoolean("BoolPolicy", true);
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        verify(mPolicyConverter, never()).setPolicy(anyString(), any());
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(anyInt());
    }

    @Test
    public void testOnSettingsAvailable_oneProvider() {
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(NATIVE_POINTER);

        PolicyProvider provider = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider);
        Bundle b = new Bundle();
        b.putBoolean("BoolPolicy", false);
        b.putInt("IntPolicy", 42);
        b.putString("StringPolicy", "A string");
        b.putStringArray("StringArrayPolicy", new String[] {"String1", "String2"});
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        verify(mPolicyConverter).setPolicy("BoolPolicy", false);
        verify(mPolicyConverter).setPolicy("IntPolicy", 42);
        verify(mPolicyConverter).setPolicy("StringPolicy", "A string");
        verify(mPolicyConverter)
                .setPolicy("StringArrayPolicy", new String[] {"String1", "String2"});
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);
    }

    @Test
    public void testOnSettingsAvailable_secondProvider() {
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(NATIVE_POINTER);

        PolicyProvider provider = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider);
        Bundle b = new Bundle();
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);

        // Second policy provider registered but no settings.
        PolicyProvider provider2 = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider2);
        b = new Bundle();
        b.putBoolean("BoolPolicy", true);
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);

        // Second call should have been ignored, so nothing should have been set
        verify(mPolicyConverter, never()).setPolicy(anyString(), anyBoolean());
        // and flush should have been called precisely once.
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);

        // Empty but valid bundle from second policy provider should set the policy and push it
        // to the native code
        b = new Bundle();
        CombinedPolicyProvider.get().onSettingsAvailable(1, b);
        verify(mPolicyConverter).setPolicy("BoolPolicy", true);
        verify(mCombinedPolicyConverterJniMock, times(2)).flushPolicies(NATIVE_POINTER);
    }

    @Test
    public void testCachePolicy() {
        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        PolicyCache.get().setReadableForTesting(true);

        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        Assert.assertEquals(0, CombinedPolicyProvider.get().getPolicyProvidersForTesting().size());
        Assert.assertTrue(CombinedPolicyProvider.get().isPolicyCacheEnabled());
        verify(mCombinedPolicyConverterJniMock).flushPolicies(NATIVE_POINTER);

        CombinedPolicyProvider.get().registerProvider(new DummyPolicyProvider());
        Assert.assertEquals(1, CombinedPolicyProvider.get().getPolicyProvidersForTesting().size());
        Assert.assertFalse(CombinedPolicyProvider.get().isPolicyCacheEnabled());

        CombinedPolicyProvider.get().registerProvider(new DummyPolicyProvider());
        Assert.assertEquals(2, CombinedPolicyProvider.get().getPolicyProvidersForTesting().size());
        Assert.assertFalse(CombinedPolicyProvider.get().isPolicyCacheEnabled());

        Bundle b = new Bundle();
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        CombinedPolicyProvider.get().onSettingsAvailable(1, b);
        verify(mCombinedPolicyConverterJniMock, times(2)).flushPolicies(NATIVE_POINTER);
    }

    @Test
    public void testCacheForceForegroundPriorityForAllTabs() {
        when(mPolicyMap.getIntValue(anyString())).thenReturn(null);
        when(mPolicyMap.getBooleanValue(anyString())).thenReturn(null);
        when(mPolicyMap.getStringValue(anyString())).thenReturn(null);
        when(mPolicyMap.getListValueAsString(anyString())).thenReturn(null);

        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        PolicyCache.get().setReadableForTesting(true);
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mPolicyConverter, never()).setPolicy(anyString(), any());
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(NATIVE_POINTER);

        when(mPolicyMap.getBooleanValue("ForceForegroundPriorityForAllTabs")).thenReturn(true);
        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        CombinedPolicyProvider.setForTesting(new CombinedPolicyProvider());
        PolicyCache.get().setReadableForTesting(true);
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mPolicyConverter).setPolicy("ForceForegroundPriorityForAllTabs", true);
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);

        when(mPolicyMap.getBooleanValue("ForceForegroundPriorityForAllTabs")).thenReturn(false);
        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        CombinedPolicyProvider.setForTesting(new CombinedPolicyProvider());
        PolicyCache.get().setReadableForTesting(true);
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mPolicyConverter).setPolicy("ForceForegroundPriorityForAllTabs", false);
        verify(mCombinedPolicyConverterJniMock, times(2)).flushPolicies(NATIVE_POINTER);

        when(mPolicyMap.getBooleanValue("ForceForegroundPriorityForAllTabs")).thenReturn(null);
        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        CombinedPolicyProvider.setForTesting(new CombinedPolicyProvider());
        PolicyCache.get().setReadableForTesting(true);
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mCombinedPolicyConverterJniMock, times(2)).flushPolicies(NATIVE_POINTER);
    }

    @Test
    public void testLinkNativeUnlink() {
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);

        PolicyProvider provider = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider);

        // Cache policies, which disables cache readability during the active session.
        PolicyCacheUpdater.cachePolicies(mPolicyMap);
        Assert.assertFalse(PolicyCache.get().isReadable());

        // Unlink the native policy provider (passing 0).
        CombinedPolicyProvider.linkNative(0, null);

        // Verify that unlinking restores cache readability.
        Assert.assertTrue(PolicyCache.get().isReadable());

        // Trigger a policy update after unlinking and verify that the updates are ignored.
        Bundle b = new Bundle();
        b.putBoolean("BoolPolicy", false);
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        verify(mPolicyConverter, never()).setPolicy("BoolPolicy", false);
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(anyInt());
    }

    @Test
    public void testRefreshPolicies() {
        CombinedPolicyProvider.linkNative(NATIVE_POINTER, mPolicyConverter);
        verify(mCombinedPolicyConverterJniMock, never()).flushPolicies(NATIVE_POINTER);

        PolicyProvider provider = new DummyPolicyProvider();
        PolicyProvider provider2 = new DummyPolicyProvider();
        CombinedPolicyProvider.get().registerProvider(provider);
        CombinedPolicyProvider.get().registerProvider(provider2);
        Bundle b = new Bundle();
        b.putBoolean("BoolPolicy", true);
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        CombinedPolicyProvider.get().onSettingsAvailable(1, b);
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);

        CombinedPolicyProvider.get().refreshPolicies();
        // This should have cleared the cached policies, so onSettingsAvailable should now do
        // nothing until both providers have settings.
        CombinedPolicyProvider.get().onSettingsAvailable(0, b);
        // Still only one call.
        verify(mCombinedPolicyConverterJniMock, times(1)).flushPolicies(NATIVE_POINTER);
        b = new Bundle();
        b.putBoolean("BoolPolicy", false);
        CombinedPolicyProvider.get().onSettingsAvailable(1, b);
        // That should have caused the second flush.
        verify(mCombinedPolicyConverterJniMock, times(2)).flushPolicies(NATIVE_POINTER);
        // And the policy should have been set to the new value.
        verify(mPolicyConverter).setPolicy("BoolPolicy", false);
    }

    @Test
    public void testTerminateIncognitoSession() {
        CombinedPolicyProvider.PolicyChangeListener l =
                mock(CombinedPolicyProvider.PolicyChangeListener.class);
        CombinedPolicyProvider.get().addPolicyChangeListener(l);
        CombinedPolicyProvider.get().terminateIncognitoSession();
        verify(l).terminateIncognitoSession();
        CombinedPolicyProvider.get().removePolicyChangeListener(l);
        CombinedPolicyProvider.get().terminateIncognitoSession();
        // Should still have only called the listener once
        verify(l).terminateIncognitoSession();
    }

    @Test
    public void testDestroy() {
        PolicyProvider provider = spy(new DummyPolicyProvider());
        CombinedPolicyProvider.get().registerProvider(provider);
        CombinedPolicyProvider.get().destroy();
        verify(provider).destroy();
    }
}
