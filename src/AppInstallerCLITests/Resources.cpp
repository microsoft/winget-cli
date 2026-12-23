// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include <AppInstallerStrings.h>
#include <ChannelStreams.h>
#include <ExecutionReporter.h>
#include <winget/Resources.h>
#include <winget/JsonSchemaValidation.h>
#include <ManifestSchema.h>
#include <PackagesSchema.h>

using namespace std::string_view_literals;
using namespace AppInstaller::Utility;
using namespace AppInstaller::Utility::literals;
using namespace AppInstaller::CLI;

namespace
{
    BOOL CALLBACK CollectSchemaResourceIds(HMODULE, LPCWSTR, LPWSTR name, LONG_PTR context)
    {
        if (!IS_INTRESOURCE(name))
        {
            return FALSE;
        }

        reinterpret_cast<std::vector<WORD>*>(context)->push_back(static_cast<WORD>(reinterpret_cast<ULONG_PTR>(name)));
        return TRUE;
    }
}

#define WINGET_TEST_OUTPUT_STREAM(_expected_, _input_) \
    do { \
        std::istringstream iInput; \
        std::ostringstream oInput; \
        std::istringstream iExpected; \
        std::ostringstream oExpected; \
        Execution::Reporter(oInput, iInput).Info() << _input_; \
        Execution::Reporter(oExpected, iExpected).Info() << _expected_; \
        REQUIRE(oExpected.str()== oInput.str()); \
    } while(0);

TEST_CASE("Resources_StringId", "[resources]")
{
    WINGET_TEST_OUTPUT_STREAM(
        "Filter results by command"_liv,
        Resource::String::CommandArgumentDescription
    );
}

TEST_CASE("Resources_CompressedBinary", "[resources]")
{
    auto expected = AppInstaller::Resource::GetResourceAsBytes(L"BINARY", L"ORIGINAL_COMPRESSED_RESOURCE_TEST");
    auto actual = AppInstaller::Resource::GetResourceAsDecompressedBytes(L"BINARY", L"COMPRESSED_RESOURCE_TEST");
    REQUIRE(actual == std::vector<uint8_t>(expected.first, expected.first + expected.second));
    REQUIRE(std::find(actual.begin(), actual.end(), uint8_t{ 0 }) != actual.end());

    auto raw = AppInstaller::Resource::GetResourceAsBytes(L"BINARY", L"COMPRESSED_RESOURCE_TEST");
    REQUIRE(actual != std::vector<uint8_t>(raw.first, raw.first + raw.second));
}

TEST_CASE("Resources_CompressedSchemaParity", "[resources]")
{
    const std::pair<int, PCWSTR> types[] = {
        { MANIFESTSCHEMA_RESOURCE_TYPE, L"ORIGINAL_MANIFESTSCHEMA_RESOURCE_TYPE" },
        { PACKAGESSCHEMA_RESOURCE_TYPE, L"ORIGINAL_PACKAGESSCHEMA_RESOURCE_TYPE" },
    };

    for (const auto& [type, originalType] : types)
    {
        std::vector<WORD> ids;
        REQUIRE(EnumResourceNamesW(GetModuleHandleW(nullptr), MAKEINTRESOURCE(type), CollectSchemaResourceIds, reinterpret_cast<LONG_PTR>(&ids)));
        REQUIRE(!ids.empty());
        for (auto id : ids)
        {
            CAPTURE(type, id);
            auto source = AppInstaller::Resource::GetResourceAsString(MAKEINTRESOURCE(id), originalType);
            auto actual = AppInstaller::JsonSchema::LoadResourceAsSchemaDoc(MAKEINTRESOURCE(id), MAKEINTRESOURCE(type));
            REQUIRE(actual == AppInstaller::JsonSchema::LoadSchemaDoc(source));
            auto bytes = AppInstaller::Resource::GetResourceAsDecompressedBytes(id, type);
            REQUIRE(AppInstaller::JsonSchema::LoadSchemaDoc({ reinterpret_cast<const char*>(bytes.data()), bytes.size() }) == actual);
        }
    }
}

TEST_CASE("Resources_CompressedFailures", "[resources]")
{
    REQUIRE_THROWS_HR(AppInstaller::Resource::GetResourceAsDecompressedBytes(L"CORRUPT", L"COMPRESSED_RESOURCE_TEST"), HRESULT_FROM_WIN32(ERROR_BAD_COMPRESSION_BUFFER));
    REQUIRE_THROWS_HR(AppInstaller::Resource::GetResourceAsDecompressedBytes(L"MISSING", L"COMPRESSED_RESOURCE_TEST"), HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND));
    REQUIRE_THROWS_HR(AppInstaller::JsonSchema::LoadResourceAsSchemaDoc(L"INVALID_JSON", L"COMPRESSED_RESOURCE_TEST"), E_UNEXPECTED);
}

TEST_CASE("Resources_StringIdWithPlaceholders_LocIndString", "[resources]")
{
    WINGET_TEST_OUTPUT_STREAM(
        "The value provided for the `First` argument is invalid; valid values are: Second"_liv ,
        Resource::String::InvalidArgumentValueError("First"_liv, "Second"_liv)
    );
}

TEST_CASE("Resources_StringIdWithPlaceholders_StringId", "[resources]")
{
    WINGET_TEST_OUTPUT_STREAM(
        "This operation is disabled by Group Policy: Enable Additional Windows App Installer Sources"_liv ,
        Resource::String::DisabledByGroupPolicy(AppInstaller::StringResource::String::PolicyAdditionalSources)
    );
}

TEST_CASE("Resources_StringIdWithPlaceholders_Arithmetic", "[resources]")
{
    WINGET_TEST_OUTPUT_STREAM(
        "42 upgrades available."_liv ,
        Resource::String::AvailableUpgrades(42)
    );
}

TEST_CASE("Resources_SetLanguageOverride", "[resources]")
{
    // Always restore the default language resolution for subsequent tests.
    auto resetOverride = wil::scope_exit([&]() { AppInstaller::Resource::SetLanguageOverride({}); });

    // When running unpackaged without a resources.pri next to the binary, no resource loader is
    // available. Probe for that case so this test is deterministic in both packaged and unpackaged
    // execution.
    constexpr std::wstring_view commandArgumentDescriptionKey = L"CommandArgumentDescription"sv;
    auto defaultValue = AppInstaller::StringResource::TryResolveString(commandArgumentDescriptionKey);

    if (!defaultValue)
    {
        // Must not crash, and must report that the override was not applied.
        REQUIRE(!AppInstaller::Resource::SetLanguageOverride("de-DE"));
        REQUIRE(!AppInstaller::StringResource::TryResolveString(commandArgumentDescriptionKey));
        return;
    }

    REQUIRE(AppInstaller::Resource::SetLanguageOverride("en-US"));
    auto englishValue = AppInstaller::StringResource::TryResolveString(commandArgumentDescriptionKey);
    REQUIRE(englishValue.has_value());

    REQUIRE(AppInstaller::Resource::SetLanguageOverride("de-DE"));
    auto overriddenValue = AppInstaller::StringResource::TryResolveString(commandArgumentDescriptionKey);
    REQUIRE(overriddenValue.has_value());
    REQUIRE(overriddenValue.value().get() != englishValue.value().get());

    // An empty tag resets back to the default language.
    REQUIRE(AppInstaller::Resource::SetLanguageOverride({}));

    auto restoredValue = AppInstaller::StringResource::TryResolveString(commandArgumentDescriptionKey);
    REQUIRE(restoredValue.has_value());
    REQUIRE(restoredValue.value().get() == defaultValue.value().get());
}
