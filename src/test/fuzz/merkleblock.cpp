// Copyright (c) 2020-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <merkleblock.h>

#include <common/bloom.h>
#include <test/fuzz/FuzzedDataProvider.h>
#include <test/fuzz/fuzz.h>
#include <test/fuzz/util.h>
#include <uint256.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

FUZZ_TARGET(merkleblock)
{
    FuzzedDataProvider fuzzed_data_provider(buffer.data(), buffer.size());
    CPartialMerkleTree partial_merkle_tree;
    CallOneOf(
        fuzzed_data_provider,
        [&] {
            const std::optional<CPartialMerkleTree> opt_partial_merkle_tree = ConsumeDeserializable<CPartialMerkleTree>(fuzzed_data_provider);
            if (opt_partial_merkle_tree) {
                partial_merkle_tree = *opt_partial_merkle_tree;
            }
        },
        [&] {
            CMerkleBlock merkle_block;
            const std::optional<CBlock> opt_block = ConsumeDeserializable<CBlock>(fuzzed_data_provider, TX_WITH_WITNESS);
            CBloomFilter bloom_filter;
            std::set<Txid> txids;
            if (opt_block && !opt_block->vtx.empty()) {
                if (fuzzed_data_provider.ConsumeBool()) {
                    merkle_block = CMerkleBlock{*opt_block, bloom_filter};
                } else if (fuzzed_data_provider.ConsumeBool()) {
                    LIMITED_WHILE (fuzzed_data_provider.ConsumeBool(), 10000) {
                        txids.insert(Txid::FromUint256(ConsumeUInt256(fuzzed_data_provider)));
                    }
                    merkle_block = CMerkleBlock{*opt_block, txids};
                }
            }
            partial_merkle_tree = merkle_block.txn;
        });
    const unsigned int num_transactions{partial_merkle_tree.GetNumTransactions()};
    std::vector<Txid> matches;
    std::vector<unsigned int> indices;
    const uint256 merkle_root{partial_merkle_tree.ExtractMatches(matches, indices)};
    assert(matches.size() == indices.size());
    assert(std::ranges::adjacent_find(indices, std::greater_equal<>{}) == indices.end());
    assert(std::ranges::all_of(indices, [num_transactions](unsigned int idx) { return idx < num_transactions; }));

    // Reusing non-empty output vectors must clear prior contents and yield identical results.
    std::vector<Txid> reused_matches{matches};
    std::vector<unsigned int> reused_indices{indices};
    reused_matches.push_back(Txid::FromUint256(uint256::ONE));
    reused_indices.push_back(num_transactions);
    const uint256 reused_root{partial_merkle_tree.ExtractMatches(reused_matches, reused_indices)};
    assert(reused_root == merkle_root);
    assert(reused_matches == matches);
    assert(reused_indices == indices);
}
