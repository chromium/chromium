// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/project_resume/project_resume.js';

import {browserProxyFactory, PageHandlerRemote, ProjectCardKind, ProjectCardStatus, ProjectPendingActionType} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {ProjectCard, ProjectResumeResult} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {ProjectResumeElement} from 'chrome://context-hub/project_resume/project_resume.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createSampleCards(): ProjectCard[] {
  return [
    {
      cardId: 'proj_lower',
      title: 'Secondary Project',
      summary: 'Lower score project to verify descending sort.',
      kind: ProjectCardKind.kUnspecified,
      status: ProjectCardStatus.kUnspecified,
      score: 0.45,
      userFocus: '',
      pendingActions: [],
      highlights: [],
      resources: [],
      sourceReferences: [
        {
          gmail: {
            messageUrl: 'https://mail.google.com/mail/u/0/#inbox/99',
            subject: 'Fallback source thread',
          },
        },
      ],
      lastActivityDate: null,
    },
    {
      cardId: 'proj_launch',
      title: 'Project Resume Launch',
      summary: 'Proto review in progress and Chrome UI drafted.',
      kind: ProjectCardKind.kProject,
      status: ProjectCardStatus.kActive,
      score: 0.94,
      userFocus: 'You own the backend orchestration and WebUI.',
      pendingActions: [
        {
          text: 'Reply to Alex on proto review',
          type: ProjectPendingActionType.kReply,
          sourceReferences: [
            {
              gmail: {
                messageUrl: 'https://mail.google.com/mail/u/0/#inbox/1',
                subject: 'Re: Project Resume protos',
              },
            },
          ],
        },
      ],
      highlights: [
        {
          text: 'Design sync completed on Tuesday',
          sourceReferences: [
            {
              chromeHistoryEntry: {
                url: 'https://example.com/project-resume-sync',
                title: 'Project Resume Sync',
                visitTimestamp: {internalValue: 0n},
              },
            },
          ],
        },
      ],
      resources: [
        {
          reason: 'latest PRD',
          sourceReference: {
            drive: {
              url: 'https://docs.google.com/document/d/3',
              name: 'Project Resume PRD',
            },
          },
        },
      ],
      sourceReferences: [
        {
          gmail: {
            messageUrl: 'https://mail.google.com/mail/u/0/#inbox/1',
            subject: 'Should stay hidden when resources are present',
          },
        },
      ],
      lastActivityDate: {year: 2026, month: 11, day: 19},
    },
    {
      cardId: 'area_oncall',
      title: 'CMS Reliability & Oncall',
      summary: 'Weekly triage of latency alerts.',
      kind: ProjectCardKind.kArea,
      status: ProjectCardStatus.kWaiting,
      score: 0.72,
      userFocus: 'Primary rotation owner.',
      pendingActions: [],
      highlights: [],
      resources: [],
      sourceReferences: [],
      lastActivityDate: {year: 2026, month: 11, day: 17},
    },
  ];
}

suite('ContextHubProjectResume', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let element: ProjectResumeElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({kProjectResume: true});
    handler = TestMock.fromClass(PageHandlerRemote);
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test(
      'shows loading state then renders sorted projects, areas, links, and ' +
          'fallback sources',
      async () => {
        const resolver = new PromiseResolver<{result: ProjectResumeResult}>();
        handler.setResultFor('getProjectResume', resolver.promise);

        element = document.createElement('project-resume');
        document.body.appendChild(element);
        await microtasksFinished();

        assertEquals(1, handler.getCallCount('getProjectResume'));
        assertEquals(false, handler.getArgs('getProjectResume')[0]);
        assertTrue(!!element.shadowRoot.querySelector('#loadingState'));
        assertEquals(
            'true',
            element.shadowRoot.querySelector('#project-resume-view')!
                .getAttribute('aria-busy'));

        resolver.resolve({
          result: {
            cards: createSampleCards(),
            lastUpdatedTime: {internalValue: 13400000000000000n},
            hasError: false,
          },
        });
        await microtasksFinished();

        assertNull(element.shadowRoot.querySelector('#loadingState'));
        assertEquals(
            'false',
            element.shadowRoot.querySelector('#project-resume-view')!
                .getAttribute('aria-busy'));

        const projectsSection =
            element.shadowRoot.querySelector('#projectsSection');
        const areasSection = element.shadowRoot.querySelector('#areasSection');
        assertTrue(!!projectsSection);
        assertTrue(!!areasSection);

        const projectCards =
            projectsSection.querySelectorAll('project-resume-card');
        const areaCards = areasSection.querySelectorAll('project-resume-card');
        assertEquals(2, projectCards.length);
        assertEquals(1, areaCards.length);

        // Highest-score project card renders first with resources (no fallback
        // Sources section).
        const firstCardRoot = projectCards[0]!.shadowRoot;
        assertEquals(
            'Project Resume Launch',
            firstCardRoot.querySelector('.card-title')!.textContent.trim());
        assertEquals(
            'Active',
            firstCardRoot.querySelector('.status-badge')!.textContent.trim());
        assertTrue(firstCardRoot.textContent.includes(
            'You own the backend orchestration and WebUI.'));
        assertTrue(firstCardRoot.textContent.includes(
            'Reply to Alex on proto review'));
        assertTrue(firstCardRoot.textContent.includes(
            'Design sync completed on Tuesday'));

        const citationChips =
            firstCardRoot.querySelectorAll<HTMLAnchorElement>('.citation-chip');
        assertEquals(2, citationChips.length);
        assertEquals(
            'https://mail.google.com/mail/u/0/#inbox/1',
            citationChips[0]!.href);
        assertEquals('_blank', citationChips[0]!.target);
        assertEquals('noopener noreferrer', citationChips[0]!.rel);
        assertEquals(
            'https://example.com/project-resume-sync', citationChips[1]!.href);

        const resourceLinks =
            firstCardRoot.querySelectorAll<HTMLAnchorElement>('.resource-link');
        assertEquals(1, resourceLinks.length);
        assertEquals(
            'https://docs.google.com/document/d/3', resourceLinks[0]!.href);
        assertEquals('_blank', resourceLinks[0]!.target);
        assertEquals('noopener noreferrer', resourceLinks[0]!.rel);
        assertTrue(
            resourceLinks[0]!.textContent.includes('Project Resume PRD'));
        assertNull(firstCardRoot.querySelector('.sources-section'));

        // Second card has no resources, so card.sourceReferences renders as
        // fallback Sources, and kUnspecified status omits .status-badge.
        const secondCardRoot = projectCards[1]!.shadowRoot;
        assertEquals(
            'Secondary Project',
            secondCardRoot.querySelector('.card-title')!.textContent.trim());
        assertNull(secondCardRoot.querySelector('.status-badge'));
        assertNull(secondCardRoot.querySelector('.resume-section'));
        const fallbackSection =
            secondCardRoot.querySelector('.sources-section');
        assertTrue(!!fallbackSection);
        const fallbackChip =
            fallbackSection.querySelector<HTMLAnchorElement>('.citation-chip')!;
        assertEquals(
            'https://mail.google.com/mail/u/0/#inbox/99', fallbackChip.href);
      });

  test(
      'filters non-http(s) URLs, handles enum/date edge cases, and escapes ' +
          'HTML',
      async () => {
        const card: ProjectCard = {
          cardId: 'proj_security',
          title: '<img src=x onerror=alert(1)>',
          summary: '<b>Untrusted</b> summary',
          kind: ProjectCardKind.kProject,
          status: ProjectCardStatus.kWindingDown,
          score: 0.9,
          userFocus: '',
          pendingActions: [
            {
              text: 'Review bad links',
              type: ProjectPendingActionType.kReview,
              sourceReferences: [
                {
                  gmail: {
                    messageUrl: 'javascript:alert(1)',
                    subject: 'Bad JS URL',
                  },
                },
                {
                  drive: {
                    url: 'chrome://settings',
                    name: 'Bad Chrome URL',
                  },
                },
                {
                  photos: {
                    photosUrl: 'https://photos.google.com/photo/1',
                  },
                },
                {
                  searchQuery: {
                    query: '  project resume  ',
                    searchUrl: 'https://www.google.com/search?q=project+resume',
                    timestamp: {internalValue: 0n},
                  },
                },
              ],
            },
            {
              text: 'Generic ask',
              type: ProjectPendingActionType.kOther,
              sourceReferences: [],
            },
          ],
          highlights: [
            {
              text: 'Highlight with data URL',
              sourceReferences: [
                {
                  chromeHistoryEntry: {
                    url: 'data:text/html,<script>alert(1)</script>',
                    title: 'Data URL',
                    visitTimestamp: {internalValue: 0n},
                  },
                },
              ],
            },
          ],
          resources: [
            {
              reason: 'unsafe resource',
              sourceReference: {
                drive: {
                  url: 'file:///etc/passwd',
                  name: 'Secret',
                },
              },
            },
          ],
          sourceReferences: [
            {
              drive: {
                url: 'javascript:void(0)',
                name: 'Unsafe fallback',
              },
            },
            {
              drive: {
                url: 'https://docs.google.com/document/d/safe',
                name: '   ',
              },
            },
          ],
          // Rollover date (Feb 31) must be rejected and omitted.
          lastActivityDate: {year: 2026, month: 2, day: 31},
        };

        handler.setResultFor('getProjectResume', Promise.resolve({
          result: {
            cards: [card],
            // Out-of-range Mojo Time (base::Time::Max()) must not render
            // "Invalid Date".
            lastUpdatedTime: {internalValue: 9223372036854775807n},
            hasError: false,
          },
        }));

        element = document.createElement('project-resume');
        document.body.appendChild(element);
        await microtasksFinished();

        assertNull(element.shadowRoot.querySelector('.status-timestamp'));
        const cardRoot =
            element.shadowRoot.querySelector('project-resume-card')!.shadowRoot;
        assertNull(cardRoot.querySelector('img'));
        assertEquals(
            '<img src=x onerror=alert(1)>',
            cardRoot.querySelector('.card-title')!.textContent.trim());
        assertEquals(
            'Winding down',
            cardRoot.querySelector('.status-badge')!.textContent.trim());
        assertNull(cardRoot.querySelector('.activity-date'));

        const badges = Array.from(
            cardRoot.querySelectorAll('.action-type-badge'),
            el => el.textContent.trim());
        assertEquals('Review', badges[0]);
        assertEquals('Ask', badges[1]);

        // Only the 2 valid https citations under pendingActions + 1 valid
        // fallback source should survive.
        const links =
            Array.from(cardRoot.querySelectorAll<HTMLAnchorElement>('a'));
        assertEquals(3, links.length);
        assertEquals('https://photos.google.com/photo/1', links[0]!.href);
        assertEquals(
            'https://www.google.com/search?q=project+resume', links[1]!.href);
        assertEquals('https://docs.google.com/document/d/safe', links[2]!.href);
        assertEquals(
            'Drive',
            links[2]!.querySelector('.citation-title')!.textContent.trim());
      });

  test(
      'refresh button shows banner, deduplicates clicks, and keeps cached ' +
          'cards on error',
      async () => {
        handler.setResultFor('getProjectResume', Promise.resolve({
          result: {
            cards: createSampleCards(),
            lastUpdatedTime: {internalValue: 13400000000000000n},
            hasError: false,
          },
        }));

        element = document.createElement('project-resume');
        document.body.appendChild(element);
        await microtasksFinished();

        const refreshResolver =
            new PromiseResolver<{result: ProjectResumeResult}>();
        handler.setResultFor('getProjectResume', refreshResolver.promise);

        const refreshButton = element.shadowRoot.querySelector<CrButtonElement>(
            '#refreshButton')!;
        assertFalse(refreshButton.disabled);
        refreshButton.click();
        await microtasksFinished();

        assertTrue(refreshButton.disabled);
        assertTrue(!!element.shadowRoot.querySelector('#refreshingBanner'));
        // Second click while in flight is ignored.
        refreshButton.click();
        await microtasksFinished();

        assertEquals(2, handler.getCallCount('getProjectResume'));
        assertEquals(false, handler.getArgs('getProjectResume')[0]);
        assertEquals(true, handler.getArgs('getProjectResume')[1]);

        refreshResolver.reject(new Error('network error'));
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertNull(element.shadowRoot.querySelector('#refreshingBanner'));
        assertTrue(!!element.shadowRoot.querySelector('#errorBanner'));
        // Cached cards remain visible below the inline error banner.
        assertEquals(
            3,
            element.shadowRoot.querySelectorAll('project-resume-card').length);
      });

  test(
      'renders error state with valid icon when initial fetch fails',
      async () => {
        handler.setResultFor('getProjectResume', Promise.resolve({
          result: {
            cards: [],
            lastUpdatedTime: {internalValue: 0n},
            hasError: true,
          },
        }));

        element = document.createElement('project-resume');
        document.body.appendChild(element);
        await microtasksFinished();

        const errorState = element.shadowRoot.querySelector('#errorState');
        assertTrue(!!errorState);
        assertNull(element.shadowRoot.querySelector('#emptyState'));

        const errorIcon = errorState.querySelector('cr-icon')!;
        assertEquals('cr:error', errorIcon.getAttribute('icon'));
        assertTrue(!!errorIcon.shadowRoot.querySelector('svg'));
      });

  test('renders empty state when fetch succeeds with no cards', async () => {
    handler.setResultFor('getProjectResume', Promise.resolve({
      result: {
        cards: [],
        lastUpdatedTime: {internalValue: 13400000000000000n},
        hasError: false,
      },
    }));

    element = document.createElement('project-resume');
    document.body.appendChild(element);
    await microtasksFinished();

    assertTrue(!!element.shadowRoot.querySelector('#emptyState'));
    assertNull(element.shadowRoot.querySelector('#errorState'));

    element.shadowRoot.querySelector<CrButtonElement>(
                          '#emptyRefreshButton')!.click();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('getProjectResume'));
    assertEquals(true, handler.getArgs('getProjectResume')[1]);
  });

  test('does not invoke Mojo when feature flag is disabled', async () => {
    loadTimeData.overrideValues({kProjectResume: false});

    element = document.createElement('project-resume');
    document.body.appendChild(element);
    await microtasksFinished();

    assertEquals(0, handler.getCallCount('getProjectResume'));
    assertTrue(
        element.shadowRoot.querySelector<CrButtonElement>(
                              '#refreshButton')!.disabled);
  });

  test(
      'disconnect and reconnect while in flight ignores stale response',
      async () => {
        const firstResolver =
            new PromiseResolver<{result: ProjectResumeResult}>();
        handler.setResultFor('getProjectResume', firstResolver.promise);

        element = document.createElement('project-resume');
        document.body.appendChild(element);
        await microtasksFinished();
        assertEquals(1, handler.getCallCount('getProjectResume'));

        // Disconnect while first request is still pending, then reconnect with
        // a second pending request.
        element.remove();
        const secondResolver =
            new PromiseResolver<{result: ProjectResumeResult}>();
        handler.setResultFor('getProjectResume', secondResolver.promise);
        document.body.appendChild(element);
        await microtasksFinished();
        assertEquals(2, handler.getCallCount('getProjectResume'));

        // Stale first response must be ignored and must not clear loading.
        firstResolver.resolve({
          result: {
            cards: [{
              ...createSampleCards()[1]!,
              title: 'Stale Card',
            }],
            lastUpdatedTime: {internalValue: 13400000000000000n},
            hasError: false,
          },
        });
        await microtasksFinished();
        assertTrue(!!element.shadowRoot.querySelector('#loadingState'));
        assertEquals(
            0,
            element.shadowRoot.querySelectorAll('project-resume-card').length);

        // Fresh second response populates the view.
        secondResolver.resolve({
          result: {
            cards: [{
              ...createSampleCards()[1]!,
              title: 'Fresh Card',
            }],
            lastUpdatedTime: {internalValue: 13400000000000000n},
            hasError: false,
          },
        });
        await microtasksFinished();
        assertNull(element.shadowRoot.querySelector('#loadingState'));
        const cards =
            element.shadowRoot.querySelectorAll('project-resume-card');
        assertEquals(1, cards.length);
        assertEquals(
            'Fresh Card',
            cards[0]!.shadowRoot.querySelector(
                                    '.card-title')!.textContent.trim());
      });
});
