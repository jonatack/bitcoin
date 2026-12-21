#!/usr/bin/env python3
# Copyright (c) 2023-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://www.opensource.org/licenses/mit-license.php.

"""Test wallet birthtime updates during wallet scanning, reloading, and reindex"""

import time

from test_framework.blocktools import COINBASE_MATURITY
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
    assert_greater_than,
)

BLOCK_TIME = 60 * 10  # 10 mins
TIMESTAMP_WINDOW = 2 * 60 * 60  # 2 hours (src/chain.h)
TX_AMOUNT = 2  # BTC


class WalletBirthTimeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def import_descriptor(self, wallet, desc, timestamp):
        import_res = wallet.importdescriptors([{"desc": desc, "timestamp": timestamp}])
        assert_equal(import_res[0]["success"], True)

    def mine_spaced_blocks(self, node, count):
        for _ in range(count):
            self.generate(node, 1)
            node.bumpmocktime(BLOCK_TIME)

    def tip_mtp(self, node):
        return node.getblockheader(node.getbestblockhash())["mediantime"]

    def next_recipient_addr_desc(self):
        return self.recipient_addrs.pop()

    # Verify the wallet updates the birth time accordingly when it detects a transaction
    # with a time older than the oldest descriptor timestamp.
    # This could happen when the user blindly imports a descriptor with 'timestamp=now'.
    def test_rescan_and_reload(self, node):
        self.log.info("Test birth time update during wallet rescan and reload")
        TX_CONFIRMATIONS = BLOCKS_TO_GENERATE = 20

        # Fund address to test
        node.loadwallet('miner')
        miner_wallet = node.get_wallet_rpc('miner')
        wallet_addr, addr_desc = self.next_recipient_addr_desc()
        tx_id = miner_wallet.sendtoaddress(wallet_addr, TX_AMOUNT)

        # Unload miner wallet so the following block generations do not trigger
        # unnecessary wallet notifications on it.
        miner_wallet.unloadwallet()

        # Generate 20 blocks spaced 10 mins apart so tip MTP (+2h20m) minus the 2h
        # rescan window (TIMESTAMP_WINDOW) lands at +20m, excluding tx_id's block (~+0m)
        # when importing the descriptor with timestamp="now".
        self.mine_spaced_blocks(node, BLOCKS_TO_GENERATE)

        # Now create a new wallet to import the descriptor in
        node.createwallet(wallet_name='watch_only', disable_private_keys=True)
        wallet_watch_only = node.get_wallet_rpc('watch_only')
        # Blank/Empty wallets don't have a birth time
        assert 'birthtime' not in wallet_watch_only.getwalletinfo()

        # Import descriptor with timestamp=now
        self.import_descriptor(wallet_watch_only, addr_desc, "now")
        assert_equal(len(wallet_watch_only.listtransactions()), 0)
        initial_birthtime = self.tip_mtp(node)
        assert_equal(wallet_watch_only.getwalletinfo()['birthtime'], initial_birthtime)

        # Rescan the wallet to detect the missing transaction
        wallet_watch_only.rescanblockchain()

        assert_equal(len(wallet_watch_only.listtransactions()), 1)
        assert_equal(wallet_watch_only.getbalances()['mine']['trusted'], TX_AMOUNT)

        tx_info = wallet_watch_only.gettransaction(tx_id)
        assert_equal(tx_info['confirmations'], TX_CONFIRMATIONS)
        assert_greater_than(initial_birthtime, tx_info['time'])
        # Verify the wallet updated the birth time to the transaction time
        assert_equal(wallet_watch_only.getwalletinfo()['birthtime'], tx_info['time'])

        wallet_watch_only.unloadwallet()
        # Reload the wallet to verify CWallet::LoadToWallet reconstructs the birth time
        # from the saved transaction (confirmations stay intact on a plain reload since
        # the block index is already present, so birthtime is the load-path check here).
        node.loadwallet('watch_only')
        wallet_watch_only = node.get_wallet_rpc('watch_only')
        assert_equal(wallet_watch_only.gettransaction(tx_id)['confirmations'], TX_CONFIRMATIONS)
        assert_equal(wallet_watch_only.getwalletinfo()['birthtime'], tx_info['time'])
        wallet_watch_only.unloadwallet()

    def test_descriptor_timestamp_monotonicity(self, node):
        self.log.info("Test birth time monotonicity across descriptor imports")
        descs = [self.next_recipient_addr_desc()[1] for _ in range(3)]

        node.createwallet(wallet_name='monotonic_wo', disable_private_keys=True)
        wallet = node.get_wallet_rpc('monotonic_wo')
        assert 'birthtime' not in wallet.getwalletinfo()

        t_mid = node.mocktime
        t_later = t_mid + BLOCK_TIME
        t_earlier = t_mid - BLOCK_TIME

        # First descriptor sets initial birthtime
        self.import_descriptor(wallet, descs[0], t_mid)
        assert_equal(wallet.getwalletinfo()['birthtime'], t_mid)

        # Importing a descriptor with a later timestamp must not move birthtime forward
        self.import_descriptor(wallet, descs[1], t_later)
        assert_equal(wallet.getwalletinfo()['birthtime'], t_mid)

        # Importing a descriptor with an earlier timestamp lowers birthtime
        self.import_descriptor(wallet, descs[2], t_earlier)
        assert_equal(wallet.getwalletinfo()['birthtime'], t_earlier)

        # Reloading preserves the earliest descriptor timestamp
        wallet.unloadwallet()
        node.loadwallet('monotonic_wo')
        wallet = node.get_wallet_rpc('monotonic_wo')
        assert_equal(wallet.getwalletinfo()['birthtime'], t_earlier)
        wallet.unloadwallet()

    def test_earlier_tx_and_importprunedfunds(self, node):
        self.log.info("Test birth time lowering on progressively older rescan and importprunedfunds")
        node.loadwallet('miner')
        miner_wallet = node.get_wallet_rpc('miner')

        addr_older, desc_older = self.next_recipient_addr_desc()
        tx_older = miner_wallet.sendtoaddress(addr_older, TX_AMOUNT)
        block_older_hash = self.generate(node, 1)[0]

        # Advance time so tx_newer has a strictly later block timestamp than tx_older
        node.bumpmocktime(2 * BLOCK_TIME)
        addr_newer, desc_newer = self.next_recipient_addr_desc()
        tx_newer = miner_wallet.sendtoaddress(addr_newer, TX_AMOUNT)
        miner_wallet.unloadwallet()

        self.generate(node, 1)
        height_newer = node.getblockcount()
        node.bumpmocktime(BLOCK_TIME)

        # Generate 19 more spaced blocks so both tx_newer (20 confs) and tx_older (21 confs)
        # fall outside the 2h TIMESTAMP_WINDOW from tip MTP.
        self.mine_spaced_blocks(node, 19)
        tip_mtp = self.tip_mtp(node)

        # Part A: rescanning discovers tx_newer first, then an even older tx_older lowers birthtime further
        node.createwallet(wallet_name='progressive_wo', disable_private_keys=True)
        progressive_wo = node.get_wallet_rpc('progressive_wo')
        import_res = progressive_wo.importdescriptors([
            {"desc": desc_older, "timestamp": "now"},
            {"desc": desc_newer, "timestamp": "now"},
        ])
        assert_equal([r["success"] for r in import_res], [True, True])
        assert_equal(len(progressive_wo.listtransactions()), 0)
        assert_equal(progressive_wo.getwalletinfo()['birthtime'], tip_mtp)

        progressive_wo.rescanblockchain(height_newer)
        assert_equal(len(progressive_wo.listtransactions()), 1)
        tx_newer_info = progressive_wo.gettransaction(tx_newer)
        assert_greater_than(tip_mtp, tx_newer_info['time'])
        assert_equal(progressive_wo.getwalletinfo()['birthtime'], tx_newer_info['time'])

        progressive_wo.rescanblockchain(0)
        assert_equal(len(progressive_wo.listtransactions()), 2)
        tx_older_info = progressive_wo.gettransaction(tx_older)
        assert_greater_than(tx_newer_info['time'], tx_older_info['time'])
        assert_equal(progressive_wo.getwalletinfo()['birthtime'], tx_older_info['time'])

        progressive_wo.unloadwallet()
        node.loadwallet('progressive_wo')
        progressive_wo = node.get_wallet_rpc('progressive_wo')
        assert_equal(progressive_wo.getwalletinfo()['birthtime'], tx_older_info['time'])
        progressive_wo.unloadwallet()

        # Part B: importprunedfunds also lowers birthtime via AddToWallet and persists across reload
        raw_tx = node.getrawtransaction(tx_older, False, block_older_hash)
        proof = node.gettxoutproof([tx_older], block_older_hash)

        node.createwallet(wallet_name='pruned_wo', disable_private_keys=True)
        pruned_wo = node.get_wallet_rpc('pruned_wo')
        self.import_descriptor(pruned_wo, desc_older, "now")
        assert_equal(len(pruned_wo.listtransactions()), 0)
        assert_equal(pruned_wo.getwalletinfo()['birthtime'], tip_mtp)

        pruned_wo.importprunedfunds(raw_tx, proof)
        assert_equal(len(pruned_wo.listtransactions()), 1)
        pruned_tx_info = pruned_wo.gettransaction(tx_older)
        assert_greater_than(tip_mtp, pruned_tx_info['time'])
        assert_equal(pruned_wo.getwalletinfo()['birthtime'], pruned_tx_info['time'])

        pruned_wo.unloadwallet()
        node.loadwallet('pruned_wo')
        pruned_wo = node.get_wallet_rpc('pruned_wo')
        assert_equal(pruned_wo.getwalletinfo()['birthtime'], pruned_tx_info['time'])
        pruned_wo.unloadwallet()

    def test_attach_chain_rescan_window(self, node):
        self.log.info("Test CWallet::AttachChain uses updated birthtime for startup rescan window")
        addr_a, desc_a = self.next_recipient_addr_desc()
        addr_b, desc_b = self.next_recipient_addr_desc()

        start_time = node.mocktime
        # Import descriptors with a future timestamp so (birthtime - TIMESTAMP_WINDOW)
        # starts 2 hours ahead of start_time.
        future_ts = start_time + TIMESTAMP_WINDOW * 2

        node.createwallet(wallet_name='attach_wo', disable_private_keys=True)
        attach_wo = node.get_wallet_rpc('attach_wo')
        import_res = attach_wo.importdescriptors([
            {"desc": desc_a, "timestamp": future_ts},
            {"desc": desc_b, "timestamp": future_ts},
        ])
        assert_equal([r["success"] for r in import_res], [True, True])
        assert_equal(attach_wo.getwalletinfo()['birthtime'], future_ts)
        attach_wo.unloadwallet()

        # Mine tx_a at start_time (< future_ts - TIMESTAMP_WINDOW) plus one extra block so
        # tx_a's block is strictly below the chain tip while attach_wo is unloaded.
        node.loadwallet('miner')
        miner_wallet = node.get_wallet_rpc('miner')
        tx_a = miner_wallet.sendtoaddress(addr_a, TX_AMOUNT)
        miner_wallet.unloadwallet()
        self.generate(node, 1)
        height_a = node.getblockcount()
        self.generate(node, 1)

        # Reloading skips rescanning height_a because tip time < future_ts - TIMESTAMP_WINDOW,
        # so AttachChain advances rescan_height to tip_height (height_a + 1).
        node.loadwallet('attach_wo')
        attach_wo = node.get_wallet_rpc('attach_wo')
        assert_equal(len(attach_wo.listtransactions()), 0)
        assert_equal(attach_wo.getwalletinfo()['birthtime'], future_ts)

        # Manual rescan detects tx_a and lowers birthtime to tx_a's time
        attach_wo.rescanblockchain(height_a)
        assert_equal(len(attach_wo.listtransactions()), 1)
        tx_a_time = attach_wo.gettransaction(tx_a)['time']
        assert_greater_than(future_ts, tx_a_time)
        assert_equal(attach_wo.getwalletinfo()['birthtime'], tx_a_time)
        attach_wo.unloadwallet()

        # Mine tx_b at start_time + 10 mins (still < future_ts - TIMESTAMP_WINDOW) plus one
        # extra block so tx_b is strictly below tip_height while attach_wo is unloaded.
        node.bumpmocktime(BLOCK_TIME)
        node.loadwallet('miner')
        miner_wallet = node.get_wallet_rpc('miner')
        tx_b = miner_wallet.sendtoaddress(addr_b, TX_AMOUNT)
        miner_wallet.unloadwallet()
        self.generate(node, 2)

        # On reload, LoadToWallet reconstructs birthtime=tx_a_time before AttachChain runs,
        # so AttachChain now scans from the wallet's best block and detects tx_b (instead of
        # jumping to tip_height and skipping tx_b's block).
        node.loadwallet('attach_wo')
        attach_wo = node.get_wallet_rpc('attach_wo')
        assert_equal(len(attach_wo.listtransactions()), 2)
        assert_equal(attach_wo.gettransaction(tx_b)['confirmations'], 2)
        assert_equal(attach_wo.getwalletinfo()['birthtime'], tx_a_time)
        attach_wo.unloadwallet()

    def test_reindex_preserves_older_tx(self, node):
        self.log.info("Test -reindex preserves confirmed tx older than initial descriptor birthtime")
        # CWallet::blockConnected skips blocks with chain_time_max < m_birth_time - TIMESTAMP_WINDOW * 2
        # (4 hours). Generating 35 blocks at 10-min intervals advances tip MTP by ~4h50m, crossing
        # the 4h skip guard (which requires > 30 blocks) and exercising the #28897 regression path.
        REINDEX_BLOCKS = 35

        node.loadwallet('miner')
        miner_wallet = node.get_wallet_rpc('miner')
        addr_reindex, desc_reindex = self.next_recipient_addr_desc()
        tx_reindex = miner_wallet.sendtoaddress(addr_reindex, TX_AMOUNT)
        miner_wallet.unloadwallet()

        self.mine_spaced_blocks(node, REINDEX_BLOCKS)
        expected_height = node.getblockcount()
        tip_mtp = self.tip_mtp(node)

        # Load on startup so the wallet is loaded before -reindex rebuilds the block index
        node.createwallet(wallet_name='reindex_wo', disable_private_keys=True, load_on_startup=True)
        reindex_wo = node.get_wallet_rpc('reindex_wo')
        self.import_descriptor(reindex_wo, desc_reindex, "now")
        assert_equal(len(reindex_wo.listtransactions()), 0)
        assert_equal(reindex_wo.getwalletinfo()['birthtime'], tip_mtp)

        reindex_wo.rescanblockchain()
        assert_equal(len(reindex_wo.listtransactions()), 1)
        assert_equal(reindex_wo.getbalances()['mine']['trusted'], TX_AMOUNT)
        tx_info = reindex_wo.gettransaction(tx_reindex)
        assert_equal(tx_info['confirmations'], REINDEX_BLOCKS)
        assert_equal(reindex_wo.getwalletinfo()['birthtime'], tx_info['time'])
        # Confirm tx_reindex lies strictly before tip_mtp - TIMESTAMP_WINDOW * 2, so without
        # birthtime reconstruction on load, blockConnected would skip its block during -reindex.
        assert_greater_than(tip_mtp - TIMESTAMP_WINDOW * 2, tx_info['time'])

        self.restart_node(0, extra_args=['-reindex', f'-mocktime={node.mocktime}'])
        assert_equal(node.getblockcount(), expected_height)

        reindex_wo = node.get_wallet_rpc('reindex_wo')
        assert_equal(reindex_wo.gettransaction(tx_reindex)['confirmations'], REINDEX_BLOCKS)
        assert_equal(reindex_wo.getbalances()['mine']['trusted'], TX_AMOUNT)
        assert_equal(reindex_wo.getwalletinfo()['birthtime'], tx_info['time'])
        reindex_wo.unloadwallet(load_on_startup=False)

    def run_test(self):
        node = self.nodes[0]
        node.setmocktime(int(time.time()))

        # Fund miner wallet with (COINBASE_MATURITY + 1) blocks, 1 extra so it can readily spend
        node.createwallet(wallet_name='miner')
        miner_wallet = node.get_wallet_rpc('miner')
        self.generatetoaddress(node, COINBASE_MATURITY + 1, miner_wallet.getnewaddress())
        miner_wallet.unloadwallet()

        # Generate recipient addresses/descriptors from a separate wallet so miner never owns
        # or spends watched outputs across subtests.
        node.createwallet(wallet_name='recipient')
        recipient_wallet = node.get_wallet_rpc('recipient')
        self.recipient_addrs = []
        for _ in range(9):
            addr = recipient_wallet.getnewaddress()
            self.recipient_addrs.append((addr, recipient_wallet.getaddressinfo(addr)["desc"]))
        recipient_wallet.unloadwallet()

        self.test_rescan_and_reload(node)
        self.test_descriptor_timestamp_monotonicity(node)
        self.test_earlier_tx_and_importprunedfunds(node)
        self.test_attach_chain_rescan_window(node)
        self.test_reindex_preserves_older_tx(node)


if __name__ == '__main__':
    WalletBirthTimeTest(__file__).main()
