// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include <AppInstallerErrors.h>
#include <AppInstallerStrings.h>
#include <PortableInstaller.h>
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

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
    portableInstaller.TargetInstallLocation = tempDirectory.GetPath();
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install(AppInstaller::CLI::Workflow::OperationType::Install);

    auto entry = portableInstaller.GetAppsAndFeaturesEntry();
    REQUIRE(entry.ProductCode == portableInstaller.GetProductCode());

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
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

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
    portableInstaller.TargetInstallLocation = installRootDirectory.GetPath();
    portableInstaller.RecordToIndex = true;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install(AppInstaller::CLI::Workflow::OperationType::Install);

    REQUIRE(std::filesystem::exists(installRootPath / portableInstaller.GetPortableIndexFileName()));
    REQUIRE(std::filesystem::exists(targetPath));
    REQUIRE(std::filesystem::exists(targetPath2));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE(std::filesystem::exists(directoryPath));

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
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

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
    portableInstaller.TargetInstallLocation = installRootDirectory.GetPath();
    portableInstaller.RecordToIndex = true;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install(AppInstaller::CLI::Workflow::OperationType::Install);

    REQUIRE(std::filesystem::exists(installRootPath / portableInstaller.GetPortableIndexFileName()));
    REQUIRE(std::filesystem::exists(targetPath));
    REQUIRE(std::filesystem::exists(targetPath2));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(symlinkPath2));
    REQUIRE(std::filesystem::exists(directoryPath));

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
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

    PortableInstaller portableInstaller = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
    portableInstaller.TargetInstallLocation = testInstallLocation;
    portableInstaller.SetDesiredState(desiredTestState);
    REQUIRE(portableInstaller.VerifyExpectedState());

    portableInstaller.Install(AppInstaller::CLI::Workflow::OperationType::Install);

    PortableInstaller portableInstaller2 = PortableInstaller(ScopeEnum::User, Architecture::X64, "testProductCode");
    REQUIRE(portableInstaller2.ARPEntryExists());
    REQUIRE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));

    portableInstaller2.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.PortableTargetFullPath));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(portableInstaller2.PortableSymlinkFullPath));
    REQUIRE_FALSE(std::filesystem::exists(portableInstaller2.InstallLocation));
}
