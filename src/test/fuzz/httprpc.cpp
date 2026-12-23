// Copyright (c) 2026-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <common/args.h>
#include <httprpc.h>
#include <rpc/protocol.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <test/fuzz/FuzzedDataProvider.h>
#include <test/fuzz/fuzz.h>
#include <test/util/setup_common.h>
#include <univalue.h>

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

bool g_side_effect_ran{false};

void initialize_httprpc()
{
    static const auto testing_setup = MakeNoLogFileContext<>();
    static const CRPCCommand cmd_ok{"fuzz", "ok",
                                    [](const JSONRPCRequest&, UniValue& result, bool) {
                                        result = UniValue{1};
                                        return true;
                                    },
                                    {}, /*unique_id=*/2001};
    static const CRPCCommand cmd_side_effect{"fuzz", "side_effect",
                                             [](const JSONRPCRequest&, UniValue& result, bool) {
                                                 g_side_effect_ran = true;
                                                 result = UniValue{true};
                                                 return true;
                                             },
                                             {}, /*unique_id=*/2002};
    static const CRPCCommand cmd_fail_rpc{"fuzz", "fail_rpc",
                                          [] [[noreturn]] (const JSONRPCRequest&, UniValue&, bool) -> bool {
                                              throw JSONRPCError(RPC_INVALID_PARAMETER, "bad param");
                                          },
                                          {}, /*unique_id=*/2003};
    static const CRPCCommand cmd_fail_exc{"fuzz", "fail_exc",
                                          [] [[noreturn]] (const JSONRPCRequest&, UniValue&, bool) -> bool {
                                              throw std::runtime_error("boom");
                                          },
                                          {}, /*unique_id=*/2004};
    SetRPCWarmupFinished();
    for (const CRPCCommand* cmd : {&cmd_ok, &cmd_side_effect, &cmd_fail_rpc, &cmd_fail_exc}) {
        tableRPC.appendCommand(cmd->name, cmd);
    }
}

std::string PickUser(FuzzedDataProvider& fdp)
{
    switch (fdp.ConsumeIntegralInRange<int>(0, 3)) {
    case 0: return "user1";
    case 1: return "user2";
    case 2: return "";
    default: return fdp.ConsumeRandomLengthString(16);
    }
}

std::string PickMethod(FuzzedDataProvider& fdp)
{
    switch (fdp.ConsumeIntegralInRange<int>(0, 6)) {
    case 0: return "ok";
    case 1: return "side_effect";
    case 2: return "fail_rpc";
    case 3: return "fail_exc";
    case 4: return "denied";
    case 5: return "";
    default: return fdp.ConsumeRandomLengthString(128);
    }
}

UniValue BuildFuzzedElement(FuzzedDataProvider& fdp)
{
    if (fdp.ConsumeIntegralInRange<int>(0, 7) == 0) {
        // Non-object element.
        switch (fdp.ConsumeIntegralInRange<int>(0, 3)) {
        case 0: return UniValue{123};
        case 1: return UniValue{"not an object"};
        case 2: return UniValue{UniValue::VARR};
        default: return NullUniValue;
        }
    }

    UniValue obj{UniValue::VOBJ};
    switch (fdp.ConsumeIntegralInRange<int>(0, 4)) {
    case 0: obj.pushKV("jsonrpc", "2.0"); break;
    case 1: obj.pushKV("jsonrpc", "1.0"); break;
    case 2: obj.pushKV("jsonrpc", "3.0"); break;
    case 3: obj.pushKV("jsonrpc", 2); break;
    default: break;
    }

    switch (fdp.ConsumeIntegralInRange<int>(0, 3)) {
    case 0: obj.pushKV("id", fdp.ConsumeIntegralInRange<int>(0, 100)); break;
    case 1: obj.pushKV("id", fdp.ConsumeRandomLengthString(16)); break;
    case 2: obj.pushKV("id", NullUniValue); break;
    default: break; // Omitted id (notification candidate in 2.0)
    }

    switch (fdp.ConsumeIntegralInRange<int>(0, 4)) {
    case 0:
    case 1:
    case 2:
        obj.pushKVEnd("method", PickMethod(fdp));
        // Occasionally add a duplicate "method" key to test first-key consistency.
        if (fdp.ConsumeIntegralInRange<int>(0, 7) == 0) {
            obj.pushKVEnd("method", PickMethod(fdp));
        }
        break;
    case 3:
        obj.pushKV("method", 123);
        break;
    default:
        break; // Missing method
    }

    switch (fdp.ConsumeIntegralInRange<int>(0, 3)) {
    case 0: obj.pushKV("params", UniValue{UniValue::VARR}); break;
    case 1: obj.pushKV("params", UniValue{UniValue::VOBJ}); break;
    case 2: obj.pushKV("params", 123); break; // Invalid params type
    default: break;
    }

    return obj;
}

} // namespace

FUZZ_TARGET(httprpc, .init = initialize_httprpc)
{
    FuzzedDataProvider fdp(buffer.data(), buffer.size());

    // Configure -rpcwhitelist and -rpcwhitelistdefault from fuzzed inputs.
    ArgsManager args;
    args.AddArg("-rpcwhitelist=<whitelist>", "", ArgsManager::ALLOW_ANY, OptionsCategory::RPC);
    args.AddArg("-rpcwhitelistdefault", "", ArgsManager::ALLOW_ANY, OptionsCategory::RPC);

    std::vector<std::string> storage{"fuzz"};
    const int num_whitelists{fdp.ConsumeIntegralInRange<int>(0, 4)};
    for (int i{0}; i < num_whitelists; ++i) {
        std::string entry{"-rpcwhitelist=" + PickUser(fdp)};
        if (fdp.ConsumeBool()) {
            entry += ':';
            const int num_methods{fdp.ConsumeIntegralInRange<int>(0, 4)};
            for (int j{0}; j < num_methods; ++j) {
                if (j > 0) entry += fdp.ConsumeBool() ? "," : ", ";
                entry += PickMethod(fdp);
            }
        }
        storage.push_back(std::move(entry));
    }
    switch (fdp.ConsumeIntegralInRange<int>(0, 2)) {
    case 0: storage.emplace_back("-rpcwhitelistdefault=0"); break;
    case 1: storage.emplace_back("-rpcwhitelistdefault=1"); break;
    default: break;
    }

    std::vector<const char*> argv;
    argv.reserve(storage.size());
    for (const auto& s : storage) argv.push_back(s.c_str());
    std::string parse_err;
    if (!args.ParseParameters(static_cast<int>(argv.size()), argv.data(), parse_err)) return;
    InitRPCWhitelist(args);

    JSONRPCClient client;
    client.authUser = PickUser(fdp);
    client.URI = fdp.ConsumeRandomLengthString(16);
    client.peerAddr = "127.0.0.1:12345";

    UniValue request;
    if (fdp.ConsumeBool()) {
        // Structured single or batch request mode.
        if (fdp.ConsumeBool()) {
            request = UniValue{UniValue::VARR};
            const int batch_size{fdp.ConsumeIntegralInRange<int>(0, 24)};
            for (int i{0}; i < batch_size; ++i) {
                request.push_back(BuildFuzzedElement(fdp));
            }
        } else {
            request = BuildFuzzedElement(fdp);
        }
    } else {
        // Raw JSON parsing mode.
        if (!request.read(fdp.ConsumeRemainingBytesAsString())) return;
    }

    g_side_effect_ran = false;
    HTTPStatusCode status{HTTP_OK};
    const UniValue reply{ExecuteHTTPRPC(request, client, status)};

    // Core response-shape invariant: null reply iff HTTP 204 No Content.
    assert((status == HTTP_NO_CONTENT) == reply.isNull());
    if (!reply.isNull()) {
        (void)reply.write();
    }

    if (request.isArray()) {
        assert(status == HTTP_OK || status == HTTP_NO_CONTENT);
        if (status == HTTP_OK) {
            assert(reply.isArray());
            assert(reply.size() <= request.size());
            for (size_t i{0}; i < reply.size(); ++i) {
                const UniValue& err{reply[i].find_value("error")};
                if (!err.isObject()) continue;
                const int code{err.find_value("code").getInt<int>()};
                if (code == RPC_METHOD_NOT_PERMITTED || code == RPC_REQUEST_NOT_EXECUTED) {
                    // Refused batches must never execute any command.
                    assert(!g_side_effect_ran);
                }
                if (code == RPC_REQUEST_NOT_EXECUTED) {
                    // Serialized -39 message must stay strictly bounded even with
                    // 6x JSON-escaped control characters.
                    const std::string escaped_msg{err.find_value("message").write()};
                    assert(escaped_msg.size() <= 350);
                }
            }
        }
    } else if (!reply.isNull()) {
        assert(reply.isObject());
        const UniValue& err{reply.find_value("error")};
        if (err.isObject() && err.find_value("code").getInt<int>() == RPC_METHOD_NOT_PERMITTED) {
            assert(!g_side_effect_ran);
        }
    }
}
