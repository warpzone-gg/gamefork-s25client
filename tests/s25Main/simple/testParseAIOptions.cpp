// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "QuickStartGame.h"
#include "enum_cast.hpp"
#include <boost/test/unit_test.hpp>

// LCOV_EXCL_START
namespace boost::test_tools::tt_detail {
template<>
struct print_log_value<AI::Type>
{
    void operator()(std::ostream& os, const AI::Type type) { os << static_cast<unsigned>(rttr::enumCast(type)); }
};
template<>
struct print_log_value<AI::Level>
{
    void operator()(std::ostream& os, const AI::Level level) { os << static_cast<unsigned>(rttr::enumCast(level)); }
};
} // namespace boost::test_tools::tt_detail
// LCOV_EXCL_STOP

BOOST_AUTO_TEST_SUITE(ParseAIOptionsTests)

BOOST_AUTO_TEST_CASE(EmptyOptions)
{
    std::vector<std::string> options;
    std::vector<AI::Info> aiInfos = parseAIOptions(options);
    BOOST_TEST(aiInfos.empty());
}

BOOST_AUTO_TEST_CASE(ParsingAIJH)
{
    std::vector<std::string> options = {"aijh", "AIJH", "AiJh"};
    std::vector<AI::Info> aiInfos = parseAIOptions(options);
    BOOST_TEST_REQUIRE(aiInfos.size() == 3u);
    BOOST_TEST(aiInfos[0].type == AI::Type::Default);
    BOOST_TEST(aiInfos[1].type == AI::Type::Default);
    BOOST_TEST(aiInfos[2].type == AI::Type::Default);
}

BOOST_AUTO_TEST_CASE(ParsingDummy)
{
    std::vector<std::string> options = {"dummy", "Dummy", "DUMMY"};
    std::vector<AI::Info> aiInfos = parseAIOptions(options);
    BOOST_TEST_REQUIRE(aiInfos.size() == 3u);
    BOOST_TEST(aiInfos[0].type == AI::Type::Dummy);
    BOOST_TEST(aiInfos[1].type == AI::Type::Dummy);
    BOOST_TEST(aiInfos[2].type == AI::Type::Dummy);
}

BOOST_AUTO_TEST_CASE(ParsingMultiple)
{
    std::vector<std::string> options = {"dummy", "aijh", "dummy", "aijh"};
    std::vector<AI::Info> aiInfos = parseAIOptions(options);
    BOOST_TEST_REQUIRE(aiInfos.size() == 4u);
    BOOST_TEST(aiInfos[0].type == AI::Type::Dummy);
    BOOST_TEST(aiInfos[1].type == AI::Type::Default);
    BOOST_TEST(aiInfos[2].type == AI::Type::Dummy);
    BOOST_TEST(aiInfos[3].type == AI::Type::Default);
}

BOOST_AUTO_TEST_CASE(ParsingLevels)
{
    std::vector<std::string> options = {"aijh", "aijh:easy", "AIJH:Medium", "aijh:hard", "aijh:strong"};
    std::vector<AI::Info> aiInfos = parseAIOptions(options);
    BOOST_TEST_REQUIRE(aiInfos.size() == 5u);
    BOOST_TEST(aiInfos[0].level == AI::Level::Hard);
    BOOST_TEST(aiInfos[1].level == AI::Level::Easy);
    BOOST_TEST(aiInfos[2].level == AI::Level::Medium);
    BOOST_TEST(aiInfos[3].level == AI::Level::Hard);
    BOOST_TEST(aiInfos[4].level == AI::Level::Strong);
    BOOST_CHECK_THROW(parseAIOptions({"aijh:impossible"}), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(ParsingFailed)
{
    std::vector<std::string> options = {"invalid"};
    BOOST_CHECK_THROW(parseAIOptions(options), std::invalid_argument);
}

BOOST_AUTO_TEST_SUITE_END()
