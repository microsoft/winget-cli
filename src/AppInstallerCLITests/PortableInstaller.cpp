// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include "WorkflowCommon.h"
#include <AppInstallerErrors.h>
#include <AppInstallerStrings.h>
#include <PortableInstaller.h>
#include <Public/AppInstallerArchitecture.h>
#include <winget/Filesystem.h>
#include <winget/Manifest.h>
#include <winget/ManifestYamlParser.h>
#include <winget/PathVariable.h>
#include <winget/PortableARPEntry.h>
#include <winget/SQLiteStorageBase.h>
#include <Workflows/PortableFlow.h>
#include <Microsoft/Schema/IPortableIndex.h>
#include <winget/PortableIndex.h>

using namespace std::string_literals;
using namespace AppInstaller::CLI::Portable;
using namespace AppInstaller::Filesystem;
using namespace AppInstaller::Manifest;
using namespace AppInstaller::Registry::Environment;
using namespace AppInstaller::Repository::Microsoft;
using namespace AppInstaller::SQLite;
using namespace AppInstaller::Repository::Microsoft::Schema;
using namespace AppInstaller::Utility;
using namespace AppInstaller::CLI::Workflow;
using namespace TestCommon;

TEST_CASE("PortableInstaller_InstallAndUpgradeReplaceInstalledState", "[PortableInstaller]")
{
    const bool recordToIndex = GENERATE(false, true);
    const bool targetAlreadyExists = GENERATE(false, true);
    const auto operation = GENERATE(OperationType::Install, OperationType::Upgrade);
    CAPTURE(recordToIndex, targetAlreadyExists, operation);
    const std::string productCode = "PortableUpgradeStateTest";
    TempDirectory oldDirectory("PortableBeforeUpgrade", false);
    TempDirectory newDirectory("PortableAfterUpgrade", targetAlreadyExists);
    TempFile oldSource("PortableBeforeUpgrade.exe");
    TempFile newSource("PortableAfterUpgrade.exe");
    std::ofstream(oldSource.GetPath()) << "before";
    std::ofstream(newSource.GetPath()) << "after";
    const auto oldPath = oldDirectory.GetPath() / "before.exe";
    const auto newPath = newDirectory.GetPath() / "after.exe";
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });

    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = oldDirectory.GetPath();
    installer.RecordToIndex = recordToIndex;
    installer.SetDesiredState({ PortableFileEntry::CreateFileEntry(oldSource.GetPath(), oldPath, std::string(64, '0')) });
    installer.Install();

    PortableInstaller updater(ScopeEnum::User, Architecture::X64, productCode, operation);
    REQUIRE(updater.IsUpdate() == (operation == OperationType::Upgrade));
    REQUIRE_FALSE(updater.VerifyExpectedState());
    updater.TargetInstallLocation = newDirectory.GetPath();
    updater.RecordToIndex = recordToIndex;
    updater.SetDesiredState({ PortableFileEntry::CreateFileEntry(newSource.GetPath(), newPath, {}) });
    updater.Install();
    REQUIRE_FALSE(std::filesystem::exists(oldDirectory.GetPath()));
    REQUIRE(std::filesystem::exists(newPath));

    PortableInstaller uninstaller(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE(uninstaller.InstallLocation == newDirectory.GetPath());
    uninstaller.Uninstall();
    REQUIRE(std::filesystem::exists(newDirectory.GetPath()) == targetAlreadyExists);
}

TEST_CASE("PortableInstaller_RollbackRemovesPartialInstall", "[PortableInstaller]")
{
    const std::string productCode = "PortableRollbackStateTest";
    TempDirectory targetDirectory("PortableRollbackState", false);
    TempDirectory blockedAlias("PortableBlockedAlias", true);
    TempFile source("PortableRollbackSource.exe");
    std::ofstream(source.GetPath()) << "fresh";
    const auto targetPath = targetDirectory.GetPath() / "fresh.exe";
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });

    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = targetDirectory.GetPath();
    installer.RecordToIndex = true;
    installer.SetDesiredState({
        PortableFileEntry::CreateFileEntry(source.GetPath(), targetPath, {}),
        PortableFileEntry::CreateSymlinkEntry(blockedAlias.GetPath(), targetPath),
    });
    REQUIRE_THROWS_HR(installer.Install(), APPINSTALLER_CLI_ERROR_PORTABLE_SYMLINK_PATH_IS_DIRECTORY);
    REQUIRE(std::filesystem::exists(targetPath));

    const auto indexPath = targetDirectory.GetPath() / installer.GetPortableIndexFileName();
    REQUIRE(std::filesystem::exists(indexPath));
    installer.PrepareForCleanUp();
    installer.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath()));
    REQUIRE(std::filesystem::exists(blockedAlias.GetPath()));
}

TEST_CASE("PortableInstaller_ReinstallReplacesDirectoryTarget", "[PortableInstaller]")
{
    const bool trackedDirectory = GENERATE(false, true);
    CAPTURE(trackedDirectory);
    const std::string productCode = "PortableDirectoryReinstallTest";
    TempDirectory installRoot("PortableDirectoryReinstallRoot", true);
    TempDirectory oldSource("PortableDirectoryReinstallOld", true);
    TempDirectory newSource("PortableDirectoryReinstallNew", true);
    std::ofstream(oldSource.GetPath() / "old.txt") << "old";
    std::ofstream(newSource.GetPath() / "new.txt") << "new";
    const auto directoryPath = installRoot.GetPath() / "package";
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });

    if (trackedDirectory)
    {
        PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
        installer.TargetInstallLocation = installRoot.GetPath();
        installer.RecordToIndex = true;
        installer.SetDesiredState({ PortableFileEntry::CreateDirectoryEntry(oldSource.GetPath(), directoryPath) });
        installer.Install();
        REQUIRE(std::filesystem::exists(directoryPath / "old.txt"));
    }
    else
    {
        std::filesystem::create_directory(directoryPath);
    }

    PortableInstaller reinstaller(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    reinstaller.TargetInstallLocation = installRoot.GetPath();
    reinstaller.RecordToIndex = true;
    reinstaller.SetDesiredState({ PortableFileEntry::CreateDirectoryEntry(newSource.GetPath(), directoryPath) });
    REQUIRE_FALSE(reinstaller.IsUpdate());
    reinstaller.Install();
    REQUIRE(std::filesystem::exists(directoryPath / "new.txt"));
    REQUIRE_FALSE(std::filesystem::exists(directoryPath / "old.txt"));

    PortableInstaller uninstaller(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    uninstaller.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(directoryPath));
    REQUIRE(std::filesystem::exists(installRoot.GetPath()));
}

TEST_CASE("PortableInstaller_RollbackPreservesUnappliedDirectories", "[PortableInstaller]")
{
    const bool recordToIndex = GENERATE(false, true);
    const bool installFileFirst = GENERATE(false, true);
    CAPTURE(recordToIndex, installFileFirst);
    const std::string productCode = "PortableUnappliedDirectoriesTest";
    TempDirectory installRoot("PortableUnappliedDirectoriesRoot", true);
    TempDirectory directorySource("PortableUnappliedDirectorySource", true);
    TempFile fileSource("PortableAppliedFile.txt");
    std::ofstream(fileSource.GetPath()) << "new";
    const auto installedFile = installRoot.GetPath() / "new.txt";
    const auto failedDirectory = installRoot.GetPath() / "existing";
    const auto unattemptedDirectory = installRoot.GetPath() / "unattempted";
    std::filesystem::create_directory(failedDirectory);
    std::filesystem::create_directory(unattemptedDirectory);
    std::ofstream(failedDirectory / "keep.txt") << "existing";
    std::ofstream(unattemptedDirectory / "keep.txt") << "unattempted";

    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = installRoot.GetPath();
    installer.RecordToIndex = recordToIndex;
    std::vector<PortableFileEntry> desiredEntries;
    if (installFileFirst)
    {
        desiredEntries.emplace_back(PortableFileEntry::CreateFileEntry(fileSource.GetPath(), installedFile, {}));
    }
    desiredEntries.emplace_back(PortableFileEntry::CreateDirectoryEntry(directorySource.GetPath(), failedDirectory));
    desiredEntries.emplace_back(PortableFileEntry::CreateDirectoryEntry(directorySource.GetPath(), unattemptedDirectory));
    installer.SetDesiredState(desiredEntries);
    REQUIRE_THROWS_HR(installer.Install(), HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
    REQUIRE(std::filesystem::exists(installedFile) == installFileFirst);
    REQUIRE(std::filesystem::exists(directorySource.GetPath()));

    const auto indexPath = installRoot.GetPath() / installer.GetPortableIndexFileName();
    if (recordToIndex)
    {
        auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::Read);
        REQUIRE(index.GetAllPortableFiles().size() == static_cast<size_t>(installFileFirst ? 1 : 0));
    }

    installer.PrepareForCleanUp();
    installer.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(installedFile));
    REQUIRE_FALSE(std::filesystem::exists(indexPath));
    for (const auto& directory : { failedDirectory, unattemptedDirectory })
    {
        std::ifstream file(directory / "keep.txt");
        std::string contents;
        std::getline(file, contents);
        REQUIRE(contents == (directory == failedDirectory ? "existing" : "unattempted"));
    }
}

TEST_CASE("PortableInstaller_RollbackHandlesFailedReplacement", "[PortableInstaller]")
{
    const bool directoryEntry = GENERATE(false, true);
    CAPTURE(directoryEntry);
    const std::string productCode = "PortableUnindexedReplacementTest";
    TempDirectory installRoot("PortableUnindexedReplacementRoot", false);
    TempFile source("PortableUnindexedReplacementSource.txt");
    std::ofstream(source.GetPath()) << "source";
    const auto targetPath = installRoot.GetPath() / "missing.txt";
    auto desiredEntry = directoryEntry ?
        PortableFileEntry::CreateDirectoryEntry(source.GetPath(), targetPath) :
        PortableFileEntry::CreateFileEntry(source.GetPath(), targetPath, {});
    std::filesystem::remove(source.GetPath());

    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = installRoot.GetPath();
    installer.RecordToIndex = true;
    installer.SetDesiredState({ desiredEntry });
    REQUIRE_THROWS(installer.Install());
    if (directoryEntry)
    {
        REQUIRE_FALSE(std::filesystem::exists(targetPath));
    }

    {
        const auto indexPath = installRoot.GetPath() / installer.GetPortableIndexFileName();
        auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::Read);
        REQUIRE(index.Exists(desiredEntry));
    }
    installer.PrepareForCleanUp();
    REQUIRE_NOTHROW(installer.Uninstall());
    REQUIRE_FALSE(std::filesystem::exists(installRoot.GetPath()));
}

TEST_CASE("PortableInstaller_IndexFailureDoesNotInstallFile", "[PortableInstaller]")
{
    const std::string productCode = "PortableIndexFailureTest";
    TempDirectory installRoot("PortableIndexFailureRoot", true);
    TempFile source("PortableIndexFailureSource.txt");
    std::ofstream(source.GetPath()) << "replacement";
    const auto targetPath = installRoot.GetPath() / "existing.txt";
    std::ofstream(targetPath) << "original";
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = installRoot.GetPath();
    installer.RecordToIndex = true;
    installer.SetDesiredState({ PortableFileEntry::CreateFileEntry(source.GetPath(), targetPath, {}) });

    const auto indexPath = installRoot.GetPath() / installer.GetPortableIndexFileName();
    {
        auto index = PortableIndex::CreateNew(indexPath.u8string());
    }
    {
        auto connection = Connection::Create(indexPath.u8string(), Connection::OpenDisposition::ReadWrite);
        Statement::Create(connection,
            "CREATE TRIGGER FailPortableInsert BEFORE INSERT ON portable "
            "BEGIN SELECT RAISE(ABORT, 'Test index failure'); END;").Execute();
    }

    REQUIRE_THROWS(installer.Install());
    REQUIRE(std::filesystem::exists(source.GetPath()));
    installer.PrepareForCleanUp();
    REQUIRE_NOTHROW(installer.Uninstall());
    REQUIRE_FALSE(std::filesystem::exists(indexPath));
    std::ifstream targetFile(targetPath);
    std::string contents;
    std::getline(targetFile, contents);
    REQUIRE(contents == "original");
}

TEST_CASE("PortableInstaller_UninstallRemovesMissingIndexedEntries", "[PortableInstaller]")
{
    const std::string productCode = "PortableMissingIndexedEntriesTest";
    TempDirectory installRoot("PortableMissingIndexedEntriesRoot", false);
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = installRoot.GetPath();
    installer.RecordToIndex = true;
    installer.Install();

    {
        const auto indexPath = installRoot.GetPath() / installer.GetPortableIndexFileName();
        auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::ReadWrite);
        const auto missingFile = installRoot.GetPath() / "missing.exe";
        index.AddPortableFile(PortableFileEntry::CreateFileEntry({}, missingFile, std::string(64, '0')));
        index.AddPortableFile(PortableFileEntry::CreateHardlinkEntry(installRoot.GetPath() / "alias.exe", missingFile));
        index.AddPortableFile(PortableFileEntry::CreateSymlinkEntry(installRoot.GetPath() / "link.exe", missingFile));
        index.AddPortableFile(PortableFileEntry::CreateDirectoryEntry({}, installRoot.GetPath() / "missing"));
    }

    PortableInstaller uninstaller(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE(uninstaller.VerifyExpectedState());
    REQUIRE_NOTHROW(uninstaller.Uninstall());
    REQUIRE_FALSE(std::filesystem::exists(installRoot.GetPath()));
}

TEST_CASE("PortableInstaller_FailedDirectoryUpgradeRetainsOwnership", "[PortableInstaller]")
{
    const bool retryUpgrade = GENERATE(false, true);
    CAPTURE(retryUpgrade);
    const std::string productCode = "PortablePartialDirectoryUpgradeTest";
    TempDirectory installRoot("PortablePartialDirectoryUpgradeRoot", true);
    TempDirectory source("PortablePartialDirectoryUpgradeSource", true);
    const auto sourceSubdirectory = source.GetPath() / "nested";
    std::filesystem::create_directory(sourceSubdirectory);
    const auto sourceFile = sourceSubdirectory / "locked.txt";
    std::ofstream(sourceFile) << "replacement";
    const auto targetDirectory = installRoot.GetPath() / "package";
    const auto untouchedDirectory = installRoot.GetPath() / "untouched";
    std::filesystem::create_directory(untouchedDirectory);
    std::ofstream(untouchedDirectory / "keep.txt") << "untouched";
    const auto desiredEntry = PortableFileEntry::CreateDirectoryEntry(source.GetPath(), targetDirectory);
    const auto untouchedEntry = PortableFileEntry::CreateDirectoryEntry(source.GetPath(), untouchedDirectory);
    PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });

    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.TargetInstallLocation = installRoot.GetPath();
    installer.RecordToIndex = true;
    installer.Install();

    bool sameVolume = false;
    AppInstaller::Filesystem::TestHook_SetIsSameVolume_Override(&sameVolume);
    auto restoreVolume = wil::scope_exit([]()
        {
            AppInstaller::Filesystem::TestHook_SetIsSameVolume_Override(nullptr);
        });
    wil::unique_hfile lockedFile{ CreateFileW(sourceFile.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
    REQUIRE(lockedFile);

    PortableInstaller updater(ScopeEnum::User, Architecture::X64, productCode, OperationType::Upgrade);
    updater.TargetInstallLocation = installRoot.GetPath();
    updater.RecordToIndex = true;
    updater.SetDesiredState({ desiredEntry, untouchedEntry });
    REQUIRE_THROWS_AS(updater.Install(), std::filesystem::filesystem_error);
    REQUIRE(std::filesystem::is_directory(targetDirectory / "nested"));
    PortableARPEntry currentARPEntry(ScopeEnum::User, Architecture::X64, productCode);
    REQUIRE(currentARPEntry.Exists());

    {
        const auto indexPath = installRoot.GetPath() / updater.GetPortableIndexFileName();
        auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::Read);
        REQUIRE(index.GetAllPortableFiles().size() == 1);
        REQUIRE(index.Exists(desiredEntry));
        REQUIRE_FALSE(index.Exists(untouchedEntry));
    }

    lockedFile.reset();
    if (retryUpgrade)
    {
        PortableInstaller retry(ScopeEnum::User, Architecture::X64, productCode, OperationType::Upgrade);
        retry.TargetInstallLocation = installRoot.GetPath();
        retry.RecordToIndex = true;
        retry.SetDesiredState({ desiredEntry });
        REQUIRE(retry.VerifyExpectedState());
        REQUIRE_NOTHROW(retry.Install());
        REQUIRE(std::filesystem::exists(targetDirectory / "nested" / "locked.txt"));
    }

    PortableInstaller uninstaller(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE_FALSE(uninstaller.Purge);
    REQUIRE(uninstaller.VerifyExpectedState());
    REQUIRE_NOTHROW(uninstaller.Uninstall());
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory));
    std::ifstream untouchedFile(untouchedDirectory / "keep.txt");
    std::string contents;
    std::getline(untouchedFile, contents);
    REQUIRE(contents == "untouched");
}

TEST_CASE("PortableInstaller_InstallToRegistry", "[PortableInstaller]")
{
    TempDirectory tempDirectory = TestCommon::TempDirectory("TempDirectory", false);

    std::vector<PortableFileEntry> desiredTestState;

    TestCommon::TempFile testPortable("testPortable.txt");
    std::ofstream file(testPortable, std::ofstream::out);
    file.close();

    std::filesystem::path targetPath = tempDirectory.GetPath() / "testPortable.txt";
    std::filesystem::path symlinkPath = tempDirectory.GetPath() / "testSymlink.exe";

    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable.GetPath(), targetPath, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath, targetPath)));

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Install);
    portableInstaller.TargetInstallLocation = tempDirectory.GetPath();
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install();

    auto entry = portableInstaller.GetAppsAndFeaturesEntry();
    REQUIRE(entry.ProductCode == portableInstaller.GetProductCode());

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Uninstall);
    REQUIRE(portableInstaller2.ARPEntryExists());
    REQUIRE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));

    portableInstaller2.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.InstallLocation));
}

TEST_CASE("PortableInstaller_InstallToIndex_CreateInstallRoot", "[PortableInstaller]")
{
    TempDirectory installRootDirectory = TestCommon::TempDirectory("PortableInstallRoot", false);

    std::vector<PortableFileEntry> desiredTestState;

    TestCommon::TempFile testPortable("testPortable.txt");
    std::ofstream file1(testPortable, std::ofstream::out);
    file1.close();

    TestCommon::TempFile testPortable2("testPortable2.txt");
    std::ofstream file2(testPortable2, std::ofstream::out);
    file2.close();

    TestCommon::TempDirectory testDirectoryFolder("testDirectory", true);

    std::filesystem::path installRootPath = installRootDirectory.GetPath();
    std::filesystem::path targetPath = installRootPath / "testPortable.txt";
    std::filesystem::path targetPath2 = installRootPath / "testPortable2.txt";
    std::filesystem::path symlinkPath = installRootPath / "testSymlink.exe";
    std::filesystem::path symlinkPath2 = installRootPath / "testSymlink2.exe";
    std::filesystem::path directoryPath = installRootPath / "testDirectory";

    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable.GetPath(), targetPath, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable2.GetPath(), targetPath2, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath, targetPath)));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath2, targetPath2)));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateDirectoryEntry(testDirectoryFolder.GetPath(), directoryPath)));

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Install);
    portableInstaller.TargetInstallLocation = installRootDirectory.GetPath();
    portableInstaller.RecordToIndex = true;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install();

    REQUIRE(std::filesystem::exists(installRootPath / portableInstaller.GetPortableIndexFileName()));
    REQUIRE(std::filesystem::exists(targetPath));
    REQUIRE(std::filesystem::exists(targetPath2));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE(std::filesystem::exists(directoryPath));

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Uninstall);
    REQUIRE(portableInstaller2.ARPEntryExists());

    portableInstaller2.Uninstall();

    // Install root directory should be removed since it was created.
    REQUIRE_FALSE(std::filesystem::exists(installRootPath));
    REQUIRE_FALSE(std::filesystem::exists(targetPath));
    REQUIRE_FALSE(std::filesystem::exists(targetPath2));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE_FALSE(std::filesystem::exists(directoryPath));
}

TEST_CASE("PortableInstaller_InstallToIndex_ExistingInstallRoot", "[PortableInstaller]")
{
    TempDirectory installRootDirectory = TestCommon::TempDirectory("PortableInstallRoot", true);

    std::vector<PortableFileEntry> desiredTestState;

    TestCommon::TempFile testPortable("testPortable.txt");
    std::ofstream file1(testPortable, std::ofstream::out);
    file1.close();

    TestCommon::TempFile testPortable2("testPortable2.txt");
    std::ofstream file2(testPortable2, std::ofstream::out);
    file2.close();

    TestCommon::TempDirectory testDirectoryFolder("testDirectory", true);

    std::filesystem::path installRootPath = installRootDirectory.GetPath();
    std::filesystem::path targetPath = installRootPath / "testPortable.txt";
    std::filesystem::path targetPath2 = installRootPath / "testPortable2.txt";
    std::filesystem::path symlinkPath = installRootPath / "testSymlink.exe";
    std::filesystem::path symlinkPath2 = installRootPath / "testSymlink2.exe";
    std::filesystem::path directoryPath = installRootPath / "testDirectory";

    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable.GetPath(), targetPath, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable2.GetPath(), targetPath2, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath, targetPath)));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath2, targetPath2)));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateDirectoryEntry(testDirectoryFolder.GetPath(), directoryPath)));

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Install);
    portableInstaller.TargetInstallLocation = installRootDirectory.GetPath();
    portableInstaller.RecordToIndex = true;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install();

    REQUIRE(std::filesystem::exists(installRootPath / portableInstaller.GetPortableIndexFileName()));
    REQUIRE(std::filesystem::exists(targetPath));
    REQUIRE(std::filesystem::exists(targetPath2));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE(std::filesystem::exists(directoryPath));

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Uninstall);
    REQUIRE(portableInstaller2.ARPEntryExists());

    portableInstaller2.Uninstall();

    // Install root directory should still exist since it was created previously.
    REQUIRE(std::filesystem::exists(installRootPath));
    REQUIRE_FALSE(std::filesystem::exists(targetPath));
    REQUIRE_FALSE(std::filesystem::exists(targetPath2));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE_FALSE(std::filesystem::exists(directoryPath));
}

TEST_CASE("PortableInstaller_UnicodeSymlinkPath", "[PortableInstaller]")
{
    TempDirectory tempDirectory = TestCommon::TempDirectory("TempDirectory", false);

    // Modify install location path to include unicode characters.
    std::filesystem::path testInstallLocation = tempDirectory.GetPath() / std::filesystem::path{ ConvertToUTF16("романтический") };

    std::vector<PortableFileEntry> desiredTestState;

    TestCommon::TempFile testPortable("testPortable.txt");
    std::ofstream file(testPortable, std::ofstream::out);
    file.close();

    std::filesystem::path targetPath = testInstallLocation / "testPortable.txt";
    std::filesystem::path symlinkPath = tempDirectory.GetPath() / "testSymlink.exe";

    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateFileEntry(testPortable.GetPath(), targetPath, {})));
    desiredTestState.emplace_back(std::move(PortableFileEntry::CreateSymlinkEntry(symlinkPath, targetPath)));

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Install);
    portableInstaller.TargetInstallLocation = testInstallLocation;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install();

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode", OperationType::Uninstall);
    REQUIRE(portableInstaller2.ARPEntryExists());
    REQUIRE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));

    portableInstaller2.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.InstallLocation));
}

namespace
{
    using RegistryKey = AppInstaller::Registry::Key;
    using RegistryValue = AppInstaller::Registry::Value;

    constexpr std::wstring_view s_UninstallPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";

    // Puts the portable ARP entries under a scratch key in HKCU for each registry view, so that machine scope runs without elevation.
    struct PortableARPRegistryOverride
    {
        PortableARPRegistryOverride()
        {
            // ARP entries are not volatile, so neither can the scratch keys be.
            RegistryKey::DeleteTree(HKEY_CURRENT_USER, s_RootPath);
            Root64 = RegistryKey::Create(HKEY_CURRENT_USER, s_RootPath + L"\\64");
            Root32 = RegistryKey::Create(HKEY_CURRENT_USER, s_RootPath + L"\\32");
            TestHook_SetPortableARPRoot_Override([this](ScopeEnum, REGSAM view) -> HKEY { return Root(view); });
        }

        ~PortableARPRegistryOverride()
        {
            TestHook_SetPortableARPRoot_Override({});
            Root64 = RegistryKey{};
            Root32 = RegistryKey{};
            RegistryKey::DeleteTree(HKEY_CURRENT_USER, s_RootPath);
        }

        HKEY Root(REGSAM view) const
        {
            return view == KEY_WOW64_32KEY ? static_cast<HKEY>(Root32) : static_cast<HKEY>(Root64);
        }

        RegistryKey Open(REGSAM view, const std::string& productCode) const
        {
            return RegistryKey::OpenIfExists(Root(view), std::wstring{ s_UninstallPath } + ConvertToUTF16(productCode), 0, KEY_ALL_ACCESS);
        }

        bool Exists(REGSAM view, const std::string& productCode) const
        {
            return static_cast<bool>(Open(view, productCode));
        }

        RegistryKey CreateEntry(REGSAM view, const std::string& productCode, const std::wstring& packageIdentifier) const
        {
            RegistryKey key = RegistryKey::Create(Root(view), std::wstring{ s_UninstallPath } + ConvertToUTF16(productCode));
            key.SetValue(std::wstring{ AppInstaller::Registry::Portable::ToString(PortableValueName::WinGetPackageIdentifier) }, packageIdentifier, REG_SZ);
            key.SetValue(std::wstring{ AppInstaller::Registry::Portable::ToString(PortableValueName::WinGetSourceIdentifier) }, L"*DefaultSource", REG_SZ);
            key.SetValue(std::wstring{ AppInstaller::Registry::Portable::ToString(PortableValueName::InstallLocation) }, L"C:\\Portable\\" + packageIdentifier, REG_SZ);
            return key;
        }

        RegistryKey Root64;
        RegistryKey Root32;

    private:
        static inline const std::wstring s_RootPath = L"WinGetPortableARPEntryTests";
    };

    std::string GetString(const RegistryKey& key, PortableValueName valueName)
    {
        auto value = key[std::wstring{ AppInstaller::Registry::Portable::ToString(valueName) }];
        REQUIRE(value.has_value());
        return value->GetValue<RegistryValue::Type::String>();
    }

    std::string GetString(const PortableARPEntry& entry, PortableValueName valueName)
    {
        auto value = entry[valueName];
        REQUIRE(value.has_value());
        return value->GetValue<RegistryValue::Type::String>();
    }
}

TEST_CASE("PortableARPEntry_RegistryView", "[PortableInstaller]")
{
    const ScopeEnum scope = GENERATE(ScopeEnum::User, ScopeEnum::Machine);
    const Architecture arch = GENERATE(Architecture::X64, Architecture::Arm64, Architecture::X86, Architecture::Neutral);
    CAPTURE(scope, arch);
    const bool is64BitView = scope == ScopeEnum::User || arch == Architecture::X64 || arch == Architecture::Arm64;
    const REGSAM expectedView = is64BitView ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
    const REGSAM otherView = is64BitView ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
    const std::string productCode = "PortableARPViewTest";
    PortableARPRegistryOverride registry;

    PortableARPEntry entry(scope, arch, productCode);
    REQUIRE_FALSE(entry.Exists());
    entry.SetValue(PortableValueName::WinGetPackageIdentifier, std::string_view{ "Test.Package" });

    REQUIRE(GetString(registry.Open(expectedView, productCode), PortableValueName::WinGetPackageIdentifier) == "Test.Package");
    REQUIRE_FALSE(registry.Exists(otherView, productCode));

    entry.Delete();
    REQUIRE_FALSE(registry.Exists(expectedView, productCode));
}

TEST_CASE("PortableARPEntry_Arm64LegacyEntryMoved", "[PortableInstaller]")
{
    const bool explicitMove = GENERATE(false, true);
    CAPTURE(explicitMove);
    const std::string productCode = "PortableARPLegacyTest";
    PortableARPRegistryOverride registry;
    registry.CreateEntry(KEY_WOW64_32KEY, productCode, L"Test.Package");

    PortableARPEntry entry(ScopeEnum::Machine, Architecture::Arm64, productCode);
    REQUIRE(entry.Exists());
    REQUIRE(GetString(entry, PortableValueName::WinGetPackageIdentifier) == "Test.Package");
    REQUIRE(registry.Exists(KEY_WOW64_32KEY, productCode));
    REQUIRE_FALSE(registry.Exists(KEY_WOW64_64KEY, productCode));

    if (explicitMove)
    {
        entry.MoveFromLegacyView();
        REQUIRE_FALSE(registry.Exists(KEY_WOW64_32KEY, productCode));
    }

    entry.SetValue(PortableValueName::DisplayVersion, std::string_view{ "2.0" });

    REQUIRE_FALSE(registry.Exists(KEY_WOW64_32KEY, productCode));
    RegistryKey key = registry.Open(KEY_WOW64_64KEY, productCode);
    REQUIRE(key);
    REQUIRE(GetString(key, PortableValueName::WinGetPackageIdentifier) == "Test.Package");
    REQUIRE(GetString(key, PortableValueName::InstallLocation) == "C:\\Portable\\Test.Package");
    REQUIRE(GetString(key, PortableValueName::DisplayVersion) == "2.0");
    REQUIRE(GetString(entry, PortableValueName::DisplayVersion) == "2.0");

    PortableARPEntry reopened(ScopeEnum::Machine, Architecture::Arm64, productCode);
    REQUIRE(reopened.Exists());
    REQUIRE(GetString(reopened, PortableValueName::WinGetPackageIdentifier) == "Test.Package");
    reopened.Delete();
    REQUIRE_FALSE(registry.Exists(KEY_WOW64_64KEY, productCode));
    REQUIRE_FALSE(registry.Exists(KEY_WOW64_32KEY, productCode));
}

TEST_CASE("PortableARPEntry_Arm64LegacyEntryDeletedInPlace", "[PortableInstaller]")
{
    const std::string productCode = "PortableARPLegacyDeleteTest";
    PortableARPRegistryOverride registry;
    registry.CreateEntry(KEY_WOW64_32KEY, productCode, L"Test.Package");

    PortableARPEntry entry(ScopeEnum::Machine, Architecture::Arm64, productCode);
    REQUIRE(entry.Exists());
    entry.Delete();

    REQUIRE_FALSE(registry.Exists(KEY_WOW64_32KEY, productCode));
    REQUIRE_FALSE(registry.Exists(KEY_WOW64_64KEY, productCode));
}

TEST_CASE("PortableARPEntry_Arm64EntryInBothViews", "[PortableInstaller]")
{
    const std::string productCode = "PortableARPBothViewsTest";
    PortableARPRegistryOverride registry;
    registry.CreateEntry(KEY_WOW64_32KEY, productCode, L"X86.Package");
    registry.CreateEntry(KEY_WOW64_64KEY, productCode, L"Arm64.Package");

    PortableARPEntry entry(ScopeEnum::Machine, Architecture::Arm64, productCode);
    REQUIRE(entry.Exists());
    REQUIRE(GetString(entry, PortableValueName::WinGetPackageIdentifier) == "Arm64.Package");
    entry.SetValue(PortableValueName::DisplayVersion, std::string_view{ "2.0" });

    REQUIRE(GetString(registry.Open(KEY_WOW64_64KEY, productCode), PortableValueName::DisplayVersion) == "2.0");
    RegistryKey x86Key = registry.Open(KEY_WOW64_32KEY, productCode);
    REQUIRE(x86Key);
    REQUIRE(GetString(x86Key, PortableValueName::WinGetPackageIdentifier) == "X86.Package");
    REQUIRE_FALSE(x86Key[std::wstring{ AppInstaller::Registry::Portable::ToString(PortableValueName::DisplayVersion) }].has_value());
}

TEST_CASE("PortableARPEntry_Arm64LegacyEntryMoveFailureKeepsOldEntry", "[PortableInstaller]")
{
    const std::string productCode = "PortableARPLegacyFailureTest";
    const std::wstring blockingSubKey = L"Blocking";
    PortableARPRegistryOverride registry;
    RegistryKey legacyKey = registry.CreateEntry(KEY_WOW64_32KEY, productCode, L"Test.Package");
    // The old key can't be deleted while it has a subkey, so the move fails after the copy.
    RegistryKey::Create(legacyKey, blockingSubKey);

    {
        PortableARPEntry entry(ScopeEnum::Machine, Architecture::Arm64, productCode);
        REQUIRE_THROWS(entry.MoveFromLegacyView());
    }

    REQUIRE_FALSE(registry.Exists(KEY_WOW64_64KEY, productCode));
    REQUIRE(GetString(registry.Open(KEY_WOW64_32KEY, productCode), PortableValueName::WinGetPackageIdentifier) == "Test.Package");

    RegistryKey::Delete(legacyKey, blockingSubKey, 0);
    PortableARPEntry entry(ScopeEnum::Machine, Architecture::Arm64, productCode);
    REQUIRE(entry.Exists());
    entry.MoveFromLegacyView();

    REQUIRE_FALSE(registry.Exists(KEY_WOW64_32KEY, productCode));
    RegistryKey key = registry.Open(KEY_WOW64_64KEY, productCode);
    REQUIRE(key);
    REQUIRE(GetString(key, PortableValueName::WinGetPackageIdentifier) == "Test.Package");
}

TEST_CASE("PortableInstallFlow_Arm64LegacyEntryMoveFailureKeepsRegistration", "[PortableInstaller][workflow]")
{
    namespace Execution = AppInstaller::CLI::Execution;
    PortableARPRegistryOverride registry;
    TempDirectory targetDirectory("PortableArm64Legacy", false);

    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Portable.yaml"));
    manifest.Id = "Portable.Arm64Legacy";
    manifest.Installers.at(0).Arch = Architecture::Arm64;
    const std::string productCode = MakeSuitablePathPart(manifest.Id + "_*DefaultSource");
    RegistryKey legacyKey = registry.CreateEntry(KEY_WOW64_32KEY, productCode, L"Portable.Arm64Legacy");
    // The old key can't be deleted while it has a subkey, so the move fails.
    RegistryKey::Create(legacyKey, std::wstring{ L"Blocking" });

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Args.AddArg(Execution::Args::Type::InstallLocation, targetDirectory);
    context.Args.AddArg(Execution::Args::Type::InstallScope, std::string_view{ "machine" });
    context.Add<Execution::Data::Installer>(manifest.Installers.at(0));
    context.Add<Execution::Data::Manifest>(std::move(manifest));

    // The move fails before PortableInstallImpl, so its rollback can't delete the registration.
    REQUIRE_THROWS(context <<
        InitializePortableInstaller <<
        VerifyPackageAndSourceMatch <<
        PortableInstallImpl);
    INFO(output.str());

    REQUIRE_FALSE(registry.Exists(KEY_WOW64_64KEY, productCode));
    RegistryKey key = registry.Open(KEY_WOW64_32KEY, productCode);
    REQUIRE(key);
    REQUIRE(GetString(key, PortableValueName::WinGetPackageIdentifier) == "Portable.Arm64Legacy");
    REQUIRE(GetString(key, PortableValueName::InstallLocation) == "C:\\Portable\\Portable.Arm64Legacy");
}
