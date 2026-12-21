// Copyright (c) 2025-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <consensus/amount.h>
#include <interfaces/mining.h>
#include <node/mining_types.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <sync.h>
#include <test/util/common.h>
#include <test/util/setup_common.h>
#include <test/util/time.h>
#include <util/time.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

using interfaces::BlockTemplate;
using interfaces::Mining;
using node::BlockWaitOptions;

namespace testnet4_miner_tests {

struct Testnet4MinerTestingSetup : public Testnet4Setup {
    std::unique_ptr<Mining> MakeMining()
    {
        return interfaces::MakeMining(m_node, /*wait_loaded=*/false);
    }
};
} // namespace testnet4_miner_tests

BOOST_FIXTURE_TEST_SUITE(testnet4_miner_tests, Testnet4MinerTestingSetup)

BOOST_AUTO_TEST_CASE(MiningInterface)
{
    auto mining{MakeMining()};
    BOOST_REQUIRE(mining);

    std::unique_ptr<BlockTemplate> block_template;

    // Set node time a few minutes past the testnet4 genesis block
    const auto tip_time{WITH_LOCK(cs_main, return m_node.chainman->ActiveChain().Tip()->Time())};
    const auto template_time{tip_time + 3min};
    FakeNodeClock clock{template_time};

    block_template = mining->createNewBlock({}, /*cooldown=*/false);
    BOOST_REQUIRE(block_template);

    // The template should use the mocked system time
    BOOST_REQUIRE_EQUAL(block_template->getBlockHeader().Time(), template_time);

    const BlockWaitOptions wait_options{.timeout = MillisecondsDouble{0}, .fee_threshold = 1};

    // waitNext() should return nullptr because there is no better template
    auto should_be_nullptr = block_template->waitNext(wait_options);
    BOOST_REQUIRE(should_be_nullptr == nullptr);

    // waitNext() must time out using the steady clock even while mocktime is frozen
    const auto start{SteadyClock::now()};
    should_be_nullptr = block_template->waitNext({.timeout = 10ms, .fee_threshold = 1});
    BOOST_REQUIRE(should_be_nullptr == nullptr);
    BOOST_CHECK(SteadyClock::now() - start >= 10ms);

    // This remains the case when exactly 20 minutes have gone by
    clock += 17min;
    should_be_nullptr = block_template->waitNext(wait_options);
    BOOST_REQUIRE(should_be_nullptr == nullptr);

    // One second later the difficulty drops and it returns a new template
    // Note that we can't test the actual difficulty change, because the
    // difficulty is already at 1.
    clock += 1s;
    block_template = block_template->waitNext(wait_options);
    BOOST_REQUIRE(block_template);
    BOOST_REQUIRE_EQUAL(block_template->getBlockHeader().Time(), tip_time + 20min + 1s);

    // Subsequent waitNext() calls on the returned post-20-minute template
    // should not wake up again on the same tip without a fee increase.
    should_be_nullptr = block_template->waitNext(wait_options);
    BOOST_REQUIRE(should_be_nullptr == nullptr);

    clock += 1s;
    const auto post_start{SteadyClock::now()};
    should_be_nullptr = block_template->waitNext({.timeout = 10ms, .fee_threshold = MAX_MONEY});
    BOOST_REQUIRE(should_be_nullptr == nullptr);
    BOOST_CHECK(SteadyClock::now() - post_start >= 10ms);
}

BOOST_AUTO_TEST_CASE(wait_next_ignores_submit_solution_timestamp)
{
    // submitSolution() modifies the template's block in place, even when the
    // solution is rejected. This must not affect the 20-minute wake-up check.
    auto mining{MakeMining()};
    BOOST_REQUIRE(mining);

    const auto tip_time{WITH_LOCK(cs_main, return m_node.chainman->ActiveChain().Tip()->Time())};
    FakeNodeClock clock{tip_time + 3min};

    CMutableTransaction bad_coinbase_mtx;
    bad_coinbase_mtx.vin.emplace_back();
    bad_coinbase_mtx.vout.emplace_back();
    const CTransactionRef bad_coinbase{MakeTransactionRef(bad_coinbase_mtx)};
    std::string reason;
    std::string debug;
    const auto ticks{[](NodeSeconds t) { return static_cast<uint32_t>(TicksSinceEpoch<std::chrono::seconds>(t)); }};

    // A rejected solution with a timestamp past 20 minutes must not suppress
    // the wake-up for a template created before 20 minutes.
    auto block_template{mining->createNewBlock({}, /*cooldown=*/false)};
    BOOST_REQUIRE(block_template);
    CBlockHeader header{block_template->getBlockHeader()};
    BOOST_REQUIRE_EQUAL(header.Time(), tip_time + 3min);
    BOOST_REQUIRE(!block_template->submitSolution(static_cast<uint32_t>(header.nVersion), ticks(tip_time + 20min + 5s), /*nonce=*/0, bad_coinbase, reason, debug));
    BOOST_REQUIRE_EQUAL(block_template->getBlockHeader().Time(), tip_time + 20min + 5s);

    clock.set(tip_time + 20min + 1s);
    block_template = block_template->waitNext({.timeout = 0ms, .fee_threshold = MAX_MONEY});
    BOOST_REQUIRE(block_template);
    header = block_template->getBlockHeader();
    BOOST_REQUIRE_EQUAL(header.Time(), tip_time + 20min + 1s);

    // A rejected solution with a timestamp of 20 minutes or less must not make
    // waitNext() keep rebuilding a template created after 20 minutes.
    BOOST_REQUIRE(block_template->waitNext({.timeout = 0ms, .fee_threshold = MAX_MONEY}) == nullptr);
    BOOST_REQUIRE(!block_template->submitSolution(static_cast<uint32_t>(header.nVersion), ticks(tip_time + 3min), /*nonce=*/0, bad_coinbase, reason, debug));
    BOOST_REQUIRE_EQUAL(block_template->getBlockHeader().Time(), tip_time + 3min);
    BOOST_CHECK(block_template->waitNext({.timeout = 0ms, .fee_threshold = MAX_MONEY}) == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()
