// Copyright (c) 2026-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://www.opensource.org/licenses/mit-license.php.

#include <addresstype.h>
#include <coins.h>
#include <consensus/amount.h>
#include <interfaces/chain.h>
#include <interfaces/wallet.h>
#include <key.h>
#include <key_io.h>
#include <node/context.h>
#include <node/types.h>
#include <outputtype.h>
#include <policy/feerate.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/sign.h>
#include <script/signingprovider.h>
#include <test/util/setup_common.h>
#include <txmempool.h>
#include <uint256.h>
#include <util/rbf.h>
#include <validation.h>
#include <validationinterface.h>
#include <wallet/coincontrol.h>
#include <wallet/context.h>
#include <wallet/scan.h>
#include <wallet/spend.h>
#include <wallet/test/util.h>
#include <wallet/types.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <boost/test/unit_test.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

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

BOOST_FIXTURE_TEST_CASE(bump_transaction, TestChain100Setup)
{
    for (int i = 0; i < 4; ++i) {
        CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    }

    uint256 genesis_hash;
    uint256 tip_hash;
    int tip_height{0};
    {
        LOCK(Assert(m_node.chainman)->GetMutex());
        const CChain& active{m_node.chainman->ActiveChain()};
        genesis_hash = active.Genesis()->GetBlockHash();
        tip_hash = active.Tip()->GetBlockHash();
        tip_height = active.Height();
    }

    auto db{std::make_unique<FaultInjectingDatabase>()};
    FaultInjectingDatabase* fail_db{db.get()};
    auto wallet{std::make_shared<CWallet>(m_node.chain.get(), "", std::move(db))};
    {
        LOCK(wallet->cs_wallet);
        wallet->m_keypool_size = 1;
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS);
        wallet->SetupDescriptorScriptPubKeyMans();
        wallet->SetLastBlockProcessed(tip_height, tip_hash);
    }
    AddKey(*wallet, coinbaseKey);
    {
        WalletRescanReserver reserver(*wallet);
        BOOST_REQUIRE(reserver.reserve());
        const ScanResult res{wallet->Scanner().Scan(genesis_hash, /*start_height=*/0, /*max_height=*/{}, reserver, /*save_progress=*/false)};
        BOOST_REQUIRE_EQUAL(res.status, ScanResult::SUCCESS);
        BOOST_REQUIRE_EQUAL(res.last_scanned_block.ToString(), tip_hash.ToString());
        BOOST_REQUIRE(res.last_failed_block.IsNull());
    }
    wallet->SetBroadcastTransactions(true);
    wallet->m_chain_notifications_handler = m_node.chain->handleNotifications({wallet.get(), [](CWallet*) {}});

    WalletContext context;
    context.args = &m_args;
    auto interface{interfaces::MakeWallet(context, wallet)};

    auto make_spend = [&](size_t cb_index, const CTxDestination& dest, CAmount amount) {
        CCoinControl coin_control;
        coin_control.Select(COutPoint{m_coinbase_txns.at(cb_index)->GetHash(), 0});
        coin_control.m_allow_other_inputs = false;
        coin_control.m_feerate.emplace(CFeeRate{10000});
        coin_control.fOverrideFeeRate = true;
        CRecipient recipient{dest, amount, /*fSubtractFeeFromAmount=*/false};
        LOCK(wallet->cs_wallet);
        auto res{CreateTransaction(*wallet, {recipient}, /*change_pos=*/std::nullopt, coin_control)};
        BOOST_REQUIRE(res);
        return res->tx;
    };

    // 1. Unknown txid is rejected by transactionCanBeBumped, createBumpTransaction, and commitBumpTransaction.
    const Txid unknown_txid{Txid::FromUint256(uint256::ONE)};
    BOOST_CHECK(!interface->transactionCanBeBumped(unknown_txid));
    {
        CCoinControl cc;
        auto bump{interface->createBumpTransaction(unknown_txid, cc)};
        BOOST_REQUIRE(!bump);
        BOOST_CHECK(bump.error().code == WalletErrorCode::UnknownTransaction);
        BOOST_CHECK_EQUAL(bump.error().message.original, "Invalid or non-wallet transaction id");
    }

    // 2. Non-wallet input is rejected by interfaces::Wallet (enforcing require_mine=true).
    const CKey ext_key{GenerateRandomKey()};
    const CTxDestination ext_dest{WitnessV0KeyHash{ext_key.GetPubKey()}};
    const CScript ext_spk{GetScriptForDestination(ext_dest)};
    CTransactionRef fund_ext_tx{make_spend(/*cb_index=*/0, ext_dest, 10 * COIN)};
    CreateAndProcessBlock({CMutableTransaction{*fund_ext_tx}}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    m_node.validation_signals->SyncWithValidationInterfaceQueue();

    uint32_t ext_vout{0};
    bool found_ext{false};
    for (uint32_t i = 0; i < fund_ext_tx->vout.size(); ++i) {
        if (fund_ext_tx->vout.at(i).scriptPubKey == ext_spk) {
            ext_vout = i;
            found_ext = true;
            break;
        }
    }
    BOOST_REQUIRE(found_ext);

    CMutableTransaction ext_mtx;
    const COutPoint ext_prevout{fund_ext_tx->GetHash(), ext_vout};
    ext_mtx.vin.emplace_back(ext_prevout, CScript{}, MAX_BIP125_RBF_SEQUENCE);
    ext_mtx.vout.emplace_back(10 * COIN - 1000, GetScriptForDestination(getNewDestination(*wallet, OutputType::BECH32)));
    FillableSigningProvider ext_provider;
    ext_provider.AddKey(ext_key);
    std::map<COutPoint, Coin> ext_coins;
    ext_coins[ext_prevout] = Coin{fund_ext_tx->vout.at(ext_vout), /*nHeightIn=*/1, /*fCoinBaseIn=*/false};
    std::map<int, bilingual_str> input_errors;
    BOOST_REQUIRE(::SignTransaction(ext_mtx, &ext_provider, ext_coins, SignOptions{.sighash_type = SIGHASH_ALL}, input_errors));

    const CTransactionRef ext_tx{MakeTransactionRef(ext_mtx)};
    std::string broadcast_err;
    BOOST_REQUIRE_MESSAGE(m_node.chain->broadcastTransaction(ext_tx, wallet->m_max_tx_fee, wallet->m_max_tx_fee_rate, node::TxBroadcast::MEMPOOL_NO_BROADCAST, broadcast_err), broadcast_err);
    m_node.validation_signals->SyncWithValidationInterfaceQueue();
    const Txid ext_txid{ext_tx->GetHash()};
    BOOST_REQUIRE(WITH_LOCK(wallet->cs_wallet, return wallet->GetWalletTx(ext_txid) != nullptr));

    BOOST_CHECK(!interface->transactionCanBeBumped(ext_txid));
    {
        CCoinControl cc;
        cc.m_feerate.emplace(CFeeRate{50000});
        auto bump{interface->createBumpTransaction(ext_txid, cc)};
        BOOST_REQUIRE(!bump);
        BOOST_CHECK(bump.error().code == WalletErrorCode::GenericError);
        BOOST_CHECK_EQUAL(bump.error().message.original, "Transaction contains inputs that don't belong to this wallet");
    }

    // 3. Full create -> sign -> commit lifecycle, unknown-txid commit error, and already-bumped error.
    CTransactionRef tx1{make_spend(/*cb_index=*/1, PKHash{}, 10 * COIN)};
    wallet->CommitTransaction(tx1);
    const Txid tx1_id{tx1->GetHash()};
    BOOST_CHECK(interface->transactionCanBeBumped(tx1_id));
    {
        CCoinControl cc;
        cc.m_feerate.emplace(CFeeRate{50000});
        auto bump{interface->createBumpTransaction(tx1_id, cc)};
        BOOST_REQUIRE(bump);
        BOOST_CHECK_GT(bump->old_fee, 0);
        BOOST_CHECK_GT(bump->new_fee, bump->old_fee);
        BOOST_REQUIRE(interface->signBumpTransaction(bump->mtx));

        const CTransactionRef signed_tx{MakeTransactionRef(std::move(bump->mtx))};
        auto bad_commit{interface->commitBumpTransaction(unknown_txid, signed_tx)};
        BOOST_REQUIRE(!bad_commit);
        BOOST_CHECK(bad_commit.error().code == WalletErrorCode::UnknownTransaction);

        auto commit{interface->commitBumpTransaction(tx1_id, signed_tx)};
        BOOST_REQUIRE(commit);
        BOOST_CHECK(!commit->warning.has_value());
        BOOST_CHECK(m_node.mempool->exists(signed_tx->GetHash()));
        BOOST_CHECK(!interface->transactionCanBeBumped(tx1_id));

        auto dup_commit{interface->commitBumpTransaction(tx1_id, signed_tx)};
        BOOST_REQUIRE(!dup_commit);
        BOOST_CHECK(dup_commit.error().code == WalletErrorCode::GenericError);
        BOOST_CHECK(dup_commit.error().message.original.find("was already bumped by transaction") != std::string::npos);
    }

    // 4. MarkReplaced DB write failure surfaces BumpCommitResult::warning through commitBumpTransaction.
    CTransactionRef tx2{make_spend(/*cb_index=*/2, PKHash{}, 10 * COIN)};
    wallet->CommitTransaction(tx2);
    const Txid tx2_id{tx2->GetHash()};
    {
        CCoinControl cc;
        cc.m_feerate.emplace(CFeeRate{50000});
        auto bump{interface->createBumpTransaction(tx2_id, cc)};
        BOOST_REQUIRE(bump);
        BOOST_REQUIRE(interface->signBumpTransaction(bump->mtx));
        const CTransactionRef signed_tx{MakeTransactionRef(std::move(bump->mtx))};

        fail_db->FailNextWrite(DBKeys::TX, /*match_skip_count=*/1);
        auto commit{interface->commitBumpTransaction(tx2_id, signed_tx)};
        BOOST_REQUIRE(commit);
        BOOST_REQUIRE(commit->warning.has_value());
        BOOST_CHECK_EQUAL(commit->warning->original, "Created new bumpfee transaction but could not mark the original transaction as replaced");
        BOOST_CHECK(m_node.mempool->exists(signed_tx->GetHash()));
    }

    wallet->DisconnectChainNotifications();
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace wallet
