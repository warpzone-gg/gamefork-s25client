// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "BaseFixture.hpp"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/cstdlib.hpp>
#include <string>

namespace rttr::test {
/// WARPZONE_HOME of the tests: a folder that does not exist, so no test reads the launcher data of the machine
inline std::string noWarpzoneHome()
{
    return (boost::filesystem::temp_directory_path() / "s25coop-tests-no-warpzone-home").string();
}
/// Point WARPZONE_HOME back at noWarpzoneHome() (instead of unsetting it, which would mean the machine's data)
inline void resetWarpzoneHome()
{
    boost::nowide::setenv("WARPZONE_HOME", noWarpzoneHome().c_str(), 1);
}

/// Init locale, logger and random numbers and rttr config
struct Fixture : BaseFixture
{
    Fixture();
};
} // namespace rttr::test
