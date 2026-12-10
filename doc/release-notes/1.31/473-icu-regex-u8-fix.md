## Bug Fixes

### Minor Bug Fixes

* Fixed a runtime failure in name normalization: the ICU regex engine could not compile the version patterns (`uregex_openUText failed`, error 0x8a150033, ICU error 66305) in binaries built with a non-UTF-8 active code page. The three version regexes in `NameNormalization.cpp` contained non-ASCII characters, so the pattern bytes depended on the code page of the build machine and could be invalid UTF-8. The patterns now contain ASCII characters only, so every code page produces the same bytes.
* The accented Spanish and Portuguese version words are no longer part of the patterns. With a non-UTF-8 active code page they compiled to invalid UTF-8 and could not match, so for those builds the output of the existing normalization version does not change and the normalized names stored in existing indexes stay valid. Builds that used a UTF-8 execution character set did match them; they now produce the same names as the non-UTF-8 builds. Matching the accented words needs a new normalization version.
