// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.graphics.drawable.LayerDrawable;
import android.view.View;

import org.jni_zero.JniPtr;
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

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.url.JUnitTestGURLs;

import java.util.Collections;

/** Unit tests for {@link GlicToolbarButtonController}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.GLIC})
@DisableFeatures({
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    ChromeFeatureList.ANDROID_BOTTOM_BAR
})
public class GlicToolbarButtonControllerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private ActorKeyedService mActorService;
    @Mock private BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    private BrowserStateBrowserControlsVisibilityDelegate mBrowserControlsVisibilityDelegate;
    @Mock private GlicButtonDelegate mToggleGlicCallback;
    @Mock private Tracker mTracker;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private ButtonDataProvider.ButtonDataObserver mObserver;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;
    @Mock private ChromeAndroidTask mTask;
    @Mock private JniPtr<NativeBrowserWindowInterface> mBrowserWindow;
    @Captor private ArgumentCaptor<ActorKeyedService.Observer> mActorObserverCaptor;

    private Activity mActivity;
    private Context mContext;
    private GlicToolbarButtonController mController;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();

        when(mTab.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        ActorKeyedServiceFactory.setForTesting(mActorService);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        mBrowserControlsVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        ObservableSuppliers.alwaysFalse());
        when(mBrowserControlsVisibilityManager.getBrowserVisibilityDelegate())
                .thenReturn(mBrowserControlsVisibilityDelegate);
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(true);
        mController =
                new GlicToolbarButtonController(
                        mActivity,
                        () -> mTab,
                        mToggleGlicCallback,
                        () -> mTracker,
                        () -> mTask,
                        mBrowserControlsVisibilityManager,
                        () -> mTabModelSelector,
                        null);
    }

    @Test
    public void testButtonData() {
        ButtonData buttonData = mController.get(mTab);

        Assert.assertTrue(buttonData.canShow());
        Assert.assertTrue(buttonData.isEnabled());
        Assert.assertNotNull(buttonData.getButtonSpec());
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                buttonData.getButtonSpec().getContentDescription());
    }

    @Test
    public void testButtonData_Ntp() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        ButtonData buttonData = mController.get(mTab);

        Assert.assertFalse(buttonData.canShow());
    }

    @Test
    public void testButtonData_OffTheRecord() {
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mGlicEnablingJniMock.isEnabledForProfile(incognitoProfile)).thenReturn(false);
        when(mGlicEnablingJniMock.isEnabledForProfile(mProfile)).thenReturn(true);
        when(mTab.getProfile()).thenReturn(incognitoProfile);
        when(mTab.isOffTheRecord()).thenReturn(true);
        when(mTab.isIncognito()).thenReturn(true);
        ButtonData buttonData = mController.get(mTab);

        Assert.assertTrue(buttonData.canShow());
    }

    @Test
    public void testButtonData_OffTheRecord_GlicDisabledOnOriginalProfile() {
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mGlicEnablingJniMock.isEnabledForProfile(incognitoProfile)).thenReturn(false);
        when(mGlicEnablingJniMock.isEnabledForProfile(mProfile)).thenReturn(false);
        when(mTab.getProfile()).thenReturn(incognitoProfile);
        when(mTab.isOffTheRecord()).thenReturn(true);
        when(mTab.isIncognito()).thenReturn(true);
        ButtonData buttonData = mController.get(mTab);

        Assert.assertFalse(buttonData.canShow());
    }

    @Test
    public void testOnClick() {
        mController.onClick(null);

        verify(mToggleGlicCallback)
                .onClick(false, GlicKeyedService.GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testOnClick_OffTheRecord() {
        when(mTab.isOffTheRecord()).thenReturn(true);
        when(mTab.isIncognito()).thenReturn(true);
        mController.onClick(null);

        verify(mToggleGlicCallback, never()).onClick(anyBoolean(), anyInt());
    }

    @Test
    public void testTaskState_Review() {
        mController.addObserver(mObserver);

        // Initial call to set up observation.
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        // Mock an active task that needs review.
        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.WAITING_ON_USER);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        // Trigger state change.
        actorObserver.onTaskStateChanged(1, ActorTaskState.WAITING_ON_USER);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_review),
                mContext.getString(buttonData.getButtonSpec().getActionChipLabelResId()));
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_review_a11y_label),
                buttonData.getButtonSpec().getContentDescription());
        verify(mObserver).buttonDataChanged(true);
    }

    @Test
    public void testTaskState_Working() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        // Mock an active task that is working.
        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        // Trigger state change.
        actorObserver.onTaskStateChanged(1, ActorTaskState.ACTING);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertTrue(buttonData.getButtonSpec().getDrawable() instanceof LayerDrawable);
        Assert.assertEquals(0, buttonData.getButtonSpec().getActionChipLabelResId());
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_working_a11y_label),
                buttonData.getButtonSpec().getContentDescription());
    }

    @Test
    public void testTaskState_PausedByUser() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.PAUSED_BY_USER);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.PAUSED_BY_USER);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertFalse(buttonData.getButtonSpec().getDrawable() instanceof LayerDrawable);
        Assert.assertEquals(0, buttonData.getButtonSpec().getActionChipLabelResId());
    }

    @Test
    public void testTaskState_Done_Persists() {
        mController.addObserver(mObserver);

        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.FINISHED);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done),
                mContext.getString(buttonData.getButtonSpec().getActionChipLabelResId()));
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done_a11y_label),
                buttonData.getButtonSpec().getContentDescription());

        when(mActorService.getActiveTasks()).thenReturn(null);

        buttonData = mController.get(mTab);
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done),
                mContext.getString(buttonData.getButtonSpec().getActionChipLabelResId()));
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done_a11y_label),
                buttonData.getButtonSpec().getContentDescription());
    }

    @Test
    public void testTaskState_Done_FromNotificationOnly() {
        mController.addObserver(mObserver);
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        // Mock that the service returns null (task is gone).
        when(mActorService.getActiveTasks()).thenReturn(null);

        // Trigger state change to FINISHED.
        actorObserver.onTaskStateChanged(1, ActorTaskState.FINISHED);

        // Verify that the state becomes DONE.
        ButtonData buttonData = mController.get(mTab);
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done),
                mContext.getString(buttonData.getButtonSpec().getActionChipLabelResId()));
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done_a11y_label),
                buttonData.getButtonSpec().getContentDescription());
        verify(mObserver).buttonDataChanged(true);
    }

    @Test
    public void testTaskState_Done_ClearedOnClick() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.FINISHED);

        when(mActorService.getActiveTasks()).thenReturn(null);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done),
                mContext.getString(buttonData.getButtonSpec().getActionChipLabelResId()));
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_status_done_a11y_label),
                buttonData.getButtonSpec().getContentDescription());

        mController.onClick(null);

        buttonData = mController.get(mTab);
        Assert.assertEquals(0, buttonData.getButtonSpec().getActionChipLabelResId());
        Assert.assertEquals(
                mContext.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                buttonData.getButtonSpec().getContentDescription());
    }

    @Test
    public void testTaskState_Done_ClearedOnNewTask() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.FINISHED);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.FINISHED);

        ActorTask newTask = mock(ActorTask.class);
        when(newTask.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(newTask));

        actorObserver.onTaskStateChanged(2, ActorTaskState.ACTING);

        ButtonData buttonData = mController.get(mTab);
        Assert.assertTrue(buttonData.getButtonSpec().getDrawable() instanceof LayerDrawable);
        Assert.assertEquals(0, buttonData.getButtonSpec().getActionChipLabelResId());
    }

    @Test
    public void testProfileSwitching() {
        // Initial profile.
        mController.get(mTab);
        verify(mActorService).addObserver(any());

        // Switch profile.
        Profile newProfile = mock(Profile.class);
        when(newProfile.getOriginalProfile()).thenReturn(newProfile);
        Tab newTab = mock(Tab.class);
        when(newTab.getProfile()).thenReturn(newProfile);
        when(newTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);

        // Let's just verify it removes the old observer.
        mController.get(newTab);
        verify(mActorService).removeObserver(any());
        // Since sServiceForTesting is still the same, it will add it back (or to the same service).
        verify(mActorService, atLeastOnce()).addObserver(any());
    }

    @Test
    public void testDestroy() {
        mController.get(mTab);
        mController.destroy();

        verify(mActorService).removeObserver(any());
    }

    @Test
    public void testIsPanelOpen_Initial() {
        ChromeAndroidTask task = mock(ChromeAndroidTask.class);
        when(task.getNativeBrowserWindow(mProfile, mActivity)).thenReturn(mBrowserWindow);
        when(mGlicKeyedService.isPanelShowingForBrowser(mBrowserWindow)).thenReturn(true);

        GlicToolbarButtonController controller =
                new GlicToolbarButtonController(
                        mActivity,
                        () -> mTab,
                        mToggleGlicCallback,
                        () -> mTracker,
                        () -> task,
                        mBrowserControlsVisibilityManager,
                        () -> mTabModelSelector,
                        null);

        ButtonData buttonData = controller.get(mTab);

        Assert.assertTrue(buttonData.getButtonSpec().isChecked());
        Assert.assertTrue(buttonData.getButtonSpec().isSelected());
    }

    @Test
    public void testIsPanelOpen_GlobalShowHide() {
        ChromeAndroidTask task = mock(ChromeAndroidTask.class);
        when(task.getNativeBrowserWindow(mProfile, mActivity)).thenReturn(mBrowserWindow);
        when(mGlicKeyedService.isPanelShowingForBrowser(mBrowserWindow)).thenReturn(true);

        GlicToolbarButtonController controller =
                new GlicToolbarButtonController(
                        mActivity,
                        () -> mTab,
                        mToggleGlicCallback,
                        () -> mTracker,
                        () -> task,
                        mBrowserControlsVisibilityManager,
                        () -> mTabModelSelector,
                        null);

        controller.get(mTab); // Initialize observations

        controller.onGlobalShowHideForTesting();

        ButtonData buttonData = controller.get(mTab);
        Assert.assertTrue(buttonData.getButtonSpec().isChecked());
        Assert.assertTrue(buttonData.getButtonSpec().isSelected());

        when(mGlicKeyedService.isPanelShowingForBrowser(mBrowserWindow)).thenReturn(false);
        controller.onGlobalShowHideForTesting();
        buttonData = controller.get(mTab);
        Assert.assertFalse(buttonData.getButtonSpec().isChecked());
        Assert.assertFalse(buttonData.getButtonSpec().isSelected());
    }

    @Test
    public void testTaskState_Working_LocksToolbar() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.ACTING);

        Assert.assertEquals(
                BrowserControlsState.SHOWN, mBrowserControlsVisibilityDelegate.get().intValue());
    }

    @Test
    public void testTaskState_Done_UnlocksToolbar() {
        mController.get(mTab);
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        actorObserver.onTaskStateChanged(1, ActorTaskState.ACTING);
        Assert.assertEquals(
                BrowserControlsState.SHOWN, mBrowserControlsVisibilityDelegate.get().intValue());

        // Now change to FINISHED.
        when(task.getState()).thenReturn(ActorTaskState.FINISHED);
        actorObserver.onTaskStateChanged(1, ActorTaskState.FINISHED);

        Assert.assertEquals(
                BrowserControlsState.BOTH, mBrowserControlsVisibilityDelegate.get().intValue());
    }

    @Test
    public void testOnClick_WithActiveTask_ShowsMenu() {
        mController.get(mTab);

        // Mock an active task.
        ActorTask task = mock(ActorTask.class);
        when(task.getTitle()).thenReturn("Test Task");
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));
        when(mTab.getId()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(eq(1), anyBoolean())).thenReturn(null);

        // Set up show hook.
        Runnable showHook = mock(Runnable.class);
        AnchoredPopupWindow.setShowHookForTesting(showHook);

        // Click should show menu.
        View view = new View(mContext);
        mController.onClick(view);

        // Verify popup was shown.
        verify(showHook).run();
    }

    @Test
    public void testOnClick_WithActiveTaskOnActingTab_BypassesMenu() {
        mController.get(mTab);

        // Mock an active task.
        ActorTask task = mock(ActorTask.class);
        when(task.getTitle()).thenReturn("Test Task");
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        // Set active tab as acting tab.
        when(mTab.getId()).thenReturn(1);
        when(mActorService.getActiveTaskIdOnTab(eq(1), anyBoolean()))
                .thenReturn(123); // Some task ID.

        // Set up show hook.
        Runnable showHook = mock(Runnable.class);
        AnchoredPopupWindow.setShowHookForTesting(showHook);

        // Click should bypass menu.
        View view = new View(mContext);
        mController.onClick(view);

        // Verify popup was NOT shown.
        verify(showHook, never()).run();
        verify(mToggleGlicCallback)
                .onClick(false, GlicKeyedService.GlicInvocationSource.TOP_CHROME_BUTTON);
    }

    @Test
    public void testShouldForciblyShowGlicButton_FeatureDisabled() {
        when(mGlicEnablingJniMock.isEnabledForProfile(any())).thenReturn(false);
        Assert.assertFalse(mController.shouldForciblyShowGlicButton(mProfile));
    }

    @Test
    public void testShouldForciblyShowGlicButton_NoActiveTask() {
        when(mActorService.getActiveTasks()).thenReturn(null);
        Assert.assertFalse(mController.shouldForciblyShowGlicButton(mProfile));
    }

    @Test
    public void testShouldForciblyShowGlicButton_WithActiveTask() {
        when(mActorService.getActiveTasks())
                .thenReturn(Collections.singletonList(mock(ActorTask.class)));
        Assert.assertTrue(mController.shouldForciblyShowGlicButton(mProfile));
    }

    @Test
    public void testShouldForciblyShowGlicButton_IncognitoProfile() {
        Profile incognitoProfile = mock(Profile.class);
        when(incognitoProfile.getOriginalProfile()).thenReturn(mProfile);
        when(incognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mGlicEnablingJniMock.isEnabledForProfile(incognitoProfile)).thenReturn(false);
        when(mGlicEnablingJniMock.isEnabledForProfile(mProfile)).thenReturn(true);
        when(mActorService.getActiveTasks())
                .thenReturn(Collections.singletonList(mock(ActorTask.class)));
        Assert.assertTrue(mController.shouldForciblyShowGlicButton(incognitoProfile));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testShouldForciblyShowGlicButton_BottomBarEnabled() {
        when(mActorService.getActiveTasks())
                .thenReturn(Collections.singletonList(mock(ActorTask.class)));
        Assert.assertFalse(mController.shouldForciblyShowGlicButton(mProfile));
    }

    @Test
    public void testShouldForciblyShowGlicButton_PanelOpen() {
        ChromeAndroidTask task = mock(ChromeAndroidTask.class);
        when(task.getNativeBrowserWindow(mProfile, mActivity)).thenReturn(mBrowserWindow);
        when(mGlicKeyedService.isPanelShowingForBrowser(mBrowserWindow)).thenReturn(true);

        GlicToolbarButtonController controller =
                new GlicToolbarButtonController(
                        mActivity,
                        () -> mTab,
                        mToggleGlicCallback,
                        () -> mTracker,
                        () -> task,
                        mBrowserControlsVisibilityManager,
                        () -> mTabModelSelector,
                        null);

        when(mActorService.getActiveTasks()).thenReturn(null);
        Assert.assertTrue(controller.shouldForciblyShowGlicButton(mProfile));
        verify(mActorService).addObserver(any());
        verify(mGlicKeyedService).addGlobalShowHideObserver(any());
    }

    @Test
    public void testTaskState_TriggersRecomputeCallback() {
        Runnable recomputeCallback = mock(Runnable.class);
        GlicToolbarButtonController controller =
                new GlicToolbarButtonController(
                        mActivity,
                        () -> mTab,
                        mToggleGlicCallback,
                        () -> mTracker,
                        SupplierUtils.ofNull(),
                        mBrowserControlsVisibilityManager,
                        () -> mTabModelSelector,
                        recomputeCallback);

        controller.get(mTab); // initialize observations
        verify(mActorService).addObserver(mActorObserverCaptor.capture());
        ActorKeyedService.Observer actorObserver = mActorObserverCaptor.getValue();

        ActorTask task = mock(ActorTask.class);
        when(task.getState()).thenReturn(ActorTaskState.ACTING);
        when(mActorService.getActiveTasks()).thenReturn(Collections.singletonList(task));

        // Trigger state change
        actorObserver.onTaskStateChanged(1, ActorTaskState.ACTING);

        // Verify callback was invoked!
        verify(recomputeCallback).run();
    }
}
