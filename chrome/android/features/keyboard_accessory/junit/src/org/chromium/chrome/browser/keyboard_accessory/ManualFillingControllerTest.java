// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.keyboard_accessory;

import static android.content.res.Configuration.HARDKEYBOARDHIDDEN_UNDEFINED;
import static android.view.Display.INVALID_DISPLAY;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static com.google.common.truth.Truth.assertThat;
import static com.google.common.truth.Truth.assertWithMessage;

import static org.hamcrest.CoreMatchers.equalTo;
import static org.hamcrest.CoreMatchers.is;
import static org.hamcrest.CoreMatchers.not;
import static org.hamcrest.CoreMatchers.notNullValue;
import static org.hamcrest.CoreMatchers.nullValue;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.keyboard_accessory.AccessoryAction.GENERATE_PASSWORD_AUTOMATIC;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KEYBOARD_EXTENSION_STATE;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.EXTENDING_KEYBOARD;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.FLOATING_BAR;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.FLOATING_SHEET;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.HIDDEN;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.REPLACING_KEYBOARD;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.KeyboardExtensionState.WAITING_TO_REPLACE;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.SHOULD_EXTEND_KEYBOARD;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.SHOULD_SHOW_ON_LARGE_FORM_FACTOR;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.SHOW_WHEN_VISIBLE;
import static org.chromium.chrome.browser.keyboard_accessory.ManualFillingProperties.SUPPRESSED_BY_BOTTOM_SHEET;
import static org.chromium.chrome.browser.tab.Tab.INVALID_TAB_ID;
import static org.chromium.chrome.browser.tab.TabLaunchType.FROM_BROWSER_ACTIONS;
import static org.chromium.chrome.browser.tab.TabSelectionType.FROM_NEW;
import static org.chromium.chrome.browser.tab.TabSelectionType.FROM_USER;

import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.RectF;
import android.text.Spanned;
import android.text.style.ClickableSpan;
import android.view.Surface;

import androidx.annotation.Px;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.ArgumentMatcher;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.DeviceInfo;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ChromeWindow;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent.UpdateAccessorySheetDelegate;
import org.chromium.chrome.browser.keyboard_accessory.bar_component.KeyboardAccessoryCoordinator;
import org.chromium.chrome.browser.keyboard_accessory.bar_component.KeyboardAccessoryStyle;
import org.chromium.chrome.browser.keyboard_accessory.data.KeyboardAccessoryData;
import org.chromium.chrome.browser.keyboard_accessory.data.KeyboardAccessoryData.AccessorySheetData;
import org.chromium.chrome.browser.keyboard_accessory.data.KeyboardAccessoryData.Action;
import org.chromium.chrome.browser.keyboard_accessory.data.KeyboardAccessoryData.UserInfo;
import org.chromium.chrome.browser.keyboard_accessory.data.Provider;
import org.chromium.chrome.browser.keyboard_accessory.data.UserInfoField;
import org.chromium.chrome.browser.keyboard_accessory.sheet_component.AccessorySheetCoordinator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.autofill.autofill_ai.AutofillAiSourceAttributionInfo;
import org.chromium.components.autofill.autofill_ai.SourceType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.widget.ActionConfirmationDialog;
import org.chromium.components.browser_ui.widget.ActionConfirmationDialog.DialogHandle;
import org.chromium.components.browser_ui.widget.StrictButtonPressController.ButtonClickResult;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.ui.base.ActivityKeyboardVisibilityDelegate;
import org.chromium.ui.base.ApplicationViewportInsetTracker;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.VirtualKeyboardMode;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Supplier;

/** Controller tests for the root controller for interactions with the manual filling UI. */
@RunWith(BaseRobolectricTestRunner.class)
@Features.EnableFeatures({
    ChromeFeatureList.AUTOFILL_ANDROID_DESKTOP_SUPPRESS_ACCESSORY_ON_EMPTY,
    ChromeFeatureList.AUTOFILL_ANDROID_DESKTOP_KEYBOARD_ACCESSORY_REVAMP,
    ChromeFeatureList.AUTOFILL_ANDROID_KEYBOARD_ACCESSORY_DYNAMIC_POSITIONING
})
public class ManualFillingControllerTest {
    /**
     * Subclass of {@link ChromeTabbedActivity} used to supply test doubles for activity-level
     * getters queried by {@link ManualFillingMediator} without running native initialization.
     */
    private static class TestChromeActivity extends ChromeTabbedActivity {
        private TabModelSelector mTabModelSelector;
        private FullscreenManager mFullscreenManager;
        private NonNullObservableSupplier<CompositorViewHolder> mCompositorViewHolderSupplier;
        private Supplier<WebContents> mCurrentWebContentsSupplier;
        private Resources mResources;

        @Override
        public TabModelSelector getTabModelSelector() {
            return mTabModelSelector;
        }

        @Override
        public FullscreenManager getFullscreenManager() {
            return mFullscreenManager;
        }

        @Override
        public NonNullObservableSupplier<CompositorViewHolder> getCompositorViewHolderSupplier() {
            return mCompositorViewHolderSupplier;
        }

        @Override
        public @Nullable WebContents getCurrentWebContents() {
            return mCurrentWebContentsSupplier != null ? mCurrentWebContentsSupplier.get() : null;
        }

        @Override
        public Resources getResources() {
            return mResources != null ? mResources : super.getResources();
        }
    }

    private static final int sKeyboardHeightDp = 100;
    private static final int sAccessoryHeightDp = 48;
    private static final int sDynamicPositioningMaxWidthPx = 100;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Captor ArgumentCaptor<FullscreenManager.Observer> mFullscreenObserverCaptor;
    @Captor private ArgumentCaptor<KeyboardAccessoryStyle> mStyleCaptor;

    @Mock private ChromeWindow mMockWindow;
    @Mock private ModalDialogManager mMockModalDialogManager;
    @Mock private Profile mMockProfile;
    @Mock private Profile.Natives mProfileJniMock;
    @Mock private TabModelSelector mMockTabModelSelector;
    @Mock private KeyboardAccessoryCoordinator mMockKeyboardAccessory;
    @Mock private AccessorySheetCoordinator mMockAccessorySheet;
    @Mock private BottomSheetController mMockBottomSheetController;
    @Mock private ManualFillingComponent.SoftKeyboardDelegate mMockSoftKeyboardDelegate;
    @Mock private ActivityKeyboardVisibilityDelegate mMockKeyboardDelegate;
    @Mock private FullscreenManager mMockFullscreenManager;
    @Mock private InsetObserver mInsetObserver;
    @Mock private BackPressManager mMockBackPressManager;
    @Mock private EdgeToEdgeController mMockEdgeToEdgeController;
    @Mock private BrowserControlsManager mMockBrowserControlsManager;
    @Mock private SideUiStateProvider mMockSideUiStateProvider;

    private TestChromeActivity mActivity;
    private WebContents mLastMockWebContents;
    private ContentView mContentView;
    private Resources mMockResources;
    private CompositorViewHolder mCompositorViewHolder;

    private final ManualFillingCoordinator mController = new ManualFillingCoordinator();
    private final ManualFillingMediator mMediator = mController.getMediatorForTesting();
    private final ManualFillingStateCache mCache = mMediator.getStateCacheForTesting();
    private final PropertyModel mModel = mMediator.getModelForTesting();
    private final UserDataHost mUserDataHost = new UserDataHost();
    private final UnownedUserDataHost mUnownedUserDataHost = new UnownedUserDataHost();
    private final ApplicationViewportInsetTracker mInsetSupplier =
            ApplicationViewportInsetTracker.createForTests();
    private final SettableNonNullObservableSupplier<Integer> mKeyboardInsetSupplier =
            ObservableSuppliers.createNonNull(0);
    private final SettableNullableObservableSupplier<EdgeToEdgeController>
            mMockEdgeToEdgeControllerSupplier = ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<TabModel> mMockTabModelSupplier =
            ObservableSuppliers.createMonotonic();

    /**
     * Helper class that provides shortcuts to providing and observing AccessorySheetData and
     * Actions.
     */
    private static class SheetProviderHelper {
        private final Provider<Action[]> mActionListProvider =
                new Provider<>(GENERATE_PASSWORD_AUTOMATIC);
        private final Provider<AccessorySheetData> mAccessorySheetDataProvider = new Provider<>();

        private final ArrayList<Action> mRecordedActions = new ArrayList<>();
        private int mRecordedActionNotifications;
        private final AtomicReference<AccessorySheetData> mRecordedSheetData =
                new AtomicReference<>();

        /**
         * Can be used to capture data from an observer. Retrieve the last captured data with {@link
         * #getRecordedActions()} and {@link #getFirstRecordedAction()}.
         *
         * @param unusedTypeId Unused but necessary to enable use as method reference.
         * @param item The array of {@link Action}s provided by a {@link Provider} of {@code
         *     Action[]}.
         */
        void record(int unusedTypeId, Action[] item) {
            mRecordedActionNotifications++;
            mRecordedActions.clear();
            mRecordedActions.addAll(Arrays.asList(item));
        }

        /**
         * Can be used to capture data from an observer. Retrieve the last captured data with {@link
         * #getRecordedSheetData()} and {@link #getFirstRecordedPassword()}.
         *
         * @param data The {@link AccessorySheetData} provided by a {@link ObservableSupplier}.
         */
        void record(AccessorySheetData data) {
            mRecordedSheetData.set(data);
        }

        /**
         * Uses the provider as returned by {@link #getActionListProvider()} to provide an Action.
         *
         * @param actionType The type for the provided generation action.
         */
        void provideAction(@AccessoryAction int actionType) {
            provideActions(new Action[] {new Action(actionType, wasObscured -> {})});
        }

        /**
         * Uses the provider as returned by {@link #getActionListProvider()} to provide Actions.
         *
         * @param actions The {@link Action}s to provide.
         */
        void provideActions(Action[] actions) {
            mActionListProvider.notifyObservers(actions);
        }

        /**
         * Uses the provider as returned by {@link #getSheetDataProvider()} to provide an simple
         * password sheet with one credential pair.
         *
         * @param passwordString The only provided password in the new sheet.
         */
        void providePasswordSheet(String passwordString) {
            AccessorySheetData sheetData =
                    new AccessorySheetData(
                            AccessoryTabType.PASSWORDS,
                            /* userInfoTitle= */ "Passwords",
                            /* warning= */ "");
            UserInfo userInfo = new UserInfo("", false);
            userInfo.addField(
                    new UserInfoField.Builder()
                            .setSuggestionType(AccessorySuggestionType.CREDENTIAL_USERNAME)
                            .setDisplayText("(No username)")
                            .setA11yDescription("No username")
                            .build());
            userInfo.addField(
                    new UserInfoField.Builder()
                            .setSuggestionType(AccessorySuggestionType.CREDENTIAL_PASSWORD)
                            .setDisplayText(passwordString)
                            .setA11yDescription("Password")
                            .setIsObfuscated(true)
                            .build());
            sheetData.getUserInfoList().add(userInfo);
            mAccessorySheetDataProvider.notifyObservers(sheetData);
        }

        /**
         * @return The {@link Action} last captured with {@link #record(int, Action[])}.
         */
        Action getFirstRecordedAction() {
            int firstNonTabLayoutAction = 0;
            assertThat(mRecordedActions.size()).isAtLeast(firstNonTabLayoutAction);
            return mRecordedActions.get(firstNonTabLayoutAction);
        }

        /**
         * @return First password in a sheet captured by {@link #record(int, AccessorySheetData)}.
         */
        String getFirstRecordedPassword() {
            assertThat(getRecordedSheetData()).isNotNull();
            assertThat(getRecordedSheetData().getUserInfoList()).isNotNull();
            UserInfo info = getRecordedSheetData().getUserInfoList().get(0);
            assertThat(info).isNotNull();
            assertThat(info.getFields()).isNotNull();
            assertThat(info.getFields().size()).isGreaterThan(1);
            return info.getFields().get(1).getDisplayText();
        }

        /**
         * @return True if {@link #record(int, Action[])} was notified.
         */
        boolean hasRecordedActions() {
            return mRecordedActionNotifications > 0;
        }

        /**
         * @return The {@link Action}s last captured with {@link #record(int, Action[])}.
         */
        ArrayList<Action> getRecordedActions() {
            return mRecordedActions;
        }

        /**
         * @return {@link AccessorySheetData} captured by {@link #record(int, AccessorySheetData)}.
         */
        AccessorySheetData getRecordedSheetData() {
            return mRecordedSheetData.get();
        }

        /**
         * The returned provider is the same used by {@link #provideActions(Action[])}.
         *
         * @return A {@link Provider}.
         */
        Provider<Action[]> getActionListProvider() {
            return mActionListProvider;
        }

        /**
         * The returned provider is the same used by {@link #providePasswordSheet(String)}.
         *
         * @return A {@link Provider}.
         */
        Provider<AccessorySheetData> getSheetDataProvider() {
            return mAccessorySheetDataProvider;
        }
    }

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestChromeActivity.class).get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mMockResources = spy(mActivity.getResources());
        mActivity.mResources = mMockResources;
        mCompositorViewHolder = new CompositorViewHolder(mActivity, /* attrs= */ null);
        mCompositorViewHolder.setBrowserControlsManager(mMockBrowserControlsManager);
        mContentView = ContentView.createContentView(mActivity, /* webContents= */ null);
        when(mMockWindow.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mMockWindow.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
        when(mMockWindow.getModalDialogManager()).thenReturn(mMockModalDialogManager);
        mInsetSupplier.setKeyboardInsetSupplier(mKeyboardInsetSupplier);
        mInsetSupplier.setKeyboardAccessoryInsetSupplier(mController.getBottomInsetSupplier());
        when(mMockWindow.getApplicationBottomInsetTracker()).thenReturn(mInsetSupplier);
        when(mMockSoftKeyboardDelegate.calculateSoftKeyboardHeight(any())).thenReturn(0);
        mActivity.mTabModelSelector = mMockTabModelSelector;
        when(mMockTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mMockTabModelSupplier);
        when(mMockTabModelSelector.getModels()).thenReturn(Collections.emptyList());
        mActivity.mFullscreenManager = mMockFullscreenManager;
        doNothing().when(mMockFullscreenManager).addObserver(mFullscreenObserverCaptor.capture());
        SettableNonNullObservableSupplier<CompositorViewHolder> compositorViewHolderSupplier =
                ObservableSuppliers.createNonNull(mCompositorViewHolder);
        mActivity.mCompositorViewHolderSupplier = compositorViewHolderSupplier;
        mLastMockWebContents = mock(MockWebContents.class);
        when(mLastMockWebContents.getVisibility()).thenReturn(Visibility.VISIBLE);
        mActivity.mCurrentWebContentsSupplier = () -> mLastMockWebContents;

        ProfileJni.setInstanceForTesting(mProfileJniMock);
        when(mProfileJniMock.fromWebContents(any())).thenReturn(mMockProfile);

        when(mMockWindow.getKeyboardDelegate()).thenReturn(mMockKeyboardDelegate);
        when(mMockKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);
        when(mMockWindow.getInsetObserver()).thenReturn(mInsetObserver);
        simulateLayoutSizeChange(
                2.f, 80, 128, /* keyboardShown= */ false, VirtualKeyboardMode.RESIZES_VISUAL);
        Configuration config = new Configuration();
        config.hardKeyboardHidden = HARDKEYBOARDHIDDEN_UNDEFINED;
        when(mMockResources.getConfiguration()).thenReturn(config);
        when(mMockResources.getDimensionPixelSize(R.dimen.toolbar_shadow_height)).thenReturn(0);
        when(mMockResources.getDimensionPixelSize(
                        R.dimen.keyboard_accessory_bar_dynamic_positioning_max_width))
                .thenReturn(sDynamicPositioningMaxWidthPx);
        doNothing()
                .when(mMockBackPressManager)
                .addHandler(any(), eq(BackPressHandler.Type.MANUAL_FILLING));
        when(mMockEdgeToEdgeController.getBottomInset()).thenReturn(0);
        mMockEdgeToEdgeControllerSupplier.set(mMockEdgeToEdgeController);
        mController.initialize(
                mMockWindow,
                mMockKeyboardAccessory,
                mMockAccessorySheet,
                mMockBottomSheetController,
                /* isContextualSearchOpened= */ () -> false,
                mMockBackPressManager,
                mMockEdgeToEdgeControllerSupplier,
                mMockSoftKeyboardDelegate);
    }

    @Test
    public void testIsAccessoryRequestedSupplierUpdatesCorrectly() {
        addBrowserTab(mMediator, 1111, null);

        // Initial state: both keyboard and SHOW_WHEN_VISIBLE are false
        assertFalse(mController.getIsAccessoryRequestedSupplier().get());

        // 1. Set SHOW_WHEN_VISIBLE = true, but keyboard is still closed
        mModel.set(SHOW_WHEN_VISIBLE, true);
        assertFalse(mController.getIsAccessoryRequestedSupplier().get());

        // 2. Open the keyboard: supplier must become true!
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        when(mMockKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(true);
        simulateLayoutSizeChange(
                2.f, 180, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        assertTrue(mController.getIsAccessoryRequestedSupplier().get());

        // 3. Close the keyboard: supplier must become false!
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        when(mMockKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);
        simulateLayoutSizeChange(
                2.f, 180, 128, /* keyboardShown= */ false, VirtualKeyboardMode.RESIZES_VISUAL);
        assertFalse(mController.getIsAccessoryRequestedSupplier().get());

        // 4. Set SHOW_WHEN_VISIBLE = false while keyboard is closed: remains false
        mModel.set(SHOW_WHEN_VISIBLE, false);
        assertFalse(mController.getIsAccessoryRequestedSupplier().get());
    }

    @Test
    public void testCreatesValidSubComponents() {
        assertThat(mController, is(notNullValue()));
        assertThat(mMediator, is(notNullValue()));
        assertThat(mCache, is(notNullValue()));
    }

    @Test
    public void testDestroyClearsActionConfirmationDialog() {
        assertThat(mMediator.getActionConfirmationDialogForTesting(), is(notNullValue()));

        mController.destroy();

        assertThat(mMediator.getActionConfirmationDialogForTesting(), is(nullValue()));
    }

    @Test
    public void testShowAutofillAiSuggestionDetailsDeclines() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        Runnable confirmedCallback = mock(Runnable.class);
        Runnable declinedCallback = mock(Runnable.class);

        mController.showAutofillAiSuggestionDetails(
                "Remove this info?",
                "Your info was suggested by Gemini.",
                "Remove",
                "Got it",
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation")),
                confirmedCallback,
                declinedCallback);

        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogParams> paramsCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogParams.class);
        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogHandler> handlerCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogHandler.class);

        verify(mockDialog).show(paramsCaptor.capture(), handlerCaptor.capture());

        // Clicking positive button (Got it) should trigger declinedCallback
        handlerCaptor
                .getValue()
                .onDialogInteracted(
                        mock(ActionConfirmationDialog.DismissHandler.class),
                        ButtonClickResult.POSITIVE,
                        /* stopShowing= */ false);
        verify(declinedCallback).run();
        verify(confirmedCallback, never()).run();
    }

    @Test
    public void testShowAutofillAiSuggestionDetailsConfirms() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        Runnable confirmedCallback = mock(Runnable.class);
        Runnable declinedCallback = mock(Runnable.class);

        mController.showAutofillAiSuggestionDetails(
                "Remove this info?",
                "Your info was suggested by Gemini.",
                "Remove",
                "Got it",
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation")),
                confirmedCallback,
                declinedCallback);

        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogParams> paramsCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogParams.class);
        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogHandler> handlerCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogHandler.class);

        verify(mockDialog).show(paramsCaptor.capture(), handlerCaptor.capture());

        // Clicking negative button (Remove) should trigger confirmedCallback
        handlerCaptor
                .getValue()
                .onDialogInteracted(
                        mock(ActionConfirmationDialog.DismissHandler.class),
                        ButtonClickResult.NEGATIVE,
                        /* stopShowing= */ false);
        verify(confirmedCallback).run();
        verify(declinedCallback, never()).run();
    }

    @Test
    public void testFormatAutofillAiSuppressionMessage_WithSources() {
        SettingsNavigation mockSettingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(mockSettingsNavigation);

        String rawBody =
                "From Gemini and connected apps · <src_link>View sources</src_link>\n\n"
                        + "You can remove this suggestion from Chrome. Your original source won't"
                        + " be deleted. <manage_link>Manage enhanced autofill</manage_link>";
        List<AutofillAiSourceAttributionInfo> sources =
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com"),
                                "Flight Confirmation"));
        CharSequence formatted =
                mMediator.formatAutofillAiSuppressionMessage(rawBody, sources, "Passport details");

        assertTrue(formatted instanceof Spanned);
        Spanned spanned = (Spanned) formatted;
        ClickableSpan[] spans = spanned.getSpans(0, spanned.length(), ClickableSpan.class);
        assertEquals(2, spans.length);

        String plainText = spanned.toString();

        // Verify span 1 ("View sources")
        int sourcesStart = plainText.indexOf("View sources");
        int sourcesEnd = sourcesStart + "View sources".length();
        assertEquals(sourcesStart, spanned.getSpanStart(spans[0]));
        assertEquals(sourcesEnd, spanned.getSpanEnd(spans[0]));

        // Verify span 2 ("Manage enhanced autofill")
        int settingsStart = plainText.indexOf("Manage enhanced autofill");
        int settingsEnd = settingsStart + "Manage enhanced autofill".length();
        assertEquals(settingsStart, spanned.getSpanStart(spans[1]));
        assertEquals(settingsEnd, spanned.getSpanEnd(spans[1]));

        // Trigger settings click
        spans[1].onClick(null);
        verify(mockSettingsNavigation).startSettings(eq(mActivity), any(), any(), eq(true));

        when(mMockBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        // Trigger attribution click
        spans[0].onClick(null);

        // Trigger attribution click a second time while active and verify debounce
        spans[0].onClick(null);
        verify(mMockBottomSheetController, times(1))
                .requestShowContentWithResult(argThat(isAttributionSheet()), eq(true));
    }

    @Test
    public void testDestroy_DestroysActiveSourceAttributionCoordinator() {
        String rawBody = "Suggested by Gemini · <src_link>View sources</src_link>";
        List<AutofillAiSourceAttributionInfo> sources =
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation"));
        CharSequence formatted = mMediator.formatAutofillAiSuppressionMessage(rawBody, sources, "");
        Spanned spanned = (Spanned) formatted;
        ClickableSpan[] spans = spanned.getSpans(0, spanned.length(), ClickableSpan.class);
        assertEquals(1, spans.length);

        when(mMockBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        spans[0].onClick(null);

        mMediator.destroy();
        verify(mMockBottomSheetController)
                .hideContent(argThat(isAttributionSheet()), eq(false), eq(StateChangeReason.NONE));
    }

    @Test
    public void testPause_DestroysActiveSourceAttributionCoordinatorAndReleasesDebounce() {
        String rawBody = "Suggested by Gemini · <src_link>View sources</src_link>";
        List<AutofillAiSourceAttributionInfo> sources =
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation"));
        CharSequence formatted = mMediator.formatAutofillAiSuppressionMessage(rawBody, sources, "");
        Spanned spanned = (Spanned) formatted;
        ClickableSpan[] spans = spanned.getSpans(0, spanned.length(), ClickableSpan.class);
        assertEquals(1, spans.length);

        when(mMockBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        spans[0].onClick(null);

        mMediator.pause();
        verify(mMockBottomSheetController)
                .hideContent(argThat(isAttributionSheet()), eq(false), eq(StateChangeReason.NONE));

        // Debounce guard should be released, allowing sheet to open again.
        spans[0].onClick(null);
        verify(mMockBottomSheetController, times(2))
                .requestShowContentWithResult(argThat(isAttributionSheet()), eq(true));
    }

    @Test
    public void testShowAutofillAiSourceAttribution_requestsShowContent() {
        List<AutofillAiSourceAttributionInfo> sources =
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation"));
        when(mMockBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        mMediator.showAutofillAiSourceAttribution(sources, "Remove passport?");
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(argThat(isAttributionSheet()), eq(true));
    }

    private static ArgumentMatcher<BottomSheetContent> isAttributionSheet() {
        return content ->
                content != null
                        && content.getSheetFullHeightAccessibilityStringId()
                                == org.chromium.chrome.browser.autofill.R.string
                                        .autofill_ai_attribution_sheet_accessibility_title;
    }

    @Test
    public void testFormatAutofillAiSuppressionMessage_MalformedTagsFallbackStripsLinkTags() {
        // Overlapping or nested tags causing SpanApplier to throw IllegalArgumentException
        String malformedBody =
                "Suggested by Gemini · <src_link><manage_link>View"
                        + " sources</src_link></manage_link>\n\n"
                        + "You can remove this suggestion. Manage";
        List<AutofillAiSourceAttributionInfo> sources =
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com"),
                                "Flight Confirmation"));
        CharSequence formatted =
                mMediator.formatAutofillAiSuppressionMessage(malformedBody, sources, "");

        String plainText = formatted.toString();
        assertFalse(plainText.contains("<src_link>"));
        assertFalse(plainText.contains("</src_link>"));
        assertFalse(plainText.contains("<manage_link>"));
        assertFalse(plainText.contains("</manage_link>"));
        assertTrue(plainText.contains("View sources"));
        assertTrue(plainText.contains("Manage"));
    }

    @Test
    public void testDestroyDismissesActiveConfirmationDialog() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        ActionConfirmationDialog.DismissHandler mockDismissHandler =
                mock(ActionConfirmationDialog.DismissHandler.class);
        when(mockDialog.show(any(), any())).thenReturn(mockDismissHandler);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        mController.showAutofillAiSuggestionDetails(
                "Title",
                "Body",
                "Remove",
                "Got it",
                List.of(
                        new AutofillAiSourceAttributionInfo(
                                SourceType.GMAIL,
                                new GURL("https://mail.google.com/"),
                                "Flight Confirmation")),
                () -> {},
                () -> {});
        verify(mockDialog).show(any(), any());

        mMediator.destroy();
        verify(mockDismissHandler).dismiss(DialogDismissalCause.UNKNOWN);
    }

    @Test
    public void testAddingNewTabIsAddedToAccessoryAndSheet() {
        // Clear any calls that happened during initialization:
        reset(mMockKeyboardAccessory);
        reset(mMockAccessorySheet);

        // Create a new tab with a passwords tab:
        addBrowserTab(mMediator, 1111, null);

        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());

        // Now check the how many tabs were sent to the sub components:
        ArgumentCaptor<KeyboardAccessoryData.Tab[]> barTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        ArgumentCaptor<KeyboardAccessoryData.Tab[]> sheetTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        verify(mMockKeyboardAccessory, times(2)).setTabs(barTabCaptor.capture());
        verify(mMockAccessorySheet, times(2)).setTabs(sheetTabCaptor.capture());

        // Initial empty state:
        assertThat(barTabCaptor.getAllValues().get(0).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(0).length, is(0));

        // When creating the password sheet:
        assertThat(barTabCaptor.getAllValues().get(1).length, is(1));
        assertThat(sheetTabCaptor.getAllValues().get(1).length, is(1));
    }

    @Test
    public void testAddingBrowserTabsCreatesValidAccessoryState() {
        // Emulate adding a browser tab. Expect the model to have another entry.
        Tab firstTab = addBrowserTab(mMediator, 1111, null);
        ManualFillingState firstState = mCache.getStateFor(firstTab);
        assertThat(firstState, notNullValue());

        // Emulate adding a second browser tab. Expect the model to have another entry.
        Tab secondTab = addBrowserTab(mMediator, 2222, firstTab);
        ManualFillingState secondState = mCache.getStateFor(secondTab);
        assertThat(secondState, notNullValue());

        assertThat(firstState, not(equalTo(secondState)));
    }

    @Test
    public void testPasswordItemsPersistAfterSwitchingBrowserTabs() {
        SheetProviderHelper firstTabHelper = new SheetProviderHelper();
        SheetProviderHelper secondTabHelper = new SheetProviderHelper();
        UpdateAccessorySheetDelegate firstSheetUpdater = mock(UpdateAccessorySheetDelegate.class);
        UpdateAccessorySheetDelegate secondSheetUpdater = mock(UpdateAccessorySheetDelegate.class);

        // Simulate opening a new tab which automatically triggers the registration:
        Tab firstTab = addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents,
                AccessoryTabType.PASSWORDS,
                firstTabHelper.getSheetDataProvider());
        mController.registerSheetUpdateDelegate(mLastMockWebContents, firstSheetUpdater);
        getStateForBrowserTab()
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(firstTabHelper::record);
        firstTabHelper.providePasswordSheet("FirstPassword");
        assertThat(firstTabHelper.getFirstRecordedPassword(), is("FirstPassword"));

        // Simulate creating a second tab:
        Tab secondTab = addBrowserTab(mMediator, 2222, firstTab);
        mController.registerSheetDataProvider(
                mLastMockWebContents,
                AccessoryTabType.PASSWORDS,
                secondTabHelper.getSheetDataProvider());
        mController.registerSheetUpdateDelegate(mLastMockWebContents, secondSheetUpdater);
        getStateForBrowserTab()
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(secondTabHelper::record);
        secondTabHelper.providePasswordSheet("SecondPassword");
        assertThat(secondTabHelper.getFirstRecordedPassword(), is("SecondPassword"));

        // Simulate switching back to the first tab:
        switchBrowserTab(mMediator, /* from= */ secondTab, /* to= */ firstTab);
        // Wiring affects the same sheet only and is triggered after switching
        verify(firstSheetUpdater).requestSheet(AccessoryTabType.PASSWORDS);
        firstTabHelper.providePasswordSheet("FirstPassword");
        assertThat(firstTabHelper.getFirstRecordedPassword(), is("FirstPassword"));

        // And back to the second:
        switchBrowserTab(mMediator, /* from= */ firstTab, /* to= */ secondTab);
        // Wiring affects the same sheet only and is triggered after switching
        verify(secondSheetUpdater).requestSheet(AccessoryTabType.PASSWORDS);
        secondTabHelper.providePasswordSheet("SecondPassword");
        assertThat(secondTabHelper.getFirstRecordedPassword(), is("SecondPassword"));
    }

    @Test
    public void testKeyboardAccessoryActionsPersistAfterSwitchingBrowserTabs() {
        SheetProviderHelper firstTabHelper = new SheetProviderHelper();
        SheetProviderHelper secondTabHelper = new SheetProviderHelper();

        // Simulate opening a new tab which automatically triggers the registration:
        Tab firstTab = addBrowserTab(mMediator, 1111, null);
        mController.registerActionProvider(
                mLastMockWebContents, firstTabHelper.getActionListProvider());
        getStateForBrowserTab().getActionsProvider().addObserver(firstTabHelper::record);
        firstTabHelper.provideAction(AccessoryAction.GENERATE_PASSWORD_AUTOMATIC);
        assertThat(
                firstTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.GENERATE_PASSWORD_AUTOMATIC));

        // Simulate creating a second tab:
        Tab secondTab = addBrowserTab(mMediator, 2222, firstTab);
        mController.registerActionProvider(
                mLastMockWebContents, secondTabHelper.getActionListProvider());
        getStateForBrowserTab().getActionsProvider().addObserver(secondTabHelper::record);
        secondTabHelper.provideActions(new Action[0]);
        assertThat(secondTabHelper.getRecordedActions().size(), is(0));

        // Simulate switching back to the first tab:
        switchBrowserTab(mMediator, /* from= */ secondTab, /* to= */ firstTab);
        assertThat(
                firstTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.GENERATE_PASSWORD_AUTOMATIC));

        // And back to the second:
        switchBrowserTab(mMediator, /* from= */ firstTab, /* to= */ secondTab);
        assertThat(secondTabHelper.getRecordedActions().size(), is(0));
    }

    @Test
    public void testPasswordTabRestoredWhenSwitchingBrowserTabs() {
        // Clear any calls that happened during initialization:
        reset(mMockKeyboardAccessory);
        reset(mMockAccessorySheet);

        // Create a new tab:
        Tab firstTab = addBrowserTab(mMediator, 1111, null);

        // Create a new passwords tab:
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());

        // Simulate creating a second tab without any tabs:
        Tab secondTab = addBrowserTab(mMediator, 2222, firstTab);

        // Simulate switching back to the first tab:
        switchBrowserTab(mMediator, /* from= */ secondTab, /* to= */ firstTab);

        // And back to the second:
        switchBrowserTab(mMediator, /* from= */ firstTab, /* to= */ secondTab);

        ArgumentCaptor<KeyboardAccessoryData.Tab[]> barTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        ArgumentCaptor<KeyboardAccessoryData.Tab[]> sheetTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        verify(mMockKeyboardAccessory, times(5)).setTabs(barTabCaptor.capture());
        verify(mMockAccessorySheet, times(5)).setTabs(sheetTabCaptor.capture());

        // Initial empty state:
        assertThat(barTabCaptor.getAllValues().get(0).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(0).length, is(0));

        // When creating the password sheet in 1st tab:
        assertThat(barTabCaptor.getAllValues().get(1).length, is(1));
        assertThat(sheetTabCaptor.getAllValues().get(1).length, is(1));

        // When switching to empty 2nd tab:
        assertThat(barTabCaptor.getAllValues().get(2).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(2).length, is(0));

        // When switching back to 1st tab with password sheet:
        assertThat(barTabCaptor.getAllValues().get(3).length, is(1));
        assertThat(sheetTabCaptor.getAllValues().get(3).length, is(1));

        // When switching back to empty 2nd tab:
        assertThat(barTabCaptor.getAllValues().get(4).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(4).length, is(0));
    }

    @Test
    public void testPasswordTabRestoredWhenClosingTabIsUndone() {
        // Clear any calls that happened during initialization:
        reset(mMockKeyboardAccessory);
        reset(mMockAccessorySheet);

        // Create a new tab with a passwords tab:
        Tab tab = addBrowserTab(mMediator, 1111, null);

        // Create a new passwords tab:
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());

        // Simulate closing the tab (uncommitted):
        mMediator
                .getTabModelObserverForTesting()
                .willCloseTabs(List.of(tab), /* isAllTabs= */ false, /* allowUndo= */ true);
        mMediator.getTabObserverForTesting().onHidden(tab, TabHidingType.CHANGED_TABS);
        getStateForBrowserTab()
                .getWebContentsObserverForTesting()
                .onVisibilityChanged(Visibility.HIDDEN);
        // The state should be kept if the closure wasn't committed.
        assertThat(getStateForBrowserTab().getTabs().length, is(1));
        mLastMockWebContents = null;

        // Simulate undo closing the tab and selecting it:
        mMediator.getTabModelObserverForTesting().tabClosureUndone(tab);
        switchBrowserTab(mMediator, null, tab);

        // Simulate closing the tab and committing to it (i.e. wait out undo message):
        WebContents oldWebContents = mLastMockWebContents;
        closeBrowserTab(mMediator, tab);
        // The state should be cleaned up, now that it was committed.
        assertThat(
                mMediator.getStateCacheForTesting().getStateFor(oldWebContents).getTabs().length,
                is(0));

        ArgumentCaptor<KeyboardAccessoryData.Tab[]> barTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        ArgumentCaptor<KeyboardAccessoryData.Tab[]> sheetTabCaptor =
                ArgumentCaptor.forClass(KeyboardAccessoryData.Tab[].class);
        verify(mMockKeyboardAccessory, times(4)).setTabs(barTabCaptor.capture());
        verify(mMockAccessorySheet, times(4)).setTabs(sheetTabCaptor.capture());

        // Initial empty state:
        assertThat(barTabCaptor.getAllValues().get(0).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(0).length, is(0));

        // When creating the password sheet:
        assertThat(barTabCaptor.getAllValues().get(1).length, is(1));
        assertThat(sheetTabCaptor.getAllValues().get(1).length, is(1));

        // When restoring the tab:
        assertThat(barTabCaptor.getAllValues().get(2).length, is(1));
        assertThat(sheetTabCaptor.getAllValues().get(2).length, is(1));

        // When committing to close the tab:
        assertThat(barTabCaptor.getAllValues().get(3).length, is(0));
        assertThat(sheetTabCaptor.getAllValues().get(3).length, is(0));
    }

    @Test
    public void testTreatNeverProvidedActionsAsEmptyActionList() {
        SheetProviderHelper firstTabHelper = new SheetProviderHelper();
        SheetProviderHelper secondTabHelper = new SheetProviderHelper();

        // Open a tab.
        Tab tab = addBrowserTab(mMediator, 1111, null);
        // Add an action provider that never provides any actions.
        mController.registerActionProvider(
                mLastMockWebContents, new Provider<>(GENERATE_PASSWORD_AUTOMATIC));
        getStateForBrowserTab().getActionsProvider().addObserver(firstTabHelper::record);

        // Create a new tab with an action:
        Tab secondTab = addBrowserTab(mMediator, 1111, tab);
        mController.registerActionProvider(
                mLastMockWebContents, secondTabHelper.getActionListProvider());
        getStateForBrowserTab().getActionsProvider().addObserver(secondTabHelper::record);
        secondTabHelper.provideAction(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY);
        assertThat(
                secondTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY));

        // Switching back should notify the accessory about the still empty state of the accessory.
        switchBrowserTab(mMediator, secondTab, tab);
        assertThat(firstTabHelper.hasRecordedActions(), is(true));
        assertThat(firstTabHelper.getRecordedActions().size(), is(0));
    }

    @Test
    public void testUpdatesInactiveAccessory() {
        SheetProviderHelper delayedTabHelper = new SheetProviderHelper();
        SheetProviderHelper secondTabHelper = new SheetProviderHelper();

        // Open a tab.
        Tab delayedTab = addBrowserTab(mMediator, 1111, null);
        // Add an action provider that hasn't provided actions yet.
        mController.registerActionProvider(
                mLastMockWebContents, delayedTabHelper.getActionListProvider());
        getStateForBrowserTab().getActionsProvider().addObserver(delayedTabHelper::record);
        assertThat(delayedTabHelper.hasRecordedActions(), is(false));

        // Create and switch to a new tab:
        Tab secondTab = addBrowserTab(mMediator, 2222, delayedTab);
        mController.registerActionProvider(
                mLastMockWebContents, secondTabHelper.getActionListProvider());
        getStateForBrowserTab().getActionsProvider().addObserver(secondTabHelper::record);

        // And provide data to the active browser tab.
        secondTabHelper.provideAction(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY);
        // Now, have the delayed provider provide data for the backgrounded browser tab.
        delayedTabHelper.provideAction(AccessoryAction.GENERATE_PASSWORD_AUTOMATIC);

        // The current tab should not be influenced by the delayed provider.
        assertThat(secondTabHelper.getRecordedActions().size(), is(1));
        assertThat(
                secondTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY));

        // Switching tabs back should only show the action that was received in the background.
        switchBrowserTab(mMediator, secondTab, delayedTab);
        assertThat(delayedTabHelper.getRecordedActions().size(), is(1));
        assertThat(
                delayedTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.GENERATE_PASSWORD_AUTOMATIC));
    }

    @Test
    public void testDestroyingTabCleansModelForThisTab() {
        // Clear any calls that happened during initialization:
        reset(mMockKeyboardAccessory);
        reset(mMockAccessorySheet);
        SheetProviderHelper firstTabHelper = new SheetProviderHelper();
        SheetProviderHelper secondTabHelper = new SheetProviderHelper();
        UpdateAccessorySheetDelegate secondSheetUpdater = mock(UpdateAccessorySheetDelegate.class);

        // Simulate opening a new tab:
        Tab firstTab = addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents,
                AccessoryTabType.PASSWORDS,
                firstTabHelper.getSheetDataProvider());
        mController.registerActionProvider(
                mLastMockWebContents, firstTabHelper.getActionListProvider());
        getStateForBrowserTab()
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(firstTabHelper::record);
        getStateForBrowserTab().getActionsProvider().addObserver(firstTabHelper::record);
        firstTabHelper.providePasswordSheet("FirstPassword");
        firstTabHelper.provideAction(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY);

        // Create and switch to a new tab: (because destruction shouldn't rely on tab to be active)
        Tab secondTab = addBrowserTab(mMediator, 2222, firstTab);
        mController.registerSheetDataProvider(
                mLastMockWebContents,
                AccessoryTabType.PASSWORDS,
                secondTabHelper.getSheetDataProvider());
        mController.registerSheetUpdateDelegate(mLastMockWebContents, secondSheetUpdater);
        mController.registerActionProvider(
                mLastMockWebContents, secondTabHelper.getActionListProvider());
        getStateForBrowserTab()
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(secondTabHelper::record);
        getStateForBrowserTab().getActionsProvider().addObserver(secondTabHelper::record);
        secondTabHelper.providePasswordSheet("SecondPassword");
        secondTabHelper.provideAction(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY);

        // The newly created tab should be valid.
        assertThat(secondTabHelper.getFirstRecordedPassword(), is("SecondPassword"));
        assertThat(
                secondTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY));

        // Request destruction of the first Tab:
        mMediator.getTabObserverForTesting().onDestroyed(firstTab);

        // The current tab should not be influenced by the destruction...
        // Wiring affects the same sheet only and is triggered after switching
        verify(secondSheetUpdater).requestSheet(AccessoryTabType.PASSWORDS);
        secondTabHelper.providePasswordSheet("SecondPassword");
        assertThat(secondTabHelper.getFirstRecordedPassword(), is("SecondPassword"));
        assertThat(
                secondTabHelper.getFirstRecordedAction().getActionType(),
                is(AccessoryAction.CREDMAN_CONDITIONAL_UI_REENTRY));
        assertThat(getStateForBrowserTab(), is(mCache.getStateFor(secondTab)));
        // ... but the other tab's data should be gone.
        assertThat(mCache.getStateFor(firstTab).getActionsProvider(), nullValue());
        assertThat(mCache.getStateFor(firstTab).getTabs().length, is(0));
    }

    @Test
    public void testDisplaysAccessoryOnlyWhenSpaceIsSufficient() {
        reset(mMockKeyboardAccessory);

        addBrowserTab(mMediator, 1234, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mKeyboardInsetSupplier.set(sKeyboardHeightDp * /* density= */ 2);
        when(mMockSoftKeyboardDelegate.calculateSoftKeyboardHeight(any()))
                .thenReturn(sKeyboardHeightDp * /* density= */ 2);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Show the accessory bar for the default dimensions (300x128@2.f).
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        verify(mMockKeyboardAccessory).show();

        // The accessory is shown and the content area plus bar size don't exceed the threshold.
        simulateLayoutSizeChange(
                2.f, 180, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);

        verify(mMockKeyboardAccessory, never()).dismiss();
    }

    @Test
    public void testDisplaysAccessoryOnlyWhenSpaceIsSufficient_KeyboardResizesContent() {
        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        reset(mMockKeyboardAccessory);

        addBrowserTab(mMediator, 1234, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mKeyboardInsetSupplier.set(sKeyboardHeightDp * /* density= */ 2);
        when(mMockSoftKeyboardDelegate.calculateSoftKeyboardHeight(any()))
                .thenReturn(sKeyboardHeightDp * /* density= */ 2);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Show the accessory bar for the default dimensions (300x128@2.f).
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        verify(mMockKeyboardAccessory).show();

        // The accessory is shown and the content area plus bar size don't exceed the threshold.
        simulateLayoutSizeChange(
                2.f, 180, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_CONTENT);

        verify(mMockKeyboardAccessory, never()).dismiss();
    }

    @Test
    public void testHidesAccessoryAfterRotation() {
        reset(mMockKeyboardAccessory);
        setContentAreaDimensions(2.f, 180, 320);
        addBrowserTab(mMediator, 1234, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        setContentAreaDimensions(2.f, 180, 220);
        mMediator.onLayoutChange(mContentView, 0, 0, 540, 360, 0, 0, 640, 360);
        verify(mMockKeyboardAccessory).show();
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));

        // Rotating the screen causes a relayout:
        setContentAreaDimensions(2.f, 320, 128, Surface.ROTATION_90);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        mMediator.onLayoutChange(mContentView, 0, 0, 160, 640, 0, 0, 540, 360);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
    }

    @Test
    public void testDisplaysAccessoryOnlyWhenVerticalSpaceIsSufficient() {
        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        reset(mMockKeyboardAccessory);
        addBrowserTab(mMediator, 1234, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mKeyboardInsetSupplier.set(sKeyboardHeightDp * /* density= */ 2);
        when(mMockSoftKeyboardDelegate.calculateSoftKeyboardHeight(any()))
                .thenReturn(sKeyboardHeightDp * /* density= */ 2);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Show the accessory bar for the dimensions exactly at the threshold: 300x128@2.f.
        simulateLayoutSizeChange(
                2.0f, 300, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_CONTENT);
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));
        verify(mMockKeyboardAccessory).show();

        // The height is now reduced by the 48dp high accessory -- it should remain visible.
        simulateLayoutSizeChange(
                2.0f, 300, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_CONTENT);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));

        // Use a height that is too small but with a valid width (e.g. resized multi-window window).
        simulateLayoutSizeChange(
                2.0f, 300, 127, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_CONTENT);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));

        // Also test in RESIZES_VISUAL mode where the keyboard and accessory won't resize the
        // WebContents.
        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_VISUAL);
        simulateLayoutSizeChange(
                2.0f, 300, 127, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));

        simulateLayoutSizeChange(
                2.0f, 300, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));
    }

    @Test
    public void testDisplaysAccessoryOnlyWhenHorizontalSpaceIsSufficient() {
        reset(mMockKeyboardAccessory);

        addBrowserTab(mMediator, 1234, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Show the accessory bar for the dimensions exactly at the threshold: 180x128@2.f.
        simulateLayoutSizeChange(
                2.0f, 180, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));

        // Use a width that is too small but with a valid height (e.g. resized multi-window window).
        simulateLayoutSizeChange(
                2.0f, 179, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
    }

    /**
     * This tests the case where an accessory sheet is showing instead of a keyboard. The screen is
     * rotated so that the amount of vertical space shrinks below the minimum allowed. Confirm that
     * the accessory sheet's height is shrunken.
     */
    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testRestrictsSheetSizeIfVerticalSpaceChanges() {
        final int density = 2;
        final int accessorySheetHeightDp = 100; // The height of a large keyboard.
        final int minimumVisibleHeightDp = 128; // This is a constant from ManualFillingMediator.
        final int initialWidthDp = 200;
        final int initialHeightDp = 300;

        addBrowserTab(mMediator, 1234, null);

        // Resize the screen to 200x300@2.f.
        simulateLayoutSizeChange(
                density,
                initialWidthDp,
                initialHeightDp,
                /* keyboardShown= */ false,
                VirtualKeyboardMode.RESIZES_VISUAL);

        // Now simulate showing the accessory sheet.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockAccessorySheet.getHeight()).thenReturn(accessorySheetHeightDp * density);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockAccessorySheet.isShown()).thenReturn(true);
        when(mMockAccessorySheet.getHeight()).thenReturn(accessorySheetHeightDp * density);

        // Set layout as if it was rotated: 300x200@2f. The sheet does not inset WebContents since
        // we're in the default RESIZES_VISUAL VirtualKeyboardMode. Even though contentsHeightDp >
        // minimumVisibleHeightDp, test that the visible area is correctly deduced to be 200 - 100 <
        // minimumVisibleHeightDp so the sheet should be restricted in height.
        assertEquals(
                accessorySheetHeightDp * density, (int) mController.getBottomInsetSupplier().get());
        simulateLayoutSizeChange(
                density,
                initialHeightDp,
                initialWidthDp,
                /* keyboardShown= */ false,
                VirtualKeyboardMode.RESIZES_VISUAL);
        assertEquals(initialWidthDp, mLastMockWebContents.getHeight());

        // 200 - 128 = 72
        int expectedSheetHeightDp = initialWidthDp - minimumVisibleHeightDp;
        verify(mMockAccessorySheet).setHeight(density * expectedSheetHeightDp);
    }

    /**
     * This tests the case where an accessory sheet is showing instead of a keyboard. The screen is
     * rotated so that the amount of vertical space shrinks below the minimum allowed. Confirm that
     * the accessory sheet's height is shrunken.
     *
     * <p>This is the same test as above but with the keyboard in RESIZES_CONTENT mode, so that the
     * WebContents height is insetted by the keyboard and its accessories.
     */
    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testRestrictsSheetSizeIfVerticalSpaceChangesWithResizesContent() {
        final int density = 2;
        final int accessorySheetHeightDp = 100; // The height of a large keyboard.
        final int minimumVisibleHeightDp = 128; // This is a constant from ManualFillingMediator.
        final int initialWidthDp = 200;
        final int initialHeightDp = 300;

        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        addBrowserTab(mMediator, 1234, null);
        // Resize the screen to 200x300@2.f.
        simulateLayoutSizeChange(
                density,
                initialWidthDp,
                initialHeightDp,
                /* keyboardShown= */ false,
                VirtualKeyboardMode.RESIZES_CONTENT);

        // Now simulate showing the accessory sheet.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockAccessorySheet.getHeight()).thenReturn(accessorySheetHeightDp * density);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockAccessorySheet.isShown()).thenReturn(true);
        when(mMockAccessorySheet.getHeight()).thenReturn(accessorySheetHeightDp * density);

        // Set layout as if it was rotated: 300x200@2f. Since we're in RESIZES_CONTENT mode, the
        // sheet will cause a resize to the web contents.  WebContents.getHeight <
        // minimumVisibleHeightDp so the sheet should be restricted in height.
        assertEquals(
                accessorySheetHeightDp * density, (int) mController.getBottomInsetSupplier().get());
        simulateLayoutSizeChange(
                density,
                initialHeightDp,
                initialWidthDp,
                /* keyboardShown= */ false,
                VirtualKeyboardMode.RESIZES_CONTENT);
        assertEquals(initialWidthDp - accessorySheetHeightDp, mLastMockWebContents.getHeight());

        // 200 - 128 = 72
        int expectedSheetHeightDp = initialWidthDp - minimumVisibleHeightDp;
        verify(mMockAccessorySheet).setHeight(density * expectedSheetHeightDp);
    }

    @Test
    public void testAdjustsOffsetAndHeightForFullscreen() {
        final int density = 2;
        // Turn off E2E mode
        mMockEdgeToEdgeControllerSupplier.set(null);

        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        Tab tab = addBrowserTab(mMediator, 1234, null);

        // Now simulate showing the accessory bar.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mModel.set(KEYBOARD_EXTENSION_STATE, EXTENDING_KEYBOARD);

        // Ensure it's bottom-aligned and insetting the page with its height.
        assertEquals(
                sAccessoryHeightDp * density, (int) mController.getBottomInsetSupplier().get());
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertTrue(style.isDocked());
        assertEquals(0, style.getMaxWidth());
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Simulate entering fullscreen mode which makes the keyboard overlaying.
        mFullscreenObserverCaptor
                .getValue()
                .onEnterFullscreen(tab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        // Ensure it's not insetting the page.
        assertEquals(0, (int) mController.getBottomInsetSupplier().get());
    }

    @Test
    public void testAdjustsOffsetAndHeightForFullscreenOnE2EMode() {
        final int density = 2;

        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        Tab tab = addBrowserTab(mMediator, 1234, null);

        // Now simulate showing the accessory bar.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);

        mModel.set(SHOW_WHEN_VISIBLE, true);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mModel.set(KEYBOARD_EXTENSION_STATE, EXTENDING_KEYBOARD);

        // Ensure it's bottom-aligned and insetting the page with its height.
        assertEquals(
                sAccessoryHeightDp * density, (int) mController.getBottomInsetSupplier().get());
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertTrue(style.isDocked());
        assertEquals(0, style.getMaxWidth());
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Simulate entering fullscreen mode. In E2E mode the accessory keeps insetting the page
        // instead of switching to overlay, so the bottom inset stays at the accessory height.
        mFullscreenObserverCaptor
                .getValue()
                .onEnterFullscreen(tab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        assertEquals(
                sAccessoryHeightDp * density, (int) mController.getBottomInsetSupplier().get());
    }

    @Test
    public void testAdjustsOffsetAndHeightForFullscreenWithEdgeToEdgeStateProvider() {
        final int density = 2;
        mMockEdgeToEdgeControllerSupplier.set(null);
        EdgeToEdgeStateProvider edgeToEdgeStateProvider =
                new EdgeToEdgeStateProvider(mActivity.getWindow());
        edgeToEdgeStateProvider.attach(mMockWindow);
        int edgeToEdgeToken = edgeToEdgeStateProvider.acquireEdgeToEdgeToken();

        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        Tab tab = addBrowserTab(mMediator, 1234, null);

        // Now simulate showing the accessory bar.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);

        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, EXTENDING_KEYBOARD);

        // Ensure it's bottom-aligned and insetting the page with its height.
        assertEquals(
                sAccessoryHeightDp * density, (int) mController.getBottomInsetSupplier().get());
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Simulate entering fullscreen mode where the keyboard still resizes the content because
        // edge-to-edge is active at the window level.
        mFullscreenObserverCaptor
                .getValue()
                .onEnterFullscreen(tab, new FullscreenOptions(false, false, INVALID_DISPLAY));

        // Ensure it's still insetting the page, matching EdgeToEdgeController-backed mode.
        assertEquals(
                sAccessoryHeightDp * density, (int) mController.getBottomInsetSupplier().get());

        edgeToEdgeStateProvider.releaseEdgeToEdgeToken(edgeToEdgeToken);
        edgeToEdgeStateProvider.detach();
    }

    @Test
    public void testAdjustsOffsetAndHeightExcludesSheetShadowHeight() {
        final int density = 2;
        final int accessorySheetHeightDp = 100; // The height of a large keyboard.
        final int initialWidthDp = 200;
        final int initialHeightDp = 300;
        final int shadowHeightDp = 8;
        when(mMockResources.getDimensionPixelSize(R.dimen.toolbar_shadow_height))
                .thenReturn(shadowHeightDp * density);

        addBrowserTab(mMediator, 1234, null);

        // Resize the screen to 200x300@2.f.
        simulateLayoutSizeChange(
                density,
                initialWidthDp,
                initialHeightDp,
                /* keyboardShown= */ false,
                VirtualKeyboardMode.RESIZES_VISUAL);

        // Now simulate showing the accessory sheet.
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockAccessorySheet.getHeight()).thenReturn(accessorySheetHeightDp * density);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);

        assertEquals(
                accessorySheetHeightDp * density - shadowHeightDp * density,
                (int) mController.getBottomInsetSupplier().get());
    }

    @Test
    public void testIsFillingViewShownReturnsTargetValueAheadOfComponentUpdate() {
        // After initialization with one tab, the accessory sheet is closed.
        addBrowserTab(mMediator, 1234, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);
        assertThat(mController.isFillingViewShown(null), is(false));

        // As soon as active tab and keyboard change, |isFillingViewShown| returns the expected
        // state - even if the sheet component wasn't updated yet.
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        assertThat(mController.isFillingViewShown(null), is(true));

        // The layout change impacts the component, but not the coordinator method.
        mMediator.onLayoutChange(null, 0, 0, 0, 0, 0, 0, 0, 0);
        assertThat(mController.isFillingViewShown(null), is(true));
    }

    @Test
    public void testTransitionToHiddenHidesEverything() {
        addBrowserTab(mMediator, 1111, null);
        // Make sure the model is in a non-HIDDEN state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        mCompositorViewHolder.layout(0, 0, 100, 100);

        // Set the model HIDDEN. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));

        verify(mMockAccessorySheet).hide();
        verify(mMockKeyboardAccessory).closeActiveTab();
        verify(mMockKeyboardAccessory).dismiss();
        assertTrue(mCompositorViewHolder.isLayoutRequested()); // Triggered as if it was a keyboard.
    }

    @Test
    public void testTransitionToExtendingShowsBarAndHidesSheet() {
        addBrowserTab(mMediator, 1111, null);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        // Make sure the model is in a non-EXTENDING_KEYBOARD state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        // Set the model EXTENDING_KEYBOARD. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, EXTENDING_KEYBOARD);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));

        verify(mMockAccessorySheet).hide();
        verify(mMockKeyboardAccessory).closeActiveTab();
        verify(mMockKeyboardAccessory).show();
    }

    @Test
    public void testTransitionToFloatingBarShowsBarAndHidesSheet() {
        addBrowserTab(mMediator, 1111, null);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        // Make sure the model is in a non-FLOATING_BAR state first.
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        mCompositorViewHolder.layout(0, 0, 100, 100);

        // Set the model FLOATING_BAR. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_BAR);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));

        verify(mMockSoftKeyboardDelegate, atLeastOnce()).showSoftKeyboard(any());
        verify(mMockAccessorySheet).hide();
        verify(mMockKeyboardAccessory).closeActiveTab();
        assertTrue(mCompositorViewHolder.isLayoutRequested()); // Triggered as if it was a keyboard.
        verify(mMockKeyboardAccessory).show();
    }

    @Test
    public void testTransitionToFloatingBarWithShouldExtendKeyboardFalse() {
        addBrowserTab(mMediator, 1111, null);
        mModel.set(SHOW_WHEN_VISIBLE, true);
        // Make sure the model is in a non-FLOATING_BAR state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Set the model FLOATING_BAR but not extend the keyboard with SHOULD_EXTEND_KEYBOARD
        mModel.set(SHOULD_EXTEND_KEYBOARD, false);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_BAR);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));

        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
        verify(mMockAccessorySheet).hide();
        verify(mMockKeyboardAccessory).closeActiveTab();
        verify(mMockKeyboardAccessory).show();
    }

    @Test
    public void testTransitionToFloatingSheetShowsSheet() {
        addBrowserTab(mMediator, 1111, null);
        // Make sure the model is in a non-FLOATING_SHEET state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Set the model FLOATING_SHEET. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_SHEET));

        verify(mMockSoftKeyboardDelegate).showSoftKeyboard(any());
        verify(mMockAccessorySheet).show();
        verify(mMockKeyboardAccessory, never()).show();
    }

    @Test
    public void testTransitionToReplacingShowsSheet() {
        addBrowserTab(mMediator, 1111, null);
        // Make sure the model is in a non-REPLACING_KEYBOARD state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Set the model REPLACING_KEYBOARD. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, REPLACING_KEYBOARD);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));

        verify(mMockAccessorySheet).show();
        verify(mMockKeyboardAccessory, never()).show();
    }

    @Test
    public void testTransitionToWaitingHidesKeyboardAndShowsSheet() {
        addBrowserTab(mMediator, 1111, null);
        // Make sure the model is in a non-REPLACING_KEYBOARD state first.
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        // Set the model REPLACING_KEYBOARD. This should update keyboard and subcomponents.
        mModel.set(KEYBOARD_EXTENSION_STATE, WAITING_TO_REPLACE);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(WAITING_TO_REPLACE));

        verify(mMockSoftKeyboardDelegate).hideSoftKeyboardOnly(any());
        verify(mMockAccessorySheet, never()).hide();
        verify(mMockKeyboardAccessory, never()).closeActiveTab();
        verify(mMockKeyboardAccessory, never()).show();
    }

    @Test
    public void testTransitionFromHiddenToExtendingByKeyboard() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mMediator.onLayoutChange(mContentView, 0, 0, 320, 90, 0, 0, 320, 180);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));
    }

    @Test
    public void testTransitionFromHiddenToExtendingByAvailableData() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));
    }

    @Test
    public void testTransitionFromHiddenToFloatingBarByAvailableData() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
    }

    @Test
    public void testTransitionFromFloatingBarToExtendingByKeyboard() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_BAR);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);

        // Simulate opening a keyboard:
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mMediator.onLayoutChange(mContentView, 0, 0, 320, 90, 0, 0, 320, 180);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));
    }

    @Test
    public void testTransitionFromFloatingBarToFloatingSheetByActivatingTab() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_BAR);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);

        // Simulate selecting a bottom sheet:
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        mMediator.onChangeAccessorySheet(0);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_SHEET));
    }

    @Test
    public void testTransitionFromFloatingSheetToFloatingBarByClosingSheet() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);

        // Simulate closing the bottom sheet:
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);
        mMediator.onCloseAccessorySheet();

        // This will cause a temporary floating sheet state which allows a nicer animation:
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
    }

    @Test
    public void testTransitionFromExtendingToReplacingKeyboardByActivatingSheet() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mModel.set(KEYBOARD_EXTENSION_STATE, EXTENDING_KEYBOARD);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);

        // Simulate selecting a bottom sheet:
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);
        mMediator.onChangeAccessorySheet(0);

        // Now the filling component waits for the keyboard to disappear before changing the stat:
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(WAITING_TO_REPLACE));
        // Layout changes but the keyboard is still there, so nothing happens:
        mMediator.onLayoutChange(mContentView, 0, 0, 320, 90, 0, 0, 320, 90);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(WAITING_TO_REPLACE));

        // The keyboard finally hides completely and the state changes to REPLACING.
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        mMediator.onLayoutChange(mContentView, 0, 0, 320, 90, 0, 0, 320, 180);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));
    }

    @Test
    public void testTransitionFromReplacingKeyboardToExtendingByClosingSheet() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, REPLACING_KEYBOARD);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        when(mMockKeyboardAccessory.isShown()).thenReturn(true);
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(true);

        // Simulate closing the bottom sheet:
        when(mMockKeyboardAccessory.hasActiveTab()).thenReturn(false);
        mMediator.onCloseAccessorySheet();

        // This will cause a temporary floating sheet state which allows a nicer animation:
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_SHEET));
        // This must trigger the keyboard to open, so the transition into EXTENDING can proceed.
        verify(mMockSoftKeyboardDelegate).showSoftKeyboard(any());

        // Simulate the keyboard opening:
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mMediator.onLayoutChange(mContentView, 0, 0, 320, 90, 0, 0, 320, 180);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));
    }

    @Test
    public void testScrollsPageUpAfterBarIsFullyShown() {
        mMediator.onBarFadeInAnimationEnd();
        verify(mLastMockWebContents).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testLargeFormAccessoryHiddenWithNoSuggestions() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ false);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        verify(mMockKeyboardAccessory, never()).setStyle(any());
        verify(mMockKeyboardAccessory, never()).setHasStickyLastItem(anyBoolean());
        verify(mMockKeyboardAccessory, never()).setAnimateSuggestionsFromTop(anyBoolean());
    }

    @Test
    public void testLargeFormAccessoryShownWithSuggestions() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        mController.setFieldBounds(
                new RectF(/* left= */ 10, /* top= */ 10, /* right= */ 20, /* bottom= */ 20));

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertFalse(style.isDocked());
        assertEquals(sDynamicPositioningMaxWidthPx, style.getMaxWidth());
        verify(mMockKeyboardAccessory).setHasStickyLastItem(false);
        verify(mMockKeyboardAccessory).setAnimateSuggestionsFromTop(true);
    }

    @Test
    public void testLargeFormSheetShownWithUndockedStyle() {
        DeviceInfo.setIsDesktopForTesting(true);
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        mModel.set(KEYBOARD_EXTENSION_STATE, REPLACING_KEYBOARD);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));

        verify(mMockAccessorySheet).show();
        verify(mMockAccessorySheet).setStyle(/* isDocked= */ false);
    }

    @Test
    public void testNonLargeFormSheetShownWithDockedStyle() {
        DeviceInfo.setIsDesktopForTesting(false);
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);

        mModel.set(KEYBOARD_EXTENSION_STATE, REPLACING_KEYBOARD);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));

        verify(mMockAccessorySheet).show();
        verify(mMockAccessorySheet).setStyle(/* isDocked= */ true);
    }

    @Test
    public void testLargeFormAccessoryWithDynamicPositioningPositionBelowField() {
        DeviceInfo.setIsDesktopForTesting(true);
        final int density = 2;
        final int paddingForNotch = 5;
        final int barHeight = 10;
        final int leftBound = 10;
        final int topBound = 20;
        final int rightBound = 30;
        final int bottomBound = 40;
        final int horizontalMargin = 20;

        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        simulateVisibleViewportSize(/* width= */ 1000, /* height= */ 1000);
        mController.setFieldBounds(new RectF(leftBound, topBound, rightBound, bottomBound));

        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_height))
                .thenReturn(barHeight);
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_notch_height))
                .thenReturn(paddingForNotch);
        when(mMockResources.getDimensionPixelSize(
                        R.dimen.keyboard_accessory_bar_dynamic_positioning_horizontal_margin))
                .thenReturn(horizontalMargin);

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        // Verify the accessory is shown as a floating bar with the correct style.
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertFalse(style.isDocked());
        assertEquals(sDynamicPositioningMaxWidthPx, style.getMaxWidth());
        assertEquals(KeyboardAccessoryStyle.NotchPosition.TOP, style.getNotchPosition());

        assertEquals(bottomBound * density, style.getVerticalOffset());
        assertEquals(leftBound * density + horizontalMargin, style.getHorizontalOffset());
    }

    @Test
    public void testLargeFormAccessoryWithDynamicPositioningPositionAboveField() {
        DeviceInfo.setIsDesktopForTesting(true);
        final int density = 2;
        final int paddingForNotch = 5;
        final int barHeight = 10;
        final int leftBound = 10;
        final int topBound = 20;
        final int rightBound = 30;
        final int bottomBound = 40;
        final int horizontalMargin = 20;

        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        simulateVisibleViewportSize(/* width= */ 1000, /* height= */ 90);
        mController.setFieldBounds(new RectF(leftBound, topBound, rightBound, bottomBound));

        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_height))
                .thenReturn(barHeight);
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_notch_height))
                .thenReturn(paddingForNotch);
        when(mMockResources.getDimensionPixelSize(
                        R.dimen.keyboard_accessory_bar_dynamic_positioning_horizontal_margin))
                .thenReturn(horizontalMargin);

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        // Verify the accessory is shown as a floating bar with the correct style.
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertFalse(style.isDocked());
        assertEquals(sDynamicPositioningMaxWidthPx, style.getMaxWidth());
        assertEquals(KeyboardAccessoryStyle.NotchPosition.BOTTOM, style.getNotchPosition());

        assertEquals(topBound * density - paddingForNotch - barHeight, style.getVerticalOffset());
        assertEquals(leftBound * density + horizontalMargin, style.getHorizontalOffset());
    }

    @Test
    public void testLargeFormAccessoryWithDynamicPositioningIncludesViewportOffsets() {
        DeviceInfo.setIsDesktopForTesting(true);
        final int density = 2;
        final int paddingForNotch = 5;
        final int barHeight = 10;
        final int leftBound = 10;
        final int topBound = 20;
        final int rightBound = 30;
        final int bottomBound = 40;
        final int horizontalMargin = 20;
        final int viewportLeftOffset = 240;
        final int viewportTopOffset = 100;

        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        simulateVisibleViewportBounds(
                /* left= */ viewportLeftOffset,
                /* top= */ viewportTopOffset,
                /* right= */ 1000,
                /* bottom= */ 1000);
        mController.setFieldBounds(new RectF(leftBound, topBound, rightBound, bottomBound));

        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_height))
                .thenReturn(barHeight);
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_notch_height))
                .thenReturn(paddingForNotch);
        when(mMockResources.getDimensionPixelSize(
                        R.dimen.keyboard_accessory_bar_dynamic_positioning_horizontal_margin))
                .thenReturn(horizontalMargin);

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertFalse(style.isDocked());
        assertEquals(KeyboardAccessoryStyle.NotchPosition.TOP, style.getNotchPosition());

        assertEquals(viewportTopOffset + bottomBound * density, style.getVerticalOffset());
        assertEquals(
                viewportLeftOffset + leftBound * density + horizontalMargin,
                style.getHorizontalOffset());
    }

    @Test
    public void testNonLargeFormAccessoryNotFloating() {
        DeviceInfo.setIsDesktopForTesting(false);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Showing the keyboard should now trigger a transition into EXTENDING state.
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(EXTENDING_KEYBOARD));
        verify(mMockKeyboardAccessory).setStyle(mStyleCaptor.capture());
        KeyboardAccessoryStyle style = mStyleCaptor.getValue();
        assertTrue(style.isDocked());
        assertEquals(0, style.getMaxWidth());
        verify(mMockKeyboardAccessory).setHasStickyLastItem(true);
        verify(mMockKeyboardAccessory).setAnimateSuggestionsFromTop(false);
    }

    @Test
    public void testShowAccessorySheetTab() {
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        assertThat(mModel.get(SHOW_WHEN_VISIBLE), is(false));
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));

        mController.showAccessorySheetTab(AccessoryTabType.PASSWORDS);

        // Verify that the states are updated correctly and the active tab is set.
        assertThat(mModel.get(SHOW_WHEN_VISIBLE), is(true));
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));
        verify(mMockKeyboardAccessory).setActiveTab(AccessoryTabType.PASSWORDS);

        // Simulate the callback once active tab is set.
        mMediator.onChangeAccessorySheet(0);

        // Assert tha the keyboard extension state continues to be REPLACING_KEYBOARD as we're
        // showing the sheet.
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(REPLACING_KEYBOARD));
    }

    @Test
    public void testScrollingShouldHideLargeFormAccessory() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        mController.setFieldBounds(
                new RectF(/* left= */ 10, /* top= */ 10, /* right= */ 20, /* bottom= */ 20));

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));

        // Scrolling should trigger a transition into HIDDEN state.
        mMediator.getTabObserverForTesting().onContentViewScrollingStateChanged(true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
    }

    @Test
    public void testScrollingShouldNotHideAccessory() {
        DeviceInfo.setIsDesktopForTesting(false);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);
        mController.setFieldBounds(
                new RectF(/* left= */ 10, /* top= */ 10, /* right= */ 20, /* bottom= */ 20));

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));

        // Scrolling shouldn't trigger a transition into HIDDEN state.
        mMediator.getTabObserverForTesting().onContentViewScrollingStateChanged(true);
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), not(is(HIDDEN)));
    }

    /**
     * Creates a tab and calls the observer events as if it was just created and switched to.
     *
     * @param mediator The {@link ManualFillingMediator} whose observers should be triggered.
     * @param id The id of the new browser tab.
     * @param lastTab A previous mocked {@link Tab} to be hidden. Needs |getId()|. May be null.
     */
    @Test
    public void testSetWaitingForFetchPreventsResettingStateInShow() {
        simulateLayoutSizeChange(
                2.f, 200, 400, /* keyboardShown= */ false, VirtualKeyboardMode.RESIZES_VISUAL);
        // Prepare a tab and register a new tab, so there is a reason to display the bar.
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
        reset(mMockKeyboardAccessory, mMockAccessorySheet);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Set waiting for fetch to true.
        mController.setWaitingForFetch(true);

        // Showing the keyboard should NOT reset mWaitingForFetch if it's already true.
        // (In the actual code, show() calls mMediator.show(), which should respect the flag).
        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        // We can't directly check mWaitingForFetch because it's private in Mediator,
        // but we can verify that dismissIfWaitingForFetch still works.
        mController.dismissIfWaitingForFetch();
        ShadowLooper.idleMainLooper();
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
    }

    @Test
    public void testDismissIfWaitingForFetchOnlyDismissesWhenWaiting() {
        simulateLayoutSizeChange(
                2.f, 200, 400, /* keyboardShown= */ false, VirtualKeyboardMode.RESIZES_VISUAL);
        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());
        mModel.set(SHOW_WHEN_VISIBLE, true);
        mModel.set(SHOULD_SHOW_ON_LARGE_FORM_FACTOR, true);
        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_BAR);

        // 1. When NOT waiting, it should NOT dismiss.
        mController.setWaitingForFetch(false);
        mController.dismissIfWaitingForFetch();
        ShadowLooper.idleMainLooper();
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));

        // 2. When waiting, it SHOULD dismiss.
        mController.setWaitingForFetch(true);
        mController.dismissIfWaitingForFetch();
        ShadowLooper.idleMainLooper();
        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
    }

    @Test
    public void testRefreshTabsUpdatesComponentsInExpectedOrder() {
        addBrowserTab(mMediator, 1111, null);

        // Clear any calls that happened during initialization:
        reset(mMockKeyboardAccessory);
        reset(mMockAccessorySheet);

        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, new Provider<>());

        InOrder inOrder = inOrder(mMockAccessorySheet, mMockKeyboardAccessory);

        inOrder.verify(mMockAccessorySheet).setTabs(any());
        inOrder.verify(mMockKeyboardAccessory).setTabs(any());
    }

    @Test
    public void testNotifyingNullSheetDataDuringTeardownDoesNotCrash() {
        // Regression test for crbug.com/518916125. When the native bridge is
        // destroyed it broadcasts null to every registered sheet data provider
        // (ManualFillingComponentBridge#destroy). While the WebContents is still
        // showing, this used to forward null into a monotonic supplier that
        // rejects null, throwing an AssertionError that crashed the browser via
        // CheckException in the native destructor.
        addBrowserTab(mMediator, 1234, null);
        Provider<AccessorySheetData> sheetDataProvider = new Provider<>();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, sheetDataProvider);

        // Simulates the teardown broadcast; this must not throw.
        sheetDataProvider.notifyObservers(null);
    }

    private Tab addBrowserTab(ManualFillingMediator mediator, int id, @Nullable Tab lastTab) {
        int lastId = INVALID_TAB_ID;
        if (lastTab != null) {
            lastId = lastTab.getId();
            mediator.getTabObserverForTesting().onHidden(lastTab, TabHidingType.CHANGED_TABS);
            mCache.getStateFor(mLastMockWebContents)
                    .getWebContentsObserverForTesting()
                    .onVisibilityChanged(Visibility.HIDDEN);
        }
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(id);
        when(tab.getUserDataHost()).thenReturn(mUserDataHost);
        mLastMockWebContents = mock(MockWebContents.class);
        when(mLastMockWebContents.getVisibility()).thenReturn(Visibility.VISIBLE);
        when(tab.getWebContents()).thenReturn(mLastMockWebContents);
        mCache.getStateFor(tab)
                .getWebContentsObserverForTesting()
                .onVisibilityChanged(Visibility.VISIBLE);
        when(tab.getContentView()).thenReturn(mContentView);
        when(mMockTabModelSelector.getCurrentTab()).thenReturn(tab);
        mActivity.getActivityTabProvider().setForTesting(tab);
        mediator.getTabModelObserverForTesting()
                .didAddTab(tab, FROM_BROWSER_ACTIONS, TabCreationState.LIVE_IN_FOREGROUND, false);
        mediator.getTabObserverForTesting().onShown(tab, FROM_NEW);
        mediator.getTabModelObserverForTesting().didSelectTab(tab, FROM_NEW, lastId);
        mInsetSupplier.setVirtualKeyboardMode(VirtualKeyboardMode.RESIZES_CONTENT);
        simulateLayoutSizeChange(
                2.f, 300, 128, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        return tab;
    }

    /**
     * Simulates switching to a different tab by calling observer events on the given |mediator|.
     *
     * @param mediator The mediator providing the observer instances.
     * @param from The mocked {@link Tab} to be switched from. Needs |getId()|. May be null.
     * @param to The mocked {@link Tab} to be switched to. Needs |getId()|.
     */
    private void switchBrowserTab(ManualFillingMediator mediator, @Nullable Tab from, Tab to) {
        int lastId = INVALID_TAB_ID;
        if (from != null) {
            lastId = from.getId();
            mediator.getTabObserverForTesting().onHidden(from, TabHidingType.CHANGED_TABS);
            mCache.getStateFor(mLastMockWebContents)
                    .getWebContentsObserverForTesting()
                    .onVisibilityChanged(Visibility.HIDDEN);
        }
        mLastMockWebContents = to.getWebContents();
        mCache.getStateFor(to)
                .getWebContentsObserverForTesting()
                .onVisibilityChanged(Visibility.VISIBLE);
        when(mMockTabModelSelector.getCurrentTab()).thenReturn(to);
        mediator.getTabModelObserverForTesting().didSelectTab(to, FROM_USER, lastId);
        mediator.getTabObserverForTesting().onShown(to, FROM_USER);
    }

    /**
     * Simulates destroying the given tab by calling observer events on the given |mediator|.
     *
     * @param mediator The mediator providing the observer instances.
     * @param tabToBeClosed The mocked {@link Tab} to be closed. Needs |getId()|.
     */
    private void closeBrowserTab(ManualFillingMediator mediator, Tab tabToBeClosed) {
        mediator.getTabModelObserverForTesting()
                .willCloseTabs(
                        List.of(tabToBeClosed), /* isAllTabs= */ false, /* allowUndo= */ true);
        mediator.getTabObserverForTesting().onHidden(tabToBeClosed, TabHidingType.CHANGED_TABS);
        mCache.getStateFor(mLastMockWebContents)
                .getWebContentsObserverForTesting()
                .onVisibilityChanged(Visibility.HIDDEN);
        mLastMockWebContents = null;
        mediator.getTabModelObserverForTesting().tabClosureCommitted(tabToBeClosed);
        mediator.getTabObserverForTesting().onDestroyed(tabToBeClosed);
    }

    /**
     * Prefer to use simulateLayoutSizeChange which more faithfully sets the WebContents and layout
     * sizes in the presence of a keyboard.
     */
    private void setContentAreaDimensions(float density, int widthDp, int heightDp) {
        setContentAreaDimensions(density, widthDp, heightDp, Surface.ROTATION_0);
    }

    private void setContentAreaDimensions(float density, int widthDp, int heightDp, int rotation) {
        DisplayAndroid mockDisplay = mock(DisplayAndroid.class);
        when(mockDisplay.getDipScale()).thenReturn(density);
        when(mockDisplay.getRotation()).thenReturn(rotation);
        when(mMockWindow.getDisplay()).thenReturn(mockDisplay);
        when(mLastMockWebContents.getHeight()).thenReturn(heightDp);
        when(mLastMockWebContents.getWidth()).thenReturn(widthDp);
        // Return the correct keyboard_accessory_height for the current density:
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_suggestion_height))
                .thenReturn((int) (density * 48));
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_height))
                .thenReturn((int) (density * 48));
        when(mMockResources.getDimensionPixelSize(R.dimen.keyboard_accessory_height_with_shadow))
                .thenReturn((int) (density * 48));
    }

    /**
     * This function initializes mocks and then calls the given mediator events in the order of a
     * layout resize event (e.g. when extending/shrinking a multi-window window). It sets the
     * correct {@link WebContents} size according to the current VirtualKeyboardMode and calls
     * |onLayoutChange| with the new bounds.
     *
     * @param density The logical screen density (e.g. 1.f).
     * @param width The new mediator layout width in dp.
     * @param height The new mediator layout height in dp.
     * @param keyboardShown Whether the keyboard is considered shown - if true, the WebContents will
     *     be adjusted by the sKeyboardHeightDp depending on the vkMode.
     * @param vkMode The current virtual keyboard mode, affecting how WebContents reacts to the View
     *     size.
     */
    @SuppressWarnings("DirectInvocationOnMock")
    private void simulateLayoutSizeChange(
            float density,
            int width,
            int height,
            boolean keyboardShown,
            @VirtualKeyboardMode.EnumType int vkMode) {
        mInsetSupplier.setVirtualKeyboardMode(vkMode);
        int oldHeight = mLastMockWebContents.getHeight();
        int oldWidth = mLastMockWebContents.getWidth();

        int webContentsHeight = height;
        // In VISUAL/OVERLAYS, the keyboard shouldn't resize the WebContents so it must be
        // outsetted from the layout height by the keyboard. Otherwise, we must add to the
        // View's existing keyboard inset by insetting the accessory height as well. See
        // ApplicationViewportInsetSupplier for details on how this works.
        if (vkMode == VirtualKeyboardMode.RESIZES_VISUAL
                || vkMode == VirtualKeyboardMode.OVERLAYS_CONTENT) {
            webContentsHeight += keyboardShown ? sKeyboardHeightDp : 0;
        } else {
            int manualFillingInset =
                    Math.round(mController.getBottomInsetSupplier().get() / density);
            webContentsHeight -= manualFillingInset;
        }
        setContentAreaDimensions(2.f, width, webContentsHeight);

        int newHeight = (int) (density * height);
        int newWidth = (int) (density * width);
        mMediator.onLayoutChange(
                mContentView, 0, 0, newWidth, newHeight, 0, 0, oldWidth, oldHeight);
    }

    /**
     * @return A {@link ManualFillingState} that is never null.
     */
    private ManualFillingState getStateForBrowserTab() {
        assertWithMessage("In testing, WebContents should never be null!")
                .that(mLastMockWebContents)
                .isNotNull();
        return mCache.getStateFor(mLastMockWebContents);
    }

    private void simulateVisibleViewportSize(@Px int width, @Px int height) {
        simulateVisibleViewportBounds(
                /* left= */ 0, /* top= */ 0, /* right= */ width, /* bottom= */ height);
    }

    private void simulateVisibleViewportBounds(
            @Px int left, @Px int top, @Px int right, @Px int bottom) {
        if (top != 0) {
            when(mMockBrowserControlsManager.getTopVisibleContentOffset()).thenReturn((float) top);
        }
        if (left != 0) {
            when(mMockSideUiStateProvider.getCurrentSideUiSpecs())
                    .thenReturn(
                            new SideUiSpecs(
                                    Map.of(
                                            AnchorSide.LEFT,
                                            new SideUiSize(left, HeightType.TOOLBAR))));
            OneshotSupplierImpl<SideUiStateProvider> sideUiSupplier = new OneshotSupplierImpl<>();
            sideUiSupplier.set(mMockSideUiStateProvider);
            mCompositorViewHolder.setSideUiStateProviderSupplier(sideUiSupplier);
            RobolectricUtil.runAllBackgroundAndUi();
        }
        mCompositorViewHolder.layout(0, 0, right, bottom);
    }

    @Test
    public void testConfirmDeletionOperation() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        Runnable confirmedCallback = mock(Runnable.class);
        Runnable declinedCallback = mock(Runnable.class);

        mController.confirmDeletionOperation(
                "Delete title",
                "Delete message",
                "",
                "Delete",
                confirmedCallback,
                declinedCallback);

        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogParams> paramsCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogParams.class);
        ArgumentCaptor<ActionConfirmationDialog.ConfirmationDialogHandler> handlerCaptor =
                ArgumentCaptor.forClass(ActionConfirmationDialog.ConfirmationDialogHandler.class);

        verify(mockDialog).show(paramsCaptor.capture(), handlerCaptor.capture());

        // For standard dialog, positive button triggers confirmedCallback
        handlerCaptor
                .getValue()
                .onDialogInteracted(
                        mock(ActionConfirmationDialog.DismissHandler.class),
                        ButtonClickResult.POSITIVE,
                        /* stopShowing= */ false);
        verify(confirmedCallback).run();
        verify(declinedCallback, never()).run();

        // For standard dialog, negative button triggers declinedCallback
        reset(confirmedCallback, declinedCallback);
        mController.confirmDeletionOperation(
                "Delete title",
                "Delete message",
                "",
                "Delete",
                confirmedCallback,
                declinedCallback);
        verify(mockDialog, times(2)).show(paramsCaptor.capture(), handlerCaptor.capture());
        handlerCaptor
                .getValue()
                .onDialogInteracted(
                        mock(ActionConfirmationDialog.DismissHandler.class),
                        ButtonClickResult.NEGATIVE,
                        /* stopShowing= */ false);
        verify(declinedCallback).run();
        verify(confirmedCallback, never()).run();
    }

    @Test
    public void testFormatDeletionMessageWithLink() {
        String body = "Delete this item? <link>Learn more</link>";
        String bodyLink = "https://google.com";
        CharSequence result = mMediator.formatDeletionMessage(body, bodyLink);

        assertThat(result).isInstanceOf(Spanned.class);
        Spanned spanned = (Spanned) result;
        ClickableSpan[] spans = spanned.getSpans(0, spanned.length(), ClickableSpan.class);
        assertThat(spans.length).isEqualTo(1);
        assertThat(spanned.toString()).isEqualTo("Delete this item? Learn more");
    }

    @Test
    public void testFormatDeletionMessageWithoutLink() {
        String body = "Delete this item without link.";
        CharSequence result = mMediator.formatDeletionMessage(body, "");
        assertThat(result.toString()).isEqualTo(body);
    }

    @Test
    public void testDismissConfirmationDialogOnDestroy() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        DialogHandle mockHandle = mock(DialogHandle.class);
        when(mockDialog.show(any(), any())).thenReturn(mockHandle);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        mController.confirmDeletionOperation(
                "Delete title",
                "Delete message",
                "",
                "Delete",
                mock(Runnable.class),
                mock(Runnable.class));
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(mockHandle));

        mController.destroy();

        verify(mockHandle).dismiss(DialogDismissalCause.UNKNOWN);
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(nullValue()));
    }

    @Test
    public void testDismissConfirmationDialogOnPause() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        DialogHandle mockHandle = mock(DialogHandle.class);
        when(mockDialog.show(any(), any())).thenReturn(mockHandle);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        mController.confirmDeletionOperation(
                "Delete title",
                "Delete message",
                "",
                "Delete",
                mock(Runnable.class),
                mock(Runnable.class));
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(mockHandle));

        mMediator.pause();

        verify(mockHandle).dismiss(DialogDismissalCause.UNKNOWN);
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(nullValue()));
    }

    @Test
    public void testRepeatedConfirmDeletionOperationDismissesActiveDialog() {
        ActionConfirmationDialog mockDialog = mock(ActionConfirmationDialog.class);
        DialogHandle mockHandle1 = mock(DialogHandle.class);
        DialogHandle mockHandle2 = mock(DialogHandle.class);
        when(mockDialog.show(any(), any())).thenReturn(mockHandle1, mockHandle2);
        mMediator.setActionConfirmationDialogForTesting(mockDialog);

        mController.confirmDeletionOperation(
                "Delete title 1",
                "Delete message 1",
                "",
                "Delete",
                mock(Runnable.class),
                mock(Runnable.class));
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(mockHandle1));

        mController.confirmDeletionOperation(
                "Delete title 2",
                "Delete message 2",
                "",
                "Delete",
                mock(Runnable.class),
                mock(Runnable.class));

        verify(mockHandle1).dismiss(DialogDismissalCause.UNKNOWN);
        assertThat(mMediator.getConfirmationDialogDismissHandlerForTesting(), is(mockHandle2));
    }

    @Test
    public void testHiddenWebContentsDoesNotOverwriteActiveTabSheetData() {
        SheetProviderHelper activeTabHelper = new SheetProviderHelper();
        SheetProviderHelper hiddenTabHelper = new SheetProviderHelper();

        addBrowserTab(mMediator, 1111, null);
        mController.registerSheetDataProvider(
                mLastMockWebContents,
                AccessoryTabType.PASSWORDS,
                activeTabHelper.getSheetDataProvider());
        getStateForBrowserTab()
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(activeTabHelper::record);
        activeTabHelper.providePasswordSheet("ActiveTabPassword");
        assertThat(activeTabHelper.getFirstRecordedPassword(), is("ActiveTabPassword"));

        // Simulate a background WebContents that is already Visibility.HIDDEN when its
        // ManualFillingState is first created (e.g. after Activity recreation).
        WebContents hiddenWebContents = mock(MockWebContents.class);
        when(hiddenWebContents.getVisibility()).thenReturn(Visibility.HIDDEN);
        mController.registerSheetDataProvider(
                hiddenWebContents,
                AccessoryTabType.PASSWORDS,
                hiddenTabHelper.getSheetDataProvider());
        mCache.getStateFor(hiddenWebContents)
                .getSheetDataProvider(AccessoryTabType.PASSWORDS)
                .addSyncObserverAndPostIfNonNull(hiddenTabHelper::record);

        hiddenTabHelper.providePasswordSheet("HiddenTabPassword");
        assertThat(hiddenTabHelper.getRecordedSheetData(), is(nullValue()));
    }

    @Test
    public void testFloatingBarWithSufficientSpaceShowsBarWithoutKeyboard() {
        addBrowserTab(mMediator, 1111, null);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        reset(mMockKeyboardAccessory, mMockSoftKeyboardDelegate);

        mController.show(/* waitForKeyboard= */ false, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(FLOATING_BAR));
        assertThat(mController.getBottomInsetSupplier().get(), is(not(0)));
        verify(mMockKeyboardAccessory).show();
        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
    }

    @Test
    public void testFloatingBarWithInsufficientSpaceDoesNotShowBar() {
        addBrowserTab(mMediator, 1111, null);
        SheetProviderHelper tabHelper = new SheetProviderHelper();
        mController.registerSheetDataProvider(
                mLastMockWebContents, AccessoryTabType.PASSWORDS, tabHelper.getSheetDataProvider());
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(true);
        mKeyboardInsetSupplier.set(sKeyboardHeightDp * /* density= */ 2);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        // Shrink vertical space below MINIMAL_AVAILABLE_VERTICAL_SPACE (128dp).
        simulateLayoutSizeChange(
                2.0f, 300, 114, /* keyboardShown= */ true, VirtualKeyboardMode.RESIZES_VISUAL);
        reset(mMockKeyboardAccessory);
        when(mMockKeyboardAccessory.empty()).thenReturn(false);

        List<Integer> observedInsets = new ArrayList<>();
        mController.getBottomInsetSupplier().addSyncObserver(observedInsets::add);

        // Calling show with waitForKeyboard=false (e.g. showPicker() on an unfocused/unfillable
        // element) must be rejected by meetsStatePreconditions() before mutating insets or style.
        mController.show(/* waitForKeyboard= */ false, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        assertTrue(observedInsets.isEmpty());
        verify(mMockKeyboardAccessory, never()).setStyle(any());
        verify(mMockKeyboardAccessory, never()).show();
    }

    @Test
    public void testFloatingBarSuppressedByBottomSheetDoesNotShowBar() {
        addBrowserTab(mMediator, 1111, null);
        mModel.set(SUPPRESSED_BY_BOTTOM_SHEET, true);
        reset(mMockKeyboardAccessory);

        mController.show(/* waitForKeyboard= */ false, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        verify(mMockKeyboardAccessory, never()).show();
    }

    @Test
    public void testTransitionIntoStateAbortsWhenSupersededDuringInsetUpdate() {
        addBrowserTab(mMediator, 1111, null);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        reset(mMockKeyboardAccessory, mMockSoftKeyboardDelegate);
        when(mMockKeyboardAccessory.empty()).thenReturn(true);

        // Simulate a viewport inset observer that synchronously hides the accessory while
        // transitionIntoState() updates the bottom inset.
        mController
                .getBottomInsetSupplier()
                .addSyncObserver(
                        inset -> {
                            if (inset > 0) {
                                mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
                            }
                        });

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        verify(mMockKeyboardAccessory, never()).show();
        verify(mMockKeyboardAccessory).dismiss();
        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
    }

    @Test
    public void testTransitionIntoStateAbortsBeforeUpdateKeyboardWhenSupersededInEnforce() {
        addBrowserTab(mMediator, 1111, null);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        reset(mMockKeyboardAccessory, mMockAccessorySheet, mMockSoftKeyboardDelegate);
        when(mMockKeyboardAccessory.empty()).thenReturn(true);

        // Simulate a re-entrant transition to HIDDEN triggered while showing the bar.
        doAnswer(
                        invocation -> {
                            mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
                            return null;
                        })
                .when(mMockKeyboardAccessory)
                .show();

        mController.show(/* waitForKeyboard= */ true, /* shouldShowOnLargeFormFactor= */ true);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        verify(mMockKeyboardAccessory).dismiss();
        verify(mMockKeyboardAccessory).closeActiveTab();
        verify(mMockAccessorySheet).hide();
        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
    }

    @Test
    public void testEnforceStatePropertiesAbortsBeforeSheetShowWhenSupersededDuringBarDismiss() {
        addBrowserTab(mMediator, 1111, null);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        reset(mMockKeyboardAccessory, mMockAccessorySheet, mMockSoftKeyboardDelegate);
        when(mMockKeyboardAccessory.empty()).thenReturn(true);

        // Simulate a re-entrant transition to HIDDEN triggered by a bar visibility observer when
        // FLOATING_SHEET dismisses the bar prior to showing the sheet.
        doAnswer(
                        invocation -> {
                            if (mModel.get(KEYBOARD_EXTENSION_STATE) != HIDDEN) {
                                mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
                            }
                            return null;
                        })
                .when(mMockKeyboardAccessory)
                .dismiss();

        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        verify(mMockAccessorySheet, never()).show();
        verify(mMockKeyboardAccessory, never()).skipClosingAnimationOnce();
        verify(mMockKeyboardAccessory, times(2)).dismiss();
        verify(mMockAccessorySheet).hide();
        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
    }

    @Test
    public void testEnforceStatePropertiesAbortsAfterSheetShowWhenSuperseded() {
        addBrowserTab(mMediator, 1111, null);
        when(mMockSoftKeyboardDelegate.isSoftKeyboardShowing(any())).thenReturn(false);
        reset(mMockKeyboardAccessory, mMockAccessorySheet, mMockSoftKeyboardDelegate);
        when(mMockKeyboardAccessory.empty()).thenReturn(true);

        // Simulate a re-entrant transition to HIDDEN triggered by a sheet visibility observer.
        doAnswer(
                        invocation -> {
                            mModel.set(KEYBOARD_EXTENSION_STATE, HIDDEN);
                            return null;
                        })
                .when(mMockAccessorySheet)
                .show();

        mModel.set(KEYBOARD_EXTENSION_STATE, FLOATING_SHEET);

        assertThat(mModel.get(KEYBOARD_EXTENSION_STATE), is(HIDDEN));
        assertThat(mController.getBottomInsetSupplier().get(), is(0));
        verify(mMockAccessorySheet).show();
        verify(mMockKeyboardAccessory, never()).skipClosingAnimationOnce();
        verify(mMockKeyboardAccessory, times(2)).dismiss();
        verify(mMockAccessorySheet).hide();
        verify(mMockSoftKeyboardDelegate, never()).showSoftKeyboard(any());
    }
}
