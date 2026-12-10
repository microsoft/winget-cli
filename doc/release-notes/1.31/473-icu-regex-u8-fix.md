## Bug Fixes

### Minor Bug Fixes

* Fixed the ICU regex compilation error (`uregex_openUText failed`, error 0x8a150033, ICU error 66305) in name normalization. The three version regexes in `NameNormalization.cpp` contained non-ASCII characters, so the compiled pattern bytes depended on the build machine's active code page and could be invalid UTF-8. The patterns now contain ASCII characters only, so every code page produces the same bytes.
* The accented Spanish and Portuguese version words are no longer part of the patterns. With a non-UTF-8 active code page they compiled to invalid UTF-8 and could not match, so omitting them keeps the output of the existing normalization version unchanged and does not change the normalized names that are already stored in indexes. Matching them needs a new normalization version.
