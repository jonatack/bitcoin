// Copyright (c) 2026-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <common/args.h>
#include <httprpc.h>
#include <rpc/protocol.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <test/util/setup_common.h>
#include <univalue.h>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <boost/test/unit_test.hpp>

namespace {

UniValue ReadJSON(std::string_view json)
{
    UniValue value;
    BOOST_REQUIRE(value.read(json));
    return value;
}

class HTTPRPCTestingSetup : public BasicTestingSetup
{
public:
    int side_effect_count{0};

    HTTPRPCTestingSetup()
        : m_cmd_ok{"test", "httprpc_ok",
                   [](const JSONRPCRequest&, UniValue& result, bool) {
                       result = UniValue{42};
                       return true;
                   },
                   {}, /*unique_id=*/1001},
          m_cmd_side_effect{"test", "httprpc_side_effect",
                            [this](const JSONRPCRequest&, UniValue& result, bool) {
                                ++side_effect_count;
                                result = UniValue{side_effect_count};
                                return true;
                            },
                            {}, /*unique_id=*/1002},
          m_cmd_fail_rpc{"test", "httprpc_fail_rpc",
                         [] [[noreturn]] (const JSONRPCRequest&, UniValue&, bool) -> bool {
                             throw JSONRPCError(RPC_INVALID_PARAMETER, "bad param");
                         },
                         {}, /*unique_id=*/1003},
          m_cmd_fail_exc{"test", "httprpc_fail_exc",
                         [] [[noreturn]] (const JSONRPCRequest&, UniValue&, bool) -> bool {
                             throw std::runtime_error("unexpected boom");
                         },
                         {}, /*unique_id=*/1004}
    {
        if (RPCIsInWarmup(nullptr)) SetRPCWarmupFinished();
        for (const CRPCCommand* cmd : m_commands) {
            tableRPC.appendCommand(cmd->name, cmd);
        }
        SetWhitelist({});
    }

    ~HTTPRPCTestingSetup()
    {
        SetWhitelist({});
        for (const CRPCCommand* cmd : m_commands) {
            tableRPC.removeCommand(cmd->name, cmd);
        }
    }

    void SetWhitelist(const std::vector<std::string>& whitelists, std::optional<bool> default_deny = std::nullopt)
    {
        ArgsManager args;
        args.AddArg("-rpcwhitelist=<whitelist>", "", ArgsManager::ALLOW_ANY, OptionsCategory::RPC);
        args.AddArg("-rpcwhitelistdefault", "", ArgsManager::ALLOW_ANY, OptionsCategory::RPC);

        std::vector<std::string> storage{"test"};
        for (const auto& entry : whitelists) {
            storage.push_back("-rpcwhitelist=" + entry);
        }
        if (default_deny.has_value()) {
            storage.emplace_back(*default_deny ? "-rpcwhitelistdefault=1" : "-rpcwhitelistdefault=0");
        }
        std::vector<const char*> argv;
        argv.reserve(storage.size());
        for (const auto& s : storage) argv.push_back(s.c_str());

        std::string error;
        BOOST_REQUIRE(args.ParseParameters(static_cast<int>(argv.size()), argv.data(), error));
        InitRPCWhitelist(args);
    }

    UniValue Exec(std::string_view json_req, std::string user, HTTPStatusCode& status)
    {
        JSONRPCClient client;
        client.authUser = std::move(user);
        return ExecuteHTTPRPC(ReadJSON(json_req), client, status);
    }

private:
    CRPCCommand m_cmd_ok;
    CRPCCommand m_cmd_side_effect;
    CRPCCommand m_cmd_fail_rpc;
    CRPCCommand m_cmd_fail_exc;
    std::vector<const CRPCCommand*> m_commands{&m_cmd_ok, &m_cmd_side_effect, &m_cmd_fail_rpc, &m_cmd_fail_exc};
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(httprpc_tests, HTTPRPCTestingSetup)

BOOST_AUTO_TEST_CASE(httprpc_single_requests)
{
    HTTPStatusCode status{HTTP_OK};

    // Top-level non-object values return HTTP 500 with RPC_PARSE_ERROR.
    for (const std::string_view body : {"123", "\"str\"", "null", "true"}) {
        const UniValue reply{Exec(body, "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_INTERNAL_SERVER_ERROR);
        BOOST_CHECK_EQUAL(reply.write(), R"({"result":null,"error":{"code":-32700,"message":"Top-level object parse error"},"id":null})");
    }

    // Legacy 1.x success and error status mappings.
    {
        const UniValue reply{Exec(R"({"method":"httprpc_ok","id":1})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"result":42,"error":null,"id":1})");
    }
    {
        const UniValue reply{Exec(R"({"method":"no_such_method","id":2})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_NOT_FOUND);
        BOOST_CHECK_EQUAL(reply["error"]["code"].getInt<int>(), RPC_METHOD_NOT_FOUND);
    }
    {
        const UniValue reply{Exec(R"({"id":3})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_BAD_REQUEST);
        BOOST_CHECK_EQUAL(reply["error"]["code"].getInt<int>(), RPC_INVALID_REQUEST);
    }
    {
        const UniValue reply{Exec(R"({"method":"httprpc_fail_rpc","id":4})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_INTERNAL_SERVER_ERROR);
        BOOST_CHECK_EQUAL(reply["error"]["code"].getInt<int>(), RPC_INVALID_PARAMETER);
    }
    {
        const UniValue reply{Exec(R"({"method":"httprpc_fail_exc","id":5})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_INTERNAL_SERVER_ERROR);
        BOOST_CHECK_EQUAL(reply["error"]["code"].getInt<int>(), RPC_MISC_ERROR);
        BOOST_CHECK_EQUAL(reply["error"]["message"].get_str(), "unexpected boom");
    }

    // JSON-RPC 2.0 success, error (always HTTP 200), malformed no-id, and notifications (HTTP 204).
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_ok","id":"a"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","result":42,"id":"a"})");
    }
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_fail_rpc","id":"b"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","error":{"code":-8,"message":"bad param"},"id":"b"})");
    }
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_fail_exc","id":"c"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","error":{"code":-1,"message":"unexpected boom"},"id":"c"})");
    }
    {
        // Malformed 2.0 request without "id" is not a notification and gets HTTP 200 with "id": null.
        const UniValue reply{Exec(R"({"jsonrpc":"2.0"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","error":{"code":-32600,"message":"Missing method"},"id":null})");
    }
    {
        // Valid 2.0 notification runs and returns HTTP 204 with null reply.
        side_effect_count = 0;
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_side_effect"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_NO_CONTENT);
        BOOST_CHECK(reply.isNull());
        BOOST_CHECK_EQUAL(side_effect_count, 1);
    }
    {
        // Failing 2.0 notification still returns HTTP 204 with null reply.
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_fail_rpc"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_NO_CONTENT);
        BOOST_CHECK(reply.isNull());
    }
}

BOOST_AUTO_TEST_CASE(httprpc_whitelist_single)
{
    HTTPStatusCode status{HTTP_OK};

    SetWhitelist({"alice:httprpc_ok"}, /*default_deny=*/false);
    // Permitted call for alice.
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_ok","id":1})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","result":42,"id":1})");
    }
    // Denied 1.x call without id and with id -> HTTP 403 + RPC_METHOD_NOT_PERMITTED.
    {
        const UniValue reply{Exec(R"({"method":"httprpc_side_effect"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_FORBIDDEN);
        BOOST_CHECK_EQUAL(reply.write(), R"({"result":null,"error":{"code":-38,"message":"User is not permitted to call method 'httprpc_side_effect'"}})");
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }
    {
        const UniValue reply{Exec(R"({"method":"httprpc_side_effect","id":"req1"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_FORBIDDEN);
        BOOST_CHECK_EQUAL(reply.write(), R"({"result":null,"error":{"code":-38,"message":"User is not permitted to call method 'httprpc_side_effect'"},"id":"req1"})");
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }
    // Denied 2.0 request -> HTTP 200; denied 2.0 notification -> HTTP 204, no execution.
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_side_effect","id":2})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","error":{"code":-38,"message":"User is not permitted to call method 'httprpc_side_effect'"},"id":2})");
    }
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_side_effect"})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_NO_CONTENT);
        BOOST_CHECK(reply.isNull());
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }
    // Unlisted user bob allowed when -rpcwhitelistdefault=0.
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_ok","id":3})", "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply["result"].getInt<int>(), 42);
    }

    // Multiple entries for the same user intersect; omitted -rpcwhitelistdefault defaults to 1.
    SetWhitelist({"alice:httprpc_ok,httprpc_side_effect", "alice:httprpc_ok"});
    {
        const UniValue ok_reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_ok","id":1})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(ok_reply["result"].getInt<int>(), 42);

        const UniValue denied_reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_side_effect","id":2})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(denied_reply["error"]["code"].getInt<int>(), RPC_METHOD_NOT_PERMITTED);
    }
    // Unlisted user bob denied all methods when implicit -rpcwhitelistdefault=1 is active.
    {
        const UniValue reply{Exec(R"({"method":"httprpc_ok","id":1})", "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_FORBIDDEN);
        BOOST_CHECK_EQUAL(reply.write(), R"({"result":null,"error":{"code":-38,"message":"User is not permitted to call any methods"},"id":1})");
    }
    // Malformed single requests for a default-denied user still get parse errors, not -38.
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0"})", "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"({"jsonrpc":"2.0","error":{"code":-32600,"message":"Missing method"},"id":null})");
    }
    {
        const UniValue reply{Exec("123", "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_INTERNAL_SERVER_ERROR);
        BOOST_CHECK_EQUAL(reply["error"]["code"].getInt<int>(), RPC_PARSE_ERROR);
    }

    // Re-calling InitRPCWhitelist() clears previous entries.
    SetWhitelist({}, /*default_deny=*/false);
    {
        const UniValue reply{Exec(R"({"jsonrpc":"2.0","method":"httprpc_side_effect","id":1})", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply["result"].getInt<int>(), 1);
    }
}

BOOST_AUTO_TEST_CASE(httprpc_whitelist_batches)
{
    HTTPStatusCode status{HTTP_OK};
    SetWhitelist({"alice:httprpc_ok,httprpc_side_effect"});

    // Empty batch returns HTTP 200 and [] even for a default-denied user.
    {
        const UniValue reply{Exec("[]", "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), "[]");
    }

    // Permitted batch runs all elements (including notifications) and omits notification replies.
    {
        side_effect_count = 0;
        const UniValue reply{Exec(R"([{"jsonrpc":"2.0","method":"httprpc_side_effect"},{"jsonrpc":"2.0","method":"httprpc_ok","id":1}])", "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"([{"jsonrpc":"2.0","result":42,"id":1}])");
        BOOST_CHECK_EQUAL(side_effect_count, 1);
    }

    // Refused batch atomicity: neither regular requests nor notifications execute.
    {
        side_effect_count = 0;
        const UniValue reply{Exec(
            R"([{"jsonrpc":"2.0","method":"httprpc_side_effect","id":0},{"jsonrpc":"2.0","method":"httprpc_side_effect"},{"jsonrpc":"2.0","method":"denied_rpc"}])",
            "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(),
            R"([{"jsonrpc":"2.0","error":{"code":-39,"message":"Not executed because the batch includes methods the user is not permitted to call: 'denied_rpc'"},"id":0}])");
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }

    // All-notification refused batch returns HTTP 204 and executes nothing.
    {
        side_effect_count = 0;
        const UniValue reply{Exec(
            R"([{"jsonrpc":"2.0","method":"httprpc_side_effect"},{"jsonrpc":"2.0","method":"denied_rpc"}])",
            "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_NO_CONTENT);
        BOOST_CHECK(reply.isNull());
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }

    // Duplicate "method" keys: first key wins consistently in both whitelist check and parse().
    {
        side_effect_count = 0;
        const UniValue reply{Exec(
            R"([{"jsonrpc":"2.0","method":"denied_rpc","method":"httprpc_side_effect","id":0},{"jsonrpc":"2.0","method":"httprpc_side_effect","id":1}])",
            "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply[0]["error"]["code"].getInt<int>(), RPC_METHOD_NOT_PERMITTED);
        BOOST_CHECK_EQUAL(reply[1]["error"]["code"].getInt<int>(), RPC_REQUEST_NOT_EXECUTED);
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }
    {
        side_effect_count = 0;
        const UniValue reply{Exec(
            R"([{"jsonrpc":"2.0","method":"httprpc_side_effect","method":"denied_rpc","id":0}])",
            "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"([{"jsonrpc":"2.0","result":1,"id":0}])");
        BOOST_CHECK_EQUAL(side_effect_count, 1);
    }

    // Malformed batch elements alongside denied requests report parse errors without executing allowed elements.
    {
        side_effect_count = 0;
        const UniValue reply{Exec(
            R"(["bad",{"jsonrpc":"2.0","method":123,"id":0},{"jsonrpc":"2.0","method":"denied_rpc","params":123},{"jsonrpc":"2.0","method":"httprpc_side_effect","id":1}])",
            "alice", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_REQUIRE_EQUAL(reply.size(), 4U);
        BOOST_CHECK_EQUAL(reply[0]["error"]["code"].getInt<int>(), RPC_INVALID_REQUEST);
        BOOST_CHECK_EQUAL(reply[1]["error"]["code"].getInt<int>(), RPC_INVALID_REQUEST);
        BOOST_CHECK_EQUAL(reply[2].write(), R"({"jsonrpc":"2.0","error":{"code":-32600,"message":"Params must be an array or object"},"id":null})");
        BOOST_CHECK_EQUAL(reply[3]["error"]["code"].getInt<int>(), RPC_REQUEST_NOT_EXECUTED);
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }

    // All-denied batch for a default-denied user returns -38 for every non-notification element.
    {
        const UniValue reply{Exec(
            R"([{"jsonrpc":"2.0","method":"httprpc_ok","id":0},{"jsonrpc":"2.0","method":"httprpc_side_effect"}])",
            "bob", status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_CHECK_EQUAL(reply.write(), R"([{"jsonrpc":"2.0","error":{"code":-38,"message":"User is not permitted to call any methods"},"id":0}])");
        BOOST_CHECK_EQUAL(side_effect_count, 0);
    }
}

BOOST_AUTO_TEST_CASE(httprpc_not_executed_message_bounds)
{
    SetWhitelist({"alice:httprpc_ok"});
    const std::string prefix{"Not executed because the batch includes methods the user is not permitted to call: "};

    auto run_denied_methods = [&](const std::vector<std::string>& denied_methods) {
        UniValue batch{UniValue::VARR};
        UniValue allowed{UniValue::VOBJ};
        allowed.pushKV("jsonrpc", "2.0");
        allowed.pushKV("method", "httprpc_ok");
        allowed.pushKV("id", 0);
        batch.push_back(std::move(allowed));
        for (size_t i{0}; i < denied_methods.size(); ++i) {
            UniValue req{UniValue::VOBJ};
            req.pushKV("jsonrpc", "2.0");
            req.pushKV("method", denied_methods[i]);
            req.pushKV("id", static_cast<int>(i + 1));
            batch.push_back(std::move(req));
        }
        JSONRPCClient client;
        client.authUser = "alice";
        HTTPStatusCode status{HTTP_OK};
        const UniValue reply{ExecuteHTTPRPC(batch, client, status)};
        BOOST_CHECK_EQUAL(status, HTTP_OK);
        BOOST_REQUIRE_EQUAL(reply.size(), denied_methods.size() + 1);
        BOOST_CHECK_EQUAL(reply[0]["error"]["code"].getInt<int>(), RPC_REQUEST_NOT_EXECUTED);
        return reply[0]["error"]["message"].get_str();
    };

    // Deduplication, insertion order, and 3-method cap.
    BOOST_CHECK_EQUAL(
        run_denied_methods({"m1", "m2", "m1", "m3", "m4", "m5", "m4"}),
        prefix + "'m1', 'm2', 'm3' and 2 more");

    // Exact 64-byte ASCII boundary and singular/plural long-name fallbacks.
    const std::string len64(64, 'a');
    const std::string len65(65, 'b');
    const std::string len65_2(65, 'c');
    BOOST_CHECK_EQUAL(run_denied_methods({len64}), prefix + "'" + len64 + "'");
    BOOST_CHECK_EQUAL(run_denied_methods({len65}), prefix + "1 method with a long name");
    BOOST_CHECK_EQUAL(run_denied_methods({len65, len65_2}), prefix + "2 methods with long names");

    // JSON-escaped length bounds: 6x control bytes (including NUL and 0x7f),
    // 2x short escapes (\b\t\n\f\r"\\), and 1x non-ASCII UTF-8 bytes (>= 0x80).
    for (const char ctrl : {'\x00', '\x01', '\x0b', '\x1f', '\x7f'}) {
        const std::string fit{std::string(10, ctrl) + "abcd"};       // 10 * 6 + 4 = 64
        const std::string over{std::string(10, ctrl) + "abcde"};     // 10 * 6 + 5 = 65
        BOOST_CHECK_EQUAL(run_denied_methods({fit}), prefix + "'" + fit + "'");
        BOOST_CHECK_EQUAL(run_denied_methods({over}), prefix + "1 method with a long name");
    }
    for (const char esc2 : {'\b', '\t', '\n', '\f', '\r', '"', '\\'}) {
        const std::string fit(32, esc2);   // 32 * 2 = 64
        const std::string over(33, esc2);  // 33 * 2 = 66
        BOOST_CHECK_EQUAL(run_denied_methods({fit}), prefix + "'" + fit + "'");
        BOOST_CHECK_EQUAL(run_denied_methods({over}), prefix + "1 method with a long name");
    }
    // Non-ASCII bytes (>= 0x80) are emitted verbatim by UniValue (1 byte each, no signed-char sign extension).
    const std::string utf8_64(64, '\xc3');
    const std::string utf8_65(65, '\xc3');
    BOOST_CHECK_EQUAL(run_denied_methods({utf8_64}), prefix + "'" + utf8_64 + "'");
    BOOST_CHECK_EQUAL(run_denied_methods({utf8_65}), prefix + "1 method with a long name");

    // Three 64-byte control-char denied methods must not expand into the repeated -39 error.
    BOOST_CHECK_EQUAL(
        run_denied_methods({std::string(64, '\x01'), std::string(64, '\x02'), std::string(64, '\x03')}),
        prefix + "3 methods with long names");
}

BOOST_AUTO_TEST_SUITE_END()
