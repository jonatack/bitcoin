// Copyright (c) 2025-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <rpc/protocol.h>
#include <rpc/request.h>
#include <test/util/setup_common.h>
#include <univalue.h>
#include <wallet/rpc/util.h>
#include <wallet/types.h>

#include <boost/test/unit_test.hpp>

#include <optional>
#include <string>

namespace wallet {
static std::string TestWalletName(const std::string& endpoint, std::optional<std::string> parameter = std::nullopt)
{
    JSONRPCClient client;
    client.URI = endpoint;
    return EnsureUniqueWalletName(JSONRPCRequest{client}, parameter);
}

BOOST_FIXTURE_TEST_SUITE(wallet_rpc_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(ensure_unique_wallet_name)
{
    // EnsureUniqueWalletName should only return if exactly one unique wallet name is provided
    BOOST_CHECK_EQUAL(TestWalletName("/wallet/foo"), "foo");
    BOOST_CHECK_EQUAL(TestWalletName("/wallet/foo", "foo"), "foo");
    BOOST_CHECK_EQUAL(TestWalletName("/", "foo"), "foo");
    BOOST_CHECK_EQUAL(TestWalletName("/bar", "foo"), "foo");

    BOOST_CHECK_THROW(TestWalletName("/"), UniValue);
    BOOST_CHECK_THROW(TestWalletName("/foo"), UniValue);
    BOOST_CHECK_THROW(TestWalletName("/wallet/foo", "bar"), UniValue);
    BOOST_CHECK_THROW(TestWalletName("/wallet/foo", "foobar"), UniValue);
    BOOST_CHECK_THROW(TestWalletName("/wallet/foobar", "foo"), UniValue);
}

BOOST_AUTO_TEST_CASE(handle_wallet_error_code)
{
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::GenericError), RPC_WALLET_ERROR);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::UnlockNeeded), RPC_WALLET_UNLOCK_NEEDED);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::PassphraseIncorrect), RPC_WALLET_PASSPHRASE_INCORRECT);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::UnknownTransaction), RPC_INVALID_ADDRESS_OR_KEY);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::InvalidDescriptor), RPC_INVALID_ADDRESS_OR_KEY);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::InvalidParameter), RPC_INVALID_PARAMETER);
    BOOST_CHECK_EQUAL(HandleWalletErrorCode(WalletErrorCode::MiscError), RPC_MISC_ERROR);
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace wallet
