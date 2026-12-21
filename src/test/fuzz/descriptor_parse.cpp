// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <key_io.h>
#include <pubkey.h>
#include <script/descriptor.h>
#include <test/fuzz/fuzz.h>
#include <test/fuzz/util/descriptor.h>
#include <util/chaintype.h>
#include <util/check.h>
#include <util/strencodings.h>

//! The converter of mocked descriptors, needs to be initialized when the target is.
MockedDescriptorConverter MOCKED_DESC_CONVERTER;

/** Test a successfully parsed descriptor. */
static void TestDescriptor(const Descriptor& desc, FlatSigningProvider& sig_provider, std::string& dummy, std::optional<bool>& is_ranged, std::optional<bool>& is_solvable)
{
    // Trivial helpers.
    (void)desc.IsRange();
    (void)desc.IsSingleType();
    (void)desc.GetOutputType();

    if (is_ranged.has_value()) {
        assert(desc.IsRange() == *is_ranged);
    } else {
        is_ranged = desc.IsRange();
    }
    if (is_solvable.has_value()) {
        assert(desc.IsSolvable() == *is_solvable);
    } else {
        is_solvable = desc.IsSolvable();
    }

    // Serialization to string representation.
    (void)desc.ToString();
    (void)desc.ToPrivateString(sig_provider, dummy);
    (void)desc.ToNormalizedString(sig_provider, dummy);

    // Serialization to Script.
    DescriptorCache cache;
    std::vector<CScript> out_scripts;
    (void)desc.Expand(0, sig_provider, out_scripts, sig_provider, &cache);
    (void)desc.ExpandPrivate(0, sig_provider, sig_provider);
    (void)desc.ExpandFromCache(0, cache, out_scripts, sig_provider);

    // If we could serialize to script we must be able to infer using the same provider.
    if (!out_scripts.empty()) {
        assert(InferDescriptor(out_scripts.back(), sig_provider));

        // The ScriptSize() must match the size of the serialized Script. (ScriptSize() is set for all descs but 'combo()'.)
        const bool is_combo{!desc.IsSingleType()};
        assert(is_combo || desc.ScriptSize() == out_scripts.back().size());
    }

    const auto max_sat_maxsig{desc.MaxSatisfactionWeight(true)};
    const auto max_sat_nonmaxsig{desc.MaxSatisfactionWeight(false)};
    // Whether an estimate is available must not depend on the signature-size
    // assumption, and assuming non-max-size signatures must never increase it.
    assert(max_sat_maxsig.has_value() == max_sat_nonmaxsig.has_value());
    assert(max_sat_nonmaxsig <= max_sat_maxsig);
    const auto max_elems{desc.MaxSatisfactionElems()};
    // We must be able to estimate the max satisfaction size for any solvable descriptor (but combo).
    const bool is_nontop_or_nonsolvable{!*is_solvable || !desc.GetOutputType()};
    const bool is_input_size_info_set{max_sat_maxsig && max_sat_nonmaxsig && max_elems};
    assert(is_input_size_info_set || is_nontop_or_nonsolvable);

    auto max_key_expr = desc.GetMaxKeyExpr();
    auto key_count = desc.GetKeyCount();
    assert((max_key_expr == 0 && key_count == 0) || max_key_expr + 1 == key_count);
}

/** Test a successfully parsed standalone PubkeyProvider. */
static void TestPubkeyProvider(const PubkeyProvider& provider, const FlatSigningProvider& sig_provider, std::string& dummy, std::optional<bool>& is_ranged, std::optional<bool>& is_bip32, std::optional<size_t>& key_count)
{
    if (is_ranged.has_value()) {
        assert(provider.IsRange() == *is_ranged);
    } else {
        is_ranged = provider.IsRange();
    }
    if (is_bip32.has_value()) {
        assert(provider.IsBIP32() == *is_bip32);
    } else {
        is_bip32 = provider.IsBIP32();
    }
    if (key_count.has_value()) {
        assert(provider.GetKeyCount() == *key_count);
    } else {
        key_count = provider.GetKeyCount();
    }

    const size_t size{provider.GetSize()};
    assert(size == 32 || size == 33);
    (void)provider.GetRootPubKey();
    (void)provider.GetRootExtPubKey();
    (void)provider.GetOriginInfo();
    (void)provider.CanSelfExpand();

    const std::string pub_str{provider.ToString(PubkeyProvider::StringType::PUBLIC)};
    (void)provider.ToString(PubkeyProvider::StringType::CANONICAL);
    (void)provider.ToString(PubkeyProvider::StringType::COMPAT);
    const bool to_priv{provider.ToPrivateString(sig_provider, dummy)};
    const bool have_priv{provider.HavePrivateKeys(sig_provider)};
    if (have_priv) {
        assert(!sig_provider.keys.empty());
        assert(to_priv);
    }
    (void)provider.ToNormalizedString(sig_provider, dummy);

    DescriptorCache cache;
    FlatSigningProvider out;
    (void)provider.GetPubKey(0, sig_provider, out, /*read_cache=*/nullptr, /*write_cache=*/&cache);
    (void)provider.GetPubKey(0, sig_provider, out, /*read_cache=*/&cache, /*write_cache=*/nullptr);
    provider.GetPrivKey(0, sig_provider, out);

    const auto cloned{provider.Clone()};
    assert(cloned);
    assert(cloned->ToString(PubkeyProvider::StringType::PUBLIC) == pub_str);
    assert(cloned->GetOriginInfo() == provider.GetOriginInfo());

    // Round-trip public serialization through ParsePubkey()
    FlatSigningProvider rt_provider;
    std::string rt_error;
    const auto rt_providers{ParsePubkey(pub_str, rt_provider, rt_error)};
    assert(rt_providers.size() == 1);
    assert(rt_provider.keys.empty());
    assert(rt_providers.front()->ToString(PubkeyProvider::StringType::PUBLIC) == pub_str);
    assert(rt_providers.front()->GetOriginInfo() == provider.GetOriginInfo());
}

/** Fuzz standalone ParsePubkey() on an arbitrary key expression string. */
static void TestParsePubkey(std::string_view expr)
{
    FlatSigningProvider sig_provider;
    std::string error;
    const auto providers{ParsePubkey(expr, sig_provider, error)};
    if (providers.empty()) {
        assert(sig_provider.keys.empty());
        assert(!error.empty());
        return;
    }
    std::optional<bool> is_ranged;
    std::optional<bool> is_bip32;
    std::optional<size_t> key_count;
    std::string dummy;
    for (const auto& p : providers) {
        assert(p);
        TestPubkeyProvider(*p, sig_provider, dummy, is_ranged, is_bip32, key_count);
    }
}

void initialize_descriptor_parse()
{
    static ECC_Context ecc_context{};
    SelectParams(ChainType::MAIN);
}

void initialize_mocked_descriptor_parse()
{
    initialize_descriptor_parse();
    MOCKED_DESC_CONVERTER.Init();
}

FUZZ_TARGET(mocked_descriptor_parse, .init = initialize_mocked_descriptor_parse)
{
    const std::string mocked_descriptor{buffer.begin(), buffer.end()};
    if (const auto descriptor = MOCKED_DESC_CONVERTER.GetDescriptor(mocked_descriptor)) {
        if (IsTooExpensive(MakeUCharSpan(*descriptor))) return;
        FlatSigningProvider signing_provider;
        std::string error;
        const auto desc = Parse(*descriptor, signing_provider, error);
        std::optional<bool> is_ranged;
        std::optional<bool> is_solvable;
        for (const auto& d : desc) {
            assert(d);
            TestDescriptor(*d, signing_provider, error, is_ranged, is_solvable);
        }
        TestParsePubkey(*descriptor);
    }
}

FUZZ_TARGET(descriptor_parse, .init = initialize_descriptor_parse)
{
    if (IsTooExpensive(buffer)) return;

    const std::string descriptor(buffer.begin(), buffer.end());
    FlatSigningProvider signing_provider;
    std::string error;
    for (const bool require_checksum : {true, false}) {
        const auto desc = Parse(descriptor, signing_provider, error, require_checksum);
        std::optional<bool> is_ranged;
        std::optional<bool> is_solvable;
        for (const auto& d : desc) {
            assert(d);
            TestDescriptor(*d, signing_provider, error, is_ranged, is_solvable);
        }
    }
    TestParsePubkey(descriptor);
}
