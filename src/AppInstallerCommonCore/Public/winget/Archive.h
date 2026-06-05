// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <filesystem>

namespace AppInstaller
{
    struct IProgressCallback;
}

namespace AppInstaller::Archive
{
    enum class ExtractionMethod
    {
        // Default archive extraction method is ShellApi.
        ShellApi,
        Tar,
    };

    HRESULT TryExtractArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destPath);

    // Validates the tar listing before extracting. The destination must not already exist.
    HRESULT TryExtractTarArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destPath, IProgressCallback* progress = nullptr);

    bool ScanZipFile(const std::filesystem::path& zipPath);
}
