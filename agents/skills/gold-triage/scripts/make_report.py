#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Generate a self-contained HTML triage report for Skia Gold image pairs.

The report is read-only: it has no triage controls. Triage happens only via
`gold_api.py triage` after explicit user approval in the conversation.

Manifest (JSON list), one entry per image pair:
  [
    {
      "test": "TabGridDialogTest.NightModeDisabled-GTS_foo.rev_18",
      "untriaged": "<digest>",
      "positive": "<digest>" or null,           # null: no positive exists
      "corpus": "android-render-tests",        # optional
      "untriaged_label": "API 36",              # optional
      "positive_label": "existing positive",    # optional
      "positive_test": "<test>.rev_N-1",       # optional, if from another
                                                # test/revision
      "cl": "8723348",                          # optional tryjob CL ID
      "note": "free-form analysis text"         # optional
    }
  ]

Images are downloaded (no auth) from chrome-public-gold.skia.org, or
chrome-gold.skia.org with --internal, into --cache-dir unless already
present as <digest>.png there.

Usage:
  make_report.py manifest.json -o report.html [--title T] [--cache-dir DIR]
"""

import argparse
import base64
import html
import json
import os
import sys
import tempfile
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gold_api import (  # noqa: E402
    INTERNAL,
    PNG_MAGIC,
    PUBLIC,
    check_digest,
    download_image,
)
from imtools import diff_metrics, dims  # noqa: E402

GOLD = PUBLIC


def fetch(digest, cache_dir):
    """Downloads a Gold image if not cached, verifying PNG magic."""
    check_digest(digest)
    path = os.path.join(cache_dir, f"{digest}.png")
    if os.path.exists(path):
        with open(path, "rb") as f:
            if f.read(8) == PNG_MAGIC:
                return path
    download_image(GOLD, digest, path)
    return path


def b64(path):
    with open(path, "rb") as f:
        return "data:image/png;base64," + base64.b64encode(f.read()).decode()


def detail_url(test, corpus, digest, cl=None, crs="gerrit"):
    g = urllib.parse.quote(f"name={test}&source_type={corpus}", safe="")
    url = f"{GOLD}/detail?grouping={g}&digest={digest}"
    if cl:
        url += (
            f"&changelist_id={urllib.parse.quote(str(cl), safe='')}"
            f"&crs={urllib.parse.quote(crs, safe='')}"
        )
    return url


def fmt_ae(val, fallback="-"):
    """Formats an AE count as '<n> px' or returns fallback/reason cleanly."""
    s = str(val).strip() if val is not None else ""
    if not s or s == "-":
        return fallback
    head = s.split()[0]
    try:
        return f"{round(float(head)):,} px"
    except ValueError:
        return html.escape(s)


CSS = """
:root{--bg:#0f172a;--card:#1e293b;--fg:#e2e8f0;--mut:#94a3b8;--pos:#38bdf8;
--unt:#facc15;--diff:#f87171;--ok:#22c55e;--bad:#ef4444}
*{box-sizing:border-box}body{margin:0;font:14px/1.4 system-ui,sans-serif;
background:var(--bg);color:var(--fg)}
header{position:sticky;top:0;z-index:5;background:#0b1222;padding:10px 16px;
border-bottom:1px solid #334155;display:flex;gap:12px;align-items:center;
flex-wrap:wrap}
header h1{font-size:16px;margin:0 12px 0 0}
button,select{background:#334155;color:var(--fg);border:1px solid #475569;
border-radius:6px;padding:4px 10px;cursor:pointer}
button.on{background:#2563eb;border-color:#2563eb}
.summary{color:var(--mut)}
main{padding:16px;display:flex;flex-direction:column;gap:20px}
.pair{background:var(--card);border-radius:10px;padding:14px;
border-left:6px solid #475569}
.pair h2{font-size:15px;margin:0 0 6px;word-break:break-all}
.meta{display:grid;grid-template-columns:auto 1fr;gap:2px 12px;
color:var(--mut);font-size:12px;margin-bottom:8px}
.meta code{color:var(--fg)}
a{color:var(--pos)}
.note{background:#0f172a;border-radius:6px;padding:8px;margin:6px 0;
white-space:pre-wrap}
.note.warn{border-left:4px solid var(--unt)}
.zoomrow{margin-top:10px}
.imgs{display:flex;gap:10px;align-items:flex-start;overflow-x:auto}
.col{flex:0 0 auto;text-align:center}
.col .lbl{font-weight:600;padding:4px;border-radius:4px 4px 0 0}
.col.p .lbl{color:var(--pos)}.col.u .lbl{color:var(--unt)}
.col.d .lbl{color:var(--diff)}
.col img{display:block;background:
repeating-conic-gradient(#334155 0 25%,#1e293b 0 50%) 0 0/16px 16px;
image-rendering:pixelated;cursor:zoom-in}
.flick{position:relative}.flick img{position:absolute;top:0;left:0}
.zoom{position:fixed;inset:0;background:#000d;z-index:10;overflow:auto;
display:none;cursor:zoom-out}.zoom img{display:block;margin:auto}
"""

JS = r"""
const all = (sel) => document.querySelectorAll(sel);
all('.pair').forEach((p) => {
  const r = p.querySelector('img.reuse-u');
  if (r) r.src = p.querySelector('.col.u img').src;
  const f = p.querySelector('.flick[data-same]');
  if (!f) return;
  const imgs = f.querySelectorAll('img');
  imgs[0].src = p.querySelector('.col.p img').src;
  imgs[1].src = p.querySelector('.col.u img').src;
});
let scale = 0.35;
function setScale(v) {
  scale = v;
  all('.col img:not(.fixed)').forEach((i) => {
    i.style.width = i.naturalWidth * scale + 'px';
  });
  all('.flick').forEach((f) => {
    const i = f.querySelector('img');
    f.style.width = i.naturalWidth * scale + 'px';
    f.style.height = f.dataset.h * scale + 'px';
  });
}
document.getElementById('scale').onchange = (e) => setScale(+e.target.value);
window.addEventListener('load', () => setScale(scale));

let mode = 'side';
function setMode(m) {
  mode = m;
  all('[data-mode]').forEach((b) => {
    b.classList.toggle('on', b.dataset.mode === m);
  });
  all('.side').forEach((e) => {
    e.style.display = m === 'side' ? 'flex' : 'none';
  });
  all('.flk').forEach((e) => {
    e.style.display = m === 'flicker' ? 'flex' : 'none';
  });
}
all('[data-mode]').forEach((b) => {
  b.onclick = () => setMode(b.dataset.mode);
});
setMode('side');

setInterval(() => {
  if (mode !== 'flicker') return;
  all('.flick').forEach((f) => {
    const b = f.querySelectorAll('img')[1];
    const hide = b.style.visibility !== 'hidden';
    b.style.visibility = hide ? 'hidden' : 'visible';
    f.previousElementSibling.textContent = hide ? 'POSITIVE' : 'UNTRIAGED';
    f.parentElement.className = hide ? 'col p' : 'col u';
  });
}, 700);

const z = document.querySelector('.zoom');
all('.col img').forEach((i) => {
  i.onclick = () => {
    z.innerHTML = '';
    const c = i.cloneNode();
    c.style.width = '';
    z.appendChild(c);
    z.style.display = 'block';
  };
});
z.onclick = () => {
  z.style.display = 'none';
};
document.getElementById('sum').textContent =
  all('.pair').length + ' pairs (read-only; triage via gold_api.py)';
"""


def render(entries, title):
    out = [
        f"<!doctype html><html><head><meta charset=utf-8>"
        f"<title>{html.escape(title)}</title><style>{CSS}</style></head>"
        f"<body><header><h1>{html.escape(title)}</h1>"
        f"<button data-mode=side>Side by side</button>"
        f"<button data-mode=flicker>Flicker</button>"
        f"<label>Zoom <select id=scale><option value=0.25>25%</option>"
        f"<option value=0.35 selected>35%</option><option value=0.5>50%"
        f"</option><option value=1>100%</option></select></label>"
        f"<span class=summary id=sum></span></header><main>"
    ]
    for i, e in enumerate(entries):
        t = html.escape(e["test"], quote=True)
        unt_url = html.escape(e["unt_url"], quote=True)
        pos_url = html.escape(e["pos_url"], quote=True)
        top_ae_str = fmt_ae(e["ae"])
        content_fallback = "bbox sizes differ" if e["positive"] else "-"
        content_ae_str = fmt_ae(e["content_ae"], fallback=content_fallback)
        out.append(
            f"<section class=pair id=p{i} data-test='{t}' "
            f"data-digest='{html.escape(e['untriaged'], quote=True)}' "
            f"data-corpus='{html.escape(e['corpus'], quote=True)}'>"
            f"<h2>{t}</h2><div class=meta>"
            f"<span>Untriaged</span><span><code>{e['untriaged']}</code> "
            f"({html.escape(e['untriaged_label'])}) · "
            f"<a href='{unt_url}' target=_blank>open in Gold</a></span>"
            + (
                f"<span>Positive</span><span><code>{e['positive']}</code> "
                f"({html.escape(e['positive_label'])}) · "
                f"<a href='{pos_url}' target=_blank>open in Gold</a>"
                f"</span>"
                if e["positive"]
                else "<span>Positive</span><span>none (new test or no "
                "positive found)</span>"
            )
            + f"<span>Size</span><span>{e['pos_dims']} → {e['unt_dims']}</span>"
            f"<span>Content bbox</span><span>{e['pos_bbox']} → "
            f"{e['unt_bbox']}</span>"
            f"<span>Diff (top-aligned)</span><span>{top_ae_str}</span>"
            f"<span>Diff (content-aligned)</span><span>{content_ae_str}</span>"
            + (
                f"<span>Exact diff</span><span>{e['exact']['count']} px "
                f"changed at all, by up to {e['exact']['max_delta']}/255"
                + (
                    f", in {e['exact']['region']}"
                    if e["exact"]["region"]
                    else ""
                )
                + "</span>"
                if e.get("exact")
                else ""
            )
            + "</div>"
        )
        ex = e.get("exact")
        if e.get("flaky"):
            out.append(
                "<div class='note warn'>FLAKY: test also passed on retry in "
                "the same build (timing race or @Batch/CachedFlag state leak) "
                "— do NOT approve as positive; triage negative or fix the "
                "test.</div>"
            )
        if e.get("at_head") is False:
            out.append(
                "<div class='note warn'>NOT AT HEAD: main-branch trace moved "
                "to another digest after this failure (reverted culprit or "
                "flake) — do NOT approve as positive.</div>"
            )
        if ex and ex["count"] and str(e["ae"]).split()[0] in ("0", "0.0"):
            out.append(
                "<div class='note warn'>No difference at 1% fuzz, but "
                f"{ex['count']} px changed by up to {ex['max_delta']}/255, "
                "too little to see side by side. See “Every changed pixel” "
                "and the zoomed region below.</div>"
            )
        if e.get("note"):
            out.append(f"<div class=note>{html.escape(e['note'])}</div>")
        if not e["positive"]:
            out.append(
                f"<div class='imgs side'><div class='col u'>"
                f"<div class=lbl>Untriaged (no positive)</div>"
                f"<img src='{e['unt_b64']}'></div></div>"
                f"<div class='imgs flk' style='display:none'>"
                f"<div class='col u'>"
                f"<div class=lbl>Untriaged (no positive)</div>"
                f"<img class=reuse-u></div></div></section>"
            )
            continue
        ex = e["exact"]
        out.append(
            f"<div class='imgs side'>"
            f"<div class='col p'><div class=lbl>Positive</div>"
            f"<img src='{e['pos_b64']}'></div>"
            f"<div class='col u'><div class=lbl>Untriaged</div>"
            f"<img src='{e['unt_b64']}'></div>"
            f"<div class='col d'><div class=lbl>Diff (1% fuzz)</div>"
            f"<img src='{e['diff_b64']}'></div>"
            + (
                f"<div class='col d'><div class=lbl>Every changed pixel</div>"
                f"<img src='{e['overlay_b64']}'></div>"
                if e["overlay_b64"]
                else ""
            )
            + "</div>"
        )
        if e["zoom_b64"]:
            z = ex["zoom"]
            out.append(
                f"<div class='imgs side zoomrow'>"
                f"<div class='col p'><div class=lbl>Positive, changed region "
                f"×{z['factor']}</div><img class=fixed "
                f"src='{e['zoom_b64']['pos']}'></div>"
                f"<div class='col u'><div class=lbl>Untriaged, changed region "
                f"×{z['factor']}</div><img class=fixed "
                f"src='{e['zoom_b64']['unt']}'></div>"
                f"<div class='col d'><div class=lbl>Changed pixels</div>"
                f"<img class=fixed src='{e['zoom_b64']['mask']}'></div></div>"
            )
        flick_html = (
            f"<div class=flick data-h={e['max_h']} data-same=1><img><img></div>"
            if e.get("same_dims")
            else f"<div class=flick data-h={e['max_h']}>"
            f"<img src='{e['pos_pad_b64']}'><img src='{e['unt_pad_b64']}'>"
            f"</div>"
        )
        out.append(
            f"<div class='imgs flk' style='display:none'>"
            f"<div class='col u'><div class=lbl>UNTRIAGED</div>"
            f"{flick_html}</div></div></section>"
        )
    out.append(
        f"</main><div class=zoom></div><script>{JS}</script></body></html>"
    )
    return "".join(out)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawTextHelpFormatter
    )
    ap.add_argument("manifest")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--title", default="Skia Gold triage")
    ap.add_argument("--cache-dir", default="/tmp/gold-triage-cache")
    ap.add_argument(
        "--internal",
        action="store_true",
        help="Link to and fetch from chrome-gold.skia.org",
    )
    a = ap.parse_args()
    global GOLD
    GOLD = INTERNAL if a.internal else PUBLIC
    os.makedirs(a.cache_dir, exist_ok=True)
    os.makedirs(os.path.dirname(os.path.abspath(a.output)), exist_ok=True)
    with open(a.manifest, encoding="utf-8") as f:
        manifest = json.load(f)

    entries = []
    with tempfile.TemporaryDirectory(prefix="gold-rep-") as tmpdir:
        for i, m in enumerate(manifest):
            corpus = m.get("corpus", "android-render-tests")
            cl = m.get("cl")
            crs = m.get("crs", "gerrit")
            unt = fetch(m["untriaged"], a.cache_dir)
            if not m.get("positive"):
                uw, uh = dims(unt)
                entries.append(
                    {
                        **m,
                        "positive": None,
                        "corpus": corpus,
                        "untriaged_label": m.get(
                            "untriaged_label", "untriaged"
                        ),
                        "positive_label": "",
                        "unt_url": detail_url(
                            m["test"], corpus, m["untriaged"], cl=cl, crs=crs
                        ),
                        "pos_url": "",
                        "pos_dims": "-",
                        "unt_dims": f"{uw}x{uh}",
                        "pos_bbox": "-",
                        "unt_bbox": "-",
                        "ae": "-",
                        "content_ae": "-",
                        "max_h": uh,
                        "unt_b64": b64(unt),
                    }
                )
                print(
                    f"[{i + 1}/{len(manifest)}] {m['test']}: no positive",
                    file=sys.stderr,
                )
                continue
            pos = fetch(m["positive"], a.cache_dir)
            d = diff_metrics(pos, unt, tmpdir, prefix=f"{i}_")
            pw, ph = dims(pos)
            uw, uh = dims(unt)
            same_dims = (pw, ph) == (uw, uh)
            ex = d["exact"]
            zoom = ex["zoom"] or {}
            entries.append(
                {
                    **m,
                    "corpus": corpus,
                    "untriaged_label": m.get("untriaged_label", "untriaged"),
                    "positive_label": m.get("positive_label", "positive"),
                    "unt_url": detail_url(
                        m["test"], corpus, m["untriaged"], cl=cl, crs=crs
                    ),
                    "pos_url": detail_url(
                        m.get("positive_test", m["test"]), corpus, m["positive"]
                    ),
                    "pos_dims": f"{pw}x{ph}",
                    "unt_dims": f"{uw}x{uh}",
                    "pos_bbox": d["pos_bbox"],
                    "unt_bbox": d["unt_bbox"],
                    "ae": d["top_ae"],
                    "content_ae": d["content_ae"],
                    "exact": ex,
                    "max_h": max(ph, uh),
                    "same_dims": same_dims,
                    "pos_b64": b64(pos),
                    "unt_b64": b64(unt),
                    "diff_b64": b64(d["diff"]),
                    "pos_pad_b64": "" if same_dims else b64(d["pos_pad"]),
                    "unt_pad_b64": "" if same_dims else b64(d["unt_pad"]),
                    "overlay_b64": b64(ex["overlay"]) if ex["overlay"] else "",
                    "zoom_b64": {
                        k: b64(zoom[k])
                        for k in ("pos", "unt", "mask")
                        if k in zoom
                    },
                }
            )
            print(
                f"[{i + 1}/{len(manifest)}] {m['test']}: {pw}x{ph} -> "
                f"{uw}x{uh}, AE {d['top_ae']}, exact {ex['count']} px "
                f"(max delta {ex['max_delta']}/255) in {ex['region']}",
                file=sys.stderr,
            )

    with open(a.output, "w", encoding="utf-8") as f:
        f.write(render(entries, a.title))
    print(f"Wrote {os.path.abspath(a.output)}")


if __name__ == "__main__":
    main()
