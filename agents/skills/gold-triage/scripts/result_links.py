#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Lists the Skia Gold images behind one or more builds' failed pixel tests.

Reads the Gold triage links from each failed test result in ResultDB and prints
one JSON object per distinct (test, corpus, digest):

  result_links.py 8666764279585055985              # CI or CQ Buildbucket ID
  result_links.py 8666764279585055985 86667642...  # merge across builds
  result_links.py --json results.json              # saved QueryTestResults JSON

Where Gold links live depends on the harness and run type:
- Android/GPU CI builds put `/detail?...&digest=...` links in `summaryHtml`.
- Desktop C++ `SkiaGoldPixelDiff` (`gtest-pixeltests`) logs the `/detail?...`
  links in the result's `snippet` / `Test Log` text artifact.
- Android/GPU CQ tryjobs put only `/cl/gerrit/<cl>` in `summaryHtml`, name the
  failing test in `Test Log` / `testId`, and log the per-digest `/detail?...`
  URL from `goldctl` to the Swarming shard stdout.

When a digest is exonerated in ResultDB or appears across multiple CLs (or CI),
single-CL `"cl"` pinning is omitted (`"exonerated": true` / `"cls": [...]` are
recorded instead) so ToT failures stay aimed at the `main` baseline.
Only results with status FAIL are used; results of the same digest are merged.
Needs `prpc` (depot_tools) on PATH unless --json is given.
"""

import argparse
import base64
from concurrent import futures
import html
import json
import re
import shutil
import subprocess
import sys
from typing import Any
import urllib.error
import urllib.parse
import urllib.request

# Matches href=... with or without quotes; the harness emits unquoted hrefs.
HREF_RE = re.compile(r"""href=["']?([^"'\s>]+)""")
DETAIL_URL_RE = re.compile(
    r"""https://chrome(?:-public)?-gold\.skia\.org/detail\?[^\s"'<>]+"""
)
GOLD_HOST_RE = re.compile(r"^https://chrome(-public)?-gold\.skia\.org/")
CL_LINK_RE = re.compile(
    r"^https://chrome(?:-public)?-gold\.skia\.org/cl/([^/?#]+)/([^/?#]+)"
)
CL_QUERY_RE = re.compile(r"([?&])(?:changelist_id|crs)=[^&#]*")
RENDER_TEST_RE = re.compile(
    r"Skia Gold reported failure for RenderTest (\S+?)\.?(?:\s|$)"
)
TASK_RE = re.compile(r"invocations/task-([a-z0-9.-]+)-([0-9a-f]+)/")
RESULT_INV_RE = re.compile(r"^(invocations/[^/]+)/tests/")
HEAD_ARTIFACT_BYTES = 65536
TAIL_ARTIFACT_BYTES = 262144
MAX_STREAM_BYTES = 16 * 1024 * 1024


def prpc_bin():
    prpc = shutil.which("prpc")
    if not prpc:
        sys.exit("prpc not found on PATH (it ships with depot_tools)")
    return prpc


def prpc_call(host, method, req, timeout=60):
    """Calls a pRPC method and returns the parsed JSON response."""
    try:
        out = subprocess.run(
            [prpc_bin(), "call", host, method],
            input=json.dumps(req),
            capture_output=True,
            text=True,
            check=True,
            timeout=timeout,
        ).stdout
    except subprocess.TimeoutExpired:
        sys.exit(f"{method} timed out after {timeout}s")
    except subprocess.CalledProcessError as e:
        sys.exit(f"{method} failed ({e.returncode}): {e.stderr.strip()}")
    return json.loads(out or "{}")


def query_exonerated_test_ids(build_id):
    """Returns the set of exonerated testIds in a build."""
    req: dict[str, Any] = {
        "invocations": [f"invocations/build-{build_id}"],
        "pageSize": 1000,
    }
    exonerated = set()
    while True:
        page = prpc_call(
            "results.api.luci.app",
            "luci.resultdb.v1.ResultDB.QueryTestExonerations",
            req,
        )
        for e in page.get("testExonerations", []):
            if e.get("testId"):
                exonerated.add((e["testId"], e.get("variantHash", "")))
        token = page.get("nextPageToken")
        if not token:
            return exonerated
        req["pageToken"] = token


def query_results(build_id):
    """Returns the build's results for variants with unexpected results."""
    exonerated = query_exonerated_test_ids(build_id)
    req: dict[str, Any] = {
        "invocations": [f"invocations/build-{build_id}"],
        "predicate": {"expectancy": "VARIANTS_WITH_UNEXPECTED_RESULTS"},
        "readMask": {
            "paths": [
                "name",
                "test_id",
                "variant_hash",
                "status",
                "summary_html",
            ]
        },
        "pageSize": 1000,
    }
    results = []
    while True:
        page = prpc_call(
            "results.api.luci.app",
            "luci.resultdb.v1.ResultDB.QueryTestResults",
            req,
        )
        for r in page.get("testResults", []):
            r["_build_id"] = str(build_id)
            if (r.get("testId"), r.get("variantHash", "")) in exonerated:
                r["_exonerated"] = True
            results.append(r)
        token = page.get("nextPageToken")
        if not token:
            return results
        req["pageToken"] = token


def read_head_and_tail(resp):
    """Reads an artifact stream, keeping head + tail if larger than budget."""
    budget = HEAD_ARTIFACT_BYTES + TAIL_ARTIFACT_BYTES
    head = bytearray()
    tail = bytearray()
    total = 0
    while total < MAX_STREAM_BYTES:
        chunk = resp.read(65536)
        if not chunk:
            break
        total += len(chunk)
        if len(head) < HEAD_ARTIFACT_BYTES:
            need = HEAD_ARTIFACT_BYTES - len(head)
            head.extend(chunk[:need])
            chunk = chunk[need:]
        if chunk:
            tail.extend(chunk)
            if len(tail) > TAIL_ARTIFACT_BYTES:
                del tail[: len(tail) - TAIL_ARTIFACT_BYTES]
    combined = (
        bytes(head + tail) if total > budget else bytes(head) + bytes(tail)
    )
    return combined.decode("utf-8", errors="replace")


def fetch_result_artifacts(build_ids, result_names):
    """Returns {result_name: combined text} for Test Log / snippet artifacts."""
    if not build_ids or not result_names:
        return {}
    wanted = set(result_names)
    # Scope QueryArtifacts to the direct Swarming task invocations of the
    # unresolved results instead of traversing whole build invocation graphs.
    task_invs = sorted(
        {
            m.group(1)
            for name in wanted
            if (m := RESULT_INV_RE.match(name)) is not None
        }
    )
    all_invs = task_invs or [f"invocations/build-{b}" for b in build_ids]
    follow_included = not bool(task_invs)

    to_fetch = []
    for start in range(0, len(all_invs), 20):
        batch = all_invs[start : start + 20]
        req: dict[str, Any] = {
            "invocations": batch,
            "predicate": {
                "followEdges": {
                    "includedInvocations": follow_included,
                    "testResults": True,
                },
                "testResultPredicate": {
                    "expectancy": "VARIANTS_WITH_UNEXPECTED_RESULTS"
                },
                "artifactIdRegexp": "Test Log|snippet",
            },
            "readMask": {"paths": ["name", "artifact_id", "fetch_url"]},
            "pageSize": 1000,
        }
        while True:
            page = prpc_call(
                "results.api.luci.app",
                "luci.resultdb.v1.ResultDB.QueryArtifacts",
                req,
            )
            for art in page.get("artifacts", []):
                parent = art.get("name", "").rsplit("/artifacts/", 1)[0]
                if parent in wanted and art.get("fetchUrl"):
                    to_fetch.append((parent, art["fetchUrl"]))
            token = page.get("nextPageToken")
            if not token:
                break
            req["pageToken"] = token

    def download_one(item):
        parent, url = item
        if not url.startswith("https://"):
            return parent, ""
        try:
            with urllib.request.urlopen(url, timeout=30) as resp:
                return parent, read_head_and_tail(resp)
        except (urllib.error.URLError, TimeoutError):
            return parent, ""

    texts: dict[str, str] = {}
    if to_fetch:
        with futures.ThreadPoolExecutor(max_workers=8) as pool:
            for parent, text in pool.map(download_one, to_fetch):
                if text:
                    texts[parent] = texts.get(parent, "") + "\n" + text
    return texts


def fetch_swarming_stdout(swarming_host, task_id):
    """Fetches and base64-decodes the full stdout of a Swarming task."""
    offset = 0
    chunks = []
    while True:
        res = prpc_call(
            swarming_host,
            "swarming.v2.Tasks.GetStdout",
            {"task_id": task_id, "offset": offset},
        )
        encoded = res.get("output", "")
        if not encoded:
            break
        raw = base64.b64decode(encoded)
        if not raw:
            break
        chunks.append(raw)
        offset += len(raw)
    return b"".join(chunks).decode("utf-8", errors="replace")


def parse_gold_link(url):
    """Returns (instance, test, corpus, digest) for a Gold detail link."""
    url = html.unescape(url)
    m = GOLD_HOST_RE.match(url)
    if not m:
        return None
    query = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
    digest = (query.get("digest") or [None])[0]
    grouping = urllib.parse.parse_qs((query.get("grouping") or [""])[0])
    test = (grouping.get("name") or [None])[0]
    corpus = (grouping.get("source_type") or [None])[0]
    if not (digest and test and corpus):
        return None
    instance = "public" if m.group(1) else "internal"
    return instance, test, corpus, digest


def parse_gold_cl(url):
    """Returns (cl, crs) from a Gold /detail or /cl/<crs>/<cl> URL, or None."""
    url = html.unescape(url)
    if not GOLD_HOST_RE.match(url):
        return None
    m = CL_LINK_RE.match(url)
    if m:
        return m.group(2), m.group(1)
    query = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
    cl = (query.get("changelist_id") or [None])[0]
    if cl:
        crs = (query.get("crs") or ["gerrit"])[0]
        return cl, crs
    return None


def strip_cl_query(url):
    """Removes changelist_id and crs query params from a Gold /detail URL."""
    cleaned = CL_QUERY_RE.sub(r"\1", url)
    cleaned = re.sub(r"\?&+", "?", cleaned)
    cleaned = re.sub(r"&{2,}", "&", cleaned)
    return cleaned.rstrip("?&")


def extract_urls(text):
    """Extracts candidate URLs from HTML hrefs and plain-text logs."""
    seen = []
    for url in HREF_RE.findall(text or "") + DETAIL_URL_RE.findall(text or ""):
        clean = html.unescape(url).rstrip(".,);]")
        if clean not in seen:
            seen.append(clean)
    return seen


def test_id_leaf(test_id):
    """Extracts the short test case leaf from a ResultDB testId."""
    leaf = (test_id or "").rsplit("/", 1)[-1].rsplit("#", 1)[-1]
    return leaf.rsplit(".", 1)[-1]


def add_link(images, result, url, cl_info=None, has_public_mirror=False):
    """Adds a parsed Gold detail link and result metadata into images."""
    parsed = parse_gold_link(url)
    if not parsed:
        return False
    instance, test, corpus, digest = parsed
    entry: dict[str, Any] = images.setdefault(
        (test, corpus, digest),
        {
            "test": test,
            "corpus": corpus,
            "digest": digest,
            "test_ids": [],
            "results": [],
            "links": {},
            "_cls": [],
            "_seen_ci": False,
        },
    )
    clean_url = html.unescape(url).rstrip(".,);]")
    entry["links"][instance] = clean_url
    if (
        has_public_mirror
        and instance == "internal"
        and "public" not in entry["links"]
        and not corpus.endswith("-internal")
    ):
        entry["links"]["public"] = clean_url.replace(
            "https://chrome-gold.skia.org/",
            "https://chrome-public-gold.skia.org/",
            1,
        )
    cl_pair = parse_gold_cl(clean_url) or cl_info
    if cl_pair:
        if cl_pair not in entry["_cls"]:
            entry["_cls"].append(cl_pair)
    else:
        entry["_seen_ci"] = True
    if result.get("_exonerated"):
        entry["exonerated"] = True
    if result.get("_flaky"):
        entry["flaky"] = True
    if result.get("testId") and result["testId"] not in entry["test_ids"]:
        entry["test_ids"].append(result["testId"])
    if result.get("name") and result["name"] not in entry["results"]:
        entry["results"].append(result["name"])
    if result.get("_build_id"):
        builds = entry.setdefault("builds", [])
        if result["_build_id"] not in builds:
            builds.append(result["_build_id"])
    return True


def finalize_entries(images: dict[tuple[str, str, str], dict[str, Any]]):
    """Resolves CL vs. main baseline attribution across merged results."""
    out = []
    for entry in sorted(
        images.values(), key=lambda e: (e["test"], e["digest"])
    ):
        cl_pairs = entry.pop("_cls", [])
        seen_ci = entry.pop("_seen_ci", False)
        is_exonerated = bool(entry.get("exonerated"))
        is_flaky = bool(entry.get("flaky"))
        if (
            len(cl_pairs) == 1
            and not is_exonerated
            and not is_flaky
            and not seen_ci
        ):
            entry["cl"], entry["crs"] = cl_pairs[0]
        else:
            if cl_pairs:
                entry["cls"] = sorted({cl for cl, _ in cl_pairs})
            links = entry.get("links")
            if isinstance(links, dict):
                entry["links"] = {
                    k: strip_cl_query(v) for k, v in links.items()
                }
        out.append(entry)
    return out


def collect(results, artifact_fetcher=None, stdout_fetcher=None):
    """Groups failed results by (test, corpus, digest)."""
    images: dict[tuple[str, str, str], dict[str, Any]] = {}
    passed_in_build = {
        (r.get("_build_id"), r.get("testId"), r.get("variantHash", ""))
        for r in results
        if r.get("status") == "PASS" and r.get("testId")
    }
    unresolved = []
    for r in results:
        if r.get("status") != "FAIL":
            continue
        if (
            r.get("_build_id"),
            r.get("testId"),
            r.get("variantHash", ""),
        ) in passed_in_build:
            r = {**r, "_flaky": True}
        summary = r.get("summaryHtml", "")
        urls = extract_urls(summary)
        cl_info = None
        has_public_cl = False
        matched = False
        for u in urls:
            cl_pair = parse_gold_cl(u)
            if cl_pair:
                cl_info = cl_pair
                hm = GOLD_HOST_RE.match(u)
                if hm and hm.group(1):
                    has_public_cl = True
            if add_link(images, r, u):
                matched = True
        if not matched:
            unresolved.append((r, cl_info, has_public_cl))

    if unresolved and artifact_fetcher:
        names = [r["name"] for r, _, _ in unresolved if r.get("name")]
        art_texts = artifact_fetcher(names)
        need_stdout = []
        for r, cl_info, has_public_cl in unresolved:
            text = art_texts.get(r.get("name", ""), "")
            matched = False
            for u in extract_urls(text):
                if add_link(images, r, u, cl_info, has_public_cl):
                    matched = True
            if matched:
                continue
            render_names = RENDER_TEST_RE.findall(text)
            if render_names or cl_info:
                need_stdout.append((r, cl_info, has_public_cl, render_names))
    else:
        need_stdout = [
            (r, cl_info, has_public_cl, [])
            for r, cl_info, has_public_cl in unresolved
            if cl_info
        ]

    if need_stdout and stdout_fetcher:
        by_shard: dict[tuple[str, str], list[Any]] = {}
        for item in need_stdout:
            m = TASK_RE.search(item[0].get("name", ""))
            if m:
                by_shard.setdefault((m.group(1), m.group(2)), []).append(item)
        for (host, task_id), shard_items in by_shard.items():
            stdout = stdout_fetcher(host, task_id)
            parsed_urls = [
                (u, p)
                for u in extract_urls(stdout)
                if (p := parse_gold_link(u)) is not None
            ]
            for r, cl_info, has_public_cl, render_names in shard_items:
                leaf = test_id_leaf(r.get("testId", ""))
                for u, (_, test, _, _) in parsed_urls:
                    if render_names:
                        if test in render_names:
                            add_link(images, r, u, cl_info, has_public_cl)
                    elif leaf and (
                        test == leaf
                        or test.startswith(leaf + "_")
                        or test.startswith(leaf + ".")
                    ):
                        add_link(images, r, u, cl_info, has_public_cl)

    return finalize_entries(images)


def main():
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawTextHelpFormatter
    )
    p.add_argument(
        "build_ids", nargs="*", metavar="build_id", help="Buildbucket build ID"
    )
    p.add_argument(
        "--json",
        help="Read a QueryTestResults/GetTestResult JSON response instead",
    )
    a = p.parse_args()
    if bool(a.build_ids) == bool(a.json):
        p.error("pass either one or more build_id values or --json")
    if a.json:
        with open(a.json) as f:
            data = json.load(f)
        results = data.get("testResults", [data] if "status" in data else [])
        images = collect(results)
    else:
        results = []
        for bid in a.build_ids:
            results.extend(query_results(bid))
        images = collect(
            results,
            artifact_fetcher=lambda names: fetch_result_artifacts(
                a.build_ids, names
            ),
            stdout_fetcher=fetch_swarming_stdout,
        )
    if not images:
        print(
            f"warning: no Gold links in {len(results)} results; the failures "
            "may not be Gold mismatches",
            file=sys.stderr,
        )
    print(json.dumps(images, indent=2))


if __name__ == "__main__":
    main()
