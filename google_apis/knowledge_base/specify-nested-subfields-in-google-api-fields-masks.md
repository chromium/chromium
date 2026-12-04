---
name: google_apis/specify-nested-subfields-in-google-api-fields-masks
description: "Explicitly list all required nested subfield paths in Google REST API partial-response fields query masks."
rubric: perf
severity: should_fix
---

**Rule.** When constructing Google REST API partial response fields query
parameter masks (such as `kRequestedFields` or `BuildFieldsQuery`), explicitly
specify all required nested subfield paths using parentheses (e.g.,
`container(subfield(property))`) for complex or polymorphic object containers
rather than bare container names, and avoid duplicating identical paths or leaf
fields (such as `state`) in the mask string (repeating a parent container for
distinct subfields, e.g., `start(date),end(date),start(dateTime),end(dateTime)`,
is valid).

**Why.** In Google REST API partial-response `fields` masks, requesting only a
bare container name returns all nested subfields rather than only the ones the
caller uses, causing over-fetching and larger payloads. In addition, duplicate
identical paths or leaf fields unnecessarily lengthen request URLs and make the
field mask harder to read and maintain.

## Examples

Bad:

```cpp
// Bad: Top-level container 'materials' without nested subfields, and duplicate 'state' field.
constexpr char kRequestedFields[] =
    "courseWork(id,title,state,alternateLink,creationTime,updateTime,"
    "dueDate(year,month,day),dueTime(hours,minutes,seconds,nanos),materials,"
    "state,workType),"
    "nextPageToken";
```

Good:

```cpp
// Good: Explicit nested subfields in parentheses and no duplicate field names.
constexpr char kRequestedFields[] =
    "courseWork(id,title,state,alternateLink,creationTime,updateTime,"
    "dueDate(year,month,day),dueTime(hours,minutes,seconds,nanos),"
    "materials(youtubeVideo(title),link(title),form(title),driveFile(driveFile(title))),"
    "workType),"
    "nextPageToken";
```
