// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include "WorkflowCommon.h"
#include <Workflows/ArchiveFlow.h>
#include <Workflows/DownloadFlow.h>
#include <Workflows/InstallFlow.h>
#include <Workflows/PromptFlow.h>
#include <Workflows/RepairFlow.h>
#include <Workflows/ShellExecuteInstallerHandler.h>
#include <winget/Archive.h>
#include <winget/ManifestCommon.h>
#include <array>
#include <cstdio>

// Defined in PureLib, which is compiled into AppInstallerCommonCore.
int pure_zip(const uint8_t* buffer, const uint64_t size, const uint64_t flags);
const char* pure_error_code(const int error);

using namespace AppInstaller::Archive;
using namespace TestCommon;

constexpr std::string_view s_ZipFile = "TestZip.zip";
constexpr std::string_view s_SymlinkName = "link";
constexpr std::string_view s_SymlinkTarget = "target.txt";

namespace
{
    void AppendUInt16(std::vector<uint8_t>& zip, uint16_t value)
    {
        zip.push_back(static_cast<uint8_t>(value));
        zip.push_back(static_cast<uint8_t>(value >> 8));
    }

    void AppendUInt32(std::vector<uint8_t>& zip, uint32_t value)
    {
        AppendUInt16(zip, static_cast<uint16_t>(value));
        AppendUInt16(zip, static_cast<uint16_t>(value >> 16));
    }

    void AppendString(std::vector<uint8_t>& zip, std::string_view value)
    {
        zip.insert(zip.end(), value.begin(), value.end());
    }

    // Fields shared by the local file header and the central directory header.
    void AppendEntryFields(std::vector<uint8_t>& zip, uint32_t dataSize)
    {
        AppendUInt16(zip, 20); // Version needed
        AppendUInt16(zip, 0); // Flags
        AppendUInt16(zip, 0); // Stored
        AppendUInt16(zip, 0); // Time
        AppendUInt16(zip, 0x5C21); // Date
        AppendUInt32(zip, 0x00A4BA49); // CRC-32 of s_SymlinkTarget
        AppendUInt32(zip, dataSize); // Compressed size
        AppendUInt32(zip, dataSize); // Uncompressed size
        AppendUInt16(zip, static_cast<uint16_t>(s_SymlinkName.size()));
        AppendUInt16(zip, 0); // Extra length
    }

    // Creates a ZIP with a stored Unix symlink whose headers declare dataSize bytes of target data.
    std::vector<uint8_t> CreateSymlinkZip(uint32_t dataSize)
    {
        std::vector<uint8_t> zip;

        AppendUInt32(zip, 0x04034B50); // Local file header
        AppendEntryFields(zip, dataSize);
        AppendString(zip, s_SymlinkName);
        AppendString(zip, s_SymlinkTarget);

        uint32_t centralDirectoryOffset = static_cast<uint32_t>(zip.size());
        AppendUInt32(zip, 0x02014B50); // Central directory header
        AppendUInt16(zip, 0x0314); // Made by Unix
        AppendEntryFields(zip, dataSize);
        AppendUInt16(zip, 0); // Comment length
        AppendUInt16(zip, 0); // Disk
        AppendUInt16(zip, 0); // Internal attributes
        AppendUInt32(zip, 0xA1FF0000); // Unix symlink mode
        AppendUInt32(zip, 0); // Local header offset
        AppendString(zip, s_SymlinkName);

        uint32_t centralDirectorySize = static_cast<uint32_t>(zip.size()) - centralDirectoryOffset;
        AppendUInt32(zip, 0x06054B50); // End of central directory
        AppendUInt16(zip, 0); // Disk
        AppendUInt16(zip, 0); // Central directory disk
        AppendUInt16(zip, 1); // Entries on disk
        AppendUInt16(zip, 1); // Total entries
        AppendUInt32(zip, centralDirectorySize);
        AppendUInt32(zip, centralDirectoryOffset);
        AppendUInt16(zip, 0); // Comment length

        return zip;
    }

    std::string_view GetScanResult(const std::vector<uint8_t>& zip)
    {
        return pure_error_code(pure_zip(zip.data(), zip.size(), 0));
    }

    constexpr std::string_view s_TarFormat = "Archive Format: POSIX ustar format,  Compression: gzip\r\n";
    constexpr std::string_view s_TarFileEntry = "-rw-r--r--  0 0      0           1 Jan 01  1970 nested/setup file.txt\r\n";

    std::array<char, 512> MakeTarHeader(std::string_view name = "nested/setup file.txt")
    {
        using namespace std::string_view_literals;
        std::array<char, 512> header{};
        auto put = [&](size_t offset, std::string_view value)
        {
            value.copy(header.data() + offset, value.size());
        };
        put(0, name);
        put(100, "0000644"); // Mode
        put(108, "0000000"); // UID
        put(116, "0000000"); // GID
        put(124, "00000000023"); // Size (19 bytes)
        put(136, "00000000000"); // Timestamp
        put(148, "        "); // Checksum is calculated with this field set to spaces.
        put(156, "0"); // Regular file
        put(257, "ustar\0"sv);
        put(263, "00");
        unsigned int checksum = 0;
        for (unsigned char c : header)
        {
            checksum += c;
        }
        std::snprintf(header.data() + 148, 7, "%06o", checksum);
        return header;
    }

    void WriteTarFile(std::ofstream& file, std::string_view name)
    {
        const auto header = MakeTarHeader(name);
        const char padding[512 - 19]{};
        file.write(header.data(), header.size());
        file.write("tar installer test\n", 19);
        file.write(padding, sizeof(padding));
    }

    // gzip (mtime=0) of a ustar archive with one file, nested/setup file.txt,
    // containing "tar installer test\n". Kept inline so the contents are reproducible.
    constexpr unsigned char s_TarGzip[] = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xed, 0xce,
        0x31, 0x0a, 0xc2, 0x50, 0x10, 0x84, 0xe1, 0xd4, 0x9e, 0xe2, 0x9d, 0x40,
        0xc7, 0x18, 0xbc, 0xcf, 0x03, 0x57, 0x08, 0x3c, 0x82, 0xbc, 0xdd, 0x40,
        0x8e, 0x1f, 0x62, 0x13, 0x08, 0x16, 0x16, 0x21, 0x5a, 0xfc, 0x5f, 0x33,
        0xcb, 0x34, 0x3b, 0x83, 0x79, 0xd8, 0xe3, 0xe2, 0x16, 0xe3, 0x2b, 0x3d,
        0xfb, 0x62, 0xe7, 0x98, 0xa2, 0xd9, 0x97, 0x24, 0xdd, 0xbb, 0xee, 0x9d,
        0x92, 0xb6, 0x29, 0xb5, 0xb7, 0xf5, 0x5e, 0xfa, 0x6b, 0xbb, 0x54, 0x49,
        0x3b, 0xef, 0xf8, 0x68, 0xf4, 0xc8, 0xb5, 0xd1, 0x21, 0xbf, 0xfe, 0x50,
        0xe4, 0x9a, 0xfa, 0xc1, 0x23, 0x97, 0x62, 0x35, 0x85, 0x79, 0x9c, 0x7e,
        0x3d, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0xf0, 0x85, 0x19, 0xdb, 0xa2, 0x19, 0xfc, 0x00, 0x28,
        0x00, 0x00,
    };
}

TEST_CASE("Extract_ZipArchive", "[archive]")
{
    TestCommon::TempDirectory tempDirectory("TempDirectory");
    TestDataFile testZip(s_ZipFile);

    const auto& testZipPath = testZip.GetPath();
    const auto& tempDirectoryPath = tempDirectory.GetPath();

    HRESULT hr = TryExtractArchive(testZipPath, tempDirectoryPath);

    std::filesystem::path expectedPath = tempDirectoryPath / "test.txt";
    REQUIRE(SUCCEEDED(hr));
    REQUIRE(std::filesystem::exists(expectedPath));
}

TEST_CASE("Scan_ZipArchive", "[archive]")
{
    TestDataFile testZip(s_ZipFile);

    const auto& testZipPath = testZip.GetPath();
    bool result = ScanZipFile(testZipPath);
    REQUIRE(result);
}

TEST_CASE("Scan_ZipArchive_Symlink", "[archive]")
{
    auto zip = CreateSymlinkZip(static_cast<uint32_t>(s_SymlinkTarget.size()));
    REQUIRE(GetScanResult(zip) == "PURE_E_OK");
}

TEST_CASE("Scan_ZipArchive_SymlinkDataPastEnd", "[archive]")
{
    auto zip = CreateSymlinkZip(static_cast<uint32_t>(s_SymlinkTarget.size()));

    // Declare one byte more than the buffer holds after the 30-byte local file header and name.
    auto dataSize = zip.size() - 30 - s_SymlinkName.size() + 1;
    zip = CreateSymlinkZip(static_cast<uint32_t>(dataSize));

    REQUIRE(GetScanResult(zip) == "PURE_E_ZIP_LFH_DATA_OVERFLOW");
}

TEST_CASE("TarInstallerType_NoAliases", "[archive]")
{
    using namespace AppInstaller::Manifest;
    REQUIRE(ConvertToInstallerTypeEnum("tar") == InstallerTypeEnum::Tar);
    REQUIRE(InstallerTypeToString(InstallerTypeEnum::Tar) == "tar");
    for (const auto* alias : { "tgz", "tbz2", "tbz", "txz", "tzst", "tar.gz", "tar.bz2", "tar.xz", "tar.zst", "tar.lz4" })
    {
        INFO(alias);
        REQUIRE(ConvertToInstallerTypeEnum(alias) == InstallerTypeEnum::Unknown);
    }
}

TEST_CASE("TarListing_RejectsUnsafeOrInvalidEntries", "[archive]")
{
    const std::string prefix{ "-rw-r--r--  0 0      0           1 Jan 01  1970 " };
    const std::string footer{ s_TarFormat };
    REQUIRE(TestHook_ValidateTarListing(std::string{ s_TarFileEntry } + footer));

    for (const auto* path : { "/setup.exe", "C:/setup.exe", "//host/share/setup.exe", "../setup.exe",
        "dir/../setup.exe", "dir/.. /setup.exe", "dir\\\\setup.exe", "setup.exe:stream", "dir/NUL.txt" })
    {
        INFO(path);
        REQUIRE_FALSE(TestHook_ValidateTarListing(prefix + path + "\r\n" + footer));
    }
    REQUIRE_FALSE(TestHook_ValidateTarListing("lrwxrwxrwx  0 0      0           0 Jan 01  1970 sym -> ../outside\r\n" + footer));
    REQUIRE_FALSE(TestHook_ValidateTarListing(prefix + "hard link to ../outside\r\n" + footer));
    REQUIRE_FALSE(TestHook_ValidateTarListing("invalid listing line\r\n" + footer));
    REQUIRE_FALSE(TestHook_ValidateTarListing(std::string{ s_TarFileEntry } + "tar.exe: warning\r\n" + footer));
    REQUIRE_FALSE(TestHook_ValidateTarListing(s_TarFileEntry));
    for (const auto* format : { "ZIP 2.0 (deflation)", "7-Zip", "RAR", "RAR5" })
    {
        INFO(format);
        REQUIRE_FALSE(TestHook_ValidateTarListing(std::string{ s_TarFileEntry } +
            "Archive Format: " + format + ",  Compression: none\r\n"));
    }
}

TEST_CASE("TarListing_EnforcesPureLibLimits", "[archive]")
{
    const std::string footer{ s_TarFormat };
    std::string entries;
    for (int i = 0; i < 10000; ++i)
    {
        entries += s_TarFileEntry;
    }
    REQUIRE(TestHook_ValidateTarListing(entries + footer));
    entries += s_TarFileEntry;
    REQUIRE_FALSE(TestHook_ValidateTarListing(entries + footer));

    // Check aggregate size without writing or decompressing 32 GiB of test data.
    entries = "-rw-r--r--  0 0      0  34359738367 Jan 01  1970 large.bin\r\n";
    entries += s_TarFileEntry;
    REQUIRE(TestHook_ValidateTarListing(entries + footer));
    entries += s_TarFileEntry;
    REQUIRE_FALSE(TestHook_ValidateTarListing(entries + footer));
}

TEST_CASE("Extract_TarArchive", "[archive]")
{
    TempDirectory tempDirectory("TarArchive");
    std::filesystem::path destination;
    std::filesystem::path archive;
    SECTION("Plain tar")
    {
        archive = tempDirectory.GetPath() / "test.tar";
        const char endOfArchive[1024]{};
        std::ofstream file{ archive, std::ios::binary };
        WriteTarFile(file, "nested/setup file.txt");
        file.write(endOfArchive, sizeof(endOfArchive));
    }
    SECTION("gzip compressed tar with archive extension")
    {
        archive = tempDirectory.GetPath() / "test.tar.gz";
        std::ofstream{ archive, std::ios::binary }.write(reinterpret_cast<const char*>(s_TarGzip), sizeof(s_TarGzip));
    }
    SECTION("gzip compressed tar with short extension")
    {
        archive = tempDirectory.GetPath() / "test.tgz";
        std::ofstream{ archive, std::ios::binary }.write(reinterpret_cast<const char*>(s_TarGzip), sizeof(s_TarGzip));
    }

    REQUIRE(SUCCEEDED(TryExtractTarArchive(archive, destination)));
    REQUIRE(destination.filename().native().size() <= 12);
    std::ifstream payload{ destination / "nested/setup file.txt" };
    std::string line;
    REQUIRE(static_cast<bool>(std::getline(payload, line)));
    REQUIRE(line == "tar installer test");
    std::filesystem::path secondDestination;
    REQUIRE(SUCCEEDED(TryExtractTarArchive(archive, secondDestination)));
    REQUIRE(secondDestination != destination);
    REQUIRE(std::filesystem::exists(secondDestination / "nested/setup file.txt"));
}

TEST_CASE("Extract_TarCleansUpAfterExtractionFailure", "[archive]")
{
    TempDirectory tempDirectory("TarExtractionFailure");
    const auto archive = tempDirectory.GetPath() / "test.tar";
    {
        // Both entries pass listing validation, but a regular file cannot be a parent directory.
        const char endOfArchive[1024]{};
        std::ofstream file{ archive, std::ios::binary };
        WriteTarFile(file, "nested");
        WriteTarFile(file, "nested/setup file.txt");
        file.write(endOfArchive, sizeof(endOfArchive));
    }

    std::filesystem::path destination;
    REQUIRE(FAILED(TryExtractTarArchive(archive, destination)));
    REQUIRE(destination.empty());
    REQUIRE(std::distance(std::filesystem::directory_iterator(tempDirectory.GetPath()), std::filesystem::directory_iterator{}) == 1);
}

TEST_CASE("TarArchiveWorkflow_RetryUsesFreshDirectory", "[archive][workflow]")
{
    using namespace AppInstaller::CLI;
    using namespace AppInstaller::Manifest;

    TempDirectory tempDirectory("TarArchiveRetry");
    const auto archive = tempDirectory.GetPath() / "test.tar.gz";
    std::ofstream{ archive, std::ios::binary }.write(reinterpret_cast<const char*>(s_TarGzip), sizeof(s_TarGzip));
    const auto stale = tempDirectory.GetPath() / "extracted";
    std::filesystem::create_directories(stale / "nested");
    std::ofstream{ stale / "nested/setup file.txt" } << "stale";

    std::filesystem::path previousDestination = stale;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::ostringstream output;
        TestContext context{ output, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        ManifestInstaller installer;
        installer.BaseInstallerType = InstallerTypeEnum::Tar;
        installer.NestedInstallerType = InstallerTypeEnum::Exe;
        installer.NestedInstallerFiles.emplace_back().RelativeFilePath = "nested/setup file.txt";
        context.Add<Execution::Data::Installer>(std::move(installer));
        context.Add<Execution::Data::InstallerPath>(archive);
        context << Workflow::ExtractFilesFromArchive << Workflow::VerifyAndSetNestedInstaller;

        INFO(output.str());
        REQUIRE_FALSE(context.IsTerminated());
        const auto& destination = context.Get<Execution::Data::ArchiveExtractionPath>();
        REQUIRE(destination != previousDestination);
        const auto& nestedInstaller = context.Get<Execution::Data::InstallerPath>();
        REQUIRE(nestedInstaller == destination / "nested/setup file.txt");
        std::ifstream payload{ nestedInstaller };
        std::string line;
        REQUIRE(static_cast<bool>(std::getline(payload, line)));
        REQUIRE(line == "tar installer test");
        previousDestination = destination;
    }

    std::ifstream planted{ stale / "nested/setup file.txt" };
    std::string line;
    REQUIRE(static_cast<bool>(std::getline(planted, line)));
    REQUIRE(line == "stale");
}

TEST_CASE("TarArchiveWorkflow_CleansUpAfterInstall", "[archive][workflow]")
{
    using namespace AppInstaller::CLI;
    using namespace AppInstaller::Manifest;

    enum class InstallResult { Success, VerificationFailure, InstallerFailure, InstallerException };
    const auto result = GENERATE(InstallResult::Success, InstallResult::VerificationFailure, InstallResult::InstallerFailure, InstallResult::InstallerException);
    TempDirectory tempDirectory("TarInstallCleanup");
    const auto archive = tempDirectory.GetPath() / "test.tar.gz";
    std::ofstream{ archive, std::ios::binary }.write(reinterpret_cast<const char*>(s_TarGzip), sizeof(s_TarGzip));
    const auto unrelatedDirectory = tempDirectory.GetPath() / "tar-00000000";
    std::filesystem::create_directory(unrelatedDirectory);
    std::ofstream{ unrelatedDirectory / "keep.txt" } << "keep";

    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Tar;
    installer.NestedInstallerType = InstallerTypeEnum::Exe;
    installer.NestedInstallerFiles.emplace_back().RelativeFilePath =
        std::string_view{ result == InstallResult::VerificationFailure ? "missing.exe" : "nested/setup file.txt" };
    context.Add<Execution::Data::Installer>(std::move(installer));
    context.Add<Execution::Data::InstallerPath>(archive);
    if (result != InstallResult::VerificationFailure)
    {
        context.Override({ Workflow::ExecuteInstallerForType(InstallerTypeEnum::Exe), [result](TestContext& installContext)
            {
                REQUIRE(std::filesystem::exists(installContext.Get<Execution::Data::InstallerPath>()));
                if (result == InstallResult::InstallerFailure)
                {
                    installContext.Terminate(E_FAIL);
                }
                else if (result == InstallResult::InstallerException)
                {
                    THROW_HR(E_FAIL);
                }
            }, 1 });
    }

    if (result == InstallResult::InstallerException)
    {
        REQUIRE_THROWS_AS(context << Workflow::details::ArchiveInstall, wil::ResultException);
    }
    else
    {
        context << Workflow::details::ArchiveInstall;
        INFO(output.str());
        const HRESULT expected = result == InstallResult::Success ? S_OK :
            (result == InstallResult::VerificationFailure ? APPINSTALLER_CLI_ERROR_NESTEDINSTALLER_NOT_FOUND : E_FAIL);
        REQUIRE(context.GetTerminationHR() == expected);
    }

    REQUIRE(context.Get<Execution::Data::ArchiveExtractionPath>().empty());
    REQUIRE(context.Get<Execution::Data::InstallerPath>() == archive);
    REQUIRE(std::filesystem::exists(archive));
    REQUIRE(std::filesystem::exists(unrelatedDirectory / "keep.txt"));
    REQUIRE(std::distance(std::filesystem::directory_iterator(tempDirectory.GetPath()), std::filesystem::directory_iterator{}) == 2);
}

TEST_CASE("TarArchiveWorkflow_RepairsNestedExeAndCleansUp", "[archive][workflow]")
{
    using namespace AppInstaller::CLI;
    using namespace AppInstaller::Manifest;
    using AppInstaller::Repository::PackageVersionMetadata;

    const bool repairFails = GENERATE(false, true);
    TempDirectory tempDirectory("TarRepairCleanup");
    const auto archive = tempDirectory.GetPath() / "test.tar.gz";
    std::ofstream{ archive, std::ios::binary }.write(reinterpret_cast<const char*>(s_TarGzip), sizeof(s_TarGzip));

    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Add<Execution::Data::InstalledPackageVersion>(TestPackageVersion::Make(
        AppInstaller::Manifest::Manifest{}, TestPackageVersion::MetadataMap{ { PackageVersionMetadata::InstalledType, "Exe" } }));
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Tar;
    installer.NestedInstallerType = InstallerTypeEnum::Exe;
    installer.RepairBehavior = RepairBehaviorEnum::Installer;
    installer.NestedInstallerFiles.emplace_back().RelativeFilePath = "nested/setup file.txt";
    context.Add<Execution::Data::Installer>(std::move(installer));
    context.Override({ Workflow::ShowInstallationDisclaimer, [](TestContext&) {}, 1 });
    context.Override({ Workflow::ShowPromptsForSinglePackage(true), [](TestContext&) {}, 1 });
    context.Override({ Workflow::DownloadInstaller, [&](TestContext& repairContext)
        {
            repairContext.Add<Execution::Data::InstallerPath>(archive);
        }, 1 });
    context.Override({ Workflow::GetInstallerArgs, [](TestContext&) {}, 1 });
    context.Override({ Workflow::ShellExecuteInstallImpl, [repairFails](TestContext& repairContext)
        {
            const auto& extraction = repairContext.Get<Execution::Data::ArchiveExtractionPath>();
            const auto& nestedInstaller = repairContext.Get<Execution::Data::InstallerPath>();
            REQUIRE(nestedInstaller == extraction / "nested/setup file.txt");
            REQUIRE(std::filesystem::exists(nestedInstaller));
            if (repairFails)
            {
                repairContext.Terminate(E_FAIL);
            }
            else
            {
                repairContext.Add<Execution::Data::OperationReturnCode>(0);
            }
        }, 1 });

    context << Workflow::RepairSinglePackage;

    INFO(output.str());
    REQUIRE(context.GetTerminationHR() == (repairFails ? E_FAIL : S_OK));
    REQUIRE(context.Get<Execution::Data::ArchiveExtractionPath>().empty());
    REQUIRE(std::distance(std::filesystem::directory_iterator(tempDirectory.GetPath()), std::filesystem::directory_iterator{}) == 1);
}

TEST_CASE("Extract_TarRejectsNonTarAndListingFailure", "[archive]")
{
    TempDirectory tempDirectory("BadTarArchive");
    const auto archive = tempDirectory.GetPath() / "test.tar.gz";
    std::filesystem::path destination;

    SECTION("ZIP that tar.exe can read")
    {
        std::filesystem::copy_file(TestDataFile{ s_ZipFile }.GetPath(), archive);
    }
    SECTION("Truncated payload after a valid tar header causes tar.exe to fail")
    {
        const auto header = MakeTarHeader();
        std::ofstream{ archive, std::ios::binary }.write(header.data(), header.size());
    }
    REQUIRE(FAILED(TryExtractTarArchive(archive, destination)));
    REQUIRE(destination.empty());
}

TEST_CASE("Extract_TarRejectsUnsupportedCompression", "[archive]")
{
    using namespace std::string_view_literals;
    TempDirectory tempDirectory("UnsupportedTarCompression");
    const auto archive = tempDirectory.GetPath() / "test.tar.gz";
    std::filesystem::path destination;
    for (const auto magic : { "BZh9"sv, "\xfd" "7zXZ\0"sv, "\x28\xb5\x2f\xfd"sv, "\x50\x2a\x4d\x18"sv })
    {
        std::ofstream{ archive, std::ios::binary }.write(magic.data(), magic.size());
        REQUIRE(TryExtractTarArchive(archive, destination) == HRESULT_FROM_WIN32(ERROR_UNSUPPORTED_COMPRESSION));
        REQUIRE(destination.empty());
    }
}
