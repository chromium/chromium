// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.editurl;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.anyString;
import static org.mockito.Mockito.argThat;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.view.ContextThemeWrapper;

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

import org.chromium.base.ContextUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.UrlBarEditingTextStateProvider;
import org.chromium.chrome.browser.omnibox.styles.OmniboxImageSupplier;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteUIContext;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionHost;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties;
import org.chromium.chrome.browser.omnibox.suggestions.basic.BasicSuggestionProcessor.BookmarkState;
import org.chromium.chrome.browser.omnibox.suggestions.basic.SuggestionViewProperties;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.tab.SadTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.ukm.UkmRecorderJni;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.ClipboardImpl;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.function.Supplier;

/** Unit tests for the "edit url" omnibox suggestion. */
@RunWith(BaseRobolectricTestRunner.class)
public final class EditUrlSuggestionProcessorUnitTest {
    private static final String TAB_TITLE = "Tab Title";
    private static final String MATCH_TITLE = "Match Title";
    private static final int ACTION_SHARE = 0;
    private static final int ACTION_COPY = 1;
    private static final GURL SEARCH_URL_1 = JUnitTestGURLs.SEARCH_URL;
    private static final GURL SEARCH_URL_2 = JUnitTestGURLs.SEARCH_2_URL;
    private static final GURL INVALID_ESCAPED_PATH_URL =
            new GURL("https://pl.wikipedia.org/wiki/G%X");
    private static final GURL CHROME_DISTILLER_URL =
            new GURL("chrome-distiller://abc123/?url=https://www.originalurl.com/test/path");
    private static final GURL CHROME_DISTILLER_ORIGINAL_URL =
            new GURL("https://www.originalurl.com/test/path");

    public static final GURL ESCAPED_PATH_URL =
            new GURL("https://pl.wikipedia.org/wiki/G%C5%BCeg%C5%BC%C3%B3%C5%82ka");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ShareDelegate mShareDelegate;
    @Mock private Tab mTab;
    @Mock private OmniboxImageSupplier mImageSupplier;
    @Mock private SuggestionHost mSuggestionHost;
    @Mock private ClipboardManager mClipboardManager;
    @Mock private WebContents mWebContents;
    @Mock private UrlBarEditingTextStateProvider mTextProvider;
    @Mock private BookmarkState mBookmarkState;
    @Mock private OmniboxActionDelegate mActionDelegate;
    @Mock private UkmRecorder.Natives mUkmRecorderJniMock;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private SadTab mSadTab;
    @Captor private ArgumentCaptor<ClipData> mClipDataCaptor;

    private final AutocompleteInput mInput = new AutocompleteInput();
    private final UserDataHost mTabUserData = new UserDataHost();
    private final Supplier<Tab> mTabSupplier = () -> mTab;
    private final Supplier<ShareDelegate> mShareDelegateSupplier = () -> mShareDelegate;
    private Context mContext;
    private AutocompleteMatch mMatch;
    private AutocompleteMatch mChromeDistillerMatch;
    private ClipboardManager mOldClipboardManager;
    private EditUrlSuggestionProcessor mProcessor;
    private OmniboxResourceProvider mResourceProvider;
    private PropertyModel mModel;

    @Before
    public void setUp() {
        UkmRecorderJni.setInstanceForTesting(mUkmRecorderJniMock);

        mOldClipboardManager =
                ((ClipboardImpl) Clipboard.getInstance())
                        .overrideClipboardManagerForTesting(mClipboardManager);

        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mMatch =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setIsSearch(false)
                        .setDisplayText(SEARCH_URL_1.getSpec())
                        .setDescription(MATCH_TITLE)
                        .setUrl(SEARCH_URL_1)
                        .build();

        mChromeDistillerMatch =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setIsSearch(false)
                        .setDisplayText(CHROME_DISTILLER_URL.getSpec())
                        .setDescription(MATCH_TITLE)
                        .setUrl(CHROME_DISTILLER_URL)
                        .build();
        mResourceProvider = new OmniboxResourceProvider(mContext, BrandedColorScheme.APP_DEFAULT);

        AutocompleteUIContext uiContext =
                new AutocompleteUIContext(
                        mContext,
                        mResourceProvider,
                        mSuggestionHost,
                        mTextProvider,
                        mImageSupplier,
                        mBookmarkState,
                        mTabSupplier,
                        mShareDelegateSupplier,
                        ObservableSuppliers.createNonNull(ControlsPosition.TOP),
                        mActionDelegate);
        mProcessor = new EditUrlSuggestionProcessor(uiContext);
        mModel = mProcessor.createModel();

        lenient().doReturn(SEARCH_URL_1).when(mTab).getUrl();
        lenient().doReturn(TAB_TITLE).when(mTab).getTitle();
        lenient().doReturn(mTabUserData).when(mTab).getUserDataHost();
        lenient().doReturn(true).when(mTab).isInitialized();
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        lenient()
                .when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(anyString()))
                .thenReturn(SEARCH_URL_1);

        mProcessor.onOmniboxSessionStateChange(true);
    }

    @After
    public void tearDown() {
        mProcessor.onOmniboxSessionStateChange(false);
        ((ClipboardImpl) Clipboard.getInstance())
                .overrideClipboardManagerForTesting(mOldClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectNonMatchingUrlWhatYouTyped() {
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setUrl(SEARCH_URL_1)
                        .build();

        // URLs don't match - this suggestion should be ignored.
        doReturn(SEARCH_URL_2).when(mTab).getUrl();
        assertFalse(mProcessor.doesProcessSuggestion(match, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_acceptMatchingUrlWhatYouTyped() {
        // URL_WHAT_YOU_TYPED
        assertTrue(mProcessor.doesProcessSuggestion(mMatch, 0));

        // SEARCH_WHAT_YOU_TYPED
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setUrl(SEARCH_URL_1)
                        .build();
        assertTrue(mProcessor.doesProcessSuggestion(match, 0));

        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_acceptMatchingWhatYouTypedWhenDesktopModeDisabled() {
        // URL_WHAT_YOU_TYPED
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        assertTrue(mProcessor.doesProcessSuggestion(mMatch, 0));

        // SEARCH_WHAT_YOU_TYPED
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setUrl(SEARCH_URL_1)
                        .build();
        assertTrue(mProcessor.doesProcessSuggestion(match, 0));

        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectMatchWhenTabIsMissing() {
        mTab = null;
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectMatchForUnacceptableUrl() {
        mMatch =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setUrl(new GURL("content://12345"))
                        .build();
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void populateModel_setsDomainEndIndexForUrl() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        assertEquals(
                "https://www.google.com".length(),
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX));
    }

    @Test
    public void doesProcessSuggestion_rejectMatchForSadTab() {
        doReturn(true).when(mSadTab).isShowing();
        mTabUserData.setUserData(SadTab.class, mSadTab);
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectMatchForUninitializedTab() {
        doReturn(false).when(mTab).isInitialized();
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectNonTopMatch() {
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 1));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectNonMatchingSearchWhatYouTyped() {
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setUrl(SEARCH_URL_2)
                        .build();
        // Suggestion should be rejected even though URLs match.
        when(mTab.getUrl()).thenReturn(SEARCH_URL_1);
        assertFalse(mProcessor.doesProcessSuggestion(match, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void doesProcessSuggestion_rejectMatchWhenDesktopModeEnabled() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        assertFalse(mProcessor.doesProcessSuggestion(mMatch, 0));
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);
    }

    @Test
    public void populateModel_showInformationFromLoadedTab() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);

        assertEquals(3, mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).size());
        assertEquals(TAB_TITLE, mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT).toString());
        assertEquals(
                SEARCH_URL_1.getSpec(),
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_TEXT).toString());
    }

    @Test
    public void populateModel_substituteMatchInformationForLoadingTab() {
        doReturn(true).when(mTab).isLoading();
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        assertEquals(MATCH_TITLE, mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT).toString());
    }

    @Test
    public void populateModel_substituteFallbackInformationForLoadingTab() {
        mMatch =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setDisplayText(SEARCH_URL_1.getSpec())
                        .setDescription("")
                        .setUrl(SEARCH_URL_1)
                        .build();
        doReturn(true).when(mTab).isLoading();
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        assertEquals(
                mContext.getResources().getText(R.string.tab_loading_default_title),
                mModel.get(SuggestionViewProperties.TEXT_LINE_1_TEXT).toString());
    }

    @Test
    public void shareButton_click() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);

        var monitor = new UserActionTester();
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_SHARE).callback.run();
        verify(mSuggestionHost).finishInteraction();
        verify(mShareDelegate).share(mTab, /* shareDirectly= */ false, ShareOrigin.EDIT_URL);
        // Note: UkmRecorder requires WebContents to report metrics.
        // In the even WebContents is not available, we should not interact with UkmRecorder.
        verifyNoMoreInteractions(mUkmRecorderJniMock);

        assertEquals(1, monitor.getActionCount("Omnibox.EditUrlSuggestion.Share"));
        assertEquals(1, monitor.getActions().size());
        monitor.tearDown();
    }

    @Test
    public void shareButton_click_reportsUkmEvent() {
        doReturn(mWebContents).when(mTab).getWebContents();

        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_SHARE).callback.run();
        verify(mSuggestionHost).finishInteraction();

        verify(mShareDelegate).share(mTab, /* shareDirectly= */ false, ShareOrigin.EDIT_URL);
        verify(mUkmRecorderJniMock)
                .recordEventWithMultipleMetrics(
                        any(),
                        eq("Omnibox.EditUrlSuggestion.Share"),
                        argThat(
                                metricsList ->
                                        metricsList.length == 1
                                                && metricsList[0].mName.equals("HasOccurred")
                                                && metricsList[0].mValue == 1));
    }

    @Test
    public void shareButton_click_tabGone() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        mTab = null;
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_SHARE).callback.run();
        verify(mSuggestionHost, never()).finishInteraction();
        verify(mShareDelegate, never()).share(any(), anyBoolean(), anyInt());
    }

    @Test
    public void suggestionView_clickReloadsPage() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);

        var monitor = new UserActionTester();
        mModel.get(BaseSuggestionViewProperties.ON_ACTIVATE).onResult(/* result= */ 0);
        verify(mSuggestionHost).onSuggestionClicked(mMatch, 0, mMatch.getUrl(), /* modifiers= */ 0);
        verifyNoMoreInteractions(mSuggestionHost);

        assertEquals(1, monitor.getActionCount("Omnibox.EditUrlSuggestion.Tap"));
        assertEquals(1, monitor.getActions().size());
        monitor.tearDown();
    }

    @Test
    public void copyButton_click() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        var monitor = new UserActionTester();
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_COPY).callback.run();

        verify(mClipboardManager).setPrimaryClip(mClipDataCaptor.capture());

        // ClipData doesn't implement equals, but their string representations matching should be
        // good enough.
        ClipData clip =
                new ClipData(
                        "url",
                        new String[] {"text/x-moz-url", "text/plain"},
                        new ClipData.Item(SEARCH_URL_1.getSpec()));
        assertEquals(clip.toString(), mClipDataCaptor.getValue().toString());
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);

        assertEquals(1, monitor.getActionCount("Omnibox.EditUrlSuggestion.Copy"));
        assertEquals(1, monitor.getActions().size());
        monitor.tearDown();
    }

    @Test
    public void copyButton_click_tabGone() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        mTab = null;
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_COPY).callback.run();
        verify(mClipboardManager).setPrimaryClip(any());
    }

    @Test
    public void copyButton_click_chromeDistillerUrl() {
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(anyString()))
                .thenReturn(CHROME_DISTILLER_ORIGINAL_URL);

        mProcessor.populateModel(mInput, mChromeDistillerMatch, mModel, 0);
        var monitor = new UserActionTester();
        mModel.get(BaseSuggestionViewProperties.ACTION_BUTTONS).get(ACTION_COPY).callback.run();

        verify(mClipboardManager).setPrimaryClip(mClipDataCaptor.capture());

        // ClipData doesn't implement equals, but their string representations matching should be
        // good enough.
        ClipData clip =
                new ClipData(
                        "url",
                        new String[] {"text/x-moz-url", "text/plain"},
                        new ClipData.Item(CHROME_DISTILLER_ORIGINAL_URL.getSpec()));
        assertEquals(clip.toString(), mClipDataCaptor.getValue().toString());
        verifyNoMoreInteractions(mSuggestionHost, mShareDelegate, mClipboardManager);

        assertEquals(1, monitor.getActionCount("Omnibox.EditUrlSuggestion.Copy"));
        assertEquals(1, monitor.getActions().size());
        monitor.tearDown();
    }

    @Test
    public void getViewTypeId_forFullTestCoverage() {
        assertEquals(OmniboxSuggestionUiType.EDIT_URL_SUGGESTION, mProcessor.getViewTypeId());
    }

    @Test
    public void populateModel_setsTextLine2ContentDisplayType() {
        mProcessor.populateModel(mInput, mMatch, mModel, 0);
        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.URL,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));

        var searchMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setDisplayText("query")
                        .setUrl(SEARCH_URL_1)
                        .build();
        mProcessor.populateModel(mInput, searchMatch, mModel, 0);
        assertEquals(
                SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION,
                mModel.get(SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE));
    }
}
