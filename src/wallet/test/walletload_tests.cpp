// Copyright (c) 2022-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://www.opensource.org/licenses/mit-license.php.

#include <consensus/amount.h>
#include <key.h>
#include <primitives/transaction.h>
#include <script/descriptor.h>
#include <script/script.h>
#include <sync.h>
#include <test/util/common.h>
#include <test/util/logging.h>
#include <test/util/setup_common.h>
#include <wallet/db.h>
#include <wallet/test/util.h>
#include <wallet/transaction.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <boost/test/unit_test.hpp>

namespace wallet {

BOOST_AUTO_TEST_SUITE(walletload_tests)

class DummyDescriptor final : public Descriptor {
private:
    std::string desc;
public:
    explicit DummyDescriptor(const std::string& descriptor) : desc(descriptor) {}
    ~DummyDescriptor() = default;

    std::string ToString(bool compat_format) const override { return desc; }
    std::string ToCanonicalString() const override { return desc; }
    std::optional<OutputType> GetOutputType() const override { return OutputType::UNKNOWN; }

    bool IsRange() const override { return true; }
    bool IsSolvable() const override { return false; }
    bool IsSingleType() const override { return true; }
    bool HavePrivateKeys(const SigningProvider&) const override { return false; }
    bool ToPrivateString(const SigningProvider& provider, std::string& out) const override { return false; }
    bool ToNormalizedString(const SigningProvider& provider, std::string& out, const DescriptorCache* cache = nullptr) const override { return false; }
    bool Expand(int pos, const SigningProvider& provider, std::vector<CScript>& output_scripts, FlatSigningProvider& out, DescriptorCache* write_cache = nullptr) const override { return false; }
    bool ExpandFromCache(int pos, const DescriptorCache& read_cache, std::vector<CScript>& output_scripts, FlatSigningProvider& out) const override { return false; }
    void ExpandPrivate(int pos, const SigningProvider& provider, FlatSigningProvider& out) const override {}
    std::optional<int64_t> ScriptSize() const override { return {}; }
    std::optional<int64_t> MaxSatisfactionWeight(bool) const override { return {}; }
    std::optional<int64_t> MaxSatisfactionElems() const override { return {}; }
    void GetPubKeys(std::set<CPubKey>& pubkeys, std::set<CExtPubKey>& ext_pubs) const override {}
    bool HasScripts() const override { return true; }
    std::vector<std::string> Warnings() const override { return {}; }
    uint32_t GetMaxKeyExpr() const override { return 0; }
    size_t GetKeyCount() const override { return 0; }
    bool CanSelfExpand() const final { return false; }
};

BOOST_FIXTURE_TEST_CASE(wallet_load_descriptors, TestingSetup)
{
    bilingual_str _error;
    std::vector<bilingual_str> _warnings;
    std::unique_ptr<WalletDatabase> database = CreateMockableWalletDatabase();
    {
        // Write unknown active descriptor
        WalletBatch batch(*database);
        std::string unknown_desc = "trx(tpubD6NzVbkrYhZ4Y4S7m6Y5s9GD8FqEMBy56AGphZXuagajudVZEnYyBahZMgHNCTJc2at82YX6s8JiL1Lohu5A3v1Ur76qguNH4QVQ7qYrBQx/86'/1'/0'/0/*)#8pn8tzdt";
        WalletDescriptor wallet_descriptor(std::make_shared<DummyDescriptor>(unknown_desc), 0, 0, 0, 0);
        BOOST_CHECK(batch.WriteDescriptor(uint256(), wallet_descriptor));
        BOOST_CHECK(batch.WriteActiveScriptPubKeyMan(static_cast<uint8_t>(OutputType::UNKNOWN), uint256(), false));
    }

    {
        // Now try to load the wallet and verify the error.
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(_error, _warnings), DBErrors::UNKNOWN_DESCRIPTOR);
    }

    // Test 2
    // Now write a valid descriptor with a different ID which must be accepted
    database = CreateMockableWalletDatabase();

    {
        // Write valid descriptor with arbitrary ID
        WalletBatch batch(*database);
        std::string desc = "wpkh([d34db33f/84h/0h/0h]xpub6DJ2dNUysrn5Vt36jH2KLBT2i1auw1tTSSomg8PhqNiUtx8QX2SvC9nrHu81fT41fvDUnhMjEzQgXnQjKEu3oaqMSzhSrHMxyyoEAmUHQbY/0/*)#cjjspncu";
        WalletDescriptor wallet_descriptor(std::make_shared<DummyDescriptor>(desc), 0, 0, 0, 0);
        BOOST_CHECK(batch.WriteDescriptor(uint256::ONE, wallet_descriptor));
    }

    {
        // Now try to load the wallet and verify the result.
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(_error, _warnings), DBErrors::LOAD_OK);
    }
}

BOOST_FIXTURE_TEST_CASE(wallet_load_descriptor_cache_invalid_xpub_size, TestingSetup)
{
    // A cache record whose serialized xpub is not exactly BIP32_EXTKEY_SIZE bytes must be
    // rejected as corruption.
    bilingual_str error;
    std::vector<bilingual_str> warnings;

    const std::string desc_str = "wpkh([d34db33f/84h/0h/0h]xpub6DJ2dNUysrn5Vt36jH2KLBT2i1auw1tTSSomg8PhqNiUtx8QX2SvC9nrHu81fT41fvDUnhMjEzQgXnQjKEu3oaqMSzhSrHMxyyoEAmUHQbY/0/*)#cjjspncu";
    FlatSigningProvider keys;
    std::string parse_error;
    std::vector<std::unique_ptr<Descriptor>> descs = Parse(desc_str, keys, parse_error, /*require_checksum=*/true);
    BOOST_REQUIRE_MESSAGE(descs.size() == 1, parse_error);
    std::shared_ptr<Descriptor> descriptor = std::move(descs.at(0));
    const uint256 desc_id = CompatDescriptorHash(*descriptor);

    auto make_db_with_short_cache_xpub = [&](const std::string& cache_type) {
        std::unique_ptr<WalletDatabase> database = CreateMockableWalletDatabase();
        {
            WalletBatch batch(*database);
            WalletDescriptor wallet_descriptor(descriptor, 0, 0, 0, 0);
            BOOST_CHECK(batch.WriteDescriptor(desc_id, wallet_descriptor));
        }
        const std::vector<unsigned char> short_xpub(BIP32_EXTKEY_SIZE - 1, 0);
        std::unique_ptr<DatabaseBatch> raw = database->MakeBatch();
        BOOST_CHECK(raw->Write(std::make_pair(std::make_pair(cache_type, desc_id), uint32_t{0}), short_xpub));
        return database;
    };

    {
        std::unique_ptr<WalletDatabase> database = make_db_with_short_cache_xpub("walletdescriptorcache");
        ASSERT_DEBUG_LOG("descriptor cache xpub has invalid size");
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(error, warnings), DBErrors::CORRUPT);
    }

    {
        std::unique_ptr<WalletDatabase> database = make_db_with_short_cache_xpub("walletdescriptorlhcache");
        ASSERT_DEBUG_LOG("descriptor last hardened cache xpub has invalid size");
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(error, warnings), DBErrors::CORRUPT);
    }
}

BOOST_FIXTURE_TEST_CASE(wallet_load_wtx_variants, TestingSetup)
{
    bilingual_str error;
    std::vector<bilingual_str> warnings;

    // Build tx_a and a second witness variant tx_a_alt sharing tx_a's txid with a distinct wtxid.
    CMutableTransaction mtx_a;
    mtx_a.vin.emplace_back(COutPoint{Txid::FromUint256(uint256::ONE), 0});
    mtx_a.vin[0].scriptWitness = CScriptWitness{{{0x01}}};
    mtx_a.vout.emplace_back(COIN, CScript() << OP_TRUE);
    const CTransactionRef tx_a{MakeTransactionRef(mtx_a)};

    CMutableTransaction mtx_a_alt{mtx_a};
    mtx_a_alt.vin[0].scriptWitness = CScriptWitness{{{0x02}}};
    const CTransactionRef tx_a_alt{MakeTransactionRef(mtx_a_alt)};
    BOOST_REQUIRE_EQUAL(tx_a_alt->GetHash(), tx_a->GetHash());
    BOOST_REQUIRE(tx_a_alt->GetWitnessHash() != tx_a->GetWitnessHash());

    // Build tx_b with a distinct txid (and at least one input so TX_WITH_WITNESS round-trips).
    CMutableTransaction mtx_b;
    mtx_b.vin.emplace_back(COutPoint{Txid::FromUint256(uint256::ONE), 1});
    mtx_b.vin[0].scriptWitness = CScriptWitness{{{0x01}}};
    mtx_b.vout.emplace_back(2 * COIN, CScript() << OP_TRUE);
    const CTransactionRef tx_b{MakeTransactionRef(mtx_b)};
    BOOST_REQUIRE(tx_b->GetHash() != tx_a->GetHash());

    auto make_db_with_tx = [&] {
        std::unique_ptr<WalletDatabase> database = CreateMockableWalletDatabase();
        {
            WalletBatch batch(*database);
            CWalletTx wtx_a{tx_a, TxStateInactive{}};
            BOOST_CHECK(batch.WriteFullTx(wtx_a));
        }
        return database;
    };

    // Valid multi-variant load: both witness variants are loaded into CWalletTx::GetTxs().
    {
        std::unique_ptr<WalletDatabase> database = make_db_with_tx();
        {
            WalletBatch batch(*database);
            BOOST_CHECK(batch.WriteWtxVariant(tx_a->GetHash(), tx_a_alt));
        }
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(error, warnings), DBErrors::LOAD_OK);
        LOCK(wallet->cs_wallet);
        const auto it = wallet->mapWallet.find(tx_a->GetHash());
        BOOST_REQUIRE(it != wallet->mapWallet.end());
        const auto& loaded_txs = it->second.GetTxs();
        BOOST_CHECK_EQUAL(loaded_txs.size(), 2U);
        BOOST_CHECK(loaded_txs.contains(tx_a->GetWitnessHash()));
        BOOST_CHECK(loaded_txs.contains(tx_a_alt->GetWitnessHash()));
    }

    // Corrupted witness variant whose serialized txid differs from the DB key's txid must fail load.
    {
        std::unique_ptr<WalletDatabase> database = make_db_with_tx();
        {
            std::unique_ptr<DatabaseBatch> raw = database->MakeBatch();
            BOOST_CHECK(raw->Write(std::make_pair(DBKeys::WTX_VARIANT, std::make_pair(tx_a->GetHash(), tx_b->GetWitnessHash())), TX_WITH_WITNESS(tx_b)));
        }

        ASSERT_DEBUG_LOG("Error: Corrupt tx record found: Corrupted witness variant, tx hash differs");
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(error, warnings), DBErrors::CORRUPT);
        LOCK(wallet->cs_wallet);
        BOOST_CHECK(!wallet->mapWallet.contains(tx_a->GetHash()));
    }

    // Duplicate witness variant stored under a distinct DB wtxid key must fail load.
    {
        std::unique_ptr<WalletDatabase> database = make_db_with_tx();
        const Wtxid duplicate_key_wtxid{Wtxid::FromUint256(uint256::ONE)};
        BOOST_REQUIRE(duplicate_key_wtxid != tx_a->GetWitnessHash());
        {
            std::unique_ptr<DatabaseBatch> raw = database->MakeBatch();
            BOOST_CHECK(raw->Write(std::make_pair(DBKeys::WTX_VARIANT, std::make_pair(tx_a->GetHash(), duplicate_key_wtxid)), TX_WITH_WITNESS(tx_a)));
        }

        ASSERT_DEBUG_LOG("Error: Corrupt tx record found: Duplicate witness variant");
        const std::shared_ptr<CWallet> wallet(new CWallet(m_node.chain.get(), "", std::move(database)));
        BOOST_CHECK_EQUAL(wallet->PopulateWalletFromDB(error, warnings), DBErrors::CORRUPT);
        LOCK(wallet->cs_wallet);
        BOOST_CHECK(!wallet->mapWallet.contains(tx_a->GetHash()));
    }
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace wallet
