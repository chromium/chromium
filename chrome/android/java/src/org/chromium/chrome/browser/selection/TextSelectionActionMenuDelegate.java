// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.selection;

import android.content.Context;
import android.content.pm.ResolveInfo;
import android.content.res.Resources;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.ContextThemeWrapper;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.widget.TextView;

import androidx.core.widget.TextViewCompat;

import org.chromium.base.SelectionActionMenuClientWrapper.DefaultItem;
import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceHandler;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.autofill.AutofillSelectionActionMenuDelegate;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.selection.SelectionMenuItem.ItemGroupOffset;
import org.chromium.content_public.browser.selection.SelectionUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Implementation of {@link SelectionActionMenuDelegate} that provides custom menu item behavior for
 * text selection menu, such as dynamic web search titles and Reading Mode.
 */
@NullMarked
public class TextSelectionActionMenuDelegate implements SelectionActionMenuDelegate {
    private final Tab mTab;
    private @Nullable AutofillSelectionActionMenuDelegate mAutofillDelegate;

    private @Nullable String mSelectedText;

    // Whether web search was allowed when the menu was last built. The cached menu is rebuilt when
    // this changes, because the policy that controls it applies without a restart.
    private boolean mWebSearchAllowedForLastMenu = true;

    // These are relative orders within the DEFAULT_ITEMS section. With these and the secondary
    // assist below, an order value identical to an existing item in the menu means the new item
    // will appear immediately after it.
    static final int COPY_LINK_TO_HIGHLIGHT = 4;
    static final int ASK_GEMINI = 4;
    static final int OPEN_IN_READING_MODE = 5;
    static final int READ_ALOUD_READ_ONLY = 6;

    // Within SECONDARY_ASSIST_ITEMS:
    static final int WEB_SEARCH_EDITABLE = 1;
    static final int SHARE_EDITABLE = 3;
    static final int READ_ALOUD_EDITABLE = 4;

    public TextSelectionActionMenuDelegate(Tab tab) {
        mTab = tab;
    }

    @Override
    public @DefaultItem int[] getDefaultMenuItemOrder(@MenuType int menuType) {
        return new @DefaultItem int[] {
            DefaultItem.CUT,
            DefaultItem.COPY,
            DefaultItem.PASTE,
            DefaultItem.PASTE_AS_PLAIN_TEXT,
            DefaultItem.SELECT_ALL,
            DefaultItem.WEB_SEARCH,
            DefaultItem.SHARE
        };
    }

    @Override
    public List<SelectionMenuItem> getAdditionalMenuItems(
            @MenuType int menuType,
            boolean isSelectionPassword,
            boolean isSelectionReadOnly,
            String selectedText) {
        mSelectedText = selectedText;
        List<SelectionMenuItem> items = new ArrayList<>();
        if (shouldShowReadingMode(menuType, isSelectionReadOnly)) {
            items.add(
                    new SelectionMenuItem.Builder(R.string.contextmenu_open_in_reading_mode)
                            .setId(R.id.contextmenu_open_in_reading_mode)
                            .setGroupId(R.id.select_action_menu_delegate_items)
                            .setOrderAndCategory(
                                    OPEN_IN_READING_MODE,
                                    SelectionMenuItem.ItemGroupOffset.DEFAULT_ITEMS)
                            .setShowAsActionFlags(
                                    MenuItem.SHOW_AS_ACTION_NEVER
                                            | MenuItem.SHOW_AS_ACTION_WITH_TEXT)
                            .build());
        }
        if (menuType == MenuType.DROPDOWN
                && ChromeFeatureList.isEnabled(ChromeFeatureList.COPY_LINK_TO_HIGHLIGHT)
                && isSelectionReadOnly) {
            boolean isCopyLinkEnabled = !selectedText.isEmpty() && !isSelectionPassword;
            SelectionMenuItem copyLinkItem =
                    new SelectionMenuItem.Builder(R.string.contextmenu_copy_link_to_highlight)
                            .setId(R.id.contextmenu_copy_link_to_highlight)
                            .setGroupId(org.chromium.content.R.id.select_action_menu_delegate_items)
                            .setOrderAndCategory(
                                    COPY_LINK_TO_HIGHLIGHT, ItemGroupOffset.DEFAULT_ITEMS)
                            .setIsEnabled(isCopyLinkEnabled)
                            .build();

            items.add(copyLinkItem);
        }
        if (shouldShowAskGeminiForSelection(isSelectionPassword, selectedText)) {
            SelectionMenuItem.Builder builder =
                    new SelectionMenuItem.Builder(R.string.glic_button_entrypoint_ask_gemini_label)
                            .setId(R.id.contextmenu_ask_gemini)
                            .setGroupId(R.id.select_action_menu_delegate_items);
            if (menuType == MenuType.DROPDOWN) {
                builder.setShowAsActionFlags(
                        MenuItem.SHOW_AS_ACTION_NEVER | MenuItem.SHOW_AS_ACTION_WITH_TEXT);
            } else {
                builder.setShowAsActionFlags(
                        MenuItem.SHOW_AS_ACTION_ALWAYS | MenuItem.SHOW_AS_ACTION_WITH_TEXT);
            }
            setAskGeminiOrderAndCategory(builder);
            items.add(builder.build());
        }
        if (mAutofillDelegate != null) {
            items.addAll(
                    mAutofillDelegate.getAdditionalMenuItems(
                            menuType, isSelectionPassword, isSelectionReadOnly, selectedText));
        }
        return items;
    }

    @Override
    public @Nullable SelectionMenuItem buildItem(
            @MenuType int menuType,
            boolean isSelectionReadOnly,
            String selectedText,
            SelectionMenuItem.Builder builder) {
        Context context = mTab.getContext();
        if (menuType == MenuType.FLOATING && !builder.isEnabled()) {
            return null;
        }
        if (!builder.isEnabled() && isSelectionReadOnly) {
            if (builder.getId() == R.id.select_action_menu_cut
                    || builder.getId() == android.R.id.paste
                    || builder.getId() == android.R.id.pasteAsPlainText
                    || builder.getId() == R.id.select_action_menu_select_all) {
                return null;
            }
        }
        if (builder.getId() == R.id.select_action_menu_share) {
            if (!isSelectionReadOnly && menuType == MenuType.DROPDOWN) {
                builder.setOrderAndCategory(SHARE_EDITABLE, ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
            }
        } else if (builder.getId() == R.id.select_action_menu_web_search) {
            // Drop the item here rather than from getDefaultMenuItemOrder(), so that the items
            // after it keep their order values.
            mWebSearchAllowedForLastMenu = isWebSearchAllowed();
            if (!mWebSearchAllowedForLastMenu) return null;
            // Limited the title, "Search <default search engine> for <selected text>", to context
            // menu triggered by cursor right click (or touchpad double tap) only. Otherwise, using
            // default title "Web Search".
            if (menuType == MenuType.DROPDOWN) {
                String customTitle = getWebSearchMenuItemTitle(context, selectedText);
                if (customTitle != null) {
                    builder.setTitle(customTitle);
                }
                if (!isSelectionReadOnly) {
                    builder.setOrderAndCategory(
                            WEB_SEARCH_EDITABLE, ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
                }
            }
        } else if (builder.getId() == Menu.NONE && isReadAloud(builder.getTitle(context))) {
            if (isSelectionReadOnly || menuType != MenuType.DROPDOWN) {
                builder.setOrderAndCategory(READ_ALOUD_READ_ONLY, ItemGroupOffset.DEFAULT_ITEMS);
            } else {
                builder.setOrderAndCategory(
                        READ_ALOUD_EDITABLE, ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
            }
        }
        return builder.build();
    }

    /**
     * Returns whether the menu may offer to search the web for the selected text with the default
     * search engine. The DefaultSearchProviderContextMenuAccessAllowed policy can turn this off.
     */
    private boolean isWebSearchAllowed() {
        if (mTab.isDestroyed()) return false;
        return UserPrefs.get(mTab.getProfile())
                .getBoolean(Pref.DEFAULT_SEARCH_PROVIDER_CONTEXT_MENU_ACCESS_ALLOWED);
    }

    private static boolean isReadAloud(@Nullable CharSequence title) {
        if (title != null) {
            String lowerTitle = title.toString().toLowerCase(Locale.US);
            if (lowerTitle.contains("read aloud")
                    || lowerTitle.contains("listen")
                    || lowerTitle.contains("reading mode")) {
                return true;
            }
        }
        return false;
    }

    @Override
    public List<ResolveInfo> filterTextProcessingActivities(
            @MenuType int menuType, List<ResolveInfo> activities) {
        // The Google app contributes its own "Ask Gemini" ACTION_PROCESS_TEXT item. Drop it only
        // when Chrome would contribute its own item. The selection text and password state are not
        // passed to this method, so assume a non-empty, non-password selection; hiding the Google
        // app item for empty or password fields is acceptable.
        if (!shouldShowAskGeminiForSelection(
                /* isSelectionPassword= */ false, /* selectedText= */ "non-empty")) {
            return activities;
        }
        if (!GlicContextMenuUtils.shouldSuppressDuplicateProcessText()) {
            return activities;
        }
        String[] suppressedPrefixes =
                GlicContextMenuUtils.getSuppressedProcessTextActivityPrefixes();
        List<ResolveInfo> filteredActivities = null;
        for (int i = 0; i < activities.size(); i++) {
            ResolveInfo activity = activities.get(i);
            if (isSuppressedTextProcessingActivity(activity, suppressedPrefixes)) {
                if (filteredActivities == null) {
                    filteredActivities = new ArrayList<>(activities.subList(0, i));
                }
            } else if (filteredActivities != null) {
                filteredActivities.add(activity);
            }
        }
        return filteredActivities != null ? filteredActivities : activities;
    }

    /** Whether {@code activity}'s class name starts with one of {@code suppressedPrefixes}. */
    private static boolean isSuppressedTextProcessingActivity(
            ResolveInfo activity, String[] suppressedPrefixes) {
        if (activity.activityInfo == null || activity.activityInfo.name == null) {
            return false;
        }
        String activityName = activity.activityInfo.name;
        for (String prefix : suppressedPrefixes) {
            if (!prefix.isEmpty() && activityName.startsWith(prefix)) {
                return true;
            }
        }
        return false;
    }

    @Override
    public boolean canReuseCachedSelectionMenu(@MenuType int menuType) {
        return mWebSearchAllowedForLastMenu == isWebSearchAllowed();
    }

    @Override
    public boolean handleMenuItemClick(
            SelectionMenuItem item, WebContents webContents, @Nullable View containerView) {
        if (!item.isEnabled) return false;
        if (mAutofillDelegate != null
                && mAutofillDelegate.handleMenuItemClick(item, webContents, containerView)) {
            return true;
        }
        if (item.id == R.id.contextmenu_open_in_reading_mode) {
            ReaderModeManager readerModeManager =
                    mTab.getUserDataHost().getUserData(ReaderModeManager.class);
            if (readerModeManager != null) {
                readerModeManager.activateReaderMode(ReaderModeManager.EntryPoint.CONTEXT_MENU);
            }
            return true;
        } else if (item.id == R.id.contextmenu_copy_link_to_highlight) {
            RenderFrameHost rfh = webContents.getFocusedFrame();
            if (rfh != null) {
                LinkToTextCoordinator.copyLinkToText(mTab, rfh);
                return true;
            }
        } else if (item.id == R.id.contextmenu_ask_gemini) {
            if (mTab.isDestroyed()) return false;
            Profile profile = mTab.getProfile();
            if (profile == null) return false;
            GURL url = mTab.getUrl();
            boolean isNtp = url != null && UrlUtilities.isNtpUrl(url);
            GlicMetrics.recordEntryPointClick(
                    profile, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION, isNtp);
            if (GlicContextMenuUtils.shouldSendSelectedText()) {
                String text = GlicContextMenuUtils.sanitizeSelectedText(mSelectedText);
                if (!text.isEmpty()) {
                    boolean sent =
                            GlicKeyedServiceHandler.invokeWithPrompt(
                                    profile,
                                    mTab,
                                    webContents.isDestroyed()
                                            ? null
                                            : webContents.getFocusedFrame(),
                                    text,
                                    GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
                    GlicMetrics.recordSendSelectedTextSucceeded(profile, sent);
                    return sent;
                }
            }
            return GlicKeyedServiceHandler.invoke(
                    profile, mTab, GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_TEXT_SELECTION);
        }
        return false;
    }

    @Override
    public @Nullable String getWebSearchMenuItemTitle(Context context, String selectedText) {
        Profile profile = mTab.getProfile();
        if (profile == null) return null;
        TemplateUrlService service = TemplateUrlServiceFactory.getForProfile(profile);
        TemplateUrl templateUrl = service.getDefaultSearchEngineTemplateUrl();
        if (templateUrl == null) return null;
        String fullName = service.getFullNameFromTemplateUrl(templateUrl.getKeyword());
        if (TextUtils.isEmpty(fullName)) return null;
        String sanitizedText = SelectionUtils.sanitizeTextForMenu(selectedText);
        if (sanitizedText.isEmpty()) return null;

        String fullText =
                context.getString(
                        R.string.contextmenu_search_web_for_text, fullName, sanitizedText);
        String template =
                context.getString(R.string.contextmenu_search_web_for_text, fullName, "%s");
        int separatorIndex = template.indexOf("%s");
        if (separatorIndex == -1) {
            return fullText;
        }

        String prefix = template.substring(0, separatorIndex);
        String suffix = template.substring(separatorIndex + 2);
        if (!fullText.startsWith(prefix) || !fullText.endsWith(suffix)) {
            return fullText;
        }
        return getTruncatedText(context, prefix, sanitizedText, suffix);
    }

    public void setAutofillDelegate(
            @Nullable AutofillSelectionActionMenuDelegate autofillDelegate) {
        mAutofillDelegate = autofillDelegate;
    }

    private @Nullable String getTruncatedText(
            Context context, String prefix, String sanitizedText, String suffix) {
        int availableTextWidth = getAvailableTextWidth(context);
        Context themedContext = new ContextThemeWrapper(context, R.style.Theme_BrowserUI_DayNight);
        TextView placeholderTextView = new TextView(themedContext);
        TextViewCompat.setTextAppearance(
                placeholderTextView, BrowserUiListMenuUtils.getDefaultTextAppearanceStyle());
        TextPaint paint = placeholderTextView.getPaint();

        float templateWidth = paint.measureText(prefix) + paint.measureText(suffix);
        float remainingWidth = availableTextWidth - templateWidth;

        if (remainingWidth < paint.measureText("…")) {
            return null;
        }

        CharSequence truncatedText =
                TextUtils.ellipsize(sanitizedText, paint, remainingWidth, TextUtils.TruncateAt.END);
        return prefix + truncatedText + suffix;
    }

    private int getAvailableTextWidth(Context context) {
        Resources res = context.getResources();
        int viewportWidthPx =
                (mTab.getView() != null && mTab.getView().getWidth() > 0)
                        ? mTab.getView().getWidth()
                        : res.getDisplayMetrics().widthPixels;
        int maxWidthPx = res.getDimensionPixelSize(R.dimen.text_selection_context_menu_max_width);
        int gutterPx =
                res.getDimensionPixelSize(R.dimen.text_selection_context_menu_viewport_gutter);
        int maxMenuWidthPx = Math.min(viewportWidthPx - 2 * gutterPx, maxWidthPx);

        int itemPadding = res.getDimensionPixelSize(R.dimen.list_menu_item_horizontal_padding) * 2;
        int safetyBufferPx = (int) Math.ceil(1 * res.getDisplayMetrics().density);
        return maxMenuWidthPx - itemPadding - safetyBufferPx;
    }

    /**
     * Whether to show the "Ask Gemini" item in the text selection menu for the given selection.
     * Supports both mobile (floating action mode with bottom sheet) and desktop Android
     * (right-click dropdown menu with side panel).
     */
    private boolean shouldShowAskGeminiForSelection(
            boolean isSelectionPassword, String selectedText) {
        if (TextUtils.isEmpty(selectedText) || isSelectionPassword) return false;
        if (mTab.isDestroyed() || !mTab.isTabInBrowser()) return false;
        return GlicContextMenuUtils.shouldShowAskGeminiForSelection(
                mTab.getProfile(), mTab.getContext());
    }

    private void setAskGeminiOrderAndCategory(SelectionMenuItem.Builder builder) {
        String position = GlicContextMenuUtils.getAskGeminiSelectionMenuPosition();
        // By default "Ask Gemini" is interposed among the default items, in the gap just before
        // Web Search (see ASK_GEMINI). The field trial can opt into
        // the primary assist slot ("assist", shown first) or the secondary assist section
        // ("secondary", shown after Web Search) instead.
        if (GlicContextMenuUtils.ASK_GEMINI_POSITION_ASSIST.equals(position)) {
            builder.setOrderAndCategory(0, ItemGroupOffset.ASSIST_ITEMS);
        } else if (GlicContextMenuUtils.ASK_GEMINI_POSITION_SECONDARY.equals(position)) {
            builder.setOrderAndCategory(0, ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
        } else {
            builder.setOrderAndCategory(ASK_GEMINI, ItemGroupOffset.DEFAULT_ITEMS);
        }
    }

    private boolean shouldShowReadingMode(@MenuType int menuType, boolean isSelectionReadOnly) {
        if (mTab.isDestroyed() || !isSelectionReadOnly) return false;

        GURL pageUrl = mTab.getUrl();
        if (pageUrl == null || !pageUrl.isValid()) return false;

        boolean isChromeOrNativePage = UrlUtilities.isChromeScheme(pageUrl) || mTab.isNativePage();
        return !isChromeOrNativePage
                && !WebDistillerUrlUtils.isDistilledPage(pageUrl)
                && menuType == MenuType.DROPDOWN;
    }
}
