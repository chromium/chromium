When updating `src/net/base/registry_controlled_domains/effective_tld_names.dat`:

1. Obtain the new effective_tld_names.dat, probably by downloading
   https://publicsuffix.org/list/public_suffix_list.dat
1. Remove whitespace from the ends of the lines.
   You could possibly use something like:
   ```shell
     sed -i -e "s/\s*$//g" \
         src/net/base/registry_controlled_domains/effective_tld_names.dat
   ```
1. Add the Chromium note back in just after the license at the top, and just
   before '===BEGIN ICANN DOMAINS==='. Ensure there is an empty line above and
   two empty lines below the note. The note should say:
   ```
   // Chromium note: this is based on Mozilla's file:
   // https://publicsuffix.org/list/public_suffix_list.dat
   ```
1. Diff the changes and restore any changes annotated with a `// CHROMIUM`
   comment.
1. Check in the updated `effective_tld_names.dat`.

When building Chromium, `tld_cleanup` compiles and runs automatically to
generate `effective_tld_names.gperf` from `effective_tld_names.dat`. Note that
`gperf` itself is no longer used for `effective_tld_names`; instead, the
generated `effective_tld_names.gperf` is parsed by `make_dafsa.py` to generate
`effective_tld_names-reversed-inc.cc`, which is included in
`registry_controlled_domain.cc`.
