// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.xr.scenecore;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.activity.ComponentActivity;
import androidx.xr.runtime.Session;
import androidx.xr.runtime.SessionCreateResult;
import androidx.xr.runtime.SessionCreateSuccess;
import androidx.xr.scenecore.Entity;
import androidx.xr.scenecore.Scene;
import androidx.xr.scenecore.SessionExt;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link XrSpatialContinuityHintHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class XrSpatialContinuityHintHelperTest {
    private final SettableNonNullObservableSupplier<Boolean> mIsFullSpaceModeSupplier =
            ObservableSuppliers.createNonNull(false);
    private ActivityController<ComponentActivity> mActivityController;
    private Scene mScene;
    private Entity mMainPanel;
    private XrSpatialContinuityHintHelper mHelper;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(ComponentActivity.class).setup();
        ComponentActivity activity = mActivityController.get();
        SessionCreateResult result = Session.create(activity);
        assertTrue(result instanceof SessionCreateSuccess);
        mScene = SessionExt.getScene(((SessionCreateSuccess) result).getSession());
        mMainPanel = mScene.getMainPanelEntity();
        mScene.setKeyEntity(mMainPanel);
        mHelper = new XrSpatialContinuityHintHelper(activity, mScene, mIsFullSpaceModeSupplier);
    }

    @Test
    public void testNotPaused_KeepsKeyEntity() {
        mIsFullSpaceModeSupplier.set(true);

        mHelper.onBeforeHomeSpaceModeRequest();

        assertEquals(mMainPanel, mScene.getKeyEntity());
    }

    @Test
    public void testPausedInFullSpaceMode_ClearsKeyEntityUntilHomeSpaceMode() {
        mIsFullSpaceModeSupplier.set(true);
        pauseAndResumeActivity();

        mHelper.onBeforeHomeSpaceModeRequest();
        assertNull(mScene.getKeyEntity());

        mIsFullSpaceModeSupplier.set(false);
        assertEquals(mMainPanel, mScene.getKeyEntity());
    }

    @Test
    public void testPausedInHomeSpaceMode_KeepsKeyEntity() {
        pauseAndResumeActivity();
        mIsFullSpaceModeSupplier.set(true);

        mHelper.onBeforeHomeSpaceModeRequest();

        assertEquals(mMainPanel, mScene.getKeyEntity());
    }

    @Test
    public void testPausedInEarlierFullSpaceSession_KeepsKeyEntity() {
        mIsFullSpaceModeSupplier.set(true);
        pauseAndResumeActivity();
        mIsFullSpaceModeSupplier.set(false);
        mIsFullSpaceModeSupplier.set(true);

        mHelper.onBeforeHomeSpaceModeRequest();

        assertEquals(mMainPanel, mScene.getKeyEntity());
    }

    @Test
    public void testKeyEntityUnset_StaysUnset() {
        mScene.setKeyEntity(null);
        mIsFullSpaceModeSupplier.set(true);
        pauseAndResumeActivity();

        mHelper.onBeforeHomeSpaceModeRequest();
        mIsFullSpaceModeSupplier.set(false);

        assertNull(mScene.getKeyEntity());
    }

    @Test
    public void testKeyEntityOverridden_IsNotRestored() {
        mIsFullSpaceModeSupplier.set(true);
        pauseAndResumeActivity();
        mHelper.onBeforeHomeSpaceModeRequest();

        mHelper.onKeyEntityOverridden();
        mIsFullSpaceModeSupplier.set(false);

        assertNull(mScene.getKeyEntity());
    }

    @Test
    public void testDestroy_StopsObserving() {
        mIsFullSpaceModeSupplier.set(true);
        mHelper.destroy();
        pauseAndResumeActivity();

        mHelper.onBeforeHomeSpaceModeRequest();

        assertEquals(mMainPanel, mScene.getKeyEntity());
    }

    @Test
    public void testDestroy_DuringHomeSpaceRequest_DoesNotRestoreKeyEntity() {
        mIsFullSpaceModeSupplier.set(true);
        pauseAndResumeActivity();
        mHelper.onBeforeHomeSpaceModeRequest();

        mHelper.destroy();
        mIsFullSpaceModeSupplier.set(false);

        assertNull(mScene.getKeyEntity());
    }

    private void pauseAndResumeActivity() {
        mActivityController.pause().resume();
    }
}
