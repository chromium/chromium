// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_auto_img/cr_auto_img.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_search_field/cr_search_field.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';
import '../memory_bank_chat/memory_bank_chat.js';
import './memory_banks_edit_dialog.js';

import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from '//resources/cr_elements/cr_button/cr_button.js';
import type {CrSearchFieldElement} from '//resources/cr_elements/cr_search_field/cr_search_field.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory, EntryType} from '../context_hub.mojom-webui.js';
import type {MemoryBankEntry, MemoryBankEntryAnnotations} from '../context_hub.mojom-webui.js';

import {getCss} from './memory_banks.css.js';
import {getHtml} from './memory_banks.html.js';
import {computeSuggestions, getSemanticSearchText, mergeSearchResults, parseSearchQuery} from './memory_banks_search.js';
import type {HybridSearchResult, SearchSuggestion} from './memory_banks_search.js';
import {convertMojoTimeToDate, formatEntriesAsMarkdown} from './memory_banks_utils.js';

function downloadFile(
    filename: string, content: string,
    mimeType: string = 'text/markdown;charset=utf-8') {
  if (!content) {
    return;
  }
  const blob = new Blob([content], {type: mimeType});
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  document.body.removeChild(a);
  URL.revokeObjectURL(url);
}


export interface MemoryBanksElement {
  $: {
    actionMenu: CrActionMenuElement,
    fileInput: HTMLInputElement,
  };
}

export class MemoryBanksElement extends CrLitElement {
  static get is() {
    return 'memory-banks';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      entries: {type: Array},
      selectedIds: {type: Object},
      searchQuery: {type: String},
      selectedCollections_: {type: Object, state: true},
      selectedTags_: {type: Object, state: true},
      activeFilterMenu_: {type: String, state: true},
      availableCollections_: {type: Array, state: true},
      availableTags_: {type: Array, state: true},
      filteredEntries_: {type: Array, state: true},
      viewMode_: {type: String, state: true},
      currentPage_: {type: Number, state: true},
      geminiResponse_: {type: String, state: true},
      isAskingGemini_: {type: Boolean, state: true},
      showGeminiPanel_: {type: Boolean, state: true},
      showingChat_: {type: Boolean, state: true},
      editingEntry_: {type: Object, state: true},
      searchSuggestions_: {type: Array, state: true},
      highlightedSuggestionIndex_: {type: Number, state: true},
      isSemanticSearching_: {type: Boolean, state: true},
      semanticResultIds_: {type: Array, state: true},
    };
  }

  accessor entries: MemoryBankEntry[] = [];
  accessor selectedIds: Set<bigint> = new Set();
  accessor searchQuery: string = '';
  // The collections / tags checked in the chip filters; when non-empty, only
  // entries matching at least one selected value are shown. `''` is the
  // "No collection" / "No tags" bucket. Everything starts out unchecked
  // (no filter applied, all entries shown).
  private accessor selectedCollections_: Set<string> = new Set();
  private accessor selectedTags_: Set<string> = new Set();
  protected accessor activeFilterMenu_: 'collections'|'tags'|null = null;
  protected accessor availableCollections_: string[] = [];
  protected accessor availableTags_: string[] = [];
  protected accessor filteredEntries_: MemoryBankEntry[] = [];
  protected accessor viewMode_: 'card'|'table' = 'table';
  protected accessor currentPage_: number = 0;
  private pageSize_: number = 10;
  protected accessor geminiResponse_: string = '';
  protected accessor isAskingGemini_: boolean = false;
  protected accessor showGeminiPanel_: boolean = false;
  protected accessor showingChat_: boolean = false;
  protected accessor editingEntry_: MemoryBankEntry|null = null;
  protected accessor searchSuggestions_: SearchSuggestion[] = [];
  protected accessor highlightedSuggestionIndex_: number = -1;
  protected accessor isSemanticSearching_: boolean = false;
  // IDs of the entries returned by semantic search for `semanticQuery_`,
  // ordered by descending relevance.
  private accessor semanticResultIds_: bigint[] = [];

  // The text that the pending or completed semantic search was run on.
  private semanticQuery_: string = '';
  private semanticSearchRequestId_: number = 0;
  // IDs of the entries in `filteredEntries_` that matched the search query by
  // keyword and semantically. An entry can be in both. Both are empty when
  // there is no search query. Recomputed together with `filteredEntries_`.
  private keywordMatchIds_: Set<bigint> = new Set();
  private semanticMatchIds_: Set<bigint> = new Set();
  private activeMenuEntry_: MemoryBankEntry|null = null;
  private listenerIds_: number[] = [];

  override connectedCallback() {
    super.connectedCallback();
    const callbackRouter = browserProxyFactory.getInstance().callbackRouter;
    this.listenerIds_.push(
        callbackRouter.onMemoryBankEntryAdded.addListener(
            (entry: MemoryBankEntry) => {
              this.entries = [
                entry,
                ...this.entries.filter(existing => existing.id !== entry.id),
              ];
            }),
        callbackRouter.onMemoryBankEntryUpdated.addListener(
            (id: bigint, annotations: MemoryBankEntryAnnotations) => {
              this.entries = this.entries.map(existing => {
                return existing.id === id ? {
                  ...existing,
                  collection: annotations.collection,
                  note: annotations.note,
                  tags: annotations.tags ?? [],
                } :
                                            existing;
              });
            }),
        callbackRouter.onMemoryBankEntriesDeleted.addListener(
            (ids: bigint[]) => {
              const deletedIds = new Set(ids);
              this.entries =
                  this.entries.filter(entry => !deletedIds.has(entry.id));
            }));
    this.fetchEntries();
    this.updateSemanticSearch_();
    document.addEventListener('pointerdown', this.onDocumentPointerDown_);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.semanticQuery_ = '';
    if (this.semanticResultIds_.length > 0) {
      this.semanticResultIds_ = [];
    }
    this.cancelSemanticSearch_();
    document.removeEventListener('pointerdown', this.onDocumentPointerDown_);
    this.listenerIds_.forEach(id => {
      browserProxyFactory.getInstance().callbackRouter.removeListener(id);
    });
    this.listenerIds_ = [];
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedProperties.has('entries')) {
      this.availableCollections_ = this.computeAvailableCollections_();
      this.availableTags_ = this.computeAvailableTags_();
      this.selectedCollections_ = new Set(this.availableCollections_.filter(
          c => this.selectedCollections_.has(c)));
      this.selectedTags_ =
          new Set(this.availableTags_.filter(t => this.selectedTags_.has(t)));
    }

    if (changedProperties.has('searchQuery') ||
        changedProperties.has('entries') ||
        changedPrivateProperties.has('showingChat_')) {
      const updated = this.updateSemanticSearch_();
      if (!updated && changedProperties.has('entries') && this.semanticQuery_) {
        const previousEntries = changedProperties.get('entries');
        const currentIds = new Set(this.entries.map(entry => entry.id));
        if (previousEntries?.some(entry => !currentIds.has(entry.id))) {
          // ContextHubService notifies observers before asynchronous kPassive
          // embedding completes, so only refresh when entries are removed
          // rather than on additions or edits, without clearing existing
          // results while waiting.
          this.runSemanticSearch_(this.semanticQuery_);
        }
      }
    }

    if (changedProperties.has('entries') ||
        changedProperties.has('searchQuery') ||
        changedPrivateProperties.has('selectedCollections_') ||
        changedPrivateProperties.has('selectedTags_') ||
        changedPrivateProperties.has('semanticResultIds_')) {
      const {entries, keywordMatchIds, semanticMatchIds} =
          this.computeFilteredEntries_();
      this.filteredEntries_ = entries;
      this.keywordMatchIds_ = keywordMatchIds;
      this.semanticMatchIds_ = semanticMatchIds;
      // Drop selections that are no longer visible, so bulk actions (copy,
      // download, delete, Ask Gemini) never act on entries the user can't see.
      const visibleIds = new Set(this.filteredEntries_.map(entry => entry.id));
      const nextSelectedIds = new Set(
          Array.from(this.selectedIds).filter(id => visibleIds.has(id)));
      if (nextSelectedIds.size !== this.selectedIds.size) {
        this.selectedIds = nextSelectedIds;
      }
      // The filtered set can shrink out from under the table, e.g. when the
      // last entry on the final page is deleted.
      const lastPage = Math.max(
          0, Math.ceil(this.filteredEntries_.length / this.pageSize_) - 1);
      this.currentPage_ = Math.min(this.currentPage_, lastPage);
    }
  }

  private async fetchEntries() {
    const {entries} = await browserProxyFactory.getInstance()
                          .handler.getAllMemoryBankEntries();
    if (!this.isConnected) {
      return;
    }
    this.entries = entries;
  }

  private computeAvailableCollections_(): string[] {
    const set = new Set<string>();
    let hasUncollected = false;
    for (const entry of this.entries) {
      if (entry.collection) {
        set.add(entry.collection);
      } else {
        hasUncollected = true;
      }
    }
    const sorted = Array.from(set).sort((a, b) => a.localeCompare(b));
    if (hasUncollected) {
      sorted.unshift('');
    }
    return sorted;
  }

  private computeAvailableTags_(): string[] {
    const set = new Set<string>();
    let hasUntagged = false;
    for (const entry of this.entries) {
      if (!entry.tags || entry.tags.length === 0) {
        hasUntagged = true;
      } else {
        for (const tag of entry.tags) {
          if (tag) {
            set.add(tag);
          }
        }
      }
    }
    const sorted = Array.from(set).sort((a, b) => a.localeCompare(b));
    if (hasUntagged) {
      sorted.unshift('');
    }
    return sorted;
  }

  private computeFilteredEntries_(): HybridSearchResult {
    const query = this.searchQuery.trim();
    if (query) {
      return mergeSearchResults(
          this.entries, parseSearchQuery(query), this.semanticResultIds_);
    }

    let entries = this.entries;

    // `''` represents the "No collection" / "No tags" bucket for entries
    // without those annotations.
    if (this.isCollectionFilterActive_()) {
      entries = entries.filter(
          entry => this.selectedCollections_.has(entry.collection || ''));
    }

    if (this.isTagFilterActive_()) {
      entries = entries.filter(entry => {
        return !entry.tags || entry.tags.length === 0 ?
            this.selectedTags_.has('') :
            entry.tags.some(tag => this.selectedTags_.has(tag));
      });
    }

    return {
      entries,
      keywordMatchIds: new Set(),
      semanticMatchIds: new Set(),
    };
  }

  /**
   * Returns whether the entry with `id` should display an "Exact" match badge.
   * Shown whenever a freeform query triggers semantic search (even if semantic
   * search returns no matches), so qualifier-only filters (e.g. `tag:recipes`)
   * and short queries do not badge every result.
   */
  protected isKeywordMatch_(id: bigint): boolean {
    return Boolean(this.semanticQuery_) && this.keywordMatchIds_.has(id);
  }

  /**
   * Returns whether the entry with `id` was returned by semantic search for the
   * search query. False when there is no search query.
   */
  protected isSemanticMatch_(id: bigint): boolean {
    return this.semanticMatchIds_.has(id);
  }

  /**
   * Starts or cancels semantic search to match `searchQuery`, `entries`, chat
   * visibility, and connection state. Clears results that belong to the
   * previous search right away, and returns whether semantic search state
   * changed.
   */
  private updateSemanticSearch_(): boolean {
    const canSearch =
        this.isConnected && !this.showingChat_ && this.entries.length > 0;
    const text = canSearch ?
        getSemanticSearchText(parseSearchQuery(this.searchQuery)) :
        '';
    if (text === this.semanticQuery_) {
      return false;
    }
    this.semanticQuery_ = text;
    this.semanticResultIds_ = [];
    if (!text) {
      this.cancelSemanticSearch_();
      return true;
    }
    this.runSemanticSearch_(text);
    return true;
  }

  /**
   * Invalidates any pending semantic search response and, if a search is in
   * flight, signals `ContextHubService` to cancel the query embedding job.
   */
  private cancelSemanticSearch_() {
    this.semanticSearchRequestId_++;
    if (this.isSemanticSearching_) {
      this.isSemanticSearching_ = false;
      browserProxyFactory.getInstance()
          .handler.searchMemoryBankEntries('')
          .catch(() => {});
    }
  }

  private async runSemanticSearch_(text: string) {
    const requestId = ++this.semanticSearchRequestId_;
    this.isSemanticSearching_ = true;
    const result = await browserProxyFactory.getInstance()
                       .handler.searchMemoryBankEntries(text)
                       .catch(() => null);
    // Drop responses from superseded or canceled searches.
    if (requestId !== this.semanticSearchRequestId_) {
      return;
    }
    this.isSemanticSearching_ = false;
    this.semanticResultIds_ =
        result ? result.entries.map(entry => entry.id) : [];
  }

  protected onFilterChipClick_(e: MouseEvent) {
    e.stopPropagation();
    const target = e.currentTarget as HTMLElement;
    const type = target.dataset['type'] as 'collections' | 'tags';
    this.activeFilterMenu_ = this.activeFilterMenu_ === type ? null : type;
  }

  protected getSelectedCollectionCount_(): number {
    return this.selectedCollections_.size;
  }

  protected isCollectionFilterActive_(): boolean {
    return this.selectedCollections_.size > 0;
  }

  protected isAllCollectionsSelected_(): boolean {
    return this.selectedCollections_.size === 0;
  }

  protected isCollectionSelected_(collection: string): boolean {
    return this.selectedCollections_.has(collection);
  }

  protected onToggleAllCollectionsChange_(e: Event) {
    const checkbox = e.currentTarget as HTMLElement & {checked: boolean};
    checkbox.checked = true;
    this.selectedCollections_ = new Set();
    this.currentPage_ = 0;
  }

  protected onCollectionCheckboxChange_(e: Event) {
    const checkbox = e.currentTarget as HTMLElement & {checked: boolean};
    const collection = checkbox.dataset['collection'] ?? '';
    const updated = new Set(this.selectedCollections_);
    if (checkbox.checked) {
      updated.add(collection);
    } else {
      updated.delete(collection);
    }
    this.selectedCollections_ = updated;
    this.currentPage_ = 0;
  }

  protected getSelectedTagCount_(): number {
    return this.selectedTags_.size;
  }

  protected isTagFilterActive_(): boolean {
    return this.selectedTags_.size > 0;
  }

  protected isAllTagsSelected_(): boolean {
    return this.selectedTags_.size === 0;
  }

  protected isTagSelected_(tag: string): boolean {
    return this.selectedTags_.has(tag);
  }

  protected onToggleAllTagsChange_(e: Event) {
    const checkbox = e.currentTarget as HTMLElement & {checked: boolean};
    checkbox.checked = true;
    this.selectedTags_ = new Set();
    this.currentPage_ = 0;
  }

  protected onTagCheckboxChange_(e: Event) {
    const checkbox = e.currentTarget as HTMLElement & {checked: boolean};
    const tag = checkbox.dataset['tag'] ?? '';
    const updated = new Set(this.selectedTags_);
    if (checkbox.checked) {
      updated.add(tag);
    } else {
      updated.delete(tag);
    }
    this.selectedTags_ = updated;
    this.currentPage_ = 0;
  }

  protected onFilterDropdownKeydown_(e: KeyboardEvent) {
    if (e.key === 'Escape' && this.activeFilterMenu_) {
      e.preventDefault();
      e.stopPropagation();
      this.activeFilterMenu_ = null;
    }
  }

  private onViewModeChange_(mode: 'card'|'table') {
    this.viewMode_ = mode;
  }

  protected onTableViewClick_() {
    this.onViewModeChange_('table');
  }

  protected onCardViewClick_() {
    this.onViewModeChange_('card');
  }

  protected getPaginatedEntries_(): MemoryBankEntry[] {
    const start = this.currentPage_ * this.pageSize_;
    return this.filteredEntries_.slice(start, start + this.pageSize_);
  }

  protected getPaginationInfo_(): string {
    const total = this.filteredEntries_.length;
    if (total === 0) {
      return 'Showing 0 of 0 saved items';
    }
    const pageCount = this.getPaginatedEntries_().length;
    const start = this.currentPage_ * this.pageSize_;
    return `Showing ${start + 1}–${start + pageCount} of ${total} saved items`;
  }

  protected isLastPage_(): boolean {
    return (this.currentPage_ + 1) * this.pageSize_ >=
        this.filteredEntries_.length;
  }

  protected onPreviousPageClick_() {
    if (this.currentPage_ > 0) {
      this.currentPage_--;
    }
  }

  protected onNextPageClick_() {
    if (!this.isLastPage_()) {
      this.currentPage_++;
    }
  }

  protected formatDisplayUrl_(url: string): string {
    try {
      const parsed = new URL(url);
      const domainAndPath = parsed.host + parsed.pathname + parsed.search;
      return domainAndPath.replace(/\/$/, '');
    } catch {
      return url.replace(/^https?:\/\//, '').replace(/\/$/, '');
    }
  }

  protected formatDate_(mojoTime?: {internalValue: bigint}|null): string {
    const date = convertMojoTimeToDate(mojoTime);
    if (!date) {
      return '';
    }
    return date.toLocaleDateString(undefined, {
      month: 'short',
      day: 'numeric',
      year: 'numeric',
    });
  }

  private onDocumentPointerDown_ = (e: PointerEvent) => {
    if (!this.activeFilterMenu_) {
      return;
    }
    const isInsideChipWrapper = e.composedPath().some(el => {
      return el instanceof HTMLElement &&
          el.classList.contains('filter-chip-wrapper');
    });
    if (!isInsideChipWrapper) {
      this.activeFilterMenu_ = null;
    }
  };

  protected onMoreActionsClick_(e: MouseEvent) {
    e.preventDefault();
    e.stopPropagation();
    const target = e.currentTarget as HTMLElement;
    const index = Number(target.dataset['index']);
    const entryIndex = this.viewMode_ === 'table' ?
        this.currentPage_ * this.pageSize_ + index :
        index;
    this.activeMenuEntry_ = this.filteredEntries_[entryIndex] ?? null;
    this.$.actionMenu.showAt(target);
  }

  protected onMenuEditClick_() {
    this.$.actionMenu.close();
    this.editingEntry_ = this.activeMenuEntry_;
    this.activeMenuEntry_ = null;
  }

  protected async onMenuDeleteClick_() {
    this.$.actionMenu.close();
    if (this.activeMenuEntry_) {
      const id = this.activeMenuEntry_.id;
      this.activeMenuEntry_ = null;
      await this.deleteEntries_([id]);
    }
  }

  protected onEditDialogClose_() {
    this.editingEntry_ = null;
  }

  isSelected(id: bigint): boolean {
    return this.selectedIds.has(id);
  }

  protected isAllSelected_(): boolean {
    const filtered = this.filteredEntries_;
    return filtered.length > 0 &&
        filtered.every(entry => this.selectedIds.has(entry.id));
  }

  protected isSomeSelected_(): boolean {
    if (this.selectedIds.size === 0) {
      return false;
    }
    const filtered = this.filteredEntries_;
    const filteredSelected =
        filtered.filter(entry => this.selectedIds.has(entry.id));
    return filteredSelected.length > 0 &&
        filteredSelected.length < filtered.length;
  }

  onCheckboxClick(e: Event) {
    e.stopPropagation();
  }

  onCheckboxChange(e: Event) {
    const checkbox = e.target as HTMLElement & {checked: boolean};
    const id = BigInt(checkbox.dataset['id']!);
    const updated = new Set(this.selectedIds);
    if (checkbox.checked) {
      updated.add(id);
    } else {
      updated.delete(id);
    }
    this.selectedIds = updated;
  }

  protected onSelectAllChange_(e: Event) {
    const checkbox = e.target as HTMLElement & {checked: boolean};
    if (checkbox.checked) {
      this.selectedIds = new Set(this.filteredEntries_.map(entry => entry.id));
    } else {
      this.selectedIds = new Set();
    }
  }

  private get searchField_(): CrSearchFieldElement|null {
    return this.shadowRoot?.querySelector<CrSearchFieldElement>(
               '#search-field') ??
        null;
  }

  private updateSuggestions_(input: string = this.searchQuery) {
    this.searchSuggestions_ = computeSuggestions(
        input, this.availableTags_.filter(Boolean),
        this.availableCollections_.filter(Boolean));
    this.highlightedSuggestionIndex_ = -1;
  }

  private closeSuggestions_() {
    this.searchSuggestions_ = [];
    this.highlightedSuggestionIndex_ = -1;
  }

  protected onSearchFocusin_() {
    this.updateSuggestions_();
  }

  protected onSearchFocusout_(e: FocusEvent) {
    const relatedTarget = e.relatedTarget as Node | null;
    if (relatedTarget && this.shadowRoot?.contains(relatedTarget)) {
      return;
    }
    this.closeSuggestions_();
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    this.searchQuery = e.detail;
    this.selectedIds = new Set();
    this.currentPage_ = 0;
    this.updateSuggestions_(this.searchQuery);
  }

  protected onSearchKeydown_(e: KeyboardEvent) {
    if (this.searchSuggestions_.length === 0) {
      if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
        this.updateSuggestions_();
      }
      return;
    }

    if (e.key === 'ArrowDown') {
      e.preventDefault();
      // Highlight the next suggestion. If unselected (-1), highlights the first
      // item (0). If at the bottom, wraps back to the top.
      this.highlightedSuggestionIndex_ =
          (this.highlightedSuggestionIndex_ + 1) %
          this.searchSuggestions_.length;
    } else if (e.key === 'ArrowUp') {
      e.preventDefault();
      // Highlight the previous suggestion. If unselected (-1) or already at
      // the top (0), wraps around to the last item.
      this.highlightedSuggestionIndex_ = this.highlightedSuggestionIndex_ <= 0 ?
          this.searchSuggestions_.length - 1 :
          this.highlightedSuggestionIndex_ - 1;
    } else if (e.key === 'Enter' || e.key === 'Tab') {
      const selected =
          this.searchSuggestions_[this.highlightedSuggestionIndex_];
      if (selected) {
        e.preventDefault();
        this.applySuggestion_(selected);
      } else if (e.key === 'Enter') {
        this.closeSuggestions_();
      }
    } else if (e.key === 'Escape') {
      e.preventDefault();
      this.closeSuggestions_();
    }
  }

  private async applySuggestion_(suggestion: SearchSuggestion) {
    this.setSearchQuery_(suggestion.query);
    if (suggestion.query.trim().endsWith(':')) {
      this.updateSuggestions_(suggestion.query);
    } else {
      this.closeSuggestions_();
    }

    await this.updateComplete;
    this.searchField_?.getSearchInput().focus();
  }

  protected onSuggestionMousedown_(e: MouseEvent) {
    e.preventDefault();
    const target = e.currentTarget as HTMLElement;
    const index = Number(target.dataset['index']);
    const suggestion = this.searchSuggestions_[index];
    if (suggestion) {
      this.applySuggestion_(suggestion);
    }
  }

  private setSearchQuery_(newQuery: string) {
    this.searchQuery = newQuery;
    this.searchField_?.setValue(newQuery, /*noEvent=*/ true);
    this.selectedIds = new Set();
    this.currentPage_ = 0;
  }

  protected async onCopyClick_() {
    const textToCopy = this.getSelectedEntriesAsMarkdown_();
    try {
      await navigator.clipboard.writeText(textToCopy);
    } catch (err) {
      console.error('Failed to copy: ', err);
    }
  }

  protected onDownloadSelectedEntriesClick_() {
    downloadFile(
        'memory_banks_entries.md', this.getSelectedEntriesAsMarkdown_());
  }

  protected onUploadClick_() {
    this.$.fileInput.value = '';
    this.$.fileInput.click();
  }

  protected async onFileUploadChange_(e: Event) {
    const input = e.target as HTMLInputElement;
    if (!input.files || input.files.length === 0) {
      return;
    }
    const entriesToUpload: MemoryBankEntry[] = [];
    for (const file of Array.from(input.files)) {
      const text = await file.text();
      entriesToUpload.push(...this.parseEntriesFromMarkdown_(text));
    }
    input.value = '';
    if (entriesToUpload.length === 0) {
      return;
    }
    // TODO(crbug.com/567261012): Notify the user in the UI when one or more
    // uploaded entries fail to save.
    const {success} =
        await browserProxyFactory.getInstance().handler.uploadMemoryBankEntries(
            entriesToUpload);
    if (success) {
      await this.fetchEntries();
    }
  }

  protected onDownloadGeminiResponseClick_() {
    downloadFile('gemini_response.md', this.geminiResponse_);
  }

  protected async onDeleteClick_() {
    await this.deleteEntries_(Array.from(this.selectedIds));
  }

  private async deleteEntries_(ids: bigint[]) {
    await browserProxyFactory.getInstance().handler.deleteMemoryBankEntries(
        ids);
    const updated = new Set(this.selectedIds);
    for (const id of ids) {
      updated.delete(id);
    }
    this.selectedIds = updated;
  }

  protected onOpenChatClick_() {
    this.activeFilterMenu_ = null;
    this.showingChat_ = true;
  }

  protected async onChatBackClick_() {
    this.showingChat_ = false;
    await this.updateComplete;
    if (this.searchQuery) {
      this.searchField_?.setValue(this.searchQuery, /*noEvent=*/ true);
    }
    this.shadowRoot?.querySelector<CrButtonElement>('#chat-button')?.focus();
  }

  protected onAskGeminiClick_() {
    this.showGeminiPanel_ = !this.showGeminiPanel_;
  }

  protected onClosePanelClick_() {
    this.showGeminiPanel_ = false;
    this.geminiResponse_ = '';
  }

  protected onCloseResponseClick_() {
    this.geminiResponse_ = '';
  }

  protected async onQuickOptionClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    const action = target.dataset['option'];
    if (!action || this.selectedIds.size === 0 || this.isAskingGemini_) {
      return;
    }
    this.isAskingGemini_ = true;
    this.geminiResponse_ = '';
    const memoryBankEntryIds = Array.from(this.selectedIds);
    try {
      const {response} =
          await browserProxyFactory.getInstance().handler.askGeminiWithContext(
              action, memoryBankEntryIds, /*save_to_history=*/ false);
      this.geminiResponse_ = response ? response.content : '';
    } catch (err) {
      console.error('Failed to ask Gemini:', err);
      this.geminiResponse_ = 'Error generating response from Gemini.';
    } finally {
      this.isAskingGemini_ = false;
    }
  }

  private convertDateToMojoTime_(date: Date): {internalValue: bigint} {
    if (isNaN(date.getTime())) {
      return {internalValue: 0n};
    }
    return {
      internalValue: BigInt(date.getTime()) * 1000n + 11644473600000000n,
    };
  }

  private parseEntriesFromMarkdown_(text: string): MemoryBankEntry[] {
    const normalized = text.replace(/\r\n/g, '\n').trim();
    if (!normalized) {
      return [];
    }

    const blocks = normalized.split(/\n+---\n+(?=\s*##\s*\[)/);
    const entries: MemoryBankEntry[] = [];
    const fieldHeaderRegex = new RegExp(
        '^-\\s*\\*\\*(Title|URL|Collection|Tags|Saved Date|Note|Content):' +
            '\\*\\*(?:\\s*(.*))?$',
        'i');

    for (const block of blocks) {
      const lines = block.trim().split('\n');
      if (lines.length === 0) {
        continue;
      }

      const header = lines[0]!.trim().toLowerCase();
      let type: EntryType;
      if (header.includes('[saved text selection]') ||
          header.includes('[saved text]')) {
        type = EntryType.kTextSelection;
      } else if (header.includes('[saved tab]')) {
        type = EntryType.kTab;
      } else {
        continue;
      }

      let timestamp = {internalValue: 0n};
      let tabTitle = '';
      let url = '';
      let collection: string|null = null;
      let tags: string[] = [];

      let currentField: string|null = null;
      const noteLines: string[] = [];
      const contentLines: string[] = [];

      for (let i = 1; i < lines.length; i++) {
        const line = lines[i]!;
        const match = line.match(fieldHeaderRegex);
        if (match) {
          const field = match[1]!.toLowerCase();
          const value = (match[2] || '').trim();
          currentField = field;
          switch (field) {
            case 'title':
              tabTitle = value;
              break;
            case 'url':
              url = value;
              break;
            case 'collection':
              collection = value || null;
              break;
            case 'tags':
              tags = value.split(',').map(t => t.trim()).filter(Boolean);
              break;
            case 'saved date': {
              const parsedDate = new Date(value);
              if (!isNaN(parsedDate.getTime())) {
                timestamp = this.convertDateToMojoTime_(parsedDate);
              }
              break;
            }
            case 'note':
              if (value) {
                noteLines.push(value.replace(/^(?:\s*>\s?)+/, ''));
              }
              break;
            case 'content':
              if (value) {
                contentLines.push(value.replace(/^(?:\s*>\s?)+/, ''));
              }
              break;
            default:
              break;
          }
        } else if (currentField === 'note') {
          noteLines.push(line.replace(/^(?:\s*>\s?)+/, ''));
        } else if (currentField === 'content') {
          contentLines.push(line.replace(/^(?:\s*>\s?)+/, ''));
        }
      }

      // URL sanitization: must be valid HTTP or HTTPS URL to be uploaded.
      if (!url) {
        continue;
      }
      try {
        const parsed = new URL(url);
        if (!['http:', 'https:'].includes(parsed.protocol)) {
          continue;
        }
      } catch {
        continue;
      }

      const uniqueTags = Array.from(new Set(tags));
      const note: string|null = noteLines.join('\n').trim() || null;
      const selectedText: string|null = contentLines.join('\n').trim() || null;

      entries.push({
        // Set `id` to 0 so the storage backend treats the uploaded entry as a
        // new entry (generating a fresh ID and enforcing capacity limits)
        // rather than overwriting an existing entry.
        id: 0n,
        type,
        timestamp,
        url,
        tabTitle,
        selectedText,
        imageUrl: null,
        tags: uniqueTags,
        note,
        collection,
      });
    }

    return entries;
  }

  private getSelectedEntriesAsMarkdown_(): string {
    const selected =
        this.entries.filter(entry => this.selectedIds.has(entry.id));
    return formatEntriesAsMarkdown(selected);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'memory-banks': MemoryBanksElement;
  }
}

customElements.define(MemoryBanksElement.is, MemoryBanksElement);
