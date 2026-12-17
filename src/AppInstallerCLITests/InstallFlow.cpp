// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "WorkflowCommon.h"
#include "TestHooks.h"
#include "AppInstallerRuntime.h"
#include <AppInstallerFileLogger.h>
#include <AppInstallerProgress.h>
#include <winget/MSStore.h>
#include <AppInstallerStrings.h>
#include <AppInstallerSynchronization.h>
#include <Commands/InstallCommand.h>
#include <Commands/UninstallCommand.h>
#include <winget/AdminSettings.h>
#include <winget/PathVariable.h>
#include <winget/PortableIndex.h>
#include <winget/Settings.h>
#include <winget/ManifestYamlParser.h>
#include <Workflows/ArchiveFlow.h>
#include <Workflows/DownloadFlow.h>
#include <Workflows/FontFlow.h>
#include <Workflows/MsiInstallFlow.h>
#include <Workflows/InstallFlow.h>
#include <Workflows/PortableFlow.h>
#include <Workflows/UninstallFlow.h>
#include <Workflows/ShellExecuteInstallerHandler.h>
#include <PortableInstaller.h>

using namespace winrt::Windows::Foundation;
using namespace TestCommon;
using namespace AppInstaller::CLI;
using namespace AppInstaller::CLI::Execution;
using namespace AppInstaller::CLI::Workflow;
using namespace AppInstaller::Logging;
using namespace AppInstaller::Manifest;
using namespace AppInstaller::Settings;
using namespace AppInstaller::Utility;
using namespace AppInstaller::Utility::literals;

namespace
{
    struct InstallerLogDirectoryOverride
    {
        InstallerLogDirectoryOverride(size_t length) :
            Original(AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::DefaultLogLocation))
        {
            AppInstaller::Filesystem::PathDetails details;
            details.Path = L"C:\\" + std::wstring(length - 3, L'a');
            details.Create = false;
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::DefaultLogLocation, details);
        }

        ~InstallerLogDirectoryOverride()
        {
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::DefaultLogLocation, Original);
        }

        AppInstaller::Filesystem::PathDetails Original;
    };
}

void OverrideForDirectMsi(TestContext& context)
{
    OverrideForCheckExistingInstaller(context);

    context.Override({ DownloadInstallerFile, [](TestContext& context)
    {
        const auto& fileHash = GetTestExeInstallerHash();
        context.Add<Data::DownloadHashInfo>({ fileHash, DownloadResult{ fileHash } });
        // We don't have an msi installer for tests, but we won't execute it anyway
        context.Add<Data::InstallerPath>(TestDataFile("AppInstallerTestExeInstaller.exe"));
    } });

    context.Override({ RenameDownloadedInstaller, [](TestContext&)
    {
    } });

    OverrideForUpdateInstallerMotw(context);

    context.Override({ DirectMSIInstallImpl, [](TestContext& context)
    {
            // Write out the install command
            std::filesystem::path temp = std::filesystem::temp_directory_path();
            temp /= "TestMsiInstalled.txt";
            std::ofstream file(temp, std::ofstream::out);
            file << context.Get<Execution::Data::InstallerArgs>();
            file.close();

            context.Add<Execution::Data::OperationReturnCode>(0);
        } });
}

TEST_CASE("ExeInstallFlowWithTestManifest", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Exe.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("InstallFlow_RenameFromEncodedUrl", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCheckExistingInstaller(context);
    context.Override({ DownloadInstallerFile, [](TestContext& context)
    {
        const auto& fileHash = GetTestExeInstallerHash();
        context.Add<Data::DownloadHashInfo>({ fileHash, DownloadResult{ fileHash } });
        auto installerPath = std::filesystem::temp_directory_path();
        installerPath /= "EncodedUrlTest.exe";
        std::filesystem::copy(TestDataFile("AppInstallerTestExeInstaller.exe"), installerPath, std::filesystem::copy_options::overwrite_existing);
        context.Add<Data::InstallerPath>(installerPath);
    } });
    OverrideForUpdateInstallerMotw(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_EncodedUrl.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/encodedUrl") != std::string::npos);
}

TEST_CASE("InstallFlow_RenameFromInvalidFileCharacterUrl", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCheckExistingInstaller(context);
    context.Override({ DownloadInstallerFile, [](TestContext& context)
    {
        const auto& fileHash = GetTestExeInstallerHash();
        context.Add<Data::DownloadHashInfo>({ fileHash, DownloadResult{ fileHash } });
        auto installerPath = std::filesystem::temp_directory_path();
        installerPath /= "InvalidFileCharacterUrlTest.exe";
        std::filesystem::copy(TestDataFile("AppInstallerTestExeInstaller.exe"), installerPath, std::filesystem::copy_options::overwrite_existing);
        context.Add<Data::InstallerPath>(installerPath);
    } });
    OverrideForUpdateInstallerMotw(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_InvalidFileCharacterUrl.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/invalidFileCharacterUrl") != std::string::npos);
}

TEST_CASE("InstallFlowNonZeroExitCode", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_NonZeroExitCode.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(context.GetTerminationHR() == S_OK);
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/ExitCode 0x80070005") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("InstallFlow_InstallationNotes", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_InstallationNotes.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify installation notes are displayed
    REQUIRE(context.GetTerminationHR() == S_OK);
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find("testInstallationNotes") != std::string::npos);
}

TEST_CASE("InstallFlow_UnsupportedArguments_Warn", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");
    TestCommon::TempDirectory tempDirectory("TempDirectory", false);

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_UnsupportedArguments.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::Log, tempDirectory);

    InstallCommand install({});
    context.SetExecutingCommand(&install);
    install.Execute(context);
    INFO(installOutput.str());

    // Verify unsupported arguments warn message is shown
    REQUIRE(context.GetTerminationHR() == S_OK);
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::UnsupportedArgument).get()) != std::string::npos);
    REQUIRE(installOutput.str().find("-o,--log") != std::string::npos);
}

TEST_CASE("InstallFlow_UnsupportedArguments_Error", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");
    TestCommon::TempDirectory tempDirectory("TempDirectory", false);

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_UnsupportedArguments.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::InstallLocation, tempDirectory);

    InstallCommand install({});
    context.SetExecutingCommand(&install);
    install.Execute(context);
    INFO(installOutput.str());

    // Verify unsupported arguments error message is shown
    REQUIRE(context.GetTerminationHR() == APPINSTALLER_CLI_ERROR_UNSUPPORTED_ARGUMENT);
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::UnsupportedArgument).get()) != std::string::npos);
    REQUIRE(installOutput.str().find("-l,--location") != std::string::npos);
}

TEST_CASE("InstallFlow_UnsupportedArguments_NotProvided")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_UnsupportedArguments.yaml").GetPath().u8string());

    InstallCommand install({});
    context.SetExecutingCommand(&install);
    install.Execute(context);
    INFO(installOutput.str());

    // Verify unsupported arguments error message is not shown when not provided
    REQUIRE(context.GetTerminationHR() == S_OK);
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::UnsupportedArgument).get()) == std::string::npos);
    REQUIRE(installOutput.str().find("-o,--log") == std::string::npos);
    REQUIRE(installOutput.str().find("-l,--location") == std::string::npos);
}

TEST_CASE("InstallFlow_ExpectedReturnCodes", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_ExpectedReturnCodes.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::Override, "/ExitCode 8"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify install failed with the right message
    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_INSTALL_CONTACT_SUPPORT);
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::InstallFlowReturnCodeContactSupport).get()) != std::string::npos);
    REQUIRE(installOutput.str().find("https://TestReturnResponseUrl") != std::string::npos);
}

TEST_CASE("InstallFlowWithNonApplicableArchitecture", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_NoApplicableArchitecture.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NO_APPLICABLE_INSTALLER);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
}

TEST_CASE("InstallFlow_Zip_Exe", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    OverrideForExtractInstallerFromArchive(context);
    OverrideForVerifyAndSetNestedInstaller(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(true);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_BadRelativePath", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    OverrideForExtractInstallerFromArchive(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(true);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NESTEDINSTALLER_NOT_FOUND);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    auto relativePath = context.Get<Execution::Data::InstallerPath>().parent_path() / "extracted" / "relativeFilePath";
    auto expectedMessage = Resource::String::NestedInstallerNotFound(AppInstaller::Utility::LocIndString{ relativePath.u8string()});
    REQUIRE(installOutput.str().find(Resource::LocString(expectedMessage).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_MissingNestedInstaller", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_MissingNestedInstaller.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::NestedInstallerNotSpecified).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_UnsupportedNestedInstaller", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_UnsupportedNestedInstaller.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, ERROR_NOT_SUPPORTED);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::NestedInstallerNotSupported).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_MultipleNonPortableNestedInstallers", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_MultipleNonPortableNestedInstallers.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::MultipleUnsupportedNestedInstallersSpecified).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_ArchiveScanFailed", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(false);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ARCHIVE_SCAN_FAILED);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ArchiveFailedMalwareScan).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_ArchiveScanOverride_AdminSettingDisabled", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::IgnoreLocalArchiveMalwareScan);

    DisableAdminSetting(AppInstaller::Settings::BoolAdminSetting::LocalArchiveMalwareScanOverride);

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(false);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ARCHIVE_SCAN_FAILED);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ArchiveFailedMalwareScan).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_Zip_ArchiveScanOverride_AdminSettingEnabled", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    OverrideForExtractInstallerFromArchive(context);
    OverrideForVerifyAndSetNestedInstaller(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::IgnoreLocalArchiveMalwareScan);

    EnableAdminSetting(AppInstaller::Settings::BoolAdminSetting::LocalArchiveMalwareScanOverride);

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(false);
    TestHook::SetScanArchiveCalled_Signal scanArchiveCalled;

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify the scan is skipped and the user is notified.
    REQUIRE_FALSE(scanArchiveCalled.WasCalled());
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ArchiveMalwareScanSkipped).get()) != std::string::npos);

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("ExtractInstallerFromArchive_InvalidZip", "[InstallFlow][workflow]")
{
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Zip_Exe.yaml"));
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(manifest.Installers.at(0));

    // Provide an invalid zip file which should be handled appropriately.
    context.Add<Data::InstallerPath>(TestDataFile("AppInstallerTestExeInstaller.exe"));
    context << ExtractFilesFromArchive;
    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_EXTRACT_ARCHIVE_FAILED);
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ExtractArchiveFailed).get()) != std::string::npos);
}

TEST_CASE("ExtractInstallerFromArchiveWithTar", "[InstallFlow][workflow]")
{
    TestCommon::TestUserSettings testSettings;
    testSettings.Set<Setting::ArchiveExtractionMethod>(AppInstaller::Archive::ExtractionMethod::Tar);

    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();

    OverrideForShellExecute(context);
    OverrideForVerifyAndSetNestedInstaller(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string());

    TestHook::SetScanArchiveResult_Override scanArchiveResultOverride(true);
    TestHook::SetExtractArchiveWithTarResult_Override setExtractArchiveWithTarResultOverride(ERROR_SUCCESS);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ExtractArchiveSucceeded).get()) != std::string::npos);

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("ExtractInstallerFromArchiveWithTar_InvalidZip", "[InstallFlow][workflow]")
{
    TestCommon::TestUserSettings testSettings;
    testSettings.Set<Setting::ArchiveExtractionMethod>(AppInstaller::Archive::ExtractionMethod::Tar);

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Zip_Exe.yaml"));
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(manifest.Installers.at(0));

    // Provide an invalid zip file which should be handled appropriately.
    context.Add<Data::InstallerPath>(TestDataFile("AppInstallerTestExeInstaller.exe"));
    context << ExtractFilesFromArchive;
    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_EXTRACT_ARCHIVE_FAILED);
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::ExtractArchiveFailed).get()) != std::string::npos);
}

TEST_CASE("MSStoreInstallFlowWithTestManifest", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestMSStoreInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForMSStore(context, false);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_MSStore.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("9WZDNCRFJ364") != std::string::npos);
}

TEST_CASE("MSStoreInstallFlow_MachineScopeProvision", "[InstallFlow][MSStore]")
{
    if (!AppInstaller::Runtime::IsRunningAsAdmin() || AppInstaller::Runtime::IsRunningAsSystem())
    {
        WARN("Test requires running as admin but not SYSTEM. Skipped.");
        return;
    }

    TestHook::SetForceProvisionAfterInstall_Override forceProvisionOverride(true);

    AppInstaller::ProgressCallback progress;
    AppInstaller::MSStore::MSStoreOperation installOperation(
        AppInstaller::MSStore::MSStoreOperationType::Install,
        L"9NVTPZWRC6KQ",
        AppInstaller::Manifest::ScopeEnum::User,
        true,
        false);

    HRESULT hr = installOperation.StartAndWaitForOperation(progress);
    INFO("Store install HRESULT: 0x" << SetHRFormat << hr);
    REQUIRE(SUCCEEDED(hr));

    // Verify the package is now provisioned.
    winrt::Windows::Management::Deployment::PackageManager packageManager;
    bool isProvisioned = false;
    for (auto const& pkg : packageManager.FindProvisionedPackages())
    {
        if (pkg.Id().FamilyName() == L"Microsoft.DesiredStateConfiguration_8wekyb3d8bbwe")
        {
            isProvisioned = true;
            break;
        }
    }
    REQUIRE(isProvisioned);
}

TEST_CASE("MsixInstallFlow_DownloadFlow", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestMsixInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForMSIX(context);
    OverrideForUpdateInstallerMotw(context);
    // Todo: point to files from our repo when the repo goes public
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Msix_DownloadFlow.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and a local file is used as package Uri.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    Uri uri = Uri(ConvertToUTF16(installResultStr));
    REQUIRE(uri.SchemeName() == L"file");
}

TEST_CASE("MsixInstallFlow_StreamingFlow", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestMsixInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForMSIX(context);
    OverrideForCheckExistingInstaller(context);
    // Todo: point to files from our repo when the repo goes public
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Msix_StreamingFlow.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and a http address is used as package Uri.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    Uri uri = Uri(ConvertToUTF16(installResultStr));
    REQUIRE(uri.SchemeName() == L"https");
}

TEST_CASE("MsiInstallFlow_DirectMsi", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestMsiInstalled.txt");

    TestCommon::TestUserSettings testSettings;
    testSettings.Set<Setting::EFDirectMSI>(true);

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForDirectMsi(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallerArgTest_Msi_NoSwitches.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::Silent);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/quiet") != std::string::npos);
}

TEST_CASE("InstallFlow_Portable", "[InstallFlow][workflow]")
{
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);

    TestCommon::TempDirectory tempDirectory("TestPortableInstallRoot", false);
    TestCommon::TempFile portableInstallResultPath("TestPortableInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForPortableInstallFlow(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Portable.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::InstallLocation, tempDirectory);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE(std::filesystem::exists(portableInstallResultPath.GetPath()));
}

TEST_CASE("PortableInstallFlow_EmptyRegistrationRecovery", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TestHook::SetCreateSymlinkResult_Override symlinkOverride(false);
    const int contents = GENERATE(0, 1, 2, 3, 4, 5, 6);
    const bool isUpdate = GENERATE(false, true);
    const std::string productCode = "PortableRegistrationRecovery";
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortableRegistrationRecovery";
    const HKEY root = testEnvironment.GetARPRegistryRoot(ScopeEnum::User);
    auto key = AppInstaller::Registry::Key::Create(root, subKey, REG_OPTION_VOLATILE);
    auto otherScope = AppInstaller::Registry::Key::Create(
        testEnvironment.GetARPRegistryRoot(ScopeEnum::Machine), subKey, REG_OPTION_VOLATILE);
    auto otherProduct = AppInstaller::Registry::Key::Create(root, subKey + L"Other", REG_OPTION_VOLATILE);
    otherScope.SetValue(L"Protected", L"Other scope");
    otherProduct.SetValue(L"Protected", L"Other product");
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
    else if (contents == 4 || contents == 5)
    {
        key.SetValue(L"WinGetPackageIdentifier", L"PortableRegistrationRecovery");
        if (contents == 5)
        {
            key.SetValue(L"WinGetSourceIdentifier", L"*DefaultSource");
        }
    }
    else if (contents == 6)
    {
        key.SetValue(L"WinGetPackageIdentifier", L"Different.Package");
        key.SetValue(L"WinGetSourceIdentifier", L"Different.Source");
    }

    TempDirectory targetDirectory("PortableRecoveryTarget", false);
    TempDirectory linksDirectory("PortableRecoveryLinks", true);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, linksDirectory.GetPath());
    TempFile sourceFile("PortableRecoverySource.exe");
    { std::ofstream out(sourceFile.GetPath()); out << "portable payload"; }
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    AppInstaller::Manifest::Manifest manifest;
    manifest.Id = productCode;
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    installer.Commands = { "portable-retry" };
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstallerPath>(sourceFile.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{
        ScopeEnum::User, Architecture::X64, productCode, isUpdate ? OperationType::Upgrade : OperationType::Install };
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();
    context.Add<Data::PortableInstaller>(std::move(portableInstaller));

    VerifyPackageAndSourceMatch(context);
    const bool allowed = contents == 5 || (contents == 0 && !isUpdate);
    if (!allowed)
    {
        REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_PORTABLE_PACKAGE_ALREADY_EXISTS);
        REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath()));
        REQUIRE(std::filesystem::exists(sourceFile.GetPath()));
        REQUIRE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));
    }
    else
    {
        REQUIRE_FALSE(context.IsTerminated());
        if (contents == 0)
        {
            PortableInstallImpl(context);
            INFO(output.str());
            REQUIRE_FALSE(context.IsTerminated());
            REQUIRE(context.Get<Data::OperationReturnCode>() == ERROR_SUCCESS);
            REQUIRE(std::filesystem::exists(targetDirectory.GetPath() / "portable-retry.exe"));
            const auto identifier = key[std::wstring{ L"WinGetPackageIdentifier" }];
            REQUIRE(identifier);
            REQUIRE(identifier->GetValue<AppInstaller::Registry::Value::Type::String>() == productCode);
            AppInstaller::CLI::Portable::PortableInstaller uninstaller{ ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall };
            uninstaller.Uninstall();
            REQUIRE_FALSE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));
        }
    }

    REQUIRE(otherScope[std::wstring{ L"Protected" }]->GetValue<AppInstaller::Registry::Value::Type::String>() == "Other scope");
    REQUIRE(otherProduct[std::wstring{ L"Protected" }]->GetValue<AppInstaller::Registry::Value::Type::String>() == "Other product");
}

TEST_CASE("PortableInstallFlow_EmptyRegistrationPreservesWorkingDirectoryIndex", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TestHook::SetCreateSymlinkResult_Override symlinkOverride(false);
    const bool validIndex = GENERATE(false, true);
    CAPTURE(validIndex);
    const std::string productCode = "PortableRecoveryWorkingDirectory";
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortableRecoveryWorkingDirectory";
    const HKEY root = testEnvironment.GetARPRegistryRoot(ScopeEnum::User);
    auto key = AppInstaller::Registry::Key::Create(root, subKey, REG_OPTION_VOLATILE);
    REQUIRE(key);
    TempDirectory workingDirectory("PortableRecoveryWorkingDirectory", true);
    TempDirectory targetDirectory("PortableRecoveryIndexTarget", false);
    TempDirectory linksDirectory("PortableRecoveryIndexLinks", true);
    const auto sentinel = workingDirectory.GetPath() / ConvertToUTF16(productCode + ".db");
    if (validIndex)
    {
        auto index = AppInstaller::Repository::Microsoft::PortableIndex::CreateNew(sentinel.u8string());
        REQUIRE(index.IsEmpty());
    }
    else
    {
        std::ofstream out(sentinel); out << "unrelated file, not a portable index";
    }
    const auto sentinelHash = SHA256::ComputeHashFromFile(sentinel);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, linksDirectory.GetPath());
    TempFile sourceFile("PortableRecoveryIndexSource.exe");
    { std::ofstream out(sourceFile.GetPath()); out << "portable payload"; }
    const auto payloadHash = SHA256::ComputeHashFromFile(sourceFile.GetPath());
    const auto originalWorkingDirectory = std::filesystem::current_path();
    auto restoreWorkingDirectory = wil::scope_exit([&]()
    {
        std::filesystem::current_path(originalWorkingDirectory);
    });
    std::filesystem::current_path(workingDirectory.GetPath());

    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    AppInstaller::Manifest::Manifest manifest;
    manifest.Id = productCode;
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    installer.Commands = { "portable-retry" };
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstallerPath>(sourceFile.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{ ScopeEnum::User, Architecture::X64, productCode, OperationType::Install };
    REQUIRE(portableInstaller.InstallLocation.empty());
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();
    context.Add<Data::PortableInstaller>(std::move(portableInstaller));
    VerifyPackageAndSourceMatch(context);
    REQUIRE_FALSE(context.IsTerminated());
    PortableInstallImpl(context);
    INFO(output.str());
    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(context.Get<Data::OperationReturnCode>() == ERROR_SUCCESS);
    const auto target = targetDirectory.GetPath() / L"portable-retry.exe";
    REQUIRE(SHA256::AreEqual(payloadHash, SHA256::ComputeHashFromFile(target)));
    REQUIRE(SHA256::AreEqual(sentinelHash, SHA256::ComputeHashFromFile(sentinel)));
    AppInstaller::CLI::Portable::PortableInstaller uninstaller{ ScopeEnum::User, Architecture::X64, productCode, OperationType::Uninstall };
    REQUIRE(uninstaller.VerifyExpectedState());
    uninstaller.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(target));
    REQUIRE_FALSE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));
    REQUIRE(SHA256::AreEqual(sentinelHash, SHA256::ComputeHashFromFile(sentinel)));
}

TEST_CASE("PortableInstallFlow_RecoveryRacePreservesRegistration", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    const int mutation = GENERATE(0, 1, 2);
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortableRecoveryRace";
    const HKEY root = testEnvironment.GetARPRegistryRoot(ScopeEnum::User);
    auto key = AppInstaller::Registry::Key::Create(root, subKey, REG_OPTION_VOLATILE);
    TempDirectory targetDirectory("PortableRecoveryRaceTarget", false);
    TempFile sourceFile("PortableRecoveryRaceSource.exe");
    { std::ofstream out(sourceFile.GetPath()); out << "portable payload"; }

    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    AppInstaller::Manifest::Manifest manifest;
    manifest.Id = "PortableRecoveryRace";
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstallerPath>(sourceFile.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{ ScopeEnum::User, Architecture::X64, "PortableRecoveryRace", OperationType::Install };
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();
    context.Add<Data::PortableInstaller>(std::move(portableInstaller));
    VerifyPackageAndSourceMatch(context);
    REQUIRE_FALSE(context.IsTerminated());

    if (mutation == 0)
    {
        key.SetValue(L"WinGetPackageIdentifier", L"Different.Package");
    }
    else if (mutation == 1)
    {
        key.SetValue(L"", L"");
    }
    else
    {
        AppInstaller::Registry::Key::Create(key, L"Child", REG_OPTION_VOLATILE);
    }

    PortableInstallImpl(context);
    INFO(output.str());
    REQUIRE(context.Get<Data::OperationReturnCode>() == APPINSTALLER_CLI_ERROR_PORTABLE_PACKAGE_ALREADY_EXISTS);
    REQUIRE_FALSE(context.Get<Data::PortableInstaller>().HasRegistrationWrites());
    REQUIRE(AppInstaller::Registry::Key::OpenIfExists(root, subKey));
    REQUIRE_FALSE(key[std::wstring{ L"WinGetSourceIdentifier" }]);
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath()));
    REQUIRE(std::filesystem::exists(sourceFile.GetPath()));
}

TEST_CASE("PortableInstallFlow_PreparationFailurePreservesRegistration", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    const bool existing = GENERATE(false, true);
    const bool validationFailure = GENERATE(false, true);
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortablePreparationFailure";
    const HKEY root = testEnvironment.GetARPRegistryRoot(ScopeEnum::User);
    TempDirectory targetDirectory("PortablePreparationTarget", existing);
    const auto oldFile = targetDirectory.GetPath() / "old.exe";
    if (existing)
    {
        auto key = AppInstaller::Registry::Key::Create(root, subKey, REG_OPTION_VOLATILE);
        key.SetValue(L"DisplayVersion", L"1.0");
        key.SetValue(L"InstallLocation", targetDirectory.GetPath().wstring());
        std::ofstream out(oldFile);
        out << "old payload";
    }

    TempFile missingInstaller("PortablePreparationMissing.exe");
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    if (validationFailure)
    {
        installer.Commands = { "C:\\escape" };
    }
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstallerPath>(missingInstaller.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{ ScopeEnum::User, Architecture::X64, "PortablePreparationFailure", OperationType::Install };
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();
    context.Add<Data::PortableInstaller>(std::move(portableInstaller));

    PortableInstallImpl(context);
    if (validationFailure)
    {
        REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);
    }
    else
    {
        REQUIRE(context.Get<Data::OperationReturnCode>() != ERROR_SUCCESS);
    }

    const auto key = AppInstaller::Registry::Key::OpenIfExists(root, subKey);
    REQUIRE(static_cast<bool>(key) == existing);
    REQUIRE(std::filesystem::exists(targetDirectory.GetPath()) == existing);
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath() / "PortablePreparationFailure.db"));
    if (existing)
    {
        const auto version = key[std::wstring{ L"DisplayVersion" }];
        REQUIRE(version);
        REQUIRE(version->GetValue<AppInstaller::Registry::Value::Type::String>() == "1.0");
        std::ifstream in(oldFile);
        std::string contents;
        std::getline(in, contents);
        REQUIRE(contents == "old payload");
    }
}

TEST_CASE("PortableInstallFlow_PartialFailureStillCleansOwnedState", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TempDirectory targetDirectory("PortablePartialFailureTarget", false);
    TempDirectory linksDirectory("PortablePartialFailureLinks", true);
    const auto blockedLink = linksDirectory.GetPath() / "blocked.exe";
    std::filesystem::create_directory(blockedLink);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, linksDirectory.GetPath());
    TempFile sourceFile("PortablePartialFailure.exe");
    { std::ofstream out(sourceFile.GetPath()); out << "portable payload"; }
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    installer.Commands = { "blocked" };
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstallerPath>(sourceFile.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{ ScopeEnum::User, Architecture::X64, "PortablePartialFailure", OperationType::Install };
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();
    context.Add<Data::PortableInstaller>(std::move(portableInstaller));

    PortableInstallImpl(context);
    INFO(output.str());
    REQUIRE(context.Get<Data::PortableInstaller>().HasRegistrationWrites());
    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_PORTABLE_UNINSTALL_FAILED);
    REQUIRE(context.Get<Data::OperationReturnCode>() == APPINSTALLER_CLI_ERROR_PORTABLE_SYMLINK_PATH_IS_DIRECTORY);
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath() / "blocked.exe"));
    REQUIRE_FALSE(std::filesystem::exists(targetDirectory.GetPath()));
    REQUIRE(std::filesystem::is_directory(blockedLink));
    const std::wstring subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PortablePartialFailure";
    REQUIRE_FALSE(AppInstaller::Registry::Key::OpenIfExists(testEnvironment.GetARPRegistryRoot(ScopeEnum::User), subKey));
}

TEST_CASE("PortableInstallFlow_RollbackInstallation", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    const bool archive = GENERATE(false, true);
    TempDirectory target("RollbackPlanningTarget", false);
    // Avoid the known short/long-path mismatch in portable uninstall verification.
    const auto targetPath = std::filesystem::canonical(target.GetPath().parent_path()) / target.GetPath().filename();
    TempDirectory extracted("RollbackPlanningArchive", true);
    TempDirectory links("RollbackPlanningLinks", true);
    TempFile source("RollbackPlanningOriginal.exe");
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, links.GetPath());
    if (archive)
    {
        std::filesystem::create_directory(extracted.GetPath() / L"bin");
        std::ofstream out(extracted.GetPath() / L"bin\\original.exe"); out << "archive payload";
    }
    else
    {
        std::ofstream out(source.GetPath()); out << "standalone payload";
    }
    const auto sourcePath = archive ? extracted.GetPath() / L"bin\\original.exe" : source.GetPath();
    const auto expectedHash = SHA256::ComputeHashFromFile(sourcePath);
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    ManifestInstaller manifestInstaller;
    manifestInstaller.BaseInstallerType = archive ? InstallerTypeEnum::Zip : InstallerTypeEnum::Portable;
    manifestInstaller.Commands = { "command" };
    manifestInstaller.NestedInstallerFiles = { { "bin\\original.exe", "command" } };
    context.Add<Data::Installer>(manifestInstaller);
    context.Add<Data::InstallerPath>(archive ? extracted.GetPath() : source.GetPath());
    AppInstaller::CLI::Portable::PortableInstaller installer(ScopeEnum::User, Architecture::X64, "RollbackPlanning", OperationType::Install);
    installer.TargetInstallLocation = targetPath;
    context.Add<Data::PortableInstaller>(std::move(installer));
    PortableInstallImpl(context);
    INFO(output.str());
    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(context.Get<Data::OperationReturnCode>() == ERROR_SUCCESS);
    const auto expectedTarget = targetPath / (archive ? L"bin\\original.exe" : L"command.exe");
    REQUIRE(SHA256::AreEqual(expectedHash, SHA256::ComputeHashFromFile(expectedTarget)));
    REQUIRE(AppInstaller::Filesystem::VerifySymlink(links.GetPath() / L"command.exe", expectedTarget));
    REQUIRE_FALSE(std::filesystem::exists(archive ? targetPath / L"bin\\command.exe" : targetPath / source.GetPath().filename()));
    AppInstaller::CLI::Portable::PortableInstaller uninstaller(ScopeEnum::User, Architecture::X64, "RollbackPlanning", OperationType::Uninstall);
    REQUIRE(uninstaller.VerifyExpectedState());
    uninstaller.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(expectedTarget));
    REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(links.GetPath() / L"command.exe"));
}

TEST_CASE("PortableInstallFlow_ReportedNestedArchiveInstallations", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TempDirectory target("ReportedArchiveTarget", false);
    TempDirectory extracted("ReportedArchiveExtracted", true);
    TempDirectory links("ReportedArchiveLinks", true);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, links.GetPath());
    ManifestInstaller manifestInstaller;
    manifestInstaller.Arch = Architecture::X64;
    manifestInstaller.BaseInstallerType = InstallerTypeEnum::Zip;
    manifestInstaller.NestedInstallerType = InstallerTypeEnum::Portable;
    std::filesystem::path relativePayload;

    SECTION("Two aliases for one nested executable")
    {
        const bool forwardSlashes = GENERATE(false, true);
        const bool dottedFirst = GENERATE(false, true);
        CAPTURE(forwardSlashes, dottedFirst);
        relativePayload = L"tools\\runner.exe";
        const std::string plainPath = forwardSlashes ? "tools/runner.exe" : "tools\\runner.exe";
        const std::string dottedPath = forwardSlashes ? "./tools/runner.exe" : ".\\tools\\runner.exe";
        manifestInstaller.NestedInstallerFiles = { { plainPath, "runner" }, { dottedPath, "execute" } };
        if (dottedFirst)
        {
            std::swap(manifestInstaller.NestedInstallerFiles[0], manifestInstaller.NestedInstallerFiles[1]);
        }
    }

    SECTION("Nested case-only alias with binaries dependent on PATH")
    {
        relativePayload = L"tools\\Cleaner.exe";
        manifestInstaller.NestedInstallerFiles = { { "tools\\Cleaner.exe", "cleaner" } };
        manifestInstaller.ArchiveBinariesDependOnPath = true;
    }

    const auto source = extracted.GetPath() / relativePayload;
    std::filesystem::create_directories(source.parent_path());
    { std::ofstream out(source); out << "reported archive payload"; }
    const auto expectedHash = SHA256::ComputeHashFromFile(source);
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    AppInstaller::Manifest::Manifest manifest;
    manifest.Id = "PortableReportedArchive";
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(manifestInstaller);
    context.Add<Data::InstallerPath>(extracted.GetPath());
    context.Args.AddArg(Execution::Args::Type::InstallScope, "user"sv);
    context.Args.AddArg(Execution::Args::Type::InstallLocation, target.GetPath().u8string());
    InitializePortableInstaller(context);
    REQUIRE_FALSE(context.IsTerminated());
    auto& portableInstaller = context.Get<Data::PortableInstaller>();
    REQUIRE(portableInstaller.BinariesDependOnPath == manifestInstaller.ArchiveBinariesDependOnPath);
    VerifyPackageAndSourceMatch(context);
    REQUIRE_FALSE(context.IsTerminated());
    PortableInstallImpl(context);
    INFO(output.str());
    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(context.Get<Data::OperationReturnCode>() == ERROR_SUCCESS);
    REQUIRE(portableInstaller.RecordToIndex);
    const auto expectedTarget = target.GetPath() / relativePayload;
    REQUIRE(SHA256::AreEqual(expectedHash, SHA256::ComputeHashFromFile(expectedTarget)));
    REQUIRE(std::filesystem::exists(target.GetPath() / portableInstaller.GetPortableIndexFileName()));
    REQUIRE(AppInstaller::Registry::Portable::PortableARPEntry(
        ScopeEnum::User, Architecture::X64, portableInstaller.GetProductCode()).Exists());
    for (const auto& nestedFile : manifestInstaller.NestedInstallerFiles)
    {
        const auto link = links.GetPath() / ConvertToUTF16(nestedFile.PortableCommandAlias + ".exe");
        if (manifestInstaller.ArchiveBinariesDependOnPath)
        {
            REQUIRE_FALSE(AppInstaller::Filesystem::SymlinkExists(link));
        }
        else
        {
            REQUIRE(AppInstaller::Filesystem::VerifySymlink(link, expectedTarget));
        }
    }
    AppInstaller::Registry::Environment::PathVariable pathVariable(ScopeEnum::User);
    REQUIRE(pathVariable.Contains(expectedTarget.parent_path()) == manifestInstaller.ArchiveBinariesDependOnPath);
    AppInstaller::CLI::Portable::PortableInstaller uninstaller{
        ScopeEnum::User, Architecture::X64, portableInstaller.GetProductCode(), OperationType::Uninstall };
    REQUIRE(uninstaller.VerifyExpectedState());
    uninstaller.Uninstall();
    REQUIRE_FALSE(std::filesystem::exists(expectedTarget));
    REQUIRE_FALSE(std::filesystem::exists(target.GetPath() / portableInstaller.GetPortableIndexFileName()));
    REQUIRE_FALSE(AppInstaller::Registry::Portable::PortableARPEntry(
        ScopeEnum::User, Architecture::X64, portableInstaller.GetProductCode()).Exists());
    REQUIRE(std::filesystem::is_empty(links.GetPath()));
    REQUIRE(pathVariable.Contains(expectedTarget.parent_path()) == manifestInstaller.ArchiveBinariesDependOnPath);
}

TEST_CASE("PortableInstallFlow_RejectsEscapingPathsAtPointOfUse", "[InstallFlow][workflow]")
{
    TestCommon::TempDirectory targetDirectory("TestPortableInstallRoot", false);
    TestCommon::TempDirectory extractedDirectory("TestPortableExtractedRoot", true);
    TestCommon::TempFile installerFile("TestPortableInstaller.exe");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();

    ManifestInstaller installer;
    std::filesystem::path installerPath = installerFile.GetPath();

    SECTION("Command alias")
    {
        installer.BaseInstallerType = InstallerTypeEnum::Portable;
        installer.Commands = { "C:\\escape" };
    }

    SECTION("Nested installer relative path")
    {
        installer.BaseInstallerType = InstallerTypeEnum::Zip;
        installer.NestedInstallerFiles = { { "C:\\escape", {} } };
        installerPath = extractedDirectory.GetPath();
    }

    SECTION("Nested installer command alias")
    {
        installer.BaseInstallerType = InstallerTypeEnum::Zip;
        installer.NestedInstallerFiles = { { "installer.exe", "C:\\escape" } };
        installerPath = extractedDirectory.GetPath();
    }

    AppInstaller::CLI::Portable::PortableInstaller portableInstaller{
        ScopeEnum::User, Architecture::X64, "TestProductCode", OperationType::Install };
    portableInstaller.TargetInstallLocation = targetDirectory.GetPath();

    context.Add<Execution::Data::Installer>(installer);
    context.Add<Execution::Data::InstallerPath>(installerPath);
    context.Add<Execution::Data::PortableInstaller>(std::move(portableInstaller));

    PortableInstallImpl(context);

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_INVALID_MANIFEST);
}

TEST_CASE("InstallFlow_Portable_SymlinkCreationFail", "[InstallFlow][workflow][PortableAliasRegression]")
{
    TestHook::SetPortableTestEnvironment_Override testEnvironment;
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);

    TestCommon::TempDirectory tempDirectory("TestPortableInstallRoot", false);
    TempDirectory links("TestPortableInstallLinks", true);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksUserLocation);
    auto restoreLinks = wil::scope_exit([&]()
    {
        AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, originalLinks);
    });
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksUserLocation, links.GetPath());
    std::ostringstream installOutput;
    TestContext installContext{ installOutput, std::cin };
    auto PreviousThreadGlobals = installContext.SetForCurrentThread();
    OverridePortableInstaller(installContext);
    TestHook::SetCreateSymlinkResult_Override createSymlinkResultOverride(false);
    const auto& targetDirectory = tempDirectory.GetPath();
    const auto& portableTargetPath = targetDirectory / "AppInstallerTestExeInstaller.exe";
    installContext.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Portable.yaml").GetPath().u8string());
    installContext.Args.AddArg(Execution::Args::Type::InstallLocation, targetDirectory.u8string());
    installContext.Args.AddArg(Execution::Args::Type::InstallScope, "user"sv);

    InstallCommand install({});
    install.Execute(installContext);

    {
        INFO(installOutput.str());

        // Use CHECK to allow the uninstall to still occur
        CHECK_FALSE(installContext.IsTerminated());
        CHECK(std::filesystem::exists(portableTargetPath));
        CHECK(AppInstaller::Registry::Environment::PathVariable(AppInstaller::Manifest::ScopeEnum::User).Contains(targetDirectory));
    }

    // Perform uninstall
    std::ostringstream uninstallOutput;
    TestContext uninstallContext{ uninstallOutput, std::cin };
    auto previousThreadGlobals = uninstallContext.SetForCurrentThread();
    auto installedManifest = installContext.Get<Data::Manifest>();
    for (auto& installer : installedManifest.Installers)
    {
        installer.ProductCode = installContext.Get<Data::PortableInstaller>().GetProductCode();
    }
    OverrideForCompositeInstalledSource(uninstallContext, CreateTestSource({
        { "AppInstaller Test Portable Exe"sv, [installedManifest](auto& matches, auto source)
        {
            using namespace AppInstaller::Repository;
            matches.emplace_back(TestCompositePackage::Make(installedManifest, TestCompositePackage::MetadataMap{
                { PackageVersionMetadata::InstalledType, "Portable" },
                { PackageVersionMetadata::InstalledScope, "user" },
                { PackageVersionMetadata::InstalledArchitecture, "x64" } }, std::vector<Manifest>{}, source),
                PackageMatchFilter(PackageMatchField::Name, MatchType::Exact, "AppInstaller Test Portable Exe"));
        } }
    }));
    uninstallContext.Args.AddArg(Execution::Args::Type::Name, "AppInstaller Test Portable Exe"sv);
    uninstallContext.Args.AddArg(Execution::Args::Type::AcceptSourceAgreements);

    UninstallCommand uninstall({});
    uninstall.Execute(uninstallContext);
    INFO(uninstallOutput.str());
    REQUIRE_FALSE(uninstallContext.IsTerminated());
    REQUIRE_FALSE(std::filesystem::exists(portableTargetPath));
    REQUIRE(AppInstaller::Registry::Environment::PathVariable(AppInstaller::Manifest::ScopeEnum::User).Contains(targetDirectory));
}

TEST_CASE("InstallFlow_AdminContextWithUserScopeUninstallPrevious", "[InstallFlow][workflow]")
{
    using namespace AppInstaller::Manifest;
    using namespace AppInstaller::Repository;

    const bool explicitUninstallPrevious = GENERATE(false, true);
    CAPTURE(explicitUninstallPrevious);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);

    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Exe.yaml"));
    auto installer = manifest.Installers.at(0);
    installer.UpdateBehavior = explicitUninstallPrevious ? UpdateBehaviorEnum::Install : UpdateBehaviorEnum::UninstallPrevious;

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.SetFlags(Execution::ContextFlag::InstallerExecutionUseUpdate);
    context.Add<Execution::Data::Installer>(installer);
    context.Add<Execution::Data::InstalledPackageVersion>(TestPackageVersion::Make(
        manifest,
        TestPackageVersion::MetadataMap{
            { PackageVersionMetadata::InstalledType, "Msi" },
            { PackageVersionMetadata::InstalledScope, "User" },
        }));
    if (explicitUninstallPrevious)
    {
        context.Args.AddArg(Execution::Args::Type::UninstallPrevious);
    }

    context << Workflow::EnsureSupportForInstall;

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
}

TEST_CASE("InstallFlow_UninstallPreviousPreservesMetadata", "[InstallFlow][workflow][UninstallPrevious]")
{
    using namespace AppInstaller::Repository;
    const auto installerType = GENERATE(InstallerTypeEnum::Exe, InstallerTypeEnum::Portable);
    const bool uninstallPreviousArg = GENERATE(false, true);
    const bool uninstallFails = GENERATE(false, true);
    CAPTURE(installerType, uninstallPreviousArg, uninstallFails);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TestUserSettings settings;
    settings.Set<Setting::InstallScopePreference>(ScopeEnum::Machine);
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Portable.yaml"));
    manifest.Id = "Portable.UninstallPreviousMetadata";
    auto installer = manifest.Installers.at(0);
    installer.BaseInstallerType = installerType;
    installer.UpdateBehavior = uninstallPreviousArg ? UpdateBehaviorEnum::Install : UpdateBehaviorEnum::UninstallPrevious;
    const IPackageVersion::Metadata metadata{
        { PackageVersionMetadata::InstalledType, std::string(InstallerTypeToString(installerType)) },
        { PackageVersionMetadata::InstalledScope, "User" },
        { PackageVersionMetadata::InstalledArchitecture, "x64" },
        { PackageVersionMetadata::UserIntentLocale, "en-US" },
    };
    const auto productCode = MakeSuitablePathPart(manifest.Id + "_*DefaultSource");
    AppInstaller::Registry::Portable::PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    TempDirectory target("PortablePreviousMetadata", false);

    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstalledPackageVersion>(TestPackageVersion::Make(manifest, metadata));
    context.SetFlags(Execution::ContextFlag::InstallerExecutionUseUpdate);
    context.Args.AddArg(Execution::Args::Type::InstallLocation, target);
    context.Args.AddArg(Execution::Args::Type::InstallScope, "machine"sv);
    if (uninstallPreviousArg)
    {
        context.Args.AddArg(Execution::Args::Type::UninstallPrevious);
    }

    context.Override({ GetUninstallInfo, [](TestContext&) {}, 1 });
    context.Override({ ExecuteUninstaller, [&](TestContext& context)
        {
            REQUIRE(context.Get<Data::UninstalledPackageMetadata>() == metadata);
            context.Add<Data::InstalledPackageVersion>(std::shared_ptr<IPackageVersion>{});
            if (uninstallFails)
            {
                AICLI_TERMINATE_CONTEXT(E_ABORT);
            }
        }, 1 });
    if (!uninstallFails)
    {
        auto verifyReplacement = [&](TestContext& context)
            {
                REQUIRE_FALSE(WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::InstallerExecutionUseUpdate));
                REQUIRE(context.Get<Data::UninstalledPackageMetadata>() == metadata);
                if (installerType == InstallerTypeEnum::Portable)
                {
                    context << InitializePortableInstaller;
                    REQUIRE_FALSE(context.IsTerminated());
                    REQUIRE(context.Get<Data::PortableInstaller>().GetScope() == ScopeEnum::User);
                    REQUIRE_FALSE(context.Get<Data::PortableInstaller>().IsUpdate());
                }
            };
        context.Override({ installerType == InstallerTypeEnum::Portable ?
            Workflow::details::PortableInstall : Workflow::details::ShellExecuteInstall, verifyReplacement, 1 });
    }

    context << ExecuteInstallerForType(installerType);
    INFO(output.str());
    REQUIRE(context.Get<Data::UninstalledPackageMetadata>() == metadata);
    if (uninstallFails)
    {
        REQUIRE_TERMINATED_WITH(context, E_ABORT);
        REQUIRE(WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::InstallerExecutionUseUpdate));
    }
    else
    {
        REQUIRE_FALSE(context.IsTerminated());
    }
}

TEST_CASE("PortableInstallFlow_UninstallPreviousPreservesElevatedMachineScope", "[InstallFlow][workflow][UninstallPrevious]")
{
    using namespace AppInstaller::Repository;
    const bool uninstallPreviousArg = GENERATE(false, true);
    CAPTURE(uninstallPreviousArg);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);
    TestUserSettings settings;
    settings.Set<Setting::InstallScopePreference>(ScopeEnum::User);
    ManifestInstaller installer;
    installer.BaseInstallerType = InstallerTypeEnum::Portable;
    installer.UpdateBehavior = uninstallPreviousArg ? UpdateBehaviorEnum::Install : UpdateBehaviorEnum::UninstallPrevious;
    std::ostringstream output;
    TestContext context{ output, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Add<Data::Installer>(installer);
    context.Add<Data::InstalledPackageVersion>(TestPackageVersion::Make(
        Manifest{}, TestPackageVersion::MetadataMap{
            { PackageVersionMetadata::InstalledType, "Portable" },
            { PackageVersionMetadata::InstalledScope, "Machine" } }));
    context.SetFlags(Execution::ContextFlag::InstallerExecutionUseUpdate);
    if (uninstallPreviousArg)
    {
        context.Args.AddArg(Execution::Args::Type::UninstallPrevious);
    }
    TempDirectory links("PortablePreviousMachineLinks", true);
    const auto originalLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksMachineLocation);
    auto restoreLinks = wil::scope_exit([&]()
        {
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksMachineLocation, originalLinks);
        });
    AppInstaller::Filesystem::PathDetails linksDetails;
    linksDetails.Path = links.GetPath();
    linksDetails.Create = false;
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksMachineLocation, linksDetails);
    context.Override({ GetUninstallInfo, [](TestContext&) {}, 1 });
    context.Override({ ExecuteUninstaller, [](TestContext&) {}, 1 });
    context.Override({ Workflow::details::PortableInstall, [](TestContext& context)
        {
            REQUIRE_FALSE(WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::InstallerExecutionUseUpdate));
            REQUIRE_FALSE(context.Args.Contains(Execution::Args::Type::InstallScope));
            context << EnsureSupportForPortableInstall;
            REQUIRE_FALSE(context.IsTerminated());
        }, 1 });

    context << EnsureSupportForPortableInstall << ExecuteInstallerForType(InstallerTypeEnum::Portable);
    INFO(output.str());
    REQUIRE_FALSE(context.IsTerminated());
}

TEST_CASE("PortableInstallFlow_PreservedMetadataRetainsElevationProtection", "[InstallFlow][workflow][UninstallPrevious]")
{
    using namespace AppInstaller::Repository;
    const bool scopePresent = GENERATE(false, true);
    CAPTURE(scopePresent);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);
    IPackageVersion::Metadata metadata;
    if (scopePresent)
    {
        metadata.emplace(PackageVersionMetadata::InstalledScope, "User");
    }

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Add<Data::UninstalledPackageMetadata>(std::move(metadata));
    context.Args.AddArg(Execution::Args::Type::InstallScope, "machine"sv);
    context << InitializePortableInstaller;

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Data::PortableInstaller));
}

TEST_CASE("FontInstallFlow_ScopeAndElevation", "[InstallFlow][workflow]")
{
    const bool fullToken = GENERATE(false, true);
    const auto installerType = GENERATE(InstallerTypeEnum::Font, InstallerTypeEnum::Zip, InstallerTypeEnum::Exe);
    const auto scope = GENERATE(""sv, "user"sv, "machine"sv, "unknown"sv);
    CAPTURE(fullToken, installerType, scope);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(fullToken);

    ManifestInstaller installer;
    installer.BaseInstallerType = installerType;
    if (installerType == InstallerTypeEnum::Zip)
    {
        installer.NestedInstallerType = InstallerTypeEnum::Font;
    }

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Add<Execution::Data::Installer>(installer);
    if (!scope.empty())
    {
        context.Args.AddArg(Execution::Args::Type::InstallScope, scope);
    }

    context << EnsureSupportForFontInstall;

    if (fullToken && installerType != InstallerTypeEnum::Exe && scope != "machine")
    {
        REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    }
    else
    {
        REQUIRE_FALSE(context.IsTerminated());
        REQUIRE(output.str().empty());
    }
}

TEST_CASE("FontInstallFlow_AdminContextRejectsUserScopeBeforePreparation", "[InstallFlow][workflow]")
{
    const bool execute = GENERATE(false, true);
    const bool archive = GENERATE(false, true);
    const bool update = GENERATE(false, true);
    CAPTURE(execute, archive, update);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);

    ManifestInstaller installer;
    installer.BaseInstallerType = archive ? InstallerTypeEnum::Zip : InstallerTypeEnum::Font;
    if (archive)
    {
        installer.NestedInstallerType = InstallerTypeEnum::Font;
    }

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Add<Execution::Data::Installer>(installer);
    context.Args.AddArg(Execution::Args::Type::Force);
    if (update)
    {
        context.SetFlags(Execution::ContextFlag::InstallerExecutionUseUpdate);
    }

    if (execute)
    {
        context << FontInstallImpl;
    }
    else
    {
        context << EnsureSupportForInstall;
    }

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Execution::Data::OperationReturnCode));
}

TEST_CASE("PortableInstallFlow_AdminContextRejectsUserScopeUpdateBeforePreparation", "[InstallFlow][workflow]")
{
    using namespace AppInstaller::Manifest;
    using namespace AppInstaller::Repository;
    using namespace AppInstaller::Settings;

    const bool initialize = GENERATE(false, true);
    const auto installedScope = GENERATE("User", "Unknown");
    CAPTURE(initialize, installedScope);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);
    TestUserSettings settings;
    settings.Set<Setting::InstallScopeRequirement>(ScopeEnum::Unknown);
    settings.Set<Setting::InstallScopePreference>(ScopeEnum::Machine);

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.SetFlags(Execution::ContextFlag::InstallerExecutionUseUpdate);
    context.Args.AddArg(Execution::Args::Type::InstallScope, "machine"sv);
    context.Add<Execution::Data::InstalledPackageVersion>(TestPackageVersion::Make(
        AppInstaller::Manifest::Manifest{},
        TestPackageVersion::MetadataMap{
            { PackageVersionMetadata::InstalledType, "Portable" },
            { PackageVersionMetadata::InstalledScope, installedScope },
        }));

    if (initialize)
    {
        context << Workflow::InitializePortableInstaller;
    }
    else
    {
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Portable.yaml"));
        context.Add<Execution::Data::Installer>(manifest.Installers.at(0));
        context << Workflow::EnsureSupportForPortableInstall;
    }

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Execution::Data::PortableInstaller));
}

TEST_CASE("PortableInstallFlow_ScopeAndElevation", "[InstallFlow][workflow]")
{
    const bool fullToken = GENERATE(false, true);
    const auto scope = GENERATE(ScopeEnum::User, ScopeEnum::Unknown, ScopeEnum::Machine);
    const auto installerType = GENERATE(InstallerTypeEnum::Portable, InstallerTypeEnum::Zip, InstallerTypeEnum::Exe);
    CAPTURE(fullToken, scope, installerType);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(fullToken);
    TempDirectory machineLinks("PortableElevationMachineLinks", true);
    const auto originalMachineLinks = AppInstaller::Runtime::GetPathDetailsFor(AppInstaller::Runtime::PathName::PortableLinksMachineLocation);
    auto restoreMachineLinks = wil::scope_exit([&]()
        {
            AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksMachineLocation, originalMachineLinks);
        });
    AppInstaller::Filesystem::PathDetails machineLinksDetails;
    machineLinksDetails.Path = machineLinks.GetPath();
    machineLinksDetails.Create = false;
    AppInstaller::Runtime::TestHook_SetPathOverride(AppInstaller::Runtime::PathName::PortableLinksMachineLocation, machineLinksDetails);

    ManifestInstaller installer;
    installer.BaseInstallerType = installerType;
    if (installerType == InstallerTypeEnum::Zip)
    {
        installer.NestedInstallerType = InstallerTypeEnum::Portable;
    }

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Args.AddArg(Execution::Args::Type::InstallScope, ScopeToString(scope));
    context.Add<Execution::Data::Installer>(installer);
    context << Workflow::EnsureSupportForPortableInstall;

    INFO(output.str());
    if (fullToken && scope != ScopeEnum::Machine && installerType != InstallerTypeEnum::Exe)
    {
        REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    }
    else
    {
        REQUIRE_FALSE(context.IsTerminated());
    }
}

TEST_CASE("PortableInstallFlow_AdminContextRejectsFreshUserScopeBeforePreparation", "[InstallFlow][workflow]")
{
    const bool initialize = GENERATE(false, true);
    const bool archive = GENERATE(false, true);
    const auto scope = GENERATE(ScopeEnum::User, ScopeEnum::Unknown);
    const auto scopeSource = GENERATE("argument", "requirement", "preference");
    CAPTURE(initialize, archive, scope, scopeSource);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);
    TestUserSettings settings;
    settings.Set<Setting::InstallScopeRequirement>(ScopeEnum::Unknown);
    settings.Set<Setting::InstallScopePreference>(ScopeEnum::Machine);

    std::ostringstream output;
    TestContext context{ output, std::cin };
    if (std::string_view{ scopeSource } == "argument")
    {
        context.Args.AddArg(Execution::Args::Type::InstallScope, ScopeToString(scope));
    }
    else if (std::string_view{ scopeSource } == "requirement")
    {
        settings.Set<Setting::InstallScopeRequirement>(scope);
        settings.Set<Setting::InstallScopePreference>(scope);
    }
    else
    {
        settings.Set<Setting::InstallScopePreference>(scope);
    }

    if (initialize)
    {
        context << Workflow::InitializePortableInstaller;
    }
    else
    {
        ManifestInstaller installer;
        installer.BaseInstallerType = archive ? InstallerTypeEnum::Zip : InstallerTypeEnum::Portable;
        installer.NestedInstallerType = archive ? InstallerTypeEnum::Portable : InstallerTypeEnum::Unknown;
        context.Add<Execution::Data::Installer>(installer);
        context << Workflow::EnsureSupportForPortableInstall;
    }

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Execution::Data::PortableInstaller));
    REQUIRE_FALSE(context.Contains(Execution::Data::OperationReturnCode));
}

TEST_CASE("PortableInstallFlow_AdminContextRejectsExecutionBeforeIndexedState", "[InstallFlow][workflow]")
{
    const bool recordToIndex = GENERATE(false, true);
    CAPTURE(recordToIndex);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);
    const std::string productCode = "PortableExecutionElevationTest";
    AppInstaller::Registry::Portable::PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    AppInstaller::CLI::Portable::PortableInstaller installer(ScopeEnum::User, Architecture::X64, productCode, OperationType::Install);
    installer.RecordToIndex = recordToIndex;

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Add<Execution::Data::PortableInstaller>(std::move(installer));
    context << Workflow::PortableInstallImpl;

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Execution::Data::OperationReturnCode));
    REQUIRE_FALSE(context.Contains(Execution::Data::CorrelatedAppsAndFeaturesEntries));
}

TEST_CASE("PortableInstallFlow_NonFullContextChecksExistingRegistration", "[InstallFlow][workflow]")
{
    const auto scopeSource = GENERATE("argument", "requirement", "preference");
    const bool identifiersMatch = GENERATE(false, true);
    CAPTURE(scopeSource, identifiersMatch);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);
    TestUserSettings settings;
    settings.Set<Setting::InstallScopeRequirement>(ScopeEnum::Unknown);
    settings.Set<Setting::InstallScopePreference>(ScopeEnum::Machine);
    TempDirectory targetDirectory("PortableFreshElevation", false);

    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Portable.yaml"));
    manifest.Id = "Portable.FreshElevation";
    const auto productCode = MakeSuitablePathPart(manifest.Id + "_*DefaultSource");
    AppInstaller::Registry::Portable::PortableARPEntry arpEntry(ScopeEnum::User, Architecture::X64, productCode);
    auto cleanup = wil::scope_exit([&]() { arpEntry.Delete(); });
    arpEntry.SetValue(AppInstaller::Registry::Portable::PortableValueName::WinGetPackageIdentifier,
        identifiersMatch ? "Portable.FreshElevation"sv : "old-package"sv);
    arpEntry.SetValue(AppInstaller::Registry::Portable::PortableValueName::WinGetSourceIdentifier, "*DefaultSource"sv);

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Args.AddArg(Execution::Args::Type::InstallLocation, targetDirectory);
    if (std::string_view{ scopeSource } == "argument")
    {
        context.Args.AddArg(Execution::Args::Type::InstallScope, "user"sv);
    }
    else if (std::string_view{ scopeSource } == "requirement")
    {
        settings.Set<Setting::InstallScopeRequirement>(ScopeEnum::User);
    }
    else
    {
        settings.Set<Setting::InstallScopePreference>(ScopeEnum::User);
    }
    context.Add<Execution::Data::Installer>(manifest.Installers.at(0));
    context.Add<Execution::Data::Manifest>(std::move(manifest));

    context <<
        Workflow::EnsureSupportForPortableInstall <<
        Workflow::InitializePortableInstaller <<
        Workflow::VerifyPackageAndSourceMatch;

    INFO(output.str());
    if (!identifiersMatch)
    {
        REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_PORTABLE_PACKAGE_ALREADY_EXISTS);
        return;
    }

    REQUIRE_FALSE(context.IsTerminated());
    auto& portableInstaller = context.Get<Execution::Data::PortableInstaller>();
    REQUIRE_FALSE(portableInstaller.IsUpdate());
    REQUIRE(portableInstaller.GetScope() == ScopeEnum::User);
    REQUIRE(portableInstaller.TargetInstallLocation == targetDirectory.GetPath());
    REQUIRE(portableInstaller.WinGetPackageIdentifier == "Portable.FreshElevation");
    REQUIRE(portableInstaller.WinGetSourceIdentifier == "*DefaultSource");
}

TEST_CASE("PortableInstallFlow_UserScope", "[InstallFlow][workflow]")
{
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(false);

    TestCommon::TempDirectory tempDirectory("TestPortableInstallRoot", false);
    TestCommon::TempFile portableInstallResultPath("TestPortableInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForPortableInstallFlow(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Portable.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::InstallLocation, tempDirectory);
    context.Args.AddArg(Execution::Args::Type::InstallScope, "user"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE(std::filesystem::exists(portableInstallResultPath.GetPath()));
}

TEST_CASE("PortableInstallFlow_MachineScope", "[InstallFlow][workflow]")
{
    if (!AppInstaller::Runtime::IsRunningAsAdmin())
    {
        WARN("Test requires admin privilege. Skipped.");
        return;
    }

    TestCommon::TempDirectory tempDirectory("TestPortableInstallRoot", false);
    TestCommon::TempFile portableInstallResultPath("TestPortableInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForPortableInstallFlow(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_Portable.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::InstallLocation, tempDirectory);
    context.Args.AddArg(Execution::Args::Type::InstallScope, "machine"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());
    REQUIRE(std::filesystem::exists(portableInstallResultPath.GetPath()));
}

TEST_CASE("ShellExecuteHandlerInstallerArgs", "[InstallFlow][workflow][InstallerLogPath]")
{
    InstallerLogDirectoryOverride logDirectory{ 7 };
    TestUserSettings testSettings;
    testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::Manifest);

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Default Msi type with no args passed in, no switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Msi_NoSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context.Add<Data::InstallerPath>(TestDataFile("AppInstallerTestExeInstaller.exe"));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/passive") != std::string::npos);
        REQUIRE(installerArgs.find(context.Get<Data::LogPath>().u8string()) != std::string::npos);
        REQUIRE(installerArgs.find(manifest.Id) != std::string::npos);
        REQUIRE(installerArgs.find(manifest.Version) != std::string::npos);
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Msi type with /silent and /log and /custom and /installlocation, no switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Msi_NoSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/quiet") != std::string::npos);
        REQUIRE(installerArgs.find("/log \"MyLog.log\"") != std::string::npos);
        REQUIRE(installerArgs.find("TARGETDIR=\"MyDir\"") != std::string::npos);
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Msi type with /silent and /log and /custom and /installlocation, switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Msi_WithSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/mysilent") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mylog=\"MyLog.log\"") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mycustom") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/myinstalldir=\"MyDir\"") != std::string::npos); // Use declaration in manifest
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Default Inno type with no args passed in, no switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_NoSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context.Add<Data::InstallerPath>(TestDataFile("AppInstallerTestExeInstaller.exe"));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/SILENT") != std::string::npos);
        REQUIRE(installerArgs.find(context.Get<Data::LogPath>().u8string()) != std::string::npos);
        REQUIRE(installerArgs.find(manifest.Id) != std::string::npos);
        REQUIRE(installerArgs.find(manifest.Version) != std::string::npos);
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Inno type with /silent and /log and /custom and /installlocation, no switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_NoSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/VERYSILENT") != std::string::npos);
        REQUIRE(installerArgs.find("/LOG=\"MyLog.log\"") != std::string::npos);
        REQUIRE(installerArgs.find("/DIR=\"MyDir\"") != std::string::npos);
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Inno type with /silent and /log and /custom and /installlocation, switches specified in manifest
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/mysilent") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mylog=\"MyLog.log\"") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mycustom") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/myinstalldir=\"MyDir\"") != std::string::npos); // Use declaration in manifest
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Inno type with /silent and /log and /custom and /installlocation, switches specified in manifest and --custom argument used in cli
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Args.AddArg(Execution::Args::Type::CustomSwitches, "/MyAppendedSwitch"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/mysilent") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mylog=\"MyLog.log\"") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/mycustom") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/myinstalldir=\"MyDir\"") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("/MyAppendedSwitch") != std::string::npos); // Use declaration from argument
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Inno type with /silent and /log and /custom and /installlocation, switches specified in manifest and whitespace-only --custom argument used in cli
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::CustomSwitches, "\t"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find("/mysilent") != std::string::npos); // Use declaration in manifest
        REQUIRE(installerArgs.find("\t") == std::string::npos); // Whitespace only Custom switches should not be appended
    }

    {
        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        // Override switch specified. The whole arg passed to installer is overridden.
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Args.AddArg(Execution::Args::Type::Silent);
        context.Args.AddArg(Execution::Args::Type::Log, "MyLog.log"sv);
        context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
        context.Args.AddArg(Execution::Args::Type::Override, "/OverrideEverything"sv);
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;
        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs == "/OverrideEverything"); // Use value specified in override switch
    }
}

TEST_CASE("ShellExecuteHandlerInstallerArgs_LogNamingStrategy", "[InstallFlow][workflow]")
{
    InstallerLogDirectoryOverride logDirectory{ 7 };

    SECTION("Manifest")
    {
        TestUserSettings testSettings;
        testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::Manifest);

        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;

        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find(manifest.Id) != std::string::npos);
        REQUIRE(installerArgs.find(manifest.Version) != std::string::npos);

        REQUIRE(context.Contains(Data::LogPath));
        auto logPath = context.Get<Data::LogPath>();
        REQUIRE(logPath.filename().u8string().find(manifest.Id) != std::string::npos);
    }

    SECTION("Timestamp")
    {
        TestUserSettings testSettings;
        testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::Timestamp);

        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;

        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find(manifest.Id) == std::string::npos);
        REQUIRE(installerArgs.find(manifest.Version) == std::string::npos);

        REQUIRE(context.Contains(Data::LogPath));
        auto logPath = context.Get<Data::LogPath>();
        REQUIRE(logPath.extension().u8string() == std::string{ FileLogger::DefaultExt() });
        REQUIRE(logPath.stem().u8string().find(manifest.Id) == std::string::npos);
    }

    SECTION("Guid")
    {
        TestUserSettings testSettings;
        testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::Guid);

        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;

        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find(manifest.Id) == std::string::npos);

        REQUIRE(context.Contains(Data::LogPath));
        auto logPath = context.Get<Data::LogPath>();
        REQUIRE(logPath.extension().u8string() == std::string{ FileLogger::DefaultExt() });
        // A GUID string is 36 characters: xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx
        REQUIRE(logPath.stem().u8string().size() == 36);
    }

    SECTION("ShortGuid")
    {
        TestUserSettings testSettings;
        testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::ShortGuid);

        std::ostringstream installOutput;
        TestContext context{ installOutput, std::cin };
        auto previousThreadGlobals = context.SetForCurrentThread();
        auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
        context.Add<Data::Manifest>(manifest);
        context.Add<Data::Installer>(manifest.Installers.at(0));
        context << GetInstallerArgs;

        std::string installerArgs = context.Get<Data::InstallerArgs>();
        REQUIRE(installerArgs.find(manifest.Id) == std::string::npos);

        REQUIRE(context.Contains(Data::LogPath));
        auto logPath = context.Get<Data::LogPath>();
        REQUIRE(logPath.extension().u8string() == std::string{ FileLogger::DefaultExt() });
        // A short GUID is the first 8 characters of a full GUID
        REQUIRE(logPath.stem().u8string().size() == 8);
    }
}

TEST_CASE("ShellExecuteHandlerInstallerArgs_LogPathBudget", "[InstallFlow][workflow][InstallerLogPath]")
{
    TestUserSettings testSettings;
    testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy::Manifest);
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
    manifest.Id = "Microsoft.DotNet.SDK.10";
    manifest.Version = "10.0.404";
    size_t directoryLength = 95;
    bool shortened = false;
    bool timeOnly = false;
    bool shortGuid = false;
    std::wstring expectedPrefix;

    SECTION("ExactlyPreferredLength")
    {
    }
    SECTION("JustAbovePreferredLength")
    {
        directoryLength = 96;
        shortened = true;
    }
    SECTION("ExactlyPreferredCompactLength")
    {
        directoryLength = 109;
        shortened = true;
    }
    SECTION("TimeOnlyWithoutTruncation")
    {
        directoryLength = 110;
        shortened = timeOnly = true;
        expectedPrefix = L"Microsoft.DotNet.SDK.10";
    }
    SECTION("ReportedNestedSuffixes")
    {
        directoryLength = 119;
        shortened = timeOnly = true;
        expectedPrefix = L"Microsoft.DotNet.SD";
    }
    SECTION("LongVersion")
    {
        manifest.Version = std::string(200, '1');
        shortened = true;
    }
    SECTION("UnicodePackageId")
    {
        std::string id = "Publisher.";
        for (size_t i = 0; i < 30; ++i)
        {
            id += "\xF0\x9F\x98\x80";
        }
        manifest.Id = id + ".SDK";
        directoryLength = 119;
        shortened = timeOnly = true;
        expectedPrefix = L"Publisher.\U0001F600\U0001F600\U0001F600\U0001F600";
    }
    SECTION("LongPackageIdentity")
    {
        manifest.Id = std::string(200, 'a') + ".SDK";
        directoryLength = 119;
        shortened = timeOnly = true;
        expectedPrefix = std::wstring(19, L'a');
    }
    SECTION("NormalizedPackageIdPrefix")
    {
        manifest.Id = "Publisher.e\xCC\x81.SDK";
        directoryLength = 127;
        shortened = timeOnly = true;
        expectedPrefix = L"Publisher.\u00E9";
    }
    SECTION("CombiningCharacterBoundary")
    {
        // Unlike e + acute, x + acute remains two code units after normalization.
        manifest.Id = "Publisher.x\xCC\x81.SDK";
        directoryLength = 127;
        shortened = timeOnly = true;
        expectedPrefix = L"Publisher.";
    }
    SECTION("OneCharacterPrefix")
    {
        directoryLength = 137;
        shortened = timeOnly = true;
        expectedPrefix = L"M";
    }
    SECTION("NoRoomForFirstGrapheme")
    {
        manifest.Id = "\xF0\x9F\x98\x80.SDK";
        directoryLength = 137;
        shortGuid = true;
    }

    InstallerLogDirectoryOverride logDirectory{ directoryLength };
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.SetFlags(ContextFlag::InstallerExecutionUseUpdate);
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(manifest.Installers.at(0));
    context << GetInstallerArgs;

    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(installOutput.str().empty());
    REQUIRE(context.Contains(Data::LogPath));
    const auto& path = context.Get<Data::LogPath>();
    INFO(path.u8string());
    REQUIRE(path.native().size() <= 150);
    REQUIRE(path.extension() == L".log");
    REQUIRE(MakeSuitablePathPart(path.filename().u8string()) == path.filename().u8string());
    const auto stem = path.stem().u8string();
    REQUIRE(ConvertToUTF16(ConvertToUTF8(path.native())) == path.native());
    if (shortGuid)
    {
        REQUIRE(stem.size() == 8);
        REQUIRE(stem.find('-') == std::string::npos);
    }
    else if (shortened)
    {
        const auto timestampStart = stem.rfind('-');
        REQUIRE(timestampStart != std::string::npos);
        const auto timestamp = stem.substr(timestampStart + 1);
        REQUIRE(timestamp.size() == (timeOnly ? 6u : 12u));
        REQUIRE(std::all_of(timestamp.begin(), timestamp.end(), [](char c) { return c >= '0' && c <= '9'; }));
        REQUIRE(stem.find(manifest.Version) == std::string::npos);
        if (timeOnly)
        {
            REQUIRE(stem.substr(0, timestampStart) == ConvertToUTF8(expectedPrefix));
            REQUIRE(path.native().size() == directoryLength + 1 + expectedPrefix.size() + 11);
        }
        else
        {
            REQUIRE(stem.substr(0, timestampStart) == GetPathPart(manifest, '.', PathPartVersionStrategy::NeverIncludeVersion).u8string());
        }
    }
    else
    {
        REQUIRE(path.native().size() == 150);
        REQUIRE(stem.find(manifest.Id + '.' + manifest.Version) == 0);
    }
    const auto& args = context.Get<Data::InstallerArgs>();
    REQUIRE(args.find("/mylog=\"" + path.u8string() + '"') != std::string::npos);
    REQUIRE(args.find("/mycustom") != std::string::npos);
    for (const auto& suffix : {
        L"_013_Microsoft.NET.Sdk.Android.Manifest_6.0.100.31.0.101_preview.9.16_x64.msi",
        L"_018_{106C9C71-2390-4214-9E7E-7BA47FFB1FAB}_010_dotnet_sdk_internal_10.0.401_servicing.26423.113_win_x64.msi" })
    {
        auto derivedPath = path.parent_path() / (path.stem().native() + suffix + path.extension().native());
        REQUIRE(derivedPath.native().size() < MAX_PATH);
    }
}

TEST_CASE("ShellExecuteHandlerInstallerArgs_LogPathFallback", "[InstallFlow][workflow][InstallerLogPath]")
{
    const auto strategy = GENERATE(LogNameStrategy::Manifest, LogNameStrategy::Timestamp, LogNameStrategy::Guid, LogNameStrategy::ShortGuid);
    const size_t directoryLength = GENERATE(137, 138, 246, 247, 300);
    CAPTURE(strategy, directoryLength);
    InstallerLogDirectoryOverride logDirectory{ directoryLength };
    TestUserSettings testSettings;
    testSettings.Set<Setting::LoggingFileNameStrategy>(LogNameStrategy{ strategy });
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
    manifest.Installers.at(0).Switches[InstallerSwitchType::Log] = "/before /myLog=\"<LOGPATH>\" /after";
    manifest.Installers.at(0).Switches[InstallerSwitchType::Custom] = "/myCustom /log=\"<LOGPATH>\"";
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(manifest.Installers.at(0));
    context.Args.AddArg(Execution::Args::Type::InstallLocation, "MyDir"sv);
    context.Override({ ShellExecuteInstallImpl, [](TestContext& context)
        {
            REQUIRE(context.Get<Data::InstallerArgs>().find("/myCustom") != std::string::npos);
            context.Add<Data::OperationReturnCode>(0);
        } });
    context << GetInstallerArgs << ShellExecuteInstallImpl;

    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(context.Get<Data::OperationReturnCode>() == 0);
    const auto& args = context.Get<Data::InstallerArgs>();
    REQUIRE(args.find("<LOGPATH>") == std::string::npos);
    REQUIRE(args.find("/mysilentwithprogress") != std::string::npos);
    REQUIRE(args.find("/myCustom") != std::string::npos);
    REQUIRE(args.find("/myinstalldir=\"MyDir\"") != std::string::npos);
    REQUIRE(context.Contains(Data::LogPath));
    const auto& path = context.Get<Data::LogPath>();
    const size_t stemLength = strategy == LogNameStrategy::Guid ? 36 : (strategy == LogNameStrategy::Timestamp ? 17 : 8);
    const size_t configuredLength = directoryLength + 1 + stemLength + 4;
    REQUIRE(path.native().size() == (configuredLength < MAX_PATH ? configuredLength : directoryLength + 1 + 12));
    REQUIRE(args.find("/before /myLog=\"" + path.u8string() + "\" /after") != std::string::npos);
    REQUIRE(args.find("/myCustom /log=\"" + path.u8string() + '"') != std::string::npos);
    REQUIRE(installOutput.str().empty());
}

TEST_CASE("ShellExecuteHandlerInstallerArgs_LogPathBypass", "[InstallFlow][workflow][InstallerLogPath]")
{
    InstallerLogDirectoryOverride logDirectory{ 300 };
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    auto manifest = YamlParser::CreateFromPath(TestDataFile("InstallerArgTest_Inno_WithSwitches.yaml"));
    auto installer = manifest.Installers.at(0);
    const std::string explicitPath = "C:\\" + std::string(270, 'a') + ".log";
    bool hasExplicitPath = false;
    bool overridden = false;
    SECTION("ExplicitLog")
    {
        context.Args.AddArg(Execution::Args::Type::Log, explicitPath);
        hasExplicitPath = true;
    }
    SECTION("Override")
    {
        context.Args.AddArg(Execution::Args::Type::Override, "/override"sv);
        overridden = true;
    }
    SECTION("NoLogToken")
    {
        installer.Switches[InstallerSwitchType::Log] = "/fixedLog";
    }
    context.Add<Data::Manifest>(manifest);
    context.Add<Data::Installer>(installer);
    context << GetInstallerArgs;

    REQUIRE_FALSE(context.IsTerminated());
    REQUIRE(context.Contains(Data::LogPath) == hasExplicitPath);
    const auto& args = context.Get<Data::InstallerArgs>();
    if (hasExplicitPath)
    {
        REQUIRE(context.Get<Data::LogPath>().u8string() == explicitPath);
        REQUIRE(args.find("/mylog=\"" + explicitPath + '"') != std::string::npos);
    }
    else if (overridden)
    {
        REQUIRE(args == "/override");
    }
    else
    {
        REQUIRE(args.find("/fixedLog") != std::string::npos);
    }
    REQUIRE(installOutput.str().empty());
}

TEST_CASE("InstallFlow_SearchAndInstall", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnOne }), true);
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestQuery_ReturnOne.Query);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("InstallFlow_SearchFoundNoApp", "[InstallFlow][workflow]")
{
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForOpenSource(context, CreateTestSource({}), true);
    context.Args.AddArg(Execution::Args::Type::Query, "TestQueryReturnZero"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify proper message is printed
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::NoPackageFound).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_SearchFoundMultipleApp", "[InstallFlow][workflow]")
{
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnTwo }), true);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestQuery_ReturnTwo.Query);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify proper message is printed
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::MultiplePackagesFound).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_LicenseAgreement", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_LicenseAgreement.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::AcceptPackageAgreements);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify agreements are shown
    REQUIRE(installOutput.str().find("Agreement with text") != std::string::npos);
    REQUIRE(installOutput.str().find("This is the text of the agreement.") != std::string::npos);
    REQUIRE(installOutput.str().find("Agreement with URL") != std::string::npos);
    REQUIRE(installOutput.str().find("https://TestAgreementUrl") != std::string::npos);

    // Verify Installer is called.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
}

TEST_CASE("InstallFlow_LicenseAgreement_Prompt", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    // Accept the agreements by saying "Yes" at the prompt
    std::istringstream installInput{ "y" };

    std::ostringstream installOutput;
    TestContext context{ installOutput, installInput };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_LicenseAgreement.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify prompt was shown
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::PackageAgreementsPrompt).get()) != std::string::npos);

    // Verify agreements are shown
    REQUIRE(installOutput.str().find("Agreement with text") != std::string::npos);
    REQUIRE(installOutput.str().find("This is the text of the agreement.") != std::string::npos);
    REQUIRE(installOutput.str().find("Agreement with URL") != std::string::npos);
    REQUIRE(installOutput.str().find("https://TestAgreementUrl") != std::string::npos);

    // Verify Installer is called.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
}

TEST_CASE("InstallFlow_LicenseAgreement_NotAccepted", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    // Say "No" at the agreements prompt
    std::istringstream installInput{ "n" };

    std::ostringstream installOutput;
    TestContext context{ installOutput, installInput };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_LicenseAgreement.yaml").GetPath().u8string());

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify agreements are shown
    REQUIRE(installOutput.str().find("Agreement with text") != std::string::npos);
    REQUIRE(installOutput.str().find("This is the text of the agreement.") != std::string::npos);
    REQUIRE(installOutput.str().find("Agreement with URL") != std::string::npos);
    REQUIRE(installOutput.str().find("https://TestAgreementUrl") != std::string::npos);

    // Verify installation failed
    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_PACKAGE_AGREEMENTS_NOT_ACCEPTED);
    REQUIRE_FALSE(std::filesystem::exists(installResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::PackageAgreementsNotAgreedTo).get()) != std::string::npos);
}

TEST_CASE("InstallFlowMultiLocale_RequirementNotSatisfied", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("Manifest-Good-MultiLocale.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::Locale, "en-US"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NO_APPLICABLE_INSTALLER);

    // Verify Installer was not called
    REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
}

TEST_CASE("InstallFlowMultiLocale_RequirementSatisfied", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("Manifest-Good-MultiLocale.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::Locale, "fr-FR"sv);

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/fr-FR") != std::string::npos);
}

TEST_CASE("InstallFlowMultiLocale_PreferenceNoBetterLocale", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("Manifest-Good-MultiLocale.yaml").GetPath().u8string());

    TestUserSettings settings;
    settings.Set<AppInstaller::Settings::Setting::InstallLocalePreference>({ "zh-CN" });

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/unknown") != std::string::npos);
}

TEST_CASE("InstallFlowMultiLocale_PreferenceWithBetterLocale", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("Manifest-Good-MultiLocale.yaml").GetPath().u8string());

    TestUserSettings settings;
    settings.Set<AppInstaller::Settings::Setting::InstallLocalePreference>({ "en-US" });

    InstallCommand install({});
    install.Execute(context);
    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/en-GB") != std::string::npos);
}

TEST_CASE("InstallFlow_InstallMultiple", "[InstallFlow][workflow][MultiQuery]")
{
    TestCommon::TempFile exeInstallResultPath("TestExeInstalled.txt");
    TestCommon::TempFile msixInstallResultPath("TestMsixInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForMSIX(context);
    OverrideForShellExecute(context);
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestInstaller_Exe, TSR::TestInstaller_Msix }), true);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);

    InstallCommand installCommand({});
    installCommand.Execute(context);
    INFO(installOutput.str());

    // Verify all packages were installed
    REQUIRE(std::filesystem::exists(exeInstallResultPath.GetPath()));
    REQUIRE(std::filesystem::exists(msixInstallResultPath.GetPath()));
}

TEST_CASE("InstallFlow_InstallMultiple_SearchFailed", "[InstallFlow][workflow][MultiQuery]")
{
    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestInstaller_Exe }), true);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);

    InstallCommand installCommand({});
    installCommand.Execute(context);
    INFO(installOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NOT_ALL_QUERIES_FOUND_SINGLE);
}

TEST_CASE("InstallFlow_InstallMultiple_IgnoreUnavailable", "[InstallFlow][workflow][MultiQuery]")
{
    TestCommon::TempFile exeInstallResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestInstaller_Exe }), true);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);
    context.Args.AddArg(Execution::Args::Type::IgnoreUnavailable);

    InstallCommand installCommand({});
    installCommand.Execute(context);
    INFO(installOutput.str());

    // Verify the available package was installed despite the missing one,
    // and the unavailable package was reported as not found.
    REQUIRE(std::filesystem::exists(exeInstallResultPath.GetPath()));
    REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::MultiQueryPackageNotFound(LocIndString{ TSR::TestInstaller_Msix.Query })).get()) != std::string::npos);
}

TEST_CASE("InstallFlow_InstallAcquiresLock", "[InstallFlow][workflow]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnOne }), true);
    OverrideForShellExecute(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestQuery_ReturnOne.Query);

    wil::unique_event enteredShellExecute;
    enteredShellExecute.create();
    wil::unique_event canLeaveShellExecute;
    canLeaveShellExecute.create();
    AppInstaller::ProgressCallback progress;

    context.Override({ ShellExecuteInstallImpl, [&](TestContext& context)
        {
            enteredShellExecute.SetEvent();
            canLeaveShellExecute.wait(500);
            ShellExecuteInstallImpl(context);
        }});

    {
        std::thread otherThread([&]() {
            InstallCommand install({});
            install.Execute(context);
            });

        REQUIRE(enteredShellExecute.wait(5000));

        AppInstaller::Synchronization::CrossProcessInstallLock mainThreadLock;
        REQUIRE(!mainThreadLock.TryAcquireNoWait());

        canLeaveShellExecute.SetEvent();
        otherThread.join();
    }

    INFO(installOutput.str());

    // Verify Installer is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(installResultPath.GetPath()));
    std::ifstream installResultFile(installResultPath.GetPath());
    REQUIRE(installResultFile.is_open());
    std::string installResultStr;
    std::getline(installResultFile, installResultStr);
    REQUIRE(installResultStr.find("/custom") != std::string::npos);
    REQUIRE(installResultStr.find("/silentwithprogress") != std::string::npos);
}

TEST_CASE("InstallFlow_InstallWithReboot", "[InstallFlow][workflow][reboot]")
{
    TestCommon::TempFile installResultPath("TestExeInstalled.txt");
    TestCommon::TestUserSettings testSettings;

    std::ostringstream installOutput;
    TestContext context{ installOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForShellExecute(context);

    context.Args.AddArg(Execution::Args::Type::Manifest, TestDataFile("InstallFlowTest_ExpectedReturnCodes.yaml").GetPath().u8string());
    context.Args.AddArg(Execution::Args::Type::AllowReboot);

    context.Override({ ShellExecuteInstallImpl, [&](TestContext& context)
    {
        // APPINSTALLER_CLI_ERROR_INSTALL_REBOOT_REQUIRED_TO_INSTALL (should be treated as an installer error)
        context.Add<Data::OperationReturnCode>(10);
    } });

    SECTION("Reboot success")
    {
        TestHook::SetInitiateRebootResult_Override initiateRebootResultOverride(true);

        InstallCommand install({});
        install.Execute(context);
        INFO(installOutput.str());

        REQUIRE(context.IsTerminated());
        REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
        REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::InitiatingReboot).get()) != std::string::npos);
        REQUIRE_FALSE(installOutput.str().find(Resource::LocString(Resource::String::FailedToInitiateReboot).get()) != std::string::npos);
    }
    SECTION("Reboot failed")
    {
        TestHook::SetInitiateRebootResult_Override initiateRebootResultOverride(false);

        InstallCommand install({});
        install.Execute(context);
        INFO(installOutput.str());

        REQUIRE(context.IsTerminated());
        REQUIRE(!std::filesystem::exists(installResultPath.GetPath()));
        REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::InitiatingReboot).get()) != std::string::npos);
        REQUIRE(installOutput.str().find(Resource::LocString(Resource::String::FailedToInitiateReboot).get()) != std::string::npos);
    }
}
