<style>
.doc h1 {
  margin: 0;
}

.doc h3,
.doc h4 {
  font-weight: bold;
}

.doc h4 {
  font-style: italic;
}
</style>

# WebUI Build Configuration

[TOC]

## WebUI BUILD.gn files
WebUI builds are configured using BUILD.gn files, which live in the top level
directory for a WebUI. For example, the BUILD.gn file for the Downloads page
is located at chrome/browser/resources/downloads/BUILD.gn.

These files specify the build steps necessary to convert the checked-in code to
the code that should be served at runtime.

## General guidance for using WebUI build rules
* WebUI build rules should typically only be used in WebUI-related folders
  (e.g. chrome/browser/resources, ui/webui/resources, and folders within
  components/ and content/ that contain WebUI code).

* **New WebUIs (including simple or developer-only debug pages) should use
  [build_webui](#build_webui)** (and [build_webui_tests](#build_webui_tests) for
  tests) rather than calling lower-level rules (`ts_library`,
  `webui_ts_library`, `generate_grd`, `grit`) directly. Using `build_webui`
  ensures standard TypeScript compilation, linting, and resource generation with
  minimal boilerplate.

* WebUI build rules should only be used directly or via the wrapper rules
  documented here ([build_webui](#build_webui),
  [build_webui_tests](#build_webui_tests)). If you want to use any of the rules
  below from within another tool or script, please get a review from one of the
  cross-platform, non-backend WebUI [OWNERS](/ui/webui/PLATFORM_OWNERS).

## Layering

The WebUI build toolchain follows a strict dependency hierarchy:

* **Third-party packages & Mojo (`third_party/lit`, `third_party/polymer`,
  `mojo/`, `third_party/d3`, etc.):** Must not depend on internal details of the
  WebUI toolchain (such as the `chrome://resources` implementation,
  `build_webui()`, or `build_webui_tests()`).
* **Lower-level WebUI build rules (`ts_library`, `webui_ts_library`,
  `html_to_wrapper`, `css_to_wrapper`, `bundle_js`, `minify_js`,
  `generate_grd`, `webui_mojo_library`, etc.):** May depend on third-party,
  Mojo, and `ui/webui/resources/` targets (e.g.
  `//ui/webui/resources/mojo:build_ts` or `chrome://resources/` path mappings),
  but must be self-contained. They must not rely on internal details of
  `build_webui()` or `build_webui_tests()`, nor depend on feature-specific code
  or concepts (e.g. `chrome/browser/resources/` or assumptions specific to a
  single WebUI).
* **High-level wrapper rules (`build_webui()`, `build_webui_tests()`):**
  Consume and compose the lower-level rules above. Like the lower-level rules,
  they must remain general-purpose and must not depend on feature-specific WebUI
  code or concepts.

For runtime / shared-resource layering (e.g. `ui/webui/resources/` vs.
feature-specific WebUIs), see
[Sharing Code in WebUI](webui_code_sharing.md#layering).

## WebUI build rules

### **html_to_wrapper, css_to_wrapper**

These rules are used to inline HTML or CSS into a TypeScript file which can be
compiled by TS compiler and then imported with JS imports at runtime. This is
necessary when writing Web Components that use `.html` or `.css` files, which
need to return their HTML and styles in TypeScript (e.g. via `render()` and
`styles()` in Lit, or `template()` in Polymer/native Web Components). Note that
for Lit Web Components, checking in `.html.ts` files directly instead of using
`html_to_wrapper` is preferred.

By default, these rules accept input files from within the current directory.

By default, they output the wrapped `.html.ts` and `.css.ts` files to the target
generated directory (|target_gen_dir|).

#### **Arguments**
```
in_files: specifies the list of files to process with respect to the
          |in_folder|.
template: html_to_wrapper only. Valid values are:
          - "lit" (default)
          - "polymer" (only supported on ChromeOS)
          - "native" (use when wrapping the HTML template of a native web
             component)
          - "detect" (use when there are multiple types of web components, e.g.
             Lit, Polymer, and/or native)
in_folder: Specifies the input folder where files are located. If not specified,
           the current directory (of the BUILD.gn file) is used.
out_folder: Specifies the location to write the wrapped files. If not specified,
            |target_gen_dir| is used.
minify: Whether to minify HTML/CSS with
        third_party/node/node_modules/html-minifier. Defaults to false.
use_js: Whether to output .js files instead of .ts files. Defaults to false.
scheme: One of ['chrome', 'relative', 'repo_paths']. Defaults to 'relative'
        for html_to_wrapper() and per-file `#scheme=` metadata (defaulting to
        'chrome') for css_to_wrapper(). Specifies whether dependencies of the
        generated wrapper file should be imported with "chrome://resources",
        scheme-relative "//resources", or repository-relative
        ("ui/webui/resources/" / "third_party/lit/v3_0/lit.rollup.js" /
        "third_party/polymer/v3_0/") paths.
```

#### **Example**
```python
import("//tools/polymer/html_to_wrapper.gni")
import("//tools/polymer/css_to_wrapper.gni")

# Generates "my_web_component.html.ts" in |target_gen_dir|.
html_to_wrapper("html_wrapper_files") {
  in_files = [ "my_web_component.html" ]
}

# Generates "my_style_module.css.ts" in |target_gen_dir|.
css_to_wrapper("css_wrapper_files") {
  in_files = [ "my_style_module.css" ]
}
```

### **preprocess_if_expr**

This rule is used to preprocess files containing `<if expr="*">`. These
expressions are most frequently used to enable code to only run on certain
platforms.

By default, reads input files from within the current directory and saves output
in |target_gen_dir|.

#### **Arguments**
```
in_folder: specifies the input folder, where all input files are located.
           Defaults to the folder where the BUILD.gn file resides.
out_folder: specifies the folder that the preprocessed files should be placed
            in. This must be a generated directory. Defaults to
            |target_gen_dir|.
in_files: specifies the list of input files to preprocess with respect to the
          |in_folder|.
out_manifest: Specifies a file where the list of output files and their
              directory should be written. This is most useful when the
              preprocessed files need to be listed in a grd file. Since
              preprocessed files are instead passed to ts_library in WebUIs
              that have been migrated to TypeScript, this is only used by
              WebUIs that have not been migrated to TypeScript yet.
defines: Optional parameter. Specifies additional variables that can be used in
         conditional expressions.
```
#### **Example:**
```python
import("//tools/grit/preprocess_if_expr.gni")

# Preprocesses "my_web_component.html.ts" and my_style_module.css.ts in
# |target_gen_dir|, into "$target_gen_dir/preprocessed".
preprocess_if_expr("preprocess_generated") {
  # Depend on the targets that generates these files.
  deps = [
    ":css_wrapper_files",
    ":html_wrapper_files",
  ]
  in_folder = target_gen_dir
  in_files = [
    "my_style_module.css.ts",
    "my_web_component.html.ts",
  ]
  out_folder = "$target_gen_dir/$preprocess_folder"
  defines = [ "foo_enabled=false" ]
}

# Preprocess "my_web_component.ts" and "my_webui.ts" in the src dir into
# "$target_gen_dir/preprocessed".
preprocess_if_expr("preprocess_src") {
  in_folder = "."
  in_files = [
    "my_web_component.ts",
    "my_webui.ts",
  ]
  out_folder = "$target_gen_dir/$preprocess_folder"
  defines = [ "foo_enabled=true" ]
}
```

### **ts_library**

This rule is used to compile TypeScript code to JavaScript. It outputs JS files
corresponding to each TS file passed as an input into the designated output
directory, and generates a manifest listing all the files it has output named
$target_name.manifest in the target generated directory.

#### **Input File notes**
```
All input files must be valid TypeScript. This means, among other things, that
files shouldn't contain any `<if expr>`, i.e. they should already have been
preprocessed, if necessary. It also means that e.g. HTML or image files
shouldn't be passed to ts_library.

All files that aren't imported with an absolute path (e.g.
`import {assert} from 'chrome://resources/js/assert.js'; `) need to exist
inside the TypeScript root directory, at the expected location. For example,
if foo.ts in the top level directory contains the import statement
`import {Baz} from './bar/baz.js';`, then the folder structure when ts_library
is invoked should look like this:
  root_dir/
    foo.ts
    bar/
      baz.ts
```
#### **Arguments**
```
root_dir: This is the root directory where all TypeScript files to compile
          must reside (see note above).
out_dir: The directory where ts_library will write the compiled JavaScript
         files.
composite: Set this to "true" if the output needs to be used as a library by
           a different ts_library target (this frequently occurs when tests are
           compiled as a ts_library).
in_files: The input file paths to be compiled, with respect to the |in_folder|.
definitions: TypeScript definitions files used by the input TypeScript files,
             for example chrome.send or extension API definitions.
tsconfig_base: Specifies the tsconfig_base.json file to use. Necessary only
               if specifying configuration options for TS compiler that differ
               from the defaults in tools/typescript/tsconfig_base.json
deps: Specifies all other ts_library targets generating libraries that this
      target's library needs, for example the shared resources library at
      //ui/webui/resources/js:build_ts.
extra_deps: Used to specify build targets generating the input files for TS
            compiler.
path_mappings: Additional non-default path mappings for absolute imports. The
               absolute 'chrome://resources/' paths are already mapped for any
               resources in libraries that are listed in |deps|; for example
               adding "//ui/webui/resources/cr_elements:build_ts" in deps will
               automatically add the mapping for imports from that library
               (e.g. 'chrome://resources/cr_elements/cr_button/cr_button.js').
               Important: Adding path_mappings *does not* add the files mapped
               in |inputs| or the targets generating files to |deps|. To prevent
               flaky build errors, *always* do one of the following when adding
               a path_mapping:
               - Add the ts_library() target responsible for compiling .ts files
                 into the mapped generated directory to |deps|.
               - Add the ts_definitions(), copy(), preprocess_if_expr(), or
                 other target responsible for generating definitions files in
                 the mapped generated directory to |extra_deps|
               - Add all source .d.ts files your target uses from the mapped
                 source directory to |definitions|.
path_mappings_file: A .json file containing path mappings in the form
                    {url: [ dir1, dir2, ... ] } where dir* are relative to the
                   |target_gen_dir|.
manifest_excludes: List of input files to exclude from the output
                   the manifest file.
map_root_dir_paths: Optional boolean, defaults to false. When true, adds a
                    TypeScript path mapping from the target's repo-relative
                    directory (`<target_path>/*`) to `root_dir`.
enable_source_maps: Defaults to the value of the enable_webui_inline_sourcemaps
                    GN flag. Setting it to "true" turns on TS compiler's
                    'inlineSourceMap' and 'inlineSources' flags. Non-inlined
                    source maps are currently not supported.
```

#### **Example**

```python
import("//tools/typescript/ts_library.gni")

# Compiles and outputs my_webui.js, my_web_component.js and
# my_web_component.html.js, in the "$target_gen_dir/tsc" folder.
ts_library("build_ts") {
  root_dir = "$target_gen_dir/preprocessed"
  out_dir = "$target_gen_dir/tsc"
  in_files = [
    "my_webui.ts",
    "my_style_module.css.ts",
    "my_web_component.html.ts",
    "my_web_component.ts",
  ]
  # List other ts_library targets for libraries the UI needs here
  deps = [
    "//third_party/lit/v3_0:build_ts",
    "//ui/webui/resources/js:build_ts",
  ]
  definitions = [
    "//tools/typescript/definitions/chrome_send.d.ts",
  ]
  extra_deps = [
    ":copy_file",
    ":preprocess_src",
    ":preprocess_generated",
  ]
}
```

### **webui_path_mappings**

This rule generates a path mappings .json file named
'path_mappings_<target_name>.json' in |target_gen_dir| from a list of target
dependencies. Its output can be passed to ts_library's |path_mappings_file|
parameter.

Note that the rule generates mappings for known shared dependencies in
`path_mappings.py` (e.g. `//ui/webui/resources/` deps, Lit, and D3) and for any
files listed in `manifest_files`.

#### **Arguments**
```
ts_deps: List of ts_library() dependencies to generate path mappings for.
manifest_files: Optional parameter. List of manifest files (e.g. from
                generate_mojo_manifest() or ts_library() targets) whose listed
                .js files should be mapped to their corresponding .d.ts files
                using the `dts_dir` (or `base_dir`) and optional
                `import_path_prefix` recorded in each manifest. Must be
                specified together with `manifest_deps`.
manifest_deps: Optional parameter. Targets generating |manifest_files|. Must be
               specified together with `manifest_files`.
import_urls_type: What import scheme(s) should be mapped for the UI (replaces
                  deprecated `webui_context_type`). Options:
                    'trusted': Maps chrome:// and scheme-relative imports.
                               Default value.
                    'untrusted': Maps chrome-untrusted:// and scheme-relative
                                 imports.
                    'relative': Maps scheme-relative imports only.
                    'trusted_only': Maps chrome:// imports only.
                    'repo_paths': Maps repository-relative imports only
                                  (disallowing chrome:// and //resources/
                                  imports). Automatically used by
                                  build_webui() when `entrypoint_html_files`
                                  is set and by build_webui_tests() when
                                  `webui_deps` is set.
```

### **webui_ts_library**

This rule is a thin wrapper around ts_library() that defines 2 targets:
(1) a webui_path_mappings() ("path_mappings") target to generate a path mappings
    file from |deps|.
(2) a ts_library() target ("build_ts") that consumes the generated path
    mappings file along with all remaining arguments.

#### **Arguments**
webui_ts_library uses all the same arguments as ts_library, in addition to
the following:
```
import_urls_type: See |import_urls_type| in webui_path_mappings().
                  (Replaces deprecated |webui_context_type|.)
manifest_files: See |manifest_files| in webui_path_mappings(). Optional.
manifest_deps: See |manifest_deps| in webui_path_mappings(). Optional.
```

### **eslint_ts**

This rule makes it possible to run type-aware ESLint checks [1] on TypeScript
files. Unlike the ESLint checks in `//tools/web_dev_style/eslint.config.mjs`
which are run during presubmit, these checks require TS type information and
have to run as part of the build.

The list of default checks that are applied are at
`//ui/webui/resources/tools/eslint_ts.config_base.mjs` and are currently not
configurable from callers.

[1] https://typescript-eslint.io/rules/?=typeInformation

#### **Arguments**
```
in_folder: The folder where all |in_files| reside.
in_files: A list of TypeScript files to check. An assertion error is thrown if
          files other than '*.ts' are encountered.
tsconfig: The TS config file to use during the checks. Usually this file is
          generated by a |ts_library()| target.
enable_web_component_missing_deps: Defaults to "false". Turns on
                                   @webui-eslint/web-component-missing-deps from
                                   the WebUI ESLint plugin.
enable_webui_test_checks: Defaults to "false". Turns on opt-in WebUI unit test
                          ESLint rules (`@webui-eslint/test-clear-dom-in-setup`)
                          for `*_test.ts` files.
```

### **stylelint**

This rule makes it possible to run Stylelint CSS checks [1] on CSS files.

The list of default checks that are applied are at
`//ui/webui/resources/tools/stylelint.config_base.mjs` and are currently not
configurable from callers.

[1] https://stylelint.io/

#### **Arguments**
```
in_folder: The folder where all |in_files| reside.
in_files: A list of CSS files to check. An assertion error is thrown if
          files other than '*.css' are encountered.
```

### **bundle_js**

This rule is used to bundle larger user-facing WebUIs for improved performance.
It is generally not needed for debug UIs or UIs that have very few files to
import.

#### **Arguments**
```
host: The WebUI host. If specified without a scheme, the assumed root location
      will be "chrome://<host>". If specified with a scheme (e.g.
      "chrome-extension://aaaaaaaaa") the full <host> argument will be the root.
input: The location of the input files to be bundled.
js_module_in_files: The names of the root files to bundle. These files should
                    import all other dependencies (directly or indirectly).
                    These should be specified with respect to |input|.
                    1 or 2 input files are supported. Each will result in one
                    output file named like the input with a new "rollup" suffix,
                    e.g. "foo/main.js" --> "foo/main.rollup.js". If 2 inputs are
                    specified, a third shared bundle file will also be created.
                    The shared bundle will be named "shared.rollup.js" and
                    located at the same relative path as the inputs.
out_manifest: File location to write the manifest of all output files created
              by bundle_js(). Useful for generating grds.
rollup_config: Optional parameter. The path to a custom Rollup configuration
               file. When specified it overrides the default auto-generated
               configuration file.
               Note: The custom configuration should not refer to other files
               (like plugin files), because such files are not automatically
               declared as `inputs`.
deps: Targets generating any files being bundled. Note that this should include
      targets generating shared resources that are expected to be bundled in
      the UI, e.g. //ui/webui/resources/js:build_ts.
excludes: Paths of files that are not bundled. Often used for large mojo files
          that would otherwise be in many bundles, and for cr.js which relies
          on global variables.
external_paths: Mappings between absolute URLs and paths where files imported
                from these URLs can be found. Used for files that are not in
                |input|. For example, the following external_path is
                automatically added for all targets:
                "chrome://resources/|$resources_path" where resources_path is
                the path to where ts_library()s within ui/webui/resources place
                their output (e.g. gen/ui/webui/resources/tsc).
                Note: all absolute URLs must either be listed in |excludes| or
                be mapped in |external_paths|, otherwise a build time error is
                raised.
external_paths_manifests: Optional parameter. List of manifest files whose
                          entries are added to |external_paths| as bare
                          module-specifier-to-file mappings during bundling
                          (mapping each `<import_path_prefix>/<file>` or
                          `<file>` to `<base_dir>/<file>`). Cannot be used if
                          |rollup_config| is specified.
out_folder: The location where bundled files will be placed in. Defaults to
            |target_gen_dir|.
```

#### **Example**
```python
import("//ui/webui/resources/tools/bundle_js.gni")
import ("//chrome/common/features.gni")

# optimize_webui should generally only be called when the optimize_webui
# feature flag is enabled.
if (optimize_webui) {
  bundle_js("build") {
    host = "mywebui"
    js_module_in_files = [ "my_webui.js" ]  # will output my_webui.rollup.js
    input = rebase_path("$target_gen_dir/tsc", root_build_dir)
    out_manifest = "$target_gen_dir/build_manifest.json"
    # Assumes the JS files were generated by a ts_library target called
    # build_ts.
    deps = [
      ":build_ts",
      "//ui/webui/resources/js:build_ts",
    ]
    excludes = [
      "chrome://resources/js/cr.js",
      "chrome://resources/mojo/mojo/public/js/bindings.js",
    ]
  }
}
```

### **minify_js**

This rule is used to minify Javascript files to reduce build size.
This can be used alongside bundle_js(), if bundling and minifying is
desired.

#### **Arguments**
```
in_folder: The location of the input files to be minified.
in_files: The list of JS files to minify with respect to the |in_folder|.
out_folder: The location where minified files will be outputted.
out_manifest: The location to write the manifest file of all files
              outputted by minify_js(). Defaults to
              $target_gen_dir/${target_name}_manifest.json.
ascii_only: Whether to escape non-ASCII characters in minified JS output
            (Terser's `format.ascii_only`). Defaults to true so non-ASCII code
            points above U+00FF do not widen Blink/V8 script storage from
            1-byte Latin-1 to 2-byte UTF-16. Set to false only for bundles
            with very large non-ASCII data tables.
deps: Targets generating any files being minified.
```

#### **Example**
```python
import("//ui/webui/resources/tools/minify_js.gni")
import ("//chrome/common/features.gni")

# minify_js should generally only be called when the optimize_webui
# GN flag is enabled.
if (optimize_webui) {
  minify_js("build") {
    in_files = [ "my_webui.js" ]
    in_folder = "$target_gen_dir/tsc"
    out_folder = "$target_gen_dir/minified"
    # Assumes the JS files were generated by a ts_library target called
    # build_ts.
    deps = [ ":build_ts" ]
  }
}
```

### **generate_code_cache**

This rule is used to create compiled bytecode for JavaScript files, which are
used to improve load times. Bytecode files are placed in |out_folder| in the
form <filename>.js.code_cache for each <filename>.js input. This is intended to
be used towards the end of the WebUI build pipeline after resources have been
bundled / minified.

#### **Arguments**
```
in_folder: The location of the input files for which to generate bytecode.
in_files: The list of JS files for which to generate bytecode with respect to
          the |in_folder|.
out_folder: The location where bytecode files will be outputted.
out_manifest: The location to write the manifest file of all files
              outputted by generate_code_cache(). Emitted at GN-gen time by
              `${target_name}_manifest` so `generate_grd()` can depend on
              `:${target_name}_manifest` without waiting on `:${target_name}`.
deps: Targets generating any files being minified.
```

#### **Example**
```python
import("//ui/webui/resources/tools/generate_code_cache.gni")
import ("//chrome/common/features.gni")

# generate_code_cache should generally only be called when the optimize_webui
# GN flag is enabled.
if (optimize_webui) {
  generate_code_cache("build_code_cache") {
    in_files = [ "my_bundle.js" ]
    in_folder = "$target_gen_dir"
    out_folder = "$target_gen_dir/code_cache"
    # Assumes the JS files were generated by a bundle_js target called
    # build_bundle.
    deps = [ ":build_bundle" ]
  }
}
```

### **generate_grd**

This rule is used to list the WebUI resources that need to be served at runtime
in a grd file.

#### **Arguments**
```
input_files: Input file paths to list in the grd file.
input_files_base_dir: Directory in which |input_files| can be found.
deps: Lists any targets responsible for generating |input_files|,
      |grdp files|, or |manifest_files|.
manifest_files: List of manifest files listing additional files that should be
                added to the grd.
grdp_files: List of .grdp files that should be included in the grd. Generally
            such files are also created with generate_grd(). This option can
            only be used if a .grd file is produced, since .grdp files can't be
            nested.
grd_prefix: The prefix to use for the grd resource IDs. Resources will be named
            with the following pattern: IDR_GRD_PREFIX_INPUT_FILE_PATH
out_grd: The output grd file to write. Must end with either '.grd' or '.grdp'.
resource_path_prefix: Optional prefix to add to every path in input_files (after
                      the path has been processed by |resource_path_rewrites|).
                      Must not end in a `/` as it will automatically be added
                      when joining to each path.
resource_path_rewrites: Paths to rewrite. In general, the path in input_files,
                        or the path listed in a manifest, will be used as the
                        resource path, i.e. "foo/bar.js" will have that path
                        relative to the root "chrome://mywebui/" at runtime.
                        By specifying
                        resource_path_rewrites = [ "foo/bar.js|foo_bar.js" ],
                        the path will instead be "foo_bar.js". Usually only
                        needed in somewhat complicated cases.
```

#### **Example**
```python
import("//ui/webui/resources/tools/generate_grd.gni")

generate_grd("build_grd") {
  input_files = [ "my_webui.html" ]
  input_files_base_dir = rebase_path(".", "//")
  deps = [ ":build_ts" ]
  manifest_files = filter_include(get_target_outputs(":build_ts"), [ "*_manifest.json" ])
  # Or, configure statically the manifest file name:
  # manifest_files = [ "$target_gen_dir/build_ts.manifest" ]
  grd_prefix = "my_webui"
  out_grd = "$target_gen_dir/${grd_prefix}_resources.grd"
}
```

### **grit**

This rule is used to create a pak file from the grd file that contains all the
listed resources, so that they can be included in the binary and served at
runtime. Without creating a grit rule (and hooking up the target to the build),
the WebUI will not load since the resources will not exist. This rule also
generates C++ header files that are used to add the files to a specific
WebUIController.

#### **Arguments**
```
defines: The defines that grit should use when making the pak file. Generally
         should include chrome_grit_defines.
enable_input_discovery_for_gn_analyze: If using generated grd files, this needs
                                       to be set to false.
source: The source grd file.
outputs: List of files to output. Should always include the name of the pak
         file, and should generally also list the C++ header file and C++ header
         and .cc files for the resources map.
output_dir: Location to put the pak file. Often "$root_gen_dir/chrome".
deps: Names of any targets generating the grd file, and names of any targets
      generating the files to be packed, if they are not already dependencies
      of the target generating the grd file (as is often, but not always, the
      case).
```

#### **Example**
```python
import("//tools/grit/grit_rule.gni")

grit("resources") {
  defines = chrome_grit_defines

  enable_input_discovery_for_gn_analyze = false
  source = "$target_gen_dir/resources.grd"
  deps = [ ":build_grd" ]

  outputs = [
    "grit/my_webui_resources.h",
    "grit/my_webui_resources_map.cc",
    "grit/my_webui_resources_map.h",
    "my_webui_resources.pak",
  ]
  output_dir = "$root_gen_dir/chrome"
}
```

### **generate_zip**

This rule packages all files referenced by a `.grd` file (including any nested
`.grdp` files) into a deterministic `.zip` archive while preserving their
relative resource paths. This is typically used via `generate_zip = true` in
`build_webui()`.

#### **Arguments**
```
in_grd: The input .grd file listing the resources to package.
out_zip: The destination .zip file to write.
deps: Targets generating |in_grd| and all files referenced by it.
inputs: Input files referenced by |in_grd| (and any .grdp files) so they are
        staged for remote execution.
grd_resource_path_prefix: Optional resource path prefix to strip from destination
                          paths in the zip archive.
```

#### **Example**
```python
import("//ui/webui/resources/tools/generate_zip.gni")

generate_zip("build_zip") {
  in_grd = "$target_gen_dir/resources.grd"
  out_zip = "$target_gen_dir/resources.zip"
  deps = [
    ":build_grd",
    ":build_ts",
  ]
  inputs = [ "$target_gen_dir/tsc/my_webui.js" ]
}
```

### **webui_mojo_library**

This rule compiles and (when `optimize_webui = true`) minifies the
`.mojom-webui.ts` bindings produced by a sibling `mojom()` target configured
with `webui_module_path = "REPO_PATHS"`, and outputs a manifest
(`$target_gen_dir/${target_name}_manifest.json`) aggregating its own
`.mojom-webui.js` files and those of any transitive `webui_mojo_library()`
dependencies. The target must be named `<mojo_target_name>_webui` matching
`mojo_target_name` (e.g. `mojo_bindings_webui` for `mojom("mojo_bindings")`).

#### **Arguments**
```
mojo_target_name: Required parameter. The name of the sibling `mojom()` target
                  in the same `BUILD.gn` file (e.g. `"mojo_bindings"`). The
                  `webui_mojo_library()` target itself must be named
                  `"<mojo_target_name>_webui"`.
mojo_target_deps: Optional parameter. List of `mojom()` target labels that the
                  sibling `mojom()` target depends on (typically shared via a
                  `mojo_deps` variable with the `mojom()` target's
                  `public_deps`). Shared Mojo targets listed in
                  `//ui/webui/resources/mojo/shared_mojo_targets.gni` are
                  automatically filtered out, while other Mojo dependencies are
                  mapped to their corresponding `<name>_webui`
                  `webui_mojo_library()` targets.
```

#### **Example**
```python
import("//mojo/public/tools/bindings/mojom.gni")
import("//ui/webui/resources/tools/webui_mojo_library.gni")

mojo_deps = [ "//mojo/public/mojom/base" ]

mojom("mojo_bindings") {
  sources = [ "my_webui.mojom" ]
  public_deps = mojo_deps
  webui_module_path = "REPO_PATHS"
}

webui_mojo_library("mojo_bindings_webui") {
  mojo_target_name = "mojo_bindings"
  mojo_target_deps = mojo_deps
}
```

### **generate_mojo_manifest**

This rule writes a JSON manifest file (`entries` containing `base_dir`,
`dts_dir`, optional `import_path_prefix` and `serve_path_prefix`, and `files`)
combining a target's own Mojo JS files with the entries from any dependent Mojo
manifests (`dep_manifests`). Used internally by `webui_mojo_library()` and
`//ui/webui/resources/mojo:mojo_manifest`.

#### **Arguments**
```
out_manifest: Output path for the generated `.json` manifest file.
base_dir: Optional parameter (required when `in_files` is specified). Base
          directory containing files listed in `in_files`.
dts_dir: Optional parameter. Directory containing the `.d.ts` files emitted by
         `ts_library()` for `in_files`. Defaults to `base_dir`.
import_path_prefix: Optional parameter. Prefix prepended to each entry in
                    `in_files` to form the module specifier used in `import`
                    statements (e.g. the target's repository-relative
                    directory), as well as the default GRD/served path when
                    packaged into a WebUI's own GRD.
serve_path_prefix: Optional parameter. Served URL/path prefix override. Should
                   only be set when files in `in_files` are served from a
                   different runtime location than
                   `/<import_path_prefix>/<file>` (or `/<file>` when
                   `import_path_prefix` is unset), e.g. `"//resources/mojo"`
                   for shared Mojo bindings served from
                   `chrome://resources/mojo/`.
in_files: Optional parameter. List of `.js` file paths relative to `base_dir`
          and `dts_dir` produced by the current target.
dep_manifests: Optional parameter. List of manifest files from dependent
               targets (accepting both `generate_mojo_manifest()` `entries`
               manifests and `base_dir` + `files` manifests) whose entries
               should be merged into the output manifest.
deps: Optional parameter. Targets generating `in_files` or `dep_manifests`.
public_deps: Optional parameter. Targets generating `in_files` or
             `dep_manifests` that should be re-exported to dependents.
```

#### **Example**
```python
import("//ui/webui/resources/tools/generate_mojo_manifest.gni")

generate_mojo_manifest("my_mojo_manifest") {
  out_manifest = "$target_gen_dir/my_mojo_manifest.json"
  base_dir = "$target_gen_dir/tsc"
  import_path_prefix = rebase_path(target_gen_dir, root_gen_dir)
  in_files = [ "my_webui.mojom-webui.js" ]
  public_deps = [ ":build_ts" ]
}
```

### **generate_import_map**

This rule injects a `<script type="importmap">` tag into a WebUI's entrypoint
HTML file(s) and generates a matching `test_loader.html` in `out_folder`. The
generated import map automatically maps `'${self_repo_dir}/'` (the target's
repository-relative directory) to `'/'` and `'chrome/test/data/webui/'` to
`'//webui-test/'`, in addition to any entries from `metadata_file` and
`manifest_files`. In `build_webui()`, transitive `webui_import_map_entries` GN
metadata (e.g. from shared `build_webui()` targets setting
`import_map_serve_prefix`, `//third_party/lit/v3_0:build_ts`, and
`//third_party/d3:library`) is collected automatically via `generated_file` and
passed through `metadata_file`.

#### **Arguments**
```
in_files: Required parameter. List of entrypoint `.html` files to inject the
          import map into.
in_folder: Optional parameter. Directory containing `in_files`. Defaults to `.`.
out_folder: Optional parameter. Directory where the modified `in_files` and
            `test_loader.html` will be written. Defaults to `target_gen_dir`.
out_manifest: Optional parameter. Output path for a JSON manifest listing
              `out_folder` as `base_dir` and the generated HTML files (including
              `test_loader.html`) as `files`, suitable for passing to
              `generate_grd()`'s `manifest_files`.
metadata_file: Optional parameter. Path to a JSON file containing a list of
               `"<import_path>|<target_url>"` entries (e.g. produced by GN
               `generated_file()` collecting `webui_import_map_entries` metadata
               from transitive dependencies). Requires `deps`.
manifest_files: Optional parameter. List of manifest files whose entries should
                be added to the import map. Each `<import_path_prefix>/<file>`
                (or `<file>`) entry is mapped to `<serve_path_prefix>/<file>`
                when `serve_path_prefix` is set on the manifest entry, or to
                `/<import_path_prefix>/<file>` (or `/<file>`) otherwise.
scheme: Optional parameter. Controls the URL scheme used for scheme-relative
        (`//...`) import map targets (and `test_loader.html`'s `mocha.js`
        script). One of `"relative"` (default, keeps `//...`), `"chrome"`
        (rewrites `//...` to `chrome://...` and rejects `chrome-untrusted://`
        targets), or `"chrome-untrusted"` (rewrites `//...` to
        `chrome-untrusted://...` and rejects `chrome://` targets). Useful for
        `chrome-extension://` pages (e.g. PDF viewer) that cannot use
        scheme-relative URLs.
```

#### **Example**
```python
import("//ui/webui/resources/tools/generate_import_map.gni")

generate_import_map("generate_import_map") {
  in_files = [ "my_webui.html" ]
  out_folder = "$target_gen_dir/html_with_importmap"
  out_manifest = "$target_gen_dir/generate_import_map_manifest.json"
  deps = [ "//chrome/browser/ui/webui/my_webui:mojo_bindings_webui" ]
  manifest_files = [
    "$root_gen_dir/chrome/browser/ui/webui/my_webui/mojo_bindings_webui_manifest.json",
  ]
}
```

### **check_unit_tests**

This rule (defined in `//chrome/test/data/webui/check_unit_tests.gni` and
normally invoked via `build_webui_tests()`) enforces at build time that every
WebUI custom element (files calling `customElements.define()`) and mixin
(`*_mixin.ts` / `*_mixin_lit.ts`) in the specified production `:build_ts`
targets has a corresponding `<name>_test.ts` and/or `<name>_focus_test.ts`
file in `test_files`.

When multiple production files share a basename (e.g. `a/foo.ts` and
`b/foo.ts`), disambiguated test paths are required: either mirroring the
relative directory structure (`a/foo_test.ts`, `b/foo_test.ts`) or flattened
with underscores (`a_foo_test.ts`, `b_foo_test.ts`). The check fails on
duplicate manifests, colliding relative paths across manifests, or
duplicate/obsolete/stale entries in `excluded_files`.

#### **Arguments**
```
prod_ts_deps: Required non-empty list of build_webui() `:build_ts` targets
              whose compiled `build_ts_manifest.json` files will be inspected
              for custom elements and mixins.
test_files: Optional list of test file paths (relative to the test target dir)
            checked against the required production elements and mixins.
excluded_files: Optional list of production `.ts` file paths (relative to the
                production target dir) temporarily exempted from requiring a
                matching unit test. Fails if an entry is duplicated, does not
                match a required element/mixin, or already has a matching test.
```

### **build_webui**

<!-- TODO(crbug.com/40230335): Elevate build_webui() to the top of this document
      after it has been deployed to a few places. -->

See the [go/build-webui-pipeline](http://go/build-webui-pipeline) design doc for
more info (internal only).

The flow diagram below shows a high level view of how a typical modern
user-facing WebUI is being built.

![WebUI build pipeline flow diagram](images/webui_build_pipeline.png)

This umbrella rule captures the most common WebUI build pipeline configuration
and aims to hide the complexity of having to define all previously described
rules directly. Using build_webui() is the recommended approach for most modern
user-facing WebUIs that use WebComponents+TypeScript+Mojo.

The parameters passed to build_webui() are forwarded as needed to the other GN
rules described earlier.

Under the cover, build_webui() defines the following targets

 1. `preprocess_if_expr("preprocess_entrypoint_html_files")`
 2. `generate_import_map("generate_import_map")`
 3. `preprocess_if_expr("preprocess_static_files")`
 4. `preprocess_if_expr("preprocess_ts_files")`
 5. `preprocess_if_expr("preprocess_html_css_files")`
 6. `create_js_source_maps("create_source_maps")`
 7. `html_to_wrapper("html_wrapper_files")`
 8. `css_to_wrapper("css_wrapper_files")`
 9. `copy("copy_mojo")`
10. `webui_path_mappings("build_path_map")`
11. `ts_library("build_ts")`
12. `eslint_ts("lint_ts")`
13. `stylelint("lint_css")`
14. `group("lint")`
15. `merge_js_source_maps("merge_source_maps")`
16. `generated_file("build_manifest")`
17. `bundle_js("build_bundle")`
18. `minify_js("build_min_js")`
19. `generate_code_cache("build_code_cache")`
20. `generate_grd("build_grd")`
21. `generate_grd("build_grdp")`
22. `grit("resources")`
23. `generate_zip("build_zip")`

Some targets are only conditionally defined based on `build_webui()` input
parameters.

Only `:build_ts`, `:build_manifest` (when `ts_composite = true`), `:resources`,
`:build_grdp`, `:build_zip`, and (when `generate_code_cache = true`)
`:code_cache_resources`, `:code_cache_resources_pak`, `:build_code_cache_grdp`,
and `:build_code_cache` are public and can be referred to from other parts of
the build. Note that with `generate_grdp = true`, `:build_code_cache_grdp` only
depends on `:build_code_cache_manifest`, so consumers of
`:build_code_cache_grdp` must also depend on `:build_code_cache` directly
(e.g. via `pak_deps`) to pull in the generated `.code_cache` files.

#### **Arguments**
```

List of files params:
entrypoint_html_files: Optional parameter (required when |mojo_deps| is
                       specified and |generate_grdp| is false). List of
                       entrypoint HTML files for the WebUI. Preprocessed via
                       preprocess_if_expr() and passed to generate_import_map()
                       to inject an import map (and generate test_loader.html).
                       Cannot be used when |generate_grdp| is true or when
                       |grd_resource_path_prefix| is set (unless
                       |import_map_scheme| is "chrome"), and must not overlap
                       with |static_files|.

static_files: Optional parameter. List of
              1) non Web Component HTML/CSS files (don't confuse with
                 |css_files| below). These are passed to preprocess_if_expr()
              2) JPG/PNG/SVG files. These are included in the build verbatim
                 without any preprocessing.
              Note: JS files are not allowed in this list and will result in
              an assertion error. Instead such files should be passed as
              |web_component_files| or |ts_files|, assuming the
              target is allowlisted to use JS instead of TS in
              tools/typescript/validate_tsconfig.py validateJavaScriptAllowed().

web_component_files:  List of TS files that hold Web Component definitions with
                      equivalent .html template files. These can be native, Lit,
                      or Polymer Web Components (note that Polymer is
                      only supported on ChromeOS WebUIs, and for
                      Lit Web Components, checking in .html.ts files directly
                      and passing them in |ts_files| is preferred). Optional
                      parameter.

ts_files:  List of TS files that are not Web Components, or Web Component files
           that don't have a corresponding HTML template or Web Component files
           that have their corresponding .html.ts template file checked-in.
           Optional parameter.

icons_html_files: List of HTML files that hold cr-iconset or Polymer
                  iron-iconset-svg instances. Optional parameter.

css_files: List of CSS files that hold Lit style files, Polymer style modules,
           or CSS variable definitions. These are passed to css_to_wrapper().
           Optional parameter.

mojo_files: List of Mojo JS generated files. These will be copied to a temporary
            location so that they can be passed to ts_library() along with
            other files. Optional parameter.

mojo_files_deps: List of Mojo targets that generate |mojo_files|. Must be
                 defined if |mojo_files| is defined.

mojo_base_path: Specifies the directory under which Mojo files will be served at
                runtime. Optional parameter. Defaults to the top level folder
                '.', which results in Mojo files being served from
                'chrome://<webui_name>/foo.mojom-webui.js'.
                Example: Passing 'mojom-webui' would result in Mojo files being
                served from
                'chrome://<webui_name>/mojom-webui/foo.mojom-webui.js'.

mojo_deps: List of webui_mojo_library() targets for mojom targets using
           `webui_module_path = "REPO_PATHS"`. Automatically wires TypeScript
           dependencies, path mappings, Rollup external paths (when bundled),
           import map entries (when unbundled), and GRD resources (for unbundled
           non-grdp builds) for the specified libraries and their transitive
           Mojo dependencies. Mutually exclusive with |mojo_files|,
           |mojo_files_deps|, |mojo_base_path|, and |generate_zip|. When
           |generate_grdp| is false, requires |entrypoint_html_files| and cannot
           be used with |grd_resource_path_prefix| (unless |import_map_scheme|
           is "chrome"). Optional parameter.

TypeScript (ts_library()) related params:
ts_composite: See |composite| in ts_library(). Defaults to false, optional.
ts_out_dir: See |out_dir| in ts_library(). Optional parameter, defaults
            '$target_gen_dir/tsc'
ts_definitions: See |definitions| in ts_library(). Optional parameter.
ts_deps: See |deps| in ts_library(). Also used for webui_path_mappings().
         Optional parameter.
ts_extra_deps: See |extra_deps| in ts_library(). Optional parameter.
ts_path_mappings: See |path_mappings| in ts_library(). Optional parameter.
ts_tsconfig_base: The tsconfig file to use for ts_library(). Optional. Defaults
                  to "//tools/typescript/tsconfig_base_lit.json" for UIs that
                  depend on Lit (i.e. have "//third_party/lit/v3_0:build_ts" in
                  |ts_deps|) and do not depend on Polymer. For UIs that depend
                  on Polymer (i.e. have "//third_party/polymer/v3_0:library" in
                  their |ts_deps|), defaults to
                  "//tools/typescript/tsconfig_base_polymer.json" (or
                  "//tools/typescript/tsconfig_base_mixed.json" if they depend
                  on both Lit and Polymer). Defaults to
                  "//tools/typescript/tsconfig_base.json" for all other UIs.

HTML/CSS/JS optimization related params:
optimize: Specifies whether any optimization steps will be used. Defaults to the
          value of the optimize_webui GN flag.
          When true, html_to_wrapper() and css_to_wrapper() will be invoked with
          the |minify| flag on, to minify HTML/CSS code.
          When true, minify_js() will be invoked to minify JS code (using Terser).
          If |optimize_webui_in_files| is provided then bundle_js() will also be
          invoked to bundle JS code (using Rollup).
          |optimize_webui_host| must be specified if |optimize_webui_in_files|
          is provided.
optimize_webui_host: See |host| in bundle_js().
optimize_webui_excludes: See |excludes| in bundle_js(). Optional.
optimize_webui_external_paths: See |external_paths| in optimize_webui().
                               Optional.
optimize_webui_in_files: See |js_module_in_files| in bundle_js(). For bundled
                         UIs whose tests use `webui_deps`, specify
                         `optimize_webui_*` params unconditionally (outside
                         `if (optimize)`) so `:build_manifest` still restricts
                         exports to the barrel files when
                         `optimize_webui = false`.
generate_code_cache: Specifies whether code cache resources should be generated
                     for the minified files. Use
                     `generate_code_cache = enable_webui_generate_code_cache` to
                     opt-in.

Other params:
import_urls_type: See |import_urls_type| in webui_path_mappings(). Optional,
                  defaults to "relative" (or automatically "repo_paths" when
                  |entrypoint_html_files| is set). Cannot be specified when
                  |entrypoint_html_files| is set, and "repo_paths" can only
                  be set directly when |generate_grdp| is true or
                  |import_map_serve_prefix| is set. (Replaces deprecated
                  |webui_context_type|.)
in_folder: Optional parameter. Specifies the input folder where TS, HTML, CSS,
           and static files are located. If not specified, the current directory
           (of the BUILD.gn file) is used. Its use is restricted to a small
           allowlist of targets inside `build_webui.gni` to prevent misuse.
generate_grdp: Whether to generate grdp file instead of a grd file. Defaults to
               false.
generate_zip: Whether to define a `:build_zip` target that packages the files
              referenced by the generated .grd file into
              `$target_gen_dir/resources.zip` while preserving their relative
              resource paths. Defaults to false. Incompatible with
              |generate_grdp=true|.
grd_prefix: See |grd_prefix| in generate_grd(). Required parameter.
grd_resource_path_prefix: See |resource_path_prefix| in generate_grd() and
                          |grd_resource_path_prefix| in generate_zip(). Optional
                          parameter.
import_map_scheme: Optional parameter forwarded as `scheme` to
                   `generate_import_map()` (`"relative"` [default], `"chrome"`,
                   or `"chrome-untrusted"`). Can only be specified when
                   `entrypoint_html_files` is set. Set to `"chrome"` for
                   `chrome-extension://` pages (e.g. PDF viewer) that cannot
                   use scheme-relative `//resources/` URLs.
import_map_serve_prefix: Optional URL prefix (ending with `/`, e.g.
                         `"//resources/cr_elements/"` or `"/shared/settings/"`)
                         under which this shared library's compiled JS files are
                         served at runtime. Attaches
                         `webui_import_map_entries` GN metadata to `:build_ts`
                         mapping `<repo_dir>/` to this prefix so consuming
                         WebUIs automatically include it in their import map.
                         Requires `ts_composite = true` and cannot be used with
                         `entrypoint_html_files`.
html_to_wrapper_template: See |template| in html_to_wrapper().
html_to_wrapper_scheme: See |scheme| in html_to_wrapper(). Cannot be
                        'repo_paths' or specified alongside
                        `entrypoint_html_files` or
                        `import_urls_type = "repo_paths"` (both of which
                        automatically pass `scheme = "repo_paths"` to
                        html_to_wrapper() and css_to_wrapper()).
extra_grdp_deps: List of external generate_grd() targets that generate .grdp
                 files. These will be included in the final generated
                 resources.grd file. Optional parameter.
extra_grdp_files: Output .grdp files of external generate_grd() targets. Must be
                  defined if |extra_grdp_deps| is defined.
preprocessor_defines: Optional parameter. See |defines| in preprocess_if_expr().
grit_output_dir: See |output_dir| in grit(). Optional parameter, defaults to
                 "$root_gen_dir/chrome"
enable_source_maps: Defaults to "false". Incompatible with |optimize=true|.
                    Setting it to "true" turns on source map generation for a
                    few underlying targets. See ts_library()'s
                    |enable_source_maps| for more details.
enable_type_aware_eslint_checks: Defaults to "true". Turns on additional
                                 type-aware ESLint checks. See
                                 eslint_ts() for more details.
eslint_enable_web_component_missing_deps: Defaults to "false". Only applies if
                                          |enable_type_aware_eslint_checks| is
                                          also turned on. See
                                          |enable_web_component_missing_deps| in
                                          eslint_ts().
```

#### **Example**
```python
import("//ui/webui/resources/tools/build_webui.gni")

build_webui("build") {
  grd_prefix = "dummy-webui"

  static_files = [
    "index.html",
    "index.css",
  ]

  # Files that
  #  1) are not holding a CustomElement element definition, or
  #  2) the CustomElement does not have a corresponding HTML template, or
  #  3) the HTML template is checked in as an .html.ts file and not
  #     auto-generated.
  ts_files = [
    "app.html.ts",
    "app.ts",
    "app_util.ts",
    "bar_model.ts",
    "bar_view.html.ts",
    "bar_view.ts",
    "foo_types.ts",
    "foo_view.html.ts",
    "foo_view.ts",
  ]

  # Files that are passed as input to css_to_wrapper().
  css_files = [
    "app.css",
    "bar_view.css",
    "foo_view.css",
    "shared_style.css",
    "shared_vars.css",
  ]

  ts_definitions = [
    "//tools/typescript/definitions/chrome_send.d.ts",
    "//tools/typescript/definitions/metrics_private.d.ts",
  ]

  ts_deps = [
    "//third_party/lit/v3_0:build_ts",
    "//ui/webui/resources/cr_elements:build_ts",
    "//ui/webui/resources/js:build_ts",
  ]

  preprocessor_defines = [ "foo_enabled=false" ]
}

```

### **build_webui_tests**

The flow diagram below shows a high level view of how a typical modern user-facing
WebUI's tests are built.

![WebUI tests build pipeline flow diagram](images/webui_build_pipeline_tests.png)

This umbrella rule captures the most common WebUI test build pipeline
configuration and aims to hide the complexity of having to define multiple other
targets directly. Using build_webui_tests() is the recommended approach for most
modern user-facing WebUIs tests that reside under
chrome/test/data/webui/<webui_name>/ and are served from
chrome://webui-test/<webui_name>/

Under the cover, build_webui_tests() defines the following targets

* preprocess_if_expr("preprocess")
* webui_ts_library("build_ts")
* check_tests_referenced("check_tests_referenced")
* check_unit_tests("check_unit_tests") (only if `check_unit_tests_deps` is set)
* generate_grd("build_grdp")

The parameters passed to build_webui_tests() are forwarded as needed to
the targets above. Only the ":build_grdp" target is public and can be referred
to from other parts of the build.

#### **Arguments**
```
is_chrome_untrusted: Set to true if testing a chrome-untrusted:// UI. Optional
                     parameter. Allows importing shared test files from
                     chrome-untrusted://webui-test/ instead of
                     chrome://webui-test. Passing true will set
                     |import_urls_type| to 'untrusted' rather than 'trusted'
                     for webui_ts_library(). Cannot be specified when
                     |webui_deps| is set.

List of files params:
files: Required parameter. List of all test related files.
cc_test_files: Required parameter. List of all C++ test files that invoke the
               Mocha tests. When populated an additional
               ":check_tests_referenced" target is defined which checks that
               each Mocha test file is referenced in at least one C++ test file
               to guard against orphan Mocha tests.

TypeScript (ts_library()) related params:
ts_tsconfig_base: See |tsconfig_base| in ts_library(). Optional parameter. If
                  not provided the default configuration at
                  '//chrome/test/data/webui/tsconfig_base.json' is used.
ts_composite: See |composite| in ts_library(). Defaults to false, optional.
ts_definitions: See |definitions| in ts_library(). Optional parameter.
ts_deps: See |deps| in ts_library(). Optional parameter.
ts_path_mappings: See |path_mappings| in ts_library(). Optional parameter.
webui_deps: List of build_webui() `:build_manifest` targets used by the tests.
            Automatically wires each target's `:build_ts` dependency and
            exports manifest into TypeScript path mappings, replaces the
            default `//webui-test/*` and `chrome://webui-test/*` TS path
            mappings with `chrome/test/data/webui/*`, and overrides
            `import_urls_type` to `"repo_paths"`. Bundled UIs should specify
            `optimize_webui_*` params unconditionally (outside `if (optimize)`)
            so `:build_manifest` restricts exports even when
            `optimize_webui = false`. Optional parameter.
mojo_deps: List of webui_mojo_library() targets used by the tests. Optional
           parameter.

Grit (generate_grd()) related params:
resource_path_prefix: See |resource_path_prefix| in generate_grd(). Optional
                      parameter. Only specify it for targets residing outside of
                      //chrome/test/data/webui.

Other params
enable_type_aware_eslint_checks: Defaults to "true". Turns on additional
                                 type-aware ESLint checks. See
                                 eslint_ts() for more details.
eslint_enable_webui_test_checks: Defaults to "false". Only applies if
                                 `enable_type_aware_eslint_checks` is also
                                 turned on. See `enable_webui_test_checks` in
                                 `eslint_ts()`.
check_unit_tests_deps: Optional list of build_webui() `:build_ts` targets whose
                       custom elements (files calling `customElements.define()`)
                       and mixins (`*_mixin.ts` / `*_mixin_lit.ts`) must each
                       have a corresponding `<name>_test.ts` and/or
                       `<name>_focus_test.ts` file in `files`. Every listed
                       target must also be depended on via `ts_deps` or
                       `webui_deps`. See `check_unit_tests()` for more details.
check_unit_tests_excluded_files: See `excluded_files` in `check_unit_tests()`.
                                 Optional parameter; only valid when
                                 `check_unit_tests_deps` is set.
```

#### **Example**
```python
import("//chrome/test/data/webui/settings/tools/build_webui_tests.gni")

build_webui_tests("build") {
  files = [
    "checkbox_tests.ts",
    "collapse_radio_button_tests.ts",
    "controlled_button_tests.ts",
    "controlled_radio_button_tests.ts",
    "dropdown_menu_tests.ts",
  ]

  ts_path_mappings =
      [ "chrome://settings/*|" +
        rebase_path("$root_gen_dir/chrome/browser/resources/settings/tsc/*",
                    target_gen_dir) ]

  ts_definitions = [
    "//tools/typescript/definitions/chrome_send.d.ts",
    "//tools/typescript/definitions/settings_private.d.ts",
  ]

  ts_deps = [
    "//chrome/browser/resources/settings:build_ts",
  ]
}

```
