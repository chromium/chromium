// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/memory_banks/memory_banks.js';

import {browserProxyFactory, EntryType, PageHandlerRemote} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {MemoryBankEntry, PageRemote} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {MemoryBanksElement} from 'chrome://context-hub/memory_banks/memory_banks.js';
import {EXACT_MATCH_TOOLTIP, getSemanticSearchText, mergeSearchResults, MIN_SEMANTIC_SEARCH_LENGTH, parseSearchQuery, SEMANTIC_MATCH_TOOLTIP} from 'chrome://context-hub/memory_banks/memory_banks_search.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrSearchFieldElement} from 'chrome://resources/cr_elements/cr_search_field/cr_search_field.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createEntry(
    id: number, overrides: Partial<MemoryBankEntry> = {}): MemoryBankEntry {
  return {
    id: BigInt(id),
    type: EntryType.kTab,
    timestamp: {internalValue: 0n},
    url: `https://example.com/${id}`,
    tabTitle: `Entry ${id}`,
    selectedText: null,
    imageUrl: null,
    tags: [],
    note: null,
    collection: null,
    ...overrides,
  };
}

suite('MemoryBanksSearch', () => {
  test(
      'parseSearchQuery handles quoted qualifiers and trailing incomplete ' +
          'prefixes',
      () => {
        const quoted = parseSearchQuery('"tag:recipes"');
        assertDeepEquals([], quoted.tag);
        assertDeepEquals(['tag:recipes'], quoted.freeform);
        assertFalse(Boolean(quoted.hasIncompleteQualifier));
        assertEquals('tag:recipes', getSemanticSearchText(quoted));

        const trailing = parseSearchQuery('dinner tag:');
        assertDeepEquals([], trailing.tag);
        assertDeepEquals(['dinner'], trailing.freeform);
        assertTrue(Boolean(trailing.hasIncompleteQualifier));
        assertEquals('', getSemanticSearchText(trailing));
      });

  test(
      'getSemanticSearchText requires minimum length and normalizes ' +
          'freeform text',
      () => {
        assertEquals(3, MIN_SEMANTIC_SEARCH_LENGTH);
        assertEquals('', getSemanticSearchText(parseSearchQuery('')));
        assertEquals('', getSemanticSearchText(parseSearchQuery('   ')));
        assertEquals('', getSemanticSearchText(parseSearchQuery('a')));
        assertEquals('', getSemanticSearchText(parseSearchQuery('ab')));
        assertEquals('', getSemanticSearchText(parseSearchQuery('#ab')));

        assertEquals('cat', getSemanticSearchText(parseSearchQuery('cat')));
        assertEquals(
            'pasta sauce',
            getSemanticSearchText(parseSearchQuery('  pasta   sauce  ')));
        assertEquals(
            'recipes', getSemanticSearchText(parseSearchQuery('#recipes')));
      });

  test(
      'getSemanticSearchText suppresses recognized qualifiers and incomplete ' +
          'prefixes',
      () => {
        const completeQualifiers = [
          'tag:recipes',
          'collection:Work',
          'collection:"My Project"',
          'type:tab',
          'title:Wikipedia',
          'url:github.com',
          'note:todo',
          'text:summary',
        ];
        for (const q of completeQualifiers) {
          assertEquals('', getSemanticSearchText(parseSearchQuery(q)), q);
          assertEquals(
              '', getSemanticSearchText(parseSearchQuery(`dinner ${q}`)),
              `dinner ${q}`);
        }

        const incompletePrefixes = [
          'tag:',
          'TAG:',
          'tag:""',
          'collection:',
          'type:',
          'title:',
          'url:',
          'note:',
          'text:',
        ];
        for (const prefix of incompletePrefixes) {
          const standalone = parseSearchQuery(prefix);
          assertTrue(Boolean(standalone.hasIncompleteQualifier), prefix);
          assertDeepEquals([], standalone.freeform, prefix);
          assertEquals('', getSemanticSearchText(standalone), prefix);
        }
      });

  test(
      'mergeSearchResults orders keyword matches first and deduplicates ' +
          'semantic matches',
      () => {
        const entry1 = createEntry(1, {tabTitle: 'Trattoria Roma'});
        const entry2 = createEntry(2, {tabTitle: 'Fresh Pasta Recipe'});
        const entry3 = createEntry(3, {tabTitle: 'Italian Cooking Guide'});
        const entry4 = createEntry(4, {note: 'Buy pasta flour'});
        const entries = [entry1, entry2, entry3, entry4];

        // `entry2` and `entry4` match by keyword; semantic search returns
        // `3n` before `1n`, overlaps on `2n`, and repeats `3n`.
        const result = mergeSearchResults(
            entries, parseSearchQuery('pasta'), [3n, 2n, 3n, 1n]);

        assertDeepEquals(
            [2n, 4n, 3n, 1n], result.entries.map(entry => entry.id));
        assertDeepEquals([2n, 4n], Array.from(result.keywordMatchIds));
        assertDeepEquals([3n, 2n, 1n], Array.from(result.semanticMatchIds));
      });

  test('mergeSearchResults ignores semantic IDs missing from entries', () => {
    const entry1 = createEntry(1, {tabTitle: 'Noodle Broth Notes'});
    const entry2 = createEntry(2, {tabTitle: 'Pasta Carbonara'});
    const entries = [entry1, entry2];

    const result =
        mergeSearchResults(entries, parseSearchQuery('pasta'), [999n, 1n, 42n]);

    assertDeepEquals([2n, 1n], result.entries.map(entry => entry.id));
    assertDeepEquals([2n], Array.from(result.keywordMatchIds));
    assertDeepEquals([1n], Array.from(result.semanticMatchIds));
  });
});

suite('MemoryBanks', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let remote: PageRemote;
  let view: MemoryBanksElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(PageHandlerRemote);
    handler.setResultFor(
        'searchMemoryBankEntries', Promise.resolve({entries: []}));
    handler.setResultFor(
        'getMemoryBankChatHistory', Promise.resolve({history: []}));
    const proxy = browserProxyFactory.createForTest(handler);
    remote = proxy.remote;
    browserProxyFactory.setInstance(proxy.instance);
  });

  async function createView(entries: MemoryBankEntry[]) {
    handler.setResultFor('getAllMemoryBankEntries', Promise.resolve({entries}));
    view = document.createElement('memory-banks');
    document.body.appendChild(view);
    await microtasksFinished();
  }

  function query<T extends HTMLElement = HTMLElement>(selector: string): T|
      null {
    return view.shadowRoot.querySelector<T>(selector);
  }

  function queryAll<T extends HTMLElement = HTMLElement>(selector: string):
      T[] {
    return Array.from(view.shadowRoot.querySelectorAll<T>(selector));
  }

  async function setSearch(value: string) {
    const searchField = query<CrSearchFieldElement>('#search-field')!;
    searchField.setValue(value);
    await microtasksFinished();
  }

  function getTableTitles(): string[] {
    return queryAll('.memories-table tbody .table-title-link')
        .map(el => el.textContent.trim());
  }

  function getTableRowBadges(): string[][] {
    return queryAll('.memories-table tbody tr').map(row => {
      return Array.from(row.querySelectorAll<HTMLElement>('.match-badge'))
          .map(badge => badge.textContent.trim());
    });
  }

  function isSpinnerVisible(): boolean {
    return Boolean(query('.semantic-search-spinner'));
  }

  test(
      'merges keyword and semantic results with match badges in table and ' +
          'card views',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Pasta Carbonara'});
        const entry2 = createEntry(2, {tabTitle: 'Roman Dinner Spots'});
        const entry3 = createEntry(3, {tabTitle: 'Homemade Pasta Dough'});
        const resolver = new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.setResultFor('searchMemoryBankEntries', resolver.promise);

        await createView([entry1, entry2, entry3]);
        await setSearch('pasta');

        assertDeepEquals(['pasta'], handler.getArgs('searchMemoryBankEntries'));
        assertTrue(isSpinnerVisible());
        assertEquals(
            'Searching by meaning...',
            query('.semantic-search-status')!.textContent.trim());
        // Exact keyword matches render immediately while semantic search runs.
        assertDeepEquals(
            ['Pasta Carbonara', 'Homemade Pasta Dough'], getTableTitles());
        assertDeepEquals([['Exact'], ['Exact']], getTableRowBadges());

        resolver.resolve({entries: [entry2, entry3]});
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertEquals('', query('.semantic-search-status')!.textContent.trim());
        assertDeepEquals(
            [
              'Pasta Carbonara',
              'Homemade Pasta Dough',
              'Roman Dinner Spots',
            ],
            getTableTitles());
        assertDeepEquals(
            [['Exact'], ['Exact', 'Semantic'], ['Semantic']],
            getTableRowBadges());

        const exactBadge = query('.exact-match-badge')!;
        const semanticBadge = query('.semantic-match-badge')!;
        assertEquals(EXACT_MATCH_TOOLTIP, exactBadge.title);
        assertEquals(SEMANTIC_MATCH_TOOLTIP, semanticBadge.title);

        // Clearing search restores view toggle; switch to card view and verify
        // card match badges as well.
        await setSearch('');
        const viewButtons = queryAll<HTMLButtonElement>('.view-toggle-btn');
        viewButtons[1]!.click();
        await microtasksFinished();

        handler.setResultFor(
            'searchMemoryBankEntries',
            Promise.resolve({entries: [entry2, entry3]}));
        await setSearch('pasta');

        const cardTitles = queryAll('.grid .card .card-title')
                               .map(el => el.textContent.trim());
        assertDeepEquals(
            [
              'Pasta Carbonara',
              'Homemade Pasta Dough',
              'Roman Dinner Spots',
            ],
            cardTitles);
        const cardBadges = queryAll('.grid .card').map(card => {
          return Array
              .from(card.querySelectorAll<HTMLElement>(
                  '.card-match-badges .match-badge'))
              .map(badge => badge.textContent.trim());
        });
        assertDeepEquals(
            [['Exact'], ['Exact', 'Semantic'], ['Semantic']], cardBadges);
      });

  test(
      'hides empty-results message while semantic search is pending',
      async () => {
        const resolver = new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.setResultFor('searchMemoryBankEntries', resolver.promise);
        await createView([createEntry(1, {tabTitle: 'Pasta Carbonara'})]);

        await setSearch('ramen');
        assertTrue(isSpinnerVisible());
        assertFalse(queryAll('p').some(
            p => p.textContent.trim() === 'No results found.'));

        resolver.resolve({entries: []});
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertTrue(queryAll('p').some(
            p => p.textContent.trim() === 'No results found.'));
      });

  test(
      'handles semantic search rejection for active, superseded, and ' +
          'canceled requests',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Pasta Carbonara'});
        const entry2 = createEntry(2, {tabTitle: 'Tokyo Ramen Shop'});
        const resolvers =
            new Map<string, PromiseResolver<{entries: MemoryBankEntry[]}>>();
        handler.setResultMapperFor(
            'searchMemoryBankEntries', (text: string) => {
              if (!text) {
                return Promise.reject(new Error('cancel pipe closed'));
              }
              const resolver =
                  new PromiseResolver<{entries: MemoryBankEntry[]}>();
              resolvers.set(text, resolver);
              return resolver.promise;
            });

        await createView([entry1, entry2]);

        // 1. Active request rejection clears spinner and shows empty state when
        // there are no keyword matches.
        await setSearch('sushi');
        assertTrue(isSpinnerVisible());
        resolvers.get('sushi')!.reject(new Error('search failed'));
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertTrue(queryAll('p').some(
            p => p.textContent.trim() === 'No results found.'));

        // 2. Active request rejection preserves keyword matches.
        await setSearch('pasta');
        assertTrue(isSpinnerVisible());
        resolvers.get('pasta')!.reject(new Error('search failed'));
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(['Pasta Carbonara'], getTableTitles());
        assertDeepEquals([['Exact']], getTableRowBadges());

        // 3. Rejection of a superseded request does not clear the spinner or
        // affect the newer in-flight search.
        await setSearch('broth');
        await setSearch('noodles');
        assertTrue(isSpinnerVisible());

        resolvers.get('broth')!.reject(new Error('stale failure'));
        await microtasksFinished();
        assertTrue(isSpinnerVisible());

        resolvers.get('noodles')!.resolve({entries: [entry2]});
        await microtasksFinished();
        assertFalse(isSpinnerVisible());
        assertDeepEquals(['Tokyo Ramen Shop'], getTableTitles());
        assertDeepEquals([['Semantic']], getTableRowBadges());

        // 4. Rejections from both a canceled request and the cancellation RPC
        // (`searchMemoryBankEntries('')`) are swallowed cleanly.
        await setSearch('dinner');
        const canceledResolver = resolvers.get('dinner')!;
        await setSearch('');
        canceledResolver.reject(new Error('canceled failure'));
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(
            ['Pasta Carbonara', 'Tokyo Ramen Shop'], getTableTitles());
      });

  test(
      'skips semantic search when entries are empty or element is disconnected',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Roman Dinner Spots'});

        // 1. Disconnected element does not dispatch semantic search IPCs.
        const detachedView = document.createElement('memory-banks');
        detachedView.entries = [entry1];
        detachedView.searchQuery = 'pasta';
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('searchMemoryBankEntries'));

        // 2. Connected element with zero entries does not dispatch semantic
        // search IPCs, then starts searching once entries arrive.
        await createView([]);
        view.searchQuery = 'pasta';
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('searchMemoryBankEntries'));
        assertFalse(isSpinnerVisible());

        const searchResolver =
            new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.setResultFor('searchMemoryBankEntries', searchResolver.promise);
        view.entries = [entry1];
        await microtasksFinished();
        assertDeepEquals(['pasta'], handler.getArgs('searchMemoryBankEntries'));
        assertTrue(isSpinnerVisible());

        // 3. Disconnecting cancels the active search, and a pending
        // `fetchEntries()` resolving after `disconnectedCallback()` (along with
        // queued or post-disconnect mutations) does not re-run semantic search.
        const uploadResolver = new PromiseResolver<{success: boolean}>();
        const fetchResolver =
            new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.resetResolver('getAllMemoryBankEntries');
        handler.setResultFor('uploadMemoryBankEntries', uploadResolver.promise);
        handler.setResultFor('getAllMemoryBankEntries', fetchResolver.promise);

        const dt = new DataTransfer();
        dt.items.add(new File(
            ['## [Saved Tab]\n- **Title:** T\n- **URL:** https://example.com'],
            'memories.md', {type: 'text/markdown'}));
        view.$.fileInput.files = dt.files;
        view.$.fileInput.dispatchEvent(new Event('change'));
        await handler.whenCalled('uploadMemoryBankEntries');
        uploadResolver.resolve({success: true});
        await handler.whenCalled('getAllMemoryBankEntries');

        view.searchQuery = 'ramen';
        view.remove();
        fetchResolver.resolve({entries: [entry1, createEntry(2)]});
        await microtasksFinished();

        assertDeepEquals([entry1], view.entries);
        assertDeepEquals(
            ['pasta', ''], handler.getArgs('searchMemoryBankEntries'));
      });

  test(
      'cancels semantic search when entries become empty alone or with ' +
          'searchQuery',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Pasta Carbonara'});
        const entry2 = createEntry(2, {tabTitle: 'Roman Dinner Spots'});
        const resolvers =
            new Map<string, PromiseResolver<{entries: MemoryBankEntry[]}>>();
        const installSearchMapper = () => {
          handler.resetResolver('searchMemoryBankEntries');
          handler.setResultMapperFor(
              'searchMemoryBankEntries', (text: string) => {
                if (!text) {
                  return Promise.resolve({entries: []});
                }
                const resolver =
                    new PromiseResolver<{entries: MemoryBankEntry[]}>();
                resolvers.set(text, resolver);
                return resolver.promise;
              });
        };
        installSearchMapper();

        await createView([entry1]);

        // 1. Deleting the last entry (`entries.length === 0`) while a search is
        // in flight cancels the search.
        await setSearch('pasta');
        assertTrue(isSpinnerVisible());
        remote.onMemoryBankEntriesDeleted([1n]);
        await remote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(
            ['pasta', ''], handler.getArgs('searchMemoryBankEntries'));

        // 2. Changing `searchQuery` to a new term while `entries` becomes empty
        // cancels the in-flight search instead of starting a new one.
        installSearchMapper();
        view.entries = [entry1];
        view.searchQuery = 'pasta';
        await microtasksFinished();
        assertTrue(isSpinnerVisible());

        view.entries = [];
        view.searchQuery = 'ramen';
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(
            ['pasta', ''], handler.getArgs('searchMemoryBankEntries'));

        // 3. Changing `searchQuery` to an equivalent normalized term while
        // `entries` becomes empty still cancels the in-flight search and clears
        // stale semantic results.
        installSearchMapper();
        view.entries = [entry1, entry2];
        view.searchQuery = 'pasta';
        await microtasksFinished();
        assertDeepEquals(['pasta'], handler.getArgs('searchMemoryBankEntries'));
        assertTrue(isSpinnerVisible());

        view.entries = [];
        view.searchQuery = '  pasta  ';
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(
            ['pasta', ''], handler.getArgs('searchMemoryBankEntries'));

        // 4. Updating both `entries` (non-empty) and `searchQuery` (new term)
        // together dispatches only a single semantic search IPC.
        handler.resetResolver('searchMemoryBankEntries');
        handler.setResultFor(
            'searchMemoryBankEntries', Promise.resolve({entries: [entry2]}));
        view.entries = [entry1, entry2];
        view.searchQuery = 'noodles';
        await microtasksFinished();

        assertDeepEquals(
            ['noodles'], handler.getArgs('searchMemoryBankEntries'));
      });

  test(
      'refreshes semantic search on deletions without IPC churn on ' +
          'additions, edits, or batch uploads',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Pasta Carbonara'});
        const entry2 = createEntry(2, {tabTitle: 'Roman Dinner Spots'});
        const entry3 = createEntry(3, {tabTitle: 'Osteria Menu'});
        const entry4 = createEntry(4, {tabTitle: 'Trattoria Guide'});

        handler.setResultFor(
            'searchMemoryBankEntries',
            Promise.resolve({entries: [entry2, entry3]}));
        await createView([entry1, entry2, entry3, entry4]);
        await setSearch('pasta');
        assertDeepEquals(
            ['Pasta Carbonara', 'Roman Dinner Spots', 'Osteria Menu'],
            getTableTitles());

        handler.resetResolver('searchMemoryBankEntries');
        handler.setResultFor(
            'searchMemoryBankEntries', Promise.resolve({entries: []}));

        // 1. Single entry addition and annotation update do not re-run semantic
        // search, since passive embeddings have not completed yet.
        const entry5 = createEntry(5, {tabTitle: 'Saved Article'});
        remote.onMemoryBankEntryAdded(entry5);
        remote.onMemoryBankEntryUpdated(
            3n, {collection: 'Dining', note: 'Try cacio e pepe', tags: []});
        await remote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(0, handler.getCallCount('searchMemoryBankEntries'));

        // 2. Batch upload firing N `onMemoryBankEntryAdded` notifications plus
        // `fetchEntries()` (N+1 `entries` updates) dispatches zero semantic
        // search IPCs.
        const uploaded = [
          createEntry(6, {tabTitle: 'Upload 1', url: 'https://example.com/u1'}),
          createEntry(7, {tabTitle: 'Upload 2', url: 'https://example.com/u2'}),
          createEntry(8, {tabTitle: 'Upload 3', url: 'https://example.com/u3'}),
        ];
        const uploadResolver = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('getAllMemoryBankEntries');
        handler.setResultFor('uploadMemoryBankEntries', uploadResolver.promise);
        handler.setResultFor('getAllMemoryBankEntries', Promise.resolve({
          entries: [
            ...uploaded,
            entry5,
            entry1,
            entry2,
            entry3,
            entry4,
          ],
        }));

        const markdown = uploaded
                             .map(e => {
                               return '## [Saved Tab]\n' +
                                   `- **Title:** ${e.tabTitle}\n` +
                                   `- **URL:** ${e.url}`;
                             })
                             .join('\n\n---\n\n');
        const dt = new DataTransfer();
        dt.items.add(
            new File([markdown], 'memories.md', {type: 'text/markdown'}));
        view.$.fileInput.files = dt.files;
        view.$.fileInput.dispatchEvent(new Event('change'));
        await handler.whenCalled('uploadMemoryBankEntries');

        for (const item of uploaded) {
          remote.onMemoryBankEntryAdded(item);
        }
        await remote.$.flushForTesting();
        uploadResolver.resolve({success: true});
        await handler.whenCalled('getAllMemoryBankEntries');
        await microtasksFinished();

        assertEquals(0, handler.getCallCount('searchMemoryBankEntries'));

        // 3. Deleting an entry refreshes semantic search without clearing
        // remaining semantic matches while waiting.
        const refreshResolver =
            new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.setResultFor(
            'searchMemoryBankEntries', refreshResolver.promise);

        remote.onMemoryBankEntriesDeleted([2n]);
        await remote.$.flushForTesting();
        await microtasksFinished();

        assertDeepEquals(['pasta'], handler.getArgs('searchMemoryBankEntries'));
        assertTrue(isSpinnerVisible());
        assertDeepEquals(['Pasta Carbonara', 'Osteria Menu'], getTableTitles());
        assertDeepEquals([['Exact'], ['Semantic']], getTableRowBadges());

        refreshResolver.resolve({entries: [entry3, entry4]});
        await microtasksFinished();

        assertFalse(isSpinnerVisible());
        assertDeepEquals(
            ['Pasta Carbonara', 'Osteria Menu', 'Trattoria Guide'],
            getTableTitles());
        assertDeepEquals(
            [['Exact'], ['Semantic'], ['Semantic']], getTableRowBadges());
      });

  test(
      'suppresses semantic search while chat view is open and resumes on back',
      async () => {
        const entry1 = createEntry(1, {tabTitle: 'Pasta Carbonara'});
        const entry2 = createEntry(2, {tabTitle: 'Roman Dinner Spots'});
        const entry3 = createEntry(3, {tabTitle: 'Tokyo Ramen Shop'});
        const initialResolver =
            new PromiseResolver<{entries: MemoryBankEntry[]}>();
        handler.setResultFor(
            'searchMemoryBankEntries', initialResolver.promise);

        await createView([entry1, entry2, entry3]);
        await setSearch('pasta');
        assertTrue(isSpinnerVisible());
        assertDeepEquals(['pasta'], handler.getArgs('searchMemoryBankEntries'));

        // Opening chat cancels the in-flight semantic search.
        handler.setResultFor(
            'searchMemoryBankEntries', Promise.resolve({entries: []}));
        query<CrButtonElement>('#chat-button')!.click();
        await microtasksFinished();
        assertDeepEquals(
            ['pasta', ''], handler.getArgs('searchMemoryBankEntries'));

        // Mutations to `entries` or `searchQuery` while `showingChat_` is true
        // do not trigger semantic search IPCs.
        handler.resetResolver('searchMemoryBankEntries');
        handler.setResultFor(
            'searchMemoryBankEntries', Promise.resolve({entries: [entry3]}));
        remote.onMemoryBankEntriesDeleted([2n]);
        await remote.$.flushForTesting();
        view.searchQuery = 'noodles';
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('searchMemoryBankEntries'));

        // Navigating back from chat resumes semantic search for the active
        // query.
        query('#memory-bank-chat')!.dispatchEvent(
            new CustomEvent('back-click'));
        await microtasksFinished();
        assertDeepEquals(
            ['noodles'], handler.getArgs('searchMemoryBankEntries'));
        assertDeepEquals(['Tokyo Ramen Shop'], getTableTitles());
      });
});
