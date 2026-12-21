// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Realistic non-table interactive application fixture (project issue tracker
// dashboard) for benchmarking annotated page content (APC) extraction vs.
// in-renderer accessibility (AX) tree snapshot extraction.
//
// Exercises landmarks, headings, links, form controls (inputs, checkboxes,
// radios, selects), buttons, ARIA states (aria-pressed, aria-expanded,
// aria-current), ARIA descriptions (aria-description, aria-describedby), and
// ARIA relationships (aria-labelledby, aria-controls, aria-details) without
// relying on a single degenerate table.
//
// Requires extraction-benchmark.js and content_shell with
// --expose-internals-for-testing.

(function() {

const kCards = 250;

const kStatuses = ['Open', 'In Progress', 'In Review', 'Blocked', 'Done'];
const kPriorities = ['P0', 'P1', 'P2', 'P3'];
const kTeams =
    ['Accessibility', 'Blink Layout', 'DevTools', 'WebDriver', 'Perf'];
const kOwners = ['alice', 'blake', 'casey', 'devon', 'ellis', 'finley'];
const kVerbs = [
  'Optimize',
  'Audit',
  'Investigate',
  'Refactor',
  'Stabilize',
  'Benchmark',
  'Verify',
  'Document',
];
const kTargets = [
  'focus traversal',
  'ARIA relation caching',
  'snapshot serialization',
  'display lock lifecycle',
  'keyboard shortcuts',
  'form validation hints',
  'dialog focus trap',
  'landmark hierarchy',
];

function buildCardHtml(i) {
  const status = kStatuses[i % kStatuses.length];
  const priority = kPriorities[(i * 3) % kPriorities.length];
  const team = kTeams[(i * 5) % kTeams.length];
  const owner = kOwners[(i * 7) % kOwners.length];
  const verb = kVerbs[(i * 11) % kVerbs.length];
  const target = kTargets[(i * 13) % kTargets.length];
  const id = `TASK-${1000 + i}`;
  const titleId = `task-title-${i}`;
  const descId = `task-desc-${i}`;
  const detailsId = `task-details-${i}`;
  const checked = status === 'Done' ? ' checked' : '';
  const expanded = i % 10 === 0 ? 'true' : 'false';
  const pressed = i % 4 === 0 ? 'true' : 'false';

  return (
      `<article class="task-card" aria-labelledby="${titleId}" ` +
      `aria-describedby="${descId}">` +
      `<div class="task-card-header">` +
      `<label><input type="checkbox"${checked} ` +
      `aria-label="Select ${id}"> ` +
      `<span class="tag-chip">${id}</span></label>` +
      `<h3 id="${titleId}"><a href="#${id}">${verb} ${target} ` +
      `for ${team} (#${i + 1})</a></h3>` +
      `<span class="tag-chip">${priority}</span>` +
      `<span class="tag-chip">${status}</span>` +
      `</div>` +
      `<p id="${descId}">Assigned to ${owner} in ${team}. ` +
      `Tracks regression budget, serialization latency, and keyboard ` +
      `accessibility across desktop and mobile viewports.</p>` +
      `<div class="task-meta" id="${detailsId}">` +
      `<span>Component: ${team}</span>` +
      `<span>Owner: @${owner}</span>` +
      `<span>Comments: ${(i * 3) % 19}</span>` +
      `</div>` +
      `<div class="task-actions">` +
      `<button type="button" aria-pressed="${pressed}" ` +
      `aria-description="Toggle bookmark for ${id}">Star</button>` +
      `<button type="button" aria-expanded="${expanded}" ` +
      `aria-controls="${detailsId}" aria-details="${detailsId}">` +
      `Inspect details</button>` +
      `<button type="button" aria-label="Assign ${id} to me">` +
      `Assign</button>` +
      `</div>` +
      `</article>`);
}

function buildDashboardHtml() {
  let cards = '';
  for (let i = 0; i < kCards; ++i)
    cards += buildCardHtml(i);

  return (
      `<header class="app-header">` +
      `<a href="#home"><strong>Workspace Tracker</strong></a>` +
      `<nav class="app-nav" aria-label="Primary">` +
      `<a href="#issues" aria-current="page">Issues</a>` +
      `<a href="#boards">Boards</a>` +
      `<a href="#milestones">Milestones</a>` +
      `<a href="#reports">Reports</a>` +
      `<a href="#settings">Settings</a>` +
      `</nav>` +
      `<form role="search" aria-label="Search issues">` +
      `<label for="global-search" class="sr-only">Search issues</label>` +
      `<input id="global-search" type="search" value="accessibility" ` +
      `placeholder="Filter issues..." aria-controls="task-feed" ` +
      `aria-expanded="false">` +
      `<button type="submit">Search</button>` +
      `</form>` +
      `</header>` +
      `<div class="app-layout">` +
      `<aside class="app-sidebar" aria-label="Workspace filters">` +
      `<h2 id="filters-heading">Filters</h2>` +
      `<fieldset aria-labelledby="filters-heading">` +
      `<legend>Status</legend>` +
      `<label><input type="checkbox" checked> Open</label><br>` +
      `<label><input type="checkbox" checked> In Progress</label><br>` +
      `<label><input type="checkbox"> In Review</label><br>` +
      `<label><input type="checkbox"> Blocked</label>` +
      `</fieldset>` +
      `<div role="radiogroup" aria-label="Priority filter">` +
      `<label><input type="radio" name="prio" checked> All</label><br>` +
      `<label><input type="radio" name="prio"> P0 / P1</label><br>` +
      `<label><input type="radio" name="prio"> P2+</label>` +
      `</div>` +
      `<label for="sort-select">Sort by</label>` +
      `<select id="sort-select">` +
      `<option value="updated" selected>Recently updated</option>` +
      `<option value="priority">Priority</option>` +
      `<option value="comments">Most commented</option>` +
      `</select>` +
      `<details open><summary>Saved views</summary>` +
      `<ul><li><a href="#v1">My triage queue</a></li>` +
      `<li><a href="#v2">Release blockers</a></li></ul>` +
      `</details>` +
      `<details><summary>Archived sprints</summary>` +
      `<ul><li><a href="#s1">Sprint 41</a></li>` +
      `<li><a href="#s2">Sprint 42</a></li></ul>` +
      `</details>` +
      `</aside>` +
      `<main class="app-main">` +
      `<h1 id="page-title">Active Engineering Queue (${kCards} items)</h1>` +
      `<section class="kpi-grid" aria-labelledby="kpi-heading">` +
      `<h2 id="kpi-heading" class="sr-only">Summary metrics</h2>` +
      `<div class="kpi-card"><strong>${kCards}</strong><div>Total</div></div>` +
      `<div class="kpi-card"><strong>42</strong><div>Open P0/P1</div></div>` +
      `<div class="kpi-card"><strong>18</strong><div>In Review</div></div>` +
      `<div class="kpi-card"><strong>94%</strong><div>SLA Met</div></div>` +
      `</section>` +
      `<div class="toolbar" role="toolbar" aria-label="List controls">` +
      `<button type="button" aria-pressed="true">Compact</button>` +
      `<button type="button" aria-pressed="false">Group by team</button>` +
      `<button type="button" aria-description="Export visible tasks as CSV">` +
      `Export</button>` +
      `<div role="status" aria-live="polite">Showing ${kCards} tasks</div>` +
      `</div>` +
      `<section id="task-feed" class="card-list" aria-label="Task list">` +
      cards + `</section>` +
      `</main>` +
      `</div>`);
}

window.runInteractiveDashboardAPCTest = function(description) {
  ExtractionBenchmark.runAPCTest({
    rootId: 'app-root',
    buildHtml: buildDashboardHtml,
    description,
  });
};

window.runInteractiveDashboardAXTest = function(description, options = {}) {
  ExtractionBenchmark.runAXSnapshotTest({
    rootId: 'app-root',
    buildHtml: buildDashboardHtml,
    description,
    warm: Boolean(options.warm),
  });
};
})();
