// Copyright (c) 2022-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://www.opensource.org/licenses/mit-license.php.

#include <addresstype.h>
#include <coins.h>
#include <consensus/amount.h>
#include <consensus/validation.h>
#include <interfaces/chain.h>
#include <key.h>
#include <node/context.h>
#include <node/types.h>
#include <outputtype.h>
#include <policy/feerate.h>
#include <policy/policy.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/sign.h>
#include <script/signingprovider.h>
#include <txmempool.h>
#include <uint256.h>
#include <util/rbf.h>
#include <util/strencodings.h>
#include <validation.h>
#include <validationinterface.h>
#include <wallet/coincontrol.h>
#include <wallet/feebumper.h>
#include <wallet/scan.h>
#include <wallet/spend.h>
#include <wallet/test/util.h>
#include <wallet/test/wallet_test_fixture.h>
#include <wallet/types.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <boost/test/unit_test.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace wallet {
namespace feebumper {
BOOST_FIXTURE_TEST_SUITE(feebumper_tests, WalletTestingSetup)

static void CheckMaxWeightComputation(const std::string& script_str, const std::vector<std::string>& witness_str_stack, const std::string& prevout_script_str, int64_t expected_max_weight)
{
    std::vector script_data(ParseHex(script_str));
    CScript script(script_data.begin(), script_data.end());
    CTxIn input(Txid{}, 0, script);

    std::vector<std::vector<unsigned char>> stack;
    stack.reserve(witness_str_stack.size());
    for (const auto& s : witness_str_stack) {
        stack.push_back(ParseHex(s));
    }
    input.scriptWitness = CScriptWitness{stack};

    std::vector prevout_script_data(ParseHex(prevout_script_str));
    CScript prevout_script(prevout_script_data.begin(), prevout_script_data.end());

    int64_t weight = GetTransactionInputWeight(input);
    SignatureWeights weights;
    SignatureWeightChecker size_checker(weights, DUMMY_CHECKER);
    bool script_ok = VerifyScript(input.scriptSig, prevout_script, &input.scriptWitness, STANDARD_SCRIPT_VERIFY_FLAGS, size_checker);
    BOOST_CHECK(script_ok);
    weight += weights.GetWeightDiffToMax();
    BOOST_CHECK_EQUAL(weight, expected_max_weight);
}

BOOST_AUTO_TEST_CASE(external_max_weight_test)
{
    // P2PKH
    CheckMaxWeightComputation("453042021f03c8957c5ce12940ee6e3333ecc3f633d9a1ac53a55b3ce0351c617fa96abe021f0dccdcce3ef45a63998be9ec748b561baf077b8e862941d0cd5ec08f5afe68012102fccfeb395f0ecd3a77e7bc31c3bc61dc987418b18e395d441057b42ca043f22c", {}, "76a914f60dcfd3392b28adc7662669603641f578eed72d88ac", 593);
    // P2SH-P2WPKH
    CheckMaxWeightComputation("160014001dca1b22c599b5a56a87c78417ad2ff39552f1", {"3042021f5443c58eaf45f3e5ef46f8516f966b334a7d497cedda4edb2b9fad57c90c3b021f63a77cb56cde848e2e2dd20b487eec2f53101f634193786083f60b4d23a82301", "026cfe86116f161057deb240201d6b82ebd4f161e0200d63dc9aca65a1d6b38bb7"}, "a9147c8ab5ad7708b97ccb6b483d57aba48ee85214df87", 364);
    // P2WPKH
    CheckMaxWeightComputation("", {"3042021f0f8906f0394979d5b737134773e5b88bf036c7d63542301d600ab677ba5a59021f0e9fe07e62c113045fa1c1532e2914720e8854d189c4f5b8c88f57956b704401", "0359edba11ed1a0568094a6296a16c4d5ee4c8cfe2f5e2e6826871b5ecf8188f79"}, "00149961a78658030cc824af4c54fbf5294bec0cabdd", 272);
    // P2WSH HTLC
    CheckMaxWeightComputation("", {"3042021f5c4c29e6b686aae5b6d0751e90208592ea96d26bc81d78b0d3871a94a21fa8021f74dc2f971e438ccece8699c8fd15704c41df219ab37b63264f2147d15c34d801", "01", "6321024cf55e52ec8af7866617dc4e7ff8433758e98799906d80e066c6f32033f685f967029000b275210214827893e2dcbe4ad6c20bd743288edad21100404eb7f52ccd6062fd0e7808f268ac"}, "002089e84892873c679b1129edea246e484fd914c2601f776d4f2f4a001eb8059703", 318);
}

static std::shared_ptr<CWallet> CreateFaultInjectingSyncedWallet(const node::NodeContext& node, const CKey& key, FaultInjectingDatabase*& fail_db_out)
{
    uint256 genesis_hash;
    uint256 tip_hash;
    int tip_height{0};
    {
        LOCK(Assert(node.chainman)->GetMutex());
        const CChain& active{node.chainman->ActiveChain()};
        genesis_hash = active.Genesis()->GetBlockHash();
        tip_hash = active.Tip()->GetBlockHash();
        tip_height = active.Height();
    }

    auto db{std::make_unique<FaultInjectingDatabase>()};
    fail_db_out = db.get();
    auto wallet{std::make_shared<CWallet>(node.chain.get(), "", std::move(db))};
    {
        LOCK(wallet->cs_wallet);
        wallet->m_keypool_size = 1;
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS);
        wallet->SetupDescriptorScriptPubKeyMans();
        wallet->SetLastBlockProcessed(tip_height, tip_hash);
    }
    AddKey(*wallet, key);
    {
        WalletRescanReserver reserver(*wallet);
        BOOST_REQUIRE(reserver.reserve());
        const ScanResult res{wallet->Scanner().Scan(genesis_hash, /*start_height=*/0, /*max_height=*/{}, reserver, /*save_progress=*/false)};
        BOOST_REQUIRE_EQUAL(res.status, ScanResult::SUCCESS);
        BOOST_REQUIRE_EQUAL(res.last_scanned_block.ToString(), tip_hash.ToString());
        BOOST_REQUIRE(res.last_failed_block.IsNull());
    }
    wallet->SetBroadcastTransactions(true);
    wallet->m_chain_notifications_handler = node.chain->handleNotifications({wallet.get(), [](CWallet*) {}});
    return wallet;
}

BOOST_FIXTURE_TEST_CASE(non_wallet_input_require_mine, TestChain100Setup)
{
    for (int i = 0; i < 3; ++i) {
        CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    }

    FaultInjectingDatabase* fail_db{nullptr};
    std::shared_ptr<CWallet> wallet{CreateFaultInjectingSyncedWallet(m_node, coinbaseKey, fail_db)};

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

    // Fund an external key not owned by the wallet and confirm it in a block.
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

    // Spend the external UTXO to a wallet address (unconfirmed tx with non-wallet input).
    CMutableTransaction ext_mtx;
    const COutPoint ext_prevout{fund_ext_tx->GetHash(), ext_vout};
    ext_mtx.vin.emplace_back(ext_prevout, CScript{}, MAX_BIP125_RBF_SEQUENCE);
    const CTxDestination wallet_dest{getNewDestination(*wallet, OutputType::BECH32)};
    ext_mtx.vout.emplace_back(10 * COIN - 1000, GetScriptForDestination(wallet_dest));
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

    // Non-wallet input must not be bumpable when require_mine=true, but succeeds when require_mine=false.
    BOOST_CHECK(!TransactionCanBeBumped(*wallet, ext_txid));
    CCoinControl bump_cc;
    bump_cc.m_feerate.emplace(CFeeRate{50000});
    auto res_mine{CreateRateBumpTransaction(*wallet, ext_txid, bump_cc, /*require_mine=*/true, /*outputs=*/{})};
    BOOST_REQUIRE(!res_mine);
    BOOST_CHECK(res_mine.error().code == WalletErrorCode::GenericError);
    BOOST_CHECK_EQUAL(res_mine.error().message.original, "Transaction contains inputs that don't belong to this wallet");

    auto res_psbt{CreateRateBumpTransaction(*wallet, ext_txid, bump_cc, /*require_mine=*/false, /*outputs=*/{})};
    BOOST_REQUIRE(res_psbt);
    BOOST_CHECK_GT(res_psbt->new_fee, res_psbt->old_fee);

    // Wallet-owned unconfirmed transaction is bumpable.
    CTransactionRef own_tx{make_spend(/*cb_index=*/1, PKHash{}, 5 * COIN)};
    wallet->CommitTransaction(own_tx);
    BOOST_CHECK(TransactionCanBeBumped(*wallet, own_tx->GetHash()));

    wallet->DisconnectChainNotifications();
}

BOOST_FIXTURE_TEST_CASE(commit_transaction_errors_and_warning, TestChain100Setup)
{
    for (int i = 0; i < 5; ++i) {
        CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    }

    FaultInjectingDatabase* fail_db{nullptr};
    std::shared_ptr<CWallet> wallet{CreateFaultInjectingSyncedWallet(m_node, coinbaseKey, fail_db)};

    auto commit_spend = [&](size_t cb_index) {
        CCoinControl coin_control;
        coin_control.Select(COutPoint{m_coinbase_txns.at(cb_index)->GetHash(), 0});
        coin_control.m_allow_other_inputs = false;
        coin_control.m_feerate.emplace(CFeeRate{10000});
        coin_control.fOverrideFeeRate = true;
        CRecipient recipient{PKHash{}, 10 * COIN, /*fSubtractFeeFromAmount=*/false};
        CTransactionRef tx;
        {
            LOCK(wallet->cs_wallet);
            auto res{CreateTransaction(*wallet, {recipient}, /*change_pos=*/std::nullopt, coin_control)};
            BOOST_REQUIRE(res);
            tx = res->tx;
        }
        wallet->CommitTransaction(tx);
        BOOST_REQUIRE(m_node.mempool->exists(tx->GetHash()));
        return tx;
    };

    auto prepare_bump = [&](const Txid& txid) {
        CCoinControl coin_control;
        coin_control.m_feerate.emplace(CFeeRate{50000});
        auto bump{CreateRateBumpTransaction(*wallet, txid, coin_control, /*require_mine=*/true, /*outputs=*/{})};
        BOOST_REQUIRE(bump);
        BOOST_CHECK_GT(bump->old_fee, 0);
        BOOST_CHECK_GT(bump->new_fee, bump->old_fee);
        BOOST_REQUIRE(SignTransaction(*wallet, bump->mtx));
        return MakeTransactionRef(std::move(bump->mtx));
    };

    // 1. Unknown and null txids return WalletErrorCode::UnknownTransaction.
    const CTransactionRef tx_ok{commit_spend(/*cb_index=*/0)};
    const Txid tx_ok_id{tx_ok->GetHash()};
    const CTransactionRef bump_ok{prepare_bump(tx_ok_id)};
    for (const Txid& unknown : {Txid{}, Txid::FromUint256(uint256::ONE)}) {
        auto res{CommitTransaction(*wallet, unknown, bump_ok)};
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::UnknownTransaction);
        BOOST_CHECK_EQUAL(res.error().message.original, "Invalid or non-wallet transaction id");
    }

    // 2. Happy path commits replacement cleanly with no warning; re-committing fails as already bumped.
    {
        auto res{CommitTransaction(*wallet, tx_ok_id, bump_ok)};
        BOOST_REQUIRE(res);
        BOOST_CHECK(!res->warning.has_value());
        BOOST_CHECK(m_node.mempool->exists(bump_ok->GetHash()));
        LOCK(wallet->cs_wallet);
        const CWalletTx* old_wtx{wallet->GetWalletTx(tx_ok_id)};
        BOOST_REQUIRE(old_wtx != nullptr);
        BOOST_REQUIRE(old_wtx->m_replaced_by_txid.has_value());
        BOOST_CHECK_EQUAL(old_wtx->m_replaced_by_txid->ToString(), bump_ok->GetHash().ToString());
    }
    {
        auto res{CommitTransaction(*wallet, tx_ok_id, bump_ok)};
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::GenericError);
        BOOST_CHECK(res.error().message.original.find("was already bumped by transaction") != std::string::npos);
    }

    // 3. Post-create wallet descendant triggers WalletErrorCode::InvalidParameter on CommitTransaction.
    const CTransactionRef tx_desc{commit_spend(/*cb_index=*/1)};
    const Txid tx_desc_id{tx_desc->GetHash()};
    const CTransactionRef bump_desc{prepare_bump(tx_desc_id)};
    {
        uint32_t change_vout{0};
        bool found_change{false};
        {
            LOCK(wallet->cs_wallet);
            for (uint32_t i = 0; i < tx_desc->vout.size(); ++i) {
                if (wallet->IsMine(tx_desc->vout.at(i))) {
                    change_vout = i;
                    found_change = true;
                    break;
                }
            }
        }
        BOOST_REQUIRE(found_change);
        CCoinControl child_cc;
        child_cc.Select(COutPoint{tx_desc_id, change_vout});
        child_cc.m_allow_other_inputs = false;
        child_cc.m_feerate.emplace(CFeeRate{10000});
        child_cc.fOverrideFeeRate = true;
        CRecipient recipient{PKHash{}, 1 * COIN, /*fSubtractFeeFromAmount=*/false};
        CTransactionRef child_tx;
        {
            LOCK(wallet->cs_wallet);
            auto res{CreateTransaction(*wallet, {recipient}, /*change_pos=*/std::nullopt, child_cc)};
            BOOST_REQUIRE(res);
            child_tx = res->tx;
        }
        wallet->CommitTransaction(child_tx);
    }
    {
        auto res{CommitTransaction(*wallet, tx_desc_id, bump_desc)};
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::InvalidParameter);
        BOOST_CHECK_EQUAL(res.error().message.original, "Transaction has descendants in the wallet");
    }

    // 4. Post-create confirmation triggers WalletErrorCode::GenericError on CommitTransaction.
    const CTransactionRef tx_mined{commit_spend(/*cb_index=*/2)};
    const Txid tx_mined_id{tx_mined->GetHash()};
    const CTransactionRef bump_mined{prepare_bump(tx_mined_id)};
    CreateAndProcessBlock({CMutableTransaction{*tx_mined}}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    m_node.validation_signals->SyncWithValidationInterfaceQueue();
    {
        auto res{CommitTransaction(*wallet, tx_mined_id, bump_mined)};
        BOOST_REQUIRE(!res);
        BOOST_CHECK(res.error().code == WalletErrorCode::GenericError);
        BOOST_CHECK_EQUAL(res.error().message.original, "Transaction has been mined, or is conflicted with a mined transaction");
    }

    // 5. DB write failure in MarkReplaced surfaces BumpCommitResult::warning while still committing replacement.
    const CTransactionRef tx_warn{commit_spend(/*cb_index=*/3)};
    const Txid tx_warn_id{tx_warn->GetHash()};
    const CTransactionRef bump_warn{prepare_bump(tx_warn_id)};
    // Skip AddToWallet's WriteFullTx (1st DBKeys::TX write) so MarkReplaced's WriteTxMetadata (2nd) fails.
    fail_db->FailNextWrite(DBKeys::TX, /*match_skip_count=*/1);
    {
        auto res{CommitTransaction(*wallet, tx_warn_id, bump_warn)};
        BOOST_REQUIRE(res);
        BOOST_REQUIRE(res->warning.has_value());
        BOOST_CHECK_EQUAL(res->warning->original, "Created new bumpfee transaction but could not mark the original transaction as replaced");
        BOOST_CHECK(WITH_LOCK(wallet->cs_wallet, return wallet->GetWalletTx(bump_warn->GetHash()) != nullptr));
        BOOST_CHECK(m_node.mempool->exists(bump_warn->GetHash()));
    }

    wallet->DisconnectChainNotifications();
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace feebumper
} // namespace wallet
