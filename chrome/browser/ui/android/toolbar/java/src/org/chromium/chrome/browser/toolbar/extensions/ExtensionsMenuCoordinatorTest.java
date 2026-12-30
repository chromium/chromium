// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.toolbar.extensions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.isNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.util.DisplayMetrics;
import android.view.View;

import androidx.appcompat.app.AppCompatActivity;

import org.jni_zero.JniPtr;
import org.jni_zero.JniUniquePtr;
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
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.extensions.ExtensionsToolbarCoordinatorImpl.MenuButtonPinningDelegate;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.chrome.browser.ui.extensions.ExtensionActionContextMenuBridge;
import org.chromium.chrome.browser.ui.extensions.ExtensionActionContextMenuBridgeJni;
import org.chromium.chrome.browser.ui.extensions.ExtensionTestUtils;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuBridge;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuBridgeJni;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuButtonState;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuTypes.ControlState;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuTypes.MenuEntryState;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuTypes.OptionalSectionType;
import org.chromium.chrome.browser.ui.extensions.ExtensionsMenuTypes.SiteSettingsState;
import org.chromium.chrome.browser.ui.extensions.ExtensionsToolbarBridge;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.listmenu.ListMenuHost.PopupMenuShownListener;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogManagerObserver;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;

/** Unit tests for ExtensionsMenuCoordinator. */
@RunWith(BaseRobolectricTestRunner.class)
public class ExtensionsMenuCoordinatorTest {
    // Constants identifying the tabs and pointers used in the test environment.
    private static final long BROWSER_WINDOW_POINTER = 1000L;
    private static final long EXTENSIONS_MENU_BRIDGE_POINTER = 10001L;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private TabCreator mTabCreator;
    @Mock private ChromeAndroidTask mTask;
    @Mock private JniPtr<NativeBrowserWindowInterface> mBrowserWindow;
    @Mock private Tab mTab;
    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private ExtensionsToolbarBridge mExtensionsToolbarBridge;
    @Mock private ExtensionsMenuBridge.Natives mExtensionsMenuBridgeJniMock;
    @Mock private ExtensionActionContextMenuBridge.Native mActionContextMenuBridgeJniMock;
    @Mock private MenuModelBridge mActionContextMenuModelBridge;
    @Mock private MenuButtonPinningDelegate mMenuButtonPinningDelegate;
    @Mock private Tracker mTracker;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private Runnable mClearOmniboxFocus;

    @Captor private ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;

    private Activity mContext;
    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();
    private ListMenuButton mExtensionsMenuButton;

    private ExtensionsMenuCoordinator mExtensionsMenuCoordinator;
    private ExtensionsMenuBridge mCapturedMenuBridge;

    private SiteSettingsState mSiteSettingsState;

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);
        ExtensionsMenuBridgeJni.setInstanceForTesting(mExtensionsMenuBridgeJniMock);
        when(mExtensionsMenuBridgeJniMock.init(any(), any(), any()))
                .thenAnswer(invocation -> JniUniquePtr.createForTesting(1L));

        ExtensionActionContextMenuBridgeJni.setInstanceForTesting(mActionContextMenuBridgeJniMock);
        when(mActionContextMenuBridgeJniMock.init(any(), any(), any(), anyInt()))
                .thenAnswer(invocation -> JniUniquePtr.createForTesting(10000L));
        when(mActionContextMenuBridgeJniMock.getMenuModelBridge(any()))
                .thenReturn(mActionContextMenuModelBridge);
        when(mActionContextMenuModelBridge.populateModelList()).thenReturn(new ModelList());

        AppCompatActivity activity =
                Robolectric.buildActivity(AppCompatActivity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContext = activity;

        mExtensionsMenuButton = new ListMenuButton(activity, null);
        activity.setContentView(mExtensionsMenuButton);

        when(mTask.getOrCreateNativeBrowserWindowPtr(mProfile)).thenReturn(BROWSER_WINDOW_POINTER);
        when(mTask.getOrCreateNativeBrowserWindow(mProfile)).thenReturn(mBrowserWindow);
        WeakReference<Activity> mockActivityRef = new WeakReference<>(mContext);
        when(mWindowAndroid.getActivity()).thenReturn(mockActivityRef);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        // Mock {@link ExtensionsMenuBridge}.
        ExtensionsMenuBridgeJni.setInstanceForTesting(mExtensionsMenuBridgeJniMock);
        // Capture the bridge instance when it is initialized. This allows us to trigger
        // callbacks (like onReady) on the specific bridge instance created by the
        // Coordinator/Mediator, even though it is created lazily after setUp() finishes.
        doAnswer(
                        invocation -> {
                            mCapturedMenuBridge = invocation.getArgument(0);
                            return JniUniquePtr.createForTesting(EXTENSIONS_MENU_BRIDGE_POINTER);
                        })
                .when(mExtensionsMenuBridgeJniMock)
                .init(any(), any(), any());

        // Default to not ready, so we can test the waiting logic.
        when(mExtensionsMenuBridgeJniMock.isReady(any())).thenReturn(false);

        // Set the current tab.
        mCurrentTabSupplier.set(mTab);
        when(mExtensionsToolbarBridge.getMenuButtonState(
                        any(), anyInt(), anyInt(), anyFloat(), anyInt()))
                .thenReturn(new ExtensionsMenuButtonState("tooltip", "accessible_text", null));

        mExtensionsMenuCoordinator =
                new ExtensionsMenuCoordinator(
                        mContext,
                        mExtensionsMenuButton,
                        mThemeColorProvider,
                        mTask,
                        mWindowAndroid,
                        mProfile,
                        mCurrentTabSupplier,
                        mTabCreator,
                        mExtensionsToolbarBridge,
                        mMenuButtonPinningDelegate,
                        mModalDialogManager,
                        mClearOmniboxFocus,
                        /* isWebApp= */ false);

        // Clear invocations from initialization to ensure tests start fresh.
        clearInvocations(mExtensionsMenuBridgeJniMock);
    }

    @After
    public void tearDown() {
        LifetimeAssert.resetForTesting();
        mExtensionsMenuCoordinator.destroy();
    }

    /**
     * Tests that triggering an extension action from the menu executes the action and closes the
     * menu.
     */
    @Test
    public void testTriggeringExtensionClosesMenu() {
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);

        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();
        assertTrue(mExtensionsMenuCoordinator.isExtensionsMenuOpen());

        View primaryActionButton =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_item_primary_action);
        assertNotNull(primaryActionButton);

        primaryActionButton.performClick();

        verify(mExtensionsMenuBridgeJniMock).executeAction(any(), eq("id_a"));

        mExtensionsMenuCoordinator.closeExtensionsMenuIfOpen();
        assertFalse(mExtensionsMenuCoordinator.isExtensionsMenuOpen());
    }

    /** Tests that clicking the context menu button on an extension item opens the context menu. */
    @Test
    public void testClickingContextMenuButton() {
        WebContents webContents = mock(WebContents.class);
        when(mTab.getWebContents()).thenReturn(webContents);
        mCurrentTabSupplier.set(mTab);

        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();

        View contextMenuButton =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_item_context_menu);
        assertNotNull(contextMenuButton);

        contextMenuButton.performClick();

        verify(mActionContextMenuBridgeJniMock)
                .init(eq(mBrowserWindow), eq("id_a"), eq(webContents), anyInt());
    }

    /** Tests that the reload page prompt is shown and clicking reload notifies native. */
    @Test
    public void testReloadPageSection_VisibilityAndClick() {
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();

        mExtensionsMenuCoordinator
                .getMainPageModel()
                .set(
                        ExtensionsMenuProperties.OPTIONAL_SECTION_TYPE,
                        OptionalSectionType.RELOAD_PAGE);

        View reloadSection =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_reload_section);
        assertEquals(View.VISIBLE, reloadSection.getVisibility());

        View reloadButton =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_reload_button);
        reloadButton.performClick();

        verify(mExtensionsMenuBridgeJniMock).onReloadPageButtonClicked(any());
    }

    /** Tests that the extensions menu button state is updated when the menu opens and closes. */
    @Test
    public void testExtensionsMenuButtonHighlight() {
        WebContents webContents = mock(WebContents.class);
        when(mTab.getWebContents()).thenReturn(webContents);

        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();

        mExtensionsMenuCoordinator.onActiveWebContentsChanged(webContents);

        assertTrue(mExtensionsMenuCoordinator.isExtensionsMenuOpen());
        verify(mExtensionsToolbarBridge)
                .getMenuButtonState(eq(webContents), anyInt(), anyInt(), anyFloat(), anyInt());

        mExtensionsMenuCoordinator.closeExtensionsMenuIfOpen();
        assertFalse(mExtensionsMenuCoordinator.isExtensionsMenuOpen());
    }

    private MenuEntryState wrap(MenuEntryState entry) {
        return new MenuEntryState(
                entry.id,
                entry.actionButton,
                entry.contextMenuButton,
                entry.siteAccessToggle,
                entry.sitePermissionsButton,
                entry.isEnterprise,
                "https://example.com");
    }

    /**
     * Tests that the extensions menu is shown when the menu button is clicked and actions are
     * initialized.
     */
    @Test
    public void testShowMenu() {
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);

        // Click on the button. The menu should not be shown yet, but the mediator should be
        // created.
        mExtensionsMenuButton.performClick();
        verify(shownListener, never()).onPopupMenuShown();
        assertNotNull(mExtensionsMenuCoordinator.mMediator);

        // Verify that the IPH event was recorded.
        verify(mTracker).notifyEvent(EventConstants.EXTENSIONS_MENU_BUTTON_CLICKED);

        // Menu should be shown once mediator trigger the onReady runnable.
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();
    }

    /**
     * Tests that clicking the extensions menu button when the menu is open dismisses the menu and
     * does not immediately re-open it.
     */
    @Test
    public void testClickMenuButtonWhileOpen_DismissesAndDoesNotReopen() {
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);

        // Click opens the menu.
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener, times(1)).onPopupMenuShown();

        // Simulate clicking the button again while the menu is open:
        // Popup is dismissed (dismissal triggers onPopupMenuDismissed).
        mExtensionsMenuButton.dismiss();
        verify(shownListener, times(1)).onPopupMenuDismissed();

        // Extensions menu is clicked again, but should not be shown again.
        mExtensionsMenuButton.performClick();
        verify(shownListener, times(1)).onPopupMenuShown();

        // Advance the clock by 250ms to pass the 200ms cooldown.
        mExtensionsMenuButton.postDelayed(() -> {}, 250);
        ShadowLooper.idleMainLooper();

        // A subsequent click should open it again.
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener, times(2)).onPopupMenuShown();
    }

    /** Tests that the extensions menu can be dismissed by clicking the close button. */
    @Test
    public void testCloseMenu() {
        // Show the menu.
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();

        mExtensionsMenuCoordinator
                .getContentView()
                .findViewById(R.id.extensions_menu_close_button)
                .performClick();

        verify(shownListener).onPopupMenuDismissed();
    }

    /** Tests that clicking "Manage extensions" opens the extensions management page. */
    @Test
    public void testManageExtensions() {
        // Show the menu.
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();

        // Click on the manage extensions button.
        mExtensionsMenuCoordinator
                .getContentView()
                .findViewById(R.id.extensions_menu_manage_extensions_button)
                .performClick();

        // Verify that the menu is closed and the tab is loaded with the correct URL.
        verify(shownListener).onPopupMenuDismissed();
        verify(mTabCreator)
                .createNewTab(
                        mLoadUrlParamsCaptor.capture(), eq(TabLaunchType.FROM_CHROME_UI), isNull());
        assertEquals(UrlConstants.CHROME_EXTENSIONS_URL, mLoadUrlParamsCaptor.getValue().getUrl());
    }

    /** Tests that clicking the discover extensions button opens the web store page. */
    @Test
    public void testDiscoverExtensions() {
        // Show the menu.
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();

        // Click on the discover extensions button.
        mExtensionsMenuCoordinator
                .getContentView()
                .findViewById(R.id.extensions_menu_discover_extensions_button)
                .performClick();

        // Verify that the menu is closed and the tab is loaded with the correct URL.
        verify(shownListener).onPopupMenuDismissed();
        verify(mTabCreator)
                .createNewTab(
                        mLoadUrlParamsCaptor.capture(), eq(TabLaunchType.FROM_CHROME_UI), isNull());
        assertEquals(UrlConstants.CHROME_WEBSTORE_URL, mLoadUrlParamsCaptor.getValue().getUrl());
    }

    /**
     * Tests the lifetime of the {@link ExtensionsMenuMediator}. It should be created when the menu
     * opens and destroyed when the menu closes.
     */
    @Test
    public void testMediatorLifetime() {
        // Mediator should be null before the menu is opened.
        assertNull(mExtensionsMenuCoordinator.mMediator);

        // Open the menu.
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();

        // Mediator should be created when the menu is opened.
        assertNotNull(mExtensionsMenuCoordinator.mMediator);

        // Close the menu.
        mExtensionsMenuCoordinator
                .getContentView()
                .findViewById(R.id.extensions_menu_close_button)
                .performClick();

        verify(shownListener).onPopupMenuDismissed();

        // Mediator should be destroyed when the menu is closed.
        assertNull(mExtensionsMenuCoordinator.mMediator);
    }

    /**
     * Helper to simulate the callback from the native layer indicating that extension data is
     * ready. This is required because the menu only shows itself after this data is received.
     */
    private void triggerOnMediatorReady() {
        // We must mock a non-null return value for getMenuEntries() and getSiteSettings() because
        // the Mediator will immediately call this method upon receiving the onReady signal.
        List<MenuEntryState> mockEntries = new ArrayList<>();
        mockEntries.add(
                wrap(
                        ExtensionTestUtils.createSimpleMenuEntry(
                                "id_a",
                                "Extension A",
                                ExtensionTestUtils.createSimpleIcon(Color.RED),
                                /* isPinned= */ false)));
        when(mExtensionsMenuBridgeJniMock.getMenuEntries(any())).thenReturn(mockEntries);
        mSiteSettingsState = createSiteSettingsState("label", true);
        when(mExtensionsMenuBridgeJniMock.getSiteSettings(any())).thenReturn(mSiteSettingsState);

        // This simulates the actual C++ -> Java call (Observer.onReady) that happens when
        // the native model is initialized.
        assertNotNull("Bridge should have been initialized by the click", mCapturedMenuBridge);
        mCapturedMenuBridge.onReady();
    }

    @Test
    public void testMenuUnpinned_ShowsManageAppMenuIph() {
        when(mTracker.isInitialized()).thenReturn(true);
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(0);
                            callback.onResult(true);
                            return null;
                        })
                .when(mTracker)
                .addOnInitializedCallback(any());

        // Mock that the button is initially pinned.
        when(mMenuButtonPinningDelegate.isMenuButtonPinned()).thenReturn(true);

        // Activity is already mocked in setUp().
        View anchorView = new View(mContext);
        anchorView.setId(R.id.menu_button_wrapper);
        mContext.setContentView(anchorView);

        // Unpin the extensions menu button.
        mExtensionsMenuCoordinator
                .getContentView()
                .findViewById(R.id.extensions_menu_pin_menu_icon_button)
                .performClick();

        ShadowLooper.idleMainLooper();

        // Verify the IPH tracker was notified with the correct feature.
        verify(mTracker)
                .shouldTriggerHelpUi(FeatureConstants.IPH_EXTENSIONS_MANAGE_APP_MENU_FEATURE);
    }

    @Test
    public void testSiteSettingsToggle_ClickCallsBridge() {
        mCurrentTabSupplier.set(mTab);
        mExtensionsMenuButton.performClick();

        View container =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_site_settings_toggle_container);

        // Click to toggle from checked (default) to unchecked.
        container.performClick();
        verify(mExtensionsMenuBridgeJniMock, times(1))
                .onSiteSettingsToggleChanged(any(), eq(false));

        // Click again to toggle back to checked.
        container.performClick();
        verify(mExtensionsMenuBridgeJniMock, times(1)).onSiteSettingsToggleChanged(any(), eq(true));
    }

    /** Tests that calling {@code closeExtensionsMenuIfOpen()} successfully dismisses the menu. */
    @Test
    public void testCloseExtensionsMenuIfOpen() {
        // Show the menu.
        PopupMenuShownListener shownListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(shownListener);
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        verify(shownListener).onPopupMenuShown();

        // Trigger the programmatic close.
        mExtensionsMenuCoordinator.closeExtensionsMenuIfOpen();

        // Verify that the menu is closed.
        verify(shownListener).onPopupMenuDismissed();
    }

    @Test
    public void testDismissMenuOnDialogAdded() {
        ArgumentCaptor<ModalDialogManagerObserver> observerCaptor =
                ArgumentCaptor.forClass(ModalDialogManagerObserver.class);
        verify(mModalDialogManager).addObserver(observerCaptor.capture());

        PopupMenuShownListener popupListener = mock(PopupMenuShownListener.class);
        mExtensionsMenuButton.addPopupListener(popupListener);

        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();
        assertTrue(mExtensionsMenuCoordinator.isExtensionsMenuOpen());

        observerCaptor.getValue().onDialogAdded(new PropertyModel());
        assertFalse(mExtensionsMenuCoordinator.isExtensionsMenuOpen());
    }

    @Test
    public void testPageChangeUpdatesPopupSize() {
        // Intercept the popup window.
        AnchoredPopupWindow mockPopup = mock(AnchoredPopupWindow.class);
        ListMenuHost.setMenuChangedListenerForTesting(popup -> mockPopup);

        // Show the menu.
        mExtensionsMenuButton.performClick();
        triggerOnMediatorReady();

        assertTrue(mExtensionsMenuCoordinator.isExtensionsMenuOpen());

        // Change page to SITE_PERMISSIONS.
        mExtensionsMenuCoordinator
                .getMainPageModel()
                .set(
                        ExtensionsMenuProperties.CURRENT_PAGE,
                        ExtensionsMenuProperties.Page.SITE_PERMISSIONS);

        // Verify that updateDesiredContentSize(0, 0, true) was called.
        verify(mockPopup).updateDesiredContentSize(0, 0, true);
    }

    @Test
    public void testOnActiveWebContentsChanged_UpdatesButtonStateWithWebContents() {
        WebContents mockWebContents = mock(WebContents.class);
        clearInvocations(mExtensionsToolbarBridge);

        mExtensionsMenuCoordinator.onActiveWebContentsChanged(mockWebContents);

        verify(mExtensionsToolbarBridge)
                .getMenuButtonState(eq(mockWebContents), anyInt(), anyInt(), anyFloat(), anyInt());
    }

    @Test
    public void testCurrentTabSupplierChange_UpdatesButtonState() {
        Tab newTab = mock(Tab.class);
        WebContents newWebContents = mock(WebContents.class);
        when(newTab.getWebContents()).thenReturn(newWebContents);
        clearInvocations(mExtensionsToolbarBridge);

        mCurrentTabSupplier.set(newTab);

        verify(mExtensionsToolbarBridge)
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());
    }

    @Test
    public void testDuplicateTabSwitchNotifications_QueriesBridgeOnce() {
        Tab newTab = mock(Tab.class);
        WebContents newWebContents = mock(WebContents.class);
        when(newTab.getWebContents()).thenReturn(newWebContents);
        clearInvocations(mExtensionsToolbarBridge);

        mExtensionsMenuCoordinator.onActiveWebContentsChanged(newWebContents);
        mCurrentTabSupplier.set(newTab);

        verify(mExtensionsToolbarBridge, times(1))
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());

        // Same-tab navigation fires onActiveWebContentsChanged() with the same WebContents and
        // must still refresh the button state.
        mExtensionsMenuCoordinator.onActiveWebContentsChanged(newWebContents);
        verify(mExtensionsToolbarBridge, times(2))
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());

        // Subsequent control-state changes for the same WebContents still refresh the button.
        mExtensionsMenuCoordinator.onToolbarControlStateUpdated();
        verify(mExtensionsToolbarBridge, times(3))
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());

        // Transitioning through a null tab clears the last-updated WebContents cache.
        mCurrentTabSupplier.set(null);
        mCurrentTabSupplier.set(newTab);
        verify(mExtensionsToolbarBridge, times(4))
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());

        // Null active WebContents clears the cache as well.
        Tab anotherTab = mock(Tab.class);
        when(anotherTab.getWebContents()).thenReturn(newWebContents);
        mExtensionsMenuCoordinator.onActiveWebContentsChanged(null);
        mCurrentTabSupplier.set(anotherTab);
        verify(mExtensionsToolbarBridge, times(5))
                .getMenuButtonState(eq(newWebContents), anyInt(), anyInt(), anyFloat(), anyInt());
    }

    @Test
    public void testUpdateButtonState_SetsBitmapDensityToContextDensity() {
        DisplayMetrics displayMetrics = mContext.getResources().getDisplayMetrics();
        int originalDensityDpi = displayMetrics.densityDpi;
        float originalDensity = displayMetrics.density;
        try {
            displayMetrics.densityDpi = 360;
            displayMetrics.density = 2.25f;

            // Simulate a bitmap rasterized at 360 dpi pixels whose default density was stamped
            // with a lower-density external display (149 dpi).
            Bitmap icon = Bitmap.createBitmap(54, 54, Bitmap.Config.ARGB_8888);
            icon.setDensity(149);
            WebContents mockWebContents = mock(WebContents.class);
            when(mExtensionsToolbarBridge.getMenuButtonState(
                            eq(mockWebContents), eq(24), eq(24), eq(2.25f), anyInt()))
                    .thenReturn(new ExtensionsMenuButtonState("tooltip", "accessible_text", icon));

            mExtensionsMenuCoordinator.onActiveWebContentsChanged(mockWebContents);

            assertEquals(360, icon.getDensity());
            assertEquals(54, mExtensionsMenuButton.getDrawable().getIntrinsicWidth());
            assertEquals(54, mExtensionsMenuButton.getDrawable().getIntrinsicHeight());
        } finally {
            displayMetrics.densityDpi = originalDensityDpi;
            displayMetrics.density = originalDensity;
        }
    }

    @Test
    public void testPinMenuIconButton_VisibilityInBrowserVsWebApp() {
        // In browser mode (isWebApp = false), pin to toolbar row is visible.
        View browserPinRow =
                mExtensionsMenuCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_pin_menu_icon_button);
        assertEquals(View.VISIBLE, browserPinRow.getVisibility());

        // In web app mode (isWebApp = true), pin to toolbar row is gone.
        ExtensionsMenuCoordinator webAppCoordinator =
                new ExtensionsMenuCoordinator(
                        mContext,
                        mExtensionsMenuButton,
                        mThemeColorProvider,
                        mTask,
                        mWindowAndroid,
                        mProfile,
                        mCurrentTabSupplier,
                        mTabCreator,
                        mExtensionsToolbarBridge,
                        mMenuButtonPinningDelegate,
                        mModalDialogManager,
                        mClearOmniboxFocus,
                        /* isWebApp= */ true);
        View webAppPinRow =
                webAppCoordinator
                        .getContentView()
                        .findViewById(R.id.extensions_menu_pin_menu_icon_button);
        assertEquals(View.GONE, webAppPinRow.getVisibility());
        webAppCoordinator.destroy();
    }

    @Test
    public void testClickMenuButton_clearsOmniboxFocus() {
        mExtensionsMenuButton.performClick();
        verify(mClearOmniboxFocus).run();
    }

    @Test
    public void testInitialTintAppliedOnConstruction() {
        ColorStateList initialTint = ColorStateList.valueOf(Color.DKGRAY);
        ThemeColorProvider themeColorProvider = mock(ThemeColorProvider.class);
        when(themeColorProvider.getActivityFocusTint()).thenReturn(initialTint);
        when(themeColorProvider.getTint()).thenReturn(ColorStateList.valueOf(Color.BLACK));
        when(themeColorProvider.getBrandedColorScheme()).thenReturn(BrandedColorScheme.APP_DEFAULT);

        ListMenuButton menuButton = new ListMenuButton(mContext, null);
        ExtensionsMenuCoordinator coordinator =
                new ExtensionsMenuCoordinator(
                        mContext,
                        menuButton,
                        themeColorProvider,
                        mTask,
                        mWindowAndroid,
                        mProfile,
                        mCurrentTabSupplier,
                        mTabCreator,
                        mExtensionsToolbarBridge,
                        mMenuButtonPinningDelegate,
                        mModalDialogManager,
                        mClearOmniboxFocus,
                        /* isWebApp= */ false);

        assertEquals(initialTint, menuButton.getImageTintList());
        coordinator.destroy();
    }

    private SiteSettingsState createSiteSettingsState(String label, boolean isOn) {
        return createSiteSettingsState(label, isOn, ControlState.Status.ENABLED);
    }

    private SiteSettingsState createSiteSettingsState(
            String label, boolean isOn, @ControlState.Status int status) {
        ControlState toggleState =
                new ControlState(
                        status,
                        "toggle_text",
                        "accessible_name",
                        "tooltip",
                        isOn,
                        /* icon= */ null);
        return new SiteSettingsState(label, /* hasTooltip= */ false, toggleState);
    }
}
