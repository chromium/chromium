// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CompoundButton;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.core.view.ViewCompat;

import org.junit.After;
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
import org.robolectric.annotation.Config;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher.ActivityState;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer.PillType;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.lang.ref.WeakReference;

/** Unit tests for {@link TtcSessionCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
@EnableFeatures(ChromeFeatureList.TTC)
@DisableFeatures(ChromeFeatureList.TTC_FRE)
public class TtcSessionCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TtcKeyedService mService;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private FloatingPillLayer mFloatingPillLayer;
    @Mock private TtcShortcutHandler.Natives mShortcutHandlerJni;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Captor private ArgumentCaptor<View> mPillCaptor;
    @Captor private ArgumentCaptor<TtcKeyedService.Observer> mServiceObserverCaptor;

    private Activity mActivity;
    private FrameLayout mRoot;
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private TtcSessionCoordinator mCoordinator;
    private final PrefService mPrefs = AdaptiveToolbarPrefs.createPrefServiceForTesting();

    @Before
    public void setUp() {
        ResettersForTesting.register(TtcSessionWindowTracker::resetForTesting);
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRoot = new FrameLayout(mActivity);
        mActivity.setContentView(mRoot);

        when(mService.isEnabled()).thenReturn(true);
        when(mService.getSessionLifecycle()).thenReturn(SessionLifecycle.LIVE);
        when(mService.shouldShowSessionUi(any())).thenReturn(true);
        when(mService.getWindowTracker())
                .thenReturn(new TtcSessionWindowTracker(mService::endSession, () -> {}));
        TtcKeyedServiceFactory.setForTesting(mProfile, mService);
        TtcShortcutHandlerJni.setInstanceForTesting(mShortcutHandlerJni);
        when(mShortcutHandlerJni.init(any(), any(), any())).thenReturn(1L);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefs);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.RESUMED_WITH_NATIVE);
        mProfileSupplier = ObservableSuppliers.createMonotonic();
        mProfileSupplier.set(mProfile);
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) mCoordinator.destroy();
    }

    private void createCoordinator() {
        mCoordinator =
                new TtcSessionCoordinator(
                        mRoot,
                        mFloatingPillLayer,
                        mWindowAndroid,
                        mProfileSupplier,
                        mLifecycleDispatcher,
                        mCustomTabLauncher,
                        delegate -> mSigninCoordinator);
    }

    // Each profile is offered the service that was set for it, and none if it was set to have none.
    @Test
    public void testGetServiceIfAvailableIsPerProfile() {
        Profile otherProfile = mock(Profile.class);
        TtcKeyedService otherService = mock(TtcKeyedService.class);
        when(otherService.isEnabled()).thenReturn(true);
        TtcKeyedServiceFactory.setForTesting(otherProfile, otherService);
        Profile profileWithoutService = mock(Profile.class);
        TtcKeyedServiceFactory.setForTesting(profileWithoutService, null);

        assertEquals(mService, TtcSessionCoordinator.getServiceIfAvailable(mProfile));
        assertEquals(otherService, TtcSessionCoordinator.getServiceIfAvailable(otherProfile));
        assertNull(TtcSessionCoordinator.getServiceIfAvailable(profileWithoutService));
    }

    // A profile that no service was set for isn't given another profile's. It is looked up as it
    // is outside of tests.
    @Test
    public void testProfileWithoutServiceForTestingIsLookedUpNatively() {
        TtcKeyedServiceFactory.Natives natives = mock(TtcKeyedServiceFactory.Natives.class);
        TtcKeyedServiceFactoryJni.setInstanceForTesting(natives);
        Profile unsetProfile = mock(Profile.class);

        assertNull(TtcSessionCoordinator.getServiceIfAvailable(unsetProfile));
        verify(natives).getForProfile(unsetProfile);
    }

    @Test
    public void testSmallScreenUsesMobileSessionUi() {
        assertTrue(TtcSessionCoordinator.usesMobileSessionUi(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testLargeScreenShowsVoicePlateDuringSession() {
        assertFalse(TtcSessionCoordinator.usesMobileSessionUi(mActivity));
        when(mService.isSessionActive()).thenReturn(true);
        createCoordinator();

        // Shown in the window's floating pill container, on the bottom edge of the toolbar.
        verify(mFloatingPillLayer).addPill(mPillCaptor.capture(), eq(PillType.TTC_VOICE_PLATE));
        View plate = mPillCaptor.getValue();
        assertEquals(R.id.ttc_voice_plate, plate.getId());
        assertEquals(View.VISIBLE, plate.getVisibility());

        mCoordinator.destroy();
        mCoordinator = null;
        verify(mFloatingPillLayer).removePill(plate);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testVoicePlateInFloatingPillLayerOnlyDuringSession() {
        when(mService.isSessionActive()).thenReturn(true);
        createCoordinator();
        verify(mFloatingPillLayer).addPill(mPillCaptor.capture(), eq(PillType.TTC_VOICE_PLATE));
        View plate = mPillCaptor.getValue();
        verify(mService).addObserver(mServiceObserverCaptor.capture());

        // When the session ends, the plate leaves the layer, so the layer no longer counts as a
        // visible top control; it's back for the next session.
        mServiceObserverCaptor.getValue().onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        verify(mFloatingPillLayer).removePill(plate);

        mServiceObserverCaptor.getValue().onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        verify(mFloatingPillLayer, times(2)).addPill(plate, PillType.TTC_VOICE_PLATE);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testVoicePlateFollowsSession() {
        when(mService.isSessionActive()).thenReturn(true);
        createCoordinator();
        verify(mFloatingPillLayer).addPill(mPillCaptor.capture(), eq(PillType.TTC_VOICE_PLATE));
        View plate = mPillCaptor.getValue();
        View waveform = plate.findViewById(R.id.ttc_voice_plate_waveform);
        ImageButton pause = plate.findViewById(R.id.ttc_voice_plate_pause_button);
        verify(mService).addObserver(mServiceObserverCaptor.capture());
        TtcKeyedService.Observer observer = mServiceObserverCaptor.getValue();

        // The live session's status is read out, and the microphone can be paused.
        assertEquals(
                mActivity.getString(R.string.ttc_session_listening),
                ViewCompat.getStateDescription(waveform));
        assertTrue(pause.isEnabled());
        pause.performClick();
        verify(mService).setMicMuted(true);

        // Muted, the button resumes.
        observer.onMicMutedChanged(true);
        assertEquals(
                mActivity.getString(R.string.ttc_voice_plate_unmute),
                pause.getContentDescription());

        // Until the session is live, it can't be paused.
        observer.onSessionLifecycleChanged(SessionLifecycle.INITIALIZING);
        assertEquals(
                mActivity.getString(R.string.ttc_session_connecting),
                ViewCompat.getStateDescription(waveform));
        assertFalse(pause.isEnabled());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testVoicePlateSaveTraceButtonSavesTrace() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.canSaveDebugTrace()).thenReturn(true);
        createCoordinator();
        verify(mFloatingPillLayer).addPill(mPillCaptor.capture(), eq(PillType.TTC_VOICE_PLATE));
        ViewGroup plate = (ViewGroup) mPillCaptor.getValue();

        // The save trace button is just before the menu button, at the end.
        plate.getChildAt(plate.getChildCount() - 2).performClick();
        verify(mService).saveDebugTrace();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testVoicePlateMenuItemsReachTheSession() {
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        when(mService.isSessionActive()).thenReturn(true);
        createCoordinator();
        verify(mFloatingPillLayer).addPill(mPillCaptor.capture(), eq(PillType.TTC_VOICE_PLATE));
        ViewGroup plate = (ViewGroup) mPillCaptor.getValue();
        // The menu only opens for a plate in a window.
        mRoot.addView(plate);

        clickVoicePlateMenuItem(plate, R.string.ttc_overflow_menu_pin);
        verify(mSettingsNavigation).startSettings(any(), eq(SettingsFragment.ADAPTIVE_TOOLBAR));

        clickVoicePlateMenuItem(plate, R.string.ttc_overflow_menu_settings);
        verify(mSettingsNavigation).startSettings(any(), eq(SettingsFragment.TTC));

        clickVoicePlateMenuItem(plate, R.string.ttc_overflow_menu_close);
        verify(mService).endSession();

        // The switch turns captions on, and shows it, leaving the menu open: its button is only
        // activated while the menu shows.
        View captionsRow = clickVoicePlateMenuItem(plate, R.string.ttc_overflow_menu_captions);
        assertTrue(mPrefs.getBoolean(Pref.TTC_CAPTIONS_ENABLED));
        assertTrue(((CompoundButton) captionsRow.findViewById(R.id.menu_item_switch)).isChecked());
        assertTrue(plate.getChildAt(plate.getChildCount() - 1).isActivated());
    }

    /**
     * Opens the voice plate's menu from its last button, and clicks the item titled titleId, whose
     * row it returns.
     */
    private static View clickVoicePlateMenuItem(ViewGroup plate, int titleId) {
        AnchoredPopupWindow[] popup = new AnchoredPopupWindow[1];
        ListMenuHost.setMenuChangedListenerForTesting(
                menu -> {
                    if (menu != null) popup[0] = menu;
                    return menu;
                });
        plate.getChildAt(plate.getChildCount() - 1).performClick();
        ListView list = popup[0].getContentView().findViewById(org.chromium.ui.R.id.menu_list);
        ListAdapter adapter = list.getAdapter();
        for (int i = 0; i < adapter.getCount(); i++) {
            PropertyModel item = ((ListItem) adapter.getItem(i)).model;
            if (item.containsKey(ListMenuItemProperties.TITLE_ID)
                    && item.get(ListMenuItemProperties.TITLE_ID) == titleId) {
                View row = adapter.getView(i, null, list);
                row.performClick();
                return row;
            }
        }
        throw new AssertionError("No menu item " + titleId);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testLargeScreenBuildsVoicePlateOnlyOnceSessionShows() {
        createCoordinator();
        verify(mFloatingPillLayer, never()).addPill(any(), anyInt());
    }
}
