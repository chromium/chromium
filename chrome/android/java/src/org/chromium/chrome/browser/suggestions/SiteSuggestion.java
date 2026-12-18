// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.suggestions.tile.TileSectionType;
import org.chromium.chrome.browser.suggestions.tile.TileSource;
import org.chromium.chrome.browser.suggestions.tile.TileTitleSource;
import org.chromium.url.GURL;

/** Data class that holds the site suggestion data provided by the tiles component. */
@NullMarked
public class SiteSuggestion {
    public static final int INVALID_FAVICON_ID = -1;

    /** Title of the suggested site. */
    public final String title;

    /** URL of the suggested site. */
    public final GURL url;

    /** The generated tile's title originated from this {@code TileTitleSource}. */
    @TileTitleSource public final int titleSource;

    /** the {@code TileSource} that generated the tile. */
    @TileSource.EnumType public final int source;

    /**
     * The {@link org.chromium.chrome.browser.suggestions.tile.TileSectionType} the tile is
     * contained in.
     */
    @TileSectionType public final int sectionType;

    /** Whether the user is allowed to edit this tile (e.g. from enterprise policy). */
    public final boolean allowUserEdit;

    /** Whether the user is allowed to delete this tile (e.g. from enterprise policy). */
    public final boolean allowUserDelete;

    /** Creates a tile the user can edit and delete. */
    public SiteSuggestion(String title, GURL url, int titleSource, int source, int sectionType) {
        this(
                title,
                url,
                titleSource,
                source,
                sectionType,
                /* allowUserEdit= */ true,
                /* allowUserDelete= */ true);
    }

    /**
     * Creates a tile with explicit edit and delete permissions. Use this for tiles whose
     * permissions can be restricted, such as enterprise shortcuts from policy.
     */
    public SiteSuggestion(
            String title,
            GURL url,
            int titleSource,
            int source,
            int sectionType,
            boolean allowUserEdit,
            boolean allowUserDelete) {
        this.title = title;
        this.url = url;
        this.source = source;
        this.titleSource = titleSource;
        this.sectionType = sectionType;
        this.allowUserEdit = allowUserEdit;
        this.allowUserDelete = allowUserDelete;
    }

    @Override
    public boolean equals(Object o) {
        if (this == o) return true;
        if (!(o instanceof SiteSuggestion that)) return false;

        if (source != that.source) return false;
        if (titleSource != that.titleSource) return false;
        if (sectionType != that.sectionType) return false;
        if (allowUserEdit != that.allowUserEdit) return false;
        if (allowUserDelete != that.allowUserDelete) return false;
        if (!title.equals(that.title)) return false;
        return url.equals(that.url);
    }

    @Override
    public int hashCode() {
        int result = title.hashCode();
        result = 31 * result + url.hashCode();
        result = 31 * result + source;
        result = 31 * result + sectionType;
        result = 31 * result + titleSource;
        result = 31 * result + (allowUserEdit ? 1 : 0);
        result = 31 * result + (allowUserDelete ? 1 : 0);
        return result;
    }

    /** Returns whether this suggestion represents the AI Mode tile. */
    public boolean isAiMode() {
        return source == TileSource.AI_MODE;
    }

    /** Returns whether this suggestion represents a custom link. */
    public boolean isCustomLink() {
        return source == TileSource.CUSTOM_LINKS;
    }
}
