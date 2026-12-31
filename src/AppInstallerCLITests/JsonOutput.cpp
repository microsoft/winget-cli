// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "WorkflowCommon.h"
#include "TestHooks.h"
#include <Commands/FeaturesCommand.h>
#include <Commands/ListCommand.h>
#include <Commands/SearchCommand.h>
#include <Commands/ShowCommand.h>
#include <Commands/SourceCommand.h>
#include <Commands/UpgradeCommand.h>
#include <Workflows/SourceFlow.h>
#include <Workflows/WorkflowBase.h>
#include <Commands/InstallCommand.h>
#include <AppInstallerDateTime.h>
#include <winget/ManifestYamlParser.h>
#include <json/json.h>

using namespace TestCommon;
using namespace AppInstaller::CLI;
using namespace AppInstaller::CLI::Execution;

namespace
{
    Json::Value RunJsonCommand(Command& command, TestContext& context, const std::ostringstream& output,
        std::vector<std::string> arguments, HRESULT expected = S_OK)
    {
        auto previousThreadGlobals = context.SetForCurrentThread();
        arguments.emplace_back(GENERATE("--json", "-j"));
        Invocation invocation{ std::move(arguments) };
        command.ParseArguments(invocation, context.Args);
        context.UpdateForArgs();
        context.SetExecutingCommand(&command);
        command.ValidateArguments(context.Args);
        command.Execute(context);
        context.Reporter.CompleteJsonOutput(command.FullName(), context.GetTerminationHR());

        INFO(output.str());
        REQUIRE(context.GetTerminationHR() == expected);
        std::istringstream input{ output.str() };
        Json::CharReaderBuilder reader;
        reader["failIfExtra"] = true;
        reader["allowComments"] = false;
        Json::Value result;
        std::string errors;
        REQUIRE(Json::parseFromStream(reader, input, &result, &errors));
        REQUIRE(result["schemaVersion"].asString() == "1.31");
        REQUIRE(result["$schema"].asString() == "urn:winget:cli-output:1.31");
        REQUIRE(result["command"].asString() == (command.FullName() == "source:list" ? "source list" : command.Name()));
        REQUIRE(result["arguments"]["json"].isArray());
        REQUIRE(result["arguments"]["json"].empty());
        REQUIRE(result["warnings"].isArray());
        REQUIRE(result.isMember("error"));
        if (FAILED(expected))
        {
            REQUIRE(result["error"]["hresult"].asInt() == expected);
        }
        else
        {
            REQUIRE(result["error"].isNull());
        }

        auto& data = result["result"];
        if (context.Args.Contains(Args::Type::ListVersions))
        {
            return data["versions"];
        }
        if (command.Name() == "show")
        {
            return data["package"];
        }
        if (command.Name() == "features")
        {
            return data["features"];
        }
        if (command.FullName() == "source:list")
        {
            return data["sources"];
        }
        REQUIRE(data["truncated"].isBool());
        return data["packages"];
    }
}

TEST_CASE("JsonOutput_ParseError", "[JsonOutput][command]")
{
    SearchCommand command({});
    Args args;
    const auto flag = GENERATE("--json", "-j");
    SECTION("The flag can follow an invalid argument")
    {
        Invocation invocation{ std::vector<std::string>{ "--bogus", flag } };
        REQUIRE_THROWS_AS(command.ParseArguments(invocation, args), CommandException);
        REQUIRE(args.Contains(Args::Type::JsonOutput));
    }
    SECTION("A value or positional argument does not select JSON")
    {
        Invocation invocation{ std::vector<std::string>{ "--bogus", GENERATE("--query", "--"), flag } };
        REQUIRE_THROWS_AS(command.ParseArguments(invocation, args), CommandException);
        REQUIRE_FALSE(args.Contains(Args::Type::JsonOutput));
    }
}

TEST_CASE("JsonOutput_Search", "[JsonOutput][workflow]")
{
    TestHook::SetConsoleWidth_Override width{ std::optional<size_t>{ 20 } };
    std::ostringstream output;
    TestContext context{ output, std::cin };
    SearchCommand search({});
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnOne }));

    SECTION("Single source and narrow terminal")
    {
        auto result = RunJsonCommand(search, context, output, { TSR::TestQuery_ReturnOne.Query });
        REQUIRE(result.isArray());
        REQUIRE(result.size() == 1);
        REQUIRE(result[0]["Id"].asString() == "AppInstallerCliTest.TestExeInstaller");
        REQUIRE(result[0]["Name"].asString() == "AppInstaller Test Exe Installer");
        REQUIRE(result[0]["MatchField"].asString() == "Id");
        REQUIRE(result[0]["MatchValue"].asString() == "TestQueryReturnOne");
        REQUIRE_FALSE(result[0].isMember("Match"));
        REQUIRE(result[0]["Source"].asString() == "TestSource");
        REQUIRE(result[0]["Version"].asString() == "1.0.0.0");
    }
    SECTION("No matches preserve the command exit code")
    {
        auto result = RunJsonCommand(search, context, output, { "missing" }, APPINSTALLER_CLI_ERROR_NO_APPLICATIONS_FOUND);
        REQUIRE(result.isArray());
        REQUIRE(result.empty());
    }
    SECTION("Versions")
    {
        auto result = RunJsonCommand(search, context, output, { TSR::TestQuery_ReturnOne.Query, "--versions" });
        REQUIRE(result.size() == 1);
        REQUIRE(result[0]["Id"].asString() == "AppInstallerCliTest.TestExeInstaller");
        REQUIRE(result[0]["Version"].asString() == "1.0.0.0");
        REQUIRE_FALSE(result[0].isMember("Channel"));
    }
}

TEST_CASE("JsonOutput_SortedSearch", "[JsonOutput][workflow]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    SearchCommand search({});
    OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnTwo }));
    auto result = RunJsonCommand(search, context, output, { TSR::TestQuery_ReturnTwo.Query, "--sort", "id", "--descending" });
    REQUIRE(result.size() == 2);
    REQUIRE(result[0]["Id"].asString() > result[1]["Id"].asString());
}

TEST_CASE("JsonOutput_InstalledPackages", "[JsonOutput][workflow]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    OverrideForCompositeInstalledSource(context, CreateTestSource({ TSR::TestInstaller_Exe }));
    Json::Value result;
    SECTION("Installed packages")
    {
        ListCommand list({});
        result = RunJsonCommand(list, context, output, { "--details" });
        REQUIRE(result[0]["InstalledType"].asString() == "Exe");
        REQUIRE_FALSE(result[0].isMember("LocalId"));
        REQUIRE_FALSE(result[0].isMember("InstalledArchitecture"));
    }
    SECTION("Available upgrades")
    {
        UpgradeCommand upgrade({});
        result = RunJsonCommand(upgrade, context, output, {});
        REQUIRE(result[0]["BlockedByPin"].isBool());
        REQUIRE_FALSE(result[0]["BlockedByPin"].asBool());
    }
    REQUIRE(result.isArray());
    REQUIRE(result.size() == 1);
    REQUIRE(result[0]["Id"].asString() == "AppInstallerCliTest.TestExeInstaller");
    REQUIRE(result[0]["InstalledVersion"].asString() == "1.0.0.0");
    REQUIRE(result[0]["IsUpdateAvailable"].asBool());
    REQUIRE(result[0]["AvailableVersion"].asString() == "3.0.0.0");
    REQUIRE_FALSE(result[0].isMember("Source"));
    REQUIRE(result[0]["InstalledSource"].asString() == "TestSource");
    REQUIRE(result[0]["UpgradeSource"].asString() == "TestSource");
    const auto& available = result[0]["AvailablePackages"];
    REQUIRE(available.size() == 1);
    REQUIRE(available[0]["Id"] == result[0]["Id"]);
    REQUIRE(available[0]["Source"].asString() == "TestSource");
    const auto& versions = available[0]["Versions"];
    REQUIRE(versions.size() == 3);
    REQUIRE(versions[0]["Version"] == result[0]["AvailableVersion"]);
    REQUIRE_FALSE(versions[0].isMember("Channel"));
}

TEST_CASE("JsonOutput_PackageSources", "[JsonOutput][workflow]")
{
    using namespace AppInstaller::Repository;
    auto original = std::make_shared<TestSource>();
    original->Details.Name = "Original";
    original->Details.Identifier = "OriginalId";
    const bool tracked = GENERATE(true, false);
    original->Details.Origin = tracked ? SourceOrigin::User : SourceOrigin::Predefined;
    TestSourceResult packages("Test.Package", [original](std::vector<ResultMatch>& matches, std::weak_ptr<const ISource> source)
    {
        auto installed = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Exe.yaml"));
        auto update = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("UpdateFlowTest_Exe_2.yaml"));
        auto package = TestCompositePackage::Make(installed, TestCompositePackage::MetadataMap{}, std::vector{ update }, source);
        package->Installed = TestPackage::Make(installed, TestPackage::MetadataMap{}, original);
        if (original->Details.Origin == SourceOrigin::User)
        {
            auto stable = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("UpdateFlowTest_Exe.yaml"));
            stable.Id = "Original.Package";
            auto preview = installed;
            preview.Channel = "preview";
            package->Available.emplace_back(TestPackage::Make(std::vector{ stable, preview }, original));
        }
        matches.emplace_back(package, PackageMatchFilter(PackageMatchField::Id, MatchType::Exact, installed.Id));
    });

    std::ostringstream output;
    TestContext context{ output, std::cin };
    OverrideForCompositeInstalledSource(context, CreateTestSource({ packages }));
    ListCommand list({});
    auto result = RunJsonCommand(list, context, output, {});
    REQUIRE(result.size() == 1);
    const auto& row = result[0];
    REQUIRE(row.isMember("InstalledSource") == tracked);
    REQUIRE(row["UpgradeSource"].asString() == (tracked ? "Original" : "TestSource"));
    const auto& available = row["AvailablePackages"];
    REQUIRE(available.size() == (tracked ? 2u : 1u));
    REQUIRE(available[0]["Source"].asString() == "TestSource");
    REQUIRE(available[0]["Versions"][0]["Version"].asString() == "3.0.0.0");
    REQUIRE(row["AvailableVersion"] == available[tracked ? 1 : 0]["Versions"][0]["Version"]);
    REQUIRE(row["UpgradeId"] == available[tracked ? 1 : 0]["Id"]);
    if (tracked)
    {
        REQUIRE(row["InstalledSource"].asString() == "Original");
        REQUIRE(available[1]["Source"] == row["InstalledSource"]);
        REQUIRE(available[1]["Versions"][1]["Channel"].asString() == "preview");
    }
}

TEST_CASE("JsonOutput_UnavailableHistory", "[JsonOutput][workflow]")
{
    using namespace AppInstaller::Repository;
    struct UnavailableHistory : TestPackage
    {
        using TestPackage::TestPackage;
        std::vector<PackageVersionKey> GetVersionKeys() const override
        {
            THROW_HR(E_FAIL);
        }
    };

    auto other = std::make_shared<TestSource>();
    other->Details.Name = "Other";
    other->Details.Identifier = "OtherId";
    TestSourceResult packages("Test.Package", [other](std::vector<ResultMatch>& matches, std::weak_ptr<const ISource> source)
    {
        auto installed = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Exe.yaml"));
        auto update = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("UpdateFlowTest_Exe_2.yaml"));
        auto package = TestCompositePackage::Make(installed, TestCompositePackage::MetadataMap{}, std::vector{ update }, source);
        package->Available.emplace_back(std::make_shared<UnavailableHistory>(std::vector{ update }, other));
        matches.emplace_back(package, PackageMatchFilter(PackageMatchField::Id, MatchType::Exact, installed.Id));
    });

    std::ostringstream output;
    TestContext context{ output, std::cin };
    OverrideForCompositeInstalledSource(context, CreateTestSource({ packages }));
    ListCommand list({});
    auto rows = RunJsonCommand(list, context, output, {});
    REQUIRE(rows[0]["UpgradeSource"].asString() == "TestSource");
    REQUIRE(rows[0]["AvailablePackages"][1]["Versions"].isNull());
    REQUIRE(output.str().find("JsonVersionHistoryUnavailable") != std::string::npos);
}

TEST_CASE("JsonOutput_InstalledArchitectures", "[JsonOutput][workflow]")
{
    using namespace AppInstaller::Repository;
    TestSourceResult installations("Test.Package", [](std::vector<ResultMatch>& matches, std::weak_ptr<const ISource> source)
    {
        auto available = AppInstaller::Manifest::YamlParser::CreateFromPath(TestDataFile("InstallFlowTest_Exe.yaml"));
        for (const auto& arch : { "X64", "X86" })
        {
            auto installed = available;
            installed.Id = std::string{ "Local." } + arch;
            TestCompositePackage::MetadataMap metadata{ { PackageVersionMetadata::InstalledArchitecture, arch } };
            matches.emplace_back(TestCompositePackage::Make(installed, std::move(metadata), std::vector{ available }, source),
                PackageMatchFilter(PackageMatchField::Id, MatchType::Exact, available.Id));
        }
    });
    std::ostringstream output;
    TestContext context{ output, std::cin };
    OverrideForCompositeInstalledSource(context, CreateTestSource({ installations }));
    ListCommand list({});
    const bool details = GENERATE(false, true);
    auto result = RunJsonCommand(list, context, output, details ? std::vector<std::string>{ "--details" } : std::vector<std::string>{});
    REQUIRE(result.size() == 2);
    REQUIRE(result[0]["Id"] == result[1]["Id"]);
    REQUIRE(result[0]["InstalledVersion"] == result[1]["InstalledVersion"]);
    REQUIRE(result[0]["InstalledArchitecture"] != result[1]["InstalledArchitecture"]);
    for (const auto& item : result)
    {
        const auto arch = item["InstalledArchitecture"].asString();
        REQUIRE((arch == "x64" || arch == "x86"));
        REQUIRE_FALSE(item.isMember("UpgradeSource"));
        REQUIRE(item["AvailablePackages"].size() == 1);
        REQUIRE(item.isMember("LocalId") == details);
        if (details)
        {
            REQUIRE(item["LocalId"].asString() == (arch == "x64" ? "Local.X64" : "Local.X86"));
        }
    }
}

TEST_CASE("JsonOutput_RejectUpgradeExecution", "[JsonOutput][command]")
{
    UpgradeCommand command({});
    Args args;
    const auto flag = GENERATE("--json", "-j");
    Invocation invocation{ std::vector<std::string>{ flag, GENERATE("--all", "Test.Package") } };
    command.ParseArguments(invocation, args);
    REQUIRE_THROWS_AS(command.ValidateArguments(args), CommandException);
}

TEST_CASE("JsonOutput_Show", "[JsonOutput][workflow]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    ShowCommand show({});
    SECTION("Selected installer")
    {
        OverrideForOpenSource(context, CreateTestSource({ TSR::TestQuery_ReturnOne }));
        auto result = RunJsonCommand(show, context, output, { TSR::TestQuery_ReturnOne.Query });
        REQUIRE(result.isObject());
        REQUIRE(result["Id"].asString() == "AppInstallerCliTest.TestExeInstaller");
        REQUIRE(result["Installer"]["Url"].asString() == "https://ThisIsNotUsed");
        REQUIRE(result["Installer"]["Dependencies"].isArray());
        REQUIRE_FALSE(result["Installer"].isMember("ProductId"));
        REQUIRE(result["Installer"]["Type"].asString() == "exe");
        REQUIRE(result["Installer"]["Scope"].isString());
        REQUIRE_FALSE(result["Installer"].isMember("NestedInstallerType"));
        REQUIRE_FALSE(result["Installer"].isMember("NestedInstallerFiles"));
    }
    SECTION("Archive installer")
    {
        auto result = RunJsonCommand(show, context, output, { "--manifest", TestDataFile("InstallFlowTest_Zip_Exe.yaml").GetPath().u8string() });
        const auto& installer = result["Installer"];
        REQUIRE(installer["Type"].asString() == "zip");
        REQUIRE(installer["Architecture"].asString() == "x86");
        REQUIRE(installer["NestedInstallerType"].asString() == "exe");
        const auto& files = installer["NestedInstallerFiles"];
        REQUIRE(files.size() == 1);
        REQUIRE(files[0]["RelativeFilePath"].asString() == "relativeFilePath");
        REQUIRE_FALSE(files[0].isMember("PortableCommandAlias"));
    }
    SECTION("Installer dependencies")
    {
        auto result = RunJsonCommand(show, context, output, { "--manifest", TestDataFile("Manifest-Good-AllDependencyTypes.yaml").GetPath().u8string() });
        const auto& dependencies = result["Installer"]["Dependencies"];
        REQUIRE(dependencies.isArray());
        bool found = false;
        for (const auto& dependency : dependencies)
        {
            if (dependency["Id"].asString() == "Package.Dep1-x64")
            {
                REQUIRE(dependency["Type"].asString() == "Package");
                REQUIRE(dependency["MinVersion"].asString() == "1.0");
                found = true;
            }
        }
        REQUIRE(found);
    }
    SECTION("Local manifest versions")
    {
        auto result = RunJsonCommand(show, context, output, { "--manifest", TestDataFile("InstallFlowTest_Exe.yaml").GetPath().u8string(), "--versions" });
        REQUIRE(result.size() == 1);
        REQUIRE(result[0]["Id"].asString() == "AppInstallerCliTest.TestExeInstaller");
        REQUIRE(result[0]["Version"].asString() == "1.0.0.0");
    }
}

TEST_CASE("JsonOutput_SourceList", "[JsonOutput][workflow]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    SourceListCommand list("source");
    context.Override({ Workflow::GetSourceListWithFilter, [](TestContext& ctx)
    {
        AppInstaller::Repository::SourceDetails source;
        source.Name = "A \"quoted\" source";
        source.Priority = -1;
        source.Explicit = true;
        auto trustedSource = source;
        trustedSource.Name = "Trusted source";
        trustedSource.Data = "Source.Identifier";
        trustedSource.LastUpdateTime = AppInstaller::Utility::ConvertUnixEpochToSystemClock(1);
        trustedSource.TrustLevel = AppInstaller::Repository::SourceTrustLevel::Trusted | AppInstaller::Repository::SourceTrustLevel::StoreOrigin;
        ctx.Add<Data::SourceList>(std::vector{ source, trustedSource });
    } });
    auto result = RunJsonCommand(list, context, output, {});
    REQUIRE(result.size() == 2);
    REQUIRE_FALSE(result[0].isMember("Data"));
    REQUIRE_FALSE(result[0].isMember("Updated"));
    REQUIRE(result[1]["Data"].asString() == "Source.Identifier");
    REQUIRE(result[1]["Updated"].asString() == "1970-01-01T00:00:01Z");
    REQUIRE(result[0]["TrustLevel"].isArray());
    REQUIRE(result[0]["TrustLevel"].empty());
    REQUIRE(result[1]["TrustLevel"].size() == 2);
    REQUIRE(result[1]["TrustLevel"][0].asString() == "Trusted");
    REQUIRE(result[1]["TrustLevel"][1].asString() == "StoreOrigin");
    REQUIRE(result[0]["Name"].asString() == "A \"quoted\" source");
    REQUIRE(result[0]["Priority"].asInt() == -1);
    REQUIRE(result[0]["Explicit"].asBool());
}

TEST_CASE("JsonOutput_Features", "[JsonOutput][workflow]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    FeaturesCommand features({});
    auto result = RunJsonCommand(features, context, output, {});
    REQUIRE(result.isArray());
    for (const auto& feature : result)
    {
        REQUIRE(feature["Enabled"].isBool());
        REQUIRE(feature["Name"].isString());
    }
}

TEST_CASE("JsonOutput_Diagnostics", "[JsonOutput]")
{
    std::ostringstream output;
    Reporter reporter{ output, std::cin };
    Args args;
    args.AddArg(Args::Type::JsonOutput);
    reporter.SetJsonOutput(args);
    reporter.Info() << "info";
    reporter.ReportSearchTruncation();
    reporter.ReportSourceWarning(Resource::String::SearchFailureWarning, "TestSource");
    reporter.Error() << "error" << std::endl;
    reporter.SetJsonResult("packages", Json::Value{ Json::arrayValue });
    REQUIRE(output.str().empty());
    reporter.CompleteJsonOutput("root:search", APPINSTALLER_CLI_ERROR_INVALID_CL_ARGUMENTS);
    REQUIRE(output.str().find("{\n  \"") == 0);
    REQUIRE(output.str().find('\x1b') == std::string::npos);
    std::istringstream input{ output.str() };
    Json::Value document;
    input >> document;
    REQUIRE(document["command"].asString() == "search");
    REQUIRE(document["result"]["truncated"].asBool());
    REQUIRE(document["result"]["packages"].isArray());
    REQUIRE(document["error"]["hresult"].asInt() == APPINSTALLER_CLI_ERROR_INVALID_CL_ARGUMENTS);
    REQUIRE(document["error"]["message"].asString() == "error");
    const auto& warnings = document["warnings"];
    REQUIRE(warnings.size() == 2);
    REQUIRE(warnings[0]["code"].asString() == "SearchTruncated");
    REQUIRE_FALSE(warnings[0].isMember("source"));
    REQUIRE(warnings[1]["code"].asString() == "SearchFailureWarning");
    REQUIRE(warnings[1]["source"].asString() == "TestSource");
    REQUIRE_FALSE(warnings[1]["message"].asString().empty());
}

TEST_CASE("JsonOutput_Invocation", "[JsonOutput]")
{
    std::ostringstream output;
    TestContext context{ output, std::cin };
    SearchCommand search({});
    Invocation invocation{ std::vector<std::string>{ "git", "-n", "1", "-j", "--compact", "--sort", "name", "--sort", "id",
        "--header", "private-header", "--authentication-account", "private-account", "--proxy", "private-proxy" } };
    search.ParseArguments(invocation, context.Args);
    auto& reporter = context.Reporter;
    reporter.SetJsonOutput(context.Args);
    reporter.SetLevelMask(Reporter::Level::Warning, false);
    reporter.ReportSearchTruncation();
    reporter.SetJsonResult("packages", Json::Value{ Json::arrayValue });
    reporter.CompleteJsonOutput("root:search", S_OK);
    REQUIRE(output.str().find('\n') == output.str().size() - 1);
    REQUIRE(output.str().find("private-") == std::string::npos);
    std::istringstream input{ output.str() };
    Json::Value document;
    input >> document;
    const auto& args = document["arguments"];
    REQUIRE(args["query"][0].asString() == "git");
    REQUIRE(args["count"][0].asString() == "1");
    REQUIRE(args["json"].isArray());
    REQUIRE(args["compact"].isArray());
    REQUIRE(args["sort"][0].asString() == "name");
    REQUIRE(args["sort"][1].asString() == "id");
    REQUIRE_FALSE(args.isMember("source"));
    REQUIRE(args["header"][0].asString() == "<redacted>");
    REQUIRE(document["result"]["truncated"].asBool());
    REQUIRE(document["warnings"].empty());
    REQUIRE(document["error"].isNull());
}

TEST_CASE("JsonOutput_Validation", "[JsonOutput][command]")
{
    SearchCommand search({});
    std::ostringstream output;
    TestContext context{ output, std::cin };
    SECTION("Queries use silent authentication")
    {
        Invocation invocation{ std::vector<std::string>{ "-n", "1", "-j" } };
        search.ParseArguments(invocation, context.Args);
        context.UpdateForArgs();
        search.ValidateArguments(context.Args);
        REQUIRE(Workflow::GetAuthenticationArguments(context).Mode == AppInstaller::Authentication::AuthenticationMode::Silent);
    }
    SECTION("Invalid requests")
    {
        auto arguments = GENERATE(std::vector<std::string>{ "-n", "1junk", "-j" },
            std::vector<std::string>{ "git", "--compact" },
            std::vector<std::string>{ "git", "-j", "--authentication-mode", "interactive" },
            std::vector<std::string>{ "git", "-j", "--authentication-mode", "silentPreferred" });
        Invocation invocation{ std::move(arguments) };
        search.ParseArguments(invocation, context.Args);
        REQUIRE_THROWS_AS(search.ValidateArguments(context.Args), CommandException);
    }
    SECTION("Unsupported operations fail before execution")
    {
        InstallCommand install({});
        Invocation invocation{ std::vector<std::string>{ "Test.Package", GENERATE("-j", "--json") } };
        REQUIRE_THROWS_AS(install.ParseArguments(invocation, context.Args), CommandException);
        REQUIRE(context.Args.Contains(Args::Type::JsonOutput));
    }
}

TEST_CASE("JsonOutput_Compact", "[JsonOutput]")
{
    std::ostringstream output;
    Reporter reporter{ output, std::cin };
    reporter.SetChannel(Reporter::Channel::Json);
    reporter.SetConsoleStreamsForTest(true);
    Json::Value result{ Json::objectValue };
    result["Enabled"] = true;
    reporter.WriteJson(result, false);
    REQUIRE(output.str() == "{\"Enabled\":true}\n");
}
