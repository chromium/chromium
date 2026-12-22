// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.basic;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.text.Spannable;
import android.text.style.ForegroundColorSpan;
import android.text.style.StyleSpan;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.omnibox.MatchClassificationStyle;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.UrlBarData;
import org.chromium.chrome.browser.omnibox.styles.BadgedIconDrawable;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState.IconSize;
import org.chromium.chrome.browser.omnibox.styles.OmniboxImageSupplier;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteUIContext;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionHost;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionInSuggest;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxContextualSearchFulfillmentAction;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxLensOverlayAction;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxPedal;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatch.MatchClassification;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.DocumentType;
import org.chromium.components.omnibox.FormattedStringProto.FormattedString;
import org.chromium.components.omnibox.FormattedStringProto.FormattedString.ColorType;
import org.chromium.components.omnibox.FormattedStringProto.FormattedString.FormattedStringFragment;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxSuggestionKind;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.SuggestTemplateInfoProto.SuggestTemplateInfo;
import org.chromium.components.omnibox.SuggestTemplateInfoProtoIntDef.ActionType;
import org.chromium.components.omnibox.SuggestTemplateInfoProtoIntDef.IconType;
import org.chromium.components.omnibox.action.ActionPresentationMode;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/** Tests for {@link BasicSuggestionProcessor}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BasicSuggestionProcessorUnitTest {
    private static final @DrawableRes int ICON_BOOKMARK = R.drawable.ic_star_24dp;
    private static final @DrawableRes int ICON_GLOBE = R.drawable.ic_globe_24dp;
    private static final @DrawableRes int ICON_HISTORY = R.drawable.ic_history_24dp;
    private static final @DrawableRes int ICON_MAGNIFIER = R.drawable.ic_suggestion_magnifier;
    private static final @DrawableRes int ICON_TRENDS = R.drawable.trending_up_black_24dp;
    private static final @DrawableRes int ICON_VOICE = R.drawable.ic_mic_white_24dp;
    private static final @DrawableRes int ICON_DRIVE_LOGO = R.drawable.ic_drive_logo_24dp;
    private static final @DrawableRes int ICON_FAVICON = 0; // Favicons do not come from resources.

    private static final Map<Integer, String> ICON_TYPE_NAMES;

    static {
        Map<Integer, String> map = new HashMap<>();
        map.put(ICON_BOOKMARK, "BOOKMARK");
        map.put(ICON_HISTORY, "HISTORY");
        map.put(ICON_GLOBE, "GLOBE");
        map.put(ICON_MAGNIFIER, "MAGNIFIER");
        map.put(ICON_VOICE, "VOICE");
        map.put(ICON_DRIVE_LOGO, "DRIVE_LOGO");
        map.put(ICON_FAVICON, "FAVICON");
        ICON_TYPE_NAMES = map;
    }

    private static final Map<Integer, String> SUGGESTION_TYPE_NAMES;

    static {
        Map<Integer, String> map = new HashMap<>();
        map.put(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "URL_WHAT_YOU_TYPED");
        map.put(OmniboxSuggestionType.HISTORY_URL, "HISTORY_URL");
        map.put(OmniboxSuggestionType.HISTORY_TITLE, "HISTORY_TITLE");
        map.put(OmniboxSuggestionType.HISTORY_BODY, "HISTORY_BODY");
        map.put(OmniboxSuggestionType.HISTORY_KEYWORD, "HISTORY_KEYWORD");
        map.put(OmniboxSuggestionType.NAVSUGGEST, "NAVSUGGEST");
        map.put(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, "SEARCH_WHAT_YOU_TYPED");
        map.put(OmniboxSuggestionType.SEARCH_HISTORY, "SEARCH_HISTORY");
        map.put(OmniboxSuggestionType.SEARCH_SUGGEST, "SEARCH_SUGGEST");
        map.put(OmniboxSuggestionType.SEARCH_SUGGEST_ENTITY, "SEARCH_SUGGEST_ENTITY");
        map.put(OmniboxSuggestionType.SEARCH_SUGGEST_TAIL, "SEARCH_SUGGEST_TAIL");
        map.put(OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED, "SEARCH_SUGGEST_PERSONALIZED");
        map.put(OmniboxSuggestionType.SEARCH_SUGGEST_PROFILE, "SEARCH_SUGGEST_PROFILE");
        map.put(OmniboxSuggestionType.SEARCH_OTHER_ENGINE, "SEARCH_OTHER_ENGINE");
        map.put(OmniboxSuggestionType.NAVSUGGEST_PERSONALIZED, "NAVSUGGEST_PERSONALIZED");
        map.put(OmniboxSuggestionType.VOICE_SUGGEST, "VOICE_SUGGEST");
        map.put(OmniboxSuggestionType.DOCUMENT_SUGGESTION, "DOCUMENT_SUGGESTION");
        // Note: CALCULATOR suggestions are not handled by basic suggestion processor.
        // These suggestions are now processed by AnswerSuggestionProcessor instead.
        SUGGESTION_TYPE_NAMES = map;
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SuggestionHost mSuggestionHost;
    @Mock private Bitmap mBitmap;
    @Mock private OmniboxImageSupplier mImageSupplier;
    @Mock private Supplier<Tab> mTabSupplier;
    @Mock private Supplier<ShareDelegate> mShareDelegateSupplier;
    @Mock private OmniboxActionDelegate mActionDelegate;

    private BasicSuggestionProcessor mProcessor;
    private AutocompleteUIContext mUiContext;
    private AutocompleteMatch mSuggestion;
    private PropertyModel mModel;
    private AutocompleteInput mInput;
    private OmniboxResourceProvider mResourceProvider;

    private static class BookmarkPredicate implements BasicSuggestionProcessor.BookmarkState {
        boolean mState;

        @Override
        public boolean isBookmarked(GURL url) {
            return mState;
        }
    }

    private final BookmarkPredicate mIsBookmarked = new BookmarkPredicate();

    @Before
    public void setUp() {
        var context =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mResourceProvider = new OmniboxResourceProvider(context, BrandedColorScheme.APP_DEFAULT);
        mUiContext =
                new AutocompleteUIContext(
                        context,
                        mResourceProvider,
                        mSuggestionHost,
                        null,
                        mImageSupplier,
                        mIsBookmarked,
                        mTabSupplier,
                        mShareDelegateSupplier,
                        ObservableSuppliers.createNonNull(ControlsPosition.TOP),
                        mActionDelegate);
        mProcessor = new BasicSuggestionProcessor(mUiContext);
        mInput = new AutocompleteInput();
    }

    @After
    public void tearDown() {
        mInput.reset();
    }

    /**
     * Create Suggestion for test. Do not use directly; use helper methods to create specific
     * suggestion type instead.
     */
    private AutocompleteMatchBuilder createSuggestionBuilder(int type, String title) {
        return AutocompleteMatchBuilder.searchWithType(type).setDisplayText(title);
    }

    /** Create search suggestion for test. */
    private void createSearchSuggestion(int type, String title) {
        mSuggestion = createSuggestionBuilder(type, title).setIsSearch(true).build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
    }

    /**
     * Create search suggestion with a description, its classifications and a SuggestTemplateInfo
     * for test.
     */
    private void createSearchSuggestionWithTemplate(
            String title,
            String description,
            List<MatchClassification> descriptionClassifications,
            SuggestTemplateInfo template) {
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, title)
                        .setIsSearch(true)
                        .setDescription(description)
                        .setDescriptionClassifications(descriptionClassifications)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
    }

    /**
     * Returns a FormattedString for {@code text} whose first {@code prefixLength} characters are
     * bold and use the ACTION_HIGH color. The rest of the text has no style.
     */
    private static FormattedString createFormattedString(String text, int prefixLength) {
        return FormattedString.newBuilder()
                .setText(text)
                .addFragments(
                        FormattedStringFragment.newBuilder()
                                .setStartIndex(0)
                                .setText(text.substring(0, prefixLength))
                                .setColor(ColorType.COLOR_SUGGEST_ACTION_HIGH)
                                .setIsBolded(true))
                .addFragments(
                        FormattedStringFragment.newBuilder()
                                .setStartIndex(prefixLength)
                                .setText(text.substring(prefixLength)))
                .build();
    }

    /** Returns {@code text} with a {@code color} span over the whole text. */
    private static SuggestionSpannable createColoredText(String text, @ColorInt int color) {
        SuggestionSpannable coloredText = new SuggestionSpannable(text);
        coloredText.setSpan(
                new ForegroundColorSpan(color),
                /* start= */ 0,
                /* end= */ text.length(),
                Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
        return coloredText;
    }

    private void verifyStarterPackFallbackIcon(
            @StarterPackId int starterPackId, @DrawableRes int expectedDrawableRes) {
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.STARTER_PACK, "")
                        .setIsSearch(false)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .setStarterPackId(starterPackId)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertFalse(icon.allowTint);
        assertFalse(icon.useRoundedCorners);
        assertEquals(OmniboxDrawableState.IconSize.LARGE, icon.size);
        assertEquals(Resources.ID_NULL, icon.resourceIdForTesting);
        assertTrue(icon.drawable instanceof LayerDrawable);
        LayerDrawable layered = (LayerDrawable) icon.drawable;
        assertEquals(2, layered.getNumberOfLayers());
        assertTrue(layered.getDrawable(0) instanceof GradientDrawable);
        GradientDrawable background = (GradientDrawable) layered.getDrawable(0);
        assertEquals(GradientDrawable.RECTANGLE, background.getShape());
        assertEquals(
                mResourceProvider.getStarterPackIconBackgroundColor(),
                background.getColor().getDefaultColor());
        assertEquals(
                mResourceProvider.getDimen(R.dimen.omnibox_small_icon_rounding_radius),
                background.getCornerRadius(),
                0.01f);
        assertEquals(expectedDrawableRes, shadowOf(layered.getDrawable(1)).getCreatedFromResId());
        verify(mImageSupplier, never()).fetchFavicon(any(), any());
    }

    /** Create URL suggestion with supplied text and target URL for test. */
    private void createUrlSuggestion(int type, String title, GURL url) {
        mSuggestion = createSuggestionBuilder(type, title).setIsSearch(false).setUrl(url).build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
    }

    /** Create URL suggestion for test. */
    private void createUrlSuggestion(int type, String title) {
        createUrlSuggestion(type, title, GURL.emptyGURL());
    }

    /** Create switch to tab suggestion for test. */
    private void createSwitchToTabSuggestion(int type) {
        mSuggestion =
                new AutocompleteMatchBuilder(type)
                        .setIsSearch(true)
                        .setHasTabMatch(true)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .setDisplayText("tab switch")
                        .setActions(
                                List.of(
                                        new OmniboxActionInSuggest(
                                                0,
                                                "tab switch",
                                                "tab switch",
                                                ActionType.CHROME_TAB_SWITCH,
                                                "https://google.com",
                                                /* tabId= */ 0,
                                                ActionPresentationMode.BUTTON)))
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
    }

    private void assertSuggestionTypeAndIcon(
            @OmniboxSuggestionType int expectedType, @DrawableRes int expectedIconRes) {
        OmniboxDrawableState sds = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(sds);
        assertEquals(
                String.format(
                        "%s: Want Icon %s, Got %s",
                        SUGGESTION_TYPE_NAMES.get(expectedType),
                        ICON_TYPE_NAMES.get(expectedIconRes),
                        ICON_TYPE_NAMES.get(sds.resourceIdForTesting)),
                expectedIconRes,
                sds.resourceIdForTesting);
    }

    @Test
    public void getSuggestionIconTypeForSearch_Default() {
        int[][] testCases = {
            {OmniboxSuggestionType.URL_WHAT_YOU_TYPED, ICON_MAGNIFIER},
            {OmniboxSuggestionType.HISTORY_URL, ICON_MAGNIFIER},
            {OmniboxSuggestionType.HISTORY_TITLE, ICON_MAGNIFIER},
            {OmniboxSuggestionType.HISTORY_BODY, ICON_MAGNIFIER},
            {OmniboxSuggestionType.HISTORY_KEYWORD, ICON_MAGNIFIER},
            {OmniboxSuggestionType.NAVSUGGEST, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_HISTORY, ICON_HISTORY},
            {OmniboxSuggestionType.SEARCH_SUGGEST, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_SUGGEST_ENTITY, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_SUGGEST_TAIL, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED, ICON_HISTORY},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PROFILE, ICON_MAGNIFIER},
            {OmniboxSuggestionType.SEARCH_OTHER_ENGINE, ICON_MAGNIFIER},
            {OmniboxSuggestionType.NAVSUGGEST_PERSONALIZED, ICON_MAGNIFIER},
            {OmniboxSuggestionType.VOICE_SUGGEST, ICON_VOICE},
            {OmniboxSuggestionType.DOCUMENT_SUGGESTION, ICON_DRIVE_LOGO},
        };

        mProcessor.onNativeInitialized();
        for (int[] testCase : testCases) {
            createSearchSuggestion(testCase[0], "");
            assertEquals(
                    SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                    mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
            assertSuggestionTypeAndIcon(testCase[0], testCase[1]);
        }
    }

    @Test
    public void getSuggestionIconTypeForUrl_Default() {
        int[][] testCases = {
            {OmniboxSuggestionType.URL_WHAT_YOU_TYPED, ICON_GLOBE},
            {OmniboxSuggestionType.HISTORY_URL, ICON_GLOBE},
            {OmniboxSuggestionType.HISTORY_TITLE, ICON_GLOBE},
            {OmniboxSuggestionType.HISTORY_BODY, ICON_GLOBE},
            {OmniboxSuggestionType.HISTORY_KEYWORD, ICON_GLOBE},
            {OmniboxSuggestionType.NAVSUGGEST, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_HISTORY, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_SUGGEST, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_SUGGEST_ENTITY, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_SUGGEST_TAIL, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PROFILE, ICON_GLOBE},
            {OmniboxSuggestionType.SEARCH_OTHER_ENGINE, ICON_GLOBE},
            {OmniboxSuggestionType.NAVSUGGEST_PERSONALIZED, ICON_GLOBE},
            {OmniboxSuggestionType.VOICE_SUGGEST, ICON_GLOBE},
            {OmniboxSuggestionType.DOCUMENT_SUGGESTION, ICON_DRIVE_LOGO},
        };

        mProcessor.onNativeInitialized();
        for (int[] testCase : testCases) {
            createUrlSuggestion(testCase[0], "");
            assertEquals(
                    testCase[0] == OmniboxSuggestionType.DOCUMENT_SUGGESTION
                            ? SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION
                            : SuggestionViewProperties.TextLine2ContentDisplayType.URL,
                    mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
            assertSuggestionTypeAndIcon(testCase[0], testCase[1]);
        }
    }

    @Test
    public void getSuggestionIconTypeForBookmarks_Default() {
        int[][] testCases = {
            {OmniboxSuggestionType.URL_WHAT_YOU_TYPED, ICON_BOOKMARK},
            {OmniboxSuggestionType.HISTORY_URL, ICON_BOOKMARK},
            {OmniboxSuggestionType.HISTORY_TITLE, ICON_BOOKMARK},
            {OmniboxSuggestionType.HISTORY_BODY, ICON_BOOKMARK},
            {OmniboxSuggestionType.HISTORY_KEYWORD, ICON_BOOKMARK},
            {OmniboxSuggestionType.NAVSUGGEST, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_HISTORY, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_SUGGEST, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_SUGGEST_ENTITY, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_SUGGEST_TAIL, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PROFILE, ICON_BOOKMARK},
            {OmniboxSuggestionType.SEARCH_OTHER_ENGINE, ICON_BOOKMARK},
            {OmniboxSuggestionType.NAVSUGGEST_PERSONALIZED, ICON_BOOKMARK},
            {OmniboxSuggestionType.VOICE_SUGGEST, ICON_BOOKMARK},
            {OmniboxSuggestionType.DOCUMENT_SUGGESTION, ICON_DRIVE_LOGO},
        };

        mIsBookmarked.mState = true;

        mProcessor.onNativeInitialized();
        for (int[] testCase : testCases) {
            createUrlSuggestion(testCase[0], "");
            assertEquals(
                    testCase[0] == OmniboxSuggestionType.DOCUMENT_SUGGESTION
                            ? SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION
                            : SuggestionViewProperties.TextLine2ContentDisplayType.URL,
                    mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
            assertSuggestionTypeAndIcon(testCase[0], testCase[1]);
        }
    }

    @Test
    public void getSuggestionIconTypeForTrendingQueries() {
        int[][] testCases = {
            {OmniboxSuggestionType.URL_WHAT_YOU_TYPED, ICON_TRENDS},
            {OmniboxSuggestionType.SEARCH_HISTORY, ICON_HISTORY},
            {OmniboxSuggestionType.SEARCH_SUGGEST, ICON_TRENDS},
            {OmniboxSuggestionType.SEARCH_SUGGEST_TAIL, ICON_TRENDS},
            {OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED, ICON_HISTORY},
            {OmniboxSuggestionType.VOICE_SUGGEST, ICON_VOICE},
        };

        mProcessor.onNativeInitialized();
        for (int[] testCase : testCases) {
            mSuggestion = createSuggestionBuilder(testCase[0], "").addSubtype(143).build();
            mModel = mProcessor.createModel();
            mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
            assertEquals(
                    SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                    mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
            assertSuggestionTypeAndIcon(testCase[0], testCase[1]);
        }
    }

    @Test
    public void getFallbackIconFromIconType_validIconForEachType() {
        var resourceMap =
                Map.ofEntries(
                        Map.entry(IconType.ICON_TYPE_UNSPECIFIED, 0),
                        Map.entry(IconType.HISTORY, R.drawable.ic_history_24dp),
                        Map.entry(IconType.SEARCH_LOOP, R.drawable.ic_suggestion_magnifier),
                        Map.entry(
                                IconType.SEARCH_LOOP_WITH_SPARKLE,
                                R.drawable.search_spark_black_24dp),
                        Map.entry(IconType.TRENDING, R.drawable.trending_up_black_24dp),
                        Map.entry(
                                IconType.SUB_ARROW_RIGHT,
                                R.drawable.ic_subdirectory_arrow_right_24dp),
                        Map.entry(IconType.GLOBE_WITH_SEARCH_LOOP, R.drawable.travel_explore_24dp),
                        Map.entry(IconType.BANANA, R.drawable.create_image_24dp),
                        Map.entry(IconType.FAVICON, R.drawable.ic_globe_24dp),
                        Map.entry(IconType.NOTES_SPARK, R.drawable.notes_spark),
                        Map.entry(IconType.DRAFT_SPARK, R.drawable.draft_spark_24dp),
                        Map.entry(IconType.LIGHTBULB, R.drawable.ic_lightbulb_24dp),
                        Map.entry(IconType.ATTACH_FILE, R.drawable.ic_attach_file_24dp),
                        Map.entry(IconType.SCHOOL, R.drawable.ic_school_24dp),
                        Map.entry(IconType.INK_PEN, R.drawable.ic_ink_pen_24dp),
                        Map.entry(IconType.TAB, R.drawable.tab),
                        Map.entry(IconType.PHOTO_SPARK, R.drawable.ic_photo_spark_24dp),
                        Map.entry(IconType.BOLT, R.drawable.bolt_24dp),
                        Map.entry(IconType.IMAGE_CREATE, R.drawable.image_create_24dp),
                        Map.entry(IconType.PROMPT_SUGGESTION, R.drawable.ic_prompt_suggestion_24dp),
                        Map.entry(IconType.SCHEDULE_AUTO, R.drawable.ic_schedule_auto_24dp),
                        Map.entry(
                                IconType.CURVED_ARROW_RIGHT,
                                R.drawable.ic_subdirectory_arrow_right_24dp));

        for (@IconType int iconType = IconType.MIN_VALUE;
                iconType <= IconType.MAX_VALUE;
                iconType++) {
            assertTrue(String.valueOf(iconType), resourceMap.containsKey(iconType));
            assertEquals(
                    String.valueOf(iconType),
                    (int) resourceMap.get(iconType),
                    mProcessor.getFallbackIconFromIconType(iconType));
        }
    }

    @Test
    public void scheduleAutoTypeIcon_replacesHistoryIconOfPersonalizedSuggestion() {
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(
                                OmniboxSuggestionType.SEARCH_SUGGEST_PERSONALIZED,
                                "quadratic formula calculator")
                        .setIsSearch(true)
                        .setIconType(SuggestTemplateInfo.IconType.SCHEDULE_AUTO)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertEquals(R.drawable.ic_schedule_auto_24dp, icon.resourceIdForTesting);
        assertTrue(icon.allowTint);
    }

    @Test
    public void refineIconNotShownForWhatYouTypedSuggestions() {
        final String typed = "Typed content";
        createSearchSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, typed);
        PropertyModel model = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, model, 0);
        assertNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, typed);
        mProcessor.populateModel(mInput, mSuggestion, model, 0);
        assertNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
    }

    @Test
    public void refineIconShownForRefineSuggestions() {
        final String typed = "Typed content";
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_SUGGEST, typed);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        createUrlSuggestion(OmniboxSuggestionType.HISTORY_URL, typed);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        final List<BaseSuggestionViewProperties.Action> actions =
                mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS);
        assertEquals(1, actions.size());
        final OmniboxDrawableState iconState = actions.get(0).icon;
        assertEquals(R.drawable.btn_suggestion_refine_up, iconState.resourceIdForTesting);
    }

    @Test
    public void navigationArrow_replacesRefineButton() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setActionIcon(SuggestTemplateInfo.ActionIconType.NAVIGATION_ARROW)
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // Nothing on the right reacts to taps, so tapping the arrow opens the suggestion.
        assertNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        OmniboxDrawableState arrow = mModel.get(BaseSuggestionViewProperties.END_ICON);
        assertNotNull(arrow);
        assertEquals(R.drawable.outline_chevron_right_24dp, arrow.resourceIdForTesting);
        assertTrue(arrow.allowTint);
    }

    @Test
    public void navigationArrow_shownForNonRefineableSuggestions() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setActionIcon(SuggestTemplateInfo.ActionIconType.NAVIGATION_ARROW)
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        assertFalse(mSuggestion.isRefineable());
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState arrow = mModel.get(BaseSuggestionViewProperties.END_ICON);
        assertNotNull(arrow);
        assertEquals(R.drawable.outline_chevron_right_24dp, arrow.resourceIdForTesting);
    }

    @Test
    public void refineIcon_notShownForQueryTiles() {
        createSearchSuggestion(OmniboxSuggestionType.TILE_SUGGESTION, "Music");
        PropertyModel model = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, model, 0);
        assertNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
    }

    @Test
    public void dot_replacesRefineButton() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setActionIcon(SuggestTemplateInfo.ActionIconType.DOT)
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // Nothing on the right reacts to taps.
        assertNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        OmniboxDrawableState dot = mModel.get(BaseSuggestionViewProperties.END_ICON);
        assertNotNull(dot);
        assertEquals(R.drawable.ic_action_dot_24dp, dot.resourceIdForTesting);
        assertFalse(dot.allowTint);
    }

    @Test
    public void dot_shownForNonRefineableSuggestions() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setActionIcon(SuggestTemplateInfo.ActionIconType.DOT)
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        assertFalse(mSuggestion.isRefineable());
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState dot = mModel.get(BaseSuggestionViewProperties.END_ICON);
        assertNotNull(dot);
        assertEquals(R.drawable.ic_action_dot_24dp, dot.resourceIdForTesting);
    }

    @Test
    public void dot_shownWithRemoveButton() {
        // Devices with a precision pointer show the remove button.
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mProcessor = new BasicSuggestionProcessor(mUiContext);
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setActionIcon(SuggestTemplateInfo.ActionIconType.DOT)
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_HISTORY, "query")
                        .setIsSearch(true)
                        .setDeletable(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // The remove button and the dot are both shown.
        assertEquals(
                mUiContext.resourceProvider.getString(
                        R.string.accessibility_omnibox_remove_suggestion),
                mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS)
                        .get(0)
                        .accessibilityDescription);
        OmniboxDrawableState dot = mModel.get(BaseSuggestionViewProperties.END_ICON);
        assertNotNull(dot);
        assertEquals(R.drawable.ic_action_dot_24dp, dot.resourceIdForTesting);
    }

    @Test
    public void switchTabIcon_shownForSwitchToTabSuggestions() {
        mInput.setPageClassification(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);

        createSwitchToTabSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED);
        PropertyModel model = mProcessor.createModel();

        mProcessor.populateModel(mInput, mSuggestion, model, 0);
        assertNotNull(mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS));

        final List<BaseSuggestionViewProperties.Action> actions =
                mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS);
        assertEquals(1, actions.size());
        final OmniboxDrawableState iconState = actions.get(0).icon;
        assertEquals(R.drawable.switch_to_tab, shadowOf(iconState.drawable).getCreatedFromResId());
    }

    @Test
    public void suggestionFavicons_showFaviconWhenAvailable() {
        final ArgumentCaptor<Callback<Drawable>> callback = MockitoHelper.callbackCaptor();
        mProcessor.onNativeInitialized();
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");
        OmniboxDrawableState icon1 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon1);

        verify(mImageSupplier).fetchFavicon(eq(mSuggestion.getUrl()), callback.capture());
        callback.getValue()
                .onResult(
                        new BitmapDrawable(
                                ContextUtils.getApplicationContext().getResources(), mBitmap));
        OmniboxDrawableState icon2 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon2);

        assertNotEquals(icon1, icon2);
        assertEquals(mBitmap, ((BitmapDrawable) icon2.drawable).getBitmap());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_shownAsMediumIconsWhenEnabled() {
        mProcessor.onNativeInitialized();
        mIsBookmarked.mState = true;
        int sizePx = mResourceProvider.getEdgeSize(IconSize.MEDIUM);
        doReturn(new BitmapDrawable(ContextUtils.getApplicationContext().getResources(), mBitmap))
                .when(mImageSupplier)
                .getVectorIcon(any(), eq(true), eq(sizePx));

        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");

        verify(mImageSupplier).getVectorIcon(eq(mSuggestion), eq(true), eq(sizePx));
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);
        assertEquals(IconSize.MEDIUM, icon.size);
        assertTrue(icon.allowTint);
        assertEquals(mBitmap, ((BitmapDrawable) icon.drawable).getBitmap());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_doNotOverrideSuggestionImages() {
        mProcessor.onNativeInitialized();
        int sizePx = mResourceProvider.getEdgeSize(IconSize.MEDIUM);
        doReturn(new BitmapDrawable(ContextUtils.getApplicationContext().getResources(), mBitmap))
                .when(mImageSupplier)
                .getVectorIcon(any(), eq(false), eq(sizePx));
        // Simulate an image served synchronously from the in-memory cache.
        Drawable image = new ColorDrawable(0xFF0000FF);
        doAnswer(
                        inv -> {
                            inv.<Callback<Drawable>>getArgument(1).onResult(image);
                            return null;
                        })
                .when(mImageSupplier)
                .fetchImage(any(), any());

        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST_ENTITY, "")
                        .setIsSearch(true)
                        .setImageUrl(JUnitTestGURLs.URL_1)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);
        assertEquals(IconSize.LARGE, icon.size);
        assertSame(image, icon.drawable);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_keepFallbackWhenUnavailable() {
        mProcessor.onNativeInitialized();
        doReturn(null).when(mImageSupplier).getVectorIcon(any(), anyBoolean(), anyInt());

        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");

        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);
        assertEquals(IconSize.SMALL, icon.size);
        assertEquals(R.drawable.ic_globe_24dp, icon.resourceIdForTesting);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_notFetchedForDocumentSuggestions() {
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.DOCUMENT_SUGGESTION, "")
                        .setDocumentType(DocumentType.DRIVE_DOCS)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        verify(mImageSupplier, never()).getVectorIcon(any(), anyBoolean(), anyInt());
    }

    @Test
    public void populateModel_documentSuggestionSetsDescriptionChoice() {
        createUrlSuggestion(OmniboxSuggestionType.DOCUMENT_SUGGESTION, "Doc");

        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_starterPackWrappedInRoundedBackground() {
        mProcessor.onNativeInitialized();
        int sizePx = mResourceProvider.getEdgeSize(IconSize.MEDIUM);
        doReturn(new BitmapDrawable(ContextUtils.getApplicationContext().getResources(), mBitmap))
                .when(mImageSupplier)
                .getVectorIcon(any(), eq(false), eq(sizePx));

        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.STARTER_PACK, "")
                        .setIsSearch(false)
                        .setStarterPackId(StarterPackId.BOOKMARKS)
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        verify(mImageSupplier).getVectorIcon(eq(mSuggestion), eq(false), eq(sizePx));
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon);
        assertFalse(icon.allowTint);
        assertFalse(icon.useRoundedCorners);
        assertEquals(IconSize.LARGE, icon.size);
        assertEquals(Resources.ID_NULL, icon.resourceIdForTesting);
        assertTrue(icon.drawable instanceof LayerDrawable);
        LayerDrawable layered = (LayerDrawable) icon.drawable;
        assertEquals(2, layered.getNumberOfLayers());
        assertTrue(layered.getDrawable(0) instanceof GradientDrawable);
        GradientDrawable background = (GradientDrawable) layered.getDrawable(0);
        assertEquals(GradientDrawable.RECTANGLE, background.getShape());
        assertEquals(
                mResourceProvider.getStarterPackIconBackgroundColor(),
                background.getColor().getDefaultColor());
        assertEquals(
                mResourceProvider.getDimen(R.dimen.omnibox_small_icon_rounding_radius),
                background.getCornerRadius(),
                0.01f);
        assertEquals(sizePx, layered.getLayerWidth(1));
        assertEquals(sizePx, layered.getLayerHeight(1));
        assertEquals(mBitmap, ((BitmapDrawable) layered.getDrawable(1)).getBitmap());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void vectorIcons_notFetchedWhenDisabled() {
        mProcessor.onNativeInitialized();
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");

        verify(mImageSupplier, never()).getVectorIcon(any(), anyBoolean(), anyInt());
    }

    @Test
    public void typeIconBadge_dotFromTemplate() {
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_HISTORY, "query");
        OmniboxDrawableState plainIcon = mModel.get(BaseSuggestionViewProperties.ICON);

        var template =
                SuggestTemplateInfo.newBuilder()
                        .setTypeIconBadge(
                                SuggestTemplateInfo.TypeIconBadge.newBuilder()
                                        .setBadgeType(
                                                SuggestTemplateInfo.TypeIconBadge.BadgeType.DOT))
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_HISTORY, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // The same icon, with the badge drawn on top of it.
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertFalse(plainIcon.drawable instanceof BadgedIconDrawable);
        assertTrue(icon.drawable instanceof BadgedIconDrawable);
        Drawable iconUnderBadge = ((BadgedIconDrawable) icon.drawable).getDrawable(/* index= */ 0);
        assertEquals(plainIcon.drawable.getClass(), iconUnderBadge.getClass());
        assertEquals(plainIcon.drawable.getIntrinsicWidth(), iconUnderBadge.getIntrinsicWidth());
        assertEquals(plainIcon.size, icon.size);
        assertEquals(plainIcon.allowTint, icon.allowTint);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS)
    public void typeIconBadge_dotOnNativeVectorIcon() {
        mProcessor.onNativeInitialized();
        var vectorIcon =
                new BitmapDrawable(ContextUtils.getApplicationContext().getResources(), mBitmap);
        doReturn(vectorIcon).when(mImageSupplier).getVectorIcon(any(), anyBoolean(), anyInt());
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setTypeIconBadge(
                                SuggestTemplateInfo.TypeIconBadge.newBuilder()
                                        .setBadgeType(
                                                SuggestTemplateInfo.TypeIconBadge.BadgeType.DOT))
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_HISTORY, "query")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // The native vector icon gets the badge on top of it too.
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertEquals(IconSize.MEDIUM, icon.size);
        assertTrue(icon.drawable instanceof BadgedIconDrawable);
        assertEquals(vectorIcon, ((BadgedIconDrawable) icon.drawable).getDrawable(0));
    }

    @Test
    public void typeIconBadge_keepsIconInsteadOfImage() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setTypeIconBadge(
                                SuggestTemplateInfo.TypeIconBadge.newBuilder()
                                        .setBadgeType(
                                                SuggestTemplateInfo.TypeIconBadge.BadgeType.DOT))
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_HISTORY, "query")
                        .setIsSearch(true)
                        .setImageUrl(JUnitTestGURLs.URL_1)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // A fetched image would drop the badge, so no image is fetched.
        verify(mImageSupplier, never()).fetchImage(any(), any());
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertTrue(icon.drawable instanceof BadgedIconDrawable);
    }

    @Test
    public void typeIconBadge_keepsIconInsteadOfFavicon() {
        mProcessor.onNativeInitialized();
        var template =
                SuggestTemplateInfo.newBuilder()
                        .setTypeIconBadge(
                                SuggestTemplateInfo.TypeIconBadge.newBuilder()
                                        .setBadgeType(
                                                SuggestTemplateInfo.TypeIconBadge.BadgeType.DOT))
                        .build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.HISTORY_URL, "title")
                        .setIsSearch(false)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // A favicon would drop the badge, so no favicon is fetched.
        verify(mImageSupplier, never()).fetchFavicon(any(), any());
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertTrue(icon.drawable instanceof BadgedIconDrawable);
    }

    @Test
    public void suggestionFavicons_doNotFetchForSearchSuggestions() {
        mProcessor.onNativeInitialized();
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, "");

        verify(mImageSupplier, never()).fetchFavicon(any(), any());
    }

    @Test
    public void suggestionFavicons_doNotFetchForBookmarked() {
        mProcessor.onNativeInitialized();
        mIsBookmarked.mState = true;
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");

        verify(mImageSupplier, never()).fetchFavicon(any(), any());
    }

    @Test
    public void suggestionIcons_documentSuggestionBrandingIcons() {
        mProcessor.onNativeInitialized();
        int[][] testCases = {
            {DocumentType.DRIVE_DOCS, R.drawable.ic_drive_docs_24dp},
            {DocumentType.DRIVE_FORMS, R.drawable.ic_drive_forms_24dp},
            {DocumentType.DRIVE_SHEETS, R.drawable.ic_drive_sheets_24dp},
            {DocumentType.DRIVE_SLIDES, R.drawable.ic_drive_slides_24dp},
            {DocumentType.DRIVE_IMAGE, R.drawable.ic_drive_image_colored_24dp},
            {DocumentType.DRIVE_PDF, R.drawable.ic_attach_pdf_24dp},
            {DocumentType.DRIVE_VIDEO, R.drawable.ic_drive_video_colored_24dp},
            {DocumentType.DRIVE_FOLDER, R.drawable.ic_drive_folder_colored_24dp},
            {DocumentType.DRIVE_OTHER, R.drawable.ic_drive_logo_24dp},
            {DocumentType.NONE, R.drawable.ic_drive_logo_24dp},
        };

        for (int[] testCase : testCases) {
            mSuggestion =
                    createSuggestionBuilder(OmniboxSuggestionType.DOCUMENT_SUGGESTION, "Doc")
                            .setDocumentType(testCase[0])
                            .build();
            mModel = mProcessor.createModel();
            mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

            OmniboxDrawableState sds = mModel.get(BaseSuggestionViewProperties.ICON);
            assertNotNull(sds);
            assertEquals(testCase[1], sds.resourceIdForTesting);
            assertFalse(sds.allowTint);
        }
    }

    @Test
    public void suggestionFavicons_doNotReplaceFallbackIconWhenNoFaviconIsAvailable() {
        final ArgumentCaptor<Callback<Drawable>> callback = MockitoHelper.callbackCaptor();
        mProcessor.onNativeInitialized();
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");
        OmniboxDrawableState icon1 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon1);

        verify(mImageSupplier).fetchFavicon(eq(mSuggestion.getUrl()), callback.capture());
        callback.getValue().onResult(null);
        OmniboxDrawableState icon2 = mModel.get(BaseSuggestionViewProperties.ICON);
        assertNotNull(icon2);

        assertEquals(icon1, icon2);
    }

    @Test
    public void searchSuggestions_searchQueriesCanWrapAroundWithFeatureEnabled() {
        mProcessor.onNativeInitialized();
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED, "");
        assertEquals(true, mModel.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));

        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");
        assertEquals(false, mModel.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));
    }

    @Test
    public void searchSuggestions_primaryTextWrapping() {
        mProcessor.onNativeInitialized();
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_SUGGEST, "");
        assertTrue(mModel.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));

        var templateNoWrap = SuggestTemplateInfo.newBuilder().setWrapPrimaryText(false).build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(templateNoWrap.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
        assertFalse(mModel.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));

        var templateWrap = SuggestTemplateInfo.newBuilder().setWrapPrimaryText(true).build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "")
                        .setIsSearch(false)
                        .setSerializedSuggestTemplate(templateWrap.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
        assertTrue(mModel.get(SuggestionViewProperties.TEXT_LINE_1_WRAP));
    }

    @Test
    public void searchSuggestions_secondaryTextWrapping() {
        mProcessor.onNativeInitialized();
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_SUGGEST, "");
        assertFalse(mModel.get(SuggestionViewProperties.TEXT_LINE_2_WRAP));

        var template = SuggestTemplateInfo.newBuilder().setWrapSecondaryText(true).build();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "")
                        .setIsSearch(true)
                        .setSerializedSuggestTemplate(template.toByteArray())
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);
        assertTrue(mModel.get(SuggestionViewProperties.TEXT_LINE_2_WRAP));
    }

    @Test
    public void searchSuggestions_secondaryTextTakesFormattedStringStyles() {
        String description = "Open now - Closes 9 PM";
        int prefixLength = "Open now".length();
        // The parser classifies the bold fragment of the secondary text as MATCH.
        createSearchSuggestionWithTemplate(
                "pizza",
                description,
                List.of(
                        new MatchClassification(
                                0, MatchClassificationStyle.MATCH | MatchClassificationStyle.DIM),
                        new MatchClassification(prefixLength, MatchClassificationStyle.DIM)),
                SuggestTemplateInfo.newBuilder()
                        .setSecondaryText(createFormattedString(description, prefixLength))
                        .build());

        SuggestionSpannable expected = new SuggestionSpannable(description);
        expected.setSpan(
                new StyleSpan(Typeface.BOLD),
                /* start= */ 0,
                prefixLength,
                Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
        expected.setSpan(
                new ForegroundColorSpan(mResourceProvider.getSuggestionSecondaryTextColor()),
                /* start= */ 0,
                /* end= */ description.length(),
                Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
        expected.setSpan(
                new ForegroundColorSpan(mResourceProvider.getSuggestionUrlTextColor()),
                /* start= */ 0,
                prefixLength,
                Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
        assertEquals(expected, mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT));
    }

    @Test
    public void searchSuggestions_primaryTextTakesFormattedStringStyles() {
        String title = "pizza near me";
        int prefixLength = "pizza".length();
        createSearchSuggestionWithTemplate(
                title,
                "",
                List.of(new MatchClassification(0, MatchClassificationStyle.NONE)),
                SuggestTemplateInfo.newBuilder()
                        .setPrimaryText(createFormattedString(title, prefixLength))
                        .build());

        // The bolding comes from the match classifications, so the template only adds its color.
        SuggestionSpannable expected =
                createColoredText(title, mResourceProvider.getSuggestionPrimaryTextColor());
        expected.setSpan(
                new ForegroundColorSpan(mResourceProvider.getSuggestionUrlTextColor()),
                /* start= */ 0,
                prefixLength,
                Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
        assertEquals(expected, mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT));
    }

    @Test
    public void internalUrlSuggestions_doNotPresentInternalScheme() {
        mProcessor.onNativeInitialized();
        // URLs that are rejected by UrlBarData should not be presented to the User.
        UrlBarData.setShouldShowUrlForTesting(false);
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "", JUnitTestGURLs.URL_1);
        assertNull(mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT));
    }

    @Test
    public void starterPackSuggestions_fallbackIcons() {
        mProcessor.onNativeInitialized();
        verifyStarterPackFallbackIcon(StarterPackId.BOOKMARKS, R.drawable.ic_star_24dp);
        verifyStarterPackFallbackIcon(StarterPackId.HISTORY, R.drawable.ic_history_24dp);
        verifyStarterPackFallbackIcon(StarterPackId.TABS, R.drawable.switch_to_tab);
        verifyStarterPackFallbackIcon(StarterPackId.GEMINI, R.drawable.ic_spark_24dp);
        verifyStarterPackFallbackIcon(StarterPackId.AI_MODE, R.drawable.search_spark);
    }

    @Test
    public void topPaddingDefaultZero() {
        createUrlSuggestion(OmniboxSuggestionType.URL_WHAT_YOU_TYPED, "");
        assertEquals(0, mModel.get(BaseSuggestionViewProperties.TOP_PADDING));
    }

    @Test
    public void accessibilityAnnouncements_groupedSearchSuggestions() {
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "Google")
                        .setIsSearch(true)
                        .setDescription("Technology corporation")
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        mModel.set(SuggestionCommonProperties.HEADER_TITLE, "Trending Searches");
        mModel.set(SuggestionCommonProperties.INDEX_IN_GROUP, 1);
        mModel.set(SuggestionCommonProperties.TOTAL_IN_GROUP, 5);

        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        String expectedAnnouncement =
                "Google, Technology corporation. Search. 2 of 5 in the group Trending"
                        + " Searches.";
        assertEquals(
                expectedAnnouncement,
                mModel.get(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER).get());
    }

    @Test
    public void accessibilityAnnouncements_groupedAiModeSuggestions() {
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "Gemini")
                        .setSuggestionKind(OmniboxSuggestionKind.CONVERSATION)
                        .setDescription("AI Mode")
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        mModel.set(SuggestionCommonProperties.HEADER_TITLE, "AI Suggestions");
        mModel.set(SuggestionCommonProperties.INDEX_IN_GROUP, 2);
        mModel.set(SuggestionCommonProperties.TOTAL_IN_GROUP, 4);

        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        String expectedAnnouncement =
                "Gemini, AI Mode. Conversation. 3 of 4 in the group AI Suggestions.";
        assertEquals(
                expectedAnnouncement,
                mModel.get(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER).get());
    }

    @Test
    public void accessibilityAnnouncements_noDescription() {
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "Google")
                        .setIsSearch(true)
                        .setDescription("")
                        .build();
        mModel = mProcessor.createModel();
        mModel.set(SuggestionCommonProperties.HEADER_TITLE, "Trending Searches");
        mModel.set(SuggestionCommonProperties.INDEX_IN_GROUP, 0);
        mModel.set(SuggestionCommonProperties.TOTAL_IN_GROUP, 3);

        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        assertEquals(
                "Google. Search. 1 of 3 in the group Trending Searches.",
                mModel.get(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER).get());
    }

    @Test
    public void accessibilityAnnouncements_notSetWithoutGroup() {
        mProcessor.onNativeInitialized();
        createSearchSuggestion(OmniboxSuggestionType.SEARCH_SUGGEST, "Google");
        assertEquals(0, mModel.get(SuggestionCommonProperties.TOTAL_IN_GROUP));
        assertNull(mModel.get(SuggestionViewProperties.CONTENT_DESCRIPTION_SUPPLIER));
    }

    @Test
    public void desktopLayoutExemption_TabSearch() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.HISTORY_URL, "Google")
                        .setIsSearch(false)
                        .setUrl(new GURL("https://www.google.com/search?q=test"))
                        .setDisplayText("google.com/search?q=test")
                        .build();

        // 1. For a standard URL suggestion, desktop platform forces a single-line layout.
        mInput.setPageClassification(PageClassification.ANDROID_SEARCH_WIDGET);
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // TEXT_LINE_2_TEXT should be null as it got concatenated into TEXT_LINE_1_TEXT.
        assertNull(mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT));
        assertTrue(
                mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT)
                        .toString()
                        .contains("google.com/search?q=test"));

        // 2. For Tab Search suggestion, it is exempt and maintains a 2-line layout.
        mInput.setPageClassification(PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        // TEXT_LINE_2_TEXT is NOT null and matches the URL text.
        assertNotNull(mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT));
        assertEquals(
                "google.com/search?q=test",
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT).toString());
    }

    @Test
    public void takeoverAction_searchSuggestionKeepsServerIconAndDescriptionOnLine1() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.SEARCH_SUGGEST, "Summarize page")
                        .setIsSearch(true)
                        .setDescription("Wikipedia")
                        .setIconType(SuggestTemplateInfo.IconType.SEARCH_LOOP_WITH_SPARKLE)
                        .setTakeoverAction(
                                new OmniboxContextualSearchFulfillmentAction(
                                        0, "hint", "a11y", JUnitTestGURLs.SEARCH_URL))
                        .build();

        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        String separator =
                mResourceProvider.getString(R.string.autocomplete_match_description_separator);
        assertEquals(
                "Summarize page" + separator + "Wikipedia",
                mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT).toString());
        assertNull(mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT));
        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertEquals(R.drawable.search_spark_black_24dp, icon.resourceIdForTesting);
        assertTrue(icon.allowTint);
    }

    @Test
    public void takeoverAction_pedalStillInlinesDescription() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.PEDAL, "Ask Google")
                        .setIsSearch(false)
                        .setUrl(GURL.emptyGURL())
                        .setDescription("Search with Google Lens")
                        .setTakeoverAction(new OmniboxPedal(0, "hint", "a11y", 1))
                        .build();

        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        assertEquals(
                "Ask Google - Search with Google Lens",
                mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT).toString());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SUGGEST_SECURE_URLS)
    public void urlSuggestion_setsDomainEndIndexWhenFlagEnabled() {
        createUrlSuggestion(
                OmniboxSuggestionType.HISTORY_URL,
                "google.com/search?q=test",
                JUnitTestGURLs.SEARCH_URL);
        assertEquals(
                "google.com".length(),
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SUGGEST_SECURE_URLS)
    public void urlSuggestion_doesNotSetDomainEndIndexWhenFlagDisabled() {
        createUrlSuggestion(
                OmniboxSuggestionType.HISTORY_URL,
                "google.com/search?q=test",
                JUnitTestGURLs.SEARCH_URL);
        assertEquals(0, mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
    }

    @Test
    public void takeoverAction_typeIconOverridesActionIcon() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.PEDAL, "Ask your own question")
                        .setIsSearch(false)
                        .setUrl(GURL.emptyGURL())
                        .setIconType(SuggestTemplateInfo.IconType.SEARCH_LOOP_WITH_SPARKLE)
                        .setTakeoverAction(
                                new OmniboxLensOverlayAction(0, "Ask Google", "Ask Google"))
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertEquals(R.drawable.search_spark_black_24dp, icon.resourceIdForTesting);
        assertTrue(icon.allowTint);
    }

    @Test
    public void takeoverAction_fallsBackToActionIconWhenTypeIconUnspecified() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        mProcessor.onNativeInitialized();
        mSuggestion =
                createSuggestionBuilder(OmniboxSuggestionType.PEDAL, "Ask Google")
                        .setIsSearch(false)
                        .setUrl(GURL.emptyGURL())
                        .setTakeoverAction(
                                new OmniboxLensOverlayAction(0, "Ask Google", "Ask Google"))
                        .build();
        mModel = mProcessor.createModel();
        mProcessor.populateModel(mInput, mSuggestion, mModel, 0);

        OmniboxDrawableState icon = mModel.get(BaseSuggestionViewProperties.ICON);
        assertEquals(
                LensController.getInstance().getLensIconResourceId(), icon.resourceIdForTesting);
    }
}
