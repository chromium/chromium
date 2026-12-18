// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.ui.test.util.MockitoHelper.clearInvocations;
import static org.chromium.ui.test.util.MockitoHelper.doRunnable;
import static org.chromium.ui.test.util.MockitoHelper.runWithValue;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;

import androidx.test.core.app.ApplicationProvider;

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
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.Promise;
import org.chromium.base.TimeUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.FulfillmentMode;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.PopupState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentRecyclerViewAdapter.FuseboxAttachmentType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AttachmentsPopupSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.DrivePermissionDeniedReason;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxPickerAttachmentType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.MobileFuseboxPickerOutcome;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.SetActiveModelSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.AnchoringMode;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxProperties.BackgroundStyle;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.utilities.TabLoadingService;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.util.ChromeItemPickerExtras;
import org.chromium.components.browser_ui.util.ChromeItemPickerUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.components.contextual_search.ContextUploadErrorType;
import org.chromium.components.contextual_search.ContextUploadStatus;
import org.chromium.components.contextual_search.DisclaimerStatus;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.contextual_search.InputStateBuilder;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.IconProto.Icon;
import org.chromium.components.omnibox.IconResourceIdsProtoIntDef.IconResourceIds;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.InputTypeConfigProto.InputTypeConfig;
import org.chromium.components.omnibox.InputTypeProtoIntDef.InputType;
import org.chromium.components.omnibox.ModelConfigProto.ModelConfig;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.SectionConfigProto.SectionConfig;
import org.chromium.components.omnibox.ToolConfigProto.ToolConfig;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.content_public.browser.RenderWidgetHostView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyObservable.PropertyObserver;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.permissions.PermissionCallback;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Set;
import java.util.function.Function;

/** Unit tests for {@link FuseboxMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxMediatorUnitTest {
    private static final String HISTOGRAM_PICKER_OUTCOME_TABS =
            FuseboxMetrics.getPickerOutcomeHistogram(MobileFuseboxPickerAttachmentType.TABS);
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED =
            FuseboxMetrics.ATTACHMENTS_POPUP_ITEM_SELECTED_HISTOGRAM;
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON =
            FuseboxMetrics.getAttachmentsPopupItemSelectedHistogram(
                    AttachmentsPopupSource.NTP_PLUS_BUTTON);
    private static final String HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON =
            FuseboxMetrics.getAttachmentsPopupItemSelectedHistogram(
                    AttachmentsPopupSource.OMNIBOX_PLUS_BUTTON);
    private static final String ITEM_PICKER_ERROR_MESSAGE = "error message";
    private static final String SERVER_SUBTEXT = "Server subtext";
    private static final Bitmap BITMAP = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);

    private static final InputTypeConfig GALLERY_INPUT_TYPE_CONFIG =
            InputTypeConfig.newBuilder()
                    .setInputTypeValue(InputType.INPUT_TYPE_LENS_IMAGE)
                    .setMenuLabel("Gallery")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.ADD_PHOTO_ALTERNATE))
                    .setInputSourceValue(InputSource.INPUT_SOURCE_GALLERY)
                    .build();
    private static final InputTypeConfig CAMERA_INPUT_TYPE_CONFIG =
            InputTypeConfig.newBuilder()
                    .setInputTypeValue(InputType.INPUT_TYPE_LENS_IMAGE)
                    .setMenuLabel("Camera")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.LENS_CAMERA))
                    .setInputSourceValue(InputSource.INPUT_SOURCE_CAMERA)
                    .build();
    private static final InputTypeConfig FILES_INPUT_TYPE_CONFIG =
            InputTypeConfig.newBuilder()
                    .setInputTypeValue(InputType.INPUT_TYPE_LENS_FILE)
                    .setMenuLabel("Files")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.ATTACH_FILE))
                    .setInputSourceValue(InputSource.INPUT_SOURCE_FILE_PICKER)
                    .build();
    private static final ToolConfig IMAGE_GEN_TOOL_CONFIG =
            ToolConfig.newBuilder()
                    .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                    .setMenuLabel("Create images")
                    .setChipLabel("Create")
                    .setHintText("Describe your image")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.BANANA))
                    .setMenuTooltip("Create images, illustrations, and art")
                    .build();
    private static final ToolConfig IMAGE_GEN_UPLOAD_TOOL_CONFIG =
            ToolConfig.newBuilder()
                    .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD)
                    .setMenuLabel("Image Gen Upload")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.IMAGE_CREATE))
                    .build();
    private static final ToolConfig CANVAS_TOOL_CONFIG =
            ToolConfig.newBuilder()
                    .setToolValue(ToolMode.TOOL_MODE_CANVAS)
                    .setDisableActiveModelSelection(true)
                    .setMenuLabel("Canvas")
                    .setChipLabel("Canvas")
                    .setHintText("Create anything")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.DRAFT_SPARK))
                    .setMenuTooltip("A workspace to create, edit, and save your progress")
                    .build();
    private static final ToolConfig DEEP_SEARCH_TOOL_CONFIG =
            ToolConfig.newBuilder()
                    .setToolValue(ToolMode.TOOL_MODE_DEEP_SEARCH)
                    .setMenuLabel("Deep Search")
                    .setChipLabel("Deep Search")
                    .setHintText("Research anything")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.TRAVEL_EXPLORE))
                    .setMenuTooltip("Research a topic in depth")
                    .build();
    private static final ModelConfig AUTO_MODEL_CONFIG =
            ModelConfig.newBuilder()
                    .setModelValue(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                    .setMenuLabel("Auto")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.AUTORENEW))
                    .setMenuTooltip("Intelligently routes to the best model for your request")
                    .build();
    private static final ModelConfig PRO_MODEL_CONFIG =
            ModelConfig.newBuilder()
                    .setModelValue(ModelMode.MODEL_MODE_GEMINI_PRO)
                    .setMenuLabel("Pro")
                    .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.TIMER))
                    .setMenuTooltip("Best for complex logic and math")
                    .build();
    private static final SectionConfig TOOLS_SECTION_CONFIG =
            SectionConfig.newBuilder().setHeader("Tools").build();
    private static final SectionConfig MODELS_SECTION_CONFIG =
            SectionConfig.newBuilder().setHeader("Gemini 3 models").build();
    private static final InputState DEFAULT_INPUT_STATE =
            new InputStateBuilder()
                    .withHintText("Ask anything")
                    .withMaxTotalInputs(10)
                    .withAllowedInputTypes(
                            InputType.INPUT_TYPE_LENS_IMAGE,
                            InputType.INPUT_TYPE_LENS_FILE,
                            InputType.INPUT_TYPE_BROWSER_TAB)
                    .withInputTypeConfigs(
                            GALLERY_INPUT_TYPE_CONFIG,
                            CAMERA_INPUT_TYPE_CONFIG,
                            FILES_INPUT_TYPE_CONFIG)
                    .withAllowedTools(
                            ToolMode.TOOL_MODE_IMAGE_GEN,
                            ToolMode.TOOL_MODE_CANVAS,
                            ToolMode.TOOL_MODE_DEEP_SEARCH)
                    .withToolConfigs(
                            IMAGE_GEN_TOOL_CONFIG,
                            IMAGE_GEN_UPLOAD_TOOL_CONFIG,
                            CANVAS_TOOL_CONFIG,
                            DEEP_SEARCH_TOOL_CONFIG)
                    .withToolsSectionConfig(TOOLS_SECTION_CONFIG)
                    .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                    .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                    .withAllowedModels(
                            ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE,
                            ModelMode.MODEL_MODE_GEMINI_PRO)
                    .withModelConfigs(AUTO_MODEL_CONFIG, PRO_MODEL_CONFIG)
                    .withModelSectionConfig(MODELS_SECTION_CONFIG)
                    .build();

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private FuseboxSessionState mSession;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private AutocompleteController mAutocompleteController;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private WebContents mWebContents;
    @Mock private RenderWidgetHostView mRenderWidgetHostView;
    @Mock private Function<Tab, @Nullable Bitmap> mTabFaviconFactory;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Tracker mTracker;
    @Mock private ScrimManager mScrimManager;
    @Mock private BackPressManager mBackPressManager;
    @Mock private Callback<Boolean> mOnInteractionCompletedCallback;
    @Mock private KeyEvent mKeyEvent;
    @Mock private Runnable mOnRemoveRunnable;
    @Mock private FuseboxAttachmentModelList mFuseboxAttachmentModelList;
    @Mock private Tab mTab;
    @Mock private PropertyObserver<PropertyKey> mPropertyObserver;
    @Mock private DriveFilePickerClient mDriveFilePickerClient;
    @Mock private DriveDisclaimerBridge.Natives mDriveDisclaimerBridgeNatives;
    @Mock private TabLoadingService mTabLoadingService;
    @Mock private SimpleRecyclerViewAdapter mMockAdapter;
    @Mock private Callback<Integer> mPopupStateObserver;

    @Captor private ArgumentCaptor<Intent> mIntentCaptor;
    @Captor private ArgumentCaptor<WindowAndroid.IntentCallback> mIntentCallbackCaptor;
    @Captor private ArgumentCaptor<PermissionCallback> mPermissionCallbackCaptor;
    @Captor private ArgumentCaptor<PropertyModel> mScrimModelCaptor;
    @Captor private ArgumentCaptor<Callback<Integer>> mConsentStatusCallbackCaptor;

    private Context mContext;
    private PropertyModel mModel;
    private FuseboxMediator mMediator;
    private FuseboxAttachmentModelList mAttachments;
    private OmniboxResourceProvider mResourceProvider;
    private SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;

    private final LinkedHashMap<Integer, Tab> mTabMap = new LinkedHashMap<>();
    private final SettableNonNullObservableSupplier<@FuseboxState Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
    private final SettableMonotonicObservableSupplier<InputState> mInputStateSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<List<SuggestedTabInfo>> mSuggestedTabsSupplier =
            ObservableSuppliers.createNonNull(List.of());
    private final SettableNonNullObservableSupplier<@PopupState Integer> mPopupStateSupplier =
            ObservableSuppliers.createNonNull(PopupState.HIDDEN);
    private final SettableNonNullObservableSupplier<Boolean> mHasAttachmentsSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<@FulfillmentMode Integer>
            mFulfillmentModeSupplier = ObservableSuppliers.createNonNull(FulfillmentMode.SRP);
    private final Callback<@AutocompleteRequestType Integer> mSessionFulfillmentSyncObserver =
            type -> updateTestFulfillmentMode(type);
    private boolean mIsFuseboxGuidedTourModeActive;
    private final AutocompleteInput mInput = new AutocompleteInput();

    @Before
    public void setUp() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        mTabModelSelectorSupplier = ObservableSuppliers.createMonotonic();
        mTabModelSelectorSupplier.set(mTabModelSelector);

        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);

        // Only used by the tab picker tests.
        lenient()
                .when(mProfileResolverNatives.tokenizeProfileToBytes(any()))
                .thenReturn(new byte[] {1, 2, 3});
        TrackerFactory.setTrackerForTests(mTracker);

        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mResourceProvider =
                new OmniboxResourceProvider(
                        mContext, BrandedColorScheme.APP_DEFAULT, mTabFaviconFactory);
        mModel = new PropertyModel(FuseboxProperties.ALL_KEYS);
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR);

        mAttachments = new FuseboxAttachmentModelList();
        mAttachments.setComposeboxQueryControllerBridge(mComposeboxQueryControllerBridge);
        lenient().doReturn(BITMAP).when(mTabFaviconFactory).apply(any());
        lenient()
                .when(mComposeboxQueryControllerBridge.getInputStateSupplier())
                .thenReturn(mInputStateSupplier);
        lenient()
                .when(mComposeboxQueryControllerBridge.getSuggestedTabsSupplier())
                .thenReturn(mSuggestedTabsSupplier);
        lenient().when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        mTabMap.clear();
        lenient()
                .doAnswer(i -> new ArrayList<>(mTabMap.values()).get(i.getArgument(0)))
                .when(mTabModel)
                .getTabAt(anyInt());
        lenient().doAnswer(_ -> mTabMap.size()).when(mTabModel).getCount();
        lenient()
                .doAnswer(i -> mTabMap.get(i.getArgument(0)))
                .when(mTabModelSelector)
                .getTabById(anyInt());

        mInput.setPageClassification(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);

        lenient().doReturn(mAutocompleteController).when(mSession).getAutocompleteController();
        lenient().doReturn(mProfile).when(mSession).getProfile();
        lenient().doReturn(mInput).when(mSession).getAutocompleteInput();
        lenient()
                .doReturn(mComposeboxQueryControllerBridge)
                .when(mSession)
                .getComposeboxQueryControllerBridge();
        lenient().doReturn(mAttachments).when(mSession).getFuseboxAttachmentModelList();
        lenient().doAnswer(_ -> new FuseboxMetrics()).when(mSession).getMetrics();
        lenient().doReturn(mFulfillmentModeSupplier).when(mSession).getFulfillmentModeSupplier();
        mInput.getRequestTypeSupplier()
                .addSyncObserverAndCallIfNonNull(mSessionFulfillmentSyncObserver);
        lenient()
                .when(mComposeboxQueryControllerBridge.addTabContext(any(), anyBoolean()))
                .thenAnswer(i -> "token-" + ((Tab) i.getArgument(0)).getId());
        lenient()
                .when(
                        mComposeboxQueryControllerBridge.addTabContextFromCache(
                                anyLong(), anyBoolean()))
                .thenAnswer(i -> "token-" + i.getArgument(0));
        DriveFilePickerClient.setInstanceForTesting(mDriveFilePickerClient);
        TabLoadingService.setInstanceForTesting(mTabLoadingService);
        lenient().doReturn(true).when(mDriveFilePickerClient).isAvailable(any(), any());
        lenient()
                .doReturn(Promise.fulfilled(List.of()))
                .when(mDriveFilePickerClient)
                .launchPicker(any(), any(), any(), anyBoolean());
        DriveDisclaimerBridgeJni.setInstanceForTesting(mDriveDisclaimerBridgeNatives);

        mInputStateSupplier.set(DEFAULT_INPUT_STATE);

        recreateMediator();

        // Start with no init calls.
        clearInvocations(mComposeboxQueryControllerBridge);
    }

    @After
    public void tearDown() {
        if (mResourceProvider != null) {
            mResourceProvider.destroy();
        }
    }

    private static InputStateBuilder createDefaultInputStateBuilder() {
        return new InputStateBuilder(DEFAULT_INPUT_STATE);
    }

    private void setInputState(InputStateBuilder builder) {
        mInputStateSupplier.set(builder.build());
    }

    private void setInputState(InputState inputState) {
        mInputStateSupplier.set(inputState);
    }

    private void createMediator() {
        if (mMediator != null) {
            mMediator.destroy();
        }
        mMediator =
                new FuseboxMediator(
                        mContext,
                        mWindowAndroid,
                        mModel,
                        mResourceProvider,
                        mTabModelSelectorSupplier,
                        mFuseboxStateSupplier,
                        mPopupStateSupplier,
                        mSnackbarManager,
                        mScrimManager,
                        SupplierUtils.ofNull(),
                        mBackPressManager,
                        mOnInteractionCompletedCallback,
                        mHasAttachmentsSupplier,
                        mUrlTextWrappingSupplier,
                        () -> mIsFuseboxGuidedTourModeActive);
    }

    /**
     * Configures the popup to use a collapsible "More options" accordion, placing AI Mode either
     * outside (pinned above) or inside the accordion section (via scrollable carousel).
     */
    private void setUpAccordionPopup(boolean aiModePinnedAbove) {
        OmniboxFeatures.setUseScrollableCarouselForTesting(!aiModePinnedAbove);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(true);
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
    }

    private boolean isAiModeHighlighted() {
        for (PopupButtonData data :
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST)) {
            if (data.protoId == ToolMode.TOOL_MODE_UNSPECIFIED) return data.highlighted;
        }
        for (PopupButtonData data : mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST)) {
            if (data.protoId == ToolMode.TOOL_MODE_UNSPECIFIED) return data.highlighted;
        }
        throw new IllegalArgumentException("AI Mode tool button not found");
    }

    private static HistogramWatcher expectTabPickerOutcome(
            @MobileFuseboxPickerOutcome int outcome) {
        return HistogramWatcher.newBuilder()
                .expectIntRecord(FuseboxMetrics.PICKER_OUTCOME_HISTOGRAM, outcome)
                .expectIntRecord(HISTOGRAM_PICKER_OUTCOME_TABS, outcome)
                .build();
    }

    private static InputState createPtmAndImageInputState() {
        return createPtmAndImageInputState(/* ptmMenuTooltip= */ "");
    }

    private static InputState createPtmAndImageInputState(String ptmMenuTooltip) {
        ToolConfig imageConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setMenuLabel("Create images")
                        .setChipLabel("Create images")
                        .build();
        ToolConfig ptmConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_GEMINI_PRO)
                        .setMenuLabel("PTM")
                        .setChipLabel("PTM Chip")
                        .setMenuTooltip(ptmMenuTooltip)
                        .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.PTM_TOOL).build())
                        .build();
        return new InputStateBuilder()
                .withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN, ToolMode.TOOL_MODE_GEMINI_PRO)
                .withToolConfigs(imageConfig, ptmConfig)
                .build();
    }

    private static HistogramWatcher expectNoTabPickerOutcome() {
        return HistogramWatcher.newBuilder()
                .expectNoRecords(FuseboxMetrics.PICKER_OUTCOME_HISTOGRAM)
                .expectNoRecords(HISTOGRAM_PICKER_OUTCOME_TABS)
                .build();
    }

    /* Useful for testing logic in the mediator's constructor. */
    private void recreateMediator() {
        createMediator();
        mMediator.beginInput(mSession);
    }

    private void setUpSearchInput(
            @FuseboxLayoutMode int layoutMode, @DisplayState int displayState) {
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, layoutMode);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mInput.setDisplayState(displayState);
        recreateMediator();
    }

    private void recreateMobileMediator() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        recreateMediator();
    }

    private void clickToolButton(@ToolMode int protoId) {
        getToolButton(protoId).onClicked.run();
    }

    private boolean isToolVisible(int protoId) {
        List<PopupButtonData> toolButtons =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        if (toolButtons == null) return false;
        for (PopupButtonData data : toolButtons) {
            if (data.protoId == protoId) {
                return true;
            }
        }
        return false;
    }

    private boolean isToolEnabled(int protoId) {
        List<PopupButtonData> toolButtons =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        if (toolButtons == null) return false;
        for (PopupButtonData data : toolButtons) {
            if (data.protoId == protoId) {
                return data.enabled;
            }
        }
        return false;
    }

    private void updateTestFulfillmentMode(@AutocompleteRequestType int type) {
        if (!ToolModeUtils.isAimRequest(type)) {
            mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        } else if (!OmniboxFeatures.isDynamicAimFulfillmentEnabled()) {
            mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        }
    }

    private PopupButtonData getToolButton(@ToolMode int protoId) {
        for (PopupButtonData data :
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST)) {
            if (data.protoId == protoId) {
                return data;
            }
        }
        for (PopupButtonData data : mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST)) {
            if (data.protoId == protoId) {
                return data;
            }
        }
        throw new IllegalArgumentException("Tool button not found for protoId: " + protoId);
    }

    private boolean hasSelectedModelButton() {
        for (PopupButtonData data : mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST)) {
            if (data.selected) {
                return true;
            }
        }
        return false;
    }

    private void addTabAttachment(Tab tab) {
        mMediator.uploadAndAddAttachment(
                FuseboxAttachment.forTab(
                        tab,
                        /* bypassTabCache= */ false,
                        FuseboxAttachmentButtonType.TAB_PICKER,
                        /* isSuggestedTab= */ false));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private FuseboxAttachment addAttachment(
            String title, String token, @FuseboxAttachmentType int attachmentType) {
        FuseboxAttachment attachment;
        switch (attachmentType) {
            case FuseboxAttachmentType.ATTACHMENT_TAB -> {
                Tab mockTab = mock(Tab.class);
                when(mockTab.getTitle()).thenReturn(title);
                when(mockTab.getId()).thenReturn(0);
                when(mComposeboxQueryControllerBridge.addTabContextFromCache(0, false))
                        .thenReturn(token);
                attachment =
                        FuseboxAttachment.forTab(
                                mockTab,
                                /* bypassTabCache= */ false,
                                FuseboxAttachmentButtonType.TAB_PICKER,
                                /* isSuggestedTab= */ false);
            }
            case FuseboxAttachmentType.ATTACHMENT_FILE -> {
                doReturn(token)
                        .when(mComposeboxQueryControllerBridge)
                        .addFile(eq(title), any(), any());
                attachment =
                        FuseboxAttachment.forFile(
                                title,
                                "image/",
                                SystemClock.elapsedRealtime(),
                                FuseboxAttachmentButtonType.FILES);
            }
            case FuseboxAttachmentType.ATTACHMENT_IMAGE -> {
                doReturn(token)
                        .when(mComposeboxQueryControllerBridge)
                        .addFile(eq(title), any(), any());
                attachment =
                        FuseboxAttachment.forImage(
                                /* thumbnail= */ null,
                                title,
                                "image/",
                                SystemClock.elapsedRealtime(),
                                FuseboxAttachmentButtonType.CAMERA);
            }
            case FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL -> {
                doReturn(token)
                        .when(mComposeboxQueryControllerBridge)
                        .addFile(eq(title), any(), any());
                attachment =
                        FuseboxAttachment.forImageNoThumbnail(
                                title,
                                "image/",
                                SystemClock.elapsedRealtime(),
                                FuseboxAttachmentButtonType.CAMERA);
            }
            case FuseboxAttachmentType.ATTACHMENT_PDF -> {
                doReturn(token)
                        .when(mComposeboxQueryControllerBridge)
                        .addFile(eq(title), any(), any());
                attachment =
                        FuseboxAttachment.forPdf(
                                title,
                                "application/pdf",
                                SystemClock.elapsedRealtime(),
                                FuseboxAttachmentButtonType.FILES);
            }
            default -> throw new UnsupportedOperationException();
        }

        if (attachmentType == FuseboxAttachmentType.ATTACHMENT_TAB) {
            mMediator.uploadAndAddAttachment(attachment);
        } else {
            mMediator.uploadAndAddFile(attachment, new byte[0]);
        }
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mHasAttachmentsSupplier.get());
        return attachment;
    }

    private Tab mockTab(int id) {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(id);
        when(tab.getTitle()).thenReturn("Tab " + id);
        mTabMap.put(id, tab);
        return tab;
    }

    private Tab mockTab(int id, boolean webContentsReady) {
        return mockTab(id);
    }

    private Tab mockTab(int id, GURL url) {
        Tab t = mockTab(id);
        when(t.getUrl()).thenReturn(url);
        when(t.isInitialized()).thenReturn(true);
        lenient().when(t.getTimestampMillis()).thenReturn(id * 100L);
        lenient().when(t.getWebContents()).thenReturn(mWebContents);
        return t;
    }

    private Intent createTabPickerResultIntent(List<Integer> tabIds) {
        Intent data = new Intent();
        data.putIntegerArrayListExtra(
                ChromeItemPickerExtras.EXTRA_ATTACHMENT_TAB_IDS, new ArrayList<>(tabIds));
        return data;
    }

    private void setDriveConsentStatus(@DisclaimerStatus int status) {
        runWithValue(/* index= */ 1, status)
                .when(mDriveDisclaimerBridgeNatives)
                .checkConsentStatus(any(), any());
    }

    private void recreateMediatorWithDriveAndPdfAllowed() {
        recreateMediator();
        setInputState(
                new InputStateBuilder()
                        .withAllowedInputTypes(
                                InputType.INPUT_TYPE_LENS_FILE, InputType.INPUT_TYPE_DRIVE)
                        .build());
    }

    private static InputTypeConfig createLabelConfig(@InputSource int source, String label) {
        return InputTypeConfig.newBuilder().setInputSourceValue(source).setMenuLabel(label).build();
    }

    private void setCustomAttachmentLabelsInputState() {
        setInputState(
                new InputStateBuilder()
                        .withAllowedInputTypes(
                                InputType.INPUT_TYPE_LENS_FILE, InputType.INPUT_TYPE_DRIVE)
                        .withInputTypeConfigs(
                                createLabelConfig(InputSource.INPUT_SOURCE_CAMERA, "Snap photo"),
                                createLabelConfig(InputSource.INPUT_SOURCE_GALLERY, "Photos"),
                                createLabelConfig(InputSource.INPUT_SOURCE_FILE_PICKER, "Docs"),
                                createLabelConfig(InputSource.INPUT_SOURCE_DRIVE, "Cloud Drive")));
    }

    private void swapToFreshSessionWithNullInputState() {
        mMediator.endInput();
        doReturn(ObservableSuppliers.createMonotonic())
                .when(mComposeboxQueryControllerBridge)
                .getInputStateSupplier();
        mMediator.beginInput(mSession);
    }

    private void assertDefaultPhoneAttachmentLabels() {
        assertEquals(
                mContext.getString(R.string.photo_picker_camera),
                mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_TEXT));
        assertEquals(
                mContext.getString(R.string.omnibox_navattach_gallery),
                mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_TEXT));
        assertEquals(
                mContext.getString(R.string.omnibox_navattach_files),
                mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_TEXT));
        assertEquals(
                mContext.getString(R.string.omnibox_navattach_drive),
                mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_TEXT));
    }

    private static InputTypeConfig createIconConfig(
            @InputSource int source, @IconResourceIds int iconId) {
        return InputTypeConfig.newBuilder()
                .setInputSourceValue(source)
                .setIcon(Icon.newBuilder().setIconIdValue(iconId))
                .build();
    }

    private void setCustomAttachmentIconsInputState() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(
                                InputType.INPUT_TYPE_LENS_IMAGE,
                                InputType.INPUT_TYPE_LENS_FILE,
                                InputType.INPUT_TYPE_DRIVE)
                        .withInputTypeConfigs(
                                createIconConfig(
                                        InputSource.INPUT_SOURCE_CAMERA, IconResourceIds.BOLT),
                                createIconConfig(
                                        InputSource.INPUT_SOURCE_GALLERY, IconResourceIds.ACUTE),
                                createIconConfig(
                                        InputSource.INPUT_SOURCE_FILE_PICKER,
                                        IconResourceIds.TIMER),
                                createIconConfig(
                                        InputSource.INPUT_SOURCE_DRIVE, IconResourceIds.GLOBE)));
    }

    private void assertDefaultAttachmentIcons() {
        assertEquals(
                R.drawable.photo_camera_24dp,
                mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_ICON));
        assertEquals(
                R.drawable.add_photo_alternate_24dp,
                mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_ICON));
        assertEquals(
                R.drawable.ic_attach_file_24dp,
                mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_ICON));
        assertEquals(
                R.drawable.gs_drive_vd_theme_24,
                mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_ICON));
    }

    /**
     * Mirrors the production wiring where dismissing the popup completes the interaction, and
     * LocationBarMediator ends the input session synchronously from that callback.
     */
    private void endInputWhenPopupDismissed() {
        mModel.addObserver(
                (source, key) -> {
                    if (key == FuseboxProperties.POPUP_STATE
                            && mModel.get(FuseboxProperties.POPUP_STATE) == PopupState.HIDDEN) {
                        mMediator.onPopupDismissed();
                    }
                });
        doRunnable(() -> mMediator.endInput())
                .when(mOnInteractionCompletedCallback)
                .onResult(anyBoolean());
    }

    @Test
    public void testDestroy() {
        mInput.getRequestTypeSupplier().removeObserver(mSessionFulfillmentSyncObserver);
        doReturn(mFuseboxAttachmentModelList).when(mSession).getFuseboxAttachmentModelList();
        recreateMediator();

        assertTrue(mInput.getRequestTypeSupplier().hasObservers());
        verify(mFuseboxAttachmentModelList).addObserver(any());

        mMediator.destroy();

        assertFalse(mInput.getRequestTypeSupplier().hasObservers());
        verify(mFuseboxAttachmentModelList).removeObserver(any());
    }

    @Test
    public void endInput_destroysPreviousAdapter() {
        when(mFuseboxAttachmentModelList.createAdapter(any())).thenReturn(mMockAdapter);
        doReturn(mFuseboxAttachmentModelList).when(mSession).getFuseboxAttachmentModelList();
        recreateMediator();
        assertEquals(mMockAdapter, mModel.get(FuseboxProperties.ADAPTER));

        mMediator.endInput();

        verify(mMockAdapter).destroy();
        assertNull(mModel.get(FuseboxProperties.ADAPTER));
    }

    @Test
    public void initialState_isDisabled() {
        mMediator.endInput();
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void testAutocompleteStateChange_updatesFuseboxState() {
        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        recreateMediator();
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setAutocompleteState(AutocompleteState.ENABLED);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void beginInput_withStandbyNoFocusState_isDisabled() {
        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        recreateMediator();
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void testBeginInput_FuseboxPopup_ShowsPopup() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);

        mMediator.endInput();
        mMediator.beginInput(mSession);

        assertNotEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void beginInput_isNotDisabled() {
        assertNotEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void startInAiMode_isExpanded() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        recreateMediator();
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_desktopPlatform_conventional_emptyModelList_isCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_desktopPlatform_nonConventional_emptyModelList_isExpanded() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        recreateMediator();

        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void plusButtonBackground_aiModePopover() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        recreateMediator();

        assertEquals(
                BackgroundStyle.ALWAYS_VISIBLE_WIDE,
                mModel.get(FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE));
    }

    @Test
    public void plusButtonBackground_imageGenPopover() {
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        recreateMediator();

        assertEquals(
                BackgroundStyle.INTERACT_ONLY_SMALL,
                mModel.get(FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE));
    }

    @Test
    public void plusButtonBackground_aiModeToolbar() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR);
        recreateMediator();

        assertEquals(
                BackgroundStyle.INTERACT_ONLY_SMALL,
                mModel.get(FuseboxProperties.PLUS_BUTTON_BACKGROUND_STYLE));
    }

    @Test
    public void updateFuseboxState_desktopPlatform_nonEmptyModelList_isExpanded() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();

        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_IMAGE);

        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void testClickRequestTypeChip_transitionsToCompactWhenHasAttachments() {
        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_notDesktop_textWrapping_isExpanded() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        recreateMediator();

        mUrlTextWrappingSupplier.set(true);

        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_popover_textWrapping_remainsCompact() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        recreateMediator();

        mUrlTextWrappingSupplier.set(true);

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void updateFuseboxState_dynamicAim_popoverSearch_followsPopoverVisibility() {
        setUpSearchInput(FuseboxLayoutMode.SUGGESTIONS_POPOVER, DisplayState.WEBSITE);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));

        mInput.setDisplayState(DisplayState.DRAFTING);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));

        mInput.setDisplayState(DisplayState.SUGGESTIONS);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertTrue(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());

        mInput.setDisplayState(DisplayState.DRAFTING);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));

        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void updateFuseboxState_dynamicAimDisabled_popoverSuggestions_search_hidesPlusButton() {
        setUpSearchInput(FuseboxLayoutMode.SUGGESTIONS_POPOVER, DisplayState.SUGGESTIONS);

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void updateFuseboxState_dynamicAim_toolbarSuggestions_search_hidesPlusButton() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        setUpSearchInput(FuseboxLayoutMode.TOOLBAR, DisplayState.SUGGESTIONS);

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.PLUS_BUTTON_VISIBLE));
        assertEquals(
                AnchoringMode.TOOLBAR_SINGLE_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
    }

    @Test
    public void updateFuseboxState_urlTextWrappingSupplier_updatesState() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mUrlTextWrappingSupplier.set(true);
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mUrlTextWrappingSupplier.set(false);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void constructor_doesNotResetFuseboxStateBeforeBeginInput() {
        mMediator.destroy();
        mMediator = null;
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);

        createMediator();

        assertEquals(FuseboxState.COMPACT, mFuseboxStateSupplier.get().intValue());
    }

    @Test
    public void updateFuseboxState_notDesktop_notSearchRequest_isExpanded() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        recreateMediator();

        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_standby_isCompact() {
        mInput.setAutocompleteState(AutocompleteState.STANDBY);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_standbyNoFocus_isDisabled() {
        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        recreateMediator();

        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_phone_draftingNoFocus_isDisabled() {
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        recreateMediator();

        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_phone_drafting_isCompact() {
        mInput.setDisplayState(DisplayState.DRAFTING);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateFuseboxState_phone_aiMode_drafting_isCompact() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mInput.setDisplayState(DisplayState.DRAFTING);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void updateFuseboxState_tablet_draftingNoFocus_isDisabled() {
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        recreateMediator();

        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void updateFuseboxState_tablet_drafting_isCompact() {
        mInput.setDisplayState(DisplayState.DRAFTING);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void updateFuseboxState_tablet_aiMode_drafting_isCompact() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mInput.setDisplayState(DisplayState.DRAFTING);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void updateAnchoringMode_suggestionsPopover_anchoringModeIsPopover() {
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        recreateMediator();

        assertEquals(AnchoringMode.POPOVER, mModel.get(FuseboxProperties.ANCHORING_MODE));
    }

    @Test
    public void updateAnchoringMode_toolbarMode_compactOrDisabled_anchoringModeIsSingleLine() {
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR);
        mInput.setAutocompleteState(AutocompleteState.STANDBY);
        recreateMediator();

        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertEquals(
                AnchoringMode.TOOLBAR_SINGLE_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));

        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        recreateMediator();

        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertEquals(
                AnchoringMode.TOOLBAR_SINGLE_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
    }

    @Test
    public void updateAnchoringMode_toolbarMode_expanded_anchoringModeIsMultiLine() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mModel.set(FuseboxProperties.FUSEBOX_LAYOUT_MODE, FuseboxLayoutMode.TOOLBAR);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        recreateMediator();

        mUrlTextWrappingSupplier.set(true);

        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertEquals(
                AnchoringMode.TOOLBAR_MULTI_LINE, mModel.get(FuseboxProperties.ANCHORING_MODE));
    }

    @Test
    public void updateFuseboxState_setsRequestTypeButtonVisible_true() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        recreateMediator();

        assertTrue(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
    }

    @Test
    public void updateFuseboxState_setsRequestTypeButtonVisible_false_conventional() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        recreateMediator();

        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
    }

    @Test
    public void updateFuseboxState_setsRequestTypeButtonVisible_false_desktopAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        recreateMediator();

        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
    }

    @Test
    public void updateFuseboxState_setsRequestTypeButtonVisible_false_standby() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mInput.setAutocompleteState(AutocompleteState.STANDBY);
        recreateMediator();

        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
    }

    @Test
    public void endInput_clearsState() {
        assertNotEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertTrue(mHasAttachmentsSupplier.get());

        mMediator.endInput();
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mHasAttachmentsSupplier.get());
    }

    @Test
    public void onPlusButtonClicked_togglePopup() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        Runnable runnable = mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED);
        assertNotNull(runnable);

        // Show popup.
        runnable.run();
        assertEquals(PopupState.FLOATING, mModel.get(FuseboxProperties.POPUP_STATE));

        // Hide popup.
        runnable.run();
        assertEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void onPlusButtonClicked_updatesPopupStateSupplier() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        assertEquals(PopupState.HIDDEN, mPopupStateSupplier.get().intValue());
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertEquals(PopupState.FLOATING, mPopupStateSupplier.get().intValue());
    }

    @Test
    public void testPopupShowHide_triggersScrim() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        recreateMediator();
        Runnable runnable = mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED);
        assertNotNull(runnable);

        // Show popup.
        runnable.run();
        verify(mScrimManager).showScrim(mScrimModelCaptor.capture());
        PropertyModel scrimModel = mScrimModelCaptor.getValue();
        assertNull(scrimModel.get(ScrimProperties.BACKGROUND_COLOR));
        assertTrue(scrimModel.get(ScrimProperties.AFFECTS_STATUS_BAR));

        // Hide popup.
        runnable.run();
        verify(mScrimManager).hideScrim(scrimModel, /* animate= */ true);
    }

    @Test
    public void testDoubleBeginInput_doesNotRecreateScrim() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        verify(mScrimManager).showScrim(any());
        clearInvocations(mScrimManager);

        // Trigger second beginInput on the same mediator (simulating double tap from ntp fakebox).
        mMediator.beginInput(mSession);

        verify(mScrimManager, never()).hideScrim(any(), anyBoolean());
        verify(mScrimManager, never()).showScrim(any());
    }

    @Test
    public void testDoubleBeginInput_doesNotReapplyPopupState() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        mPopupStateSupplier.addSyncObserverAndCallIfNonNull(mPopupStateObserver);
        verify(mPopupStateObserver).onResult(PopupState.FLOATING);
        clearInvocations(mPopupStateObserver);

        // Trigger second beginInput on the same mediator.
        mMediator.beginInput(mSession);

        verify(mPopupStateObserver, never()).onResult(any());
    }

    @Test
    public void ntpPlusButtonTap_recordsPopupShownMetricsAndIphEvent() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, true)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.GALLERY)
                        .allowExtraRecordsForHistogramsAbove()
                        .build();
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);

        recreateMediator();

        assertNotEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        histogramWatcher.assertExpected();
        verify(mTracker).notifyEvent(EventConstants.FUSEBOX_ATTACHMENT_POPUP_USED);
    }

    @Test
    public void plusButtonToggle_recordsShownOnceAndHiddenOnce() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, true)
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, false)
                        .build();

        mMediator.onPlusButtonClicked();
        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
        verify(mTracker).notifyEvent(EventConstants.FUSEBOX_ATTACHMENT_POPUP_USED);
    }

    @Test
    public void testPopupShowHide_floatingMode_triggersTransparentScrim() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        recreateMediator();
        Runnable runnable = mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED);
        assertNotNull(runnable);

        // Show popup.
        runnable.run();
        verify(mScrimManager).showScrim(mScrimModelCaptor.capture());
        PropertyModel scrimModel = mScrimModelCaptor.getValue();
        assertEquals(Color.TRANSPARENT, (int) scrimModel.get(ScrimProperties.BACKGROUND_COLOR));
        assertFalse(scrimModel.get(ScrimProperties.AFFECTS_STATUS_BAR));
        assertNotNull(scrimModel.get(ScrimProperties.CLICK_DELEGATE));

        // Hide popup.
        runnable.run();
        verify(mScrimManager).hideScrim(scrimModel, /* animate= */ true);
    }

    @Test
    public void testPopupShowHide_desktopPlatform_usesFloatingMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        recreateMediator();
        Runnable runnable = mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED);
        assertNotNull(runnable);

        // Show popup.
        runnable.run();
        assertEquals(PopupState.FLOATING, (int) mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void moreOptionsVisible_accordionDisabled_isGone() {
        OmniboxFeatures.setUseAccordionForTesting(false);
        recreateMediator();

        assertFalse(mModel.get(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
    }

    @Test
    public void moreOptionsVisible_accordionEnabled_isVisible() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();

        assertTrue(mModel.get(FuseboxProperties.POPUP_MORE_OPTIONS_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
    }

    @Test
    public void testEndInput_DismissesPopup() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ false);
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertEquals(PopupState.FLOATING, (int) mModel.get(FuseboxProperties.POPUP_STATE));

        mMediator.endInput();
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void handleHidePopup_popupShowing_hidesAndReturnsTrue() {
        mMediator.onPlusButtonClicked();

        assertTrue(mMediator.handleHidePopup());
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void handleHidePopup_popupHidden_returnsFalse() {
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.HIDDEN);

        assertFalse(mMediator.handleHidePopup());
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void testOnPopupDismissed_noItemSelected_notifiesInteractionCompletedFalse() {
        mMediator.onPlusButtonClicked();
        mMediator.onPopupDismissed();

        assertEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testOnPopupDismissed_itemSelected_notifiesInteractionCompletedTrue() {
        mMediator.onPlusButtonClicked();
        clickToolButton(ToolMode.TOOL_MODE_CANVAS);
        clearInvocations(mOnInteractionCompletedCallback);

        mMediator.onPopupDismissed();

        assertEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mOnInteractionCompletedCallback).onResult(true);
    }

    @Test
    public void testOnPopupDismissed_pickerPending_doesNotNotifyInteractionCompleted() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();
        mModel.set(FuseboxProperties.POPUP_STATE, PopupState.FLOATING);

        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        assertTrue(mMediator.isPickerPendingForTesting());
        clearInvocations(mOnInteractionCompletedCallback);

        mMediator.onPopupDismissed();

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void plusButtonToggleClose_ntpPlusMenu_sessionEndedByPopupDismiss_doesNotCrash() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();
        assertNotEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        endInputWhenPopupDismissed();
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, false)
                        .build();

        // Toolbar plus button tapped while the NTP plus menu is open.
        mMediator.onPlusButtonClicked();

        verify(mOnInteractionCompletedCallback).onResult(false);
        histogramWatcher.assertExpected();
    }

    @Test
    public void popupToolButtonClicked_sessionEndedByPopupDismiss_doesNotCrash() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();
        endInputWhenPopupDismissed();

        clickToolButton(ToolMode.TOOL_MODE_CANVAS);

        verify(mOnInteractionCompletedCallback).onResult(true);
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void popupModelButtonClicked_sessionEndedByPopupDismiss_doesNotCrash() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();
        endInputWhenPopupDismissed();

        mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).get(0).onClicked.run();

        verify(mOnInteractionCompletedCallback).onResult(true);
        verify(mComposeboxQueryControllerBridge, never()).setActiveModel(anyInt());
    }

    @Test
    public void popupAttachCurrentTab_sessionEndedByPopupDismiss_doesNotCrash() {
        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(new GURL("https://www.google.com")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isInitialized();
        doReturn(mWebContents).when(mTab1).getWebContents();
        doReturn(mRenderWidgetHostView).when(mWebContents).getRenderWidgetHostView();
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();
        endInputWhenPopupDismissed();

        mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_CLICKED).run();

        verify(mOnInteractionCompletedCallback).onResult(true);
        verify(mComposeboxQueryControllerBridge, never()).addTabContext(any(), anyBoolean());
    }

    @Test
    public void testBackPressHandler() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        recreateMediator();
        verify(mBackPressManager).addHandler(mMediator, BackPressHandler.Type.FUSEBOX_POPUP);

        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());

        // Show popup toggles supplier to true.
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());

        // Handle back press hides popup and returns SUCCESS.
        assertEquals(BackPressResult.SUCCESS, mMediator.handleBackPress());
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));

        mMediator.destroy();
        verify(mBackPressManager).removeHandler(mMediator);
    }

    @Test
    public void testBackPressHandler_inactive_returnsFailure() {
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mMediator.handleBackPress());
    }

    @Test
    public void popupItemSelectedMetric_closedWithoutSelection_recordsFalse() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, false)
                        .build();

        // Opens the popup.
        mMediator.onPlusButtonClicked();

        // Closes it without selecting anything.
        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
    }

    @Test
    public void popupItemSelectedMetric_itemTapped_recordsTrue() {
        doReturn(true).when(mWindowAndroid).hasPermission(any());
        mMediator.onPlusButtonClicked();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, true)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, true)
                        .build();
        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();

        histogramWatcher.assertExpected();
    }

    @Test
    public void popupItemSelectedMetric_moreOptionsThenBackPress_recordsFalse() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, false)
                        .build();
        mModel.get(FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED).run();
        assertEquals(BackPressResult.SUCCESS, mMediator.handleBackPress());

        histogramWatcher.assertExpected();
    }

    @Test
    public void popupItemSelectedMetric_resetsWhenPopupReopened() {
        doReturn(true).when(mWindowAndroid).hasPermission(any());
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, true)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, true)
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, false)
                        .build();

        // First open: select an item.
        mMediator.onPlusButtonClicked();
        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();
        // Second open: dismiss without selecting.
        mMediator.onPlusButtonClicked();
        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
        assertFalse(mMediator.wasPopupItemSelected());
    }

    @Test
    public void popupItemSelectedMetric_ntpFocus_omniboxPlusButtonTap_recordsOmniboxSlice() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP);
        recreateMediator();
        mMediator.onPlusButtonClicked();
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(
                                HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON, false)
                        .expectNoRecords(HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON)
                        .build();

        // Dismiss popup.
        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
    }

    @Test
    public void popupItemSelectedMetric_ntpPlusButtonTap_recordsNtpPlusButtonSlice() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED, false)
                        .expectBooleanRecord(HISTOGRAM_POPUP_ITEM_SELECTED_NTP_PLUS_BUTTON, false)
                        .expectNoRecords(HISTOGRAM_POPUP_ITEM_SELECTED_OMNIBOX_PLUS_BUTTON)
                        .build();

        // Dismiss popup.
        mMediator.endInput();

        histogramWatcher.assertExpected();
    }

    @Test
    public void popupAddsTabs() {
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));
        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn("Title1").when(mTab1).getTitle();
        doReturn(new GURL("https://www.google.com")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isInitialized();
        doReturn(mWebContents).when(mTab1).getWebContents();
        doReturn(mRenderWidgetHostView).when(mWebContents).getRenderWidgetHostView();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));
        assertNonNull(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON));

        OmniboxFeatures.sAllowCurrentTab.setForTesting(/* overrideValue= */ false);
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));

        OmniboxFeatures.sAllowCurrentTab.setForTesting(/* overrideValue= */ true);
        doReturn(null).when(mTabFaviconFactory).apply(any());
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));
        assertNull(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_FAVICON));

        doReturn("token").when(mComposeboxQueryControllerBridge).addTabContext(mTab1, false);
        assertFalse(mMediator.wasPopupItemSelected());
        mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_CLICKED).run();
        assertTrue(mMediator.wasPopupItemSelected());
        verify(mComposeboxQueryControllerBridge).addTabContext(mTab1, false);

        doReturn(mTab2).when(mTabModelSelector).getCurrentTab();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_contextMenu_showsBoth() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(false);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_noPinnedTools_hidesBoth() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(false);
        when(mComposeboxQueryControllerBridge.getInputStateSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic());
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_bottomSheet_hidesBottom() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        OmniboxFeatures.setUseCarouselForTesting(/* value= */ true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(/* value= */ false);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_scrollableCarousel_hidesBoth() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        OmniboxFeatures.setUseCarouselForTesting(/* value= */ true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(/* value= */ true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_variationsDisabled_hidesBoth() {
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void pinnedSectionDividers_desktop_hidesBoth() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_TOP_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_PINNED_SECTION_BOTTOM_DIVIDER_VISIBLE));
    }

    @Test
    public void onCameraClicked_permissionGranted_launchesCamera() {
        doReturn(true).when(mWindowAndroid).hasPermission(any());

        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();

        verify(mWindowAndroid).showCancelableIntent(any(Intent.class), any(), any());
        verify(mWindowAndroid, never()).requestPermissions(any(), any());
    }

    @Test
    public void onCameraClicked_permissionDenied_requestsPermission() {
        doReturn(false).when(mWindowAndroid).hasPermission(any());

        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();

        verify(mWindowAndroid, never()).showCancelableIntent(any(Intent.class), any(), any());
        verify(mWindowAndroid).requestPermissions(any(), any());
    }

    @Test
    public void addAttachment_addAttachment_success() {
        // Success is captured with a valid unique token.
        doReturn("123").when(mComposeboxQueryControllerBridge).addFile(any(), any(), any());
        byte[] byteArray = new byte[] {1, 2, 3};
        FuseboxAttachment attachment =
                FuseboxAttachment.forFile(
                        "title",
                        "image",
                        SystemClock.elapsedRealtime(),
                        FuseboxAttachmentButtonType.FILES);
        mMediator.uploadAndAddFile(attachment, byteArray);
        assertTrue(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertTrue(mHasAttachmentsSupplier.get());
        verify(mComposeboxQueryControllerBridge).addFile("title", "image", byteArray);
    }

    @Test
    public void addAttachment_addAttachment_failure() {
        // Failure: no token.
        doReturn(null).when(mComposeboxQueryControllerBridge).addFile(any(), any(), any());
        byte[] byteArray = new byte[] {1, 2, 3};
        FuseboxAttachment attachment =
                FuseboxAttachment.forFile(
                        "title",
                        "image",
                        SystemClock.elapsedRealtime(),
                        FuseboxAttachmentButtonType.FILES);
        mMediator.uploadAndAddFile(attachment, byteArray);
        assertFalse(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertFalse(mHasAttachmentsSupplier.get());
    }

    @Test
    public void attachmentsVisibility_hiddenWhenInStandbyNoFocus() {
        addAttachment("title", "token1", FuseboxAttachmentType.ATTACHMENT_TAB);
        assertTrue(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));

        mInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        assertFalse(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertEquals(FuseboxState.DISABLED, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setAutocompleteState(AutocompleteState.ENABLED);
        assertTrue(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void dedicatedButton_clearsAttachmentsAndAbandonsSession() {
        addAttachment("title", "token1", FuseboxAttachmentType.ATTACHMENT_TAB);
        assertEquals(AutocompleteRequestType.AI_MODE, mModel.get(FuseboxProperties.REQUEST_TYPE));

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        assertEquals(AutocompleteRequestType.SEARCH, mModel.get(FuseboxProperties.REQUEST_TYPE));
        assertEquals(0, mAttachments.size());
    }

    @Test
    public void dedicatedButton_startsSession() {
        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        verify(mComposeboxQueryControllerBridge, never()).notifySessionStarted();
        assertEquals(
                AutocompleteRequestType.AI_MODE, (int) mModel.get(FuseboxProperties.REQUEST_TYPE));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void activateAiMode_fromToolMenu_recordsMetrics() {
        mMediator.onPlusButtonClicked();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.ToolButtonSelected", ToolMode.TOOL_MODE_UNSPECIFIED);
        clickToolButton(ToolMode.TOOL_MODE_UNSPECIFIED);
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void clickSelectedTool_transitionsToSearchMode() {
        mMediator.onPlusButtonClicked();

        // Initially in Search mode.
        assertEquals(
                AutocompleteRequestType.SEARCH, (int) mModel.get(FuseboxProperties.REQUEST_TYPE));

        clickToolButton(ToolMode.TOOL_MODE_UNSPECIFIED);
        assertEquals(
                AutocompleteRequestType.AI_MODE, (int) mModel.get(FuseboxProperties.REQUEST_TYPE));

        mMediator.onPlusButtonClicked();
        clickToolButton(ToolMode.TOOL_MODE_UNSPECIFIED);
        assertEquals(
                AutocompleteRequestType.SEARCH, (int) mModel.get(FuseboxProperties.REQUEST_TYPE));
    }

    @Test
    public void addAttachment_takesEffectInSearchMode() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        addAttachment("title1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(
                AutocompleteRequestType.AI_MODE, (int) mModel.get(FuseboxProperties.REQUEST_TYPE));
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void addAttachment_doesNotAlterCurrentCustomMode() {
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        addAttachment("title1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(
                AutocompleteRequestType.IMAGE_GENERATION,
                mModel.get(FuseboxProperties.REQUEST_TYPE));
        assertEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
    }

    @Test
    public void testUpdateVisualsForState_colorScheme() {
        mMediator.updateVisualsForState(BrandedColorScheme.APP_DEFAULT);
        assertEquals(BrandedColorScheme.APP_DEFAULT, mModel.get(FuseboxProperties.COLOR_SCHEME));

        mMediator.updateVisualsForState(BrandedColorScheme.INCOGNITO);
        assertEquals(BrandedColorScheme.INCOGNITO, mModel.get(FuseboxProperties.COLOR_SCHEME));

        mMediator.updateVisualsForState(BrandedColorScheme.LIGHT_BRANDED_THEME);
        assertEquals(BrandedColorScheme.APP_DEFAULT, mModel.get(FuseboxProperties.COLOR_SCHEME));

        mMediator.updateVisualsForState(BrandedColorScheme.DARK_BRANDED_THEME);
        assertEquals(BrandedColorScheme.APP_DEFAULT, mModel.get(FuseboxProperties.COLOR_SCHEME));
    }

    @Test
    public void onPlusButtonClicked_fileInputAllowed_showsFileButton() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_LENS_FILE));
        mMediator.onPlusButtonClicked();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
    }

    @Test
    public void onPlusButtonClicked_fileInputNotAllowed_hidesFileButton() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_LENS_IMAGE));
        mMediator.onPlusButtonClicked();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testGalleryIntent_extraAllowMultiple() {
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        assertTrue(mMediator.wasPopupItemSelected());
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        assertTrue(intent.getBooleanExtra(Intent.EXTRA_ALLOW_MULTIPLE, /* defaultValue= */ false));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGalleryIntent_extraPickImagesMax() {
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        assertEquals(
                FuseboxAttachmentModelList.MAX_ATTACHMENTS,
                intent.getIntExtra(MediaStore.EXTRA_PICK_IMAGES_MAX, /* defaultValue= */ -1));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testGalleryIntent_extraAllowMultiple_duringCreateImage() {
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        assertTrue(intent.getBooleanExtra(Intent.EXTRA_ALLOW_MULTIPLE, /* defaultValue= */ false));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGalleryIntent_extraPickImagesMax_duringCreateImage() {
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        assertEquals(
                FuseboxAttachmentModelList.MAX_ATTACHMENTS,
                intent.getIntExtra(MediaStore.EXTRA_PICK_IMAGES_MAX, /* defaultValue= */ -1));
    }

    @Test
    public void onImagePickerClicked_setsMimeType() {
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        assertEquals(MimeTypeUtils.IMAGE_ANY_MIME_TYPE, mIntentCaptor.getValue().getType());
    }

    @Test
    public void onFilePickerClicked_allFilesOff_setsCorrectMimeType() {
        FeatureOverrides.overrideFlag(ChromeFeatureList.LENS_SEND_RAW_FILE_MEDIA_TYPES, false);
        mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        assertEquals(MimeTypeUtils.PDF_MIME_TYPE, mIntentCaptor.getValue().getType());
    }

    @Test
    public void onFilePickerClicked_allFilesOn_setsCorrectMimeType() {
        FeatureOverrides.overrideFlag(ChromeFeatureList.LENS_SEND_RAW_FILE_MEDIA_TYPES, true);
        mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_CLICKED).run();
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        assertEquals(MimeTypeUtils.ALL_FILE_TYPES_MIME_TYPE, mIntentCaptor.getValue().getType());
    }

    @Test
    public void onDrivePickerClicked_hidesPopupAndNotifiesMetrics() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AttachmentButtonUsed",
                        FuseboxAttachmentButtonType.DRIVE_FILES);

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();

        assertTrue(mMediator.wasPopupItemSelected());
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        watcher.assertExpected();
    }

    @Test
    public void onDrivePickerClicked_pickerSuccess_attachesDriveFile() {
        setDriveConsentStatus(DisclaimerStatus.ACCEPTED);
        DriveAttachmentMetadata metadata =
                new DriveAttachmentMetadata(
                        "drive_id",
                        /* resourceKey= */ null,
                        "Test Doc",
                        DriveIconUtils.MIME_TYPE_GOOGLE_DOCS);
        doReturn(Promise.fulfilled(List.of(metadata)))
                .when(mDriveFilePickerClient)
                .launchPicker(mWindowAndroid, mProfile, null, true);
        doReturn("token123")
                .when(mComposeboxQueryControllerBridge)
                .addDriveFile("drive_id", null, "Test Doc", DriveIconUtils.MIME_TYPE_GOOGLE_DOCS);

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        ShadowLooper.idleMainLooper();

        assertTrue(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertEquals(1, mAttachments.size());
        assertEquals("Test Doc", mAttachments.get(0).title);
    }

    @Test
    public void onDrivePickerClicked_pickerMultipleFiles_attachesAllInOrder() {
        setDriveConsentStatus(DisclaimerStatus.ACCEPTED);
        var first = new DriveAttachmentMetadata("id_1", null, "Doc 1", "application/pdf");
        var second = new DriveAttachmentMetadata("id_2", null, "Doc 2", "application/pdf");
        doReturn(Promise.fulfilled(List.of(first, second)))
                .when(mDriveFilePickerClient)
                .launchPicker(mWindowAndroid, mProfile, null, true);
        doReturn("token1")
                .when(mComposeboxQueryControllerBridge)
                .addDriveFile(eq("id_1"), any(), any(), any());
        doReturn("token2")
                .when(mComposeboxQueryControllerBridge)
                .addDriveFile(eq("id_2"), any(), any(), any());

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        ShadowLooper.idleMainLooper();

        assertEquals(2, mAttachments.size());
        assertEquals("Doc 1", mAttachments.get(0).title);
        assertEquals("Doc 2", mAttachments.get(1).title);
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void onDrivePickerClicked_filesExceedLimit_showsLimitSnackbar() {
        setDriveConsentStatus(DisclaimerStatus.ACCEPTED);
        List<DriveAttachmentMetadata> files = new ArrayList<>();
        for (int i = 0; i < FuseboxAttachmentModelList.MAX_ATTACHMENTS + 1; i++) {
            files.add(new DriveAttachmentMetadata("id_" + i, null, "Doc " + i, "application/pdf"));
        }
        doReturn(Promise.fulfilled(files))
                .when(mDriveFilePickerClient)
                .launchPicker(mWindowAndroid, mProfile, null, true);
        doReturn("token")
                .when(mComposeboxQueryControllerBridge)
                .addDriveFile(any(), any(), any(), any());

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        ShadowLooper.idleMainLooper();

        assertEquals(FuseboxAttachmentModelList.MAX_ATTACHMENTS, mAttachments.size());
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void onDrivePickerClicked_pickerCanceled_handlesPickerCanceled() {
        setDriveConsentStatus(DisclaimerStatus.ACCEPTED);
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        ShadowLooper.idleMainLooper();

        assertFalse(mModel.get(FuseboxProperties.ATTACHMENTS_VISIBLE));
        assertEquals(0, mAttachments.size());
        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void onDrivePickerClicked_consentRestricted_cancelsWithoutPicker() {
        setDriveConsentStatus(DisclaimerStatus.RESTRICTED);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.PickerOutcome.Drive",
                                MobileFuseboxPickerOutcome.PERMISSION_DENIED)
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.Drive.PermissionDeniedReason",
                                DrivePermissionDeniedReason.ACCOUNT_RESTRICTED)
                        .build();

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();

        verify(mDriveFilePickerClient, never()).launchPicker(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    public void onDrivePickerClicked_consentNotAccepted_cancelsWithoutPicker() {
        setDriveConsentStatus(DisclaimerStatus.NOT_ACCEPTED);

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();

        verify(mDriveFilePickerClient, never()).launchPicker(any(), any(), any(), anyBoolean());
    }

    @Test
    public void onDrivePickerClicked_alreadyUnfocused_launchesPicker() {
        // Sessions begun without focus (e.g. the NTP Plus button) start in DRAFTING_NO_FOCUS.
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        setDriveConsentStatus(DisclaimerStatus.ACCEPTED);

        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();

        verify(mDriveFilePickerClient).launchPicker(any(), any(), any(), anyBoolean());
    }

    @Test
    public void onDrivePickerClicked_focusLostDuringConsentCheck_cancelsWithoutPicker() {
        mInput.setDisplayState(DisplayState.DRAFTING);
        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        verify(mDriveDisclaimerBridgeNatives)
                .checkConsentStatus(any(), mConsentStatusCallbackCaptor.capture());

        // The user presses ESC before the consent status arrives.
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mConsentStatusCallbackCaptor.getValue().onResult(DisclaimerStatus.ACCEPTED);

        verify(mDriveFilePickerClient, never()).launchPicker(any(), any(), any(), anyBoolean());
    }

    @Test
    public void onDrivePickerClicked_sessionReplacedDuringConsentCheck_doesNotLaunchPicker() {
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_CLICKED).run();
        verify(mDriveDisclaimerBridgeNatives)
                .checkConsentStatus(any(), mConsentStatusCallbackCaptor.capture());

        // The user dismisses the session and opens a new one in the same tab, which reuses the
        // same AutocompleteInput, before the consent status arrives.
        mMediator.endInput();
        mMediator.beginInput(mSession);
        mInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mConsentStatusCallbackCaptor.getValue().onResult(DisclaimerStatus.ACCEPTED);

        verify(mDriveFilePickerClient, never()).launchPicker(any(), any(), any(), anyBoolean());
    }

    @Test
    public void requestTypeButtonClicked_activatesSearchMode() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void popupToolCanvasClicked_activatesCanvasMode() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.ToolButtonSelected", ToolMode.TOOL_MODE_CANVAS);

        clickToolButton(ToolMode.TOOL_MODE_CANVAS);

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertEquals(AutocompleteRequestType.CANVAS, mInput.getRequestType());
        histogramWatcher.assertExpected();
    }

    @Test
    public void popupToolDeepSearchClicked_activatesDeepSearchMode() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.ToolButtonSelected", ToolMode.TOOL_MODE_DEEP_SEARCH);

        clickToolButton(ToolMode.TOOL_MODE_DEEP_SEARCH);

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertEquals(AutocompleteRequestType.DEEP_SEARCH, mInput.getRequestType());
        histogramWatcher.assertExpected();
    }

    @Test
    public void popupModelButtonClicked_setsModelMode() {
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, models.size());
        models.get(0).onClicked.run();

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        assertEquals(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE, mInput.getModelMode());
        verify(mComposeboxQueryControllerBridge)
                .setActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE);
    }

    @Test
    public void popupModelButtonClicked_recordsMetric() {
        mMediator.onPlusButtonClicked();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.ModelButtonSelected",
                                ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .build();

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        models.get(0).onClicked.run();
        assertTrue(mMediator.wasPopupItemSelected());

        histogramWatcher.assertExpected();
    }

    @Test
    public void testModelPickerVisibility_hidesIfFewerThanTwoModels() {
        setInputState(createDefaultInputStateBuilder().withAllowedModels().withModelConfigs());
        mMediator.onPlusButtonClicked();
        assertEquals(0, mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).size());
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedModels(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .withModelConfigs(AUTO_MODEL_CONFIG));
        assertEquals(0, mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).size());
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));

        setInputState(DEFAULT_INPUT_STATE);
        assertEquals(2, mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).size());
        assertTrue(mModel.get(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));
    }

    @Test
    public void testToolVisibility_hidesIfNoTools_inputStateMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();

        setInputState(createDefaultInputStateBuilder().withAllowedTools().withToolConfigs());
        mMediator.onPlusButtonClicked();
        assertEquals(0, mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).size());
        assertFalse(mModel.get(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .withToolConfigs(IMAGE_GEN_TOOL_CONFIG)
                        .withToolsSectionConfig(
                                SectionConfig.newBuilder().setHeader("Tools").build()));
        assertEquals(1, mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).size());
        assertTrue(mModel.get(FuseboxProperties.POPUP_TOOL_DIVIDER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE));
        assertEquals("Tools", mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_TEXT));
    }

    @Test
    public void onRequestTypeButtonClicked_fromDeepSearch_activatesSearchMode() {
        mInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void onRequestTypeButtonClicked_fromCanvas_activatesSearchMode() {
        mInput.setRequestType(AutocompleteRequestType.CANVAS);
        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void beginInput_fromNtp_recordsAiModeActivationSource() {
        testBeginInputFromNtpRecordsActivationSourceImpl(
                AutocompleteRequestType.AI_MODE, AiModeActivationSource.NTP_BUTTON);
    }

    @Test
    public void beginInput_fromNtpCreateImage_recordsAiModeActivationSource() {
        testBeginInputFromNtpRecordsActivationSourceImpl(
                AutocompleteRequestType.IMAGE_GENERATION,
                AiModeActivationSource.NTP_CREATE_IMAGE_BUTTON);
    }

    private void testBeginInputFromNtpRecordsActivationSourceImpl(
            @AutocompleteRequestType int requestType,
            @AiModeActivationSource int expectedActivationSource) {
        mInput.setRequestType(requestType);
        mInput.setFocusReason(OmniboxFocusReason.NTP_AI_MODE);

        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource", expectedActivationSource)) {
            recreateMediator();
        }
    }

    @Test
    public void onToolCanvasClicked_fromAiMode_doesNotRecordAiModeActivationSource() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onPlusButtonClicked();

        try (var ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Omnibox.MobileFusebox.AiModeActivationSource")
                        .build()) {
            clickToolButton(ToolMode.TOOL_MODE_CANVAS);
        }
    }

    @Test
    public void onToolDeepSearchClicked_fromConventional_recordsAiModeActivationSource() {
        mMediator.onPlusButtonClicked();

        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.TOOL_MENU)) {
            clickToolButton(ToolMode.TOOL_MODE_DEEP_SEARCH);
        }
    }

    @Test
    public void onToolCanvasClicked_fromConventional_recordsAiModeActivationSource() {
        mMediator.onPlusButtonClicked();

        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.TOOL_MENU)) {
            clickToolButton(ToolMode.TOOL_MODE_CANVAS);
        }
    }

    @Test
    public void onModelSelected_fromConventional_recordsAiModeActivationSource() {
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertFalse(models.isEmpty());

        try (var ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AiModeActivationSource",
                        AiModeActivationSource.IMPLICIT)) {
            models.get(0).onClicked.run();
        }
    }

    @Test
    public void testUploadAndAddAttachment_integrationFlow_noCasting() {
        // Setup: Mock successful file upload
        when(mComposeboxQueryControllerBridge.addFile(anyString(), anyString(), any(byte[].class)))
                .thenReturn("integration-token");

        // Create attachment without token
        FuseboxAttachment attachment =
                FuseboxAttachment.forFile(
                        "integration-test.txt",
                        "text/plain",
                        SystemClock.elapsedRealtime(),
                        FuseboxAttachmentButtonType.FILES);

        // Action: Use mediator's uploadAndAddFile method.
        mMediator.uploadAndAddFile(attachment, "integration content".getBytes());

        // Verification: Should work without any casting
        assertEquals(1, mAttachments.size());
        verify(mComposeboxQueryControllerBridge)
                .addFile(
                        eq("integration-test.txt"),
                        eq("text/plain"),
                        eq("integration content".getBytes()));
        assertEquals("integration-token", attachment.getToken());

        // Verify AI mode is activated
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
    }

    @Test
    public void testUploadAndAddAttachment_nullAttachment_showsSnackbar() {
        mMediator.uploadAndAddAttachment(/* attachment= */ null);
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testCompactMode() {
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        assertEquals(FuseboxState.COMPACT, mModel.get(FuseboxProperties.FUSEBOX_STATE));

        mUrlTextWrappingSupplier.set(true);
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
    }

    @Test
    public void testUpdateCurrentlyAttachedTabs_Reconciliation() {
        Tab tab1 = mockTab(101, /* webContentsReady= */ true);
        mockTab(102, /* webContentsReady= */ false);
        Tab tab3 = mockTab(103, /* webContentsReady= */ true);
        mockTab(104, /* webContentsReady= */ false);

        addTabAttachment(tab1);
        addTabAttachment(tab3);
        assertThat(mAttachments.getAttachedTabIds()).containsExactly(101, 103);

        // Create set of newly selected Ids.
        Set<Integer> newlySelectedIds = new HashSet<>(Arrays.asList(102, 103, 104));
        mMediator.updateCurrentlyAttachedTabs(newlySelectedIds);
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mAttachments.getAttachedTabIds()).containsExactlyElementsIn(newlySelectedIds);
    }

    private void notifyUploadSuccessful(int tabId) {
        mAttachments.onContextUploadStatusChanged(
                "token-" + tabId,
                ContextUploadStatus.UPLOAD_SUCCESSFUL,
                ContextUploadErrorType.UNKNOWN);
    }

    private HistogramWatcher watchEffectiveDuration(String recordedSuffix, String skippedSuffix) {
        return HistogramWatcher.newBuilder()
                .expectAnyRecord(
                        FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM + recordedSuffix)
                .expectNoRecords(
                        FuseboxMetrics.TAB_ATTACHMENT_EFFECTIVE_DURATION_HISTOGRAM + skippedSuffix)
                .build();
    }

    @Test
    public void updateCurrentlyAttachedTabs_multipleNewTabs_recordsMultipleTabsDuration() {
        when(mTabLoadingService.getAndClearLoadDuration(106)).thenReturn(500L);
        mockTab(106, /* webContentsReady= */ true);
        mockTab(107, /* webContentsReady= */ true);
        mMediator.updateCurrentlyAttachedTabs(Set.of(106, 107));
        RobolectricUtil.runAllBackgroundAndUi();
        var watcher = watchEffectiveDuration(".MultipleTabs", ".SingleTab");

        notifyUploadSuccessful(106);

        watcher.assertExpected();
    }

    @Test
    public void updateCurrentlyAttachedTabs_singleNewTabWithExistingAttachment_notBatch() {
        when(mTabLoadingService.getAndClearLoadDuration(102)).thenReturn(500L);
        addTabAttachment(mockTab(101, /* webContentsReady= */ true));
        mockTab(102, /* webContentsReady= */ true);
        mMediator.updateCurrentlyAttachedTabs(Set.of(101, 102));
        RobolectricUtil.runAllBackgroundAndUi();
        var watcher = watchEffectiveDuration(".SingleTab", ".MultipleTabs");

        notifyUploadSuccessful(102);

        watcher.assertExpected();
    }

    @Test
    public void updateCurrentlyAttachedTabs_recordsNewlyAttachedTabCount() {
        // Verifies only the 2 newly attached tabs are counted, excluding the pre-attached tab.
        addTabAttachment(mockTab(101, /* webContentsReady= */ true));
        mockTab(102, /* webContentsReady= */ true);
        mockTab(103, /* webContentsReady= */ true);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.TAB_PICKER_TABS_ATTACHED_HISTOGRAM, 2);

        mMediator.updateCurrentlyAttachedTabs(Set.of(101, 102, 103));

        watcher.assertExpected();
    }

    @Test
    public void updateCurrentlyAttachedTabs_noNewTabs_doesNotRecordTabsAttached() {
        // Verifies TabPickerTabsAttached is not recorded when no new tabs are attached.
        addTabAttachment(mockTab(101, /* webContentsReady= */ true));
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.TAB_PICKER_TABS_ATTACHED_HISTOGRAM)
                        .build();

        mMediator.updateCurrentlyAttachedTabs(Set.of());

        watcher.assertExpected();
    }

    @Test
    public void onTabPickerClicked_launchesTabPickerActivity() {
        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();
        assertTrue(mMediator.wasPopupItemSelected());

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        assertEquals(
                ChromeItemPickerUtils.ACTIVITY_CLASS_NAME, intent.getComponent().getClassName());
        assertNotNull(
                intent.getIntegerArrayListExtra(ChromeItemPickerExtras.EXTRA_PRESELECTED_TAB_IDS));
        assertEquals(
                FuseboxAttachmentModelList.MAX_ATTACHMENTS,
                intent.getIntExtra(ChromeItemPickerExtras.EXTRA_ALLOWED_SELECTION_COUNT, -1));
        assertTrue(
                intent.getBooleanExtra(
                        ChromeItemPickerExtras.EXTRA_SHOULD_SHOW_SELECT_TABS_IPH, false));
    }

    @Test
    public void onTabPickerClicked_sendsPreselectedTabIds() {
        Tab tab1 = mockTab(101, /* webContentsReady= */ true);
        Tab tab2 = mockTab(102, /* webContentsReady= */ false);
        addTabAttachment(tab1);
        addTabAttachment(tab2);

        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        ArrayList<Integer> preselectedIds =
                intent.getIntegerArrayListExtra(ChromeItemPickerExtras.EXTRA_PRESELECTED_TAB_IDS);
        assertNotNull(preselectedIds);
        assertEquals(2, preselectedIds.size());
        assertTrue(preselectedIds.contains(tab1.getId()));
        assertTrue(preselectedIds.contains(tab2.getId()));
        assertEquals(
                FuseboxAttachmentModelList.MAX_ATTACHMENTS,
                intent.getIntExtra(ChromeItemPickerExtras.EXTRA_ALLOWED_SELECTION_COUNT, -1));
    }

    @Test
    public void onTabPickerClicked_sendsAllowedSelectionCount() {
        addTabAttachment(mockTab(101));
        addAttachment("title1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        addAttachment("title2", "token2", FuseboxAttachmentType.ATTACHMENT_FILE);

        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        int allowedSelectionCount =
                intent.getIntExtra(ChromeItemPickerExtras.EXTRA_ALLOWED_SELECTION_COUNT, -1);
        // The image and file attachments should count against the max, the tab should not.
        assertEquals(FuseboxAttachmentModelList.MAX_ATTACHMENTS - 2, allowedSelectionCount);
    }

    @Test
    public void onTabPickerClicked_sendsAllowedSelectionCount_imageNoThumbnail() {
        addTabAttachment(mockTab(101));
        addAttachment("title1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL);
        addAttachment("title2", "token2", FuseboxAttachmentType.ATTACHMENT_FILE);

        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        Intent intent = mIntentCaptor.getValue();
        int allowedSelectionCount =
                intent.getIntExtra(ChromeItemPickerExtras.EXTRA_ALLOWED_SELECTION_COUNT, -1);
        // The image and file attachments should count against the max, the tab should not.
        assertEquals(FuseboxAttachmentModelList.MAX_ATTACHMENTS - 2, allowedSelectionCount);
    }

    @Test
    public void testOnTabPickerResult_modelListNotEmpty_activatesAiMode() {
        mockTab(101, /* webContentsReady= */ true);
        mockTab(102, /* webContentsReady= */ false);
        ArrayList<Integer> selectedTabIds = new ArrayList<>(Arrays.asList(101, 102));
        Intent resultIntent = createTabPickerResultIntent(selectedTabIds);

        assertFalse(mMediator.wasPopupItemSelected());
        // Add tabs as attachments
        mMediator.onTabPickerResult(Activity.RESULT_OK, resultIntent);
        assertTrue(mMediator.wasPopupItemSelected());
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mAttachments.getAttachedTabIds()).containsExactlyElementsIn(selectedTabIds);

        // Verify AutocompleteRequestType is AI Mode.
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        verify(mTabLoadingService).checkpointLoadDurations(Set.of(101, 102));
    }

    @Test
    public void onTabPickerClicked_checkpointsAttachedTabDurations() {
        addTabAttachment(mockTab(101));
        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();
        verify(mTabLoadingService).checkpointLoadDurations(Set.of(101));
    }

    @Test
    public void onTabPickerResult_canceled_checkpointsAttachedTabDurations() {
        addTabAttachment(mockTab(101));
        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);
        verify(mTabLoadingService).checkpointLoadDurations(Set.of(101));
    }

    @Test
    public void onTabPickerResult_nullTabIds_checkpointsAttachedTabDurations() {
        addTabAttachment(mockTab(101));
        Intent resultIntent = new Intent();
        mMediator.onTabPickerResult(Activity.RESULT_OK, resultIntent);
        verify(mTabLoadingService).checkpointLoadDurations(Set.of(101));
    }

    @Test
    public void onCameraPickerCanceled_doesNotTouchTabLoadingService() {
        doReturn(true).when(mWindowAndroid).hasPermission(any());
        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();
        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);
        verify(mTabLoadingService, never()).checkpointLoadDurations(any());
    }

    @Test
    public void testOnTabPickerResult_modelListEmpty_doesNotActivateAiMode() {
        Intent resultIntent = createTabPickerResultIntent(new ArrayList<>());

        // Set a non-AI mode starting state
        mInput.setRequestType(AutocompleteRequestType.SEARCH);

        mMediator.onTabPickerResult(Activity.RESULT_OK, resultIntent);
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mAttachments.getAttachedTabIds()).isEmpty();

        // AI Mode is NOT activated and AutocompleteRequestType remains SEARCH.
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void testOnTabPickerResult_notifiesTabAttachedEvent() {
        mMediator.onTabPickerResult(Activity.RESULT_OK, createTabPickerResultIntent(List.of(101)));
        verify(mTracker).notifyEvent(EventConstants.FUSEBOX_TAB_PICKER_TAB_ATTACHED);
    }

    @Test
    public void testOnTabPickerResult_otrProfile_doesNotNotifyTabAttachedEvent() {
        doReturn(true).when(mProfile).isOffTheRecord();
        mMediator.onTabPickerResult(Activity.RESULT_OK, createTabPickerResultIntent(List.of(101)));
        verify(mTracker, never()).notifyEvent(EventConstants.FUSEBOX_TAB_PICKER_TAB_ATTACHED);
    }

    @Test
    public void testOnTabPickerResult_newTabSelected_recordsAttachmentAdded() {
        HistogramWatcher watcher =
                expectTabPickerOutcome(MobileFuseboxPickerOutcome.ATTACHMENT_ADDED);
        mMediator.onTabPickerResult(Activity.RESULT_OK, createTabPickerResultIntent(List.of(101)));
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_unchangedSelection_recordsNoOutcome() {
        addTabAttachment(mockTab(101));
        HistogramWatcher watcher = expectNoTabPickerOutcome();
        mMediator.onTabPickerResult(Activity.RESULT_OK, createTabPickerResultIntent(List.of(101)));
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_deselectionOnly_recordsNoOutcome() {
        addTabAttachment(mockTab(101));
        addTabAttachment(mockTab(102));
        HistogramWatcher watcher = expectNoTabPickerOutcome();
        mMediator.onTabPickerResult(Activity.RESULT_OK, createTabPickerResultIntent(List.of(101)));
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_canceled_recordsManualUserExit() {
        HistogramWatcher watcher =
                expectTabPickerOutcome(MobileFuseboxPickerOutcome.MANUAL_USER_EXIT);
        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, /* data= */ null);
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_errorExtra_recordsLocalError() {
        Intent intent = new Intent();
        intent.putExtra(ChromeItemPickerExtras.EXTRA_ITEM_PICKER_ERROR, ITEM_PICKER_ERROR_MESSAGE);
        HistogramWatcher watcher = expectTabPickerOutcome(MobileFuseboxPickerOutcome.LOCAL_ERROR);
        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, intent);
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_malformedResultOk_recordsLocalError() {
        HistogramWatcher watcher = expectTabPickerOutcome(MobileFuseboxPickerOutcome.LOCAL_ERROR);
        mMediator.onTabPickerResult(Activity.RESULT_OK, new Intent());
        watcher.assertExpected();
    }

    @Test
    public void testOnTabPickerResult_canceled_doesNotNotifyTabAttachedEvent() {
        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, /* data= */ null);
        verify(mTracker, never()).notifyEvent(EventConstants.FUSEBOX_TAB_PICKER_TAB_ATTACHED);
    }

    @Test
    public void testFailedUpload() {
        mMediator.onAttachmentUploadFailed();
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testAttachmentLimitReached() {
        mMediator.onAttachmentLimitReached();
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testSnackbarStyling_usesIsIncognitoBranded() {
        doReturn(false).when(mProfile).isIncognitoBranded();
        mMediator.beginInput(mSession);
        mMediator.onAttachmentUploadFailed();

        Snackbar expectedRegular =
                Snackbar.make(
                                mContext.getText(R.string.fusebox_upload_failed),
                                /* controller= */ null,
                                Snackbar.TYPE_NOTIFICATION,
                                Snackbar.UMA_FUSEBOX_UPLOAD_FAILED)
                        .setBackgroundColor(
                                ChromeColors.getInverseBgColor(mContext, /* isIncognito= */ false))
                        .setTextAppearance(R.style.TextAppearance_TextMedium_OnInverseSurface);
        verify(mSnackbarManager).showSnackbar(expectedRegular);
        clearInvocations(mSnackbarManager);

        doReturn(true).when(mProfile).isIncognitoBranded();
        mMediator.beginInput(mSession);
        mMediator.onAttachmentUploadFailed();

        Snackbar expectedIncognito =
                Snackbar.make(
                                mContext.getText(R.string.fusebox_upload_failed),
                                /* controller= */ null,
                                Snackbar.TYPE_NOTIFICATION,
                                Snackbar.UMA_FUSEBOX_UPLOAD_FAILED)
                        .setBackgroundColor(
                                ChromeColors.getInverseBgColor(mContext, /* isIncognito= */ true))
                        .setTextAppearance(R.style.TextAppearance_TextMedium_Primary_Baseline_Dark);
        verify(mSnackbarManager).showSnackbar(expectedIncognito);
    }

    @Test
    public void testOnTabPickerResult_resultCanceledWithError_showsSnackbar() {
        Intent intent = new Intent();
        intent.putExtra(ChromeItemPickerExtras.EXTRA_ITEM_PICKER_ERROR, "error message");

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, intent);

        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testOnTabPickerResult_canceled_unfocuses_whenFakeBoxPlusButtonTap() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testOnTabPickerResult_canceled_doesNotUnfocus_whenNotFakeBoxPlusButtonTap() {
        mInput.setFocusReason(OmniboxFocusReason.OMNIBOX_TAP);
        recreateMediator();

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testOnTabPickerResult_canceled_doesNotUnfocus_afterAttachmentAdded() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_TAB);
        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testOnTabPickerResult_canceled_doesNotUnfocus_afterToolButtonClicked() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        clickToolButton(ToolMode.TOOL_MODE_CANVAS);

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testOnTabPickerResult_canceled_doesNotUnfocus_afterModelButtonClicked() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertFalse(models.isEmpty());
        models.get(0).onClicked.run();

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testCameraResult_nullBitmap_unfocuses_whenFakeBoxPlusButtonTap() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        doReturn(true).when(mWindowAndroid).hasPermission(any());
        recreateMediator();

        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();

        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        Intent mockIntent = new Intent();
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, mockIntent);

        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testImagePickerResult_emptyUris_unfocuses_whenFakeBoxPlusButtonTap() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();

        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        Intent mockIntent = new Intent();
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, mockIntent);

        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testBeginInput_ntpGalleryChipClicked_opensGalleryPicker() {
        mInput.setFocusReason(OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED);
        recreateMediator();

        assertEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
        assertTrue(mMediator.wasPopupItemSelected());
        verify(mWindowAndroid).showCancelableIntent(mIntentCaptor.capture(), any(), any());
        assertEquals(MimeTypeUtils.IMAGE_ANY_MIME_TYPE, mIntentCaptor.getValue().getType());
    }

    @Test
    public void testBeginInput_notNtpGalleryChipClicked_doesNotOpenGalleryPicker() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP);
        recreateMediator();

        verify(mWindowAndroid, never()).showCancelableIntent(any(Intent.class), any(), any());
    }

    @Test
    public void testImagePickerResult_canceled_unfocuses_whenNtpGalleryChipClicked() {
        mInput.setFocusReason(OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED);
        recreateMediator();

        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testImagePickerResult_imagesSelected_signalsSuccess_whenNtpGalleryChipClicked() {
        mInput.setFocusReason(OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED);
        recreateMediator();

        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        Intent result = new Intent().setData(Uri.parse("content://media/external/images/1"));
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, result);

        verify(mOnInteractionCompletedCallback).onResult(true);
    }

    @Test
    public void testImagePickerResult_imagesSelected_noSuccessSignal_whenNotFirstInteraction() {
        mInput.setFocusReason(OmniboxFocusReason.OMNIBOX_TAP);
        recreateMediator();

        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        Intent result = new Intent().setData(Uri.parse("content://media/external/images/1"));
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, result);

        verify(mOnInteractionCompletedCallback, never()).onResult(anyBoolean());
    }

    @Test
    public void testIsPickerPending_tabPicker() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        assertFalse(mMediator.isPickerPendingForTesting());
        mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_CLICKED).run();
        assertTrue(mMediator.isPickerPendingForTesting());

        mMediator.onTabPickerResult(Activity.RESULT_CANCELED, null);
        assertFalse(mMediator.isPickerPendingForTesting());
    }

    @Test
    public void testIsPickerPending_imagePicker() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        recreateMediator();

        assertFalse(mMediator.isPickerPendingForTesting());
        mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_CLICKED).run();
        assertTrue(mMediator.isPickerPendingForTesting());

        verify(mWindowAndroid)
                .showCancelableIntent(any(Intent.class), mIntentCallbackCaptor.capture(), any());
        mIntentCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);
        assertFalse(mMediator.isPickerPendingForTesting());
    }

    @Test
    public void testCameraPermissionDenied_completesInteractionFalse() {
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        doReturn(false).when(mWindowAndroid).hasPermission(any());
        recreateMediator();

        mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_CLICKED).run();
        verify(mWindowAndroid).requestPermissions(any(), mPermissionCallbackCaptor.capture());
        mPermissionCallbackCaptor
                .getValue()
                .onRequestPermissionsResult(
                        new String[] {Manifest.permission.CAMERA},
                        new int[] {PackageManager.PERMISSION_DENIED});

        verify(mOnInteractionCompletedCallback).onResult(false);
    }

    @Test
    public void testInputStateObserverSubscription() {
        assertTrue(mInputStateSupplier.hasObservers());
        mMediator.endInput();
        assertFalse(mInputStateSupplier.hasObservers());
    }

    @Test
    public void testOnInputStateChange() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);

        setInputState(
                createDefaultInputStateBuilder()
                        .withDisabledTools(ToolMode.TOOL_MODE_CANVAS)
                        .withDisabledModels(ModelMode.MODEL_MODE_GEMINI_PRO));
        mMediator.onPlusButtonClicked();

        assertTrue(isToolVisible(ToolMode.TOOL_MODE_DEEP_SEARCH));
        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_DEEP_SEARCH));

        assertTrue(isToolVisible(ToolMode.TOOL_MODE_CANVAS));
        assertFalse(isToolEnabled(ToolMode.TOOL_MODE_CANVAS));

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, models.size());

        PopupButtonData autoData = models.get(0);
        assertEquals("Auto", autoData.text);
        assertEquals(IconResourceIds.AUTORENEW, autoData.iconId);
        assertTrue(autoData.enabled);
        assertTrue(autoData.selected);

        PopupButtonData proData = models.get(1);
        assertEquals("Pro", proData.text);
        assertEquals(IconResourceIds.TIMER, proData.iconId);
        assertFalse(proData.enabled);
        assertFalse(proData.selected);

        assertTrue(mModel.get(FuseboxProperties.POPUP_MODEL_DIVIDER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));
    }

    @Test
    public void testOnInputStateChange_ActiveOverridesDisabled() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withDisabledTools(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withDisabledModels(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(PRO_MODEL_CONFIG, AUTO_MODEL_CONFIG));
        mMediator.onPlusButtonClicked();

        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_DEEP_SEARCH));
        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, models.size());
        assertTrue(models.get(0).enabled);
    }

    @Test
    public void testOnInputStateChange_ActiveOverridesAllowed() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_CANVAS)
                        .withAllowedTools(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(PRO_MODEL_CONFIG, AUTO_MODEL_CONFIG));
        mMediator.onPlusButtonClicked();

        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_CANVAS));
        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, modelButtons.size());
        assertEquals("Pro", modelButtons.get(0).text);
    }

    @Test
    public void modelSelectionProperties_conditionalOnRequestType() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(PRO_MODEL_CONFIG, AUTO_MODEL_CONFIG));
        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onPlusButtonClicked();
        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, modelButtons.size());
        assertFalse(modelButtons.get(0).selected);

        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        modelButtons = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertTrue(modelButtons.get(0).selected);

        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        modelButtons = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertFalse(modelButtons.get(0).selected);
    }

    @Test
    public void modelSelection_toolDisablesActiveModelSelection_modelsUnselectedAndDisabled() {
        mInput.setRequestType(AutocompleteRequestType.CANVAS);
        setInputState(createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_CANVAS));
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, modelButtons.size());
        assertFalse(modelButtons.get(0).selected);
        assertFalse(modelButtons.get(1).selected);
        assertFalse(modelButtons.get(0).enabled);
        assertFalse(modelButtons.get(1).enabled);
    }

    @Test
    public void modelSelection_toolAllowsActiveModelSelection_modelStatesFollowInputState() {
        mInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withDisabledModels(ModelMode.MODEL_MODE_GEMINI_PRO));
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals("Auto", modelButtons.get(0).text);
        assertTrue(modelButtons.get(0).selected);
        assertTrue(modelButtons.get(0).enabled);
        assertFalse(modelButtons.get(1).selected);
        assertFalse(modelButtons.get(1).enabled);
    }

    @Test
    public void modelSelection_dismissingToolRestoresModelStates() {
        mInput.setRequestType(AutocompleteRequestType.CANVAS);
        setInputState(createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_CANVAS));
        mMediator.onPlusButtonClicked();
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).get(0).enabled);

        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        setInputState(
                createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED));

        List<PopupButtonData> modelButtons =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertTrue(modelButtons.get(0).selected);
        assertTrue(modelButtons.get(0).enabled);
        assertFalse(modelButtons.get(1).selected);
        assertTrue(modelButtons.get(1).enabled);
    }

    @Test
    public void onInputStateChange_updatesEnabledStates() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withDisabledInputTypes(
                                InputType.INPUT_TYPE_BROWSER_TAB, InputType.INPUT_TYPE_LENS_FILE));
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED));
    }

    @Test
    public void onInputStateChange_updatesFileButton() {
        setInputState(new InputStateBuilder().build());
        mMediator.onPlusButtonClicked();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_LENS_FILE)
                        .withDisabledInputTypes(InputType.INPUT_TYPE_LENS_FILE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_ENABLED));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_LENS_IMAGE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_ENABLED));
    }

    @Test
    public void onInputStateChange_beforePopupOpen_updatesFileButtonVisibility() {
        setInputState(new InputStateBuilder().build());
        recreateMediator();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_LENS_FILE));
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
    }

    @Test
    public void onInputStateChange_updatesDriveButton() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_DRIVE)
                        .withDisabledInputTypes(InputType.INPUT_TYPE_DRIVE));
        mMediator.onPlusButtonClicked();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED));

        setInputState(DEFAULT_INPUT_STATE);
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_ENABLED));
    }

    @Test
    public void onInputStateChange_driveNotAvailable_hidesDriveButton() {
        doReturn(false).when(mDriveFilePickerClient).isAvailable(any(), any());
        setInputState(
                createDefaultInputStateBuilder().withAllowedInputTypes(InputType.INPUT_TYPE_DRIVE));
        mMediator.onPlusButtonClicked();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE));
    }

    @Test
    public void onInputStateChange_canvasDisablesTabs() {
        mInput.setRequestType(AutocompleteRequestType.CANVAS);
        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_ENABLED));

        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_ENABLED));
    }

    @Test
    public void onInputStateChange_noTabModelSelector_hidesTabPickerAndDisablesTabs() {
        mTabModelSelectorSupplier = ObservableSuppliers.createMonotonic();
        recreateMediator();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE));

        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED));
        assertFalse(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_ENABLED));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_ENABLED));

        // Close and reopen the popup once TabModelSelector becomes available.
        mMediator.onPlusButtonClicked();
        mTabModelSelectorSupplier.set(mTabModelSelector);
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_ENABLED));
    }

    @Test
    public void onInputStateChange_tabsDisableCanvas() {
        FuseboxAttachment attachment =
                addAttachment("Tab Title", "token", FuseboxAttachmentType.ATTACHMENT_TAB);
        mMediator.onPlusButtonClicked();

        assertFalse(isToolEnabled(ToolMode.TOOL_MODE_CANVAS));

        mMediator.onPlusButtonClicked();
        mAttachments.remove(attachment, /* isFailure= */ false);
        mMediator.onPlusButtonClicked();

        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_CANVAS));
    }

    @Test
    public void onInputStateChange_updatesHeaders() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withToolsSectionConfig(
                                SectionConfig.newBuilder().setHeader("Tools Header").build())
                        .withModelSectionConfig(
                                SectionConfig.newBuilder().setHeader("Models Header").build()));
        mMediator.onPlusButtonClicked();

        assertEquals("Tools Header", mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_TEXT));
        assertEquals("Models Header", mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_TEXT));
    }

    @Test
    public void onInputStateChanged_setsCreateImageVisibilityAndEnablement() {
        setInputState(createDefaultInputStateBuilder().withAllowedTools());
        mMediator.onPlusButtonClicked();
        assertFalse(isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN));
        assertFalse(isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .withDisabledTools(ToolMode.TOOL_MODE_IMAGE_GEN));
        assertTrue(isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN));
        assertFalse(isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD)
                        .withDisabledTools(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));
        assertTrue(isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));
        assertFalse(isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));

        setInputState(
                createDefaultInputStateBuilder().withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN));
        assertTrue(isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN));
        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN));

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedTools(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));
        assertTrue(isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));
        assertTrue(isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD));
    }

    @Test
    public void testReconcileSuggestedTabs() {
        mMediator.beginInput(mSession);

        SuggestedTabInfo info =
                new SuggestedTabInfo(1, "Title", new GURL("https://google.com"), 12345L);
        when(mTab.getId()).thenReturn(1);
        when(mTab.getTitle()).thenReturn("Title");
        when(mTabModelSelector.getTabById(1)).thenReturn(mTab);
        when(mComposeboxQueryControllerBridge.addTabContextFromCache(eq(1L), anyBoolean()))
                .thenReturn("token");

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.SUGGESTED_TAB)
                        .build();

        mSuggestedTabsSupplier.set(List.of(info));
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, mAttachments.size());
        assertEquals(1, mAttachments.get(0).getTabId());
        assertTrue(mAttachments.get(0).isSuggestedTab);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testReconcileSuggestedTabs_doesNotQueueLoad() {
        mMediator.beginInput(mSession);
        SuggestedTabInfo info =
                new SuggestedTabInfo(1, "Title", new GURL("https://google.com"), 12345L);
        when(mTab.getId()).thenReturn(1);
        when(mTabModelSelector.getTabById(1)).thenReturn(mTab);

        mSuggestedTabsSupplier.set(List.of(info));
        RobolectricUtil.runAllBackgroundAndUi();

        // Suggested tab loads are never cancelled, so they must never be queued either.
        verify(mTabLoadingService, never()).queueLoadIfNeeded(any());
    }

    @Test
    public void testReconcileSuggestedTabs_addFails_doesNotRecordButtonShown() {
        mMediator.beginInput(mSession);
        SuggestedTabInfo info =
                new SuggestedTabInfo(1, "Title", new GURL("https://google.com"), 12345L);
        when(mTab.getId()).thenReturn(1);
        when(mTabModelSelector.getTabById(1)).thenReturn(mTab);
        when(mComposeboxQueryControllerBridge.addTabContextFromCache(eq(1L), anyBoolean()))
                .thenReturn(null);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM)
                        .build();

        mSuggestedTabsSupplier.set(List.of(info));
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(0, mAttachments.size());
        histogramWatcher.assertExpected();
    }

    @Test
    public void updateModelForRecentTabs_nonDesktop_remainsHidden() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertFalse(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE));
    }

    @Test
    public void updateModelForRecentTabs_desktopPlatform_populatesRecentTabs() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        when(mWebContents.getRenderWidgetHostView()).thenReturn(mRenderWidgetHostView);

        // Active tab.
        Tab tab1 = mockTab(1, JUnitTestGURLs.GOOGLE_URL);
        when(mTabModelSelector.getCurrentTab()).thenReturn(tab1);

        // Recent tabs.
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        mTabMap.put(2, tab2);

        mockTab(3, JUnitTestGURLs.URL_1);
        mockTab(4, JUnitTestGURLs.URL_2);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertTrue(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_HEADER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_RECENT_TABS_DIVIDER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_TAB_PICKER_VISIBLE));

        List<PopupButtonData> recentTabs =
                mModel.get(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST);
        assertEquals(3, recentTabs.size());
        assertEquals("Tab 4", recentTabs.get(0).text);
        assertEquals("Tab 3", recentTabs.get(1).text);
        assertEquals("Tab 1", recentTabs.get(2).text);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AttachmentButtonUsed",
                        FuseboxAttachmentButtonType.RECENT_TAB);

        assertFalse(mMediator.wasPopupItemSelected());
        recentTabs.get(0).onClicked.run();
        assertTrue(mMediator.wasPopupItemSelected());
        assertEquals(1, mAttachments.size());
        assertEquals(4, mAttachments.get(0).getTabId());
        histogramWatcher.assertExpected();
    }

    @Test
    public void cameraButtonVisibility_desktopPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_VISIBLE));
    }

    @Test
    public void onAutocompleteRequestTypeChanged_clearsAttachments_nonAim() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(1, mAttachments.size());

        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(1, mAttachments.size());

        mInput.setRequestType(AutocompleteRequestType.SEARCH);
        assertEquals(0, mAttachments.size());
    }

    @Test
    public void onInputStateChanged_setsRequestTypeButtonText() {
        setInputState(createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_CANVAS));
        assertEquals("Canvas", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));

        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        setInputState(
                createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED));
        assertEquals("AI Mode", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testOnInputStateChange_desktopPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);

        setInputState(
                createDefaultInputStateBuilder().withAllowedTools(ToolMode.TOOL_MODE_DEEP_SEARCH));
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(1, tools.size());
        assertEquals("Deep Search", tools.get(0).text);
        assertFalse(isToolVisible(ToolMode.TOOL_MODE_UNSPECIFIED));
    }

    @Test
    public void testOnInputStateChange_toolAndModelTooltip() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        recreateMediator();

        ToolConfig toolNoTooltip = CANVAS_TOOL_CONFIG.toBuilder().clearMenuTooltip().build();
        ModelConfig modelNoTooltip = PRO_MODEL_CONFIG.toBuilder().clearMenuTooltip().build();

        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedTools(ToolMode.TOOL_MODE_DEEP_SEARCH, ToolMode.TOOL_MODE_CANVAS)
                        .withToolConfigs(DEEP_SEARCH_TOOL_CONFIG, toolNoTooltip)
                        .withModelConfigs(AUTO_MODEL_CONFIG, modelNoTooltip));
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(2, tools.size());
        assertEquals("Research a topic in depth", tools.get(0).tooltip);
        assertEquals("", tools.get(1).tooltip);

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(2, models.size());
        assertEquals(
                "Intelligently routes to the best model for your request", models.get(0).tooltip);
        assertEquals("", models.get(1).tooltip);
    }

    @Test
    public void testHandleKeyEvent() {
        addAttachment("title", "token", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        addAttachment("title2", "token2", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(2, mAttachments.size());

        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        // Test Forward Tab
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();

        // Initial state: select first attachment
        mMediator.selectFirstAttachment();
        assertTrue(
                mAttachments.get(0).model.get(FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED));

        // Press TAB -> should move to second attachment
        assertTrue(mMediator.handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertFalse(
                mAttachments.get(0).model.get(FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED));
        assertTrue(
                mAttachments.get(1).model.get(FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED));

        // Test Backward Tab
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);

        mMediator.selectLastAttachment();
        assertTrue(mMediator.handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertTrue(
                mAttachments.get(0).model.get(FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED));

        // Test Activation
        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();

        // Setup ON_REMOVE runnable to verify activation
        mAttachments.get(0).model.set(FuseboxAttachmentProperties.ON_REMOVE, mOnRemoveRunnable);

        mMediator.selectFirstAttachment();
        assertTrue(mMediator.handleKeyEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mOnRemoveRunnable).run();
    }

    @Test
    public void testOnInputStateChange_lazyUntilPopupShown() {
        setInputState(
                createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH));

        // Request type button text is updated eagerly for the toolbar.
        assertEquals("Deep Search", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));

        // Popup properties are NOT populated while the popup is hidden.
        List<PopupButtonData> initialTools =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        List<PopupButtonData> initialModels =
                mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertTrue(initialTools == null || initialTools.isEmpty());
        assertTrue(initialModels == null || initialModels.isEmpty());

        // Opening the popup lazily populates popup button data.
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertNotNull(tools);
        assertNotNull(models);
        assertFalse(tools.isEmpty());
        assertEquals(2, models.size());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void testOnInputStateChange_unknownIconResourceIds() {
        int unknownIconId = 9999;
        ModelConfig configAuto =
                AUTO_MODEL_CONFIG.toBuilder()
                        .setIcon(Icon.newBuilder().setIconIdValue(unknownIconId))
                        .build();
        ToolConfig deepSearchConfig =
                DEEP_SEARCH_TOOL_CONFIG.toBuilder()
                        .setIcon(Icon.newBuilder().setIconIdValue(unknownIconId))
                        .build();

        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withAllowedTools(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withToolConfigs(deepSearchConfig)
                        .withModelConfigs(configAuto, PRO_MODEL_CONFIG));
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        assertEquals(unknownIconId, tools.get(1).iconId);
        assertEquals(unknownIconId, models.get(0).iconId);
    }

    @Test
    public void testSetModelMode_recordsHistogram() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(PRO_MODEL_CONFIG, AUTO_MODEL_CONFIG));
        mMediator.onPlusButtonClicked();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.SET_FROM_MODEL_SELECTION);

        List<PopupButtonData> models = mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST);
        models.get(1).onClicked.run();

        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnInputStateChange_deduplicatesRequestTypeButtonText() {
        setInputState(createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_CANVAS));
        assertEquals("Canvas", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));

        mModel.addObserver(mPropertyObserver);

        // Emit another InputState with the same active tool / button text.
        setInputState(createDefaultInputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_CANVAS));

        // Should not notify observer since button text has not changed.
        verify(mPropertyObserver, never())
                .onPropertyChanged(eq(mModel), eq(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testPopupItemSelected_recentTab_setsPopupItemSelected() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        when(mWebContents.getRenderWidgetHostView()).thenReturn(mRenderWidgetHostView);

        Tab tab1 = mockTab(1, JUnitTestGURLs.GOOGLE_URL);
        when(mTabModelSelector.getCurrentTab()).thenReturn(tab1);
        mockTab(2, JUnitTestGURLs.URL_1);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertFalse(mMediator.wasPopupItemSelected());
        List<PopupButtonData> recentTabs =
                mModel.get(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST);
        recentTabs.get(0).onClicked.run();

        assertTrue(mMediator.wasPopupItemSelected());
    }

    @Test
    public void testPopupItemSelected_currentTab_setsPopupItemSelected() {
        OmniboxFeatures.sAllowCurrentTab.setForTesting(/* overrideValue= */ true);
        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn("Title1").when(mTab1).getTitle();
        doReturn(new GURL("https://www.google.com")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isInitialized();
        doReturn(mWebContents).when(mTab1).getWebContents();
        doReturn(mRenderWidgetHostView).when(mWebContents).getRenderWidgetHostView();
        doReturn("token").when(mComposeboxQueryControllerBridge).addTabContext(mTab1, false);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertFalse(mMediator.wasPopupItemSelected());
        mModel.get(FuseboxProperties.POPUP_ATTACH_CURRENT_TAB_CLICKED).run();

        assertTrue(mMediator.wasPopupItemSelected());
    }

    @Test
    public void testPopupItemSelected_tabPickerResult_setsPopupItemSelected() {
        assertFalse(mMediator.wasPopupItemSelected());

        mockTab(101, /* webContentsReady= */ true);
        ArrayList<Integer> selectedTabIds = new ArrayList<>(Arrays.asList(101));
        Intent resultIntent = createTabPickerResultIntent(selectedTabIds);

        mMediator.onTabPickerResult(Activity.RESULT_OK, resultIntent);

        assertTrue(mMediator.wasPopupItemSelected());
    }

    @Test
    public void testPopupItemSelected_beginInput_resetsPopupItemSelected() {
        mockTab(101, /* webContentsReady= */ true);
        ArrayList<Integer> selectedTabIds = new ArrayList<>(Arrays.asList(101));
        Intent resultIntent = createTabPickerResultIntent(selectedTabIds);
        mMediator.onTabPickerResult(Activity.RESULT_OK, resultIntent);
        assertTrue(mMediator.wasPopupItemSelected());

        // Beginning a new input session resets it.
        mMediator.beginInput(mSession);
        assertFalse(mMediator.wasPopupItemSelected());
    }

    @Test
    public void moreOptionsClicked_togglesAccordionExpanded() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));

        var watcher1 =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AccordionToggled", true);
        mModel.get(FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED).run();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
        watcher1.assertExpected();

        var watcher2 =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.AccordionToggled", false);
        mModel.get(FuseboxProperties.POPUP_MORE_OPTIONS_CLICKED).run();
        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
        watcher2.assertExpected();
    }

    @Test
    public void getToolSubtext_returnsLocalizedStrings() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        assertEquals(
                mContext.getString(R.string.fusebox_ai_mode_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_UNSPECIFIED, null));
        assertEquals(
                mContext.getString(R.string.fusebox_create_image_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_IMAGE_GEN, null));
        assertEquals(
                mContext.getString(R.string.fusebox_canvas_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_CANVAS, null));
        assertEquals(
                mContext.getString(R.string.fusebox_ptm_tool_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, null));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_DEEP_SEARCH, null));

        OmniboxFeatures.setUseAccordionForTesting(false);
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_UNSPECIFIED, null));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_IMAGE_GEN, null));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_CANVAS, null));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, null));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_DEEP_SEARCH, null));
    }

    @Test
    public void getToolSubtext_menuTooltip_usedForNewTools() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        assertEquals(
                SERVER_SUBTEXT,
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, SERVER_SUBTEXT));
    }

    @Test
    public void getToolSubtext_emptyMenuTooltip_fallsBackToClientString() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        String clientSubtext = mContext.getString(R.string.fusebox_ptm_tool_subtext);
        assertEquals(clientSubtext, mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, ""));
        assertEquals(clientSubtext, mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, null));
    }

    @Test
    public void getToolSubtext_legacyTools_ignoreMenuTooltip() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        assertEquals(
                mContext.getString(R.string.fusebox_ai_mode_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_UNSPECIFIED, SERVER_SUBTEXT));
        assertEquals(
                mContext.getString(R.string.fusebox_create_image_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_IMAGE_GEN, SERVER_SUBTEXT));
        assertEquals(
                mContext.getString(R.string.fusebox_canvas_subtext),
                mMediator.getToolSubtext(ToolMode.TOOL_MODE_CANVAS, SERVER_SUBTEXT));
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_DEEP_SEARCH, SERVER_SUBTEXT));
        assertEquals(
                "", mMediator.getToolSubtext(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD, SERVER_SUBTEXT));
    }

    @Test
    public void getToolSubtext_accordionDisabled_ignoresMenuTooltip() {
        OmniboxFeatures.setUseAccordionForTesting(false);
        assertEquals("", mMediator.getToolSubtext(ToolMode.TOOL_MODE_GEMINI_PRO, SERVER_SUBTEXT));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmPinnedSection_usesMenuTooltipAsSubtext() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseAccordionForTesting(true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(false);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState(SERVER_SUBTEXT));
        mMediator.onPlusButtonClicked();

        PopupButtonData ptmButton =
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).get(1);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, ptmButton.protoId);
        assertEquals(SERVER_SUBTEXT, ptmButton.subtext);
        assertEquals(SERVER_SUBTEXT, ptmButton.tooltip);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmToolsList_usesMenuTooltipAsSubtext() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState(SERVER_SUBTEXT));
        mMediator.onPlusButtonClicked();

        PopupButtonData ptmButton =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).get(2);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, ptmButton.protoId);
        assertEquals(SERVER_SUBTEXT, ptmButton.subtext);
        assertEquals(SERVER_SUBTEXT, ptmButton.tooltip);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_legacyTool_ignoresMenuTooltipForSubtext() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        PopupButtonData imageButton =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).get(1);
        assertEquals(ToolMode.TOOL_MODE_IMAGE_GEN, imageButton.protoId);
        assertEquals(
                mContext.getString(R.string.fusebox_create_image_subtext), imageButton.subtext);
        assertEquals("Create images, illustrations, and art", imageButton.tooltip);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupHeaders_accordionEnabled_suppressed() {
        OmniboxFeatures.setUseAccordionForTesting(true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertEquals(3, mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).size());
        assertEquals(2, mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).size());
        assertFalse(mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void popupHeaders_accordionDisabled_visible() {
        OmniboxFeatures.setUseAccordionForTesting(false);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        assertEquals(3, mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).size());
        assertEquals(2, mModel.get(FuseboxProperties.POPUP_MODEL_BUTTON_DATA_LIST).size());
        assertTrue(mModel.get(FuseboxProperties.POPUP_TOOL_HEADER_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_MODEL_HEADER_VISIBLE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_scrollableCarousel_includesAiModeInToolsList() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(/* value= */ true);
        OmniboxFeatures.setUseCarouselForTesting(/* value= */ true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(/* value= */ true);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, tools.get(0).protoId);
        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_fixedCarouselOrVertical_pinsAiMode() {
        OmniboxFeatures.setUseScrollableCarouselForTesting(/* value= */ false);
        recreateMediator();
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> pinnedTools =
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST);
        assertEquals(1, pinnedTools.size());
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, pinnedTools.get(0).protoId);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_variationsDisabled_includesAiModeInToolsList() {
        recreateMediator();
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, tools.get(0).protoId);
        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmPinnedSection_pinsPtmBelowAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseScrollableCarouselForTesting(false);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState());
        mMediator.onPlusButtonClicked();

        List<PopupButtonData> pinnedTools =
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST);
        assertEquals(2, pinnedTools.size());
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, pinnedTools.get(0).protoId);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, pinnedTools.get(1).protoId);
        List<PopupButtonData> unpinnedTools =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(1, unpinnedTools.size());
        assertEquals(ToolMode.TOOL_MODE_IMAGE_GEN, unpinnedTools.get(0).protoId);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmScrollableCarousel_preservesServerOrder() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setShowBottomSheetPopupForTesting(true);
        OmniboxFeatures.setUseCarouselForTesting(true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(true);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState());
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
        List<PopupButtonData> scrollableTools =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(3, scrollableTools.size());
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, scrollableTools.get(0).protoId);
        assertEquals(ToolMode.TOOL_MODE_IMAGE_GEN, scrollableTools.get(1).protoId);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, scrollableTools.get(2).protoId);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmVariationsDisabled_preservesServerOrder() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState());
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
        List<PopupButtonData> tools = mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(3, tools.size());
        assertEquals(ToolMode.TOOL_MODE_UNSPECIFIED, tools.get(0).protoId);
        assertEquals(ToolMode.TOOL_MODE_IMAGE_GEN, tools.get(1).protoId);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, tools.get(2).protoId);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void toolsList_ptmPlacementDesktop() {
        InputState state = createPtmAndImageInputState();
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        recreateMediator();
        mInputStateSupplier.set(state);
        mMediator.onPlusButtonClicked();
        assertTrue(mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).isEmpty());
        List<PopupButtonData> desktopTools =
                mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST);
        assertEquals(2, desktopTools.size());
        assertEquals(ToolMode.TOOL_MODE_IMAGE_GEN, desktopTools.get(0).protoId);
        assertEquals(ToolMode.TOOL_MODE_GEMINI_PRO, desktopTools.get(1).protoId);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void selectPtmTool_updatesRequestTypeChipAndSelection() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseScrollableCarouselForTesting(false);
        recreateMediator();
        InputState state = createPtmAndImageInputState();
        mInputStateSupplier.set(state);
        mMediator.onPlusButtonClicked();

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Omnibox.MobileFusebox.ToolButtonSelected", ToolMode.TOOL_MODE_GEMINI_PRO);
        PopupButtonData ptmButton =
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).get(1);
        ptmButton.onClicked.run();

        watcher.assertExpected();
        assertEquals(AutocompleteRequestType.PTM, mInput.getRequestType());
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_GEMINI_PRO)
                        .withToolConfigs(state.getToolConfigs().get(1))
                        .build());
        assertEquals(
                IconResourceIds.PTM_TOOL,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
        assertEquals("PTM Chip", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));

        mMediator.onPlusButtonClicked();
        assertTrue(
                mModel.get(FuseboxProperties.POPUP_PINNED_TOOL_BUTTON_DATA_LIST).get(1).selected);
    }

    @Test
    public void selectPtmTool_chipClickExitsByPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        recreateMediator();
        mInput.setRequestType(AutocompleteRequestType.PTM);
        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());

        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        recreateMediator();
        mInput.setRequestType(AutocompleteRequestType.PTM);
        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
    }

    @Test
    public void testOnInputStateChange_activeToolDeepSearch() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        ToolConfig config =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .setChipLabel("Deep Search Chip")
                        .setIcon(
                                Icon.newBuilder()
                                        .setIconIdValue(IconResourceIds.TRAVEL_EXPLORE)
                                        .build())
                        .build();
        InputState state =
                new InputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .withToolConfigs(new byte[][] {config.toByteArray()})
                        .build();

        mInputStateSupplier.set(state);

        assertEquals(
                "Deep Search Chip",
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
        assertEquals(
                IconResourceIds.TRAVEL_EXPLORE,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
        assertEquals("Deep Search Chip", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testOnInputStateChange_activeToolImageGen() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        ToolConfig config =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setChipLabel("Create Image Chip")
                        .setIcon(Icon.newBuilder().setIconIdValue(IconResourceIds.BANANA).build())
                        .build();
        InputState state =
                new InputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .withToolConfigs(new byte[][] {config.toByteArray()})
                        .build();

        mInputStateSupplier.set(state);

        assertEquals(
                "Create Image Chip",
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
        assertEquals(
                IconResourceIds.BANANA, mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
        assertEquals("Create Image Chip", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testOnInputStateChange_activeToolImageGen_imageCreate() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        ToolConfig config =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setChipLabel("Create Image Chip")
                        .setIcon(
                                Icon.newBuilder()
                                        .setIconIdValue(IconResourceIds.IMAGE_CREATE)
                                        .build())
                        .build();
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .withToolConfigs(config));

        assertEquals(
                "Create Image Chip",
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
        assertEquals(
                IconResourceIds.IMAGE_CREATE,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
        assertEquals("Create Image Chip", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testOnInputStateChange_activeToolUnspecified() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        InputState state =
                new InputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED).build();

        mInputStateSupplier.set(state);

        assertEquals(
                mContext.getString(R.string.acc_send_button_send_to_ai),
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
        assertEquals(
                IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
        assertEquals("AI Mode", mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_TEXT));
    }

    @Test
    public void testOnInputStateChange_searchRequestType() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        InputState state =
                new InputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED).build();
        mInputStateSupplier.set(state);

        mInput.setRequestType(AutocompleteRequestType.SEARCH);

        assertEquals(
                mContext.getString(R.string.acc_send_button_search_or_navigate),
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
    }

    @Test
    public void testOnInputStateChange_activeTool_fallback() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        InputState state =
                new InputStateBuilder().withActiveTool(ToolMode.TOOL_MODE_DEEP_SEARCH).build();

        mInputStateSupplier.set(state);

        assertEquals(
                mContext.getString(R.string.acc_send_button_send_to_ai),
                mModel.get(FuseboxProperties.NAVIGATE_BUTTON_CONTENT_DESCRIPTION));
        assertEquals(
                IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
    }

    @Test
    public void testOnInputStateChange_activeTool_unspecifiedIconFallback() {
        mInput.setRequestType(AutocompleteRequestType.AI_MODE);
        ToolConfig config =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setIcon(
                                Icon.newBuilder()
                                        .setIconIdValue(
                                                FuseboxIconUtils.UNSPECIFIED_ICON_RESOURCE_ID))
                        .build();
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveTool(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .withToolConfigs(config));

        assertEquals(
                IconResourceIds.SEARCH_LOUPE_WITH_SPARKLE,
                mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_ICON_ID));
    }

    @Test
    public void onAddRecentTab_inactiveTab_queuesLoadViaTabLoadingService() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        Tab inactiveTab = mockTab(2, JUnitTestGURLs.URL_1);
        when(inactiveTab.getWebContents()).thenReturn(null);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        mModel.get(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST).get(0).onClicked.run();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTabLoadingService).queueLoadIfNeeded(inactiveTab);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ON_DEMAND_BACKGROUND_TAB_CONTEXT_CAPTURE_OPTIMIZATION
                + ":cancel_load_on_deselection/true"
    })
    public void onAddRecentTab_cancelledTab_queuesLoadViaTabLoadingService() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        when(mWebContents.getRenderWidgetHostView()).thenReturn(mRenderWidgetHostView);
        Tab cancelledTab = mockTab(2, JUnitTestGURLs.URL_1);
        when(cancelledTab.needsReload()).thenReturn(true);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        mModel.get(FuseboxProperties.POPUP_RECENT_TABS_BUTTON_DATA_LIST).get(0).onClicked.run();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTabLoadingService).queueLoadIfNeeded(cancelledTab);
    }

    @Test
    public void attachmentLabels_usesInputStateConfigs() {
        setInputState(
                createDefaultInputStateBuilder()
                        .withAllowedInputTypes(
                                InputType.INPUT_TYPE_LENS_IMAGE,
                                InputType.INPUT_TYPE_LENS_FILE,
                                InputType.INPUT_TYPE_DRIVE)
                        .withInputTypeConfigs(
                                createLabelConfig(InputSource.INPUT_SOURCE_CAMERA, "Snap photo"),
                                createLabelConfig(InputSource.INPUT_SOURCE_GALLERY, "Photos"),
                                createLabelConfig(InputSource.INPUT_SOURCE_FILE_PICKER, "Docs"),
                                createLabelConfig(InputSource.INPUT_SOURCE_DRIVE, "Cloud Drive")));
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertEquals("Snap photo", mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_TEXT));
        assertEquals("Photos", mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_TEXT));
        assertEquals("Docs", mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_TEXT));
        assertEquals("Cloud Drive", mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_TEXT));
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_fallsBackOnPhoneForVisibleButtons() {
        recreateMediatorWithDriveAndPdfAllowed();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY,
                                InputSource.INPUT_SOURCE_FILE_PICKER,
                                InputSource.INPUT_SOURCE_DRIVE)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertDefaultPhoneAttachmentLabels();
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_sessionSwapUpdatesFileVisibilityBeforeFallback() {
        setCustomAttachmentLabelsInputState();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        assertTrue(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));

        SettableMonotonicObservableSupplier<InputState> newInputStateSupplier =
                ObservableSuppliers.createMonotonic();
        newInputStateSupplier.set(
                new InputStateBuilder()
                        .withAllowedInputTypes(InputType.INPUT_TYPE_DRIVE)
                        .withInputTypeConfigs(
                                createLabelConfig(InputSource.INPUT_SOURCE_CAMERA, "Snap photo"),
                                createLabelConfig(InputSource.INPUT_SOURCE_GALLERY, "Photos"),
                                createLabelConfig(InputSource.INPUT_SOURCE_DRIVE, "Cloud Drive"))
                        .build());
        doReturn(newInputStateSupplier)
                .when(mComposeboxQueryControllerBridge)
                .getInputStateSupplier();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM)
                        .build();

        mMediator.beginInput(mSession);

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_fallsBackOnDesktopAndSkipsHiddenButtons() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediatorWithDriveAndPdfAllowed();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_GALLERY,
                                InputSource.INPUT_SOURCE_FILE_PICKER,
                                InputSource.INPUT_SOURCE_DRIVE)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertEquals(
                mContext.getString(R.string.photo_picker_camera),
                mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_TEXT));
        assertEquals(
                mContext.getString(R.string.omnibox_navattach_add_images),
                mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_TEXT));
        assertEquals(
                mContext.getString(R.string.omnibox_navattach_add_files),
                mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_TEXT));
        assertEquals(
                mContext.getString(R.string.ntp_compose_add_drive),
                mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_TEXT));
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_nullInputStateAfterSessionSwapResetsToDefaults() {
        setCustomAttachmentLabelsInputState();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        swapToFreshSessionWithNullInputState();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE));
        assertTrue(mModel.get(FuseboxProperties.POPUP_TOOL_BUTTON_DATA_LIST).isEmpty());
        assertDefaultPhoneAttachmentLabels();
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_fakeboxPlusTapRecordsFallbackOnce() {
        recreateMediatorWithDriveAndPdfAllowed();
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        mMediator.endInput();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY,
                                InputSource.INPUT_SOURCE_FILE_PICKER,
                                InputSource.INPUT_SOURCE_DRIVE)
                        .build();

        mMediator.beginInput(mSession);

        assertNotEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
        assertDefaultPhoneAttachmentLabels();
        watcher.assertExpected();
    }

    @Test
    public void attachmentLabels_requestTypeChangeWhilePopupOpenDoesNotReemitFallback() {
        recreateMediatorWithDriveAndPdfAllowed();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_LABEL_FALLBACK_HISTOGRAM)
                        .build();

        mInput.setRequestType(AutocompleteRequestType.CANVAS);

        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_usesInputStateConfigs() {
        setCustomAttachmentIconsInputState();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertEquals(R.drawable.bolt_24dp, mModel.get(FuseboxProperties.POPUP_ATTACH_CAMERA_ICON));
        assertEquals(
                R.drawable.acute_24dp, mModel.get(FuseboxProperties.POPUP_ATTACH_GALLERY_ICON));
        assertEquals(R.drawable.ic_timer, mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_ICON));
        assertEquals(
                R.drawable.ic_globe_24dp, mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_ICON));
        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_fallsBackForVisibleButtons() {
        recreateMediatorWithDriveAndPdfAllowed();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY,
                                InputSource.INPUT_SOURCE_FILE_PICKER,
                                InputSource.INPUT_SOURCE_DRIVE)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertDefaultAttachmentIcons();
        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_skipsHiddenButtonsOnDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        setInputState(new InputStateBuilder().build());
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM,
                        InputSource.INPUT_SOURCE_GALLERY);

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertDefaultAttachmentIcons();
        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_nullInputStateAfterSessionSwapResetsToDefaults() {
        setCustomAttachmentIconsInputState();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        swapToFreshSessionWithNullInputState();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY)
                        .build();

        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_FILE_VISIBLE));
        assertFalse(mModel.get(FuseboxProperties.POPUP_ATTACH_DRIVE_VISIBLE));
        assertDefaultAttachmentIcons();
        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_fakeboxPlusTapRecordsFallbackOnce() {
        recreateMediatorWithDriveAndPdfAllowed();
        mInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP);
        mMediator.endInput();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM,
                                InputSource.INPUT_SOURCE_CAMERA,
                                InputSource.INPUT_SOURCE_GALLERY,
                                InputSource.INPUT_SOURCE_FILE_PICKER,
                                InputSource.INPUT_SOURCE_DRIVE)
                        .build();

        mMediator.beginInput(mSession);

        assertNotEquals(PopupState.HIDDEN, mModel.get(FuseboxProperties.POPUP_STATE));
        assertDefaultAttachmentIcons();
        watcher.assertExpected();
    }

    @Test
    public void attachmentIcons_requestTypeChangeWhilePopupOpenDoesNotReemitFallback() {
        recreateMediatorWithDriveAndPdfAllowed();
        mModel.get(FuseboxProperties.PLUS_BUTTON_CLICKED).run();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.ATTACHMENT_ICON_FALLBACK_HISTOGRAM)
                        .build();

        mInput.setRequestType(AutocompleteRequestType.CANVAS);

        watcher.assertExpected();
    }

    @Test
    public void onPlusButtonClicked_showPopup_recordsShownButtons() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, true)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.TAB_PICKER)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.CAMERA)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.GALLERY)
                        .expectIntRecord(
                                FuseboxMetrics.ATTACHMENT_BUTTON_SHOWN_HISTOGRAM,
                                FuseboxAttachmentButtonType.FILES)
                        .expectIntRecord(
                                FuseboxMetrics.MODEL_BUTTON_SHOWN_HISTOGRAM,
                                ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .expectIntRecord(
                                FuseboxMetrics.MODEL_BUTTON_SHOWN_HISTOGRAM,
                                ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build();

        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void fuseboxGuidedTourMode_unpinnedAccordion_highlightsAiModeAndExpandsAccordion() {
        mIsFuseboxGuidedTourModeActive = true;
        setUpAccordionPopup(/* aiModePinnedAbove= */ false);
        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));

        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
        assertTrue(isAiModeHighlighted());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void fuseboxGuidedTourMode_pinnedAccordion_highlightsAiModeWithoutExpandingAccordion() {
        mIsFuseboxGuidedTourModeActive = true;
        setUpAccordionPopup(/* aiModePinnedAbove= */ true);

        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
        assertTrue(isAiModeHighlighted());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void fuseboxGuidedTourMode_inactive_doesNotHighlightAiModeOrExpandAccordion() {
        setUpAccordionPopup(/* aiModePinnedAbove= */ false);

        mMediator.onPlusButtonClicked();

        assertFalse(mModel.get(FuseboxProperties.POPUP_ACCORDION_EXPANDED));
        assertFalse(isAiModeHighlighted());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void fuseboxGuidedTourMode_variationsDisabled_highlightsUnpinnedAiMode() {
        mIsFuseboxGuidedTourModeActive = true;
        recreateMediator();

        mMediator.onPlusButtonClicked();

        assertTrue(isAiModeHighlighted());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void fuseboxGuidedTourMode_variationsDisabled_inactive_doesNotHighlightAiMode() {
        recreateMediator();

        mMediator.onPlusButtonClicked();

        assertFalse(isAiModeHighlighted());
    }

    @Test
    public void testToolChipRemoved_viaRequestTypeButton_recordsToolChipRemovedByUser() {
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.CHIP_REMOVED_BY_USER_HISTOGRAM,
                        FuseboxMetrics.MobileFuseboxChipType.TOOL);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void onPlusButtonClicked_showPopup_recordsPinnedToolButtonsShown() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        OmniboxFeatures.setUseScrollableCarouselForTesting(false);
        recreateMediator();
        mInputStateSupplier.set(createPtmAndImageInputState());
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                FuseboxMetrics.ATTACHMENTS_POPUP_TOGGLED_HISTOGRAM, true)
                        .expectIntRecord(
                                FuseboxMetrics.TOOL_BUTTON_SHOWN_HISTOGRAM,
                                ToolMode.TOOL_MODE_UNSPECIFIED)
                        .expectIntRecord(
                                FuseboxMetrics.TOOL_BUTTON_SHOWN_HISTOGRAM,
                                ToolMode.TOOL_MODE_GEMINI_PRO)
                        .expectIntRecord(
                                FuseboxMetrics.TOOL_BUTTON_SHOWN_HISTOGRAM,
                                ToolMode.TOOL_MODE_IMAGE_GEN)
                        .build();

        mMediator.onPlusButtonClicked();

        histogramWatcher.assertExpected();
    }

    @Test
    public void onAiModeToolClicked_entersExplicitAimModeBeforeRequestType() {
        doRunnable(() -> assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType()))
                .when(mComposeboxQueryControllerBridge)
                .enterExplicitAimMode();
        mMediator.onPlusButtonClicked();

        clickToolButton(ToolMode.TOOL_MODE_UNSPECIFIED);

        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
    }

    @Test
    public void onImageGenToolClicked_doesNotEnterExplicitAimMode() {
        mMediator.onPlusButtonClicked();

        clickToolButton(ToolMode.TOOL_MODE_IMAGE_GEN);

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    @Test
    public void onRequestTypeButtonClicked_desktopToolRemoval_doesNotEnterExplicitAimMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_dynamicDisabled_aiModeShowsChipAndPopupCheckmarks() {
        recreateMobileMediator();
        addAttachment("img1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertTrue(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertTrue(hasSelectedModelButton());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_implicitAiModeSrp_hidesMobileChipAndPopupCheckmarks() {
        recreateMobileMediator();
        addAttachment("img1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        mMediator.onPlusButtonClicked();

        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        assertEquals(FuseboxState.EXPANDED, mModel.get(FuseboxProperties.FUSEBOX_STATE));
        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertFalse(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertFalse(hasSelectedModelButton());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_midSessionFlip_updatesMobileChipAndOpenPopupCheckmarks() {
        recreateMobileMediator();
        addAttachment("img1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));

        mMediator.onPlusButtonClicked();
        assertFalse(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertFalse(hasSelectedModelButton());

        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);

        assertTrue(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertTrue(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertTrue(hasSelectedModelButton());

        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);

        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertFalse(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertFalse(hasSelectedModelButton());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_midSessionFlipWithClosedPopup_updatesMobileChip() {
        recreateMobileMediator();
        addAttachment("img1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));

        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        assertTrue(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));

        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        assertFalse(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_specializedToolOnSrp_keepsChipVisible() {
        recreateMobileMediator();
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mMediator.onPlusButtonClicked();

        assertTrue(mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_VISIBLE));
        assertTrue(getToolButton(ToolMode.TOOL_MODE_IMAGE_GEN).selected);
        assertFalse(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);
        assertFalse(hasSelectedModelButton());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void fulfillmentMode_clickUnselectedAiModeInImplicitAiMode_entersExplicitAimMode() {
        recreateMobileMediator();
        addAttachment("img1", "token1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        mMediator.onPlusButtonClicked();
        assertFalse(getToolButton(ToolMode.TOOL_MODE_UNSPECIFIED).selected);

        clickToolButton(ToolMode.TOOL_MODE_UNSPECIFIED);

        assertEquals(PopupState.HIDDEN, (int) mModel.get(FuseboxProperties.POPUP_STATE));
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
    }

    @Test
    public void fulfillmentMode_observerRemovedOnEndInputDestroyAndSessionSwitch() {
        assertTrue(mFulfillmentModeSupplier.hasObservers());

        mMediator.endInput();
        assertFalse(mFulfillmentModeSupplier.hasObservers());

        mMediator.beginInput(mSession);
        assertTrue(mFulfillmentModeSupplier.hasObservers());
        mMediator.beginInput(mSession);
        assertTrue(mFulfillmentModeSupplier.hasObservers());

        SettableNonNullObservableSupplier<@FulfillmentMode Integer> nextSupplier =
                ObservableSuppliers.createNonNull(FulfillmentMode.SRP);
        doReturn(nextSupplier).when(mSession).getFulfillmentModeSupplier();
        mMediator.beginInput(mSession);
        assertFalse(mFulfillmentModeSupplier.hasObservers());
        assertTrue(nextSupplier.hasObservers());

        mMediator.destroy();
        assertFalse(nextSupplier.hasObservers());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void onRequestTypeButtonClicked_desktopSrpTool_returnsToSearchWithoutModelReset() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        setInputState(
                createDefaultInputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED)
                        .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .withWillFulfillInAim(false));
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        clearInvocations(mComposeboxQueryControllerBridge);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
        verify(mComposeboxQueryControllerBridge, never()).setActiveModel(anyInt());
        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void onRequestTypeButtonClicked_desktopSrpToolWithAttachments_preservesAttachments() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        recreateMediator();
        addAttachment("photo.png", "token-1", FuseboxAttachmentType.ATTACHMENT_IMAGE);
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        clearInvocations(mComposeboxQueryControllerBridge);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        assertEquals(1, mAttachments.size());
        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    @Test
    public void onRequestTypeButtonClicked_mobileAimTool_activatesSearchMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        recreateMediator();
        mInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);

        mModel.get(FuseboxProperties.REQUEST_TYPE_BUTTON_CLICKED).run();

        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
    }

    @Test
    public void attachCurrentTab_attachesEligibleTabWithoutPopupMetrics() {
        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(1).when(mTab1).getId();
        doReturn("Title1").when(mTab1).getTitle();
        doReturn(new GURL("https://www.google.com")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isInitialized();
        doReturn(mWebContents).when(mTab1).getWebContents();
        doReturn(mRenderWidgetHostView).when(mWebContents).getRenderWidgetHostView();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Omnibox.MobileFusebox.AttachmentButtonUsed")
                        .expectIntRecord(
                                "Omnibox.MobileFusebox.AiModeActivationSource",
                                AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT)
                        .build();

        assertTrue(
                mMediator.attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT));
        assertEquals(AutocompleteRequestType.AI_MODE, mInput.getRequestType());
        assertTrue(mAttachments.getAttachedTabIds().contains(1));
        assertEquals(
                FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                mAttachments.get(0).buttonType);
        assertFalse(mMediator.wasPopupItemSelected());
        histogramWatcher.assertExpected();
    }

    @Test
    public void attachCurrentTab_ineligibleTabReturnsFalse() {
        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(JUnitTestGURLs.NTP_URL).when(mTab1).getUrl();

        assertFalse(
                mMediator.attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT));
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
        assertTrue(mAttachments.isEmpty());
    }

    @Test
    public void attachCurrentTab_noInputSessionReturnsFalse() {
        mMediator.endInput();

        assertFalse(
                mMediator.attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION));
    }

    @Test
    public void attachCurrentTab_attachmentLimitReachedDoesNotActivateAiMode() {
        doReturn("token").when(mComposeboxQueryControllerBridge).addFile(any(), any(), any());
        for (int i = 0; i < FuseboxAttachmentModelList.MAX_ATTACHMENTS; i++) {
            assertTrue(
                    mAttachments.addFile(
                            FuseboxAttachment.forImage(
                                    /* thumbnail= */ null,
                                    "image_" + i,
                                    "image/png",
                                    TimeUtils.elapsedRealtimeMillis(),
                                    FuseboxAttachmentButtonType.CAMERA),
                            new byte[] {1}));
        }
        assertEquals(0, mAttachments.getRemainingAttachments());
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());

        doReturn(mTab1).when(mTabModelSelector).getCurrentTab();
        doReturn(1).when(mTab1).getId();
        doReturn("Title1").when(mTab1).getTitle();
        doReturn(new GURL("https://www.google.com")).when(mTab1).getUrl();
        doReturn(true).when(mTab1).isInitialized();
        doReturn(mWebContents).when(mTab1).getWebContents();
        doReturn(mRenderWidgetHostView).when(mWebContents).getRenderWidgetHostView();

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Omnibox.MobileFusebox.AiModeActivationSource")
                        .build();

        assertFalse(
                mMediator.attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION));
        assertEquals(AutocompleteRequestType.SEARCH, mInput.getRequestType());
        assertFalse(mAttachments.getAttachedTabIds().contains(1));
        histogramWatcher.assertExpected();
    }
}
