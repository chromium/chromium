---
name: extensions/increment-indexed-ruleset-format-version-on-schema-changes
description: "When modifying the Declarative Net Request FlatBuffers schema (extensions/browser/api/declarative_net_request/flat/extension_ruleset.fbs) or updating the coupled url_pattern_index::kUrlPatternIndexFormatVersion, increment kIndexedRulesetFormatVersion in extensions/browser/api/declarative_net_request/utils.cc."
rubric: correctness
severity: should_fix
---

**Rule.** When modifying the Declarative Net Request FlatBuffers schema
(`extensions/browser/api/declarative_net_request/flat/extension_ruleset.fbs`) or
updating the coupled `url_pattern_index::kUrlPatternIndexFormatVersion`,
increment `kIndexedRulesetFormatVersion` in
`extensions/browser/api/declarative_net_request/utils.cc`. Additionally, update
the expected version assertion in
`IndexedRulesetFormatVersionTest.CheckVersionUpdated` in
`indexed_ruleset_format_version_unittest.cc`.

**Why.** Chrome persists indexed Declarative Net Request rulesets to disk using
the FlatBuffers binary schema. Incrementing `kIndexedRulesetFormatVersion`
ensures that stored rulesets created with prior schemas are detected as
version-mismatched on startup and automatically reindexed, preventing
deserialization errors, schema corruption, and checksum verification failures.

## Examples

Bad:

```cpp
// In extensions/browser/api/declarative_net_request/flat/extension_ruleset.fbs:
table UrlTransform {
  scheme : string;
  host : string;
  username : string; // Added new field to FlatBuffers schema
}

// In extensions/browser/api/declarative_net_request/utils.cc:
// kIndexedRulesetFormatVersion left unchanged at 35!
constexpr int kIndexedRulesetFormatVersion = 35;
```

Good:

```cpp
// In extensions/browser/api/declarative_net_request/flat/extension_ruleset.fbs:
table UrlTransform {
  scheme : string;
  host : string;
  username : string; // Added new field to FlatBuffers schema
}

// In extensions/browser/api/declarative_net_request/utils.cc:
constexpr int kIndexedRulesetFormatVersion = 36;

// In extensions/browser/api/declarative_net_request/indexed_ruleset_format_version_unittest.cc:
TEST_F(IndexedRulesetFormatVersionTest, CheckVersionUpdated) {
  EXPECT_EQ(36, GetIndexedRulesetFormatVersionForTesting())
      << "Update this test if you update the schema version.";
}
```
