#!/usr/bin/env python3
# Copyright (c) 2026-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test deprecation of wallet RBF RPCs and startup options."""
from test_framework.address import ADDRESS_BCRT1_UNSPENDABLE
from test_framework.messages import MAX_BIP125_RBF_SEQUENCE
from test_framework.util import assert_equal, assert_greater_than, assert_raises_rpc_error
from test_framework.test_framework import BitcoinTestFramework

DEPRECATED_RPC_MESSAGE = "Deprecated \"replaceable\" argument passed. Run with -deprecatedrpc=bip125 startup option to use it."

'''
This test exercises the deprecatedrpc=bip125 flag and deprecated -walletrbf options
and should be removed when the options are removed post deprecation.
'''
class WalletDeprecatedRBFTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [[]]
        self.uses_wallet = None

    def run_test(self):
        self.log.info("Test without and with -deprecatedrpc=bip125 and -walletrbf startup options")
        node = self.nodes[0]
        wallet_compiled = self.is_wallet_compiled()

        def check_rbf_signalling(inputs, rbf_signalling=True):
            assert_greater_than(len(inputs), 0)
            for txin in inputs:
                if rbf_signalling:
                    assert_equal(txin["sequence"], MAX_BIP125_RBF_SEQUENCE)
                else:
                    assert_greater_than(txin["sequence"], MAX_BIP125_RBF_SEQUENCE)

        dummy_txid = "0" * 64
        dummy_inputs = [{"txid": dummy_txid, "vout": 0}]
        dummy_non_rbf_inputs = [{"txid": dummy_txid, "vout": 0, "sequence": MAX_BIP125_RBF_SEQUENCE + 1}]
        dummy_outputs = [{ADDRESS_BCRT1_UNSPENDABLE: 1}]

        # Non-wallet RPC deprecation checks (run in both wallet and --disable-wallet builds)
        for replaceable in (True, False):
            assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, node.createrawtransaction, inputs=dummy_inputs, outputs=dummy_outputs, replaceable=replaceable)
            assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, node.createpsbt, inputs=dummy_inputs, outputs=dummy_outputs, replaceable=replaceable)

        # Deprecation check must precede ConstructTransaction's sequence contradiction check
        assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, node.createrawtransaction, dummy_non_rbf_inputs, dummy_outputs, 0, True)
        assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, node.createpsbt, dummy_non_rbf_inputs, dummy_outputs, 0, True)

        # Positional null and explicit non-RBF sequences continue to work without -deprecatedrpc=bip125
        raw_tx = node.createrawtransaction(dummy_non_rbf_inputs, dummy_outputs, 0, None, 2)
        assert_equal(node.decoderawtransaction(raw_tx)["vin"][0]["sequence"], MAX_BIP125_RBF_SEQUENCE + 1)
        psbt = node.createpsbt(dummy_non_rbf_inputs, dummy_outputs, 0, None, 2)
        assert_equal(node.decodepsbt(psbt)["inputs"][0]["sequence"], MAX_BIP125_RBF_SEQUENCE + 1)

        if wallet_compiled:
            node.createwallet("deprecated_optinrbf")
            wallet = node.get_wallet_rpc("deprecated_optinrbf")
            self.generatetoaddress(node, nblocks=105, address=wallet.getnewaddress(), sync_fun=self.no_op)

            def get_largest_unspent():
                unspents = wallet.listunspent()
                assert_greater_than(len(unspents), 0)
                return max(unspents, key=lambda unspent: unspent["amount"])

            def assert_rbf_signalling_in_wallet_tx(tx_id, rbf_signalling=True):
                wallet_mempool_tx = wallet.gettransaction(tx_id)
                assert_equal("bip125-replaceable" in wallet_mempool_tx, True)
                if rbf_signalling:
                    assert_equal(wallet_mempool_tx["bip125-replaceable"], "yes")
                else:
                    assert_equal(wallet_mempool_tx["bip125-replaceable"], "no")

            send_rpcs = [
                lambda replaceable: wallet.send(outputs=[{wallet.getnewaddress(): 1}], options={"replaceable": replaceable})["txid"],
                lambda replaceable: wallet.sendtoaddress(address=wallet.getnewaddress(), amount=1, replaceable=replaceable),
                lambda replaceable: wallet.sendmany(amounts={wallet.getnewaddress(): 1, wallet.getnewaddress(): 1}, replaceable=replaceable),
                lambda replaceable: wallet.sendall(recipients=[wallet.getnewaddress()], replaceable=replaceable)["txid"],
            ]

            unspent = get_largest_unspent()
            unfunded_raw_tx = node.createrawtransaction([], [{wallet.getnewaddress(): 1}])
            non_rbf_inputs = [{"txid": unspent["txid"], "vout": unspent["vout"], "sequence": MAX_BIP125_RBF_SEQUENCE + 1}]

            # Check deprecated replaceable argument rejection across all wallet RPCs
            for replaceable in (True, False):
                for rpc in send_rpcs:
                    assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, rpc, replaceable)

            for replaceable in (True, False, None):
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.fundrawtransaction, unfunded_raw_tx, {"replaceable": replaceable})
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.walletcreatefundedpsbt, [], [{wallet.getnewaddress(): 1}], 0, {"replaceable": replaceable})
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.send, outputs=[{wallet.getnewaddress(): 1}], options={"replaceable": replaceable})
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.sendall, recipients=[wallet.getnewaddress()], options={"replaceable": replaceable})
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.bumpfee, dummy_txid, {"replaceable": replaceable})
                assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.psbtbumpfee, dummy_txid, {"replaceable": replaceable})

            # Deprecation check must run before ConstructTransaction in send, sendall, and walletcreatefundedpsbt
            assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.send, outputs=[{wallet.getnewaddress(): 1}], options={"inputs": non_rbf_inputs, "replaceable": True})
            assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.sendall, recipients=[wallet.getnewaddress()], options={"inputs": non_rbf_inputs, "replaceable": True})
            assert_raises_rpc_error(-32, DEPRECATED_RPC_MESSAGE, wallet.walletcreatefundedpsbt, inputs=non_rbf_inputs, outputs=[{wallet.getnewaddress(): 1}], options={"replaceable": True})

            # Explicit non-RBF input sequences still work without passing deprecated replaceable
            res_send = wallet.send(outputs=[{wallet.getnewaddress(): 1}], options={"inputs": non_rbf_inputs, "add_to_wallet": False})
            assert_equal([txin["sequence"] for txin in node.decoderawtransaction(res_send["hex"])["vin"]], [MAX_BIP125_RBF_SEQUENCE + 1])
            res_sendall = wallet.sendall(recipients=[wallet.getnewaddress()], options={"inputs": non_rbf_inputs, "add_to_wallet": False})
            assert_equal([txin["sequence"] for txin in node.decoderawtransaction(res_sendall["hex"])["vin"]], [MAX_BIP125_RBF_SEQUENCE + 1])
            res_psbt = wallet.walletcreatefundedpsbt(inputs=non_rbf_inputs, outputs=[{wallet.getnewaddress(): 1}])
            assert_equal([txin["sequence"] for txin in node.decodepsbt(res_psbt["psbt"])["inputs"]], [MAX_BIP125_RBF_SEQUENCE + 1])

        # Restart the node with deprecated startup options
        restart_args = ["-deprecatedrpc=bip125"]
        if wallet_compiled:
            restart_args.extend(["-walletrbf=0", "-wallet=deprecated_optinrbf"])
        self.restart_node(0, extra_args=restart_args)

        # Test sequence mismatch and replaceable toggling for non-wallet RPCs
        assert_raises_rpc_error(-8, "Invalid parameter combination: Sequence number(s) contradict replaceable option",
                                node.createrawtransaction, dummy_non_rbf_inputs, {}, 0, True)
        assert_raises_rpc_error(-8, "Invalid parameter combination: Sequence number(s) contradict replaceable option",
                                node.createpsbt, dummy_non_rbf_inputs, {}, 0, True)
        for replaceable in (False, True):
            raw_tx_hex = node.createrawtransaction(inputs=dummy_inputs, outputs=dummy_outputs, replaceable=replaceable)
            check_rbf_signalling(node.decoderawtransaction(raw_tx_hex)["vin"], rbf_signalling=replaceable)
            psbt_encoded = node.createpsbt(inputs=dummy_inputs, outputs=dummy_outputs, replaceable=replaceable)
            check_rbf_signalling(node.decodepsbt(psbt_encoded)["inputs"], rbf_signalling=replaceable)

        if not wallet_compiled:
            return

        wallet = node.get_wallet_rpc("deprecated_optinrbf")

        # Test sequence mismatch when replaceable=True is explicitly enabled via -deprecatedrpc=bip125
        assert_raises_rpc_error(-8, "Invalid parameter combination: Sequence number(s) contradict replaceable option",
                                wallet.send, outputs=[{wallet.getnewaddress(): 1}], options={"inputs": non_rbf_inputs, "replaceable": True})
        assert_raises_rpc_error(-8, "Invalid parameter combination: Sequence number(s) contradict replaceable option",
                                wallet.sendall, recipients=[wallet.getnewaddress()], options={"inputs": non_rbf_inputs, "replaceable": True})
        assert_raises_rpc_error(-8, "Invalid parameter combination: Sequence number(s) contradict replaceable option",
                                wallet.walletcreatefundedpsbt, inputs=non_rbf_inputs, outputs=[{wallet.getnewaddress(): 1}], options={"replaceable": True})

        # Test fundrawtransaction and bumpfee RPCs with both replaceable=False and replaceable=True
        for replaceable in (False, True):
            unfunded_raw_tx = node.createrawtransaction([], [{wallet.getnewaddress(): 1}])
            funded_tx_hex = wallet.fundrawtransaction(unfunded_raw_tx, {"replaceable": replaceable})["hex"]
            check_rbf_signalling(node.decoderawtransaction(funded_tx_hex)["vin"], rbf_signalling=replaceable)

        signed_tx_hex = wallet.signrawtransactionwithwallet(funded_tx_hex)["hex"]
        sent_tx_id = wallet.sendrawtransaction(signed_tx_hex)
        assert_rbf_signalling_in_wallet_tx(sent_tx_id, True)
        bumped_tx_details = wallet.bumpfee(sent_tx_id, replaceable=False)
        assert_greater_than(bumped_tx_details["fee"], bumped_tx_details["origfee"])
        assert_rbf_signalling_in_wallet_tx(bumped_tx_details["txid"], False)
        bumped_tx_details = wallet.bumpfee(bumped_tx_details["txid"], replaceable=True)
        assert_greater_than(bumped_tx_details["fee"], bumped_tx_details["origfee"])
        assert_rbf_signalling_in_wallet_tx(bumped_tx_details["txid"], True)
        self.generate(node, 1, sync_fun=self.no_op)

        # Test walletcreatefundedpsbt (both pre-included and newly funded inputs) and psbtbumpfee
        unspent = get_largest_unspent()
        inputs = [{"txid": unspent["txid"], "vout": unspent["vout"]}]
        for replaceable in (False, True):
            funded_psbt_encoded = wallet.walletcreatefundedpsbt(
                inputs=inputs,
                outputs=[{wallet.getnewaddress(): unspent["amount"] + 1}],
                options={"replaceable": replaceable, "add_inputs": True},
            )["psbt"]
            decoded_inputs = node.decodepsbt(funded_psbt_encoded)["inputs"]
            assert_greater_than(len(decoded_inputs), 1)
            check_rbf_signalling(decoded_inputs, rbf_signalling=replaceable)

        funded_psbt_encoded = wallet.walletcreatefundedpsbt(inputs=inputs, outputs=[{wallet.getnewaddress(): 1}], replaceable=False)["psbt"]
        check_rbf_signalling(node.decodepsbt(funded_psbt_encoded)["inputs"], rbf_signalling=False)
        signed_tx_hex = wallet.walletprocesspsbt(funded_psbt_encoded)["hex"]
        sent_tx_id = wallet.sendrawtransaction(signed_tx_hex)
        assert_rbf_signalling_in_wallet_tx(sent_tx_id, False)

        for replaceable in (False, True):
            bumped_tx_details = wallet.psbtbumpfee(sent_tx_id, replaceable=replaceable)
            assert_greater_than(bumped_tx_details["fee"], bumped_tx_details["origfee"])
            check_rbf_signalling(node.decodepsbt(bumped_tx_details["psbt"])["inputs"], rbf_signalling=replaceable)
            signed_bumped_tx_hex = wallet.walletprocesspsbt(bumped_tx_details["psbt"])["hex"]
            sent_tx_id = wallet.sendrawtransaction(signed_bumped_tx_hex)
            assert_rbf_signalling_in_wallet_tx(sent_tx_id, replaceable)
        self.generate(node, 1, sync_fun=self.no_op)

        # Test send RPCs
        for replaceable in (False, True):
            for rpc in send_rpcs:
                sent_tx_id = rpc(replaceable)
                assert_rbf_signalling_in_wallet_tx(sent_tx_id, replaceable)
                self.generate(node, 1, sync_fun=self.no_op)

        self.stop_node(0, expected_stderr="Warning: -walletrbf is deprecated and will be fully removed in the next release.")


if __name__ == '__main__':
    WalletDeprecatedRBFTest(__file__).main()
