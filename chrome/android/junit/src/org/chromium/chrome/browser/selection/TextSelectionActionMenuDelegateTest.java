// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.selection;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.selection.TextSelectionActionMenuDelegate.ASK_GEMINI;
import static org.chromium.content_public.browser.test.util.SelectionTestUtils.createCapabilitiesDelegate;

import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.SelectionActionMenuClientWrapper.DefaultItem;
import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.glic.GlicMetricsJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.components.autofill.AutofillSelectionActionMenuDelegate;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content.browser.selection.SelectActionMenuHelper;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.PendingSelectionMenu;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.selection.SelectionMenuItem.ItemGroupOffset;
import org.chromium.url.GURL;

import java.util.List;
import java.util.Set;

/** Unit tests for {@link TextSelectionActionMenuDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.COPY_LINK_TO_HIGHLIGHT)
public class TextSelectionActionMenuDelegateTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private ReaderModeManager mReaderModeManager;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private GlicMetrics.Natives mGlicMetricsJni;
    @Mock private PrefService mPrefService;

    private MockTab mTab;
    private TextSelectionActionMenuDelegate mDelegate;

    private boolean containsId(List<SelectionMenuItem> items, int id) {
        for (SelectionMenuItem item : items) {
            if (item.id == id) {
                return true;
            }
        }
        return false;
    }

    @Before
    public void setUp() {
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        // These two features gate different menu items (Ask Gemini and copy-link-to-highlight).
        // Disable both by default so existing expectations hold; tests that exercise a specific
        // entry point re-enable the relevant feature explicitly.
        FeatureOverrides.disable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        GlicEnabling.setEnabledForTesting(false);
        FeatureOverrides.disable(ChromeFeatureList.COPY_LINK_TO_HIGHLIGHT);

        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(false);
        when(mWebContents.getFocusedFrame()).thenReturn(mRenderFrameHost);

        GlicMetricsJni.setInstanceForTesting(mGlicMetricsJni);
        when(mGlicMetricsJni.getMetricsInfix(any())).thenReturn("Consumer");
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        setWebSearchAllowedByPolicy(true);

        mTab = MockTab.createAndInitialize(1, mProfile);
        mTab.setIsTabInBrowser(true);
        mTab.setUrl(new GURL("https://example.com"));
        mTab.getUserDataHost().setUserData(ReaderModeManager.class, mReaderModeManager);

        mDelegate = new TextSelectionActionMenuDelegate(mTab);
    }

    /**
     * Enables all conditions required for the "Ask Gemini" selection item to be shown on mobile.
     */
    private void enableAskGeminiForSelection() {
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.enable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        FeatureOverrides.disable(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL);
        GlicEnabling.setEnabledForTesting(true);
    }

    private static SelectionMenuItem findItem(List<SelectionMenuItem> items, int id) {
        for (SelectionMenuItem item : items) {
            if (item.id == id) return item;
        }
        return null;
    }

    @Test
    public void testGetAdditionalMenuItems_standardWebPage() {
        // This test exercises the copy-link entry point, which setUp() disables by default.
        FeatureOverrides.enable(ChromeFeatureList.COPY_LINK_TO_HIGHLIGHT);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertEquals(2, items.size());
        SelectionMenuItem item = items.get(0);
        assertEquals(R.id.contextmenu_open_in_reading_mode, item.id);

        boolean handled =
                mDelegate.handleMenuItemClick(item, mWebContents, /* containerView= */ null);
        assertTrue(handled);
        verify(mReaderModeManager).activateReaderMode(ReaderModeManager.EntryPoint.CONTEXT_MENU);
    }

    @Test
    public void testGetAdditionalMenuItems_chromeUrl() {
        mTab.setUrl(new GURL("chrome://settings"));

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertFalse(containsId(items, R.id.contextmenu_open_in_reading_mode));
    }

    @Test
    public void testGetAdditionalMenuItems_nativePage() {
        mTab.setIsNativePage(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertFalse(containsId(items, R.id.contextmenu_open_in_reading_mode));
    }

    @Test
    public void testGetAdditionalMenuItems_distilledPage() {
        GURL url = new GURL(UrlConstants.DISTILLER_SCHEME + "://example.com");
        mTab.setUrl(url);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(any())).thenReturn(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertFalse(containsId(items, R.id.contextmenu_open_in_reading_mode));
    }

    @Test
    public void testGetAdditionalMenuItems_editable() {
        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ false,
                        /* selectedText= */ "test");

        assertFalse(containsId(items, R.id.contextmenu_open_in_reading_mode));
    }

    @Test
    public void testGetAdditionalMenuItems_autofill() {
        SelectionMenuItem testItem = new SelectionMenuItem.Builder("test item").build();
        AutofillSelectionActionMenuDelegate autofillDelegate =
                new AutofillSelectionActionMenuDelegate() {
                    @Override
                    public List<SelectionMenuItem> getAdditionalMenuItems(
                            int menuType,
                            boolean isSelectionPassword,
                            boolean isSelectionReadOnly,
                            String selectedText) {
                        return List.of(testItem);
                    }
                };
        mDelegate.setAutofillDelegate(autofillDelegate);
        assertTrue(
                mDelegate
                        .getAdditionalMenuItems(MenuType.DROPDOWN, false, false, "test")
                        .contains(testItem));

        mDelegate.setAutofillDelegate(null);
        assertFalse(
                mDelegate
                        .getAdditionalMenuItems(MenuType.DROPDOWN, false, false, "test")
                        .contains(testItem));
    }

    @Test
    public void testAskGemini_shownOnFloatingMenu() {
        enableAskGeminiForSelection();

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNotNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_shownOnDropdownMenu_mobile() {
        // When configured for mobile (side panel disabled, tab bottom sheet enabled),
        // DROPDOWN menu should still show the item.
        enableAskGeminiForSelection();

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNotNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_shownOnDropdownMenu_desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.enable(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL);
        GlicEnabling.setEnabledForTesting(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);
        // Placed among the default items, in the gap before Web Search (the default position).
        assertEquals(ItemGroupOffset.DEFAULT_ITEMS + ASK_GEMINI, askGemini.order);
        assertTrue(askGemini.order >= ItemGroupOffset.DEFAULT_ITEMS);
        assertTrue(askGemini.order < ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
        assertEquals(R.id.select_action_menu_delegate_items, askGemini.groupId);
    }

    @Test
    public void testAskGemini_notShownOnPhone_whenNoBottomSheet() {
        // On a phone the side panel is unavailable regardless of the side panel flag, so with the
        // bottom sheet also off there is no container to host Glic and the item must be hidden.
        DeviceInfo.setIsDesktopForTesting(false);
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.enable(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL);
        FeatureOverrides.disable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        GlicEnabling.setEnabledForTesting(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_shownOnPhone_whenBottomSheetEnabled() {
        // The bottom sheet provides the container on phones, so the item is still offered.
        DeviceInfo.setIsDesktopForTesting(false);
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.enable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        GlicEnabling.setEnabledForTesting(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.DROPDOWN,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNotNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_shownOnFloatingMenu_desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.enable(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL);
        GlicEnabling.setEnabledForTesting(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNotNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_notShownWhenFeatureDisabled() {
        // CLANK_GLIC_CONTEXT_MENU stays disabled (from setUp).
        FeatureOverrides.enable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        GlicEnabling.setEnabledForTesting(true);
        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_notShownForPasswordOrEmptySelection() {
        enableAskGeminiForSelection();

        assertNull(
                findItem(
                        mDelegate.getAdditionalMenuItems(
                                MenuType.FLOATING,
                                /* isSelectionPassword= */ true,
                                /* isSelectionReadOnly= */ true,
                                /* selectedText= */ "secret"),
                        R.id.contextmenu_ask_gemini));

        assertNull(
                findItem(
                        mDelegate.getAdditionalMenuItems(
                                MenuType.FLOATING,
                                /* isSelectionPassword= */ false,
                                /* isSelectionReadOnly= */ true,
                                /* selectedText= */ ""),
                        R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_notShownOnIncognito() {
        enableAskGeminiForSelection();
        when(mProfile.isOffTheRecord()).thenReturn(true);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");

        assertNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_notShownWhenNotInBrowser() {
        enableAskGeminiForSelection();
        mTab.setIsTabInBrowser(false);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ false,
                        /* selectedText= */ "selected text");

        assertNull(findItem(items, R.id.contextmenu_ask_gemini));
    }

    @Test
    public void testAskGemini_orderAndCategoryDefaultPosition() {
        enableAskGeminiForSelection();

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        // The default position interposes "Ask Gemini" among the default items, in the gap just
        // before Web Search.
        assertEquals(ItemGroupOffset.DEFAULT_ITEMS + ASK_GEMINI, askGemini.order);
        assertTrue(askGemini.order >= ItemGroupOffset.DEFAULT_ITEMS);
        assertTrue(askGemini.order < ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
    }

    @Test
    public void testAskGemini_orderAndCategoryAssistPosition() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(
                        GlicContextMenuUtils.PARAM_ASK_GEMINI_SELECTION_MENU_POSITION,
                        GlicContextMenuUtils.ASK_GEMINI_POSITION_ASSIST)
                .apply();

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        assertTrue(askGemini.order < ItemGroupOffset.DEFAULT_ITEMS);
    }

    @Test
    public void testAskGemini_orderAndCategorySecondaryPosition() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(
                        GlicContextMenuUtils.PARAM_ASK_GEMINI_SELECTION_MENU_POSITION,
                        GlicContextMenuUtils.ASK_GEMINI_POSITION_SECONDARY)
                .apply();

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        assertTrue(askGemini.order >= ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
        assertTrue(askGemini.order < ItemGroupOffset.TEXT_PROCESSING_ITEMS);
    }

    @Test
    public void testAskGemini_handleClickInvokesGlic() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(true);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .expectBooleanRecord("Glic.EntryPoint.SendSelectedTextSucceeded", true)
                        .expectBooleanRecord(
                                "Glic.Consumer.EntryPoint.SendSelectedTextSucceeded", true)
                        .build();

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testAskGemini_recordsFailedSendWhenServiceRejects() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(false);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .expectBooleanRecord("Glic.EntryPoint.SendSelectedTextSucceeded", false)
                        .expectBooleanRecord(
                                "Glic.Consumer.EntryPoint.SendSelectedTextSucceeded", false)
                        .build();

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertFalse(handled);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleMenuItemClick_autofill() {
        String testItemTitle = "test item";
        SelectionMenuItem testItem = new SelectionMenuItem.Builder(testItemTitle).build();
        AutofillSelectionActionMenuDelegate autofillDelegate =
                new AutofillSelectionActionMenuDelegate() {
                    @Override
                    public boolean handleMenuItemClick(
                            SelectionMenuItem item,
                            WebContents webContents,
                            @Nullable View containerView) {
                        return testItemTitle.contentEquals(item.getTitle(mTab.getContext()));
                    }
                };
        mDelegate.setAutofillDelegate(autofillDelegate);
        assertTrue(mDelegate.handleMenuItemClick(testItem, mWebContents, mTab.getView()));

        mDelegate.setAutofillDelegate(null);
        assertFalse(mDelegate.handleMenuItemClick(testItem, mWebContents, mTab.getView()));
    }

    @Test
    public void testHandleMenuItemClick_AskGemini_WebContentsDestroyed() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mWebContents.isDestroyed()).thenReturn(true);
        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        /* frame= */ null,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(false);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Glic.EntryPoint.SendSelectedTextSucceeded", false);

        assertFalse(
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null));
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        /* frame= */ null,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testHandleMenuItemClick_AskGemini_NoFocusedFrame() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mWebContents.getFocusedFrame()).thenReturn(null);
        when(mWebContents.getMainFrame()).thenReturn(mRenderFrameHost);
        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        /* frame= */ null,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(false);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Glic.EntryPoint.SendSelectedTextSucceeded", false);

        assertFalse(
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null));
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        /* frame= */ null,
                        "test",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
        verify(mGlicKeyedService, never()).invoke(any(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testAskGemini_handleClickInvokesGlicWithoutTextWhenParamDisabled() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(GlicContextMenuUtils.PARAM_ASK_GEMINI_SEND_SELECTED_TEXT, "false")
                .apply();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "test");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION)
                        .build();

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testAskGemini_sanitizesControlObjectReplacementAndInvisibleChars() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        // Include \uFFFC (inline image replacement), C0 control (\u0000, \u0007), bidi override
        // (\u202E), and invisible Unicode tag character U+E0061 (\uDB40\uDC61), while preserving
        // standard newlines and tabs.
        String dirtySelection = "  Hello\uFFFC\u0000\u0007\u202E\uDB40\uDC61\n\tworld!  ";
        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ dirtySelection);
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "Hello\n\tworld!",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(true);

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "Hello\n\tworld!",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
    }

    @Test
    public void testAskGemini_truncatesOversizedSelectedTextAtDefaultLimit() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        String longSelection =
                "a".repeat(GlicContextMenuUtils.DEFAULT_MAX_SELECTED_TEXT_LENGTH + 5);
        String expectedTruncated =
                "a".repeat(GlicContextMenuUtils.DEFAULT_MAX_SELECTED_TEXT_LENGTH) + "…";
        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ longSelection);
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        expectedTruncated,
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(true);

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        expectedTruncated,
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
    }

    @Test
    public void testAskGemini_truncatesOversizedSelectedTextViaParam() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(GlicContextMenuUtils.PARAM_MAX_SELECTED_TEXT_LENGTH, "10")
                .apply();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "0123456789abcdef");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        when(mGlicKeyedService.invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "0123456789…",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION))
                .thenReturn(true);

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invokeWithPrompt(
                        mTab,
                        mRenderFrameHost,
                        "0123456789…",
                        GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
    }

    @Test
    public void testAskGemini_fallsBackToInvokeWhenSelectionSanitizesToEmpty() {
        enableAskGeminiForSelection();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        List<SelectionMenuItem> items =
                mDelegate.getAdditionalMenuItems(
                        MenuType.FLOATING,
                        /* isSelectionPassword= */ false,
                        /* isSelectionReadOnly= */ true,
                        /* selectedText= */ "\uFFFC\u202E\uDB40\uDC61");
        SelectionMenuItem askGemini = findItem(items, R.id.contextmenu_ask_gemini);
        assertNotNull(askGemini);

        boolean handled =
                mDelegate.handleMenuItemClick(askGemini, mWebContents, /* containerView= */ null);

        assertTrue(handled);
        verify(mGlicKeyedService)
                .invoke(mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
    }

    @Test
    public void testGetWebSearchMenuItemTitle_valid() {
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn("google");
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("Google");

        Context context =
                new android.view.ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        String title = mDelegate.getWebSearchMenuItemTitle(context, "test query");

        assertEquals(
                context.getString(R.string.contextmenu_search_web_for_text, "Google", "test query"),
                title);
    }

    @Test
    public void testGetWebSearchMenuItemTitle_nullOrEmpty() {
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        Context context =
                new android.view.ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);

        // TemplateUrl null
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(null);
        assertNull(mDelegate.getWebSearchMenuItemTitle(context, "test"));

        // Full name empty
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn("google");
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("");
        assertNull(mDelegate.getWebSearchMenuItemTitle(context, "test"));

        // Selected text empty
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("Google");
        assertNull(mDelegate.getWebSearchMenuItemTitle(context, ""));
    }

    @Test
    public void testGetWebSearchMenuItemTitle_longTextTruncated() {
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn("google");
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("Google");

        Context context =
                new android.view.ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        String longText = "a".repeat(1000);
        String title = mDelegate.getWebSearchMenuItemTitle(context, longText);

        assertNotNull(title);
        assertTrue(
                title.startsWith(
                        context.getString(R.string.contextmenu_search_web_for_text, "Google", "")
                                .replace("\"", "")));
        assertTrue(title.endsWith("\""));
        assertTrue(title.length() < longText.length());
    }

    @Test
    public void testGetWebSearchMenuItemTitle_searchEngineNameTooLong() {
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn("google");
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("a".repeat(1000));

        Context context =
                new android.view.ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        assertNull(mDelegate.getWebSearchMenuItemTitle(context, "test query"));
    }

    private static ResolveInfo createResolveInfo(String packageName, String activityName) {
        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = packageName;
        resolveInfo.activityInfo.name = activityName;
        return resolveInfo;
    }

    private static final String GSA_ASK_GEMINI_PROCESS_TEXT_ACTIVITY =
            GlicContextMenuUtils.DEFAULT_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES
                    + "launcher.ProcessTextGatewayActivity";

    private static ResolveInfo createGsaAskGeminiResolveInfo() {
        return createResolveInfo(
                "com.google.android.googlequicksearchbox", GSA_ASK_GEMINI_PROCESS_TEXT_ACTIVITY);
    }

    @Test
    public void testFilterTextProcessingActivities_removesGsaAskGeminiWhenAskGeminiEnabled() {
        enableAskGeminiForSelection();
        ResolveInfo other = createResolveInfo("com.example.translate", "com.example.Translate");

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(
                        MenuType.FLOATING, List.of(createGsaAskGeminiResolveInfo(), other));

        assertEquals(List.of(other), filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_removesGsaAskGeminiOnDropdownMenu() {
        enableAskGeminiForSelection();

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(
                        MenuType.DROPDOWN, List.of(createGsaAskGeminiResolveInfo()));

        assertTrue(filtered.isEmpty());
    }

    @Test
    public void testFilterTextProcessingActivities_keepsGsaAskGeminiWhenAskGeminiDisabled() {
        // setUp() disables CLANK_GLIC_CONTEXT_MENU, so Chrome contributes no "Ask Gemini" item and
        // the Google app's entry must be left alone rather than leaving no Gemini entry point.
        FeatureOverrides.enable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        GlicEnabling.setEnabledForTesting(true);
        List<ResolveInfo> activities = List.of(createGsaAskGeminiResolveInfo());

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_keepsGsaAskGeminiOnIncognitoTab() {
        enableAskGeminiForSelection();
        when(mProfile.isOffTheRecord()).thenReturn(true);
        List<ResolveInfo> activities = List.of(createGsaAskGeminiResolveInfo());

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_keepsGsaAskGeminiOnDestroyedTab() {
        enableAskGeminiForSelection();
        mTab.destroy();
        List<ResolveInfo> activities = List.of(createGsaAskGeminiResolveInfo());

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_keepsGsaAskGeminiWhenNoContainerAvailable() {
        FeatureOverrides.enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU);
        FeatureOverrides.disable(ChromeFeatureList.TAB_BOTTOM_SHEET);
        FeatureOverrides.disable(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL);
        GlicEnabling.setEnabledForTesting(true);
        List<ResolveInfo> activities = List.of(createGsaAskGeminiResolveInfo());

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_keepsOtherActivities() {
        enableAskGeminiForSelection();
        // Another activity in the same package must not be filtered out, and the original list
        // reference should be returned without allocating a copy.
        List<ResolveInfo> activities =
                List.of(
                        createResolveInfo(
                                "com.google.android.googlequicksearchbox",
                                "com.google.android.googlequicksearchbox.SearchActivity"),
                        createResolveInfo("com.example.translate", "com.example.Translate"));

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_removesDifferentClassUnderRobinPrefix() {
        enableAskGeminiForSelection();
        ResolveInfo renamedRobinActivity =
                createResolveInfo(
                        "com.google.android.googlequicksearchbox",
                        GlicContextMenuUtils.DEFAULT_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES
                                + "other.SomeRenamedGatewayActivity");
        ResolveInfo other = createResolveInfo("com.example.translate", "com.example.Translate");

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(
                        MenuType.FLOATING, List.of(renamedRobinActivity, other));

        assertEquals(List.of(other), filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_keepsSameClassNameOutsideRobinPrefix() {
        enableAskGeminiForSelection();
        ResolveInfo nonRobinGateway =
                createResolveInfo(
                        "com.google.android.googlequicksearchbox",
                        "com.google.android.apps.search.lens.ProcessTextGatewayActivity");
        List<ResolveInfo> activities = List.of(nonRobinGateway);

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_customSuppressedPrefixesParam() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                        GlicContextMenuUtils.PARAM_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES,
                        "com.example.custom1., com.example.custom2.")
                .apply();
        ResolveInfo custom1 =
                createResolveInfo("com.example.custom1", "com.example.custom1.ProcessTextActivity");
        ResolveInfo custom2 =
                createResolveInfo("com.example.custom2", "com.example.custom2.Handler");
        ResolveInfo gsaRobin = createGsaAskGeminiResolveInfo();

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(
                        MenuType.FLOATING, List.of(custom1, gsaRobin, custom2));

        // When overridden, only the configured prefixes are suppressed.
        assertEquals(List.of(gsaRobin), filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_killSwitchDisabledPreservesGsaItem() {
        enableAskGeminiForSelection();
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                .param(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                        GlicContextMenuUtils.PARAM_SUPPRESS_DUPLICATE_PROCESS_TEXT,
                        false)
                .apply();
        List<ResolveInfo> activities = List.of(createGsaAskGeminiResolveInfo());

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(MenuType.FLOATING, activities);

        assertSame(activities, filtered);
    }

    @Test
    public void testFilterTextProcessingActivities_handlesNullActivityInfo() {
        enableAskGeminiForSelection();
        ResolveInfo noActivityInfo = new ResolveInfo();

        List<ResolveInfo> filtered =
                mDelegate.filterTextProcessingActivities(
                        MenuType.FLOATING,
                        List.of(noActivityInfo, createGsaAskGeminiResolveInfo()));

        assertEquals(List.of(noActivityInfo), filtered);
    }

    @Test
    public void testDefaultMenuItemOrder() {
        PendingSelectionMenu menu =
                setupTest(
                        MenuType.FLOATING,
                        createCapabilitiesDelegate(
                                Set.of(
                                        DefaultItem.CUT,
                                        DefaultItem.COPY,
                                        DefaultItem.PASTE,
                                        DefaultItem.PASTE_AS_PLAIN_TEXT,
                                        DefaultItem.SHARE,
                                        DefaultItem.SELECT_ALL,
                                        DefaultItem.WEB_SEARCH)));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertEquals(7, items.size());
        assertEquals(org.chromium.content.R.id.select_action_menu_cut, items.get(0).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_copy, items.get(1).id);
        assertEquals(android.R.id.paste, items.get(2).id);
        assertEquals(android.R.id.pasteAsPlainText, items.get(3).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_select_all, items.get(4).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_web_search, items.get(5).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_share, items.get(6).id);
    }

    @Test
    public void disabledItemsAreRemovedFromFloatingMenu() {
        PendingSelectionMenu menu =
                setupTest(MenuType.FLOATING, createCapabilitiesDelegate(Set.of()));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertEquals(0, items.size());
    }

    @Test
    public void disabledItemsAreRemovedFromDropdownMenu() {
        PendingSelectionMenu menu =
                setupTest(MenuType.DROPDOWN, createCapabilitiesDelegate(Set.of()));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertEquals(4, items.size());
        // Items should be reshuffled in dropdown menu.
        assertEquals(org.chromium.content.R.id.select_action_menu_copy, items.get(0).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_web_search, items.get(1).id);
        assertEquals(R.id.contextmenu_open_in_reading_mode, items.get(2).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_share, items.get(3).id);
    }

    @Test
    public void webSearchRemovedFromFloatingMenuWhenDisallowedByPolicy() {
        setWebSearchAllowedByPolicy(false);
        PendingSelectionMenu menu =
                setupTest(
                        MenuType.FLOATING,
                        createCapabilitiesDelegate(
                                Set.of(
                                        DefaultItem.COPY,
                                        DefaultItem.SHARE,
                                        DefaultItem.WEB_SEARCH)));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertTrue(containsId(items, org.chromium.content.R.id.select_action_menu_copy));
        assertTrue(containsId(items, org.chromium.content.R.id.select_action_menu_share));
        assertFalse(containsId(items, org.chromium.content.R.id.select_action_menu_web_search));
    }

    @Test
    public void webSearchRemovedFromDropdownMenuWhenDisallowedByPolicy() {
        setWebSearchAllowedByPolicy(false);
        PendingSelectionMenu menu =
                setupTest(
                        MenuType.DROPDOWN,
                        createCapabilitiesDelegate(
                                Set.of(
                                        DefaultItem.COPY,
                                        DefaultItem.SHARE,
                                        DefaultItem.WEB_SEARCH)));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertTrue(containsId(items, org.chromium.content.R.id.select_action_menu_copy));
        assertTrue(containsId(items, org.chromium.content.R.id.select_action_menu_share));
        assertFalse(containsId(items, org.chromium.content.R.id.select_action_menu_web_search));
    }

    @Test
    public void otherItemsKeepTheirOrderWhenWebSearchIsDisallowedByPolicy() {
        setWebSearchAllowedByPolicy(false);
        PendingSelectionMenu menu =
                setupTest(MenuType.DROPDOWN, createCapabilitiesDelegate(Set.of()));
        List<SelectionMenuItem> items = menu.getMenuItemsForTesting();
        assertEquals(3, items.size());
        assertEquals(org.chromium.content.R.id.select_action_menu_copy, items.get(0).id);
        assertEquals(R.id.contextmenu_open_in_reading_mode, items.get(1).id);
        assertEquals(org.chromium.content.R.id.select_action_menu_share, items.get(2).id);
    }

    @Test
    public void cachedMenuIsRebuiltWhenWebSearchPolicyChanges() {
        setupTest(MenuType.DROPDOWN, createCapabilitiesDelegate(Set.of(DefaultItem.WEB_SEARCH)));
        assertTrue(mDelegate.canReuseCachedSelectionMenu(MenuType.DROPDOWN));

        setWebSearchAllowedByPolicy(false);
        assertFalse(mDelegate.canReuseCachedSelectionMenu(MenuType.DROPDOWN));

        setupTest(MenuType.DROPDOWN, createCapabilitiesDelegate(Set.of(DefaultItem.WEB_SEARCH)));
        assertTrue(mDelegate.canReuseCachedSelectionMenu(MenuType.DROPDOWN));
    }

    private void setWebSearchAllowedByPolicy(boolean allowed) {
        when(mPrefService.getBoolean(Pref.DEFAULT_SEARCH_PROVIDER_CONTEXT_MENU_ACCESS_ALLOWED))
                .thenReturn(allowed);
    }

    private PendingSelectionMenu setupTest(
            @MenuType int menuType,
            SelectActionMenuHelper.TextSelectionCapabilitiesDelegate capabilities) {
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn("google");
        when(mTemplateUrlService.getFullNameFromTemplateUrl("google")).thenReturn("Google");
        PendingSelectionMenu menu =
                new PendingSelectionMenu(
                        mTab.getContext(), menuType, false, true, "selected text", mDelegate);
        SelectActionMenuHelper.populateMenuItems(capabilities, menu, mTab.getContext(), null, true);
        return menu;
    }
}
