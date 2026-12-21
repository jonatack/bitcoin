New RPCs
--------

- A new `rebroadcastwallettx` wallet RPC has been added to manually rebroadcast
  a single eligible unconfirmed wallet transaction. It submits the transaction
  to the local mempool if absent and announces it to connected peers that have
  not already seen it. (#36481)

GUI changes
-----------

- A new "Rebroadcast transaction" context-menu action has been added to the
  Transactions view to manually rebroadcast an eligible unconfirmed wallet
  transaction after confirming a privacy notice. (#36481)
