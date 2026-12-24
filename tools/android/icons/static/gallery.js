// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Note: AI-generated developer tool (not shipped production code);
// always verify produced output.

(() => {
  const payload =
      JSON.parse(document.getElementById('gallery-data').textContent);
  const icons = payload.icons;
  const stats = payload.stats;
  const byPath = new Map(icons.map((ic) => [ic.path, ic]));

  const BROWSE_SECTIONS = [
    {
      id: 'canonical',
      title: 'Canonical Chrome Icons',
      desc: '//components/browser_ui/icons/android:java_resources',
      empty:
          'No icons migrated into //components/browser_ui/icons/android yet.',
    },
    {
      id: 'ui_icons',
      title: 'Frozen WebView / UI Icons',
      desc: '//ui/android:ui_icons_resources (shared with WebView & content)',
      empty: 'No matching WebView / UI icons.',
    },
    {
      id: 'outside_canonical',
      title: 'Outside Canonical Locations',
      desc: 'Legacy & feature-local vector icons (<= 48dp) not yet ' +
          'consolidated',
      empty: 'No matching vector icons outside canonical locations.',
    },
    {
      id: 'raster_png',
      title: 'Legacy Raster PNGs',
      desc: 'Grouped by density bucket (excludes .9.png and mipmaps)',
      empty: 'No matching raster PNG drawables.',
    },
  ];

  const state = {
    tab: 'browse',
    migrationView: 'duplicates',
    query: '',
    category: 'all',
    style: 'all',
    flag: 'all',
    sectionAreas: {},
    size: 24,
    rtl: false,
    collapsed: {
      canonical: false,
      ui_icons: false,
      outside_canonical: false,
      raster_png: true,
      large: true,
    },
  };

  // Theme & dynamic color palette initialization.
  const storageGet = (key) => {
    try {
      return localStorage.getItem(key);
    } catch {
      return null;
    }
  };
  const storageSet = (key, val) => {
    try {
      localStorage.setItem(key, val);
    } catch {
    }
  };

  const prefersDark = window.matchMedia &&
      window.matchMedia('(prefers-color-scheme: dark)').matches;
  const applyTheme = (theme, persist = false) => {
    const isDark = theme === 'dark';
    document.documentElement.setAttribute('data-theme', theme);
    const btn = document.getElementById('theme-toggle');
    btn.textContent = isDark ? 'Theme: Dark' : 'Theme: Light';
    btn.title = isDark ? 'Switch to light theme' : 'Switch to dark theme';
    btn.setAttribute(
        'aria-label',
        isDark ? 'Theme: Dark, switch to light theme' :
                 'Theme: Light, switch to dark theme');
    if (persist)
      storageSet('android-icon-gallery-theme', theme);
  };
  applyTheme(
      storageGet('android-icon-gallery-theme') ||
          (prefersDark ? 'dark' : 'light'),
      false);

  const applyPalette = (palette, persist = false) => {
    document.documentElement.setAttribute('data-palette', palette);
    const dots = document.querySelectorAll('#palette-picker .swatch-dot');
    for (const dot of dots) {
      const active = dot.dataset.palette === palette;
      dot.classList.toggle('active', active);
      dot.setAttribute('aria-pressed', String(active));
    }
    if (persist)
      storageSet('android-icon-gallery-palette', palette);
  };
  applyPalette(storageGet('android-icon-gallery-palette') || 'baseline', false);

  // Format generation timestamp in viewer's local timezone.
  const formatLocalTimestamp = () => {
    if (stats.generatedAtIso) {
      const parsed = new Date(stats.generatedAtIso);
      if (!Number.isNaN(parsed.getTime())) {
        try {
          return parsed.toLocaleString(undefined, {
            year: 'numeric',
            month: 'short',
            day: 'numeric',
            hour: 'numeric',
            minute: '2-digit',
            timeZoneName: 'short',
          });
        } catch {
          return parsed.toLocaleString();
        }
      }
    }
    return stats.generatedAt || '';
  };

  const subtitleEl = document.getElementById('subtitle-text');
  subtitleEl.textContent = '';
  subtitleEl.append(
      `${stats.total} vectors · ${stats.rasterPngs} logical PNGs`);
  if (stats.commit) {
    subtitleEl.append(' · Commit ');
    if (stats.commitUrl) {
      const link = document.createElement('a');
      link.className = 'commit-link';
      link.href = stats.commitUrl;
      link.target = '_blank';
      link.rel = 'noopener noreferrer';
      link.textContent = stats.commit;
      subtitleEl.append(link);
    } else {
      subtitleEl.append(stats.commit);
    }
    if (stats.localCommits > 0) {
      subtitleEl.append(` (+${stats.localCommits} local)`);
    }
  }
  const timeText = formatLocalTimestamp();
  if (timeText) {
    subtitleEl.append(' · Generated ');
    const timeEl = document.createElement('time');
    if (stats.generatedAtIso)
      timeEl.dateTime = stats.generatedAtIso;
    if (stats.generatedAt)
      timeEl.title = stats.generatedAt;
    timeEl.textContent = timeText;
    subtitleEl.append(timeEl);
  }

  const getSectionArea = (secId) => state.sectionAreas[secId] || 'all';

  const matchesQuery = (ic) => {
    if (!state.query)
      return true;
    const hay = `${ic.name} ${ic.path} ${ic.gnTarget} ${ic.symbolName || ''} ` +
        `${ic.area} ${ic.style} ${ic.category} ${ic.badges.join(' ')}`;
    return hay.toLowerCase().includes(state.query);
  };

  const matchesBrowse = (ic) => {
    if (!matchesQuery(ic))
      return false;
    if (state.category !== 'all') {
      if (state.category === 'monochrome') {
        if (ic.category !== 'monochrome' && ic.category !== 'legacy-tint' &&
            ic.category !== 'webview-ui') {
          return false;
        }
      } else if (ic.category !== state.category) {
        return false;
      }
    }
    return true;
  };

  const matchesAudit = (ic) => {
    if (ic.assetType === 'png')
      return false;
    if (!matchesQuery(ic))
      return false;
    if (state.style !== 'all' && ic.style !== state.style)
      return false;
    if (state.flag === 'duplicates' && ic.duplicates.length === 0)
      return false;
    if (state.flag === 'legacy-tint' && ic.category !== 'legacy-tint') {
      return false;
    }
    if (state.flag === 'viewport-24' && ic.viewportWidth !== 24)
      return false;
    if (state.flag === 'auto-mirrored' && !ic.autoMirrored)
      return false;
    if (state.flag === 'night' && !ic.isNight)
      return false;
    if (state.flag === 'large' && !ic.isLarge)
      return false;
    if (state.flag !== 'large' && state.flag !== 'night' && ic.isLarge) {
      return false;
    }
    return true;
  };

  const isWhiteOnlyIcon = (ic) => {
    if (ic.assetType === 'png')
      return false;
    if (ic.category === 'notification')
      return true;
    if (!ic.svg)
      return false;
    const paints = Array
                       .from(
                           ic.svg.matchAll(/\b(?:fill|stroke)="([^"]+)"/g),
                           (m) => m[1].trim().toLowerCase(),
                           )
                       .filter((p) => p && p !== 'none' && p !== 'transparent');
    return paints.length > 0 &&
        paints.every((p) => p === '#ffffff' || p === '#fff');
  };

  const scopeSvgIds = (svgMarkup, idPrefix, slot) => {
    const oldPfx = `${idPrefix}_`;
    const newPfx = `${idPrefix}_m${slot}_`;
    return svgMarkup.replaceAll(`id="${oldPfx}`, `id="${newPfx}`)
        .replaceAll(`url(#${oldPfx}`, `url(#${newPfx}`);
  };

  const renderPreviewNode = (container, ic, slot = null, sizePx = null) => {
    if (ic.assetType === 'png') {
      if (!ic.imgDataUri) {
        const ph = document.createElement('span');
        ph.className = 'png-placeholder';
        ph.textContent = 'PNG';
        container.appendChild(ph);
        return;
      }
      const img = document.createElement('img');
      img.src = ic.imgDataUri;
      img.alt = ic.name;
      if (sizePx) {
        img.style.width = `${sizePx}px`;
        img.style.height = `${sizePx}px`;
        img.style.objectFit = 'contain';
      }
      container.appendChild(img);
    } else {
      container.innerHTML =
          slot !== null ? scopeSvgIds(ic.svg, `i${ic.id}`, slot) : ic.svg;
      if (sizePx) {
        const svgEl = container.querySelector('svg');
        if (svgEl) {
          svgEl.style.width = `${sizePx}px`;
          svgEl.style.height = `${sizePx}px`;
        }
      }
    }
  };

  const copyText = (text, btn) => {
    const flash = (label) => {
      const prev = btn.dataset.origLabel || btn.textContent;
      btn.dataset.origLabel = prev;
      btn.textContent = label;
      setTimeout(() => {
        btn.textContent = prev;
      }, 1200);
    };
    const fallbackCopy = () => {
      const host = btn.closest('dialog') || document.body;
      const ta = document.createElement('textarea');
      ta.value = text;
      ta.setAttribute('readonly', '');
      ta.style.position = 'fixed';
      ta.style.opacity = '0';
      host.appendChild(ta);
      ta.focus();
      ta.select();
      let ok = false;
      try {
        ok = document.execCommand('copy');
      } catch {
      }
      host.removeChild(ta);
      flash(ok ? 'Copied!' : 'Copy blocked');
    };
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(
          () => flash('Copied!'), fallbackCopy);
    } else {
      fallbackCopy();
    }
  };

  const addBadge = (parent, text, cls = '') => {
    const b = document.createElement('span');
    b.className = 'badge' + (cls ? ' ' + cls : '');
    b.textContent = text;
    parent.appendChild(b);
  };

  const makeCard = (ic, showAuditBadges) => {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'icon-card';
    btn.dataset.autoMirrored = String(ic.autoMirrored);
    btn.title = ic.gnTarget ? `${ic.path}\n${ic.gnTarget}` : ic.path;

    const preview = document.createElement('div');
    preview.className =
        'icon-preview' + (isWhiteOnlyIcon(ic) ? ' on-dark' : '');
    renderPreviewNode(preview, ic);

    const name = document.createElement('div');
    name.className = 'icon-name';
    name.textContent = ic.name;

    const badges = document.createElement('div');
    badges.className = 'card-badges';

    if (ic.assetType === 'png') {
      addBadge(badges, 'PNG', 'warn');
      if (ic.densityFiles && ic.densityFiles.length > 0) {
        addBadge(badges, `${ic.densityFiles.length} files`);
      }
    } else if (showAuditBadges) {
      if (ic.category === 'monochrome')
        addBadge(badges, 'mono', 'ok');
      else if (ic.category === 'legacy-tint') {
        addBadge(badges, 'root tint', 'warn');
      } else if (ic.category === 'multi-color')
        addBadge(badges, 'multi');
      else if (ic.category === 'fixed-color')
        addBadge(badges, 'fixed');
      else if (ic.category === 'notification')
        addBadge(badges, 'notif');
      else if (ic.category === 'webview-ui') {
        addBadge(badges, 'webview', 'accent');
      }
      if (ic.viewportWidth)
        addBadge(badges, `vp${ic.viewportWidth}`);
      if (ic.duplicates.length > 0) {
        addBadge(badges, `dup×${ic.duplicates.length + 1}`, 'dup');
      }
    } else {
      if (ic.category === 'notification')
        addBadge(badges, 'notif');
      else if (ic.category === 'multi-color')
        addBadge(badges, 'multi');
    }

    if (ic.autoMirrored)
      addBadge(badges, 'RTL', 'accent');
    if (ic.isNight)
      addBadge(badges, 'night');
    for (const extra of ic.badges)
      addBadge(badges, extra, 'accent');

    btn.append(preview, name);
    if (badges.childElementCount > 0)
      btn.append(badges);
    btn.addEventListener('click', () => openDetail(ic));
    return btn;
  };

  const subbarRoot = document.getElementById('tab-subbar');
  const contentRoot = document.getElementById('content-root');

  const appendChipGroup = (row, label, key, items) => {
    const lbl = document.createElement('span');
    lbl.className = 'chip-group-label';
    lbl.textContent = label;
    row.appendChild(lbl);
    for (const [val, text] of items) {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'chip' + (state[key] === val ? ' active' : '');
      btn.textContent = text;
      btn.addEventListener('click', () => {
        state[key] = val;
        if (key === 'category' && val === 'raster-png') {
          state.collapsed.raster_png = false;
        }
        render();
      });
      row.appendChild(btn);
    }
  };

  const renderBrowseSubbar = () => {
    const row = document.createElement('div');
    row.className = 'chips-row';
    appendChipGroup(row, 'Type', 'category', [
      ['all', 'All'],
      ['monochrome', 'Monochrome'],
      ['multi-color', 'Multi-color'],
      ['fixed-color', 'Fixed-color'],
      ['notification', 'Notification (ic_sys_*)'],
      ['raster-png', `Raster PNG (${stats.rasterPngs})`],
    ]);
    subbarRoot.appendChild(row);
  };

  const renderMigrationSubbar = () => {
    const statsRow = document.createElement('div');
    statsRow.className = 'stats-strip';
    const statPill = (label, value, extra = '') =>
        `<span class="stat-pill">${label}: <strong>${value}</strong>` +
        `${extra}</span>`;
    statsRow.innerHTML = [
      statPill('Canonical', stats.canonical),
      statPill('Outside', stats.outside),
      statPill('Duplicate clusters', stats.duplicateClusters),
      statPill('Legacy root tint', stats.legacyTint),
      statPill(
          'Raster PNGs', stats.rasterPngs, ` (${stats.rasterPngFiles} files)`),
      statPill('Viewport 24 (GM2)', stats.viewport24),
      statPill('Large (&gt;48dp)', stats.large),
    ].join('');
    subbarRoot.appendChild(statsRow);

    const viewRow = document.createElement('div');
    viewRow.className = 'chips-row';
    appendChipGroup(viewRow, 'View', 'migrationView', [
      ['duplicates', `Duplicate Clusters (${stats.duplicateClusters})`],
      ['rasters', `Raster PNGs (${stats.rasterPngs})`],
      ['explorer', 'Audit Explorer'],
    ]);
    if (state.migrationView === 'explorer') {
      appendChipGroup(viewRow, 'Filter', 'flag', [
        ['all', 'All <=48dp'],
        ['legacy-tint', 'Legacy Tint'],
        ['viewport-24', 'Viewport 24'],
        ['duplicates', 'Has Duplicates'],
        ['auto-mirrored', 'Auto-mirrored'],
        ['night', 'Night'],
        ['large', `Large >48dp (${stats.large})`],
      ]);
      appendChipGroup(viewRow, 'Style', 'style', [
        ['all', 'All'],
        ['gm3', 'GM3'],
        ['gm2', 'GM2'],
        ['gs2', 'GS2'],
        ['custom', 'Custom'],
        ['untagged', 'Untagged'],
      ]);
    }
    subbarRoot.appendChild(viewRow);
  };

  const buildSection = (sec, allSecItems, showAuditBadges, areaFilter) => {
    const sectionAreas = areaFilter ?
        Array.from(new Set(allSecItems.map((i) => i.area))).sort() :
        [];
    let activeArea = getSectionArea(sec.id);
    if (activeArea !== 'all' && !sectionAreas.includes(activeArea)) {
      activeArea = 'all';
      state.sectionAreas[sec.id] = 'all';
    }
    const items = areaFilter && activeArea !== 'all' ?
        allSecItems.filter((i) => i.area === activeArea) :
        allSecItems;

    const isCollapsed = Boolean(state.collapsed[sec.id]);
    const wrapper = document.createElement('section');
    wrapper.className = 'group-section';

    const head = document.createElement('button');
    head.type = 'button';
    head.className = 'section-header';
    head.setAttribute('aria-expanded', String(!isCollapsed));
    head.innerHTML = `
      <div class="section-header-left">
        <span>${isCollapsed ? '▸' : '▾'}</span>
        <div>
          <div class="section-title"></div>
          <div class="section-desc"></div>
        </div>
      </div>
      <span class="section-count"></span>
    `;
    head.querySelector('.section-title').textContent = sec.title;
    head.querySelector('.section-desc').textContent = sec.desc;
    head.querySelector('.section-count').textContent = String(items.length);
    head.addEventListener('click', () => {
      state.collapsed[sec.id] = !isCollapsed;
      render();
    });

    const body = document.createElement('div');
    body.className = 'section-body' + (isCollapsed ? ' collapsed' : '');

    if (areaFilter && sectionAreas.length > 1) {
      const areaBar = document.createElement('div');
      areaBar.className = 'area-filter-bar';
      for (const area of ['all', ...sectionAreas]) {
        const chip = document.createElement('button');
        chip.type = 'button';
        chip.className = 'chip' + (activeArea === area ? ' active' : '');
        chip.textContent = area === 'all' ? 'All directories' : area;
        chip.addEventListener('click', () => {
          state.sectionAreas[sec.id] = area;
          render();
        });
        areaBar.appendChild(chip);
      }
      body.appendChild(areaBar);
    }

    if (items.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'empty-banner';
      empty.textContent = sec.empty;
      body.appendChild(empty);
    } else {
      const grid = document.createElement('div');
      grid.className = 'icon-grid';
      const frag = document.createDocumentFragment();
      for (const ic of items)
        frag.appendChild(makeCard(ic, showAuditBadges));
      grid.appendChild(frag);
      body.appendChild(grid);
    }

    wrapper.append(head, body);
    return wrapper;
  };

  const renderBrowseTab = () => {
    let totalMatches = 0;
    for (const sec of BROWSE_SECTIONS) {
      const items =
          icons.filter((ic) => ic.section === sec.id && matchesBrowse(ic));
      totalMatches += items.length;
      contentRoot.appendChild(buildSection(
          sec, items, false,
          sec.id === 'outside_canonical' || sec.id === 'raster_png'));
    }

    if (state.query) {
      const largeHits =
          icons.filter((ic) => ic.section === 'large' && matchesBrowse(ic));
      if (largeHits.length > 0) {
        totalMatches += largeHits.length;
        contentRoot.appendChild(buildSection(
            {
              id: 'large',
              title: 'Matching Large Vectors (> 48dp)',
              desc:
                  'Promo logos, illustrations, and oversized icons matching ' +
                  'search',
              empty: '',
            },
            largeHits, false, false));
      }
    }

    if (state.query && totalMatches === 0) {
      const cta = document.createElement('div');
      cta.className = 'empty-banner';
      const msg = document.createElement('span');
      msg.textContent = `No existing Android icons match "${state.query}".`;
      const addBtn = document.createElement('button');
      addBtn.type = 'button';
      addBtn.className = 'primary-pill-btn';
      addBtn.textContent = `+ Add "${state.query}" icon`;
      addBtn.addEventListener('click', () => openAddDialog(state.query));
      cta.append(msg, addBtn);
      contentRoot.prepend(cta);
    }
  };

  const renderDuplicateClusters = () => {
    const groups = new Map();
    for (const ic of icons) {
      if (ic.assetType === 'png' || ic.isLarge || !ic.fingerprint ||
          ic.duplicates.length === 0) {
        continue;
      }
      if (!groups.has(ic.fingerprint))
        groups.set(ic.fingerprint, []);
      groups.get(ic.fingerprint).push(ic);
    }

    const clusters = Array.from(groups.values())
                         .filter((members) => members.some(matchesQuery))
                         .sort(
                             (a, b) => b.length - a.length ||
                                 a[0].name.localeCompare(b[0].name));

    if (clusters.length === 0) {
      const empty = document.createElement('div');
      empty.className = 'empty-banner';
      empty.textContent =
          'No duplicate pathData clusters match the current search.';
      contentRoot.appendChild(empty);
      return;
    }

    const list = document.createElement('div');
    list.className = 'cluster-list';
    let slot = 0;
    for (const members of clusters) {
      const card = document.createElement('div');
      card.className = 'cluster-card';

      const previewMember =
          members.find((m) => !isWhiteOnlyIcon(m)) || members[0];
      const prev = document.createElement('div');
      prev.className = 'cluster-preview' +
          (isWhiteOnlyIcon(previewMember) ? ' on-dark' : '');
      renderPreviewNode(prev, previewMember, `c${slot++}`);

      const memCol = document.createElement('div');
      memCol.className = 'cluster-members';
      for (const m of members) {
        const rowBtn = document.createElement('button');
        rowBtn.type = 'button';
        rowBtn.className = 'cluster-member-btn';

        const pathSpan = document.createElement('span');
        pathSpan.className = 'cluster-member-path';
        pathSpan.textContent = m.path;

        const bwrap = document.createElement('span');
        bwrap.className = 'card-badges';
        if (m.widthDp && m.heightDp)
          addBadge(bwrap, `${m.widthDp}dp`);
        if (m.viewportWidth)
          addBadge(bwrap, `vp${m.viewportWidth}`);
        if (m.category === 'monochrome')
          addBadge(bwrap, 'mono', 'ok');
        else if (m.category === 'legacy-tint') {
          addBadge(bwrap, 'root tint', 'warn');
        } else {
          addBadge(bwrap, m.category);
        }
        if (m.locationGroup === 'canonical') {
          addBadge(bwrap, 'canonical', 'accent');
        }

        rowBtn.append(pathSpan, bwrap);
        rowBtn.addEventListener('click', () => openDetail(m));
        memCol.appendChild(rowBtn);
      }

      card.append(prev, memCol);
      list.appendChild(card);
    }
    contentRoot.appendChild(list);
  };

  const renderMigrationTab = () => {
    if (state.migrationView === 'duplicates') {
      renderDuplicateClusters();
      return;
    }
    if (state.migrationView === 'rasters') {
      const pngItems =
          icons.filter((ic) => ic.assetType === 'png' && matchesQuery(ic));
      contentRoot.appendChild(buildSection(
          {
            id: 'audit_rasters',
            title: `Legacy Raster PNGs (${stats.rasterPngs} logical / ` +
                `${stats.rasterPngFiles} density files)`,
            desc: 'Candidates for Step 5 vector conversion (excludes .9.png ' +
                'and mipmaps)',
            empty: 'No raster PNG drawables match the current filter.',
          },
          pngItems, true, true));
      return;
    }
    const items = icons.filter(matchesAudit);
    contentRoot.appendChild(buildSection(
        {
          id: 'audit_explorer',
          title: 'Audit Explorer',
          desc: 'Inspect tinting, viewport size, style tags, and directory ' +
              'placement',
          empty: 'No vectors match the selected audit filters.',
        },
        items, true, true));
  };

  const render = () => {
    document.documentElement.style.setProperty(
        '--preview-size', `${state.size}px`);
    for (const tabBtn of document.querySelectorAll('.tab-btn')) {
      const active = tabBtn.dataset.tab === state.tab;
      tabBtn.classList.toggle('active', active);
      tabBtn.setAttribute('aria-selected', String(active));
    }
    subbarRoot.innerHTML = '';
    contentRoot.innerHTML = '';
    if (state.tab === 'browse') {
      renderBrowseSubbar();
      renderBrowseTab();
    } else {
      renderMigrationSubbar();
      renderMigrationTab();
    }
  };

  // Icon Detail Modal
  const dialog = document.getElementById('detail-dialog');
  const dlgName = document.getElementById('dlg-name');
  const dlgPath = document.getElementById('dlg-path');
  const dlgBody = document.getElementById('dlg-body');

  const makeCopyRow = (label, value) => {
    const row = document.createElement('div');
    row.className = 'copy-row';
    const lbl = document.createElement('span');
    lbl.className = 'copy-row-label';
    lbl.textContent = label;
    const code = document.createElement('code');
    code.textContent = value;
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'copy-mini-btn';
    btn.textContent = 'Copy';
    btn.addEventListener('click', () => copyText(value, btn));
    row.append(lbl, code, btn);
    return row;
  };

  const usageHintFor = (ic) => {
    if (ic.assetType === 'png') {
      return `Legacy raster PNG (${ic.densityFiles.length} density file(s)). ` +
          'Prefer converting monochrome UI PNGs to <vector> XML in ' +
          '//components/browser_ui/icons/android (keep card art / complex ' +
          'branded rasters as PNG).';
    }
    if (ic.locationGroup === 'ui_icons') {
      return 'Frozen WebView/UI shared icon (keeps root android:tint=' +
          '"?android:attr/colorControlNormal"). Reuse as-is; do not add new ' +
          'Chrome-only icons here.';
    }
    if (ic.category === 'notification') {
      return 'Status-bar notification stencil (@android:color/white). Use ' +
          'with Notification.Builder.setSmallIcon(); do not use for regular ' +
          'in-app Chrome UI.';
    }
    if (ic.category === 'legacy-tint') {
      return 'Legacy root android:tint drawable outside canonical location. ' +
          'Avoid ImageViewCompat.setImageTintList(v, null) until migrated ' +
          'to @macro/default_icon_color in ' +
          '//components/browser_ui/icons/android.';
    }
    if (ic.category === 'multi-color' || ic.category === 'fixed-color') {
      return 'Multi-color / fixed-color drawable. Do not apply an opaque ' +
          'SRC_IN tint over it.';
    }
    return 'Monochrome Chrome UI icon (@macro/default_icon_color). Call ' +
        '.mutate() before modifying tint/alpha in Java; do not pass to ' +
        'setSmallIcon().';
  };

  const openDetail = (ic) => {
    dlgName.textContent = `R.drawable.${ic.name}`;
    dlgPath.textContent = ic.path;
    dlgBody.innerHTML = '';

    const swatchRow = document.createElement('div');
    swatchRow.className = 'swatch-row';
    let modalSlot = 0;
    for (const [cls, label] of [
             ['light', 'Light Surface'],
             ['dark', 'Dark Surface'],
    ]) {
      const sw = document.createElement('div');
      sw.className = `swatch ${cls}`;
      sw.dataset.autoMirrored = String(ic.autoMirrored);
      const strip = document.createElement('div');
      strip.className = 'swatch-sizes';
      for (const sz of [16, 20, 24, 48]) {
        const box = document.createElement('div');
        box.style.width = `${sz}px`;
        box.style.height = `${sz}px`;
        renderPreviewNode(box, ic, modalSlot++, sz);
        strip.appendChild(box);
      }
      const lbl = document.createElement('div');
      lbl.className = 'swatch-label';
      lbl.textContent = `${label} (16 · 20 · 24 · 48dp)`;
      sw.append(strip, lbl);
      swatchRow.appendChild(sw);
    }
    dlgBody.appendChild(swatchRow);

    const usagePanel = document.createElement('div');
    usagePanel.className = 'usage-panel';
    usagePanel.append(
        makeCopyRow('Java', `R.drawable.${ic.name}`),
        makeCopyRow('XML', `@drawable/${ic.name}`),
    );
    if (ic.gnTarget) {
      usagePanel.appendChild(makeCopyRow('GN dep', `"${ic.gnTarget}"`));
    } else {
      const gnRow = document.createElement('div');
      gnRow.className = 'copy-row';
      const lbl = document.createElement('span');
      lbl.className = 'copy-row-label';
      lbl.textContent = 'GN dep';
      const val = document.createElement('code');
      val.textContent = 'Unresolved (check BUILD.gn)';
      gnRow.append(lbl, val);
      usagePanel.appendChild(gnRow);
    }
    const note = document.createElement('p');
    note.className = 'usage-note';
    note.textContent = usageHintFor(ic);
    usagePanel.appendChild(note);
    dlgBody.appendChild(usagePanel);

    const actions = document.createElement('div');
    actions.className = 'action-links';
    if (ic.codeSearchUrl) {
      const csLink = document.createElement('a');
      csLink.className = 'action-link';
      csLink.href = ic.codeSearchUrl;
      csLink.target = '_blank';
      csLink.rel = 'noopener noreferrer';
      csLink.textContent = 'Open in Code Search';
      actions.appendChild(csLink);
    }
    if (ic.symbolUrl) {
      const symLink = document.createElement('a');
      symLink.className = 'action-link secondary';
      symLink.href = ic.symbolUrl;
      symLink.target = '_blank';
      symLink.rel = 'noopener noreferrer';
      symLink.textContent =
          `${stats.iconsCatalogLabel || 'Google Symbols'} (${ic.symbolName})`;
      actions.appendChild(symLink);
    }
    const copyPathBtn = document.createElement('button');
    copyPathBtn.type = 'button';
    copyPathBtn.className = 'action-link secondary';
    copyPathBtn.textContent = 'Copy File Path';
    copyPathBtn.addEventListener('click', () => copyText(ic.path, copyPathBtn));
    actions.appendChild(copyPathBtn);
    dlgBody.appendChild(actions);

    const metaGrid = document.createElement('div');
    metaGrid.className = 'meta-grid';
    const metaPairs = ic.assetType === 'png' ?
        [
          ['Format', 'Raster PNG'],
          [
            'Estimated dp',
            ic.widthDp && ic.heightDp ? `${ic.widthDp}dp × ${ic.heightDp}dp` :
                                        'n/a'
          ],
          [
            'Preview px',
            ic.pixelWidth && ic.pixelHeight ?
                `${ic.pixelWidth} × ${ic.pixelHeight}px` :
                'n/a'
          ],
          ['Densities', ic.densities.join(', ') || 'default'],
          ['Files', String(ic.densityFiles.length)],
        ] :
        [
          ['Location', ic.locationGroup],
          ['Category', ic.category],
          ['Style', ic.style],
          [
            'Intrinsic size',
            ic.widthDp && ic.heightDp ? `${ic.widthDp}dp × ${ic.heightDp}dp` :
                                        'indirect'
          ],
          [
            'Viewport',
            ic.viewportWidth && ic.viewportHeight ?
                `${ic.viewportWidth} × ${ic.viewportHeight}` :
                'unknown'
          ],
          ['Auto-mirrored', ic.autoMirrored ? 'true' : 'false'],
          ['Root tint', ic.rootTint || 'none'],
        ];
    for (const [k, v] of metaPairs) {
      const item = document.createElement('div');
      item.className = 'meta-item';
      item.innerHTML = `<div class="k"></div><div class="v"></div>`;
      item.querySelector('.k').textContent = k;
      item.querySelector('.v').textContent = String(v);
      metaGrid.appendChild(item);
    }
    dlgBody.appendChild(metaGrid);

    if (ic.unresolvedColors && ic.unresolvedColors.length > 0) {
      const warn = document.createElement('p');
      warn.className = 'unresolved-note';
      warn.textContent =
          'Unresolved color token(s) (previewed as currentColor): ' +
          ic.unresolvedColors.join(', ');
      dlgBody.appendChild(warn);
    }

    if (ic.assetType === 'png' && ic.densityFiles.length > 0) {
      const dWrap = document.createElement('div');
      dWrap.className = 'density-links';
      const title = document.createElement('strong');
      title.textContent = `Density files (${ic.densityFiles.length}):`;
      dWrap.appendChild(title);
      for (const df of ic.densityFiles) {
        const row = document.createElement('div');
        row.className = 'density-link-row';
        const pSpan = document.createElement('span');
        pSpan.textContent = df.path;
        row.appendChild(pSpan);
        if (df.codeSearchUrl) {
          const a = document.createElement('a');
          a.href = df.codeSearchUrl;
          a.target = '_blank';
          a.rel = 'noopener noreferrer';
          a.textContent = 'Code Search';
          row.appendChild(a);
        }
        dWrap.appendChild(row);
      }
      dlgBody.appendChild(dWrap);
    }

    if (ic.duplicates.length > 0) {
      const dupWrap = document.createElement('div');
      dupWrap.className = 'dup-list';
      const title = document.createElement('strong');
      title.textContent =
          `Identical pathData duplicates (${ic.duplicates.length}):`;
      dupWrap.appendChild(title);
      for (const dupPath of ic.duplicates) {
        const dbtn = document.createElement('button');
        dbtn.type = 'button';
        dbtn.className = 'dup-item';
        dbtn.textContent = dupPath;
        dbtn.addEventListener('click', () => {
          const target = byPath.get(dupPath);
          if (target)
            openDetail(target);
        });
        dupWrap.appendChild(dbtn);
      }
      dlgBody.appendChild(dupWrap);
    }

    if (ic.xml) {
      const xmlBox = document.createElement('details');
      xmlBox.className = 'xml-box';
      const summary = document.createElement('summary');
      summary.textContent = 'View VectorDrawable XML';
      const pre = document.createElement('pre');
      pre.textContent = ic.xml;
      xmlBox.append(summary, pre);
      dlgBody.appendChild(xmlBox);
    }

    if (!dialog.open)
      dialog.showModal();
  };

  // Add New Icon Dialog
  const addDialog = document.getElementById('add-icon-dialog');
  const addDlgBody = document.getElementById('add-dlg-body');

  const sanitizeSymbol = (raw) => (raw || '')
                                      .trim()
                                      .toLowerCase()
                                      .replace(/[^a-z0-9_]+/g, '_')
                                      .replace(/^_+|_+$/g, '');

  const openAddDialog = (initialName = '') => {
    addDlgBody.innerHTML = '';

    // Step 1: Browse upstream catalog + required naming conventions
    const step1 = document.createElement('div');
    step1.className = 'step-card';
    step1.innerHTML =
        '<h3>1. Find the symbol &amp; follow the naming format</h3>' +
        '<p>Use the canonical Google Symbols name. Keep names style-agnostic ' +
        '(no <code>gm3_</code> or <code>material_</code> prefixes):</p>' +
        '<ul class="naming-rules">' +
        '<li><strong>Chrome UI (default):</strong> ' +
        '<code>ic_&lt;symbol&gt;[_filled]_&lt;dp&gt;dp.xml</code></li>' +
        '<li><strong>Notification small icon:</strong> ' +
        '<code>ic_sys_&lt;name&gt;.xml</code> (white stencil, no ' +
        '<code>@macro</code>/<code>?attr</code>)</li>' +
        '<li><strong>Custom monochrome (last resort):</strong> ' +
        '<code>ic_&lt;name&gt;_custom_&lt;dp&gt;dp.xml</code> ' +
        '(requires user-provided SVG + <code>--custom</code>)</li>' +
        '</ul>';
    const s1Actions = document.createElement('div');
    s1Actions.className = 'action-links';
    if (stats.iconsCatalogUrl) {
      const catLink = document.createElement('a');
      catLink.className = 'action-link';
      catLink.href = stats.iconsCatalogUrl;
      catLink.target = '_blank';
      catLink.rel = 'noopener noreferrer';
      catLink.textContent =
          `Browse ${stats.iconsCatalogLabel || 'Google Symbols'}`;
      s1Actions.appendChild(catLink);
    }
    if (stats.skillCodeSearchUrl) {
      const skillLink = document.createElement('a');
      skillLink.className = 'action-link secondary';
      skillLink.href = stats.skillCodeSearchUrl;
      skillLink.target = '_blank';
      skillLink.rel = 'noopener noreferrer';
      skillLink.textContent = 'View add-android-icon SKILL.md';
      s1Actions.appendChild(skillLink);
    }
    step1.appendChild(s1Actions);
    addDlgBody.appendChild(step1);

    // Step 2: Interactive Kind / Symbol / Size / Fill builder
    const hasSkill = Boolean(stats.skillCodeSearchUrl);
    const step2 = document.createElement('div');
    step2.className = 'step-card';
    step2.innerHTML = hasSkill ?
        '<h3>2. Download &amp; normalize (Agent skill or CLI)</h3>' :
        '<h3>2. Download &amp; normalize (normalize_icon.py)</h3>';

    const builder = document.createElement('div');
    builder.className = 'builder-row';

    const kindSel = document.createElement('select');
    kindSel.setAttribute('aria-label', 'Icon kind');
    for (const [val, lbl] of [
             ['monochrome', 'Monochrome UI'],
             ['notification', 'Notification (ic_sys_*)'],
             ['custom', 'Custom monochrome'],
    ]) {
      const opt = document.createElement('option');
      opt.value = val;
      opt.textContent = lbl;
      kindSel.appendChild(opt);
    }

    const nameInput = document.createElement('input');
    nameInput.type = 'text';
    nameInput.placeholder = 'symbol_name (e.g. close)';
    nameInput.value = sanitizeSymbol(initialName) || 'close';

    const sizeSel = document.createElement('select');
    sizeSel.setAttribute('aria-label', 'Icon size');
    for (const dp of ['24', '20', '16']) {
      const opt = document.createElement('option');
      opt.value = dp;
      opt.textContent = `${dp}dp`;
      sizeSel.appendChild(opt);
    }

    const fillSel = document.createElement('select');
    fillSel.setAttribute('aria-label', 'Fill style');
    for (const [val, lbl] of [['0', 'Outlined'], ['1', 'Filled']]) {
      const opt = document.createElement('option');
      opt.value = val;
      opt.textContent = lbl;
      fillSel.appendChild(opt);
    }
    builder.append(kindSel, nameInput, sizeSel, fillSel);
    step2.appendChild(builder);

    const fnamePreview = document.createElement('div');
    fnamePreview.className = 'filename-preview';
    fnamePreview.innerHTML = '<span>Filename:</span><code></code>';
    const fnameCode = fnamePreview.querySelector('code');
    step2.appendChild(fnamePreview);

    const skillInput = document.createElement('textarea');
    skillInput.className = 'cmd-block';
    skillInput.rows = 3;
    skillInput.spellcheck = false;
    skillInput.setAttribute('aria-label', 'Agent prompt');
    const copySkillBtn = document.createElement('button');
    copySkillBtn.type = 'button';
    copySkillBtn.className = 'copy-mini-btn';
    copySkillBtn.textContent = 'Copy Agent Prompt';

    const cliInput = document.createElement('textarea');
    cliInput.className = 'cmd-block';
    cliInput.rows = 2;
    cliInput.spellcheck = false;
    cliInput.setAttribute('aria-label', 'CLI command');
    const copyCliBtn = document.createElement('button');
    copyCliBtn.type = 'button';
    copyCliBtn.className = 'copy-mini-btn';
    copyCliBtn.textContent = 'Copy CLI Command';

    const updateSnippets = () => {
      const kind = kindSel.value;
      const sym = sanitizeSymbol(nameInput.value) || 'close';
      const dp = sizeSel.value;
      const filled = fillSel.value === '1';

      sizeSel.hidden = kind === 'notification';
      fillSel.hidden = kind === 'custom';

      let fname = '';
      if (kind === 'notification') {
        fname = `ic_sys_${sym}.xml`;
      } else if (kind === 'custom') {
        fname = `ic_${sym}_custom_${dp}dp.xml`;
      } else {
        fname = `ic_${sym}${filled ? '_filled' : ''}_${dp}dp.xml`;
      }
      fnameCode.textContent = fname;
      const outPath =
          `components/browser_ui/icons/android/java/res/drawable/${fname}`;

      if (kind === 'notification') {
        skillInput.value =
            `Use the add-android-icon skill to add the "${sym}" notification ` +
            `small icon (${fname}) to //components/browser_ui/icons/android.`;
        const flags = [`--icon ${sym}`, '--notification'];
        if (filled)
          flags.push('--fill');
        cliInput.value = `python3 tools/android/icons/normalize_icon.py ` +
            `${flags.join(' ')} \\\n  -o ${outPath}`;
      } else if (kind === 'custom') {
        skillInput.value =
            `Use the add-android-icon skill to convert /path/to/${sym}.svg ` +
            `into a custom monochrome icon (${fname}) in ` +
            `//components/browser_ui/icons/android.`;
        const flags = [`--svg /path/to/${sym}.svg`, '--custom'];
        if (dp !== '24')
          flags.push(`--size ${dp}`);
        cliInput.value = `python3 tools/android/icons/normalize_icon.py ` +
            `${flags.join(' ')} \\\n  -o ${outPath}`;
      } else {
        skillInput.value = `Use the add-android-icon skill to add the ` +
            `${filled ? 'filled ' : ''}"${sym}" icon at ${dp}dp ` +
            `(${fname}) to //components/browser_ui/icons/android.`;
        const flags = [`--icon ${sym}`];
        if (filled)
          flags.push('--fill');
        if (dp !== '24')
          flags.push(`--size ${dp}`);
        cliInput.value = `python3 tools/android/icons/normalize_icon.py ` +
            `${flags.join(' ')} \\\n  -o ${outPath}`;
      }
    };
    kindSel.addEventListener('change', updateSnippets);
    nameInput.addEventListener('input', updateSnippets);
    sizeSel.addEventListener('change', updateSnippets);
    fillSel.addEventListener('change', updateSnippets);
    copySkillBtn.addEventListener(
        'click', () => copyText(skillInput.value, copySkillBtn));
    copyCliBtn.addEventListener(
        'click', () => copyText(cliInput.value, copyCliBtn));
    updateSnippets();

    if (hasSkill) {
      const pSkill = document.createElement('p');
      pSkill.textContent = 'Option A — With an AI coding agent:';
      const pCli = document.createElement('p');
      pCli.textContent = 'Option B — Run normalize_icon.py directly:';
      step2.append(
          pSkill, skillInput, copySkillBtn, pCli, cliInput, copyCliBtn);
    } else {
      const pCli = document.createElement('p');
      pCli.textContent = 'Run normalize_icon.py directly:';
      step2.append(pCli, cliInput, copyCliBtn);
    }
    addDlgBody.appendChild(step2);

    const step3 = document.createElement('div');
    step3.className = 'step-card';
    step3.innerHTML = '<h3>3. Register in BUILD.gn &amp; verify</h3>' +
        '<p>Add the new XML to <code>sources</code> in ' +
        '<code>components/browser_ui/icons/android/BUILD.gn</code>, add ' +
        '<code>"//components/browser_ui/icons/android:java_resources"</code> ' +
        'to your target deps, and run ' +
        '<code>git cl presubmit --upload</code>.</p>';
    addDlgBody.appendChild(step3);

    if (!addDialog.open)
      addDialog.showModal();
  };

  // Global event listeners
  for (const tabBtn of document.querySelectorAll('.tab-btn')) {
    tabBtn.addEventListener('click', () => {
      state.tab = tabBtn.dataset.tab;
      render();
    });
  }

  document.getElementById('add-icon-btn')
      .addEventListener('click', () => openAddDialog(state.query));
  document.getElementById('dlg-close')
      .addEventListener('click', () => dialog.close());
  dialog.addEventListener('click', (ev) => {
    if (ev.target === dialog)
      dialog.close();
  });
  document.getElementById('add-dlg-close')
      .addEventListener('click', () => addDialog.close());
  addDialog.addEventListener('click', (ev) => {
    if (ev.target === addDialog)
      addDialog.close();
  });

  document.getElementById('theme-toggle').addEventListener('click', () => {
    const cur = document.documentElement.getAttribute('data-theme');
    applyTheme(cur === 'dark' ? 'light' : 'dark', true);
  });

  document.getElementById('palette-picker').addEventListener('click', (ev) => {
    const dot = ev.target.closest('button[data-palette]');
    if (!dot)
      return;
    applyPalette(dot.dataset.palette, true);
  });

  document.getElementById('rtl-toggle').addEventListener('click', (ev) => {
    state.rtl = !state.rtl;
    document.body.classList.toggle('rtl-preview', state.rtl);
    ev.currentTarget.setAttribute('aria-pressed', String(state.rtl));
  });

  const sizeSlider = document.getElementById('size-slider');
  const sizeValue = document.getElementById('size-value');
  sizeSlider.addEventListener('input', () => {
    state.size = Number(sizeSlider.value);
    sizeValue.textContent = `${state.size}dp`;
    document.documentElement.style.setProperty(
        '--preview-size', `${state.size}px`);
  });

  const searchInput = document.getElementById('search-input');
  const searchClear = document.getElementById('search-clear');
  const searchKbd = document.getElementById('search-kbd');
  let searchTimer = null;

  const syncSearchAffordance = () => {
    const hasText = searchInput.value.length > 0;
    searchClear.hidden = !hasText;
    searchKbd.hidden = hasText;
  };

  const applySearchQuery = () => {
    const prevQuery = state.query;
    state.query = searchInput.value.trim().toLowerCase();
    if (!prevQuery && state.query) {
      state.collapsed.raster_png = false;
      state.collapsed.large = false;
    } else if (prevQuery && !state.query) {
      state.collapsed.raster_png = state.category !== 'raster-png';
      state.collapsed.large = true;
    }
    render();
  };

  searchInput.addEventListener('input', () => {
    syncSearchAffordance();
    clearTimeout(searchTimer);
    searchTimer = setTimeout(applySearchQuery, 80);
  });

  searchClear.addEventListener('click', () => {
    clearTimeout(searchTimer);
    searchInput.value = '';
    syncSearchAffordance();
    applySearchQuery();
    searchInput.focus();
  });

  syncSearchAffordance();

  document.addEventListener('keydown', (ev) => {
    if (ev.key === '/' && document.activeElement !== searchInput &&
        !dialog.open && !addDialog.open) {
      ev.preventDefault();
      searchInput.focus();
    }
  });

  render();
})();
