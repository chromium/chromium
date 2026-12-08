// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Copies the links of tabs to the clipboard. */
@NullMarked
final class TabCopyLinksUtils {
    private TabCopyLinksUtils() {}

    /**
     * Returns the copyable HTTP/HTTPS URL of {@code tab}, unwrapping Reader Mode URLs when needed,
     * or {@code null} if {@code tab} has no copyable URL.
     */
    private static @Nullable GURL getCopyableUrl(Tab tab) {
        GURL url = tab.getUrl();
        if (WebDistillerUrlUtils.isDistilledPage(url)) {
            url = WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(url);
        }
        return url.isValid() && UrlUtilities.isHttpOrHttps(url) ? url : null;
    }

    /** Returns the valid HTTP/HTTPS URLs of {@code tabs}, in tab order. */
    private static List<GURL> getCopyableUrls(List<Tab> tabs) {
        List<GURL> urls = new ArrayList<>();
        for (Tab tab : tabs) {
            GURL url = getCopyableUrl(tab);
            if (url != null) {
                urls.add(url);
            }
        }
        return urls;
    }

    /** Returns whether at least one of {@code tabs} has a copyable URL. */
    private static boolean hasCopyableUrl(List<Tab> tabs) {
        for (Tab tab : tabs) {
            if (getCopyableUrl(tab) != null) return true;
        }
        return false;
    }

    /** Creates the "Copy link(s)" menu item for {@code tabs}. */
    static ListItem createCopyLinksItem(Context context, List<Tab> tabs, boolean isIncognito) {
        String title =
                context.getResources()
                        .getQuantityString(R.plurals.tab_cxmenu_copy_links, tabs.size());
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.copy_links_menu_id)
                .withEnabled(hasCopyableUrl(tabs))
                .withIsIncognito(isIncognito)
                .build();
    }

    /** Copies the HTTP/HTTPS URLs of {@code tabs} to the clipboard, one URL per line. */
    static void copyLinks(Context context, List<Tab> tabs, boolean isOffTheRecord) {
        List<GURL> urls = getCopyableUrls(tabs);
        if (urls.isEmpty()) return;
        String toastText =
                context.getResources()
                        .getQuantityString(R.plurals.link_copied_toast_body, urls.size());
        Clipboard.getInstance().copyUrlsToClipboard(urls, isOffTheRecord, toastText);
    }
}
