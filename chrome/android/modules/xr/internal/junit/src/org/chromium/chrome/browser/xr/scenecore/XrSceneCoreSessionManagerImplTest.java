// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.xr.scenecore;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.view.View;

import androidx.activity.ComponentActivity;
import androidx.xr.runtime.Session;
import androidx.xr.runtime.SessionCreateResult;
import androidx.xr.runtime.SessionCreateSuccess;
import androidx.xr.runtime.internal.JxrRuntime;
import androidx.xr.scenecore.ActivitySpace;
import androidx.xr.scenecore.PanelEntity;
import androidx.xr.scenecore.Scene;
import androidx.xr.scenecore.SessionExt;
import androidx.xr.scenecore.SurfaceEntity;
import androidx.xr.scenecore.SurfaceEntity.Shape;
import androidx.xr.scenecore.SurfaceEntity.StereoMode;
import androidx.xr.scenecore.testing.FakeSceneRuntime;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.MockitoAnnotations;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.xr.scenecore.XrCurvedSurfaceEntityHolder;
import org.chromium.ui.xr.scenecore.XrPanelEntityHolder;
import org.chromium.ui.xr.scenecore.XrPixelDensity;
import org.chromium.ui.xr.scenecore.XrSurfaceEntityHolder;
import org.chromium.ui.xr.scenecore.XrSurfaceEntityShape;

/** Tests for {@link XrSceneCoreSessionManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class XrSceneCoreSessionManagerImplTest {
    static {
        XrModuleProviderImpl.initialize();
    }

    private ComponentActivity mActivity;
    private ActivityController<ComponentActivity> mActivityController;
    @Mock private Runnable mCallback;

    private View mView;
    private Session mSessionDelegate;
    private Scene mScene;
    private ActivitySpace mActivitySpace;
    private XrSceneCoreSessionManagerImpl mManager;
    private FakeSceneRuntime mFakeRuntime;

    @Before
    public void setUp() {
        MockitoAnnotations.openMocks(this);

        mActivityController = Robolectric.buildActivity(ComponentActivity.class);
        mActivity = mActivityController.create().start().visible().get();
        mView = new View(mActivity);

        SessionCreateResult result = Session.create(mActivity);
        assertTrue(result instanceof SessionCreateSuccess);
        mSessionDelegate = ((SessionCreateSuccess) result).getSession();

        for (JxrRuntime runtime : mSessionDelegate.getRuntimes()) {
            if (runtime instanceof FakeSceneRuntime) {
                mFakeRuntime = (FakeSceneRuntime) runtime;
                break;
            }
        }
        assertNotNull(mFakeRuntime);

        mScene = SessionExt.getScene(mSessionDelegate);
        mActivitySpace = mScene.getActivitySpace();

        mManager = new XrSceneCoreSessionManagerImpl(mActivity, mSessionDelegate);

        if (mManager.isXrFullSpaceMode()) {
            mScene.requestHomeSpaceMode();
            ShadowLooper.idleMainLooper();
        }
    }

    @Test
    public void testCreate() {
        assertNotNull(mManager);
        assertFalse(mManager.isXrFullSpaceMode());
        assertEquals(mScene.getMainPanelEntity(), mScene.getKeyEntity());
    }

    @Test
    public void testSetKeyEntity_OverridesAndRestoresMainPanelEntity() {
        assertEquals(mScene.getMainPanelEntity(), mScene.getKeyEntity());

        XrPanelEntityHolder customPanel = mManager.createPanelEntity(mView, "custom-panel");
        mManager.setKeyEntity(customPanel);
        assertEquals(customPanel.getEntity(), mScene.getKeyEntity());

        mManager.setKeyEntity(null);
        assertNull(mScene.getKeyEntity());

        mManager.setKeyEntity(mManager.getMainPanelEntity());
        assertEquals(mScene.getMainPanelEntity(), mScene.getKeyEntity());
    }

    @Test
    public void testRequestSpaceModeChange_Success() {
        mActivityController.windowFocusChanged(true);

        boolean result = mManager.requestSpaceModeChange(true, mCallback);
        ShadowLooper.idleMainLooper();

        assertTrue(result);
        assertTrue(mManager.isXrFullSpaceMode());
    }

    @Test
    public void testRequestSpaceModeChange_RequestInProgress() {
        mActivityController.windowFocusChanged(true);

        boolean result = mManager.requestSpaceModeChange(true, mCallback);
        assertTrue(result);

        boolean secondResult = mManager.requestSpaceModeChange(false, mCallback);
        assertFalse(secondResult);

        ShadowLooper.idleMainLooper();
        assertTrue(mManager.isXrFullSpaceMode());
    }

    @Test
    public void testRequestSpaceModeChange_NoFocus() {
        mActivityController.windowFocusChanged(false);

        boolean result = mManager.requestSpaceModeChange(true, mCallback);
        ShadowLooper.idleMainLooper();

        assertFalse(result);
        assertFalse(mManager.isXrFullSpaceMode());
    }

    @Test
    public void testRequestSpaceModeChange_AlreadyInMode() {
        mActivityController.windowFocusChanged(true);

        // Make it full space first
        mManager.requestSpaceModeChange(true, mCallback);
        ShadowLooper.idleMainLooper();
        assertTrue(mManager.isXrFullSpaceMode());

        boolean result =
                mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ true, mCallback);

        assertFalse(result);
    }

    @Test
    public void testRequestSpaceModeChange_HomeMode() {
        mActivityController.windowFocusChanged(true);

        // Make it full space first
        mManager.requestSpaceModeChange(true, mCallback);
        ShadowLooper.idleMainLooper();
        assertTrue(mManager.isXrFullSpaceMode());

        boolean result =
                mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ false, mCallback);
        ShadowLooper.idleMainLooper();

        assertTrue(result);
        assertFalse(mManager.isXrFullSpaceMode());
    }

    @Test
    public void testRequestHomeSpaceMode_NotPaused_KeepsKeyEntity() {
        enterFullSpaceMode();

        assertTrue(mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ false));

        assertEquals(mScene.getMainPanelEntity(), mScene.getKeyEntity());
    }

    @Test
    public void testRequestHomeSpaceMode_AfterPause_ClearsKeyEntityUntilModeChanges() {
        enterFullSpaceMode();
        pauseAndResumeActivity();

        assertTrue(mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ false));
        assertNull(mScene.getKeyEntity());

        ShadowLooper.idleMainLooper();
        assertFalse(mManager.isXrFullSpaceMode());
        assertEquals(mScene.getMainPanelEntity(), mScene.getKeyEntity());
    }

    @Test
    public void testSetKeyEntity_DuringHomeSpaceRequest_IsNotOverwritten() {
        XrPanelEntityHolder customPanel = mManager.createPanelEntity(mView, "custom-panel");
        enterFullSpaceMode();
        pauseAndResumeActivity();

        assertTrue(mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ false));
        mManager.setKeyEntity(customPanel);
        ShadowLooper.idleMainLooper();

        assertEquals(customPanel.getEntity(), mScene.getKeyEntity());
    }

    @Test
    public void testDestroy_DuringHomeSpaceRequest_DoesNotRestoreKeyEntity() {
        enterFullSpaceMode();
        pauseAndResumeActivity();
        assertTrue(mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ false));

        mManager.destroy();
        ShadowLooper.idleMainLooper();
        pauseAndResumeActivity();

        assertNull(mScene.getKeyEntity());
    }

    private void enterFullSpaceMode() {
        mActivityController.windowFocusChanged(true);
        assertTrue(mManager.requestSpaceModeChange(/* requestFullSpaceMode= */ true));
        ShadowLooper.idleMainLooper();
        assertTrue(mManager.isXrFullSpaceMode());
    }

    private void pauseAndResumeActivity() {
        mActivityController.resume().pause().resume().windowFocusChanged(true);
    }

    @Test
    public void testCreateSurfaceEntity_Quad() {
        XrSurfaceEntityHolder holder = mManager.createSurfaceEntity(XrSurfaceEntityShape.QUAD);
        assertNotNull(holder);

        SurfaceEntity surfaceEntity = (SurfaceEntity) holder.getEntity();
        assertEquals(StereoMode.MONO, surfaceEntity.getStereoMode());
        assertTrue(surfaceEntity.getShape() instanceof Shape.Quad);
    }

    @Test
    public void testCreateSurfaceEntity_Sphere() {
        XrSurfaceEntityHolder holder = mManager.createSurfaceEntity(XrSurfaceEntityShape.SPHERE);
        assertNotNull(holder);
        assertTrue(holder instanceof XrCurvedSurfaceEntityHolder);

        SurfaceEntity surfaceEntity = (SurfaceEntity) holder.getEntity();
        assertEquals(StereoMode.MONO, surfaceEntity.getStereoMode());
        assertTrue(surfaceEntity.getShape() instanceof Shape.Sphere);
    }

    @Test
    public void testCreateSurfaceEntity_Hemisphere() {
        XrSurfaceEntityHolder holder =
                mManager.createSurfaceEntity(XrSurfaceEntityShape.HEMISPHERE);
        assertNotNull(holder);
        assertTrue(holder instanceof XrCurvedSurfaceEntityHolder);

        SurfaceEntity surfaceEntity = (SurfaceEntity) holder.getEntity();
        assertEquals(StereoMode.MONO, surfaceEntity.getStereoMode());
        assertTrue(surfaceEntity.getShape() instanceof Shape.Hemisphere);
    }

    @Test
    public void testCreateSurfaceEntity_SeamlessSphere() {
        XrSurfaceEntityHolder holder =
                mManager.createSurfaceEntity(XrSurfaceEntityShape.SEAMLESS_SPHERE);
        assertNotNull(holder);
        assertTrue(holder instanceof XrCurvedSurfaceEntityHolder);

        SurfaceEntity surfaceEntity = (SurfaceEntity) holder.getEntity();
        assertEquals(StereoMode.MONO, surfaceEntity.getStereoMode());
        assertTrue(surfaceEntity.getShape() instanceof Shape.CustomMesh);
        assertEquals(XrSurfaceEntityShape.SEAMLESS_SPHERE, holder.getSurfaceShape());
    }

    @Test
    public void testCreatePanelEntity() {
        XrPanelEntityHolder holder = mManager.createPanelEntity(mView, "test-panel");
        assertNotNull(holder);

        PanelEntity panelEntity = (PanelEntity) holder.getEntity();
        assertNotNull(panelEntity);
    }

    @Test
    public void testGetHeadPoseInActivitySpace_WhenHeadTrackingDisabled() {
        mManager.setHeadTrackingEnabled(false);
        assertNull(mManager.getHeadPoseInActivitySpace());
    }

    @Test
    public void testHeadTrackingEnabled_Toggle() {
        assertFalse(mManager.isHeadTrackingEnabled());

        mManager.setHeadTrackingEnabled(true);
        assertTrue(mManager.isHeadTrackingEnabled());

        mManager.setHeadTrackingEnabled(false);
        assertFalse(mManager.isHeadTrackingEnabled());
    }

    @Test
    public void testStartHeadPoseTracking() {
        mManager.setHeadTrackingEnabled(false);
        assertFalse(mManager.startHeadPoseTracking());

        mManager.setHeadTrackingEnabled(true);
        assertTrue(mManager.startHeadPoseTracking());
    }

    @Test
    public void testGetPixelDensity() {
        XrPixelDensity density = mManager.getPixelDensity();
        assertNotNull(density);
        assertTrue(density.getPixelsPerMeter() > 0f);
    }
}
