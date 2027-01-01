# Vulnerability triage

Every known vulnerability reported by CI in a dependency we ship is either fixed or triaged here.
Each entry says why it doesn't affect us and how that claim is kept true. Machine-readable
statements are in [`security/vex/statements.yaml`](../../security/vex/statements.yaml). CI turns them into an
OpenVEX document for each build's SBOM and the firmware vulnerability check reads it.

## cJSON 1.7.19 (bundled with ESP-IDF 5.5.7), triaged 2027-01-01

Found by the `esp-idf-sbom` check when the web API started parsing login requests with cJSON.
1.7.19 is the latest release; no fixed version exists yet.

| CVE | Severity | Affected code | Status for us | Kept true by |
|-----|----------|---------------|---------------|--------------|
| CVE-2026-67215 | High | `cJSONUtils_ApplyPatches*` (JSON Patch, recursion) | Not affected: code not present | CI fails if any `cJSONUtils` symbol is linked |
| CVE-2026-16554 | High | `print_string_ptr()` (printing, integer overflow on 32-bit with ~858M control characters) | Not affected: we never print with cJSON, and bodies are capped at 8 KB | CI fails if any `cJSON_Print*` symbol is linked |
| CVE-2026-67216 | High | `cJSON_Compare()` (exponential time) | Not affected: code not present | CI fails if `cJSON_Compare` is linked |
| CVE-2026-67217 | Medium | `cJSON_Utils` JSON Patch (non-atomic) | Not affected: code not present | CI fails if any `cJSONUtils` symbol is linked |

The image links only `cJSON_ParseWithLength(Opts)`, `cJSON_GetObjectItemCaseSensitive`,
`cJSON_IsString`, `cJSON_Delete` and cJSON's internal allocator, checked with `nm`.

### A related risk found during triage (not a CVE)

cJSON's parser is recursive and allows 1000 levels of nesting by default. An unauthenticated
login request with about 1000 nested brackets (2 KB) could have overflowed the 10 KB stack of the
HTTPS server task and crashed the device. **Fixed:** `jsonNestingDepth()` rejects bodies nested
deeper than 8 levels before cJSON sees them (tests in `webapi/api_test.cpp`).

### Review

Re-check when ESP-IDF updates cJSON, or if the firmware starts using other cJSON functions.
