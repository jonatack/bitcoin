// Copyright (c) 2026-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://www.opensource.org/licenses/mit-license.php.

#include <interfaces/wallet.h>
#include <key_io.h>
#include <node/context.h>
#include <policy/feerate.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <test/util/setup_common.h>
#include <txmempool.h>
#include <validationinterface.h>
#include <wallet/coincontrol.h>
#include <wallet/context.h>
#include <wallet/spend.h>
#include <wallet/test/util.h>
#include <wallet/transaction.h>
#include <wallet/wallet.h>

#include <boost/test/unit_test.hpp>
#include <memory>
#include <optional>
#include <string>

namespace wallet {

BOOST_FIXTURE_TEST_SUITE(wallet_interfaces_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(addhdkey)
{
    WalletContext context;
    context.args = &m_args;
    auto wallet = TestCreateWallet(context);
    auto interface = interfaces::MakeWallet(context, wallet);

    auto result = interface->addHDKey(std::nullopt);
    BOOST_REQUIRE(result);
    BOOST_CHECK(result->pubkey.IsValid());
}

BOOST_AUTO_TEST_CASE(addhdkey_with_key)
{
    WalletContext context;
    context.args = &m_args;
    auto wallet = TestCreateWallet(context);
    auto interface = interfaces::MakeWallet(context, wallet);

    CKey seed_key = GenerateRandomKey();
    CExtKey key;
    key.SetSeed(seed_key);

    auto result = interface->addHDKey(key);
    BOOST_REQUIRE(result);
    BOOST_CHECK(result->pubkey.IsValid());
    BOOST_CHECK_EQUAL(EncodeExtPubKey(*result), EncodeExtPubKey(key.Neuter()));
}

BOOST_AUTO_TEST_CASE(addhdkey_with_malformed_key)
{
    WalletContext context;
    context.args = &m_args;
    auto wallet = TestCreateWallet(context);
    auto interface = interfaces::MakeWallet(context, wallet);

    CExtKey key;
    key.SetSeed(GenerateRandomKey());
    key.nChild = 1;

    auto result = interface->addHDKey(key);
    BOOST_REQUIRE(!result);
    BOOST_CHECK(result.error().code == WalletErrorCode::GenericError);
    BOOST_CHECK_EQUAL(result.error().message.original, "Invalid HD key");
}

BOOST_AUTO_TEST_CASE(addhdkey_wallet_locked)
{
    WalletContext context;
    context.args = &m_args;
    auto wallet = TestCreateWallet(context);
    BOOST_REQUIRE(wallet->EncryptWallet("hunter2"));
    BOOST_REQUIRE(wallet->Lock());

    auto interface = interfaces::MakeWallet(context, wallet);
    auto result = interface->addHDKey(std::nullopt);
    BOOST_REQUIRE(!result);
    BOOST_CHECK(result.error().code == WalletErrorCode::UnlockNeeded);
}

BOOST_FIXTURE_TEST_CASE(rebroadcast_transaction, TestChain100Setup)
{
    // Mine extra blocks so we have multiple mature coinbase outputs to spend.
    for (int i = 0; i < 4; ++i) {
        CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    }

    WalletContext context;
    context.args = &m_args;
    std::shared_ptr<CWallet> wallet{CreateSyncedWallet(m_node, coinbaseKey)};
    wallet->SetBroadcastTransactions(true);
    wallet->m_chain_notifications_handler = m_node.chain->handleNotifications({wallet.get(), [](CWallet*) {}});
    auto interface = interfaces::MakeWallet(context, wallet);

    auto make_spend = [&](size_t cb_index, CAmount amount, CFeeRate feerate = CFeeRate{10000}) {
        CCoinControl coin_control;
        coin_control.Select(COutPoint{m_coinbase_txns.at(cb_index)->GetHash(), 0});
        coin_control.m_allow_other_inputs = false;
        coin_control.m_feerate.emplace(feerate);
        coin_control.fOverrideFeeRate = true;
        CRecipient recipient{WitnessV0KeyHash{coinbaseKey.GetPubKey()}, amount, /*subtract_fee=*/false};
        LOCK(wallet->cs_wallet);
        auto res = CreateTransaction(*wallet, {recipient}, /*change_pos=*/std::nullopt, coin_control);
        BOOST_REQUIRE(res);
        return res->tx;
    };

    // 1. Unknown txid not in wallet.
    const Txid unknown_txid{Txid::FromUint256(uint256::ONE)};
    {
        auto can = wallet->TransactionCanBeBroadcast(unknown_txid);
        BOOST_REQUIRE(!can);
        BOOST_CHECK(can.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can.error().message.original.find("not in wallet") != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(unknown_txid));

        auto res = interface->rebroadcastTransaction(unknown_txid);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res.error().message.original.find("not in wallet") != std::string::npos);
    }

    // 2. Coinbase transaction is ineligible.
    const Txid cb_txid{m_coinbase_txns.at(0)->GetHash()};
    {
        auto can = wallet->TransactionCanBeBroadcast(cb_txid);
        BOOST_REQUIRE(!can);
        BOOST_CHECK(can.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can.error().message.original.find("transaction is a coinbase") != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(cb_txid));

        auto res = interface->rebroadcastTransaction(cb_txid);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res.error().message.original.find("transaction is a coinbase") != std::string::npos);
    }

    // 3. Unconfirmed in-mempool tx is eligible and rebroadcast succeeds; disabled broadcast rejects it.
    CTransactionRef tx1 = make_spend(/*cb_index=*/0, 10 * COIN);
    const Txid tx1_id{tx1->GetHash()};
    // Prepare a conflicting tx spending the same coinbase 0 output before committing tx1.
    CTransactionRef tx1_conflict = make_spend(/*cb_index=*/0, 9 * COIN);
    const Txid tx1_conflict_id{tx1_conflict->GetHash()};
    BOOST_REQUIRE(tx1_id != tx1_conflict_id);

    wallet->CommitTransaction(tx1);
    BOOST_REQUIRE(m_node.mempool->exists(tx1_id));
    BOOST_CHECK(wallet->TransactionCanBeBroadcast(tx1_id).has_value());
    BOOST_CHECK(interface->transactionCanBeBroadcast(tx1_id));
    BOOST_CHECK(interface->rebroadcastTransaction(tx1_id).has_value());

    wallet->SetBroadcastTransactions(false);
    {
        auto can = wallet->TransactionCanBeBroadcast(tx1_id);
        BOOST_REQUIRE(!can);
        BOOST_CHECK(can.error().code == WalletErrorCode::MiscError);
        BOOST_CHECK_EQUAL(can.error().message.original, "Wallet broadcast is disabled");
        BOOST_CHECK(!interface->transactionCanBeBroadcast(tx1_id));

        auto res = interface->rebroadcastTransaction(tx1_id);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::MiscError);
        BOOST_CHECK_EQUAL(res.error().message.original, "Wallet broadcast is disabled");
    }
    wallet->SetBroadcastTransactions(true);

    // 4. Not-in-mempool tx: maxtxfee error propagates non-empty TransactionErrorString, then rebroadcast submits it to mempool.
    CTransactionRef tx2 = make_spend(/*cb_index=*/1, 10 * COIN);
    const Txid tx2_id{tx2->GetHash()};
    BOOST_REQUIRE(wallet->AddToWallet(tx2, TxStateInactive{}) != nullptr);
    BOOST_REQUIRE(!m_node.mempool->exists(tx2_id));
    BOOST_CHECK(interface->transactionCanBeBroadcast(tx2_id));

    const CAmount orig_max_tx_fee{wallet->m_max_tx_fee};
    wallet->m_max_tx_fee = 1;
    {
        auto res = interface->rebroadcastTransaction(tx2_id);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::MiscError);
        BOOST_CHECK_EQUAL(res.error().message.original, "Fee exceeds maximum configured by user (maxtxfee)");
        BOOST_CHECK(!m_node.mempool->exists(tx2_id));
    }
    wallet->m_max_tx_fee = orig_max_tx_fee;

    BOOST_CHECK(interface->rebroadcastTransaction(tx2_id).has_value());
    BOOST_CHECK(m_node.mempool->exists(tx2_id));

    // 5. Transaction superseded by an active mempool replacement is ineligible until the replacement leaves mempool.
    CTransactionRef tx3 = make_spend(/*cb_index=*/2, 10 * COIN, CFeeRate{10000});
    const Txid tx3_id{tx3->GetHash()};
    CTransactionRef tx3_bump = make_spend(/*cb_index=*/2, 10 * COIN, CFeeRate{30000});
    const Txid tx3_bump_id{tx3_bump->GetHash()};
    wallet->CommitTransaction(tx3);
    wallet->CommitTransaction(tx3_bump, /*replaces_txid=*/tx3_id);
    BOOST_REQUIRE(wallet->MarkReplaced(tx3_id, tx3_bump_id));
    BOOST_REQUIRE(m_node.mempool->exists(tx3_bump_id));
    {
        auto can = wallet->TransactionCanBeBroadcast(tx3_id);
        BOOST_REQUIRE(!can);
        BOOST_CHECK(can.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can.error().message.original.find("transaction is replaced by " + tx3_bump_id.ToString()) != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(tx3_id));

        auto res = interface->rebroadcastTransaction(tx3_id);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res.error().message.original.find("transaction is replaced by " + tx3_bump_id.ToString()) != std::string::npos);
    }
    // Once the replacement is removed from mempool, the original becomes eligible again.
    {
        LOCK(m_node.mempool->cs);
        m_node.mempool->removeRecursive(*tx3_bump, MemPoolRemovalReason::EXPIRY);
    }
    BOOST_CHECK(interface->transactionCanBeBroadcast(tx3_id));

    // 6. Abandoned transaction is ineligible.
    CTransactionRef tx4 = make_spend(/*cb_index=*/3, 10 * COIN);
    const Txid tx4_id{tx4->GetHash()};
    BOOST_REQUIRE(wallet->AddToWallet(tx4, TxStateInactive{}) != nullptr);
    BOOST_REQUIRE(interface->abandonTransaction(tx4_id));
    {
        auto can = wallet->TransactionCanBeBroadcast(tx4_id);
        BOOST_REQUIRE(!can);
        BOOST_CHECK(can.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can.error().message.original.find("transaction is abandoned") != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(tx4_id));

        auto res = interface->rebroadcastTransaction(tx4_id);
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res.error().message.original.find("transaction is abandoned") != std::string::npos);
    }

    // 7. Confirmed and block-conflicted transactions are ineligible, and SubmitTxMemoryPoolAndRelay populates err_string.
    BOOST_REQUIRE(wallet->AddToWallet(tx1_conflict, TxStateInactive{}) != nullptr);
    CreateAndProcessBlock({CMutableTransaction{*tx1}}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    m_node.validation_signals->SyncWithValidationInterfaceQueue();
    {
        auto can_conf = wallet->TransactionCanBeBroadcast(tx1_id);
        BOOST_REQUIRE(!can_conf);
        BOOST_CHECK(can_conf.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can_conf.error().message.original.find("transaction is confirmed") != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(tx1_id));

        auto res_conf = interface->rebroadcastTransaction(tx1_id);
        BOOST_REQUIRE(!res_conf);
        BOOST_CHECK(res_conf.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res_conf.error().message.original.find("transaction is confirmed") != std::string::npos);

        auto can_conflict = wallet->TransactionCanBeBroadcast(tx1_conflict_id);
        BOOST_REQUIRE(!can_conflict);
        BOOST_CHECK(can_conflict.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(can_conflict.error().message.original.find("transaction is conflicted") != std::string::npos);
        BOOST_CHECK(!interface->transactionCanBeBroadcast(tx1_conflict_id));

        auto res_conflict = interface->rebroadcastTransaction(tx1_conflict_id);
        BOOST_REQUIRE(!res_conflict);
        BOOST_CHECK(res_conflict.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK(res_conflict.error().message.original.find("transaction is conflicted") != std::string::npos);

        LOCK(wallet->cs_wallet);
        std::string submit_err;
        BOOST_CHECK(!wallet->SubmitTxMemoryPoolAndRelay(wallet->mapWallet.at(tx1_id), submit_err, node::TxBroadcast::MEMPOOL_AND_BROADCAST_TO_ALL));
        BOOST_CHECK(submit_err.find("transaction is confirmed") != std::string::npos);
    }

    wallet->m_chain_notifications_handler.reset();
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace wallet
