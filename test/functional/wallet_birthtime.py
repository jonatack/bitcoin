#!/usr/bin/env python3
# Copyright (c) 2023-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://www.opensource.org/licenses/mit-license.php.

"""Test wallet birthtime updates during wallet scanning"""

import time

from test_framework.blocktools import COINBASE_MATURITY
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import (
    assert_equal,
)

class WalletBirthTimeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    # Verify the wallet updates the birth time accordingly when it detects a transaction
    # with a time older than the oldest descriptor timestamp.
    # This could happen when the user blindly imports a descriptor with 'timestamp=now'.
    def birthtime_test(self, node):
        self.log.info("Test birth time update during wallet rescan")
        node.setmocktime(int(time.time()))

        BLOCK_TIME = 60 * 10  # 10 mins
        TX_CONFIRMATIONS = BLOCKS_TO_GENERATE = 20
        TX_AMOUNT = 2  # BTC

        # Fund miner wallet
        node.createwallet(wallet_name='miner')
        miner_wallet = node.get_wallet_rpc('miner')
        # Generate (COINBASE_MATURITY + 1) blocks, 1 extra so that the wallet can readily spend
        self.generatetoaddress(node, COINBASE_MATURITY + 1, miner_wallet.getnewaddress())

        # Fund address to test
        wallet_addr = miner_wallet.getnewaddress()
        addr_desc = miner_wallet.getaddressinfo(wallet_addr)["desc"]
        tx_id = miner_wallet.sendtoaddress(wallet_addr, TX_AMOUNT)

        # This wallet is not needed anymore, unload it here so that the following
        # block generations need not cause this wallet to process those notifications.
        miner_wallet.unloadwallet()

        # Generate 20 blocks spaced 10 mins apart so tip MTP (+2h20m) minus the 2h
        # rescan window (TIMESTAMP_WINDOW) lands at +20m, excluding tx_id's block (~+0m)
        # when importing the descriptor with timestamp="now".
        for _ in range(BLOCKS_TO_GENERATE):
            self.generate(node, 1)
            node.bumpmocktime(BLOCK_TIME)

        # Now create a new wallet to import the descriptor in
        node.createwallet(wallet_name='watch_only', disable_private_keys=True)
        wallet_watch_only = node.get_wallet_rpc('watch_only')
        # Blank/Empty wallets don't have a birth time
        assert 'birthtime' not in wallet_watch_only.getwalletinfo()

        # Import descriptor with timestamp=now
        import_res = wallet_watch_only.importdescriptors([{"desc": addr_desc, "timestamp": "now"}])
        assert_equal(import_res[0]["success"], True)
        assert_equal(len(wallet_watch_only.listtransactions()), 0)
        tip_mtp = node.getblockheader(node.getbestblockhash())['mediantime']
        assert_equal(wallet_watch_only.getwalletinfo()['birthtime'], tip_mtp)

        # Rescan the wallet to detect the missing transaction
        wallet_watch_only.rescanblockchain()

        assert_equal(len(wallet_watch_only.listtransactions()), 1)
        assert_equal(wallet_watch_only.getbalances()['mine']['trusted'], TX_AMOUNT)

        tx_info = wallet_watch_only.gettransaction(tx_id)
        assert_equal(tx_info['confirmations'], TX_CONFIRMATIONS)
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

    def run_test(self):
        node = self.nodes[0]

        self.birthtime_test(node)


if __name__ == '__main__':
    WalletBirthTimeTest(__file__).main()
