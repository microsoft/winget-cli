// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <algorithm>
#include <chrono>

namespace AppInstaller::Utility::details
{
    // Deadline for one pending operation, measured from its start or latest receive progress.
    struct WinINetProgressDeadline
    {
        using Clock = std::chrono::steady_clock;

        WinINetProgressDeadline(Clock::time_point began, Clock::duration timeout) :
            m_timeout(timeout), m_deadline(began + timeout) {}

        void Observe(Clock::time_point received)
        {
            m_deadline = std::max(m_deadline, received + m_timeout);
        }

        bool Expired(Clock::time_point now) const
        {
            return now >= m_deadline;
        }

    private:
        Clock::duration m_timeout;
        Clock::time_point m_deadline;
    };
}
