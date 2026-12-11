// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.ui.test.util.MockitoHelper.clearInvocations;

import android.graphics.Paint;
import android.graphics.drawable.Drawable;
import android.text.Spanned;
import android.text.style.ImageSpan;

import androidx.test.core.app.ApplicationProvider;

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

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineNameObserver;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.contextual_search.InputStateBuilder;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.ModelConfigProto.ModelConfig;
import org.chromium.components.omnibox.ToolConfigProto.ToolConfig;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.url.GURL;

/** Unit tests for {@link HintTextUpdater}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HintTextUpdaterUnitTest {
    private static final String AIM_ACTIVATION_HINT_TEXT = "Press tab then enter to ask AI Mode";
    private static final String SEARCH_ENGINE_NAME = "Google";
    private static final String SEARCH_ENGINE_HINT = "Search Google or type URL";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private LocationBarDataProvider mLocationBarDataProvider;
    @Mock private SearchEngineService mSearchEngineService;
    private final AutocompleteInput mAutocompleteInput = new AutocompleteInput();
    @Mock private LocationBarEmbedderUiOverrides mEmbedderUiOverrides;
    @Mock private Callback<CharSequence> mUpdateHintTextCallback;
    @Mock private Callback<CharSequence> mUpdateAccessibilityHintTextCallback;
    @Mock private FuseboxSessionState mFuseboxSessionState;
    @Mock private ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    @Mock private FuseboxCoordinator mFuseboxCoordinator;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;

    private final SettableNonNullObservableSupplier<Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
    private final SettableNonNullObservableSupplier<Integer> mFuseboxLayoutModeSupplier =
            ObservableSuppliers.createNonNull(FuseboxLayoutMode.TOOLBAR);
    private final SettableNonNullObservableSupplier<Boolean> mActivationChipVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mActivationChipSelectedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();

    @Captor private ArgumentCaptor<CharSequence> mHintTextCaptor;
    @Captor private ArgumentCaptor<SearchEngineNameObserver> mSearchEngineNameObserverCaptor;

    private final SettableMonotonicObservableSupplier<InputState> mInputStateSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<@FulfillmentMode Integer>
            mFulfillmentModeSupplier = ObservableSuppliers.createNonNull(FulfillmentMode.AIM);
    private final SettableMonotonicObservableSupplier<SearchEngineService>
            mSearchEngineServiceSupplier = ObservableSuppliers.createMonotonic();
    private final SettableNullableObservableSupplier<AiModeButtonUiConfig>
            mAiModeButtonUiConfigSupplier = ObservableSuppliers.createNullable();

    private HintTextUpdater mUpdater;
    private SearchEngineNameObserver mSearchEngineNameObserver;
    private OmniboxResourceProvider mResourceProvider;

    @Before
    public void setUp() {
        mAutocompleteInput.reset();
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setAutocompleteState(AutocompleteState.ENABLED);
        mAutocompleteInput.setPageUrl(GURL.emptyGURL());
        mAutocompleteInput.setPageTitle("");
        mAutocompleteInput.setUserText("");

        lenient()
                .when(mLocationBarDataProvider.getFuseboxSessionState())
                .thenReturn(mFuseboxSessionState);
        lenient()
                .when(mFuseboxSessionState.getFulfillmentModeSupplier())
                .thenReturn(mFulfillmentModeSupplier);
        lenient()
                .when(mFuseboxCoordinator.getFuseboxStateSupplier())
                .thenReturn(mFuseboxStateSupplier);
        lenient()
                .when(mFuseboxCoordinator.getFuseboxLayoutModeSupplier())
                .thenReturn(mFuseboxLayoutModeSupplier);

        FuseboxSessionState.setInstanceForTesting(mFuseboxSessionState);
        mProfileSupplier.set(mProfile);
        TrackerFactory.setTrackerForTests(mTracker);

        var context = ApplicationProvider.getApplicationContext();
        context.setTheme(R.style.Theme_BrowserUI_DayNight);
        mResourceProvider = new OmniboxResourceProvider(context, BrandedColorScheme.APP_DEFAULT);
        mUpdater =
                new HintTextUpdater(
                        mResourceProvider,
                        mLocationBarDataProvider,
                        mEmbedderUiOverrides,
                        mSearchEngineServiceSupplier,
                        mFuseboxCoordinator,
                        mActivationChipVisibilitySupplier,
                        mActivationChipSelectedSupplier,
                        mProfileSupplier,
                        mUpdateHintTextCallback,
                        mUpdateAccessibilityHintTextCallback);

        mAiModeButtonUiConfigSupplier.set(createTestAiModeButtonUiConfig(AIM_ACTIVATION_HINT_TEXT));
        lenient()
                .when(mSearchEngineService.getAiModeButtonUiConfigSupplier())
                .thenReturn(mAiModeButtonUiConfigSupplier);
        lenient()
                .when(mSearchEngineService.getOmniboxHintStringRes())
                .thenReturn(R.string.omnibox_empty_hint_with_dse_name);
        mSearchEngineServiceSupplier.set(mSearchEngineService);

        verify(mSearchEngineService)
                .addSearchEngineNameObserver(mSearchEngineNameObserverCaptor.capture());
        mSearchEngineNameObserver = mSearchEngineNameObserverCaptor.getValue();

        mUpdater.beginInput(mAutocompleteInput);
        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
    }

    private static AiModeButtonUiConfig createTestAiModeButtonUiConfig(String placeholderText) {
        return new AiModeButtonUiConfig(
                "AI Mode",
                "Ask AI Mode in Google Search",
                "AI Mode button, press Enter to ask AI Mode",
                "Always show AI Mode",
                placeholderText,
                GURL.emptyGURL(),
                /* navigationUrl= */ "",
                GURL.emptyGURL());
    }

    private void assertHintText(String expected) {
        verify(mUpdateHintTextCallback).onResult(mHintTextCaptor.capture());
        assertEquals(expected, mHintTextCaptor.getValue().toString().trim());
    }

    private void setupAimActivationHintEligible() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(true);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");
        mAutocompleteInput.setDisplayState(DisplayState.SUGGESTIONS);
    }

    private void setupAimActivationHintShowing() {
        setupAimActivationHintEligible();
        clearInvocations(mUpdateHintTextCallback);
        mUpdater.onTitleChanged();
        assertHintText(AIM_ACTIVATION_HINT_TEXT);
    }

    private void setInputState(InputState inputState) {
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        when(mFuseboxSessionState.getComposeboxQueryControllerBridge())
                .thenReturn(mComposeboxQueryControllerBridge);
        when(mComposeboxQueryControllerBridge.getInputStateSupplier())
                .thenReturn(mInputStateSupplier);
        mInputStateSupplier.set(inputState);
    }

    private static ModelConfig createModelConfig(@ModelMode int modelMode, String hintText) {
        return ModelConfig.newBuilder().setModelValue(modelMode).setHintText(hintText).build();
    }

    @Test
    public void testDefaultEnabledBehavior() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");

        mSearchEngineNameObserver.onSearchEngineNameChanged();

        verify(mUpdateHintTextCallback).onResult(mHintTextCaptor.capture());
        assertEquals("Search Google or type URL", mHintTextCaptor.getValue());
    }

    @Test
    public void testUpdateHintText_EmbedderControlledHint_DoesNotUpdate() {
        when(mEmbedderUiOverrides.isEmbedderControlledHint()).thenReturn(true);

        mSearchEngineNameObserver.onSearchEngineNameChanged();

        verify(mUpdateHintTextCallback, never()).onResult(any());
        verify(mUpdateAccessibilityHintTextCallback, never()).onResult(any());
    }

    @Test
    public void testUpdateHintText_SiteSearchActive_HidesHintText() {
        mAutocompleteInput.setSiteSearchData(new SiteSearchData("keyword", "Search keyword"));

        verify(mUpdateHintTextCallback).onResult(eq(""));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq(null));
    }

    @Test
    public void testGetOmniboxHintText_FuseboxSessionState() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");

        String searchEngineHint = "Search Google or type URL";
        String aiModeToolHint = "AI Mode Tool Hint";
        String clientAiModeHint = "Ask anything";
        String imageGenHint = "Image Gen Tool Hint";
        String deepSearchHint = "Deep Search Tool Hint";
        String canvasHint = "Canvas Tool Hint";

        when(mFuseboxSessionState.getComposeboxQueryControllerBridge())
                .thenReturn(mComposeboxQueryControllerBridge);
        when(mComposeboxQueryControllerBridge.getInputStateSupplier())
                .thenReturn(mInputStateSupplier);

        ToolConfig aiModeConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_UNSPECIFIED)
                        .setHintText(aiModeToolHint)
                        .build();
        ToolConfig imageGenConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setHintText(imageGenHint)
                        .build();
        ToolConfig deepSearchConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_DEEP_SEARCH)
                        .setHintText(deepSearchHint)
                        .build();
        ToolConfig canvasConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_CANVAS)
                        .setHintText(canvasHint)
                        .build();
        byte[][] toolConfigs =
                new byte[][] {
                    aiModeConfig.toByteArray(),
                    imageGenConfig.toByteArray(),
                    deepSearchConfig.toByteArray(),
                    canvasConfig.toByteArray()
                };
        // Test InputState is null (supplier starts as null).
        mUpdater.onTitleChanged();
        verify(mUpdateHintTextCallback).onResult(eq(searchEngineHint));
        clearInvocations(mUpdateHintTextCallback);

        InputState inputState = new InputStateBuilder().withToolConfigs(toolConfigs).build();
        mInputStateSupplier.set(inputState);

        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        verify(mUpdateHintTextCallback).onResult(eq(imageGenHint));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        verify(mUpdateHintTextCallback).onResult(eq(deepSearchHint));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.CANVAS);
        verify(mUpdateHintTextCallback).onResult(eq(canvasHint));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mUpdateHintTextCallback).onResult(eq(aiModeToolHint));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        when(mFuseboxSessionState.getComposeboxQueryControllerBridge()).thenReturn(null);
        mUpdater.onTitleChanged();
        verify(mUpdateHintTextCallback).onResult(eq(clientAiModeHint));
        when(mFuseboxSessionState.getComposeboxQueryControllerBridge())
                .thenReturn(mComposeboxQueryControllerBridge);

        clearInvocations(mUpdateHintTextCallback);
        InputState emptyHintState = new InputStateBuilder().withHintText("").build();
        mInputStateSupplier.set(emptyHintState);
        mUpdater.onTitleChanged();
        verify(mUpdateHintTextCallback).onResult(eq(clientAiModeHint));
    }

    @Test
    public void testGetOmniboxHintText_PtmRequestType() {
        ToolConfig ptmConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_GEMINI_PRO)
                        .setHintText("PTM Tool Hint")
                        .build();
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withToolConfigs(ptmConfig)
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.PTM);

        verify(mUpdateHintTextCallback).onResult(eq("PTM Tool Hint"));
    }

    @Test
    public void testGetOmniboxHintText_NoToolMatch_UsesInputStateHintText() {
        ToolConfig imageGenConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setHintText("Image Gen Tool Hint")
                        .build();
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withToolConfigs(imageGenConfig)
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mUpdateHintTextCallback).onResult(eq("Server Default Hint"));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        verify(mUpdateHintTextCallback).onResult(eq("Image Gen Tool Hint"));
    }

    @Test
    public void testGetOmniboxHintText_ToolMatchWithEmptyHint_UsesInputStateHintText() {
        ToolConfig deepSearchConfig =
                ToolConfig.newBuilder().setToolValue(ToolMode.TOOL_MODE_DEEP_SEARCH).build();
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withToolConfigs(deepSearchConfig)
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);

        verify(mUpdateHintTextCallback).onResult(eq("Server Default Hint"));
    }

    @Test
    public void testGetOmniboxHintText_NoToolMatchAndEmptyInputStateHint_UsesClientHint() {
        setInputState(new InputStateBuilder().withHintText("").build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));
    }

    @Test
    public void testGetOmniboxHintText_NoToolMatch_UsesActiveModelHintText() {
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(
                                createModelConfig(ModelMode.MODEL_MODE_GEMINI_REGULAR, "Fast Hint"),
                                createModelConfig(ModelMode.MODEL_MODE_GEMINI_PRO, "Pro Hint"))
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Pro Hint"));
    }

    @Test
    public void testGetOmniboxHintText_ToolHintTakesPrecedenceOverModelHint() {
        ToolConfig imageGenConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setHintText("Image Gen Tool Hint")
                        .build();
        setInputState(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withToolConfigs(imageGenConfig)
                        .withModelConfigs(
                                createModelConfig(ModelMode.MODEL_MODE_GEMINI_PRO, "Pro Hint"))
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        verify(mUpdateHintTextCallback).onResult(eq("Image Gen Tool Hint"));
    }

    @Test
    public void testGetOmniboxHintText_ModelMatchWithEmptyHint_UsesInputStateHintText() {
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withModelConfigs(createModelConfig(ModelMode.MODEL_MODE_GEMINI_PRO, ""))
                        .build());

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Server Default Hint"));
    }

    @Test
    public void testGetOmniboxHintText_ActiveModelChange_UpdatesHint() {
        InputStateBuilder builder =
                new InputStateBuilder()
                        .withModelConfigs(
                                createModelConfig(ModelMode.MODEL_MODE_GEMINI_REGULAR, "Fast Hint"),
                                createModelConfig(ModelMode.MODEL_MODE_GEMINI_PRO, "Pro Hint"));
        setInputState(builder.withActiveModel(ModelMode.MODEL_MODE_GEMINI_REGULAR).build());
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        // Restart the session so the updater observes the stubbed bridge.
        mUpdater.beginInput(mAutocompleteInput);
        clearInvocations(mUpdateHintTextCallback);

        mInputStateSupplier.set(builder.withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO).build());
        verify(mUpdateHintTextCallback).onResult(eq("Pro Hint"));

        mUpdater.endInput();
        clearInvocations(mUpdateHintTextCallback);
        mInputStateSupplier.set(
                builder.withActiveModel(ModelMode.MODEL_MODE_GEMINI_REGULAR).build());
        verify(mUpdateHintTextCallback, never()).onResult(any());
    }

    @Test
    public void testGetOmniboxHintText_noSessionStateFallback() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");

        clearInvocations(mUpdateHintTextCallback);
        mSearchEngineNameObserver.onSearchEngineNameChanged();
        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));
    }

    @Test
    public void testGetOmniboxHintText_SessionStateNotConsultedAfterEndInput() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        clearInvocations(mUpdateHintTextCallback, mFuseboxSessionState);

        mUpdater.endInput();

        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));
        verifyNoInteractions(mFuseboxSessionState);
    }

    @Test
    public void testGetOmniboxHintText_SessionStateNotConsultedForSearchRequest() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        clearInvocations(mUpdateHintTextCallback, mFuseboxSessionState);

        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));
        verifyNoInteractions(mFuseboxSessionState);
    }

    @Test
    public void testGetOmniboxHintText_DefaultSearchEngine() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");
        when(mSearchEngineService.getOmniboxHintStringRes())
                .thenReturn(R.string.omnibox_empty_hint_with_dse_name);

        clearInvocations(mUpdateHintTextCallback);
        mUpdater.onTitleChanged();
        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));

        clearInvocations(mUpdateHintTextCallback);
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Yahoo");
        when(mSearchEngineService.getOmniboxHintStringRes())
                .thenReturn(R.string.omnibox_empty_hint_with_dse_name);
        mSearchEngineNameObserver.onSearchEngineNameChanged();
        verify(mUpdateHintTextCallback).onResult(eq("Search Yahoo or type URL"));
    }

    @Test
    public void testAimActivationHint_ShowHint() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(true);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(mHintTextCaptor.capture());
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq(AIM_ACTIVATION_HINT_TEXT));
        CharSequence hintText = mHintTextCaptor.getValue();
        assertTrue(hintText.toString().contains("Press tab then enter to ask AI Mode"));

        assertTrue(hintText instanceof Spanned);
        Spanned spanned = (Spanned) hintText;
        ImageSpan[] imageSpans = spanned.getSpans(0, spanned.length(), ImageSpan.class);
        Drawable drawable = imageSpans[0].getDrawable();
        assertNotNull(drawable);

        // Verify dynamic sizing when measured with different Paint text sizes.
        Paint paint = new Paint();
        paint.setTextSize(20f);
        imageSpans[0].getSize(paint, hintText, 0, spanned.length(), null);
        assertEquals(20, drawable.getBounds().width());
        assertEquals(20, drawable.getBounds().height());

        paint.setTextSize(48f);
        imageSpans[0].getSize(paint, hintText, 0, spanned.length(), null);
        assertEquals(48, drawable.getBounds().width());
        assertEquals(48, drawable.getBounds().height());
    }

    @Test
    public void testAimActivationHint_ShowEmptyHintWhenTrackerSaysNo() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(false);
        when(mSearchEngineService.getSearchEngineName()).thenReturn("DuckDuckGo");
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(eq(""));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Search DuckDuckGo or type URL"));
    }

    @Test
    public void testAimActivationHint_FuseboxDisabled_showsHint() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(true);
        mFuseboxStateSupplier.set(FuseboxState.DISABLED);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        clearInvocations(mUpdateHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(mHintTextCaptor.capture());
        assertTrue(
                mHintTextCaptor
                        .getValue()
                        .toString()
                        .contains("Press tab then enter to ask AI Mode"));
    }

    @Test
    public void testAimActivationHint_FuseboxDisabled_showsEmptyHintWhenTrackerSaysNo() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(false);
        mFuseboxStateSupplier.set(FuseboxState.DISABLED);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        clearInvocations(mUpdateHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(eq(""));
    }

    @Test
    public void testAimActivationHint_ResetsShownFlagOnEndInput() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT)).thenReturn(true);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        mUpdater.onTitleChanged();
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT);

        mUpdater.onTitleChanged();
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT);

        mUpdater.endInput();
        verify(mTracker).dismissed(FeatureConstants.AIM_ACTIVATION_HINT);
        mUpdater.beginInput(mAutocompleteInput);
        mUpdater.onTitleChanged();
        verify(mTracker, times(2)).shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT);
    }

    @Test
    public void testAimActivationHint_ChipSelectedClearsHint() {
        setupAimActivationHintShowing();
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT);

        // Selecting the activation chip clears the visual hint but keeps the accessibility hint.
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback, mTracker);
        mActivationChipSelectedSupplier.set(true);
        assertHintText("");
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq(SEARCH_ENGINE_HINT));
        verify(mTracker, never()).dismissed(any());

        // Deselecting the activation chip restores the hint without re-querying the tracker.
        clearInvocations(mUpdateHintTextCallback, mTracker);
        mActivationChipSelectedSupplier.set(false);
        assertHintText(AIM_ACTIVATION_HINT_TEXT);
        verify(mTracker, never()).shouldTriggerHelpUi(any());

        // Ending input dismisses the tracker.
        mUpdater.endInput();
        verify(mTracker).dismissed(FeatureConstants.AIM_ACTIVATION_HINT);
    }

    @Test
    public void testAimActivationHint_ChipSelectedInDrafting_ShowsDefaultHint() {
        setupAimActivationHintEligible();
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        when(mSearchEngineService.getOmniboxHintStringRes())
                .thenReturn(R.string.omnibox_empty_hint_with_dse_name);

        // Selecting the activation chip in SUGGESTIONS clears the hint.
        mActivationChipSelectedSupplier.set(true);
        clearInvocations(mUpdateHintTextCallback);

        // When suggestions collapse to DRAFTING, the default search hint is restored.
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING);
        assertHintText(SEARCH_ENGINE_HINT);

        // When disengaged into DRAFTING_NO_FOCUS, the default search hint is also shown.
        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        assertHintText(SEARCH_ENGINE_HINT);

        // When suggestions reopen, hint is cleared again.
        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setDisplayState(DisplayState.SUGGESTIONS);
        assertHintText("");
    }

    @Test
    public void testChipVisibleInAiMode_keepsAiModeHint() {
        setupAimActivationHintEligible();
        setInputState(new InputStateBuilder().withHintText("").build());
        clearInvocations(mUpdateHintTextCallback);

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));
    }

    @Test
    public void testChipSelectedInAiMode_keepsAiModeHint() {
        setInputState(new InputStateBuilder().withHintText("").build());
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mAutocompleteInput.setDisplayState(DisplayState.SUGGESTIONS);
        clearInvocations(mUpdateHintTextCallback);

        mActivationChipSelectedSupplier.set(true);

        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));
    }

    @Test
    public void testAimActivationHint_ChipSelectedInDrafting_NonEmptyUserText_HidesHint() {
        setupAimActivationHintEligible();
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        when(mSearchEngineService.getOmniboxHintStringRes())
                .thenReturn(R.string.omnibox_empty_hint_with_dse_name);

        mActivationChipSelectedSupplier.set(true);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING);
        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);

        mAutocompleteInput.setUserText("query");
        assertHintText("");
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq(SEARCH_ENGINE_HINT));

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mAutocompleteInput.setUserText("");
        assertHintText(SEARCH_ENGINE_HINT);
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq(SEARCH_ENGINE_HINT));
    }

    @Test
    public void testAimActivationHint_FallbackToDefaultIfChipNotVisible_toolbarMode() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.TOOLBAR);
        mActivationChipVisibilitySupplier.set(false);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");

        clearInvocations(mUpdateHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));
    }

    @Test
    public void testSuggestionsPopover_ConventionalSearchFocused_RemovesHintText() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("DuckDuckGo");
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mUpdateHintTextCallback).onResult(eq(""));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Search DuckDuckGo or type URL"));
    }

    @Test
    public void testAimActivationHint_StandbyOnTabFocus_KeepsAccessibilityHint() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn("DuckDuckGo");
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);
        mAutocompleteInput.setUserText("");
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mUpdater.onTitleChanged();

        verify(mTracker, never()).shouldTriggerHelpUi(any());
        verify(mUpdateHintTextCallback).onResult(eq(""));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Search DuckDuckGo or type URL"));
    }

    @Test
    public void testAimActivationHint_UpdatesWithAiModeButtonUiConfig() {
        setupAimActivationHintShowing();

        clearInvocations(mUpdateHintTextCallback);
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig("Press tab then enter to ask AI Mode for Bing"));
        assertHintText("Press tab then enter to ask AI Mode for Bing");

        clearInvocations(mUpdateHintTextCallback);
        mAiModeButtonUiConfigSupplier.set(null);
        assertHintText("");
    }

    @Test
    public void testSuggestionsPopover_DraftingNoFocus_ShowsHintText() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        when(mSearchEngineService.getSearchEngineName()).thenReturn("Google");
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);

        clearInvocations(mUpdateHintTextCallback);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        verify(mUpdateHintTextCallback).onResult(eq("Search Google or type URL"));
    }

    @Test
    public void testGetOmniboxHintText_AimRequestWithSrpFulfillment_ShowsAskDseHint() {
        ToolConfig imageGenConfig =
                ToolConfig.newBuilder()
                        .setToolValue(ToolMode.TOOL_MODE_IMAGE_GEN)
                        .setHintText("Image Gen Tool Hint")
                        .build();
        setInputState(
                new InputStateBuilder()
                        .withHintText("Server Default Hint")
                        .withToolConfigs(imageGenConfig)
                        .build());
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mUpdateHintTextCallback).onResult(eq("Ask Google"));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Ask Google"));

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        verify(mUpdateHintTextCallback).onResult(eq("Ask Google"));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Ask Google"));

        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        verify(mUpdateHintTextCallback).onResult(eq("Image Gen Tool Hint"));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Image Gen Tool Hint"));
    }

    @Test
    public void testGetOmniboxHintText_FulfillmentModeChange_UpdatesHint() {
        setInputState(new InputStateBuilder().withHintText("Server AIM Hint").build());
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        clearInvocations(mUpdateHintTextCallback);

        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        verify(mUpdateHintTextCallback).onResult(eq("Server AIM Hint"));

        clearInvocations(mUpdateHintTextCallback);
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        verify(mUpdateHintTextCallback).onResult(eq("Ask Google"));

        mUpdater.endInput();
        assertFalse(mFulfillmentModeSupplier.hasObservers());
        clearInvocations(mUpdateHintTextCallback);
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        verify(mUpdateHintTextCallback, never()).onResult(any());
    }

    @Test
    public void testSuggestionsPopover_AimRequestWithSrpFulfillment_ShowsAskDseHint() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mActivationChipVisibilitySupplier.set(true);
        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        clearInvocations(mUpdateHintTextCallback, mUpdateAccessibilityHintTextCallback);

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Ask Google"));
        verify(mUpdateAccessibilityHintTextCallback).onResult(eq("Ask Google"));
    }

    @Test
    public void testGetOmniboxHintText_NullSessionState_FallsBackToAimHint() {
        when(mSearchEngineService.getSearchEngineName()).thenReturn(SEARCH_ENGINE_NAME);
        FuseboxSessionState.setInstanceForTesting(null);
        mUpdater.beginInput(mAutocompleteInput);
        clearInvocations(mUpdateHintTextCallback);

        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        verify(mUpdateHintTextCallback).onResult(eq("Ask anything"));
    }
}
