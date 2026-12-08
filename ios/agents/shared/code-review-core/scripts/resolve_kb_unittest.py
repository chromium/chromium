#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for `resolve_kb.py`."""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

import resolve_kb

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))

_LOCK_DIFF = (
    "--- a/ios/foo/bar.mm\n+++ b/ios/foo/bar.mm\n+  @synchronized(self) {\n"
)
_RULE_TEMPLATE = textwrap.dedent("""\
    ---
    name: {name}
    description: {description}
    rubric: safety
    severity: blocking
    ---

    **Rule.** {description}
    """)


def _write(path: pathlib.Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def _write_rule_group(
    metadata_dir: pathlib.Path, rule_rel: str, content_pattern: str
) -> None:
    """Writes a rule file and a `COMMON_METADATA` group that references it."""
    root = metadata_dir
    while not (root / "DIR_METADATA").is_file():
        root = root.parent
    _write(
        root / rule_rel,
        _RULE_TEMPLATE.format(
            name=pathlib.Path(rule_rel).stem, description="d"
        ),
    )
    _write(
        metadata_dir / "COMMON_METADATA",
        "agentic_review {\n  capability_groups {\n"
        f'    content_patterns: "{content_pattern}"\n'
        f'    rules: "{rule_rel}"\n  }}\n}}\n',
    )


def _make_checkout(root: pathlib.Path, *, with_git: bool = True) -> None:
    """Creates a minimal Chromium checkout with one forced iOS KB rule."""
    _write(root / "DIR_METADATA", "")
    if with_git:
        (root / ".git").mkdir(parents=True, exist_ok=True)
    (root / "agents/knowledge_base/rules").mkdir(parents=True)
    kb_dir = root / "ios/chrome/browser/intelligence/kb"
    _write(
        kb_dir / "general/no-locks.md",
        _RULE_TEMPLATE.format(
            name="ios/no-locks", description="Do not use locks in iOS code."
        ),
    )
    _write(
        kb_dir / "COMMON_METADATA",
        textwrap.dedent("""\
          agentic_review {
            capability_groups {
              path_expression: ".*\\\\.mm"
              content_patterns: "@synchronized"
              rules: "ios/chrome/browser/intelligence/kb/general/no-locks.md"
            }
          }
          """),
    )


def _write_ios_kb(root: pathlib.Path, rule_count: int, skill: str = "") -> None:
    """Writes an iOS KB with `rule_count` rules that all match `_LOCK_DIFF`.

    Replaces the fixture's `COMMON_METADATA`, optionally adding `skill` to the
    first group.
    """
    kb_rel = "ios/chrome/browser/intelligence/kb"
    groups = []
    for n in range(rule_count):
        rel = f"{kb_rel}/general/rule-{n}.md"
        _write(
            root / rel,
            _RULE_TEMPLATE.format(name=f"ios/rule-{n}", description="d"),
        )
        skill_line = (
            f'    review_capability_skills: "{skill}"\n'
            if skill and n == 0
            else ""
        )
        groups.append(
            "  capability_groups {\n"
            '    content_patterns: "@synchronized"\n'
            f'    rules: "{rel}"\n{skill_line}  }}\n'
        )
    _write(
        root / kb_rel / "COMMON_METADATA",
        "agentic_review {\n" + "".join(groups) + "}\n",
    )
    resolve_kb._METADATA_CACHE.clear()


def _render(root: pathlib.Path, diff: str, path_prefix: str = "", **kwargs):
    """Returns `(kb_texts, count)` from `render_kb_files` for `diff`."""
    kb_texts, count, _, _ = resolve_kb.render_kb_files(
        root, diff, "test", path_prefix=path_prefix, **kwargs
    )
    return kb_texts, count


class DetectCheckoutTest(unittest.TestCase):
    """Tests checkout detection for supported and rejected layouts."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = pathlib.Path(self._tmp.name).resolve()

    def tearDown(self):
        self._tmp.cleanup()

    # Tests that a gclient root resolves to `src`.
    def test_gclient_root(self):
        _make_checkout(self.base / "src")
        _write(self.base / ".gclient", "")
        self.assertEqual(
            resolve_kb.detect_checkout(self.base), self.base / "src"
        )

    # Tests that a subdirectory of `src` resolves to `src`.
    def test_inside_src(self):
        _make_checkout(self.base / "src")
        (self.base / "src/ios/chrome").mkdir(parents=True, exist_ok=True)
        root = resolve_kb.detect_checkout(self.base / "src/ios/chrome")
        self.assertEqual(root, self.base / "src")

    # Tests that a non-Git checkout is rejected.
    def test_non_git_checkout_rejected(self):
        _make_checkout(self.base / "src", with_git=False)
        with self.assertRaises(SystemExit):
            resolve_kb.detect_checkout(self.base / "src")
        with self.assertRaises(SystemExit):
            resolve_kb.check_git_checkout(self.base / "src")

    # Tests that a directory without a checkout exits instead of guessing.
    def test_no_checkout(self):
        with self.assertRaises(SystemExit):
            resolve_kb.detect_checkout(self.base)


class ParseDiffTest(unittest.TestCase):
    """Tests added-line parsing for both supported diff formats."""

    # Tests that plain unified diffs are parsed.
    def test_unified_diff(self):
        diff = textwrap.dedent("""\
        --- a/ios/foo.mm
        +++ b/ios/foo.mm
        @@ -1,1 +1,2 @@
         context
        +added line
        """)
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff),
            {"ios/foo.mm": ["added line"]},
        )

    # Tests that Gerrit's line-numbered diffs are parsed.
    def test_gerrit_line_numbered_diff(self):
        diff = textwrap.dedent("""\
        --- a/ios/foo.mm
        +++ b/ios/foo.mm
         10| 10| context
           | 11|+added line
        """)
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff),
            {"ios/foo.mm": ["added line"]},
        )

    # Tests that removed or added lines that look like file headers inside a
    # hunk are not parsed as new files.
    def test_header_like_content_lines(self):
        diff = textwrap.dedent("""\
        --- a/ios/foo.sql
        +++ b/ios/foo.sql
        @@ -1,2 +1,2 @@
        --- old comment
        +++ new comment
        +added
        """)
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff),
            {"ios/foo.sql": ["++ new comment", "added"]},
        )

    # Tests that Gerrit diffs of deleted and renamed files are parsed.
    def test_gerrit_delete_and_rename(self):
        diff = textwrap.dedent("""\
        --- a/ios/old.mm
        +++ /dev/null
          1|   |-gone
        --- a/ios/before.mm
        +++ b/ios/after.mm
          3|  3| same
           |  4|+renamed and added
        """)
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff),
            {"ios/old.mm": [], "ios/after.mm": ["renamed and added"]},
        )

    # Tests that pure renames, which have no `---`/`+++` headers, are listed.
    def test_pure_rename(self):
        diff = textwrap.dedent("""\
        diff --git a/ios/old/a.mm b/ios/new/a.mm
        similarity index 100%
        rename from ios/old/a.mm
        rename to ios/new/a.mm
        """)
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff), {"ios/new/a.mm": []}
        )

    # Tests that deleted files are listed without added lines.
    def test_deleted_file(self):
        diff = "--- a/ios/old.mm\n+++ /dev/null\n-gone\n"
        self.assertEqual(
            resolve_kb.parse_diff_added_lines(diff), {"ios/old.mm": []}
        )


class TrimDiffContextTest(unittest.TestCase):
    """Tests trimming the context lines of the KB file's diff."""

    @staticmethod
    def _context(start, count):
        return [f"{n:3d}|{n:3d}| line {n}" for n in range(start, start + count)]

    # Tests that context runs keep `max_context` lines next to each change:
    # before the first change, between changes, and after the last one.
    def test_trims_gerrit_context(self):
        added_1 = "   | 11|+first"
        added_2 = "   | 22|+second"
        lines = [
            "--- a/ios/foo.mm",
            "+++ b/ios/foo.mm",
            *self._context(1, 10),
            added_1,
            *self._context(12, 10),
            added_2,
            *self._context(23, 2),
        ]
        trimmed = resolve_kb.trim_diff_context("\n".join(lines) + "\n", 3)
        self.assertEqual(
            trimmed.splitlines(),
            [
                "--- a/ios/foo.mm",
                "+++ b/ios/foo.mm",
                *self._context(8, 3),
                added_1,
                *self._context(12, 3),
                *self._context(19, 3),
                added_2,
                *self._context(23, 2),
            ],
        )
        self.assertTrue(trimmed.endswith("\n"))

    # Tests that context after a file's last change is trimmed before the next
    # file's headers, and that removed lines count as changes.
    def test_trims_across_files(self):
        removed = "  5|   |-gone"
        lines = [
            "--- a/ios/a.mm",
            "+++ b/ios/a.mm",
            removed,
            *self._context(6, 5),
            "--- a/ios/b.mm",
            "+++ b/ios/b.mm",
            *self._context(1, 5),
            "   |  6|+added",
        ]
        trimmed = resolve_kb.trim_diff_context("\n".join(lines), 2)
        self.assertEqual(
            trimmed.splitlines(),
            [
                "--- a/ios/a.mm",
                "+++ b/ios/a.mm",
                removed,
                *self._context(6, 2),
                "--- a/ios/b.mm",
                "+++ b/ios/b.mm",
                *self._context(4, 2),
                "   |  6|+added",
            ],
        )

    # Tests that plain unified diffs are returned unchanged, since dropping
    # lines would invalidate their `@@` line counts.
    def test_unified_diff_unchanged(self):
        diff = textwrap.dedent("""\
        --- a/ios/foo.mm
        +++ b/ios/foo.mm
        @@ -1,6 +1,7 @@
         a
         b
         c
         d
         e
        +added
         f
        """)
        self.assertEqual(resolve_kb.trim_diff_context(diff, 1), diff)


class TextprotoParsingTest(unittest.TestCase):
    """Tests the metadata textproto parser."""

    # Tests single-quoted strings and adjacent string concatenation.
    def test_quotes_and_concatenation(self):
        fields = resolve_kb._extract_textproto_fields(
            "mixins: '//a/COMMON_METADATA'\n"
            'exclude_rules: "x/" \'y.md\'\n'
            'review_capability_skills: ["s1", "s" "2"]\n'
        )
        self.assertEqual(fields["mixins"], ["//a/COMMON_METADATA"])
        self.assertEqual(fields["exclude_rules"], ["x/y.md"])
        self.assertEqual(fields["review_capability_skills"], ["s1", "s2"])

    # Tests that `#` inside single-quoted strings is not a comment.
    def test_hash_in_single_quotes(self):
        stripped = resolve_kb._strip_textproto_comments(
            "content_patterns: '#import'  # comment"
        )
        self.assertEqual(stripped.strip(), "content_patterns: '#import'")

    # Tests that fields inside capability groups are not read as top-level
    # fields, while `exclude_rules` inside `agentic_review` still is.
    def test_top_level_fields_skip_groups(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "COMMON_METADATA"
            path.write_text(
                textwrap.dedent("""\
          mixins: "//top/COMMON_METADATA"
          agentic_review {
            exclude_rules: "top-excluded.md"
            capability_groups {
              exclude_rules: "group-excluded.md"
              mixins: "//group/COMMON_METADATA"
              rules: "r.md"
            }
          }
          """)
            )
            mixins, groups, _, exclude_rules = resolve_kb._parse_metadata_file(
                path
            )
        self.assertEqual(mixins, ["//top/COMMON_METADATA"])
        self.assertEqual(exclude_rules, {"top-excluded.md"})
        self.assertEqual(groups[0]["rules"], {"r.md"})

    # Tests that braces and colons inside quoted patterns do not end a group
    # early, so later groups and top-level fields are still read correctly.
    def test_braces_inside_quoted_patterns(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "COMMON_METADATA"
            path.write_text(
                textwrap.dedent("""\
          agentic_review {
            capability_groups {
              content_patterns: "\\\\[obj:{]"
              rules: "first.md"
            }
            capability_groups {
              rules: "second.md"
            }
            exclude_rules: "top-excluded.md"
          }
          """)
            )
            _, groups, _, exclude_rules = resolve_kb._parse_metadata_file(path)
        self.assertEqual(
            [g["rules"] for g in groups], [{"first.md"}, {"second.md"}]
        )
        self.assertEqual(exclude_rules, {"top-excluded.md"})


class RepoPathTest(unittest.TestCase):
    """Tests joining metadata paths to the checkout root."""

    # Tests that source-absolute paths stay under the checkout root.
    def test_source_absolute(self):
        root = pathlib.Path("/src")
        self.assertEqual(
            resolve_kb._repo_path(root, "//ios/a.md"),
            pathlib.Path("/src/ios/a.md"),
        )

    # Tests that paths escaping the checkout are rejected.
    def test_escape_rejected(self):
        self.assertIsNone(
            resolve_kb._repo_path(pathlib.Path("/src"), "../x.md")
        )


class ResolveCapabilitiesTest(unittest.TestCase):
    """Tests KB resolution, including the forced iOS rule sets."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self._tmp.name).resolve()
        _make_checkout(self.root)
        # Parsed metadata is cached by path; each test builds its own checkout.
        resolve_kb._METADATA_CACHE.clear()

    def tearDown(self):
        self._tmp.cleanup()

    # Tests that iOS KB rules apply to `ios/` diffs without any opt-in mixin.
    def test_forced_ios_kb_matches(self):
        kb_texts, count = _render(self.root, _LOCK_DIFF)
        self.assertEqual(count, 1)
        self.assertIn("[ios/no-locks]", kb_texts[0])

    # Tests that content patterns gate rules.
    def test_content_pattern_mismatch(self):
        diff = "--- a/ios/foo/bar.mm\n+++ b/ios/foo/bar.mm\n+  int x = 0;\n"
        kb_texts, count = _render(self.root, diff)
        self.assertEqual(count, 0)
        self.assertIn(resolve_kb.NO_KB_RULES_MSG, kb_texts[0])

    # Tests that the iOS KB is not forced for non-iOS diffs. The fixture's
    # group matches any `.mm` path, so only the `ios/` gate excludes it.
    def test_non_ios_diff(self):
        diff = (
            "--- a/base/foo.mm\n+++ b/base/foo.mm\n+  @synchronized(self) {\n"
        )
        _, count = _render(self.root, diff)
        self.assertEqual(count, 0)

    # Tests that KB folders, including `general/`, only apply through
    # `DIR_METADATA` mixins, as with `dirmd`.
    def test_kb_folders_apply_only_through_mixins(self):
        for kb_folder in ("base", "general/cpp"):
            with self.subTest(kb_folder=kb_folder):
                rule = f"agents/knowledge_base/rules/{kb_folder}/r.md"
                _write_rule_group(
                    self.root / "agents/knowledge_base/rules" / kb_folder,
                    rule,
                    "TODO",
                )
                diff = "--- a/base/foo.cc\n+++ b/base/foo.cc\n+  // TODO\n"
                added = resolve_kb.parse_diff_added_lines(diff)
                resolve_kb._METADATA_CACHE.clear()
                rules, _ = resolve_kb.resolve_capabilities(self.root, added)
                self.assertEqual(rules, set())

                _write(
                    self.root / "base/DIR_METADATA",
                    f'mixins: "//agents/knowledge_base/rules/{kb_folder}/'
                    'COMMON_METADATA"\n',
                )
                resolve_kb._METADATA_CACHE.clear()
                rules, _ = resolve_kb.resolve_capabilities(self.root, added)
                self.assertEqual(rules, {rule})
                (self.root / "base/DIR_METADATA").unlink()

    # Tests that `exclude_rules` in a directory's metadata removes a rule.
    def test_exclude_rules(self):
        _write(
            self.root / "ios/foo/DIR_METADATA",
            'exclude_rules: "ios/chrome/browser/intelligence/kb/general/'
            'no-locks.md"\n',
        )
        rules, _ = resolve_kb.resolve_capabilities(
            self.root, resolve_kb.parse_diff_added_lines(_LOCK_DIFF)
        )
        self.assertEqual(rules, set())

    # Tests that leading `//` on rule and skill paths is normalized so
    # exclusions match regardless of prefix style.
    def test_normalized_double_slash_paths(self):
        _write(
            self.root / "components/foo/DIR_METADATA",
            textwrap.dedent("""\
              agentic_review {
                capability_groups {
                  rules: "//agents/knowledge_base/rules/a.md"
                  rules: "agents/knowledge_base/rules/b.md"
                  review_capability_skills: "//agents/skills/s1/SKILL.md"
                  review_capability_skills: "agents/skills/s2/SKILL.md"
                }
              }
              exclude_rules: "agents/knowledge_base/rules/a.md"
              exclude_rules: "//agents/knowledge_base/rules/b.md"
              exclude_skills: "agents/skills/s1/SKILL.md"
              exclude_skills: "//agents/skills/s2/SKILL.md"
              """),
        )
        rules, skills = resolve_kb.resolve_capabilities(
            self.root,
            {"components/foo/bar.cc": ["int x = 0;"]},
            include_forced=False,
        )
        self.assertEqual(rules, set())
        self.assertEqual(skills, set())

    # Tests that an unreferenced `COMMON_METADATA` in an ancestor directory is
    # not auto-loaded (unlike `DIR_METADATA`).
    def test_common_metadata_not_auto_loaded(self):
        _write_rule_group(
            self.root / "components",
            "components/opt-in-rule.md",
            "opt_in_api",
        )
        rules, _ = resolve_kb.resolve_capabilities(
            self.root,
            {"components/sub/bar.cc": ["opt_in_api();"]},
            include_forced=False,
        )
        self.assertEqual(rules, set())

    # Tests that `exclude_rules` in one directory (such as `ios/`) do not
    # suppress rules on files in another directory (such as `components/`).
    def test_exclusions_do_not_leak_across_directories(self):
        rule = "agents/knowledge_base/rules/general/cpp-rule.md"
        _write(
            self.root / "DIR_METADATA",
            textwrap.dedent(f"""\
              agentic_review {{
                capability_groups {{
                  content_patterns: "cpp_api"
                  rules: "{rule}"
                }}
              }}
              """),
        )
        _write(
            self.root / "ios/DIR_METADATA",
            f'exclude_rules: "{rule}"\n',
        )
        rules, _ = resolve_kb.resolve_capabilities(
            self.root,
            {
                "ios/foo/bar.mm": ["cpp_api();"],
                "components/foo/bar.cc": ["cpp_api();"],
            },
            include_forced=False,
        )
        self.assertEqual(rules, {rule})

    # Tests that a directory-scoped `capability_groups` entry without a
    # restrictive `path_expression` does not match lines from another directory.
    def test_capability_groups_do_not_leak_across_directories(self):
        rule = "components/foo/foo-only-rule.md"
        _write(
            self.root / "components/foo/DIR_METADATA",
            textwrap.dedent(f"""\
              agentic_review {{
                capability_groups {{
                  content_patterns: "special_token"
                  rules: "{rule}"
                }}
              }}
              """),
        )
        rules, _ = resolve_kb.resolve_capabilities(
            self.root,
            {
                "components/foo/a.cc": ["int x = 0;"],
                "components/bar/b.cc": ["special_token();"],
            },
            include_forced=False,
        )
        self.assertEqual(rules, set())

    # Tests that a path prefix resolves nested repositories against the
    # Chromium root's metadata.
    def test_path_prefix(self):
        nested = self.root / "nested_repo"
        _write_rule_group(
            nested / "kb", "nested_repo/kb/nested-rule.md", "nested_api"
        )
        _write(
            nested / "feature/DIR_METADATA",
            'mixins: "//nested_repo/kb/COMMON_METADATA"\n',
        )
        diff = "--- a/feature/x.mm\n+++ b/feature/x.mm\n+  nested_api();\n"
        kb_texts, count = _render(self.root, diff, "nested_repo")
        self.assertEqual(count, 1)
        self.assertIn("[nested-rule]", kb_texts[0])
        _, unprefixed_count = _render(self.root, diff)
        self.assertEqual(unprefixed_count, 0)
        header = resolve_kb.checkout_header_lines(
            self.root, resolve_kb.LOCAL_FILES_LOCAL, "nested_repo"
        )
        self.assertIn(f"- **Repository Root**: `{nested}`", header)

    # Tests that `include_forced=False` skips the forced iOS KB.
    def test_unforced(self):
        rules, _ = resolve_kb.resolve_capabilities(
            self.root,
            resolve_kb.parse_diff_added_lines(_LOCK_DIFF),
            include_forced=False,
        )
        self.assertEqual(rules, set())

    # Tests that the rendered KB file has the checkout header and the diff.
    def test_render_kb_file(self):
        kb_texts, count, skill_paths, header_lines = resolve_kb.render_kb_files(
            self.root, _LOCK_DIFF, "test"
        )
        self.assertEqual(len(kb_texts), 1)
        kb_text = kb_texts[0]
        self.assertEqual(header_lines, kb_text.splitlines()[1:4])
        self.assertEqual(count, 1)
        self.assertEqual(skill_paths, [])
        self.assertIn(f"- **Local Checkout**: `{self.root}`\n", kb_text)
        self.assertIn(f"- **Repository Root**: `{self.root}`", kb_text)
        self.assertIn("- **Matched Rules**: 1", kb_text)
        self.assertTrue(kb_text.rstrip().endswith("```"))

    # Tests that the KB file's diff keeps only `KB_DIFF_CONTEXT_LINES` of
    # context, even when the caller's diff has more.
    def test_render_kb_file_trims_context(self):
        far_line = "  1|  1| far context"
        lines = ["--- a/ios/foo.mm", "+++ b/ios/foo.mm", far_line]
        lines += [f"{n:3d}|{n:3d}| near" for n in range(2, 12)]
        lines.append("   | 12|+added")
        kb_texts, _ = _render(self.root, "\n".join(lines) + "\n")
        self.assertIn("   | 12|+added", kb_texts[0])
        self.assertIn(" 11| 11| near", kb_texts[0])
        self.assertNotIn(far_line, kb_texts[0])

    # Tests that a rule set at the limit stays in one KB file.
    def test_split_boundary_single_file(self):
        _write_ios_kb(self.root, 6)
        kb_texts, count = _render(self.root, _LOCK_DIFF, max_rules_per_file=6)
        self.assertEqual(count, 6)
        self.assertEqual(len(kb_texts), 1)
        self.assertNotIn("part 1", kb_texts[0])

    # Tests that one rule over the limit splits into balanced parts that each
    # carry the header and the diff.
    def test_split_balanced(self):
        _write_ios_kb(self.root, 7)
        kb_texts, count = _render(self.root, _LOCK_DIFF, max_rules_per_file=6)
        self.assertEqual(count, 7)
        self.assertEqual(len(kb_texts), 2)
        self.assertIn("part 1 of 2 with 4 rules", kb_texts[0])
        self.assertIn("part 2 of 2 with 3 rules", kb_texts[1])
        for kb_text in kb_texts:
            self.assertIn("- **Matched Rules**: 7", kb_text)
            self.assertIn("@synchronized(self)", kb_text)
        self.assertEqual(
            sum(kb_text.count("- **[ios/") for kb_text in kb_texts), 7
        )

    # Tests that splitting into 3+ parts keeps chunk sizes within 1 of each
    # other and rejects non-positive limits.
    def test_split_balanced_three_parts_and_invalid_limit(self):
        chunks = resolve_kb._split_balanced([str(i) for i in range(13)], 4)
        self.assertEqual([len(c) for c in chunks], [4, 3, 3, 3])
        with self.assertRaises(ValueError):
            resolve_kb._split_balanced(["a"], 0)

    # Tests that domain skills are listed in the first KB file only.
    def test_split_skills_in_first_file(self):
        skill_rel = "ios/skills/locks/SKILL.md"
        _write(self.root / skill_rel, "---\nname: locks\n---\n")
        _write_ios_kb(self.root, 3, skill=skill_rel)
        kb_texts, count, skill_paths, _ = resolve_kb.render_kb_files(
            self.root, _LOCK_DIFF, "test", max_rules_per_file=2
        )
        self.assertEqual(count, 3)
        self.assertEqual(skill_paths, [str(self.root / skill_rel)])
        self.assertIn("## Applicable Domain Review Skills", kb_texts[0])
        self.assertNotIn("## Applicable Domain Review Skills", kb_texts[1])

    # Tests KB file naming for one and several files.
    def test_kb_file_paths(self):
        out = pathlib.Path("/s/kb.md")
        self.assertEqual(resolve_kb.kb_file_paths(out, 1), [out])
        self.assertEqual(
            resolve_kb.kb_file_paths(out, 2),
            [pathlib.Path("/s/kb_1.md"), pathlib.Path("/s/kb_2.md")],
        )

    # Tests that the `Local Files` line follows the caller's mode.
    def test_local_files_mode(self):
        self.assertIn(
            "contains the change under review",
            resolve_kb.describe_local_files(
                self.root, resolve_kb.LOCAL_FILES_LOCAL
            ),
        )

    # Tests the `main` mode notes for a clean `main`, clean detached `HEAD` or
    # branch at `origin/main`, diverged or dirty branches, and a failing `git`.
    def test_main_mode(self):
        cases = (
            (["main", ""], "clean `main`; read files locally"),
            (
                ["HEAD", "", "abc123", "abc123"],
                "clean `origin/main`; read files locally",
            ),
            (
                ["feature", "", "abc123", "abc123"],
                "clean `origin/main`; read files locally",
            ),
            (
                ["HEAD", "", "abc123", "def456"],
                "on `HEAD`; read unchanged code",
            ),
            (
                ["HEAD", "", "abc123", subprocess.CalledProcessError(1, "git")],
                "on `HEAD`; read unchanged code",
            ),
            (["HEAD", " M a.cc"], "on `HEAD` with local changes"),
            (["feature", " M a.cc"], "on `feature` with local changes"),
            (subprocess.CalledProcessError(1, "git"), "unknown"),
        )
        for side_effect, expected in cases:
            with self.subTest(expected=expected):
                with mock.patch.object(
                    resolve_kb, "_run_git_query", side_effect=side_effect
                ):
                    note = resolve_kb.describe_local_files(
                        self.root, resolve_kb.LOCAL_FILES_MAIN
                    )
                self.assertIn(expected, note)

    # Tests that `remote` mode resolves no rules and says why.
    def test_remote_mode(self):
        kb_texts, count, _, header_lines = resolve_kb.render_kb_files(
            self.root,
            _LOCK_DIFF,
            "test",
            resolve_kb.LOCAL_FILES_REMOTE,
        )
        self.assertEqual(count, 0)
        self.assertIn(resolve_kb.NO_KB_RULES_MSG, kb_texts[0])
        self.assertIn("not in the local checkout", header_lines[2])

    # Tests that `ref:<sha>` mode points reviewers at `git show`.
    def test_ref_mode(self):
        note = resolve_kb.describe_local_files(self.root, "ref:abc1234")
        self.assertIn(f"`git -C {self.root} show abc1234:<path>`", note)

    # Tests that the Git branch check runs in the nested repository.
    def test_git_check_uses_repository_root(self):
        nested = self.root / "nested_repo"
        with mock.patch.object(
            resolve_kb, "_run_git_query", return_value=""
        ) as git_query:
            resolve_kb.checkout_header_lines(
                self.root, resolve_kb.LOCAL_FILES_MAIN, "nested_repo"
            )
        self.assertTrue(git_query.called)
        for call in git_query.call_args_list:
            self.assertEqual(call.args[0], nested)

    # Tests that the cleanliness check ignores submodule pointers so local
    # work in a nested repository does not mark the outer checkout dirty.
    def test_git_status_ignores_submodules(self):
        with mock.patch.object(
            resolve_kb, "_run_git_query", side_effect=["main", ""]
        ) as git_query:
            note = resolve_kb.describe_local_files(
                self.root, resolve_kb.LOCAL_FILES_MAIN
            )
        self.assertEqual(note, "clean `main`; read files locally")
        status_calls = [
            call for call in git_query.call_args_list if "status" in call.args
        ]
        self.assertEqual(len(status_calls), 1)
        self.assertIn("--ignore-submodules=all", status_calls[0].args)


class ParseLocalFilesModeTest(unittest.TestCase):
    """Tests validation of `--local-files` values."""

    # Tests that fixed modes and `ref:<sha>` are accepted.
    def test_valid(self):
        for value in ("local", "main", "remote", "ref:0123abcd"):
            with self.subTest(value=value):
                self.assertEqual(
                    resolve_kb.parse_local_files_mode(value), value
                )

    # Tests that unknown modes and malformed refs are rejected.
    def test_invalid(self):
        for value in ("other", "ref:", "ref:HEAD~1", "ref:xyz1234"):
            with self.subTest(value=value):
                with self.assertRaises(argparse.ArgumentTypeError):
                    resolve_kb.parse_local_files_mode(value)


class MainTest(unittest.TestCase):
    """Tests the command-line interface."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = pathlib.Path(self._tmp.name).resolve()
        self.root = self.base / "chromium"
        _make_checkout(self.root)

    def tearDown(self):
        self._tmp.cleanup()

    def _run(self, *extra_args, stdin=""):
        return subprocess.run(
            [
                sys.executable,
                os.path.join(SCRIPT_DIR, "resolve_kb.py"),
                "--diff=-",
                f"--repo-root={self.root}",
                *extra_args,
            ],
            input=stdin,
            capture_output=True,
            text=True,
            check=False,
            env={**os.environ, "PYTHONDONTWRITEBYTECODE": "1"},
        )

    # Tests that the KB file is written, creating parent directories.
    def test_writes_kb_file(self):
        out = self.base / "nested/dir/kb.md"
        result = self._run(
            f"--out={out}", "--local-files=local", stdin=_LOCK_DIFF
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Matched 1 KB rules in 1 KB file(s).", result.stdout)
        self.assertIn(f"KB file: {out}", result.stdout)
        self.assertIn(f"- **Repository Root**: `{self.root}`", result.stdout)
        self.assertIn("contains the change under review", out.read_text())

    # Tests that stale KB files of a previous, larger run are removed.
    def test_removes_stale_kb_files(self):
        out = self.base / "kb.md"
        for name in ("kb_1.md", "kb_2.md", "kb_notes.md"):
            (self.base / name).write_text("stale")
        result = self._run(
            f"--out={out}", "--local-files=local", stdin=_LOCK_DIFF
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(out.is_file())
        self.assertFalse((self.base / "kb_1.md").exists())
        self.assertFalse((self.base / "kb_2.md").exists())
        self.assertTrue((self.base / "kb_notes.md").exists())

    # Tests end-to-end splitting when matched rules exceed the per-file limit,
    # including removing a stale unsplit `kb.md` and printing each shard path.
    def test_splits_large_rule_set(self):
        rule_count = resolve_kb.MAX_RULES_PER_KB_FILE + 1
        _write_ios_kb(self.root, rule_count)
        out = self.base / "kb.md"
        out.write_text("stale")
        result = self._run(
            f"--out={out}", "--local-files=local", stdin=_LOCK_DIFF
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse(out.exists())
        shard_1 = self.base / "kb_1.md"
        shard_2 = self.base / "kb_2.md"
        self.assertTrue(shard_1.is_file())
        self.assertTrue(shard_2.is_file())
        self.assertIn(
            f"Matched {rule_count} KB rules in 2 KB file(s).", result.stdout
        )
        self.assertIn(f"KB file: {shard_1}", result.stdout)
        self.assertIn(f"KB file: {shard_2}", result.stdout)
        self.assertIn("part 1 of 2", shard_1.read_text())
        self.assertIn("part 2 of 2", shard_2.read_text())

    # Tests that zero matched rules omit `KB file:` lines so no KB Checker is
    # launched.
    def test_zero_matched_rules_omits_kb_file_line(self):
        out = self.base / "kb.md"
        diff = "--- a/ios/foo/bar.mm\n+++ b/ios/foo/bar.mm\n+  int x = 0;\n"
        result = self._run(f"--out={out}", "--local-files=local", stdin=diff)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(out.is_file())
        self.assertIn("Matched 0 KB rules in 1 KB file(s).", result.stdout)
        self.assertNotIn("KB file:", result.stdout)

    # Tests that only `<stem>_<n>` parts and the single file are removed.
    def test_remove_previous_kb_files(self):
        names = (
            "kb.md",
            "kb_1.md",
            "kb_12.md",
            "kb_0.md",
            "kb_01.md",
            "kb_x.md",
        )
        for name in names:
            (self.base / name).write_text("stale")
        resolve_kb._remove_previous_kb_files(self.base / "kb.md")
        self.assertEqual(
            sorted(p.name for p in self.base.glob("kb*.md")),
            ["kb_0.md", "kb_01.md", "kb_x.md"],
        )

    # Tests that `--local-files` is required.
    def test_local_files_required(self):
        result = self._run(f"--out={self.base / 'kb.md'}", stdin=_LOCK_DIFF)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--local-files", result.stderr)


if __name__ == "__main__":
    unittest.main()
