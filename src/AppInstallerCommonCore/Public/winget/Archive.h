// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <filesystem>

namespace AppInstaller::Archive
{
    enum class ExtractionMethod
    {
        // Default archive extraction method is ShellApi.
        ShellApi,
        Tar,
    };

    HRESULT TryExtractArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destPath);

    // Unlike TryExtractArchive, no other entry is expanded, so an untrusted archive can't use them to fill the disk.
    HRESULT TryExtractFileFromArchive(const std::filesystem::path& archivePath, const std::filesystem::path& relativePath, const std::filesystem::path& destPath);

    bool ScanZipFile(const std::filesystem::path& zipPath);
}
