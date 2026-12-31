// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <json/json.h>
#include <optional>
#include <string>
#include <string_view>

namespace AppInstaller::CLI
{
    namespace Execution
    {
        struct Args;
    }

    Json::Value GetJsonArguments(const Execution::Args& args);

    inline constexpr std::string_view JsonSchemaVersion = "1.31";

    std::optional<std::string> TryFormatJsonWithJq(std::string_view input);

    inline void AddOptionalJsonString(Json::Value& object, const char* key, std::string_view value)
    {
        if (!value.empty())
        {
            object[key] = std::string{ value };
        }
    }
}
