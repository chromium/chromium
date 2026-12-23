---
name: pdf/maintain-sequential-pdf-template-object-numbering
description: >-
  In PDF test template (.in) files, maintain contiguous and sequential object
  numbering (e.g., {{object 1 0}}, {{object 2 0}}, ...).
rubric: readability
severity: should_fix
---

**Rule.** In PDF test template (`.in`) files, maintain contiguous and sequential
object numbering (e.g., `{{object 1 0}}`, `{{object 2 0}}`, ...). When deleting
unused objects from cloned or modified templates, renumber all remaining objects
(e.g., via `third_party/pdfium/testing/tools/renumber.py`) and their
cross-references (such as `N 0 R`) sequentially rather than skipping object IDs
or leaving comments justifying gaps.

Not a violation: Templates that use `{{include}}` fragments or intentionally
test sparse xref entries.

**Why.** Skipping object numbers leaves arbitrary gaps and misleading comments
in test fixtures, creating confusion for future maintainers. Renumbering objects
sequentially and keeping cross-references consistent ensures PDF test templates
remain clean, predictable, and maintainable.

## Examples

Bad:

```text
{{object 4 0}} <<
  /Type /Font
  /Subtype /Type1
  /BaseFont /Times-Roman
>>
endobj
% Intentionally skip object 5 to keep numbering simple.
{{object 6 0}} <<
  {{streamlen}}
>>
stream
0 0 100 100 re f
endstream
endobj
```

Good:

```text
{{object 4 0}} <<
  /Type /Font
  /Subtype /Type1
  /BaseFont /Times-Roman
>>
endobj
{{object 5 0}} <<
  {{streamlen}}
>>
stream
0 0 100 100 re f
endstream
endobj
```
