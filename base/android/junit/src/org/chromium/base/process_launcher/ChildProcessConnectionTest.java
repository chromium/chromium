// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.process_launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.or;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.isNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Process;
import android.os.RemoteException;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.annotation.Config;

import org.chromium.base.ApkInfo;
import org.chromium.base.BaseFeatures;
import org.chromium.base.ChildBindingState;
import org.chromium.base.library_loader.IRelroLibInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;

/** Unit tests for ChildProcessConnection. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChildProcessConnectionTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static class ChildServiceConnectionMock implements ChildServiceConnection {
        private final Intent mBindIntent;
        private final ChildServiceConnectionDelegate mDelegate;
        private boolean mBound;
        private int mGroup;
        private int mImportanceInGroup;
        private boolean mBindResult = true;

        public ChildServiceConnectionMock(
                Intent bindIntent, ChildServiceConnectionDelegate delegate) {
            mBindIntent = bindIntent;
            mDelegate = delegate;
        }

        @Override
        public boolean bindServiceConnection() {
            mBound = mBindResult;
            return mBindResult;
        }

        @Override
        public void unbindServiceConnection(@Nullable Runnable onStateChangeCallback) {
            mBound = false;
            if (onStateChangeCallback != null) {
                onStateChangeCallback.run();
            }
        }

        @Override
        public boolean isBound() {
            return mBound;
        }

        @Override
        public boolean updateGroupImportance(int group, int importanceInGroup) {
            mGroup = group;
            mImportanceInGroup = importanceInGroup;
            return true;
        }

        @Override
        public void retire() {
            mBound = false;
        }

        @Override
        public void rebindService(int bindFlags, boolean urgent) {}

        public void setBindResult(boolean result) {
            mBindResult = result;
        }

        public void notifyServiceConnected(IBinder service) {
            mDelegate.onServiceConnected(service);
        }

        public void notifyServiceDisconnected() {
            mDelegate.onServiceDisconnected();
        }

        public Intent getBindIntent() {
            return mBindIntent;
        }

        public int getGroup() {
            return mGroup;
        }

        public int getImportanceInGroup() {
            return mImportanceInGroup;
        }
    }

    private final ChildServiceConnectionFactory mServiceConnectionFactory =
            new ChildServiceConnectionFactory() {
                @Override
                public ChildServiceConnection createConnection(
                        Intent bindIntent,
                        int bindFlags,
                        ChildServiceConnectionDelegate delegate,
                        String instanceName) {
                    ChildServiceConnectionMock connection =
                            spy(new ChildServiceConnectionMock(bindIntent, delegate));
                    if (mFirstServiceConnection == null) {
                        mFirstServiceConnection = connection;
                    }
                    mMockConnections.add(connection);
                    return connection;
                }
            };

    @Mock private ChildProcessConnection.ServiceCallback mServiceCallback;

    @Mock private ChildProcessConnection.ConnectionCallback mConnectionCallback;

    @Mock private ChildProcessConnection.ZygoteInfoCallback mZygoteInfoCallback;

    private IChildProcessService mIChildProcessService;

    private Binder mChildProcessServiceBinder;

    private ChildServiceConnectionMock mFirstServiceConnection;
    private final ArrayList<ChildServiceConnectionMock> mMockConnections = new ArrayList<>();

    // Parameters captured from the IChildProcessService.setupConnection() call
    private IChildProcessArgs mChildProcessArgs;
    private IParentProcess mConnectionParentProcess;

    @Before
    public void setUp() throws RemoteException {

        mIChildProcessService = mock(IChildProcessService.class);
        ApplicationInfo appInfo = ApkInfo.getInstance().getBrowserApplicationInfo();
        when(mIChildProcessService.getSourceDir()).thenReturn(appInfo.sourceDir);
        // Capture the parameters passed to the IChildProcessService.setupConnection() call.
        doAnswer(
                        new Answer<Void>() {
                            @Override
                            public Void answer(InvocationOnMock invocation) {
                                mChildProcessArgs = invocation.getArgument(0);
                                mConnectionParentProcess =
                                        (IParentProcess) invocation.getArgument(1);
                                return null;
                            }
                        })
                .when(mIChildProcessService)
                .setupConnection(or(isNull(), any()), or(isNull(), any()), or(isNull(), any()));

        mChildProcessServiceBinder = new Binder();
        mChildProcessServiceBinder.attachInterface(
                mIChildProcessService, IChildProcessService.class.getName());
    }

    private ChildProcessConnection createDefaultTestConnection() {
        return createTestConnection(
                /* bindAsExternalService= */ false,
                /* serviceBundle= */ null,
                /* useFallback= */ false);
    }

    private ChildProcessConnection createTestConnection(
            boolean bindAsExternalService, Bundle serviceBundle, boolean useFallback) {
        String packageName = "org.chromium.test";
        String serviceName = "TestService";
        String fallbackServiceName = "TestFallbackService";
        return new ChildProcessConnection(
                /* context= */ null,
                new ComponentName(packageName, serviceName),
                useFallback ? new ComponentName(packageName, fallbackServiceName) : null,
                bindAsExternalService,
                serviceBundle,
                mServiceConnectionFactory,
                /* instanceName= */ null,
                /* independentFallback= */ false,
                /* allowBindFailure= */ false,
                /* isSandboxedForHistograms= */ false);
    }

    private void sendPid(int pid) throws RemoteException {
        mConnectionParentProcess.finishSetupConnection(
                pid,
                Process.myUid(),
                /* zygotePid= */ 0,
                /* zygoteStartupTimeMillis= */ -1,
                /* relroInfo= */ null);
    }

    private IChildProcessArgs createTestArgs() {
        IChildProcessArgs args = new IChildProcessArgs();
        return args;
    }

    @Test
    public void testStrongBinding() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.STRONG, /* serviceCallback= */ null);
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());

        connection = createDefaultTestConnection();
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
    }

    @Test
    public void testInitialBindingState() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.WAIVED, /* serviceCallback= */ null);
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrent());
        assertEquals(0, connection.getStrongBindingCount());
        assertEquals(0, connection.getVisibleBindingCount());
        assertEquals(0, connection.getNotPerceptibleBindingCount());

        connection = createDefaultTestConnection();
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
        assertEquals(0, connection.getStrongBindingCount());
        assertEquals(1, connection.getVisibleBindingCount());
        assertEquals(0, connection.getNotPerceptibleBindingCount());

        connection = createDefaultTestConnection();
        connection.start(ChildBindingState.STRONG, /* serviceCallback= */ null);
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertEquals(1, connection.getStrongBindingCount());
        assertEquals(0, connection.getVisibleBindingCount());
        assertEquals(0, connection.getNotPerceptibleBindingCount());
    }

    @Test
    public void testServiceBundle() {
        Bundle serviceBundle = new Bundle();
        final String intKey = "org.chromium.myInt";
        final int intValue = 34;
        final int defaultValue = -1;
        serviceBundle.putInt(intKey, intValue);
        String stringKey = "org.chromium.myString";
        String stringValue = "thirty four";
        serviceBundle.putString(stringKey, stringValue);

        ChildProcessConnection connection =
                createTestConnection(
                        /* bindAsExternalService= */ false,
                        serviceBundle,
                        /* useFallback= */ false);
        // Start the connection without the ChildServiceConnection connecting.
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        assertNotNull(mFirstServiceConnection);
        Intent bindIntent = mFirstServiceConnection.getBindIntent();
        assertNotNull(bindIntent);
        assertEquals(intValue, bindIntent.getIntExtra(intKey, defaultValue));
        assertEquals(stringValue, bindIntent.getStringExtra(stringKey));
    }

    @Test
    public void testServiceStartsSuccessfully() {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, mServiceCallback);
        Assert.assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
        Assert.assertFalse(connection.didOnServiceConnectedForTesting());
        verify(mServiceCallback, never()).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());

        // The service connects.
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        Assert.assertTrue(connection.didOnServiceConnectedForTesting());
        verify(mServiceCallback, times(1)).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());
    }

    @Test
    public void testServiceStartsAndFailsToBind() {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        // Note we use doReturn so the actual bindServiceConnection() method is not called (it would
        // with when(mFirstServiceConnection.bindServiceConnection()).thenReturn(false).
        doReturn(false).when(mFirstServiceConnection).bindServiceConnection();
        connection.start(ChildBindingState.VISIBLE, mServiceCallback);

        Assert.assertEquals(ChildBindingState.UNBOUND, connection.bindingStateCurrent());
        Assert.assertFalse(connection.didOnServiceConnectedForTesting());
        verify(mServiceCallback, never()).onChildStarted();
        verify(mServiceCallback, times(1)).onChildProcessDied(connection);
    }

    @Test
    public void testServiceStops() {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, mServiceCallback);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.stop();
        verify(mServiceCallback, times(1)).onChildStarted();
        verify(mServiceCallback, times(1)).onChildProcessDied(connection);
    }

    @Test
    public void testServiceDisconnects() {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, mServiceCallback);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        mFirstServiceConnection.notifyServiceDisconnected();
        verify(mServiceCallback, times(1)).onChildStarted();
        verify(mServiceCallback, times(1)).onChildProcessDied(connection);
    }

    @Test
    public void testSetupConnectionBeforeServiceConnected() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mConnectionCallback, times(1)).onConnected(connection);
    }

    @Test
    public void testSendPidOnlyWorksOnce() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);

        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(34, connection.getPid());
        sendPid(543);
        assertEquals(34, connection.getPid());
    }

    @Test
    public void testZygotePidSaved() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);

        mConnectionParentProcess.finishSetupConnection(
                /* pid= */ 123,
                /* uid= */ Process.myUid(),
                /* zygotePid= */ 456,
                /* zygoteStartupTimeMillis= */ 789,
                /* relroInfo= */ null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(connection.hasUsableZygoteInfo());
        assertEquals(456, connection.getZygotePid());
    }

    @Test
    public void testTwoZygoteInfosOnlyOneValid() throws RemoteException {
        // Set up |connection1|.
        ChildProcessConnection connection1 = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection1.start(ChildBindingState.STRONG, /* serviceCallback= */ null);
        connection1.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        assertNotNull(mFirstServiceConnection);
        mConnectionParentProcess.finishSetupConnection(
                /* pid= */ 125,
                /* uid= */ Process.myUid(),
                /* zygotePid= */ 0,
                /* zygoteStartupTimeMillis= */ -1,
                /* relroInfo= */ null);

        // Allow the following setupConnection() to create a new service connection for
        // |connection2|.
        mFirstServiceConnection = null;

        // Set up |connection2|.
        ChildProcessConnection connection2 = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection2.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection2.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        assertNotNull(mFirstServiceConnection);

        mConnectionParentProcess.finishSetupConnection(
                126,
                /* uid= */ Process.myUid(),
                /* zygotePid= */ 300,
                /* zygoteStartupTimeMillis= */ -1,
                /* relroInfo= */ null);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(connection2.hasUsableZygoteInfo());
        assertEquals(300, connection2.getZygotePid());
        assertFalse(connection1.hasUsableZygoteInfo());
    }

    @Test
    public void testInvokesZygoteCallback() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                mZygoteInfoCallback);
        verify(mConnectionCallback, never()).onConnected(any());
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);

        IRelroLibInfo relroInfo = new IRelroLibInfo();
        mConnectionParentProcess.finishSetupConnection(
                /* pid= */ 123,
                /* uid= */ Process.myUid(),
                /* zygotePid= */ 456,
                /* zygoteStartupTimeMillis= */ 789,
                relroInfo);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(connection.hasUsableZygoteInfo());
        assertEquals(456, connection.getZygotePid());
        verify(mZygoteInfoCallback, times(1)).onReceivedZygoteInfo(connection, relroInfo);

        connection.consumeRelroLibInfo(relroInfo);
        verify(mIChildProcessService, times(1)).consumeRelroLibInfo(relroInfo);
    }

    @Test
    public void testConsumeRelroLibInfo() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                mZygoteInfoCallback);
        verify(mConnectionCallback, never()).onConnected(any());
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        IRelroLibInfo relroInfo = new IRelroLibInfo();
        mConnectionParentProcess.finishSetupConnection(
                /* pid= */ 123,
                /* uid= */ Process.myUid(),
                /* zygotePid= */ 456,
                /* zygoteStartupTimeMillis= */ 789,
                relroInfo);

        verify(mIChildProcessService, never()).consumeRelroLibInfo(any());
        connection.consumeRelroLibInfo(relroInfo);
        verify(mIChildProcessService, times(1)).consumeRelroLibInfo(relroInfo);
    }

    @Test
    public void testSetupConnectionAfterServiceConnected() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mConnectionCallback, times(1)).onConnected(connection);
    }

    @Test
    public void testKill() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mConnectionCallback, times(1)).onConnected(connection);

        // Add strong binding so that connection is oom protected.
        connection.removeVisibleBinding();
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrentOrWhenDied());
        connection.addNotPerceptibleBinding();
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrentOrWhenDied());
        connection.addVisibleBinding();
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrentOrWhenDied());
        connection.addStrongBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());

        // Kill and verify state.
        connection.kill();
        verify(mIChildProcessService).forceKill();
        assertEquals(ChildBindingState.UNBOUND, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());
        Assert.assertTrue(connection.isKilledByUs());
    }

    @Test
    public void testBindingDowngrade() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mConnectionCallback, times(1)).onConnected(connection);
        connection.removeVisibleBinding();

        // Add all bindings
        connection.addStrongBinding();
        connection.addVisibleBinding();
        connection.addNotPerceptibleBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());

        // Remove binding from the highest.
        connection.removeStrongBinding();
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrentOrWhenDied());
        connection.removeVisibleBinding();
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrentOrWhenDied());

        connection.removeNotPerceptibleBinding();
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrentOrWhenDied());

        // Add all bindings
        connection.addStrongBinding();
        connection.addVisibleBinding();
        connection.addNotPerceptibleBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());

        // Remove the binding in the middle priority.
        connection.removeVisibleBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());
        connection.removeStrongBinding();
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrentOrWhenDied());

        connection.removeNotPerceptibleBinding();
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrentOrWhenDied());

        // Add strong binding only
        connection.addStrongBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrentOrWhenDied());
        // Remove the strong binding
        connection.removeStrongBinding();
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrentOrWhenDied());

        // Kill and verify state from waived binding only.
        connection.kill();
        verify(mIChildProcessService).forceKill();
        assertEquals(ChildBindingState.UNBOUND, connection.bindingStateCurrent());
        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrentOrWhenDied());
        Assert.assertTrue(connection.isKilledByUs());
    }

    @Test
    public void testUpdateGroupImportanceSmoke() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.updateGroupImportance(1, 2);
        assertEquals(1, connection.getGroup());
        assertEquals(2, connection.getImportanceInGroup());
        assertEquals(4, mMockConnections.size());
        // Group should be set on the wavied (last) binding.
        ChildServiceConnectionMock mock = mMockConnections.get(mMockConnections.size() - 1);
        assertEquals(1, mock.getGroup());
        assertEquals(2, mock.getImportanceInGroup());
    }

    @Test
    public void testExceptionDuringInit() throws RemoteException {
        ChildProcessConnection connection = createDefaultTestConnection();
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, /* serviceCallback= */ null);
        mFirstServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);
        verify(mConnectionCallback, never()).onConnected(any());
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mConnectionParentProcess);
        sendPid(34);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mConnectionCallback, times(1)).onConnected(connection);

        String exceptionString = "test exception string";
        mConnectionParentProcess.reportExceptionInInit(exceptionString);
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertEquals(exceptionString, connection.getExceptionDuringInit());
        Assert.assertFalse(mFirstServiceConnection.isBound());
    }

    @Test
    public void testFallback() throws RemoteException {
        Bundle serviceBundle = new Bundle();
        final String intKey = "org.chromium.myInt";
        final int intValue = 34;
        serviceBundle.putInt(intKey, intValue);

        ChildProcessConnection connection =
                createTestConnection(
                        /* bindAsExternalService= */ false, serviceBundle, /* useFallback= */ true);
        assertNotNull(mFirstServiceConnection);
        connection.start(ChildBindingState.VISIBLE, mServiceCallback);

        Assert.assertEquals(4, mMockConnections.size());
        boolean anyServiceConnectionBound = false;
        for (ChildServiceConnectionMock serviceConnection : mMockConnections) {
            anyServiceConnectionBound = anyServiceConnectionBound || serviceConnection.isBound();
        }
        Assert.assertTrue(anyServiceConnectionBound);
        verify(mServiceCallback, never()).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());
        {
            Intent bindIntent = mFirstServiceConnection.getBindIntent();
            assertNotNull(bindIntent);
            assertEquals(intValue, bindIntent.getIntExtra(intKey, -1));
            Assert.assertEquals("TestService", bindIntent.getComponent().getClassName());
        }

        connection.setupConnection(
                createTestArgs(),
                /* clientInterfaces= */ null,
                mConnectionCallback,
                /* zygoteInfoCallback= */ null);

        // Do not call onServiceConnected. Simulate timeout with ShadowLooper.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mServiceCallback, never()).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());

        Assert.assertEquals(8, mMockConnections.size());
        // First 4 should be unbound now.
        for (int i = 0; i < 4; ++i) {
            verify(mMockConnections.get(i), times(1)).retire();
            Assert.assertFalse(mMockConnections.get(i).isBound());
        }
        // New connection for fallback service should be bound.
        ChildServiceConnectionMock boundServiceConnection = null;
        for (int i = 4; i < 8; ++i) {
            if (mMockConnections.get(i).isBound()) {
                boundServiceConnection = mMockConnections.get(i);
            }
            Intent bindIntent = mMockConnections.get(i).getBindIntent();
            assertNotNull(bindIntent);
            assertEquals(intValue, bindIntent.getIntExtra(intKey, -1));
            Assert.assertEquals("TestFallbackService", bindIntent.getComponent().getClassName());
        }
        Assert.assertNotNull(boundServiceConnection);

        // Complete connection.
        boundServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        verify(mServiceCallback, times(1)).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());
    }

    @Test
    public void testFallbackOnBindServiceFailure() throws RemoteException {
        Bundle serviceBundle = new Bundle();
        final String intKey = "org.chromium.myInt";
        final int intValue = 34;
        serviceBundle.putInt(intKey, intValue);

        ChildProcessConnection connection =
                createTestConnection(
                        /* bindAsExternalService= */ false, serviceBundle, /* useFallback= */ true);
        assertNotNull(mFirstServiceConnection);
        mFirstServiceConnection.setBindResult(false);

        connection.start(ChildBindingState.VISIBLE, mServiceCallback);

        verify(mServiceCallback, never()).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());

        Assert.assertEquals(8, mMockConnections.size());
        // First 4 should be unbound now.
        for (int i = 0; i < 4; ++i) {
            verify(mMockConnections.get(i), times(1)).retire();
            Assert.assertFalse(mMockConnections.get(i).isBound());
        }
        // New connection for fallback service should be bound.
        ChildServiceConnectionMock boundServiceConnection = null;
        int boundConnectionCount = 0;
        for (int i = 4; i < 8; ++i) {
            if (mMockConnections.get(i).isBound()) {
                boundServiceConnection = mMockConnections.get(i);
                boundConnectionCount++;
            }
            Intent bindIntent = mMockConnections.get(i).getBindIntent();
            assertNotNull(bindIntent);
            assertEquals(intValue, bindIntent.getIntExtra(intKey, -1));
            Assert.assertEquals("TestFallbackService", bindIntent.getComponent().getClassName());
        }

        Assert.assertTrue(boundConnectionCount >= 2);
        Assert.assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());

        // Complete connection.
        boundServiceConnection.notifyServiceConnected(mChildProcessServiceBinder);
        verify(mServiceCallback, times(1)).onChildStarted();
        verify(mServiceCallback, never()).onChildProcessDied(any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.CINNAMON_BUN)
    public void testChildServiceConnectionImplRebindService_handlesUnboundAndException() {
        Context context = mock(Context.class);
        when(context.bindIsolatedService(any(), anyInt(), any(), any(), any())).thenReturn(true);
        Intent intent = new Intent();
        Handler handler = new Handler(Looper.getMainLooper());
        ChildServiceConnectionDelegate delegate = mock(ChildServiceConnectionDelegate.class);

        ChildServiceConnectionImpl connection =
                new ChildServiceConnectionImpl(
                        context,
                        intent,
                        /* bindFlags= */ 0,
                        handler,
                        Runnable::run,
                        delegate,
                        /* instanceName= */ "test",
                        /* allowBindFailure= */ false);

        // Rebinding before bindServiceConnection() should be a no-op.
        connection.rebindService(Context.BIND_IMPORTANT, /* urgent= */ false);
        verify(context, never()).rebindService(any(), any());

        assertTrue(connection.bindServiceConnection());

        // IllegalArgumentException thrown by Context.rebindService should be caught and
        // ignored.
        doThrow(new IllegalArgumentException("Could not find connection"))
                .when(context)
                .rebindService(eq(connection), any());
        connection.rebindService(Context.BIND_IMPORTANT, /* urgent= */ false);
        verify(context, times(1)).rebindService(eq(connection), any());

        // Rebinding after unbindServiceConnection() should be a no-op.
        connection.unbindServiceConnection(null);
        connection.rebindService(Context.BIND_IMPORTANT, /* urgent= */ false);
        verify(context, times(1)).rebindService(eq(connection), any());
    }

    // Matches LegacyChildServiceConnectionController.createBindings() order:
    // visible (0), not-perceptible (1), strong (2), waived (3).
    private ChildServiceConnectionMock getNotPerceptibleMockConnection() {
        return mMockConnections.get(1);
    }

    @Test
    @DisableFeatures(BaseFeatures.KEEP_NOT_PERCEPTIBLE_BINDING)
    public void testKeepNotPerceptibleBinding_disabledUnbindsOnUpgrade() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.NOT_PERCEPTIBLE, /* serviceCallback= */ null);
        ChildServiceConnectionMock notPerceptibleBinding = getNotPerceptibleMockConnection();
        assertTrue(notPerceptibleBinding.isBound());

        connection.addStrongBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertFalse(notPerceptibleBinding.isBound());

        connection.removeStrongBinding();
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());
    }

    @Test
    @EnableFeatures(BaseFeatures.KEEP_NOT_PERCEPTIBLE_BINDING)
    public void testKeepNotPerceptibleBinding_enabledRetainsUnderStrongAndVisible() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.NOT_PERCEPTIBLE, /* serviceCallback= */ null);
        ChildServiceConnectionMock notPerceptibleBinding = getNotPerceptibleMockConnection();

        connection.addStrongBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());
        connection.removeStrongBinding();
        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());
        connection.addVisibleBinding();
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());
        connection.removeVisibleBinding();

        assertEquals(ChildBindingState.NOT_PERCEPTIBLE, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());

        // Direct STRONG -> WAIVED transition still unbinds the retained not-perceptible binding.
        connection.addStrongBinding();
        connection.removeNotPerceptibleBinding();
        assertTrue(notPerceptibleBinding.isBound());
        connection.removeStrongBinding();

        assertEquals(ChildBindingState.WAIVED, connection.bindingStateCurrent());
        assertFalse(notPerceptibleBinding.isBound());
    }

    @Test
    @EnableFeatures(BaseFeatures.KEEP_NOT_PERCEPTIBLE_BINDING)
    public void testKeepNotPerceptibleBinding_coldStrongDoesNotBindNotPerceptible() {
        ChildProcessConnection connection = createDefaultTestConnection();

        connection.start(ChildBindingState.STRONG, /* serviceCallback= */ null);
        connection.addVisibleBinding();
        connection.removeStrongBinding();

        ChildServiceConnectionMock notPerceptibleBinding = getNotPerceptibleMockConnection();
        assertEquals(ChildBindingState.VISIBLE, connection.bindingStateCurrent());
        assertFalse(notPerceptibleBinding.isBound());
    }

    @Test
    @EnableFeatures(BaseFeatures.KEEP_NOT_PERCEPTIBLE_BINDING)
    public void testKeepNotPerceptibleBinding_unbindClosesRetainedNotPerceptible() {
        ChildProcessConnection connection = createDefaultTestConnection();
        connection.start(ChildBindingState.NOT_PERCEPTIBLE, /* serviceCallback= */ null);
        ChildServiceConnectionMock notPerceptibleBinding = getNotPerceptibleMockConnection();
        connection.addStrongBinding();
        assertEquals(ChildBindingState.STRONG, connection.bindingStateCurrent());
        assertTrue(notPerceptibleBinding.isBound());

        connection.unbind();

        assertEquals(ChildBindingState.UNBOUND, connection.bindingStateCurrent());
        assertFalse(notPerceptibleBinding.isBound());
    }
}
