// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "ExecutionContext.h"
#include "PortableInstaller.h"
#include <winget/Manifest.h>
#include <winget/ManifestCommon.h>
#include <winget/Filesystem.h>
#include <winget/PathVariable.h>
#include <winget/PortableIndex.h>
#include <AppInstallerErrors.h>
#include <AppInstallerRuntime.h>
#include <Workflows/WorkflowBase.h>

using namespace AppInstaller::Utility;
using namespace AppInstaller::Registry;
using namespace AppInstaller::Registry::Portable;
using namespace AppInstaller::Registry::Environment;
using namespace AppInstaller::Repository;
using namespace AppInstaller::SQLite;
using namespace AppInstaller::Repository::Microsoft;
using namespace AppInstaller::Repository::Microsoft::Schema;
using namespace AppInstaller::CLI::Workflow;

namespace AppInstaller::CLI::Portable
{
    std::filesystem::path GetPortableLinksLocation(Manifest::ScopeEnum scope)
    {
        if (scope == Manifest::ScopeEnum::Machine)
        {
            return Runtime::GetPathTo(Runtime::PathName::PortableLinksMachineLocation);
        }
        else
        {
            return Runtime::GetPathTo(Runtime::PathName::PortableLinksUserLocation);
        }
    }

    std::filesystem::path GetPortableInstallRoot(Manifest::ScopeEnum scope, Utility::Architecture arch)
    {
        if (scope == Manifest::ScopeEnum::Machine)
        {
            if (arch == Utility::Architecture::X86)
            {
                return Runtime::GetPathTo(Runtime::PathName::PortablePackageMachineRootX86);
            }
            else
            {
                return Runtime::GetPathTo(Runtime::PathName::PortablePackageMachineRoot);
            }
        }
        else
        {
            return Runtime::GetPathTo(Runtime::PathName::PortablePackageUserRoot);
        }
    }

    bool VerifyPortableFile(AppInstaller::Portable::PortableFileEntry& entry)
    {
        std::filesystem::path filePath = entry.GetFilePath();
        PortableFileType fileType = entry.FileType;

        if (fileType == PortableFileType::File)
        {
            if (std::filesystem::exists(filePath))
            {
                SHA256::HashBuffer fileHash = SHA256::ComputeHashFromFile(filePath);
                if (!SHA256::AreEqual(fileHash, SHA256::ConvertToBytes(entry.SHA256)))
                {
                    AICLI_LOG(CLI, Warning, << "File hash does not match ARP Entry. Expected: " << entry.SHA256 << " Actual: " << SHA256::ConvertToString(fileHash));
                    return false;
                }
            }
        }
        else if (fileType == PortableFileType::Hardlink)
        {
            if (std::filesystem::exists(filePath))
            {
                // Only verify hash if one was stored
                if (!entry.SHA256.empty())
                {
                    SHA256::HashBuffer fileHash = SHA256::ComputeHashFromFile(filePath);
                    if (!SHA256::AreEqual(fileHash, SHA256::ConvertToBytes(entry.SHA256)))
                    {
                        AICLI_LOG(CLI, Warning, << "Hardlink hash does not match ARP Entry. Expected: " << entry.SHA256 << " Actual: " << SHA256::ConvertToString(fileHash));
                        return false;
                    }
                }
            }
        }
        else if (fileType == PortableFileType::Symlink)
        {
            std::filesystem::path symlinkTargetPath{ AppInstaller::Utility::ConvertToUTF16(entry.SymlinkTarget) };
            if (Filesystem::SymlinkExists(filePath) && !Filesystem::VerifySymlink(filePath, symlinkTargetPath))
            {
                AICLI_LOG(CLI, Warning, << "Symlink target does not match ARP Entry. Expected: " << symlinkTargetPath << " Actual: " << std::filesystem::read_symlink(filePath));
                return false;
            }
        }

        return true;
    }

    void PortableInstaller::InstallFile(AppInstaller::Portable::PortableFileEntry& entry, PortableIndex* index)
    {
        PortableFileType fileType = entry.FileType;
        std::filesystem::path filePath = entry.GetFilePath();

        if (fileType == PortableFileType::Hardlink && std::filesystem::exists(filePath) &&
            Filesystem::PathEqualsCaseInsensitive(filePath, std::filesystem::weakly_canonical(entry.CurrentPath)) &&
            std::filesystem::equivalent(filePath, entry.CurrentPath))
        {
            AICLI_LOG(CLI, Info, << "Skipping portable hardlink alias that is the source file: " << filePath);
            return;
        }

        if (fileType == PortableFileType::Directory && std::filesystem::exists(filePath))
        {
            THROW_HR_IF_MSG(HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS),
                !std::filesystem::is_directory(filePath) || !std::filesystem::is_empty(filePath),
                "Portable directory target already exists: %ls", filePath.c_str());
        }
        else if (fileType == PortableFileType::Symlink && !BinariesDependOnPath && std::filesystem::is_directory(filePath))
        {
            AICLI_LOG(CLI, Info, << "Unable to create symlink. '" << filePath << "points to an existing directory.");
            THROW_HR(APPINSTALLER_CLI_ERROR_PORTABLE_SYMLINK_PATH_IS_DIRECTORY);
        }

        if (index)
        {
            index->AddOrUpdatePortableFile(entry);
        }
        m_cleanupEntries.push_back(entry);

        if (entry.FileType == PortableFileType::File)
        {
            if (std::filesystem::exists(filePath))
            {
                AICLI_LOG(Core, Info, << "Removing existing portable file at: " << filePath);
                std::filesystem::remove(filePath);
            }

            AICLI_LOG(Core, Info, << "Moving portable exe to: " << filePath);

            if (!RecordToIndex)
            {
                CommitToARPEntry(PortableValueName::PortableTargetFullPath, filePath);
                CommitToARPEntry(PortableValueName::SHA256, entry.SHA256);
            }

            Filesystem::RenameFile(entry.CurrentPath, filePath);
        }
        else if (fileType == PortableFileType::Directory)
        {
            if (std::filesystem::exists(filePath))
            {
                std::filesystem::remove(filePath);
            }

            if (Filesystem::IsSameVolume(entry.CurrentPath, filePath))
            {
                AICLI_LOG(Core, Info, << "Renaming directory to: " << filePath);
                std::filesystem::rename(entry.CurrentPath, filePath);
            }
            else
            {
                // Copy directory instead of renaming as there is a known issue with renaming across drives.
                AICLI_LOG(Core, Info, << "Copying directory to: " << filePath);
                THROW_WIN32_IF(ERROR_ALREADY_EXISTS, !std::filesystem::create_directory(filePath));
                std::filesystem::copy(entry.CurrentPath, filePath, std::filesystem::copy_options::overwrite_existing | std::filesystem::copy_options::recursive);
            }
        }
        else if (fileType == PortableFileType::Hardlink)
        {
            if (std::filesystem::exists(filePath))
            {
                AICLI_LOG(Core, Info, << "Removing existing portable hardlink at: " << filePath);
                std::filesystem::remove(filePath);
            }

            AICLI_LOG(Core, Info, << "Creating hardlink at: " << filePath << " pointing to: " << entry.CurrentPath);

            // Try to create hardlink
            if (Filesystem::CreateHardlink(entry.CurrentPath, filePath))
            {
                AICLI_LOG(Core, Info, << "Hardlink created successfully at: " << filePath);
            }
            else
            {
                // Fallback: copy the file if hardlinks not supported
                AICLI_LOG(Core, Info, << "Hardlink creation failed, falling back to copy: " << filePath);
                std::filesystem::copy_file(entry.CurrentPath, filePath, std::filesystem::copy_options::overwrite_existing);
            }

            if (!RecordToIndex)
            {
                CommitToARPEntry(PortableValueName::SHA256, entry.SHA256);
            }
        }
        else if (entry.FileType == PortableFileType::Symlink)
        {
            std::filesystem::path symlinkTargetPath{ Utility::ConvertToUTF16(entry.SymlinkTarget) };

            if (BinariesDependOnPath)
            {
                // Scenario indicated by 'ArchiveBinariesDependOnPath' manifest entry.
                // Skip symlink creation for portables dependent on binaries that require the install directory to be added to PATH.
                std::filesystem::path installDirectory = symlinkTargetPath.parent_path();
                AddInstallDirectoryToPath(installDirectory);
                AICLI_LOG(Core, Info, << "Install directory added to PATH: " << installDirectory);
            }
            else
            {
                if (!RecordToIndex)
                {
                    CommitToARPEntry(PortableValueName::PortableSymlinkFullPath, filePath);
                }

                if (std::filesystem::remove(filePath))
                {
                    AICLI_LOG(CLI, Info, << "Removed existing file at " << filePath);
                    m_stream << Resource::String::OverwritingExistingFileAtMessage(Utility::LocIndView{ filePath.u8string() }) << std::endl;
                }

                if (Filesystem::CreateSymlink(symlinkTargetPath, filePath))
                {
                    m_symlinkCreated = true;
                    AICLI_LOG(Core, Info, << "Symlink created at: " << filePath << " with target path: " << symlinkTargetPath);
                }
                else
                {
                    // If symlink creation fails, resort to adding the package directory to PATH.
                    AICLI_LOG(Core, Info, << "Failed to create symlink at: " << filePath);
                    AddInstallDirectoryToPath(symlinkTargetPath.parent_path());
                }
            }
            m_stream << Resource::String::PortableAliasAdded << ' ' << filePath.stem() << std::endl;
        }
    }

    void PortableInstaller::RemoveFile(AppInstaller::Portable::PortableFileEntry& entry, const std::set<std::wstring>& fallbackDirectoryKeys,
        const std::set<std::wstring>& rootFallbackDirectoryKeys)
    {
        const auto& filePath = entry.GetFilePath();
        PortableFileType fileType = entry.FileType;

        if ((fileType == PortableFileType::File || fileType == PortableFileType::Hardlink) && std::filesystem::exists(filePath))
        {
            AICLI_LOG(CLI, Info, << "Deleting portable file at: " << filePath);
            std::filesystem::remove(filePath);
        }
        else if (fileType == PortableFileType::Symlink)
        {
            const bool symlinkExists = Filesystem::SymlinkExists(filePath);
            if (symlinkExists)
            {
                AICLI_LOG(CLI, Info, << "Deleting portable symlink at: " << filePath);
                std::filesystem::remove(filePath);
            }
            const auto directory = std::filesystem::path(Utility::ConvertToUTF16(entry.SymlinkTarget)).parent_path();
            const auto directoryKey = Filesystem::GetPathKey(directory);
            if (fallbackDirectoryKeys.count(directoryKey))
            {
                // Try the original root spelling before its canonical parent can match only a prefix.
                if (rootFallbackDirectoryKeys.count(directoryKey))
                {
                    RemoveInstallDirectoryFromPath(InstallLocation);
                }
                RemoveInstallDirectoryFromPath(directory);
            }
        }
        else if (fileType == PortableFileType::Directory && std::filesystem::exists(filePath))
        {
            AICLI_LOG(CLI, Info, << "Removing directory at " << filePath);
            std::filesystem::remove_all(filePath);
        }
    }

    void PortableInstaller::RemoveExpectedState(bool isRollback)
    {
        std::set<std::wstring> fallbackDirectoryKeys;
        std::set<std::wstring> rootFallbackDirectoryKeys;
        bool hasPathDirectory = false;
        // Snapshot publication before removing payload directories that may also contain the links.
        for (const auto& entry : m_expectedEntries)
        {
            if (entry.FileType == PortableFileType::Symlink)
            {
                const auto directory = std::filesystem::path(Utility::ConvertToUTF16(entry.SymlinkTarget)).parent_path();
                if (!directory.empty())
                {
                    hasPathDirectory = true;
                    const auto directoryKey = Filesystem::GetPathKey(directory);
                    const bool required = isRollback ? m_requiredPathDirectoryKeys.count(directoryKey) != 0 :
                        !Filesystem::SymlinkExists(entry.GetFilePath());
                    if (required)
                    {
                        fallbackDirectoryKeys.insert(directoryKey);
                        // ARP targets can use long names while PATH retains the install location's short spelling.
                        if (!InstallLocation.empty() && directory != InstallLocation &&
                            (directoryKey == Filesystem::GetPathKey(InstallLocation) ||
                                (std::filesystem::exists(directory) && std::filesystem::exists(InstallLocation) &&
                                    std::filesystem::equivalent(directory, InstallLocation))))
                        {
                            rootFallbackDirectoryKeys.insert(directoryKey);
                        }
                    }
                }
            }
        }
        std::filesystem::path existingIndexPath = InstallLocation / GetPortableIndexFileName();
        if (!InstallLocation.empty() && std::filesystem::exists(existingIndexPath))
        {
            bool deleteIndex = false;
            {
                PortableIndex existingIndex = PortableIndex::Open(existingIndexPath.u8string(), SQLiteStorageBase::OpenDisposition::ReadWrite);

                std::exception_ptr firstRemoveException;
                for (auto expectedEntry : m_expectedEntries)
                {
                    try
                    {
                        RemoveFile(expectedEntry, fallbackDirectoryKeys, rootFallbackDirectoryKeys);
                        if (existingIndex.Exists(expectedEntry))
                        {
                            existingIndex.RemovePortableFile(expectedEntry);
                        }
                    }
                    catch (...)
                    {
                        // Capture first failure but continue so that all entries (especially symlinks)
                        // are cleaned up, preventing cascade failures in shared state like PATH.
                        if (!firstRemoveException)
                        {
                            firstRemoveException = std::current_exception();
                        }
                    }
                }
                if (firstRemoveException)
                {
                    std::rethrow_exception(firstRemoveException);
                }

                deleteIndex = existingIndex.IsEmpty();
            }

            if (deleteIndex)
            {
                SQLiteStorageBase::DeleteSQLiteDatabase(existingIndexPath);
                AICLI_LOG(CLI, Info, << "Portable index deleted: " << existingIndexPath);
            }
        }
        else
        {
            std::exception_ptr firstRemoveException;
            for (auto expectedEntry : m_expectedEntries)
            {
                try
                {
                    RemoveFile(expectedEntry, fallbackDirectoryKeys, rootFallbackDirectoryKeys);
                }
                catch (...)
                {
                    if (!firstRemoveException)
                    {
                        firstRemoveException = std::current_exception();
                    }
                }
            }
            if (firstRemoveException)
            {
                std::rethrow_exception(firstRemoveException);
            }
        }

        // Use the legacy install-root fallback only when no entry identified a PATH directory.
        if (InstallDirectoryAddedToPath && !isRollback && !hasPathDirectory)
        {
            RemoveInstallDirectoryFromPath(InstallLocation);
        }
        RemoveFromPathVariable(GetPortableLinksLocation(GetScope()), true);
        InstallDirectoryAddedToPath = false;
    }

    // TODO: Optimize by applying the difference between expected and desired state.
    void PortableInstaller::ApplyDesiredState()
    {
        RemoveExpectedState();

        if (TargetInstallLocation != InstallLocation)
        {
            RemoveInstallDirectory();
        }

        CommitToARPEntry(PortableValueName::InstallDirectoryAddedToPath, InstallDirectoryAddedToPath = false);

        if (RecordToIndex)
        {
            std::filesystem::path targetIndexPath = TargetInstallLocation / GetPortableIndexFileName();
            PortableIndex targetIndex = std::filesystem::exists(targetIndexPath) ?
                PortableIndex::Open(targetIndexPath.u8string(), SQLiteStorageBase::OpenDisposition::ReadWrite) :
                PortableIndex::CreateNew(targetIndexPath.u8string());

            for (auto desiredEntry : m_desiredEntries)
            {
                InstallFile(desiredEntry, &targetIndex);
            }
        }
        else
        {
            for (auto desiredEntry : m_desiredEntries)
            {
                InstallFile(desiredEntry, nullptr);
            }
        }
    }

    bool PortableInstaller::VerifyExpectedState()
    {
        for (auto entry : m_expectedEntries)
        {
            if (!VerifyPortableFile(entry))
            {
                AICLI_LOG(CLI, Info, << "Portable file has been modified: " << entry.GetFilePath());
                return false;
            }
        }

        return true;
    }

    void PortableInstaller::Install()
    {
        THROW_HR_IF(E_UNEXPECTED, !SupportsInstall());
        m_cleanupEntries.clear();
        m_cleanupEntries.reserve(m_desiredEntries.size());
        m_requiredPathDirectoryKeys.clear();
        m_symlinkCreated = false;

        // If the operation is an install, the ARP entry should be created first so that a catastrophic failure
        // leaves the system in a state where an uninstall may be possible
        if (!IsUpdate())
        {
            RegisterARPEntry();
        }

        const bool targetInstallDirectoryCreated = CreateTargetInstallDirectory();
        {
            // Reconcile the old location first, but retain target ownership even if registration or installation fails.
            auto updateInstallLocation = wil::scope_exit([&]()
                {
                    InstallLocation = TargetInstallLocation;
                    InstallDirectoryCreated = targetInstallDirectoryCreated;
                });
            CommitToARPEntry(PortableValueName::InstallDirectoryCreated, targetInstallDirectoryCreated);
            CommitToARPEntry(PortableValueName::InstallLocation, TargetInstallLocation);
            ApplyDesiredState();
        }

        if (m_symlinkCreated)
        {
            AddToPathVariable(GetPortableLinksLocation(GetScope()));
        }
        else
        {
            RemoveFromPathVariable(GetPortableLinksLocation(GetScope()), true);
        }
        CommitToARPEntry(PortableValueName::InstallDirectoryAddedToPath, InstallDirectoryAddedToPath = !m_requiredPathDirectoryKeys.empty());

        // If the operation is an upgrade, the ARP entry should be created last so that a catastrophic failure
        // leaves the system in a state where an upgrade can be re-attempted
        if (IsUpdate())
        {
            RegisterARPEntry();
        }
    }

    void PortableInstaller::Uninstall()
    {
        THROW_HR_IF(E_UNEXPECTED, !SupportsUninstall());

        RemoveExpectedState(m_operation == Workflow::OperationType::Install);

        RemoveInstallDirectory();

        m_portableARPEntry.Delete();
        AICLI_LOG(CLI, Info, << "PortableARPEntry deleted.");
    }

    bool PortableInstaller::CreateTargetInstallDirectory()
    {
        const bool created = std::filesystem::create_directories(TargetInstallLocation);
        if (created)
        {
            AICLI_LOG(Core, Info, << "Created target install directory: " << TargetInstallLocation);
        }

        return created || (TargetInstallLocation == InstallLocation && InstallDirectoryCreated);
    }

    void PortableInstaller::RemoveInstallDirectory()
    {
        if (std::filesystem::exists(InstallLocation) && InstallDirectoryCreated)
        {
            if (Purge)
            {
                m_stream << Resource::String::PurgeInstallDirectory << std::endl;
                const auto& removedFilesCount = std::filesystem::remove_all(InstallLocation);
                AICLI_LOG(CLI, Info, << "Purged install location directory. Deleted " << removedFilesCount << " files or directories");
            }
            else
            {
                if (std::filesystem::is_empty(InstallLocation))
                {
                    AICLI_LOG(CLI, Info, << "Removing empty install directory: " << InstallLocation);
                    std::filesystem::remove(InstallLocation);
                }
                else
                {
                    AICLI_LOG(CLI, Info, << "Unable to remove install directory as there are remaining files in: " << InstallLocation);
                    m_stream << Resource::String::FilesRemainInInstallDirectory(Utility::LocIndView{ InstallLocation.u8string() }) << std::endl;
                }
            }
        }
    }

    void PortableInstaller::AddToPathVariable(std::filesystem::path value)
    {
        // Ensure the preferred separator format
        value.make_preferred();

        if (PathVariable(GetScope()).Append(value))
        {
            AICLI_LOG(Core, Info, << "Appending portable target directory to PATH registry: " << value);
            m_stream << Resource::String::ModifiedPathRequiresShellRestart << std::endl;
        }
        else
        {
            AICLI_LOG(CLI, Info, << "Portable target directory already exists in PATH registry: " << value);
        }
    }

    void PortableInstaller::AddInstallDirectoryToPath(const std::filesystem::path& value)
    {
        if (m_requiredPathDirectoryKeys.insert(Filesystem::GetPathKey(value)).second)
        {
            AddToPathVariable(value);
            CommitToARPEntry(PortableValueName::InstallDirectoryAddedToPath, InstallDirectoryAddedToPath = true);
        }
    }

    void PortableInstaller::RemoveInstallDirectoryFromPath(const std::filesystem::path& value)
    {
        // Equivalent directories can have different stored PATH spellings; try each recorded spelling.
        if (!value.empty())
        {
            const auto links = GetPortableLinksLocation(GetScope());
            const bool isLinks = Filesystem::PathEqualsCaseInsensitive(value, links) ||
                (std::filesystem::exists(value) && std::filesystem::exists(links) && std::filesystem::equivalent(value, links));
            RemoveFromPathVariable(value, isLinks);
        }
    }

    void PortableInstaller::RemoveFromPathVariable(std::filesystem::path value, bool onlyIfEmpty)
    {
        if (onlyIfEmpty && std::filesystem::exists(value) && !std::filesystem::is_empty(value))
        {
            AICLI_LOG(Core, Info, << "Directory is not empty: " << value);
        }
        else
        {
            // Attempt to remove both the original and the preferred format to ensure removal
            // Necessary for handling old path values associated with winget-cli#5033
            if (PathVariable(GetScope()).Remove(value) || PathVariable(GetScope()).Remove(value.make_preferred()))
            {
                AICLI_LOG(CLI, Info, << "Removed target directory from PATH registry: " << value);
            }
            else
            {
                AICLI_LOG(CLI, Info, << "Target directory not removed from PATH registry: " << value);
            }
        }
    }

    void PortableInstaller::SetAppsAndFeaturesMetadata(const Manifest::Manifest& manifest, const std::vector<AppInstaller::Manifest::AppsAndFeaturesEntry>& entries)
    {
        AppInstaller::Manifest::AppsAndFeaturesEntry entry;
        if (!entries.empty())
        {
            entry = entries[0];
        }

        if (entry.DisplayName.empty())
        {
            entry.DisplayName = manifest.CurrentLocalization.Get<Manifest::Localization::PackageName>();
        }
        if (entry.DisplayVersion.empty())
        {
            entry.DisplayVersion = manifest.Version;
        }
        if (entry.Publisher.empty())
        {
            entry.Publisher = manifest.CurrentLocalization.Get<Manifest::Localization::Publisher>();
        }

        DisplayName = entry.DisplayName;
        DisplayVersion = entry.DisplayVersion;
        Publisher = entry.Publisher;
        InstallDate = Utility::GetCurrentDateForARP();
        URLInfoAbout = manifest.CurrentLocalization.Get<Manifest::Localization::PackageUrl>();
        HelpLink = manifest.CurrentLocalization.Get<Manifest::Localization::PublisherSupportUrl>();
    }

    AppInstaller::Manifest::AppsAndFeaturesEntry PortableInstaller::GetAppsAndFeaturesEntry()
    {
        Manifest::AppsAndFeaturesEntry entry;

        entry.DisplayName = DisplayName;
        entry.Publisher = Publisher;
        entry.DisplayVersion = DisplayVersion;
        entry.InstallerType = Manifest::InstallerTypeEnum::Portable;
        entry.ProductCode = GetProductCode();

        return entry;
    }

    void PortableInstaller::SetExpectedState()
    {
        const auto& indexPath = InstallLocation / GetPortableIndexFileName();

        if (!InstallLocation.empty() && std::filesystem::exists(indexPath))
        {
            PortableIndex portableIndex = PortableIndex::Open(indexPath.u8string(), SQLiteStorageBase::OpenDisposition::ReadWrite);
            m_expectedEntries = portableIndex.GetAllPortableFiles();
        }
        else
        {
            std::filesystem::path targetFullPath = PortableTargetFullPath;
            std::filesystem::path symlinkFullPath = PortableSymlinkFullPath;

            // Order matters here so that file entries are removed before symlink entries during uninstall from registry.
            // This is to ensure that the directory is fully uninstalled before attempting to remove from PATH registry.
            if (!targetFullPath.empty())
            {
                m_expectedEntries.emplace_back(PortableFileEntry::CreateFileEntry({}, targetFullPath, SHA256));
            }

            if (!symlinkFullPath.empty())
            {
                // If alias differs from original filename, a hardlink exists in the install directory.
                // Track it so uninstall removes it even when state is reconstructed from ARP values.
                if (!targetFullPath.empty() && !Filesystem::PathEqualsCaseInsensitive(targetFullPath.filename(), symlinkFullPath.filename()))
                {
                    std::filesystem::path hardlinkPath = InstallLocation / symlinkFullPath.filename();

                    // The symlink can live in the install location, in which case it is not a hardlink alias.
                    if (hardlinkPath != targetFullPath && hardlinkPath != symlinkFullPath)
                    {
                        // Use symlink_status so that the path is not traversed; a hardlink alias is always a regular file.
                        std::error_code hardlinkStatusError;
                        std::filesystem::file_status hardlinkStatus = std::filesystem::symlink_status(hardlinkPath, hardlinkStatusError);

                        if (!hardlinkStatusError && std::filesystem::is_regular_file(hardlinkStatus))
                        {
                            m_expectedEntries.emplace_back(PortableFileEntry::CreateHardlinkEntry(hardlinkPath, targetFullPath, SHA256));
                        }
                    }
                }
                m_expectedEntries.emplace_back(PortableFileEntry::CreateSymlinkEntry(symlinkFullPath, targetFullPath));
            }
        }
    }

    PortableInstaller::PortableInstaller(Manifest::ScopeEnum scope, Utility::Architecture arch, const std::string& productCode, Workflow::OperationType operation) :
        m_operation(operation),
        m_portableARPEntry(PortableARPEntry(scope, arch, productCode))
    {
        THROW_HR_IF(E_INVALIDARG, !SupportsInstall() && !SupportsUninstall());

        if (ARPEntryExists())
        {
            DisplayName = GetStringValue(PortableValueName::DisplayName);
            DisplayVersion = GetStringValue(PortableValueName::DisplayVersion);
            HelpLink = GetStringValue(PortableValueName::HelpLink);
            InstallDate = GetStringValue(PortableValueName::InstallDate);
            Publisher = GetStringValue(PortableValueName::Publisher);
            SHA256 = GetStringValue(PortableValueName::SHA256);
            URLInfoAbout = GetStringValue(PortableValueName::URLInfoAbout);
            UninstallString = GetStringValue(PortableValueName::UninstallString);
            WinGetInstallerType = GetStringValue(PortableValueName::WinGetInstallerType);
            WinGetPackageIdentifier = GetStringValue(PortableValueName::WinGetPackageIdentifier);
            WinGetSourceIdentifier = GetStringValue(PortableValueName::WinGetSourceIdentifier);
            InstallLocation = GetPathValue(PortableValueName::InstallLocation);
            PortableSymlinkFullPath = GetPathValue(PortableValueName::PortableSymlinkFullPath);
            PortableTargetFullPath = GetPathValue(PortableValueName::PortableTargetFullPath);
            InstallDirectoryAddedToPath = GetBoolValue(PortableValueName::InstallDirectoryAddedToPath);
            InstallDirectoryCreated = GetBoolValue(PortableValueName::InstallDirectoryCreated);
        }
        
        SetExpectedState();
    }

    void PortableInstaller::RegisterARPEntry()
    {
        CommitToARPEntry(PortableValueName::WinGetPackageIdentifier, WinGetPackageIdentifier);
        CommitToARPEntry(PortableValueName::WinGetSourceIdentifier, WinGetSourceIdentifier);
        CommitToARPEntry(PortableValueName::UninstallString, "winget uninstall --product-code " + GetProductCode());
        CommitToARPEntry(PortableValueName::WinGetInstallerType, InstallerTypeToString(Manifest::InstallerTypeEnum::Portable));
        CommitToARPEntry(PortableValueName::DisplayName, DisplayName);
        CommitToARPEntry(PortableValueName::DisplayVersion, DisplayVersion);
        CommitToARPEntry(PortableValueName::Publisher, Publisher);
        CommitToARPEntry(PortableValueName::InstallDate, InstallDate);
        CommitToARPEntry(PortableValueName::URLInfoAbout, URLInfoAbout);
        CommitToARPEntry(PortableValueName::HelpLink, HelpLink);
    }

    std::string PortableInstaller::GetStringValue(PortableValueName valueName)
    {
        if (m_portableARPEntry[valueName].has_value())
        {
            return m_portableARPEntry[valueName]->GetValue<Value::Type::String>();
        }
        else
        {
            return {};
        }
    }

    std::filesystem::path PortableInstaller::GetPathValue(PortableValueName valueName)
    {
        if (m_portableARPEntry[valueName].has_value())
        {
            return m_portableARPEntry[valueName]->GetValue<Value::Type::UTF16String>();
        }
        {
            return {};
        }
    }

    bool PortableInstaller::GetBoolValue(PortableValueName valueName)
    {
        if (m_portableARPEntry[valueName].has_value())
        {
            return m_portableARPEntry[valueName]->GetValue<Value::Type::DWord>();
        }
        else
        {
            return false;
        }
    }
}
