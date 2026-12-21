#!/usr/bin/env python3
# Copyright (c) 2017-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Test that the wallet resends transactions periodically."""
import time

from test_framework.blocktools import (
    create_block,
)
from test_framework.messages import DEFAULT_MEMPOOL_EXPIRY_HOURS
from test_framework.p2p import P2PTxInvStore
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
)

# 36 hours is the upper limit of the resend timer, see CWallet::SetNextResend()
RESEND_TIMER_LIMIT = 36 * 60 * 60


class ResendWalletTransactionsTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.noban_tx_relay = True  # Needed due to mocktime

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def setup_network(self):
        self.setup_nodes()  # Don't connect nodes

    def test_manual_rebroadcast(self):
        self.log.info("Testing manual rebroadcast")
        node = self.nodes[0]
        node.createwallet("manual")
        wallet = node.get_wallet_rpc("manual")
        def_wallet = node.get_wallet_rpc(self.default_wallet_name)

        # Fund manual wallet with several confirmed UTXOs.
        for _ in range(4):
            def_wallet.sendtoaddress(wallet.getnewaddress(), 1)
        self.generate(node, 1, sync_fun=self.no_op)

        # 1. Rebroadcast unconfirmed in-mempool received and sent transactions.
        # Omit syncwithvalidationinterfacequeue() to exercise BlockUntilSyncedToCurrentChain().
        txid1 = def_wallet.sendtoaddress(wallet.getnewaddress(), 1)
        wtxid1 = def_wallet.gettransaction(txid1)["wtxid"]
        txid2 = wallet.sendtoaddress(def_wallet.getnewaddress(), 0.5)
        wtxid2 = wallet.gettransaction(txid2)["wtxid"]

        peer = node.add_p2p_connection(P2PTxInvStore())

        with node.assert_debug_log(expected_msgs=[
            f"Submitting wtx {txid1} to mempool and for broadcast to peers",
            f"Submitting wtx {txid2} to mempool and for broadcast to peers",
        ]):
            assert_equal(wallet.rebroadcastwallettx(txid1), None)
            assert_equal(wallet.rebroadcastwallettx(txid2), None)
            peer.wait_for_broadcast([wtxid1, wtxid2])

        # 2. Invalid and non-wallet txids.
        unknown_txid = "00" * 32
        assert_raises_rpc_error(-8, f"{unknown_txid} not in wallet", wallet.rebroadcastwallettx, unknown_txid)
        assert_raises_rpc_error(-8, "txid must be of length 64 (not 4, for 'abcd')", wallet.rebroadcastwallettx, "abcd")
        assert_raises_rpc_error(-8, "txid must be hexadecimal string", wallet.rebroadcastwallettx, "zz" * 32)

        # 3. Coinbase transaction is ineligible.
        cb_txid = next(tx["txid"] for tx in def_wallet.listrawtransactions(1000) if tx.get("generated"))
        assert_raises_rpc_error(-8, f"{cb_txid} is not eligible to be broadcast, transaction is a coinbase", def_wallet.rebroadcastwallettx, cb_txid)

        # 4. Confirmed transactions are ineligible immediately after a block is mined.
        self.generate(node, 1, sync_fun=self.no_op)
        assert_raises_rpc_error(-8, f"{txid1} is not eligible to be broadcast, transaction is confirmed", wallet.rebroadcastwallettx, txid1)
        assert_raises_rpc_error(-8, f"{txid2} is not eligible to be broadcast, transaction is confirmed", wallet.rebroadcastwallettx, txid2)

        # 5. RBF-replaced transaction is ineligible while replacement is in mempool,
        # while the replacement itself is eligible; once replacement confirms, original is conflicted.
        bump_orig = wallet.sendtoaddress(def_wallet.getnewaddress(), 0.2)
        bump_txid = wallet.bumpfee(bump_orig)["txid"]
        bump_wtxid = wallet.gettransaction(bump_txid)["wtxid"]
        assert_raises_rpc_error(
            -8,
            f"{bump_orig} is not eligible to be broadcast, transaction is replaced by {bump_txid}",
            wallet.rebroadcastwallettx,
            bump_orig,
        )
        peer_bump = node.add_p2p_connection(P2PTxInvStore())
        assert_equal(wallet.rebroadcastwallettx(bump_txid), None)
        peer_bump.wait_for_broadcast([bump_wtxid])

        self.generate(node, 1, sync_fun=self.no_op)
        assert_raises_rpc_error(-8, f"{bump_orig} is not eligible to be broadcast, transaction is conflicted", wallet.rebroadcastwallettx, bump_orig)

        # 6. Evicted (not-in-mempool) transactions: abandoned tx, missing-parent rejection,
        # and manual recovery rebroadcast back into mempool and to peers.
        utxo_parent, utxo_abandon = [u for u in wallet.listunspent() if u["amount"] >= 0.5][:2]
        parent_addr = wallet.getnewaddress()
        evict_parent = wallet.send(outputs=[{parent_addr: 0.4}], inputs=[utxo_parent])["txid"]
        evict_parent_info = wallet.gettransaction(evict_parent, verbose=True)
        evict_parent_wtxid = evict_parent_info["wtxid"]
        parent_vout = next(
            o["n"] for o in evict_parent_info["decoded"]["vout"]
            if o["scriptPubKey"]["address"] == parent_addr
        )
        evict_child = wallet.send(
            outputs=[{def_wallet.getnewaddress(): 0.3}],
            inputs=[{"txid": evict_parent, "vout": parent_vout}],
        )["txid"]
        evict_child_wtxid = wallet.gettransaction(evict_child)["wtxid"]
        abandon_tx = wallet.send(outputs=[{def_wallet.getnewaddress(): 0.2}], inputs=[utxo_abandon])["txid"]

        # Advance mocktime past mempool expiry and submit an unrelated tx to trigger eviction.
        entry_time = max(
            node.getmempoolentry(evict_parent)["time"],
            node.getmempoolentry(evict_child)["time"],
            node.getmempoolentry(abandon_tx)["time"],
        )
        node.setmocktime(entry_time + 60 * 60 * DEFAULT_MEMPOOL_EXPIRY_HOURS + 5)
        def_wallet.sendtoaddress(def_wallet.getnewaddress(), 0.1)
        for evicted in (evict_parent, evict_child, abandon_tx):
            assert_raises_rpc_error(-5, "Transaction not in mempool", node.getmempoolentry, evicted)

        # Abandoned transaction is ineligible.
        wallet.abandontransaction(abandon_tx)
        assert_raises_rpc_error(-8, f"{abandon_tx} is not eligible to be broadcast, transaction is abandoned", wallet.rebroadcastwallettx, abandon_tx)

        # Evicted child fails with mempool rejection before parent is resubmitted.
        assert_raises_rpc_error(-1, "bad-txns-inputs-missingorspent", wallet.rebroadcastwallettx, evict_child)

        # Manually rebroadcasting evicted parent and child restores them to mempool and broadcasts to peers.
        peer_evicted = node.add_p2p_connection(P2PTxInvStore())
        with node.assert_debug_log(expected_msgs=[
            f"Submitting wtx {evict_parent} to mempool and for broadcast to peers",
            f"Submitting wtx {evict_child} to mempool and for broadcast to peers",
        ]):
            assert_equal(wallet.rebroadcastwallettx(evict_parent), None)
            assert_equal(wallet.rebroadcastwallettx(evict_child), None)
            peer_evicted.wait_for_broadcast([evict_parent_wtxid, evict_child_wtxid])
        node.getmempoolentry(evict_parent)
        node.getmempoolentry(evict_child)

        # 7. Wallet broadcast disabled (-walletbroadcast=0) and non-empty TransactionErrorString
        # propagation on -maxtxfee rejection.
        node1 = self.nodes[1]
        high_fee_txid = node1.sendtoaddress(address=node1.getnewaddress(), amount=0.5, fee_rate=500)

        self.restart_node(1, extra_args=[f"-mocktime={node1.mocktime}", "-persistmempool=0", "-walletbroadcast=0"])
        assert_raises_rpc_error(-5, "Transaction not in mempool", node1.getmempoolentry, high_fee_txid)
        assert_raises_rpc_error(-1, "Wallet broadcast is disabled", node1.rebroadcastwallettx, high_fee_txid)

        self.restart_node(1, extra_args=[f"-mocktime={node1.mocktime}", "-persistmempool=0", "-maxtxfee=0.0001"])
        assert_raises_rpc_error(-5, "Transaction not in mempool", node1.getmempoolentry, high_fee_txid)
        assert_raises_rpc_error(-1, "Fee exceeds maximum configured by user (maxtxfee)", node1.rebroadcastwallettx, high_fee_txid)

    def run_test(self):
        node = self.nodes[0]  # alias

        peer_first = node.add_p2p_connection(P2PTxInvStore())

        self.log.info("Create a new transaction and wait until it's broadcast")
        parent_utxo, indep_utxo = node.listunspent()[:2]
        addr = node.getnewaddress()
        txid = node.send(outputs=[{addr: 1}], inputs=[parent_utxo])["txid"]

        # Can take a few seconds due to transaction trickling
        peer_first.wait_for_broadcast([txid])

        # Add a second peer since txs aren't rebroadcast to the same peer (see m_tx_inventory_known_filter)
        peer_second = node.add_p2p_connection(P2PTxInvStore())

        self.log.info("Create a block")
        # Create and submit a block without the transaction.
        # Transactions are only rebroadcast if there has been a block at least five minutes
        # after the last time we tried to broadcast. Use mocktime and give an extra minute to be sure.
        block_time = int(time.time()) + 6 * 60
        node.setmocktime(block_time)
        block = create_block(int(node.getbestblockhash(), 16), height=node.getblockcount() + 1, ntime=block_time)
        block.solve()
        node.submitblock(block.serialize().hex())

        # Set correct m_best_block_time, which is used in ResubmitWalletTransactions
        node.syncwithvalidationinterfacequeue()
        now = int(time.time())

        # Transaction should not be rebroadcast within first 12 hours
        # Leave 2 mins for buffer
        twelve_hrs = 12 * 60 * 60
        two_min = 2 * 60
        node.setmocktime(now + twelve_hrs - two_min)
        node.mockscheduler(60)  # Tell scheduler to call MaybeResendWalletTxs now
        assert_equal(int(txid, 16) in peer_second.get_invs(), False)

        self.log.info("Bump time & check that transaction is rebroadcast")
        # Transaction should be rebroadcast approximately 24 hours in the future,
        # but can range from 12-36. So bump 36 hours to be sure.
        with node.assert_debug_log(['resubmit 1 unconfirmed transactions']):
            node.setmocktime(now + RESEND_TIMER_LIMIT)
            # Tell scheduler to call MaybeResendWalletTxs now.
            node.mockscheduler(60)
            peer_second.wait_for_broadcast([txid])

        self.log.info("Chain of unconfirmed not-in-mempool txs are rebroadcast")
        # We cannot predict the ordering in mapWallet of parent and child, so
        # try a few times to get both.
        evict_time = 0
        for _ in range(10):
            child_inputs = [{"txid": txid, "vout": 0}]
            child_txid = node.sendall(recipients=[addr], inputs=child_inputs)["txid"]
            # Get the child tx's info for manual bumping
            entry_time = node.getmempoolentry(child_txid)["time"]

            # tx must be at least 5 minutes older than the last block to be rebroadcast
            block_time = entry_time + 5 * 60 + 1
            node.setmocktime(block_time)
            block = create_block(int(node.getbestblockhash(), 16), height=node.getblockcount() + 1, ntime=block_time)
            block.solve()
            node.submitblock(block.serialize().hex())
            # Set correct m_best_block_time, which is used in ResubmitWalletTransactions
            node.syncwithvalidationinterfacequeue()

            evict_time = block_time + 60 * 60 * DEFAULT_MEMPOOL_EXPIRY_HOURS + 5
            # Flush out currently scheduled resubmit attempt now so that there can't be one right between eviction and check.
            with node.assert_debug_log(['resubmit 2 unconfirmed transactions'], timeout=2):
                node.setmocktime(evict_time)
                node.mockscheduler(60)

            # Evict these txs from the mempool
            indep_send = node.send(outputs=[{node.getnewaddress(): 1}], inputs=[indep_utxo])
            node.getmempoolentry(indep_send["txid"])
            assert_raises_rpc_error(-5, "Transaction not in mempool", node.getmempoolentry, txid)
            assert_raises_rpc_error(-5, "Transaction not in mempool", node.getmempoolentry, child_txid)

            # Rebroadcast and check that parent and child are both in the mempool
            with node.assert_debug_log(['resubmit 2 unconfirmed transactions'], timeout=2):
                node.setmocktime(evict_time + RESEND_TIMER_LIMIT)
                node.mockscheduler(60)
            node.getmempoolentry(txid)
            node.getmempoolentry(child_txid)

            # clear mempool
            self.generate(node, 1, sync_fun=self.no_op)
            parent_utxo, indep_utxo = node.listunspent()[:2]
            txid = node.send(outputs=[{addr: 1}], inputs=[parent_utxo])["txid"]

        self.log.info("Test rebroadcast of transactions received by others")
        # clear mempool
        self.generate(node, 1, sync_fun=self.no_op)
        # Sync node1's mocktime to node0's before connecting so it accepts node0's blocks
        node1 = self.nodes[1]
        node1.setmocktime(evict_time + RESEND_TIMER_LIMIT)
        self.connect_nodes(1, 0)
        self.sync_all()

        self.log.info("node0 sends a tx to node1 and disconnects")
        recv_addr = node1.getnewaddress()
        recv_txid = node.sendtoaddress(recv_addr, 1)
        self.sync_mempools()
        node1.syncwithvalidationinterfacequeue()

        wallet_tx = node1.gettransaction(recv_txid)
        assert_equal(wallet_tx["confirmations"], 0)
        recv_wtxid = node1.getmempoolentry(recv_txid)["wtxid"]
        self.disconnect_nodes(0, 1)

        self.log.info("Create a block without the transaction")
        node1.bumpmocktime(6 * 60)
        block = create_block(int(node1.getbestblockhash(), 16), height=node1.getblockcount() + 1, ntime=node1.mocktime)
        block.solve()
        node1.submitblock(block.serialize().hex())
        node1.syncwithvalidationinterfacequeue()

        self.log.info("Connect p2p who hasn't seen the tx")
        peer = node1.add_p2p_connection(P2PTxInvStore())

        self.log.info("Check that rebroadcast happens after 36 hours")
        with node1.assert_debug_log(['resubmit 1 unconfirmed transactions']):
            node1.bumpmocktime(RESEND_TIMER_LIMIT)
            node1.mockscheduler(60)
            peer.wait_for_broadcast([recv_wtxid])

        self.test_manual_rebroadcast()

if __name__ == '__main__':
    ResendWalletTransactionsTest(__file__).main()
