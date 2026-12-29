// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <json/json.h>
#include <string>
#include <string_view>

namespace AppInstaller::CLI
{
    inline void AddOptionalJsonString(Json::Value& object, const char* key, std::string_view value)
    {
        if (!value.empty())
        {
            object[key] = std::string{ value };
        }
    }
}
