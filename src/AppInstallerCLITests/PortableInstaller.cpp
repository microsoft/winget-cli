// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include <AppInstallerErrors.h>
#include <AppInstallerStrings.h>
#include <PortableInstaller.h>
#include <Resources.h>
#include <Public/AppInstallerArchitecture.h>
#include <winget/Filesystem.h>
#include <winget/Manifest.h>
#include <winget/PathVariable.h>
#include <winget/PortableARPEntry.h>
#include <winget/SQLiteStorageBase.h>
#include <Microsoft/Schema/IPortableIndex.h>
#include <winget/PortableIndex.h>

using namespace std::string_literals;
using namespace std::string_view_literals;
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

namespace
{
    struct PreviewLinksOverride
    {
        PreviewLinksOverride(const std::filesystem::path& links) :
            m_original(AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation))
        {
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, links);
        }

        ~PreviewLinksOverride()
        {
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, m_original);
        }

    private:
        AppInstaller::Filesystem::PathDetails m_original;
    };

    PortableFileEntry PreviewAliasEntry(const std::filesystem::path& alias, const std::string& hash)
    {
        PortableFileEntry result;
        // Persisted by released 1.30 previews, including when alias creation fell back to copying.
        result.FileType = static_cast<PortableFileType>(4);
        result.SetFilePath(std::filesystem::weakly_canonical(alias));
        result.SHA256 = hash;
        return result;
    }
}

TEST_CASE("PortableInstaller_PreviewAliasTransitions", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const int layout = GENERATE(0, 1, 2);
    const int publication = GENERATE(0, 1, 2, 3);
    const bool copiedAlias = GENERATE(false, true);
    const bool upgrade = GENERATE(false, true);
    CAPTURE(layout, publication, copiedAlias, upgrade);
    const bool indexed = layout != 0;
    const bool nested = layout == 2;
    const bool missingLink = publication == 1 || publication == 3;
    TempDirectory root("PreviewPortableRoot", true);
    TempDirectory links("PreviewPortableLinks", true);
    TempDirectory nextRoot("PreviewPortableUpgrade", true);
    const auto linksPath = publication == 2 ? root.GetPath() : links.GetPath();
    PreviewLinksOverride linksOverride(linksPath);
    const auto original = root.GetPath() / (nested ? L"bin\\original.exe" : L"original.exe");
    const auto alias = original.parent_path() / L"command.exe";
    const auto published = linksPath / L"command.exe";
    std::filesystem::create_directories(original.parent_path());
    { std::ofstream out(original); out << "preview payload"; }
    const auto hash = SHA256::ConvertToString(SHA256::ComputeHashFromFile(original));
    if (alias != published)
    {
        if (copiedAlias)
        {
            std::filesystem::copy_file(original, alias);
        }
        else
        {
            std::filesystem::create_hard_link(original, alias);
        }
    }
    if (!missingLink)
    {
        std::filesystem::create_symlink(original, published);
    }
    const auto userFile = root.GetPath() / L"keep.txt";
    { std::ofstream out(userFile); out << "user data"; }
    const auto userHash = SHA256::ComputeHashFromFile(userFile);
    const auto foreignLink = linksPath / L"foreign.exe";
    std::filesystem::create_symlink(userFile, foreignLink);
    PathVariable pathVariable(ScopeEnum::User);
    REQUIRE(pathVariable.Append(linksPath));
    REQUIRE(pathVariable.Append(std::filesystem::path{ linksPath.wstring() + L"-backup" }));
    if (missingLink)
    {
        REQUIRE(pathVariable.Append(original.parent_path()));
    }
    const auto originalPath = pathVariable.GetPathValue();
    const std::string productCode = "PortablePreviewTransition";
    PortableARPEntry registration(ScopeEnum::User, Architecture::X64, productCode);
    registration.SetValue(PortableValueName::InstallLocation, root.GetPath().wstring());
    registration.SetValue(PortableValueName::PortableTargetFullPath, original.wstring());
    registration.SetValue(PortableValueName::PortableSymlinkFullPath, published.wstring());
    registration.SetValue(PortableValueName::SHA256, hash);
    bool fallback = publication == 1;
    registration.SetValue(PortableValueName::InstallDirectoryAddedToPath, fallback);
    const auto indexPath = root.GetPath() / ConvertToUTF16(productCode + ".db");
    if (indexed)
    {
        auto index = PortableIndex::CreateNew(indexPath.u8string());
        if (nested)
        {
            index.AddPortableFile(PortableFileEntry::CreateDirectoryEntry({}, original.parent_path()));
        }
        else
        {
            index.AddPortableFile(PortableFileEntry::CreateFileEntry({}, original, hash));
        }
        if (alias != published)
        {
            index.AddPortableFile(PreviewAliasEntry(alias, hash));
        }
        index.AddPortableFile(PortableFileEntry::CreateSymlinkEntry(published, original));
    }

    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, upgrade ? OperationType::Upgrade : OperationType::Uninstall);
    REQUIRE(installer.VerifyExpectedState());
    if (upgrade)
    {
        TempFile source("PortableRollbackUpgrade.exe");
        { std::ofstream out(source.GetPath()); out << "replacement payload"; }
        const auto nextTarget = nextRoot.GetPath() / L"new-command.exe";
        const auto nextLink = linksPath / L"new-command.exe";
        installer.TargetInstallLocation = nextRoot.GetPath();
        installer.RecordToIndex = indexed;
        installer.SetDesiredState({
            PortableFileEntry::CreateFileEntry(source.GetPath(), nextTarget, {}),
            PortableFileEntry::CreateSymlinkEntry(nextLink, nextTarget) });
        installer.Install();
        REQUIRE(std::filesystem::exists(nextTarget));
        REQUIRE(AppInstaller::Filesystem::VerifySymlink(nextLink, nextTarget));
        REQUIRE_FALSE(std::filesystem::exists(original));
        REQUIRE_FALSE(std::filesystem::exists(alias));
        REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(published));
        PortableInstaller afterUpgrade(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
        REQUIRE(afterUpgrade.VerifyExpectedState());
        afterUpgrade.Uninstall();
        REQUIRE_FALSE(std::filesystem::exists(nextTarget));
        REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(nextLink));
    }
    else
    {
        installer.Uninstall();
    }

    REQUIRE_FALSE(std::filesystem::exists(original));
    REQUIRE_FALSE(std::filesystem::exists(alias));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(published));
    REQUIRE_FALSE(std::filesystem::exists(indexPath));
    REQUIRE_FALSE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
    REQUIRE(SHA256::AreEqual(userHash, SHA256::ComputeHashFromFile(userFile)));
    REQUIRE(AppInstaller::Filesystem::VerifySymlink(foreignLink, userFile));
    REQUIRE(pathVariable.GetPathValue() == originalPath);
    if (missingLink)
    {
        const auto message = AppInstaller::CLI::Resource::String::PortablePathEntryPreserved(
            LocIndView{ original.parent_path().u8string() }).get();
        REQUIRE(installer.GetOutputMessage().find(message) != std::string::npos);
    }
}

TEST_CASE("PortableInstaller_PreviewAliasDoesNotFollowPublishedLink", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TempDirectory root("PreviewLinkTraversalRoot", true);
    TempDirectory links("PreviewLinkTraversalLinks", true);
    PreviewLinksOverride linksOverride(links.GetPath());
    const auto original = root.GetPath() / L"original.exe";
    const auto alias = root.GetPath() / L"command.exe";
    const auto published = links.GetPath() / L"command.exe";
    { std::ofstream out(original); out << "preview payload"; }
    const auto hash = SHA256::ConvertToString(SHA256::ComputeHashFromFile(original));
    std::filesystem::create_hard_link(original, alias);
    std::filesystem::create_symlink(published, published);
    // A looping link makes accidental traversal fail even outside a packaged process.
    REQUIRE_THROWS_AS(std::filesystem::weakly_canonical(published), std::filesystem::filesystem_error);
    const std::string productCode = "PortablePreviewLinkTraversal";
    PortableARPEntry registration(ScopeEnum::User, Architecture::X64, productCode);
    registration.SetValue(PortableValueName::InstallLocation, root.GetPath().wstring());
    registration.SetValue(PortableValueName::PortableTargetFullPath, original.wstring());
    registration.SetValue(PortableValueName::PortableSymlinkFullPath, published.wstring());
    registration.SetValue(PortableValueName::SHA256, hash);

    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE_FALSE(installer.VerifyExpectedState());
    REQUIRE(SHA256::ConvertToString(SHA256::ComputeHashFromFile(alias)) == hash);
    REQUIRE(std::filesystem::read_symlink(published) == published);
    REQUIRE(std::filesystem::remove(published));
    std::filesystem::create_symlink(original, published);
    REQUIRE(installer.VerifyExpectedState());
    installer.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(original));
    REQUIRE_FALSE(std::filesystem::exists(alias));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(published));
    REQUIRE_FALSE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
}

TEST_CASE("PortableInstaller_PreviewAliasVerification", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const bool indexed = GENERATE(false, true);
    TempDirectory root("PreviewModifiedRoot", true);
    TempDirectory links("PreviewModifiedLinks", true);
    PreviewLinksOverride linksOverride(links.GetPath());
    const auto original = root.GetPath() / L"original.exe";
    const auto alias = root.GetPath() / L"command.exe";
    { std::ofstream out(original); out << "original payload"; }
    const auto hash = SHA256::ConvertToString(SHA256::ComputeHashFromFile(original));
    { std::ofstream out(alias); out << "user replacement"; }
    const auto replacementHash = SHA256::ComputeHashFromFile(alias);
    const std::string productCode = "PortablePreviewModified";
    PortableARPEntry registration(ScopeEnum::User, Architecture::X64, productCode);
    registration.SetValue(PortableValueName::InstallLocation, root.GetPath().wstring());
    registration.SetValue(PortableValueName::PortableTargetFullPath, original.wstring());
    registration.SetValue(PortableValueName::PortableSymlinkFullPath, (links.GetPath() / L"command.exe").wstring());
    registration.SetValue(PortableValueName::SHA256, hash);
    if (indexed)
    {
        auto index = PortableIndex::CreateNew((root.GetPath() / ConvertToUTF16(productCode + ".db")).u8string());
        index.AddPortableFile(PortableFileEntry::CreateFileEntry({}, original, hash));
        index.AddPortableFile(PreviewAliasEntry(alias, hash));
    }
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE_FALSE(installer.VerifyExpectedState());
    REQUIRE(SHA256::AreEqual(replacementHash, SHA256::ComputeHashFromFile(alias)));
    REQUIRE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
}

TEST_CASE("PortableInstaller_PreviewCleanupFailureRetainsRecords", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const bool unknownType = GENERATE(false, true);
    TempDirectory root("PreviewLockedRoot", true);
    TempDirectory links("PreviewLockedLinks", true);
    PreviewLinksOverride linksOverride(links.GetPath());
    const auto alias = root.GetPath() / L"command.exe";
    { std::ofstream out(alias); out << "locked alias"; }
    const auto hash = SHA256::ConvertToString(SHA256::ComputeHashFromFile(alias));
    const std::string productCode = "PortablePreviewLocked";
    PortableARPEntry registration(ScopeEnum::User, Architecture::X64, productCode);
    registration.SetValue(PortableValueName::InstallLocation, root.GetPath().wstring());
    const auto indexPath = root.GetPath() / ConvertToUTF16(productCode + ".db");
    auto entry = PreviewAliasEntry(alias, hash);
    if (unknownType)
    {
        entry.FileType = static_cast<PortableFileType>(99);
    }
    {
        auto index = PortableIndex::CreateNew(indexPath.u8string());
        index.AddPortableFile(entry);
    }
    wil::unique_hfile lock;
    if (!unknownType)
    {
        lock.reset(CreateFileW(alias.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        REQUIRE(lock);
    }
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE_THROWS(installer.Uninstall());
    REQUIRE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
    REQUIRE(std::filesystem::exists(alias));
    {
        auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::Read);
        REQUIRE(index.Exists(entry));
    }
    if (!unknownType)
    {
        lock.reset();
        PortableInstaller retry(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
        REQUIRE(retry.VerifyExpectedState());
        retry.Uninstall();
        REQUIRE_FALSE(std::filesystem::exists(alias));
        REQUIRE_FALSE(std::filesystem::exists(indexPath));
        REQUIRE_FALSE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
    }
}

TEST_CASE("PortableInstaller_PreviewAliasReplacedBySymlink", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const bool broken = GENERATE(false, true);
    TempDirectory root("PreviewReplacedRoot", true);
    TempDirectory links("PreviewReplacedLinks", true);
    PreviewLinksOverride linksOverride(links.GetPath());
    TempFile foreign("PreviewForeignPayload.exe");
    if (!broken)
    {
        std::ofstream out(foreign.GetPath()); out << "same payload";
    }
    const auto alias = root.GetPath() / L"command.exe";
    { std::ofstream out(alias); out << "same payload"; }
    const auto hash = SHA256::ConvertToString(SHA256::ComputeHashFromFile(alias));
    const auto entry = PreviewAliasEntry(alias, hash);
    const std::string productCode = "PortablePreviewReplaced";
    PortableARPEntry registration(ScopeEnum::User, Architecture::X64, productCode);
    registration.SetValue(PortableValueName::InstallLocation, root.GetPath().wstring());
    const auto indexPath = root.GetPath() / ConvertToUTF16(productCode + ".db");
    {
        auto index = PortableIndex::CreateNew(indexPath.u8string());
        index.AddPortableFile(entry);
    }
    REQUIRE(std::filesystem::remove(alias));
    std::filesystem::create_symlink(foreign.GetPath(), alias);
    PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall);
    REQUIRE_FALSE(installer.VerifyExpectedState());
    REQUIRE_THROWS_HR(installer.Uninstall(), APPINSTALLER_CLI_ERROR_PORTABLE_UNINSTALL_FAILED);
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(alias));
    REQUIRE(PortableARPEntry(ScopeEnum::User, Architecture::X64, productCode).Exists());
    auto index = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::Read);
    REQUIRE(index.Exists(entry));
    if (!broken)
    {
        REQUIRE(SHA256::ConvertToString(SHA256::ComputeHashFromFile(foreign.GetPath())) == hash);
    }
}

TEST_CASE("PortableARPEntry_LazyRegistration", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const auto scope = GENERATE(ScopeEnum::User, ScopeEnum::Machine);
    const auto arch = GENERATE(Architecture::X86, Architecture::X64);
    const int firstWrite = GENERATE(0, 1, 2, 3);
    const std::string productCode = "PortableLazyRegistration";
    const std::wstring subKey = std::wstring{ scope == ScopeEnum::Machine && arch == Architecture::X86 ?
        L"Software\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" :
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" } + ConvertToUTF16(productCode);
    const HKEY root = testEnvironment.GetARPRegistryRoot(scope);
    REQUIRE_FALSE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));

    {
        PortableARPEntry entry{ scope, arch, productCode };
        PortableARPEntry observer{ scope, arch, productCode };
        REQUIRE_FALSE(entry.Exists());
        REQUIRE_FALSE(entry[PortableValueName::DisplayName]);
        REQUIRE_FALSE(entry.GetKey());
        REQUIRE_FALSE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));

        if (firstWrite == 1)
        {
            entry.SetValue(PortableValueName::DisplayName, std::wstring{ L"Portable test" });
            const auto value = observer[PortableValueName::DisplayName];
            REQUIRE(value);
            REQUIRE(value->GetValue<AppInstaller::Registry::Value::Type::String>() == "Portable test");
        }
        else if (firstWrite == 2)
        {
            entry.SetValue(PortableValueName::DisplayName, "Portable test"sv);
        }
        else if (firstWrite == 3)
        {
            bool addedToPath = true;
            entry.SetValue(PortableValueName::InstallDirectoryAddedToPath, addedToPath);
        }

        REQUIRE_FALSE(entry.Exists());
        REQUIRE(static_cast<bool>(AppInstaller::Registry::Key::OpenIfExists(root, subKey)) == (firstWrite != 0));
    }

    REQUIRE(static_cast<bool>(AppInstaller::Registry::Key::OpenIfExists(root, subKey)) == (firstWrite != 0));
}

TEST_CASE("PortableARPEntry_RecoveryRequiresEmptyKey", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const auto scope = GENERATE(ScopeEnum::User, ScopeEnum::Machine);
    const auto arch = GENERATE(Architecture::X86, Architecture::X64);
    const int contents = GENERATE(0, 1, 2, 3);
    const std::wstring subKey = std::wstring{ scope == ScopeEnum::Machine && arch == Architecture::X86 ?
        L"Software\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" :
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" } + L"PortableRecovery";
    auto key = AppInstaller::Registry::Key::Create(testEnvironment.GetARPRegistryRoot(scope), subKey, REG_OPTION_VOLATILE);
    if (contents == 1)
    {
        key.SetValue(L"DisplayName", L"");
    }
    else if (contents == 2)
    {
        key.SetValue(L"", L"");
    }
    else if (contents == 3)
    {
        AppInstaller::Registry::Key::Create(key, L"Child", REG_OPTION_VOLATILE);
    }

    PortableARPEntry entry{ scope, arch, "PortableRecovery" };
    REQUIRE(entry.Exists());
    REQUIRE(entry.PrepareForRecovery() == (contents == 0));
    if (contents == 0)
    {
        entry.SetValue(PortableValueName::DisplayName, "Recovered"sv);
        const auto value = key[std::wstring{ L"DisplayName" }];
        REQUIRE(value);
        REQUIRE(value->GetValue<AppInstaller::Registry::Value::Type::String>() == "Recovered");
    }
}

TEST_CASE("PortableARPEntry_RecoveryRechecksFirstWrite", "[PortableInstaller][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    const int mutation = GENERATE(0, 1, 2, 3);
    const int setter = GENERATE(0, 1, 2);
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortableRecovery";
    const HKEY root = testEnvironment.GetARPRegistryRoot(ScopeEnum::User);
    auto key = AppInstaller::Registry::Key::Create(root, subKey, REG_OPTION_VOLATILE);
    PortableARPEntry entry{ ScopeEnum::User, Architecture::X64, "PortableRecovery" };
    REQUIRE(entry.PrepareForRecovery());

    HRESULT expectedError = APPINSTALLER_CLI_ERROR_PORTABLE_PACKAGE_ALREADY_EXISTS;
    if (mutation == 0)
    {
        key.SetValue(L"Protected", L"");
    }
    else if (mutation == 1)
    {
        key.SetValue(L"", L"");
    }
    else if (mutation == 2)
    {
        AppInstaller::Registry::Key::Create(key, L"Child", REG_OPTION_VOLATILE);
    }
    else
    {
        REQUIRE(AppInstaller::Registry::Key::Delete(root, subKey, KEY_WOW64_64KEY));
        expectedError = HRESULT_FROM_WIN32(ERROR_KEY_DELETED);
    }

    if (setter == 0)
    {
        REQUIRE_THROWS_HR(entry.SetValue(PortableValueName::DisplayName, std::wstring{ L"Do not write" }), expectedError);
    }
    else if (setter == 1)
    {
        REQUIRE_THROWS_HR(entry.SetValue(PortableValueName::DisplayName, "Do not write"sv), expectedError);
    }
    else
    {
        bool value = true;
        REQUIRE_THROWS_HR(entry.SetValue(PortableValueName::InstallDirectoryAddedToPath, value), expectedError);
    }

    if (mutation != 3)
    {
        REQUIRE_FALSE(key[std::wstring{ L"DisplayName" }]);
        REQUIRE_FALSE(key[std::wstring{ L"InstallDirectoryAddedToPath" }]);
    }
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
