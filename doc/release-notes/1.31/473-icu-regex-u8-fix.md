## Bug Fixes

### Minor Bug Fixes

* Fixed a runtime failure in name normalization: the ICU regex engine could not compile the version patterns (`uregex_openUText failed`, error 0x8a150033, ICU error 66305) in binaries built with a non-UTF-8 active code page. The three version regexes in `NameNormalization.cpp` contained non-ASCII characters, so the pattern bytes depended on the code page of the build machine and could be invalid UTF-8. The patterns now contain ASCII characters only, and the accented letters are written as ICU `\u` escapes, so every code page produces the same bytes.
* The accented Spanish and Portuguese version words still match, so the normalized names do not change and the names stored in existing indexes stay valid.
