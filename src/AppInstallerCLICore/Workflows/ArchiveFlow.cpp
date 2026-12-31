// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "ArchiveFlow.h"
#include "PortableFlow.h"
#include "ShellExecuteInstallerHandler.h"
#include <winget/AdminSettings.h>
#include <winget/Archive.h>
#include <winget/Filesystem.h>

using namespace AppInstaller::Manifest;

namespace AppInstaller::CLI::Workflow
{
    namespace
    {
        constexpr std::wstring_view s_Extracted = L"extracted";
    }

    void ScanArchiveFromLocalManifest(Execution::Context& context)
    {
        // Tar has a mandatory structural check in ExtractFilesFromArchive, regardless of source.
        if (!context.Args.Contains(Execution::Args::Type::Manifest) ||
            context.Get<Execution::Data::Installer>()->BaseInstallerType == InstallerTypeEnum::Tar)
        {
            return;
        }

        if (context.Args.Contains(Execution::Args::Type::IgnoreLocalArchiveMalwareScan) &&
            Settings::IsAdminSettingEnabled(Settings::BoolAdminSetting::LocalArchiveMalwareScanOverride))
        {
            AICLI_LOG(CLI, Warning, << "Skipping local archive malware scan due to --ignore-local-archive-malware-scan");
            context.Reporter.Warn() << Resource::String::ArchiveMalwareScanSkipped << std::endl;
            return;
        }

        bool scanResult = Archive::ScanZipFile(context.Get<Execution::Data::InstallerPath>());

        if (scanResult)
        {
            AICLI_LOG(CLI, Info, << "Archive malware scan passed");
        }
        else
        {
            AICLI_LOG(CLI, Error, << "Archive malware scan failed");
            context.Reporter.Error() << Resource::String::ArchiveFailedMalwareScan << std::endl;
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_ARCHIVE_SCAN_FAILED);
        }
    }

    void ExtractFilesFromArchive(Execution::Context& context)
    {
        const auto& installerPath = context.Get<Execution::Data::InstallerPath>();
        const bool isTar = context.Get<Execution::Data::Installer>()->BaseInstallerType == InstallerTypeEnum::Tar;
        std::filesystem::path zipDestination;
        if (isTar)
        {
            context.Add<Execution::Data::ArchiveExtractionPath>(std::filesystem::path{});
        }
        auto& destinationFolder = isTar ? context.Get<Execution::Data::ArchiveExtractionPath>() : zipDestination;
        context.Reporter.Info() << Resource::String::ExtractingArchive << std::endl;

        HRESULT result = S_OK;
        if (isTar)
        {
            result = context.Reporter.ExecuteWithProgress([&](IProgressCallback& progress)
            {
                return Archive::TryExtractTarArchive(installerPath, destinationFolder, &progress);
            });
        }
        else
        {
            destinationFolder = installerPath.parent_path() / s_Extracted;
            AICLI_LOG(CLI, Info, << "Extracting archive to: " << destinationFolder);
            std::filesystem::create_directory(destinationFolder);
            if (Settings::User().Get<Settings::Setting::ArchiveExtractionMethod>() == Archive::ExtractionMethod::Tar)
            {
                context << ShellExecuteExtractArchive(installerPath, destinationFolder);
                return;
            }
            result = Archive::TryExtractArchive(installerPath, destinationFolder);
        }

        if (result == E_ABORT)
        {
            AICLI_TERMINATE_CONTEXT(E_ABORT);
        }
        if (FAILED(result))
        {
            AICLI_LOG(CLI, Error, << "Failed to validate or extract archive with code " << result);
            context.Reporter.Error() << (result == HRESULT_FROM_WIN32(ERROR_UNSUPPORTED_COMPRESSION) ?
                Resource::String::ArchiveTarCompressionNotSupported : Resource::String::ExtractArchiveFailed) << std::endl;
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_EXTRACT_ARCHIVE_FAILED);
        }
        AICLI_LOG(CLI, Info, << "Successfully extracted archive to: " << destinationFolder);
        context.Reporter.Info() << Resource::String::ExtractArchiveSucceeded << std::endl;
    }

    void CleanupArchiveExtraction(Execution::Context& context) noexcept try
    {
        if (context.Contains(Execution::Data::ArchiveExtractionPath))
        {
            auto& path = context.Get<Execution::Data::ArchiveExtractionPath>();
            if (!path.empty())
            {
                Archive::RemoveExtractionDirectory(path);
                path.clear();
            }
        }
    }
    CATCH_LOG();

    void VerifyAndSetNestedInstaller(Execution::Context& context)
    {
        const auto& installer = context.Get<Execution::Data::Installer>().value();
        if (installer.NestedInstallerFiles.empty())
        {
            // Pre-install validation should prevent this from happening
            AICLI_LOG(CLI, Error, << "No entries specified for NestedInstallerFiles");
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);
        }

        std::filesystem::path targetInstallerPath = installer.BaseInstallerType == InstallerTypeEnum::Tar ?
            context.Get<Execution::Data::ArchiveExtractionPath>() : context.Get<Execution::Data::InstallerPath>().parent_path() / s_Extracted;

        for (const auto& nestedInstallerFile : installer.NestedInstallerFiles)
        {
            const std::filesystem::path& nestedInstallerPath = targetInstallerPath / ConvertToUTF16(nestedInstallerFile.RelativeFilePath);
            
            if (Filesystem::PathEscapesBaseDirectory(nestedInstallerFile.RelativeFilePath))
            {
                AICLI_LOG(CLI, Error, << "Path points to a location outside of the install directory: " << nestedInstallerPath);
                context.Reporter.Error() << Resource::String::InvalidPathToNestedInstaller << std::endl;
                AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NESTEDINSTALLER_INVALID_PATH);
            }
            else if (!std::filesystem::exists(nestedInstallerPath))
            {
                AICLI_LOG(CLI, Error, << "Unable to locate nested installer at: " << nestedInstallerPath);
                context.Reporter.Error()
                    << Resource::String::NestedInstallerNotFound(Utility::LocIndView{ nestedInstallerPath.u8string() })
                    << std::endl;
                AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NESTEDINSTALLER_NOT_FOUND);
            }
            else if (!DoesInstallerTypeSupportMultipleNestedInstallers(installer.NestedInstallerType))
            {
                // Update the installerPath to the extracted non-portable installer. 
                AICLI_LOG(CLI, Info, << "Setting installerPath to: " << nestedInstallerPath);
                targetInstallerPath = nestedInstallerPath;
            }
        }

        context.Add<Execution::Data::InstallerPath>(targetInstallerPath);
    }

    void EnsureValidNestedInstallerMetadataForArchiveInstall(Execution::Context& context)
    {
        auto installer = context.Get<Execution::Data::Installer>().value();

        if (IsArchiveType(installer.BaseInstallerType))
        {
            if (!IsNestedInstallerTypeSupported(installer.NestedInstallerType))
            {
                AICLI_LOG(CLI, Error, << "Nested installer type not supported: " << installer.NestedInstallerType);
                context.Reporter.Error() << Resource::String::NestedInstallerNotSupported << std::endl;
                AICLI_TERMINATE_CONTEXT(ERROR_NOT_SUPPORTED);
            }

            auto const& nestedInstallerFiles = installer.NestedInstallerFiles;
            if (nestedInstallerFiles.empty())
            {
                AICLI_LOG(CLI, Error, << "No entries specified for NestedInstallerFiles");
                context.Reporter.Error() << Resource::String::NestedInstallerNotSpecified << std::endl;
                AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);
            }

            if (!DoesInstallerTypeSupportMultipleNestedInstallers(installer.NestedInstallerType) && (nestedInstallerFiles.size() != 1))
            {
                AICLI_LOG(CLI, Error, << "Multiple nested installers specified for unsupported nested installerType");
                context.Reporter.Error() << Resource::String::MultipleUnsupportedNestedInstallersSpecified << std::endl;
                AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);
            }
        }
    }
}
