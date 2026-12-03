// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include <AppInstallerStrings.h>
#include <ExecutionReporter.h>
#include <winget/Filesystem.h>
#include <winget/Hash.h>

using namespace std::string_literals;
using namespace std::string_view_literals;
using namespace AppInstaller::Utility;
using namespace AppInstaller::Utility::literals;

TEST_CASE("UTF8Length", "[strings]")
{
    REQUIRE(UTF8Length("") == 0);
    REQUIRE(UTF8Length("a") == 1);
    REQUIRE(UTF8Length(" a b c ") == 7);
    REQUIRE(UTF8Length("K\xC3\xA4se") == 4); // "Käse"
    REQUIRE(UTF8Length("bye\xE2\x80\xA6") == 4); // "bye…"
    REQUIRE(UTF8Length("\xf0\x9f\xa6\x86") == 1); // [duck emoji]
    REQUIRE(UTF8Length("\xf0\x9d\x85\xa0\xf0\x9d\x85\xa0") == 2); // [8th note][8th note]
}

TEST_CASE("UTF8Substring", "[strings]")
{    
    REQUIRE(UTF8Substring("", 0, 0) == "");
    REQUIRE(UTF8Substring("abcd", 0, 4) == "abcd");
    REQUIRE(UTF8Substring("abcd", 0, 5) == "abcd");
    REQUIRE(UTF8Substring("abcd", 0, 2) == "ab");
    REQUIRE(UTF8Substring("abcd", 1, 0) == "");
    REQUIRE(UTF8Substring("abcd", 1, 1) == "b");
    REQUIRE(UTF8Substring("abcd", 1, 3) == "bcd");
    REQUIRE(UTF8Substring("abcd", 4, 0) == "");

    const char* s = "\xf0\x9f\xa6\x86s like \xf0\x9f\x8c\x8a"; // [duck emoji]s like [wave emoji]
    REQUIRE(UTF8Substring(s, 0, 9) == "\xf0\x9f\xa6\x86s like \xf0\x9f\x8c\x8a");
    REQUIRE(UTF8Substring(s, 0, 1) == "\xf0\x9f\xa6\x86");
    REQUIRE(UTF8Substring(s, 0, 2) == "\xf0\x9f\xa6\x86s");
    REQUIRE(UTF8Substring(s, 1, 7) == "s like ");
    REQUIRE(UTF8Substring(s, 1, 8) == "s like \xf0\x9f\x8c\x8a");
}

TEST_CASE("UTF8ColumnWidth", "[strings]")
{
    REQUIRE(UTF8ColumnWidth("") == 0);
    REQUIRE(UTF8ColumnWidth("a") == 1);
    REQUIRE(UTF8ColumnWidth(" a b c ") == 7);
    REQUIRE(UTF8ColumnWidth("K\xC3\xA4se") == 4); // "Käse"
    REQUIRE(UTF8ColumnWidth("bye\xE2\x80\xA6") == 4); // "bye…"
    REQUIRE(UTF8ColumnWidth("fi\xEF\xAC\x81") == 3); // "fi[fi]" [fi] is not decoupled
    REQUIRE(UTF8ColumnWidth("\xf0\x9f\xa6\x86") == 2); // [duck emoji]
    REQUIRE(UTF8ColumnWidth("\xf0\x9d\x85\xa0\xf0\x9d\x85\xa0") == 2); // [8th note][8th note]
    REQUIRE(UTF8ColumnWidth("\xe6\xb5\x8b\xe8\xaf\x95") == 4); // 测试
    REQUIRE(UTF8ColumnWidth("te\xe6\xb5\x8bs\xe8\xaf\x95t") == 8); // te测s试t
}

TEST_CASE("UTF8TrimRightToColumnWidth", "[strings]")
{
    size_t actualWidth;
    REQUIRE((UTF8TrimRightToColumnWidth("", 0, actualWidth) == "" && actualWidth == 0));
    REQUIRE((UTF8TrimRightToColumnWidth("abcd", 4, actualWidth) == "abcd" && actualWidth == 4));
    REQUIRE((UTF8TrimRightToColumnWidth("abcd", 5, actualWidth) == "abcd" && actualWidth == 4));
    REQUIRE((UTF8TrimRightToColumnWidth("abcd", 2, actualWidth) == "ab" && actualWidth == 2));

    NormalizedString s{ "te\xe6\xb5\x8bs\xe8\xaf\x95t" }; // // te测s试t
    REQUIRE((UTF8TrimRightToColumnWidth(s, 0, actualWidth) == "" && actualWidth == 0));
    REQUIRE((UTF8TrimRightToColumnWidth(s, 2, actualWidth) == "te" && actualWidth == 2));
    REQUIRE((UTF8TrimRightToColumnWidth(s, 3, actualWidth) == "te" && actualWidth == 2));
    REQUIRE((UTF8TrimRightToColumnWidth(s, 4, actualWidth) == "te\xe6\xb5\x8b" && actualWidth == 4));
    REQUIRE((UTF8TrimRightToColumnWidth(s, 8, actualWidth) == "te\xe6\xb5\x8bs\xe8\xaf\x95t" && actualWidth == 8));
    REQUIRE((UTF8TrimRightToColumnWidth(s, 10, actualWidth) == "te\xe6\xb5\x8bs\xe8\xaf\x95t" && actualWidth == 8));
}

TEST_CASE("Normalize", "[strings]")
{
    REQUIRE(Normalize("test") == "test");

    // A + combining Dieresis => single A with umlaut char
    REQUIRE(Normalize(L"\x41\x308") == L"\xC4");
    // This will stop working in C++20, sigh.
    REQUIRE(Normalize(u8"A\u0308") == u8"\u00C4");

    // Ligature fi => f + i
    REQUIRE(Normalize(u8"\uFB01") == u8"fi");
}

TEST_CASE("NormalizedString", "[strings]")
{
    REQUIRE(NormalizedString("test") == "test");
    std::string input = "test";
    REQUIRE(NormalizedString(input) == input);

    // A + combining Dieresis => single A with umlaut char
    REQUIRE(NormalizedString(std::wstring_view(L"\x41\x308")) == u8"\u00C4");
    // This will stop working in C++20, sigh.
    input = u8"A\u0308";
    REQUIRE(NormalizedString(input) == u8"\u00C4");

    // Ligature fi => f + i
    std::string_view input2 = u8"\uFB01";
    REQUIRE(NormalizedString(input2) == u8"fi");

    // Embedded null
    std::string_view input3{ "Test\0Case", 9 };
    REQUIRE(NormalizedString(input3) == "Test Case");
}

TEST_CASE("NormalizedPath", "[strings]")
{
    AppInstaller::Filesystem::NormalizedPath path{ u8"directory/subdirectory/\u00E4.exe" };

    REQUIRE(path.string() == "directory\\subdirectory\\\xC3\xA4.exe");
    REQUIRE(path.wstring() == L"directory\\subdirectory\\\u00E4.exe"s);

    path = u8"directory/subdirectory/\U0001F600.exe";
    REQUIRE(path.string() == "directory\\subdirectory\\\xF0\x9F\x98\x80.exe");
    REQUIRE(path.wstring() == L"directory\\subdirectory\\\U0001F600.exe"s);

    // An overlong UTF8 encoding of '/' must not become a path separator.
    path = "directory\xC0\xAF" "subdirectory/file.exe";
    REQUIRE(path.string() == "directory\xEF\xBF\xBD\xEF\xBF\xBD" "subdirectory\\file.exe");
    REQUIRE(path.wstring() == L"directory\uFFFD\uFFFDsubdirectory\\file.exe"s);

    path = std::string{ "other/path.exe" };
    REQUIRE(path.string() == "other\\path.exe");
    REQUIRE(path.wstring() == L"other\\path.exe"s);

    AppInstaller::Filesystem::NormalizedPath embeddedNull{ "bin/payload.bat\0.exe"sv };
    REQUIRE(embeddedNull.string() == "bin\\payload.bat .exe");
    REQUIRE(embeddedNull.get().wstring() == L"bin\\payload.bat .exe");
    path = "bin/\0payload\0.exe"s;
    REQUIRE(path.string() == "bin\\ payload .exe");

    path = u8"directory/A\u0308/\uFB01.exe";
    REQUIRE(path.string() == u8"directory\\\u00C4\\fi.exe");
}

TEST_CASE("Trim", "[strings]")
{
    std::string str;
    REQUIRE(Trim(str.assign("")) == "");
    REQUIRE(Trim(str.assign(" ")) == "");
    REQUIRE(Trim(str.assign(" \t ")) == "");
    REQUIRE(Trim(str.assign(" a")) == "a");
    REQUIRE(Trim(str.assign("bght ")) == "bght");
    REQUIRE(Trim(str.assign("\tStuff\f")) == "Stuff");
    REQUIRE(Trim(str.assign("Multiple words")) == "Multiple words");
    REQUIRE(Trim(str.assign("         Multiple words")) == "Multiple words");
    REQUIRE(Trim(str.assign("Much after is taken \f\n\r\t\v\v\t\r\n\f ")) == "Much after is taken");

    REQUIRE(Trim(L" Test"sv) == L"Test");
    REQUIRE(Trim(L"   "sv) == L"");
}

TEST_CASE("CaseInsensitiveStartsWith", "[strings]")
{
    REQUIRE(CaseInsensitiveStartsWith("startswith", "starts"));
    REQUIRE(CaseInsensitiveStartsWith("startswith", "STAR"));
    REQUIRE(CaseInsensitiveStartsWith("startswith", "startSWITH"));
    REQUIRE(CaseInsensitiveStartsWith("startswith", ""));

    REQUIRE(!CaseInsensitiveStartsWith("starts", "startswith"));
    REQUIRE(!CaseInsensitiveStartsWith("", "nuffing"));
    REQUIRE(!CaseInsensitiveStartsWith("withstarts", "starts"));
    REQUIRE(!CaseInsensitiveStartsWith(" starts", "starts"));
}

TEST_CASE("CompareNatural", "[strings][listsort]")
{
    REQUIRE(CompareNatural(L"App 9.9", L"APP 9.10") < 0);
    REQUIRE(CompareNatural(L"App 10", L"app 9") > 0);
    REQUIRE(CompareNatural(L"App 10", L"APP 10") == 0);
    REQUIRE(CompareNatural(L"\u00c4pp 9", L"\u00e4PP 9") == 0);
    REQUIRE(CompareNatural(L"Stra\u00dfe 10", L"STRASSE 10") == 0);
    REQUIRE(CompareNatural(L"co-op", L"coop") < 0);
    REQUIRE(CompareNatural({}, {}) == 0);
    REQUIRE(CompareNatural({}, L"App") < 0);
    REQUIRE(CompareNatural(L"App", {}) > 0);
    REQUIRE(CompareNatural(L"App 9suffix"sv.substr(0, 5), L"APP 9") == 0);
}

TEST_CASE("ICUCaseInsensitiveStartsWith", "[strings]")
{
    REQUIRE(ICUCaseInsensitiveStartsWith("startswith", "starts"));
    REQUIRE(ICUCaseInsensitiveStartsWith("startswith", "STAR"));
    REQUIRE(ICUCaseInsensitiveStartsWith("startswith", "STARTSWITH"));
    REQUIRE(ICUCaseInsensitiveStartsWith("startswith", ""));
    REQUIRE(ICUCaseInsensitiveStartsWith("", ""));
    REQUIRE_FALSE(ICUCaseInsensitiveStartsWith("starts", "startswith"));
    REQUIRE_FALSE(ICUCaseInsensitiveStartsWith("", "starts"));
    REQUIRE_FALSE(ICUCaseInsensitiveStartsWith("withstarts", "starts"));
    REQUIRE_FALSE(ICUCaseInsensitiveStartsWith(" starts", "starts"));

    REQUIRE(ICUCaseInsensitiveStartsWith(u8"Vendor.\u1E9EApp", u8"vendor.\u00DF"));
    REQUIRE(ICUCaseInsensitiveStartsWith(u8"Vendor.\u00DFApp", u8"vendor.\u1E9E"));
    REQUIRE(ICUCaseInsensitiveStartsWith(u8"Stra\u00DFe", "STRASSE"));
    REQUIRE(ICUCaseInsensitiveStartsWith("STRASSE", u8"stra\u00DFe"));
    REQUIRE_FALSE(ICUCaseInsensitiveStartsWith(u8"Vendor.\u00DFApp", "vendor.st"));
}

TEST_CASE("FoldCase", "[strings]")
{
    REQUIRE(FoldCase(""sv) == FoldCase(""sv));
    REQUIRE(FoldCase("foldcase"sv) == FoldCase("FOLDCASE"sv));
    REQUIRE(FoldCase(u8"f\u00F6ldcase"sv) == FoldCase(u8"F\u00D6LDCASE"sv));
    REQUIRE(FoldCase(u8"foldc\u0430se"sv) == FoldCase(u8"FOLDC\u0410SE"sv));
}

TEST_CASE("ExpandEnvironmentVariables", "[strings]")
{
    wchar_t buffer[MAX_PATH];
    GetTempPathW(ARRAYSIZE(buffer), buffer);

    std::wstring tempPath = buffer;
    if (!tempPath.empty() && tempPath.back() == '\\')
    {
        tempPath.resize(tempPath.size() - 1);
    }

    REQUIRE(ExpandEnvironmentVariables(L"%TEMP%") == tempPath);
}

TEST_CASE("PathOutput", "[strings]")
{
    std::string original = "\xe6\xb5\x8b\xe8\xaf\x95";
    std::filesystem::path path = ConvertToUTF16(original);
    AICLI_LOG(Test, Info, << path);

    std::istringstream in;
    std::ostringstream out;
    AppInstaller::CLI::Execution::Reporter reporter{ out, in };

    reporter.Info() << path;

    std::string output = out.str();
    REQUIRE(output.substr(output.size() - original.size()) == original);
}

TEST_CASE("ReplaceWhileCopying", "[strings]")
{
    REQUIRE(ReplaceWhileCopying(L"A red apple", L"red", L"green") == L"A green apple");
    REQUIRE(ReplaceWhileCopying(L"A red, red apple", L"red", L"green") == L"A green, green apple");
    REQUIRE(ReplaceWhileCopying(L"A red, red apple", L"ed", L"ad") == L"A rad, rad apple");
    REQUIRE(ReplaceWhileCopying(L"A red apple", L"p", L"f") == L"A red affle");
    REQUIRE(ReplaceWhileCopying(L"A red apple", L"", L"green") == L"A red apple");
}

TEST_CASE("MakeSuitablePathPart", "[strings]")
{
    REQUIRE(MakeSuitablePathPart("A\\B") == "A_B");
    REQUIRE(MakeSuitablePathPart("A\\B/") == "A_B_");
    REQUIRE(MakeSuitablePathPart("*AB") == "_AB");
    REQUIRE(MakeSuitablePathPart(u8"f*\u00F6*ldcase") == u8"f_\u00F6_ldcase");
    REQUIRE(MakeSuitablePathPart(".") == "_");
    REQUIRE(MakeSuitablePathPart("..") == "._");
    REQUIRE(MakeSuitablePathPart(std::string(300, ' ')) == SHA256::ConvertToString(SHA256::ComputeHash(std::string(300, ' '))));
    REQUIRE_THROWS_HR(MakeSuitablePathPart("COM1"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("NUL.txt"), E_INVALIDARG);

    // The superscript digit forms of COM and LPT are reserved as well.
    REQUIRE_THROWS_HR(MakeSuitablePathPart("COM\xC2\xB9"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("COM\xC2\xB2"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("COM\xC2\xB3"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("LPT\xC2\xB9"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("LPT\xC2\xB2"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("LPT\xC2\xB3"), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("lpt\xC2\xB3.txt"), E_INVALIDARG);

    // Only the exact superscript digits are reserved; other trailing values are not.
    REQUIRE(MakeSuitablePathPart("COM\xC2\xB4") == "COM\xC2\xB4");
    REQUIRE(MakeSuitablePathPart("COM\xC2\xB9" "0") == "COM\xC2\xB9" "0");

    // A prepended character such as U+0600 joins the next character into its cluster, which must still be replaced.
    REQUIRE(MakeSuitablePathPart("file\xD8\x80:stream") == "file\xD8\x80_stream");
    REQUIRE(MakeSuitablePathPart("a\xD8\x80\\b") == "a\xD8\x80_b");

    // Win32 removes trailing spaces when normalizing a path, so they are removed here too. Otherwise two
    // values that differ only by trailing spaces would collide on disk while appearing distinct.
    REQUIRE(MakeSuitablePathPart("AB ") == "AB");
    REQUIRE(MakeSuitablePathPart("AB   ") == "AB");
    REQUIRE(MakeSuitablePathPart("A B") == "A B");
    REQUIRE(MakeSuitablePathPart(" AB") == " AB");

    // Removing the trailing spaces can expose a . at the end of the name, which is also not allowed.
    REQUIRE(MakeSuitablePathPart("AB. ") == "AB_");
    REQUIRE(MakeSuitablePathPart("AB.  ") == "AB_");
    REQUIRE(MakeSuitablePathPart("AB. . ") == "AB. _");

    // A reserved name is still reserved once the trailing spaces are removed, as Win32 would remove them
    // before resolving the name.
    REQUIRE_THROWS_HR(MakeSuitablePathPart("CON "), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("NUL.txt  "), E_INVALIDARG);

    // A candidate that is left with nothing cannot be used as a path part.
    REQUIRE_THROWS_HR(MakeSuitablePathPart(" "), E_INVALIDARG);
    REQUIRE_THROWS_HR(MakeSuitablePathPart("   "), E_INVALIDARG);

    // An empty candidate is unchanged; emptiness is the caller's concern.
    REQUIRE(MakeSuitablePathPart("") == "");
}

TEST_CASE("GetFileNameFromURI", "[strings]")
{
    REQUIRE(GetFileNameFromURI("https://github.com/microsoft/winget-cli/pull/1722").u8string() == "1722");
    REQUIRE(GetFileNameFromURI("https://github.com/microsoft/winget-cli/README.md").u8string() == "README.md");
    REQUIRE(GetFileNameFromURI("https://microsoft.com/").u8string() == "");
}

void ValidateSplitFileName(std::string_view uri, std::string_view base, std::string_view fileName)
{
    auto split = SplitFileNameFromURI(uri);
    REQUIRE(split.first == base);
    REQUIRE(split.second.u8string() == fileName);
}

TEST_CASE("SplitFileNameFromURI", "[strings]")
{
    ValidateSplitFileName("https://github.com/microsoft/winget-cli/pull/1722", "https://github.com/microsoft/winget-cli/pull/", "1722");
    ValidateSplitFileName("https://github.com/microsoft/winget-cli/README.md", "https://github.com/microsoft/winget-cli/", "README.md");
    ValidateSplitFileName("https://microsoft.com/", "https://microsoft.com/", "");
}

TEST_CASE("SplitIntoWords", "[strings]")
{
    REQUIRE(SplitIntoWords("A B") == std::vector<std::string>{ "A", "B" });
    REQUIRE(SplitIntoWords("Some-Thing") == std::vector<std::string>{ "Some", "Thing" });

    // 私のテスト = "My test" according to an online translator
    // Split as "私" "の" "テスト"
    REQUIRE(SplitIntoWords("\xe7\xa7\x81\xe3\x81\xae\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88") == std::vector<std::string>{ "\xe7\xa7\x81", "\xe3\x81\xae", "\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88" });
}

TEST_CASE("ReplaceEmbeddedNullCharacters", "[strings]")
{
    std::string test = "Test Parts";
    test[4] = '\0';
    ReplaceEmbeddedNullCharacters(test);
    REQUIRE(test == "Test Parts");
}

TEST_CASE("HexStrings", "[strings]")
{
    std::vector<uint8_t> buffer{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    std::string value = "000102030405060708090a0b0c0d0e0f";

    REQUIRE(value == ConvertToHexString(buffer));
    REQUIRE(std::equal(buffer.begin(), buffer.end(), ParseFromHexString(value).begin()));
}

TEST_CASE("Join", "[strings]")
{
    std::vector<LocIndString> list_0{ };
    std::vector<LocIndString> list_1{ "A"_lis };
    std::vector<LocIndString> list_2{ "A"_lis, "B"_lis };

    REQUIRE(""_lis == Join(", "_liv, list_0));
    REQUIRE("A"_lis == Join(", "_liv, list_1));
    REQUIRE("A, B"_lis == Join(", "_liv, list_2));
    REQUIRE("AB"_lis == Join(""_liv, list_2));
}

TEST_CASE("Format", "[strings]")
{
    REQUIRE("First Second" == Format("{0} {1}", "First", "Second"));
    REQUIRE("First Second" == Format("{1} {0}", "Second", "First"));
    REQUIRE("First Second" == Format("{0} {1}", "First", "Second", "(Extra", "Input", "Ignored)"));
    REQUIRE("First Second First Second" == Format("{0} {1} {0} {1}", "First", "Second"));

    // Note: C++20 std::format will throw an exception for this test case
    REQUIRE("First {1}" == Format("{0} {1}", "First"));
}

TEST_CASE("SplitIntoLines", "[strings]")
{
    REQUIRE(SplitIntoLines("Boring test") == std::vector<std::string>{ "Boring test" });
    REQUIRE(SplitIntoLines(
        "I'm Luffy! The Man Who Will Become the Pirate King!\r-Monkey D. Luffy") == std::vector<std::string>{ "I'm Luffy! The Man Who Will Become the Pirate King!", "-Monkey D. Luffy" });
    REQUIRE(SplitIntoLines(
        "I want live!\n-Nico Robin") == std::vector<std::string>{ "I want live!", "-Nico Robin" });
    REQUIRE(SplitIntoLines(
        "You want my treasure?\rYou can have it!\nI left everything I gathered in one place!\r\nYou just have to find it!")
        == std::vector<std::string>{ "You want my treasure?", "You can have it!", "I left everything I gathered in one place!", "You just have to find it!" });
}

TEST_CASE("SplitWithSeparator", "[strings]")
{
    std::vector<std::string> test1 = Split("first;second;third"s, ';');
    REQUIRE(test1.size() == 3);
    REQUIRE(test1[0] == "first");
    REQUIRE(test1[1] == "second");
    REQUIRE(test1[2] == "third");

    std::vector<std::string> test2 = Split("two  spaces"s, ' ');
    REQUIRE(test2.size() == 3);
    REQUIRE(test2[0] == "two");
    REQUIRE(test2[1] == "");
    REQUIRE(test2[2] == "spaces");

    std::vector<std::string> test3 = Split("test"s, '.');
    REQUIRE(test3.size() == 1);
    REQUIRE(test3[0] == "test");

    std::vector<std::string> test4 = Split(" trim |    spaces "s, '|', true);
    REQUIRE(test4.size() == 2);
    REQUIRE(test4[0] == "trim");
    REQUIRE(test4[1] == "spaces");

    std::vector<std::wstring_view> test5 = Split(L" trim /spaces /  "sv, '/', true);
    REQUIRE(test5.size() == 3);
    REQUIRE(test5[0] == L"trim");
    REQUIRE(test5[1] == L"spaces");
    REQUIRE(test5[2] == L"");

    std::vector<std::wstring_view> test6 = Split(L" "sv, '/', true);
    REQUIRE(test6.size() == 1);
    REQUIRE(test6[0] == L"");

    std::vector<std::string> test7 = Split(""s, ';');
    REQUIRE(test7.size() == 1);
    REQUIRE(test7[0] == "");
}

TEST_CASE("ConvertGuid", "[strings]")
{
    std::string validGuidString = "{4d1e55b2-f16f-11cf-88cb-001111000030}";
    GUID guid = { 0x4d1e55b2, 0xf16f, 0x11cf, 0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 };

    REQUIRE(CaseInsensitiveEquals(ConvertGuidToString(guid), validGuidString));
}

TEST_CASE("FindControlCodeToConvert", "[strings]")
{
    REQUIRE(FindControlCodeToConvert("No codes") == std::string::npos);
    REQUIRE(FindControlCodeToConvert("Allowed codes: \t\r\n") == std::string::npos);
    REQUIRE(FindControlCodeToConvert("\x1bSkipped code", 1) == std::string::npos);

    REQUIRE(FindControlCodeToConvert("\x1bUnskipped code") == 0);
    REQUIRE(FindControlCodeToConvert("Escape code: \x1b") == 13);

    std::string_view allCodes{ "\x0\x1\x2\x3\x4\x5\x6\x7\x8\xb\xc\xe\xf\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f\x7f"sv };
    for (size_t i = 0; i < allCodes.length(); ++i)
    {
        REQUIRE(FindControlCodeToConvert(allCodes, i) == i);
    }
}

TEST_CASE("ConvertControlCodesToPictures", "[strings]")
{
    REQUIRE(ConvertControlCodesToPictures("No codes") == "No codes");
    REQUIRE(ConvertControlCodesToPictures("Allowed codes: \t\r\n") == "Allowed codes: \t\r\n");

    REQUIRE(ConvertControlCodesToPictures("\x1b Code First") == ConvertToUTF8(L"\x241b Code First"));
    REQUIRE(ConvertControlCodesToPictures("Escape code: \x1b") == ConvertToUTF8(L"Escape code: \x241b"));

    std::string_view allCodes{ "\x0\x1\x2\x3\x4\x5\x6\x7\x8\xb\xc\xe\xf\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f\x7f"sv };
    std::wstring_view allPictures{ L"\x2400\x2401\x2402\x2403\x2404\x2405\x2406\x2407\x2408\x240b\x240c\x240e\x240f\x2410\x2411\x2412\x2413\x2414\x2415\x2416\x2417\x2418\x2419\x241a\x241b\x241c\x241d\x241e\x241f\x2421"sv };

    REQUIRE(ConvertControlCodesToPictures(allCodes) == ConvertToUTF8(allPictures));
}

TEST_CASE("IsValidWindowsFeaturePattern_AllFound_True", "[strings][111981]")
{
    for (const auto& name : {
            "IIS-ODBCLogging",
            "NetFx3",
            "SMB1Protocol",
        })
    {
        INFO(name);
        REQUIRE(IsValidWindowsFeaturePattern(name));
    }
}

TEST_CASE("IsValidWindowsFeaturePattern_Bad_False", "[strings][111981]")
{
    for (const auto& name : {
            "MediaPlayback /LogPath:C:\\file.txt",
            "\"MediaPlayback /LogPath:C:\\file.txt\"",
        })
    {
        INFO(name);
        REQUIRE(!IsValidWindowsFeaturePattern(name));
    }
}
