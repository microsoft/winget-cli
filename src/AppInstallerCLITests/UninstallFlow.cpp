// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestHooks.h"
#include "WorkflowCommon.h"
#include <Commands/UninstallCommand.h>
#include <winget/ManifestYamlParser.h>
#include <Workflows/FontFlow.h>
#include <Workflows/PortableFlow.h>
#include <Workflows/ShellExecuteInstallerHandler.h>
#include <Workflows/UninstallFlow.h>

using namespace TestCommon;
using namespace AppInstaller::CLI;
using namespace AppInstaller::CLI::Workflow;

void OverrideForPortableUninstall(TestContext& context)
{
    context.Override({ GetUninstallInfo, [](TestContext&)
    {
    } });

    context.Override({ PortableUninstallImpl, [](TestContext& context)
    {
        std::filesystem::path temp = std::filesystem::temp_directory_path();
        temp /= "TestPortableUninstalled.txt";
        std::ofstream file(temp, std::ofstream::out);
        file.close();

        context.Add<Execution::Data::OperationReturnCode>(0);
    } });
}

void OverrideForExeUninstall(TestContext& context)
{
    context.Override({ ShellExecuteUninstallImpl, [](TestContext& context)
    {
            // Write out the uninstall command
            std::filesystem::path temp = std::filesystem::temp_directory_path();
            temp /= "TestExeUninstalled.txt";
            std::ofstream file(temp, std::ofstream::out);
            file << context.Get<Execution::Data::UninstallString>();
            file.close();

            context.Add<Execution::Data::OperationReturnCode>(0);
        } });
}

void OverrideForMSIXUninstall(TestContext& context)
{
    context.Override({ MsixUninstall, [](TestContext& context)
    {
            // Write out the package full name
            std::filesystem::path temp = std::filesystem::temp_directory_path();
            temp /= "TestMsixUninstalled.txt";
            std::ofstream file(temp, std::ofstream::out);
            for (const auto& packageFamilyName : context.Get<Execution::Data::PackageFamilyNames>())
            {
                file << packageFamilyName << std::endl;
            }

            file.close();
        } });
}

TEST_CASE("UninstallFlow_UninstallPortable", "[UninstallFlow][workflow]")
{
    TestCommon::TempFile uninstallResultPath("TestPortableUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Portable }));
    OverrideForPortableUninstall(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestInstaller_Portable.Query);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());
    REQUIRE(std::filesystem::exists(uninstallResultPath.GetPath()));
}

TEST_CASE("UninstallFlow_UninstallExe", "[UninstallFlow][workflow]")
{
    TestCommon::TempFile uninstallResultPath("TestExeUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Exe }));
    OverrideForExeUninstall(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::Silent);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify Uninstaller is called and parameters are passed in.
    REQUIRE(std::filesystem::exists(uninstallResultPath.GetPath()));
    std::ifstream uninstallResultFile(uninstallResultPath.GetPath());
    REQUIRE(uninstallResultFile.is_open());
    std::string uninstallResultStr;
    std::getline(uninstallResultFile, uninstallResultStr);
    REQUIRE(uninstallResultStr.find("uninstall.exe") != std::string::npos);
    REQUIRE(uninstallResultStr.find("/silence") != std::string::npos);
}

TEST_CASE("UninstallFlow_UninstallMsix", "[UninstallFlow][workflow]")
{
    TestCommon::TempFile uninstallResultPath("TestMsixUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Msix }));
    OverrideForMSIXUninstall(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestInstaller_Msix.Query);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify Uninstaller is called with the package full name.
    REQUIRE(std::filesystem::exists(uninstallResultPath.GetPath()));
    std::ifstream uninstallResultFile(uninstallResultPath.GetPath());
    REQUIRE(uninstallResultFile.is_open());
    std::string uninstallResultStr;
    std::getline(uninstallResultFile, uninstallResultStr);
    REQUIRE(uninstallResultStr.find("20477fca-282d-49fb-b03e-371dca074f0f_8wekyb3d8bbwe") != std::string::npos);
}

TEST_CASE("UninstallFlow_UninstallMSStore", "[UninstallFlow][workflow]")
{
    TestCommon::TempFile uninstallResultPath("TestMsixUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_MSStore }));
    OverrideForMSIXUninstall(context);
    context.Args.AddArg(Execution::Args::Type::Query, TSR::TestInstaller_MSStore.Query);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify Uninstaller is called with the package full name
    REQUIRE(std::filesystem::exists(uninstallResultPath.GetPath()));
    std::ifstream uninstallResultFile(uninstallResultPath.GetPath());
    REQUIRE(uninstallResultFile.is_open());
    std::string uninstallResultStr;
    std::getline(uninstallResultFile, uninstallResultStr);
    REQUIRE(uninstallResultStr.find("microsoft.skypeapp_kzf8qxf38zg5c") != std::string::npos);
}

TEST_CASE("UninstallFlow_UninstallMsixMissingRegisteredPackage", "[UninstallFlow][workflow]")
{
    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    context.Add<Execution::Data::PackageFamilyNames>(
        std::vector<AppInstaller::Utility::LocIndString>{
            AppInstaller::Utility::LocIndString{ std::string_view{ "AppInstallerCliTest.MissingPackage_8wekyb3d8bbwe" } } });

    MsixUninstall(context);
    INFO(uninstallOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NO_APPLICATIONS_FOUND);
    REQUIRE(uninstallOutput.str().find(Resource::LocString(Resource::String::NoInstalledPackageFound).get()) != std::string::npos);
    REQUIRE(uninstallOutput.str().find(Resource::LocString(Resource::String::UninstallFlowUninstallSuccess).get()) == std::string::npos);
}

TEST_CASE("UninstallFlow_UninstallExeNotFound", "[UninstallFlow][workflow]")
{
    TestCommon::TempFile uninstallResultPath("TestExeUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({}));
    context.Args.AddArg(Execution::Args::Type::Query, "AppInstallerCliTest.MissingApp"sv);
    context.Args.AddArg(Execution::Args::Type::Silent);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify Uninstaller is not called.
    REQUIRE(!std::filesystem::exists(uninstallResultPath.GetPath()));
    REQUIRE(uninstallOutput.str().find(Resource::LocString(Resource::String::NoInstalledPackageFound).get()) != std::string::npos);
    REQUIRE(context.GetTerminationHR() == APPINSTALLER_CLI_ERROR_NO_APPLICATIONS_FOUND);
}

TEST_CASE("UninstallFlow_UninstallMultiple", "[UninstallFlow][workflow][MultiQuery]")
{
    TestCommon::TempFile exeUninstallResultPath("TestExeUninstalled.txt");
    TestCommon::TempFile msixUninstallResultPath("TestMsixUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Exe, TSR::TestInstaller_Msix }));
    OverrideForExeUninstall(context);
    OverrideForMSIXUninstall(context);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify Uninstallers are called
    REQUIRE(std::filesystem::exists(exeUninstallResultPath.GetPath()));
    REQUIRE(std::filesystem::exists(msixUninstallResultPath.GetPath()));
}

TEST_CASE("UninstallFlow_UninstallMultiple_NotAllInstalled", "[UninstallFlow][workflow][MultiQuery]")
{
    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Exe }));
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_NOT_ALL_QUERIES_FOUND_SINGLE);
}

TEST_CASE("UninstallFlow_UninstallMultiple_IgnoreUnavailable", "[UninstallFlow][workflow][MultiQuery]")
{
    TestCommon::TempFile exeUninstallResultPath("TestExeUninstalled.txt");

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Exe }));
    OverrideForExeUninstall(context);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Exe.Query);
    context.Args.AddArg(Execution::Args::Type::MultiQuery, TSR::TestInstaller_Msix.Query);
    context.Args.AddArg(Execution::Args::Type::IgnoreUnavailable);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    // Verify the available package was uninstalled despite the missing one,
    // and the unavailable package was reported as not found.
    REQUIRE(!context.IsTerminated());
    REQUIRE(std::filesystem::exists(exeUninstallResultPath.GetPath()));
    REQUIRE(uninstallOutput.str().find(Resource::LocString(Resource::String::MultiQueryPackageNotFound(AppInstaller::Utility::LocIndString{ TSR::TestInstaller_Msix.Query })).get()) != std::string::npos);
}

TEST_CASE("UninstallFlow_AdminContextWithUserScopeInstall", "[UninstallFlow][workflow]")
{
    const auto installedType = GENERATE("Burn", "Msi", "Wix", "Portable", "Font");
    CAPTURE(installedType);

    // Simulate running with an elevated (non-default full) token.
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);

    std::ostringstream uninstallOutput;
    TestContext context{ uninstallOutput, std::cin };
    auto previousThreadGlobals = context.SetForCurrentThread();

    // Create a test source with a package installed at user scope.
    auto testSource = CreateTestSource({
        TestSourceResult(
            "AppInstallerCliTest.TestBurnInstallerUserScope"sv,
            [installedType](std::vector<AppInstaller::Repository::ResultMatch>& matches, std::weak_ptr<const AppInstaller::Repository::ISource> source) {
                auto manifest = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Exe.yaml"));
                matches.emplace_back(
                    AppInstaller::Repository::ResultMatch(
                        TestCompositePackage::Make(
                            manifest,
                            TestCompositePackage::MetadataMap
                            {
                                { AppInstaller::Repository::PackageVersionMetadata::InstalledType, installedType },
                                { AppInstaller::Repository::PackageVersionMetadata::InstalledScope, "User" },
                            },
                            std::vector<AppInstaller::Manifest::Manifest>{ manifest },
                            source
                        ),
                        AppInstaller::Repository::PackageMatchFilter(AppInstaller::Repository::PackageMatchField::Id, AppInstaller::Repository::MatchType::Exact, "AppInstallerCliTest.TestBurnInstallerUserScope")));
            })
    });

    OverrideForCompositeInstalledSource(context, testSource);
    context.Args.AddArg(Execution::Args::Type::Query, "AppInstallerCliTest.TestBurnInstallerUserScope"sv);

    UninstallCommand uninstall({});
    uninstall.Execute(context);
    INFO(uninstallOutput.str());

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
}

TEST_CASE("FontUninstallFlow_AdminContextRejectsUserScopeOverrides", "[UninstallFlow][workflow]")
{
    using namespace AppInstaller::Repository;

    const bool prepare = GENERATE(false, true);
    const auto scopeSource = GENERATE("installed", "user-argument", "machine-argument");
    CAPTURE(prepare, scopeSource);
    TestHook::SetIsRunningWithNonDefaultFullToken_Override tokenOverride(true);

    std::ostringstream output;
    TestContext context{ output, std::cin };
    context.Add<Execution::Data::InstalledPackageVersion>(TestPackageVersion::Make(
        AppInstaller::Manifest::Manifest{},
        TestPackageVersion::MetadataMap{
            { PackageVersionMetadata::InstalledType, "Font" },
            { PackageVersionMetadata::InstalledScope, !prepare && std::string_view{ scopeSource } == "user-argument" ? "Machine" : "User" },
        }));
    if (std::string_view{ scopeSource } != "installed")
    {
        context.Args.AddArg(Execution::Args::Type::InstallScope, std::string_view{ scopeSource } == "machine-argument" ? "machine"sv : "user"sv);
    }

    if (prepare)
    {
        context << GetUninstallInfo;
    }
    else
    {
        context << FontUninstallImpl;
    }

    REQUIRE_TERMINATED_WITH(context, APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
    REQUIRE_FALSE(context.Contains(Execution::Data::OperationReturnCode));
}
