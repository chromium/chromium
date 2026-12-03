#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""CLI for the Chrome Skia Gold JSON API (read, download, guarded triage).

Reads (public instance by default, no auth needed):
  gold_api.py digests <test>
  gold_api.py details <test> <digest> [--cl 1234]
  gold_api.py details --manifest links.json [--cl 1234]
  gold_api.py download <digest> <out.png>
  gold_api.py --internal ...    # chrome-gold.skia.org (Google accounts only)

Triage (externally visible write; needs explicit user approval):
  gold_api.py triage <test> <digest> positive --dry-run        # print payload
  gold_api.py triage <test> <digest> positive --yes            # really send
  gold_api.py triage <test> <digest> positive --cl 1234 --yes  # CL baseline
  gold_api.py triage --manifest manifest.json positive --yes   # batch triage

Without --cl the triage goes to the main (primary) baseline. Digests that
only appeared on a CQ/tryjob run should be triaged against that CL.
"""

import argparse
from concurrent import futures
import functools
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Any
import urllib.error
import urllib.parse
import urllib.request

INTERNAL = "https://chrome-gold.skia.org"
PUBLIC = "https://chrome-public-gold.skia.org"
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
DIGEST_RE = re.compile(r"^[0-9a-f]{32}$")
STATUSES = ("positive", "negative", "untriaged")


def luci_auth_bin():
    found = shutil.which("luci-auth")
    if found:
        return found
    sys.exit("luci-auth not found on PATH (it ships with depot_tools)")


@functools.lru_cache(maxsize=1)
def get_auth_token():
    try:
        return (
            subprocess.check_output(
                [
                    luci_auth_bin(),
                    "token",
                    "-scopes",
                    "https://www.googleapis.com/auth/userinfo.email",
                ]
            )
            .decode()
            .strip()
        )
    except subprocess.CalledProcessError as e:
        sys.exit(
            f"luci-auth token failed ({e.returncode}); run "
            "`luci-auth login -scopes "
            "https://www.googleapis.com/auth/userinfo.email`"
        )


def request(url, payload=None, auth=True, attempts=3) -> dict[str, Any]:
    headers = {}
    data = None
    if auth:
        headers["Authorization"] = f"Bearer {get_auth_token()}"
    if payload is not None:
        headers["Content-Type"] = "application/json"
        data = json.dumps(payload).encode()
    can_retry = not url.endswith("/triage")
    for attempt in range(1, attempts + 1):
        req = urllib.request.Request(url, data=data, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                body = resp.read()
                parsed = json.loads(body.decode()) if body.strip() else {}
                return parsed if isinstance(parsed, dict) else {}
        except urllib.error.HTTPError as e:
            body = e.read().decode(errors="replace")[:2000]
            if e.code >= 500 and attempt < attempts and can_retry:
                time.sleep(2 * attempt)
                continue
            sys.exit(f"HTTP {e.code} from {url}\n{body}")
        except (urllib.error.URLError, TimeoutError) as e:
            if attempt < attempts and can_retry:
                time.sleep(2 * attempt)
                continue
            sys.exit(f"Request to {url} failed: {getattr(e, 'reason', e)}")
    raise AssertionError("unreachable")


def grouping(test, corpus):
    return {"name": test, "source_type": corpus}


def get_digests(host, test, corpus, auth):
    q = urllib.parse.quote(f"name={test}&source_type={corpus}", safe="")
    return request(f"{host}/json/v2/digests?grouping={q}", auth=auth)


def get_details(host, test, digest, corpus, auth, cl=None, crs="gerrit"):
    """Digest details; with cl, status reflects that CL's baseline."""
    body = {"grouping": grouping(test, corpus), "digest": digest}
    if cl:
        body["changelist_id"] = str(cl)
        body["crs"] = crs
    return request(f"{host}/json/v2/details", body, auth=auth)


def _has_split_this_runs(recent):
    """Returns True if 'this' appears in >= 2 separate contiguous runs."""
    runs = 0
    in_this = False
    for entry in recent:
        if entry == "this":
            if not in_this:
                runs += 1
                in_this = True
        else:
            in_this = False
    return runs >= 2


def summarize_traces(traces_obj):
    """Summarizes non-ignored main-branch trace history for digest index 0."""
    if not isinstance(traces_obj, dict):
        return None
    legend = traces_obj.get("digests") or []
    raw_traces = traces_obj.get("traces") or []
    active = [
        tr for tr in raw_traces if (tr.get("params") or {}).get("ignore") != "1"
    ]
    out_traces = []
    on_main = False
    for tr in active:
        params = tr.get("params") or {}
        vals = [
            v for v in (tr.get("data") or []) if isinstance(v, int) and v >= 0
        ]
        if not vals:
            continue
        if 0 in vals:
            on_main = True
        recent = []
        for v in vals[-8:]:
            if v == 0:
                recent.append("this")
            elif 0 <= v < len(legend):
                recent.append(legend[v].get("status") or f"other:{v}")
            else:
                recent.append(f"other:{v}")
        cfg = {
            k: params[k]
            for k in ("model", "sdk_version", "device_id", "os")
            if k in params
        }
        out_traces.append(
            {
                "config": cfg,
                "recent": recent,
                "at_head": recent[-1] == "this",
            }
        )
    if not out_traces:
        return {
            "on_main": False,
            "at_head": False,
            "flaky_on_main": False,
            "traces": [],
        }
    return {
        "on_main": on_main,
        "at_head": any(t["at_head"] for t in out_traces),
        "flaky_on_main": any(
            _has_split_this_runs(t["recent"]) for t in out_traces
        ),
        "traces": out_traces,
    }


def summarize_details(res, full=False, fallback=None):
    """Formats a /json/v2/details response and warns if outside Gold window."""
    fb = fallback or {}
    d = res.get("digest") or {}
    if not d.get("status"):
        ident_parts = [
            p
            for p in (
                d.get("test") or fb.get("test"),
                d.get("digest") or fb.get("digest"),
            )
            if p
        ]
        ident = f" for {' / '.join(ident_parts)}" if ident_parts else ""
        print(
            f"warning: empty details{ident}; the digest is probably outside "
            "Gold's current window (or the test/corpus is wrong). "
            "Its triage status is unknown.",
            file=sys.stderr,
        )
    if full:
        return res
    out = {
        "digest": d.get("digest") or fb.get("digest"),
        "test": d.get("test") or fb.get("test"),
        "status": d.get("status") or None,
        "paramset": d.get("paramset"),
        "triage_history": d.get("triage_history"),
    }
    if fb.get("corpus"):
        out["corpus"] = fb["corpus"]
    # Gold's own closest positive/negative, when it computed one.
    refs = d.get("refDiffs") or {}
    out["closest"] = {
        label: {
            k: ref.get(k)
            for k in (
                "digest",
                "pixelDiffPercent",
                "dimDiffer",
                "combinedMetric",
            )
        }
        for label, ref in refs.items()
        if ref
    }
    trace_summary = summarize_traces(d.get("traces"))
    if trace_summary is not None:
        out["trace_summary"] = trace_summary
    return out


def check_digest(digest):
    if not DIGEST_RE.match(digest or ""):
        sys.exit(f"Not a Gold digest (32 hex chars): {digest!r}")
    return digest


def load_manifest_items(path, default_corpus):
    """Reads [{test, untriaged|digest, corpus?, cl?, crs?}] and deduplicates."""
    with open(path) as f:
        raw = json.load(f)
    if not isinstance(raw, list) or not raw:
        sys.exit(f"Manifest {path!r} must be a non-empty JSON list")
    items = []
    seen = set()
    for i, entry in enumerate(raw):
        test = entry.get("test")
        digest = entry.get("untriaged") or entry.get("digest")
        if not test or not digest:
            sys.exit(
                f"Manifest entry {i} missing 'test' or 'untriaged'/'digest'"
            )
        check_digest(digest)
        corpus = entry.get("corpus") or default_corpus
        key = (test, corpus, digest)
        if key in seen:
            continue
        seen.add(key)
        items.append(
            {
                "test": test,
                "corpus": corpus,
                "digest": digest,
                "cl": entry.get("cl"),
                "crs": entry.get("crs") or "gerrit",
            }
        )
    return items


def send_triage(host, payload, assume_yes):
    """Sends a triage after confirmation; exits unless Gold reports ok."""
    if not assume_yes:
        if not sys.stdin.isatty():
            sys.exit("Refusing to triage non-interactively without --yes")
        if input("Send this triage? [y/N] ").strip().lower() != "y":
            sys.exit("Aborted")
    res = request(f"{host}/json/v3/triage", payload)
    status = res.get("status")
    if status != "ok":
        sys.exit(
            f"Triage NOT applied (status={status!r}):\n"
            + json.dumps(res, indent=2)
        )
    return res


def download_image(host, digest, output_path):
    url = f"{host}/img/images/{digest}.png"
    try:
        with urllib.request.urlopen(url, timeout=60) as resp:
            data = resp.read()
            ctype = resp.headers.get("Content-Type", "")
    except urllib.error.HTTPError as e:
        sys.exit(f"HTTP {e.code} downloading {url}")
    except (urllib.error.URLError, TimeoutError) as e:
        sys.exit(f"Failed downloading {url}: {getattr(e, 'reason', e)}")
    if not data.startswith(PNG_MAGIC):
        sys.exit(f"{url} did not return a PNG (Content-Type: {ctype})")
    out_dir = os.path.dirname(os.path.abspath(output_path)) or "."
    os.makedirs(out_dir, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(prefix=".gold-", suffix=".png", dir=out_dir)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        os.replace(tmp_path, output_path)
    except BaseException:
        if os.path.exists(tmp_path):
            os.unlink(tmp_path)
        raise


def triage_deltas_payload(deltas, cl, crs):
    payload: dict[str, Any] = {"deltas": deltas}
    if cl:
        payload["changelist_id"] = str(cl)
        payload["crs"] = crs
    return payload


def build_batch_triage_payload(
    host, items, target_status, auth, cl, crs, dry_run=False
):
    """Builds a multi-delta triage payload, skipping already-triaged items."""
    manifest_cls = {str(it["cl"]) for it in items if it.get("cl")}
    if manifest_cls and not cl:
        cl_list = ", ".join(sorted(manifest_cls))
        sys.exit(
            f"Manifest entries belong to CL {cl_list}; pass --cl explicitly "
            "to avoid triaging tryjob digests onto the MAIN baseline"
        )
    if manifest_cls and manifest_cls != {str(cl)}:
        cl_list = ", ".join(sorted(manifest_cls))
        sys.exit(f"Manifest CLs ({cl_list}) do not match --cl {cl}")
    if dry_run:
        deltas = [
            {
                "grouping": grouping(it["test"], it["corpus"]),
                "digest": it["digest"],
                "label_before": "<fetched via details at send time>",
                "label_after": target_status,
            }
            for it in items
        ]
        return triage_deltas_payload(deltas, cl, crs)

    if auth:
        get_auth_token()

    def fetch_status(it):
        res = get_details(
            host, it["test"], it["digest"], it["corpus"], auth, cl, crs
        )
        status = (res.get("digest") or {}).get("status")
        if not status:
            sys.exit(
                f"Cannot triage {it['digest']} ({it['test']}): empty status "
                "from details (outside Gold window or wrong corpus)"
            )
        return status

    with futures.ThreadPoolExecutor(max_workers=min(8, len(items))) as pool:
        statuses = list(pool.map(fetch_status, items))

    deltas = []
    for it, current in zip(items, statuses):
        if current == target_status:
            print(
                f"Skipping {it['digest']} ({it['test']}): already {current}",
                file=sys.stderr,
            )
            continue
        deltas.append(
            {
                "grouping": grouping(it["test"], it["corpus"]),
                "digest": it["digest"],
                "label_before": current,
                "label_after": target_status,
            }
        )
    if not deltas:
        return None
    return triage_deltas_payload(deltas, cl, crs)


def main():
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawTextHelpFormatter
    )
    p.add_argument(
        "--internal",
        action="store_true",
        help=f"Use {INTERNAL} (Google accounts only) instead of {PUBLIC}",
    )
    sub = p.add_subparsers(dest="action", required=True)

    s = sub.add_parser("digests", help="List digests for a test")
    s.add_argument("test")
    s.add_argument("--corpus", default="android-render-tests")

    s = sub.add_parser("details", help="Digest status, paramset, history")
    s.add_argument("test", nargs="?")
    s.add_argument("digest", nargs="?")
    s.add_argument(
        "--manifest",
        help="JSON list of {test, untriaged|digest, corpus?} items",
    )
    s.add_argument("--corpus", default="android-render-tests")
    s.add_argument("--cl", help="Changelist ID; check status on CL baseline")
    s.add_argument("--crs", default="gerrit")
    s.add_argument(
        "--full", action="store_true", help="Print full JSON incl. traces"
    )

    s = sub.add_parser("download", help="Download image by digest")
    s.add_argument("digest")
    s.add_argument("output")

    s = sub.add_parser("triage", help="Triage one or more digests (guarded)")
    s.add_argument(
        "target",
        nargs="+",
        metavar="args",
        help="<test> <digest> <status>, or <status> with --manifest",
    )
    s.add_argument(
        "--manifest",
        help="JSON list of {test, untriaged|digest, corpus?} items",
    )
    s.add_argument("--corpus", default="android-render-tests")
    s.add_argument("--cl", help="Changelist ID; triage on the CL baseline")
    s.add_argument("--crs", default="gerrit")
    s.add_argument(
        "--dry-run", action="store_true", help="Print payload, do not send"
    )
    s.add_argument(
        "--yes", action="store_true", help="Send without the interactive prompt"
    )

    a = p.parse_args()
    host = INTERNAL if a.internal else PUBLIC
    # Reads on the public instance need no auth; triage always does.
    auth = a.internal or a.action == "triage"

    if a.action == "digests":
        res = get_digests(host, a.test, a.corpus, auth)
        res["digests"] = res.get("digests") or []
        if not res["digests"]:
            print(
                f"warning: no digests for {a.test!r} in corpus "
                f"{a.corpus!r}; check --corpus and the test name",
                file=sys.stderr,
            )
        print(json.dumps(res, indent=2))
    elif a.action == "details":
        if a.manifest:
            if a.test or a.digest:
                p.error("do not pass positional test/digest with --manifest")
            items = load_manifest_items(a.manifest, a.corpus)
            if auth:
                get_auth_token()

            def fetch_one(it):
                cl = a.cl or it.get("cl")
                crs = a.crs if a.cl else it.get("crs", a.crs)
                raw = get_details(
                    host, it["test"], it["digest"], it["corpus"], auth, cl, crs
                )
                return summarize_details(raw, full=a.full, fallback=it)

            with futures.ThreadPoolExecutor(
                max_workers=min(8, len(items))
            ) as pool:
                out = list(pool.map(fetch_one, items))
            print(json.dumps(out, indent=2))
        else:
            if not (a.test and a.digest):
                p.error("pass <test> <digest> or --manifest")
            check_digest(a.digest)
            res = get_details(
                host, a.test, a.digest, a.corpus, auth, a.cl, a.crs
            )
            print(
                json.dumps(
                    summarize_details(
                        res,
                        full=a.full,
                        fallback={"test": a.test, "digest": a.digest},
                    ),
                    indent=2,
                )
            )
    elif a.action == "download":
        check_digest(a.digest)
        download_image(host, a.digest, a.output)
        print(f"Downloaded {a.digest} to {a.output}")
    elif a.action == "triage":
        if a.manifest:
            if len(a.target) != 1:
                p.error("with --manifest, pass only <status> (e.g. positive)")
            status = a.target[0]
            items = load_manifest_items(a.manifest, a.corpus)
        else:
            if len(a.target) != 3:
                p.error("pass <test> <digest> <status> (or --manifest)")
            test, digest, status = a.target
            items = [
                {
                    "test": test,
                    "corpus": a.corpus,
                    "digest": check_digest(digest),
                }
            ]
        if status not in STATUSES:
            p.error(f"invalid status {status!r}; choose from {STATUSES}")
        payload = build_batch_triage_payload(
            host, items, status, auth, a.cl, a.crs, dry_run=a.dry_run
        )
        target = f"CL {a.cl} ({a.crs})" if a.cl else "MAIN baseline"
        if payload is None:
            print(f"All {len(items)} digest(s) already {status} ({target}).")
            return
        print(f"POST {host}/json/v3/triage  -> {target}")
        print(json.dumps(payload, indent=2))
        if a.dry_run:
            print("(dry run, nothing sent)")
            return
        send_triage(host, payload, a.yes)
        n = len(payload["deltas"])
        print(
            f"Triage OK: {n} digest(s) -> {status} ({target}). "
            "Verify with `details`."
        )


if __name__ == "__main__":
    main()
