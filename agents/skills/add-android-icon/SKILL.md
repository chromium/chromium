---
name: add-android-icon
description: >-
  Automates adding, converting, and normalizing Chrome on Android
  VectorDrawable XML icons from Google Material 3 (GM3) / Google Symbols 2
  (GS2), local SVGs, or existing Android XMLs. Trigger this skill whenever
  asked to add, import, create, convert, or normalize an Android icon drawable
  in //components/browser_ui/icons/android or another Clank resource target.
---

# Adding Chrome on Android VectorDrawable Icons

Automate fetching, converting, normalizing, and registering Android `<vector>`
XML icons using [normalize_icon.py](//tools/android/icons/normalize_icon.py).

**Read
[components/browser_ui/icons/android/README.md](//components/browser_ui/icons/android/README.md)
first** — it is the single source of truth for icon placement, naming, supported
styles (`gm3` / `gs2`), XML/tinting rules, exceptions, and call-site hygiene.

> [!IMPORTANT] **Agent guardrails:**
>
> - **Default to fetching with `--icon`.** Almost all UI icons come from
>   `--style gm3` (default) or `--style gs2` (when requested). Custom monochrome
>   icons are a **last resort** and must be **explicitly provided by the user**
>   as an SVG or XML file — never invent SVG path data on your own.
> - **Never overwrite existing icons without approval.** If `normalize_icon.py`
>   stops because a file with that name already exists, do not pass
>   `--overwrite` without first getting approval from the user.

______________________________________________________________________

## Step 1: Check for an Existing Icon First

Before creating a new drawable, check for an existing icon under
`components/browser_ui/icons/android/`, `chrome/android/java/res/`,
`components/browser_ui/`, and `ui/android/java/res_icons/` (or generate the
offline gallery with
`python3 tools/android/icons/generate_gallery.py -o /tmp/android_icon_gallery.html`).
If an identical icon already exists (or `normalize_icon.py` warns of duplicate
`pathData`), reuse it or consolidate it into
`//components/browser_ui/icons/android` instead of adding a duplicate.

Choose the target directory and style-agnostic filename per
[README.md](//components/browser_ui/icons/android/README.md).

______________________________________________________________________

## Step 2: Fetch, Convert, or Normalize with `normalize_icon.py`

```bash
# GM3 outlined icon (24dp default):
python3 tools/android/icons/normalize_icon.py \
  --icon close \
  -o components/browser_ui/icons/android/java/res/drawable/ic_close_24dp.xml

# GM3 filled directional icon (20dp):
python3 tools/android/icons/normalize_icon.py \
  --icon arrow_back \
  --fill \
  --size 20 \
  --auto-mirrored \
  -o components/browser_ui/icons/android/java/res/drawable/ic_arrow_back_filled_20dp.xml

# Google Symbols 2 (GS2) outlined icon:
python3 tools/android/icons/normalize_icon.py \
  --icon close \
  --style gs2 \
  -o components/browser_ui/icons/android/java/res/drawable/ic_close_24dp.xml

# Normalize an existing Android VectorDrawable XML in place:
python3 tools/android/icons/normalize_icon.py \
  --in-place \
  --name close \
  --style gm3 \
  --wght 400 \
  --opsz 24 \
  components/browser_ui/icons/android/java/res/drawable/ic_close_24dp.xml
```

If `normalize_icon.py` stops because a file with that name already exists, do
not pass `--overwrite` without first getting approval from the user.

### Exception Modes

Use these flags only when the icon falls under one of the exception categories
in [README.md](//components/browser_ui/icons/android/README.md):

- **Custom monochrome icon (user-provided SVG/XML):**

  ```bash
  python3 tools/android/icons/normalize_icon.py \
    --svg /path/to/custom.svg \
    --custom \
    --size 24 \
    -o components/browser_ui/icons/android/java/res/drawable/ic_foo_custom_24dp.xml
  ```

- **Multi-color or fixed-color icon:** Pass `--multi-color`
  (`<!-- icon: multi-color -->`) or `--fixed-color`
  (`<!-- icon: fixed-color -->`) to preserve per-path colors while banning
  `?attr/colorControlNormal`. (`--fixed-color` applies and strips root
  `android:tint`; `--multi-color` rejects it.)

- **Status-bar notification small icon (`ic_sys_*`):**

  ```bash
  python3 tools/android/icons/normalize_icon.py \
    --icon notifications \
    --notification \
    -o components/browser_ui/icons/android/java/res/drawable/ic_sys_notifications.xml
  ```

______________________________________________________________________

## Step 3: Register in `BUILD.gn`, Check Call Sites, and Verify

1. Add `"java/res/drawable/<file>.xml"` alphabetically to `sources` in
   [components/browser_ui/icons/android/BUILD.gn](//components/browser_ui/icons/android/BUILD.gn)
   (or the feature's `BUILD.gn`) and verify the consumer depends on
   `//components/browser_ui/icons/android:java_resources`.
2. Check call-site hygiene per
   [README.md](//components/browser_ui/icons/android/README.md) (`.mutate()` on
   mutated shared drawables; `ic_sys_*` for `setSmallIcon(...)`).
3. Run upload presubmits:
   ```bash
   git cl presubmit --upload
   ```
